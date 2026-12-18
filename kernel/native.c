/** @file Load one native program into a locked block and serve its file handles. */
#include "heap.h"
#include "native.h"

#define OWNER 2
#define HANDLES 8
#define FIRST 3

typedef struct {
    Node node;
    dword pos;
    word ino, refs;
} Stream;

/* One extra reader leaves all five OPEN slots free with redirected input. */
static Stream streams[HANDLES - FIRST + 1], keyboard, terminal, sink;
static Stream *files[HANDLES];
static word image, limit, output;
static word executable_block;
static int output_error;
static union {
    byte bytes[SECTOR];
    struct {
        Program p;
        word fix[(SECTOR - sizeof(Program)) / 2];
    } header;
} buffer;

word enter_program(word segment, word top, word entry, word zero_start);

static int valid(word offset, word n)
{
    return offset <= limit && n <= limit - offset;
}

static int pathname(word offset, char *path)
{
    char name[LINE];
    word i, n;
    if (offset >= limit)
        return 0;
    n = limit - offset;
    if (n > LINE)
        n = LINE;
    if (!heap_get(image, offset, name, n) || !name[0])
        return 0;
    for (i = 0; i < n; ++i)
        if (!name[i])
            return path_for(name, path);
    return 0;
}

static word attach(Stream *stream)
{
    word i;
    for (i = FIRST; i < HANDLES; ++i)
        if (!files[i]) {
            files[i] = stream;
            ++stream->refs;
            return i;
        }
    return ERROR;
}

static Stream *reader(const char *path)
{
    word i;
    for (i = 0; i < sizeof streams / sizeof streams[0]; ++i) {
        Stream *s = streams + i;
        if (!s->refs) {
            s->ino = lookup(path, &s->node);
            if (!s->ino || s->node.type != FILE_NODE || !verify_file(&s->node))
                break;
            s->pos = 0;
            return s;
        }
    }
    return 0;
}

static word open_file(word offset)
{
    char path[LINE];
    Stream *s = pathname(offset, path) ? reader(path) : 0;
    return s ? attach(s) : ERROR;
}

/* Reads stop at a sector boundary. A duplicate sees the same file position. */
static word read_file(Stream *s, word offset, word n)
{
    word start = (word)s->pos & (SECTOR - 1);
    dword left = s->node.size - s->pos;
    if (n > left)
        n = (word)left;
    if (n > SECTOR - start)
        n = SECTOR - start;
    if (n) {
        if (!read_block(&s->node, (word)(s->pos >> 9), buffer.bytes) ||
            !heap_put(image, offset, buffer.bytes + start, n))
            return ERROR;
        s->pos += n;
    }
    return n;
}

static int fill(word index, byte *dest, word n)
{
    return heap_get(image, output + index * SECTOR, dest, n);
}

/* An open reader must never follow a sector recycled by a subsequent save.
   The running image is nonempty and owns its first block exclusively. */
static int replaceable(const char *path)
{
    Node old;
    word i, ino = lookup(path, &old);
    if (!ino || old.type != FILE_NODE || (old.size && old.direct[0] == executable_block))
        return 0;
    for (i = 0; i < HANDLES; ++i)
        if (files[i] && files[i]->ino == ino)
            return 0;
    return 1;
}

static word save_file(word name, word offset, word size, int replace)
{
    char path[LINE];
    Save input;
    const char *error;
    if (!valid(offset, size) || !pathname(name, path) || editing(path) ||
        (replace && !replaceable(path)))
        return ERROR;
    clear(&input, sizeof input);
    input.fill = fill;
    input.size = size;
    input.create_only = !replace;
    output = offset;
    error = store(path, &input);
    if (!error)
        return 0;
    print(error);
    print("\n");
    return ERROR;
}

word native_call(word op, word handle, word count, word offset)
{
    word i;
    Stream *s;
    dword pos;
    if (op == OPEN)
        return open_file(offset);
    if (op == CREATE || op == REPLACE)
        return save_file(handle, offset, count, op == REPLACE);
    if (handle >= HANDLES || !(s = files[handle]))
        return ERROR;
    switch (op) {
    case WRITE:
        if (s != &terminal && s != &sink)
            return ERROR;
        if (count > SECTOR || !valid(offset, count) ||
            !heap_get(image, offset, buffer.bytes, count)) {
            if (s == &sink)
                output_error = 1;
            return ERROR;
        }
        if (s == &sink)
            return write_output(buffer.bytes, count) ? count : ERROR;
        for (i = 0; i < count; ++i) {
            if (buffer.bytes[i] == '\n')
                putch('\r');
            putch(buffer.bytes[i]);
        }
        return count;
    case READ:
        if (!valid(offset, count))
            return ERROR;
        if (s == &keyboard) {
            if (!count)
                return 0;
            buffer.bytes[0] = (byte)key();
            if (buffer.bytes[0] == 4)
                return 0;
            if (buffer.bytes[0] == 13)
                buffer.bytes[0] = '\n';
            return heap_put(image, offset, buffer.bytes, 1) ? 1 : ERROR;
        }
        return s->ino ? read_file(s, offset, count) : ERROR;
    case SEEK:
        pos = ((dword)count << 16) | offset;
        if (!s->ino || pos > s->node.size)
            return ERROR;
        s->pos = pos;
        return 0;
    case DUP:
        return attach(s);
    case CLOSE:
        files[handle] = 0;
        --s->refs;
        return 0;
    }
    return ERROR;
}

