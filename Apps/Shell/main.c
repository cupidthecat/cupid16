/**
 * @file main.c
 * @brief Executes shell command lists, redirections, builtins and pipelines.
 */

#include "shell.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/wait.h>

/**
 * @brief Path storage including the null terminator.
 */
#define PATH_BYTES (CUPID16_PATH_MAX + 1u)

/**
 * @brief Action selected from the first word after leading assignments.
 */
enum builtin {
    EXTERNAL, ///< Find and execute a program.
    ASSIGN,   ///< Install assignments without running a command.
    ECHO,     ///< Write the arguments to standard output.
    TRUE,     ///< Succeed without other effects.
    FALSE,    ///< Return a failure status.
    EXIT,     ///< Request shell termination.
    EXPORT,   ///< Expose variables to child programs.
    UNSET,    ///< Remove named variables.
    CD,       ///< Change the working directory.
    PWD,      ///< Print the working directory.
    REBOOT,   ///< Restart after releasing console resources.
    SHUTDOWN, ///< Power off or halt after releasing console resources.
    HELP      ///< List builtin commands and show how to find installed programs.
};

/**
 * @brief One expanded file redirection, retained in command order.
 */
struct redirect {
    const char *path;     ///< Expanded pathname in the word buffer.
    enum token_kind kind; ///< Input, output or append operator.
};

/**
 * @brief Expanded arguments and redirections for one pipeline stage.
 */
struct command {
    char *words[SHELL_ARGS + 1u];               ///< Argument vector with a final null pointer.
    struct redirect redirects[SHELL_REDIRECTS]; ///< Redirections in source order.
    unsigned count,                             ///< Number of words.
    assignments,                            ///< Number of leading assignments.
    redirect_count;                         ///< Number of redirections.
};

/**
 * @brief Cursor over a command string or buffered descriptor.
 */
struct reader {
    const char *text;         ///< Next command-string byte, or null for descriptor input.
    int fd;                   ///< Source descriptor when text is null.
    size_t next,              ///< Next unread byte in block.
    length;               ///< Valid byte count in block.
    unsigned char block[128]; ///< Buffered descriptor input.
};

/**
 * @brief Tokens borrowing their spellings from the current input line.
 */
static struct token tokens[SHELL_TOKENS];
/**
 * @brief Expanded commands for the pipeline about to run.
 */
static struct command commands[SHELL_STAGES];
/**
 * @brief Current command line with a trailing null byte.
 */
static char line[SHELL_LINE_BYTES + 1u];
/**
 * @brief Shared storage for the current pipeline's expanded words and paths.
 */
static char words[SHELL_WORD_BYTES];

/**
 * @brief Compare two null-terminated strings.
 *
 * @param[in] first First string.
 * @param[in] second Second string.
 * @return Nonzero when all bytes match.
 */
static int equal(const char *first, const char *second)
{
    while (*first != 0 && *first == *second) {
        ++first;
        ++second;
    }
    return *first == *second;
}

/**
 * @brief Write a complete string, even if a pipe accepts it in several writes.
 *
 * @param[in] fd Destination descriptor.
 * @param[in] text Null-terminated string to write.
 * @return One on success, zero on failure.
 */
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

/**
 * @brief Print a shell diagnostic to standard error.
 *
 * @param[in] subject Optional name to prefix to the message.
 * @param[in] message Diagnostic text.
 * @param[in] status Exit status for this error.
 * @return The supplied exit status.
 */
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

/**
 * @brief Consume one byte from the command string or input descriptor.
 *
 * @param[in,out] reader Input source and its current position.
 * @return Unsigned byte, -1 at EOF, or -2 on read failure.
 */
