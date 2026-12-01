/**
 * @file stat.h
 * @brief Defines the native file metadata record and file mode operations.
 */

#ifndef CUPID16_SYS_STAT_H
#define CUPID16_SYS_STAT_H

#include <sys/types.h>

/**
 * @brief File metadata returned by the 16-bit syscall interface.
 */
struct stat {
    dev_t st_dev;     ///< Device containing the inode.
    ino_t st_ino;     ///< Inode number on that device.
    mode_t st_mode;   ///< File type and access bits.
    nlink_t st_nlink; ///< Number of directory links.
    uid_t st_uid;     ///< Owner ID.
    gid_t st_gid;     ///< Group ID.
    dev_t st_rdev;    ///< Hardware device number for a special file.
    off_t st_size;    ///< Logical size in bytes.
    time_t st_atime;  ///< Last access time.
    time_t st_mtime;  ///< Last modification time.
    time_t st_ctime;  ///< Last status change time.
};

/**
 * @brief Mask selecting the file type from the mode word.
 */
#define S_IFMT   0170000u
/**
 * @brief File type bits for a FIFO or pipe.
 */
#define S_IFIFO  0010000u
/**
 * @brief File type bits for a character device.
 */
#define S_IFCHR  0020000u
/**
 * @brief File type bits for a directory.
 */
#define S_IFDIR  0040000u
/**
 * @brief File type bits for a block device.
 */
#define S_IFBLK  0060000u
/**
 * @brief File type bits for a regular file.
 */
#define S_IFREG  0100000u
/**
 * @brief File type bits for a symbolic link.
 */
#define S_IFLNK  0120000u
/**
 * @brief File type bits for a socket.
 */
#define S_IFSOCK 0140000u

/**
 * @brief Test the file type bits for a FIFO or pipe.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISFIFO(mode) (((mode) & S_IFMT) == S_IFIFO)
/**
 * @brief Test the file type bits for a character device.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISCHR(mode)  (((mode) & S_IFMT) == S_IFCHR)
/**
 * @brief Test the file type bits for a directory.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISDIR(mode)  (((mode) & S_IFMT) == S_IFDIR)
/**
 * @brief Test the file type bits for a block device.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISBLK(mode)  (((mode) & S_IFMT) == S_IFBLK)
/**
 * @brief Test the file type bits for a regular file.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISREG(mode)  (((mode) & S_IFMT) == S_IFREG)
/**
 * @brief Test the file type bits for a symbolic link.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISLNK(mode)  (((mode) & S_IFMT) == S_IFLNK)
/**
 * @brief Test the file type bits for a socket.
 *
 * @param[in] mode File mode expression, evaluated once.
 * @return Nonzero when the type matches.
 */
#define S_ISSOCK(mode) (((mode) & S_IFMT) == S_IFSOCK)

/**
 * @brief Read metadata for a path, following its final symbolic link.
 *
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[out] result Metadata on success.
 * @return Zero on success, or -1 with errno set.
 */
int stat(const char *path, struct stat *result);

/**
 * @brief Reads the metadata of the named object, including a symbolic link itself.
 *
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[out] result Metadata on success.
 * @return Zero on success, or -1 with errno set.
 */
int lstat(const char *path, struct stat *result);

/**
 * @brief Reads current metadata for an open descriptor.
 *
 * @param[in] fd File, directory, terminal, or pipe descriptor.
 * @param[out] result Metadata on success.
 * @return Zero on success, or -1 with errno set.
 */
int fstat(int fd, struct stat *result);

/**
 * @brief Creates a directory with the supplied access bits.
 *
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[in] mode Access bits for the new directory.
 * @return Zero on success, or -1 with errno set.
 */
int mkdir(const char *path, mode_t mode);

#endif
