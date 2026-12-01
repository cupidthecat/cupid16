#ifndef CUPID16_DIRENT_H
#define CUPID16_DIRENT_H

#include <sys/types.h>

#define CUPID16_NAME_MAX 30u

struct dirent {
    uint32_t d_ino;
    off_t d_offset;
    uint16_t d_namlen;
    char d_name[CUPID16_NAME_MAX + 1u];
};

typedef struct directory_stream DIR;

/** Open a directory and allocate its stream. */
DIR *opendir(const char *path);

/** Return the next entry, valid until the next read or close of this stream. */
struct dirent *readdir(DIR *directory);

/** Return the position at which the next read will start. */
off_t telldir(DIR *directory);

/** Set the next read position to an offset previously returned by telldir. */
void seekdir(DIR *directory, off_t position);

/** Start reading again at the beginning of the directory. */
void rewinddir(DIR *directory);

/** Release the descriptor and directory stream. */
int closedir(DIR *directory);

#endif
