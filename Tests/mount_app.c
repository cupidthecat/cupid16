/**
 * @file mount_app.c
 * @brief Check the mounted-volume ABI through a native program on the external disk.
 */
#include "../Apps/Desktop/Files/transfer.h"
#include "../Apps/Desktop/Files/trash.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>

static int edited;

/** @brief Change an original as soon as its staged copy becomes visible. */
static int edit_after_publish(void) {
    struct stat info;
    static const char source[] = "/mnt/in/interrupted/tree/note";
    static const char published[] = "/mnt/out/interrupted/tree/note";
    if (!edited && lstat(published, &info) == 0) {
        if (lstat(source, &info) < 0)
            return 1;
        struct utimbuf times = {info.st_atime, info.st_mtime};
        int fd = open(source, O_WRONLY | O_TRUNC);
        if (fd < 0)
            return 1;
        edited = write(fd, "modified\n", 9) == 9;
        if (close(fd) < 0)
            edited = 0;
        if (edited && utime(source, &times) < 0)
            edited = 0;
    }
    return 0;
}

/** @brief Verify cleanup leaves a changed original after the destination is published. */
static int check_changed_source(void) {
    static const char folder[] = "/mnt/in/interrupted";
    struct stat info;
    int changed = 0;
    if (chdir(folder) || lstat("tree", &info))
        return 12;
    const char *error = desktop_transfer(folder, "tree", &info, "/mnt/out/interrupted", 1, &changed,
                                         edit_after_publish);
    return !edited || !changed || !error || strcmp(error, "Copied. Source removal stopped.") ? 13
                                                                                             : 0;
}

/**
 * @brief Stop the delete walk once its first file is gone.
 * @return Nonzero after the first deletion reached disk.
 */
static int stop_after_delete(void) {
    struct stat info;
    return lstat("tree/first", &info) < 0 && errno == ENOENT;
}

/** @brief Allow a test operation to finish without a cancellation request. */
static int keep_going(void) {
    return 0;
}

/**
 * @brief Verify a partially deleted folder can be retried without touching a link target.
 *
 * @return Zero when deletion stops after its first file and finishes on retry.
 */
static int check_canceled_delete(void) {
    struct stat tree, leaf;
    int changed;
    if (lstat("tree", &tree) < 0 || lstat("tree/first", &leaf) < 0)
        return 14;
    const char *error = desktop_delete("tree", &tree, &changed, stop_after_delete);
    if (!error || strcmp(error, "Deletion stopped.") || !changed ||
        lstat("tree/first", &leaf) == 0 || errno != ENOENT || lstat("tree/nested/last", &leaf) < 0)
        return 15;
    if (desktop_delete("tree", &tree, &changed, keep_going) || !changed ||
        lstat("tree", &leaf) == 0 || errno != ENOENT || lstat("untouched", &leaf) < 0)
        return 16;
    return 0;
}

/**
 * @brief Refuse to delete a mounted root or a tree containing a mounted drive.
 * @param[in] tree Single component selected for deletion.
 * @param[in] untouched Path of a file that must survive the failed preflight.
 * @return Zero if nothing was removed.
 */
static int check_mounted_delete(const char *tree, const char *untouched) {
    struct stat info;
    int changed;
    if (lstat(tree, &info) < 0)
        return 17;
    const char *error = desktop_delete(tree, &info, &changed, keep_going);
    return !error || strcmp(error, "The folder contains a mounted drive.") || changed ||
                   lstat(untouched, &info) < 0
               ? 18
               : 0;
}

static unsigned trash_checks;

/**
 * @brief Cancel a move after the origin record has been written.
 * @return Nonzero on the second cancellation check.
 */
static int stop_staged_trash(void) {
    return ++trash_checks >= 2;
}

/** @brief Stop before the restore rename. */
static int stop_trash_restore(void) {
    return 1;
}

/**
 * @brief Move a path using the same Trash code as Files.
 * @param[in,out] source Absolute path whose parent is separated temporarily.
 * @param[in] interrupted Nonzero to cancel after staging the origin record.
 * @return Zero or the native error.
 */
static int check_trash_move(char *source, int interrupted) {
    struct stat info;
    if (lstat(source, &info) < 0)
        return errno;
    const char *name = trash_leaf(source);
    if (name == source || !*name)
        return EINVAL;
    char *slash = (char *)name - 1;
    if (slash == source)
        return trash_move("/", name, &info, interrupted ? stop_staged_trash : 0) < 0 ? errno : 0;
    *slash = 0;
    return trash_move(source, name, &info, interrupted ? stop_staged_trash : 0) < 0 ? errno : 0;
}

/**
 * @brief Print a record's original path on its volume.
 * @param[in] record Borrowed entry from the Trash scan.
 * @param[in] mount Mount point, unused when printing volume-relative paths.
 * @param[in] ignored Unused callback context.
 * @return Zero to continue.
 */
