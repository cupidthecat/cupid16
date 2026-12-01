/**
 * @file reboot.h
 * @brief Declares foreground reboot, halt and power-off requests.
 */

#ifndef CUPID16_SYS_REBOOT_H
#define CUPID16_SYS_REBOOT_H

/** @brief First confirmation word for a power request. */
#define REBOOT_MAGIC1 0xfee1u
/** @brief Second confirmation word for a power request. */
#define REBOOT_MAGIC2 0xdeadu

/** @brief Restart the machine after releasing the console's resources. */
#define RB_REBOOT 0x0123u
/** @brief Halt the CPU for a manual power switch. */
#define RB_SHUTDOWN 0x6789u
/** @brief Use firmware power-off, with a manual halt as the fallback. */
#define RB_POWEROFF 0xdeadu

/**
 * @brief End the foreground session and carry out a power request.
 *
 * @param[in] magic1 REBOOT_MAGIC1.
 * @param[in] magic2 REBOOT_MAGIC2.
 * @param[in] how RB_REBOOT, RB_SHUTDOWN or RB_POWEROFF.
 * @return -1 with errno set on failure. EINVAL means the confirmation words
 *     or action are invalid. EPERM requires the foreground session leader.
 *     EBUSY means another foreground process is still live. An accepted
 *     request ends the foreground session without returning.
 */
int reboot(unsigned int magic1, unsigned int magic2, unsigned int how);

#endif