static int next_byte(struct reader *reader)
{
    ssize_t count;

    if (reader->text != 0) {
        return *reader->text != 0 ? (unsigned char)*reader->text++ : -1;
    }
    if (reader->next == reader->length) {
        // Leave later terminal input for commands that read stdin.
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

/**
 * @brief Read one complete line and drain an oversized or binary line before
 * returning.
 *
 * @param[in,out] reader Input source and its current position.
 * @return One for a complete line, zero for invalid input, -1 at EOF, or -2 on
 *     read failure.
 */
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

/**
 * @brief Expand just the pipeline about to run, using its current environment
 * and status.
 *
 * @param[in] pipeline Parsed stages to expand.
 * @param[in] shell Variables, arguments and status used for expansion.
 * @return Zero if expanded words exceed the shared buffer, or one on success.
 */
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

/**
 * @brief Look up the first command word after any leading assignments.
 *
 * @param[in] command Expanded words, leading assignments and redirections.
 * @return Builtin kind, ASSIGN for assignments alone, or EXTERNAL for another
 *     program.
 */
static enum builtin identify(const struct command *command)
{
    static const char *const names[] = {"echo", "true", "false",  "exit",     "export", "unset",
                                        "cd",   "pwd",  "reboot", "shutdown", "help"};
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

/**
 * @brief Validate an optional exit status and request shell termination.
 *
 * @param[in,out] shell Shell state for this invocation.
 * @param[in] args Null-terminated arguments beginning with the builtin name.
 * @return Requested status, previous status if omitted, or two for invalid
 *     arguments.
 */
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

/**
 * @brief Install the leading variable assignments in order.
 *
 * @param[in] command Expanded words, leading assignments and redirections.
 * @param[in] exported Nonzero to export the assigned variables.
 * @return One on success, zero on failure.
 */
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

/**
 * @brief Export the path reported by the kernel for this shell.
 *
 * @return One on success, zero on failure.
 */
static int update_pwd(void)
{
    char value[CUPID16_PATH_MAX + 5u] = "PWD=";

    return getcwd(value + 4, sizeof value - 4u) != 0 && shell_assign(value, 1);
}

/**
 * @brief Change directory and update PWD and OLDPWD.
 *
 * @param[in] args Null-terminated arguments beginning with the builtin name.
 * @return Zero on success, one on failure, or two for extra operands.
 */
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

/**
 * @brief Write the absolute working directory to standard output.
 *
 * @param[in] args Null-terminated arguments beginning with the builtin name.
 * @return Zero on success, one on failure, or two for extra operands.
 */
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

/**
 * @brief Ask the kernel to end the foreground session and change system power.
 *
 * @param[in] args Null-terminated arguments starting with the command name.
 * @param[in] action RB_REBOOT or RB_POWEROFF.
 * @return Shell error status if the request fails. Success ends the process.
 */
static unsigned request_power(char *const args[], unsigned int action) {
    const char *message;

    if (args[1] != 0) {
        return error(args[0], "expected no arguments", 2);
    }
    reboot(REBOOT_MAGIC1, REBOOT_MAGIC2, action);
    if (errno == EPERM) {
        message = "requires the foreground session leader";
    } else if (errno == EBUSY) {
        message = "other foreground processes are still running";
    } else {
        message = "power request failed";
    }
    return error(args[0], message, 1);
}

/**
 * @brief Run a builtin in its current shell. Pipeline stages get their own
 * copy.
 *
 * @param[in,out] shell Shell state for this invocation.
 * @param[in] command Expanded words, leading assignments and redirections.
 * @param[in] kind Builtin selected for the command.
 * @return Command exit status.
 */
static unsigned builtin(struct shell *shell, const struct command *command, enum builtin kind)
{
    static const char help_text[] =
        "Shell builtins\n"
        "  help cd pwd echo export unset true false : exit reboot shutdown\n\n"
        "Run ls /bin to see installed programs. Run desktop for the graphical desktop.\n"
        "Use exit to leave the shell.\n";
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
    case REBOOT:
    case SHUTDOWN:
        return request_power(args, kind == REBOOT ? RB_REBOOT : RB_POWEROFF);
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
    case HELP:
        if (args[1]) {
            return error("help", "expected no arguments", 2);
        }
        return output(STDOUT_FILENO, help_text) ? 0 : 1;
    default:
        return 127;
    }
}

/**
 * @brief Search PATH for a bare command name. Explicit paths go straight to
 * execve.
 *
 * @param[in] name Command name or explicit path.
 * @param[in] args Null-terminated argument vector.
 * @param[in] environment Null-terminated environment vector.
 * @return 126 for an execution failure or 127 if no command was found. Success
 *     replaces the process.
 */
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

/**
 * @brief Select the standard stream affected by a redirection.
 *
 * @param[in] kind Redirection token kind.
 * @return Standard input for input redirection, otherwise standard output.
 */
static int redirect_target(enum token_kind kind)
{
    return kind == TOKEN_INPUT ? STDIN_FILENO : STDOUT_FILENO;
}

/**
 * @brief Apply redirections in command order after connecting any pipelines.
 *
 * @param[in] command Expanded words, leading assignments and redirections.
 * @return One on success, zero on failure.
 */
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

/**
 * @brief The stream was closed before builtin redirection.
 */
#define STREAM_CLOSED (-1)
/**
 * @brief No redirection has required saving this stream.
 */
#define STREAM_UNUSED (-2)
/**
 * @brief Saving the original stream failed.
 */
#define STREAM_ERROR (-3)

/**
 * @brief Save a stream above the standard descriptors even if another stream
 * is closed.
 *
 * @param[in] target Standard descriptor to preserve.
 * @return Duplicate descriptor, STREAM_CLOSED if originally closed, or
 *     STREAM_ERROR.
 */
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

/**
 * @brief Run a builtin and restore any redirected shell descriptors.
 *
 * @param[in,out] shell Shell state for this invocation.
 * @param[in] command Expanded words, leading assignments and redirections.
 * @param[in] kind Builtin selected for the command.
 * @return Builtin status, or one on setup failure.
 */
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

/**
 * @brief Close inherited pipe endpoints after connecting standard streams.
 *
 * @param[in] pipes Pairs of read and write descriptors between stages.
 * @param[in] count Number of pipe pairs.
 * @param[in] keep_input Nonzero to retain standard input.
 * @param[in] keep_output Nonzero to retain standard output.
 */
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

/**
 * @brief Close unused pipe ends before running a stage so readers can receive
 * EOF.
 *
 * @param[in,out] shell Child's copy of shell state.
 * @param[in] stage Zero-based stage index.
 * @param[in] count Number of stages in the pipeline.
 * @param[in] pipes Pairs of read and write descriptors between stages.
 */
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

/**
 * @brief Start stages together, then reap every child and return the last
 * stage's status.
 *
 * @param[in,out] shell Shell state for this invocation.
 * @param[in] count Number of stages in the pipeline.
 * @return Last stage's status, or a failure status if setup or wait fails.
 */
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
    // Start readers first so a failed fork does not leave an upstream writer
    // running.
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

/**
 * @brief Check the entire list before starting a command with side effects.
 *
 * @param[in] token First token of the list.
 * @return One when all pipelines parse, zero for a syntax error.
 */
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

/**
 * @brief Evaluate each pipeline selected by the command-list operators.
 *
 * @param[in,out] shell Shell state for this invocation.
 */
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

/**
 * @brief Run commands from a string, script or standard input.
 *
 * @param[in] argc Number of command-line arguments including the shell name.
 * @param[in] argv Null-terminated argument vector.
 * @return Final shell status or a setup error status.
 */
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
