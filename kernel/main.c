/** @file Mount the startup disk and run the console or desktop. */
#include "heap.h"
#include "shell/shell.h"

static char cwd[LINE] = "/";
static word conventional;
static int recovery;
static const char *open_document;
static int resume;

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

static int open_desk(void)
{
    if (recovery)
        print("Desktop disabled in recovery\n");
    else if (desktop(cwd)) {
        print("Type desk to return to Files.\n");
        return 1;
    } else {
        writable_mount(1);
        recovery = 1;
        print("Cannot start desktop. Recovery (read-only)\n");
    }
    return 0;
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

static int help(const char *topic)
{
    char path[LINE];
    word i;
    if (!*topic) {
        print("help mem pwd cd ls cat cp echo edit fsck desk sh status reboot\n"
              "Use ls /bin and ls /usr/bin to find programs.\n"
              "Try help programming. Other guides include\n"
              "getting-started cupid-desk cupid-sh cupid-fs memory boot native\n");
        return 1;
    }
    if (recovery || open_document) {
        print("Close the document or leave recovery to open a guide.\n");
        return 0;
    }
    for (i = 0; topic[i]; ++i)
        if (i >= NAME_SIZE - 5 || topic[i] == '/') {
            print("Type help for topics.\n");
            return 0;
        }
    copy(path, GUIDE_DIR);
    copy(path + sizeof GUIDE_DIR - 1, topic);
    copy(path + sizeof GUIDE_DIR - 1 + i, ".txt");
    return edit_path(cwd, path, 1);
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

static enum ShellResult native_result(void)
{
    return job_interrupted() ? SHELL_CANCELLED : SHELL_CONTINUE;
}

static enum ShellResult pipe_commands(char **commands, char **args, word count, Redirect *io)
{
    Stage stages[STAGES];
    char path[LINE];
    const char *text = 0;
    word i, n = 0;
    if (recovery) {
        report("Programs disabled in recovery");
        return SHELL_CONTINUE;
    }
    for (i = 0; i < count; ++i) {
        if (!i && !*io->input && (text = builtin_line(commands[i], args[i])) != 0)
            continue;
        if (!find_program(commands[i], path, &stages[n].node)) {
            report("Unknown program in pipeline");
            return SHELL_CONTINUE;
        }
        stages[n++].args = args[i];
    }
    pipeline(stages, n, io, text);
    return native_result();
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

enum ShellResult shell_dispatch(Job *job, int scripted)
{
    char path[LINE], *line = job->commands[0], *arg = job->args[0];
    Node node;
    Redirect io;
    const char *text;
    *io.input = *io.output = 0;
    io.append = job->append;
    if ((job->input && !path_for(job->input, io.input)) ||
        (job->output && !path_for(job->output, io.output))) {
        report("Invalid redirection path");
        return SHELL_CONTINUE;
    }
    if (scripted && equal(line, "exit"))
        return script_exit(arg);
    if (*io.output && editing(io.output)) {
        report(busy);
        return SHELL_CONTINUE;
    }
    if (job->count > 1)
        return pipe_commands(job->commands, job->args, job->count, &io);
    if (!*io.input && (text = builtin_line(line, arg)) != 0) {
        const char *error = write_line(text, &io);
        if (error || !equal(line, "status"))
            report(error);
    } else if (*io.input || *io.output || (equal(line, "cat") && (!*arg || equal(arg, "-")))) {
        if (recovery)
            report("Programs disabled in recovery");
        else if (find_program(line, path, &node)) {
            launch(&node, arg, &io);
            return native_result();
        } else
            report("Unknown program or unsupported redirection");
    } else if (equal(line, "sh") || equal(line, "/bin/sh")) {
        if (!*arg || !path_for(arg, path))
            report("Usage: sh script");
        else
            return run_script(path, cwd);
    } else if (equal(line, "help"))
        program_status = !help(arg);
    else if (equal(line, "desk")) {
        if (open_document) {
            program_status = 0;
            resume = 1;
            return SHELL_EXIT;
        }
        program_status = !open_desk();
    } else if (equal(line, "edit")) {
        if (recovery)
            report("Editor disabled in recovery");
        else if (open_document)
            report("Close the document first. Type desk to return.");
        else if (!*arg || !path_for(arg, path))
            report("Usage: edit path");
        else
            program_status = !edit_path(cwd, path, 0);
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
            report("Close the document first. Type desk to return.");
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
        else {
            launch(&node, arg, 0);
            return native_result();
        }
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
