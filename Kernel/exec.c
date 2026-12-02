/**
 * @file Kernel/exec.c
 * @brief Loads real-mode executable segments and builds the initial stack.
 */
#include "exec.h"
#include "Resources/cache.h"
#include "arena.h"
#include "process.h"

/**
 * @brief Base executable header length in bytes.
 */
#define HEADER_SIZE 32u
/**
 * @brief Header length in bytes for near executables with relocations.
 */
#define RELOCATION_HEADER_SIZE 48u
/**
 * @brief Header length in bytes with far text and packed sizes.
 */
#define EXTENDED_HEADER_SIZE 64u
/**
 * @brief Total length and distance ranges used by the packed decoder.
 */
#define PACKED_TABLE_SIZE 52u
/**
 * @brief Prefix index terminating a packed section.
 */
#define PACKED_END 16u
/**
 * @brief Prefix index introducing a literal run.
 */
#define PACKED_LITERALS 17u
/**
 * @brief Byte capacity for arguments assembled by the monitor.
 */
#define STARTUP_SIZE 112u
/**
 * @brief Bytes required for argc and two empty vector terminators.
 */
#define MIN_STARTUP_SIZE 6u
/**
 * @brief Default heap reservation in bytes.
 */
#define DEFAULT_HEAP 4096u
/**
 * @brief Default stack reservation in bytes.
 */
#define DEFAULT_STACK 4096u
/**
 * @brief Minimum stack headroom in bytes during image validation.
 */
#define STACK_FLOOR 256u
/**
 * @brief Maximum byte extent accepted for the near data allocation.
 */
#define DATA_LIMIT 0xfff0ul

/**
 * @brief On-disk type of a 16-bit segment-word relocation.
 */
#define RELOC_SEGMENT_WORD 80u

/**
 * @brief Section symbols defined by the split-I/D executable format.
 */
enum {
    RELOC_NEAR_TEXT = 0xfffeu, ///< Resolve to the near code segment.
    RELOC_DATA = 0xfffdu,      ///< Resolve to the data segment.
    RELOC_FAR_TEXT = 0xfffbu   ///< Resolve to the second code segment.
};

/**
 * @brief Load order of the segments and their relocation tables on disk.
 */
enum section_index {
    NEAR_TEXT,    ///< Entry code segment.
    FAR_TEXT,     ///< Optional second code segment.
    DATA,         ///< Initialized bytes in the private data segment.
    SECTION_COUNT ///< Number of entries in the loader's section table.
};

/**
 * @brief Sizes and assigned address of one section in a staged executable.
 */
struct image_section {
    uint16_t size;        ///< Number of initialized bytes after expansion.
    uint16_t stored;      ///< Packed size in bytes, or zero for raw input.
    uint16_t segment;     ///< Allocated base paragraph, or zero for an absent section.
    uint32_t reloc_bytes; ///< Length of this section's relocation table in bytes.
};

/**
 * @brief Validated layout of an image awaiting execution.
 */
struct aout_image {
    struct image_section sections[SECTION_COUNT]; ///< In file order.
    uint16_t data_end;                            ///< First byte after BSS.
    uint16_t extent;                              ///< Total bytes allocated to DS.
    uint16_t entry;                               ///< Initial IP in near text.
    uint16_t stack_hint; ///< Stack reservation passed to the program in DX.
};

/**
 * @brief Location of the startup bytes to copy into a new image.
 */
struct startup_source {
    const uint8_t *near_data; ///< Kernel buffer, or null to copy from application memory.
    uint16_t segment;         ///< Source segment when near_data is null.
    uint16_t offset;          ///< Byte offset within the source segment.
    uint16_t length;          ///< Size of the packed startup block in bytes.
};

/**
 * @brief Backward input cursor over one packed segment.
 */
