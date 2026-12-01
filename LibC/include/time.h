/**
 * @file time.h
 * @brief Native UTC clock and calendar interfaces.
 */
#ifndef CUPID16_TIME_H
#define CUPID16_TIME_H
#include <sys/types.h>

/** @brief UTC time with microsecond fields as stored by the system call. */
struct timeval {
    int32_t tv_sec;  ///< Whole seconds since 1970-01-01.
    int32_t tv_usec; ///< Microseconds past the whole second.
};

/** @brief Legacy timezone information. */
struct timezone {
    int tz_minuteswest; ///< Minutes west of Greenwich.
    int tz_dsttime;     ///< Daylight saving rule, zero for UTC.
};

/** @brief Calendar fields for a broken-down time. */
struct tm {
    int tm_sec;   ///< Seconds from 0 to 59.
    int tm_min;   ///< Minutes from 0 to 59.
    int tm_hour;  ///< Hours from 0 to 23.
    int tm_mday;  ///< Day of the month starting at 1.
    int tm_mon;   ///< Month starting at 0 for January.
    int tm_year;  ///< Years since 1900.
    int tm_wday;  ///< Day of the week starting at 0 for Sunday.
    int tm_yday;  ///< Day of the year starting at 0.
    int tm_isdst; ///< Zero for UTC.
};

/**
 * @brief Read UTC time from the system clock at one-second resolution.
 *
 * @param[out] tv Time record, or null to omit.
 * @param[out] tz Timezone record, or null to omit. Both fields are zero for UTC.
 * @return Zero on success or -1 with errno set on failure.
 */
int gettimeofday(struct timeval *tv, struct timezone *tz);
/**
 * @brief Read the current UTC timestamp.
 *
 * @param[out] result Optional destination for the returned timestamp.
 * @return Seconds since the Unix epoch, or (time_t)-1 on failure.
 */
time_t time(time_t *result);
/**
 * @brief Convert a timestamp to a UTC calendar date.
 *
 * @param[in] stamp Timestamp in seconds since 1970.
 * @return Calendar fields in static storage overwritten by the next call.
 */
struct tm *gmtime(const time_t *stamp);
#endif
