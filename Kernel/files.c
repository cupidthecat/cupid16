#include "minix.h"
#include "exec.h"

#define FLOPPY_SECTORS 2880u

extern uint8_t boot_drive;
extern uint16_t floppy_read(uint16_t drive, uint16_t sector, void *destination);
extern uint16_t floppy_write(uint16_t drive, uint16_t sector, const void *source);
extern void console_file_byte(uint16_t byte);
extern void console_file_number(uint16_t value);

static struct minix_volume volume;
static struct vfs_table open_files;
static uint8_t file_buffer[512];

static uint16_t read_volume_sector(uint16_t sector, void *destination)
{
    return floppy_read(boot_drive ^ 1u, sector, destination);
}

static uint16_t write_volume_sector(uint16_t sector, const void *source)
{
    return floppy_write(boot_drive ^ 1u, sector, source);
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

static enum vfs_status print_file(const char *path)
{
    uint16_t descriptor;
    uint16_t count;
    uint16_t index;
    uint8_t previous = 0;
    enum vfs_status status = vfs_open(&open_files, path, &descriptor);

    if (status != VFS_OK) {
        return status;
    }
    while ((status = vfs_read(&open_files, descriptor, file_buffer,
                              sizeof file_buffer, &count)) == VFS_OK) {
        for (index = 0; index < count; ++index) {
            if (file_buffer[index] == '\n' && previous != '\r') {
                console_file_byte('\r');
            }
            console_file_byte(file_buffer[index]);
            previous = file_buffer[index];
        }
    }
    vfs_close(&open_files, descriptor);
    return status;
}

static void report_status(enum minix_status status)
{
    switch (status) {
    case MINIX_IO:
        print("Data floppy I/O failed.\r\n");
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
    case MINIX_READ_ONLY:
        print("Data floppy is read-only.\r\n");
        break;
    case MINIX_UNCLEAN:
        print("Check the MINIX volume before writing.\r\n");
        break;
    case MINIX_NO_SPACE:
        print("No space on the MINIX volume.\r\n");
        break;
    case MINIX_LIMIT:
        print("MINIX write exceeds the supported file or directory size.\r\n");
        break;
    default:
        break;
    }
}

static void report_vfs_status(enum vfs_status status)
{
    switch (status) {
    case VFS_UNMOUNTED:
        print("No data floppy is mounted.\r\n");
        break;
    case VFS_BUSY:
        print("Data floppy is busy.\r\n");
        break;
    case VFS_BAD_DESCRIPTOR:
        print("Invalid file descriptor.\r\n");
        break;
    case VFS_TABLE_FULL:
        print("Too many open files.\r\n");
        break;
    case VFS_BAD_SEEK:
        print("Invalid seek.\r\n");
        break;
    case VFS_BAD_PATH:
        report_status(MINIX_PATH);
        break;
    case VFS_NOT_FOUND:
        report_status(MINIX_MISSING);
        break;
    case VFS_NOT_DIRECTORY:
        report_status(MINIX_NOT_DIRECTORY);
        break;
    case VFS_NOT_FILE:
        report_status(MINIX_NOT_FILE);
        break;
    case VFS_CORRUPT:
        report_status(MINIX_CORRUPT);
        break;
    case VFS_IO:
        report_status(MINIX_IO);
        break;
    default:
        break;
    }
}

static enum minix_status mount_data(uint16_t writable)
{
    enum minix_status status = minix_mount(&volume, FLOPPY_SECTORS, read_volume_sector,
                                          writable ? write_volume_sector : 0);

    if (status == MINIX_OK) {
        vfs_mount(&open_files, &minix_vfs_driver, &volume);
    }
    return status;
}

/**
 * Run a directory or file command on the other floppy drive. Without a
 * console mount, keep the volume open only for this command.
 * @param path Absolute path, or an empty string for a root listing.
 * @param list Nonzero to list a directory, zero to read a file.
 */
void filesystem_command(const char *path, uint16_t list)
{
    struct minix_inode inode;
    enum minix_status status;
    uint16_t temporary = open_files.driver == 0;

    if (*path == 0 && list) {
        path = "/";
    }
    if (*path != '/') {
        print(list ? "Usage: ls [/directory]\r\n" : "Usage: cat /file\r\n");
        return;
    }
    if (temporary) {
        status = mount_data(0);
        if (status != MINIX_OK) {
            report_status(status);
            return;
        }
    }
    if (list) {
        status = minix_lookup(&volume, path, &inode);
        if (status == MINIX_OK) {
            status = list_directory(&inode);
        }
        report_status(status);
    } else {
        report_vfs_status(print_file(path));
    }
    if (temporary) {
        vfs_unmount(&open_files);
    }
}

/**
 * Parse a path and optional text from the editable console line.
 * @param arguments Writable string starting with an absolute filename.
 */
void filesystem_append(char *arguments)
{
    struct minix_inode directory;
    char *separator = 0;
    char *text = arguments;
    char *end;
    uint16_t count = 0;
    enum minix_status status;

    if (open_files.driver != 0) {
        report_status(MINIX_READ_ONLY);
        return;
    }
    if (*arguments != '/') {
        print("Usage: append /file [text]\r\n");
        return;
    }
    while (*text != 0 && *text != ' ') {
        if (*text == '/') {
            separator = text;
        }
        ++text;
    }
    if (*text == ' ') {
        *text++ = 0;
        end = text;
        while (*end != 0) {
            ++end;
        }
        if (end != text) {
            *end = '\n';
            count = end - text + 1u;
        }
    }
    if (separator[1] == 0) {
        report_status(MINIX_PATH);
        return;
    }
    *separator = 0;
    status = minix_mount(&volume, FLOPPY_SECTORS, read_volume_sector, write_volume_sector);
    if (status == MINIX_OK) {
        status = minix_lookup(&volume, separator == arguments ? "/" : arguments, &directory);
    }
    if (status == MINIX_OK) {
        status = minix_append(&volume, &directory, separator + 1, (const uint8_t *)text, count);
    }
    report_status(status);
}

/** Open the data floppy for a console session. */
void filesystem_mount(const char *unused)
{
    (void)unused;
    if (open_files.driver != 0) {
        report_vfs_status(VFS_BUSY);
    } else {
        report_status(mount_data(0));
    }
}

/** End a console mount after all descriptors have been closed. */
void filesystem_unmount(const char *unused)
{
    (void)unused;
    report_vfs_status(vfs_unmount(&open_files));
}

/** Open a regular file and print the descriptor on success. */
void filesystem_open(const char *path)
{
    uint16_t descriptor;
    enum vfs_status status = vfs_open(&open_files, path, &descriptor);

    if (status == VFS_OK) {
        console_file_byte('0' + descriptor);
        print("\r\n");
    } else {
        report_vfs_status(status);
    }
}

/**
 * Read one decimal token up to the magnitude of INT32_MIN.
 * @param text Advances to the next token on success.
 */
static uint16_t parse_decimal(const char **text, uint32_t *result)
{
    const char *next = *text;
    uint32_t value = 0;
    uint16_t digit;

    if (*next < '0' || *next > '9') {
        return 0;
    }
    do {
        digit = *next++ - '0';
        if (value > 214748364ul || (value == 214748364ul && digit > 8)) {
            return 0;
        }
        value = value * 10u + digit;
    } while (*next >= '0' && *next <= '9');
    if (*next != 0 && *next != ' ') {
        return 0;
    }
    while (*next == ' ') {
        ++next;
    }
    *text = next;
    *result = value;
    return 1;
}

/** Read raw file bytes from a console descriptor. */
void filesystem_read(const char *text)
{
    uint32_t descriptor;
    uint32_t requested;
    uint16_t received;
    uint16_t index;
    enum vfs_status status;

    if (!parse_decimal(&text, &descriptor) || descriptor > UINT16_MAX ||
        !parse_decimal(&text, &requested) || requested > sizeof file_buffer || *text != 0) {
        print("Usage: read descriptor count (up to 512 bytes)\r\n");
        return;
    }
    status = vfs_read(&open_files, (uint16_t)descriptor, file_buffer, (uint16_t)requested, &received);
    for (index = 0; index < received; ++index) {
        console_file_byte(file_buffer[index]);
    }
    report_vfs_status(status);
}

static uint16_t same_word(const char *left, const char *right)
{
    while (*left != 0 && *left == *right) {
        ++left;
        ++right;
    }
    if (*right != 0) {
        return 0;
    }
    while (*left == ' ') {
        ++left;
    }
    return *left == 0;
}

/** Change a descriptor position using a signed decimal offset and optional origin. */
void filesystem_seek(const char *text)
{
    uint32_t descriptor;
    uint32_t magnitude;
    uint32_t position;
    uint16_t negative;
    int32_t offset;
    enum vfs_origin origin = VFS_FROM_START;
    const char *usage = "Usage: seek descriptor offset [set|cur|end]\r\n";

    if (!parse_decimal(&text, &descriptor) || descriptor > UINT16_MAX) {
        print(usage);
        return;
    }
    negative = *text == '-';
    if (negative || *text == '+') {
        ++text;
    }
    if (!parse_decimal(&text, &magnitude) || (!negative && magnitude > INT32_MAX)) {
        print(usage);
        return;
    }
    if (same_word(text, "cur")) {
        origin = VFS_FROM_CURRENT;
    } else if (same_word(text, "end")) {
        origin = VFS_FROM_END;
    } else if (*text != 0 && !same_word(text, "set")) {
        print(usage);
        return;
    }
    offset = negative && magnitude == 0x80000000ul ? INT32_MIN : (int32_t)magnitude;
    if (negative && magnitude != 0x80000000ul) {
        offset = -offset;
    }
    report_vfs_status(vfs_seek(&open_files, (uint16_t)descriptor, offset, origin, &position));
}

/** Close a console descriptor. */
void filesystem_close(const char *text)
{
    uint32_t descriptor;

    if (!parse_decimal(&text, &descriptor) || descriptor > UINT16_MAX || *text != 0) {
        print("Usage: close descriptor\r\n");
        return;
    }
    report_vfs_status(vfs_close(&open_files, (uint16_t)descriptor));
}

/**
 * Run a disk program in the foreground, splitting arguments at spaces.
 * @param writable Nonzero to grant writes on a temporary data floppy mount.
 */
void filesystem_run(char *text, uint16_t writable)
{
    const char *argv[EXEC_ARG_LIMIT];
    uint16_t argc = 0;
    uint16_t descriptor;
    uint16_t exit_status;
    uint16_t temporary = open_files.driver == 0;
    enum minix_status mount_status;
    enum vfs_status open_status;
    enum exec_status status;

    if (*text != '/') {
        print(writable ? "Usage: runw /program [arguments]\r\n" : "Usage: run /program [arguments]\r\n");
        return;
    }
    if (writable && !temporary) {
        report_vfs_status(VFS_BUSY);
        return;
    }
    while (*text != 0) {
        if (argc == EXEC_ARG_LIMIT) {
            print("Too many program arguments.\r\n");
            return;
        }
        argv[argc++] = text;
        while (*text != 0 && *text != ' ') {
            ++text;
        }
        if (*text != 0) {
            *text++ = 0;
            while (*text == ' ') {
                ++text;
            }
        }
    }
    if (temporary) {
        mount_status = mount_data(writable);
        if (mount_status != MINIX_OK) {
            report_status(mount_status);
            return;
        }
    }
    open_status = vfs_open(&open_files, argv[0], &descriptor);
    if (open_status == VFS_OK) {
        status = exec_foreground(&open_files, descriptor, argc, argv, &exit_status);
        vfs_close(&open_files, descriptor);
        switch (status) {
        case EXEC_OK:
            print("Exit ");
            console_file_number(exit_status);
            print("\r\n");
            break;
        case EXEC_BAD_IMAGE:
            print("Invalid or unsupported a.out image.\r\n");
            break;
        case EXEC_IO:
            report_status(MINIX_IO);
            break;
        case EXEC_NO_MEMORY:
            print("Not enough conventional memory.\r\n");
            break;
        default:
            print("Program arguments are too long.\r\n");
            break;
        }
    } else {
        report_vfs_status(open_status);
    }
    if (temporary) {
        vfs_unmount(&open_files);
    }
}
