#include "minix.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static FILE *disk;
static struct minix_volume volume;
static uint16_t failed_sector = UINT16_MAX;
static unsigned reads;

static uint16_t read_sector(uint16_t sector, void *destination)
{
    ++reads;
    return sector != failed_sector && fseek(disk, (long)sector * 512L, SEEK_SET) == 0 &&
           fread(destination, 1, 512, disk) == 512;
}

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

int main(int argc, char **argv)
{
    struct minix_inode inode;
    const uint8_t *data;
    uint16_t count;
    unsigned before;
    uint32_t double_position = (7ul + 512ul) * MINIX_BLOCK_SIZE;

    assert(argc == 2);
    disk = fopen(argv[1], "rb");
    assert(disk != NULL);
    assert(minix_mount(&volume, 2880, read_sector) == MINIX_OK);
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
    assert(fclose(disk) == 0);
    puts("MINIX sparse files, indirect blocks, and read retry passed");
    return 0;
}
