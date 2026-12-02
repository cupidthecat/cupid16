/**
 * @file files_clipboard.c
 * @brief Transfer file-list snapshots through the system clipboard.
 */
#include "files_clipboard.h"
#include "../Files/transfer.h"

#include <string.h>

_Static_assert(sizeof(struct clipboard_file) == 20 && sizeof(struct clipboard_file_list) == 4,
               "Invalid file clipboard wire sizes");

/**
 * @brief Encode one known file identity and its absolute path.
 * @param[in] files Source folder and canonical path.
 * @param[in] name Single child name.
 * @param[in] mark Optional identity captured when the item was marked.
 * @param[out] data Next writable position in the clipboard payload.
 * @param[in,out] bytes Remaining payload bytes on entry, decreased on success.
 * @return Null on success or a borrowed message.
 */
static const char *encode(const struct desktop_files *files, const char *name,
                          const struct desktop_file_mark *mark, char *data, unsigned *bytes) {
    struct stat info;
    if (lstat(name, &info) < 0 ||
        (mark && (mark->device != info.st_dev || mark->inode != info.st_ino ||
                  (mark->mode & S_IFMT) != (info.st_mode & S_IFMT))))
        return "A selected entry changed.";
    char path[CUPID16_PATH_MAX + 1u];
    unsigned prefix = strlen(files->path);
    memcpy(path, files->path, prefix + 1u);
    if (desktop_path_append(path, prefix, name) < 0)
        return "A selected path is too long.";
    unsigned length = strlen(path) + 1u, size = sizeof(struct clipboard_file) + length;
    if (size > *bytes)
        return "Selection exceeds clipboard size.";
    const struct clipboard_file record = {
        info.st_ino, info.st_size, info.st_mtime, info.st_dev, info.st_mode, length, 0};
    memcpy(data, &record, sizeof record);
    memcpy(data + sizeof record, path, length);
    *bytes -= size;
    return 0;
}

const char *files_clipboard_copy(const struct desktop_files *files, uint16_t effect) {
    if (files->trash || !files->count || files->path[0] != '/')
        return "Select a file or folder first.";
    char data[CLIPBOARD_BYTES];
    unsigned available = sizeof data - sizeof(struct clipboard_file_list);
    const struct clipboard_file_list list = {effect, files->marked_count ? files->marked_count : 1};
    memcpy(data, &list, sizeof list);
    for (unsigned i = 0; i < list.count; ++i) {
        const struct desktop_file_mark *mark = files->marked_count ? &files->marks[i] : 0;
        const char *name = mark ? mark->name : files->entries[files->selected].name;
        const char *error = encode(files, name, mark, data + sizeof data - available, &available);
        if (error)
            return error;
    }
    const struct clipboard_item item = {CLIPBOARD_FILES, sizeof data - available, 0};
    if (clipboard_write(&item, data) < 0)
        return "Cannot write the clipboard.";
    return effect == CLIPBOARD_MOVE ? "Selection ready to move." : "Selection copied.";
}

/**
 * @brief Decode one bounded record and locate its pathname.
 * @param[in] data First available record byte.
 * @param[in] bytes Remaining clipboard bytes.
 * @param[out] record Receives the validated identity and path length.
 * @return Borrowed path, or null for a malformed record.
 */
static const char *decode(const char *data, unsigned bytes, struct clipboard_file *record) {
    if (bytes < sizeof *record)
        return 0;
    memcpy(record, data, sizeof *record);
    unsigned length = record->path_bytes;
    if (length < 3 || length > CUPID16_PATH_MAX + 1u || length > bytes - sizeof *record ||
        record->reserved)
        return 0;
    const char *path = data + sizeof *record;
    if (path[0] != '/' || path[length - 1u] || path[length - 2u] == '/')
        return 0;
    for (unsigned i = 1; i < length - 1u; ++i)
        if (!path[i])
            return 0;
    return path;
}

/**
 * @brief Transfer one file identity after resolving its source folder.
 * @param[in,out] files Destination browser and its current directory.
 * @param[in] path Path from a validated clipboard record.
 * @param[in] record Expected identity of the source entry.
 * @param[in] effect Copy or move.
 * @param[out] changed Nonzero if a failed move already published its destination.
 * @param[in] canceled Cancellation callback forwarded to the transfer.
 * @return Null on success or a borrowed message.
 */
