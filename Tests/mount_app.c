/**
 * @file mount_app.c
 * @brief Check the mounted-volume ABI through a native program on the external disk.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/**
 * @brief Verify stat identity, directory anchors and file descriptions across volumes.
 * @return Zero on success or a distinct nonzero status for a failed check.
 */
int main(void) {
    static const char file[] = "/mnt/media/tree/note";
    static const char target[] = "/mnt/media";
    struct stat sys, external, info;
    DIR *top, *tree;
    char bytes[8];
    int descriptor, status;
    pid_t child;

    if (stat("/mnt", &sys) || stat(file, &external) || sys.st_dev == external.st_dev ||
        !S_ISREG(external.st_mode))
        return 1;
    top = opendir(target);
    tree = top ? opendirat(top, "tree") : 0;
    if (!tree || dirlstat(tree, "note", &info) || info.st_dev != external.st_dev ||
        info.st_ino != external.st_ino)
        return 2;
    if (dirlstat(top, "..", &info) || info.st_dev != sys.st_dev || info.st_ino != sys.st_ino)
        return 3;
    descriptor = open(file, O_RDONLY);
    if (descriptor < 0 || fstat(descriptor, &info) || info.st_dev != external.st_dev ||
        info.st_ino != external.st_ino || read(descriptor, bytes, 4) != 4 || bytes[0] != 'F' ||
        lseek(descriptor, -2, SEEK_CUR) != 2 || read(descriptor, bytes, 1) != 1 || bytes[0] != 'o')
        return 4;
    if (chdir(target) || umount(target) != -1 || errno != EBUSY)
        return 5;
    child = fork();
    if (!child) {
        if (stat("tree/note", &info) || info.st_ino != external.st_ino ||
            info.st_dev != external.st_dev)
            _exit(1);
        _exit(0);
    }
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status))
        return 6;
    if (chdir("/") || closedir(top) || closedir(tree) || close(descriptor))
        return 7;
    if (rename("/mnt/media/tree/note", "/tmp/moved") != -1 || errno != EXDEV ||
        link("/mnt/media/tree/note", "/tmp/linked") != -1 || errno != EXDEV)
        return 8;
    return 0;
}
