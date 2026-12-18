/** @file Mount the startup disk and run the console or desktop. */
#include "heap.h"

static char cwd[LINE] = "/";
static word conventional;
static int recovery;
static const char *open_document;
static int resume;

static void number(dword n)
{
    static const dword places[] = {1000000000UL, 100000000UL, 10000000UL, 1000000UL, 100000UL,
                                   10000UL,      1000UL,      100UL,      10UL,      1UL};
    word i, digit, started = 0;
    for (i = 0; i < 10; ++i) {
        digit = 0;
        while (n >= places[i]) {
            n -= places[i];
            ++digit;
        }
        if (started || digit || i == 9) {
            putch('0' + digit);
            started = 1;
        }
    }
}

static void memory(void)
{
    dword free_bytes, largest;
    heap_stats(&free_bytes, &largest);
    number(conventional);
    print(" KiB conventional, ");
    number(free_bytes);
    print(" bytes free, ");
    number(largest);
    print(" largest block\n");
}

static int readline(char *line)
{
    word n = 0, c;
    int overflow = 0;
    for (;;) {
        c = key() & 255;
        if (c == 3 || c == 27) {
            print("^C\n");
            return 0;
        }
        if (c == 13) {
            print("\n");
            line[n] = 0;
            if (overflow)
                print("Line too long\n");
            return !overflow;
        }
        if (overflow)
            continue;
        if (c == 8 && n) {
            print("\b \b");
            --n;
        } else if (c >= 32 && c < 127) {
            if (n + 1 >= LINE)
                overflow = 1;
            else {
                line[n++] = c;
                putch(c);
            }
        }
    }
}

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

static void list(Node *node)
{
    Entry entries[16];
    word i;
    if (node->type != DIR_NODE || !read_block(node, 0, entries)) {
        print("Cannot read directory\n");
        return;
    }
    for (i = 0; i < 16; ++i) {
        if (entries[i].ino && !entries[i].name[NAME_SIZE - 1]) {
            print(entries[i].name);
            print("\n");
        }
    }
}

static void cat(Node *node)
{
    byte buf[SECTOR];
    dword left = node->size;
    word i = 0, j, sum = 0;
    while (left) {
        word n = left > SECTOR ? SECTOR : (word)left;
        if (!read_block(node, i++, buf)) {
            print("File read error\n");
            return;
        }
        sum = checksum(sum, buf, n);
        for (j = 0; j < n; ++j) {
            if (buf[j] == '\n')
                putch('\r');
            putch(buf[j]);
        }
        left -= n;
    }
    if (sum != node->sum)
        print("File checksum error\n");
}

static void redirect(char *arg, int copy_file)
{
    char path[LINE], *target = arg, *end;
    Node source;
    while (*target && *target != (copy_file ? ' ' : '>'))
        ++target;
    if (!*target) {
        if (copy_file)
            print("Usage: cp source destination\n");
        else {
            print(arg);
            print("\n");
        }
        return;
    }
    end = target++;
    while (end > arg && end[-1] == ' ')
        --end;
    *end = 0;
    while (*target == ' ')
        ++target;
    if (copy_file &&
        (!path_for(arg, path) || !lookup(path, &source) || source.type != FILE_NODE)) {
        print("Cannot read source\n");
        return;
    }
    if (!*target || *target == '>' || !path_for(target, path))
        print("Invalid destination\n");
    else if (open_document && equal(path, open_document))
        print("File open in editor. Type desk to return.\n");
    else
        save(path, copy_file ? &source : 0, arg);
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

static void command(char *line)
{
    char path[LINE], *arg;
    Node node;
    while (*line == ' ')
        ++line;
    if (!*line)
        return;
    for (arg = line; *arg && *arg != ' '; ++arg)
        ;
    if (*arg)
        *arg++ = 0;
    while (*arg == ' ')
        ++arg;
    if (equal(line, "help"))
        print("help mem pwd cd ls cat cp echo edit fsck desk reboot\n");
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
            edit_path(cwd, path);
    } else if (equal(line, "mem"))
        memory();
    else if (equal(line, "fsck"))
        print(fsck() ? "cupid-fs clean\n" : "Check failed or journal pending\n");
    else if (equal(line, "cp") || equal(line, "echo"))
        redirect(arg, equal(line, "cp"));
    else if (equal(line, "pwd")) {
        print(cwd);
        print("\n");
    } else if (equal(line, "reboot")) {
        if (open_document)
            print("Close the document first. Type desk to return.\n");
        else
            reboot();
    } else if (equal(line, "ls") || equal(line, "cd") || equal(line, "cat")) {
        if (!*arg && equal(line, "cd"))
            arg = "/home/me";
        if (!path_for(arg, path) || !lookup(path, &node))
            print("Path not found\n");
        else if (equal(line, "ls"))
            list(&node);
        else if (equal(line, "cd")) {
            if (node.type == DIR_NODE)
                copy(cwd, path);
            else
                print("Not a directory\n");
        } else if (node.type == FILE_NODE)
            cat(&node);
        else
            print("Is a directory\n");
    } else
        print("Unknown command\n");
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
    memory();
    if (!recovery)
        startup();
    for (;;) {
        print("cupid-sh$ ");
        if (readline(line))
            command(line);
    }
}
