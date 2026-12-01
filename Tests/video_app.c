/**
 * @file video_app.c
 * @brief Exercise the native drawing service with inspectable framebuffer edges.
 */
#include <errno.h>
#include <sys/video.h>
#include <sys/wait.h>
#include <unistd.h>

/** @brief Draw one test rectangle through its normal native call. */
static int fill(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
    struct video_rect area = {x, y, w, h};
    return video_fill(&area, color);
}

/** @brief Verify a child cannot switch or draw on the parent's display. */
static int check_owner(void) {
    int status;
    pid_t child = fork();
    if (child < 0)
        return 0;
    if (child == 0)
        _exit(!(video_mode(VIDEO_INDEXED) < 0 && errno == EBUSY && fill(0, 0, 1, 1, 0) < 0 &&
                errno == EPERM));
    return waitpid(child, &status, 0) == child && status == 0;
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
    return write(STDOUT_FILENO, "planar ready\n", 13) == 13 && read(STDIN_FILENO, &gate, 1) == 1;
}

/** @brief Draw a packed frame and wait while the test reads pixels. */
static int indexed_frame(void) {
    char gate;
    if (video_mode(VIDEO_INDEXED) || fill(0, 0, 320, 200, 1) || fill(13, 21, 21, 20, 4) ||
        fill(15, 22, 1, 1, 15) || fill(-3, 150, 5, 12, 2) || fill(310, 190, 32000, 32000, 35))
        return 0;
    return write(STDOUT_FILENO, "indexed ready\n", 14) == 14 && read(STDIN_FILENO, &gate, 1) == 1;
}

/** @brief Test explicit restore, exit or successful image replacement. */
int main(int argc, char **argv) {
    char *const text[] = {"/gfx", "text", 0};
    if (fill(0, 0, 1, 1, 0) != -1 || errno != EPERM)
        return 1;
    if (argc == 1)
        return planar_frame() && indexed_frame() ? 0 : 2;
    if (argv[1][0] == 't')
        return 0;
    if (video_mode(VIDEO_PLANAR))
        return 3;
    if (argv[1][0] == 'r')
        return video_mode(VIDEO_RESTORE) || fill(0, 0, 1, 1, 0) != -1;
    execv(text[0], text);
    return 4;
}
