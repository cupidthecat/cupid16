/**
 * @file Tests/minix.c
 * @brief Tests MINIX and descriptor behavior with a file-backed sector device.
 */

#include "minix.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief File backing the simulated sector device.
 */
static FILE *disk;
/**
 * @brief Original read-only fixture copied before mutation tests.
 */
static FILE *fixture;
/**
 * @brief Mount state for the current test image.
 */
static struct minix_volume volume;
/**
 * @brief Sector selected for a simulated read failure, or UINT16_MAX.
 */
static uint16_t failed_sector = UINT16_MAX;
/**
 * @brief Count of sector read attempts.
 */
static unsigned reads;
/**
 * @brief Count of sector write attempts since copying the fixture.
 */
static unsigned writes;
/**
 * @brief One-based write attempt to fail, or zero for normal writes.
 */
static unsigned fail_write;

/**
 * @brief Read one sector unless the fixture injects a read failure.
 *
 * @param[in] sector Zero-based sector number in the disk image.
 * @param[out] destination Buffer for 512 bytes.
 * @return Nonzero if all 512 bytes were read.
 */
static uint16_t read_sector(void *device, uint16_t sector, void *destination) {
    (void)device;
    ++reads;
    return sector != failed_sector && fseek(disk, (long)sector * 512L, SEEK_SET) == 0 &&
           fread(destination, 1, 512, disk) == 512;
}

/**
 * @brief Write one sector unless the fixture injects a write failure.
 *
 * @param[in] sector Zero-based sector number in the disk image.
 * @param[in] source Source of 512 bytes.
 * @return Nonzero if all 512 bytes were written.
 */
static uint16_t write_sector(void *device, uint16_t sector, const void *source) {
    (void)device;
    ++writes;
    return writes != fail_write && fseek(disk, (long)sector * 512L, SEEK_SET) == 0 &&
           fwrite(source, 1, 512, disk) == 512;
}

/**
 * @brief Create a writable temporary copy and reset write-failure injection.
 */
static void copy_fixture(void)
{
    uint8_t bytes[1024];
    size_t count;

    disk = tmpfile();
    assert(disk != NULL);
    rewind(fixture);
    while ((count = fread(bytes, 1, sizeof bytes, fixture)) != 0) {
        assert(fwrite(bytes, 1, count, disk) == count);
    }
    assert(!ferror(fixture));
    writes = fail_write = 0;
}

/**
 * @brief Mount the current fixture with both sector callbacks enabled.
 */
static void open_writable(void)
{
    assert(minix_mount(&volume, 2880, 0, read_sector, write_sector) == MINIX_OK);
}

/**
 * @brief Check the length and prefix of a contiguous file span.
 *
 * @param[in] inode File inode to read.
 * @param[in] position Byte offset at which to begin.
 * @param[in] expected Expected prefix.
 * @param[in] length Prefix length in bytes.
 * @param[in] expected_count Expected total span in bytes.
 */
static void expect_bytes(const struct minix_inode *inode, uint32_t position,
                         const char *expected, size_t length, uint16_t expected_count)
{
    const uint8_t *data;
    uint16_t count;

    assert(minix_read(&volume, inode, position, &data, &count) == MINIX_OK);
    assert(count == expected_count);
    assert(length <= count);
    assert(memcmp(data, expected, length) == 0);
}

/**
 * @brief Verify that the allocation bit for a released zone is clear.
 *
 * @param[in] zone Physical zone number.
 */
static void expect_free_zone(uint16_t zone)
{
    uint16_t bit = zone - volume.first_data + 1u;
    uint8_t map[512];

    assert(read_sector(0, volume.zone_map * 2 + bit / 4096u, map));
    assert((map[(bit / 8u) % sizeof map] & (1u << (bit % 8u))) == 0);
}

/**
 * @brief Check the inode, directory entry and data after creating and
 * extending a file.
 */
static void check_creation(void)
{
    struct minix_inode inode;
    struct minix_inode directory;
    uint8_t initial[1020];
    const uint8_t suffix[] = "12345678";
    const uint8_t *data;
    uint16_t count;
    uint16_t original;
    uint32_t directory_size;

    copy_fixture();
    open_writable();
    memset(initial, 'a', sizeof initial);
    assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
    directory_size = directory.size;
    assert(minix_append(&volume, &directory, "notes", initial, sizeof initial) == MINIX_OK);
    assert(minix_lookup(&volume, "/etc/notes", &inode) == MINIX_OK);
    assert(inode.size == sizeof initial);
    original = inode.zones[0];
    assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
    assert(directory.size == directory_size);
    assert(minix_append(&volume, &directory, "notes", suffix, sizeof suffix - 1) == MINIX_OK);

    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, "/etc/notes", &inode) == MINIX_OK);
    assert(inode.size == 1028 && inode.zones[0] != original && inode.zones[1] != 0);
    expect_bytes(&inode, 0, (const char *)initial, sizeof initial, 1024);
    expect_bytes(&inode, 1020, "1234", 4, 4);
    expect_bytes(&inode, 1024, "5678", 4, 4);
    expect_free_zone(original);

    assert(minix_lookup(&volume, "/full", &directory) == MINIX_OK);
    assert(directory.size == MINIX_BLOCK_SIZE);
    assert(minix_append(&volume, &directory, "new", 0, 0) == MINIX_OK);
    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, "/full", &directory) == MINIX_OK);
    assert(directory.size == MINIX_BLOCK_SIZE + 32 && directory.zones[1] != 0);
    assert(minix_lookup(&volume, "/full/entry29", &inode) == MINIX_OK);
    assert(minix_lookup(&volume, "/full/new", &inode) == MINIX_OK);
    assert(minix_read(&volume, &inode, 0, &data, &count) == MINIX_END);
    assert(fclose(disk) == 0);
}

/**
 * @brief Inject write failures during append and inspect the resulting volume.
 */
static void check_interrupted_append(void)
{
    const uint8_t suffix[] = "again\n";
    const char expected[] = "Welcome to the Cupid16 data floppy.\nagain\n";
    struct minix_inode directory;
    struct minix_inode inode;
    unsigned total;
    unsigned stop;

    copy_fixture();
    open_writable();
    assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
    assert(minix_append(&volume, &directory, "welcome", suffix, sizeof suffix - 1) == MINIX_OK);
    total = writes;
    assert(total > 1);
    assert(fclose(disk) == 0);

    for (stop = 1; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
        fail_write = stop;
        assert(minix_append(&volume, &directory, "welcome", suffix, sizeof suffix - 1) == MINIX_IO);
        assert(writes == stop);
        open_writable();
        assert(volume.state == (stop == 1 ? 1 : 0));
        assert(minix_lookup(&volume, "/etc/welcome", &inode) == MINIX_OK);
        assert(inode.size == 36 || inode.size == sizeof expected - 1);
        expect_bytes(&inode, 0, expected, (size_t)inode.size, (uint16_t)inode.size);
        if (stop != 1) {
            assert(minix_append(&volume, &directory, "welcome", suffix, sizeof suffix - 1) == MINIX_UNCLEAN);
            assert(writes == stop);
        }
        assert(fclose(disk) == 0);
    }
}

/**
 * @brief Check the volume states and space limits that prevent writes.
 */
