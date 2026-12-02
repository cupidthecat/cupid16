/**
 * @file video.c
 * @brief Route clipped screen rectangles to the packed or planar VGA device.
 */
#include "video.h"
#include "../LibC/include/errno.h"
#include "arena.h"

/** @brief Return one if the firmware reports an active VGA adapter. */
extern uint16_t vga_available(void);
/** @brief Return the current firmware video mode or 0x7f on failure. */
extern uint16_t vga_get_mode(void);
/**
 * @brief Request a firmware video mode.
 * @param[in] mode BIOS mode number.
 */
extern void vga_set_mode(uint16_t mode);
/** @brief Enable the planar latch and bit-mask drawing path. */
extern void vga_planar_enable(void);
/**
 * @brief Fill a planar byte stripe with identical masks on each scanline.
 * @param[in] offset First aperture byte in the stripe.
 * @param[in] width Bytes per scanline. Partial masks require one byte.
 * @param[in] height Number of scanlines.
 * @param[in] mask Bits to replace in each destination byte.
 * @param[in] color Four-bit palette index.
 */
extern void vga_planar_fill(uint16_t offset, uint16_t width, uint16_t height, uint16_t mask,
                            uint16_t color);
/**
 * @brief Fill a packed 8-bit rectangle using the 320-byte scanline stride.
 * @param[in] offset First pixel byte in the aperture.
 * @param[in] width Pixels per row.
 * @param[in] height Number of rows.
 * @param[in] color Eight-bit palette index.
 */
extern void vga_indexed_fill(uint16_t offset, uint16_t width, uint16_t height, uint16_t color);
/**
 * @brief Copy the 80 by 25 text page to or from a conventional segment.
 * @param[in] segment Segment with room for 4000 bytes at offset zero.
 * @param[in] restore Nonzero to copy to video memory.
 */
extern void vga_text_copy(uint16_t segment, uint16_t restore);
/**
 * @brief Read or set the BIOS text cursor row and column.
 * @param[in] restore Zero to read, nonzero to set.
 * @param[in] position Packed row and column when setting the cursor.
 * @return Packed row and column when reading the cursor.
 */
extern uint16_t vga_text_cursor(uint16_t restore, uint16_t position);

/** @brief Active native graphics mode, zero while the console owns the display. */
uint16_t graphics_active;
/** @brief Firmware mode to restore when the display is released. */
static uint16_t previous;
/** @brief Fixed arena segment containing the saved text page. */
static uint16_t text_segment;
/** @brief Row and column of the saved BIOS cursor. */
static uint16_t text_cursor;
/** @brief Arena ownership tag for the text page. */
#define VIDEO_OWNER 0x5647u

/** @brief Access the DAC entry for a pixel index, using the attribute map in planar mode. */
extern void vga_palette(uint16_t index, struct video_rgb *color, uint16_t write, uint16_t planar);

int16_t screen_palette(uint16_t index, struct video_rgb *color, int write) {
    if (!graphics_active)
        return -EPERM;
    if (index >= (graphics_active == VIDEO_PLANAR ? 16u : 256u) ||
        (write && (color->red > 63 || color->green > 63 || color->blue > 63)))
        return -EINVAL;
    vga_palette(index, color, write, graphics_active == VIDEO_PLANAR);
    return 0;
}

/** @brief Restore the saved text and release its arena block. */
static void restore_text(void) {
    if (text_segment) {
        vga_text_copy(text_segment, 1);
        vga_text_cursor(1, text_cursor);
        arena_release(&kernel_arena, text_segment, VIDEO_OWNER);
        text_segment = 0;
    }
}

int16_t screen_mode(uint16_t mode) {
    uint16_t bios, old;
    if (mode != VIDEO_PLANAR && mode != VIDEO_INDEXED)
        return -EINVAL;
    if (mode == graphics_active)
        return 0;
    if (!graphics_active && !vga_available())
        return -EIO;
    bios = mode == VIDEO_PLANAR ? 0x12u : 0x13u;
    old = vga_get_mode();
    if (old == 0x7f)
        return -EIO;
    if (graphics_active == 0 && old == 3) {
        text_segment = arena_alloc(&kernel_arena, 250, VIDEO_OWNER);
        if (text_segment == 0)
            return -ENOMEM;
        vga_text_copy(text_segment, 0);
        text_cursor = vga_text_cursor(0, 0);
    }
    vga_set_mode(bios);
    if (vga_get_mode() != bios) {
        vga_set_mode(old);
        if (!graphics_active)
            restore_text();
        if (graphics_active == VIDEO_PLANAR)
            vga_planar_enable();
        return -EIO;
    }
    if (graphics_active == 0)
        previous = old;
    if (mode == VIDEO_PLANAR)
        vga_planar_enable();
    graphics_active = mode;
    return 0;
}

void screen_restore(void) {
    if (graphics_active) {
        vga_set_mode(previous);
        restore_text();
        graphics_active = 0;
    }
}

/**
 * @brief Cover planar scanlines with a left edge, whole bytes and a right edge.
 * @param[in] x First visible column.
 * @param[in] y First visible row.
 * @param[in] right Exclusive end of the horizontal span.
 * @param[in] height Number of visible rows.
 * @param[in] color Four-bit palette index.
 */
static void planar_rectangle(uint16_t x, uint16_t y, uint16_t right, uint16_t height,
                             uint16_t color) {
    uint16_t start = x >> 3;
    uint16_t end = (right - 1u) >> 3;
    uint16_t offset = y * 80u + start;
    uint16_t left_mask = 0xffu >> (x & 7u);
    uint16_t right_mask = (0xffu << (7u - ((right - 1u) & 7u))) & 0xffu;

    if (start == end) {
        vga_planar_fill(offset, 1, height, left_mask & right_mask, color);
        return;
    }
    vga_planar_fill(offset, 1, height, left_mask, color);
    if (end > start + 1u)
        vga_planar_fill(offset + 1u, end - start - 1u, height, 0xff, color);
    vga_planar_fill(offset + end - start, 1, height, right_mask, color);
}

int16_t screen_fill(const struct video_rect *area, uint16_t color) {
    int16_t width = graphics_active == VIDEO_PLANAR ? 640 : 320;
    int16_t height = graphics_active == VIDEO_PLANAR ? 480 : 200;
    int16_t x = area->x, y = area->y;
    int32_t right = (int32_t)x + area->width;
    int32_t bottom = (int32_t)y + area->height;

    if (!graphics_active)
        return -EPERM;
    if (color >= (graphics_active == VIDEO_PLANAR ? 16u : 256u) || area->width < 0 ||
        area->height < 0)
        return -EINVAL;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (right > width)
        right = width;
    if (bottom > height)
        bottom = height;
    if (x >= right || y >= bottom)
        return 0;

    if (graphics_active == VIDEO_PLANAR)
        planar_rectangle(x, y, (uint16_t)right, (uint16_t)bottom - y, color);
    else
        vga_indexed_fill((uint16_t)y * 320u + x, (uint16_t)right - x, (uint16_t)bottom - y, color);
    return 0;
}
