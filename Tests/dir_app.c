#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define NAME "abcdefghijklmnopqrstuvwxyz1234"

static char path[CUPID16_PATH_MAX + 1u];

static int equal(const char *first, const char *second)
{
    while (*first != 0 && *first == *second) {
        ++first;
        ++second;
    }
    return *first == *second;
}

/** Verify directory streams keep independent positions and preserve long names. */
static int check_entries(void)
{
    DIR *first = opendir("../");
    DIR *second = opendir("/");
    struct dirent *entry;
    off_t next;
    unsigned found = 0;

    if (first == 0 || second == 0) {
        return 1;
    }
    entry = readdir(first);
    if (entry == 0 || !equal(entry->d_name, ".") || entry->d_ino != 1 || entry->d_offset != 0) {
        return 2;
    }
    next = telldir(first);
    entry = readdir(first);
    if (entry == 0 || !equal(entry->d_name, "..") || next != 32L || entry->d_offset != next) {
        return 3;
    }
    entry = readdir(second);
    if (entry == 0 || !equal(entry->d_name, ".") || closedir(second) != 0) {
        return 4;
    }
    seekdir(first, next);
    entry = readdir(first);
    if (entry == 0 || !equal(entry->d_name, "..")) {
        return 5;
    }
    errno = 0;
    while ((entry = readdir(first)) != 0) {
        if (equal(entry->d_name, NAME)) {
            found = entry->d_namlen == CUPID16_NAME_MAX;
        }
    }
    if (!found || errno != 0) {
        return 6;
    }
    rewinddir(first);
    entry = readdir(first);
    if (entry == 0 || !equal(entry->d_name, ".") || closedir(first) != 0) {
        return 7;
    }
    if (opendir("welcome") != 0 || errno != ENOTDIR) {
        return 8;
    }
    return 0;
}

static int check_deep_path(void)
{
    static const char expected[] = "/deep/" NAME "/" NAME "/" NAME "/" NAME "/" NAME;
    unsigned part;

    if (chdir("/deep") < 0) {
        return 1;
    }
    for (part = 0; part < 5; ++part) {
        if (chdir(NAME) < 0) {
            return 2;
        }
    }
    if (getcwd(path, sizeof expected - 1u) != 0 || errno != ERANGE ||
        getcwd(path, sizeof expected) != path || !equal(path, expected) ||
        chdir(path) < 0 || chdir("/") < 0) {
        return 3;
    }
    return 0;
}

/** Try removal while an open descriptor or another process holds the directory. */
static int check_directory_use(void)
{
    static const char name[] = "/etc/transient";
    static const char passed[] = "Directory mutations passed\n";
    int ready[2], release[2], fd, duplicate, status;
    char byte;
    pid_t child;

    if (mkdir(name, 0700) < 0 || mkdir(name, 0700) != -1 || errno != EEXIST ||
        rmdir("/etc/welcome") != -1 || errno != ENOTDIR ||
        rmdir("/") != -1 || errno != EBUSY ||
        rmdir("/etc/.") != -1 || errno != EINVAL) {
        return 51;
    }
    fd = open(name, O_RDONLY | O_DIRECTORY);
    duplicate = dup(fd);
    if (fd < 0 || duplicate < 0 || close(fd) != 0 ||
        rmdir(name) != -1 || errno != EBUSY || close(duplicate) != 0) {
        return 52;
    }
    if (pipe(ready) < 0 || pipe(release) < 0) {
        return 53;
    }
    child = fork();
    if (child == 0) {
        close(ready[0]);
        close(release[1]);
        return chdir(name) == 0 && write(ready[1], "x", 1) == 1 &&
               read(release[0], &byte, 1) == 1 && byte == 'y' ? 0 : 54;
    }
    close(ready[1]);
    close(release[0]);
    if (child < 0 || read(ready[0], &byte, 1) != 1 || rmdir(name) != -1 || errno != EBUSY ||
        write(release[1], "y", 1) != 1 ||
        waitpid(child, &status, 0) != child || status != 0 ||
        rmdir(name) < 0 || open(name, O_RDONLY) != -1 || errno != ENOENT) {
        return 55;
    }
    close(ready[0]);
    close(release[1]);
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 56;
}

int main(int argc, char **argv)
{
    static const char passed[] = "Working directories and directory streams passed\n";
    char *successor[] = {argv[0], "exec", 0};
    char byte = 'x';
    pid_t child;
    int fd, status;

    if (argc == 2) {
        if (equal(argv[1], "mutate")) {
            return check_directory_use();
        }
        return getcwd(path, sizeof path) != 0 && equal(path, "/bin") ? 17 : 18;
    }
    if (getcwd(path, 2) != path || !equal(path, "/") || chdir("etc") < 0 ||
        getcwd(&byte, 1) != 0 || errno != ERANGE || byte != 'x' ||
        chdir("welcome/..") != -1 || errno != ENOTDIR ||
        getcwd(path, sizeof path) == 0 || !equal(path, "/etc")) {
        return 21;
    }
    child = fork();
    if (child == 0) {
        if (getcwd(path, sizeof path) != 0 && equal(path, "/etc") && chdir("../bin") == 0) {
            execv("../dir-check", successor);
        }
        return 22;
    }
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 17 || getcwd(path, sizeof path) == 0 || !equal(path, "/etc")) {
        return 23;
    }
    fd = open("welcome", O_RDONLY);
    if (fd < 0 || read(fd, &byte, 1) != 1 || byte != 'W' || close(fd) < 0) {
        return 24;
    }
    status = check_entries();
    if (status != 0) {
        return 30 + status;
    }
    status = check_deep_path();
    if (status != 0) {
        return 40 + status;
    }
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 25;
}
