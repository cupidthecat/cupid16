/**
 * @file dialog.c
 * @brief Handle modal file operations and their keyboard focus.
 */
#include "dialog.h"
#include "transfer.h"

#include <string.h>

int file_dialog_is_transfer(const struct file_dialog *dialog) {
    return dialog->action == FILE_COPY || dialog->action == FILE_MOVE;
}

void file_dialog_begin(struct file_dialog *dialog, const struct desktop_files *files,
                       enum file_action action) {
    *dialog = (struct file_dialog){.action = action};
    if ((file_dialog_is_transfer(dialog) || action == FILE_DELETE) && files->marked_count)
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
    } else if (action == FILE_PROPERTIES || action == FILE_DELETE) {
        dialog->focus = FILE_DISMISS;
        if (!dialog->batch && lstat(dialog->name, &dialog->info) < 0)
            dialog->message = "Cannot read this entry.";
        if (action == FILE_DELETE) {
            dialog->includes_folder = S_ISDIR(dialog->info.st_mode);
            for (unsigned i = 0; i < dialog->batch; ++i)
                dialog->includes_folder |= S_ISDIR(files->marks[i].info.st_mode);
        }
    } else {
        desktop_text_begin(&dialog->field, dialog->name, sizeof dialog->name,
                           action == FILE_RENAME);
    }
}

int file_dialog_enabled(const struct file_dialog *dialog, enum file_control control) {
    if (control == FILE_DISMISS)
        return 1;
    if (dialog->completed)
        return 0;
    if (dialog->action == FILE_DELETE)
        return control == FILE_ACCEPT && !dialog->message;
    if (dialog->action == FILE_PROPERTIES)
        return 0;
    if (file_dialog_is_transfer(dialog))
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
    if (file_dialog_is_transfer(dialog) || dialog->action == FILE_DELETE)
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

enum dialog_result file_dialog_run(struct file_dialog *dialog, struct desktop_files *files,
                                   int (*canceled)(void)) {
    int move = dialog->action == FILE_MOVE;
    int deleting = dialog->action == FILE_DELETE;
    int changed = 0;
    dialog->stopped = 0;
    if (!dialog->batch) {
        dialog->message = deleting
                              ? desktop_delete(dialog->name, &dialog->info, &changed, canceled)
                              : desktop_transfer(files->path, dialog->name, &dialog->info,
                                                 dialog->destination, move, &changed, canceled);
        if (dialog->message) {
            dialog->partial_delete = deleting && changed;
            if (deleting || changed)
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
        if (deleting)
            dialog->message = desktop_delete(mark->name, &mark->info, &changed, canceled);
        else
            dialog->message = desktop_transfer(files->path, mark->name, &mark->info,
                                               dialog->destination, move, &changed, canceled);
        if (dialog->message) {
            memcpy(dialog->name, mark->name, sizeof dialog->name);
            dialog->stopped = 1;
            dialog->partial_delete = deleting && changed;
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
    if (done || changed || deleting)
        dialog->focus = FILE_DISMISS;
    return done || changed ? DIALOG_PARTIAL : DIALOG_REPAINT;
}

enum dialog_result file_dialog_key(struct file_dialog *dialog, struct desktop_files *files,
                                   const struct video_key *key) {
    if (key->character == 27)
        return DIALOG_CLOSE;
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
