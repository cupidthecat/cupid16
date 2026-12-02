/**
 * @file trash.c
 * @brief Maintain a volume-local Trash directory with a durable origin record per entry.
 */
#include "trash.h"

#include "files.h"
#include "transfer.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>

static const char store_name[] = ".cupid-trash";
static const char store_format[] = "C16T1";

static int check_restore_parent(char *path, dev_t device);

const char *trash_leaf(const char *original) {
    const char *leaf = original;
    for (const char *p = original; *p; ++p)
        if (*p == '/')
            leaf = p + 1;
    return leaf;
}

/** @brief Reusable path and its prefix lengths during one operation. */
struct trash_path {
    char text[CUPID16_PATH_MAX + 1u]; ///< Retains the mount, store and slot prefixes.
    unsigned mount;                   ///< Length of the canonical mount path.
    unsigned store;                   ///< Length through the store component.
    unsigned slot;                    ///< Length through the slot component.
};

/** @brief Set errno and return the native error sentinel. */
static int fail(int error) {
    errno = error;
    return -1;
}

/**
 * @brief Compare an absolute path with an ancestor, on a component boundary.
 * @param[in] path Canonical absolute path.
 * @param[in] prefix Ancestor path as a byte span.
 * @param[in] length Length of prefix.
 * @return Nonzero if the paths match or path is below prefix.
 */
static int contains(const char *path, const char *prefix, unsigned length) {
    if (length == 1u)
        return *path == '/';
    return strlen(path) >= length && !memcmp(path, prefix, length) &&
           (!path[length] || path[length] == '/');
}

/**
 * @brief Reject empty, dot and dot-dot components in an absolute pathname.
 * @param[in] path Path to validate.
 * @return Nonzero if the syntax is canonical.
 */
static int canonical(const char *path) {
    if (*path++ != '/')
        return 0;
    while (*path) {
        const char *end = strchr(path, '/');
        unsigned bytes = end ? (unsigned)(end - path) : strlen(path);
        if (!bytes || (bytes == 1 && *path == '.') || (bytes == 2 && !memcmp(path, "..", 2)))
            return 0;
        if (!end)
            return 1;
        path = end + 1;
        if (!*path)
            return 0;
    }
    return 1;
}

/**
 * @brief Check that a path is on the expected volume and outside the store.
 * @param[in] path Store path with mount and store prefix lengths.
 * @param[in] candidate Canonical absolute pathname.
 * @return Nonzero for an ordinary path on this mount.
 */
static int ordinary_path(const struct trash_path *path, const char *candidate) {
    return contains(candidate, path->text, path->mount) &&
           !contains(candidate, path->text, path->store);
}

/**
 * @brief Read a small regular file after checking its type and identity.
 * @param[in] name Metadata path.
 * @param[in] device Expected volume.
 * @param[out] output Destination buffer.
 * @param[in] capacity Capacity of output in bytes.
 * @return Length of the file or minus one with errno set.
 */
static int read_metadata(const char *name, dev_t device, char *output, unsigned capacity) {
    struct stat expected, actual;
    if (lstat(name, &expected) < 0)
        return -1;
    if (!S_ISREG(expected.st_mode) || expected.st_dev != device ||
        (uint32_t)expected.st_size > capacity)
        return fail(EINVAL);
    int fd = open(name, O_RDONLY);
    if (fd < 0)
        return -1;
    int result = -1;
    if (!fstat(fd, &actual)) {
        if (!desktop_entry_matches(&expected, &actual) || expected.st_size != actual.st_size) {
            errno = EBUSY;
        } else {
            unsigned used = 0;
            while (used < (unsigned)actual.st_size) {
                ssize_t got = read(fd, output + used, (unsigned)actual.st_size - used);
                if (got <= 0) {
                    if (!got)
                        errno = EIO;
                    break;
                }
                used += got;
            }
            if (used == (unsigned)actual.st_size)
                result = used;
        }
    }
    int error = errno;
    if (close(fd) < 0 && result >= 0)
        return -1;
    errno = error;
    return result;
}

