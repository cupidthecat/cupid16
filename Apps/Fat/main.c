/**
 * @file main.c
 * @brief List and copy files between MINIX and external FAT media.
 */
#include "fat.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/media.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/** @brief Mount state and sector buffers shared by the command handlers. */
static struct fat_volume volume;

/** @brief Output descriptor and name preference for a directory listing. */
struct listing {
    int fd;         ///< Destination for one line per entry.
    int short_only; ///< Nonzero to print the short alias even when a long name is valid.
};

/** @brief Read an absolute sector through the native external media call. */
static int read_media(void *context, uint32_t sector, uint8_t *buffer) {
    return media_read(*(const uint16_t *)context, buffer, &sector);
}

/** @brief Write one sector on a locked drive through the native media call. */
static int write_media(void *context, uint32_t sector, const uint8_t *buffer) {
    return media_write(*(const uint16_t *)context, buffer, &sector);
}

/** @brief Write all bytes to a native file or terminal descriptor. */
static enum fat_status write_span(void *context, const uint8_t *bytes, uint16_t count) {
    int fd = *(const int *)context;
    while (count) {
        ssize_t written = write(fd, bytes, count);
        if (written <= 0)
            return FAT_IO;
        bytes += written;
        count -= written;
    }
    return FAT_OK;
}

/** @brief Write a terminated message to a descriptor. */
static enum fat_status write_text(int fd, const char *text) {
    const char *end = text;
    while (*end)
        ++end;
    return write_span(&fd, (const uint8_t *)text, end - text);
}

/**
 * @brief Print the long name or its short fallback and mark directories with a slash.
 *
 * @param[in] context Pointer to the listing destination and name preference.
 * @param[in] entry FAT directory entry to print.
 * @return FAT_OK or an output error.
 */
static enum fat_status show_entry(void *context, const struct fat_entry *entry) {
    const struct listing *listing = context;
    const char *name = entry->long_name[0] && !listing->short_only ? entry->long_name : entry->name;
    enum fat_status status = write_text(listing->fd, name);
    return status == FAT_OK ? write_text(listing->fd, entry->directory ? "/\n" : "\n") : status;
}

/** @brief Match a command word in full. */
static int equal(const char *left, const char *right) {
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return *left == *right;
}

/** @brief Decode fd1 or one of the primary partition slots on hd0 or hd1. */
static int parse_device(const char *name, uint16_t *drive, uint8_t *partition) {
    if (equal(name, "fd1")) {
        *drive = MEDIA_FLOPPY_B;
        *partition = 0;
        return 1;
    }
    if (name[0] != 'h' || name[1] != 'd' || (name[2] != '0' && name[2] != '1') || name[3] != ':' ||
        name[4] < '1' || name[4] > '4' || name[5])
        return 0;
    *drive = name[2] == '0' ? MEDIA_DISK_0 : MEDIA_DISK_1;
    *partition = name[4] - '0';
    return 1;
}

/** @brief Print a FAT error and return a failure status. */
static int report(enum fat_status status) {
    static const char *const messages[] = {
        "",
        "",
        "media or output I/O failed",
        "invalid FAT metadata",
        "unsupported FAT volume or partition",
        "use an absolute FAT path and an 8.3 name for export",
        "file or directory not found",
        "expected a FAT directory",
        "expected a FAT regular file",
        "destination already exists",
        "volume or fixed root directory is full",
        "check the FAT volume before writing again",
        "FAT32 is read-only",
    };
    write_text(STDERR_FILENO, "fat: ");
    write_text(STDERR_FILENO, messages[status]);
    write_text(STDERR_FILENO, "\n");
    return 1;
}

