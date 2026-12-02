/**
 * @file files.c
 * @brief Browse directories, change their entries and read files for preview.
 */
#include "files.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/**
 * @brief Read metadata without resolving a symbolic link to another entry.
 * @param[in,out] entry Named entry. A failed lookup leaves its metadata zeroed.
 */
static void read_metadata(struct desktop_file_entry *entry) {
    struct stat info;
    entry->mode = 0;
    entry->size = 0;
    entry->modified = 0;
    if (lstat(entry->name, &info) == 0) {
        entry->mode = info.st_mode;
        entry->size = info.st_size;
        entry->modified = info.st_mtime;
    }
}

/**
 * @brief Read the next entry other than dot and dot-dot.
 * @param[in,out] directory Open directory stream.
 * @param[out] record Caller-owned storage for the returned entry.
 * @return Record on success, or null at the end or on error.
 */
static struct dirent_long *next_entry(DIR *directory, struct dirent_long *record) {
    struct dirent_long *entry;
    do {
        errno = 0;
        entry = readdir_long(directory, record);
    } while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));
    return entry;
}

/**
 * @brief Compare names or extensions with ASCII case folded.
 * @param[in] left First null-terminated string.
 * @param[in] right Second null-terminated string.
 * @return Negative, zero or positive according to their order.
 */
static int compare_text(const char *left, const char *right) {
    uint8_t a, b;
    do {
        a = *left++;
        b = *right++;
        if (a >= 'A' && a <= 'Z')
            a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z')
            b += 'a' - 'A';
    } while (a && a == b);
    return (int)a - b;
}

/**
 * @brief Find the suffix after the last dot.
 * @param[in] name Null-terminated filename.
 * @return Borrowed suffix, or the terminating byte if there is no dot.
 */
static const char *extension(const char *name) {
    const char *suffix = 0;
    for (; *name; ++name)
        if (*name == '.')
            suffix = name + 1;
    return suffix ? suffix : name;
}

/**
 * @brief Compare two entries for a sorted listing, with folders first.
 * @param[in] left First entry.
 * @param[in] right Second entry.
 * @param[in] order Sort key. Directory order is handled by the stream itself.
 * @return Negative, zero or positive according to their order.
 */
static int compare_entries(const struct desktop_file_entry *left,
                           const struct desktop_file_entry *right, enum desktop_file_order order) {
    int a = S_ISDIR(left->mode), b = S_ISDIR(right->mode);
    int result = 0;
    if (a != b)
        return b - a;
    if (order == FILE_ORDER_EXTENSION)
        result = compare_text(extension(left->name), extension(right->name));
    else if (order == FILE_ORDER_MODIFIED && left->modified != right->modified)
        return left->modified > right->modified ? -1 : 1;
    else if (order == FILE_ORDER_SIZE && left->size != right->size)
        return left->size > right->size ? -1 : 1;
    if (!result)
        result = compare_text(left->name, right->name);
    return result ? result : strcmp(left->name, right->name);
}

/**
 * @brief Copy one folder entry without moving the unused bytes of its name buffer.
 * @param[out] destination Page slot or temporary entry to receive the name and metadata.
 * @param[in] source Populated entry to copy.
 */
static void copy_entry(struct desktop_file_entry *destination,
                       const struct desktop_file_entry *source) {
    memcpy(destination->name, source->name, strlen(source->name) + 1u);
    destination->mode = source->mode;
    destination->size = source->size;
    destination->modified = source->modified;
}

/**
 * @brief Keep the best page of candidates in the direction of travel.
 * @param[in,out] files Candidate array and count.
 * @param[in] candidate Entry to consider.
 * @param[in] reverse Nonzero when scanning for the previous page.
 */
static void keep_candidate(struct desktop_files *files, const struct desktop_file_entry *candidate,
                           int reverse) {
    uint16_t index = 0, end = files->count;
    while (index < end) {
        int result = compare_entries(candidate, &files->entries[index], files->order);
        if (reverse ? result > 0 : result < 0)
            break;
        ++index;
    }
    if (index == DESKTOP_DIRECTORY_ROWS)
        return;
    if (end < DESKTOP_DIRECTORY_ROWS)
        ++files->count;
    for (end = files->count - 1u; end > index; --end)
        copy_entry(&files->entries[end], &files->entries[end - 1u]);
    copy_entry(&files->entries[index], candidate);
}

