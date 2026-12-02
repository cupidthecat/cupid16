/**
 * @file dialog.h
 * @brief Route file commands and input within the modal Files dialog.
 */
#ifndef CUPID16_DESKTOP_FILE_DIALOG_H
#define CUPID16_DESKTOP_FILE_DIALOG_H

#include "../Controls/text_field.h"
#include "files.h"

/** @brief Commands in File menu order. */
enum file_action {
    FILE_CREATE_FOLDER, ///< Enter a name for a new directory.
    FILE_RENAME,        ///< Edit the name of the selected entry.
    FILE_PROPERTIES,    ///< Inspect a snapshot of the entry's metadata.
    FILE_DELETE,        ///< Confirm removal from the current folder.
    FILE_PUT_TRASH,     ///< Move the selected or marked entries to Trash.
    FILE_SHOW_TRASH,    ///< Open the mounted Trash listing.
    FILE_COPY,          ///< Copy the selected entry to another directory.
    FILE_MOVE,          ///< Move the selected entry to another directory.
    FILE_FIND,          ///< Open Find Files.
    FILE_RESTORE,       ///< Restore the selected Trash entry.
    FILE_EMPTY_TRASH,   ///< Permanently delete the entries in mounted Trash stores.
    FILE_ACTION_COUNT   ///< Number of File menu rows.
};

/** @brief Controls in keyboard traversal order. */
enum file_control {
    FILE_FIELD,        ///< Name editor, present only for Create Folder and Rename.
    FILE_ACCEPT,       ///< Submit a change.
    FILE_DISMISS,      ///< Return to Files.
    FILE_CONTROL_COUNT ///< Number of positions in the focus cycle.
};

/** @brief Repaint required after dialog input. */
enum dialog_result {
    DIALOG_IDLE,    ///< Ignore the event.
    DIALOG_REPAINT, ///< The dialog contents changed.
    DIALOG_CLOSE,   ///< Expose the previously covered windows.
    DIALOG_REFRESH, ///< Close and draw the updated folder listing.
    DIALOG_RUN,     ///< Draw progress and begin a transfer or deletion.
    DIALOG_PARTIAL  ///< Paint the updated listing behind a stopped operation.
};

/** @brief State retained while the parent listing is behind a modal dialog. */
struct file_dialog {
    struct desktop_text_field field;         ///< Editor for Create Folder and Rename.
    char name[CUPID16_LONG_NAME_MAX + 1u];   ///< Editable text or the inspected entry name.
    char destination[CUPID16_PATH_MAX + 1u]; ///< Directory path for Copy or Move.
    unsigned batch;                          ///< Initial count when operating on marks.
    unsigned completed;                      ///< Count committed before a partial failure.
    uint8_t reported;                        ///< Names retained in the current Empty Trash report.
    uint8_t report_row;                      ///< Selected name in the Empty Trash report.
    uint8_t report_paused;                   ///< The report is full and more entries remain.
    uint8_t includes_folder;                 ///< At least one selected entry is a directory.
    uint8_t partial_delete;                  ///< Some contents of the failed item were removed.
    struct trash_key trash_key;              ///< Slot captured when a restore dialog opens.
    int stopped;                             ///< Nonzero when the batch stopped at name.
    int source_valid;                        ///< Nonzero when the source identity was captured.
    const char *original;                    ///< Borrowed name in the listing while Rename is open.
    struct stat info;        ///< Metadata of the entry itself, including symbolic links.
    const char *message;     ///< Borrowed error message or null.
    enum file_action action; ///< Command that opened the dialog.
    enum file_control focus; ///< Control receiving keystrokes.
};

/**
 * @brief Initialize a command and read metadata for Properties or Delete.
 *
 * @param[out] dialog Dialog to initialize.
 * @param[in] files Parent listing with a selection for every command except Create Folder.
 * @param[in] action Command chosen by the user.
 */
void file_dialog_begin(struct file_dialog *dialog, const struct desktop_files *files,
                       enum file_action action);
/**
 * @brief Check whether a control accepts keyboard or pointer input.
 *
 * @param[in] dialog Open dialog.
 * @param[in] control Control to check.
 * @return Nonzero if the control is present and enabled.
 */
int file_dialog_enabled(const struct file_dialog *dialog, enum file_control control);
/**
 * @brief Activate a button and report which parts of the listing need repainting.
 *
 * @param[in,out] dialog Open dialog.
 * @param[in,out] files Parent listing.
 * @param[in] control Activated button.
 * @return Effect on the dialog and parent.
 */
enum dialog_result file_dialog_press(struct file_dialog *dialog, struct desktop_files *files,
                                     enum file_control control);
/**
 * @brief Edit a field, traverse controls or activate the focused button.
 *
 * @param[in,out] dialog Open dialog.
 * @param[in,out] files Parent listing.
 * @param[in] key BIOS character and scan code.
 * @return Effect on the dialog and parent.
 */
enum dialog_result file_dialog_key(struct file_dialog *dialog, struct desktop_files *files,
                                   const struct video_key *key);
/**
 * @brief Identify dialogs that accept a destination folder.
 * @param[in] dialog Open dialog.
 * @return Nonzero for Copy To or Move To.
 */
int file_dialog_is_transfer(const struct file_dialog *dialog);

/**
 * @brief Apply a confirmed transfer or deletion and reload Files after changes.
 * @param[in,out] dialog Open file operation dialog.
 * @param[in,out] files Parent listing.
 * @param[in] canceled Callback checked before and during file operations.
 * @return Repaint request with the error left visible if the operation stopped.
 */
enum dialog_result file_dialog_run(struct file_dialog *dialog, struct desktop_files *files,
                                   int (*canceled)(void));
#endif