/**
 * @brief Write a new metadata file with exclusive creation.
 * @param[in] name Metadata path.
 * @param[in] data Bytes to store.
 * @param[in] length Number of bytes in data.
 * @return Zero when the complete file closes, or minus one with errno set.
 */
static int write_metadata(const char *name, const char *data, unsigned length) {
    int fd = open(name, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return -1;
    unsigned used = 0;
    while (used < length) {
        ssize_t sent = write(fd, data + used, length - used);
        if (sent <= 0) {
            if (!sent)
                errno = EIO;
            break;
        }
        used += sent;
    }
    int error = errno;
    if (close(fd) < 0 && used == length) {
        error = errno;
        used = 0;
    }
    if (used == length)
        return 0;
    unlink(name);
    return fail(error);
}

/**
 * @brief Check that an unmarked store contains no entries before recovering setup.
 * @param[in] name Path of the unmarked directory on the source volume.
 * @return Zero for an empty directory or minus one with errno set.
 */
static int check_empty_store(const char *name) {
    DIR *directory = opendir(name);
    if (!directory)
        return -1;
    const struct dirent *entry;
    do {
        errno = 0;
        entry = readdir(directory);
    } while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));
    int error = entry ? EEXIST : errno;
    if (closedir(directory) < 0 && !error)
        return -1;
    return error ? fail(error) : 0;
}

/**
 * @brief Resolve the reserved store and verify its format marker.
 * @param[out] path Canonical path and prefix lengths.
 * @param[in] volume Current mount record.
 * @param[in] create Nonzero when a writer can initialize a missing store.
 * @return Zero for an existing valid store or minus one with errno set.
 */
static int open_store(struct trash_path *path, const struct mount_info *volume, int create) {
    struct stat info;
    if ((volume->flags & MOUNT_UNAVAILABLE) || !volume->target[0])
        return fail(EIO);
    if (create && (volume->flags & MOUNT_READ_ONLY))
        return fail(EROFS);
    path->mount = strlen(volume->target);
    memcpy(path->text, volume->target, path->mount + 1u);
    if (desktop_path_append(path->text, path->mount, store_name) < 0)
        return -1;
    path->store = strlen(path->text);
    if (path->store + sizeof "/T0001/origin" - 1u > CUPID16_PATH_MAX)
        return fail(ENAMETOOLONG);
    int created = 0;
    if (lstat(path->text, &info) < 0) {
        if (errno != ENOENT || !create)
            return -1;
        if (mkdir(path->text, 0700) == 0)
            created = 1;
        else if (errno != EEXIST)
            return -1;
        if (lstat(path->text, &info) < 0)
            return -1;
    }
    if (!S_ISDIR(info.st_mode) || info.st_dev != volume->device)
        return fail(EBUSY);
    if (desktop_path_append(path->text, path->store, "format") < 0)
        return -1;
    int result;
    if (created) {
        result = write_metadata(path->text, store_format, sizeof store_format);
    } else {
        char format[sizeof store_format];
        result = read_metadata(path->text, volume->device, format, sizeof format);
        if (result == (int)sizeof format && !memcmp(format, store_format, sizeof format))
            result = 0;
        else if (result < 0 && errno == ENOENT && create) {
            // A first move can stop after mkdir and before writing the format marker.
            path->text[path->store] = 0;
            if (check_empty_store(path->text) < 0 ||
                desktop_path_append(path->text, path->store, "format") < 0)
                return -1;
            result = write_metadata(path->text, store_format, sizeof store_format);
        } else if (result >= 0) {
            result = fail(EINVAL);
        }
    }
    path->text[path->store] = 0;
    if (created && result < 0) {
        int error = errno;
        rmdir(path->text);
        return fail(error);
    }
    return result;
}

/**
 * @brief Resolve a current device number to its store.
 * @param[out] path Canonical path and prefix lengths.
 * @param[in] device Device number returned by stat.
 * @param[in] write Nonzero for an operation requiring writable storage.
 * @return Zero or minus one with errno set.
 */