/**
 * @brief Read a page in directory order, skipping the entries on earlier pages.
 * @param[in,out] files Reset listing with the desired ordinal in page.
 * @param[in,out] directory Open directory stream.
 */
static void read_disk_page(struct desktop_files *files, DIR *directory) {
    uint32_t skip = files->page;
    struct dirent_long record, *entry;
    while ((entry = next_entry(directory, &record)) != 0) {
        if (skip) {
            --skip;
            continue;
        }
        if (files->count == DESKTOP_DIRECTORY_ROWS) {
            files->more = 1;
            break;
        }
        memcpy(files->entries[files->count++].name, entry->d_name, entry->d_namlen + 1u);
    }
}

/**
 * @brief Find the nearest page on either side of an entry in sorted order.
 * @param[in,out] files Reset listing and sort order.
 * @param[in,out] directory Open directory stream.
 * @param[in] boundary Last or first entry on the old page. Null for the first page.
 * @param[in] reverse Nonzero for the previous page.
 * @param[in] include_boundary Nonzero when revealing the boundary itself.
 */
static void read_sorted_page(struct desktop_files *files, DIR *directory,
                             const struct desktop_file_entry *boundary, int reverse,
                             int include_boundary) {
    uint32_t eligible = 0, skipped = 0;
    struct dirent_long record, *entry;
    struct desktop_file_entry candidate;
    while ((entry = next_entry(directory, &record)) != 0) {
        int side = 1;
        memcpy(candidate.name, entry->d_name, entry->d_namlen + 1u);
        read_metadata(&candidate);
        if (boundary)
            side = compare_entries(&candidate, boundary, files->order);
        if (reverse ? side >= 0 : side < 0 || (!side && !include_boundary)) {
            ++skipped;
            continue;
        }
        ++eligible;
        keep_candidate(files, &candidate, reverse);
    }
    if (reverse) {
        for (uint16_t i = 0; i < files->count / 2u; ++i) {
            uint16_t end = files->count - 1u - i;
            copy_entry(&candidate, &files->entries[i]);
            copy_entry(&files->entries[i], &files->entries[end]);
            copy_entry(&files->entries[end], &candidate);
        }
        files->page = eligible - files->count;
        files->more = skipped != 0;
    } else {
        files->page = skipped;
        files->more = eligible > files->count;
    }
}

/**
 * @brief Find the ordinal of a disk-order entry and rewind for loading its page.
 * @param[in,out] directory Open directory stream.
 * @param[in] name Entry to look up.
 * @return First ordinal on its page, or zero if the entry is missing.
 */
static uint32_t disk_page_for(DIR *directory, const char *name) {
    uint32_t page = 0;
    unsigned row = 0;
    struct dirent_long record, *entry;
    while ((entry = next_entry(directory, &record)) != 0 && strcmp(entry->d_name, name)) {
        if (++row == DESKTOP_DIRECTORY_ROWS) {
            page += DESKTOP_DIRECTORY_ROWS;
            row = 0;
        }
    }
    rewinddir(directory);
    return entry ? page : 0;
}

/**
 * @brief Replace the visible listing and reset the selection.
 * @param[in,out] files Folder state.
 * @param[in] direction For sorted views, positive for next, negative for previous, zero for first.
 * @param[in] name Name to reveal, or null for normal paging.
 */
static void load_page_around(struct desktop_files *files, int direction, const char *name) {
    DIR *directory = opendir(".");
    struct desktop_file_entry boundary;
    int bounded = direction && files->count;
    if (bounded)
        copy_entry(&boundary, &files->entries[direction > 0 ? files->count - 1u : 0]);
    files->count = 0;
    files->more = 0;
    files->selected = 0;
    files->message = 0;
    if (!directory) {
        files->message = "Cannot read directory.";
        return;
    }
    if (files->order == FILE_ORDER_DISK) {
        if (name)
            files->page = disk_page_for(directory, name);
        read_disk_page(files, directory);
    } else {
        if (name) {
            memcpy(boundary.name, name, strlen(name) + 1u);
            read_metadata(&boundary);
        }
        read_sorted_page(files, directory, (bounded || name) ? &boundary : 0,
                         bounded && direction < 0, name != 0);
    }
    if (errno)
        files->message = "Cannot finish reading directory.";
    closedir(directory);
    if (files->order == FILE_ORDER_DISK && files->view != FILES_NAMES)
        for (uint16_t i = 0; i < files->count; ++i)
            read_metadata(&files->entries[i]);
}

