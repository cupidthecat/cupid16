/**
 * @file files.h
 * @brief Directory browsing and file operations for the desktop.
 */
#ifndef CUPID16_DESKTOP_FILES_H
#define CUPID16_DESKTOP_FILES_H

#include "trash.h"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define DESKTOP_DIRECTORY_ROWS 12u
#define DESKTOP_MARK_LIMIT 32u
#define DESKTOP_PREVIEW_BYTES 1024u
#define DESKTOP_PREVIEW_TITLE_BYTES 104u ///< Enough for the widest caption on the VGA desktop.

/** @brief Display modes in the folder's Display menu. */
enum desktop_file_view { FILES_NAMES, FILES_DETAILS, FILES_ICONS, FILES_VIEW_COUNT };

/** @brief Folder sorting choices in menu order. */
enum desktop_file_order {
    FILE_ORDER_NAME,
    FILE_ORDER_EXTENSION,
    FILE_ORDER_MODIFIED,
    FILE_ORDER_SIZE,
    FILE_ORDER_DISK,
    FILE_ORDER_COUNT
};

/** @brief Directory entry and the metadata used in the icon and detail views. */
struct desktop_file_entry {
    char name[CUPID16_LONG_NAME_MAX + 1u]; ///< Name in the current working directory.
    mode_t mode;                      ///< File mode, or zero if metadata was unavailable.
    off_t size;                       ///< Logical size in bytes.
    time_t modified;                  ///< UTC modification time.
};

/** @brief An entry marked for a later operation in the same directory. */
struct desktop_file_mark {
    char name[CUPID16_LONG_NAME_MAX + 1u]; ///< Name before sorting or paging.
    ino_t inode;                           ///< Inode number at the time of marking.
    dev_t device;                          ///< Volume containing the marked entry.
    mode_t mode;                           ///< Mode used for the deferred type check.
};

/** @brief Identity and original folder caption for a visible Trash entry. */
struct desktop_trash_row {
    struct trash_key key; ///< Slot on the currently mounted volume.
    ino_t inode;          ///< Payload identity when this page was loaded.
    char folder[36];      ///< Tail of the original folder at the current mount point.
};

/** @brief File browser state in the desktop process's working directory. */
struct desktop_files {
    char path[CUPID16_PATH_MAX + 1u];                          ///< Absolute working directory.
    struct desktop_file_entry entries[DESKTOP_DIRECTORY_ROWS]; ///< Current page.
    struct desktop_trash_row trash_rows[DESKTOP_DIRECTORY_ROWS]; ///< Visible Trash slots.
    struct desktop_file_mark marks[DESKTOP_MARK_LIMIT];        ///< Entries independent of the page.
    uint16_t marked_count;                                     ///< Number of populated marks.
    enum desktop_file_view view;         ///< Display mode shared across folders.
    enum desktop_file_order order;       ///< Sort order shared across folders.
    uint32_t page;                       ///< Number of visible names before this page.
    uint16_t count;                      ///< Number of names on the page.
    uint16_t selected;                   ///< Selected entry when the page is nonempty.
    uint16_t more;                       ///< Nonzero when another page is available.
    const char *message;                 ///< Optional browser error.
    char title[DESKTOP_PREVIEW_TITLE_BYTES]; ///< Visible prefix of the previewed filename.
    char preview[DESKTOP_PREVIEW_BYTES]; ///< Sanitized bytes from the open file.
    uint16_t preview_length;             ///< Number of bytes in the preview.
    uint16_t truncated;                  ///< Nonzero when the preview omitted bytes.
    uint8_t trash;                       ///< Nonzero while listing the mounted Trash stores.
};

/**
 * @brief Open the starting directory in icon view and select its first entry.
 * @param[out] files File browser state.
 * @param[in] path Starting directory, relative to the inherited directory or absolute.
 */
void desktop_files_begin(struct desktop_files *files, const char *path);
/**
 * @brief Change the display mode while keeping the current page and selection.
 * @param[in,out] files Current folder listing.
 * @param[in] view Names, details or icons.
 */
void desktop_files_set_view(struct desktop_files *files, enum desktop_file_view view);
/**
 * @brief Show the first page in the chosen sort order.
 * @param[in,out] files Current folder listing.
 * @param[in] order Sort order to apply to the whole folder.
 */