static void check_write_refusals(void)
{
    const uint8_t byte = 'x';
    const uint8_t suffix[] = "12345678";
    struct minix_inode directory;
    struct minix_inode inode;
    uint8_t full[1024];

    copy_fixture();
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
    assert(minix_append(&volume, &directory, "empty", &byte, 1) == MINIX_READ_ONLY);
    open_writable();
    assert(minix_lookup(&volume, "/etc/sparse", &inode) == MINIX_OK);
    volume.max_size = inode.size;
    assert(minix_append(&volume, &directory, "sparse", &byte, 1) == MINIX_LIMIT);
    memset(full, 0xff, sizeof full);
    assert(fseek(disk, (long)volume.zone_map * 1024L, SEEK_SET) == 0);
    assert(fwrite(full, 1, sizeof full, disk) == sizeof full);
    open_writable();
    assert(minix_append(&volume, &directory, "empty", &byte, 1) == MINIX_NO_SPACE);
    assert(writes == 0 && volume.state == 1);

    // Leave room for the data blocks but not the new indirect table.
    full[0] &= (uint8_t)~((1u << 2) | (1u << 3));
    assert(fseek(disk, (long)volume.zone_map * 1024L, SEEK_SET) == 0);
    assert(fwrite(full, 1, sizeof full, disk) == sizeof full);
    open_writable();
    assert(minix_append(&volume, &directory, "edge", suffix, sizeof suffix - 1) == MINIX_NO_SPACE);
    assert(writes == 0 && volume.state == 1);
    assert(minix_lookup(&volume, "/etc/edge", &inode) == MINIX_OK);
    expect_bytes(&inode, inode.size - 4, "edge", 4, 4);
    assert(fclose(disk) == 0);
}

/**
 * @brief Append across a zone boundary and check the replacement mapping.
 *
 * @param[in] path Fixture file to extend.
 * @param[in] tail Expected bytes at the old end of the file and start of the
 *     append.
 * @param[in] zone_slot Inode slot for the new indirect tree.
 * @param[in] old_table Old table expected to be free, or zero if absent.
 */
static void check_boundary(const char *path, const char *tail, unsigned zone_slot,
                           uint16_t old_table)
{
    const uint8_t suffix[] = "12345678";
    struct minix_inode directory;
    struct minix_inode inode;
    uint32_t size;

    copy_fixture();
    open_writable();
    assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
    assert(minix_lookup(&volume, path, &inode) == MINIX_OK);
    size = inode.size;
    assert(minix_append(&volume, &directory, path + 5, suffix, sizeof suffix - 1) == MINIX_OK);
    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, path, &inode) == MINIX_OK);
    assert(inode.size == size + 8 && inode.zones[zone_slot] != 0);
    expect_bytes(&inode, size - 4, tail, 8, 8);
    expect_bytes(&inode, size + 4, "5678", 4, 4);
    if (old_table != 0) {
        expect_free_zone(old_table);
    }
    assert(fclose(disk) == 0);
}

/**
 * @brief Grow a directory into indirect blocks and verify the inserted entry.
 */
static void check_indirect_directory(void)
{
    struct minix_inode directory;
    struct minix_inode inode;

    copy_fixture();
    open_writable();
    assert(minix_lookup(&volume, "/large", &directory) == MINIX_OK);
    assert(directory.size == 7ul * MINIX_BLOCK_SIZE);
    assert(minix_append(&volume, &directory, "new", (const uint8_t *)"x", 1) == MINIX_OK);
    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, "/large", &directory) == MINIX_OK);
    assert(directory.size == 7ul * MINIX_BLOCK_SIZE + 32 && directory.zones[7] != 0);
    assert(minix_lookup(&volume, "/large/file221", &inode) == MINIX_OK);
    assert(minix_lookup(&volume, "/large/new", &inode) == MINIX_OK);
    expect_bytes(&inode, 0, "x", 1, 1);
    assert(fclose(disk) == 0);
}

/**
 * @brief Inject sector failures while extending an indirect zone tree.
 */
static void check_interrupted_indirect(void)
{
    const uint8_t suffix[] = " again";
    struct minix_inode directory;
    struct minix_inode inode;
    uint32_t position = (7ul + 512ul) * MINIX_BLOCK_SIZE;
    unsigned total;
    unsigned stop;

    copy_fixture();
    open_writable();
    assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
    assert(minix_append(&volume, &directory, "sparse", suffix, sizeof suffix - 1) == MINIX_OK);
    total = writes;
    assert(fclose(disk) == 0);
    for (stop = 1; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(minix_lookup(&volume, "/etc", &directory) == MINIX_OK);
        fail_write = stop;
        assert(minix_append(&volume, &directory, "sparse", suffix, sizeof suffix - 1) == MINIX_IO);
        assert(writes == stop);
        open_writable();
        assert(volume.state == (stop == 1 ? 1 : 0));
        assert(minix_lookup(&volume, "/etc/sparse", &inode) == MINIX_OK);
        assert(inode.size == position + 6 || inode.size == position + 12);
        expect_bytes(&inode, 7ul * MINIX_BLOCK_SIZE, "single", 6, 1024);
        expect_bytes(&inode, position, "double again", (size_t)(inode.size - position),
                     (uint16_t)(inode.size - position));
        assert(fclose(disk) == 0);
    }
}

/**
 * @brief Check the on-disk state after failed writes during creation.
 */
static void check_interrupted_creation(void)
{
    const uint8_t byte = 'x';
    struct minix_inode directory;
    struct minix_inode inode;
    unsigned total;
    unsigned stop;

    copy_fixture();
    open_writable();
    assert(minix_lookup(&volume, "/full", &directory) == MINIX_OK);
    assert(minix_append(&volume, &directory, "new", &byte, 1) == MINIX_OK);
    total = writes;
    assert(total > 1);
    assert(fclose(disk) == 0);

    for (stop = 1; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(minix_lookup(&volume, "/full", &directory) == MINIX_OK);
        fail_write = stop;
        assert(minix_append(&volume, &directory, "new", &byte, 1) == MINIX_IO);
        assert(writes == stop);
        open_writable();
        assert(volume.state == (stop == 1 ? 1 : 0));
        assert(minix_lookup(&volume, "/full/entry29", &inode) == MINIX_OK);
        if (stop == total) {
            assert(minix_lookup(&volume, "/full/new", &inode) == MINIX_OK);
            expect_bytes(&inode, 0, "x", 1, 1);
        } else {
            assert(minix_lookup(&volume, "/full/new", &inode) == MINIX_MISSING);
        }
        assert(fclose(disk) == 0);
    }
}

/**
 * @brief Verify directory iteration and invalid directory access.
 */
static void check_directory_reads(void)
{
    struct minix_inode directory;
    struct vfs_dirent entry;
    uint32_t position = 0;
    unsigned before;
    unsigned index;

    disk = fixture;
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(minix_lookup(&volume, "/full", &directory) == MINIX_OK);
    before = reads;
    for (index = 0; index < 32; ++index) {
        assert(minix_next(&volume, &directory, &position, &entry) == MINIX_OK);
    }
    assert(minix_next(&volume, &directory, &position, &entry) == MINIX_END);
    // Two sectors for the directory and at most one from each map.
    assert(reads - before <= 4);
}

/**
 * @brief Check independent opens, seek bounds and reads spanning blocks.
 */
