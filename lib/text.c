/** @file Shared text output and string comparison. */
#include "system.h"

void print(const char *s)
{
    while (*s) {
        if (*s == '\n')
            putch('\r');
        putch(*s++);
    }
}

int equal(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
