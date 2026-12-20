/** @file Offline disk checks from a standalone floppy. */
#include "heap.h"
#include "pointer.h"

static int mounted;
static word conventional;
static word floppy;

#define BACKUP_VERSION 1

static word little_word(const byte *p)
{
    return p[0] | ((word)p[1] << 8);
}

static void mount_hard_disk(void)
{
    byte sector_data[SECTOR];
    const byte *part = sector_data + 446;
    mounted = 0;
    if (!transfer(0x80, 1, sector_data, 0x201) || sector_data[510] != 0x55 ||
        sector_data[511] != 0xaa || part[4] != 0x7f || little_word(part + 10) ||
        little_word(part + 14) || !mount(0x80, little_word(part + 8), little_word(part + 12))) {
        print("Cannot mount hard disk\n");
        return;
    }
    mounted = 1;
    print("Hard disk mounted read-only\n");
}

/* The backup starts at cylinder 4 on a 1.44 MiB floppy. BIOS sectors
   start at one. Keep each transfer inside a single 64 KiB DMA window. */
static int backup_sector(word index, byte *buf)
{
    word track = index / 18;
    return transfer(((track & 1) << 8) | floppy, ((4 + track / 2) << 8) | (index % 18 + 1), buf,
                    0x201);
}

static int read_backup(word index, byte *buf, word size)
{
    (void)size;
    return backup_sector(index + 1, buf);
}

static void apply_backup(int update)
{
    byte buf[SECTOR];
    word size, expected, left, index = 0, sum = 0;
    if (floppy > 1 || !backup_sector(0, buf) || buf[7] || !equal((char *)buf, "C16KERN")) {
        print("Cannot read kernel backup\n");
        return;
    }
    if (update && little_word(buf + 12) != BACKUP_VERSION) {
        print("Unsupported kernel backup version\n");
        return;
    }
    size = left = little_word(buf + 8);
    expected = little_word(buf + 10);
    if (!size || size > KERNEL_LIMIT) {
        print("Invalid backup size\n");
        return;
    }
    /* Verify the floppy before writing even a free sector on the IDE disk. */
    while (left) {
        word n = left > SECTOR ? SECTOR : left;
        if (!read_backup(index++, buf, n)) {
            print("Cannot read kernel backup\n");
            return;
        }
        sum = checksum(sum, buf, n);
        left -= n;
    }
    if (sum != expected)
        print("Damaged kernel backup\n");
    else if (update)
        print(install_kernel(read_backup, size, sum));
    else
        print(restore_kernel(read_backup, size, sum));
    print("\n");
}

static void command(char *line)
{
    char *arg = line;
    Node node;
    while (*arg && *arg != ' ')
        ++arg;
    if (*arg)
        *arg++ = 0;
    while (*arg == ' ')
        ++arg;
    if (equal(line, "help"))
        print("help mount fsck repair restore install rollback mem ls cat reboot\n"
              "Use absolute paths.\n"
              "repair fixes the bitmap or replays the journal.\n"
              "restore repairs a damaged /boot/kernel from this floppy.\n"
              "install saves the old kernel and installs the floppy's kernel.\n"
              "rollback puts the previous kernel back and clears its saved entry.\n");
    else if (equal(line, "mem"))
        memory(conventional);
    else if (equal(line, "mount"))
        mount_hard_disk();
    else if (equal(line, "reboot")) {
        mouse_close();
        reboot();
        mouse_open();
    } else if (equal(line, "fsck") || equal(line, "repair") || equal(line, "restore") ||
             equal(line, "install") || equal(line, "rollback")) {
        if (!mounted)
            print("Hard disk not mounted\n");
        else if (*arg)
            print("Use this command without arguments\n");
        else if (equal(line, "install") || equal(line, "restore"))
            apply_backup(equal(line, "install"));
        else if (equal(line, "rollback")) {
            print(rollback_kernel());
            print("\n");
        } else
            offline_check(equal(line, "repair"));
    } else if (equal(line, "ls") || equal(line, "cat")) {
        if (!mounted)
            print("Hard disk not mounted\n");
        else if (!lookup(*arg ? arg : "/", &node))
            print("Path not found\n");
        else if (equal(line, "ls") && node.type == DIR_NODE)
            list(&node);
        else if (equal(line, "cat") && node.type == FILE_NODE)
            cat(&node);
        else
            print("Wrong file type\n");
    } else if (*line)
        print("Unknown command\n");
}

void main16(word drive, word start, word count, word kb)
{
    char line[LINE];
    floppy = drive;
    (void)start;
    (void)count;
    conventional = kb > 640 ? 640 : kb;
    heap_init(conventional);
    print("Cupid16 rescue\n");
    memory(conventional);
    mount_hard_disk();
    mouse_open();
    for (;;) {
        print("rescue$ ");
        if (readline(line))
            command(line);
    }
}
