#include "shell.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct variable {
    char *assignment;
    uint8_t exported;
    uint8_t owned;
};

static struct variable *variables;
static size_t count;

static struct variable *find_variable(const char *name, size_t length)
{
    size_t slot;
    size_t byte;
    const char *entry;

    for (slot = 0; slot < count; ++slot) {
        entry = variables[slot].assignment;
        for (byte = 0; byte < length && entry[byte] == name[byte]; ++byte) {
        }
        if (byte == length && entry[byte] == '=') {
            return &variables[slot];
        }
    }
    return 0;
}

const char *shell_value(const char *name, size_t length)
{
    const struct variable *found = find_variable(name, length);

    return found != 0 ? found->assignment + length + 1u : 0;
}

/** Publish an inherited or allocated assignment, keeping a prior export flag. */
static int install(char *text, size_t name, int exported, int owned)
{
    struct variable *entry = find_variable(text, name);
    struct variable *next;

    if (entry == 0) {
        next = realloc(variables, (count + 1u) * sizeof *variables);
        if (next == 0) {
            return 0;
        }
        variables = next;
        entry = &variables[count++];
        entry->exported = 0;
    } else if (entry->owned) {
        free(entry->assignment);
    }
    entry->assignment = text;
    entry->exported |= exported != 0;
    entry->owned = owned != 0;
    return 1;
}

int shell_import(char *const environment[])
{
    size_t name;

    while (*environment != 0) {
        name = shell_name(*environment);
        if (name != 0 && (*environment)[name] == '=' && !install(*environment, name, 1, 0)) {
            return 0;
        }
        ++environment;
    }
    return 1;
}

char **shell_exported(void)
{
    char **result = malloc((count + 1u) * sizeof *result);
    size_t slot;
    size_t next = 0;

    if (result != 0) {
        for (slot = 0; slot < count; ++slot) {
            if (variables[slot].exported) {
                result[next++] = variables[slot].assignment;
            }
        }
        result[next] = 0;
    }
    return result;
}

int shell_assign(const char *assignment, int export_value)
{
    size_t name = shell_name(assignment);
    const char *end = assignment;
    char *copy;

    if (name == 0 || assignment[name] != '=') {
        errno = EINVAL;
        return 0;
    }
    while (*end != 0) {
        ++end;
    }
    copy = malloc((size_t)(end - assignment) + 1u);
    if (copy != 0) {
        memcpy(copy, assignment, (size_t)(end - assignment) + 1u);
        if (install(copy, name, export_value, 1)) {
            return 1;
        }
        free(copy);
    }
    return 0;
}

int shell_export(const char *text)
{
    size_t name = shell_name(text);
    struct variable *entry;
    char *empty;

    if (name != 0 && text[name] == '=') {
        return shell_assign(text, 1);
    }
    if (name == 0 || text[name] != 0) {
        errno = EINVAL;
        return 0;
    }
    entry = find_variable(text, name);
    if (entry != 0) {
        entry->exported = 1;
        return 1;
    }
    empty = malloc(name + 2u);
    if (empty != 0) {
        memcpy(empty, text, name);
        empty[name] = '=';
        empty[name + 1u] = 0;
        if (install(empty, name, 1, 1)) {
            return 1;
        }
        free(empty);
    }
    return 0;
}

int shell_unset(const char *name)
{
    size_t length = shell_name(name);
    struct variable *entry;

    if (length == 0 || name[length] != 0) {
        errno = EINVAL;
        return 0;
    }
    entry = find_variable(name, length);
    if (entry != 0) {
        if (entry->owned) {
            free(entry->assignment);
        }
        *entry = variables[--count];
    }
    return 1;
}
