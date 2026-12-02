/**
 * @file event_timer.h
 * @brief Process-owned timers and their queued events.
 */
#ifndef CUPID16_EVENT_TIMER_H
#define CUPID16_EVENT_TIMER_H

#include <stdint.h>

#define EVENT_TIMER_LIMIT 4u    ///< Timer slots available to each process.
#define EVENT_TIMER_NONBLOCK 1u ///< Return immediately when no event is queued.

/** @brief Expirations waiting for the owner of one timer. */
struct timer_event {
    uint16_t id;          ///< Positive handle returned when the timer was started.
    uint16_t expirations; ///< Expirations since the last read, saturated at 65535.
    uint32_t tick;        ///< Most recent expiration in ticks since boot, modulo 2^32.
};

/**
 * @brief Send timer events after elapsed time on the system tick counter.
 *
 * A system tick is about 55 ms. Repeating timers keep their original cadence
 * and add missed expirations to their pending event.
 *
 * @param[in] delay Ticks until the first expiration, greater than zero.
 * @param[in] interval Ticks between expirations, or zero for a one-shot.
 * @return A positive handle or -1 with errno set. EAGAIN means all slots are occupied.
 */
int event_timer_start(uint16_t delay, uint16_t interval);

/**
 * @brief Deliver one event when the real-time clock reaches an appointment.
 *
 * The kernel checks the clock about once per second. An appointment already
 * past is queued immediately. A clock read failure prevents setup. If the
 * clock later becomes unreadable, the appointment stays armed until a read succeeds.
 *
 * @param[in] when UTC seconds since 1970-01-01.
 * @return A positive handle or -1 with errno set.
 */
int event_timer_at(int32_t when);

/**
 * @brief Cancel an owned timer and discard its pending event.
 * @param[in] id Handle returned when the timer was started.
 * @return Zero or -1 with errno set. ENOENT means the handle is no longer owned.
 */
int event_timer_cancel(uint16_t id);

/**
 * @brief Read one timer event, optionally sleeping while the queue is empty.
 *
 * Each timer reserves room for one event. A one-shot releases its slot after
 * a read or cancellation. Ready timers are read in rotation. Fork starts the
 * child with an empty queue. Exec and exit release both timers and queued events.
 * Display owners can also read these events with video_wait_event.
 *
 * @param[out] event Receives the next event.
 * @param[in] flags Zero to wait, or EVENT_TIMER_NONBLOCK to poll.
 * @return One for an event, zero for an empty poll, or -1 with errno set.
 *     A blocking read with no owned timer returns ENOENT.
 */
int event_timer_read(struct timer_event *event, uint16_t flags);

#endif
