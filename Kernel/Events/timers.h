/**
 * @file timers.h
 * @brief Bounded event storage for one application process.
 */
#ifndef CUPID16_KERNEL_EVENT_TIMERS_H
#define CUPID16_KERNEL_EVENT_TIMERS_H

#include "../../LibC/include/sys/event_timer.h"

/** @brief A deadline and its one reserved event. */
struct event_timer {
    uint32_t due;      ///< Next deadline, in uptime ticks or UTC seconds.
    uint32_t tick;     ///< Tick of the latest expiration.
    uint16_t id;       ///< Owner-local handle, zero when available.
    uint16_t interval; ///< Repeating interval in ticks.
    uint16_t pending;  ///< Expirations waiting to be read.
    uint8_t flags;     ///< Deadline status and clock source.
};

/** @brief Timer slots and delivery position for a process image. */
struct timer_queue {
    struct event_timer slots[EVENT_TIMER_LIMIT]; ///< Event reserved by each active timer.
    uint16_t last_id;                            ///< Latest handle issued to this owner.
    uint8_t cursor;                              ///< First slot to consider on the next read.
    uint8_t used;                                ///< Number of occupied slots.
};

/**
 * @brief Reserve a slot for a relative timer.
 * @param[in,out] queue Process timer storage.
 * @param[in] now Current uptime tick.
 * @param[in] delay Ticks to the first deadline.
 * @param[in] interval Repeat interval, or zero for a one-shot.
 * @return Positive handle or negative errno.
 */
int16_t timer_queue_start(struct timer_queue *queue, uint32_t now, uint16_t delay,
                          uint16_t interval);

/**
 * @brief Reserve a slot for a one-shot appointment on the RTC.
 * @param[in,out] queue Process timer storage.
 * @param[in] when Deadline in UTC seconds.
 * @param[in] now Current uptime tick.
 * @param[in] wall Current RTC reading in UTC seconds.
 * @return Positive handle or negative errno.
 */
int16_t timer_queue_at(struct timer_queue *queue, int32_t when, uint32_t now, int32_t wall);

/**
 * @brief Release a timer slot and its pending event.
 * @param[in,out] queue Process timer storage.
 * @param[in] id Handle issued to the same process.
 * @return Zero or negative errno.
 */
int16_t timer_queue_cancel(struct timer_queue *queue, uint16_t id);

/**
 * @brief Advance deadlines and coalesce pending events.
 * @param[in,out] queue Process timer storage.
 * @param[in] now Current uptime tick.
 * @param[in] wall Fresh RTC sample, or null if the clock has not been sampled.
 * @return One while this process has a pending RTC deadline, otherwise zero.
 */
int timer_queue_advance(struct timer_queue *queue, uint32_t now, const int32_t *wall);

/**
 * @brief Consume one event without waiting.
 * @param[in,out] queue Process timer storage.
 * @param[out] event Result when an event was queued.
 * @return One for delivery, zero for an empty queue.
 */
int timer_queue_read(struct timer_queue *queue, struct timer_event *event);

/**
 * @brief Remove the timers and events that belong to a departing image.
 * @param[in,out] queue Process timer storage.
 */
void timer_queue_clear(struct timer_queue *queue);

#endif
