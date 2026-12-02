/**
 * @file LibC/directory.c
 * @brief Manages directory stream storage, positions and native directory
 * descriptors.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

/**
 * @brief Open descriptor and storage for the most recent directory record.
 */
struct directory_stream {
    int fd;              ///< Descriptor owned by the stream.
    struct dirent entry; ///< Record reused by the next readdir call.
};

/**
 * @brief Request the working directory path from the kernel.
 *
 * @param[out] buffer Destination for the absolute path.
 * @param[in] size Capacity in bytes.
 * @return Length including the terminator, or -1 with errno set.
 */
extern int _getcwd(char *buffer, size_t size);
/**
 * @brief Fetch the next native directory record.
 *
 * @param[in] fd Directory descriptor.
 * @param[out] entry Space for one directory record.
 * @return One for a record, zero at EOF, or -1 with errno set.
 */
extern int _read_directory(int fd, struct dirent *entry);

/**
 * @brief Fetch the next native directory record with extended name storage.
 * @param[in] fd Directory descriptor.
 * @param[out] entry Space for an extended directory record.
 * @return One for a record, zero at EOF, or -1 with errno set.
 */
extern int _read_directory_long(int fd, struct dirent_long *entry);

/**
 * @brief Open a read-only directory relative to an existing directory descriptor.
 * @param[in] fd Descriptor anchoring a relative path.
 * @param[in] path NUL-terminated pathname.
 * @return New descriptor or -1 with errno set.
 */
extern int _open_directory_at(int fd, const char *path);

/**
 * @brief Read metadata relative to a directory without following the final link.
 * @param[in] fd Open directory descriptor.
 * @param[in] path NUL-terminated pathname.
 * @param[out] info Metadata on success.
 * @return Zero on success or -1 with errno set.
 */
extern int _lstat_directory_at(int fd, const char *path, struct stat *info);

_Static_assert(offsetof(struct dirent, d_name) == 10 && sizeof(struct dirent) == 42,
               "Native directory record layout");
_Static_assert(offsetof(struct dirent_long, d_name) == 10 && sizeof(struct dirent_long) == 522,
               "Extended directory record layout");

char *getcwd(char *buffer, size_t size)
{
    return _getcwd(buffer, size) < 0 ? 0 : buffer;
}

/**
 * @brief Wrap a successful open or release its descriptor on allocation failure.
 * @param[in] fd New directory descriptor or an open error.
 * @return Owned stream, or null with errno set.
 */
static DIR *new_stream(int fd) {
    DIR *directory;

    if (fd < 0) {
        return 0;
    }
    directory = malloc(sizeof *directory);
    if (directory == 0) {
        int error = errno;
        close(fd);
        errno = error;
        return 0;
    }
    directory->fd = fd;
    return directory;
}

DIR *opendir(const char *path) {
    return new_stream(open(path, O_RDONLY | O_DIRECTORY));
}

DIR *opendirat(DIR *base, const char *path) {
    return new_stream(_open_directory_at(base->fd, path));
}

int dirlstat(DIR *base, const char *path, struct stat *info) {
    return _lstat_directory_at(base->fd, path, info);
}

int dirfd(DIR *directory) {
    return directory->fd;
}

struct dirent *readdir(DIR *directory)
{
    return _read_directory(directory->fd, &directory->entry) > 0 ? &directory->entry : 0;
}

struct dirent_long *readdir_long(DIR *directory, struct dirent_long *entry) {
    return _read_directory_long(directory->fd, entry) > 0 ? entry : 0;
}

off_t telldir(DIR *directory)
{
    return lseek(directory->fd, 0, SEEK_CUR);
}

void seekdir(DIR *directory, off_t position)
{
    lseek(directory->fd, position, SEEK_SET);
}

void rewinddir(DIR *directory)
{
    seekdir(directory, 0);
}

int closedir(DIR *directory)
{
    int status = close(directory->fd);

    free(directory);
    return status;
}
