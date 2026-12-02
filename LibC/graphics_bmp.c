/**
 * @file graphics_bmp.c
 * @brief Stream uncompressed BMP scanlines between RGB and the 16-color sprite palette.
 */
#include <errno.h>
#include <graphics_bmp.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_HEADER 14u ///< Bytes before the device-independent bitmap header.
#define INFO_HEADER 40u ///< Length of BITMAPINFOHEADER.

/** @brief RGB values of the 16 native palette indices in BMP byte order. */
static const uint8_t palette[16][3] = {
    {0, 0, 0},     {170, 0, 0},     {0, 170, 0},    {170, 170, 0},   {0, 0, 170},   {170, 0, 170},
    {0, 85, 170},  {170, 170, 170}, {85, 85, 85},   {255, 85, 85},   {85, 255, 85}, {255, 255, 85},
    {85, 85, 255}, {255, 85, 255},  {85, 255, 255}, {255, 255, 255},
};

/** @brief Geometry and byte offsets validated before reading any pixels. */
struct bitmap {
    unsigned width;     ///< Pixels per row.
    unsigned height;    ///< Number of scanlines.
    unsigned bits;      ///< File bits per pixel.
    unsigned stride;    ///< File bytes per scanline with four-byte padding.
    unsigned colors;    ///< Palette entries for indexed input.
    off_t table_offset; ///< First palette entry, if any.
    off_t pixel_offset; ///< First padded scanline.
    int top_down;       ///< The first scanline is the top row.
};

/**
 * @brief Read an unaligned little-endian 16-bit field.
 * @param[in] bytes Two readable bytes.
 * @return Decoded field.
 */
static uint16_t word(const uint8_t *bytes) {
    return bytes[0] | ((uint16_t)bytes[1] << 8);
}

/**
 * @brief Read an unaligned little-endian 32-bit field.
 * @param[in] bytes Four readable bytes.
 * @return Decoded field.
 */
static uint32_t longword(const uint8_t *bytes) {
    return word(bytes) | ((uint32_t)word(bytes + 2) << 16);
}

/**
 * @brief Write a little-endian 32-bit field.
 * @param[out] bytes Four writable bytes.
 * @param[in] value Number to encode.
 */
static void set_longword(uint8_t *bytes, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        bytes[i] = value;
        value >>= 8;
    }
}

/**
 * @brief Report a bitmap conversion error.
 * @param[in] error Errno value.
 * @return -1.
 */
static int invalid(int error) {
    errno = error;
    return -1;
}

/**
 * @brief Recognize the BMP file signature independently of its name.
 * @param[in] fd Open input positioned at zero.
 * @return One for a match, zero for another format, or -1 with errno set.
 */
static int probe(int fd) {
    uint8_t magic[2];
    ssize_t got = read(fd, magic, sizeof magic);
    return got < 0 ? -1 : got == (ssize_t)sizeof magic && magic[0] == 'B' && magic[1] == 'M';
}

/**
 * @brief Compute the padded file length of a scanline.
 * @param[in] width Pixels per scanline, within the sprite limit.
 * @param[in] bits Bits per pixel, at most 32.
 * @return Byte stride rounded up to a four-byte boundary.
 */
static unsigned stride_for(unsigned width, unsigned bits) {
    return ((width * bits + 31u) / 32u) * 4u;
}

/**
 * @brief Read and validate the bitmap headers and file extent.
 * @param[in] stream Borrowed input positioned at zero.
 * @param[out] bitmap Decoded metadata for a supported image.
 * @return Zero on success or -1 with errno set.
 */
