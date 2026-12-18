/** @file Check and load the current or previous kernel. */
#include "system.h"

word ram_kb(void);
void load_sector(word offset, const void *buf);
void enter_kernel(word drive, word start, word count, word kb);

/* Home inode sectors can contain a mix of old and new entries after a
   reset. Read a committed boot directory from the log until the kernel
   validates the whole volume and replays it. The loader never writes. */
static word boot_table(void)
{
    word sector[SECTOR / sizeof(word)], block, expected, sum = 0;
    if (!disk(COMMIT_BLOCK, sector, 0) || !journal_record(sector))
        return HOME_INODES;
    expected = sector[1];
    for (block = LOG_BITMAP; block < LOG_INODES + 4; ++block) {
        if (!disk(block, sector, 0))
            return HOME_INODES;
        sum = checksum(sum, (byte *)sector, SECTOR);
    }
    return sum == expected ? LOG_INODES : HOME_INODES;
}

static const char *load(word table, const char *path)
{
    Node kernel;
    byte buf[SECTOR];
    word i = 0, sum = 0, left;
    if (!lookup_table(table, path, &kernel) || kernel.type != FILE_NODE || !kernel.size ||
        kernel.size > KERNEL_LIMIT)
        return "Invalid ";
    left = (word)kernel.size;
    while (left) {
        word n = left > SECTOR ? SECTOR : left;
        if (!read_block(&kernel, i, buf))
            return "Kernel block error in ";
        sum = checksum(sum, buf, n);
        load_sector(i++ * SECTOR, buf);
        left -= n;
    }
    return sum == kernel.sum ? 0 : "Kernel checksum error in ";
}

void main16(word drive, word start, word count, word unused)
{
    word kb = ram_kb(), attempt, table;
    const char *path, *error;
    int previous;
    (void)unused;
    if (kb < 128) {
        print("Need 128 KiB conventional memory\n");
        return;
    }
    if (!mount(drive, start, count)) {
        print("Cannot mount cupid-fs\n");
        return;
    }
    previous = shifts() & 8;
    table = boot_table();
    for (attempt = 0; attempt < 2; ++attempt) {
        path = previous ? PREVIOUS_KERNEL : KERNEL_PATH;
        error = load(table, path);
        if (!error) {
            if (previous)
                print("Booting previous kernel\n");
            enter_kernel(drive, start, count, kb);
            return;
        }
        print(error);
        print(path);
        print("\n");
        previous = !previous;
    }
    print("Boot the rescue floppy\n");
}
