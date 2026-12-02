/**
 * @file editor.c
 * @brief Loads text documents and saves replacements for the desktop editor.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/document.h>
#include <sys/stat.h>
#include <unistd.h>

_Static_assert(sizeof(struct document_request) == 24, "Document request layout");
_Static_assert(sizeof(struct document_reply) == 24, "Document reply layout");

static char path[CUPID16_PATH_MAX + 1u];
static char content[DOCUMENT_CONTENT_BYTES];
static char disk_bytes[DOCUMENT_CONTENT_BYTES * 2u];

#ifndef DOCUMENT_HEX
/** @brief Line endings that can be round-tripped by the editor. */
enum text_ending { TEXT_LF, TEXT_CRLF, TEXT_UNSUPPORTED };
#endif

/**
 * @brief Read a complete protocol segment.
 * @param[in] fd Open input descriptor.
 * @param[out] target Buffer with room for length bytes.
 * @param[in] length Number of bytes expected.
 * @return One for a complete segment, zero at EOF, or minus one on error.
 */
static int read_exact(int fd, void *target, unsigned length) {
    char *bytes = target;
    unsigned offset = 0;
    while (offset < length) {
        ssize_t got = read(fd, bytes + offset, length - offset);
        if (got <= 0)
            return !offset && !got ? 0 : -1;
        offset += got;
    }
    return 1;
}

/**
 * @brief Write a complete protocol segment or file buffer.
 * @param[in] fd Open output descriptor.
 * @param[in] source Buffer holding length bytes.
 * @param[in] length Number of bytes to transfer.
 * @return Nonzero after the whole buffer was accepted.
 */
static int write_all(int fd, const void *source, unsigned length) {
    const char *bytes = source;
    while (length) {
        ssize_t wrote = write(fd, bytes, length);
        if (wrote <= 0)
            return 0;
        bytes += wrote;
        length -= wrote;
    }
    return 1;
}

#ifndef DOCUMENT_HEX
/**
 * @brief Identify DOS or Unix text that can be saved without changing its encoding.
 * @param[in] bytes File data.
 * @param[in] length Number of bytes to examine.
 * @return Detected line endings or TEXT_UNSUPPORTED for mixed or binary data.
 */
static enum text_ending text_type(const char *bytes, unsigned length) {
    unsigned dos = 0, lf = 0;
    for (unsigned i = 0; i < length; ++i) {
        unsigned byte = (unsigned char)bytes[i];
        if (byte == '\r' && i + 1u < length && bytes[i + 1u] == '\n') {
            dos = 1;
            ++i;
        } else if (byte == '\n') {
            lf = 1;
        } else if (byte != '\t' && (byte < 32u || byte > 126u)) {
            return TEXT_UNSUPPORTED;
        }
    }
    return dos ? (lf ? TEXT_UNSUPPORTED : TEXT_CRLF) : TEXT_LF;
}
#endif

/**
 * @brief Check that the open file still represents the supplied identity.
 * @param[in] request Open or save request from the desktop.
 * @param[in] info Current file metadata.
 * @return Nonzero for the same regular file.
 */
static int same_file(const struct document_request *request, const struct stat *info) {
    return S_ISREG(info->st_mode) && request->device == info->st_dev &&
           request->inode == info->st_ino;
}

/**
 * @brief Record the identity needed for a later save.
 * @param[out] reply Reply associated with the document.
 * @param[in] info Open file or replacement metadata.
 */
static void describe(struct document_reply *reply, const struct stat *info) {
    reply->device = info->st_dev;
    reply->inode = info->st_ino;
    reply->size = info->st_size;
    reply->modified = info->st_mtime;
}

/**
 * @brief Read a bounded file snapshot into disk_bytes and check its identity.
 * @param[in] request Request naming the selected regular file.
 * @param[out] info Metadata from the open descriptor.
 * @param[out] length Number of bytes loaded, up to capacity.
 * @param[in] capacity Maximum bytes to load.
 * @return Protocol status for the open and read.
 */
