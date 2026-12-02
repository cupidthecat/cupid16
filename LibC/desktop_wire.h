/**
 * @file desktop_wire.h
 * @brief Fixed request framing shared by the desktop and its C API.
 */
#ifndef CUPID16_DESKTOP_WIRE_H
#define CUPID16_DESKTOP_WIRE_H

#include <desktop.h>

/** @brief Requests sent on the child's output pipe. */
enum desk_request { DESK_OPEN = 1, DESK_PRESENT, DESK_CLOSE, DESK_NEXT };

/** @brief Request header followed by exactly bytes payload bytes. */
struct desk_packet {
    uint16_t operation;      ///< Request type.
    desktop_window_t window; ///< Handle for a present or close request, otherwise zero.
    uint16_t bytes;          ///< Payload length.
};

/** @brief One server reply. A complete reply fits in a pipe's atomic write. */
struct desk_reply {
    int16_t result;             ///< Nonnegative result or negated errno.
    struct desktop_event event; ///< Event for DESK_NEXT, otherwise zero.
};

#endif
