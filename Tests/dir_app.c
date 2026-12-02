/**
 * @file dir_app.c
 * @brief Exercises directory traversal, metadata and working directories in the
 * guest.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>

/**
 * @brief Full-length directory component used to test pathname limits.
 */
#define NAME "abcdefghijklmnopqrstuvwxyz1234"

/**
 * @brief Scratch space for a pathname at the native length limit.
 */
static char path[CUPID16_PATH_MAX + 1u];

/**
 * @brief Compare two null-terminated path strings.
 *
 * @param[in] first First string.
 * @param[in] second Second string.
 * @return Nonzero when their bytes match.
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
 * @brief Verify directory streams keep independent positions and preserve long
 * names.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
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

/**
 * @brief Use a stream as the base of lookup while the process remains in /etc.
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_directory_anchor(void) {
    struct stat info, opened;
    DIR *root = opendir("/");
    if (!root)
        return 110;
    DIR *etc = opendirat(root, "etc");
    if (!etc || fstat(dirfd(etc), &opened) || dirlstat(root, "etc", &info) ||
        !S_ISDIR(info.st_mode) || info.st_ino != opened.st_ino)
        return 111;
    if (dirlstat(root, "welcome-link", &info) || !S_ISLNK(info.st_mode) ||
        dirlstat(etc, "welcome", &info) || !S_ISREG(info.st_mode) ||
        dirlstat(etc, "welcome", 0) != -1 || errno != EFAULT)
        return 112;
    if (opendirat(etc, "welcome") || errno != ENOTDIR || closedir(etc) || closedir(root) ||
        !getcwd(path, sizeof path) || !equal(path, "/etc"))
        return 113;
    return 0;
}

/**
 * @brief Check getcwd across nested directories with long names.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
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

/**
 * @brief Checks file metadata, near result bounds, and virtual descriptors.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_metadata(void)
{
    struct stat file, descriptor;
    int fd, stream[2];

    _Static_assert(sizeof(struct stat) == 32, "Wrong stat size");
    _Static_assert(offsetof(struct stat, st_ino) == 2, "Wrong inode offset");
    _Static_assert(offsetof(struct stat, st_size) == 16, "Wrong file size offset");
    if (stat("welcome", &file) < 0 || file.st_ino != 3 || file.st_dev == 0 ||
        file.st_mode != (S_IFREG | 0644) || file.st_uid != 0x32ab || file.st_gid != 57 ||
        file.st_nlink != 1 || file.st_rdev != 0 || file.st_size != 36 ||
        file.st_mtime != 0x65432100UL || file.st_atime != file.st_mtime ||
        file.st_ctime != file.st_mtime) {
        return 57;
    }
    fd = open("welcome", O_RDONLY);
    if (fd < 0 || fstat(fd, &descriptor) < 0 || descriptor.st_dev != file.st_dev ||
        descriptor.st_ino != file.st_ino || descriptor.st_size != file.st_size ||
        close(fd) != 0 || fstat(fd, &descriptor) != -1 || errno != EBADF) {
        return 58;
    }
    if (lstat(".", &file) < 0 || !S_ISDIR(file.st_mode) || file.st_ino != 2 ||
        stat("sparse", &file) < 0 || file.st_size != 531462L ||
        stat("absent", &file) != -1 || errno != ENOENT || file.st_size != 531462L ||
        stat("welcome/", &file) != -1 || errno != ENOTDIR ||
        stat("welcome", (struct stat *)0xffffu) != -1 || errno != EFAULT) {
        return 59;
    }
    if (lstat("../welcome-link", &file) < 0 || !S_ISLNK(file.st_mode) || file.st_size != 12 ||
        stat("../welcome-link", &file) != 0 || !S_ISREG(file.st_mode) || file.st_ino != 3) {
        return 61;
    }
    if (fstat(STDIN_FILENO, &file) < 0 || !S_ISCHR(file.st_mode) ||
        fstat(STDOUT_FILENO, &descriptor) < 0 || file.st_ino != descriptor.st_ino ||
        pipe(stream) < 0 || fstat(stream[0], &file) < 0 || !S_ISFIFO(file.st_mode) ||
        fstat(stream[1], &descriptor) < 0 || file.st_ino != descriptor.st_ino ||
        close(stream[0]) != 0 || close(stream[1]) != 0) {
        return 60;
    }
    return 0;
}

/**
 * @brief Try removal while an open descriptor or another process holds the
 * directory.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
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

/**
 * @brief Verify unlink across duplicate and inherited descriptors.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_unlink(void) {
    static const char name[] = "unlink-probe";
    static const char passed[] = "Native unlink passed\n";
    struct stat old, current;
    int gate[2], original, duplicate, replacement, status;
    char byte;
    pid_t child;

    if (chdir("/etc") != 0 || unlink(".") != -1 || errno != EISDIR || unlink("welcome/") != -1 ||
        errno != ENOTDIR || unlink("missing") != -1 || errno != ENOENT ||
        unlink((const char *)0xffffu) != -1 || errno != EFAULT || unlink("/welcome-link") != 0 ||
        lstat("/welcome-link", &current) != -1 || errno != ENOENT ||
        stat("welcome", &current) != 0) {
        return 65;
    }
    original = open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (original < 0 || write(original, "ab", 2) != 2 || fstat(original, &old) != 0 ||
        old.st_nlink != 1 || (duplicate = dup(original)) < 0 || pipe(gate) != 0) {
        return 66;
    }
    child = fork();
    if (child == 0) {
        close(gate[1]);
        if (read(gate[0], &byte, 1) != 1 || byte != 'x' || fstat(duplicate, &current) != 0 ||
            current.st_ino != old.st_ino || current.st_nlink != 0 ||
            lseek(duplicate, 0, SEEK_SET) != 0 || read(original, &byte, 1) != 1 || byte != 'a' ||
            read(duplicate, &byte, 1) != 1 || byte != 'b') {
            return 67;
        }
        return 0;
    }
    close(gate[0]);
    if (child < 0 || unlink(name) != 0 || stat(name, &current) != -1 || errno != ENOENT ||
        close(original) != 0 || close(duplicate) != 0) {
        return 68;
    }
    replacement = open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (replacement < 0 || fstat(replacement, &current) != 0 || current.st_ino == old.st_ino ||
        write(replacement, "new", 3) != 3 || write(gate[1], "x", 1) != 1 || close(gate[1]) != 0 ||
        waitpid(child, &status, 0) != child || status != 0 ||
        lseek(replacement, 0, SEEK_SET) != 0 || read(replacement, &byte, 1) != 1 || byte != 'n' ||
        close(replacement) != 0) {
        return 69;
    }
    original = open("unlink-reclaimed", O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (original < 0 || fstat(original, &current) != 0 || current.st_ino != old.st_ino ||
        close(original) != 0 || unlink("unlink-reclaimed") != 0 || unlink(name) != 0) {
        return 70;
    }
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 71;
}

/**
 * @brief Check native hard-link arguments, metadata and shared writes.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_link(void) {
    static const char passed[] = "Native hard links passed\n";
    struct stat original, alias;
    int fd, writer;
    char byte;

    if (chdir("/etc") != 0 || link("missing", "hard-link") != -1 || errno != ENOENT ||
        link(".", "hard-link") != -1 || errno != EPERM || link("welcome", "welcome") != -1 ||
        errno != EEXIST || link((const char *)0xffffu, "hard-link") != -1 || errno != EFAULT ||
        link("welcome", (const char *)0xffffu) != -1 || errno != EFAULT) {
        return 81;
    }
    if (link("../welcome-link", "from-symbolic-link") != 0 || stat("welcome", &original) != 0 ||
        stat("from-symbolic-link", &alias) != 0 || original.st_ino != alias.st_ino ||
        alias.st_nlink != 2 || unlink("from-symbolic-link") != 0) {
        return 82;
    }
    fd = open("hard-original", O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0 || write(fd, "a", 1) != 1 || link("hard-original", "./hard-link") != 0 ||
        fstat(fd, &original) != 0 || original.st_nlink != 2 || stat("hard-link", &alias) != 0 ||
        alias.st_ino != original.st_ino || alias.st_nlink != 2 ||
        alias.st_mode != original.st_mode) {
        return 83;
    }
    writer = open("hard-link", O_WRONLY | O_APPEND);
    if (writer < 0 || write(writer, "b", 1) != 1 || close(writer) != 0 || read(fd, &byte, 1) != 1 ||
        byte != 'b' || unlink("hard-original") != 0 || fstat(fd, &original) != 0 ||
        original.st_nlink != 1 || close(fd) != 0 || stat("hard-link", &alias) != 0 ||
        alias.st_size != 2) {
        return 84;
    }
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 85;
}

/**
 * @brief Verify native symbolic-link calls, loop errors and buffer bounds.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_symlink(void) {
    static const char passed[] = "Native symbolic links passed\n";
    struct stat link_info, file_info;
    char text[12];
    int fd;

    if (chdir("/etc") != 0 || symlink("welcome", "relative") != 0 ||
        symlink("empty", "relative") != -1 || errno != EEXIST ||
        symlink("welcome", (const char *)0xffffu) != -1 || errno != EFAULT ||
        symlink((const char *)0xffffu, "extra") != -1 || errno != EFAULT) {
        return 90;
    }
    text[3] = 'x';
    text[7] = 'x';
    if (readlink("relative", text, 3) != 3 || text[0] != 'w' || text[2] != 'l' || text[3] != 'x' ||
        readlink("relative", text, sizeof text) != 7 || text[6] != 'e' || text[7] != 'x' ||
        readlink("relative", text, 0) != -1 || errno != EINVAL ||
        readlink("welcome", text, sizeof text) != -1 || errno != EINVAL ||
        readlink("relative", (char *)0xffffu, 1) != -1 || errno != EFAULT) {
        return 91;
    }
    if (lstat("relative", &link_info) != 0 || !S_ISLNK(link_info.st_mode) ||
        link_info.st_size != 7 || stat("relative", &file_info) != 0 ||
        !S_ISREG(file_info.st_mode) || file_info.st_ino == link_info.st_ino ||
        stat("relative/", &file_info) != -1 || errno != ENOTDIR) {
        return 92;
    }
    fd = open("relative", O_RDONLY);
    if (fd < 0 || read(fd, text, 1) != 1 || text[0] != 'W' || close(fd) != 0 ||
        unlink("relative") != 0 || stat("welcome", &file_info) != 0 ||
        symlink("absent-file", "dangling") != 0 ||
        open("dangling", O_WRONLY | O_CREAT | O_EXCL, 0600) != -1 || errno != EEXIST) {
        return 93;
    }
    fd = open("dangling", O_RDWR | O_CREAT, 0600);
    if (fd < 0 || write(fd, "made", 4) != 4 || close(fd) != 0 || unlink("dangling") != 0 ||
        stat("absent-file", &file_info) != 0 || file_info.st_size != 4 ||
        symlink("loop", "loop") != 0 || stat("loop", &file_info) != -1 || errno != ELOOP ||
        lstat("loop", &link_info) != 0 || !S_ISLNK(link_info.st_mode) || unlink("loop") != 0) {
        return 94;
    }
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 95;
}

/**
 * @brief Check the timestamp syscall, the live inode and namespace changes.
 *
 * @return Zero on success, or the first failed check.
 */
