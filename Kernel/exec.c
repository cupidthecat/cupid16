#include "exec.h"
#include "arena.h"
#include "process.h"

#define HEADER_SIZE 32u
#define EXTENDED_HEADER_SIZE 64u
#define PACKED_TABLE_SIZE 52u
#define PACKED_END 16u
#define PACKED_LITERALS 17u
#define STARTUP_SIZE 112u
#define MIN_STARTUP_SIZE 6u
#define DEFAULT_HEAP 4096u
#define DEFAULT_STACK 4096u
#define STACK_FLOOR 256u
#define DATA_LIMIT 0xfff0ul

struct aout_image {
    uint16_t code_size;
    uint16_t data_size;
    uint16_t code_packed;
    uint16_t data_packed;
    uint16_t data_end;
    uint16_t extent;
    uint16_t entry;
    uint16_t stack_hint;
};

struct startup_source {
    const uint8_t *near_data;
    uint16_t segment;
    uint16_t offset;
    uint16_t length;
};

/** @brief Backward input cursor over one packed segment. */
struct packed_input {
    struct vfs_table *table;  /**< Table holding the executable open. */
    uint32_t start;          /**< Offset of the segment in the file. */
    uint16_t descriptor;     /**< Executable descriptor in the table. */
    uint16_t remaining;      /**< Unconsumed bytes, including the current window. */
    uint16_t buffered;       /**< Unconsumed bytes in the transfer buffer. */
    uint8_t bits;            /**< Partial bit byte ending in a marker bit. */
    enum exec_status status; /**< First input error, or EXEC_OK. */
};

/** @brief One range of lengths or distances in the packed segment. */
struct packed_range {
    uint16_t first; /**< First value, or zero if outside the segment range. */
    uint8_t width;  /**< Extra bits that select a value within the range. */
};

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
extern void exec_copy_between(uint16_t destination, uint16_t destination_offset,
                              uint16_t source, uint16_t source_offset, uint16_t count);
extern void exec_clear(uint16_t segment, uint16_t count);

static uint8_t transfer[512];

static uint16_t get_word(const uint8_t *field)
{
    return field[0] | ((uint16_t)field[1] << 8);
}

static uint32_t get_long(const uint8_t *field)
{
    return get_word(field) | ((uint32_t)get_word(field + 2) << 16);
}

static void set_word(uint8_t *field, uint16_t value)
{
    field[0] = (uint8_t)value;
    field[1] = (uint8_t)(value >> 8);
}

/**
 * @brief Validates a near split-I/D header and computes its data extent.
 * @param[in] header Base header and its extension when present.
 * @param[in] argument_bytes Size of the startup vectors and strings.
 * @param[out] image Validated sizes, entry point, and stack reservation.
 * @return Nonzero if the image and startup block fit.
 */
static uint16_t decode_header(const uint8_t *header, uint16_t argument_bytes,
                              struct aout_image *image)
{
    uint32_t type = get_long(header);
    uint16_t version = get_word(header + 6);
    uint32_t code = get_long(header + 8);
    uint32_t data = get_long(header + 12);
    uint32_t bss = get_long(header + 16);
    uint32_t entry = get_long(header + 20);
    uint16_t heap = get_word(header + 24);
    uint16_t stack = get_word(header + 26);
    uint16_t offset;
    uint32_t extent;

