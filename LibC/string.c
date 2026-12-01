/**
 * @file string.c
 * @brief Implements near-string length, comparison and character search.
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

char *strchr(const char *text, int character) {
    char target = (char)character;
    while (*text != target) {
        if (!*text)
            return 0;
        ++text;
    }
    return (char *)text;
}
