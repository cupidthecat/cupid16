/**
 * @file time.c
 * @brief Read the wall clock and convert epoch seconds to UTC calendar fields.
 */
#include "../Include/calendar.h"
#include <time.h>

time_t time(time_t *result) {
    struct timeval tv;
    if (gettimeofday(&tv, 0) < 0)
        return (time_t)-1;
    time_t stamp = (time_t)tv.tv_sec;
    if (result)
        *result = stamp;
    return stamp;
}

struct tm *gmtime(const time_t *stamp) {
    static struct tm date;
    uint32_t remaining = *stamp;
    unsigned year = 1970, month = 1, days = 0, weekday = 4, length;
    uint32_t span;

    for (;;) {
        length = 365 + leap_year(year);
        span = (uint32_t)length * 86400UL;
        if (remaining < span)
            break;
        remaining -= span;
        weekday += length;
        ++year;
    }
    while (remaining >= 86400UL) {
        remaining -= 86400UL;
        ++days;
    }
    date.tm_wday = (weekday + days) % 7;
    date.tm_yday = days;
    while (days >= (length = month_days(year, month))) {
        days -= length;
        ++month;
    }
    date.tm_year = year - 1900;
    date.tm_mon = month - 1;
    date.tm_mday = days + 1;
    // In two-second units, the time of day fits in a 16-bit word.
    unsigned pairs = (unsigned)(remaining >> 1);
    date.tm_hour = pairs / 1800;
    date.tm_min = pairs % 1800 / 30;
    date.tm_sec = (pairs % 30) * 2 + (remaining & 1);
    date.tm_isdst = 0;
    return &date;
}
