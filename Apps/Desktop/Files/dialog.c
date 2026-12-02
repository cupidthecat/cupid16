/**
 * @file dialog.c
 * @brief Handle modal file operations and their keyboard focus.
 */
#include "dialog.h"
#include "transfer.h"

#include <errno.h>
#include <string.h>

int file_dialog_is_transfer(const struct file_dialog *dialog) {
    return dialog->action == FILE_COPY || dialog->action == FILE_MOVE;
}

void file_dialog_begin(struct file_dialog *dialog, const struct desktop_files *files,
                       enum file_action action) {
    *dialog = (struct file_dialog){.action = action};
    if (action == FILE_EMPTY_TRASH) {
        dialog->focus = FILE_DISMISS;
        return;
    }
    if (action == FILE_RESTORE) {
        struct trash_record record;
        const struct desktop_trash_row *row = &files->trash_rows[files->selected];
        if (trash_read(row->key, &record) < 0 ||
            trash_original_folder(&record, dialog->destination) < 0) {
            dialog->message = trash_error(errno);
            dialog->focus = FILE_DISMISS;
            return;
        }
        if (row->inode != record.info.st_ino ||
            strcmp(files->entries[files->selected].name, trash_leaf(record.original))) {
            dialog->message = trash_error(EBUSY);
            dialog->focus = FILE_DISMISS;
            return;
        }
        dialog->trash_key = record.key;
        dialog->info = record.info;
        memcpy(dialog->name, record.original, strlen(record.original) + 1u);
        dialog->source_valid = 1;
        desktop_text_begin(&dialog->field, dialog->destination, sizeof dialog->destination, 1);
        return;
    }
    if ((file_dialog_is_transfer(dialog) || action == FILE_DELETE || action == FILE_PUT_TRASH) &&
        files->marked_count)
        dialog->batch = files->marked_count;
    if (action == FILE_RENAME)
        dialog->original = files->entries[files->selected].name;
    if (action != FILE_CREATE_FOLDER && !dialog->batch)
        memcpy(dialog->name, files->entries[files->selected].name, sizeof dialog->name);
    if (file_dialog_is_transfer(dialog)) {
        dialog->source_valid = dialog->batch || lstat(dialog->name, &dialog->info) == 0;
        desktop_text_begin(&dialog->field, dialog->destination, sizeof dialog->destination, 0);
        if (!dialog->source_valid) {
            dialog->message = "Cannot read this entry.";
            dialog->focus = FILE_DISMISS;
        }
    } else if (action == FILE_PROPERTIES || action == FILE_DELETE || action == FILE_PUT_TRASH) {
        dialog->focus = FILE_DISMISS;
        if (!dialog->batch && lstat(dialog->name, &dialog->info) < 0)
            dialog->message = "Cannot read this entry.";
        if (action == FILE_DELETE) {
            dialog->includes_folder = S_ISDIR(dialog->info.st_mode);
            for (unsigned i = 0; i < dialog->batch; ++i)
                dialog->includes_folder |= S_ISDIR(files->marks[i].mode);
        }
    } else {
        desktop_text_begin(&dialog->field, dialog->name, sizeof dialog->name,
                           action == FILE_RENAME);
    }
}

int file_dialog_enabled(const struct file_dialog *dialog, enum file_control control) {
    if (control == FILE_DISMISS)
        return 1;
    if (dialog->action == FILE_EMPTY_TRASH)
        return control == FILE_ACCEPT && (dialog->report_paused || !dialog->message);
    if (dialog->completed)
        return 0;
    if (dialog->action == FILE_DELETE || dialog->action == FILE_PUT_TRASH)
        return control == FILE_ACCEPT && !dialog->message;
    if (dialog->action == FILE_PROPERTIES)
        return 0;
    if (file_dialog_is_transfer(dialog) || dialog->action == FILE_RESTORE)
        return dialog->source_valid &&
               (control == FILE_FIELD || (control == FILE_ACCEPT && dialog->field.length));
    return control == FILE_FIELD || (control == FILE_ACCEPT && dialog->field.length &&
                                     (!dialog->original || strcmp(dialog->original, dialog->name)));
}