    if ((type != 0x04200301ul && type != 0x04300301ul) ||
        (header[4] != HEADER_SIZE && header[4] != EXTENDED_HEADER_SIZE) ||
        version > 1 || code == 0 || code > UINT16_MAX ||
        data > DATA_LIMIT || bss > DATA_LIMIT || entry >= code) {
        return 0;
    }
    image->code_packed = 0;
    image->data_packed = 0;
    if (header[4] == EXTENDED_HEADER_SIZE) {
        /* Relocations, explicit bases, and a third code segment need their own loader. */
        for (offset = HEADER_SIZE; offset < 56u; offset += 2u) {
            if (get_word(header + offset) != 0) {
                return 0;
            }
        }
        image->code_packed = get_word(header + 56u);
        image->data_packed = get_word(header + 58u);
        if (get_long(header + 60u) != 0 || (image->data_packed != 0 && data == 0)) {
            return 0;
        }
    }
    extent = data + bss;
    if (version == 0 && heap != 0) {
        if (heap < extent + argument_bytes + STACK_FLOOR) {
            return 0;
        }
        extent = heap;
        stack = 0;
    } else {
        stack = version == 0 || stack == 0 ? DEFAULT_STACK : stack;
        if (stack < STACK_FLOOR) {
            return 0;
        }
        extent += stack + (uint32_t)argument_bytes;
        if (version == 1 && heap >= DATA_LIMIT) {
            if (extent < DATA_LIMIT) {
                extent = DATA_LIMIT;
            }
        } else {
            extent += heap != 0 ? heap : DEFAULT_HEAP;
        }
    }
    extent = (extent + 15u) & ~UINT32_C(15);
    if (extent > DATA_LIMIT) {
        return 0;
    }
    image->code_size = (uint16_t)code;
    image->data_size = (uint16_t)data;
    image->data_end = (uint16_t)(data + bss);
    image->extent = (uint16_t)extent;
    image->entry = (uint16_t)entry;
    image->stack_hint = stack;
    return 1;
}

/** Build argc, the argv offsets, a null environment pointer, and the strings. */
static uint16_t build_startup(uint16_t argc, const char *const *argv, uint8_t *startup)
{
    uint16_t index;
    uint16_t used;
    const char *text;

    if (argc == 0 || argc > EXEC_ARG_LIMIT) {
        return 0;
    }
    set_word(startup, argc);
    set_word(startup + (argc + 1u) * 2u, 0);
    set_word(startup + (argc + 2u) * 2u, 0);
    used = (argc + 3u) * 2u;
    for (index = 0; index < argc; ++index) {
        set_word(startup + (index + 1u) * 2u, used);
        text = argv[index];
        do {
            if (used == STARTUP_SIZE) {
                return 0;
            }
            startup[used++] = (uint8_t)*text;
        } while (*text++ != 0);
    }
    return used;
}

static enum exec_status read_exact(struct vfs_table *table, uint16_t descriptor,
                                   uint8_t *buffer, uint16_t size)
{
    uint16_t count;
    enum vfs_status status;

    while (size != 0) {
        status = vfs_read(table, descriptor, buffer, size, &count);
        if (status != VFS_OK) {
            return status == VFS_END ? EXEC_BAD_IMAGE : EXEC_IO;
        }
        buffer += count;
        size -= count;
    }
    return EXEC_OK;
}

static enum exec_status load_raw(struct vfs_table *table, uint16_t descriptor,
                                 uint16_t segment, uint16_t size)
{
    uint16_t offset = 0;
    uint16_t chunk;
    enum exec_status status;

    while (size != 0) {
        chunk = size < sizeof transfer ? size : sizeof transfer;
        status = read_exact(table, descriptor, transfer, chunk);
        if (status != EXEC_OK) {
            return status;
        }
        exec_copy_to(segment, offset, transfer, chunk);
        offset += chunk;
        size -= chunk;
    }
    return EXEC_OK;
}

/** @brief Fills the scratch window immediately before the backward input cursor. */
static uint16_t packed_window(struct packed_input *input)
{
    uint16_t count;
    uint32_t position;

    if (input->status != EXEC_OK) {
        return 0;
    }
    if (input->buffered != 0) {
        return input->buffered;
    }
    if (input->remaining == 0) {
        input->status = EXEC_BAD_IMAGE;
        return 0;
    }
    count = input->remaining < sizeof transfer ? input->remaining : sizeof transfer;
    if (vfs_seek(input->table, input->descriptor, input->start + input->remaining - count,
                 VFS_FROM_START, &position) != VFS_OK) {
        input->status = EXEC_IO;
        return 0;
    }
    input->status = read_exact(input->table, input->descriptor, transfer, count);
    input->buffered = input->status == EXEC_OK ? count : 0;
    return input->buffered;
}

