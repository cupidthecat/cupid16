#include "shell.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#define PATH_BYTES (CUPID16_PATH_MAX + 1u)

enum builtin { EXTERNAL, ASSIGN, ECHO, TRUE, FALSE, EXIT, EXPORT, UNSET, CD, PWD };

struct redirect {
    const char *path;
    enum token_kind kind;
};

struct command {
    char *words[SHELL_ARGS + 1u];
    struct redirect redirects[SHELL_REDIRECTS];
    unsigned count, assignments, redirect_count;
};

struct reader {
    const char *text;
    int fd;
    size_t next, length;
    unsigned char block[128];
};

static struct token tokens[SHELL_TOKENS];
static struct command commands[SHELL_STAGES];
static char line[SHELL_LINE_BYTES + 1u];
static char words[SHELL_WORD_BYTES];

static int equal(const char *first, const char *second)
{
    while (*first != 0 && *first == *second) {
        ++first;
        ++second;
    }
    return *first == *second;
}

/** Write a complete string, even if a pipe accepts it in several writes. */
static int output(int fd, const char *text)
{
    const char *end = text;
    ssize_t count;

    while (*end != 0) {
        ++end;
    }
    while (text != end) {
        count = write(fd, text, end - text);
        if (count <= 0) {
            return 0;
        }
        text += count;
    }
    return 1;
}

static unsigned error(const char *subject, const char *message, unsigned status)
{
    output(STDERR_FILENO, "sh: ");
    if (subject != 0) {
        output(STDERR_FILENO, subject);
        output(STDERR_FILENO, ": ");
    }
    output(STDERR_FILENO, message);
    output(STDERR_FILENO, "\n");
    return status;
}

/** Return a byte, -1 at EOF, or -2 on a read error. */
static int next_byte(struct reader *reader)
{
    ssize_t count;

    if (reader->text != 0) {
        return *reader->text != 0 ? (unsigned char)*reader->text++ : -1;
    }
    if (reader->next == reader->length) {
        /* Leave later terminal input for commands that read stdin. */
        count = read(reader->fd, reader->block,
                     reader->fd == STDIN_FILENO ? 1u : sizeof reader->block);
        if (count <= 0) {
            return count == 0 ? -1 : -2;
        }
        reader->next = 0;
        reader->length = (size_t)count;
    }
    return reader->block[reader->next++];
}

/** Read one complete line and drain an oversized or binary line before returning. */
static int read_line(struct reader *reader)
{
    size_t length = 0;
    int invalid = 0;
    int ch;

    while ((ch = next_byte(reader)) >= 0 && ch != '\n') {
        if (length == SHELL_LINE_BYTES || ch == 0) {
            invalid = 1;
        } else {
            line[length++] = (char)ch;
        }
    }
    if (ch == -2 || (ch == -1 && length == 0 && !invalid)) {
        return ch;
    }
    if (length != 0 && line[length - 1u] == '\r') {
        --length;
    }
    line[length] = 0;
    return !invalid;
}

/** Expand just the pipeline about to run, using its current environment and status. */
static int expand(const struct pipeline *pipeline, const struct shell *shell)
{
    char *out = words;
    const char *limit = words + sizeof words;
    const struct token *token;
    struct command *command;
    struct redirect *redirect;
    size_t name;
    unsigned stage;

    for (stage = 0; stage < pipeline->count; ++stage) {
        command = &commands[stage];
        command->redirect_count = 0;
        command->count = 0;
        command->assignments = 0;
        for (token = pipeline->stages[stage].first; token != pipeline->stages[stage].end; ++token) {
            if (shell_redirect(token->kind)) {
                redirect = &command->redirects[command->redirect_count++];
                redirect->path = out;
                redirect->kind = token->kind;
                ++token;
            } else {
                name = shell_name(token->text);
                if (command->count == command->assignments && name != 0 &&
                    name < token->length && token->text[name] == '=') {
                    ++command->assignments;
                }
                command->words[command->count++] = out;
            }
            if (!shell_word(token, shell, &out, limit)) {
                return 0;
            }
        }
        command->words[command->count] = 0;
    }
    return 1;
}

static enum builtin identify(const struct command *command)
{
    static const char *const names[] = { "echo", "true", "false", "exit", "export", "unset", "cd", "pwd" };
    const char *name = command->words[command->assignments];
    unsigned slot;

    if (name == 0) {
        return ASSIGN;
    }
    if (equal(name, ":")) {
        return TRUE;
    }
    for (slot = 0; slot < sizeof names / sizeof names[0]; ++slot) {
        if (equal(name, names[slot])) {
            return ECHO + slot;
        }
    }
    return EXTERNAL;
}

