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
 * An accepted request queues the action and exits the caller.
 *
 * @param[in] first First confirmation word.
 * @param[in] second Second confirmation word.
 * @param[in] action Requested reboot, halt or power-off operation.
 * @retval -EINVAL The confirmation words or action are invalid.
 * @retval -EPERM The caller must be the foreground session leader.
 * @retval -EBUSY Another foreground process is still live.
 */
int16_t power_request(uint16_t first, uint16_t second, uint16_t action);

/**
 * @brief Perform any queued power action after the executable is closed.
 *
 * @pre The executable and foreground processes have been released, the
 *     console stack is active, and interrupts are enabled.
 */
void power_apply(void);

#endif
