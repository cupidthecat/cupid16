/**
 * @file timers.c
 * @brief Schedule one-shot and repeating timers without allocating in the scheduler.
 */
#include "timers.h"
#include "../../LibC/include/errno.h"

/** @brief State of a timer deadline. */
enum timer_flags {
    TIMER_ARMED = 1, ///< A deadline still needs service.
    TIMER_WALL = 2   ///< Use the RTC instead of the tick counter.
};

/**
 * @brief Find an owned timer among the slots, including queued one-shots.
 * @param[in,out] queue Process timer storage.
 * @param[in] id Nonzero handle to look up.
 * @return Matching slot, or null when absent.
 */
static struct event_timer *find_timer(struct timer_queue *queue, uint16_t id) {
    for (unsigned i = 0; i < EVENT_TIMER_LIMIT; ++i)
        if (queue->slots[i].id == id)
            return &queue->slots[i];
    return 0;
}

/**
 * @brief Reserve space for a deadline and its pending event together.
 * @param[in,out] queue Process timer storage.
 * @return Reserved slot, or null when all slots are occupied.
 */
static struct event_timer *reserve_timer(struct timer_queue *queue) {
    if (queue->used == EVENT_TIMER_LIMIT)
        return 0;
    do {
        if (++queue->last_id > INT16_MAX)
            queue->last_id = 1;
    } while (find_timer(queue, queue->last_id));
    struct event_timer *timer = find_timer(queue, 0);
    timer->id = queue->last_id;
    timer->pending = 0;
    ++queue->used;
    return timer;
}

int16_t timer_queue_start(struct timer_queue *queue, uint32_t now, uint16_t delay,
                          uint16_t interval) {
    if (!delay)
        return -EINVAL;
    struct event_timer *timer = reserve_timer(queue);
    if (!timer)
        return -EAGAIN;
    timer->due = now + delay;
    timer->interval = interval;
    timer->flags = TIMER_ARMED;
    return timer->id;
}

int16_t timer_queue_at(struct timer_queue *queue, int32_t when, uint32_t now, int32_t wall) {
    if (when < 0)
        return -EINVAL;
    struct event_timer *timer = reserve_timer(queue);
    if (!timer)
        return -EAGAIN;
    timer->due = (uint32_t)when;
    timer->interval = 0;
    timer->flags = when > wall ? TIMER_ARMED | TIMER_WALL : 0;
    if (!timer->flags) {
        timer->pending = 1;
        timer->tick = now;
    }
    return timer->id;
}

int16_t timer_queue_cancel(struct timer_queue *queue, uint16_t id) {
    struct event_timer *timer = id ? find_timer(queue, id) : 0;
    if (!timer)
        return -ENOENT;
    timer->id = 0;
    --queue->used;
    return 0;
}

/**
 * @brief Advance a repeating deadline to its first future occurrence.
 * @param[in,out] timer An elapsed timer with a positive interval.
 * @param[in] now Current uptime tick at or after its deadline.
 * @return Number of elapsed intervals, including the deadline just reached.
 */
static uint32_t repeat_timer(struct event_timer *timer, uint32_t now) {
    uint32_t late = now - timer->due;
    uint32_t count = 1;
    if (late <= UINT16_MAX) {
        count += (uint16_t)late / timer->interval;
        late = (uint16_t)late % timer->interval;
    } else {
        // Long stalls still take bounded time and keep the original cadence.
        uint32_t step = timer->interval;
        uint32_t units = 1;
        while (step <= (late >> 1)) {
            step <<= 1;
            units <<= 1;
        }
        do {
            if (late >= step) {
                late -= step;
                count += units;
            }
            step >>= 1;
        } while ((units >>= 1) != 0);
    }
    timer->tick = now - late;
    timer->due = timer->tick + timer->interval;
    return count;
}

int timer_queue_advance(struct timer_queue *queue, uint32_t now, const int32_t *wall) {
    int appointments = 0;
    if (!queue->used)
        return 0;
    for (unsigned i = 0; i < EVENT_TIMER_LIMIT; ++i) {
        struct event_timer *timer = &queue->slots[i];
        if (!timer->id || !(timer->flags & TIMER_ARMED))
            continue;
        if (timer->flags & TIMER_WALL) {
            if (!wall || (uint32_t)*wall < timer->due) {
                appointments = 1;
                continue;
            }
            timer->tick = now;
        } else {
            if (now - timer->due >= UINT32_C(0x80000000))
                continue;
            timer->tick = timer->due;
        }
        if (timer->interval) {
            uint32_t total = repeat_timer(timer, now) + timer->pending;
            timer->pending = total > UINT16_MAX ? UINT16_MAX : (uint16_t)total;
        } else {
            timer->pending = 1;
            timer->flags = 0;
        }
    }
    return appointments;
}

int timer_queue_read(struct timer_queue *queue, struct timer_event *event) {
    if (!queue->used)
        return 0;
    unsigned slot = queue->cursor;
    for (unsigned i = 0; i < EVENT_TIMER_LIMIT; ++i) {
        struct event_timer *timer = &queue->slots[slot];
        slot = (slot + 1u) % EVENT_TIMER_LIMIT;
        if (!timer->id || !timer->pending)
            continue;
        *event = (struct timer_event){timer->id, timer->pending, timer->tick};
        queue->cursor = slot;
        timer->pending = 0;
        if (!(timer->flags & TIMER_ARMED)) {
            timer->id = 0;
            --queue->used;
        }
        return 1;
    }
    return 0;
}

void timer_queue_clear(struct timer_queue *queue) {
    for (unsigned i = 0; i < EVENT_TIMER_LIMIT; ++i)
        queue->slots[i].id = 0;
    queue->used = 0;
    queue->cursor = 0;
}
