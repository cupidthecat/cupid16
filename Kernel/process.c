/**
 * @file Kernel/process.c
 * @brief Schedules foreground processes and manages their images and descriptors.
 */
#include "process.h"
#include "../LibC/include/errno.h"
#include "Events/timers.h"
#include "Input/Mouse/mouse.h"
#include "Resources/cache.h"
#include "arena.h"
#include "rtc.h"
#include "syscall.h"
#include "task.h"
#include <stddef.h>

_Static_assert(sizeof(struct video_event) == 10, "Native display event size");
_Static_assert(sizeof(struct timer_event) == 8, "Native timer event size");

/**
 * @brief Return immediately when no child has an exit status ready.
 */
#define WNOHANG 1u

/**
 * @brief Lifecycle of a foreground process slot.
 */
enum process_state {
    PROCESS_FREE,       ///< Slot available for reuse.
    PROCESS_READY,      ///< Eligible to resume.
    PROCESS_WAITING,    ///< Blocked waiting for a child.
    PROCESS_PIPE_WAIT,  ///< Blocked on pipe I/O.
    PROCESS_INPUT_WAIT, ///< Blocked waiting for display input.
    PROCESS_TIMER_WAIT, ///< Blocked waiting for an owned timer.
    PROCESS_ZOMBIE      ///< Exited with a wait status to collect.
};

/**
 * @brief Real-mode register frame shared with the IRQ0 and INT 80h entry code.
 */
struct app_frame {
    uint16_t di,  ///< Saved DI.
    si,       ///< Saved SI.
    bp,       ///< Saved BP.
    pusha_sp, ///< Stack pointer saved by PUSHA, skipped by POPA.
    bx,       ///< Saved BX.
    dx,       ///< Saved DX.
    cx,       ///< Saved CX.
    ax,       ///< Saved AX, also the syscall result.
    es,       ///< Saved extra segment.
    ds,       ///< Saved data segment.
    ip,       ///< Offset restored by IRET.
    cs,       ///< Code segment restored by IRET.
    flags;    ///< FLAGS restored by IRET.
};

_Static_assert(sizeof(struct app_frame) == 26, "Real-mode interrupt frame size");

/**
 * @brief Foreground process image, saved frame and pending operations.
 */
struct process {
    struct exec_image image;    ///< Loaded segments and startup bounds.
    struct syscall_state calls; ///< Private descriptor and memory state.
    struct pipe_io pipe_io;     ///< Transfer to retry when a pipe becomes ready.
    struct timer_queue timers;  ///< Timers and events private to this image.
    enum process_state state;   ///< Scheduling or wait state.
    uint16_t frame;             ///< Saved stack offset within the data segment.
    int16_t pid;                ///< Positive process identifier.
    int16_t parent;             ///< Parent process identifier.
    int16_t wait_pid;           ///< Child selector for a blocked wait.
    uint16_t wait_status;       ///< Near result offset for blocked waits.
    uint16_t exit_status;       ///< Encoded status retained after exit.
    uint8_t prefer_timer;       ///< Give a timer the next chance after a display event.
};

/**
 * @brief Write status or saved register words into an application segment.
 *
 * @param[in] segment Destination segment address.
 * @param[in] offset Destination byte offset.
 * @param[in] data Kernel source buffer.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
/**
 * @brief Read saved register words from an application frame.
 *
 * @param[out] data Kernel destination buffer.
 * @param[in] segment Source segment.
 * @param[in] offset Source byte offset.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
/**
 * @brief Copy segment bytes when constructing a forked process.
 *
 * @param[in] destination Destination segment.
 * @param[in] destination_offset Destination byte offset.
 * @param[in] source Source segment.
 * @param[in] source_offset Source byte offset.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_between(uint16_t destination, uint16_t destination_offset,
                              uint16_t source, uint16_t source_offset, uint16_t count);
/**
 * @brief Save the console context and enter the initial application.
 *
 * @return Foreground group's exit status when control returns to the console.
 */
