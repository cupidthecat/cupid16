/**
 * @file video_app.c
 * @brief Exercise the native drawing service with inspectable framebuffer edges.
 */
#include <errno.h>
#include <graphics.h>
#include <sys/video.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/** @brief Draw one test rectangle through its normal native call. */
static int fill(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
    struct video_rect area = {x, y, w, h};
    return video_fill(&area, color);
}

/** @brief Verify a child cannot switch or draw on the parent's display. */
static int check_owner(void) {
    int status;
    struct video_rgb color;
    const struct video_transfer area = {{0, 0, 1, 1}, 1, 0};
    pid_t child = fork();
    if (child < 0)
        return 0;
    if (child == 0)
        _exit(!(video_mode(VIDEO_INDEXED) < 0 && errno == EBUSY && fill(0, 0, 1, 1, 0) < 0 &&
                errno == EPERM && video_transfer(&area, VIDEO_COPY) < 0 && errno == EPERM &&
                video_get_palette(0, &color) < 0 && errno == EPERM));
    return waitpid(child, &status, 0) == child && status == 0;
}

/** @brief Draw a translated clip, two lines and a strided transparent bitmap. */
static int canvas_frame(uint16_t mode) {
    static const uint8_t pixels[] = {9, 255, 9, 199, 15, 9, 255};
    const struct graphics_image image = {pixels, sizeof pixels, 3, 2, 4, 255};
    const struct video_rect clip = {90, 60, 16, 16};
    const struct video_rect area = {0, 0, 40, 32};
    struct graphics_canvas canvas;

    if (graphics_init(&canvas, mode) || graphics_clip(&canvas, &clip))
        return 0;
    graphics_origin(&canvas, (struct graphics_point){88, 58});
    return graphics_fill(&canvas, &area, 6) == 0 &&
           graphics_line(&canvas, (struct graphics_point){INT16_MIN, 4},
                         (struct graphics_point){INT16_MAX, 4}, 14) == 0 &&
           graphics_line(&canvas, (struct graphics_point){18, 18}, (struct graphics_point){0, 0},
                         10) == 0 &&
           graphics_blit(&canvas, (struct graphics_point){5, 9}, &image) == 0;
}

/** @brief Draw part of a cubic arch whose x coordinate advances uniformly. */
static int curve_frame(uint16_t mode) {
    const struct graphics_point arch[] = {{0, 0}, {10, 16}, {20, 16}, {30, 0}};
    const struct video_rect clip = {252, 80, 23, 16};
    struct graphics_canvas canvas;
    if (graphics_init(&canvas, mode) || graphics_clip(&canvas, &clip))
        return 0;
    graphics_origin(&canvas, (struct graphics_point){249, 80});
    return graphics_curve(&canvas, arch, 15) == 0;
}

/** @brief Draw two nested contours with each fill rule and a separate concave outline. */
static int polygon_frame(uint16_t mode) {
    static const struct graphics_point ring[] = {{0, 0}, {42, 0}, {42, 12}, {0, 12}, {0, 0},
                                                 {8, 3}, {30, 3}, {30, 9},  {8, 9},  {8, 3}};
    static const struct graphics_point corner[] = {{0, 0}, {6, 0}, {6, 2}, {2, 2}, {2, 6}, {0, 6}};
    struct graphics_canvas canvas;
    struct video_rect clip = {127, 121, 37, 10};
    if (graphics_init(&canvas, mode) < 0)
        return 0;
    for (int rule = GRAPHICS_EVEN_ODD; rule <= GRAPHICS_NONZERO; ++rule) {
        graphics_origin(&canvas, (struct graphics_point){clip.x - 3, 120});
        if (graphics_clip(&canvas, &clip) < 0 ||
            graphics_fill_polygon(&canvas, ring, 10, rule, 4) < 0)
            return 0;
        clip.x += 50;
    }
    graphics_origin(&canvas, (struct graphics_point){230, 120});
    const struct graphics_point *wrapped = (const struct graphics_point *)(uintptr_t)0xfffeu;
    return graphics_fill_polygon(&canvas, wrapped, 3, GRAPHICS_EVEN_ODD, 4) == -1 &&
           errno == EINVAL && graphics_clip(&canvas, 0) == 0 &&
           graphics_polygon(&canvas, corner, 6, 15) == 0;
}

/** @brief Draw two clipped font cells across an explicit line break. */
static int text_frame(uint16_t mode) {
    const struct video_rect clip = {101, 88, 3, 20};
    const char sample[] = {'A', '\n', (char)0xff};
    struct graphics_canvas canvas;
    struct graphics_extent size;

    return graphics_init(&canvas, mode) == 0 && graphics_clip(&canvas, &clip) == 0 &&
           graphics_measure_text(&graphics_default_font, sample, sizeof sample, &size) == 0 &&
           size.width == 6 && size.height == 18 &&
           graphics_text(&canvas, &graphics_default_font, (struct graphics_point){100, 90}, sample,
                         sizeof sample, 15) == 0;
}