static int find_store(struct trash_path *path, dev_t device, int write) {
    struct mount_info volume;
    if (!device || get_mount(device - 1u, &volume) != 1 || volume.device != device)
        return fail(ENOENT);
    if (write && (volume.flags & MOUNT_READ_ONLY))
        return fail(EROFS);
    return open_store(path, &volume, 0);
}

/**
 * @brief Append a slot number in the store's five-byte representation.
 * @param[in,out] path Store path.
 * @param[in] slot Nonzero slot number.
 * @return Zero or minus one when the path cannot be formed.
 */
static int slot_path(struct trash_path *path, uint16_t slot) {
    static const char hex[] = "0123456789ABCDEF";
    char name[6] = {'T', 0, 0, 0, 0, 0};
    for (unsigned i = 4; i; --i) {
        name[i] = hex[slot & 15u];
        slot >>= 4;
    }
    if (desktop_path_append(path->text, path->store, name) < 0)
        return -1;
    path->slot = strlen(path->text);
    return 0;
}

/**
 * @brief Parse a slot component returned by the directory stream.
 * @param[in] name NUL-terminated directory entry.
 * @return Slot number or zero if it is not a slot.
 */
static uint16_t slot_number(const char *name) {
    if (strlen(name) != 5 || *name++ != 'T')
        return 0;
    uint16_t slot = 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned digit = (unsigned char)name[i];
        if (digit >= '0' && digit <= '9')
            digit -= '0';
        else if (digit >= 'A' && digit <= 'F')
            digit -= 'A' - 10;
        else
            return 0;
        slot = (slot << 4) | digit;
    }
    return slot;
}

/**
 * @brief Open a published record, leaving the path at its payload.
 * @param[in,out] path Verified store path.
 * @param[in] key Address of the record.
 * @param[out] record Result on success.
 * @return Zero or minus one. ENOENT means there is no payload.
 */
static int load_record(struct trash_path *path, struct trash_key key, struct trash_record *record) {
    struct stat slot;
    if (!key.slot)
        return fail(EINVAL);
    if (slot_path(path, key.slot) < 0 || lstat(path->text, &slot) < 0)
        return -1;
    if (!S_ISDIR(slot.st_mode) || slot.st_dev != key.device)
        return fail(EBUSY);
    if (desktop_path_append(path->text, path->slot, "item") < 0 ||
        lstat(path->text, &record->info) < 0)
        return -1;
    if (record->info.st_dev != key.device)
        return fail(EXDEV);
    if (desktop_path_append(path->text, path->slot, "origin") < 0)
        return -1;
    int bytes = read_metadata(path->text, key.device, record->original, sizeof record->original);
    if (bytes < 0)
        return errno == ENOENT ? fail(EIO) : -1;
    if (bytes < 3 || record->original[bytes - 1] ||
        strlen(record->original) != (unsigned)bytes - 1u || !canonical(record->original) ||
        contains(record->original, "/.cupid-trash", sizeof store_name))
        return fail(EINVAL);
    record->key = key;
    return desktop_path_append(path->text, path->slot, "item");
}

/**
 * @brief Protect a mounted directory when moving its ancestor.
 * @param[in] source Canonical absolute path of the directory to move.
 * @return Zero if the directory has no attached mounts, or minus one with errno set.
 */
static int check_tree_mounts(const char *source) {
    struct mount_info volume;
    unsigned after = 0;
    unsigned length = strlen(source);
    int next;
    while ((next = get_mount(after, &volume)) == 1) {
        if ((volume.device != 1 && !volume.target[0]) || contains(volume.target, source, length))
            return fail(EBUSY);
        after = volume.device;
    }
    return next;
}

/**
 * @brief Remove an unpublished or already restored slot without touching its payload.
 * @param[in,out] path Store path containing the slot's prefix.
 */
