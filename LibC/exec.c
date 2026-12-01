/**
 * @file LibC/exec.c
 * @brief Packs argument and environment strings for program replacement.
 */

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

/**
 * @brief Submit a packed argument and environment block to replace the
 * process.
 *
 * @param[in] path Executable pathname.
 * @param[in] startup Packed block with relative string offsets.
 * @param[in] length Packed length in bytes.
 * @return -1 with errno set on failure. Success enters the new program.
 */
extern int _execve(const char *path, const void *startup, size_t length);

/**
 * @brief Count one vector and add its pointer words and strings to the packed
 * size.
 *
 * @param[in] vector Null-terminated vector of strings, or null for an empty
 *     vector.
 * @param[in,out] length Running total of packed bytes.
 * @param[out] entries Number of strings in this vector.
 * @return One on success or zero if the total exceeds SIZE_MAX.
 */
static int measure(char *const vector[], size_t *length, uint16_t *entries)
{
    const char *text;

    *entries = 0;
    while (vector != 0 && *vector != 0) {
        if (*length > SIZE_MAX - sizeof(uint16_t)) {
            return 0;
        }
        *length += sizeof(uint16_t);
        ++*entries;
        text = *vector++;
        do {
            if (*length == SIZE_MAX) {
                return 0;
            }
            ++*length;
        } while (*text++ != 0);
    }
    return 1;
}

/**
 * @brief Store string offsets relative to the start of the packed block.
 *
 * @param[in] vector Null-terminated vector of strings, or null for an empty
 *     vector.
 * @param[out] offsets Space for one word per string and a terminating zero.
 * @param[in,out] strings Destination cursor for copied strings.
 * @param[in] block Base address used for relative offsets.
 */
static void pack_vector(char *const vector[], uint16_t *offsets, char **strings,
                        const void *block)
{
    const char *source;
    char *destination = *strings;

    while (vector != 0 && *vector != 0) {
        *offsets++ = (uintptr_t)destination - (uintptr_t)block;
        source = *vector++;
        do {
            *destination++ = *source;
        } while (*source++ != 0);
    }
    *offsets = 0;
    *strings = destination;
}

int execve(const char *path, char *const argv[], char *const envp[])
{
    size_t length = 3u * sizeof(uint16_t);
    uint16_t argc;
    uint16_t envc;
    uint16_t *startup;
    char *strings;
    int result;

    if (!measure(argv, &length, &argc) || !measure(envp, &length, &envc)) {
        errno = E2BIG;
        return -1;
    }
    startup = malloc(length);
    if (startup == 0) {
        return -1;
    }
    strings = (char *)(startup + argc + envc + 3u);
    startup[0] = argc;
    pack_vector(argv, startup + 1u, &strings, startup);
    pack_vector(envp, startup + argc + 2u, &strings, startup);
    result = _execve(path, startup, length);
    free(startup);
    return result;
}

int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}