static int read_header(const struct document_stream *stream, struct bitmap *bitmap) {
    uint8_t header[FILE_HEADER + INFO_HEADER];
    if (document_stream_read(stream, header, FILE_HEADER + 4u) < 0)
        return -1;
    uint32_t info_size = longword(header + FILE_HEADER);
    if (info_size != INFO_HEADER && info_size != 52 && info_size != 56 && info_size != 108 &&
        info_size != 124)
        return invalid(ENOSYS);
    if (document_stream_read(stream, header + FILE_HEADER + 4u, INFO_HEADER - 4u) < 0)
        return -1;

    unsigned bits = word(header + 28);
    uint32_t width = longword(header + 18), height = longword(header + 22);
    int top_down = height > INT32_MAX;
    if (top_down)
        height = 0u - height;
    if (!width || width > INT32_MAX || !height || word(header + 26) != 1)
        return invalid(EINVAL);
    if (longword(header + 30) || (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32))
        return invalid(ENOSYS);
    if (width > SPRITE_LIMIT || height > SPRITE_LIMIT)
        return invalid(ERANGE);

    uint32_t palette_end = FILE_HEADER + info_size;
    uint32_t colors = 0;
    if (bits <= 8) {
        unsigned limit = 1u << bits;
        colors = longword(header + 46);
        if (!colors)
            colors = limit;
        if (colors > limit)
            return invalid(EINVAL);
        palette_end += colors * 4u;
    }
    uint32_t pixels = longword(header + 10), declared = longword(header + 2);
    unsigned stride = stride_for(width, bits);
    struct stat info;
    if (fstat(stream->fd, &info) < 0)
        return -1;
    uint32_t end = (uint32_t)info.st_size;
    if (declared && declared < end)
        end = declared;
    if (info.st_size < 0 || declared > (uint32_t)info.st_size || pixels < palette_end ||
        pixels > end || stride * height > end - pixels)
        return invalid(EINVAL);
    *bitmap = (struct bitmap){width,  height,  bits, stride, colors, FILE_HEADER + info_size,
                              pixels, top_down};
    return 0;
}

/**
 * @brief Match a source color to the closest native palette entry.
 * @param[in] bgr Three source color bytes in blue, green, red order.
 * @return Palette index, with equal distances favoring the lower index.
 */
static uint8_t nearest(const uint8_t *bgr) {
    uint32_t best = UINT32_MAX;
    uint8_t choice = 0;
    for (unsigned i = 0; i < 16; ++i) {
        uint32_t distance = 0;
        for (unsigned channel = 0; channel < 3; ++channel) {
            int delta = bgr[channel] - palette[i][channel];
            unsigned magnitude = delta < 0 ? -delta : delta;
            distance += magnitude * magnitude;
        }
        if (distance < best) {
            best = distance;
            choice = i;
        }
    }
    return choice;
}

/**
 * @brief Convert each input palette entry once before reading indexed pixels.
 * @param[in] stream Borrowed input.
 * @param[in] bitmap Validated source header.
 * @param[out] colors Buffer for bitmap->colors converted indices.
 * @return Zero on success or -1 with errno set.
 */
static int read_palette(const struct document_stream *stream, const struct bitmap *bitmap,
                        uint8_t *colors) {
    if (lseek(stream->fd, bitmap->table_offset, SEEK_SET) < 0)
        return -1;
    uint8_t quads[16][4];
    for (unsigned start = 0; start < bitmap->colors;) {
        unsigned count = bitmap->colors - start;
        if (count > 16)
            count = 16;
        if (document_stream_read(stream, quads, count * sizeof quads[0]) < 0)
            return -1;
        for (unsigned i = 0; i < count; ++i)
            colors[start + i] = nearest(quads[i]);
        start += count;
    }
    return 0;
}

/**
 * @brief Extract one index from a packed monochrome, 4-bit or 8-bit scanline.
 * @param[in] row Current scanline.
 * @param[in] x Pixel column.
 * @param[in] bits Bits per indexed pixel.
 * @return Palette index encoded in the source.
 */
static unsigned indexed(const uint8_t *row, unsigned x, unsigned bits) {
    unsigned bit = x * bits;
    return (row[bit / 8u] >> (8u - bits - bit % 8u)) & ((1u << bits) - 1u);
}

