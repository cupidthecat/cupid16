/**
 * @file fat_write.c
 * @brief Check publication and recovery against independently formatted FAT volumes.
 */
#include "fat_internal.h"

#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** @brief Failure to inject at a sector write boundary. */
enum fault {
    NONE,      ///< Write succeeds.
    REJECT,    ///< One transfer fails without reaching disk.
    LOST_ACK,  ///< One transfer reaches disk before an error is reported.
    POWER_LOSS ///< No code in the update runs after the sector boundary.
};

/** @brief Saved fixture and emulated sector device. */
static struct {
    uint8_t *source;
    uint8_t *image;
    uint32_t sectors;
    unsigned writes;
    unsigned fail_at;
    enum fault fault;
    jmp_buf interrupted;
} disk;

/** @brief Mount context reused across operations to exercise cache invalidation. */
static struct fat_volume volume;
/** @brief Deliberately spans two sectors and contains all byte values. */
static uint8_t data[929];

/** @brief Accumulate one copied file for byte-for-byte comparison. */
struct capture {
    uint8_t bytes[1024];
    unsigned size;
};

/** @brief Read a complete sector from the in-memory device. */
static int read_image(void *context, uint32_t sector, uint8_t *bytes) {
    (void)context;
    assert(sector < disk.sectors);
    memcpy(bytes, disk.image + (size_t)sector * FAT_SECTOR_BYTES, FAT_SECTOR_BYTES);
    return 0;
}

/** @brief Write a sector or simulate the selected failure at this boundary. */
static int write_image(void *context, uint32_t sector, const uint8_t *bytes) {
    int fault;
    (void)context;
    assert(sector > 0 && sector < disk.sectors);
    fault = ++disk.writes == disk.fail_at;
    if (fault && disk.fault == REJECT)
        return -1;
    memcpy(disk.image + (size_t)sector * FAT_SECTOR_BYTES, bytes, FAT_SECTOR_BYTES);
    if (fault && disk.fault == POWER_LOSS)
        longjmp(disk.interrupted, 1);
    return fault && disk.fault == LOST_ACK ? -1 : 0;
}

/** @brief Supply requested data from a deterministic binary payload. */
static enum fat_status read_data(void *context, uint8_t *bytes, uint16_t count) {
    unsigned *offset = context;
    assert(*offset + count <= sizeof data);
    memcpy(bytes, data + *offset, count);
    *offset += count;
    return FAT_OK;
}

/** @brief Save the bytes returned by the FAT reader. */
static enum fat_status collect(void *context, const uint8_t *bytes, uint16_t count) {
    struct capture *result = context;
    assert(result->size + count <= sizeof result->bytes);
    memcpy(result->bytes + result->size, bytes, count);
    result->size += count;
    return FAT_OK;
}

/** @brief Start a test with the tool-generated source image. */
static void fresh(void) {
    disk.fault = NONE;
    disk.fail_at = 0;
    disk.writes = 0;
    memcpy(disk.image, disk.source, (size_t)disk.sectors * FAT_SECTOR_BYTES);
    assert(fat_mount(&volume, read_image, 0, disk.sectors, 0) == FAT_OK);
}

/** @brief Mount the saved device as if the guest had started afresh. */
static void remount(void) {
    assert(fat_mount(&volume, read_image, 0, disk.sectors, 0) == FAT_OK);
}

/** @brief Read a named fixture and report whether it was published. */
static enum fat_status capture(const char *path, struct capture *output) {
    struct fat_entry entry;
    enum fat_status status = fat_lookup(&volume, path, &entry);
    output->size = 0;
    if (status == FAT_OK)
        status = fat_copy(&volume, &entry, collect, output);
    return status;
}

/** @brief Request a new file with the fixture data and a valid DOS timestamp. */
static enum fat_status create(char *path, uint32_t count) {
    unsigned offset = 0;
    enum fat_status status = fat_create(&volume, write_image, path, count,
                                        (struct fat_stamp){0x2861, 0x6440}, read_data, &offset);
    if (status == FAT_OK)
        assert(offset == count);
    return status;
}

/** @brief Check the new file has all its data and the original file is unchanged. */
static enum fat_status inspect(const char *path, const struct capture *existing) {
    struct capture result;
    enum fat_status status = capture(path, &result);
    if (status == FAT_OK) {
        assert(result.size == sizeof data);
        assert(memcmp(result.bytes, data, result.size) == 0);
    } else {
        assert(status == FAT_NOT_FOUND);
    }
    assert(capture("/docs/note.txt", &result) == FAT_OK);
    assert(result.size == existing->size);
    assert(memcmp(result.bytes, existing->bytes, result.size) == 0);
    return status;
}

