/**
 * @file transfer.c
 * @brief Copy, move and delete entries and folder trees from Files.
 */
#include "transfer.h"

#include "files.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>
#include <utime.h>

/** @brief Saved directory position and path lengths for the parent of a subtree. */
struct level {
    off_t position; ///< Offset of the next directory record.
    unsigned path;  ///< Parent path length in the walked tree.
    unsigned peer;  ///< Parent path length in the corresponding tree.
};

/** @brief Storage for one modal file operation. */
static struct {
    char source[CUPID16_PATH_MAX + 1u];
    char staging[CUPID16_PATH_MAX + 1u];
    char target[CUPID16_PATH_MAX + 1u];
    struct level levels[CUPID16_PATH_MAX / 2u + 1u];

    union {
        uint8_t buffer[1024];                          ///< Data being copied or compared.
        ino_t directories[CUPID16_PATH_MAX / 2u + 1u]; ///< Directory identities during Delete.
    };
} work;

/** @brief What to do with the entries in a transfer tree. */
enum tree_action {
    TREE_COPY,    ///< Copy the source into the staging directory.
    TREE_DISCARD, ///< Remove the failed staging directory.
    TREE_REMOVE,  ///< Remove source entries that still match the published copy.
    TREE_CHECK,   ///< Check a folder before any entry is deleted.
    TREE_DELETE,  ///< Delete entries from the checked source tree.
};

/** @brief State shared by the preflight and deletion walks. */
struct delete_tree {
    ino_t root;   ///< Inode selected in Files.
    int *changed; ///< Set after any entry is removed.
};

/** @brief Copy file data through a near buffer and honor short writes. */
static int stream_file(int input, int output, int (*canceled)(void)) {
    for (;;) {
        if (canceled()) {
            errno = EINTR;
            return -1;
        }
        ssize_t length = read(input, work.buffer, sizeof work.buffer);
        if (length <= 0)
            return length;
        ssize_t done = 0;
        while (done < length) {
            ssize_t written = write(output, work.buffer + done, length - done);
            if (written <= 0) {
                if (!written)
                    errno = ENOSPC;
                return -1;
            }
            done += written;
        }
    }
}

/** @brief Store the source modification time where the filesystem supports it. */
static int copy_time(const char *path, const struct stat *info) {
    const struct utimbuf times = {info->st_atime, info->st_mtime};
    return utime(path, &times);
}

/** @brief Open a regular file and verify that the path still names the expected inode. */
static int open_matching(const char *path, const struct stat *expected) {
    int fd = open(path, O_RDONLY);
    struct stat actual;
    if (fd < 0)
        return -1;
    if (fstat(fd, &actual) == 0) {
        if (desktop_entry_matches(expected, &actual))
            return fd;
        errno = EBUSY;
    }
    int error = errno;
    close(fd);
    errno = error;
    return -1;
}

/** @brief Copy a regular file into a new name and close both descriptors. */
static int copy_file(const struct stat *info, int *created, int (*canceled)(void)) {
    int input = open_matching(work.source, info);
    if (input < 0)
        return -1;
    int output = open(work.staging, O_WRONLY | O_CREAT | O_EXCL, info->st_mode & 0777u);
    int result = -1;
    if (output >= 0) {
        *created = 1;
        result = stream_file(input, output, canceled);
        int error = errno;
        if (close(output) < 0 && !result)
            result = -1;
        else
            errno = error;
        if (!result)
            result = copy_time(work.staging, info);
    }
    int error = errno;
    if (close(input) < 0 && !result)
        return -1;
    errno = error;
    return result;
}

/** @brief Create one staging node, recording whether it needs cleanup on failure. */
static int copy_entry(const struct stat *info, int *created, int (*canceled)(void)) {
    int result;
    if (S_ISREG(info->st_mode))
        return copy_file(info, created, canceled);
    if (S_ISDIR(info->st_mode)) {
        result = mkdir(work.staging, info->st_mode & 0777u);
    } else if (S_ISLNK(info->st_mode)) {
        ssize_t n = readlink(work.source, (char *)work.buffer, CUPID16_PATH_MAX + 1u);
        if (n < 0)
            return -1;
        if ((unsigned)n > CUPID16_PATH_MAX) {
            errno = ENAMETOOLONG;
            return -1;
        }
        work.buffer[n] = 0;
        result = symlink((char *)work.buffer, work.staging);
    } else {
        errno = ENOSYS;
        return -1;
    }
    if (!result)
        *created = 1;
    return result;
}