struct packed_input {
    struct vfs_table *table; ///< Table holding the executable open.
    uint32_t start;          ///< Offset of the segment in the file.
    uint16_t descriptor;     ///< Executable descriptor in the table.
    uint16_t remaining;      ///< Unconsumed bytes, including the current window.
    uint16_t buffered;       ///< Unconsumed bytes in the transfer buffer.
    uint8_t bits;            ///< Partial bit byte ending in a marker bit.
    enum exec_status status; ///< First input error, or EXEC_OK.
};

/**
 * @brief One range of lengths or distances in the packed segment.
 */
struct packed_range {
    uint16_t first; ///< First value, or zero if outside the segment range.
    uint8_t width;  ///< Extra bits that select a value within the range.
};

/**
 * @brief Copy kernel bytes to a segmented destination.
 *
 * @param[in] segment Destination segment address.
 * @param[in] offset Destination byte offset.
 * @param[in] data Kernel source buffer.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
/**
 * @brief Copy bytes from a segmented source into kernel memory.
 *
 * @param[out] data Kernel destination buffer.
 * @param[in] segment Source segment.
 * @param[in] offset Source byte offset.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
/**
 * @brief Copy between disjoint segmented byte ranges.
 *
 * @param[in] destination Destination segment.
 * @param[in] destination_offset Destination byte offset.
 * @param[in] source Source segment.
 * @param[in] source_offset Source byte offset.
 * @param[in] count Number of bytes to copy.
 */
extern void exec_copy_between(uint16_t destination, uint16_t destination_offset,
                              uint16_t source, uint16_t source_offset, uint16_t count);
/**
 * @brief Zero a segment starting at offset zero.
 *
 * @param[in] segment Destination segment address.
 * @param[in] count Number of bytes to clear.
 */
extern void exec_clear(uint16_t segment, uint16_t count);

/**
 * @brief Shared staging buffer for image reads, decoding and relocation.
 */
static uint8_t transfer[512];

/**
 * @brief Decode a two-byte executable field.
 *
 * @param[in] field First byte of a little-endian image field.
 * @return Unsigned field value.
 */
static uint16_t get_word(const uint8_t *field)
{
    return field[0] | ((uint16_t)field[1] << 8);
}

/**
 * @brief Decode a four-byte executable field.
 *
 * @param[in] field First byte of a little-endian image field.
 * @return Unsigned field value.
 */
static uint32_t get_long(const uint8_t *field)
{
    return get_word(field) | ((uint32_t)get_word(field + 2) << 16);
}

/**
 * @brief Encode a two-byte executable field.
 *
 * @param[out] field Destination for the little-endian word.
 * @param[in] value Value to encode.
 */
static void set_word(uint8_t *field, uint16_t value)
{
    field[0] = (uint8_t)value;
    field[1] = (uint8_t)(value >> 8);
}

/**
 * @brief Validate split-I/D section sizes and reserve space for the initial stack.
 *
 * @param[in] header Base header and its extension when present.
 * @param[in] argument_bytes Size of the startup vectors and strings.
 * @param[out] image Validated sizes, entry point, and stack reservation.
 * @return Nonzero if the image and startup block fit.
 */
