/** @file Run a foreground job with a locked segment and file table per program. */
#include "heap.h"
#include "native.h"
#include "pointer.h"

#define OWNER 2
#define HANDLES 8
#define FIRST 3

typedef struct {
    Node node;
    dword pos;
    word ino, refs;
} Stream;

/* kernel/program/entry.asm uses these six words at each stack switch. */
typedef struct {
    word sp, segment, ax, bx, cx, dx;
} Context;

typedef struct {
    Stream read_end, write_end;
    word pos, size;
    byte data[SECTOR];
} Pipe;

typedef struct {
    Context cpu;
    word image, limit, executable_block;
    Stream *files[HANDLES];
    Stream streams[HANDLES - FIRST + 1];
    Pipe *input, *output;
    int waiting, done;
    word status;
} Task;

static Task tasks[STAGES], *current;
static Pipe pipes[STAGES - 1];
static Stream keyboard, terminal, sink;
static word total_tasks, output;
static int output_error, interrupted;
static union {
    byte bytes[SECTOR];
    struct {
        Program p;
        word fix[(SECTOR - sizeof(Program)) / 2];
    } header;
} buffer;

word enter_program(Context *cpu);
void timer_start(void);
void timer_stop(void);

static int valid(word offset, word n)
{
    return offset <= current->limit && n <= current->limit - offset;
}

static int pathname(word offset, char *path)
{
    char name[LINE];
    word i, n;
    if (offset >= current->limit)
        return 0;
    n = current->limit - offset;
    if (n > LINE)
        n = LINE;
    if (!heap_get(current->image, offset, name, n) || !name[0])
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
        if (!current->files[i]) {
            current->files[i] = stream;
            ++stream->refs;
            return i;
        }
    return ERROR;
}

static Stream *reader(const char *path)
{
    word i;
    for (i = 0; i < sizeof current->streams / sizeof current->streams[0]; ++i) {
        Stream *s = current->streams + i;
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
            !heap_put(current->image, offset, buffer.bytes + start, n))
            return ERROR;
        s->pos += n;
    }
    return n;
}

static int fill(word index, byte *dest, word n)
{
    return heap_get(current->image, output + index * SECTOR, dest, n);
}

/* An open reader must never follow a sector recycled by a subsequent save.
   Each running program owns its first block exclusively. */
static int running(const Node *node)
{
    word i;
    if (node->size)
        for (i = 0; i < total_tasks; ++i)
            if (tasks[i].executable_block == node->direct[0])
                return 1;
    return 0;
}