/** @brief Create an exclusive staging file in the destination directory. */
static int stage_file(const char *path, char *stage) {
    static const char digits[] = "0123456789abcdef";
    static const char suffix[] = ".fat-0000-0";
    uint16_t prefix = 0, index, pid = (uint16_t)getpid();
    char *serial;
    int fd;

    for (index = 0; path[index]; ++index) {
        if (index == CUPID16_PATH_MAX)
            return -1;
        if (path[index] == '/')
            prefix = index + 1u;
    }
    if (prefix + sizeof suffix > CUPID16_PATH_MAX + 1u)
        return -1;
    for (index = 0; index < prefix; ++index)
        stage[index] = path[index];
    for (index = 0; index < sizeof suffix; ++index)
        stage[prefix + index] = suffix[index];
    serial = stage + prefix + sizeof suffix - sizeof "-0";
    for (index = 0; index < 4; ++index) {
        *--serial = digits[pid & 15u];
        pid >>= 4;
    }
    for (index = 0; index < 16; ++index) {
        stage[prefix + sizeof suffix - 2u] = digits[index];
        if (equal(stage, path))
            continue;
        fd = open(stage, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    return -1;
}

/** @brief Publish a complete copy under an unused native filename. */
static int import_file(const struct fat_entry *file, const char *path) {
    char stage[CUPID16_PATH_MAX + 1u];
    enum fat_status status;
    int fd, failed = 0;

    if (file->directory)
        return report(FAT_NOT_FILE);
    fd = stage_file(path, stage);
    if (fd < 0) {
        write_text(STDERR_FILENO, "fat: cannot stage destination\n");
        return 1;
    }
    status = fat_copy(&volume, file, write_span, &fd);
    if (close(fd) < 0 && status == FAT_OK)
        status = FAT_IO;
    if (status != FAT_OK) {
        failed = report(status);
    } else if (link(stage, path) < 0) {
        write_text(STDERR_FILENO, "fat: cannot create destination\n");
        failed = 1;
    }
    if (unlink(stage) < 0) {
        write_text(STDERR_FILENO, "fat: could not remove staging file ");
        write_text(STDERR_FILENO, stage);
        write_text(STDERR_FILENO, "\n");
        failed = 1;
    }
    return failed;
}

/** @brief Read exactly one payload span from the native source file. */
static enum fat_status read_span(void *context, uint8_t *bytes, uint16_t count) {
    int fd = *(const int *)context;
    while (count) {
        ssize_t got = read(fd, bytes, count);
        if (got <= 0)
            return FAT_IO;
        bytes += got;
        count -= got;
    }
    return FAT_OK;
}

/** @brief Convert a native UTC timestamp to DOS fields and clamp early dates. */
static struct fat_stamp dos_time(time_t time) {
    const struct tm *date = gmtime(&time);
    if (!date || date->tm_year < 80)
        return (struct fat_stamp){0x21, 0};
    return (struct fat_stamp){
        (uint16_t)(date->tm_year - 80) << 9 | (uint16_t)(date->tm_mon + 1) << 5 | date->tm_mday,
        (uint16_t)date->tm_hour << 11 | (uint16_t)date->tm_min << 5 | (date->tm_sec >> 1),
    };
}

/** @brief Mount the selected drive using its BIOS sector count. */
static enum fat_status mount_media(uint16_t *drive, uint8_t partition) {
    uint32_t sectors;
    if (media_read(*drive, &sectors, 0) < 0)
        return FAT_IO;
    return fat_mount(&volume, read_media, drive, sectors, partition);
}

/** @brief Hold the external drive while publishing a regular MINIX file. */
static int export_file(uint16_t drive, uint8_t partition, const char *source, char *destination) {
    struct stat info;
    int fd = open(source, O_RDONLY);
    enum fat_status status;

    if (fd < 0 || fstat(fd, &info) < 0 || !S_ISREG(info.st_mode) || info.st_size < 0) {
        if (fd >= 0)
            close(fd);
        write_text(STDERR_FILENO, "fat: cannot open a regular source file\n");
        return 1;
    }
    if (media_lock(drive, 1) < 0) {
        close(fd);
        write_text(STDERR_FILENO, "fat: cannot lock the external drive for writing\n");
        return 1;
    }
    status = mount_media(&drive, partition);
    if (status == FAT_OK)
        status = fat_create(&volume, write_media, destination, info.st_size,
                            dos_time(info.st_mtime), read_span, &fd);
    media_lock(drive, 0);
    close(fd);
    return status == FAT_OK ? 0 : report(status);
}

/**
 * @brief Dispatch a list, stream, import or export command for external media.
 *
 * @param[in] argc Argument count including the program name.
 * @param[in] argv Shell arguments. Export may temporarily split its destination path.
 * @return Zero on success, one on an operation failure, or two for invalid usage.
 */
int main(int argc, char **argv) {
    uint16_t drive;
    uint8_t partition;
    uint32_t sectors;
    struct fat_entry entry;
    struct listing listing = {.fd = STDOUT_FILENO};
    int list, get, put, device = 2, operands;
    enum fat_status status;

    if (argc < 3)
        goto usage;
    list = equal(argv[1], "ls");
    get = equal(argv[1], "get");
    put = equal(argv[1], "put");
    if (list && equal(argv[device], "-s")) {
        listing.short_only = 1;
        ++device;
    }
    operands = argc - device;
    if ((!list && !get && !put && !equal(argv[1], "cat")) ||
        (list && operands != 1 && operands != 2) || (!list && operands != (get || put ? 3 : 2)) ||
        !parse_device(argv[device], &drive, &partition))
        goto usage;
    if (put)
        return export_file(drive, partition, argv[3], argv[4]);
    if (media_read(drive, &sectors, 0) < 0) {
        write_text(STDERR_FILENO, "fat: external drive unavailable or reserved by Cupid16\n");
        return 1;
    }
    status = fat_mount(&volume, read_media, &drive, sectors, partition);
    if (status == FAT_OK)
        status = fat_lookup(&volume, operands > 1 ? argv[device + 1] : "/", &entry);
    if (status != FAT_OK)
        return report(status);
    if (get)
        return import_file(&entry, argv[4]);
    status = list ? fat_list(&volume, &entry, show_entry, &listing)
                  : fat_copy(&volume, &entry, write_span, &listing.fd);
    return status == FAT_OK ? 0 : report(status);

usage:
    write_text(STDERR_FILENO, "usage: fat ls [-s] device [/directory]\n"
                              "       fat cat device /file\n"
                              "       fat get device /file destination\n"
                              "       fat put device source /file\n"
                              "devices: fd1, hd0:1 through hd0:4, hd1:1 through hd1:4\n");
    return 2;
}