extern uint16_t exec_enter(void);
/**
 * @brief Restore the selected application's saved interrupt frame.
 */
extern _Noreturn void exec_resume(void);
/**
 * @brief Resume the console call that entered the foreground group.
 *
 * @param[in] status Exit status returned to the console.
 */
extern _Noreturn void exec_leave(uint16_t status);

/**
 * @brief Consume a queued BIOS key without blocking.
 * @param[out] key Character and scan code packed into one word.
 * @return One for a key, zero for no key.
 */
extern uint16_t bios_keyboard_poll(uint16_t *key);

// Assembly reads these only with interrupts disabled when restoring a frame.
uint16_t process_segment, ///< Stack and data segment of the selected application.
         process_code,         ///< Near code segment accepted on IRQ or syscall entry.
         process_frame;        ///< Stack offset of the frame to restore.
/**
 * @brief Far CS accepted by IRQ0 and INT 80h, or zero for a near image.
 */
uint16_t process_far_code;

/**
 * @brief Foreground process slots, including uncollected exits.
 */
static struct process processes[PROCESS_LIMIT];
/**
 * @brief Slot whose saved frame is active.
 */
static unsigned current;
/**
 * @brief Most recently issued process ID.
 */
static uint16_t last_pid;
/**
 * @brief Foreground group leader's reserved process ID.
 */
static int16_t root_pid;
/**
 * @brief Exit status returned to the console after the group finishes.
 */
static uint16_t root_status;
/** @brief Display owner waiting for an input event, or null. */
static struct process *input_waiter;
/** @brief Nonzero when the blocked call also accepts pointer events. */
static uint16_t input_mixed;
/** @brief Tick at the start of a timed display wait and its duration. */
static uint32_t input_started;
static uint16_t input_timeout;
/** @brief Latest uptime tick used to sample pending appointments. */
static uint32_t rtc_checked;
/** @brief Nonzero while any process has an appointment awaiting the RTC. */
static uint8_t rtc_pending;

/** @brief Wake the blocked display owner when an event arrives. */
static void service_input(void);
static void service_timers(void);

/**
 * @brief Test whether a slot still owns a running or blocked application.
 *
 * @param[in] process Process slot to inspect.
 * @return Nonzero for a live process.
 */
static int is_live(const struct process *process)
{
    return process->state != PROCESS_FREE && process->state != PROCESS_ZOMBIE;
}

int process_uses_directory(uint16_t volume, vfs_ino_t inode) {
    unsigned slot;

    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        const struct mount_location cwd = processes[slot].calls.cwd;
        if (is_live(&processes[slot]) && cwd.volume == volume && (!inode || cwd.inode == inode)) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Find a process in the foreground table by its identifier.
 *
 * @param[in] pid Process identifier.
 * @return Borrowed slot, or null if no process has that PID.
 */
static struct process *find_process(int16_t pid)
{
    unsigned slot;

    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        if (processes[slot].state != PROCESS_FREE && processes[slot].pid == pid) {
            return &processes[slot];
        }
    }
    return 0;
}

/**
 * @brief Allocate a positive PID outside the occupied slots and reserved group
 * ID.
 *
 * @return Available PID.
 */
static int16_t next_pid(void)
{
    do {
        if (++last_pid > INT16_MAX) {
            last_pid = 1;
        }
    } while ((int16_t)last_pid == root_pid || find_process((int16_t)last_pid) != 0);
    return (int16_t)last_pid;
}

/**
 * @brief Publish the segments and saved frame for the assembly return path.
 *
 * @param[in] slot Index of the process about to resume.
 */
static void select_process(unsigned slot) {
    struct process *next = &processes[slot];

    current = slot;
    process_segment = next->image.data_segment;
    process_code = next->image.code_segment;
    process_far_code = next->image.far_segment;
    process_frame = next->frame;
    syscall_active = &next->calls;
}

/**
 * @brief Select the next ready slot, including the current slot after a full
 * round.
 *
 * @return One when a ready process is selected, zero when none can run.
 */