static const char *transfer(struct desktop_files *files, const char *path,
                            const struct clipboard_file *record, uint16_t effect, int *changed,
                            int (*canceled)(void)) {
    char folder[CUPID16_PATH_MAX + 1u];
    const char *name = path + 1;
    for (const char *p = name; *p; ++p)
        if (*p == '/')
            name = p + 1;
    unsigned prefix = name - path;
    memcpy(folder, path, prefix);
    folder[prefix] = 0;
    *changed = 0;
    if (!desktop_files_child_name(name) || chdir(folder) < 0)
        return "A source folder is unavailable.";
    const char *error = "A copied entry changed.";
    struct stat current;
    if (getcwd(folder, sizeof folder) && lstat(name, &current) == 0 &&
        current.st_ino == record->inode && current.st_dev == record->device &&
        (current.st_mode & S_IFMT) == (record->mode & S_IFMT) &&
        (uint32_t)current.st_size == record->size && current.st_mtime == record->modified)
        error = desktop_transfer(folder, name, &current, files->path, effect == CLIPBOARD_MOVE,
                                 changed, canceled);
    if (chdir(files->path) < 0) {
        desktop_files_go_to(files, "/");
        return "The destination folder is unavailable.";
    }
    return error;
}

/**
 * @brief Keep only unconsumed move entries if the clipboard still has this revision.
 * @param[in,out] item Snapshot metadata to update.
 * @param[in,out] data Original list and records.
 * @param[in] count Entries still pending.
 * @param[in] offset First pending record.
 */
static void keep_pending(struct clipboard_item *item, char *data, unsigned count, unsigned offset) {
    if (!count) {
        item->format = CLIPBOARD_EMPTY;
        item->bytes = 0;
        clipboard_write(item, 0);
        return;
    }
    const struct clipboard_file_list list = {CLIPBOARD_MOVE, count};
    unsigned length = item->bytes - offset;
    memcpy(data, &list, sizeof list);
    for (unsigned i = 0; i < length; ++i)
        data[sizeof list + i] = data[offset + i];
    item->bytes = sizeof list + length;
    clipboard_write(item, data);
}

const char *files_clipboard_paste(struct desktop_files *files, int (*canceled)(void)) {
    if (files->trash || files->path[0] != '/')
        return "Open a destination folder.";
    char data[CLIPBOARD_BYTES];
    struct clipboard_item item;
    int length = clipboard_read(&item, data, sizeof data);
    if (length < 0)
        return "Cannot read the clipboard.";
    static const struct clipboard_acceptance target = {CLIPBOARD_FILES,
                                                       CLIPBOARD_COPY | CLIPBOARD_MOVE};
    if (item.format != target.format)
        return "Clipboard contains no file list.";
    struct clipboard_file_list list;
    if ((unsigned)length < sizeof list)
        return "Invalid file list.";
    memcpy(&list, data, sizeof list);
    uint16_t effect = clipboard_negotiate(item.format, list.effect, &target, 1);
    if (!effect || effect != list.effect || !list.count || list.count > DESKTOP_MARK_LIMIT)
        return "Invalid file list.";
    unsigned offset = sizeof list;
    for (unsigned i = 0; i < list.count; ++i) {
        struct clipboard_file record;
        if (!decode(data + offset, length - offset, &record))
            return "Invalid file list.";
        offset += sizeof record + record.path_bytes;
    }
    if (offset != (unsigned)length)
        return "Invalid file list.";

    offset = sizeof list;
    const char *error = 0;
    unsigned done = 0;
    int refresh = 0;
    while (done < list.count) {
        if (canceled()) {
            error = "Transfer canceled.";
            break;
        }
        struct clipboard_file record;
        const char *path = decode(data + offset, length - offset, &record);
        int changed;
        error = transfer(files, path, &record, effect, &changed, canceled);
        if (!error || changed) {
            ++done;
            offset += sizeof record + record.path_bytes;
            refresh = 1;
        }
        if (error)
            break;
    }
    if (effect == CLIPBOARD_MOVE && done)
        keep_pending(&item, data, list.count - done, offset);
    if (refresh)
        desktop_files_refresh(files);
    return error ? error : effect == CLIPBOARD_MOVE ? "Selection moved." : "Selection pasted.";
}