void desktop_files_set_order(struct desktop_files *files, enum desktop_file_order order);
/**
 * @brief Move the selection by up to one page.
 * @param[in,out] files Current folder listing.
 * @param[in] distance Signed entry count from -DESKTOP_DIRECTORY_ROWS to DESKTOP_DIRECTORY_ROWS.
 * @return One if the page or selection changed, or zero if it could not move.
 */
int desktop_files_move(struct desktop_files *files, int16_t distance);
/**
 * @brief Select the first entry on the adjacent page.
 * @param[in,out] files Current folder listing.
 * @param[in] direction Positive for the next page or negative for the previous page.
 * @return One if the page changed or zero at the end of the listing.
 */
int desktop_files_page(struct desktop_files *files, int16_t direction);
/**
 * @brief Open a directory and show its first page in the current display mode.
 * @param[in,out] files Folder listing to update.
 * @param[in] path Absolute or working-directory-relative directory path.
 * @return One after opening the folder, or zero if it could not be opened.
 */
int desktop_files_go_to(struct desktop_files *files, const char *path);
/** @brief Return to the parent of the current directory. */
void desktop_files_parent(struct desktop_files *files);
/**
 * @brief Create a child directory and refresh the current listing at its first page.
 * @param[in,out] files Browser whose working directory will contain the new folder.
 * @param[in] name Null-terminated single path component of up to CUPID16_LONG_NAME_MAX bytes.
 * @return Null on success, otherwise a borrowed message that can be shown in the dialog.
 */
const char *desktop_files_create_folder(struct desktop_files *files, const char *name);
/**
 * @brief Rename the selected entry and refresh the listing from its first page.
 * @param[in,out] files Browser with an entry selected in the current working directory.
 * @param[in] name NUL-terminated single path component of up to CUPID16_LONG_NAME_MAX bytes.
 * @return Null on success or for an unchanged name, otherwise a borrowed error message.
 */
const char *desktop_files_rename(struct desktop_files *files, const char *name);
/**
 * @brief Check whether a name identifies one ordinary child entry.
 * @param[in] name NUL-terminated name to check.
 * @return Nonzero for a nonempty name with no slash and no dot component.
 */
int desktop_files_child_name(const char *name);

/**
 * @brief Append a child to a path without leaving a truncated pathname on failure.
 * @param[in,out] path Path buffer with room for CUPID16_PATH_MAX plus one bytes.
 * @param[in] length Current length or prefix length in bytes.
 * @param[in] name NUL-terminated component to append.
 * @return Zero or minus one with errno set.
 */
int desktop_path_append(char *path, unsigned length, const char *name);

/**
 * @brief Find the end of the parent name in a canonical absolute path.
 * @param[in] path Path including a final component.
 * @param[in] length Length of the path in bytes.
 * @return Length of the parent prefix, including the slash for the root.
 */
unsigned desktop_parent_length(const char *path, unsigned length);

/**
 * @brief Compare entry identities without following symbolic links.
 * @param[in] a First metadata snapshot.
 * @param[in] b Second metadata snapshot.
 * @return Nonzero if the device, inode and type match.
 */
int desktop_entry_matches(const struct stat *a, const struct stat *b);

/**
 * @brief Check whether a name belongs to the current selection.
 * @param[in] files Open folder listing.
 * @param[in] name Entry name in that folder.
 * @return Nonzero if the entry is marked.
 */
int desktop_files_marked(const struct desktop_files *files, const char *name);

/**
 * @brief Mark or unmark one visible entry.
 * @param[in,out] files Selection and status line to update.
 * @param[in] row Row index on the current page.
 */
void desktop_files_toggle_mark(struct desktop_files *files, unsigned row);
/**
 * @brief Reload the current folder after an operation changes its entries.
 * @param[in,out] files Folder listing to refresh.
 */
void desktop_files_refresh(struct desktop_files *files);

/**
 * @brief Open Trash or return to the working directory without changing it.
 * @param[in,out] files Browser listing to replace.
 * @param[in] enabled Nonzero to list Trash instead of the working directory.
 */
void desktop_files_show_trash(struct desktop_files *files, int enabled);
/**
 * @brief Open the containing folder and focus the named entry.
 * @param[in,out] files Browser retaining its display mode and sort order.
 * @param[in] path Absolute path of the entry to reveal.
 * @param[in] leaf Offset of the final component, immediately after a slash.
 * @return Nonzero if the containing folder opened.
 */
int desktop_files_reveal(struct desktop_files *files, const char *path, uint16_t leaf);

/** @brief Navigate to the selected directory or return one with a file preview. */
int desktop_files_open(struct desktop_files *files);

#endif
