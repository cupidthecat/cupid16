/**
 * @file wait.h
 * @brief Declares child status collection and the wait status encoding.
 */

#ifndef CUPID16_SYS_WAIT_H
#define CUPID16_SYS_WAIT_H

#include <sys/types.h>

/**
 * @brief Return immediately when no child has an exit status ready.
 */
#define WNOHANG 1
/**
 * @brief ABI flag for reporting stopped children.
 */
#define WUNTRACED 2
/**
 * @brief Test whether the wait status records normal process exit.
 *
 * @param[in] status Encoded status, evaluated once.
 * @return Nonzero for normal exit.
 */
#define WIFEXITED(status) (((status) & 0x7f) == 0)
/**
 * @brief Extract the low eight bits of the child's exit code.
 *
 * @param[in] status Encoded status from a normally exited child, evaluated once.
 * @return Unsigned exit code from zero through 255.
 */
#define WEXITSTATUS(status) (((status) >> 8) & 0xff)

/**
 * @brief Wait for any child to exit.
 *
 * @param[out] status Optional encoded child status.
 * @return Reaped PID, or -1 with errno set.
 */
pid_t wait(int *status);

/**
 * @brief Collect the exit status of a matching child.
 *
 * @param[in] pid Child PID, -1 for any child, or zero or the negated root PID
 *     for the foreground group.
 * @param[out] status Optional encoded child status.
 * @param[in] options Wait flags. WNOHANG suppresses blocking.
 * @return Reaped PID, zero if WNOHANG finds a running child, or -1 with errno
 *     set.
 */
pid_t waitpid(pid_t pid, int *status, int options);

/**
 * @brief Wait for a child using the native status interface.
 *
 * @param[in] pid Child PID, -1 for any child, or zero or the negated root PID
 *     for the foreground group.
 * @param[out] status Optional encoded child status.
 * @param[in] options Wait flags. WNOHANG suppresses blocking.
 * @param[in] usage Reserved for resource usage. The syscall wrapper ignores it.
 * @return Reaped PID, zero if WNOHANG finds a running child, or -1 with errno
 *     set.
 */
pid_t wait4(pid_t pid, int *status, int options, void *usage);

/**
 * @brief End a direct child, close its resources and collect its process slot.
 * @param[in] pid A positive PID owned by the calling parent.
 * @return Zero on success or -1 with errno set. ECHILD means no matching child.
 */
int terminate_child(pid_t pid);

#endif
