#ifndef CUPID16_TASK_H
#define CUPID16_TASK_H

#include <stdint.h>

/* Entries run in kernel space and release their stack slot on return. */
uint16_t task_create(void (*entry)(void));

/* Call from a kernel task with interrupts enabled. Zero returns at once. */
void task_sleep(uint16_t ticks);

uint32_t timer_read(void);

#endif
