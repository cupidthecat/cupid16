#ifndef CUPID16_FCNTL_H
#define CUPID16_FCNTL_H

#define O_RDONLY 0000
#define O_WRONLY 0001
#define O_RDWR 0002
#define O_CREAT 0100
#define O_EXCL 0200
#define O_NOCTTY 0400
#define O_TRUNC 01000
#define O_APPEND 02000
#define O_NONBLOCK 04000
#define O_DIRECTORY 020000

/**
 * Open a pathname and return a descriptor, or -1 on error.
 * Pass a mode argument when flags includes O_CREAT.
 */
int open(const char *path, int flags, ...);

#endif