static void clean_slot(struct trash_path *path) {
    if (desktop_path_append(path->text, path->slot, "restore") == 0)
        unlink(path->text);
    if (desktop_path_append(path->text, path->slot, "origin") == 0)
        unlink(path->text);
    path->text[path->slot] = 0;
    rmdir(path->text);
}

int trash_move(const char *folder, const char *name, const struct stat *expected,
               int (*canceled)(void)) {
    char source[CUPID16_PATH_MAX + 1u];
    struct trash_path path;
    struct stat info, parent;
    struct mount_info volume;
    if (!canonical(folder) || !desktop_files_child_name(name))
        return fail(EINVAL);
    unsigned length = strlen(folder);
    if (length > CUPID16_PATH_MAX)
        return fail(ENAMETOOLONG);
    memcpy(source, folder, length + 1u);
    if (desktop_path_append(source, length, name) < 0 || lstat(source, &info) < 0 ||
        stat(folder, &parent) < 0)
        return -1;
    if (!desktop_entry_matches(expected, &info))
        return fail(EBUSY);
    if (parent.st_dev != info.st_dev)
        return fail(EXDEV);
    if (check_restore_parent(source, info.st_dev) < 0)
        return -1;
    if (S_ISDIR(info.st_mode) && check_tree_mounts(source) < 0)
        return -1;
    if (canceled && canceled())
        return fail(EINTR);
    if (get_mount(info.st_dev - 1u, &volume) != 1 || volume.device != info.st_dev)
        return fail(ENOENT);
    unsigned mount_length = strlen(volume.target);
    if (!mount_length || !contains(source, volume.target, mount_length))
        return fail(EBUSY);
    const char *original = source + (mount_length == 1u ? 0 : mount_length);
    if (contains(original, "/.cupid-trash", sizeof store_name))
        return fail(EINVAL);
    if (open_store(&path, &volume, 1) < 0)
        return -1;
    uint16_t slot;
    for (slot = 1; slot; ++slot) {
        if (slot_path(&path, slot) < 0)
            return -1;
        if (mkdir(path.text, 0700) == 0)
            break;
        if (errno != EEXIST)
            return -1;
        if (canceled && canceled())
            return fail(EINTR);
    }
    if (!slot)
        return fail(ENOSPC);

    if (desktop_path_append(path.text, path.slot, "origin") < 0 ||
        write_metadata(path.text, original, strlen(original) + 1u) < 0 ||
        desktop_path_append(path.text, path.slot, "item") < 0) {
        int error = errno;
        clean_slot(&path);
        return fail(error);
    }
    int error = 0;
    if (canceled && canceled())
        error = EINTR;
    else if (lstat(source, &parent) < 0)
        error = errno;
    else if (!desktop_entry_matches(&info, &parent))
        error = EBUSY;
    else if (rename_noreplace(source, path.text) < 0)
        error = errno;
    if (error) {
        // A failing rename can have already published the new directory record.
        if (lstat(path.text, &parent) < 0 && errno == ENOENT)
            clean_slot(&path);
        return fail(error);
    }
    return 0;
}

int trash_read(struct trash_key key, struct trash_record *record) {
    struct trash_path path;
    if (find_store(&path, key.device, 0) < 0)
        return -1;
    return load_record(&path, key, record);
}

/**
 * @brief Visit published entries on one attached volume.
 * @param[in] volume Mount record for this scan.
 * @param[in] visit Callback receiving each complete record.
 * @param[in,out] context Passed through to visit.
 * @return Zero after the volume, a callback stop code, or minus one with errno set.
 */
static int scan_volume(const struct mount_info *volume,
                       int (*visit)(const struct trash_record *, const char *, void *),
                       void *context) {
    struct trash_path path;
    struct trash_record record;
    if (open_store(&path, volume, 0) < 0)
        return errno == ENOENT ? 0 : -1;
    DIR *directory = opendir(path.text);
    if (!directory)
        return -1;
    int result = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(directory);
        if (!entry) {
            if (errno)
                result = -1;
            break;
        }
        uint16_t slot = slot_number(entry->d_name);
        if (!slot)
            continue;
        if (load_record(&path, (struct trash_key){volume->device, slot}, &record) < 0) {
            if (errno == ENOENT)
                continue;
            result = -1;
            break;
        }
        result = visit(&record, volume->target, context);
        if (result)
            break;
    }
    int error = errno;
    if (closedir(directory) < 0 && !result)
        return -1;
    errno = error;
    return result;
}

