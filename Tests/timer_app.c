/**
 * @file timer_app.c
 * @brief Exercise the native scheduler, timer ABI and display event delivery.
 */
#include "../Kernel/Events/timers.h"

#include <errno.h>
#include <string.h>
#include <sys/video.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/**
 * @brief Run the kernel's deadline arithmetic with a counter near wrap.
 * @return Zero if one-shots, repeating timers and saturation behave as expected.
 */
static int check_wrap(void) {
    struct timer_queue queue = {0};
    struct timer_event event;
    uint32_t start = UINT32_MAX - 2u;
    int once = timer_queue_start(&queue, start, 4, 0);
    int repeat = timer_queue_start(&queue, start, 2, 3);
    timer_queue_advance(&queue, start + 1u, 0);
    if (once <= 0 || repeat <= 0 || timer_queue_read(&queue, &event))
        return 1;

    timer_queue_advance(&queue, 5, 0);
    if (!timer_queue_read(&queue, &event) || event.id != (uint16_t)once || event.tick != 1 ||
        event.expirations != 1 || !timer_queue_read(&queue, &event) ||
        event.id != (uint16_t)repeat || event.tick != 5 || event.expirations != 3 ||
        timer_queue_read(&queue, &event))
        return 1;
    timer_queue_advance(&queue, 6, 0);
    if (timer_queue_read(&queue, &event) || timer_queue_cancel(&queue, repeat))
        return 1;

    repeat = timer_queue_start(&queue, 0, 1, 3);
    timer_queue_advance(&queue, UINT32_C(0x60000), 0);
    if (!timer_queue_read(&queue, &event) || event.id != (uint16_t)repeat ||
        event.expirations != UINT16_MAX || event.tick != UINT32_C(0x5fffe))
        return 1;
    timer_queue_advance(&queue, UINT32_C(0x60001), 0);
    return !timer_queue_read(&queue, &event) || event.expirations != 1 ||
           event.tick != UINT32_C(0x60001);
}

/**
 * @brief Check invalid calls and the bounded number of reserved queue entries.
 * @return Zero if the timer ABI accepts and rejects the expected requests.
 */
static int check_capacity(void) {
    struct timer_event event = {0};
    if (event_timer_read(&event, EVENT_TIMER_NONBLOCK) || event.id ||
        event_timer_read(&event, 0) != -1 || errno != ENOENT || event_timer_read(&event, 2) != -1 ||
        errno != EINVAL || event_timer_read(0, EVENT_TIMER_NONBLOCK) != -1 || errno != EFAULT ||
        event_timer_start(0, 1) != -1 || errno != EINVAL || event_timer_at(-1) != -1 ||
        errno != EINVAL)
        return 1;

    int ids[EVENT_TIMER_LIMIT];
    for (unsigned i = 0; i < EVENT_TIMER_LIMIT; ++i) {
        ids[i] = event_timer_at(0);
        if (ids[i] <= 0)
            return 1;
    }
    if (event_timer_start(1, 0) != -1 || errno != EAGAIN)
        return 1;
    for (unsigned i = 0; i < EVENT_TIMER_LIMIT; ++i) {
        if (event_timer_read(&event, 0) != 1 || event.id != (uint16_t)ids[i] ||
            event.expirations != 1)
            return 1;
    }
    return event_timer_read(&event, EVENT_TIMER_NONBLOCK) != 0;
}

/**
 * @brief Run a second timer client while its parent waits for a pipe.
 * @param[in] parent_timer Timer owned only by the parent image.
 * @param[in] done Write end used to release the parent.
 * @return Zero after checking the shorter cadence and leaving two owned timers.
 */
static int run_child(int parent_timer, int done) {
    struct timer_event event;
    if (event_timer_read(&event, EVENT_TIMER_NONBLOCK) || event_timer_cancel(parent_timer) != -1 ||
        errno != ENOENT)
        return 1;
    int id = event_timer_start(1, 3);
    uint32_t previous = 0;
    for (unsigned i = 0; i < 7; ++i) {
        if (id <= 0 || event_timer_read(&event, 0) != 1 || event.id != (uint16_t)id ||
            !event.expirations || (i && event.tick - previous != 3u * event.expirations))
            return 2;
        previous = event.tick;
    }
    if (event_timer_at(0) <= 0 || write(done, "x", 1) != 1)
        return 3;
    return 0;
}

