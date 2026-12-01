#include "task.h"

extern uint16_t task_frame_probe(void);
extern volatile uint16_t task_probe_active;
extern volatile uint16_t task_probe_peer;

static volatile uint16_t first_done;
static volatile uint16_t second_done;
static volatile uint16_t release_workers;
static volatile uint16_t workers_done;

/*
 * SYNOPSIS:    Run until IRQ0 gives the other worker a turn.
 * STRATEGY:    Keep a value on this stack across preemption and timed sleep.
 */
static void first_worker(void)
{
    volatile uint16_t stack_value = 0x147a;
    uint32_t start;

    if (task_frame_probe() && stack_value == 0x147a) {
        start = timer_read();
        task_sleep(4);
        first_done = stack_value == 0x147a && timer_read() - start >= 4;
    }
}

static void second_worker(void)
{
    uint32_t start = timer_read();

    while (task_probe_active == 0 && timer_read() - start < 20) {
        task_sleep(1);
    }
    task_probe_peer = task_probe_active;
    task_sleep(2);
    second_done = 1;
}

static void held_worker(void)
{
    while (release_workers == 0) {
        task_sleep(1);
    }
    /* Serialize the count without involving BIOS services. */
    __asm__ volatile ("cli" : : : "memory");
    ++workers_done;
    __asm__ volatile ("sti" : : : "memory");
}

/*
 * SYNOPSIS:    Check preemption, idle wakeup, and reuse of exited task slots.
 * RETURN:      Zero for success, or the failing check number.
 */
uint16_t task_test(void)
{
    uint16_t full;
    uint32_t start;

    task_probe_active = task_probe_peer = first_done = second_done = 0;
    if (task_create(0) || !task_create(first_worker) || !task_create(second_worker)) {
        return 1;
    }
    start = timer_read();
    while (first_done == 0 && timer_read() - start < 24) {
        task_sleep(1);
    }
    if (first_done == 0 || second_done == 0) {
        return 2;
    }

    /* Give workers that have recorded completion time to return and exit. */
    task_sleep(8);
    release_workers = workers_done = 0;
    full = task_create(held_worker) && task_create(held_worker) &&
           task_create(held_worker) && !task_create(held_worker);
    release_workers = 1;
    start = timer_read();
    while (workers_done < 3 && timer_read() - start < 24) {
        task_sleep(1);
    }
    if (!full || workers_done != 3) {
        return 3;
    }
    task_sleep(8);
    return 0;
}
