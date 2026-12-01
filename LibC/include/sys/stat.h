/**
 * @file stat.h
 * @brief Declares filesystem calls that use file modes.
 */

#ifndef CUPID16_SYS_STAT_H
#define CUPID16_SYS_STAT_H

#include <sys/types.h>

/** @brief File metadata returned by the 16-bit syscall interface. */
struct stat {
    dev_t st_dev;     /**< Device containing the inode. */
    ino_t st_ino;     /**< Inode number on that device. */
    mode_t st_mode;   /**< File type and access bits. */
    nlink_t st_nlink; /**< Number of directory links. */
    uid_t st_uid;     /**< Owner ID. */
    gid_t st_gid;     /**< Group ID. */
    dev_t st_rdev;    /**< Hardware device number for a special file. */
    off_t st_size;    /**< Logical size in bytes. */
    time_t st_atime;  /**< Last access time. */
    time_t st_mtime;  /**< Last modification time. */
    time_t st_ctime;  /**< Last status change time. */
};

#define S_IFMT   0170000u
#define S_IFIFO  0010000u
#define S_IFCHR  0020000u
#define S_IFDIR  0040000u
#define S_IFBLK  0060000u
#define S_IFREG  0100000u
#define S_IFLNK  0120000u
#define S_IFSOCK 0140000u

#define S_ISFIFO(mode) (((mode) & S_IFMT) == S_IFIFO)
#define S_ISCHR(mode)  (((mode) & S_IFMT) == S_IFCHR)
#define S_ISDIR(mode)  (((mode) & S_IFMT) == S_IFDIR)
#define S_ISBLK(mode)  (((mode) & S_IFMT) == S_IFBLK)
#define S_ISREG(mode)  (((mode) & S_IFMT) == S_IFREG)
#define S_ISLNK(mode)  (((mode) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(mode) (((mode) & S_IFMT) == S_IFSOCK)

/**
 * @brief Reads the metadata of a file or directory.
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[out] result Metadata on success.
 * @return Zero on success, or -1 with errno set.
 */
int stat(const char *path, struct stat *result);

/**
 * @brief Reads the metadata of the named object, including a symbolic link itself.
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[out] result Metadata on success.
 * @return Zero on success, or -1 with errno set.
 */
int lstat(const char *path, struct stat *result);

/**
 * @brief Reads current metadata for an open descriptor.
 * @param[in] fd File, directory, terminal, or pipe descriptor.
 * @param[out] result Metadata on success.
 * @return Zero on success, or -1 with errno set.
 */
int fstat(int fd, struct stat *result);

/**
 * @brief Creates a directory with the supplied access bits.
 * @param[in] path Absolute path or a path relative to the working directory.
 * @param[in] mode Access bits for the new directory.
 * @return Zero on success, or -1 with errno set.
 * @retval 0 The directory was created.
 * @retval -1 The path is invalid, already exists, or cannot be written.
 */
int mkdir(const char *path, mode_t mode);

#endif