enum dialog_result file_dialog_press(struct file_dialog *dialog, struct desktop_files *files,
                                     enum file_control control) {
    if (control == FILE_DISMISS)
        return DIALOG_CLOSE;
    if (control != FILE_ACCEPT || !file_dialog_enabled(dialog, control))
        return DIALOG_IDLE;
    if (file_dialog_is_transfer(dialog) || dialog->action == FILE_DELETE ||
        dialog->action == FILE_PUT_TRASH || dialog->action == FILE_RESTORE ||
        dialog->action == FILE_EMPTY_TRASH)
        return DIALOG_RUN;
    switch (dialog->action) {
        case FILE_CREATE_FOLDER:
            dialog->message = desktop_files_create_folder(files, dialog->name);
            break;
        case FILE_RENAME:
            dialog->message = desktop_files_rename(files, dialog->name);
            break;
        default:
            return DIALOG_IDLE;
    }
    if (!dialog->message)
        return DIALOG_REFRESH;
    dialog->focus = FILE_FIELD;
    return DIALOG_REPAINT;
}

/**
 * @brief Apply a Files command to one current directory entry.
 * @param[in] dialog Confirmed operation.
 * @param[in] files Current listing.
 * @param[in] name Child name.
 * @param[in] expected Identity captured before confirmation.
 * @param[out] changed Nonzero after any visible modification.
 * @param[in] canceled Callback checked between steps.
 * @return Null on success or a borrowed message.
 */
static const char *apply_entry(const struct file_dialog *dialog, const struct desktop_files *files,
                               const char *name, const struct stat *expected, int *changed,
                               int (*canceled)(void)) {
    if (dialog->action == FILE_DELETE)
        return desktop_delete(name, expected, changed, canceled);
    if (dialog->action == FILE_PUT_TRASH) {
        *changed = 0;
        return trash_move(files->path, name, expected, canceled) < 0 ? trash_error(errno) : 0;
    }
    return desktop_transfer(files->path, name, expected, dialog->destination,
                            dialog->action == FILE_MOVE, changed, canceled);
}

/** @brief Capture the record and original path for the removal report. */
struct trash_removal {
    struct trash_record *entry; ///< Record to verify again before deleting.
    char *original;             ///< Scratch name for the next report line.
};

/**
 * @brief Collect the first complete entry and let the scanner close its descriptors.
 * @param[in] record First published entry.
 * @param[in] mount Mount point used to show an absolute path.
 * @param[out] context Destination record and report line.
 * @return One to stop the scan.
 */
static int first_trash(const struct trash_record *record, const char *mount, void *context) {
    struct trash_removal *removal = context;
    *removal->entry = *record;
    if (trash_mounted_folder(record, mount, removal->original) < 0 ||
        desktop_path_append(removal->original, strlen(removal->original),
                            trash_leaf(record->original)) < 0)
        memcpy(removal->original, record->original, strlen(record->original) + 1u);
    return 1;
}

/**
 * @brief Remove each entry in the attached Trash stores until completion or the first stop.
 * @param[in,out] dialog Confirmation and progress state.
 * @param[in,out] files Browser to reload.
 * @param[in] canceled Callback checked before and during deletion.
 * @return Repaint or dismiss request for the result.
 */
static enum dialog_result empty_trash(struct file_dialog *dialog, struct desktop_files *files,
                                      int (*canceled)(void)) {
    struct trash_record record;
    dialog->reported = dialog->report_row = dialog->report_paused = 0;
    for (;;) {
        // Trash has no marks. Reuse their name buffers until this dialog closes.
        char *path = dialog->reported < DESKTOP_MARK_LIMIT ? files->marks[dialog->reported].name
                                                           : dialog->destination;
        struct trash_removal removal = {&record, path};
        int next = trash_scan(first_trash, &removal), changed = 0;
        if (next < 0) {
            dialog->message = trash_error(errno);
            dialog->stopped = 1;
            break;
        }
        if (!next) {
            desktop_files_refresh(files);
            return DIALOG_REFRESH;
        }
        if (dialog->reported == DESKTOP_MARK_LIMIT) {
            dialog->message = "Continue to remove the remaining items.";
            dialog->report_paused = 1;
            break;
        }
        dialog->message = trash_purge(&record, &changed, canceled);
        if (dialog->message) {
            memcpy(dialog->name, path, strlen(path) + 1u);
            dialog->partial_delete = changed;
            dialog->stopped = 1;
            break;
        }
        ++dialog->reported;
        if (dialog->completed != UINT16_MAX)
            ++dialog->completed;
    }
    dialog->focus = FILE_DISMISS;
    desktop_files_refresh(files);
    return DIALOG_PARTIAL;
}

