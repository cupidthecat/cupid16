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
    NONE,       ///< Write succeeds.
    REJECT,     ///< One transfer fails without reaching disk.
    LOST_ACK,   ///< One transfer reaches disk before an error is reported.
    POWER_LOSS, ///< No code in the update runs after the sector boundary.
    REMOVED,    ///< The current write and all subsequent I/O fail until reinsertion.
};

/** @brief Saved fixture and emulated sector device. */
static struct {
    uint8_t *source;
    uint8_t *image;
    uint32_t sectors;
    unsigned writes;
    unsigned fail_at;
    int removed;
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
    if (disk.removed)
        return -1;
    memcpy(bytes, disk.image + (size_t)sector * FAT_SECTOR_BYTES, FAT_SECTOR_BYTES);
    return 0;
}

/** @brief Write a sector or simulate the selected failure at this boundary. */
static int write_image(void *context, uint32_t sector, const uint8_t *bytes) {
    int fault;
    (void)context;
    assert(sector > 0 && sector < disk.sectors);
    fault = ++disk.writes == disk.fail_at;
    if (fault && disk.fault == REMOVED)
        disk.removed = 1;
    if (disk.removed)
        return -1;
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
    disk.removed = 0;
    disk.writes = 0;
    memcpy(disk.image, disk.source, (size_t)disk.sectors * FAT_SECTOR_BYTES);
    assert(fat_mount(&volume, read_image, 0, disk.sectors, 0) == FAT_OK);
}

/** @brief Mount the saved device as if the guest had started afresh. */
static void remount(void) {
    disk.removed = 0;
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

/** @brief Check recoverable failures restored every allocation table byte. */
static void check_original_tables(void) {
    size_t offset = (size_t)volume.table * FAT_SECTOR_BYTES;
    size_t count = (size_t)volume.table_sectors * volume.copies * FAT_SECTOR_BYTES;
    assert(memcmp(disk.image + offset, disk.source + offset, count) == 0);
}

/** @brief Check success and every write boundary for both directory publication modes. */
static void check_update(char *path, uint32_t expected_first) {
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
    if (expected_first) {
        struct fat_entry entry;
        assert(fat_lookup(&volume, path, &entry) == FAT_OK);
        assert(entry.cluster == expected_first);
    }

    for (fault = REJECT; fault <= REMOVED; fault++) {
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
            else if (status == FAT_IO) {
                assert(inspect(path, &existing) == FAT_NOT_FOUND);
                if (fault != REMOVED)
                    check_original_tables();
            } else {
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
    char invalid[] = "/BAD|NAME.BIN";
    char invalid_utf8[] = "/Broken \xed\xa0\x80.txt";
    char trailing[] = "/Trailing space ";
    size_t mirror;

    fresh();
    assert(create(existing, sizeof data) == FAT_EXISTS);
    assert(create(invalid, sizeof data) == FAT_BAD_PATH);
    assert(create(invalid_utf8, sizeof data) == FAT_BAD_PATH);
    assert(create(trailing, sizeof data) == FAT_BAD_PATH);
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
    uint32_t cluster;
    for (cluster = 2; cluster <= volume.clusters + 1u; ++cluster) {
        uint32_t value;
        unsigned copy;
        size_t offset = (size_t)volume.table * FAT_SECTOR_BYTES + fat_link_offset(&volume, cluster);
        assert(fat_link_value(&volume, cluster, &value) == FAT_OK);
        if (value)
            continue;
        for (copy = 0; copy < volume.copies; ++copy) {
            uint8_t *entry = disk.image + offset;
            if (volume.format == FAT32) {
                entry[0] = 0xf7;
                entry[1] = entry[2] = 0xff;
                entry[3] |= 0x0f;
            } else if (volume.format == FAT16) {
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

/** @brief A fixed root needs enough consecutive slots for a complete name. */
static void check_fixed_root(void) {
    char destination[] = "/Needs three directory records.txt";
    fresh();
    uint8_t *root = disk.image + (size_t)volume.root * FAT_SECTOR_BYTES;
    unsigned first = 0;
    while (first < volume.root_entries && root[first * 32u])
        ++first;
    assert(first + 2u < volume.root_entries);
    for (unsigned index = first; index < volume.root_entries; ++index) {
        uint8_t *record = root + index * 32u;
        memset(record, 0, 32);
        if ((index - first) & 1u) {
            char stem[9];
            assert(snprintf(stem, sizeof stem, "E%07u", index) == 8);
            memcpy(record, stem, 8);
            memcpy(record + 8, "BIN", 3);
            record[11] = 0x20;
        } else {
            record[0] = 0xe5;
        }
    }
    assert(create(destination, sizeof data) == FAT_FULL);
    assert(disk.writes == 0);
}

/** @brief Write two long names that collide in the first six characters and extension. */
static void check_aliases(void) {
    char original[] = "/DOCS/CUPID1~1.TXT";
    char first[] = "/DOCS/Cupid16 café.txt";
    char second[] = "/DOCS/Cupid16 😀 copy.txt";
    struct fat_entry entry;

    fresh();
    assert(create(original, 0) == FAT_OK);
    assert(create(first, sizeof data) == FAT_OK);
    assert(create(second, sizeof data) == FAT_OK);
    assert(create(second, sizeof data) == FAT_EXISTS);
    remount();
    assert(fat_lookup(&volume, first, &entry) == FAT_OK);
    assert(strcmp(entry.name, "CUPID1~2.TXT") == 0);
    assert(fat_lookup(&volume, "/DOCS/CUPID1~3.TXT", &entry) == FAT_OK);
    assert(strcmp(entry.long_name, second + sizeof "/DOCS") == 0);
}

/** @brief Run tests against one 512-byte-cluster fixture. */
static void check_fixture(const char *path, enum fat_format format) {
    FILE *input = fopen(path, "rb");
    long length;
    char existing_dir[] = "/DOCS/EXPORTED.BIN";
    char growing_dir[] = "/FULL/EXPORTED.BIN";
    char long_name[sizeof "/FULL/" + FAT_LONG_NAME_UNITS];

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
    assert(volume.format == format && volume.shift == 0);
    check_update(existing_dir, format == FAT12 ? 341u : format == FAT32 ? 66047u : 0u);
    check_update(growing_dir, 0);
    memcpy(long_name, "/FULL/", sizeof "/FULL/" - 1u);
    memset(long_name + sizeof "/FULL/" - 1u, 'N', FAT_LONG_NAME_UNITS - 4u);
    memcpy(long_name + sizeof long_name - sizeof ".TXT", ".TXT", sizeof ".TXT");
    check_update(long_name, 0);
    check_rejections();
    check_full();
    if (format != FAT32)
        check_fixed_root();
    check_aliases();
    free(disk.source);
    free(disk.image);
}

/** @brief Take the independently formatted FAT fixtures from the test launcher. */
int main(int argc, char **argv) {
    unsigned i;
    assert(argc == 4);
    for (i = 0; i < sizeof data; ++i)
        data[i] = (uint8_t)(i ^ (i >> 1));
    check_fixture(argv[1], FAT12);
    check_fixture(argv[2], FAT16);
    check_fixture(argv[3], FAT32);
    puts("FAT write fault and power interruption tests passed.");
    return 0;
}