static void check_descriptors(void)
{
    struct vfs_table table = {0};
    uint32_t position;
    uint16_t first;
    uint16_t second;
    uint16_t count;
    uint16_t index;
    uint8_t bytes[16];

    disk = fixture;
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(vfs_open(&table, "/etc/welcome", &first) == VFS_UNMOUNTED);
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_BUSY);
    assert(vfs_open(&table, "/etc", &first) == VFS_NOT_FILE);
    assert(vfs_open(&table, "/missing", &first) == VFS_NOT_FOUND);
    assert(vfs_open(&table, "/etc/welcome", &first) == VFS_OK && first == 0);
    assert(vfs_open(&table, "/etc/welcome", &second) == VFS_OK && second == 1);
    assert(vfs_unmount(&table) == VFS_BUSY);
    assert(vfs_read(&table, first, bytes, 7, &count) == VFS_OK && count == 7);
    assert(memcmp(bytes, "Welcome", count) == 0);
    assert(vfs_read(&table, second, bytes, 3, &count) == VFS_OK && count == 3);
    assert(memcmp(bytes, "Wel", count) == 0);
    assert(vfs_seek(&table, first, -2, VFS_FROM_CURRENT, &position) == VFS_OK && position == 5);
    assert(vfs_seek(&table, first, -7, VFS_FROM_END, &position) == VFS_OK && position == 29);
    assert(vfs_seek(&table, first, INT32_MIN, VFS_FROM_CURRENT, &position) == VFS_BAD_SEEK);
    assert(vfs_read(&table, first, bytes, sizeof bytes, &count) == VFS_OK && count == 7);
    assert(memcmp(bytes, "loppy.\n", count) == 0);
    assert(vfs_read(&table, first, bytes, 1, &count) == VFS_END && count == 0);
    assert(vfs_read(&table, first, bytes, 0, &count) == VFS_OK && count == 0);
    assert(vfs_seek(&table, first, INT32_MAX, VFS_FROM_START, &position) == VFS_OK);
    assert(vfs_seek(&table, first, INT32_MAX, VFS_FROM_CURRENT, &position) == VFS_OK);
    assert(vfs_seek(&table, first, 1, VFS_FROM_CURRENT, &position) == VFS_OK && position == UINT32_MAX);
    assert(vfs_seek(&table, first, 1, VFS_FROM_CURRENT, &position) == VFS_BAD_SEEK);
    assert(vfs_seek(&table, first, -1, VFS_FROM_CURRENT, &position) == VFS_OK && position == UINT32_MAX - 1);
    assert(vfs_read(&table, first, bytes, 1, &count) == VFS_END && count == 0);
    assert(vfs_close(&table, first) == VFS_OK);
    assert(vfs_read(&table, first, bytes, 1, &count) == VFS_BAD_DESCRIPTOR && count == 0);
    assert(vfs_close(&table, second) == VFS_OK);

    assert(vfs_open(&table, "/etc/edge", &first) == VFS_OK && first == 0);
    assert(vfs_seek(&table, first, 6 * 1024 - 2, VFS_FROM_START, &position) == VFS_OK);
    failed_sector = 79;
    assert(vfs_read(&table, first, bytes, 4, &count) == VFS_OK && count == 2);
    assert(bytes[0] == 0 && bytes[1] == 0);
    assert(vfs_read(&table, first, bytes, 4, &count) == VFS_IO && count == 0);
    failed_sector = UINT16_MAX;
    assert(vfs_read(&table, first, bytes, 4, &count) == VFS_OK && count == 4);
    assert(vfs_close(&table, first) == VFS_OK);

    for (index = 0; index < VFS_DESCRIPTOR_COUNT; ++index) {
        assert(vfs_open(&table, "/etc/empty", &first) == VFS_OK && first == index);
    }
    assert(vfs_open(&table, "/etc/empty", &first) == VFS_TABLE_FULL);
    for (index = 0; index < VFS_DESCRIPTOR_COUNT; ++index) {
        assert(vfs_close(&table, index) == VFS_OK);
    }
    assert(vfs_unmount(&table) == VFS_OK);
    assert(vfs_unmount(&table) == VFS_UNMOUNTED);
}

/**
 * @brief Check that truncation releases detached zones and preserves the
 * directory entry.
 */
static void check_truncate(void)
{
    static const uint16_t zones[] = {30, 31, 32, 33, 34, 35};
    struct vfs_table table = {0};
    struct minix_inode inode;
    uint16_t descriptor, reader;
    uint32_t position;
    unsigned index, stop, total;

    copy_fixture();
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_open(&table, "/etc/sparse", &reader) == VFS_OK);
    assert(vfs_open_mode(&table, "/etc/sparse", VFS_WRITE | VFS_TRUNCATE, 0, &descriptor) == VFS_OK);
    total = writes;
    assert(vfs_close(&table, descriptor) == VFS_OK);
    assert(vfs_seek(&table, reader, 0, VFS_FROM_END, &position) == VFS_OK && position == 0);
    assert(vfs_close(&table, reader) == VFS_OK);
    assert(vfs_unmount(&table) == VFS_OK);
    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, "/etc/sparse", &inode) == MINIX_OK && inode.size == 0);
    for (index = 0; index < sizeof zones / sizeof zones[0]; ++index) {
        expect_free_zone(zones[index]);
    }
    assert(fclose(disk) == 0);
    for (stop = 1; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        fail_write = stop;
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        assert(vfs_open_mode(&table, "/etc/sparse", VFS_WRITE | VFS_TRUNCATE, 0, &descriptor) == VFS_IO);
        assert(writes == stop);
        assert(vfs_unmount(&table) == VFS_OK);
        open_writable();
        assert(volume.state == (stop == 1 ? 1 : 0));
        assert(minix_lookup(&volume, "/etc/sparse", &inode) == MINIX_OK);
        assert(inode.size == (stop <= 2 ? (7ul + 512ul) * MINIX_BLOCK_SIZE + 6 : 0));
        assert(minix_lookup(&volume, "/etc/welcome", &inode) == MINIX_OK);
        expect_bytes(&inode, 0, "Welcome", 7, 36);
        assert(fclose(disk) == 0);
    }
}

/**
 * @brief Verify dot entries, parent links and removal errors.
 */
static void check_directory_changes(void)
{
    const char *name = "/etc/work/";
    struct vfs_table table = {0};
    struct minix_inode parent, child, reused;
    struct vfs_dirent entry;
    uint32_t position = 0;
    vfs_ino_t cwd = 0;
    uint16_t old_links, descriptor;

    copy_fixture();
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(minix_lookup(&volume, "/etc", &parent) == MINIX_OK);
    old_links = parent.links;
    assert(vfs_mkdir(&table, 0, name, 0751) == VFS_OK);
    assert(vfs_mkdir(&table, 0, name, 0700) == VFS_EXISTS);
    assert(vfs_mkdir(&table, 0, "/etc/welcome/next", 0700) == VFS_NOT_DIRECTORY);
    assert(vfs_mkdir(&table, 0, "/missing/next", 0700) == VFS_NOT_FOUND);
    assert(minix_lookup(&volume, name, &child) == MINIX_OK);
    assert(child.mode == 0040751 && child.links == 2 && child.size == 64);
    assert(minix_lookup(&volume, "/etc", &parent) == MINIX_OK && parent.links == old_links + 1u);
    assert(minix_next(&volume, &child, &position, &entry) == MINIX_OK);
    assert(entry.inode == child.number && strcmp(entry.name, ".") == 0);
    assert(minix_next(&volume, &child, &position, &entry) == MINIX_OK);
    assert(entry.inode == parent.number && strcmp(entry.name, "..") == 0);
    assert(minix_next(&volume, &child, &position, &entry) == MINIX_END);
    assert(vfs_open_at(&table, 0, name, VFS_DIRECTORY, 0, &descriptor) == VFS_OK);
    assert(vfs_rmdir(&table, 0, name, 0) == VFS_BUSY);
    assert(vfs_close(&table, descriptor) == VFS_OK);
    assert(vfs_chdir(&table, &cwd, name) == VFS_OK);
    assert(vfs_rmdir(&table, cwd, "/etc/work", 0) == VFS_BUSY);
    assert(vfs_mkdir(&table, cwd, "sub", 0700) == VFS_OK);
    assert(vfs_rmdir(&table, 0, name, 0) == VFS_NOT_EMPTY);
    assert(vfs_rmdir(&table, cwd, "sub//", 0) == VFS_OK);
    assert(vfs_rmdir(&table, 0, name, 0) == VFS_OK);
    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, "/etc", &parent) == MINIX_OK && parent.links == old_links);
    assert(minix_lookup(&volume, name, &reused) == MINIX_MISSING);
    expect_free_zone(child.zones[0]);
    assert(vfs_mkdir(&table, 0, name, 0700) == VFS_OK);
    assert(minix_lookup(&volume, name, &reused) == MINIX_OK);
    assert(reused.number == child.number && reused.zones[0] == child.zones[0]);
    assert(vfs_unmount(&table) == VFS_OK);
    assert(fclose(disk) == 0);
}

