/**
 * @file root_disk.c
 * @brief Caches recently read boot diskette sectors in conventional memory.
 */

#include "root_disk.h"

#include "arena.h"

#define SECTOR_BYTES 512u
#define CACHE_SLOTS 16u
#define CACHE_OWNER 0x4643u

/** @brief BIOS drive number of the selected volume. */
extern uint8_t volume_drive;

/** @brief Read a sector, returning minus one for a guarded media change. */
extern int16_t disk_read(uint16_t sector, void *destination, uint16_t guarded);

/** @brief Write a sector, returning minus one for a guarded media change. */
extern int16_t disk_write(uint16_t sector, const void *source, uint16_t guarded);

/** @brief Return one when the BIOS can confirm the diskette is unchanged. */
extern uint16_t bios_media_unchanged(uint16_t drive);

/** @brief Copy from the kernel data segment to a conventional memory block. */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);

/** @brief Copy from a conventional memory block to the kernel data segment. */
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);

static uint16_t cache_segment;              ///< Paragraph allocation, or zero without a cache.
static uint16_t cache_next;                 ///< Slot to replace on the next read miss.
static uint16_t cache_sectors[CACHE_SLOTS]; ///< Sector tags, with UINT16_MAX marking empty slots.
static uint16_t cache_lost; ///< Latched once the active diskette can no longer be verified.

void root_disk_cache_open(void) {
    if (volume_drive >= 0x80u || !bios_media_unchanged(volume_drive))
        return;
    cache_segment = arena_alloc(&kernel_arena, CACHE_SLOTS * (SECTOR_BYTES / 16u), CACHE_OWNER);
    for (unsigned slot = 0; slot < CACHE_SLOTS; ++slot)
        cache_sectors[slot] = UINT16_MAX;
    cache_next = 0;
}

void root_disk_cache_close(void) {
    if (cache_segment)
        arena_release(&kernel_arena, cache_segment, CACHE_OWNER);
    cache_segment = 0;
    cache_lost = 0;
}

uint16_t root_disk_ready(void) {
    if (cache_segment && !cache_lost && !bios_media_unchanged(volume_drive))
        cache_lost = 1;
    return !cache_lost;
}

/**
 * @brief Find a cached sector by its disk address.
 *
 * @param[in] sector Volume-relative sector to find.
 * @return Its cache slot or CACHE_SLOTS when absent.
 */
static uint16_t cached_slot(uint16_t sector) {
    if (sector == UINT16_MAX)
        return CACHE_SLOTS;
    for (uint16_t slot = 0; slot < CACHE_SLOTS; ++slot) {
        if (cache_sectors[slot] == sector)
            return slot;
    }
    return CACHE_SLOTS;
}

uint16_t root_disk_read(void *device, uint16_t sector, void *destination) {
    (void)device;
    if (!cache_segment)
        return disk_read(sector, destination, 0) == 1;
    if (!root_disk_ready())
        return 0;
    uint16_t slot = cached_slot(sector);
    if (slot < CACHE_SLOTS) {
        exec_copy_from(destination, cache_segment, slot * SECTOR_BYTES, SECTOR_BYTES);
        return 1;
    }

    int16_t status = disk_read(sector, destination, 1);
    if (status != 1) {
        if (status < 0)
            cache_lost = 1;
        return 0;
    }
    exec_copy_to(cache_segment, cache_next * SECTOR_BYTES, destination, SECTOR_BYTES);
    cache_sectors[cache_next] = sector;
    cache_next = (cache_next + 1u) % CACHE_SLOTS;
    return 1;
}

uint16_t root_disk_write(void *device, uint16_t sector, const void *source) {
    (void)device;
    if (!cache_segment)
        return disk_write(sector, source, 0) == 1;
    if (!root_disk_ready())
        return 0;

    int16_t status = disk_write(sector, source, 1);
    if (status < 0)
        cache_lost = 1;
    uint16_t slot = cached_slot(sector);
    // Let subsequent verification read the disk, even if BIOS accepted the write.
    if (slot < CACHE_SLOTS)
        cache_sectors[slot] = UINT16_MAX;
    return status == 1;
}