static uint8_t packed_byte(struct packed_input *input)
{
    if (packed_window(input) == 0) {
        return 0;
    }
    --input->remaining;
    return transfer[--input->buffered];
}

/** @brief Reads a bit, using the marker to detect an exhausted bit byte. */
static uint16_t packed_bit(struct packed_input *input)
{
    uint8_t value = input->bits;

    if (value == 0x80u) {
        value = packed_byte(input);
        input->bits = (uint8_t)((value << 1) | 1u);
    } else {
        input->bits = (uint8_t)(value << 1);
    }
    return value >> 7;
}

static uint16_t packed_bits(struct packed_input *input, uint16_t count)
{
    uint16_t value = 0;
    uint16_t index;

    for (index = 0; index < (count & 7u); ++index) {
        value = (value << 1) | packed_bit(input);
    }
    if (count >= 8u) {
        value = (value << 8) | packed_byte(input);
    }
    return value;
}

/** @brief Reads the lengths table and the three distance tables. */
static void packed_ranges(struct packed_input *input, struct packed_range *ranges)
{
    uint32_t first = 1;
    uint16_t index, width;

    for (index = 0; index < PACKED_TABLE_SIZE; ++index) {
        if ((index & 15u) == 0) {
            first = 1;
        }
        width = packed_bits(input, 3);
        width |= packed_bit(input) << 3;
        ranges[index].first = first <= UINT16_MAX ? (uint16_t)first : 0;
        ranges[index].width = (uint8_t)width;
        first += (uint16_t)(1u << width);
    }
}

static uint16_t packed_value(struct packed_input *input, const struct packed_range *range)
{
    uint16_t extra = packed_bits(input, range->width);

    if (range->first == 0 || extra > UINT16_MAX - range->first) {
        if (input->status == EXEC_OK) {
            input->status = EXEC_BAD_IMAGE;
        }
        return 0;
    }
    return range->first + extra;
}

static enum exec_status copy_literals(struct packed_input *input, uint16_t segment,
                                      uint16_t end, uint16_t length)
{
    uint16_t chunk;

    while (length != 0) {
        chunk = packed_window(input);
        if (chunk == 0) {
            return input->status;
        }
        if (chunk > length) {
            chunk = length;
        }
        end -= chunk;
        input->buffered -= chunk;
        input->remaining -= chunk;
        exec_copy_to(segment, end, transfer + input->buffered, chunk);
        length -= chunk;
    }
    return EXEC_OK;
}

/** @brief Expands a match in backward steps that keep source and destination disjoint. */
static void copy_match(uint16_t segment, uint16_t end, uint16_t length, uint16_t distance)
{
    uint16_t chunk;

    while (length != 0) {
        chunk = length < distance ? length : distance;
        end -= chunk;
        exec_copy_between(segment, end, segment, end + distance, chunk);
        length -= chunk;
    }
}

/**
 * @brief Expands a backward raw Exomizer stream into a fresh segment.
 *
 * The stream starts with an implicit literal in decoding order. Every later
 * token supplies a literal, a match, or the end marker. A match can reuse the
 * last distance after a match and a single literal token.
 *
 * @param[in,out] input File bounds and backward input cursor.
 * @param[in] segment Destination segment, separate from kernel memory.
 * @param[in] size Required output length. The destination holds at least this many bytes.
 * @return EXEC_OK after consuming the stream and producing exactly size bytes.
 */
static enum exec_status unpack_segment(struct packed_input *input, uint16_t segment, uint16_t size)
{
    struct packed_range ranges[PACKED_TABLE_SIZE];
    uint16_t end = size, distance = 0, length = 1;
    uint16_t literal = 1, last_match = 0, may_reuse;
    uint16_t index;