/**
 * @brief Simulate each sector-write failure while changing a directory past
 * the direct blocks.
 *
 * @param[in] remove Nonzero to inject failures during removal, zero during
 *     creation.
 */
static void check_interrupted_directory(int remove)
{
    const char *name = "/large/work";
    struct vfs_table table = {0};
    struct minix_inode inode;
    enum minix_status found;
    enum vfs_status changed;
    unsigned stop, total = 0;

    for (stop = 0; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        if (remove) {
            assert(vfs_mkdir(&table, 0, name, 0755) == VFS_OK);
        }
        writes = 0;
        fail_write = stop;
        changed = remove ? vfs_rmdir(&table, 0, name, 0) : vfs_mkdir(&table, 0, name, 0755);
        if (stop == 0) {
            assert(changed == VFS_OK);
            total = writes;
        } else {
            assert(changed == VFS_IO && writes == stop);
        }
        open_writable();
        assert(volume.state == (stop <= 1 ? 1 : 0));
        found = minix_lookup(&volume, name, &inode);
        if (stop == 0) {
            assert(found == (remove ? MINIX_MISSING : MINIX_OK));
        } else if (stop == 1) {
            assert(found == (remove ? MINIX_OK : MINIX_MISSING));
        } else {
            assert(found == MINIX_OK || found == MINIX_MISSING);
        }
        if (found == MINIX_OK) {
            assert(inode.links == 2 && inode.size == 64);
            assert(minix_lookup(&volume, "/large/work/../file221", &inode) == MINIX_OK);
        }
        assert(minix_lookup(&volume, "/large/file221", &inode) == MINIX_OK);
        assert(vfs_unmount(&table) == VFS_OK);
        assert(fclose(disk) == 0);
    }
    assert(total > 1);
}

/**
 * @brief Check hard links, name reuse and the lifetime of two open inodes.
 */