/** @brief Read a name without following its final link or crossing an unexpected mount. */
static int entry_on_volume(const char *path, dev_t device, struct stat *info) {
    if (lstat(path, info) < 0)
        return -1;
    if (device && info->st_dev != device) {
        errno = EXDEV;
        return -1;
    }
    return 0;
}

/**
 * @brief Return the next real child and close the directory before descending.
 *
 * @param[in] path Current directory.
 * @param[in] device Expected device, or zero to accept any volume.
 * @param[in] identity Expected directory inode during Delete, or null.
 * @param[in,out] position Slot offset to resume.
 * @param[out] name Buffer for one extended file name and its terminator.
 * @param[out] child Child metadata from the open directory during Delete, or null.
 * @return One for a child, zero at the end, or minus one with errno set.
 */
static int read_child(const char *path, dev_t device, const ino_t *identity, off_t *position,
                      char *name, struct stat *child) {
    struct stat expected, opened;
    if ((device || identity) && entry_on_volume(path, device, &expected) < 0)
        return -1;
    if (identity && (!S_ISDIR(expected.st_mode) || expected.st_ino != *identity)) {
        errno = EBUSY;
        return -1;
    }
    DIR *directory = opendir(path);
    if (!directory)
        return -1;
    errno = 0;
    if ((device || identity) && fstat(dirfd(directory), &opened) == 0 &&
        !desktop_entry_matches(&expected, &opened))
        errno = EBUSY;
    if (!errno && *position)
        seekdir(directory, *position);
    struct dirent_long record, *entry = 0;
    if (!errno) {
        do {
            entry = readdir_long(directory, &record);
        } while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));
    }
    int result = errno ? -1 : 0;
    if (entry) {
        *position = telldir(directory);
        if (*position < 0 || (child && dirlstat(directory, entry->d_name, child) < 0))
            result = -1;
        else {
            memcpy(name, entry->d_name, entry->d_namlen + 1u);
            result = 1;
        }
    }
    int error = errno;
    if (closedir(directory) < 0 && result >= 0)
        return -1;
    errno = error;
    return result;
}

/** @brief Check an entry's identity, mode, length and modification time. */
static int same_version(const struct stat *before, const struct stat *after) {
    return desktop_entry_matches(before, after) && before->st_size == after->st_size &&
           before->st_mtime == after->st_mtime && before->st_mode == after->st_mode;
}

/** @brief Compare the two regular files before allowing removal of the source. */
static int same_data(const struct stat *source, const struct stat *target, int (*canceled)(void)) {
    int input = open_matching(work.source, source);
    if (input < 0)
        return 0;
    int copy = open_matching(work.target, target);
    int same = 0;
    if (copy >= 0) {
        unsigned chunk = sizeof work.buffer / 2u;
        for (;;) {
            if (canceled()) {
                errno = EINTR;
                break;
            }
            ssize_t left = read(input, work.buffer, chunk);
            ssize_t right = read(copy, work.buffer + chunk, chunk);
            if (left < 0 || left != right || memcmp(work.buffer, work.buffer + chunk, left))
                break;
            if (!left) {
                struct stat original, published;
                same = fstat(input, &original) == 0 && same_version(source, &original) &&
                       lstat(work.target, &published) == 0 && same_version(target, &published);
                break;
            }
        }
        if (close(copy) < 0)
            same = 0;
    }
    return close(input) == 0 && same;
}

/** @brief Verify a source entry still has a counterpart on the destination volume. */
static int matches_copy(const struct stat *info, dev_t device, int (*canceled)(void)) {
    struct stat target;
    if (entry_on_volume(work.target, device, &target) < 0 ||
        (info->st_mode & S_IFMT) != (target.st_mode & S_IFMT))
        return 0;
    if (S_ISDIR(info->st_mode))
        return 1;
    if (info->st_size != target.st_size)
        return 0;
    if (S_ISREG(info->st_mode))
        return info->st_mode == target.st_mode && info->st_mtime == target.st_mtime &&
               same_data(info, &target, canceled);
    if (S_ISLNK(info->st_mode)) {
        char *left = (char *)work.buffer, *right = left + sizeof work.buffer / 2u;
        unsigned capacity = sizeof work.buffer / 2u;
        ssize_t length = readlink(work.source, left, capacity);
        return length >= 0 && (unsigned)length < capacity &&
               length == readlink(work.target, right, capacity) && !memcmp(left, right, length);
    }
    return 0;
}

