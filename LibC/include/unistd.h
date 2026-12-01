#ifndef CUPID16_UNISTD_H
#define CUPID16_UNISTD_H

#include <sys/types.h>

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/** Maximum bytes in a returned working path, excluding its terminator. */
#define CUPID16_PATH_MAX 511u

/** The loader's null-terminated environment vector. */
extern char **environ;

/** Read up to count bytes. Return zero at EOF or -1 on error. */
ssize_t read(int fd, void *buffer, size_t count);

/** Write up to count bytes. Return the number written or -1 on error. */
ssize_t write(int fd, const void *buffer, size_t count);

/** Change the file position and return its new value, or -1 on error. */
off_t lseek(int fd, off_t offset, int origin);

/** Release a descriptor. Return zero on success or -1 on error. */
int close(int fd);

/** Change the working directory of the calling process. */
int chdir(const char *path);

/**
 * @brief Removes an empty directory.
 * @param[in] path Absolute path or a path relative to the working directory.
 * @return Zero on success, or -1 with errno set.
 * @retval 0 The directory was removed.
 * @retval -1 The directory is in use, contains entries, or cannot be removed.
 */
int rmdir(const char *path);

/** Return the absolute working path in buffer, or null on error. */
char *getcwd(char *buffer, size_t size);

/** Duplicate fd at the lowest unused descriptor number. */
int dup(int fd);

/** Duplicate fd at target, closing its previous description if needed. */
int dup2(int fd, int target);

/** Create a byte stream and return its read and write descriptors in that order. */
int pipe(int descriptors[2]);

/** Replace the current program with path, using the supplied arguments and environment. */
int execve(const char *path, char *const argv[], char *const envp[]);

/** Replace the current program and carry its current environment forward. */
int execv(const char *path, char *const argv[]);

/** Clone the current process. The child receives zero and the parent receives its PID. */
pid_t fork(void);

/** Return the current process ID. */
pid_t getpid(void);

/** Return the parent process ID, or zero if the console owns this process. */
pid_t getppid(void);

/** Set the first byte beyond the heap. Return zero on success or -1 on error. */
int brk(const void *address);

/** Adjust the heap by increment bytes and return its old end, or (void *)-1. */
void *sbrk(int increment);

/** Request completion of pending filesystem writes. */
void sync(void);

/** Return an exit status to the caller. */
_Noreturn void _exit(int status);

#endif
