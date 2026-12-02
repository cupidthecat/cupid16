/**
 * @file window_fault.c
 * @brief Exercise window request rejection and intentional application failure.
 */
#include "../LibC/desktop_wire.h"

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

/**
 * @brief Submit a marker using the original window SDK's wire layout.
 * @param[in] window Open probe window.
 * @return Nonzero when the original frame is accepted.
 */
static int paint_legacy(desktop_window_t window) {
    struct {
        uint8_t background, count, chars, reserved;
        struct desktop_draw draws[8];
        char text[96];
    } frame = {15, 1, 11, 0, {{12, 12, 0, 0, DESKTOP_LABEL, 0, 0, 11}}, "Probe ready"};
    const struct desk_packet packet = {DESK_PRESENT, window, 196};
    if (sizeof frame != packet.bytes ||
        write(STDOUT_FILENO, &packet, sizeof packet) != sizeof packet ||
        write(STDOUT_FILENO, &frame, sizeof frame) != sizeof frame)
        return 0;
    struct desk_reply reply;
    unsigned received = 0;
    while (received < sizeof reply) {
        int size = read(STDIN_FILENO, (char *)&reply + received, sizeof reply - received);
        if (size <= 0)
            return 0;
        received += size;
    }
    return reply.result == 0;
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
        terminate_child(getppid()) >= 0 || errno != ECHILD || !paint_legacy(handle))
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
