/**
 * @file video.h
 * @brief Native display modes and rectangle drawing.
 */
#ifndef CUPID16_SYS_VIDEO_H
#define CUPID16_SYS_VIDEO_H

#include <stdint.h>

/** @brief Modes available through the native display service. */
enum video_mode {
    VIDEO_RESTORE = 0, ///< Give up the display and restore the previous mode.
    VIDEO_PLANAR = 1,  ///< VGA 640 by 480 with 16 indexed colors.
    VIDEO_INDEXED = 2, ///< VGA 320 by 200 with 256 indexed colors.
};

/** @brief Signed pixel rectangle, with the right and lower edges excluded. */
struct video_rect {
    int16_t x;      ///< First column before clipping.
    int16_t y;      ///< First row before clipping.
    int16_t width;  ///< Number of columns.
    int16_t height; ///< Number of rows.
};

/** @brief VGA color components, each in the range 0 through 63. */
struct video_rgb {
    uint8_t red;   ///< Red intensity.
    uint8_t green; ///< Green intensity.
    uint8_t blue;  ///< Blue intensity.
};

/**
 * @brief Change the displayed color of a palette index in the active graphics mode.
 * @param[in] index Pixel index, 0 through 15 in planar mode or 0 through 255 in indexed mode.
 * @param[in] color Six-bit component values.
 * @return Zero on success or -1 with errno set.
 */
int video_set_palette(uint16_t index, const struct video_rgb *color);

/**
 * @brief Read the displayed color of a palette index in the active graphics mode.
 * @param[in] index Pixel index in the current mode.
 * @param[out] color Six-bit component values.
 * @return Zero on success or -1 with errno set.
 */
int video_get_palette(uint16_t index, struct video_rgb *color);

/** @brief A visible span of pixels on one indexed scanline. */
struct video_row {
    uint16_t x;     ///< First visible column.
    uint16_t y;     ///< Visible scanline.
    uint16_t count; ///< Number of palette indices to copy.
};

/** @brief Combine source and destination palette indices bit by bit. */
enum video_mix { VIDEO_COPY, VIDEO_AND, VIDEO_OR, VIDEO_XOR };

/** @brief Visible rectangles of equal size on the active display. */
struct video_transfer {
    struct video_rect source; ///< Source pixels in screen coordinates.
    int16_t x;                ///< Destination column.
    int16_t y;                ///< Destination row.
};

/**
 * @brief Transfer visible pixels, including between overlapping rectangles.
 *
 * @param[in] area Source and destination, both fully inside the active mode.
 * @param[in] mix Operation applied to the original source and destination.
 * @return Zero on success or -1 with errno set.
 */
int video_transfer(const struct video_transfer *area, enum video_mix mix);

/** @brief One key read from the display owner's keyboard. */
struct video_key {
    uint8_t character; ///< BIOS character byte, zero for navigation or function keys.
    uint8_t scan;      ///< BIOS scan code.
};

/** @brief Button levels in a pointer report. */
enum video_button {
    VIDEO_BUTTON_LEFT = 1,   ///< Primary button is held.
    VIDEO_BUTTON_RIGHT = 2,  ///< Secondary button is held.
    VIDEO_BUTTON_MIDDLE = 4, ///< Middle button is held.
};

/** @brief Motion and button levels reported by a relative pointing device. */
struct video_pointer {
    int16_t dx;       ///< Horizontal motion, positive to the right.
    int16_t dy;       ///< Vertical motion, positive down.
    uint16_t buttons; ///< Current button levels.
};

/** @brief Kind of input available to the display owner. */
enum video_event_type {
    VIDEO_EVENT_KEY = 1,     ///< Keyboard character and scan code.
    VIDEO_EVENT_POINTER = 2, ///< Pointer movement or button levels.
    VIDEO_EVENT_TIMEOUT = 3, ///< A timed wait expired with no input pending.
    VIDEO_EVENT_TIMER = 4,   ///< One or more expirations of an owned timer.
};

/** @brief Timer fields carried by a display event. */
struct video_timer_event {
    uint16_t id;          ///< Handle returned when the timer was started.
    uint16_t expirations; ///< Expirations since the last read, saturated at 65535.
};

/** @brief Display input, an owned timer, or a wait timeout. */
struct video_event {
    uint16_t type; ///< A video_event_type value.
    uint16_t tick; ///< Low word of the system tick count at delivery.

    /** @brief Report corresponding to the event type. */
    union {
        struct video_key key;         ///< Keyboard event.
        struct video_pointer pointer; ///< Relative pointer report.
        struct video_timer_event timer; ///< Expirations of an owned timer.
    } data;
};

/**
 * @brief Acquire a VGA display, switch modes, or release it.
 *
 * Ownership stays with the process until it restores the display, exits
 * or successfully replaces its program. The console's 80×25 text page and
 * cursor are saved when it opens graphics and restored when it closes.
 * Terminal output still reaches COM1 during a graphics session.
 *
 * @param[in] mode Display mode or VIDEO_RESTORE.
 * @return Zero on success or -1 with errno set.
 */
int video_mode(uint16_t mode);

/**
 * @brief Fill the visible portion of a pixel rectangle with one palette index.
 *
 * @param[in] area Rectangle in the active mode's pixel coordinates.
 * @param[in] color Palette index in the active mode.
 * @return Zero on success or -1 with errno set.
 */
int video_fill(const struct video_rect *area, uint16_t color);

/**
 * @brief Copy a visible span directly to the packed 256-color display.
 *
 * The caller clips the span within one scanline of VIDEO_INDEXED.
 *
 * @param[in] row Scanline position and number of palette indices.
 * @param[in] pixels Source bytes containing row->count indices.
 * @return Zero on success or -1 with errno set.
 */
int video_write_row(const struct video_row *row, const uint8_t *pixels);

/**
 * @brief Read one visible scanline span as palette indices in either mode.
 * @param[in] row Screen coordinates and pixel count.
 * @param[out] pixels Near buffer with room for row->count bytes.
 * @return Zero on success or -1 with errno set.
 */
int video_read_row(const struct video_row *row, uint8_t *pixels);

/**
 * @brief Wait for the next keyboard event without stopping other processes.
 *
 * Only the process holding the display can read its keyboard. Navigation
 * and function keys retain their BIOS scan codes.
 *
 * @param[out] key Destination for the two-byte event.
 * @return Zero on success or -1 with errno set.
 */
int video_read_key(struct video_key *key);

/**
 * @brief Read a queued key without blocking or consuming pointer input.
 * @param[out] key Destination changed only when a key is available.
 * @return One for a key, zero for an empty queue, or -1 with errno set.
 */
int video_poll_key(struct video_key *key);

/**
 * @brief Wait for a key, pointer or owned timer event.
 *
 * The first call enables BIOS PS/2 and COM2 serial pointing devices when
 * available. The devices are released with the display. Keyboard input is
 * available on machines without a mouse.
 *
 * @param[out] event Destination for one input event.
 * @return Zero on success or -1 with errno set.
 */
int video_read_event(struct video_event *event);

/**
 * @brief Wait for display input or an owned timer for up to the given number of ticks.
 *
 * @param[out] event Key, pointer report, timer event or VIDEO_EVENT_TIMEOUT.
 * @param[in] ticks Maximum wait in system ticks (about 18.2 per second).
 *                  Zero waits indefinitely.
 * @return Zero on delivery or -1 with errno set.
 */
int video_wait_event(struct video_event *event, uint16_t ticks);

#endif
