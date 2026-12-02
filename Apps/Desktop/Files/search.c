/**
 * @file search.c
 * @brief Search directories relative to the current stream in short slices.
 */
#include "search.h"

#include <errno.h>
#include <string.h>

/**
 * @brief Fold a name byte for case-insensitive matching.
 * @param[in] ch Unsigned filename byte.
 * @return Lowercase ASCII letter or the original byte.
 */
static unsigned char fold(unsigned char ch) {
    return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}

/**
 * @brief Match one filename without recursion or temporary allocations.
 * @param[in] pattern Full-name glob containing literals, question marks or stars.
 * @param[in] name Directory entry name.
 * @return Nonzero if the pattern accepts the name.
 */
static int matches(const char *pattern, const char *name) {
    const char *star = 0, *retry = 0;
    while (*name) {
        if (*pattern == '*') {
            star = ++pattern;
            retry = name;
        } else if (*pattern == '?' || fold(*pattern) == fold(*name)) {
            ++pattern;
            ++name;
        } else if (star) {
            pattern = star;
            name = ++retry;
        } else {
            return 0;
        }
    }
    while (*pattern == '*')
        ++pattern;
    return !*pattern;
}

/**
 * @brief Close the current stream and record any I/O error.
 * @param[in,out] search Search whose directory is open.
 */
static void close_stream(struct file_search *search) {
    if (search->directory) {
        if (closedir(search->directory) < 0)
            search->incomplete = 1;
        search->directory = 0;
    }
}

/**
 * @brief Traverse again to rebuild an earlier page in current directory order.
 * @param[in,out] search Search with its root and desired page set.
 */
static void restart(struct file_search *search) {
    close_stream(search);
    search->length = strlen(search->root);
    memcpy(search->path, search->root, search->length + 1u);
    search->depth = 0;
    search->position = 0;
    search->skip = search->page * SEARCH_ROWS;
    search->count = search->selected = 0;
    search->incomplete = 0;
    search->state = SEARCH_RUNNING;
    struct stat info;
    if (search->root[0] != '/' || lstat(search->root, &info) < 0 || !S_ISDIR(info.st_mode)) {
        search->incomplete = 1;
        search->state = SEARCH_DONE;
        return;
    }
    search->inode = info.st_ino;
    search->device = info.st_dev;
}

void file_search_begin(struct file_search *search, const char *root, const char *query) {
    char *pattern = search->pattern;
    unsigned length = strlen(query);
    int glob = strchr(query, '*') != 0 || strchr(query, '?') != 0;
    memcpy(search->root, root, strlen(root) + 1u);
    if (!glob)
        *pattern++ = '*';
    memcpy(pattern, query, length);
    if (!glob)
        pattern[length++] = '*';
    pattern[length] = 0;
    search->page = 0;
    restart(search);
}

void file_search_stop(struct file_search *search) {
    if (search->state == SEARCH_RUNNING) {
        close_stream(search);
        search->state = SEARCH_STOPPED;
    }
}

int file_search_page(struct file_search *search, int direction) {
    if (search->state == SEARCH_RUNNING)
        return 0;
    if (direction < 0 && search->page) {
        --search->page;
        restart(search);
        return 1;
    }
    if (direction > 0 && search->state == SEARCH_MORE) {
        ++search->page;
        search->rows[0] = search->rows[SEARCH_ROWS];
        search->count = 1;
        search->selected = 0;
        search->state = SEARCH_RUNNING;
        return 1;
    }
    return 0;
}

/**
 * @brief Verify a new stream's identity and restore a saved position.
 * @param[in,out] directory Stream to adopt. It closes on failure.
 * @param[in] inode Expected directory inode.
 * @param[in] device Expected device.
 * @param[in] position Offset to restore.
 * @return The usable stream or null.
 */
static DIR *place_stream(DIR *directory, ino_t inode, dev_t device, off_t position) {
    struct stat info;
    if (!directory)
        return 0;
    if (fstat(dirfd(directory), &info) == 0 && info.st_ino == inode && info.st_dev == device) {
        if (!position)
            return directory;
        errno = 0;
        seekdir(directory, position);
        if (!errno)
            return directory;
    }
    closedir(directory);
    return 0;
}

/**
 * @brief Reopen the original directory and seek past its visited entries.
 * @param[in,out] search Search with an expected directory and saved position.
 * @return Nonzero if the stream is ready.
 */