static int replaceable(const char *path)
{
    Node old;
    word i, j, ino = lookup(path, &old);
    if (!ino || old.type != FILE_NODE || running(&old))
        return 0;
    for (i = 0; i < total_tasks; ++i)
        for (j = 0; j < HANDLES; ++j) {
            Stream *s = tasks[i].files[j];
            if (s && s->ino == ino)
                return 0;
        }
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

/* No successful call returns more than 512. A waiting task keeps the
   request registers and retries when another task makes progress. */
#define WAIT 65534U

static word pipe_write(Pipe *p, word offset, word n)
{
    if (!n)
        return 0;
    if (!p->read_end.refs)
        return ERROR;
    if (p->size)
        return WAIT;
    if (!heap_get(current->image, offset, p->data, n))
        return ERROR;
    p->pos = 0;
    p->size = n;
    return n;
}

static word pipe_read(Pipe *p, word offset, word n)
{
    if (!p->size && n && p->write_end.refs)
        return WAIT;
    if (n > p->size)
        n = p->size;
    if (n && !heap_put(current->image, offset, p->data + p->pos, n))
        return ERROR;
    p->pos += n;
    p->size -= n;
    return n;
}

static word native_call(word op, word handle, word count, word offset)
{
    word i;
    Stream *s;
    dword pos;
    if (op == OPEN)
        return open_file(offset);
    if (op == CREATE || op == REPLACE)
        return save_file(handle, offset, count, op == REPLACE);
    if (handle >= HANDLES || !(s = current->files[handle]))
        return ERROR;
    switch (op) {
    case WRITE:
        if (current->output && s == &current->output->write_end)
            return count <= SECTOR && valid(offset, count)
                       ? pipe_write(current->output, offset, count)
                       : ERROR;
        if (s != &terminal && s != &sink)
            return ERROR;
        if (count > SECTOR || !valid(offset, count) ||
            !heap_get(current->image, offset, buffer.bytes, count)) {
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
        if (current->input && s == &current->input->read_end)
            return pipe_read(current->input, offset, count);
        if (s == &keyboard) {
            if (!count)
                return 0;
            if (!key_ready())
                return WAIT;
            buffer.bytes[0] = (byte)key();
            if (buffer.bytes[0] == 3) {
                interrupted = 1;
                return ERROR;
            }
            if (buffer.bytes[0] == 4)
                return 0;
            if (buffer.bytes[0] == 13)
                buffer.bytes[0] = '\n';
            return heap_put(current->image, offset, buffer.bytes, 1) ? 1 : ERROR;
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
        current->files[handle] = 0;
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
        if (!heap_put(current->image, dest, src + skip, n - skip))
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
        if (at < prev || at > dest - 2 || !heap_put(current->image, at, &segment, 2))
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

int job_interrupted(void)
{
    return interrupted;
}

static int prepare(const Node *node, const char *args)
{
    Program *p = &buffer.header.p;
    dword payload, total;
    word skip;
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
    current->limit = ((word)total + 15) & ~15U;
    current->image = heap_alloc(OWNER + (word)(current - tasks), current->limit);
    if (!current->image) {
        print("Need ");
        number(current->limit);
        print(" free bytes for this program\n");
        return 0;
    }
    current->cpu.segment = heap_lock(current->image);
    if (current->cpu.segment && load(node, current->cpu.segment, skip)) {
        word resource = ORIGIN + p->code + p->data;
        word length = p->resources;
        current->cpu.ax = p->entry;
        current->cpu.bx = current->limit;
        current->cpu.cx = ORIGIN + (word)payload;
        clear(buffer.bytes, ORIGIN);
        memcpy(buffer.bytes + 4, &resource, 2);
        memcpy(buffer.bytes + 6, &length, 2);
        copy((char *)buffer.bytes + ARGUMENT, args);
        heap_put(current->image, 0, buffer.bytes, ORIGIN);
        current->executable_block = node->direct[0];
        return 1;
    }
invalid:
    print("Invalid or damaged Cupid16 program\n");
    return 0;
}

static void connect(word handle, Stream *s)
{
    current->files[handle] = s;
    ++s->refs;
}

static void close_all(void)
{
    word i;
    for (i = 0; i < HANDLES; ++i)
        if (current->files[i]) {
            --current->files[i]->refs;
            current->files[i] = 0;
        }
}

/* Enter user code once per turn. A tick saves the task at the interrupted
   instruction. A service always runs to completion on the kernel stack. */
static int step(void)
{
    Context *cpu = &current->cpu;
    word result;
    if (!current->waiting) {
        switch (enter_program(cpu)) {
        case 0:
            current->status = cpu->ax;
            current->done = 1;
            close_all();
            return 1;
        case 2:
            return 1;
        }
    }
    result = native_call(cpu->ax, cpu->bx, cpu->cx, cpu->dx);
    current->waiting = result == WAIT;
    if (current->waiting)
        return 0;
    cpu->ax = result;
    return 1;
}

static void schedule(void)
{
    int progress;
    word left = total_tasks, i;
    timer_start();
    while (left && !interrupted) {
        progress = 0;
        for (i = 0; i < total_tasks; ++i) {
            current = tasks + i;
            if (current->done)
                continue;
            if (break_pending()) {
                interrupted = 1;
                break;
            }
            progress |= step();
            if (interrupted)
                break;
            if (current->done)
                --left;
        }
        if (!progress && !interrupted)
            sleep_tick();
    }
    timer_stop();
    program_status = 0;
    for (i = 0; i < total_tasks; ++i) {
        current = tasks + i;
        if (!current->done)
            close_all();
        if (current->status)
            program_status = current->status;
    }
    if (interrupted) {
        program_status = 130;
        print("^C\n");
    }
}

static const char *run(Redirect *io, const char *line)
{
    const char *error;
    word i, n = 0;
    Stream *source = &keyboard;
    Pipe *next = pipes;
    int redirected = io && *io->output;
    program_status = 1;
    if (line) {
        /* The built-in line fits in the first pipe, including LF. */
        while (*line)
            next->data[n++] = *line++;
        next->data[n++] = '\n';
        next->size = n;
    } else if (io && *io->input) {
        current = tasks;
        source = reader(io->input);
        if (!source)
            return "Cannot read input";
    }
    if (redirected) {
        error = start_output(io->output, io->append, running);
        if (error)
            return error;
    }
    output_error = 0;
    for (i = 0; i < total_tasks; ++i) {
        current = tasks + i;
        if (i || line) {
            current->input = next++;
            source = &current->input->read_end;
        }
        connect(0, source);
        if (i + 1 < total_tasks) {
            current->output = next;
            connect(1, &next->write_end);
        } else
            connect(1, redirected ? &sink : &terminal);
        connect(2, &terminal);
    }
    mouse_close();
    schedule();
    mouse_open();
    if (!redirected)
        return 0;
    error = finish_output(!program_status && !output_error);
    if (program_status && !interrupted && !error && !output_error)
        return "Command failed. Output discarded.";
    return output_error ? "Invalid output buffer. Original unchanged." : error;
}

void pipeline(Stage *stages, word count, Redirect *io, const char *line)
{
    const char *error;
    word i;
    interrupted = 0;
    program_status = 126;
    if (!count || count + (line != 0) > STAGES)
        return;
    total_tasks = count;
    clear(tasks, count * sizeof(Task));
    clear(pipes, (count - 1 + (line != 0)) * sizeof(Pipe));
    for (i = 0; i < count; ++i) {
        current = tasks + i;
        if (!prepare(&stages[i].node, stages[i].args))
            goto release;
    }
    error = run(io, line);
    if (error) {
        if (!program_status)
            program_status = 1;
        print(error);
        print("\n");
    }
release:
    for (i = 0; i < count; ++i) {
        if (tasks[i].cpu.segment)
            heap_unlock(tasks[i].image);
        if (tasks[i].image)
            heap_free(OWNER + i, tasks[i].image);
    }
}

void launch(const Node *node, const char *args, Redirect *io)
{
    Stage first;
    first.node = *node;
    first.args = args;
    pipeline(&first, 1, io, 0);
}