/** @brief Exercise byte-aligned copies in both directions and a one-pixel planar edge. */
static int aligned_frame(void) {
    const struct video_transfer moves[] = {{{200, 176, 24, 6}, 208, 176},
                                           {{208, 178, 24, 5}, 200, 177},
                                           {{200, 177, 24, 5}, 208, 179},
                                           {{210, 179, 1, 2}, 209, 180}};
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 32; ++x)
            if (fill(200 + x, 176 + y, 1, 1, (x + 3 * y + x / 8) & 15))
                return 0;
    for (unsigned i = 0; i < sizeof moves / sizeof *moves; ++i)
        if (video_transfer(&moves[i], VIDEO_COPY))
            return 0;
    return 1;
}

/** @brief Save a clipped, unaligned tile and restore it at a different screen position. */
static int capture_frame(uint16_t mode) {
    uint8_t pixels[36];
    const struct video_rect tile = {201, 176, 10, 3}, clip = {203, 177, 7, 2};
    const struct graphics_image image = {pixels, sizeof pixels, 10, 3, 12, -1};
    struct graphics_canvas canvas;
    for (unsigned i = 0; i < sizeof pixels; ++i)
        pixels[i] = 14;
    return !graphics_init(&canvas, mode) && !graphics_clip(&canvas, &clip) &&
           !graphics_capture(&canvas, &tile, pixels, 12, sizeof pixels) &&
           !graphics_clip(&canvas, 0) &&
           !graphics_blit(&canvas, (struct graphics_point){255, 182}, &image);
}

/** @brief Change the color of an existing pixel through its logical palette index. */
static int palette_frame(uint16_t mode) {
    uint16_t index = mode == VIDEO_PLANAR ? 6 : 229;
    uint16_t limit = mode == VIDEO_PLANAR ? 16 : 256;
    const struct video_rgb green = {0, 63, 0}, invalid = {0, 64, 0};
    struct video_rgb saved, actual;
    return fill(260, 175, 2, 2, index) == 0 && video_get_palette(index, &saved) == 0 &&
           video_set_palette(limit, &green) < 0 && errno == EINVAL &&
           video_set_palette(index, &invalid) < 0 && errno == EINVAL &&
           video_get_palette(index, 0) < 0 && errno == EFAULT &&
           video_get_palette(index, &actual) == 0 && actual.red == saved.red &&
           actual.green == saved.green && actual.blue == saved.blue &&
           video_set_palette(index, &green) == 0 && video_get_palette(index, &actual) == 0 &&
           actual.red == 0 && actual.green == 63 && actual.blue == 0;
}

/** @brief Draw overlapping transfers with each mix and keep a color key for the framebuffer test.
 */
static int transfer_frame(uint16_t mode) {
    struct graphics_canvas canvas;
    const struct video_transfer invalid = {{0, 0, 12, 2}, 315, 479};
    uint8_t pixels[32];
    struct graphics_image image = {pixels, sizeof pixels, 32, 1, 32, -1};
    const struct video_rect source = {2, 1, 22, 6};
    const struct graphics_point dest[] = {{5, 3}, {1, 0}, {5, 1}, {2, 2}};
    if (!aligned_frame() || !capture_frame(mode) || !curve_frame(mode) ||
        graphics_init(&canvas, mode) || video_transfer(&invalid, VIDEO_COPY) != -1 ||
        errno != EINVAL || video_transfer(0, VIDEO_COPY) != -1 || errno != EFAULT)
        return 0;
    for (int mix = VIDEO_COPY; mix <= VIDEO_XOR; ++mix) {
        graphics_origin(&canvas, (struct graphics_point){16 + 39 * mix, 161});
        for (int y = 0; y < 10; ++y) {
            for (int x = 0; x < 32; ++x)
                pixels[x] = (x * 7 + y * 3) & (mode == VIDEO_PLANAR ? 15 : 63);
            if (graphics_blit(&canvas, (struct graphics_point){0, y}, &image))
                return 0;
        }
        if (graphics_transfer(&canvas, &source, dest[mix], mix))
            return 0;
    }
    for (int x = 0; x < (mode == VIDEO_PLANAR ? 16 : 64); ++x)
        if (fill(16 + x, 174, 1, 1, x))
            return 0;
    return 1;
}

