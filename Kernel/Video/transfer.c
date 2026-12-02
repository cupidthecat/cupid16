/**
 * @file transfer.c
 * @brief Transfer overlapping rectangles in the packed and planar VGA apertures.
 */
#include "../../LibC/include/errno.h"
#include "../video.h"

#define VGA_SEGMENT 0xa000u

/** @brief Copy count bytes from segment:offset into the kernel data segment. */
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
/** @brief Copy count bytes from the kernel data segment to segment:offset. */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
/** @brief Select a single VGA plane for byte access, or restore fill mode with plane four. */
extern void vga_transfer_plane(uint16_t plane);

/** @brief Enable write mode one so a byte transfer copies all four planar latches. */
extern void vga_latch_copy(void);
/** @brief Restore ordinary four-plane drawing after a latch copy. */
extern void vga_planar_enable(void);
/** @brief Copy count aperture bytes within one visible source and destination row. */
extern void vga_copy_row(uint16_t from, uint16_t to, uint16_t count);

/** @brief Copy packed pixels or whole planar bytes directly through the aperture. */
static void copy_rows(const struct video_transfer *area, int planar) {
    uint16_t stride = planar ? 80 : 320;
    uint16_t shift = planar ? 3 : 0;
    uint16_t count = (uint16_t)area->source.width >> shift;
    uint16_t from = area->source.y * stride + ((uint16_t)area->source.x >> shift);
    uint16_t to = area->y * stride + ((uint16_t)area->x >> shift);
    if (area->y > area->source.y) {
        uint16_t last = (area->source.height - 1u) * stride;
        from += last;
        to += last;
        stride = 0u - stride;
    }
    if (planar)
        vga_latch_copy();
    for (int16_t i = 0; i < area->source.height; ++i) {
        vga_copy_row(from, to, count);
        from += stride;
        to += stride;
    }
    if (planar)
        vga_planar_enable();
}

/** @brief Copy bytes across disjoint segments at the given offsets. */
extern void exec_copy_between(uint16_t dest, uint16_t to, uint16_t source, uint16_t from,
                              uint16_t count);

void screen_read_row(const struct video_row *row, uint16_t segment, uint16_t pixels) {
    if (graphics_active == VIDEO_INDEXED) {
        exec_copy_between(segment, pixels, VGA_SEGMENT, row->y * 320u + row->x, row->count);
        return;
    }
    uint8_t indices[640], plane_bytes[80];
    uint16_t first = row->x & 7u, count = (first + row->count + 7u) >> 3;
    for (uint16_t plane = 0; plane < 4; ++plane) {
        vga_transfer_plane(plane);
        exec_copy_from(plane_bytes, VGA_SEGMENT, row->y * 80u + (row->x >> 3), count);
        for (uint16_t i = 0; i < row->count; ++i) {
            uint16_t bit = first + i;
            uint8_t value = (plane_bytes[bit >> 3] >> (7u - (bit & 7u))) & 1u;
            indices[i] = (plane ? indices[i] : 0) | (value << plane);
        }
    }
    vga_transfer_plane(4);
    exec_copy_to(segment, pixels, indices, row->count);
}

/** @brief Combine eight palette bits from each operand. */
static uint8_t combine(uint8_t source, uint8_t dest, uint16_t mix) {
    switch (mix) {
        case VIDEO_AND:
            return source & dest;
        case VIDEO_OR:
            return source | dest;
        case VIDEO_XOR:
            return source ^ dest;
        default:
            return source;
    }
}

/** @brief Stage a packed row before writing any overlapping destination bytes. */
static void packed_row(const struct video_transfer *area, uint16_t row, uint16_t mix) {
    uint8_t source[320], dest[320];
    uint16_t count = area->source.width;
    uint16_t from = (area->source.y + row) * 320u + area->source.x;
    uint16_t to = (area->y + row) * 320u + area->x;
    exec_copy_from(source, VGA_SEGMENT, from, count);
    exec_copy_from(dest, VGA_SEGMENT, to, count);
    for (uint16_t i = 0; i < count; ++i)
        source[i] = combine(source[i], dest[i], mix);
    exec_copy_to(VGA_SEGMENT, to, source, count);
}

/** @brief Align a staged source row to the destination bits on the selected plane. */
static void planar_row(const struct video_transfer *area, uint16_t row, uint16_t mix) {
    uint8_t source[82], dest[80];
    uint16_t sx = area->source.x, dx = area->x, width = area->source.width;
    uint16_t read_bytes = ((sx & 7u) + width + 7u) >> 3;
    uint16_t write_bytes = ((dx & 7u) + width + 7u) >> 3;
    uint16_t to = (area->y + row) * 80u + (dx >> 3);
    int shift = (int)(sx & 7u) - (int)(dx & 7u);
    const uint8_t *bits = source + 1;

    // A shifted edge may draw bits from just outside the source span.
    source[0] = source[read_bytes + 1] = 0;
    exec_copy_from(source + 1, VGA_SEGMENT, (area->source.y + row) * 80u + (sx >> 3), read_bytes);
    exec_copy_from(dest, VGA_SEGMENT, to, write_bytes);
    if (shift < 0) {
        --bits;
        shift += 8;
    }
    for (uint16_t i = 0; i < write_bytes; ++i) {
        uint8_t mask = 0xffu;
        uint8_t aligned = bits[i];
        if (shift)
            aligned = ((uint16_t)aligned << shift) | (bits[i + 1] >> (8 - shift));
        if (i == 0)
            mask >>= dx & 7u;
        if (i + 1 == write_bytes)
            mask &= 0xffu << ((0u - dx - width) & 7u);
        dest[i] ^= (combine(aligned, dest[i], mix) ^ dest[i]) & mask;
    }
    exec_copy_to(VGA_SEGMENT, to, dest, write_bytes);
}

int16_t screen_transfer(const struct video_transfer *area, uint16_t mix) {
    const struct video_rect *s = &area->source;
    int16_t width = graphics_active == VIDEO_PLANAR ? 640 : 320;
    int16_t height = graphics_active == VIDEO_PLANAR ? 480 : 200;
    if (!graphics_active)
        return -EPERM;
    if (mix > VIDEO_XOR || s->width < 0 || s->height < 0 || s->x < 0 || s->y < 0 || area->x < 0 ||
        area->y < 0 || s->x > width - s->width || area->x > width - s->width ||
        s->y > height - s->height || area->y > height - s->height)
        return -EINVAL;
    if (!s->width || !s->height)
        return 0;

    int planar = graphics_active == VIDEO_PLANAR;
    if (mix == VIDEO_COPY && (!planar || !((s->x | area->x | s->width) & 7))) {
        copy_rows(area, planar);
        return 0;
    }
    uint16_t planes = planar ? 4 : 1;
    for (uint16_t plane = 0; plane < planes; ++plane) {
        if (planes == 4)
            vga_transfer_plane(plane);
        for (uint16_t i = 0; i < (uint16_t)s->height; ++i) {
            uint16_t row = area->y > s->y ? s->height - 1u - i : i;
            if (planes == 4)
                planar_row(area, row, mix);
            else
                packed_row(area, row, mix);
        }
    }
    if (planes == 4)
        vga_transfer_plane(4);
    return 0;
}
