/**
 * @file power.c
 * @brief Defers firmware power operations until control returns to the console.
 */

#include "power.h"
#include "../LibC/include/errno.h"
#include "../LibC/include/sys/reboot.h"
#include "process.h"

/** @brief Release the monitor volume and perform a firmware reset. */
extern _Noreturn void power_reboot(void);

/** @brief Release the monitor volume and stop the CPU. */
extern _Noreturn void power_halt(void);

/**
 * @brief Release the monitor volume and request APM power-off.
 *
 * Halt for manual power-off if the APM request returns.
 */
extern _Noreturn void power_shutdown(void);

/**
 * @brief Pending firmware action, or null until a power request is accepted.
 */
static void (*pending_action)(void);

int16_t power_request(uint16_t first, uint16_t second, uint16_t action) {
    void (*handler)(void);
    int16_t status;

    if (first != REBOOT_MAGIC1 || second != REBOOT_MAGIC2) {
        return -EINVAL;
    }
    switch (action) {
        case RB_REBOOT:
            handler = power_reboot;
            break;
        case RB_SHUTDOWN:
            handler = power_halt;
            break;
        case RB_POWEROFF:
            handler = power_shutdown;
            break;
        default:
            return -EINVAL;
    }
    status = process_power_status();
    if (status != 0) {
        return status;
    }
    pending_action = handler;
    process_exit(0);
}

void power_apply(void) {
    if (pending_action != 0) {
        pending_action();
    }
}
