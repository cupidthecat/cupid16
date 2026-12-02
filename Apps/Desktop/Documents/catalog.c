/**
 * @file catalog.c
 * @brief Resolves installed executable manifests and filename associations.
 */

#include "catalog.h"

#include <dirent.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

static const char app_directory[] = "/usr/share/apps";

/**
 * @brief Compare an ASCII filename suffix with a space-delimited extension list.
 * @param[in] name Document basename, or null to accept the application.
 * @param[in] types Extensions stored without dots.
 * @return Nonzero when the registration applies.
 */
static int accepts(const char *name, const char *types) {
    if (!name)
        return 1;
    const char *suffix = 0;
    for (const char *p = name; *p; ++p) {
        if (*p == '.')
            suffix = p;
    }
    if (!suffix || suffix == name || !suffix[1])
        return 0;
    ++suffix;
    while (*types) {
        const char *wanted = suffix;
        for (; *types && *types != ' '; ++types) {
            unsigned ch = (unsigned char)*wanted;
            if (ch >= 'A' && ch <= 'Z')
                ch += 'a' - 'A';
            if (ch != (unsigned char)*types)
                break;
            ++wanted;
        }
        if (!*wanted && (!*types || *types == ' '))
            return 1;
        while (*types && *types != ' ')
            ++types;
        while (*types == ' ')
            ++types;
    }
    return 0;
}

/**
 * @brief Read one line, removing an optional carriage return.
 * @param[in,out] cursor Start of a line, advanced past the newline.
 * @return The terminated line or null if a line is missing.
 */
static char *next_line(char **cursor) {
    char *line = *cursor;
    char *end = strchr(line, '\n');
    if (!end)
        return 0;
    *cursor = end + 1;
    if (end > line && end[-1] == '\r')
        --end;
    *end = 0;
    return line;
}

/**
 * @brief Validate one registration and check that its executable is present.
 * @param[out] app Populated registration on success.
 * @param[in] id Manifest basename in the applications directory.
 * @param[in] name Document basename to match, or null to include all types.
 * @param[out] output Executable path, or null when only the registration is needed.
 * @return Nonzero for a usable registration.
 */
static int read_app(struct document_app *app, const char *id, const char *name, char *output) {
    unsigned length = strlen(id);
    if (!length || id[0] == '.' || length >= sizeof app->id)
        return 0;
    char path[sizeof app_directory + DOCUMENT_APP_ID_BYTES];
    memcpy(path, app_directory, sizeof app_directory - 1u);
    path[sizeof app_directory - 1u] = '/';
    memcpy(path + sizeof app_directory, id, length + 1u);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    struct stat info;
    char manifest[CUPID16_PATH_MAX + 192u];
    unsigned used = 0;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 &&
        (uint32_t)info.st_size < sizeof manifest) {
        while (used < (uint32_t)info.st_size) {
            ssize_t got = read(fd, manifest + used, (uint32_t)info.st_size - used);
            if (got <= 0)
                break;
            used += got;
        }
    }
    if (close(fd) < 0 || !used || used != (uint32_t)info.st_size)
        return 0;
    manifest[used] = 0;
    if (strlen(manifest) != used)
        return 0;
    char *cursor = manifest;
    char *version = next_line(&cursor);
    char *label = next_line(&cursor);
    char *executable = next_line(&cursor);
    char *policy = next_line(&cursor);
    char *types = next_line(&cursor);
    if (!types || *cursor || strcmp(version, "1") || !*label ||
        strlen(label) >= sizeof app->label || *executable != '/' ||
        strlen(executable) > CUPID16_PATH_MAX || !accepts(name, types))
        return 0;
    if (!strcmp(policy, "reuse"))
        app->policy = DOCUMENT_REUSE_WINDOW;
    else if (!strcmp(policy, "document"))
        app->policy = DOCUMENT_NEW_WINDOW;
    else if (!name && !strcmp(policy, "window") && !strcmp(types, "-"))
        app->policy = DOCUMENT_WINDOWED_APP;
    else
        return 0;
    if (stat(executable, &info) < 0 || !S_ISREG(info.st_mode) || !(info.st_mode & 0111u))
        return 0;
    memcpy(app->id, id, length + 1u);
    memcpy(app->label, label, strlen(label) + 1u);
    app->device = info.st_dev;
    app->inode = info.st_ino;
    app->size = info.st_size;
    app->modified = info.st_mtime;
    if (output)
        memcpy(output, executable, strlen(executable) + 1u);
    return 1;
}

void document_catalog_load(struct document_catalog *catalog, const char *name) {
    catalog->count = 0;
    DIR *directory = opendir(app_directory);
    if (!directory)
        return;
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        struct document_app app;
        if (!read_app(&app, entry->d_name, name, 0))
            continue;
        unsigned pos = 0;
        while (pos < catalog->count && strcmp(catalog->apps[pos].id, app.id) < 0)
            ++pos;
        if (pos == DOCUMENT_APPS)
            continue;
        if (catalog->count < DOCUMENT_APPS)
            ++catalog->count;
        for (unsigned i = catalog->count - 1u; i > pos; --i)
            catalog->apps[i] = catalog->apps[i - 1u];
        catalog->apps[pos] = app;
    }
    closedir(directory);
}

int document_catalog_find(struct document_app *app, const char *id) {
    return read_app(app, id, 0, 0);
}

int document_app_path(const struct document_app *app, char *output) {
    struct document_app current;
    return read_app(&current, app->id, 0, output) && document_same_app(app, &current);
}

int document_same_app(const struct document_app *left, const struct document_app *right) {
    return !strcmp(left->id, right->id) && left->device == right->device &&
           left->inode == right->inode && left->size == right->size &&
           left->modified == right->modified && left->policy == right->policy &&
           !strcmp(left->label, right->label);
}
