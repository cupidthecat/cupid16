/** @file Mount the startup disk and run the console or desktop. */
#include "heap.h"

static char cwd[LINE] = "/";
static word conventional;
static int recovery;
static const char *open_document;
static int resume;

void copy(char *dst, const char *src)
{
    while ((*dst++ = *src++) != 0)
        ;
}

int path_for(const char *arg, char *out)
{
    word n = 1, len;
    out[0] = '/';
    if (*arg != '/') {
        copy(out, cwd);
        while (out[n])
            ++n;
    }
    while (*arg) {
        while (*arg == '/')
            ++arg;
        len = 0;
        while (arg[len] && arg[len] != '/')
            ++len;
        if (!len)
            break;
        if (len == 2 && arg[0] == '.' && arg[1] == '.') {
            while (n > 1 && out[--n] != '/')
                ;
        } else if (len != 1 || *arg != '.') {
            if (len >= NAME_SIZE || n + len + 1 >= LINE)
                return 0;
            if (n > 1)
                out[n++] = '/';
            while (len--)
                out[n++] = *arg++;
            continue;
        }
        arg += len;
    }
    out[n] = 0;
    return 1;
}

int editing(const char *path)
{
    return open_document && equal(path, open_document);
}

static void report(const char *error)
{
    program_status = error != 0;
    if (error) {
        print(error);
        print("\n");
    }
}

static const char busy[] = "File open in editor. Type desk to return.";

static const char *copy_file(char *arg)
{
    char path[LINE], *target = arg;
    Node source;
    Save input;
    while (*target && *target != ' ')
        ++target;
    if (!*target)
        return "Usage: cp source destination";
    *target++ = 0;
    while (*target == ' ')
        ++target;
    if (!path_for(arg, path) || !lookup(path, &source) || source.type != FILE_NODE)
        return "Cannot read source";
    if (!*target || !path_for(target, path))
        return "Invalid destination";
    if (editing(path))
        return busy;
    clear(&input, sizeof input);
    input.source = &source;
    return store(path, &input);
}

/* Each program gets one argument string. A redirect takes the text up to
   the next unquoted operator, so existing paths with spaces still work. */
static word parse(char *line, Redirect *io, char **commands)
{
    char *path = 0, *p = line;
    char op;
    word count = 0;
    *io->input = *io->output = 0;
    io->append = 0;
    do {
        char quote = 0, *start, *end, *dest;
        while (*p == ' ')
            ++p;
        if (!path)
            commands[count++] = p;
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
            } else if (c == '|')
                break;
            else if (c == '&' || c == ';')
                return 0;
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
        if (quote || !*start || (path && !path_for(start, path)))
            return 0;
        if (op == '|') {
            if (*io->output || count == STAGES)
                return 0;
            path = 0;
        } else if (op) {
            if (op == '<' && count > 1)
                return 0;
            path = op == '<' ? io->input : io->output;
            if (*path)
                return 0;
            if (op == '>' && *p == '>') {
                ++p;
                io->append = 1;
            }
        }
    } while (op);
    return count;
}

static const char *write_line(const char *text, Redirect *io)
{
    word n = 0;
    const char *error;
    if (!*io->output) {
        print(text);
        print("\n");
        return 0;
    }
    error = start_output(io->output, io->append, 0);
    if (error)
        return error;
    while (text[n])
        ++n;
    write_output((const byte *)text, n);
    write_output((const byte *)"\n", 1);
    return finish_output(1);
}

static void open_desk(void)
{
    if (recovery)
        print("Desktop disabled in recovery\n");
    else if (!desktop(cwd)) {
        writable_mount(1);
        recovery = 1;
        print("Cannot start desktop. Recovery (read-only)\n");
    } else
        print("Type desk to return to Files.\n");
}