static void check_unlink(void) {
    static const uint16_t old_zones[] = {30, 31, 32, 33, 34, 35};
    const char *name = "/etc/sparse";
    const char *temporary = "/etc/temporary";
    struct vfs_table first = {0}, second = {0};
    struct vfs_metadata old, current;
    struct minix_inode inode;
    uint16_t writer, reader, replacement, orphan, count;
    uint32_t position;
    uint8_t bytes[8];
    unsigned index;

    disk = fixture;
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(vfs_mount(&first, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_unlink(&first, 0, name) == VFS_READ_ONLY);
    assert(vfs_unmount(&first) == VFS_OK);

    copy_fixture();
    open_writable();
    assert(vfs_mount(&first, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_mount(&second, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_unlink(&first, 0, "/etc") == VFS_NOT_FILE);
    assert(vfs_unlink(&first, 0, "/etc/sparse/") == VFS_NOT_DIRECTORY);
    assert(vfs_unlink(&first, 0, "/etc/missing") == VFS_NOT_FOUND);
    assert(writes == 0);
    assert(vfs_open(&first, "/full/entry0", &reader) == VFS_OK);
    assert(vfs_fstat(&first, reader, &old) == VFS_OK && old.links == 30);
    assert(vfs_unlink(&second, 0, "/full/entry0") == VFS_OK);
    assert(vfs_stat(&second, 0, "/full/entry0", &current) == VFS_NOT_FOUND);
    assert(vfs_stat(&second, 0, "/full/entry1", &current) == VFS_OK);
    assert(current.inode == old.inode && current.links == 29);
    assert(vfs_fstat(&first, reader, &current) == VFS_OK && current.links == 29);
    assert(vfs_close(&first, reader) == VFS_OK && volume.state == 1);

    assert(vfs_open_mode(&first, name, VFS_RDWR | VFS_APPEND, 0, &writer) == VFS_OK);
    assert(vfs_open(&second, name, &reader) == VFS_OK);
    assert(vfs_fstat(&first, writer, &old) == VFS_OK && old.links == 1);
    assert(vfs_unlink(&first, 0, name) == VFS_OK && volume.state == 0);
    assert(vfs_stat(&second, 0, name, &current) == VFS_NOT_FOUND);
    assert(vfs_open(&first, name, &replacement) == VFS_NOT_FOUND);
    assert(vfs_fstat(&first, writer, &current) == VFS_OK && current.links == 0);
    assert(vfs_read(&second, reader, bytes, 6, &count) == VFS_OK && count == 6);
    assert(memcmp(bytes, "direct", 6) == 0);

    assert(vfs_open_mode(&first, name, VFS_WRITE | VFS_CREATE, 0600, &replacement) == VFS_OK);
    assert(vfs_fstat(&first, replacement, &current) == VFS_OK && current.inode != old.inode);
    assert(vfs_write(&first, replacement, (const uint8_t *)"new", 3) == VFS_OK);
    assert(vfs_close(&first, replacement) == VFS_OK);
    assert(vfs_open_mode(&first, temporary, VFS_WRITE | VFS_CREATE, 0600, &orphan) == VFS_OK);
    assert(vfs_unlink(&second, 0, temporary) == VFS_OK && volume.state == 0);

    assert(vfs_write(&first, writer, (const uint8_t *)"!", 1) == VFS_OK);
    assert(vfs_close(&first, writer) == VFS_OK && volume.state == 0);
    assert(vfs_seek(&second, reader, -7, VFS_FROM_END, &position) == VFS_OK);
    assert(position == old.size - 6);
    assert(vfs_read(&second, reader, bytes, 7, &count) == VFS_OK && count == 7);
    assert(memcmp(bytes, "double!", 7) == 0);
    assert(vfs_close(&second, reader) == VFS_OK && volume.state == 0);
    for (index = 0; index < sizeof old_zones / sizeof old_zones[0]; ++index) {
        expect_free_zone(old_zones[index]);
    }
    assert(vfs_close(&first, orphan) == VFS_OK && volume.state == 1);
    assert(vfs_unmount(&second) == VFS_OK);
    assert(vfs_unmount(&first) == VFS_OK);

    open_writable();
    assert(volume.state == 1 && minix_lookup(&volume, name, &inode) == MINIX_OK);
    expect_bytes(&inode, 0, "new", 3, 3);
    assert(minix_lookup(&volume, temporary, &inode) == MINIX_MISSING);
    assert(vfs_mount(&first, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_open_mode(&first, temporary, VFS_WRITE | VFS_CREATE, 0600, &replacement) == VFS_OK);
    assert(vfs_fstat(&first, replacement, &current) == VFS_OK && current.inode == old.inode);
    assert(vfs_close(&first, replacement) == VFS_OK);
    assert(vfs_unmount(&first) == VFS_OK);
    assert(fclose(disk) == 0);
}

/**
 * @brief Simulate each write failure during unlink or final close.
 *
 * @param[in] deferred Nonzero to close an already detached inode.
 */
static void check_interrupted_unlink(int deferred) {
    const char *name = "/etc/sparse";
    struct vfs_table table = {0};
    struct minix_inode inode;
    uint16_t fd;
    unsigned stop, total = 0;

    for (stop = 0; stop <= total; ++stop) {
        enum vfs_status status;

        copy_fixture();
        open_writable();
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        if (deferred) {
            assert(vfs_open(&table, name, &fd) == VFS_OK);
            assert(vfs_unlink(&table, 0, name) == VFS_OK);
        }
        writes = 0;
        fail_write = stop;
        status = deferred ? vfs_close(&table, fd) : vfs_unlink(&table, 0, name);
        if (stop == 0) {
            assert(status == VFS_OK);
            total = writes;
        } else {
            assert(status == VFS_IO && writes == stop);
            assert(vfs_unlink(&table, 0, "/etc/welcome") == VFS_IO && writes == stop);
        }
        if (deferred) {
            assert(vfs_close(&table, fd) == VFS_BAD_DESCRIPTOR);
        }
        assert(vfs_unmount(&table) == VFS_OK);
        open_writable();
        assert(volume.state == (stop == 0 || (!deferred && stop == 1) ? 1 : 0));
        assert(minix_lookup(&volume, name, &inode) ==
               (!deferred && stop != 0 && stop <= 2 ? MINIX_OK : MINIX_MISSING));
        assert(minix_lookup(&volume, "/etc/welcome", &inode) == MINIX_OK);
        expect_bytes(&inode, 0, "Welcome", 7, 36);
        assert(fclose(disk) == 0);
    }
    assert(total > 2);
}

/**
 * @brief Check shared data, path resolution, and unchanged inputs on failure.
 */
static void check_hard_link(void) {
    const char *source = "/etc/welcome";
    const char *alias = "/etc/alias";
    struct vfs_table table = {0};
    struct vfs_metadata original, linked;
    struct minix_inode inode;
    vfs_ino_t cwd = 0;
    uint16_t fd;

    disk = fixture;
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_link(&table, 0, source, alias) == VFS_READ_ONLY);
    assert(vfs_unmount(&table) == VFS_OK);

    copy_fixture();
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_open(&table, source, &fd) == VFS_OK);
    assert(vfs_fstat(&table, fd, &original) == VFS_OK && original.links == 1);
    assert(vfs_link(&table, 0, source, "/etc/empty") == VFS_EXISTS);
    assert(vfs_link(&table, 0, source, "/etc/new/") == VFS_NOT_DIRECTORY);
    assert(vfs_link(&table, 0, "/etc-link", alias) == VFS_PERMISSION);
    assert(vfs_link(&table, 0, "/link-loop", alias) == VFS_LINK_LOOP);
    assert(vfs_link(&table, 0, source, "/link-loop/alias") == VFS_LINK_LOOP);
    assert(vfs_link(&table, 0, "/absent-link", alias) == VFS_NOT_FOUND);
    assert(writes == 0);

    assert(vfs_chdir(&table, &cwd, "/etc") == VFS_OK);
    assert(vfs_link(&table, cwd, "parent-link", "../etc-link/alias") == VFS_OK);
    assert(vfs_stat(&table, 0, alias, &linked) == VFS_OK);
    assert(linked.inode == original.inode && linked.links == 2 && linked.mode == original.mode);
    assert(linked.size == original.size && linked.modified == original.modified);
    assert(vfs_fstat(&table, fd, &original) == VFS_OK && original.links == 2);
    assert(vfs_close(&table, fd) == VFS_OK);
    assert(vfs_open_mode(&table, alias, VFS_WRITE | VFS_APPEND, 0, &fd) == VFS_OK);
    assert(vfs_write(&table, fd, (const uint8_t *)"x", 1) == VFS_OK);
    assert(vfs_close(&table, fd) == VFS_OK);
    assert(minix_lookup(&volume, source, &inode) == MINIX_OK);
    expect_bytes(&inode, 36, "x", 1, 1);
    assert(vfs_unlink(&table, 0, source) == VFS_OK);
    assert(vfs_stat(&table, 0, alias, &linked) == VFS_OK && linked.links == 1);
    assert(vfs_unmount(&table) == VFS_OK);

    open_writable();
    assert(volume.state == 1);
    assert(minix_lookup(&volume, source, &inode) == MINIX_MISSING);
    assert(minix_lookup(&volume, alias, &inode) == MINIX_OK && inode.number == linked.inode);
    expect_bytes(&inode, 36, "x", 1, 1);
    assert(fclose(disk) == 0);
}

/**
 * @brief Verify the link-count limit and allocation needs for directory growth.
 */
static void check_link_limits(void) {
    const char *source = "/large/file0";
    char name[30];
    struct vfs_table table = {0};
    struct vfs_metadata metadata;
    uint8_t full[1024];
    unsigned count, before;

    copy_fixture();
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_stat(&table, 0, source, &metadata) == VFS_OK && metadata.links == 222);
    for (count = metadata.links; count < 250; ++count) {
        assert(snprintf(name, sizeof name, "/large/link%u", count) > 0);
        assert(vfs_link(&table, 0, source, name) == VFS_OK);
    }
    before = writes;
    assert(vfs_link(&table, 0, source, "/large/limit") == VFS_TOO_MANY_LINKS);
    assert(vfs_stat(&table, 0, "/large/link249", &metadata) == VFS_OK && metadata.links == 250);
    assert(writes == before && volume.state == 1);
    assert(vfs_unmount(&table) == VFS_OK);
    assert(fclose(disk) == 0);

    copy_fixture();
    open_writable();
    memset(full, 0xff, sizeof full);
    assert(fseek(disk, (long)volume.zone_map * 1024L, SEEK_SET) == 0);
    assert(fwrite(full, 1, sizeof full, disk) == sizeof full);
    assert(fseek(disk, 2L * 1024L, SEEK_SET) == 0);
    assert(fwrite(full, 1, sizeof full, disk) == sizeof full);
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_link(&table, 0, source, "/large/limit") == VFS_NO_SPACE);
    assert(writes == 0 && volume.state == 1);
    assert(vfs_link(&table, 0, source, "/etc/alias") == VFS_OK);
    assert(vfs_stat(&table, 0, "/etc/alias", &metadata) == VFS_OK && metadata.links == 223);
    assert(vfs_unmount(&table) == VFS_OK);
    assert(fclose(disk) == 0);
}

/**
 * @brief Fail every sector write while a hard link grows an indirect directory.
 */
static void check_interrupted_link(void) {
    const char *source = "/etc/welcome";
    const char *alias = "/large/alias";
    struct vfs_table table = {0};
    struct minix_inode original, linked;
    enum vfs_status status;
    enum minix_status found;
    unsigned stop, total = 0;

    for (stop = 0; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        fail_write = stop;
        status = vfs_link(&table, 0, source, alias);
        if (stop == 0) {
            assert(status == VFS_OK);
            total = writes;
        } else {
            assert(status == VFS_IO && writes == stop);
            assert(vfs_link(&table, 0, source, "/etc/second") == VFS_IO);
        }
        assert(vfs_unmount(&table) == VFS_OK);
        open_writable();
        assert(volume.state == (stop <= 1 ? 1 : 0));
        assert(minix_lookup(&volume, source, &original) == MINIX_OK);
        expect_bytes(&original, 0, "Welcome", 7, 36);
        assert(original.links == (stop == 0 || stop > 2 ? 2 : 1));
        found = minix_lookup(&volume, alias, &linked);
        if (stop == 0) {
            assert(found == MINIX_OK);
        } else if (stop <= 2) {
            assert(found == MINIX_MISSING);
        }
        if (found == MINIX_OK) {
            assert(linked.number == original.number && linked.links == 2);
        } else {
            assert(found == MINIX_MISSING);
        }
        assert(minix_lookup(&volume, "/large/file221", &linked) == MINIX_OK);
        assert(fclose(disk) == 0);
    }
    assert(total > 3);
}

