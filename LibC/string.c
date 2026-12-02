/**
 * @file string.c
 * @brief Implement near-memory comparison and string operations.
 */
#include <string.h>

size_t strlen(const char *text) {
    size_t length = 0;
    while (text[length])
        ++length;
    return length;
}

int strcmp(const char *left, const char *right) {
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return (unsigned char)*left - (unsigned char)*right;
}

int memcmp(const void *left, const void *right, size_t count) {
    const unsigned char *a = left, *b = right;
    while (count--) {
        if (*a != *b)
            return *a - *b;
        ++a;
        ++b;
    }
    return 0;
}

char *strchr(const char *text, int character) {
    char target = (char)character;
    while (*text != target) {
        if (!*text)
            return 0;
        ++text;
    }
    return (char *)text;
}
