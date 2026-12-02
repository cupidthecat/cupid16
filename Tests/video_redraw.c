/**
 * @file video_redraw.c
 * @brief Time a list selection repaint and a scrolling pane on the active VGA adapter.
 */
#include <graphics.h>
#include <unistd.h>

/** @brief Wait for a timer boundary and save its low tick word. */
static int boundary(uint16_t *tick) {
    struct video_event event;
    do {
        if (video_wait_event(&event, 1) < 0)
            return -1;
    } while (event.type != VIDEO_EVENT_TIMEOUT);
    *tick = event.tick;
    return 0;
}

/** @brief Measure 32 repaints of the same control or 32 scrolls, in timer ticks. */
static int measure(struct graphics_canvas *canvas, int scroll, uint16_t *elapsed) {
    const struct video_rect row = {16, 16, 160, 12}, pane = {16, 28, 160, 72};
    uint16_t start, end;
    if (boundary(&start))
        return -1;
    for (unsigned i = 0; i < 32; ++i) {
        uint16_t background = (i & 1) ? 1 : 7, foreground = (i & 1) ? 15 : 0;
        if (scroll && graphics_transfer(canvas, &pane, (struct graphics_point){16, 16}, VIDEO_COPY))
            return -1;
        struct video_rect exposed = row;
        if (scroll)
            exposed.y = 88;
        if (graphics_fill(canvas, &exposed, background) ||
            graphics_text(canvas, &graphics_default_font,
                          (struct graphics_point){18, exposed.y + 2}, "Documents", 9, foreground))
            return -1;
    }
    if (boundary(&end))
        return -1;
    *elapsed = end - start - 1u;
    return 0;
}

/** @brief Print a tick count in decimal after the text display has been restored. */
static int report(const char *label, uint16_t length, uint16_t ticks) {
    char digits[6];
    unsigned first = sizeof digits - 1u;
    digits[first] = '\n';
    do {
        digits[--first] = '0' + ticks % 10u;
        ticks /= 10u;
    } while (ticks);
    return write(STDOUT_FILENO, label, length) != (ssize_t)length ||
           write(STDOUT_FILENO, digits + first, sizeof digits - first) !=
               (int)(sizeof digits - first);
}

/** @brief Run both workloads in planar and indexed modes. */
int main(void) {
    struct graphics_canvas canvas;
    uint16_t results[4];
    for (uint16_t i = 0; i < 2; ++i) {
        uint16_t mode = i ? VIDEO_INDEXED : VIDEO_PLANAR;
        if (video_mode(mode) || graphics_init(&canvas, mode))
            return 1;
        if (measure(&canvas, 0, &results[2 * i]) || measure(&canvas, 1, &results[2 * i + 1]))
            return 1;
    }
    return video_mode(VIDEO_RESTORE) || report("Planar row ", 11, results[0]) ||
           report("Planar scroll ", 14, results[1]) || report("Indexed row ", 12, results[2]) ||
           report("Indexed scroll ", 15, results[3]);
}