/**
 * @brief Verify stored targets, link traversal, and creation through a dangling link.
 */
static void check_symbolic_links(void) {
    const char *reader = "/etc/relative";
    const char *dir = "/directory-alias";
    struct vfs_table table = {0};
    struct vfs_metadata metadata, original;
    struct minix_inode inode;
    const uint8_t *target;
    char long_target[1025];
    vfs_ino_t cwd = 0;
    uint16_t count, fd;
    unsigned before;

    copy_fixture();
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_symlink(&table, 0, "anything", reader) == VFS_READ_ONLY);
    assert(vfs_readlink(&table, 0, "/etc/parent-link", &target, &count) == VFS_OK);
    assert(count == 19 && memcmp(target, "../etc-link/welcome", count) == 0);
    assert(vfs_unmount(&table) == VFS_OK);

    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_stat(&table, 0, "/etc/welcome", &original) == VFS_OK);
    assert(vfs_symlink(&table, 0, "welcome", reader) == VFS_OK);
    assert(vfs_lstat(&table, 0, reader, &metadata) == VFS_OK);
    assert(metadata.mode == 0120777 && metadata.size == 7 && metadata.links == 1);
    assert(metadata.inode != original.inode);
    assert(vfs_stat(&table, 0, reader, &metadata) == VFS_OK && metadata.inode == original.inode);
    assert(vfs_stat(&table, 0, "/etc/relative/", &metadata) == VFS_NOT_DIRECTORY);
    assert(vfs_readlink(&table, 0, reader, &target, &count) == VFS_OK && count == 7);
    assert(memcmp(target, "welcome", 8) == 0);
    assert(vfs_readlink(&table, 0, "/etc/welcome", &target, &count) == VFS_INVALID);
    before = writes;
    assert(vfs_symlink(&table, 0, "empty", reader) == VFS_EXISTS && writes == before);
    assert(vfs_symlink(&table, 0, "", "/empty-target") == VFS_NOT_FOUND);
    assert(vfs_symlink(&table, 0, "/etc", dir) == VFS_OK);
    assert(vfs_chdir(&table, &cwd, dir) == VFS_OK);
    assert(vfs_getcwd(&table, cwd, long_target, sizeof long_target) == VFS_OK);
    assert(strcmp(long_target, "/etc") == 0);
    assert(vfs_mkdir(&table, cwd, "../directory-alias/through", 0700) == VFS_OK);
    assert(vfs_symlink(&table, 0, "../empty", "/directory-alias/through/new") == VFS_OK);
    assert(vfs_lstat(&table, 0, "/etc/through/new", &metadata) == VFS_OK);
    assert(vfs_unlink(&table, 0, "/directory-alias/through/new") == VFS_OK);
    assert(vfs_rmdir(&table, 0, "/directory-alias/through", 0) == VFS_OK);
    assert(vfs_rmdir(&table, 0, dir, 0) == VFS_NOT_DIRECTORY);
    assert(vfs_unlink(&table, 0, dir) == VFS_OK);
    assert(vfs_stat(&table, 0, "/etc/welcome", &metadata) == VFS_OK);

    assert(vfs_symlink(&table, cwd, "made", "dangling") == VFS_OK);
    assert(vfs_stat(&table, cwd, "dangling", &metadata) == VFS_NOT_FOUND);
    assert(vfs_open_at(&table, cwd, "dangling", VFS_WRITE | VFS_CREATE | VFS_EXCLUSIVE, 0600,
                       &fd) == VFS_EXISTS);
    assert(vfs_open_at(&table, cwd, "dangling", VFS_WRITE | VFS_CREATE, 0600, &fd) == VFS_OK);
    assert(vfs_write(&table, fd, (const uint8_t *)"target", 6) == VFS_OK);
    assert(vfs_close(&table, fd) == VFS_OK);
    assert(vfs_unlink(&table, cwd, "dangling") == VFS_OK);
    assert(vfs_symlink(&table, cwd, "loop", "loop") == VFS_OK);
    assert(vfs_stat(&table, cwd, "loop", &metadata) == VFS_LINK_LOOP);
    assert(vfs_lstat(&table, cwd, "loop", &metadata) == VFS_OK);
    assert(vfs_open_at(&table, cwd, "loop", VFS_READ, 0, &fd) == VFS_LINK_LOOP);
    assert(vfs_unlink(&table, cwd, "loop") == VFS_OK);

    memset(long_target, 'a', sizeof long_target);
    long_target[1024] = 0;
    assert(vfs_symlink(&table, cwd, long_target, "too-long") == VFS_BAD_PATH);
    long_target[1023] = 0;
    assert(vfs_symlink(&table, cwd, long_target, "long") == VFS_OK);
    assert(vfs_readlink(&table, cwd, "long", &target, &count) == VFS_OK && count == 1023);
    assert(memcmp(target, long_target, count + 1) == 0);
    assert(vfs_stat(&table, cwd, "long", &metadata) == VFS_BAD_PATH);
    assert(vfs_unmount(&table) == VFS_OK);

    open_writable();
    assert(volume.state == 1 && minix_lookup(&volume, "/etc/made", &inode) == MINIX_OK);
    expect_bytes(&inode, 0, "target", 6, 6);
    assert(minix_lookup(&volume, reader, &inode) == MINIX_OK && inode.number == original.inode);
    assert(fclose(disk) == 0);
}

/**
 * @brief Fail each write while creating the link payload and directory record.
 */
static void check_interrupted_symlink(void) {
    const char *name = "/large/symbolic";
    const char *text = "/etc/welcome";
    struct vfs_table table = {0};
    struct minix_inode inode;
    struct vfs_metadata metadata;
    const uint8_t *data;
    uint16_t length;
    enum vfs_status status;
    unsigned stop, total = 0;

    for (stop = 0; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        fail_write = stop;
        status = vfs_symlink(&table, 0, text, name);
        if (stop == 0) {
            assert(status == VFS_OK);
            total = writes;
        } else {
            assert(status == VFS_IO && writes == stop);
            assert(vfs_symlink(&table, 0, text, "/etc/second") == VFS_IO);
        }
        assert(vfs_unmount(&table) == VFS_OK);

        open_writable();
        assert(volume.state == (stop <= 1 ? 1 : 0));
        assert(minix_lookup(&volume, text, &inode) == MINIX_OK);
        expect_bytes(&inode, 0, "Welcome", 7, 36);
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        status = vfs_lstat(&table, 0, name, &metadata);
        if (stop == 0) {
            assert(status == VFS_OK);
        }
        if (status == VFS_OK) {
            assert(metadata.mode == 0120777 && metadata.size == strlen(text));
            assert(vfs_readlink(&table, 0, name, &data, &length) == VFS_OK);
            assert(length == strlen(text) && memcmp(data, text, length + 1) == 0);
        } else {
            assert(status == VFS_NOT_FOUND && stop != 0);
        }
        assert(vfs_unmount(&table) == VFS_OK);
        assert(fclose(disk) == 0);
    }
    assert(total > 4);
}

/**
 * @brief Verify rename keeps inode identity and applies the requested replacement policy.
 */