int trash_scan(int (*visit)(const struct trash_record *, const char *, void *), void *context) {
    struct mount_info volume;
    unsigned after = 0;
    int next;
    while ((next = get_mount(after, &volume)) == 1) {
        after = volume.device;
        if (volume.flags & MOUNT_UNAVAILABLE)
            continue;
        int result = scan_volume(&volume, visit, context);
        if (result)
            return result;
    }
    return next;
}

/**
 * @brief Build the original system path using the volume's current mount point.
 * @param[in] path Store path containing the current mount prefix.
 * @param[in] original Saved volume-relative pathname.
 * @param[out] target Destination buffer of CUPID16_PATH_MAX plus one bytes.
 * @return Zero or minus one if the mounted path cannot fit.
 */
static int original_path(const struct trash_path *path, const char *original, char *target) {
    unsigned prefix = path->mount == 1u ? 0 : path->mount;
    unsigned length = strlen(original);
    if (prefix + length > CUPID16_PATH_MAX)
        return fail(ENAMETOOLONG);
    memcpy(target, path->text, prefix);
    memcpy(target + prefix, original, length + 1u);
    return 0;
}

int trash_mounted_folder(const struct trash_record *record, const char *mount, char *folder) {
    unsigned prefix = mount[1] ? strlen(mount) : 0;
    unsigned length = trash_leaf(record->original) - record->original - 1u;
    if (prefix + length > CUPID16_PATH_MAX)
        return fail(ENAMETOOLONG);
    memcpy(folder, mount, prefix);
    memcpy(folder + prefix, record->original, length);
    if (!prefix && !length)
        folder[length++] = '/';
    folder[prefix + length] = 0;
    return 0;
}

int trash_original_folder(const struct trash_record *record, char *folder) {
    struct mount_info volume;
    if (get_mount(record->key.device - 1u, &volume) != 1 || record->key.device != volume.device ||
        (volume.flags & MOUNT_UNAVAILABLE))
        return fail(ENOENT);
    return trash_mounted_folder(record, volume.target, folder);
}

/**
 * @brief Check whether an interrupted rename still has both directory entries.
 * @param[in] target Possible peer of the Trash payload.
 * @param[in] payload Identity of the Trash payload.
 * @return Zero if the target is absent or different, or minus one on a match or read failure.
 */
static int check_alias(const char *target, const struct stat *payload) {
    struct stat info;
    if (lstat(target, &info) == 0)
        return desktop_entry_matches(payload, &info) ? fail(EBUSY) : 0;
    return errno == ENOENT || errno == ENOTDIR ? 0 : -1;
}

/**
 * @brief Reopen a stored entry and protect a source name left by an interrupted rename.
 * @param[out] path Verified path of the payload.
 * @param[in] record Snapshot captured for the dialog.
 * @param[out] target Buffer for the original system path.
 * @return Zero for a verified entry or minus one with errno set.
 */
static int verify_record(struct trash_path *path, const struct trash_record *record, char *target) {
    struct trash_record current;
    if (find_store(path, record->key.device, 1) < 0 || load_record(path, record->key, &current) < 0)
        return -1;
    if (!desktop_entry_matches(&record->info, &current.info) ||
        strcmp(record->original, current.original))
        return fail(EBUSY);
    if (original_path(path, current.original, target) < 0 || check_alias(target, &current.info) < 0)
        return -1;

    if (desktop_path_append(path->text, path->slot, "restore") < 0)
        return -1;
    int bytes =
        read_metadata(path->text, record->key.device, current.original, sizeof current.original);
    if (bytes < 0 && errno != ENOENT)
        return -1;
    // Both names can survive an interrupted MINIX update. Leave them for filesystem repair.
    if (bytes >= 0) {
        if (bytes < 3 || current.original[bytes - 1] ||
            strlen(current.original) != (unsigned)bytes - 1u || !canonical(current.original))
            return fail(EINVAL);
        if (original_path(path, current.original, target) < 0)
            return -1;
        if (!ordinary_path(path, target))
            return fail(EINVAL);
        if (check_alias(target, &current.info) < 0 || unlink(path->text) < 0 ||
            original_path(path, record->original, target) < 0)
            return -1;
    }
    return desktop_path_append(path->text, path->slot, "item");
}

