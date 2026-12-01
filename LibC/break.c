#include <unistd.h>

extern int _sbrk(int increment, void **previous);

/** Return the old break using the kernel's in/out register convention. */
void *sbrk(int increment)
{
    void *previous;

    return _sbrk(increment, &previous) < 0 ? (void *)(uintptr_t)-1 : previous;
}
