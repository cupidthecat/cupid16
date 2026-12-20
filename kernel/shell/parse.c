/** @file Parse and evaluate foreground command lists. */
#include "shell.h"

/* Parse one pipeline and leave redirect paths relative until it runs. */
static int parse(char *p, Job *job)
{
    char **path = 0;
    job->count = 0;
    job->input = job->output = 0;
    job->append = 0;
    for (;;) {
        char quote = 0, op, *start, *end, *dest;
        while (*p == ' ')
            ++p;
        if (!path)
            job->commands[job->count++] = p;
        start = end = dest = p;
        while (*p) {
            char c = *p;
            if (quote) {
                if (c == quote)
                    quote = 0;
                else
                    *dest++ = c;
            } else if (c == '<' || c == '>') {
                if (p > start && p[-1] >= '0' && p[-1] <= '9' &&
                    (p == start + 1 || p[-2] == ' '))
                    return 0;
                break;
            } else if (c == '|' || c == '&' || c == ';')
                break;
            else if (c == '"' || c == '\'')
                quote = c;
            else
                *dest++ = c;
            if (quote || c != ' ')
                end = dest;
            ++p;
        }
        op = *p;
        if (op)
            ++p;
        *end = 0;
        if (quote || !*start)
            return 0;
        if (path)
            *path = start;
        if (op == '|' && *p != '|') {
            if (job->output || job->count == STAGES)
                return 0;
            path = 0;
        } else if (op == '<' || op == '>') {
            if (op == '<' && job->count > 1)
                return 0;
            path = op == '<' ? &job->input : &job->output;
            if (*path)
                return 0;
            if (op == '>' && *p == '>') {
                ++p;
                job->append = 1;
            }
        } else {
            if ((op == '&' || op == '|') && *p++ != op)
                return 0;
            while (*p == ' ')
                ++p;
            if (!*p && (op == '&' || op == '|'))
                return 0;
            job->link = op;
            job->next = p;
            return 1;
        }
    }
}

static char *arguments(char *name)
{
    while (*name && *name != ' ')
        ++name;
    if (*name)
        *name++ = 0;
    while (*name == ' ')
        ++name;
    return name;
}

/* These commands require shell state or act on the interactive session. */
static int script_command_allowed(const char *name)
{
    static const char *const unsupported[] = {
        "if", "then", "elif", "else", "fi", "for", "in", "do", "done", "while", "until",
        "case", "esac", "function", "select", "time", "coproc", "!", "set", "export", "unset",
        "readonly", "trap", "eval", "exec", "source", ".", "local", "declare", "typeset", "shift",
        "return", "break", "continue", "sh", "bash", "/bin/sh", "/bin/bash", "desk", "help", "edit",
        "reboot"
    };
    word i;
    for (i = 0; i < sizeof unsupported / sizeof unsupported[0]; ++i)
        if (equal(name, unsupported[i]))
            return 0;
    for (; *name && *name != '/'; ++name)
        if (*name == '=')
            return 0;
    return 1;
}

static int parse_job(char *line, int scripted, Job *job)
{
    word i;
    if (!parse(line, job))
        return 0;
    for (i = 0; i < job->count; ++i) {
        char *name = job->commands[i];
        job->args[i] = arguments(name);
        if (scripted && (!script_command_allowed(name) ||
                         (equal(name, "exit") && (job->count != 1 || job->input || job->output))))
            return 0;
    }
    return 1;
}

int shell_break(void)
{
    if (!break_pending())
        return 0;
    print("^C\n");
    program_status = 130;
    return 1;
}

enum ShellResult shell_command(char *line, int scripted)
{
    char check[LINE], *p;
    Job job;
    int run = 1;
    while (*line == ' ')
        ++line;
    if (!*line)
        return SHELL_CONTINUE;

    /* Validate skipped jobs too. Run the parsed copy directly for a
       single pipeline, which is the usual interactive case. */
    copy(check, line);
    p = check;
    do {
        if (!parse_job(p, scripted, &job))
            return SHELL_SYNTAX;
        if (p == check && !*job.next)
            return shell_break() ? SHELL_CANCELLED : shell_dispatch(&job, scripted);
        p = job.next;
    } while (*p);

    while (*line) {
        if (!parse_job(line, scripted, &job))
            return SHELL_SYNTAX;
        if (shell_break())
            return SHELL_CANCELLED;
        if (run) {
            enum ShellResult result = shell_dispatch(&job, scripted);
            if (result != SHELL_CONTINUE)
                return result;
        }
        run = job.link == '&' ? !program_status : job.link != '|' || program_status;
        line = job.next;
    }
    return SHELL_CONTINUE;
}