static int select_next(void)
{
    unsigned count;
    unsigned slot = current;

    for (count = 0; count < PROCESS_LIMIT; ++count) {
        slot = (slot + 1u) % PROCESS_LIMIT;
        if (processes[slot].state == PROCESS_READY) {
            select_process(slot);
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Leave for the console only when no live application remains.
 */
static _Noreturn void resume_processes(void)
{
    unsigned slot;

    for (;;) {
        service_timers();
        service_input();
        if (select_next()) {
            exec_resume();
        }
        for (slot = 0; slot < PROCESS_LIMIT && !is_live(&processes[slot]); ++slot) {
        }
        if (slot == PROCESS_LIMIT) {
            syscall_active = 0;
            exec_leave(root_status);
        }
        // A blocked group stays parked until one of its operations can finish.
        __asm__ volatile ("hlt" : : : "memory");
    }
}

/**
 * @brief Build a fresh entry frame at the bottom of the initial stack.
 *
 * @param[in,out] process Process receiving the image and initial frame.
 * @param[in] image Prepared executable with its initial stack.
 */
static void install_image(struct process *process, const struct exec_image *image)
{
    struct app_frame frame = {0};

    process->image = *image;
    frame.ds = image->data_segment;
    frame.es = image->data_segment;
    frame.cs = image->code_segment;
    frame.ip = image->entry;
    frame.dx = image->stack_hint;
    frame.flags = 0x0202;
    process->frame = image->stack - sizeof frame;
    exec_copy_to(image->data_segment, process->frame, &frame, sizeof frame);
    syscall_set_memory(image->data_segment, image->extent, image->data_end,
                       image->stack - image->stack_hint);
}

/**
 * @brief Release private data and free shared text when its last owner exits or
 * execs.
 *
 * @param[in] process Process giving up its current image.
 */
static void release_image(struct process *process) {
    unsigned slot;
    struct process *other;
    uint16_t text = process->image.code_segment;

    resource_release_owner(&process->calls);
    timer_queue_clear(&process->timers);
    process->prefer_timer = 0;
    arena_release(&kernel_arena, process->image.data_segment, EXEC_OWNER);
    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        other = &processes[slot];
        if (other != process && other->image.code_segment == text && is_live(other)) {
            return;
        }
    }
    if (process->image.far_segment != 0) {
        arena_release(&kernel_arena, process->image.far_segment, EXEC_OWNER);
    }
    arena_release(&kernel_arena, text, EXEC_OWNER);
}

uint16_t process_run(struct vfs_table *table, const struct exec_image *image, uint8_t *scratch,
                     uint16_t safe) {
    struct process *root = &processes[0];
    uint16_t status;

    *root = (struct process){0};
    root->pid = next_pid();
    root_pid = root->pid;
    root->state = PROCESS_READY;
    syscall_active = &root->calls;
    syscall_begin(table, scratch, safe);
    install_image(root, image);
    select_process(0);
    status = exec_enter();
    syscall_end();
    return status;
}

void process_tick(uint16_t frame)
{
    processes[current].frame = frame;
    service_timers();
    service_input();
    select_next();
}

int16_t process_fork(uint16_t offset)
{
    const struct process *parent = &processes[current];
    struct process *child = 0;
    struct app_frame frame;
    uint16_t old_data = parent->image.data_segment;
    uint16_t data;
    unsigned slot;

    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        if (processes[slot].state == PROCESS_FREE) {
            child = &processes[slot];
            break;
        }
    }
    if (child == 0) {
        return -EAGAIN;
    }
    data = arena_alloc(&kernel_arena, parent->image.extent / 16u, EXEC_OWNER);
    if (data == 0) {
        resource_reclaim();
        data = arena_alloc(&kernel_arena, parent->image.extent / 16u, EXEC_OWNER);
    }
    if (data == 0) {
        return -ENOMEM;
    }
    exec_copy_between(data, 0, old_data, 0, parent->image.extent);
    exec_copy_from(&frame, data, offset, sizeof frame);
    frame.ax = 0;
    if (frame.ds == old_data) {
        frame.ds = data;
    }
    if (frame.es == old_data) {
        frame.es = data;
    }
    exec_copy_to(data, offset, &frame, sizeof frame);

    child->image = parent->image;
    child->image.data_segment = data;
    child->frame = offset;
    child->pid = next_pid();
    child->parent = parent->pid;
    syscall_clone(&child->calls, data);
    child->state = PROCESS_READY;
    return child->pid;
}

int16_t process_id(uint16_t *parent)
{
    *parent = (uint16_t)processes[current].parent;
    return processes[current].pid;
}

int16_t process_power_status(void) {
    unsigned slot;

    if (processes[current].pid != root_pid) {
        return -EPERM;
    }
    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        if (slot != current && is_live(&processes[slot])) {
            return -EBUSY;
        }
    }
    return 0;
}

