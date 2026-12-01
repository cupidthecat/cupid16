#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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

int main(int argc, char **argv)
{
    static const char passed[] = "Working directories and directory streams passed\n";
    char *successor[] = {argv[0], "exec", 0};
    char byte = 'x';
    pid_t child;
    int fd, status;

    if (argc == 2) {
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
