/** @file Parse and evaluate foreground command lists. */
#include "shell.h"

const char expansion_error[] = "Expanded command too long or empty";

static int operator(char c)
{
    return c == '<' || c == '>' || c == '|' || c == '&' || c == ';';
}

/* Only the original text can supply quotes and operators. Keep the
   decoded pipeline in a separate buffer because values can grow. */
static enum ShellResult field(const char **source, char **buffer, char *limit,
                              const ShellVars *vars, int assignment)
{
    const char *p = *source;
    char *dest = *buffer, *end = dest;
    char quote = 0;
    if (dest > limit)
        return SHELL_EXPANSION;
    while (*p) {
        char c = *p;
        if (!quote && (operator(c) || (assignment && c == ' ')))
            break;
        if (c == quote || (!quote && (c == '"' || c == '\''))) {
            quote = quote ? 0 : c;
            ++p;
        } else if (c == '$' && quote != '\'') {
            word n;
            const char *name = shell_parameter(&p, &n), *value;
            if (!name)
                return SHELL_SYNTAX;
            value = shell_value(vars, name, n);
            while (*value) {
                if (dest == limit)
                    return SHELL_EXPANSION;
                *dest++ = *value++;
            }
        } else {
            if (dest == limit)
                return SHELL_EXPANSION;
            *dest++ = c;
            ++p;
        }
        if (quote || c != ' ')
            end = dest;
    }
    if (quote)
        return SHELL_SYNTAX;
    *end++ = 0;
    if (!assignment && !**buffer)
        return vars && p != *source ? SHELL_EXPANSION : SHELL_SYNTAX;
    *buffer = end;
    *source = p;
    return SHELL_CONTINUE;
}

/* Leave redirect paths relative until the pipeline runs. */
static enum ShellResult parse(const char *p, Job *job, char *out, const ShellVars *vars)
{
    char **path = 0, *limit = out + LINE - 1;
    job->count = 0;
    job->input = job->output = job->assignment = 0;
    job->append = 0;
    for (;;) {
        const char *start;
        char op, *decoded;
        word n = 0;
        enum ShellResult result;
        while (*p == ' ')
            ++p;
        if (!job->count)
            n = shell_name(p);
        if (n && p[n] == '=') {
            job->assignment = out;
            while (n--)
                *out++ = *p++;
            *out++ = 0;
            ++p;
        }
        if (!path)
            job->commands[job->count++] = out;
        start = p;
        decoded = out;
        result = field(&p, &out, limit, vars, job->assignment != 0);
        if (result != SHELL_CONTINUE)
            return result;
        if (job->assignment) {
            while (*p == ' ')
                ++p;
            if (*p && *p != ';' && *p != '&' && (*p != '|' || p[1] != '|'))
                return SHELL_SYNTAX;
        }
        op = *p;
        if ((op == '<' || op == '>') && p > start && p[-1] >= '0' && p[-1] <= '9' &&
            (p == start + 1 || p[-2] == ' '))
            return SHELL_SYNTAX;
        if (op)
            ++p;
        if (path)
            *path = decoded;
        if (op == '|' && *p != '|') {
            if (job->output || job->count == STAGES)
                return SHELL_SYNTAX;
            path = 0;
        } else if (op == '<' || op == '>') {
            if (op == '<' && job->count > 1)
                return SHELL_SYNTAX;
            path = op == '<' ? &job->input : &job->output;
            if (*path)
                return SHELL_SYNTAX;
            if (op == '>' && *p == '>') {
                ++p;
                job->append = 1;
            }
        } else {
            if ((op == '&' || op == '|') && *p++ != op)
                return SHELL_SYNTAX;
            while (*p == ' ')
                ++p;
            if (!*p && (op == '&' || op == '|'))
                return SHELL_SYNTAX;
            job->link = op;
            job->next = p;
            return SHELL_CONTINUE;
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
        "case", "esac", "function", "select", "time", "coproc", "!", "set", "export",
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

static enum ShellResult parse_job(const char *line, int scripted, Job *job,
                                  char *buffer, const ShellVars *vars)
{
    word i;
    enum ShellResult result = parse(line, job, buffer, vars);
    if (result != SHELL_CONTINUE || job->assignment)
        return result;
    for (i = 0; i < job->count; ++i) {
        char *name = job->commands[i];
        job->args[i] = arguments(name);
        if (scripted && (!script_command_allowed(name) ||
                         (equal(name, "exit") && (job->count != 1 || job->input || job->output))))
            return SHELL_SYNTAX;
    }
    return SHELL_CONTINUE;
}

int shell_break(void)
{
    if (!break_pending())
        return 0;
    print("^C\n");
    program_status = 130;
    return 1;
}

static enum ShellResult evaluate(Job *job, ShellVars *vars, int scripted)
{
    const char *error = 0;
    if (job->assignment) {
        if (!shell_set(vars, job->assignment, job->commands[0]))
            error = "Shell variable table full";
    } else if (job->count == 1 && !job->input && !job->output &&
               equal(job->commands[0], "unset")) {
        const char *name = job->args[0];
        word n = shell_name(name);
        if (!n || name[n])
            error = "Usage: unset NAME";
        else
            shell_set(vars, name, 0);
    } else
        return shell_dispatch(job, scripted);
    program_status = error != 0;
    if (error) {
        print(error);
        print("\n");
    }
    return SHELL_CONTINUE;
}

enum ShellResult shell_command(const char *line, ShellVars *vars, int scripted)
{
    char buffer[LINE];
    const char *p;
    Job job;
    enum ShellResult result;
    int run = 1;
    while (*line == ' ')
        ++line;
    if (!*line)
        return SHELL_CONTINUE;

    /* Check syntax on the entire line. Resolve values only when a
       pipeline runs, after any earlier assignments and exits. */
    p = line;
    do {
        result = parse_job(p, scripted, &job, buffer, 0);
        if (result != SHELL_CONTINUE)
            return result;
        p = job.next;
    } while (*p);

    while (*line) {
        if (shell_break())
            return SHELL_CANCELLED;
        if (run) {
            result = parse_job(line, scripted, &job, buffer, vars);
            if (result == SHELL_CONTINUE)
                result = evaluate(&job, vars, scripted);
        } else
            result = parse_job(line, scripted, &job, buffer, 0);
        if (result != SHELL_CONTINUE)
            return result;
        run = job.link == '&' ? !program_status : job.link != '|' || program_status;
        line = job.next;
    }
    return SHELL_CONTINUE;
}