/**
 * @brief Reject a directory reached through a replaced symbolic link or another volume.
 * @param[in,out] path Canonical path of the restored entry, temporarily split at each slash.
 * @param[in] device Expected device number of its immediate parent.
 * @return Zero if every parent is a directory and the immediate parent is on device.
 */
static int check_restore_parent(char *path, dev_t device) {
    struct stat info;
    char *slash = path;
    dev_t parent = 1;
    while ((slash = strchr(slash + 1, '/'))) {
        *slash = 0;
        int result = lstat(path, &info);
        *slash = '/';
        if (result < 0)
            return -1;
        if (!S_ISDIR(info.st_mode))
            return fail(ENOTDIR);
        parent = info.st_dev;
    }
    return parent == device ? 0 : fail(EXDEV);
}

int trash_restore(const struct trash_record *record, const char *folder, int (*canceled)(void)) {
    struct trash_path path;
    char target[CUPID16_PATH_MAX + 1u];
    if (verify_record(&path, record, target) < 0)
        return -1;
    if (folder) {
        const char *leaf = trash_leaf(record->original);
        if (!canonical(folder))
            return fail(EINVAL);
        unsigned length = strlen(folder);
        if (length > CUPID16_PATH_MAX)
            return fail(ENAMETOOLONG);
        memcpy(target, folder, length + 1u);
        if (desktop_path_append(target, length, leaf) < 0)
            return -1;
    }
    if (!ordinary_path(&path, target))
        return fail(EXDEV);
    if (check_restore_parent(target, record->info.st_dev) < 0)
        return -1;
    const char *relative = target + (path.mount == 1u ? 0 : path.mount);
    int alternate = strcmp(relative, record->original) != 0;
    if (alternate) {
        struct stat info;
        if (lstat(target, &info) == 0)
            return fail(EEXIST);
        if (errno != ENOENT || desktop_path_append(path.text, path.slot, "restore") < 0 ||
            write_metadata(path.text, relative, strlen(relative) + 1u) < 0 ||
            desktop_path_append(path.text, path.slot, "item") < 0)
            return -1;
    }
    if (canceled && canceled())
        return fail(EINTR);
    if (rename_noreplace(path.text, target) < 0)
        return -1;
    clean_slot(&path);
    return 0;
}

const char *trash_purge(const struct trash_record *record, int *changed, int (*canceled)(void)) {
    struct trash_path path;
    char target[CUPID16_PATH_MAX + 1u];
    *changed = 0;
    if (verify_record(&path, record, target) < 0)
        return trash_error(errno);
    const char *error = desktop_delete_path(path.text, &record->info, changed, canceled);
    if (!error)
        clean_slot(&path);
    return error;
}

const char *trash_error(int error) {
    switch (error) {
        case ENOENT:
        case ENOTDIR:
            return "The entry or folder is gone.";
        case EEXIST:
            return "That name is already in use.";
        case ENOSPC:
            return "This disk is full.";
        case EROFS:
            return "This disk is read-only.";
        case EXDEV:
            return "Choose a folder on the original drive.";
        case EBUSY:
            return "An entry changed or a drive is mounted.";
        case ENAMETOOLONG:
            return "A path is too long.";
        case EINTR:
            return "Operation stopped.";
        default:
            return "Cannot read or update Trash.";
    }
}
