/**
 * @file transfer.h
 * @brief Copy, move and delete entries from the Files window.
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
 * @param[in] move Nonzero to move, zero to keep the original.
 * @param[out] changed Nonzero if the destination was published during a cross-volume move.
 * @param[in] canceled Callback checked between file chunks and directory entries.
 * @return Null on success or a borrowed message describing the failure.
 */
const char *desktop_transfer(const char *folder, const char *name, const struct stat *expected,
                             const char *destination, int move, int *changed,
                             int (*canceled)(void));

/**
 * @brief Delete a child, including a folder's descendants on the same volume.
 *
 * @param[in] name Single component within the process's working directory.
 * @param[in] expected Identity observed at selection or confirmation.
 * @param[out] changed Nonzero if at least one name was removed.
 * @param[in] canceled Callback checked before writing and between directory entries.
 * @return Null on success or a borrowed message when deletion stops.
 * @note A failed preflight leaves the tree intact. A stop after deletion begins can leave a
 *     partially deleted folder. Symbolic links are removed without opening their targets.
 */
const char *desktop_delete(const char *name, const struct stat *expected, int *changed,
                           int (*canceled)(void));

/**
 * @brief Delete a validated path on one volume using the same guards as a Files deletion.
 * @param[in] path Canonical absolute path, or an ordinary child of the working directory.
 * @param[in] expected Identity observed before confirmation.
 * @param[out] changed Nonzero if at least one name was removed.
 * @param[in] canceled Callback checked before writing and between entries.
 * @return Null on success or a borrowed message after a stop.
 */
const char *desktop_delete_path(const char *path, const struct stat *expected, int *changed,
                                int (*canceled)(void));

#endif