static void check_file_renames(void) {
    struct vfs_table table = {0};
    struct vfs_metadata source, target;
    struct minix_inode inode;
    const uint8_t *link;
    uint8_t data[8];
    uint16_t reader, overwritten, count;
    unsigned before;

    copy_fixture();
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_rename(&table, 0, "/etc/welcome", "/else-name", 0) == VFS_READ_ONLY);
    assert(vfs_unmount(&table) == VFS_OK);
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_open(&table, "/etc/welcome", &reader) == VFS_OK);
    assert(vfs_fstat(&table, reader, &source) == VFS_OK);
    assert(vfs_link(&table, 0, "/etc/welcome", "/etc/alias") == VFS_OK);
    before = writes;
    assert(vfs_rename_noreplace(&table, 0, "/etc/welcome", "/etc/alias") == VFS_EXISTS);
    assert(vfs_rename_noreplace(&table, 0, "/etc/welcome", "/etc/parent-link") == VFS_EXISTS);
    assert(vfs_rename_noreplace(&table, 0, "/etc/welcome", "/etc/empty") == VFS_EXISTS);
    assert(vfs_rename(&table, 0, "/etc/welcome", "/etc/alias", 0) == VFS_OK);
    assert(vfs_rename(&table, 0, "/missing", "/else-name", 0) == VFS_NOT_FOUND);
    assert(vfs_rename(&table, 0, "/etc/welcome", "/etc/new/", 0) == VFS_NOT_DIRECTORY);
    assert(vfs_rename(&table, 0, "/etc/welcome", "/", 0) == VFS_BUSY);
    assert(vfs_rename(&table, 0, "/etc/welcome", "/etc/.", 0) == VFS_INVALID);
    assert(vfs_rename(&table, 0, "/etc/welcome", "/etc", 0) == VFS_NOT_FILE);
    assert(vfs_rename(&table, 0, "/etc", "/etc/welcome", 0) == VFS_NOT_DIRECTORY);
    assert(writes == before);
    assert(vfs_unlink(&table, 0, "/etc/alias") == VFS_OK);

    assert(vfs_rename_noreplace(&table, 0, "/etc/welcome", "/etc/moved") == VFS_OK);
    assert(vfs_stat(&table, 0, "/etc/welcome", &target) == VFS_NOT_FOUND);
    assert(vfs_stat(&table, 0, "/etc/moved", &target) == VFS_OK && target.inode == source.inode);
    assert(vfs_rename(&table, 0, "/etc/moved", "/large/moved", 0) == VFS_OK);
    assert(vfs_stat(&table, 0, "/etc/moved", &target) == VFS_NOT_FOUND);

    assert(vfs_open_mode(&table, "/etc/empty", VFS_RDWR, 0, &overwritten) == VFS_OK);
    assert(vfs_write(&table, overwritten, (const uint8_t *)"old", 3) == VFS_OK);
    assert(vfs_rename(&table, 0, "/large/moved", "/etc/empty", 0) == VFS_OK);
    assert(volume.state == 0);
    assert(vfs_fstat(&table, overwritten, &target) == VFS_OK && target.links == 0);
    assert(vfs_stat(&table, 0, "/etc/empty", &target) == VFS_OK && target.inode == source.inode);
    {
        uint32_t position;
        assert(vfs_seek(&table, overwritten, 0, VFS_FROM_START, &position) == VFS_OK);
    }
    assert(vfs_read(&table, overwritten, data, 3, &count) == VFS_OK && count == 3);
    assert(memcmp(data, "old", 3) == 0);
    assert(vfs_read(&table, reader, data, 7, &count) == VFS_OK && count == 7);
    assert(memcmp(data, "Welcome", 7) == 0);
    assert(vfs_close(&table, overwritten) == VFS_OK && volume.state == 1);
    assert(vfs_close(&table, reader) == VFS_OK);

    assert(vfs_rename(&table, 0, "/etc/parent-link", "/etc/renamed-link", 0) == VFS_OK);
    assert(vfs_readlink(&table, 0, "/etc/renamed-link", &link, &count) == VFS_OK);
    assert(count == 19 && memcmp(link, "../etc-link/welcome", count) == 0);
    assert(vfs_unmount(&table) == VFS_OK);
    open_writable();
    assert(minix_lookup(&volume, "/large/moved", &inode) == MINIX_MISSING);
    assert(minix_lookup(&volume, "/etc/empty", &inode) == MINIX_OK && inode.number == source.inode);
    expect_bytes(&inode, 0, "Welcome", 7, 36);
    assert(fclose(disk) == 0);
}

/**
 * @brief Check parent records, live directories, and blocked subtree moves.
 */
static void check_directory_renames(void) {
    struct vfs_table table = {0};
    struct minix_inode old_parent, new_parent, moved;
    struct vfs_metadata current;
    vfs_ino_t cwd = 0;
    uint16_t directory, old_links, target_links;
    unsigned before;
    char path[40];

    copy_fixture();
    open_writable();
    assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
    assert(vfs_mkdir(&table, 0, "/etc/branch", 0750) == VFS_OK);
    assert(vfs_mkdir(&table, 0, "/etc/branch/child", 0700) == VFS_OK);
    assert(vfs_mkdir(&table, 0, "/outside", 0750) == VFS_OK);
    assert(vfs_mkdir(&table, 0, "/outside/nonempty", 0700) == VFS_OK);
    assert(vfs_mkdir(&table, 0, "/outside/nonempty/sub", 0700) == VFS_OK);
    assert(minix_lookup(&volume, "/etc", &old_parent) == MINIX_OK);
    assert(minix_lookup(&volume, "/outside", &new_parent) == MINIX_OK);
    assert(minix_lookup(&volume, "/etc/branch", &moved) == MINIX_OK);
    old_links = old_parent.links;
    target_links = new_parent.links;
    assert(vfs_open_at(&table, 0, "/etc/branch", VFS_DIRECTORY, 0, &directory) == VFS_OK);
    assert(vfs_chdir(&table, &cwd, "/etc/branch/child") == VFS_OK);
    before = writes;
    assert(vfs_rename(&table, cwd, "/etc/branch", "cycle", 0) == VFS_INVALID);
    assert(vfs_rename(&table, cwd, "/etc/branch", "/outside/nonempty", 0) == VFS_NOT_EMPTY);
    assert(writes == before);

    assert(vfs_rename(&table, cwd, "/etc/branch", "/outside/tree/", 0) == VFS_OK);
    assert(vfs_getcwd(&table, cwd, path, sizeof path) == VFS_OK);
    assert(strcmp(path, "/outside/tree/child") == 0);
    assert(vfs_fstat(&table, directory, &current) == VFS_OK && current.inode == moved.number);
    assert(vfs_close(&table, directory) == VFS_OK);
    assert(minix_lookup(&volume, "/etc", &old_parent) == MINIX_OK &&
           old_parent.links == old_links - 1);
    assert(minix_lookup(&volume, "/outside", &new_parent) == MINIX_OK &&
           new_parent.links == target_links + 1);
    assert(minix_lookup(&volume, "/outside/tree/..", &old_parent) == MINIX_OK &&
           old_parent.number == new_parent.number);

    assert(vfs_mkdir(&table, 0, "/outside/empty", 0700) == VFS_OK);
    assert(vfs_open_at(&table, 0, "/outside/empty", VFS_DIRECTORY, 0, &directory) == VFS_OK);
    assert(vfs_rename(&table, cwd, "/outside/tree", "/outside/empty", 0) == VFS_BUSY);
    assert(vfs_close(&table, directory) == VFS_OK);
    assert(vfs_rename(&table, cwd, "/outside/tree", "/outside/empty", 0) == VFS_OK);
    assert(vfs_getcwd(&table, cwd, path, sizeof path) == VFS_OK);
    assert(strcmp(path, "/outside/empty/child") == 0);
    assert(minix_lookup(&volume, "/outside", &new_parent) == MINIX_OK &&
           new_parent.links == target_links + 1);
    assert(vfs_mkdir(&table, 0, "/etc/destination", 0700) == VFS_OK);
    assert(vfs_rename(&table, cwd, "/outside/empty", "/etc/destination", 0) == VFS_OK);
    assert(vfs_getcwd(&table, cwd, path, sizeof path) == VFS_OK);
    assert(strcmp(path, "/etc/destination/child") == 0);
    assert(minix_lookup(&volume, "/outside", &new_parent) == MINIX_OK &&
           new_parent.links == target_links);
    assert(minix_lookup(&volume, "/etc", &old_parent) == MINIX_OK && old_parent.links == old_links);
    assert(vfs_unmount(&table) == VFS_OK);
    assert(fclose(disk) == 0);
}

