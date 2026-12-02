/**
 * @file files.c
 * @brief Connects monitor commands to the mounted volume and foreground loader.
 */

#include "exec.h"
#include "minix.h"
#include "power.h"
#include "rtc.h"

/**
 * @brief Selected volume size in 512-byte sectors.
 */
extern uint16_t volume_sectors;

/**
 * @brief BIOS drive number of the selected system or data volume.
 */
extern uint8_t volume_drive;
/**
 * @brief Read one sector from the selected volume into kernel memory.
 *
 * @param[in] sector Zero-based sector within the selected volume.
 * @param[out] destination Destination with room for 512 bytes.
 * @return One on success, zero on sector I/O failure.
 */
extern uint16_t disk_read(uint16_t sector, void *destination);
/**
 * @brief Write one sector from kernel memory to the selected volume.
 *
 * @param[in] sector Zero-based sector within the selected volume.
 * @param[in] source Source containing 512 bytes.
 * @return One on success, zero on sector I/O failure.
 */
extern uint16_t disk_write(uint16_t sector, const void *source);
/**
 * @brief Emit one character through the monitor console.
 *
 * @param[in] byte Character in the low byte.
 */
extern void console_file_byte(uint16_t byte);
/**
 * @brief Print an unsigned word in decimal.
 *
 * @param[in] value Number to print.
 */
extern void console_file_number(uint16_t value);

/**
 * @brief MINIX caches and mount geometry for the selected volume.
 */
static struct minix_volume volume;

/**
 * @brief Read a sector on the boot-selected volume.
 * @param[in] device Unused context for the BIOS-selected root.
 * @param[in] sector Sector relative to the volume.
 * @param[out] destination Space for one 512-byte sector.
 * @return Nonzero on a complete transfer.
 */
static uint16_t read_root_sector(void *device, uint16_t sector, void *destination) {
    (void)device;
    return disk_read(sector, destination);
}

/**
 * @brief Write a sector on the boot-selected volume.
 * @param[in] device Unused context for the BIOS-selected root.
 * @param[in] sector Sector relative to the volume.
 * @param[in] source One 512-byte sector.
 * @return Nonzero on a complete transfer.
 */
static uint16_t write_root_sector(void *device, uint16_t sector, const void *source) {
    (void)device;
    return disk_write(sector, source);
}
/**
 * @brief Monitor's open file descriptions on the mounted volume.
 */
static struct vfs_table open_files;
/**
 * @brief Scratch storage for console file I/O and foreground syscalls.
 */
static uint8_t file_buffer[512];

/**
 * @brief Send a terminated string to the monitor console.
 *
 * @param[in] text Null-terminated text.
 */
static void print(const char *text)
{
    while (*text != 0) {
        console_file_byte((uint8_t)*text++);
    }
}

/**
 * @brief Print directory names with nonprintable bytes replaced by question
 * marks.
 *
 * @param[in] inode Directory whose entries are listed.
 * @return MINIX_END on completion, or a filesystem error.
 */