/**
 * @brief Recheck a file after any preceding reads before removing its name.
 * @param[in] expected Identity, size, time and mode of the entry last checked.
 * @return Zero after unlinking the source, or minus one with errno set.
 */
static int remove_original(const struct stat *expected) {
    struct stat current;
    if (lstat(work.source, &current) < 0)
        return -1;
    if (!same_version(expected, &current)) {
        errno = EBUSY;
        return -1;
    }
    return unlink(work.source);
}

/**
 * @brief Walk a tree with one transient directory stream, even at the maximum depth.
 *
 * Delete keeps slot offsets because writable native directories clear a removed slot in place.
 * Transfer cleanup can restart at the first remaining entry.
 *
 * @param[in] action Walk to perform.
 * @param[in] device Expected device, or zero when a copy may cross mount points.
 * @param[in] target Device holding the staged or published copy, when applicable.
 * @param[in] canceled Callback that reports a pending Escape key.
 * @param[in,out] deletion Selected root and change flag for a Delete walk, or null.
 * @return Zero on completion, or minus one with errno set.
 */
static int walk_tree(enum tree_action action, dev_t device, dev_t target, int (*canceled)(void),
                     struct delete_tree *deletion) {
    char *path = action == TREE_DISCARD ? work.staging : work.source;
    char *peer = action == TREE_COPY ? work.staging : action == TREE_REMOVE ? work.target : 0;
    int resume = action == TREE_COPY || deletion;
    unsigned depth = 0;
    off_t position = 0;
    if (deletion)
        work.directories[0] = deletion->root;
    for (;;) {
        char name[CUPID16_LONG_NAME_MAX + 1u];
        struct stat info;
        if (action != TREE_DISCARD && canceled()) {
            errno = EINTR;
            return -1;
        }
        const ino_t *identity = deletion ? &work.directories[depth] : 0;
        int next = read_child(path, device, identity, &position, name, deletion ? &info : 0);
        if (next < 0)
            return -1;
        if (!next) {
            if (action == TREE_COPY) {
                if (lstat(work.source, &info) < 0 || copy_time(work.staging, &info) < 0)
                    return -1;
            } else if (action != TREE_CHECK) {
                if (action == TREE_REMOVE && (entry_on_volume(path, device, &info) < 0 ||
                                              !matches_copy(&info, target, canceled)))
                    return -1;
                if (action == TREE_DELETE) {
                    if (entry_on_volume(path, device, &info) < 0)
                        return -1;
                    if (!S_ISDIR(info.st_mode) || info.st_ino != *identity) {
                        errno = EBUSY;
                        return -1;
                    }
                }
                if (rmdir(path) < 0)
                    return -1;
                if (deletion)
                    *deletion->changed = 1;
            }
            if (!depth)
                return 0;
            const struct level *parent = &work.levels[--depth];
            path[parent->path] = 0;
            if (peer)
                peer[parent->peer] = 0;
            position = resume ? parent->position : 0;
            continue;
        }

        struct level here = {position, strlen(path), peer ? strlen(peer) : 0};
        if (desktop_path_append(path, here.path, name) < 0 ||
            (peer && desktop_path_append(peer, here.peer, name) < 0))
            return -1;
        if (deletion && info.st_dev != device) {
            errno = EXDEV;
            return -1;
        }
        if (!deletion && entry_on_volume(path, device, &info) < 0)
            return -1;
        int created = 0;
        if (action == TREE_COPY && copy_entry(&info, &created, canceled) < 0)
            return -1;
        if (action == TREE_REMOVE && !matches_copy(&info, target, canceled))
            return -1;
        if (S_ISDIR(info.st_mode)) {
            work.levels[depth++] = here;
            if (deletion)
                work.directories[depth] = info.st_ino;
            position = 0;
        } else {
            if ((action == TREE_DISCARD && unlink(path) < 0) ||
                ((action == TREE_REMOVE || action == TREE_DELETE) && remove_original(&info) < 0))
                return -1;
            if (action == TREE_DELETE)
                *deletion->changed = 1;
            path[here.path] = 0;
            if (peer)
                peer[here.peer] = 0;
            if (!resume)
                position = 0;
        }
    }
}