/**
 * @brief Apply waitpid's child and foreground-group selectors.
 *
 * @param[in] wanted Requested PID, -1, zero, or the negative foreground group
 *     ID.
 * @param[in] pid Candidate child PID.
 * @return Nonzero when the candidate child matches.
 */
static int matches(int16_t wanted, int16_t pid)
{
    // All processes started by one console command share its group.
    return wanted == -1 || wanted == pid || wanted == 0 || wanted == -root_pid;
}

/**
 * @brief Return exit status and release the child's process slot.
 *
 * @param[in,out] parent Process collecting the exit status.
 * @param[in,out] child Child whose exit is being collected.
 * @param[in] status Near offset for the status word in parent data, or zero to
 *     discard.
 * @return PID of the child whose slot was released.
 */
static int16_t reap(struct process *parent, struct process *child, uint16_t status)
{
    if (status != 0) {
        exec_copy_to(parent->image.data_segment, status, &child->exit_status, sizeof child->exit_status);
    }
    child->state = PROCESS_FREE;
    return child->pid;
}

int16_t process_wait(int16_t pid, uint16_t status, uint16_t options, uint16_t frame)
{
    struct process *parent = &processes[current];
    struct process *child;
    unsigned slot;
    int has_child = 0;

    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        child = &processes[slot];
        if (child->state != PROCESS_FREE && child->parent == parent->pid && matches(pid, child->pid)) {
            if (child->state == PROCESS_ZOMBIE) {
                return reap(parent, child, status);
            }
            has_child = 1;
        }
    }
    if (!has_child) {
        return -ECHILD;
    }
    if (options & WNOHANG) {
        return 0;
    }
    parent->frame = frame;
    parent->wait_pid = pid;
    parent->wait_status = status;
    parent->state = PROCESS_WAITING;
    resume_processes();
}

/**
 * @brief Write the saved syscall result before returning a process to the run
 * queue.
 *
 * @param[in,out] process Blocked process returning to the ready queue.
 * @param[in] result Signed value for the saved AX.
 */
static void finish_syscall(struct process *process, int16_t result)
{
    exec_copy_to(process->image.data_segment, process->frame + offsetof(struct app_frame, ax),
                 &result, sizeof result);
    process->state = PROCESS_READY;
}

/**
 * @brief Copy one queued timer event into its owner's waiting buffer.
 * @param[in,out] process Timer owner.
 * @param[in] offset Validated near destination.
 * @return One for delivery, zero when no event is ready.
 */
static int deliver_timer(struct process *process, uint16_t offset) {
    struct timer_event event;
    if (!timer_queue_read(&process->timers, &event))
        return 0;
    exec_copy_to(process->image.data_segment, offset, &event, sizeof event);
    return 1;
}

/**
 * @brief Advance deadlines and wake processes blocked on timer events.
 *
 * The scheduler calls this while dispatching a user frame or waiting in the
 * kernel. All appointments share one RTC sample at most once per 18 ticks.
 */
