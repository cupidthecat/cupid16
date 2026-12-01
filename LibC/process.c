#include <sys/wait.h>
#include <unistd.h>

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
