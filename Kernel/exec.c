#include "exec.h"
#include "arena.h"
#include "syscall.h"

#define EXEC_OWNER 0x4558u
#define HEADER_SIZE 32u
#define STARTUP_SIZE 112u
#define MIN_STARTUP_SIZE 6u
#define DEFAULT_HEAP 4096u
#define DEFAULT_STACK 4096u
#define STACK_FLOOR 256u
#define DATA_LIMIT 0xfff0ul

struct aout_image {
    uint16_t code_size;
    uint16_t data_size;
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

extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *data, uint16_t count);
extern void exec_copy_from(void *data, uint16_t segment, uint16_t offset, uint16_t count);
extern void exec_copy_between(uint16_t destination, uint16_t destination_offset,
                              uint16_t source, uint16_t source_offset, uint16_t count);
extern void exec_clear(uint16_t segment, uint16_t count);
extern uint16_t exec_enter(uint16_t code, uint16_t data, uint16_t entry,
                           uint16_t stack, uint16_t stack_hint);
extern _Noreturn void exec_restart(uint16_t code, uint16_t data, uint16_t entry,
                                   uint16_t stack, uint16_t stack_hint);

static uint8_t transfer[512];
static struct exec_image foreground;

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

    status = load_segment(table, descriptor, image->code_segment, header.code_size);
    if (status == EXEC_OK) {
        exec_clear(image->data_segment, header.extent);
        status = load_segment(table, descriptor, image->data_segment, header.data_size);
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

static void set_memory(const struct exec_image *image)
{
    syscall_set_memory(image->data_segment, image->extent, image->data_end,
                       image->stack - image->stack_hint);
}

_Noreturn void exec_replace(const struct exec_image *image)
{
    release_image(&foreground);
    foreground = *image;
    set_memory(&foreground);
    exec_restart(foreground.code_segment, foreground.data_segment, foreground.entry,
                 foreground.stack, foreground.stack_hint);
}

enum exec_status exec_foreground(struct vfs_table *table, uint16_t descriptor,
                                  uint16_t argc, const char *const *argv, uint16_t *exit_status)
{
    uint8_t startup[STARTUP_SIZE];
    const struct startup_source source = {startup, 0, 0, build_startup(argc, argv, startup)};
    enum exec_status status = load_image(table, descriptor, &source, &foreground);

    if (status != EXEC_OK) {
        return status;
    }
    syscall_begin(table, transfer);
    set_memory(&foreground);
    *exit_status = exec_enter(foreground.code_segment, foreground.data_segment, foreground.entry,
                              foreground.stack, foreground.stack_hint);
    syscall_end();
    release_image(&foreground);
    return EXEC_OK;
}