static void service_timers(void) {
    uint32_t now = timer_read();
    int32_t wall;
    const int32_t *sample = 0;
    if (rtc_pending && now - rtc_checked >= 18u) {
        rtc_checked = now;
        if (!rtc_time(&wall))
            sample = &wall;
    }
    rtc_pending = 0;
    for (unsigned i = 0; i < PROCESS_LIMIT; ++i) {
        struct process *process = &processes[i];
        rtc_pending |= timer_queue_advance(&process->timers, now, sample);
        if (process->state == PROCESS_TIMER_WAIT && deliver_timer(process, process->wait_status))
            finish_syscall(process, 1);
    }
}

int16_t process_timer_start(uint16_t delay, uint16_t interval) {
    return timer_queue_start(&processes[current].timers, timer_read(), delay, interval);
}

int16_t process_timer_at(int32_t when) {
    int32_t wall;
    if (when < 0)
        return -EINVAL;
    int16_t result = rtc_time(&wall);
    if (result < 0)
        return result;
    result = timer_queue_at(&processes[current].timers, when, timer_read(), wall);
    if (result > 0 && when > wall)
        rtc_pending = 1;
    return result;
}

int16_t process_timer_cancel(uint16_t id) {
    return timer_queue_cancel(&processes[current].timers, id);
}

int16_t process_read_timer(uint16_t offset, uint16_t frame, uint16_t poll) {
    struct process *process = &processes[current];
    service_timers();
    if (deliver_timer(process, offset))
        return 1;
    if (poll)
        return 0;
    if (!process->timers.used)
        return -ENOENT;
    process->frame = frame;
    process->wait_status = offset;
    process->state = PROCESS_TIMER_WAIT;
    resume_processes();
}

/**
 * @brief Deliver one event using the waiting call's result layout.
 * @param[in,out] process Process waiting for input.
 * @param[in] offset Destination in its data segment.
 * @param[in] mixed Nonzero for a display event, zero for a keyboard word.
 * @return One for delivery, zero when nothing is ready.
 */
static int deliver_input(struct process *process, uint16_t offset, uint16_t mixed) {
    struct video_event event = {0};
    struct timer_event timer;
    uint16_t key;

    if (mixed && process->prefer_timer && timer_queue_read(&process->timers, &timer))
        goto timer_event;
    if (bios_keyboard_poll(&key)) {
        if (!mixed) {
            exec_copy_to(process->image.data_segment, offset, &key, sizeof key);
            return 1;
        }
        event.type = VIDEO_EVENT_KEY;
        event.data.key.character = (uint8_t)key;
        event.data.key.scan = (uint8_t)(key >> 8);
    } else if (mixed && mouse_poll(&event.data.pointer)) {
        event.type = VIDEO_EVENT_POINTER;
    } else if (mixed && !process->prefer_timer && timer_queue_read(&process->timers, &timer)) {
        goto timer_event;
    } else if (input_timeout && timer_read() - input_started >= input_timeout) {
        event.type = VIDEO_EVENT_TIMEOUT;
    } else {
        return 0;
    }
    if (event.type != VIDEO_EVENT_TIMEOUT)
        process->prefer_timer = 1;
    goto copy_event;

timer_event:
    event.type = VIDEO_EVENT_TIMER;
    event.data.timer = (struct video_timer_event){timer.id, timer.expirations};
    process->prefer_timer = 0;
copy_event:
    event.tick = (uint16_t)timer_read();
    exec_copy_to(process->image.data_segment, offset, &event, sizeof event);
    return 1;
}

static void service_input(void) {
    struct process *process = input_waiter;
    if (process && deliver_input(process, process->wait_status, input_mixed)) {
        input_waiter = 0;
        finish_syscall(process, 0);
    }
}

int16_t process_read_input(uint16_t offset, uint16_t frame, uint16_t mixed, uint16_t ticks,
                           uint16_t poll) {
    struct process *process = &processes[current];
    input_timeout = ticks;
    if (ticks)
        input_started = timer_read();
    if (mixed) {
        mouse_begin();
        service_timers();
    }
    if (deliver_input(process, offset, mixed))
        return poll != 0;
    if (poll)
        return 0;
    process->frame = frame;
    process->wait_status = offset;
    process->state = PROCESS_INPUT_WAIT;
    input_mixed = mixed;
    input_waiter = process;
    resume_processes();
}