/** @brief Output state for one Trash directory scan. */
struct trash_page {
    struct desktop_files *files; ///< Listing receiving the requested page.
    uint32_t skip;               ///< Number of records before the page.
};

/**
 * @brief Add one published Trash slot to the Files page.
 * @param[in] record Entry supplied by the volume scan.
 * @param[in] mount Current mount point of the source volume.
 * @param[in,out] context Page under construction.
 * @return One when a further entry establishes that there is another page.
 */
static int append_trash(const struct trash_record *record, const char *mount, void *context) {
    struct trash_page *page = context;
    if (page->skip) {
        --page->skip;
        return 0;
    }
    struct desktop_files *files = page->files;
    if (files->count == DESKTOP_DIRECTORY_ROWS) {
        files->more = 1;
        return 1;
    }
    unsigned row = files->count++;
    struct desktop_file_entry *entry = &files->entries[row];
    const char *leaf = trash_leaf(record->original);
    memcpy(entry->name, leaf, strlen(leaf) + 1u);
    entry->mode = record->info.st_mode;
    entry->size = record->info.st_size;
    entry->modified = record->info.st_mtime;
    struct desktop_trash_row *trash = &files->trash_rows[row];
    trash->key = record->key;
    trash->inode = record->info.st_ino;
    char folder[CUPID16_PATH_MAX + 1u];
    if (trash_mounted_folder(record, mount, folder) < 0)
        memcpy(trash->folder, "...", 4);
    else {
        unsigned length = strlen(folder);
        unsigned capacity = sizeof trash->folder - 1u;
        if (length > capacity) {
            memcpy(trash->folder, "...", 3);
            memcpy(trash->folder + 3, folder + length - capacity + 3, capacity - 2u);
        } else {
            memcpy(trash->folder, folder, length + 1u);
        }
    }
    return 0;
}

/**
 * @brief Load a page for ordinary browsing or Trash.
 * @param[in,out] files Folder listing to replace.
 * @param[in] direction Relative paging direction for sorted views.
 */
static void load_page(struct desktop_files *files, int direction) {
    if (!files->trash) {
        load_page_around(files, direction, 0);
        return;
    }
    struct trash_page page = {files, files->page};
    files->selected = files->count = files->more = 0;
    files->message = trash_scan(append_trash, &page) < 0 ? trash_error(errno) : 0;
}

/**
 * @brief Record the new working directory and reset the page offset.
 * @param[in,out] files Browser whose process has changed directories.
 */
static void update_directory(struct desktop_files *files) {
    files->page = 0;
    if (!getcwd(files->path, sizeof files->path))
        memcpy(files->path, ".", sizeof ".");
}

/**
 * @brief Open the first page after a working directory change.
 * @param[in,out] files Browser to update.
 */
static void list_directory(struct desktop_files *files) {
    update_directory(files);
    load_page(files, 0);
}

int desktop_files_reveal(struct desktop_files *files, const char *path, uint16_t leaf) {
    char parent[CUPID16_PATH_MAX + 1u];
    const char *name = path + leaf;
    unsigned length = leaf == 1 ? 1 : leaf - 1u;
    memcpy(parent, path, length);
    parent[length] = 0;
    if (chdir(parent) < 0)
        return 0;
    files->trash = 0;
    files->marked_count = 0;
    update_directory(files);
    load_page_around(files, 0, name);
    for (uint16_t i = 0; i < files->count; ++i)
        if (!strcmp(name, files->entries[i].name)) {
            files->selected = i;
            break;
        }
    return 1;
}

void desktop_files_refresh(struct desktop_files *files) {
    list_directory(files);
}

void desktop_files_show_trash(struct desktop_files *files, int enabled) {
    files->trash = enabled != 0;
    files->marked_count = 0;
    list_directory(files);
}

