/**
 * @file filter.c
 * @brief Discover registered formats and manage borrowed conversion streams.
 */
#include "file_io.h"

#include <document_filter.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @brief Report a conversion error.
 * @param[in] error Errno value.
 * @return -1.
 */
static int failed(int error) {
    errno = error;
    return -1;
}

/**
 * @brief Check whether a format implements the requested direction.
 * @param[in] filter Candidate format or null for a vacant entry.
 * @param[in] direction Import or export.
 * @return Nonzero for an available format.
 */
static int available(const struct document_filter *filter,
                     enum document_format_direction direction) {
    return filter &&
           (direction == DOCUMENT_IMPORT ? filter->probe && filter->read : filter->write != 0);
}

const struct document_filter *document_filter_at(const struct document_filter_set *filters,
                                                 enum document_format_direction direction,
                                                 uint16_t index) {
    if (!filters || !filters->formats ||
        (direction != DOCUMENT_IMPORT && direction != DOCUMENT_EXPORT))
        return 0;
    for (unsigned i = 0; i < filters->count; ++i) {
        const struct document_filter *filter = filters->formats[i];
        if (available(filter, direction)) {
            if (index == 0)
                return filter;
            --index;
        }
    }
    return 0;
}

/**
 * @brief Apply the matching reader to an open source file.
 * @param[in] filters Application's registered formats.
 * @param[in] selected Requested format, or null to identify the input.
 * @param[in] stream Borrowed input.
 * @param[out] object Format-specific destination.
 * @return Zero on success or -1 with errno set.
 */
static int read_format(const struct document_filter_set *filters,
                       const struct document_filter *selected, const struct document_stream *stream,
                       void *object) {
    for (unsigned i = 0; i < filters->count; ++i) {
        const struct document_filter *filter = filters->formats[i];
        if (!available(filter, DOCUMENT_IMPORT) || (selected && filter != selected))
            continue;
        if (lseek(stream->fd, 0, SEEK_SET) < 0)
            return -1;
        int match = filter->probe(stream->fd);
        if (match < 0)
            return -1;
        if (!match)
            continue;
        if (lseek(stream->fd, 0, SEEK_SET) < 0)
            return -1;
        return filter->read(stream, object);
    }
    return failed(ENOSYS);
}

int document_filter_import(const struct document_filter_set *filters,
                           const struct document_filter *selected, const char *path, void *object,
                           document_filter_progress progress, void *context) {
    if (!filters || !filters->formats || !path || !*path || !object)
        return failed(EINVAL);
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    struct stat info;
    int result = fstat(fd, &info);
    if (!result) {
        if (!S_ISREG(info.st_mode))
            result = failed(EINVAL);
        else {
            const struct document_stream stream = {fd, progress, context};
            result = read_format(filters, selected, &stream, object);
        }
    }
    int error = errno;
    close(fd);
    if (result < 0)
        return failed(error);
    return result;
}

/**
 * @brief Inspect a destination before starting conversion.
 * @param[in] path Final destination.
 * @param[in] current Expected open version, or -1 for a new file.
 * @param[out] mode Access bits for the replacement.
 * @return Zero on success or -1 with errno set.
 */
static int check_destination(const char *path, int current, mode_t *mode) {
    struct stat named;
    if (lstat(path, &named) < 0) {
        if (errno != ENOENT)
            return -1;
        if (current >= 0)
            return failed(EAGAIN);
        *mode = 0644;
        return 0;
    }
    if (current < 0)
        return failed(EEXIST);
    struct stat opened;
    if (fstat(current, &opened) < 0)
        return -1;
    if (opened.st_ino != named.st_ino || opened.st_dev != named.st_dev || !S_ISREG(named.st_mode))
        return failed(EAGAIN);
    *mode = named.st_mode & 0777u;
    return 0;
}

int document_filter_export(const struct document_filter_set *filters,
                           const struct document_filter *selected, const char *path,
                           const void *object, int current, document_filter_progress progress,
                           void *context) {
    if (!filters || !filters->formats || !selected || !path || !*path || !object || current < -1)
        return failed(EINVAL);
    unsigned i = 0;
    while (i < filters->count && filters->formats[i] != selected)
        ++i;
    if (i == filters->count || !available(selected, DOCUMENT_EXPORT))
        return failed(ENOSYS);
    char destination[CUPID16_PATH_MAX + 1u], temporary[CUPID16_PATH_MAX + 1u];
    mode_t mode;
    if (document_absolute_path(path, destination) < 0 ||
        check_destination(destination, current, &mode) < 0)
        return -1;
    int fd = document_temporary(destination, 'f', mode, temporary);
    if (fd < 0)
        return -1;
    const struct document_stream stream = {fd, progress, context};
    int error = selected->write(&stream, object) < 0 ? errno : 0;
    if (close(fd) < 0 && !error)
        error = errno;
    if (!error) {
        sync();
        int result = current < 0 ? rename_noreplace(temporary, destination)
                                 : rename_if_current(temporary, destination, current);
        if (result < 0)
            error = errno;
    }
    if (error) {
        unlink(temporary);
        return failed(error);
    }
    return 0;
}

int document_stream_read(const struct document_stream *stream, void *data, uint16_t bytes) {
    return document_read_exact(stream->fd, data, bytes);
}

int document_stream_write(const struct document_stream *stream, const void *data, uint16_t bytes) {
    return document_write_all(stream->fd, data, bytes);
}

int document_stream_step(const struct document_stream *stream, uint16_t done, uint16_t total) {
    return stream->progress && stream->progress(stream->context, done, total) ? failed(EINTR) : 0;
}
