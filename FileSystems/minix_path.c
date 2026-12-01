/**
 * @file minix_path.c
 * @brief Resolve MINIX directory entries and symbolic link targets.
 */

#include "minix_internal.h"

/** @brief Maximum symbolic links followed in one pathname. */
#define SYMLINK_LIMIT 6u

enum minix_status minix_find_child(struct minix_volume *volume, const struct minix_inode *directory,
                                   const char *name, uint16_t length, uint16_t *number,
                                   uint32_t *slot) {
    struct vfs_dirent entry;
    uint32_t position = 0;
    uint32_t before;
    uint16_t index;
    enum minix_status status;

    if (slot != 0) {
        *slot = directory->size;
    }
    for (;;) {
        before = position;
        status = minix_next(volume, directory, &position, &entry);
        if (slot != 0 && *slot == directory->size && before < directory->size &&
            (status == MINIX_END || position - before > DIR_ENTRY_BYTES)) {
            *slot = before;
        }
        if (status != MINIX_OK) {
            return status == MINIX_END ? MINIX_MISSING : status;
        }
        for (index = 0; index < length && name[index] == entry.name[index]; ++index) {
        }
        if (index == length && entry.name[index] == 0) {
            if (slot != 0) {
                *slot = entry.offset;
            }
            *number = entry.inode;
            return MINIX_OK;
        }
    }
}

int minix_dot_name(const char *name, uint16_t length) {
    return name[0] == '.' && (length == 1 || (length == 2 && name[1] == '.'));
}

/**
 * @brief State for resuming a pathname walk after a symbolic link.
 */
struct minix_redirect {
    const char *suffix; ///< Unconsumed path, or null if the walk finished.
    uint16_t cwd;       ///< Parent directory of the symbolic link.
};

/**
 * @brief Walk a pathname until it ends or needs a symbolic link expansion.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Starting directory for a relative pathname.
 * @param[in] path NUL-terminated pathname.
 * @param[out] inode Resolved inode, or parent for an unused final component.
 * @param[in] mode How to handle the final component.
 * @param[out] leaf The final component for a parent result or a creatable name.
 * @param[out] redirect Continuation if a symbolic link must be expanded.
 * @return MINIX_OK on completion or a symbolic link stop, or a lookup error.
 */
static enum minix_status walk_path(struct minix_volume *volume, uint16_t cwd, const char *path,
                                   struct minix_inode *inode, enum minix_lookup_mode mode,
                                   struct minix_name *leaf, struct minix_redirect *redirect) {
    const char *name, *rest;
    uint16_t length, number;
    enum minix_status status;

    *leaf = (struct minix_name){0};
    redirect->suffix = 0;
    if (*path == 0) {
        return MINIX_MISSING;
    }
    status = minix_load_inode(volume, *path == '/' || cwd == 0 ? ROOT_INODE : cwd, inode);
    if (status != MINIX_OK) {
        return status;
    }
    if ((inode->mode & MODE_TYPE) != MODE_DIRECTORY) {
        return MINIX_CORRUPT;
    }
    for (;;) {
        while (*path == '/') {
            ++path;
        }
        if ((inode->mode & MODE_TYPE) != MODE_DIRECTORY) {
            return MINIX_NOT_DIRECTORY;
        }
        name = path;
        length = 0;
        while (*path != 0 && *path != '/') {
            if (++length > MINIX_NAME_MAX) {
                return MINIX_PATH;
            }
            ++path;
        }
        for (rest = path; *rest == '/'; ++rest) {
        }
        if (length == 0 || (mode == LOOKUP_PARENT && *rest == 0)) {
            *leaf = (struct minix_name){name, length};
            return MINIX_OK;
        }
        cwd = inode->number;
        status = minix_find_child(volume, inode, name, length, &number, 0);
        if (status != MINIX_OK) {
            if (status == MINIX_MISSING && *rest == 0) {
                *leaf = (struct minix_name){name, length};
            }
            return status;
        }
        status = minix_load_inode(volume, number, inode);
        if (status != MINIX_OK) {
            return status;
        }
        if ((inode->mode & MODE_TYPE) == MODE_SYMLINK && (mode == LOOKUP_FOLLOW || *path != 0)) {
            redirect->cwd = cwd;
            redirect->suffix = path;
            return MINIX_OK;
        }
        if (*path == 0) {
            return MINIX_OK;
        }
    }
}

