/**
 * @file transfer.h
 * @brief Copy and move entries from the Files window.
 */
#ifndef CUPID16_DESKTOP_FILE_TRANSFER_H
#define CUPID16_DESKTOP_FILE_TRANSFER_H

#include <sys/stat.h>

/**
 * @brief Transfer one entry into an existing directory without replacing a name.
 *
 * @param[in] folder Absolute path of the Files listing and current working directory.
 * @param[in] name Single component selected in Files.
 * @param[in] expected Identity of the entry when the dialog opened.
 * @param[in] destination Directory path, relative to the listing or absolute.
 * @param[in] move Nonzero for rename, zero for a staged copy.
 * @param[in] canceled Callback checked between file chunks and directory entries.
 * @return Null on success or a borrowed message describing the failure.
 */
const char *desktop_transfer(const char *folder, const char *name, const struct stat *expected,
                             const char *destination, int move, int (*canceled)(void));

#endif
