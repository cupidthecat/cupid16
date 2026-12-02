/**
 * @file root_disk.c
 * @brief Exercise repeated boot diskette reads, writes and media changes.
 */

#include "Storage/root_disk.h"
#include "arena.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SECTOR_BYTES 512u
#define SECTORS 64u
#define TEST_SEGMENT 0x3000u

struct arena kernel_arena;
uint8_t volume_drive;

static uint8_t disk[SECTORS][SECTOR_BYTES];
static uint8_t memory[SECTORS * SECTOR_BYTES];
static uint16_t allocation, owner;
static unsigned budget, reads, writes;
static uint16_t same_diskette = 1;
static int16_t read_status = 1, write_status = 1;

/** @brief Supply a bounded conventional memory allocation for the cache. */
uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t tag) {
    assert(arena == &kernel_arena && !allocation && tag);
    if (paragraphs > budget)
        return 0;
    allocation = paragraphs;
    owner = tag;
    return TEST_SEGMENT;
}

/** @brief Verify that teardown releases the same allocation. */
uint16_t arena_release(struct arena *arena, uint16_t segment, uint16_t tag) {
    assert(arena == &kernel_arena && allocation && segment == TEST_SEGMENT && tag == owner);
    allocation = 0;
    return 1;
}

/** @brief Return the scripted BIOS diskette check. */
uint16_t bios_media_unchanged(uint16_t drive) {
    assert(drive == 0);
    return same_diskette;
}

/** @brief Copy into the cache allocation without crossing its bounds. */
void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count) {
    assert(segment == TEST_SEGMENT && offset + count <= allocation * 16u);
    memcpy(memory + offset, data, count);
}

/** @brief Copy from the cache allocation without crossing its bounds. */
void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count) {
    assert(segment == TEST_SEGMENT && offset + count <= allocation * 16u);
    memcpy(data, memory + offset, count);
}

/** @brief Count physical reads and return the scripted outcome. */
int16_t disk_read(uint16_t sector, void *destination, uint16_t guarded) {
    assert(sector < SECTORS && guarded == (allocation != 0));
    ++reads;
    if (read_status == 1)
        memcpy(destination, disk[sector], SECTOR_BYTES);
    return read_status;
}

/** @brief Model a write whose completion can be ambiguous to the caller. */
int16_t disk_write(uint16_t sector, const void *source, uint16_t guarded) {
    assert(sector < SECTORS && guarded == (allocation != 0));
    ++writes;
    if (write_status >= 0)
        memcpy(disk[sector], source, SECTOR_BYTES);
    return write_status;
}

/** @brief Check locality, visibility of writes, fallback and diskette loss. */
int main(void) {
    uint8_t buffer[SECTOR_BYTES];
    static const uint16_t metadata[] = {2, 3, 4, 6, 8, 9, 35, 36, 49, 50, 53, 54};
    const unsigned metadata_count = sizeof metadata / sizeof metadata[0];
    for (unsigned sector = 0; sector < SECTORS; ++sector)
        memset(disk[sector], sector, SECTOR_BYTES);

    root_disk_cache_open();
    assert(root_disk_read(0, 2, buffer) && root_disk_read(0, 2, buffer) && reads == 2);
    root_disk_cache_close();
    budget = sizeof memory / 16u;
    same_diskette = 0;
    root_disk_cache_open();
    assert(root_disk_read(0, 2, buffer) && root_disk_read(0, 2, buffer) && reads == 4);
    root_disk_cache_close();

    same_diskette = 1;
    root_disk_cache_open();
    reads = 0;
    for (unsigned round = 0; round < 100; ++round) {
        for (unsigned index = 0; index < metadata_count; ++index) {
            uint16_t sector = metadata[index];
            assert(root_disk_read(0, sector, buffer) &&
                   !memcmp(buffer, disk[sector], sizeof buffer));
        }
    }
    assert(reads == metadata_count);

    memset(buffer, 0x7a, sizeof buffer);
    assert(root_disk_write(0, 2, buffer) && writes == 1);
    assert(!memcmp(disk[2], buffer, sizeof buffer));
    assert(root_disk_read(0, 2, buffer) && buffer[0] == 0x7a && reads == metadata_count + 1u);
    write_status = 0;
    memset(buffer, 0x7b, sizeof buffer);
    assert(!root_disk_write(0, 2, buffer) && writes == 2);
    assert(root_disk_read(0, 2, buffer) && buffer[0] == 0x7b && reads == metadata_count + 2u);

    same_diskette = 0;
    assert(!root_disk_ready() && !root_disk_read(0, 2, buffer));
    same_diskette = 1;
    assert(!root_disk_write(0, 2, buffer) && writes == 2);
    root_disk_cache_close();
    disk[2][0] = 0x7c;
    root_disk_cache_open();
    assert(root_disk_read(0, 2, buffer) && buffer[0] == 0x7c);

    read_status = -1;
    assert(!root_disk_read(0, 3, buffer) && !root_disk_ready());
    assert(!root_disk_read(0, 2, buffer));
    root_disk_cache_close();
    read_status = 1;
    root_disk_cache_open();
    write_status = -1;
    assert(!root_disk_write(0, 2, buffer) && !root_disk_ready());
    root_disk_cache_close();

    puts("Boot diskette cache, write-through and media change checks passed");
    return 0;
}