enum minix_status minix_load_link_text(struct minix_volume *volume, const struct minix_inode *inode,
                                       uint16_t *length) {
    uint16_t zone, size, index;
    enum minix_status status;

    if (inode->size == 0 || inode->size > MINIX_BLOCK_SIZE) {
        return MINIX_CORRUPT;
    }
    status = minix_file_zone(volume, inode, 0, &zone);
    if (status == MINIX_OK) {
        status = minix_load_zone(volume, zone);
    }
    if (status != MINIX_OK) {
        return status;
    }

    size = (uint16_t)inode->size;
    if (volume->buffer[size - 1u] == 0) {
        --size;
    }
    if (size == 0 || size == MINIX_BLOCK_SIZE) {
        return MINIX_CORRUPT;
    }
    for (index = 0; index < size; ++index) {
        if (volume->buffer[index] == 0) {
            return MINIX_CORRUPT;
        }
    }
    *length = size;
    return MINIX_OK;
}

/**
 * @brief Expand a link and attach the remaining suffix.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Symbolic link inode.
 * @param[in] suffix Unconsumed part of the current pathname.
 * @param[out] path Storage for PATH_CAPACITY bytes.
 * @return MINIX_OK, a read or format error, or MINIX_PATH if the result is too long.
 */
static enum minix_status expand_link(struct minix_volume *volume, const struct minix_inode *inode,
                                     const char *suffix, char *path) {
    uint16_t length, index;
    enum minix_status status = minix_load_link_text(volume, inode, &length);

    if (status != MINIX_OK || length >= PATH_CAPACITY) {
        return status != MINIX_OK ? status : MINIX_PATH;
    }
    for (index = 0; index < length; ++index) {
        path[index] = (char)volume->buffer[index];
    }
    while (*suffix != 0 && index < PATH_CAPACITY - 1u) {
        path[index++] = *suffix++;
    }
    if (*suffix != 0) {
        return MINIX_PATH;
    }
    path[index] = 0;
    return MINIX_OK;
}

enum minix_status minix_resolve_path(struct minix_volume *volume, uint16_t cwd, const char *path,
                                     struct minix_inode *inode, enum minix_lookup_mode mode,
                                     struct minix_path_buffer *buffer) {
    struct minix_redirect redirect;
    unsigned depth;

    for (depth = 0;; ++depth) {
        char *next = buffer->paths[depth % 2u];
        enum minix_status status =
            walk_path(volume, cwd, path, inode, mode, &buffer->leaf, &redirect);

        if (status != MINIX_OK || redirect.suffix == 0) {
            return status;
        }
        if (depth == SYMLINK_LIMIT) {
            return MINIX_LINK_LOOP;
        }
        status = expand_link(volume, inode, redirect.suffix, next);
        if (status != MINIX_OK) {
            return status;
        }
        cwd = redirect.cwd;
        path = next;
    }
}

enum minix_status minix_lookup_path(struct minix_volume *volume, uint16_t cwd, const char *path,
                                    struct minix_inode *inode, enum minix_lookup_mode mode) {
    struct minix_path_buffer buffer;

    return minix_resolve_path(volume, cwd, path, inode, mode, &buffer);
}

enum minix_status minix_lookup(struct minix_volume *volume, const char *path,
                               struct minix_inode *inode) {
    return *path == '/' ? minix_lookup_path(volume, 0, path, inode, LOOKUP_FOLLOW) : MINIX_PATH;
}