/** @brief Check success and every write boundary for both directory publication modes. */
static void check_update(char *path, int expect_straddling) {
    struct capture existing;
    unsigned count, index;
    enum fault fault;

    fresh();
    assert(capture("/docs/note.txt", &existing) == FAT_OK);
    assert(create(path, sizeof data) == FAT_OK);
    count = disk.writes;
    assert(count > 2);
    remount();
    assert(inspect(path, &existing) == FAT_OK);
    if (expect_straddling) {
        struct fat_entry entry;
        assert(fat_lookup(&volume, path, &entry) == FAT_OK);
        assert(entry.cluster == 341);
    }

    for (fault = REJECT; fault <= POWER_LOSS; fault++) {
        for (index = 1; index <= count; ++index) {
            enum fat_status status;
            fresh();
            disk.fault = fault;
            disk.fail_at = index;
            if (setjmp(disk.interrupted) != 0) {
                remount();
                inspect(path, &existing);
                continue;
            }
            status = create(path, sizeof data);
            remount();
            if (status == FAT_OK)
                assert(inspect(path, &existing) == FAT_OK);
            else if (status == FAT_IO)
                assert(inspect(path, &existing) == FAT_NOT_FOUND);
            else {
                assert(status == FAT_NEEDS_CHECK);
                inspect(path, &existing);
            }
        }
    }
}

/** @brief Reject duplicates, invalid names, full storage and divergent FAT copies. */
static void check_rejections(void) {
    char existing[] = "/dOcS/nOtE.tXt";
    char proposed[] = "/LONGNAME.BIN";
    char invalid[] = "/TOO-LONG-FOR-FAT.BIN";
    size_t mirror;

    fresh();
    assert(create(existing, sizeof data) == FAT_EXISTS);
    assert(create(invalid, sizeof data) == FAT_BAD_PATH);
    assert(create(proposed, 0xffffffffu) == FAT_FULL);
    assert(disk.writes == 0);
    assert(volume.copies >= 2);
    mirror = (size_t)(volume.table + volume.table_sectors) * FAT_SECTOR_BYTES + 37;
    disk.image[mirror] ^= 1;
    assert(create(proposed, sizeof data) == FAT_NEEDS_CHECK);
    assert(disk.writes == 0);
}

/** @brief Mark all genuinely free entries bad without disturbing live files. */
static void occupy_free_space(void) {
    uint16_t cluster;
    for (cluster = 2; cluster <= volume.clusters + 1u; ++cluster) {
        uint32_t value;
        unsigned copy;
        size_t offset = (size_t)volume.table * FAT_SECTOR_BYTES + fat_link_offset(&volume, cluster);
        assert(fat_link_value(&volume, cluster, &value) == FAT_OK);
        if (value)
            continue;
        for (copy = 0; copy < volume.copies; ++copy) {
            uint8_t *entry = disk.image + offset;
            if (volume.format == FAT16) {
                entry[0] = 0xf7;
                entry[1] = 0xff;
            } else if (cluster & 1u) {
                entry[0] = (entry[0] & 0x0f) | 0x70;
                entry[1] = 0xff;
            } else {
                entry[0] = 0xf7;
                entry[1] = (entry[1] & 0xf0) | 0x0f;
            }
            offset += (size_t)volume.table_sectors * FAT_SECTOR_BYTES;
        }
    }
    volume.cached_table = 0;
}

/** @brief Exercise zero free clusters and zero-length files on full media. */
static void check_full(void) {
    char destination[] = "/SHORT.BIN";
    fresh();
    occupy_free_space();
    assert(create(destination, sizeof data) == FAT_FULL);
    assert(disk.writes == 0);
    assert(create(destination, 0) == FAT_OK);
}

/** @brief Run tests against one 512-byte-cluster fixture. */
static void check_fixture(const char *path, int fat16) {
    FILE *input = fopen(path, "rb");
    long length;
    char existing_dir[] = "/DOCS/EXPORTED.BIN";
    char growing_dir[] = "/FULL/EXPORTED.BIN";

    assert(input);
    assert(fseek(input, 0, SEEK_END) == 0);
    length = ftell(input);
    assert(length > 0 && (length % FAT_SECTOR_BYTES) == 0);
    disk.sectors = (uint32_t)(length / FAT_SECTOR_BYTES);
    rewind(input);
    disk.source = malloc((size_t)length);
    disk.image = malloc((size_t)length);
    assert(disk.image && disk.source);
    assert(fread(disk.source, 1, (size_t)length, input) == (size_t)length);
    assert(fclose(input) == 0);

    fresh();
    assert(volume.format == (fat16 ? FAT16 : FAT12) && volume.shift == 0);
    check_update(existing_dir, !fat16);
    check_update(growing_dir, 0);
    check_rejections();
    check_full();
    free(disk.source);
    free(disk.image);
}

/** @brief Take the FAT12 and FAT16 fixture paths from the test launcher. */
int main(int argc, char **argv) {
    unsigned i;
    assert(argc == 3);
    for (i = 0; i < sizeof data; ++i)
        data[i] = (uint8_t)(i ^ (i >> 1));
    check_fixture(argv[1], 0);
    check_fixture(argv[2], 1);
    puts("FAT write fault and power interruption tests passed.");
    return 0;
}
