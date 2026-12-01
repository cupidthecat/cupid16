/**
 * @file Kernel/task.c
 * @brief Schedules kernel tasks using timer ticks and saved real-mode stacks.
 */

#include "task.h"

/**
 * @brief Number of kernel task slots apart from the idle slot.
 */
#define TASK_SLOTS 4u
/**
 * @brief Scheduler slot reserved for the idle context.
 */
#define IDLE_SLOT TASK_SLOTS
/**
 * @brief Number of 16-bit words reserved for each task stack.
 */
#define STACK_WORDS 512u

/**
 * @brief Lifecycle of a kernel task stack.
 */
enum task_state {
    TASK_FREE,     ///< Task slot available.
    TASK_READY,    ///< Eligible for dispatch.
    TASK_SLEEPING, ///< Waiting for the wake tick.
    TASK_EXITING,  ///< Returning from its entry function.
};

/**
 * @brief Saved state for a schedulable kernel stack.
 */
struct task {
    uint16_t sp;           ///< Stack offset of the saved interrupt frame.
    enum task_state state; ///< Current scheduling state.
    uint32_t wake_tick;    ///< Timer value at which a sleeping task becomes ready.
};

/**
 * @brief Kernel task records with a separate idle slot.
 */
static struct task tasks[TASK_SLOTS + 1];
/**
 * @brief Stacks for kernel workers and the idle context.
 */
static uint16_t stacks[TASK_SLOTS][STACK_WORDS];
/**
 * @brief Task whose saved stack is currently selected.
 */
static uint16_t current_slot;

/**
 * @brief Build an initial interrupt frame on the task's kernel stack.
 *
 * @param[out] top Exclusive top of the writable stack in SS.
 * @param[in] entry Near entry function for the task.
 * @return Stack pointer from which the entry frame can be restored.
 */
extern uint16_t task_build_frame(uint16_t *top, void (*entry)(void));
/**
 * @brief Sleep with interrupts enabled and return with interrupts disabled.
 */
extern void task_park(void);
/**
 * @brief Wait for interrupts when the scheduler has no ready worker.
 */
extern void task_idle(void);

/**
 * @brief Register the boot task and prepare the idle frame before IRQ0 is
 * enabled.
 */
void task_init(void)
{
    tasks[0].state = TASK_READY;
    tasks[IDLE_SLOT].sp = task_build_frame(stacks[TASK_SLOTS - 1] + STACK_WORDS,
                                           task_idle);
}

uint16_t task_create(void (*entry)(void))
{
    uint16_t flags;
    uint16_t slot;

    if (entry == 0) {
        return 0;
    }
    __asm__ volatile ("pushf; cli; pop %0" : "=r" (flags) : : "memory");
    for (slot = 1; slot < TASK_SLOTS; ++slot) {
        if (tasks[slot].state == TASK_FREE) {
            tasks[slot].sp = task_build_frame(stacks[slot - 1] + STACK_WORDS, entry);
            tasks[slot].state = TASK_READY;
            break;
        }
    }
    __asm__ volatile ("push %0; popf" : : "r" (flags) : "memory", "cc");
    return slot != TASK_SLOTS;
}

void task_sleep(uint16_t ticks)
{
    struct task *task;

    if (ticks == 0) {
        return;
    }
    __asm__ volatile ("cli" : : : "memory");
    task = &tasks[current_slot];
    task->wake_tick = timer_read() + ticks;
    task->state = TASK_SLEEPING;
    do {
        task_park();
    } while (task->state == TASK_SLEEPING);
    __asm__ volatile ("sti" : : : "memory");
}

/**
 * @brief Retire the returning worker after IRQ0 switches away from its stack.
 */
_Noreturn void task_finish(void)
{
    __asm__ volatile ("cli" : : : "memory");
    tasks[current_slot].state = TASK_EXITING;
    for (;;) {
        task_park();
    }
}

/**
 * @brief Choose a runnable stack after saving the interrupted kernel task.
 *
 * @param[in] sp Saved frame offset in kernel SS. IRQ0 calls with interrupts
 *     disabled.
 * @return Offset of the frame to restore, including the idle frame when all
 *     workers are blocked.
 */
uint16_t task_dispatch(uint16_t sp)
{
    uint32_t now = timer_read();
    uint16_t previous = current_slot;
    uint16_t slot = previous;
    uint16_t remaining;

    tasks[previous].sp = sp;
    if (tasks[previous].state == TASK_EXITING) {
        tasks[previous].state = TASK_FREE;
    }
    for (remaining = TASK_SLOTS; remaining != 0; --remaining) {
        struct task *task;

        if (++slot >= TASK_SLOTS) {
            slot = 0;
        }
        task = &tasks[slot];

        // Delays fit in one word, so subtraction also works across wrap.
        if (task->state == TASK_SLEEPING && now - task->wake_tick < UINT32_C(0x80000000)) {
            task->state = TASK_READY;
        }
        if (task->state == TASK_READY) {
            current_slot = slot;
            return task->sp;
        }
    }
    current_slot = IDLE_SLOT;
    return tasks[IDLE_SLOT].sp;
}
