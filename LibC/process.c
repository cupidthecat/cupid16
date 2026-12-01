/**
 * @file LibC/process.c
 * @brief Adapts the PID and wait system calls for native C programs.
 */

#include <sys/wait.h>
#include <unistd.h>

/**
 * @brief Read the caller's process identifier and optionally its parent's
 * identifier.
 *
 * @param[out] parent Optional destination for the parent PID.
 * @return Caller PID or -1 with errno set.
 */
extern pid_t _getpid(pid_t *parent);

pid_t getpid(void)
{
    return _getpid(0);
}

pid_t getppid(void)
{
    pid_t parent;

    return _getpid(&parent) < 0 ? -1 : parent;
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    return wait4(pid, status, options, 0);
}

pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}