static unsigned exit_shell(struct shell *shell, char *const args[])
{
    const char *digit = args[1];
    unsigned status = shell->status;

    if (digit != 0) {
        if (args[2] != 0 || *digit == 0) {
            return error("exit", "expected one status from 0 to 255", 2);
        }
        status = 0;
        do {
            if (*digit < '0' || *digit > '9' || (status = status * 10u + (*digit - '0')) > 255u) {
                return error("exit", "expected one status from 0 to 255", 2);
            }
        } while (*++digit != 0);
    }
    shell->quit = 1;
    return status;
}

static int assign(const struct command *command, int exported)
{
    unsigned index;

    for (index = 0; index < command->assignments; ++index) {
        if (!shell_assign(command->words[index], exported)) {
            return 0;
        }
    }
    return 1;
}

/** Export the path reported by the kernel for this shell. */
static int update_pwd(void)
{
    char value[CUPID16_PATH_MAX + 5u] = "PWD=";

    return getcwd(value + 4, sizeof value - 4u) != 0 && shell_assign(value, 1);
}

static unsigned change_directory(char *const args[])
{
    char old[CUPID16_PATH_MAX + 8u] = "OLDPWD=";
    const char *path = args[1];
    int previous = path != 0 && equal(path, "-");
    int have_old;

    if (path != 0 && args[2] != 0) {
        return error("cd", "expected one directory", 2);
    }
    if (path == 0 || previous) {
        path = previous ? shell_value("OLDPWD", 6) : shell_value("HOME", 4);
        if (path == 0 || *path == 0) {
            return error("cd", previous ? "OLDPWD is unset" : "HOME is unset", 1);
        }
    }
    have_old = getcwd(old + 7, sizeof old - 7u) != 0;
    if (chdir(path) < 0) {
        return error(path, "cannot change directory", 1);
    }
    if (!update_pwd() || (have_old && !shell_assign(old, 1))) {
        return error("cd", "could not update the working path", 1);
    }
    if (previous && (!output(STDOUT_FILENO, shell_value("PWD", 3)) || !output(STDOUT_FILENO, "\n"))) {
        return 1;
    }
    return 0;
}

static unsigned print_directory(char *const args[])
{
    char path[CUPID16_PATH_MAX + 1u];

    if (args[1] != 0) {
        return error("pwd", "expected no arguments", 2);
    }
    if (getcwd(path, sizeof path) == 0) {
        return error("pwd", "cannot read working directory", 1);
    }
    return output(STDOUT_FILENO, path) && output(STDOUT_FILENO, "\n") ? 0 : 1;
}

/** Run a builtin in its current shell. Pipeline stages get their own copy. */
static unsigned builtin(struct shell *shell, const struct command *command, enum builtin kind)
{
    char *const *args = command->words + command->assignments;
    unsigned index;
    int changed;

    switch (kind) {
    case ASSIGN:
        return assign(command, 0) ? 0 : error(0, "cannot set variable", 1);
    case ECHO:
        for (index = 1; args[index] != 0; ++index) {
            if ((index != 1 && !output(STDOUT_FILENO, " ")) || !output(STDOUT_FILENO, args[index])) {
                return 1;
            }
        }
        return output(STDOUT_FILENO, "\n") ? 0 : 1;
    case TRUE:
        return 0;
    case FALSE:
        return 1;
    case EXIT:
        return exit_shell(shell, args);
    case EXPORT:
    case UNSET:
        for (index = 1; args[index] != 0; ++index) {
            changed = kind == EXPORT ? shell_export(args[index]) : shell_unset(args[index]);
            if (!changed) {
                return error(args[0], errno == EINVAL ? "invalid variable" : "cannot set variable", 1);
            }
        }
        return 0;
    case CD:
        return change_directory(args);
    case PWD:
        return print_directory(args);
    default:
        return 127;
    }
}

/** Search PATH for a bare command name. Explicit paths go straight to execve. */
static unsigned execute(const char *name, char *const args[], char *const environment[])
{
    char pathname[PATH_BYTES];
    const char *part = shell_value("PATH", 4);
    const char *end = name;
    size_t length, prefix, slash;
    int failed = 0;

    for (; *end != 0; ++end) {
        if (*end == '/') {
            execve(name, args, environment);
            return errno == ENOENT || errno == ENOTDIR ?
                   error(name, "command not found", 127) : error(name, "cannot execute", 126);
        }
    }
    length = end - name;
    if (length == 0) {
        return error(name, "command not found", 127);
    }
    if (part == 0) {
        part = "/bin";
    }
    do {
        for (end = part; *end != 0 && *end != ':'; ++end) {
        }
        prefix = end - part;
        slash = prefix != 0 && end[-1] != '/';
        if (prefix < sizeof pathname && length < sizeof pathname - prefix - slash) {
            memcpy(pathname, part, prefix);
            if (slash) {
                pathname[prefix++] = '/';
            }
            memcpy(pathname + prefix, name, length + 1u);
            execve(pathname, args, environment);
            failed |= errno != ENOENT && errno != ENOTDIR;
        }
        part = end + 1;
    } while (*end != 0);
    return failed ? error(name, "cannot execute", 126) : error(name, "command not found", 127);
}

