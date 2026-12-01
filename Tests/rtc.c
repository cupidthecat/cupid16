/**
 * @file rtc.c
 * @brief Exercise the AT clock decoder with scripted CMOS reads.
 */
#include "rtc.h"
#include <assert.h>
#include <stdio.h>

static unsigned char cmos[128];
static unsigned rollovers;

/**
 * @brief Supply a register value, optionally crossing midnight during a read.
 *
 * @param[in] index CMOS register selected by the driver.
 * @return Current test register value.
 */
unsigned rtc_register(unsigned index) {
    if (index == 2 && rollovers) {
        cmos[0] = 0;
        cmos[2] = 0;
        cmos[4] = 0;
        cmos[7] = 0x29;
        --rollovers;
    }
    return cmos[index];
}

/**
 * @brief Check RTC encodings, calendar boundaries, and hardware failures.
 *
 * @return Zero when all assertions pass.
 */
int main(void) {
    int32_t stamp = -1;
    cmos[0x0d] = 0x80;
    cmos[0x0b] = 2;
    cmos[0x32] = 0x19;
    cmos[9] = 0x70;
    cmos[8] = cmos[7] = 1;
    assert(rtc_time(&stamp) == 0 && stamp == 0);
    cmos[0x32] = 0xff;
    assert(rtc_time(&stamp) == 0 && stamp == 0);

    cmos[9] = 0;
    cmos[8] = 2;
    cmos[7] = 0x28;
    cmos[4] = 0x23;
    cmos[2] = cmos[0] = 0x59;
    rollovers = 1;
    assert(rtc_time(&stamp) == 0 && stamp == 951782400L);
    cmos[0x0b] = 0;
    cmos[4] = 0x12;
    assert(rtc_time(&stamp) == 0 && stamp == 951782400L);
    cmos[4] = 0x92;
    assert(rtc_time(&stamp) == 0 && stamp == 951825600L);
    cmos[0] = 0x3a;
    assert(rtc_time(&stamp) == -5 && stamp == 951825600L);

    cmos[0x0b] = 6;
    cmos[0x32] = 20;
    cmos[9] = 38;
    cmos[8] = 1;
    cmos[7] = 19;
    cmos[4] = 3;
    cmos[2] = 14;
    cmos[0] = 7;
    assert(rtc_time(&stamp) == 0 && stamp == INT32_MAX);
    ++cmos[0];
    assert(rtc_time(&stamp) == -34 && stamp == INT32_MAX);
    cmos[8] = 2;
    cmos[7] = 29;
    assert(rtc_time(&stamp) == -5);
    cmos[7] = 1;
    cmos[0x0d] = 0;
    assert(rtc_time(&stamp) == -5);
    cmos[0x0d] = 0x80;
    cmos[0x0a] = 0x80;
    assert(rtc_time(&stamp) == -5 && stamp == INT32_MAX);
    puts("RTC calendar, midnight rollover and hardware errors passed");
    return 0;
}