void process_service_pipes(void)
{
    unsigned slot;
    struct process *process;
    uint16_t before;
    int progress;
    int16_t result;

    // A writer can supply a blocked reader, which can make room for that
    // writer.
    do {
        progress = 0;
        for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
            process = &processes[slot];
            if (process->state == PROCESS_PIPE_WAIT) {
                before = process->pipe_io.done;
                result = pipe_transfer(&process->pipe_io);
                if (result != PIPE_PENDING) {
                    finish_syscall(process, result);
                    progress = 1;
                } else if (process->pipe_io.done != before) {
                    progress = 1;
                }
            }
        }
    } while (progress);
}

int16_t process_pipe(struct pipe_io *io, uint16_t frame)
{
    struct process *process = &processes[current];
    int16_t result = pipe_transfer(io);

    if (result == PIPE_PENDING && pipe_nonblocking(io->slot, io->direction))
        result = io->done ? (int16_t)io->done : -EAGAIN;
    if (result != PIPE_PENDING) {
        process_service_pipes();
        return result;
    }
    process->frame = frame;
    process->pipe_io = *io;
    process->state = PROCESS_PIPE_WAIT;
    process_service_pipes();
    resume_processes();
}

/**
 * @brief Complete a blocked wait by setting the parent's saved syscall result.
 *
 * @param[in,out] parent Process collecting the exit status.
 * @param[in,out] child Child whose exit is being collected.
 */
static void wake_parent(struct process *parent, struct process *child)
{
    int16_t pid;

    if (parent->state == PROCESS_WAITING && matches(parent->wait_pid, child->pid)) {
        pid = reap(parent, child, parent->wait_status);
        finish_syscall(parent, pid);
    }
}

/**
 * @brief Give surviving descendants to the foreground root, or to the console.
 *
 * @param[in] leaving Process exiting the foreground group.
 */
static void adopt_children(const struct process *leaving)
{
    struct process *root = find_process(root_pid);
    struct process *child;
    unsigned slot;

    if (root != 0 && root->state == PROCESS_ZOMBIE) {
        root = 0;
    }
    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        child = &processes[slot];
        if (child->state != PROCESS_FREE && child->parent == leaving->pid) {
            child->parent = root != 0 ? root_pid : 0;
            if (child->state == PROCESS_ZOMBIE) {
                if (root != 0) {
                    wake_parent(root, child);
                } else {
                    child->state = PROCESS_FREE;
                }
            }
        }
    }
}

_Noreturn void process_replace(const struct exec_image *image)
{
    struct process *process = &processes[current];

    release_image(process);
    install_image(process, image);
    select_process(current);
    exec_resume();
}

/**
 * @brief Finish a process and release the resources owned by its active syscall state.
 * @param[in,out] process Process whose syscall state has been selected.
 * @param[in] status Low byte of the process exit code.
 */
static void exit_process(struct process *process, uint16_t status) {
    struct process *parent = find_process(process->parent);

    status &= 0xffu;
    if (process->pid == root_pid) {
        root_status = status;
    }
    syscall_close_all();
    release_image(process);
    process->exit_status = status << 8;
    process->state = PROCESS_ZOMBIE;
    adopt_children(process);
    if (parent != 0) {
        wake_parent(parent, process);
    } else {
        process->state = PROCESS_FREE;
    }
}

int16_t process_terminate_child(int16_t pid) {
    struct process *child = find_process(pid);
    if (!child || child->parent != processes[current].pid)
        return -ECHILD;
    if (child->state != PROCESS_ZOMBIE) {
        struct syscall_state *saved = syscall_active;
        syscall_active = &child->calls;
        exit_process(child, 1);
        syscall_active = saved;
    }
    child->state = PROCESS_FREE;
    return 0;
}

_Noreturn void process_exit(uint16_t status) {
    exit_process(&processes[current], status);
    resume_processes();
}
