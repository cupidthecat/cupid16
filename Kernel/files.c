#include "minix.h"

#define FLOPPY_SECTORS 2880u

extern uint8_t boot_drive;
extern uint16_t floppy_read(uint16_t drive, uint16_t sector, void *destination);
extern void console_file_byte(uint16_t byte);

static struct minix_volume volume;

static uint16_t read_volume_sector(uint16_t sector, void *destination)
{
    return floppy_read(boot_drive ^ 1u, sector, destination);
}

static void print(const char *text)
{
    while (*text != 0) {
        console_file_byte((uint8_t)*text++);
    }
}

static enum minix_status list_directory(const struct minix_inode *inode)
{
    struct minix_dirent entry;
    uint32_t position = 0;
    const char *name;
    enum minix_status status;

    while ((status = minix_next(&volume, inode, &position, &entry)) == MINIX_OK) {
        for (name = entry.name; *name != 0; ++name) {
            uint8_t byte = (uint8_t)*name;
            console_file_byte(byte >= ' ' && byte <= '~' ? byte : '?');
        }
        print("\r\n");
    }
    return status;
}

static enum minix_status print_file(const struct minix_inode *inode)
{
    const uint8_t *data;
    uint16_t count;
    uint16_t index;
    uint8_t previous = 0;
    uint32_t position = 0;
    enum minix_status status;

    while ((status = minix_read(&volume, inode, position, &data, &count)) == MINIX_OK) {
        for (index = 0; index < count; ++index) {
            if (data[index] == '\n' && previous != '\r') {
                console_file_byte('\r');
            }
            console_file_byte(data[index]);
            previous = data[index];
        }
        position += count;
    }
    return status;
}

/**
 * Run a directory or file command on the other floppy drive. Open the volume
 * again for each command so a disk swap drops cached data.
 * @param path Absolute path, or an empty string for a root listing.
 * @param list Nonzero to list a directory, zero to read a file.
 */
void filesystem_command(const char *path, uint16_t list)
{
    struct minix_inode inode;
    enum minix_status status;

    if (*path == 0 && list) {
        path = "/";
    }
    if (*path != '/') {
        print(list ? "Usage: ls [/directory]\r\n" : "Usage: cat /file\r\n");
        return;
    }
    status = minix_mount(&volume, FLOPPY_SECTORS, read_volume_sector);
    if (status == MINIX_OK) {
        status = minix_lookup(&volume, path, &inode);
    }
    if (status == MINIX_OK) {
        status = list ? list_directory(&inode) : print_file(&inode);
    }
    switch (status) {
    case MINIX_IO:
        print("Could not read the data floppy.\r\n");
        break;
    case MINIX_FORMAT:
        print("Expected a MINIX V1 data floppy with 30-byte names.\r\n");
        break;
    case MINIX_CORRUPT:
        print("Invalid MINIX volume.\r\n");
        break;
    case MINIX_PATH:
        print("Invalid path.\r\n");
        break;
    case MINIX_MISSING:
        print("Path not found.\r\n");
        break;
    case MINIX_NOT_DIRECTORY:
        print("Not a directory.\r\n");
        break;
    case MINIX_NOT_FILE:
        print("Not a regular file.\r\n");
        break;
    default:
        break;
    }
}