/**
 * @brief Check the on-disk timestamp after each possible interrupted sector write.
 */
static void check_interrupted_mtime(void) {
    struct vfs_table table = {0};
    struct minix_inode before, after;
    uint32_t requested = 0x89abcdefUL;
    unsigned stop, total = 0;
    for (stop = 0; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        assert(minix_lookup(&volume, "/etc/welcome", &before) == MINIX_OK);
        fail_write = stop;
        if (stop == 0) {
            assert(vfs_set_mtime(&table, 0, "/etc/welcome", requested) == VFS_OK);
            total = writes;
        } else {
            assert(vfs_set_mtime(&table, 0, "/etc/welcome", requested) == VFS_IO);
            assert(vfs_set_mtime(&table, 0, "/etc/welcome", requested) == VFS_IO);
        }
        assert(vfs_unmount(&table) == VFS_OK);
        open_writable();
        assert(volume.state == (stop <= 1 ? 1 : 0));
        assert(minix_lookup(&volume, "/etc/welcome", &after) == MINIX_OK);
        assert(after.modified == (stop == 0 || stop == total ? requested : before.modified));
        assert(after.number == before.number && after.size == before.size);
        assert(fclose(disk) == 0);
    }
    assert(total == 3);
}

/**
 * @brief Interrupt a directory move at every sector write and check reachability.
 */
static void check_interrupted_rename(void) {
    const char *source = "/etc/branch";
    const char *target = "/large/new-branch";
    struct vfs_table table = {0};
    struct minix_inode original, found;
    enum vfs_status status;
    int old_present, new_present;
    unsigned stop, total = 0;

    for (stop = 0; stop <= total; ++stop) {
        copy_fixture();
        open_writable();
        assert(vfs_mount(&table, &minix_vfs_driver, &volume) == VFS_OK);
        assert(vfs_mkdir(&table, 0, source, 0755) == VFS_OK);
        assert(vfs_mkdir(&table, 0, "/etc/branch/child", 0700) == VFS_OK);
        assert(minix_lookup(&volume, source, &original) == MINIX_OK);
        writes = 0;
        fail_write = stop;
        status = vfs_rename(&table, 0, source, target, 0);
        if (stop == 0) {
            assert(status == VFS_OK);
            total = writes;
        } else {
            assert(status == VFS_IO && writes == stop);
            assert(vfs_rename(&table, 0, "/etc/empty", "/etc/renamed", 0) == VFS_IO);
        }
        assert(vfs_unmount(&table) == VFS_OK);
        open_writable();
        assert(volume.state == (stop <= 1 ? 1 : 0));
        old_present = minix_lookup(&volume, source, &found) == MINIX_OK;
        if (old_present) {
            assert(found.number == original.number);
            assert(minix_lookup(&volume, "/etc/branch/child", &found) == MINIX_OK);
        }
        new_present = minix_lookup(&volume, target, &found) == MINIX_OK;
        if (new_present) {
            assert(found.number == original.number);
            assert(minix_lookup(&volume, "/large/new-branch/child", &found) == MINIX_OK);
        }
        assert(old_present || new_present);
        if (stop == 0) {
            assert(new_present && !old_present);
        } else if (stop == 1) {
            assert(old_present && !new_present);
        }
        assert(minix_lookup(&volume, "/large/file221", &found) == MINIX_OK);
        assert(fclose(disk) == 0);
    }
    assert(total > 5);
}

/**
 * @brief Run the host filesystem checks against a MINIX fixture image.
 *
 * @param[in] argc Two arguments including the program name.
 * @param[in] argv Argument vector with the fixture path at index one.
 * @return Zero after all assertions succeed.
 */
int main(int argc, char **argv)
{
    struct minix_inode inode;
    const uint8_t *data;
    uint16_t count;
    unsigned before;
    uint32_t double_position = (7ul + 512ul) * MINIX_BLOCK_SIZE;

    assert(argc == 2);
    fixture = fopen(argv[1], "rb");
    assert(fixture != NULL);
    disk = fixture;
    assert(minix_mount(&volume, 2880, 0, read_sector, 0) == MINIX_OK);
    assert(minix_lookup(&volume, "/etc/sparse", &inode) == MINIX_OK);
    expect_bytes(&inode, 0, "direct", 6, 1024);
    before = reads;
    expect_bytes(&inode, 0, "direct", 6, 1024);
    assert(reads == before);
    expect_bytes(&inode, 1024, "\0\0\0", 3, 1024);
    expect_bytes(&inode, 7ul * MINIX_BLOCK_SIZE, "single", 6, 1024);
    expect_bytes(&inode, double_position - 1, "\0", 1, 1);
    expect_bytes(&inode, double_position, "double", 6, 6);
    assert(minix_read(&volume, &inode, double_position + 6, &data, &count) == MINIX_END);

    assert(minix_lookup(&volume, "/etc/welcome", &inode) == MINIX_OK);
    failed_sector = 2879;
    assert(minix_read(&volume, &inode, 0, &data, &count) == MINIX_IO);
    failed_sector = UINT16_MAX;
    expect_bytes(&inode, 0, "Welcome", 7, 36);
    puts("MINIX sparse files, indirect blocks, and read retry passed");
    check_directory_reads();
    puts("MINIX directory scan reused directory and allocation sectors");
    check_creation();
    check_interrupted_append();
    check_interrupted_creation();
    check_boundary("/etc/edge", "edge1234", 7, 0);
    check_boundary("/etc/single-edge", "sing1234", 8, 40);
    check_boundary("/etc/wide", "wide1234", 8, 42);
    check_indirect_directory();
    check_interrupted_indirect();
    check_descriptors();
    check_truncate();
    check_directory_changes();
    check_interrupted_directory(0);
    check_interrupted_directory(1);
    puts("VFS independent positions, seek limits, and partial reads passed");
    check_unlink();
    check_interrupted_unlink(0);
    check_interrupted_unlink(1);
    puts("MINIX file removal, open descriptions, and interrupted writes passed");
    check_hard_link();
    check_link_limits();
    check_interrupted_link();
    puts("MINIX hard links, symlink lookup, allocation limits, and write failures passed");
    check_symbolic_links();
    check_interrupted_symlink();
    puts("MINIX symbolic link creation, lookup, and recovery passed");
    check_file_renames();
    check_directory_renames();
    check_interrupted_rename();
    check_interrupted_mtime();
    puts("MINIX file and directory rename, open replacements, and recovery passed");
    check_write_refusals();
    assert(fclose(fixture) == 0);
    puts("MINIX direct and indirect writes, directory growth, and recovery checks passed");
    return 0;
}
