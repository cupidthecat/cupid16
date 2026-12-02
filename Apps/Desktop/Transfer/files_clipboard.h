/**
 * @file files_clipboard.h
 * @brief Publish and paste absolute file selections from the Files window.
 */
#ifndef CUPID16_DESKTOP_FILES_CLIPBOARD_H
#define CUPID16_DESKTOP_FILES_CLIPBOARD_H

#include "../Files/files.h"
#include <sys/clipboard.h>

/**
 * @brief Publish the selected file or the current set of marked files.
 * @param[in] files Current listing and its selection.
 * @param[in] effect CLIPBOARD_COPY or CLIPBOARD_MOVE for a later paste.
 * @return Borrowed status text for the Files footer.
 */
const char *files_clipboard_copy(const struct desktop_files *files, uint16_t effect);

/**
 * @brief Paste a file list in the current folder without overwriting its entries.
 * @param[in,out] files Listing to refresh after a change.
 * @param[in] canceled Callback checked between entries and recursive transfer chunks.
 * @return Borrowed status text for the Files footer.
 */
const char *files_clipboard_paste(struct desktop_files *files, int (*canceled)(void));

#endif