static int redirect_target(enum token_kind kind)
{
    return kind == TOKEN_INPUT ? STDIN_FILENO : STDOUT_FILENO;
}

/** Apply redirections in command order after connecting any pipelines. */
static int apply_redirects(const struct command *command)
{
    const struct redirect *entry = command->redirects;
    const struct redirect *end = entry + command->redirect_count;
    int target, flags, file, result;

    for (; entry != end; ++entry) {
        target = redirect_target(entry->kind);
        flags = target == STDIN_FILENO ? O_RDONLY : O_WRONLY | O_CREAT |
                (entry->kind == TOKEN_APPEND ? O_APPEND : O_TRUNC);
        file = open(entry->path, flags, 0666);
        if (file < 0) {
            error(entry->path, target == STDIN_FILENO ? "cannot open stdin" : "cannot open stdout", 1);
            return 0;
        }
        if (file != target) {
            result = dup2(file, target);
            close(file);
            if (result < 0) {
                error(entry->path, "cannot redirect descriptor", 1);
                return 0;
            }
        }
    }
    return 1;
}

#define STREAM_CLOSED (-1)
#define STREAM_UNUSED (-2)
#define STREAM_ERROR (-3)

/** Save a stream above the standard descriptors even if another stream is closed. */
static int save_stream(int target)
{
    int copies[3];
    unsigned count = 0;
    int fd = dup(target);

    if (fd < 0) {
        return errno == EBADF ? STREAM_CLOSED : STREAM_ERROR;
    }
    while (fd >= 0 && fd <= STDERR_FILENO) {
        copies[count++] = fd;
        fd = dup(target);
    }
    while (count != 0) {
        close(copies[--count]);
    }
    return fd >= 0 ? fd : STREAM_ERROR;
}

/** Restore the shell's descriptors after running a builtin in its own process. */
static unsigned run_builtin(struct shell *shell, const struct command *command, enum builtin kind)
{
    int saved[2] = {STREAM_UNUSED, STREAM_UNUSED};
    unsigned index;
    int target;
    unsigned status;

    if (command->redirect_count == 0) {
        return builtin(shell, command, kind);
    }
    for (index = 0; index < command->redirect_count; ++index) {
        target = redirect_target(command->redirects[index].kind);
        if (saved[target] == STREAM_UNUSED) {
            saved[target] = save_stream(target);
            if (saved[target] == STREAM_ERROR) {
                for (target = STDIN_FILENO; target <= STDOUT_FILENO; ++target) {
                    if (saved[target] >= 0) {
                        close(saved[target]);
                    }
                }
                return error(0, "cannot save standard descriptors", 1);
            }
        }
    }
    status = apply_redirects(command) ? builtin(shell, command, kind) : 1;
    for (target = STDIN_FILENO; target <= STDOUT_FILENO; ++target) {
        if (saved[target] >= 0) {
            dup2(saved[target], target);
            close(saved[target]);
        } else if (saved[target] == STREAM_CLOSED) {
            close(target);
        }
    }
    return status;
}

static void close_pipes(int pipes[][2], unsigned count, int keep_input, int keep_output)
{
    unsigned pipe_index, end;
    int fd;

    for (pipe_index = 0; pipe_index < count; ++pipe_index) {
        for (end = 0; end < 2; ++end) {
            fd = pipes[pipe_index][end];
            if (!(keep_input && fd == STDIN_FILENO) && !(keep_output && fd == STDOUT_FILENO)) {
                close(fd);
            }
        }
    }
}

/** Close unused pipe ends before running a stage so readers can receive EOF. */
static _Noreturn void run_stage(struct shell *shell, unsigned stage, unsigned count, int pipes[][2])
{
    const struct command *command = &commands[stage];
    char *const *args = command->words + command->assignments;
    const int upstream = stage != 0;
    const int downstream = stage + 1u < count;
    enum builtin kind;
    char **environment;

    if ((upstream && dup2(pipes[stage - 1u][0], STDIN_FILENO) < 0) ||
        (downstream && dup2(pipes[stage][1], STDOUT_FILENO) < 0)) {
        _exit(error(0, "cannot connect pipeline", 1));
    }
    close_pipes(pipes, count - 1u, upstream, downstream);
    if (!apply_redirects(command)) {
        _exit(1);
    }
    if (args[0] != 0 && !assign(command, 1)) {
        _exit(error(0, "cannot set variable", 1));
    }
    kind = identify(command);
    if (kind != EXTERNAL) {
        _exit(builtin(shell, command, kind));
    }
    environment = shell_exported();
    if (environment == 0) {
        _exit(error(0, "cannot build environment", 1));
    }
    _exit(execute(args[0], args, environment));
}

