/**
 * @file Tests/task.c
 * @brief Checks preemption, sleeping workers and reuse of kernel stacks.
 */

#include "task.h"

/**
 * @brief Check register and stack restoration across a timer-driven task
 * switch.
 *
 * @return One for an intact frame, zero on mismatch or timeout.
 */
extern uint16_t task_frame_probe(void);
/**
 * @brief Flag set while the assembly register probe awaits preemption.
 */
extern volatile uint16_t task_probe_active;
/**
 * @brief Acknowledgment from the peer that the scheduler switched stacks.
 */
extern volatile uint16_t task_probe_peer;

/**
 * @brief Completion marker for the first worker.
 */
static volatile uint16_t first_done;
/**
 * @brief Completion marker for the second worker.
 */
static volatile uint16_t second_done;
/**
 * @brief Flag allowing held workers to complete.
 */
static volatile uint16_t release_workers;
/**
 * @brief Count of held workers that have completed.
 */
static volatile uint16_t workers_done;

/**
 * @brief Verify register and stack contents across preemption and a timed
 * sleep.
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

/**
 * @brief Signal the frame probe from a second scheduled stack.
 */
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

/**
 * @brief Hold a worker slot until the test releases the group.
 */
static void held_worker(void)
{
    while (release_workers == 0) {
        task_sleep(1);
    }
    // Prevent preemption between reading and incrementing the shared count.
    __asm__ volatile ("cli" : : : "memory");
    ++workers_done;
    __asm__ volatile ("sti" : : : "memory");
}

/**
 * @brief Exercise preemption, tick deadlines and reuse of worker stacks.
 *
 * @return Zero on success or the number of the failed check.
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

    // Give workers that have recorded completion time to return and exit.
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
