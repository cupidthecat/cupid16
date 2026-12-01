#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

struct directory_stream {
    int fd;
    struct dirent entry;
};

extern int _getcwd(char *buffer, size_t size);
extern int _read_directory(int fd, struct dirent *entry);

_Static_assert(offsetof(struct dirent, d_name) == 10 && sizeof(struct dirent) == 42,
               "Native directory record layout");

char *getcwd(char *buffer, size_t size)
{
    return _getcwd(buffer, size) < 0 ? 0 : buffer;
}

DIR *opendir(const char *path)
{
    int fd = open(path, O_RDONLY | O_DIRECTORY);
    DIR *directory;

    if (fd < 0) {
        return 0;
    }
    directory = malloc(sizeof *directory);
    if (directory == 0) {
        close(fd);
        return 0;
    }
    directory->fd = fd;
    return directory;
}

struct dirent *readdir(DIR *directory)
{
    return _read_directory(directory->fd, &directory->entry) > 0 ? &directory->entry : 0;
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
