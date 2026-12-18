/** @file Check and load the kernel from the native boot directory. */
#include "system.h"

word ram_kb(void);
void load_sector(word offset, const void *buf);
void enter_kernel(word drive, word start, word count, word kb);

void main16(word drive, word start, word count, word unused)
{
    Node kernel;
    byte buf[SECTOR];
    word kb = ram_kb(), i = 0, sum = 0, left;
    (void)unused;
    if (kb < 128) {
        print("Need 128 KiB conventional memory\n");
        return;
    }
    if (!mount(drive, start, count)) {
        print("Cannot mount cupid-fs\n");
        return;
    }
    if (!lookup("/boot/kernel", &kernel) || kernel.type != FILE_NODE || !kernel.size ||
        kernel.size > 0xe000U) {
        print("Invalid /boot/kernel\n");
        return;
    }
    left = (word)kernel.size;
    while (left) {
        word n = left > SECTOR ? SECTOR : left;
        if (!read_block(&kernel, i, buf)) {
            print("Kernel block error\n");
            return;
        }
        sum = checksum(sum, buf, n);
        load_sector(i++ * SECTOR, buf);
        left -= n;
    }
    if (sum != kernel.sum) {
        print("Kernel checksum error\n");
        return;
    }
    enter_kernel(drive, start, count, kb);
}
