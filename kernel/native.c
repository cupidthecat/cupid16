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

static Stream streams[HANDLES - FIRST];
static Stream *files[HANDLES];
static word image, limit, output;
static word executable_block;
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

static word open_file(word offset)
{
    word i;
    char path[LINE];
    if (pathname(offset, path))
        for (i = 0; i < HANDLES - FIRST; ++i) {
            Stream *s = streams + i;
            if (!s->refs) {
                s->ino = lookup(path, &s->node);
                if (!s->ino || s->node.type != FILE_NODE || !verify_file(&s->node))
                    break;
                s->pos = 0;
                return attach(s);
            }
        }
    return ERROR;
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
    for (i = FIRST; i < HANDLES; ++i)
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
    if (op == READ || op == WRITE) {
        if (!valid(offset, count))
            return ERROR;
        if (op == WRITE && (handle == 1 || handle == 2)) {
            if (count > SECTOR || !heap_get(image, offset, buffer.bytes, count))
                return ERROR;
            for (i = 0; i < count; ++i) {
                if (buffer.bytes[i] == '\n')
                    putch('\r');
                putch(buffer.bytes[i]);
            }
            return count;
        }
        if (op == READ && !handle) {
            if (!count)
                return 0;
            buffer.bytes[0] = (byte)key();
            return heap_put(image, offset, buffer.bytes, 1) ? 1 : ERROR;
        }
    }
    if (handle >= HANDLES || !(s = files[handle]))
        return ERROR;
    switch (op) {
    case READ:
        return read_file(s, offset, count);
    case SEEK:
        pos = ((dword)count << 16) | offset;
        if (pos > s->node.size)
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

static word status;

word program_status(void)
{
    return status;
}

void launch(const Node *node, const char *args)
{
    Program *p = &buffer.header.p;
    dword payload, total;
    word segment, skip;
    status = 126;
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
        clear(files, sizeof files);
        clear(streams, sizeof streams);
        executable_block = node->direct[0];
        status = enter_program(segment, limit, entry, ORIGIN + (word)payload);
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
