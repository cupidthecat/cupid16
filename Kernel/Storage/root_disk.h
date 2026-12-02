/**
 * @file root_disk.h
 * @brief Provides sector access and optional caching for the boot volume.
 */

#ifndef CUPID16_ROOT_DISK_H
#define CUPID16_ROOT_DISK_H

#include <stdint.h>

/**
 * @brief Enable caching after mounting a writable boot volume.
 *
 * The cache needs conventional memory and a BIOS that can verify the boot
 * diskette. Sector transfers still work when either is unavailable.
 */
void root_disk_cache_open(void);

/** @brief Release the cache when the boot volume is unmounted. */
void root_disk_cache_close(void);

/**
 * @brief Check whether the boot volume can still serve data.
 *
 * @return One when the volume is ready, or zero when the cached diskette can
 *     no longer be verified. A lost mount stays unavailable until closed.
 */
uint16_t root_disk_ready(void);

/**
 * @brief Read one sector from the selected volume.
 *
 * @param[in] device Unused driver context.
 * @param[in] sector Sector relative to the volume.
 * @param[out] destination Buffer with room for one 512-byte sector.
 * @return Nonzero on a complete transfer.
 */
uint16_t root_disk_read(void *device, uint16_t sector, void *destination);

/**
 * @brief Write one sector to disk and discard any cached copy.
 *
 * @param[in] device Unused driver context.
 * @param[in] sector Sector relative to the volume.
 * @param[in] source Buffer containing one 512-byte sector.
 * @return Nonzero on a complete transfer.
 */
uint16_t root_disk_write(void *device, uint16_t sector, const void *source);

#endif