static void startup(void)
{
    Node config;
    byte data[SECTOR];
    if (lookup("/etc/boot.conf", &config) && config.type == FILE_NODE && config.size &&
        config.size < SECTOR && read_block(&config, 0, data) &&
        config.sum == checksum(0, data, (word)config.size)) {
        data[(word)config.size] = 0;
        if ((config.size == 5 && equal((char *)data, "desk\n")) ||
            (config.size == 6 && equal((char *)data, "shell\n"))) {
            if (!recover_text(cwd)) {
                writable_mount(1);
                recovery = 1;
                print("Cannot recover draft. Recovery (read-only)\n");
            } else if (config.size == 5)
                open_desk();
            return;
        }
    }
    writable_mount(1);
    recovery = 1;
    print("Invalid /etc/boot.conf. Recovery (read-only)\n");
}

/* Bare commands come from the system folders. A slash requests a specific file. */
static int find_program(const char *name, char *path, Node *node)
{
    word n = 0;
    while (name[n]) {
        if (name[n] == '/')
            return path_for(name, path) && lookup(path, node);
        ++n;
    }
    if (n >= NAME_SIZE)
        return 0;
    copy(path, "/usr/bin/");
    copy(path + 9, name);
    if (!program_name(name))
        copy(path + 9 + n, ".c16");
    return lookup(path + 4, node) || lookup(path, node);
}

#define GUIDE_DIR "/usr/share/doc/"