/** @brief Convert transfer errors to short messages for the modal dialog. */
static const char *transfer_error(int error) {
    switch (error) {
        case EINTR:
            return "Copy canceled.";
        case EEXIST:
            return "The destination already has that name.";
        case ENOSPC:
            return "The destination disk is full.";
        case EROFS:
            return "This disk is read-only.";
        case ENAMETOOLONG:
            return "A path is too long.";
        case EBUSY:
            return "The entry changed or is in use.";
        case EXDEV:
            return "The folder contains a mounted drive.";
        case ENOSYS:
            return "This type of entry cannot be copied.";
        case ENOENT:
            return "An entry or folder is missing.";
        default:
            return "Cannot finish the transfer.";
    }
}

/** @brief Stage a file or folder under an unused name before publishing it. */
static const char *stage_copy(const struct stat *info, unsigned prefix, dev_t source, dev_t target,
                              int (*canceled)(void)) {
    int created = 0, result = -1;
    unsigned root = 0;
    for (unsigned slot = 0; slot < 32u; ++slot) {
        char name[] = ".copy-00";
        name[6] += slot / 10u;
        name[7] += slot % 10u;
        memcpy(work.staging, work.target, prefix);
        work.staging[prefix] = 0;
        if (desktop_path_append(work.staging, prefix, name) < 0)
            return transfer_error(errno);
        root = strlen(work.staging);
        if (!strcmp(work.staging, work.target))
            continue;
        result = copy_entry(info, &created, canceled);
        if (!result || created || errno != EEXIST)
            break;
    }
    if (!result && S_ISDIR(info->st_mode))
        result = walk_tree(TREE_COPY, source, target, canceled, 0);
    if (!result && canceled()) {
        errno = EINTR;
        result = -1;
    }
    if (!result)
        result = rename_noreplace(work.staging, work.target);
    if (!result)
        return 0;

    int error = errno;
    work.staging[root] = 0;
    if (created) {
        int removed = S_ISDIR(info->st_mode) ? walk_tree(TREE_DISCARD, target, 0, canceled, 0)
                                             : unlink(work.staging);
        if (removed < 0)
            return "Copy incomplete. A .copy- entry may remain.";
    }
    return transfer_error(error);
}

/** @brief Publish a complete copy before removing the original from a different volume. */
static const char *move_across(const struct stat *info, const struct stat *target, unsigned prefix,
                               int *changed, int (*canceled)(void)) {
    struct mount_info volume;
    struct stat current;
    if (get_mount(info->st_dev - 1u, &volume) != 1 || volume.device != info->st_dev ||
        (volume.flags & MOUNT_UNAVAILABLE))
        return "The source disk is unavailable.";
    if (volume.flags & MOUNT_READ_ONLY)
        return "The source disk is read-only.";

    char saved = work.target[prefix];
    work.target[prefix] = 0;
    int directory = open(work.target, O_RDONLY | O_DIRECTORY);
    work.target[prefix] = saved;
    if (directory < 0)
        return "Cannot open destination folder.";

    const char *message = "The destination folder changed.";
    if (fstat(directory, &current) == 0 && desktop_entry_matches(target, &current)) {
        message = stage_copy(info, prefix, info->st_dev, target->st_dev, canceled);
        if (!message) {
            *changed = 1;
            if (canceled() || entry_on_volume(work.source, info->st_dev, &current) < 0 ||
                !desktop_entry_matches(info, &current) ||
                !matches_copy(&current, target->st_dev, canceled) ||
                (S_ISDIR(info->st_mode)
                     ? walk_tree(TREE_REMOVE, info->st_dev, target->st_dev, canceled, 0)
                     : remove_original(&current)) < 0)
                message = "Copied. Source removal stopped.";
        }
    }
    close(directory);
    return message;
}

/** @brief Check the canonical destination before appending its final name. */
static int inside_source(unsigned destination_length) {
    unsigned length = strlen(work.source);
    if (destination_length < length)
        return 0;
    char slash = work.target[length];
    if (slash && slash != '/')
        return 0;
    work.target[length] = 0;
    int inside = strcmp(work.target, work.source) == 0;
    work.target[length] = slash;
    return inside;
}