/**
 * @brief Import a bitmap while keeping the live sprite intact until validation completes.
 * @param[in] stream Borrowed input at the start of a BMP file.
 * @param[out] object Graphics sprite to receive the opaque image.
 * @return Zero on success or -1 with errno set.
 */
static int read_bitmap(const struct document_stream *stream, void *object) {
    struct bitmap bitmap;
    if (read_header(stream, &bitmap) < 0)
        return -1;
    uint8_t colors[256], row[SPRITE_LIMIT * 4u];
    if (document_stream_step(stream, 0, bitmap.height) < 0 ||
        (bitmap.colors && read_palette(stream, &bitmap, colors) < 0) ||
        lseek(stream->fd, bitmap.pixel_offset, SEEK_SET) < 0)
        return -1;
    struct graphics_sprite next = {
        .kind = SPRITE_ICON, .width = bitmap.width, .height = bitmap.height};
    for (unsigned line = 0; line < bitmap.height; ++line) {
        if (document_stream_read(stream, row, bitmap.stride) < 0)
            return -1;
        unsigned y = bitmap.top_down ? line : bitmap.height - 1u - line;
        for (unsigned x = 0; x < bitmap.width; ++x) {
            unsigned color;
            if (bitmap.colors) {
                unsigned index = indexed(row, x, bitmap.bits);
                if (index >= bitmap.colors)
                    return invalid(EINVAL);
                color = colors[index];
            } else {
                color = nearest(row + x * (bitmap.bits / 8u));
            }
            next.colors[y * bitmap.width + x] = color;
        }
        if (document_stream_step(stream, line + 1u, bitmap.height) < 0)
            return -1;
    }
    memset(next.mask, 1, bitmap.width * bitmap.height);
    *(struct graphics_sprite *)object = next;
    return 0;
}

/**
 * @brief Export an opaque 24-bit bitmap with white behind hidden pixels.
 * @param[in] stream Borrowed empty output.
 * @param[in] object Graphics sprite to encode.
 * @return Zero on success or -1 with errno set.
 */
static int write_bitmap(const struct document_stream *stream, const void *object) {
    const struct graphics_sprite *image = object;
    if (!image->width || image->width > SPRITE_LIMIT || !image->height ||
        image->height > SPRITE_LIMIT)
        return invalid(ERANGE);
    const unsigned stride = stride_for(image->width, 24);
    uint8_t header[FILE_HEADER + INFO_HEADER] = {'B', 'M'};
    set_longword(header + 2, sizeof header + stride * image->height);
    set_longword(header + 10, sizeof header);
    set_longword(header + 14, INFO_HEADER);
    set_longword(header + 18, image->width);
    set_longword(header + 22, image->height);
    header[26] = 1;
    header[28] = 24;
    set_longword(header + 34, stride * image->height);
    if (document_stream_write(stream, header, sizeof header) < 0)
        return -1;

    uint8_t row[SPRITE_LIMIT * 3u] = {0};
    for (unsigned line = 0; line < image->height; ++line) {
        if (document_stream_step(stream, line, image->height) < 0)
            return -1;
        unsigned start = (image->height - 1u - line) * image->width;
        for (unsigned x = 0; x < image->width; ++x) {
            unsigned index = start + x;
            if (image->colors[index] >= 16 || image->mask[index] > 1)
                return invalid(EINVAL);
            unsigned color = image->mask[index] ? image->colors[index] : 15;
            memcpy(row + x * 3u, palette[color], 3);
        }
        if (document_stream_write(stream, row, stride) < 0)
            return -1;
    }
    return document_stream_step(stream, image->height, image->height);
}

const struct document_filter graphics_bmp_filter = {
    .label = "Windows bitmap (BMP)",
    .extension = ".bmp",
    .import_note = "Colors map to the 16-color VGA palette.",
    .export_note = "Hidden pixels turn white. Hotspots stay in C16I.",
    .probe = probe,
    .read = read_bitmap,
    .write = write_bitmap,
};
