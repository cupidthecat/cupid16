#ifndef CUPID16_SYS_WAIT_H
#define CUPID16_SYS_WAIT_H

#include <sys/types.h>

#define WNOHANG 1
#define WUNTRACED 2
#define WIFEXITED(status) (((status) & 0x7f) == 0)
#define WEXITSTATUS(status) (((status) >> 8) & 0xff)

/** Collect the status of any child. */
pid_t wait(int *status);

/** Collect the status of a matching child. WNOHANG returns zero if it is still running. */
pid_t waitpid(pid_t pid, int *status, int options);

/** Collect a child status. The resource usage argument is reserved. */
pid_t wait4(pid_t pid, int *status, int options, void *usage);

#endif
