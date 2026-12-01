/**
 * @file power.h
 * @brief Dispatches power requests after foreground cleanup.
 */

#ifndef CUPID16_POWER_H
#define CUPID16_POWER_H

#include <stdint.h>

/**
 * @brief Validate a power syscall and end the foreground session.
 *
 * @param[in] first First confirmation word.
 * @param[in] second Second confirmation word.
 * @param[in] action Requested reboot, halt or power-off operation.
 * @return Negative errno on failure. An accepted request exits the caller.
 */
int16_t power_request(uint16_t first, uint16_t second, uint16_t action);

/**
 * @brief Perform any queued power action after the executable is closed.
 *
 * Call with the console stack active and all foreground processes exited.
 */
void power_apply(void);

#endif