/**
 * @brief Test independent clients, slow readers and cleanup on exit and exec.
 * @param[in] program Path used to load this probe again.
 * @return Zero if all child and parent events reach only their owner.
 */
static int check_clients(char *program) {
    struct timer_event event;
    int gate[2], status, parent = event_timer_start(1, 5);
    uint32_t previous;
    char ready;
    if (parent <= 0 || pipe(gate) || event_timer_read(&event, 0) != 1 ||
        event.id != (uint16_t)parent)
        return 1;
    previous = event.tick;

    pid_t child = fork();
    if (child < 0)
        return 2;
    if (!child) {
        close(gate[0]);
        _exit(run_child(parent, gate[1]));
    }
    close(gate[1]);
    ssize_t bytes = read(gate[0], &ready, 1);
    if (close(gate[0]) || waitpid(child, &status, 0) != child)
        return 3;
    if (status)
        return 11 + WEXITSTATUS(status);
    if (bytes != 1 || ready != 'x')
        return 3;
    if (event_timer_read(&event, EVENT_TIMER_NONBLOCK) != 1 || event.id != (uint16_t)parent ||
        event.expirations < 2 || event.tick - previous != 5u * event.expirations)
        return 4;

    child = fork();
    if (child < 0)
        return 5;
    if (!child) {
        if (event_timer_read(&event, EVENT_TIMER_NONBLOCK) || event_timer_at(0) <= 0)
            _exit(6);
        char *const replacement[] = {program, "fresh", 0};
        execv(program, replacement);
        _exit(7);
    }
    if (waitpid(child, &status, 0) != child || status || event_timer_cancel(parent) ||
        event_timer_read(&event, EVENT_TIMER_NONBLOCK))
        return 8;
    return 0;
}

/**
 * @brief Wait for a real UTC appointment with a separate elapsed-time deadline.
 * @return Zero if the appointment fires once at or after its requested time.
 */
static int check_appointment(void) {
    int32_t when = time(0);
    if (when < 0 || when > INT32_MAX - 2)
        return 1;
    when += 2;
    int id = event_timer_at(when);
    int watchdog = event_timer_start(80, 0);
    struct timer_event event;
    if (id <= 0 || watchdog <= 0 || event_timer_read(&event, 0) != 1 || event.id != (uint16_t)id ||
        event.expirations != 1 || (int32_t)time(0) < when || event_timer_cancel(watchdog))
        return 1;
    return event_timer_read(&event, EVENT_TIMER_NONBLOCK) != 0;
}

/**
 * @brief Check timer replacement and responsiveness to keys in a combined wait.
 * @return Zero after delivery of both an owned timer event and the test key.
 */
static int check_display(void) {
    struct video_event event;
    if (video_mode(VIDEO_PLANAR))
        return 1;
    int old = event_timer_at(0);
    if (old <= 0 || event_timer_cancel(old))
        return 2;
    int id = event_timer_start(1, 1);
    if (id <= 0 || id == old || video_wait_event(&event, 12) || event.type != VIDEO_EVENT_TIMER ||
        event.data.timer.id != (uint16_t)id || !event.data.timer.expirations)
        return 3;
    if (write(STDOUT_FILENO, "display timer\n", 14) != 14)
        return 4;

    uint16_t started = event.tick;
    do {
        if (video_read_event(&event))
            return 5;
        if (event.type == VIDEO_EVENT_KEY && event.data.key.character == 'k')
            return event_timer_cancel(id) || video_mode(VIDEO_RESTORE);
    } while ((uint16_t)(event.tick - started) < 100u);
    return 6;
}

/**
 * @brief Run the timer tests or a mode used to test display input or exec.
 * @param[in] argc Number of arguments including the executable.
 * @param[in] argv Program path and optional mode.
 * @return Zero on success or a probe-specific exit status.
 */
int main(int argc, char **argv) {
    if (argc > 1) {
        if (!strcmp(argv[1], "display"))
            return check_display();
        struct timer_event event;
        return event_timer_read(&event, EVENT_TIMER_NONBLOCK) != 0;
    }
    if (check_wrap())
        return 10;
    if (check_capacity())
        return 11;
    int result = check_clients(argv[0]);
    if (result)
        return 20 + result;
    if (check_appointment())
        return 30;
    static const char passed[] = "Timer checks passed.\n";
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) != sizeof passed - 1u;
}
