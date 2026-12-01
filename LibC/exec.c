#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

extern int _execve(const char *path, const void *startup, size_t length);

/** Count one vector and add its pointer words and strings to the packed size. */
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

/** Store string offsets relative to the start of the packed block. */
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

/** Pass a packed startup block to INT 80h and release it if the call fails. */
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

/** Pass the current environment to the replacement program. */
int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}
