/**
 * @file calendar.h
 * @brief Gregorian calendar lengths shared by the clock driver and libc.
 */
#ifndef CUPID16_CALENDAR_H
#define CUPID16_CALENDAR_H

/**
 * @brief Test whether February has 29 days.
 *
 * @param[in] year Full Gregorian year.
 * @return One for a leap year or zero otherwise.
 */
static inline unsigned leap_year(unsigned year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

/**
 * @brief Count the days in a calendar month.
 *
 * @param[in] year Full Gregorian year.
 * @param[in] month Month number from 1 to 12.
 * @return Number of days in the month.
 */
static inline unsigned month_days(unsigned year, unsigned month) {
    static const unsigned char lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return lengths[month - 1] + (month == 2 && leap_year(year));
}
#endif