static int print_trash(const struct trash_record *record, const char *mount, void *ignored) {
    (void)mount;
    (void)ignored;
    write(STDOUT_FILENO, record->original, strlen(record->original));
    write(STDOUT_FILENO, "\n", 1);
    return 0;
}

/**
 * @brief Capture the first entry for a restore probe.
 * @param[in] record Borrowed entry from the Trash scan.
 * @param[in] mount Mount point, unused for the restore probe.
 * @param[out] target Copy of that entry.
 * @return One to stop the scan.
 */
static int capture_trash(const struct trash_record *record, const char *mount, void *target) {
    (void)mount;
    *(struct trash_record *)target = *record;
    return 1;
}

/**
 * @brief Restore the first visible entry.
 * @param[in] folder Optional alternate destination.
 * @param[in] interrupted Nonzero to cancel before the rename.
 * @return Zero or the native error.
 */
static int check_trash_restore(const char *folder, int interrupted) {
    struct trash_record record;
    int result = trash_scan(capture_trash, &record);
    if (result != 1)
        return result < 0 ? errno : ENOENT;
    return trash_restore(&record, folder, interrupted ? stop_trash_restore : 0) < 0 ? errno : 0;
}

/**
 * @brief Verify stat identity, directory anchors and file descriptions across volumes.
 * @param[in] argc Argument count, including the executable name.
 * @param[in] argv Optional filesystem operation to exercise instead of the ABI checks.
 * @return Zero on success or a distinct nonzero status for a failed check.
 */
int main(int argc, char **argv) {
    static const char file[] = "/mnt/media/tree/note";
    static const char target[] = "/mnt/media";
    struct stat sys, external, info;
    struct mount_info mount;
    DIR *top, *tree;
    char bytes[8];
    int descriptor, status;
    pid_t child;

    if (argc == 2 && !strcmp(argv[1], "interrupt"))
        return check_changed_source();
    if (argc == 2 && !strcmp(argv[1], "cancel-delete"))
        return check_canceled_delete();
    if (argc == 4 && !strcmp(argv[1], "mounted-delete"))
        return check_mounted_delete(argv[2], argv[3]);
    if (argc == 3 && (!strcmp(argv[1], "trash-put") || !strcmp(argv[1], "trash-put-cancel")))
        return check_trash_move(argv[2], !strcmp(argv[1], "trash-put-cancel"));
    if (argc == 2 && !strcmp(argv[1], "trash-list"))
        return trash_scan(print_trash, 0) < 0 ? errno : 0;
    if ((argc == 2 || argc == 3) &&
        (!strcmp(argv[1], "trash-restore") || !strcmp(argv[1], "trash-restore-cancel")))
        return check_trash_restore(argc == 3 ? argv[2] : 0,
                                   !strcmp(argv[1], "trash-restore-cancel"));
    if (stat("/mnt", &sys) || stat(file, &external) || sys.st_dev == external.st_dev ||
        !S_ISREG(external.st_mode))
        return 1;
    top = opendir(target);
    tree = top ? opendirat(top, "tree") : 0;
    if (!tree || dirlstat(tree, "note", &info) || info.st_dev != external.st_dev ||
        info.st_ino != external.st_ino)
        return 2;
    if (dirlstat(top, "..", &info) || info.st_dev != sys.st_dev || info.st_ino != sys.st_ino)
        return 3;
    descriptor = open(file, O_RDONLY);
    if (descriptor < 0 || fstat(descriptor, &info) || info.st_dev != external.st_dev ||
        info.st_ino != external.st_ino || read(descriptor, bytes, 4) != 4 || bytes[0] != 'F' ||
        lseek(descriptor, -2, SEEK_CUR) != 2 || read(descriptor, bytes, 1) != 1 || bytes[0] != 'o')
        return 4;
    if (chdir(target) || umount(target) != -1 || errno != EBUSY)
        return 5;
    child = fork();
    if (!child) {
        if (stat("tree/note", &info) || info.st_ino != external.st_ino ||
            info.st_dev != external.st_dev)
            _exit(1);
        _exit(0);
    }
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status))
        return 6;
    if (chdir("/") || closedir(top) || closedir(tree) || close(descriptor))
        return 7;
    if (rename("/mnt/media/tree/note", "/tmp/moved") != -1 || errno != EXDEV ||
        link("/mnt/media/tree/note", "/tmp/linked") != -1 || errno != EXDEV)
        return 8;
    if (get_mount(0, &mount) != 1 || mount.device != sys.st_dev || mount.flags ||
        strcmp(mount.source, "root") || strcmp(mount.target, "/"))
        return 9;
    if (get_mount(sys.st_dev, &mount) != 1 || mount.device != external.st_dev || mount.flags ||
        strcmp(mount.source, "hd0:2") || strcmp(mount.target, target))
        return 10;
    if (get_mount(external.st_dev, &mount) != 0 || get_mount(0, 0) != -1 || errno != EFAULT)
        return 11;
    return 0;
}
