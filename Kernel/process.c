/**
 * @file process.c
 * @brief Schedules foreground processes and manages their images and descriptors.
 */
#include "process.h"
#include "arena.h"
#include "syscall.h"
#include <stddef.h>

#define ECHILD 10
#define EAGAIN 11
#define ENOMEM 12
#define WNOHANG 1u

enum process_state { PROCESS_FREE, PROCESS_READY, PROCESS_WAITING, PROCESS_PIPE_WAIT, PROCESS_ZOMBIE };

/* Keep this layout in step with app_frame in exec.inc and irq_frame in timer.inc. */
struct app_frame {
    uint16_t di, si, bp, pusha_sp, bx, dx, cx, ax, es, ds, ip, cs, flags;
};

_Static_assert(sizeof(struct app_frame) == 26, "Real-mode interrupt frame size");

struct process {
    struct exec_image image;
    struct syscall_state calls;
    struct pipe_io pipe_io;
    enum process_state state;
    uint16_t frame;
    int16_t pid, parent, wait_pid;
    uint16_t wait_status, exit_status;
};

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
extern void exec_copy_between(uint16_t destination, uint16_t destination_offset,
                              uint16_t source, uint16_t source_offset, uint16_t count);
extern uint16_t exec_enter(void);
extern _Noreturn void exec_resume(void);
extern _Noreturn void exec_leave(uint16_t status);

/* Assembly reads these only with interrupts disabled when restoring a frame. */
uint16_t process_segment, process_code, process_frame;
/**
 * @brief Far CS accepted by IRQ0 and INT 80h, or zero for a near image.
 */
uint16_t process_far_code;

static struct process processes[PROCESS_LIMIT];
static unsigned current;
static uint16_t last_pid;
static int16_t root_pid;
static uint16_t root_status;

static int is_live(const struct process *process)
{
    return process->state != PROCESS_FREE && process->state != PROCESS_ZOMBIE;
}

int process_uses_directory(uint16_t inode)
{
    unsigned slot;

    for (slot = 0; slot < PROCESS_LIMIT; ++slot) {
        if (is_live(&processes[slot]) && processes[slot].calls.cwd == inode) {
            return 1;
        }
    }
    return 0;
}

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

/** Select the next ready slot, including the current slot after a full round. */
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

/** Leave for the console only when no live application remains. */
static _Noreturn void resume_processes(void)
{
    unsigned slot;

    for (;;) {
        if (select_next()) {
            exec_resume();
        }
        for (slot = 0; slot < PROCESS_LIMIT && !is_live(&processes[slot]); ++slot) {
        }
        if (slot == PROCESS_LIMIT) {
            syscall_active = 0;
            exec_leave(root_status);
        }
        /* A blocked group stays parked until one of its operations can finish. */
        __asm__ volatile ("hlt" : : : "memory");
    }
}

/** Build a fresh entry frame at the bottom of the initial stack. */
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
 * @brief Release private data and free shared text when its last owner exits or execs.
 *
 * @param[in] process Process giving up its current image.
 */
static void release_image(struct process *process) {
    unsigned slot;
    struct process *other;
    uint16_t text = process->image.code_segment;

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

uint16_t process_run(struct vfs_table *table, const struct exec_image *image, uint8_t *scratch)
{
    struct process *root = &processes[0];
    uint16_t status;

    *root = (struct process){0};
    root->pid = next_pid();
    root_pid = root->pid;
    root->state = PROCESS_READY;
    syscall_active = &root->calls;
    syscall_begin(table, scratch);
    install_image(root, image);
    select_process(0);
    status = exec_enter();
    syscall_end();
    return status;
}

void process_tick(uint16_t frame)
{
    processes[current].frame = frame;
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

static int matches(int16_t wanted, int16_t pid)
{
    /* All processes started by one console command share its group. */
    return wanted == -1 || wanted == pid || wanted == 0 || wanted == -root_pid;
}

/** Return exit status and release the child's process slot. */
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

/** Write the saved syscall result before returning a process to the run queue. */
static void finish_syscall(struct process *process, int16_t result)
{
    exec_copy_to(process->image.data_segment, process->frame + offsetof(struct app_frame, ax),
                 &result, sizeof result);
    process->state = PROCESS_READY;
}

void process_service_pipes(void)
{
    unsigned slot;
    struct process *process;
    uint16_t before;
    int progress;
    int16_t result;

    /* A writer can supply a blocked reader, which can make room for that writer. */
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

/** Complete a blocked wait by setting the parent's saved syscall result. */
static void wake_parent(struct process *parent, struct process *child)
{
    int16_t pid;

    if (parent->state == PROCESS_WAITING && matches(parent->wait_pid, child->pid)) {
        pid = reap(parent, child, parent->wait_status);
        finish_syscall(parent, pid);
    }
}

/** Give surviving descendants to the foreground root, or to the console. */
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

_Noreturn void process_exit(uint16_t status)
{
    struct process *process = &processes[current];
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
    resume_processes();
}