static int open_stream(struct file_search *search) {
    if (!search->directory) {
        struct stat info;
        if (lstat(search->path, &info) < 0 || !S_ISDIR(info.st_mode) ||
            info.st_ino != search->inode || info.st_dev != search->device)
            return 0;
        search->directory =
            place_stream(opendir(search->path), search->inode, search->device, search->position);
    }
    return search->directory != 0;
}

/**
 * @brief Resume the parent's position or complete the traversal.
 * @param[in,out] search Current cursor and saved parent positions.
 */
static void ascend(struct file_search *search) {
    DIR *next = 0;
    if (search->depth) {
        const struct search_parent *parent = &search->parents[--search->depth];
        search->length = desktop_parent_length(search->path, search->length);
        search->position = parent->position;
        search->inode = parent->inode;
        search->device = parent->device;
        search->path[search->length] = 0;
        if (search->directory) {
            next = place_stream(opendirat(search->directory, ".."), parent->inode, parent->device,
                                parent->position);
            if (!next)
                search->incomplete = 1;
        }
    } else {
        search->state = SEARCH_DONE;
    }
    close_stream(search);
    search->directory = next;
}

/**
 * @brief Store a visible result or park the traversal at the next page.
 * @param[in,out] search Current page and stream position.
 * @param[in] at Byte offset of the filename in the current path.
 * @param[in] info Metadata taken without resolving the final link.
 */
static void record_match(struct file_search *search, uint16_t at, const struct stat *info) {
    if (search->skip) {
        --search->skip;
        return;
    }

    struct file_match *match = &search->rows[search->count];
    memcpy(match->path, search->path, strlen(search->path) + 1u);
    match->leaf = at;
    match->inode = info->st_ino;
    match->device = info->st_dev;
    match->type = info->st_mode & S_IFMT;
    if (search->count < SEARCH_ROWS)
        ++search->count;
    else
        search->state = SEARCH_MORE;
}

/**
 * @brief Visit one name and descend only into an actual directory.
 * @param[in,out] search Search path, result page and ancestry.
 * @param[in] name Entry from the current directory stream.
 * @param[in] bytes Length of the entry name excluding its terminator.
 */
static void visit(struct file_search *search, const char *name, uint16_t bytes) {
    struct stat info;
    uint16_t at = search->length + (search->length != 1u);
    if (at + bytes > CUPID16_PATH_MAX) {
        search->incomplete = 1;
        return;
    }
    if (at != search->length)
        search->path[search->length] = '/';
    memcpy(search->path + at, name, bytes + 1u);
    if (dirlstat(search->directory, name, &info) < 0) {
        search->incomplete = 1;
    } else {
        if (matches(search->pattern, name))
            record_match(search, at, &info);
        if (S_ISDIR(info.st_mode)) {
            off_t position = telldir(search->directory);
            if (position >= 0 && search->depth < sizeof search->parents / sizeof *search->parents) {
                DIR *child =
                    place_stream(opendirat(search->directory, name), info.st_ino, info.st_dev, 0);
                if (child) {
                    search->parents[search->depth++] =
                        (struct search_parent){position, search->inode, search->device};
                    search->length = at + bytes;
                    search->position = 0;
                    search->inode = info.st_ino;
                    search->device = info.st_dev;
                    close_stream(search);
                    search->directory = child;
                    return;
                }
            }
            search->incomplete = 1;
        }
    }
    search->path[search->length] = 0;
}

int file_search_step(struct file_search *search) {
    unsigned count = search->count;
    int incomplete = search->incomplete;
    for (unsigned i = 0; i < 12 && search->state == SEARCH_RUNNING; ++i) {
        if (!open_stream(search)) {
            search->incomplete = 1;
            ascend(search);
            continue;
        }
        errno = 0;
        struct dirent_long record;
        struct dirent_long *entry = readdir_long(search->directory, &record);
        if (!entry) {
            if (errno)
                search->incomplete = 1;
            ascend(search);
        } else if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
            visit(search, entry->d_name, entry->d_namlen);
        }
    }
    if (search->state == SEARCH_MORE && search->directory) {
        off_t position = telldir(search->directory);
        if (position < 0) {
            search->incomplete = 1;
            search->state = SEARCH_DONE;
        } else {
            search->position = position;
        }
        close_stream(search);
    }
    return search->count != count || search->state != SEARCH_RUNNING ||
           search->incomplete != incomplete;
}