static uint16_t decode_header(const uint8_t *header, uint16_t argument_bytes,
                              struct aout_image *image) {
    uint32_t type = get_long(header);
    uint16_t version = get_word(header + 6);
    uint32_t code = get_long(header + 8);
    uint32_t data = get_long(header + 12);
    uint32_t bss = get_long(header + 16);
    uint32_t entry = get_long(header + 20);
    uint16_t heap = get_word(header + 24);
    uint16_t stack = get_word(header + 26);
    uint32_t extent;
    uint32_t far_size;

    if ((type != 0x04200301ul && type != 0x04300301ul) ||
        (header[4] != HEADER_SIZE && header[4] != RELOCATION_HEADER_SIZE &&
         header[4] != EXTENDED_HEADER_SIZE) ||
        version > 1 || code == 0 || code > UINT16_MAX || data > DATA_LIMIT || bss > DATA_LIMIT ||
        entry >= code) {
        return 0;
    }
    *image = (struct aout_image){0};
    image->sections[NEAR_TEXT].size = (uint16_t)code;
    image->sections[DATA].size = (uint16_t)data;
    if (header[4] >= RELOCATION_HEADER_SIZE) {
        if (get_long(header + 40) != 0 || get_long(header + 44) != 0) {
            return 0;
        }
        image->sections[NEAR_TEXT].reloc_bytes = get_long(header + 32);
        image->sections[DATA].reloc_bytes = get_long(header + 36);
    }
    if (header[4] == EXTENDED_HEADER_SIZE) {
        far_size = get_long(header + 48);
        if (far_size > UINT16_MAX || get_word(header + 62) != 0) {
            return 0;
        }
        image->sections[FAR_TEXT].size = (uint16_t)far_size;
        image->sections[FAR_TEXT].reloc_bytes = get_long(header + 52);
        image->sections[NEAR_TEXT].stored = get_word(header + 56);
        image->sections[DATA].stored = get_word(header + 58);
        image->sections[FAR_TEXT].stored = get_word(header + 60);
    }
    for (unsigned i = 0; i < SECTION_COUNT; ++i) {
        const struct image_section *section = &image->sections[i];
        if (section->reloc_bytes % 8 != 0 ||
            (section->size == 0 && (section->stored || section->reloc_bytes))) {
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
    image->data_end = (uint16_t)(data + bss);
    image->extent = (uint16_t)extent;
    image->entry = (uint16_t)entry;
    image->stack_hint = stack;
    return 1;
}

/**
 * @brief Build argc, the argv offsets, a null environment pointer, and the
 * strings.
 *
 * @param[in] argc Number of argument strings, including the executable name.
 * @param[in] argv Array of argc null-terminated strings.
 * @param[out] startup Destination for STARTUP_SIZE bytes.
 * @return Packed size in bytes, or zero if the arguments exceed the loader
 *     limits.
 */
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

/**
 * @brief Read the entire requested range before interpreting an image field.
 *
 * @param[in,out] table Mounted file table containing the executable.
 * @param[in] descriptor Open executable at the current file position.
 * @param[out] buffer Buffer with room for size bytes.
 * @param[in] size Required byte count.
 * @return EXEC_OK, EXEC_BAD_IMAGE on early EOF, or EXEC_IO on failure.
 */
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

/**
 * @brief Copy an uncompressed executable section into its allocated segment.
 *
 * @param[in,out] table Mounted file table containing the executable.
 * @param[in] descriptor Open executable at the current file position.
 * @param[in] segment Destination segment address.
 * @param[in] size Unpacked length in bytes.
 * @return EXEC_OK on success, or a loader error.
 */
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

/**
 * @brief Fills the scratch window immediately before the backward input
 * cursor.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @return Available byte count, or zero on failure.
 */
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

/**
 * @brief Consume the next byte in backward decoding order.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @return Byte read, or zero when the input reports an error.
 */
static uint8_t packed_byte(struct packed_input *input)
{
    if (packed_window(input) == 0) {
        return 0;
    }
    --input->remaining;
    return transfer[--input->buffered];
}

/**
 * @brief Reads a bit, using the marker to detect an exhausted bit byte.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @return Decoded bit. Consult the input status for a read error.
 */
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

/**
 * @brief Read a packed value of up to 15 bits.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @param[in] count Field width in bits.
 * @return Decoded unsigned value. Consult the input status for a read error.
 */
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

/**
 * @brief Reads the lengths table and the three distance tables.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @param[out] ranges Destination for PACKED_TABLE_SIZE entries.
 */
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

/**
 * @brief Decode the extra bits for a length or distance range.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @param[in] range Range base and extra-bit width.
 * @return Base plus extra bits, or zero if the range overflows.
 */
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

/**
 * @brief Copy literal bytes backward into the unfilled output range.
 *
 * @param[in,out] input Backward input cursor and sticky decoder status.
 * @param[in] segment Destination segment address.
 * @param[in] end Exclusive destination end offset.
 * @param[in] length Number of literal bytes.
 * @return EXEC_OK on success, or a loader error.
 */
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

/**
 * @brief Expands a match in backward steps that keep source and destination
 * disjoint.
 *
 * @param[in] segment Destination segment address.
 * @param[in] end Exclusive destination end offset.
 * @param[in] length Number of bytes to reproduce.
 * @param[in] distance Positive distance in bytes to previously decoded output.
 */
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
 * @param[in] size Required output length. The destination holds at least this
 *     many bytes.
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

/**
 * @brief Load a raw section or expand its packed representation.
 *
 * @param[in,out] table Mounted file table containing the executable.
 * @param[in] descriptor Open executable at the current file position.
 * @param[in] segment Destination segment address.
 * @param[in] size Unpacked length in bytes.
 * @param[in] stored Packed byte length, or zero for raw storage.
 * @return EXEC_OK on success, or a loader error.
 */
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

/**
 * @brief Replace segment words in one initialized section with their load
 * addresses.
 *
 * @param[in,out] table Descriptor table for the open executable.
 * @param[in] descriptor File positioned at the first relocation for this section.
 * @param[in] sections Staged addresses of near text, far text and data.
 * @param[in] place Section containing the words to patch.
 * @return EXEC_OK on success, EXEC_BAD_IMAGE for an invalid record or truncated
 * table, or EXEC_IO if the volume could not be read.
 */
static enum exec_status relocate_section(struct vfs_table *table, uint16_t descriptor,
                                         const struct image_section *sections,
                                         const struct image_section *place) {
    uint32_t remaining = place->reloc_bytes;

    while (remaining != 0) {
        uint16_t count = remaining < sizeof transfer ? (uint16_t)remaining : sizeof transfer;
        enum exec_status status = read_exact(table, descriptor, transfer, count);
        if (status != EXEC_OK) {
            return status;
        }
        for (unsigned i = 0; i < count; i += 8) {
            const uint8_t *record = transfer + i;
            uint32_t offset = get_long(record);
            uint16_t base;
            if (get_word(record + 6) != RELOC_SEGMENT_WORD || place->size < 2 ||
                offset > place->size - 2u) {
                return EXEC_BAD_IMAGE;
            }
            switch (get_word(record + 4)) {
                case RELOC_NEAR_TEXT:
                    base = sections[NEAR_TEXT].segment;
                    break;
                case RELOC_DATA:
                    base = sections[DATA].segment;
                    break;
                case RELOC_FAR_TEXT:
                    base = sections[FAR_TEXT].segment;
                    break;
                default:
                    return EXEC_BAD_IMAGE;
            }
            if (base == 0) {
                return EXEC_BAD_IMAGE;
            }
            exec_copy_to(place->segment, (uint16_t)offset, &base, sizeof base);
        }
        remaining -= count;
    }
    return EXEC_OK;
}

/**
 * @brief Read a near word from the initial application stack.
 *
 * @param[in] image Prepared image containing the startup block.
 * @param[in] offset Byte offset relative to the startup block.
 * @return Word at the requested position.
 */
static uint16_t startup_word(const struct exec_image *image, uint16_t offset)
{
    uint16_t value;

    exec_copy_from(&value, image->data_segment, image->stack + offset, sizeof value);
    return value;
}

/**
 * @brief Find the last terminated string boundary without copying the whole
 * block to the kernel.
 *
 * @param[in] image Prepared image containing the startup block.
 * @param[in] first First startup byte to search.
 * @param[in] end Exclusive end of the startup range.
 * @return Offset of the last terminator, or zero if none was found.
 */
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

/**
 * @brief Check the two vectors and turn their relative string offsets into
 * near pointers.
 *
 * @param[in] image Prepared image containing the startup block.
 * @param[in] length Byte length of the packed startup block.
 * @return One on success, zero for a malformed startup block.
 */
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

/**
 * @brief Free each allocation acquired for an unpublished executable.
 *
 * @param[in] image Staged image with zeroes in unallocated segment fields.
 */
static void release_image(const struct exec_image *image) {
    if (image->data_segment != 0) {
        arena_release(&kernel_arena, image->data_segment, EXEC_OWNER);
    }
    if (image->far_segment != 0) {
        arena_release(&kernel_arena, image->far_segment, EXEC_OWNER);
    }
    if (image->code_segment != 0) {
        arena_release(&kernel_arena, image->code_segment, EXEC_OWNER);
    }
}

/**
 * @brief Load and relocate an executable before its first instruction runs.
 *
 * @param[in,out] table Descriptor table containing the executable.
 * @param[in] descriptor Open file positioned at its header.
 * @param[in] source Argument and environment block to copy into the new stack.
 * @param[out] image Receives the allocated segments and initial registers on
 *     success.
 * @return EXEC_OK on success, or the error that prevented loading. A failed
 * load releases all allocations made for this image.
 */
static enum exec_status load_image(struct vfs_table *table, uint16_t descriptor,
                                   const struct startup_source *source, struct exec_image *image) {
    struct aout_image header;
    enum exec_status status;

    if (source->length < MIN_STARTUP_SIZE) {
        return EXEC_BAD_ARGUMENTS;
    }
    status = read_exact(table, descriptor, transfer, HEADER_SIZE);
    if (status == EXEC_OK &&
        (transfer[4] == RELOCATION_HEADER_SIZE || transfer[4] == EXTENDED_HEADER_SIZE)) {
        status = read_exact(table, descriptor, transfer + HEADER_SIZE, transfer[4] - HEADER_SIZE);
    }
    if (status != EXEC_OK) {
        return status;
    }
    if (!decode_header(transfer, source->length, &header)) {
        return decode_header(transfer, MIN_STARTUP_SIZE, &header) ? EXEC_ARGUMENT_LIMIT
                                                                  : EXEC_BAD_IMAGE;
    }

    for (unsigned i = 0; i < SECTION_COUNT; ++i) {
        struct image_section *section = &header.sections[i];
        uint32_t bytes = i == DATA ? header.extent : section->size;
        if (bytes != 0) {
            uint16_t paragraphs = (uint16_t)((bytes + 15u) >> 4);
            section->segment = arena_alloc(&kernel_arena, paragraphs, EXEC_OWNER);
            if (!section->segment) {
                resource_reclaim();
                section->segment = arena_alloc(&kernel_arena, paragraphs, EXEC_OWNER);
            }
            if (section->segment == 0) {
                status = EXEC_NO_MEMORY;
                break;
            }
        }
    }
    image->code_segment = header.sections[NEAR_TEXT].segment;
    image->far_segment = header.sections[FAR_TEXT].segment;
    image->data_segment = header.sections[DATA].segment;
    if (status == EXEC_OK) {
        exec_clear(image->data_segment, header.extent);
        for (unsigned i = 0; i < SECTION_COUNT && status == EXEC_OK; ++i) {
            const struct image_section *section = &header.sections[i];
            status =
                load_segment(table, descriptor, section->segment, section->size, section->stored);
        }
        for (unsigned i = 0; i < SECTION_COUNT && status == EXEC_OK; ++i) {
            status = relocate_section(table, descriptor, header.sections, &header.sections[i]);
        }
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

enum exec_status exec_foreground(struct vfs_table *table, uint16_t descriptor, uint16_t argc,
                                 const char *const *argv, uint16_t safe, uint16_t *exit_status) {
    uint8_t startup[STARTUP_SIZE];
    struct exec_image image;
    const struct startup_source source = {startup, 0, 0, build_startup(argc, argv, startup)};
    enum exec_status status = load_image(table, descriptor, &source, &image);

    if (status != EXEC_OK) {
        return status;
    }
    *exit_status = process_run(table, &image, transfer, safe);
    return EXEC_OK;
}
