/**
 * @file transfer.c
 * @brief Move names and stage recursive copies in the destination directory.
 */
#include "transfer.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <utime.h>

/** @brief Saved parent directory position and the length of its two paths. */
struct level {
    off_t position;   ///< Offset of the next directory record.
    unsigned source;  ///< Parent source path length.
    unsigned staging; ///< Parent staging path length.
};

/** @brief Storage for one modal transfer, shared by copying and cleanup. */
static struct {
    char source[CUPID16_PATH_MAX + 1u];
    char staging[CUPID16_PATH_MAX + 1u];
    char target[CUPID16_PATH_MAX + 1u];
    struct level levels[CUPID16_PATH_MAX / 2u + 1u];
    uint8_t buffer[1024];
} work;

/** @brief Append a complete component, leaving the parent unchanged if it will not fit. */
static int append_name(char *path, unsigned length, const char *name) {
    unsigned bytes = strlen(name);
    unsigned slash = length && path[length - 1u] != '/';
    if (length + slash + bytes > CUPID16_PATH_MAX) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (slash)
        path[length++] = '/';
    memcpy(path + length, name, bytes + 1u);
    return 0;
}

/** @brief Compare entry identities without following a symbolic link. */
static int same_entry(const struct stat *a, const struct stat *b) {
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
           (a->st_mode & S_IFMT) == (b->st_mode & S_IFMT);
}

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

/** @brief Copy a regular file into a new name and close both descriptors. */
static int copy_file(const struct stat *info, int *created, int (*canceled)(void)) {
    struct stat opened;
    int input = open(work.source, O_RDONLY);
    if (input < 0)
        return -1;
    int result = fstat(input, &opened);
    if (!result && !same_entry(info, &opened)) {
        errno = EBUSY;
        result = -1;
    }
    if (!result) {
        int output = open(work.staging, O_WRONLY | O_CREAT | O_EXCL, info->st_mode & 0777u);
        if (output < 0) {
            result = -1;
        } else {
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

/** @brief Return the next real child and close the directory before descending. */
static int read_child(const char *path, off_t *position, char *name) {
    DIR *directory = opendir(path);
    if (!directory)
        return -1;
    errno = 0;
    if (*position)
        seekdir(directory, *position);
    struct dirent *entry = 0;
    if (!errno) {
        do {
            entry = readdir(directory);
        } while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));
    }
    int result = errno ? -1 : 0;
    if (entry) {
        *position = telldir(directory);
        if (*position < 0)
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

/**
 * @brief Walk a staged tree without pinning descriptors or using recursive stack frames.
 *
 * Copies traverse the original. Cleanup traverses the staging tree from the
 * first remaining child each time so deletion can change directory offsets.
 */
static int walk_tree(int cleanup, int (*canceled)(void)) {
    unsigned depth = 0;
    off_t position = 0;
    for (;;) {
        char name[CUPID16_NAME_MAX + 1u];
        struct stat info;
        if (!cleanup && canceled()) {
            errno = EINTR;
            return -1;
        }
        const char *path = cleanup ? work.staging : work.source;
        int next = read_child(path, &position, name);
        if (next < 0)
            return -1;
        if (!next) {
            if (cleanup) {
                if (rmdir(work.staging) < 0)
                    return -1;
            } else if (lstat(work.source, &info) < 0 || copy_time(work.staging, &info) < 0) {
                return -1;
            }
            if (!depth)
                return 0;
            const struct level *parent = &work.levels[--depth];
            work.staging[parent->staging] = 0;
            if (!cleanup)
                work.source[parent->source] = 0;
            position = cleanup ? 0 : parent->position;
            continue;
        }

        struct level here = {position, strlen(work.source), strlen(work.staging)};
        if (append_name(work.staging, here.staging, name) < 0 ||
            (!cleanup && append_name(work.source, here.source, name) < 0) || lstat(path, &info) < 0)
            return -1;
        int created = 0;
        if (!cleanup && copy_entry(&info, &created, canceled) < 0)
            return -1;
        if (S_ISDIR(info.st_mode)) {
            work.levels[depth++] = here;
            position = 0;
        } else {
            if (cleanup && unlink(work.staging) < 0)
                return -1;
            work.staging[here.staging] = 0;
            if (!cleanup)
                work.source[here.source] = 0;
            else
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
        case ENOSYS:
            return "This type of entry cannot be copied.";
        case ENOENT:
            return "An entry or folder is missing.";
        default:
            return "Cannot finish the transfer.";
    }
}

/** @brief Stage a file or folder under an unused name before publishing it. */
static const char *stage_copy(const struct stat *info, unsigned prefix, int (*canceled)(void)) {
    int created = 0, result = -1;
    unsigned root = 0;
    for (unsigned slot = 0; slot < 32u; ++slot) {
        char name[] = ".copy-00";
        name[6] += slot / 10u;
        name[7] += slot % 10u;
        memcpy(work.staging, work.target, prefix);
        work.staging[prefix] = 0;
        if (append_name(work.staging, prefix, name) < 0)
            return transfer_error(errno);
        root = strlen(work.staging);
        if (!strcmp(work.staging, work.target))
            continue;
        result = copy_entry(info, &created, canceled);
        if (!result || created || errno != EEXIST)
            break;
    }
    if (!result && S_ISDIR(info->st_mode))
        result = walk_tree(0, canceled);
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
        int removed = S_ISDIR(info->st_mode) ? walk_tree(1, canceled) : unlink(work.staging);
        if (removed < 0)
            return "Copy incomplete. A .copy- entry may remain.";
    }
    return transfer_error(error);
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
                             const char *destination, int move, int (*canceled)(void)) {
    struct stat info;
    if (folder[0] != '/')
        return "The original folder path is unavailable.";
    if (lstat(name, &info) < 0)
        return transfer_error(errno);
    if (!same_entry(&info, expected))
        return transfer_error(EBUSY);

    if (chdir(destination) < 0)
        return errno == ENAMETOOLONG ? transfer_error(errno) : "Cannot open destination folder.";
    int resolved = getcwd(work.target, sizeof work.target) != 0;
    int error = errno;
    if (chdir(folder) < 0)
        return "The original folder is no longer available.";
    if (!resolved)
        return transfer_error(error);

    unsigned prefix = strlen(work.target);
    unsigned parent = strlen(folder);
    memcpy(work.source, folder, parent + 1u);
    if (append_name(work.source, parent, name) < 0)
        return transfer_error(errno);

    if (S_ISDIR(info.st_mode) && inside_source(prefix))
        return "Choose a folder outside this entry.";
    if (append_name(work.target, prefix, name) < 0)
        return transfer_error(errno);
    struct stat existing;
    if (lstat(work.target, &existing) == 0)
        return transfer_error(EEXIST);
    if (errno != ENOENT)
        return transfer_error(errno);
    if (move)
        return rename_noreplace(work.source, work.target) < 0 ? transfer_error(errno) : 0;
    return stage_copy(&info, prefix, canceled);
}