/* Keep the fixup table in the first sector while streaming the payload.
   A fixup replaces a whole word with the program's segment. */
static int load(const Node *node, word segment, word skip)
{
    byte block[SECTOR];
    const byte *src = buffer.bytes;
    word sum = 0, i = 0, dest = ORIGIN, n, prev = ORIGIN;
    dword left = node->size;
    while (left) {
        n = left > SECTOR ? SECTOR : (word)left;
        if (i && !read_block(node, i, block))
            return 0;
        sum = checksum(sum, src, n);
        if (!heap_put(image, dest, src + skip, n - skip))
            return 0;
        dest += n - skip;
        skip = 0;
        src = block;
        ++i;
        left -= n;
    }
    if (sum != node->sum)
        return 0;
    for (i = 0; i < buffer.header.p.relocations; ++i) {
        word at = buffer.header.fix[i];
        if (at < prev || at > dest - 2 || !heap_put(image, at, &segment, 2))
            return 0;
        prev = at + 2;
    }
    return 1;
}

int program_name(const char *name)
{
    const char *end = name;
    while (*end)
        ++end;
    return end - name > 4 && equal(end - 4, ".c16");
}

word program_status;

static const char *run(word segment, word entry, word zero, Redirect *io)
{
    const char *error;
    program_status = 1;
    clear(files, sizeof files);
    clear(streams, sizeof streams);
    files[0] = io && *io->input ? reader(io->input) : &keyboard;
    if (!files[0])
        return "Cannot read input";
    files[0]->refs = 1;
    terminal.refs = 2;
    files[1] = files[2] = &terminal;
    if (io && *io->output) {
        error = start_output(io->output, io->append, executable_block);
        if (error)
            return error;
        files[1] = &sink;
        sink.refs = terminal.refs = 1;
        output_error = 0;
    }
    program_status = enter_program(segment, limit, entry, zero);
    if (!io || !*io->output)
        return 0;
    error = finish_output(!program_status && !output_error);
    if (program_status && !error && !output_error)
        return "Command failed. Output discarded.";
    return output_error ? "Invalid output buffer. Original unchanged." : error;
}

void launch(const Node *node, const char *args, Redirect *io)
{
    Program *p = &buffer.header.p;
    const char *error;
    dword payload, total;
    word segment, skip;
    program_status = 126;
    if (node->type != FILE_NODE || node->size < sizeof *p || !read_block(node, 0, buffer.bytes))
        goto invalid;
    if (!same_bytes(p->magic, "C16X", 4) || p->version != 1 ||
        p->relocations > sizeof buffer.header.fix / 2 || p->stack < MIN_STACK ||
        p->entry < ORIGIN || p->entry - ORIGIN >= p->code)
        goto invalid;
    skip = sizeof *p + p->relocations * 2;
    payload = (dword)p->code + p->data + p->resources;
    total = ORIGIN + payload + p->zero + p->stack;
    if (total > 65520UL || payload + skip != node->size)
        goto invalid;
    limit = ((word)total + 15) & ~15U;
    image = heap_alloc(OWNER, limit);
    if (!image) {
        print("Need ");
        number(limit);
        print(" free bytes for this program\n");
        return;
    }
    segment = heap_lock(image);
    if (segment && load(node, segment, skip)) {
        word entry = p->entry;
        word resource = ORIGIN + p->code + p->data;
        word length = p->resources;
        clear(buffer.bytes, ORIGIN);
        memcpy(buffer.bytes + 4, &resource, 2);
        memcpy(buffer.bytes + 6, &length, 2);
        copy((char *)buffer.bytes + ARGUMENT, args);
        heap_put(image, 0, buffer.bytes, ORIGIN);
        executable_block = node->direct[0];
        error = run(segment, entry, ORIGIN + (word)payload, io);
        if (error) {
            if (!program_status)
                program_status = 1;
            print(error);
            print("\n");
        }
        heap_unlock(image);
        heap_free(OWNER, image);
        return;
    }
    if (segment)
        heap_unlock(image);
    heap_free(OWNER, image);
invalid:
    print("Invalid or damaged Cupid16 program\n");
}