    input->bits = packed_byte(input);
    if (input->status != EXEC_OK) {
        return input->status;
    }
    if (input->bits == 0) {
        return EXEC_BAD_IMAGE;
    }
    packed_ranges(input, ranges);
    for (;;) {
        if (input->status != EXEC_OK) {
            return input->status;
        }
        if (length == 0 || length > end) {
            return EXEC_BAD_IMAGE;
        }
        if (literal) {
            if (copy_literals(input, segment, end, length) != EXEC_OK) {
                return input->status;
            }
        } else {
            if (distance == 0 || distance > size - end) {
                return EXEC_BAD_IMAGE;
            }
            copy_match(segment, end, length, distance);
        }
        end -= length;
        may_reuse = literal && last_match;
        last_match = !literal;
        literal = packed_bit(input);
        length = 1;
        if (literal) {
            continue;
        }

        index = 0;
        while (index <= PACKED_LITERALS && packed_bit(input) == 0) {
            ++index;
        }
        if (input->status != EXEC_OK) {
            return input->status;
        }
        if (index == PACKED_END) {
            return end == 0 && input->remaining == 0 ? EXEC_OK : EXEC_BAD_IMAGE;
        }
        if (index > PACKED_LITERALS) {
            return EXEC_BAD_IMAGE;
        }
        if (index == PACKED_LITERALS) {
            literal = 1;
            length = (uint16_t)packed_byte(input) << 8;
            length |= packed_byte(input);
            continue;
        }
        length = packed_value(input, &ranges[index]);
        if (!may_reuse || packed_bit(input) == 0) {
            if (length == 1) {
                index = 48u + packed_bits(input, 2);
            } else {
                index = (length == 2 ? 32u : 16u) + packed_bits(input, 4);
            }
            distance = packed_value(input, &ranges[index]);
        }
    }
}

static enum exec_status load_segment(struct vfs_table *table, uint16_t descriptor,
                                     uint16_t segment, uint16_t size, uint16_t stored)
{
    struct packed_input input = {.table = table, .descriptor = descriptor, .remaining = stored};
    uint32_t position;
    enum exec_status status;

    if (stored == 0) {
        return load_raw(table, descriptor, segment, size);
    }
    if (vfs_seek(table, descriptor, 0, VFS_FROM_CURRENT, &input.start) != VFS_OK) {
        return EXEC_IO;
    }
    status = unpack_segment(&input, segment, size);
    if (status == EXEC_OK &&
        vfs_seek(table, descriptor, input.start + stored, VFS_FROM_START, &position) != VFS_OK) {
        return EXEC_IO;
    }
    return status;
}

static uint16_t startup_word(const struct exec_image *image, uint16_t offset)
{
    uint16_t value;

    exec_copy_from(&value, image->data_segment, image->stack + offset, sizeof value);
    return value;
}

/** Find the last terminated string boundary without copying the whole block to the kernel. */
static uint16_t last_terminator(const struct exec_image *image, uint16_t first, uint16_t end)
{
    uint16_t count;

    while (end > first) {
        count = end - first;
        if (count > sizeof transfer) {
            count = sizeof transfer;
        }
        end -= count;
        exec_copy_from(transfer, image->data_segment, image->stack + end, count);
        while (count != 0) {
            if (transfer[--count] == 0) {
                return end + count;
            }
        }
    }
    return 0;
}

/** Check the two vectors and turn their relative string offsets into near pointers. */
static uint16_t rebase_startup(const struct exec_image *image, uint16_t length)
{
    uint16_t argc = startup_word(image, 0);
    uint16_t argv_end;
    uint16_t env_end;
    uint16_t first;
    uint16_t last;
    uint16_t offset;
    uint16_t value;

    if (argc > (length - MIN_STARTUP_SIZE) / 2u) {
        return 0;
    }
    argv_end = 2u + argc * 2u;
    if (startup_word(image, argv_end) != 0) {
        return 0;
    }
    for (env_end = argv_end + 2u; env_end <= length - 2u; env_end += 2u) {
        if (startup_word(image, env_end) == 0) {
            break;
        }
    }
    if (env_end > length - 2u) {
        return 0;
    }
    first = env_end + 2u;
    last = last_terminator(image, first, length);
    for (offset = 2u; offset < env_end; offset += 2u) {
        if (offset != argv_end) {
            value = startup_word(image, offset);
            if (value < first || value > last) {
                return 0;
            }
            value += image->stack;
            exec_copy_to(image->data_segment, image->stack + offset, &value, sizeof value);
        }
    }
    return 1;
}

