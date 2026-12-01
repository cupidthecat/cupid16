#include "exec.h"
#include "arena.h"

#define EXEC_OWNER 0x4558u
#define HEADER_SIZE 32u
#define STARTUP_SIZE 112u
#define DEFAULT_HEAP 4096u
#define DEFAULT_STACK 4096u
#define STACK_FLOOR 256u
#define DATA_LIMIT 0xfff0ul
#define EBADF 9
#define EFAULT 14

struct aout_image {
    uint16_t code_size;
    uint16_t data_size;
    uint16_t extent;
    uint16_t entry;
    uint16_t stack_hint;
};

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
extern void exec_clear(uint16_t segment, uint16_t count);
extern uint16_t exec_enter(uint16_t code, uint16_t data, uint16_t entry,
                           uint16_t stack, uint16_t stack_hint);
extern void console_file_byte(uint16_t byte);

static uint8_t transfer[512];
static uint16_t application_data;
static uint16_t application_extent;
static uint8_t previous_output;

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

/** Decode the base header and reserve stack and argument space within DS. */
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
    uint32_t extent;

    if ((type != 0x04200301ul && type != 0x04300301ul) ||
        header[4] != HEADER_SIZE || version > 1 || code == 0 || code > UINT16_MAX ||
        data > DATA_LIMIT || bss > DATA_LIMIT || entry >= code) {
        return 0;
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

static enum exec_status load_segment(struct vfs_table *table, uint16_t descriptor,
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

enum exec_status exec_foreground(struct vfs_table *table, uint16_t descriptor,
                                  uint16_t argc, const char *const *argv, uint16_t *exit_status)
{
    uint8_t startup[STARTUP_SIZE];
    struct aout_image image;
    uint16_t used = build_startup(argc, argv, startup);
    uint16_t code_segment;
    uint16_t data_segment;
    uint16_t stack;
    uint16_t index;
    enum exec_status status;

    if (used == 0) {
        return EXEC_BAD_ARGUMENTS;
    }
    status = read_exact(table, descriptor, transfer, HEADER_SIZE);
    if (status != EXEC_OK) {
        return status;
    }
    if (!decode_header(transfer, used, &image)) {
        return EXEC_BAD_IMAGE;
    }

    code_segment = arena_alloc(&kernel_arena,
                               (uint16_t)(((uint32_t)image.code_size + 15u) / 16u), EXEC_OWNER);
    if (code_segment == 0) {
        return EXEC_NO_MEMORY;
    }
    data_segment = arena_alloc(&kernel_arena, image.extent / 16u, EXEC_OWNER);
    if (data_segment == 0) {
        arena_release(&kernel_arena, code_segment, EXEC_OWNER);
        return EXEC_NO_MEMORY;
    }

    status = load_segment(table, descriptor, code_segment, image.code_size);
    if (status == EXEC_OK) {
        exec_clear(data_segment, image.extent);
        status = load_segment(table, descriptor, data_segment, image.data_size);
    }
    if (status == EXEC_OK) {
        stack = (image.extent - used) & 0xfffeu;
        for (index = 1; index <= argc; ++index) {
            set_word(startup + index * 2u, stack + get_word(startup + index * 2u));
        }
        exec_copy_to(data_segment, stack, startup, used);
        application_data = data_segment;
        application_extent = image.extent;
        previous_output = 0;
        *exit_status = exec_enter(code_segment, data_segment, image.entry, stack, image.stack_hint);
        application_data = 0;
    }
    arena_release(&kernel_arena, data_segment, EXEC_OWNER);
    arena_release(&kernel_arena, code_segment, EXEC_OWNER);
    return status;
}

/**
 * Write a near application buffer to stdout or stderr.
 * @return Bytes consumed, or a negative errno in AX.
 */
int16_t exec_write(uint16_t descriptor, uint16_t offset, uint16_t count, uint16_t segment)
{
    uint16_t remaining;
    uint16_t chunk;
    uint16_t index;
    uint8_t byte;

    if (descriptor != 1 && descriptor != 2) {
        return -EBADF;
    }
    if (count == 0) {
        return 0;
    }
    if (segment != application_data || offset >= application_extent ||
        count > application_extent - offset) {
        return -EFAULT;
    }
    if (count > INT16_MAX) {
        count = INT16_MAX;
    }
    remaining = count;
    while (remaining != 0) {
        chunk = remaining < sizeof transfer ? remaining : sizeof transfer;
        exec_copy_from(transfer, segment, offset, chunk);
        for (index = 0; index < chunk; ++index) {
            byte = transfer[index];
            if (byte == '\n' && previous_output != '\r') {
                console_file_byte('\r');
            }
            console_file_byte(byte);
            previous_output = byte;
        }
        offset += chunk;
        remaining -= chunk;
    }
    return (int16_t)count;
}
