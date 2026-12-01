/**
 * @file rtc.c
 * @brief Decode the clock on an AT with an MC146818-compatible RTC.
 */
#include "rtc.h"
#include "../Include/calendar.h"

/**
 * @brief Read a register through the CMOS index and data ports.
 *
 * @param[in] index CMOS register below 0x80.
 * @return Register contents in the low byte.
 */
extern unsigned rtc_register(unsigned index);

/** @brief Hardware returned invalid or unstable data. */
#define EIO 5
/** @brief Clock value exceeds the syscall timestamp range. */
#define ERANGE 34

/** @brief Decode one binary or packed-BCD register, returning 255 for bad BCD.
 *
 * @param[in] value Raw register value with any mode flags removed.
 * @param[in] binary Nonzero when register B selects binary data.
 * @return Decoded number, or 255 for an invalid BCD digit.
 */
static unsigned decode(unsigned value, unsigned binary) {
    if (binary)
        return value;
    if ((value & 15) > 9 || (value >> 4) > 9)
        return 255;
    return 10 * (value >> 4) + (value & 15);
}

int16_t rtc_time(int32_t *seconds) {
    unsigned attempt, mode, sec, min, hour, day, month, year, century, pm, i;
    uint16_t days;
    uint32_t stamp;

    for (attempt = 0; attempt < 256; ++attempt) {
        if (rtc_register(0x0a) & 0x80)
            continue;
        mode = rtc_register(0x0b);
        if ((mode & 0x80) || !(rtc_register(0x0d) & 0x80))
            return -EIO;
        sec = rtc_register(0);
        min = rtc_register(2);
        hour = rtc_register(4);
        day = rtc_register(7);
        month = rtc_register(8);
        year = rtc_register(9);
        century = rtc_register(0x32);
        if ((rtc_register(0x0a) & 0x80) || rtc_register(0) != sec || rtc_register(0x0b) != mode)
            continue;

        sec = decode(sec, mode & 4);
        min = decode(min, mode & 4);
        pm = hour & 0x80;
        hour = decode(hour & 0x7f, mode & 4);
        if (!(mode & 2)) {
            if (hour < 1 || hour > 12)
                return -EIO;
            hour = hour % 12 + (pm ? 12 : 0);
        } else if (pm)
            return -EIO;
        day = decode(day, mode & 4);
        month = decode(month, mode & 4);
        year = decode(year, mode & 4);
        if (year > 99 || sec > 59 || min > 59 || hour > 23 || month < 1 || month > 12)
            return -EIO;
        // Some AT firmware leaves the century byte unset.
        if (century == 0 || century == 0xff)
            century = year >= 70 ? 19 : 20;
        else
            century = decode(century, mode & 4);
        if (century > 99)
            return -EIO;
        year += 100 * century;
        if (!day || day > month_days(year, month))
            return -EIO;
        if (year < 1970 || year > 2038)
            return -ERANGE;
        days = day - 1;
        for (i = 1970; i < year; ++i)
            days += 365 + leap_year(i);
        for (i = 1; i < month; ++i)
            days += month_days(year, i);
        stamp = (uint32_t)days * 86400UL + (uint32_t)hour * 3600UL + min * 60u + sec;
        if (stamp > INT32_MAX)
            return -ERANGE;
        *seconds = (int32_t)stamp;
        return 0;
    }
    return -EIO;
}