static enum document_status load_file(const struct document_request *request, struct stat *info,
                                      unsigned *length, unsigned capacity) {
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return errno == ENOENT ? DOCUMENT_MISSING : DOCUMENT_IO;
    enum document_status status = DOCUMENT_IO;
    if (fstat(fd, info) == 0) {
        if (!same_file(request, info)) {
            status = DOCUMENT_CHANGED;
        } else {
            *length = (uint32_t)info->st_size > capacity ? capacity : (unsigned)info->st_size;
            if (read_exact(fd, disk_bytes, *length) == 1)
                status = DOCUMENT_OK;
        }
    }
    if (close(fd) < 0 && status == DOCUMENT_OK)
        status = DOCUMENT_IO;
    return status;
}

#ifdef DOCUMENT_HEX
/** @brief Return the printable digit at the low four bits of a value. */
static char digit(unsigned value) {
    return "0123456789ABCDEF"[value & 15u];
}

/**
 * @brief Format up to 512 bytes as hexadecimal rows.
 * @param[in] length Number of file bytes in disk_bytes.
 * @return Number of display bytes in content.
 */
static unsigned format_hex(unsigned length) {
    unsigned out = 0;
    for (unsigned i = 0; i < length; ++i) {
        if (!(i % 16u)) {
            content[out++] = digit(i >> 12);
            content[out++] = digit(i >> 8);
            content[out++] = digit(i >> 4);
            content[out++] = digit(i);
            content[out++] = ':';
        }
        unsigned value = (unsigned char)disk_bytes[i];
        content[out++] = ' ';
        content[out++] = digit(value >> 4);
        content[out++] = digit(value);
        if (i % 16u == 15u || i + 1u == length)
            content[out++] = '\n';
    }
    return out;
}
#endif

/**
 * @brief Open and format the requested file for the desktop window.
 * @param[in] request Selected path and identity.
 * @param[out] reply Result and rendered content length.
 * @return Protocol status for this open.
 */
static enum document_status open_document(const struct document_request *request,
                                          struct document_reply *reply) {
    struct stat info;
    unsigned length;
#ifdef DOCUMENT_HEX
    unsigned capacity = 512;
#else
    unsigned capacity = sizeof disk_bytes;
#endif
    enum document_status status = load_file(request, &info, &length, capacity);
    if (status != DOCUMENT_OK)
        return status;
    describe(reply, &info);
    if ((uint32_t)info.st_size > length)
        reply->flags = DOCUMENT_TRUNCATED;
#ifdef DOCUMENT_HEX
    reply->data_bytes = format_hex(length);
#else
    enum text_ending ending = text_type(disk_bytes, length);
    for (unsigned i = 0; i < length; ++i) {
        uint8_t byte = disk_bytes[i];
        if (byte == '\r' && i + 1u < length && disk_bytes[i + 1u] == '\n')
            continue;
        if (reply->data_bytes == sizeof content) {
            reply->flags = DOCUMENT_TRUNCATED;
            break;
        }
        if (byte != '\t' && byte != '\n' && (byte < 32u || byte > 126u))
            byte = '?';
        content[reply->data_bytes++] = byte;
    }
    struct stat entry;
    if (!reply->flags && ending != TEXT_UNSUPPORTED && info.st_nlink == 1 &&
        lstat(path, &entry) == 0 && same_file(request, &entry))
        reply->flags = DOCUMENT_EDITABLE;
#endif
    return DOCUMENT_OK;
}

#ifndef DOCUMENT_HEX
/**
 * @brief Reserve a staging file alongside the original document.
 * @param[out] staged Absolute path of the reserved name.
 * @param[in] mode Replacement access permissions.
 * @return Open descriptor, or minus one with errno set.
 */
