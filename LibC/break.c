/**
 * @file break.c
 * @brief Adapts the program-break syscall to the native libc pointer interface.
 */

#include <unistd.h>

/**
 * @brief Adjust the program break through the native syscall.
 *
 * @param[in] increment Signed change in bytes.
 * @param[out] previous Previous break on success.
 * @return Zero on success or -1 with errno set.
 */
extern int _sbrk(int increment, void **previous);

void *sbrk(int increment)
{
    void *previous;

    return _sbrk(increment, &previous) < 0 ? (void *)(uintptr_t)-1 : previous;
}