static enum minix_status list_directory(const struct minix_inode *inode)
{
    struct vfs_dirent entry;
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

/**
 * @brief Stream a file to the console, adding CR before bare LF.
 *
 * @param[in] path Null-terminated absolute pathname.
 * @return VFS_END on completion, or an open or read error.
 */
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

/**
 * @brief Print a monitor diagnostic for a MINIX failure.
 *
 * @param[in] status Filesystem result to report.
 */
static void report_status(enum minix_status status)
{
    switch (status) {
    case MINIX_IO:
        print(volume_drive >= 0x80 ? "System disk I/O failed.\r\n"
                                   : "Data floppy I/O failed.\r\n");
        break;
    case MINIX_FORMAT:
        print(volume_drive >= 0x80
                  ? "Expected a MINIX V1 system partition with 30-byte names.\r\n"
                  : "Expected a MINIX V1 data floppy with 30-byte names.\r\n");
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
        print(volume_drive >= 0x80 ? "System volume is read-only.\r\n"
                                   : "Data floppy is read-only.\r\n");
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

/**
 * @brief Print a monitor diagnostic for a VFS failure.
 *
 * @param[in] status Filesystem result to report.
 */
static void report_vfs_status(enum vfs_status status)
{
    switch (status) {
    case VFS_UNMOUNTED:
        print(volume_drive >= 0x80 ? "No system volume is mounted.\r\n"
                                   : "No data floppy is mounted.\r\n");
        break;
    case VFS_BUSY:
        print(volume_drive >= 0x80 ? "System volume is busy.\r\n" : "Data floppy is busy.\r\n");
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

/**
 * @brief Mount the selected volume and attach it to the monitor file table.
 *
 * @param[in] writable Nonzero to provide a sector writer.
 * @return MINIX_OK or the mount error.
 */
static enum minix_status mount_data(uint16_t writable)
{
    enum minix_status status =
        minix_mount(&volume, volume_sectors, 0, read_root_sector, writable ? write_root_sector : 0);
    volume.clock = rtc_time;

    if (status == MINIX_OK) {
        vfs_mount(&open_files, &minix_vfs_driver, &volume);
    }
    return status;
}

/**
 * @brief List a directory or print a file on the selected volume.
 *
 * Without a monitor mount, keep the volume open only for this command.
 *
 * @param[in] path Absolute pathname, or an empty string for the root listing.
 * @param[in] list Nonzero to list a directory, zero to print a file.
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
 * @brief Parse a path and optional text from the editable console line.
 *
 * @param[in,out] arguments Writable command buffer containing a path and
 *     optional text.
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
    status = minix_mount(&volume, volume_sectors, 0, read_root_sector, write_root_sector);
    volume.clock = rtc_time;
    if (status == MINIX_OK) {
        status = minix_lookup(&volume, separator == arguments ? "/" : arguments, &directory);
    }
    if (status == MINIX_OK) {
        status = minix_append(&volume, &directory, separator + 1, (const uint8_t *)text, count);
    }
    report_status(status);
}

/**
 * @brief Open the selected volume for a console session.
 *
 * @param[in] unused Unused argument from the monitor dispatcher.
 */
void filesystem_mount(const char *unused)
{
    (void)unused;
    if (open_files.driver != 0) {
        report_vfs_status(VFS_BUSY);
    } else {
        report_status(mount_data(0));
    }
}

/**
 * @brief End a console mount after all descriptors have been closed.
 *
 * @param[in] unused Unused argument from the monitor dispatcher.
 */
void filesystem_unmount(const char *unused)
{
    (void)unused;
    report_vfs_status(vfs_unmount(&open_files));
}

/**
 * @brief Open a regular file and print the descriptor on success.
 *
 * @param[in] path Null-terminated absolute pathname.
 */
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
 * @brief Read one decimal token up to the magnitude of INT32_MIN.
 *
 * @param[in,out] text Token cursor, advanced past trailing spaces on success.
 * @param[out] result Parsed unsigned magnitude.
 * @return One on success or zero for invalid input or overflow.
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

/**
 * @brief Read raw file bytes from a console descriptor.
 *
 * @param[in] text Null-terminated monitor command arguments.
 */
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

/**
 * @brief Compare a command argument while allowing trailing spaces.
 *
 * @param[in] left Null-terminated argument.
 * @param[in] right Expected keyword.
 * @return Nonzero if the whole argument matches.
 */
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

/**
 * @brief Change a descriptor position using a signed decimal offset and
 * optional origin.
 *
 * @param[in] text Null-terminated monitor command arguments.
 */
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

/**
 * @brief Close a console descriptor.
 *
 * @param[in] text Null-terminated monitor command arguments.
 */
void filesystem_close(const char *text)
{
    uint32_t descriptor;

    if (!parse_decimal(&text, &descriptor) || descriptor > UINT16_MAX || *text != 0) {
        print("Usage: close descriptor\r\n");
        return;
    }
    report_vfs_status(vfs_close(&open_files, (uint16_t)descriptor));
}

/** @brief Access requested for a foreground program and its children. */
enum launch_mode {
    LAUNCH_READ_ONLY,  ///< The selected volume provides reads.
    LAUNCH_READ_WRITE, ///< The selected volume provides reads and writes.
    LAUNCH_SAFE,       ///< Read-only boot volume without graphics or media writes.
};

/**
 * @brief Run a command on the selected volume and report its exit status.
 *
 * An existing monitor mount can serve a read-only request. A write request
 * requires a temporary mount.
 *
 * @param[in] argv Array of argc argument strings. The first is an absolute
 *     program pathname.
 * @param[in] argc Number of argument strings, including the program name.
 * @param[in] launch Mount and device settings for this process group.
 */
static void run_program(const char *const *argv, uint16_t argc, enum launch_mode launch) {
    uint16_t writable = launch == LAUNCH_READ_WRITE;
    uint16_t descriptor;
    uint16_t exit_status;
    uint16_t temporary = open_files.driver == 0;
    enum minix_status mount_status;
    enum vfs_status open_status;
    enum exec_status status;

    if (writable && !temporary) {
        report_vfs_status(VFS_BUSY);
        return;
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
        status = exec_foreground(&open_files, descriptor, argc, argv, launch == LAUNCH_SAFE,
                                 &exit_status);
        vfs_close(&open_files, descriptor);
        power_apply();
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

/**
 * @brief Run a disk program in the foreground, splitting arguments at spaces.
 *
 * @param[in,out] text Writable absolute pathname and arguments separated by
 *     spaces. Separators are replaced with NUL bytes to delimit arguments.
 * @param[in] writable Nonzero to provide a sector writer.
 */
void filesystem_run(char *text, uint16_t writable) {
    const char *argv[EXEC_ARG_LIMIT];
    uint16_t argc = 0;

    if (*text != '/') {
        print(writable ? "Usage: runw /program [arguments]\r\n" : "Usage: run /program [arguments]\r\n");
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
    run_program(argv, argc, writable ? LAUNCH_READ_WRITE : LAUNCH_READ_ONLY);
}

/** @brief Startup sessions selected by the installed configuration. */
enum boot_session {
    BOOT_RECOVERY, ///< Return to the kernel monitor.
    BOOT_CONSOLE,  ///< Start the native shell.
    BOOT_DESKTOP,  ///< Start the desktop, then the native shell.
    BOOT_SAFE,     ///< Start the native shell with restricted device access.
};

/** @brief Read the requested session from /etc/boot.conf. */
static enum boot_session configured_session(void) {
    static const char startup[] = "/etc/boot.conf";
    static const char console[] = "mode=console";
    static const char desktop[] = "mode=desktop";
    static const char recovery[] = "mode=recovery";
    static const char safe[] = "mode=safe";
    uint16_t descriptor;
    uint16_t count;
    enum minix_status mounted = mount_data(0);
    enum vfs_status status;

    if (mounted != MINIX_OK) {
        report_status(mounted);
        return BOOT_RECOVERY;
    }
    status = vfs_open(&open_files, startup, &descriptor);
    if (status == VFS_NOT_FOUND) {
        vfs_unmount(&open_files);
        return BOOT_CONSOLE;
    }
    if (status == VFS_OK) {
        status = vfs_read(&open_files, descriptor, file_buffer, sizeof recovery + 2u, &count);
        vfs_close(&open_files, descriptor);
    }
    vfs_unmount(&open_files);
    if (status != VFS_OK && status != VFS_END) {
        report_vfs_status(status);
        return BOOT_RECOVERY;
    }

    if (status == VFS_OK) {
        if (count != 0 && file_buffer[count - 1] == '\n') {
            --count;
            if (count != 0 && file_buffer[count - 1] == '\r')
                --count;
        }
        // Check the length so a truncated line or embedded NUL cannot match.
        file_buffer[count] = 0;
        if (count == sizeof console - 1u && same_word((const char *)file_buffer, console))
            return BOOT_CONSOLE;
        if (count == sizeof desktop - 1u && same_word((const char *)file_buffer, desktop))
            return BOOT_DESKTOP;
        if (count == sizeof safe - 1u && same_word((const char *)file_buffer, safe))
            return BOOT_SAFE;
        if (count == sizeof recovery - 1u && same_word((const char *)file_buffer, recovery)) {
            print("Recovery selected in /etc/boot.conf.\r\n");
            return BOOT_RECOVERY;
        }
    }
    print("Use mode=console, mode=desktop, mode=safe or mode=recovery in /etc/boot.conf.\r\n");
    return BOOT_RECOVERY;
}

/** @brief Start the configured session after the keyboard recovery check. */
void filesystem_start(void) {
    const char *const shell[] = {"/bin/sh"};
    const char *const desktop[] = {"/bin/desktop"};
    enum boot_session session = configured_session();

    if (session == BOOT_RECOVERY)
        return;
    if (session == BOOT_DESKTOP)
        run_program(desktop, 1, LAUNCH_READ_WRITE);
    if (session == BOOT_SAFE) {
        print("Safe mode. The system volume is read-only.\r\n");
        run_program(shell, 1, LAUNCH_SAFE);
    } else {
        run_program(shell, 1, LAUNCH_READ_WRITE);
    }
}

/**
 * @brief Close monitor descriptors and detach the volume before power changes.
 *
 * Foreground programs have already exited. The BIOS sector writer completes
 * each request before returning, so there is no filesystem writeback pending.
 */
void filesystem_release(void) {
    uint16_t descriptor;

    if (open_files.driver != 0) {
        for (descriptor = 0; descriptor < VFS_DESCRIPTOR_COUNT; ++descriptor) {
            if (open_files.files[descriptor].used) {
                vfs_close(&open_files, descriptor);
            }
        }
        vfs_unmount(&open_files);
    }
}