static int stage_file(char *staged, mode_t mode) {
    unsigned prefix = 0;
    for (unsigned i = 0; path[i]; ++i) {
        if (path[i] == '/')
            prefix = i + 1u;
    }
    if (prefix + sizeof ".edit-00" > sizeof path) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(staged, path, prefix);
    memcpy(staged + prefix, ".edit-00", sizeof ".edit-00");
    for (unsigned slot = 0; slot < 32u; ++slot) {
        staged[prefix + 6] = '0' + slot / 10u;
        staged[prefix + 7] = '0' + slot % 10u;
        int fd = open(staged, O_WRONLY | O_CREAT | O_EXCL, mode & 0777u);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    return -1;
}
#endif

/**
 * @brief Publish a complete replacement after checking the open file again.
 * @param[in] request Snapshot to replace and length of the edited data.
 * @param[out] reply Identity of the saved document.
 * @return Protocol status for the save attempt.
 */
static enum document_status save_document(const struct document_request *request,
                                          struct document_reply *reply) {
#ifdef DOCUMENT_HEX
    (void)request;
    (void)reply;
    return DOCUMENT_REFUSED;
#else
    struct stat original, current, replacement;
    unsigned length;
    enum document_status status = load_file(request, &original, &length, sizeof disk_bytes);
    if (status != DOCUMENT_OK)
        return status;
    if ((uint32_t)original.st_size != request->size ||
        (uint32_t)original.st_mtime != request->modified)
        return DOCUMENT_CHANGED;
    enum text_ending ending = text_type(disk_bytes, length);
    if ((uint32_t)original.st_size > length || original.st_nlink != 1 ||
        ending == TEXT_UNSUPPORTED || text_type(content, request->data_bytes) != TEXT_LF)
        return DOCUMENT_REFUSED;

    length = 0;
    for (unsigned i = 0; i < request->data_bytes; ++i) {
        if (content[i] == '\n' && ending == TEXT_CRLF)
            disk_bytes[length++] = '\r';
        disk_bytes[length++] = content[i];
    }
    char staged[CUPID16_PATH_MAX + 1u];
    int fd = stage_file(staged, original.st_mode);
    if (fd < 0)
        return errno == EROFS ? DOCUMENT_READ_ONLY : DOCUMENT_IO;
    int written = write_all(fd, disk_bytes, length) && fstat(fd, &replacement) == 0;
    if (close(fd) < 0 || !written) {
        status = DOCUMENT_IO;
    } else if (lstat(path, &current) < 0 || !same_file(request, &current) ||
               current.st_size != original.st_size || current.st_mtime != original.st_mtime ||
               current.st_mode != original.st_mode || current.st_nlink != original.st_nlink) {
        status = DOCUMENT_CHANGED;
    } else if (rename(staged, path) == 0) {
        describe(reply, &replacement);
        reply->flags = DOCUMENT_EDITABLE;
        return DOCUMENT_OK;
    } else {
        status = errno == EROFS ? DOCUMENT_READ_ONLY : DOCUMENT_IO;
    }
    unlink(staged);
    return status;
#endif
}

/**
 * @brief Handle open, show and save messages until the desktop disconnects.
 * @return Zero on orderly closure or nonzero when the connection breaks.
 */
int main(void) {
    struct document_request request;
    int got;
    while ((got = read_exact(STDIN_FILENO, &request, sizeof request)) > 0) {
        struct document_reply reply = {.version = DOCUMENT_PROTOCOL};
        if (request.version != DOCUMENT_PROTOCOL || request.reserved ||
            request.path_bytes > sizeof path || request.data_bytes > sizeof content ||
            read_exact(STDIN_FILENO, path, request.path_bytes) != 1 ||
            read_exact(STDIN_FILENO, content, request.data_bytes) != 1)
            return 1;
        if (request.operation == DOCUMENT_SHOW && !request.path_bytes && !request.data_bytes) {
            reply.status = DOCUMENT_OK;
        } else if (request.path_bytes < 2 || path[0] != '/' || path[request.path_bytes - 1u] ||
                   strlen(path) + 1u != request.path_bytes) {
            reply.status = DOCUMENT_REFUSED;
        } else if (request.operation == DOCUMENT_OPEN && !request.data_bytes) {
            reply.status = open_document(&request, &reply);
        } else if (request.operation == DOCUMENT_SAVE) {
            reply.status = save_document(&request, &reply);
        } else {
            reply.status = DOCUMENT_REFUSED;
        }
        if (!write_all(STDOUT_FILENO, &reply, sizeof reply) ||
            !write_all(STDOUT_FILENO, content, reply.data_bytes))
            return 1;
    }
    return got < 0;
}
