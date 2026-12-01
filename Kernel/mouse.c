/**
 * @file mouse.c
 * @brief Bring up the serial pointing device without delaying keyboard input.
 */
#include "mouse.h"
#include "task.h"

/** @brief Claim a conventional COM2 UART, returning one if it was found. */
extern uint16_t serial_mouse_open(void);
/** @brief Turn on the modem control lines after the reset interval. */
extern void serial_mouse_power(void);
/** @brief Return the UART and interrupt line to their previous owner. */
extern void serial_mouse_close(void);
/** @brief Read a UART byte, -1 for empty or -2 after losing input. */
extern int16_t serial_mouse_byte(void);

/** @brief Progress through a display session's serial mouse startup. */
enum mouse_state {
    MOUSE_CLOSED,
    MOUSE_ABSENT,
    MOUSE_RESET,
    MOUSE_IDENTIFY,
    MOUSE_READY,
};

/** @brief Serial mouse attachment and packet state for the active display. */
static enum mouse_state state;
static uint16_t since;
static struct mouse_packet packet;

void mouse_begin(void) {
    if (state != MOUSE_CLOSED)
        return;
    if (!serial_mouse_open()) {
        state = MOUSE_ABSENT;
    } else {
        since = (uint16_t)timer_read();
        state = MOUSE_RESET;
    }
}

void mouse_end(void) {
    if (state >= MOUSE_RESET)
        serial_mouse_close();
    state = MOUSE_CLOSED;
    packet.count = 0;
}

/** @brief Drop hardware identification bytes before accepting motion packets. */
static int settle(void) {
    uint16_t now;
    if (state < MOUSE_RESET)
        return 0;
    if (state == MOUSE_READY)
        return 1;
    now = (uint16_t)timer_read();
    if ((uint16_t)(now - since) < 3)
        return 0;
    while (serial_mouse_byte() != -1) {
    }
    if (state == MOUSE_RESET) {
        serial_mouse_power();
        since = now;
        state = MOUSE_IDENTIFY;
        return 0;
    }
    state = MOUSE_READY;
    return 1;
}

int mouse_poll(struct video_pointer *pointer) {
    int16_t byte;
    if (!settle())
        return 0;
    while ((byte = serial_mouse_byte()) != -1) {
        if (byte < 0) {
            // A release may have been lost. End any drag before resynchronizing.
            packet.count = 0;
            *pointer = (struct video_pointer){0};
            return 1;
        }
        if (mouse_decode(&packet, byte, pointer))
            return 1;
    }
    return 0;
}
