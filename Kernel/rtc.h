/**
 * @file rtc.h
 * @brief Read the AT hardware clock in UTC.
 */
#ifndef CUPID16_RTC_H
#define CUPID16_RTC_H
#include <stdint.h>

/**
 * @brief Read a register through the AT CMOS index and data ports.
 *
 * @param[in] index CMOS register below 0x80.
 * @return Register contents in the low byte.
 */
unsigned rtc_register(unsigned index);

/**
 * @brief Read a consistent clock sample and convert it to Unix seconds.
 *
 * @param[out] seconds UTC seconds since 1970, written only on success.
 * @return Zero on success, -EIO for invalid or busy hardware, or -ERANGE
 * when the time falls outside the signed 32-bit timeval range.
 */
int16_t rtc_time(int32_t *seconds);
#endif
