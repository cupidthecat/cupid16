/**
 * @file fat_mount_app.c
 * @brief Exercise mounted FAT through the legacy and extended native directory interfaces.
 */
#include <dirent.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @brief Check native reads and metadata on a file in a high-cluster FAT32 directory.
 * @return Zero on success or a distinct error status for the failed check.
 */
int main(void) {
    static const char input[] = "Readable on two filesystems.\n";
    static const char file[] = "/mnt/Project Archive/Planning résumé.txt";
    static const char alias[] = "NNNNNN~1.TXT";
    static const char legacy_alias[] = "\xb3\xb3\xb3\xb3\xb3\xb3\xb3\xb3.\xb3\xb3\xb3";
    struct dirent_long record;
    struct dirent *short_record;
    struct stat info, opened, legacy;
    char name[256], buffer[19];
    DIR *root = opendir("/mnt");
    DIR *docs = root ? opendirat(root, "Project Archive") : 0;
    unsigned found = 0, found_oem = 0;
    int fd;

    if (!docs || dirlstat(docs, "Planning résumé.txt", &info) < 0 || !S_ISREG(info.st_mode) ||
        info.st_ino <= 65535ul || info.st_size != (sizeof input - 1u) * 25u || !info.st_mtime)
        return 1;
    fd = open(file, O_RDONLY);
    if (fd < 0 || fstat(fd, &opened) < 0 || opened.st_ino != info.st_ino ||
        opened.st_dev != info.st_dev || opened.st_mtime != info.st_mtime)
        return 2;
    if (lseek(fd, 510, SEEK_SET) != 510 ||
        read(fd, buffer, sizeof buffer) != (ssize_t)sizeof buffer)
        return 3;
    for (unsigned i = 0; i < sizeof buffer; ++i) {
        if (buffer[i] != input[(510u + i) % (sizeof input - 1u)])
            return 4;
    }
    if (lseek(fd, -2, SEEK_END) != info.st_size - 2 || read(fd, buffer, sizeof buffer) != 2 ||
        buffer[0] != '.' || buffer[1] != '\n' || lseek(fd, 0, SEEK_SET) != 0 ||
        read(fd, buffer, 1) != 1 || buffer[0] != 'R' || close(fd) < 0)
        return 5;
    for (unsigned i = 0; i < sizeof name - sizeof ".TXT"; ++i)
        name[i] = 'N';
    memcpy(name + sizeof name - sizeof ".TXT", ".TXT", sizeof ".TXT");
    if (dirlstat(root, name, &info) < 0 || dirlstat(root, alias, &legacy) < 0 ||
        legacy.st_ino != info.st_ino)
        return 6;
    while ((short_record = readdir(root)) != 0) {
        if (!strcmp(short_record->d_name, alias))
            found = short_record->d_ino == info.st_ino;
        if (!strcmp(short_record->d_name, legacy_alias)) {
            found_oem =
                dirlstat(root, legacy_alias, &legacy) == 0 && legacy.st_ino == short_record->d_ino;
        }
    }
    if (!found || !found_oem)
        return 7;
    rewinddir(root);
    while (readdir_long(root, &record)) {
        if (!strcmp(record.d_name, name)) {
            off_t next = telldir(root);
            if (record.d_namlen != sizeof name - 1u || record.d_ino != info.st_ino || next < 0 ||
                !readdir_long(root, &record))
                return 8;
            uint32_t following = record.d_ino;
            seekdir(root, next);
            if (!readdir_long(root, &record) || record.d_ino != following)
                return 9;
            return closedir(docs) < 0 || closedir(root) < 0 ? 10 : 0;
        }
    }
    return 11;
}
