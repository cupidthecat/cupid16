/**
 * @file window_fault.c
 * @brief Exercise window request rejection and intentional application failure.
 */
#include <desktop.h>
#include <errno.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/**
 * @brief Present a short marker for the guest's current test phase.
 * @param[in] window Open test window.
 * @param[in] marker Printable marker for the VGA test.
 * @return Zero or -1 with errno set.
 */
static int paint(desktop_window_t window, const char *marker) {
    struct desktop_frame frame = {.background = 15, .count = 1, .chars = strlen(marker)};
    frame.draw[0] = (struct desktop_draw){12, 12, 0, 0, DESKTOP_LABEL, 0, 0, frame.chars};
    memcpy(frame.text, marker, frame.chars);
    return desktop_present(window, &frame);
}

/** @brief Open a probe and wait for either an abrupt exit or an unresponsive loop. */
int main(void) {
    struct desktop_window_spec spec = {0, 242, 148, "Window Probe"};
    int handle = desktop_open(&spec);
    if (handle < 0)
        return 1;
    spec.owner = handle - 1;
    if (desktop_open(&spec) >= 0 || errno != EINVAL)
        return 2;
    const struct desktop_frame invalid = {.background = 16};
    const struct desktop_frame valid = {.background = 0};
    if (desktop_present(handle, &invalid) >= 0 || errno != EINVAL ||
        desktop_present(handle - 1, &valid) >= 0 || errno != EINVAL ||
        terminate_child(getppid()) >= 0 || errno != ECHILD || paint(handle, "Probe ready") < 0)
        return 3;
    struct desktop_event event;
    while (desktop_next_event(&event) == 0) {
        if (event.type == DESKTOP_CLOSED)
            return 0;
        if (event.type != DESKTOP_KEY)
            continue;
        if (event.a == 'x')
            _exit(9);
        if (event.a == 's') {
            if (paint(handle, "Probe stopped reading") < 0)
                return 4;
            for (;;)
                getpid();
        }
    }
    return 0;
}
