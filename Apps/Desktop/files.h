/**
 * @file files.h
 * @brief MINIX directory paging and text preview for the desktop.
 */
#ifndef CUPID16_DESKTOP_FILES_H
#define CUPID16_DESKTOP_FILES_H

#include <dirent.h>
#include <unistd.h>

#define DESKTOP_DIRECTORY_ROWS 12u
#define DESKTOP_PREVIEW_BYTES 1024u

/** @brief File browser state in the desktop process's working directory. */
struct desktop_files {
    char path[CUPID16_PATH_MAX + 1u];                            ///< Absolute working directory.
    char entries[DESKTOP_DIRECTORY_ROWS][CUPID16_NAME_MAX + 1u]; ///< Current page.
    uint32_t page;                       ///< Number of visible names before this page.
    uint16_t count;                      ///< Number of names on the page.
    uint16_t selected;                   ///< Selected row when the page is nonempty.
    uint16_t more;                       ///< Nonzero when another page is available.
    const char *message;                 ///< Optional browser error.
    char title[CUPID16_NAME_MAX + 1u];   ///< Name of the previewed file.
    char preview[DESKTOP_PREVIEW_BYTES]; ///< Sanitized bytes from the open file.
    uint16_t preview_length;             ///< Number of bytes in the preview.
    uint16_t truncated;                  ///< Nonzero when the preview omitted bytes.
};

/** @brief List the supplied directory and select its first row. */
void desktop_files_begin(struct desktop_files *files, const char *path);
/** @brief Move the selection one row and page when necessary. */
int desktop_files_move(struct desktop_files *files, int16_t direction);
/**
 * @brief Select the first entry on the adjacent page.
 * @param[in,out] files Current folder listing.
 * @param[in] direction Positive for the next page or negative for the previous page.
 * @return One if the page changed or zero at the end of the listing.
 */
int desktop_files_page(struct desktop_files *files, int16_t direction);
/** @brief Return to the parent of the current directory. */
void desktop_files_parent(struct desktop_files *files);
/** @brief Navigate to the selected directory or return one with a file preview. */
int desktop_files_open(struct desktop_files *files);

#endif