void desktop_files_begin(struct desktop_files *files, const char *path) {
    int error = chdir(path) < 0;
    files->view = FILES_ICONS;
    files->order = FILE_ORDER_NAME;
    files->trash = 0;
    files->marked_count = 0;
    list_directory(files);
    if (error)
        files->message = "Cannot open starting directory.";
}

void desktop_files_set_view(struct desktop_files *files, enum desktop_file_view view) {
    if (!files->trash && files->order == FILE_ORDER_DISK && files->view == FILES_NAMES &&
        view != FILES_NAMES)
        for (uint16_t i = 0; i < files->count; ++i)
            read_metadata(&files->entries[i]);
    files->view = view;
}

void desktop_files_set_order(struct desktop_files *files, enum desktop_file_order order) {
    if (!files->trash && order != files->order) {
        files->order = order;
        files->page = 0;
        load_page(files, 0);
    }
}

int desktop_files_page(struct desktop_files *files, int16_t direction) {
    if (!direction || (direction > 0 ? !files->more : !files->page))
        return 0;
    if (files->trash || files->order == FILE_ORDER_DISK) {
        if (direction > 0)
            files->page += DESKTOP_DIRECTORY_ROWS;
        else
            files->page -= DESKTOP_DIRECTORY_ROWS;
        direction = 0;
    }
    load_page(files, direction);
    return 1;
}

int desktop_files_move(struct desktop_files *files, int16_t distance) {
    int16_t selected = (int16_t)files->selected + distance;
    if (!distance)
        return 0;
    if (!files->count) {
        if (!files->page)
            return 0;
        files->page = 0;
        load_page(files, 0);
        return 1;
    }
    if (selected < 0) {
        if (!desktop_files_page(files, -1))
            return 0;
        selected += (int16_t)DESKTOP_DIRECTORY_ROWS;
    } else if ((uint16_t)selected >= files->count) {
        if (!desktop_files_page(files, 1))
            return 0;
        selected -= (int16_t)DESKTOP_DIRECTORY_ROWS;
    }
    if (files->count)
        files->selected =
            (uint16_t)selected < files->count ? (uint16_t)selected : files->count - 1u;
    return 1;
}

int desktop_files_go_to(struct desktop_files *files, const char *path) {
    if (chdir(path) < 0)
        return 0;
    files->trash = 0;
    files->marked_count = 0;
    list_directory(files);
    return 1;
}

void desktop_files_parent(struct desktop_files *files) {
    if (files->trash)
        desktop_files_show_trash(files, 0);
    else if (!desktop_files_go_to(files, ".."))
        files->message = "Cannot open parent directory.";
}

int desktop_files_child_name(const char *name) {
    return *name && !strchr(name, '/') && strcmp(name, ".") && strcmp(name, "..");
}

unsigned desktop_parent_length(const char *path, unsigned length) {
    while (length > 1 && path[length] != '/')
        --length;
    return length;
}