static void help(const char *topic)
{
    char path[LINE];
    word i;
    if (!*topic) {
        print("help mem pwd cd ls cat cp echo edit fsck desk sh status reboot\n"
              "Use ls /bin and ls /usr/bin to find programs.\n"
              "Try help programming. Other guides include\n"
              "getting-started cupid-desk cupid-sh cupid-fs memory boot native\n");
        return;
    }
    if (recovery || open_document) {
        print("Close the document or leave recovery to open a guide.\n");
        return;
    }
    for (i = 0; topic[i]; ++i)
        if (i >= NAME_SIZE - 5 || topic[i] == '/') {
            print("Type help for topics.\n");
            return;
        }
    copy(path, GUIDE_DIR);
    copy(path + sizeof GUIDE_DIR - 1, topic);
    copy(path + sizeof GUIDE_DIR - 1 + i, ".txt");
    edit_path(cwd, path, 1);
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

/* These built-ins produce one line, small enough to fill a pipe before
   the first native reader starts. Leave status intact when displaying it. */
static const char *builtin_line(const char *name, const char *arg)
{
    static char digits[6];
    char *p = digits + 5;
    word n = program_status;
    if (equal(name, "echo"))
        return arg;
    if (equal(name, "pwd"))
        return cwd;
    if (!equal(name, "status"))
        return 0;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    return p;
}

static void pipe_commands(char **commands, char **args, word count, Redirect *io)
{
    Stage stages[STAGES];
    char path[LINE];
    const char *text = 0;
    word i, n = 0;
    if (recovery) {
        report("Programs disabled in recovery");
        return;
    }
    for (i = 0; i < count; ++i) {
        if (!i && !*io->input && (text = builtin_line(commands[i], args[i])) != 0)
            continue;
        if (!find_program(commands[i], path, &stages[n].node)) {
            report("Unknown program in pipeline");
            return;
        }
        stages[n++].args = args[i];
    }
    pipeline(stages, n, io, text);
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

static enum ShellResult script_exit(const char *arg)
{
    word status = 0;
    if (!*arg)
        return SHELL_EXIT;
    while (*arg) {
        if (*arg < '0' || *arg > '9' || status > 25)
            return SHELL_SYNTAX;
        status = status * 10 + *arg++ - '0';
    }
    if (status > 255)
        return SHELL_SYNTAX;
    program_status = status;
    return SHELL_EXIT;
}

enum ShellResult shell_command(char *line, int scripted)
{
    char path[LINE], *arg;
    Node node;
    Redirect io;
    char *commands[STAGES], *args[STAGES];
    const char *text;
    word count, i;
    int redirected;
    while (*line == ' ')
        ++line;
    if (!*line)
        return SHELL_CONTINUE;
    count = parse(line, &io, commands);
    if (!count)
        return SHELL_SYNTAX;
    redirected = *io.input || *io.output;
    for (i = 0; i < count; ++i) {
        args[i] = arguments(commands[i]);
        if (scripted && !script_command_allowed(commands[i]))
            return SHELL_SYNTAX;
        if (scripted && equal(commands[i], "exit"))
            return count == 1 && !redirected ? script_exit(args[i]) : SHELL_SYNTAX;
    }
    if (*io.output && editing(io.output)) {
        report(busy);
        return SHELL_CONTINUE;
    }
    if (count > 1) {
        pipe_commands(commands, args, count, &io);
        return SHELL_CONTINUE;
    }
    arg = args[0];
    if (!*io.input && (text = builtin_line(line, arg)) != 0) {
        const char *error = write_line(text, &io);
        if (error || !equal(line, "status"))
            report(error);
    } else if (redirected || (equal(line, "cat") && (!*arg || equal(arg, "-")))) {
        if (recovery)
            report("Programs disabled in recovery");
        else if (find_program(line, path, &node))
            launch(&node, arg, &io);
        else
            report("Unknown program or unsupported redirection");
    } else if (equal(line, "sh") || equal(line, "/bin/sh")) {
        if (!*arg || !path_for(arg, path))
            report("Usage: sh script");
        else
            program_status = run_script(path, cwd);
    } else if (equal(line, "help"))
        help(arg);
    else if (equal(line, "desk")) {
        if (open_document)
            resume = 1;
        else
            open_desk();
    } else if (equal(line, "edit")) {
        if (recovery)
            print("Editor disabled in recovery\n");
        else if (open_document)
            print("Close the document first. Type desk to return.\n");
        else if (!*arg || !path_for(arg, path))
            print("Usage: edit path\n");
        else
            edit_path(cwd, path, 0);
    } else if (equal(line, "mem")) {
        memory(conventional);
        program_status = 0;
    } else if (equal(line, "fsck")) {
        int clean = fsck();
        print(clean ? "cupid-fs clean\n" : "Check failed or journal pending\n");
        program_status = !clean;
    } else if (equal(line, "cp"))
        report(copy_file(arg));
    else if (equal(line, "reboot")) {
        if (open_document)
            print("Close the document first. Type desk to return.\n");
        else
            reboot();
    } else if (equal(line, "ls") || equal(line, "cd") || equal(line, "cat")) {
        if (!*arg && equal(line, "cd"))
            arg = "/home/me";
        if (!path_for(arg, path) || !lookup(path, &node))
            report("Path not found");
        else if (equal(line, "ls"))
            program_status = !list(&node);
        else if (equal(line, "cd")) {
            if (node.type == DIR_NODE) {
                copy(cwd, path);
                program_status = 0;
            } else
                report("Not a directory");
        } else if (node.type == FILE_NODE)
            program_status = !cat(&node);
        else
            report("Is a directory");
    } else if (find_program(line, path, &node)) {
        if (recovery)
            report("Programs disabled in recovery");
        else
            launch(&node, arg, 0);
    } else {
        program_status = 127;
        print("Unknown command\n");
    }
    return SHELL_CONTINUE;
}

static void command(char *line)
{
    if (shell_command(line, 0) == SHELL_SYNTAX)
        report("Invalid redirection or unsupported syntax");
}

/* The editor owns its stack until desk returns. Do not enter a second
   desktop or let the shell reclaim the file backing an open document. */
void document_shell(const char *path)
{
    char saved[LINE], line[LINE];
    copy(saved, cwd);
    open_document = path;
    resume = 0;
    print("Type desk to return to the document.\n");
    while (!resume) {
        print("cupid-sh$ ");
        if (readline(line))
            command(line);
    }
    open_document = 0;
    copy(cwd, saved);
}

void main16(word drive, word start, word count, word kb)
{
    char line[LINE];
    conventional = kb > 640 ? 640 : kb;
    heap_init(conventional);
    recovery = shifts() & 3;
    print("Cupid16 real mode\n");
    if (!mount(drive, start, count)) {
        print("Cannot mount root\n");
        return;
    }
    if (!writable_mount(recovery)) {
        recovery = 1;
        print("Recovery (read-only)\n");
    } else
        copy(cwd, "/home/me");
    memory(conventional);
    if (!recovery)
        startup();
    for (;;) {
        print("cupid-sh$ ");
        if (readline(line))
            command(line);
    }
}
