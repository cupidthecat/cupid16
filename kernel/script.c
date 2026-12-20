/** @file Read and execute saved shell commands one sector at a time. */
#include "system.h"

/* Strip comments at word boundaries and reject expansions the shell
   cannot apply. A tab inside quotes belongs to the literal argument. */
static int script_text(char *line)
{
    char quote = 0;
    int boundary = 1;
    for (; *line; ++line) {
        char c = *line;
        if ((byte)c < ' ' && c != '\t')
            return 0;
        if (!quote && boundary && c == '#') {
            *line = 0;
            break;
        }
        if (quote != '\'' && (c == '$' || c == '`' || c == '\\'))
            return 0;
        if (quote) {
            if (c == quote)
                quote = 0;
        } else if (c == '\'' || c == '"')
            quote = c;
        else if (c == '(' || c == ')' || c == '{' || c == '}' || c == '*' || c == '?' ||
                 c == '[' || c == '~')
            return 0;
        if (!quote && c == '\t')
            *line = c = ' ';
        boundary = !quote && (c == ' ' || c == '<' || c == '>' || c == '|');
    }
    return !quote;
}

static word script_error(const char *path, dword line, const char *message, word status)
{
    print(path);
    if (line) {
        print(":");
        number(line);
    }
    print(": ");
    print(message);
    print("\n");
    return status;
}

static word run_lines(const char *path, const Node *node)
{
    byte data[SECTOR];
    char line[LINE + 1];
    dword left = node->size, lineno = 1;
    word block = 0, used = 0;
    program_status = 0;
    while (left) {
        word i, n = left > SECTOR ? SECTOR : (word)left;
        if (break_pending()) {
            print("^C\n");
            return 130;
        }
        if (!read_block(node, block++, data))
            return script_error(path, lineno, "Cannot read script", 1);
        left -= n;
        for (i = 0; i < n; ++i) {
            enum ShellResult result;
            byte c = data[i];
            if (c != '\n') {
                if (!c)
                    return script_error(path, lineno, "NUL byte in script", 2);
                if (used == LINE)
                    return script_error(path, lineno, "Script line too long", 2);
                line[used++] = c;
                if (i + 1 < n || left)
                    continue;
            }
            if (used && line[used - 1] == '\r')
                --used;
            if (used == LINE)
                return script_error(path, lineno, "Script line too long", 2);
            if (break_pending()) {
                print("^C\n");
                return 130;
            }
            line[used] = 0;
            if (!script_text(line) || (result = shell_command(line, 1)) == SHELL_SYNTAX)
                return script_error(path, lineno, "Invalid or unsupported script syntax", 2);
            if (result == SHELL_EXIT || (program_status == 130 && job_interrupted()))
                return program_status;
            used = 0;
            ++lineno;
        }
    }
    return program_status;
}

word run_script(const char *path, char *cwd)
{
    Node node;
    char saved[LINE];
    word status;
    if (!lookup(path, &node) || node.type != FILE_NODE)
        return script_error(path, 0, "Cannot open script", 1);
    if (!verify_file(&node))
        return script_error(path, 0, "Cannot verify script", 1);
    copy(saved, cwd);
    protect_script(path);
    status = run_lines(path, &node);
    protect_script(0);
    copy(cwd, saved);
    return status;
}
