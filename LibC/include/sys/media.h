/**
 * @file media.h
 * @brief Sector access to secondary BIOS media from the native console.
 */
#ifndef CUPID16_MEDIA_H
#define CUPID16_MEDIA_H

#include <stdint.h>

/** @brief BIOS unit for a 1.44 MiB diskette in drive B. */
#define MEDIA_FLOPPY_B 1u
/** @brief BIOS unit for the first fixed disk. */
#define MEDIA_DISK_0 0x80u
/** @brief BIOS unit for the second fixed disk. */
#define MEDIA_DISK_1 0x81u
/** @brief Byte count in a BIOS sector. */
#define MEDIA_SECTOR_BYTES 512u

/**
 * @brief Get an external drive's capacity or read an absolute sector.
 *
 * Fixed disk capacity is limited to the BIOS CHS range. The boot drive
 * and the drive holding the selected MINIX volume are reserved.
 *
 * @param[in] drive One of the MEDIA_FLOPPY_B or MEDIA_DISK_* units.
 * @param[out] buffer Capacity as uint32_t when sector is null, or 512 data bytes.
 * @param[in] sector Pointer to a zero-based sector, or null to get capacity.
 * @return Zero on success or -1 with errno set.
 */
int media_read(uint16_t drive, void *buffer, const uint32_t *sector);

/**
 * @brief Acquire or release exclusive access to a secondary drive.
 *
 * A lock belongs to the current process and is released on exit or exec.
 * Diskette writes require BIOS support for the change line.
 *
 * @param[in] drive One of the supported external BIOS units.
 * @param[in] acquire One to acquire or zero to release.
 * @return Zero on success or -1 with errno set.
 */
int media_lock(uint16_t drive, uint16_t acquire);

/**
 * @brief Write one absolute sector to a drive held by media_lock.
 *
 * @param[in] drive One of the supported external BIOS units.
 * @param[in] buffer Source containing 512 data bytes.
 * @param[in] sector Pointer to a zero-based sector.
 * @return Zero on success or -1 with errno set.
 */
int media_write(uint16_t drive, const void *buffer, const uint32_t *sector);

#endif