static int check_time(void) {
    struct utimbuf explicit = {123, 456};
    struct stat info;
    int fd = open("/clock-file", O_CREAT | O_RDWR, 0600);
    if (fd < 0 || fstat(fd, &info) || info.st_mtime < 951827640L ||
        symlink("/clock-file", "/clock-link") || utime("/clock-link", &explicit) ||
        fstat(fd, &info) || info.st_mtime != 456 || info.st_atime != 456)
        return 71;
    if (utime("/clock-file", (void *)(uintptr_t)0xffff) != -1 || errno != EFAULT ||
        utime((void *)(uintptr_t)0xffff, &explicit) != -1 || errno != EFAULT ||
        write(fd, "x", 1) != 1 || fstat(fd, &info) || info.st_mtime < 951827640L || close(fd) ||
        utime("/", &explicit) || rename("/clock-file", "/clock-moved") || stat("/", &info) ||
        info.st_mtime < 951827640L)
        return 72;
    if (utime("/clock-moved", 0) || utime("/clock-moved", &explicit))
        return 73;
    return 0;
}

/**
 * @brief Verify the native rename call, descriptor identity, and moved cwd.
 *
 * @return Zero on success, or a code identifying the failed check.
 */
static int check_rename(void) {
    static const char passed[] = "Native rename passed\n";
    struct stat original, target;
    int first, second;
    char byte;

    if (chdir("/etc") != 0 || rename("missing", "target") != -1 || errno != ENOENT ||
        rename((const char *)0xffffu, "target") != -1 || errno != EFAULT ||
        rename("welcome", (const char *)0xffffu) != -1 || errno != EFAULT) {
        return 101;
    }
    first = open("move-one", O_RDWR | O_CREAT | O_EXCL, 0600);
    second = open("move-two", O_RDWR | O_CREAT | O_EXCL, 0600);
    if (first < 0 || second < 0 || write(first, "a", 1) != 1 || write(second, "b", 1) != 1 ||
        fstat(first, &original) != 0 || rename("move-one", "move-two") != 0 ||
        stat("move-one", &target) != -1 || errno != ENOENT || stat("move-two", &target) != 0 ||
        target.st_ino != original.st_ino || fstat(second, &target) != 0 || target.st_nlink != 0 ||
        lseek(second, 0, SEEK_SET) != 0 || read(second, &byte, 1) != 1 || byte != 'b' ||
        close(first) != 0 || close(second) != 0) {
        return 102;
    }
    if (mkdir("/etc/tree", 0755) != 0 || mkdir("/etc/tree/child", 0755) != 0 ||
        mkdir("/holder", 0755) != 0 || chdir("/etc/tree/child") != 0 ||
        rename("/etc/tree", "cycle") != -1 || errno != EINVAL ||
        rename("/etc/tree", "/holder/tree") != 0 || getcwd(path, sizeof path) == 0 ||
        !equal(path, "/holder/tree/child")) {
        return 103;
    }
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 104;
}

/**
 * @brief Exercise directory operations across fork and program replacement.
 *
 * @param[in] argc Startup argument count.
 * @param[in] argv Startup vector selecting the probe.
 * @return Exit status for the selected probe.
 */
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
        if (equal(argv[1], "link")) {
            return check_link();
        }
        if (equal(argv[1], "symlink")) {
            return check_symlink();
        }
        if (equal(argv[1], "clock"))
            return check_time();
        if (equal(argv[1], "saved-time")) {
            struct stat info;
            return stat("/clock-moved", &info) || info.st_mtime != 456 ||
                   utime("/clock-moved", 0) != -1 || errno != EROFS;
        }
        if (equal(argv[1], "rename")) {
            return check_rename();
        }
        if (equal(argv[1], "unlink")) {
            return check_unlink();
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
    status = check_directory_anchor();
    if (status != 0) {
        return status;
    }
    status = check_metadata();
    if (status != 0) {
        return status;
    }
    status = check_deep_path();
    if (status != 0) {
        return 40 + status;
    }
    return write(STDOUT_FILENO, passed, sizeof passed - 1u) == sizeof passed - 1u ? 0 : 25;
}
