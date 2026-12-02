/**
 * @file desktop.c
 * @brief Send window requests and receive their replies over the desktop connection.
 */
#include "desktop_wire.h"

#include <errno.h>
#include <unistd.h>

/**
 * @brief Send a complete range to the desktop's request pipe.
 * @param[in] data Bytes to send.
 * @param[in] length Number of bytes to send.
 * @return Zero on success or -1 with errno set.
 */
static int send(const void *data, unsigned length) {
    const char *at = data;
    while (length) {
        int count = write(STDOUT_FILENO, at, length);
        if (count <= 0) {
            if (!count)
                errno = EPIPE;
            return -1;
        }
        at += count;
        length -= count;
    }
    return 0;
}

/**
 * @brief Send a request and wait for exactly one reply.
 * @param[in] operation Request type.
 * @param[in] window Target handle, or zero for connection requests.
 * @param[in] payload Optional request body.
 * @param[in] bytes Length of the body.
 * @param[out] output Optional event receiver.
 * @return The server result, or -1 with errno set.
 */
static int request(unsigned operation, desktop_window_t window, const void *payload, unsigned bytes,
                   struct desktop_event *output) {
    const struct desk_packet head = {operation, window, bytes};
    struct desk_reply reply;
    if (send(&head, sizeof head) < 0 || send(payload, bytes) < 0)
        return -1;
    unsigned received = 0;
    while (received < sizeof reply) {
        int count = read(STDIN_FILENO, (char *)&reply + received, sizeof reply - received);
        if (count <= 0) {
            if (!count)
                errno = EPIPE;
            return -1;
        }
        received += count;
    }
    if (reply.result < 0) {
        errno = -reply.result;
        return -1;
    }
    if (output)
        *output = reply.event;
    return reply.result;
}

int desktop_open(const struct desktop_window_spec *spec) {
    return request(DESK_OPEN, 0, spec, sizeof *spec, 0);
}

int desktop_present(desktop_window_t window, const struct desktop_frame *frame) {
    return request(DESK_PRESENT, window, frame, sizeof *frame, 0);
}

int desktop_close(desktop_window_t window) {
    return request(DESK_CLOSE, window, 0, 0, 0);
}

int desktop_next_event(struct desktop_event *event) {
    return request(DESK_NEXT, 0, 0, 0, event);
}