/** Start stages together, then reap every child and return the last stage's status. */
static unsigned run_pipeline(struct shell *shell, unsigned count)
{
    int pipes[SHELL_STAGES - 1u][2];
    pid_t children[SHELL_STAGES];
    unsigned stage, first, status;
    int raw;
    enum builtin kind = identify(&commands[0]);

    if (count == 1 && kind != EXTERNAL && (kind == ASSIGN || commands[0].assignments == 0)) {
        return run_builtin(shell, &commands[0], kind);
    }
    for (stage = 0; stage + 1u < count; ++stage) {
        if (pipe(pipes[stage]) < 0) {
            close_pipes(pipes, stage, 0, 0);
            return error(0, "cannot create pipe", 1);
        }
    }
    /* Start readers first so a failed fork does not leave an upstream writer running. */
    for (first = count; first != 0; --first) {
        stage = first - 1u;
        children[stage] = fork();
        if (children[stage] == 0) {
            run_stage(shell, stage, count, pipes);
        }
        if (children[stage] < 0) {
            break;
        }
    }
    close_pipes(pipes, count - 1u, 0, 0);
    status = first == 0 ? 0 : error(0, "cannot start command", 1);
    for (stage = first; stage < count; ++stage) {
        if (waitpid(children[stage], &raw, 0) < 0) {
            status = error(0, "cannot collect child status", 1);
        } else if (status == 0 && stage + 1u == count) {
            status = WIFEXITED(raw) ? (unsigned)WEXITSTATUS(raw) : 128u + (unsigned)(raw & 0x7f);
        }
    }
    return status;
}

/** Check the entire list before starting a command with side effects. */
static int valid_list(const struct token *token)
{
    struct pipeline pipeline;

    while (token->kind != TOKEN_END) {
        token = shell_pipeline(token, &pipeline);
        if (token == 0) {
            return 0;
        }
        if (token->kind == TOKEN_END) {
            break;
        }
        if (token->kind != TOKEN_SEMI && token[1].kind == TOKEN_END) {
            return 0;
        }
        ++token;
    }
    return 1;
}

static void execute_line(struct shell *shell)
{
    struct pipeline pipeline;
    const struct token *token = tokens;
    enum token_kind connector = TOKEN_SEMI;

    if (!shell_tokenize(line, tokens) || !valid_list(tokens)) {
        shell->status = error(0, "syntax error", 2);
        return;
    }
    while (token->kind != TOKEN_END && !shell->quit) {
        token = shell_pipeline(token, &pipeline);
        if (connector == TOKEN_SEMI || (connector == TOKEN_AND && shell->status == 0) ||
            (connector == TOKEN_OR && shell->status != 0)) {
            shell->status = expand(&pipeline, shell) ?
                            run_pipeline(shell, pipeline.count) : error(0, "invalid or oversized expansion", 2);
        }
        connector = token->kind;
        if (connector != TOKEN_END) {
            ++token;
        }
    }
}

int main(int argc, char **argv)
{
    struct shell shell = {0};
    struct reader reader = {0};
    int interactive = argc == 1;
    int result;

    shell.name = argv[0];
    shell.pid = getpid();
    if (argc > 1 && equal(argv[1], "-c") && argc >= 3) {
        reader.text = argv[2];
        if (argc > 3) {
            shell.name = argv[3];
            shell.args = argv + 4;
            shell.argc = argc - 4;
        }
    } else if (argc > 1 && equal(argv[1], "-s")) {
        shell.args = argv + 2;
        shell.argc = argc - 2;
    } else if (argc > 1 && argv[1][0] != '-') {
        reader.fd = open(argv[1], O_RDONLY);
        if (reader.fd < 0) {
            return error(argv[1], "cannot open script", 127);
        }
        shell.name = argv[1];
        shell.args = argv + 2;
        shell.argc = argc - 2;
    } else if (!interactive) {
        return error(0, "usage: sh [-c command [name] | -s | script] [args]", 2);
    }
    if (!shell_import(environ)) {
        return error(0, "cannot import environment", 1);
    }
    update_pwd();
    while (!shell.quit) {
        if (interactive && !output(STDERR_FILENO, "sh$ ")) {
            return 1;
        }
        result = read_line(&reader);
        if (result < 0) {
            if (result == -2) {
                shell.status = error(shell.name, "cannot read input", 1);
            } else if (interactive) {
                output(STDERR_FILENO, "\n");
            }
            break;
        }
        if (result == 0) {
            shell.status = error(0, "invalid or oversized input line", 2);
        } else {
            execute_line(&shell);
        }
    }
    if (reader.fd != STDIN_FILENO) {
        close(reader.fd);
    }
    return shell.status;
}
