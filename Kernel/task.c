#include "task.h"

#define TASK_SLOTS 4u
#define IDLE_SLOT TASK_SLOTS
#define STACK_WORDS 512u

enum task_state {
    TASK_FREE,
    TASK_READY,
    TASK_SLEEPING,
    TASK_EXITING,
};

struct task {
    uint16_t sp;
    enum task_state state;
    uint32_t wake_tick;
};

static struct task tasks[TASK_SLOTS + 1];
static uint16_t stacks[TASK_SLOTS][STACK_WORDS];
static uint16_t current_slot;

extern uint16_t task_build_frame(uint16_t *top, void (*entry)(void));
extern void task_park(void);
extern void task_idle(void);

/*
 * SYNOPSIS:    Register the boot task and prepare the idle stack.
 * CALLED BY:   Kernel entry, before enabling IRQ0.
 */
void task_init(void)
{
    tasks[0].state = TASK_READY;
    tasks[IDLE_SLOT].sp = task_build_frame(stacks[TASK_SLOTS - 1] + STACK_WORDS,
                                           task_idle);
}

/*
 * SYNOPSIS:    Start a kernel task on a private near stack.
 * PASS:        entry - near routine in the kernel code segment
 * RETURN:      One if queued, zero for a null entry or a full task table.
 * STRATEGY:    Publish the slot after building its initial interrupt frame.
 */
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

/*
 * SYNOPSIS:    Mark the current task asleep until the requested clock tick.
 * PASS:        ticks - number of IRQ0 ticks to wait, interrupts enabled
 * STRATEGY:    Keep the check and halt adjacent to avoid missing a wakeup.
 */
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

/*
 * SYNOPSIS:    Retire the current worker when its entry routine returns.
 * STRATEGY:    Leave the slot occupied until IRQ0 selects another stack.
 */
_Noreturn void task_finish(void)
{
    __asm__ volatile ("cli" : : : "memory");
    tasks[current_slot].state = TASK_EXITING;
    for (;;) {
        task_park();
    }
}

/*
 * SYNOPSIS:    Save the interrupted task and choose the next runnable one.
 * PASS:        sp - saved frame in the kernel stack segment
 *              interrupts disabled
 * RETURN:      Offset of the frame to restore.
 * STRATEGY:    Visit tasks in slot order after the current task. Use the
 *              idle stack when every runnable slot is empty or asleep.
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

        /* Delays fit in one word, so subtraction also works across wrap. */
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
