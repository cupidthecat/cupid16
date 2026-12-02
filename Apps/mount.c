/**
 * @file mount.c
 * @brief Attach and release external filesystems from the shell.
 */
#include <errno.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>

#ifdef DETACH_VOLUME
#define COMMAND "umount"
#define USAGE "usage: umount directory | device\n"
#else
#define COMMAND "mount"
#define USAGE "usage: mount [-r | -w] device directory\n"
#endif

/**
 * @brief Write a short diagnostic to standard error.
 * @param[in] text NUL-terminated message.
 */
static void message(const char *text) {
    size_t remaining = strlen(text);
    while (remaining) {
        ssize_t written = write(STDERR_FILENO, text, remaining);
        if (written <= 0)
            return;
        text += written;
        remaining -= written;
    }
}

/**
 * @brief Explain why the mount operation failed.
 * @param[in] path Requested attachment point.
 * @param[in] cause Saved errno from the native call.
 * @return Failure exit status.
 */
static int failure(const char *path, int cause) {
    const char *reason;
    switch (cause) {
        case EBUSY:
            reason = "device or directory in use";
            break;
        case ENOENT:
            reason = "path not found";
            break;
        case ENOTDIR:
            reason = "not a directory";
            break;
        case ENAMETOOLONG:
            reason = "name too long";
            break;
        case ELOOP:
            reason = "too many symbolic links";
            break;
        case EIO:
            reason = "cannot read or verify the volume";
            break;
        case EROFS:
            reason = "read-only operation required";
            break;
        case ENFILE:
            reason = "mount table full";
            break;
        default:
            reason = "invalid device or mount point";
            break;
    }
    message(COMMAND ": ");
    message(path);
    message(": ");
    message(reason);
    message("\n");
    return 1;
}

/**
 * @brief Apply the requested volume attachment or release.
 * @param[in] argc Count of command arguments including the program name.
 * @param[in] argv Startup arguments.
 * @return Zero on success, one after a syscall error, or two for invalid usage.
 */
int main(int argc, char **argv) {
#ifdef DETACH_VOLUME
    if (argc == 2)
        return umount(argv[1]) == 0 ? 0 : failure(argv[1], errno);
#else
    unsigned flags = 0;
    int device = 1;
    if (argc == 4 && (!strcmp(argv[1], "-r") || !strcmp(argv[1], "-w"))) {
        if (argv[1][1] == 'r')
            flags = MOUNT_READ_ONLY;
        ++device;
    }
    if (argc == device + 2)
        return mount(argv[device], argv[device + 1], flags) == 0 ? 0
                                                                 : failure(argv[device + 1], errno);
#endif
    message(USAGE);
    return 2;
}