const char *desktop_transfer(const char *folder, const char *name, const struct stat *expected,
                             const char *destination, int move, int *changed,
                             int (*canceled)(void)) {
    struct stat info, target;
    *changed = 0;
    if (folder[0] != '/')
        return "The original folder path is unavailable.";
    if (lstat(name, &info) < 0)
        return transfer_error(errno);
    if (!desktop_entry_matches(&info, expected))
        return transfer_error(EBUSY);

    if (chdir(destination) < 0)
        return errno == ENAMETOOLONG ? transfer_error(errno) : "Cannot open destination folder.";
    int resolved = getcwd(work.target, sizeof work.target) && stat(".", &target) == 0;
    int error = errno;
    if (chdir(folder) < 0)
        return "The original folder is no longer available.";
    if (!resolved)
        return transfer_error(error);

    unsigned prefix = strlen(work.target);
    unsigned parent = strlen(folder);
    memcpy(work.source, folder, parent + 1u);
    if (desktop_path_append(work.source, parent, name) < 0)
        return transfer_error(errno);
    struct stat current;
    if (lstat(work.source, &current) < 0 || !desktop_entry_matches(&info, &current))
        return transfer_error(EBUSY);

    if (S_ISDIR(info.st_mode) && inside_source(prefix))
        return "Choose a folder outside this entry.";
    // The source folder is already the working directory.
    memcpy(work.source, name, strlen(name) + 1u);
    if (desktop_path_append(work.target, prefix, name) < 0)
        return transfer_error(errno);
    struct stat existing;
    if (lstat(work.target, &existing) == 0)
        return transfer_error(EEXIST);
    if (errno != ENOENT)
        return transfer_error(errno);
    if (!move)
        return stage_copy(&info, prefix, 0, target.st_dev, canceled);
    if (rename_noreplace(work.source, work.target) == 0)
        return 0;
    if (errno != EXDEV || info.st_dev == target.st_dev)
        return transfer_error(errno);
    return move_across(&info, &target, prefix, changed, canceled);
}

/**
 * @brief Describe why Delete stopped.
 * @param[in] error Error from the operation.
 * @return Borrowed text for the Delete dialog.
 */
static const char *delete_error(int error) {
    switch (error) {
        case EINTR:
            return "Deletion stopped.";
        case ENOENT:
            return "This entry is gone.";
        case ENOTEMPTY:
            return "The folder changed. Select it again.";
        case EROFS:
        case EBUSY:
        case EXDEV:
        case ENAMETOOLONG:
            return transfer_error(error);
        default:
            return "Cannot delete this entry.";
    }
}

/**
 * @brief Read the device containing the parent of the deletion path.
 * @param[out] parent Parent directory metadata on success.
 * @return Zero or minus one with errno set.
 */
static int delete_parent(struct stat *parent) {
    if (work.source[0] != '/')
        return lstat(".", parent);
    char *leaf = work.source;
    for (char *p = leaf; *p; ++p)
        if (*p == '/')
            leaf = p;
    if (leaf == work.source)
        return lstat("/", parent);
    *leaf = 0;
    int result = lstat(work.source, parent);
    *leaf = '/';
    return result;
}

const char *desktop_delete(const char *name, const struct stat *expected, int *changed,
                           int (*canceled)(void)) {
    if (!desktop_files_child_name(name)) {
        *changed = 0;
        return "Select a file or folder.";
    }
    return desktop_delete_path(name, expected, changed, canceled);
}

const char *desktop_delete_path(const char *path, const struct stat *expected, int *changed,
                                int (*canceled)(void)) {
    struct stat info;
    *changed = 0;
    unsigned length = strlen(path);
    if (!length || path[length - 1u] == '/')
        return "Select a file or folder.";
    if (length > CUPID16_PATH_MAX)
        return delete_error(ENAMETOOLONG);
    if (lstat(path, &info) < 0)
        return delete_error(errno);
    if (!desktop_entry_matches(expected, &info))
        return delete_error(EBUSY);
    if (canceled())
        return delete_error(EINTR);
    memcpy(work.source, path, length + 1u);

    if (!S_ISDIR(info.st_mode)) {
        if (remove_original(&info) < 0)
            return delete_error(errno);
    } else {
        struct stat parent;
        if (delete_parent(&parent) < 0)
            return delete_error(errno);
        if (info.st_dev != parent.st_dev)
            return delete_error(EXDEV);
        struct mount_info volume;
        if (get_mount(info.st_dev - 1u, &volume) != 1 || volume.device != info.st_dev ||
            (volume.flags & MOUNT_UNAVAILABLE))
            return "This disk is unavailable.";
        if (volume.flags & MOUNT_READ_ONLY)
            return delete_error(EROFS);

        struct delete_tree deletion = {info.st_ino, changed};
        if (walk_tree(TREE_CHECK, info.st_dev, 0, canceled, &deletion) < 0 ||
            walk_tree(TREE_DELETE, info.st_dev, 0, canceled, &deletion) < 0)
            return delete_error(errno);
    }
    *changed = 1;
    return 0;
}