enum dialog_result file_dialog_run(struct file_dialog *dialog, struct desktop_files *files,
                                   int (*canceled)(void)) {
    if (dialog->action == FILE_EMPTY_TRASH)
        return empty_trash(dialog, files, canceled);
    if (dialog->action == FILE_RESTORE) {
        struct trash_record record = {.key = dialog->trash_key, .info = dialog->info};
        memcpy(record.original, dialog->name, strlen(dialog->name) + 1u);
        if (trash_restore(&record, dialog->destination, canceled) < 0) {
            dialog->message = trash_error(errno);
            dialog->focus = FILE_FIELD;
            return DIALOG_REPAINT;
        }
        desktop_files_refresh(files);
        return DIALOG_REFRESH;
    }
    int confirming = dialog->action == FILE_DELETE || dialog->action == FILE_PUT_TRASH;
    int changed = 0;
    dialog->stopped = 0;
    if (!dialog->batch) {
        dialog->message =
            apply_entry(dialog, files, dialog->name, &dialog->info, &changed, canceled);
        if (dialog->message) {
            dialog->partial_delete = dialog->action == FILE_DELETE && changed;
            if (confirming || changed)
                dialog->focus = FILE_DISMISS;
            if (changed) {
                desktop_files_refresh(files);
                dialog->source_valid = 0;
            }
            return changed ? DIALOG_PARTIAL : DIALOG_REPAINT;
        }
        desktop_files_refresh(files);
        return DIALOG_REFRESH;
    }

    unsigned count = files->marked_count;
    unsigned done;
    for (done = 0; done < count; ++done) {
        const struct desktop_file_mark *mark = &files->marks[done];
        struct stat expected = {
            .st_dev = mark->device, .st_ino = mark->inode, .st_mode = mark->mode};
        dialog->message = apply_entry(dialog, files, mark->name, &expected, &changed, canceled);
        if (dialog->message) {
            memcpy(dialog->name, mark->name, sizeof dialog->name);
            dialog->stopped = 1;
            dialog->partial_delete = dialog->action == FILE_DELETE && changed;
            break;
        }
    }
    for (unsigned i = done; i < count; ++i)
        files->marks[i - done] = files->marks[i];
    files->marked_count = count - done;
    dialog->completed = done;
    if (done || changed)
        desktop_files_refresh(files);
    if (!dialog->message)
        return DIALOG_REFRESH;
    if (changed)
        dialog->source_valid = 0;
    if (done || changed || confirming)
        dialog->focus = FILE_DISMISS;
    return done || changed ? DIALOG_PARTIAL : DIALOG_REPAINT;
}

enum dialog_result file_dialog_key(struct file_dialog *dialog, struct desktop_files *files,
                                   const struct video_key *key) {
    if (key->character == 27)
        return DIALOG_CLOSE;
    if (dialog->reported && !key->character) {
        if (key->scan == 0x48 && dialog->report_row) {
            --dialog->report_row;
            return DIALOG_REPAINT;
        }
        if (key->scan == 0x50 && dialog->report_row + 1u < dialog->reported) {
            ++dialog->report_row;
            return DIALOG_REPAINT;
        }
    }
    if (key->character == '\r' || (key->character == ' ' && dialog->focus != FILE_FIELD))
        return file_dialog_press(dialog, files,
                                 dialog->focus == FILE_FIELD ? FILE_ACCEPT : dialog->focus);
    if (key->character == '\t' || (!key->character && key->scan == 0x0f)) {
        unsigned step = key->character ? 1u : FILE_CONTROL_COUNT - 1u;
        do {
            dialog->focus = (dialog->focus + step) % FILE_CONTROL_COUNT;
        } while (!file_dialog_enabled(dialog, dialog->focus));
        return DIALOG_REPAINT;
    }
    if (dialog->focus == FILE_FIELD) {
        enum desktop_text_change change = desktop_text_edit(&dialog->field, key);
        if (change == TEXT_EDITED) {
            dialog->message = 0;
            dialog->stopped = 0;
        }
        if (change != TEXT_UNCHANGED)
            return DIALOG_REPAINT;
    }
    return DIALOG_IDLE;
}
