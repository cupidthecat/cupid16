/**
 * @file unistd.h
 * @brief Declares native process, descriptor and working directory operations.
 */

#ifndef CUPID16_UNISTD_H
#define CUPID16_UNISTD_H

#include <sys/types.h>

/**
 * @brief Standard input descriptor.
 */
#define STDIN_FILENO 0
/**
 * @brief Standard output descriptor.
 */
#define STDOUT_FILENO 1
/**
 * @brief Standard error descriptor.
 */
#define STDERR_FILENO 2

/**
 * @brief Measure the displacement from the start of the file.
 */
#define SEEK_SET 0
/**
 * @brief Measure the displacement from the shared file position.
 */
#define SEEK_CUR 1
/**
 * @brief Measure the displacement from the current end of file.
 */
#define SEEK_END 2

/**
 * @brief Maximum bytes in a returned working path, excluding its terminator.
 */
#define CUPID16_PATH_MAX 511u

/**
 * @brief The loader's null-terminated environment vector.
 */
extern char **environ;

/**
 * @brief Read from an open descriptor.
 *
 * @param[in] fd Readable descriptor.
 * @param[out] buffer Destination with space for count bytes.
 * @param[in] count Maximum bytes to read.
 * @return Bytes copied, zero at EOF or for a zero-byte request, or -1 with
 *     errno set.
 */
ssize_t read(int fd, void *buffer, size_t count);

/**
 * @brief Write to an open descriptor.
 *
 * @param[in] fd Writable descriptor.
 * @param[in] buffer Source containing at least count bytes.
 * @param[in] count Bytes to write.
 * @return Bytes written or -1 with errno set.
 */
ssize_t write(int fd, const void *buffer, size_t count);

/**
 * @brief Move an open description's shared file position.
 *
 * @param[in] fd Seekable descriptor.
 * @param[in] offset Signed byte displacement. Seek to a record boundary
 *     before resuming directory reads.
 * @param[in] origin SEEK_SET, SEEK_CUR or SEEK_END.
 * @return New offset, or -1 with errno set.
 */
off_t lseek(int fd, off_t offset, int origin);

/**
 * @brief Release one descriptor reference.
 *
 * A disk error while reclaiming an unlinked file still closes the descriptor.
 *
 * @param[in] fd Open descriptor.
 * @return Zero on success or -1 with errno set.
 */
int close(int fd);

/**
 * @brief Change the calling process's working directory.
 *
 * @param[in] path Absolute or relative directory path.
 * @return Zero on success or -1 with errno set.
 */
int chdir(const char *path);

/**
 * @brief Remove an empty directory.
 *
 * @param[in] path Absolute or working-directory-relative path.
 * @return Zero on removal or -1 with errno set, including when the directory
 *     is in use or nonempty.
 */
int rmdir(const char *path);

/**
 * @brief Remove a non-directory entry from its parent directory.
 *
 * Open descriptors still refer to the file. Space becomes available after the
 * last link is removed and the last open description closes.
 *
 * @param[in] path NUL-terminated absolute or working-directory-relative path.
 * @return Zero on success or -1 with errno set, including EISDIR when path
 *     names a directory.
 */
int unlink(const char *path);

/**
 * @brief Create a new directory entry for an existing non-directory inode.
 *
 * Symbolic links in the source pathname are followed. The destination's last
 * component must be unused.
 *
 * @param[in] source NUL-terminated absolute or working-directory-relative path.
 * @param[in] destination NUL-terminated absolute or working-directory-relative path.
 * @return Zero on success or -1 with errno set.
 */
int link(const char *source, const char *destination);

/**
 * @brief Create a symbolic link at an unused pathname.
 *
 * The target may name an absent file. A relative target is interpreted from
 * the directory containing the link.
 *
 * @param[in] target Nonempty NUL-terminated target of at most 1023 bytes.
 * @param[in] path NUL-terminated absolute or working-directory-relative path.
 * @return Zero on success or -1 with errno set.
 */
int symlink(const char *target, const char *path);

/**
 * @brief Read a symbolic link's target text.
 *
 * @param[in] path NUL-terminated pathname of the link itself.
 * @param[out] buffer Writable storage for size bytes.
 * @param[in] size Nonzero capacity of buffer in bytes.
 * @return Bytes copied, or -1 with errno set. The result has no added NUL.
 */
ssize_t readlink(const char *path, char *buffer, size_t size);

/**
 * @brief Copy the absolute working directory into caller storage.
 *
 * @param[out] buffer Writable destination for the NUL-terminated path.
 * @param[in] size Capacity in bytes including the terminator.
 * @return The supplied buffer on success, or null with errno set.
 */
char *getcwd(char *buffer, size_t size);

/**
 * @brief Duplicate a descriptor into the lowest free slot.
 *
 * @param[in] fd Open descriptor whose file position or endpoint is shared.
 * @return New descriptor or -1 with errno set.
 */
int dup(int fd);

/**
 * @brief Bind a particular descriptor number to an existing description.
 *
 * @param[in] fd Open source descriptor.
 * @param[in] target Destination number. A previous reference there is closed
 *     unless both numbers coincide.
 * @return The target on success or -1 with errno set.
 */
int dup2(int fd, int target);

/**
 * @brief Create a pipe with one read and one write endpoint.
 *
 * @param[out] descriptors Space for two descriptors. Index zero reads and
 *     index one writes.
 * @return Zero on success or -1 with errno set.
 */
int pipe(int descriptors[2]);

/**
 * @brief Replace the current image with the named executable.
 *
 * @param[in] path Executable path.
 * @param[in] argv Argument vector terminated by a null pointer, or null for no
 *     arguments.
 * @param[in] envp Environment vector terminated by a null pointer, or null for
 *     an empty environment.
 * @return Only returns on failure, with -1 and errno set.
 */
int execve(const char *path, char *const argv[], char *const envp[]);

/**
 * @brief Replace the current image and inherit its environment.
 *
 * @param[in] path Executable path.
 * @param[in] argv Argument vector terminated by a null pointer, or null for no
 *     arguments.
 * @return Only returns on failure, with -1 and errno set.
 */
int execv(const char *path, char *const argv[]);

/**
 * @brief Create a child with copied data and shared executable text.
 *
 * @return Zero in the child, the child's PID in the parent, or -1 with errno
 *     set.
 */
pid_t fork(void);

/**
 * @brief Read the calling process's identifier.
 *
 * @return PID of the calling process.
 */
pid_t getpid(void);

/**
 * @brief Read the calling process's parent identifier.
 *
 * @return Parent PID, zero for a console-owned process, or -1 on error.
 */
pid_t getppid(void);

/**
 * @brief Set the first byte beyond the process heap.
 *
 * @param[in] address Requested near address between the heap floor and the
 *     permitted stack boundary.
 * @return Zero on success or -1 with errno set.
 */
int brk(const void *address);

/**
 * @brief Adjust the end of the process heap.
 *
 * @param[in] increment Signed byte displacement. Zero queries the current
 *     break.
 * @return Previous break, or (void *)-1 with errno set.
 */
void *sbrk(int increment);

/**
 * @brief Request completion of pending filesystem writes.
 *
 * The current BIOS disk driver completes writes before returning.
 */
void sync(void);

/**
 * @brief Terminate the current process without returning.
 *
 * @param[in] status Status whose low eight bits are reported to the parent.
 */
_Noreturn void _exit(int status);

#endif