/** Release a fully or partly loaded application image. */
static void release_image(const struct exec_image *image)
{
    if (image->data_segment != 0) {
        arena_release(&kernel_arena, image->data_segment, EXEC_OWNER);
    }
    if (image->code_segment != 0) {
        arena_release(&kernel_arena, image->code_segment, EXEC_OWNER);
    }
}

/** Stage code, data, and the startup block before publishing a new image. */
static enum exec_status load_image(struct vfs_table *table, uint16_t descriptor,
                                   const struct startup_source *source, struct exec_image *image)
{
    struct aout_image header;
    enum exec_status status;

    if (source->length < MIN_STARTUP_SIZE) {
        return EXEC_BAD_ARGUMENTS;
    }
    status = read_exact(table, descriptor, transfer, HEADER_SIZE);
    if (status == EXEC_OK && transfer[4] == EXTENDED_HEADER_SIZE) {
        status = read_exact(table, descriptor, transfer + HEADER_SIZE,
                            EXTENDED_HEADER_SIZE - HEADER_SIZE);
    }
    if (status != EXEC_OK) {
        return status;
    }
    if (!decode_header(transfer, source->length, &header)) {
        return decode_header(transfer, MIN_STARTUP_SIZE, &header) ? EXEC_ARGUMENT_LIMIT : EXEC_BAD_IMAGE;
    }

    image->code_segment = arena_alloc(&kernel_arena,
                                      (uint16_t)(((uint32_t)header.code_size + 15u) / 16u), EXEC_OWNER);
    if (image->code_segment == 0) {
        return EXEC_NO_MEMORY;
    }
    image->data_segment = arena_alloc(&kernel_arena, header.extent / 16u, EXEC_OWNER);
    if (image->data_segment == 0) {
        release_image(image);
        return EXEC_NO_MEMORY;
    }

    status = load_segment(table, descriptor, image->code_segment, header.code_size, header.code_packed);
    if (status == EXEC_OK) {
        exec_clear(image->data_segment, header.extent);
        status = load_segment(table, descriptor, image->data_segment, header.data_size, header.data_packed);
    }
    if (status != EXEC_OK) {
        release_image(image);
        return status;
    }

    image->extent = header.extent;
    image->data_end = header.data_end;
    image->entry = header.entry;
    image->stack = (header.extent - source->length) & 0xfffeu;
    image->stack_hint = header.stack_hint;
    if (source->near_data != 0) {
        exec_copy_to(image->data_segment, image->stack, source->near_data, source->length);
    } else {
        exec_copy_between(image->data_segment, image->stack, source->segment, source->offset,
                          source->length);
    }
    if (!rebase_startup(image, source->length)) {
        release_image(image);
        return EXEC_BAD_ARGUMENTS;
    }
    return EXEC_OK;
}

enum exec_status exec_prepare(struct vfs_table *table, uint16_t descriptor, uint16_t segment,
                              uint16_t offset, uint16_t length, struct exec_image *image)
{
    const struct startup_source source = {0, segment, offset, length};

    return load_image(table, descriptor, &source, image);
}

enum exec_status exec_foreground(struct vfs_table *table, uint16_t descriptor,
                                  uint16_t argc, const char *const *argv, uint16_t *exit_status)
{
    uint8_t startup[STARTUP_SIZE];
    struct exec_image image;
    const struct startup_source source = {startup, 0, 0, build_startup(argc, argv, startup)};
    enum exec_status status = load_image(table, descriptor, &source, &image);

    if (status != EXEC_OK) {
        return status;
    }
    *exit_status = process_run(table, &image, transfer);
    return EXEC_OK;
}
