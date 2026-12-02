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
    if (action == FILE_RENAME)
        dialog->original = files->entries[files->selected].name;
    if (action != FILE_CREATE_FOLDER)
        memcpy(dialog->name, files->entries[files->selected].name, sizeof dialog->name);
    if (file_dialog_is_transfer(dialog)) {
        dialog->source_valid = lstat(dialog->name, &dialog->info) == 0;
        desktop_text_begin(&dialog->field, dialog->destination, sizeof dialog->destination, 0);
        if (!dialog->source_valid) {
            dialog->message = "Cannot read this entry.";
            dialog->focus = FILE_DISMISS;
        }
    } else if (action == FILE_PROPERTIES || action == FILE_DELETE) {
        dialog->focus = FILE_DISMISS;
        if (lstat(dialog->name, &dialog->info) < 0)
            dialog->message = "Cannot read this entry.";
    } else {
        desktop_text_begin(&dialog->field, dialog->name, sizeof dialog->name,
                           action == FILE_RENAME);
    }
}

int file_dialog_enabled(const struct file_dialog *dialog, enum file_control control) {
    if (control == FILE_DISMISS)
        return 1;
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
    if (file_dialog_is_transfer(dialog))
        return DIALOG_TRANSFER;
    switch (dialog->action) {
        case FILE_CREATE_FOLDER:
            dialog->message = desktop_files_create_folder(files, dialog->name);
            break;
        case FILE_RENAME:
            dialog->message = desktop_files_rename(files, dialog->name);
            break;
        case FILE_DELETE:
            dialog->message = desktop_files_remove(files, dialog->name, &dialog->info);
            break;
        default:
            return DIALOG_IDLE;
    }
    if (!dialog->message)
        return DIALOG_REFRESH;
    dialog->focus = dialog->action == FILE_DELETE ? FILE_DISMISS : FILE_FIELD;
    return DIALOG_REPAINT;
}

enum dialog_result file_dialog_transfer(struct file_dialog *dialog, struct desktop_files *files,
                                        int (*canceled)(void)) {
    dialog->message = desktop_transfer(files->path, dialog->name, &dialog->info,
                                       dialog->destination, dialog->action == FILE_MOVE, canceled);
    if (dialog->message)
        return DIALOG_REPAINT;
    desktop_files_refresh(files);
    return DIALOG_REFRESH;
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
        if (change == TEXT_EDITED)
            dialog->message = 0;
        if (change != TEXT_UNCHANGED)
            return DIALOG_REPAINT;
    }
    return DIALOG_IDLE;
}
