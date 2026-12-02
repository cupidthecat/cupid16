/**
 * @file document_filter_app.c
 * @brief Verify scoped detection, cancellation and incomplete-export cleanup.
 */
#include <errno.h>
#include <fcntl.h>
#include <graphics_bmp.h>
#include <string.h>
#include <unistd.h>

/** @brief The image on which the filters operate. */
static struct graphics_sprite image;
/** @brief Existing destination bytes that a failed export must preserve. */
static const char original[] = "Existing export";

/**
 * @brief Read two bytes for a different import format.
 * @param[in] fd Borrowed input at byte zero.
 * @return One for the other signature, zero to try the next probe, or -1 on I/O failure.
 */
static int other_probe(int fd) {
    uint8_t prefix[2];
    int got = read(fd, prefix, sizeof prefix);
    return got < 0 ? -1 : got == 2 && prefix[0] == 'T' && prefix[1] == 'X';
}

/**
 * @brief Flag an unexpected call to one of the alternate filters.
 * @param[in] stream Unused.
 * @param[in] object Unused.
 * @return -1 with errno set to ENOSYS.
 */
static int other_write(const struct document_stream *stream, const void *object) {
    (void)stream;
    (void)object;
    errno = ENOSYS;
    return -1;
}

/**
 * @brief Reject data given to the stub alternate reader.
 * @param[in] stream Unused.
 * @param[in] object Unused.
 * @return -1 with errno set to ENOSYS.
 */
static int other_read(const struct document_stream *stream, void *object) {
    return other_write(stream, object);
}

/** @brief Read-only and write-only registrations exercise the picker's direction scoping. */
static const struct document_filter reader = {
    .label = "Import only", .extension = ".rx", .probe = other_probe, .read = other_read};
static const struct document_filter writer = {
    .label = "Export only", .extension = ".tx", .write = other_write};
static const struct document_filter *const formats[] = {&reader, &writer, &graphics_bmp_filter};
static const struct document_filter_set all = {formats, 3};
static const struct document_filter_set restricted = {formats, 2};

/**
 * @brief Cancel once the filter has converted a scanline.
 * @param[in,out] context Records the latest progress.
 * @param[in] done Number of completed scanlines.
 * @param[in] total Total scanlines.
 * @return Nonzero after the first scanline.
 */
static int cancel(void *context, uint16_t done, uint16_t total) {
    (void)total;
    *(uint16_t *)context = done;
    return done > 0;
}

/**
 * @brief Exercise detection and verify that an aborted import preserves the result.
 * @return Zero or a diagnostic exit code.
 */
static int verify_import(void) {
    if (document_filter_at(&all, DOCUMENT_IMPORT, 0) != &reader ||
        document_filter_at(&all, DOCUMENT_EXPORT, 0) != &writer ||
        document_filter_at(&all, DOCUMENT_IMPORT, 1) != &graphics_bmp_filter ||
        document_filter_at(&all, DOCUMENT_EXPORT, 1) != &graphics_bmp_filter ||
        document_filter_at(&all, DOCUMENT_IMPORT, 2) ||
        document_filter_at(&all, DOCUMENT_EXPORT, 2))
        return 10;
    if (document_filter_import(&restricted, 0, "/source.dat", &image, 0, 0) >= 0 || errno != ENOSYS)
        return 11;
    uint16_t step = 0;
    image.width = 1;
    image.colors[0] = 7;
    if (document_filter_import(&all, 0, "/source.dat", &image, cancel, &step) >= 0 ||
        errno != EINTR || step != 1 || image.width != 1 || image.colors[0] != 7)
        return 12;
    const uint8_t expected[9] = {4, 2, 1, 15, 1, 2, 2, 4, 15};
    static const char *const fixtures[] = {"/source.dat", "/rgb.bmp", "/index.bmp", "/rgba.bmp"};
    for (unsigned i = 0; i < sizeof fixtures / sizeof fixtures[0]; ++i)
        if (document_filter_import(&all, 0, fixtures[i], &image, 0, 0) < 0 || image.width != 3 ||
            image.height != 3 || image.kind != SPRITE_ICON || image.hot_x || image.hot_y ||
            memcmp(image.colors, expected, sizeof expected) ||
            memcmp(image.mask, "\1\1\1\1\1\1\1\1\1", sizeof expected))
            return 13 + i;
    if (document_filter_import(&all, 0, "/mono.bmp", &image, 0, 0) < 0 || image.width != 3 ||
        image.height != 2 || memcmp(image.colors, "\0\17\0\17\0\17", 6))
        return 17;
    return 0;
}

/**
 * @brief Read the published name and check its contents using a fresh file description.
 * @return Nonzero if the original bytes and length are intact.
 */
static int target_unchanged(void) {
    int fd = open("/home/keep.bmp", O_RDONLY);
    if (fd < 0)
        return 0;
    char data[sizeof original];
    int got = read(fd, data, sizeof data);
    return close(fd) == 0 && got == (int)sizeof original - 1 &&
           !memcmp(data, original, sizeof original - 1);
}

/**
 * @brief Check failed export publication and verify that the caller retains its descriptor.
 * @param[in] full Nonzero to exercise a nearly full volume.
 * @return Zero or a diagnostic exit code.
 */
static int verify_export(int full) {
    const char *path = "/home/keep.bmp";
    image.kind = SPRITE_ICON;
    image.width = image.height = 32;
    for (unsigned i = 0; i < SPRITE_PIXELS; ++i) {
        image.colors[i] = i % 16;
        image.mask[i] = 1;
    }
    if (document_filter_export(&all, &graphics_bmp_filter, path, &image, -1, 0, 0) >= 0 ||
        errno != EEXIST)
        return 21;
    if (document_filter_export(&restricted, &graphics_bmp_filter, path, &image, -1, 0, 0) >= 0 ||
        errno != ENOSYS)
        return 22;
    int current = open(path, O_RDONLY);
    if (current < 0)
        return 23;
    uint16_t step = 0;
    if (document_filter_export(&all, &graphics_bmp_filter, path, &image, current, full ? 0 : cancel,
                               &step) >= 0 ||
        errno != (full ? ENOSPC : EINTR) || (!full && step != 1) || !target_unchanged())
        return 24;
    char byte;
    if (read(current, &byte, 1) != 1 || byte != original[0] || close(current) < 0)
        return 25;
    return 0;
}

/**
 * @brief Exercise the filter SDK on ordinary or nearly full media.
 * @param[in] argc Argument count.
 * @param[in] argv Optional full-media test argument.
 * @return Zero on success or a diagnostic exit code.
 */
int main(int argc, char **argv) {
    int full = argc == 2 && !strcmp(argv[1], "full");
    int result = full ? 0 : verify_import();
    if (!result)
        result = verify_export(full);
    if (!result) {
        static const char message[] = "Document filter checks passed.\n";
        write(STDOUT_FILENO, message, sizeof message - 1u);
    }
    return result;
}
