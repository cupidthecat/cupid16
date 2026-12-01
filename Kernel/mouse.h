/**
 * @file mouse.h
 * @brief Serial pointer lifetime and event polling for the display owner.
 */
#ifndef CUPID16_MOUSE_H
#define CUPID16_MOUSE_H

#include "mouse_packet.h"

/** @brief Claim and begin waking the serial pointer once per display session. */
void mouse_begin(void);
/** @brief Restore the serial port and discard the previous session's events. */
void mouse_end(void);
/**
 * @brief Consume the next complete report if one has arrived.
 * @param[out] pointer Movement and button levels.
 * @return One for a report or zero when none is ready.
 */
int mouse_poll(struct video_pointer *pointer);

#endif
