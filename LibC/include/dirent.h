/**
 * @file dirent.h
 * @brief Defines directory streams and short and extended directory records.
 */

#ifndef CUPID16_DIRENT_H
#define CUPID16_DIRENT_H

#include <sys/types.h>

/**
 * @brief Maximum component length returned by readdir in bytes, excluding its terminator.
 */
#define CUPID16_NAME_MAX 30u

/** @brief Maximum UTF-8 component bytes returned through the extended directory interface. */
#define CUPID16_LONG_NAME_MAX 511u

/**
 * @brief Directory record copied through the native syscall interface.
 */
struct dirent {
    uint32_t d_ino;                     ///< Inode number.
    off_t d_offset;                     ///< Byte offset of the entry in the directory.
    uint16_t d_namlen;                  ///< Name length excluding the terminator.
    char d_name[CUPID16_NAME_MAX + 1u]; ///< Null-terminated component name.
};

/** @brief Directory record with room for a native long filename. */
struct dirent_long {
    uint32_t d_ino;                          ///< Inode number.
    off_t d_offset;                          ///< Position of the directory record.
    uint16_t d_namlen;                       ///< Byte length of the name excluding its terminator.
    char d_name[CUPID16_LONG_NAME_MAX + 1u]; ///< Null-terminated UTF-8 component.
};

/**
 * @brief Opaque directory stream owned by the caller until closedir.
 */
typedef struct directory_stream DIR;

/**
 * @brief Open a directory for iteration.
 *
 * @param[in] path Absolute or working-directory-relative directory path.
 * @return Owned stream to release with closedir, or null on failure.
 */
DIR *opendir(const char *path);

struct stat;

/**
 * @brief Open a directory relative to a stream's directory.
 * @param[in] base Stream whose directory anchors a relative path.
 * @param[in] path Directory path. An absolute path starts at the system root.
 * @return Owned stream to release with closedir, or null with errno set.
 */
DIR *opendirat(DIR *base, const char *path);

/**
 * @brief Read metadata relative to a stream without following the final symbolic link.
 * @param[in] base Stream whose directory anchors a relative path.
 * @param[in] path Path to inspect. An absolute path starts at the system root.
 * @param[out] info Metadata on success.
 * @return Zero on success or -1 with errno set.
 */
int dirlstat(DIR *base, const char *path, struct stat *info);

/**
 * @brief Get a stream's underlying descriptor without releasing it.
 * @param[in] directory Open stream that continues to own the descriptor.
 * @return Borrowed descriptor. It becomes invalid when the stream closes.
 */
int dirfd(DIR *directory);

/**
 * @brief Advance the stream to the next occupied entry.
 *
 * @param[in,out] directory Open directory stream.
 * @return Borrowed entry until the next read or close, or null at end or on
 *     error.
 */
struct dirent *readdir(DIR *directory);

/**
 * @brief Read the next directory record using the volume's long name when it fits.
 *
 * @param[in,out] directory Open stream whose position advances on success.
 * @param[out] entry Caller-owned record.
 * @return Entry on success, or null at end or on error.
 */
struct dirent_long *readdir_long(DIR *directory, struct dirent_long *entry);

/**
 * @brief Read the position of the next directory entry.
 *
 * @param[in] directory Open directory stream.
 * @return Stream position, or -1 on error.
 */
off_t telldir(DIR *directory);

/**
 * @brief Resume iteration at a saved directory position.
 *
 * @param[in,out] directory Open directory stream.
 * @param[in] position Position previously returned by telldir for this
 *     directory.
 */
void seekdir(DIR *directory, off_t position);

/**
 * @brief Reset the stream to its first entry.
 *
 * @param[in,out] directory Open directory stream.
 */
void rewinddir(DIR *directory);

/**
 * @brief Close the descriptor and free the stream, including on close failure.
 *
 * @param[in] directory Stream returned by opendir. It is invalid after this
 *     call.
 * @return Zero on success or -1 with errno set.
 */
int closedir(DIR *directory);

#endif
