/**
 * @file files.c
 * @brief Page through MINIX directories and read regular files for preview.
 */
#include "files.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

/** @brief Load occupied directory entries until the next page or end of stream. */
static void load_page(struct desktop_files *files) {
    struct dirent *entry;
    uint32_t skip = files->page;
    DIR *directory = opendir(".");

    files->count = 0;
    files->more = 0;
    files->selected = 0;
    files->message = 0;
    if (!directory) {
        files->message = "Cannot read directory.";
        return;
    }
    errno = 0;
    while ((entry = readdir(directory)) != 0) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (skip) {
            --skip;
            continue;
        }
        if (files->count == DESKTOP_DIRECTORY_ROWS) {
            files->more = 1;
            break;
        }
        memcpy(files->entries[files->count++], entry->d_name, entry->d_namlen + 1u);
    }
    if (!entry && errno)
        files->message = "Cannot finish reading directory.";
    closedir(directory);
}

/** @brief Start a new listing after changing the working directory. */
static void list_directory(struct desktop_files *files) {
    files->page = 0;
    if (!getcwd(files->path, sizeof files->path))
        memcpy(files->path, ".", sizeof ".");
    load_page(files);
}

void desktop_files_begin(struct desktop_files *files, const char *path) {
    int error = chdir(path) < 0;
    list_directory(files);
    if (error)
        files->message = "Cannot open starting directory.";
}

int desktop_files_page(struct desktop_files *files, int16_t direction) {
    if (direction > 0 && files->more)
        files->page += DESKTOP_DIRECTORY_ROWS;
    else if (direction < 0 && files->page)
        files->page -= DESKTOP_DIRECTORY_ROWS;
    else
        return 0;
    load_page(files);
    return 1;
}

int desktop_files_move(struct desktop_files *files, int16_t direction) {
    if (!files->count) {
        if (!files->page)
            return 0;
        files->page = 0;
        load_page(files);
        return 1;
    }
    if (direction > 0) {
        if (files->selected + 1u < files->count) {
            ++files->selected;
        } else {
            return desktop_files_page(files, 1);
        }
    } else if (files->selected) {
        --files->selected;
    } else if (desktop_files_page(files, -1)) {
        if (files->count)
            files->selected = files->count - 1u;
    } else {
        return 0;
    }
    return 1;
}

void desktop_files_parent(struct desktop_files *files) {
    if (chdir("..") == 0)
        list_directory(files);
    else
        files->message = "Cannot open parent directory.";
}

/** @brief Read a bounded preview and replace control bytes with question marks. */
static int read_preview(struct desktop_files *files, const char *name) {
    static char input[DESKTOP_PREVIEW_BYTES];
    struct stat info;
    uint16_t length = 0, i;
    int fd = open(name, O_RDONLY);
    if (fd < 0)
        return 0;
    if (fstat(fd, &info) < 0 || !S_ISREG(info.st_mode)) {
        close(fd);
        return 0;
    }
    while (length < sizeof input) {
        ssize_t got = read(fd, input + length, sizeof input - length);
        if (got < 0) {
            close(fd);
            return 0;
        }
        if (!got)
            break;
        length += got;
    }
    close(fd);
    for (i = 0; i < length; ++i) {
        uint8_t byte = input[i];
        if (byte == '\t' || byte == '\r')
            files->preview[i] = ' ';
        else if (byte != '\n' && (byte < ' ' || byte >= 0x7f))
            files->preview[i] = '?';
        else
            files->preview[i] = byte;
    }
    memcpy(files->title, name, strlen(name) + 1u);
    files->preview_length = length;
    files->truncated = info.st_size > length;
    return 1;
}

int desktop_files_open(struct desktop_files *files) {
    struct stat info;
    const char *name;
    if (!files->count)
        return 0;
    name = files->entries[files->selected];
    if (stat(name, &info) == 0) {
        if (S_ISDIR(info.st_mode) && chdir(name) == 0) {
            list_directory(files);
            return 0;
        }
        if (S_ISREG(info.st_mode) && read_preview(files, name)) {
            files->message = 0;
            return 1;
        }
    }
    files->message = "Cannot open this entry.";
    return 0;
}
