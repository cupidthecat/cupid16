/** @file Store shell variables in a bounded table of name=value strings. */
#include "shell.h"

static int letter(char c)
{
    return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

word shell_name(const char *text)
{
    word n = 0;
    if (letter(*text))
        do {
            ++n;
        } while (letter(text[n]) || (text[n] >= '0' && text[n] <= '9'));
    return n;
}

const char *shell_parameter(const char **source, word *length)
{
    const char *name = *source + 1, *end;
    int braces = *name == '{';
    name += braces;
    *length = *name == '?' ? 1 : shell_name(name);
    end = name + *length;
    if (!*length || (braces && *end != '}'))
        return 0;
    *source = end + braces;
    return name;
}

const char *shell_status_text(void)
{
    static char digits[6];
    char *p = digits + sizeof digits - 1;
    word n = program_status;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    return p;
}

static word length(const char *s)
{
    const char *p = s;
    while (*p)
        ++p;
    return (word)(p - s);
}

static int named(const char *entry, const char *name, word n)
{
    word i = 0;
    while (i < n && entry[i] == name[i])
        ++i;
    return i == n && entry[i] == '=';
}

const char *shell_value(const ShellVars *vars, const char *name, word n)
{
    const char *p;
    if (!vars)
        return "x";
    if (*name == '?')
        return shell_status_text();
    for (p = vars->entries; *p; p += length(p) + 1)
        if (named(p, name, n))
            return p + n + 1;
    return "";
}

/* A null value removes the entry. Check space before moving any bytes. */
int shell_set(ShellVars *vars, const char *name, const char *value)
{
    char *p, *old = 0;
    word n = length(name), removed = 0, needed = 0;
    for (p = vars->entries; *p;) {
        word size = length(p) + 1;
        if (named(p, name, n)) {
            old = p;
            removed = size;
        }
        p += size;
    }
    if (value)
        needed = n + length(value) + 2;
    if ((word)(p - vars->entries) - removed + needed >= sizeof vars->entries)
        return 0;
    if (old) {
        char *src = old + removed;
        while (src <= p)
            *old++ = *src++;
        p -= removed;
    }
    if (value) {
        copy(p, name);
        p[n] = '=';
        copy(p + n + 1, value);
        p[needed] = 0;
    }
    return 1;
}