int desktop_path_append(char *path, unsigned length, const char *name) {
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

/**
 * @brief Reject blank text before creating or renaming an entry.
 * @param[in] name NUL-terminated name entered in the dialog.
 * @return Nonzero for a single child name with at least one non-space character.
 */
static int is_entered_name(const char *name) {
    const char *nonspace = name;
    while (*nonspace == ' ')
        ++nonspace;
    return *nonspace && desktop_files_child_name(name);
}

/**
 * @brief Reload the first page and select the new name if it is visible.
 * @param[in,out] files Current folder listing.
 * @param[in] name NUL-terminated new entry name outside the listing's storage.
 */
static void select_new_name(struct desktop_files *files, const char *name) {
    list_directory(files);
    for (uint16_t i = 0; i < files->count; ++i) {
        if (!strcmp(files->entries[i].name, name)) {
            files->selected = i;
            break;
        }
    }
}

const char *desktop_files_create_folder(struct desktop_files *files, const char *name) {
    if (!is_entered_name(name))
        return "Enter a single folder name.";
    if (strlen(name) > CUPID16_LONG_NAME_MAX)
        return "That folder name is too long.";
    if (mkdir(name, 0777u) < 0) {
        switch (errno) {
            case EEXIST:
                return "That name is already in use.";
            case EROFS:
                return "This disk is read-only.";
            case ENOSPC:
                return "This disk has no room for a new folder.";
            default:
                return "Cannot create the folder.";
        }
    }

    select_new_name(files, name);
    return 0;
}

const char *desktop_files_rename(struct desktop_files *files, const char *name) {
    const char *old = files->entries[files->selected].name;
    if (!strcmp(old, name))
        return 0;
    if (!is_entered_name(name))
        return "Enter a single name.";
    if (strlen(name) > CUPID16_LONG_NAME_MAX)
        return "That name is too long.";
    if (rename_noreplace(old, name) < 0) {
        switch (errno) {
            case EEXIST:
                return "That name is already in use.";
            case ENOENT:
                return "The original name is gone.";
            case EROFS:
                return "This disk is read-only.";
            default:
                return "Cannot rename the selected entry.";
        }
    }
    select_new_name(files, name);
    return 0;
}

int desktop_entry_matches(const struct stat *a, const struct stat *b) {
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
           (a->st_mode & S_IFMT) == (b->st_mode & S_IFMT);
}

/**
 * @brief Locate a mark by name, independently of the visible page.
 * @param[in] files Open folder listing.
 * @param[in] name Entry name in that folder.
 * @return Mark index, or the count if the name is absent.
 */
static unsigned mark_index(const struct desktop_files *files, const char *name) {
    unsigned i;
    for (i = 0; i < files->marked_count; ++i)
        if (!strcmp(files->marks[i].name, name))
            break;
    return i;
}

int desktop_files_marked(const struct desktop_files *files, const char *name) {
    return mark_index(files, name) < files->marked_count;
}

void desktop_files_toggle_mark(struct desktop_files *files, unsigned row) {
    if (files->trash)
        return;
    const char *name = files->entries[row].name;
    unsigned i = mark_index(files, name);
    files->message = 0;
    if (i < files->marked_count) {
        for (; i + 1 < files->marked_count; ++i)
            files->marks[i] = files->marks[i + 1];
        --files->marked_count;
        return;
    }
    if (files->marked_count == DESKTOP_MARK_LIMIT) {
        files->message = "Up to 32 entries can be marked.";
        return;
    }
    struct desktop_file_mark *mark = &files->marks[i];
    struct stat info;
    if (lstat(name, &info) < 0) {
        files->message = "Cannot mark this entry.";
        return;
    }
    mark->inode = info.st_ino;
    mark->device = info.st_dev;
    mark->mode = info.st_mode;
    memcpy(mark->name, name, strlen(name) + 1u);
    ++files->marked_count;
}

/** @brief Read a bounded preview and replace control bytes with question marks. */
static int read_preview(struct desktop_files *files, const char *name) {
    char input[DESKTOP_PREVIEW_BYTES];
    struct stat info;
    uint16_t length = 0, i;
    int fd = open(name, O_RDONLY);
    if (fd < 0)
        return 0;
    if (fstat(fd, &info) < 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return 0;
    }
    while (length < sizeof input) {
        ssize_t got = read(fd, input + length, sizeof input - length);
        if (got < 0) {
            close(fd);
            return 0;
        }
        if (!got)
            break;
        length += got;
    }
    close(fd);
    for (i = 0; i < length; ++i) {
        uint8_t byte = input[i];
        if (byte == '\t' || byte == '\r')
            files->preview[i] = ' ';
        else if (byte != '\n' && (byte < ' ' || byte >= 0x7f))
            files->preview[i] = '?';
        else
            files->preview[i] = byte;
    }
    unsigned title_bytes = strlen(name);
    if (title_bytes >= sizeof files->title)
        title_bytes = sizeof files->title - 1u;
    memcpy(files->title, name, title_bytes);
    files->title[title_bytes] = 0;
    files->preview_length = length;
    files->truncated = info.st_size > length;
    return 1;
}

int desktop_files_open(struct desktop_files *files) {
    struct stat info;
    const char *name;
    if (!files->count)
        return 0;
    name = files->entries[files->selected].name;
    if (stat(name, &info) == 0) {
        if (S_ISDIR(info.st_mode) && chdir(name) == 0) {
            files->marked_count = 0;
            list_directory(files);
            return 0;
        }
        if (S_ISREG(info.st_mode) && read_preview(files, name)) {
            files->message = 0;
            return 1;
        }
    }
    files->message = "Cannot open this entry.";
    return 0;
}