/** @brief Draw expected planar edge cases and wait for the screenshot test. */
static int planar_frame(void) {
    char gate;
    if (video_mode(VIDEO_PLANAR) || !check_owner() || video_fill(0, 3) != -1 || errno != EFAULT ||
        fill(1, 1, -1, 1, 3) != -1 || errno != EINVAL || fill(1, 1, 1, 1, 16) != -1 ||
        errno != EINVAL)
        return 0;
    if (fill(0, 0, 640, 480, 1) || fill(13, 21, 21, 20, 4) || fill(15, 22, 1, 1, 15) ||
        fill(-3, 200, 5, 12, 2) || fill(630, 470, 32000, 32000, 14) ||
        fill(32000, 100, 32000, 20, 15))
        return 0;
    return palette_frame(VIDEO_PLANAR) && transfer_frame(VIDEO_PLANAR) &&
           canvas_frame(VIDEO_PLANAR) && text_frame(VIDEO_PLANAR) && polygon_frame(VIDEO_PLANAR) &&
           write(STDOUT_FILENO, "planar ready\n", 13) == 13 && read(STDIN_FILENO, &gate, 1) == 1;
}

/** @brief Draw a packed frame and wait while the test reads pixels. */
static int indexed_frame(void) {
    char gate;
    struct video_row row = {319, 199, 2};
    if (video_mode(VIDEO_INDEXED) || fill(0, 0, 320, 200, 1) || fill(13, 21, 21, 20, 4) ||
        fill(15, 22, 1, 1, 15) || fill(-3, 150, 5, 12, 2) || fill(310, 190, 32000, 32000, 35))
        return 0;
    if (video_write_row(&row, 0) != -1 || errno != EINVAL)
        return 0;
    row.count = 1;
    if (video_write_row(&row, 0) != -1 || errno != EFAULT)
        return 0;
    return palette_frame(VIDEO_INDEXED) && transfer_frame(VIDEO_INDEXED) &&
           canvas_frame(VIDEO_INDEXED) && text_frame(VIDEO_INDEXED) &&
           polygon_frame(VIDEO_INDEXED) && write(STDOUT_FILENO, "indexed ready\n", 14) == 14 &&
           read(STDIN_FILENO, &gate, 1) == 1;
}

/** @brief Confirm a background process can run while the owner waits for input. */
static int keyboard_worker(int read_end) {
    struct video_key key;
    time_t started, now;
    char ready;
    if (read(read_end, &ready, 1) != 1 || read(STDIN_FILENO, &ready, 1) != -1 || errno != EBUSY ||
        video_read_key(&key) != -1 || errno != EPERM)
        return 1;
    do {
        started = time(0);
    } while (started == (time_t)-1);
    do {
        now = time(0);
    } while (now == (time_t)-1 || now - started < 2);
    return write(STDOUT_FILENO, "worker ran\n", 11) != 11;
}

/** @brief Read an extended key and a printable key from the emulated keyboard. */
static int keyboard_frame(void) {
    struct video_key key;
    struct video_event event;
    struct video_key empty = {123, 45};
    int gate[2], status;
    pid_t child;

    if (video_read_key(&key) != -1 || errno != EPERM || video_wait_event(&event, 1) != -1 ||
        errno != EPERM || video_mode(VIDEO_PLANAR) || video_wait_event(0, 1) != -1 ||
        errno != EFAULT || video_read_key(0) != -1 || errno != EFAULT || video_poll_key(0) != -1 ||
        errno != EFAULT || video_poll_key(&empty) || empty.character != 123 || empty.scan != 45 ||
        pipe(gate))
        return 1;
    child = fork();
    if (child < 0)
        return 1;
    if (child == 0) {
        close(gate[1]);
        _exit(keyboard_worker(gate[0]));
    }
    close(gate[0]);
    if (write(STDOUT_FILENO, "keyboard waiting\n", 17) != 17 || write(gate[1], "x", 1) != 1)
        return 1;
    close(gate[1]);
    if (video_read_key(&key) || key.character != 0 || key.scan != 0x48 ||
        write(STDOUT_FILENO, "arrow received\n", 15) != 15 || video_read_key(&key) ||
        key.character != 'k' || key.scan != 0x25)
        return 1;
    return waitpid(child, &status, 0) != child || status != 0;
}

/** @brief Test explicit restore, exit or successful image replacement. */
int main(int argc, char **argv) {
    char *const text[] = {"/gfx", "text", 0};
    if (fill(0, 0, 1, 1, 0) != -1 || errno != EPERM)
        return 1;
    if (argc == 1)
        return planar_frame() && indexed_frame() ? 0 : 2;
    if (argv[1][0] == 'k')
        return keyboard_frame();
    if (argv[1][0] == 't')
        return 0;
    if (video_mode(VIDEO_PLANAR))
        return 3;
    if (argv[1][0] == 'r')
        return video_mode(VIDEO_RESTORE) || fill(0, 0, 1, 1, 0) != -1;
    execv(text[0], text);
    return 4;
}
