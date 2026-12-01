/**
 * @file task.h
 * @brief Declares kernel worker startup, timed sleep and the hardware tick
 * counter.
 */

#ifndef CUPID16_TASK_H
#define CUPID16_TASK_H

#include <stdint.h>

/**
 * @brief Start a worker on a private near stack.
 *
 * @param[in] entry Near routine in kernel CS. Returning releases its task
 *     slot.
 * @return One if queued, zero for a null entry or a full task table.
 */
uint16_t task_create(void (*entry)(void));

/**
 * @brief Suspend the calling kernel task until its IRQ0 deadline.
 *
 * @param[in] ticks Delay in ticks. Zero returns immediately. Enter with
 *     interrupts enabled.
 */
void task_sleep(uint16_t ticks);

/**
 * @brief Sample the IRQ0 counter with the caller's interrupt flags preserved.
 *
 * @return Tick count modulo 2^32.
 */
uint32_t timer_read(void);

#endif
