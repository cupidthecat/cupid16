/** @file Keep original ranges on disk and insertions in movable blocks. */
#include "document.h"
#include "heap.h"

#define OWNER 1
#define PIECES 384
#define CHUNK 2048
#define INVALID 0xffffffffUL

typedef struct {
    dword start, length;
    word handle;
} Piece;

static Piece pieces[PIECES];
static word count, tail, filled;
static Node original;
static int detached;
/* Full sectors before the first edit still match the recovery file.
   MAX_BLOCKS means the whole draft, including a short last sector, matches. */
static word stable;
static dword length;
/* Four slots cover the viewport even when the text starts mid-sector. */
static byte cache[4][SECTOR];
static word cached[4];
static dword known_start, known_end;
word previous_line(const byte *buf, word n);
static word last;
static dword first;

void doc_close(void)
{
    heap_release(OWNER);
    count = tail = filled = stable = 0;
    length = 0;
    cached[0] = cached[1] = cached[2] = cached[3] = 0xffff;
    last = PIECES;
    known_start = INVALID;
}

static void reset(const Node *node)
{
    doc_close();
    original.size = original.sum = 0;
    detached = 0;
    if (node && node->size) {
        original = *node;
        pieces[0].handle = 0;
        pieces[0].start = 0;
        pieces[0].length = length = node->size;
        count = 1;
    }
}

int doc_open(const Node *source, int recovered)
{
    if (source && (source->type != FILE_NODE || !verify_file(source)))
        return 0;
    reset(source);
    detached = recovered;
    if (recovered)
        stable = MAX_BLOCKS;
    return 1;
}

dword doc_size(void)
{
    return length;
}

/* At a boundary choose the next piece. At EOF the index equals count. */
static word locate(dword *pos)
{
    word i = 0;
    while (i < count && *pos >= pieces[i].length)
        *pos -= pieces[i++].length;
    return i;
}

static byte *sector_at(dword pos)
{
    word index = (word)(pos >> 9), slot = index & 3;
    if (cached[slot] != index) {
        cached[slot] = 0xffff;
        if (!read_block(&original, index, cache[slot]))
            return 0;
        cached[slot] = index;
    }
    return cache[slot];
}

/* Search backward a sector at a time. Keep the most recent line prefix
   so repeated vertical moves on a wrapped line don't reread the file. */
int doc_line_start(dword pos, dword *start)
{
    dword end = pos, skip = pos;
    word i;
    byte buf[SECTOR];
    if (pos > length)
        return 0;
    i = locate(&skip);
    if (pos >= known_start && pos <= known_end) {
        *start = known_start;
        return 1;
    }
    while (pos) {
        byte *data;
        word n, found;
        dword last_byte;
        if (!skip)
            skip = pieces[--i].length;
        last_byte = pieces[i].start + skip - 1;
        n = ((word)last_byte & (SECTOR - 1)) + 1;
        if (n > skip)
            n = (word)skip;
        if (pieces[i].handle) {
            if (!heap_get(pieces[i].handle, (word)last_byte + 1 - n, buf, n))
                return 0;
            data = buf;
        } else {
            data = sector_at(last_byte);
            if (!data)
                return 0;
            data += ((word)last_byte & (SECTOR - 1)) + 1 - n;
        }
        found = previous_line(data, n);
        pos -= n;
        if (found) {
            pos += found;
            break;
        }
        skip -= n;
    }
    *start = known_start = pos;
    known_end = end;
    return 1;
}

static int read_range(const Piece *piece, dword offset, byte *out, word n)
{
    dword pos = piece->start + offset;
    if (piece->handle)
        return heap_get(piece->handle, (word)pos, out, n);
    while (n) {
        byte *data = sector_at(pos);
        word within = (word)pos & (SECTOR - 1);
        word amount = SECTOR - within;
        if (!data)
            return 0;
        if (amount > n)
            amount = n;
        memcpy(out, data + within, amount);
        n -= amount;
        pos += amount;
        out += amount;
    }
    return 1;
}

int doc_byte(dword pos)
{
    byte ch;
    word i;
    if (pos >= length)
        return -1;
    if (last >= count || pos < first || pos - first >= pieces[last].length) {
        dword offset = pos;
        last = locate(&offset);
        first = pos - offset;
    }
    i = last;
    pos -= first;
    if (!pieces[i].handle) {
        byte *data = sector_at(pieces[i].start + pos);
        return data ? data[(word)(pieces[i].start + pos) & (SECTOR - 1)] : -1;
    }
    return read_range(&pieces[i], pos, &ch, 1) ? ch : -1;
}

static int fill_block(word index, byte *out, word n)
{
    dword pos = (dword)index << 9;
    word i = locate(&pos);
    int same = i < count && !pieces[i].handle && pieces[i].length - pos >= n &&
               pieces[i].start + pos == ((dword)index << 9);
    while (n && i < count) {
        dword left = pieces[i].length - pos;
        word amount = left < n ? (word)left : n;
        if (!read_range(&pieces[i++], pos, out, amount))
            return 0;
        out += amount;
        n -= amount;
        pos = 0;
    }
    /* After recovery the ranges refer to the draft, not the saved file. */
    return n ? 0 : same && !detached ? UNCHANGED : 1;
}

static void make_room(word index)
{
    word i;
    for (i = count; i > index; --i)
        pieces[i] = pieces[i - 1];
    ++count;
}

/* A negative character removes one byte. Reserve all space before splitting
   a range so a rejected keystroke leaves the previous edit intact. */
const char *doc_change(dword pos, int ch)
{
    word i, j, extra;
    int extend;
    byte b = (byte)ch;
    if (pos > length || (ch < 0 && pos == length))
        return "Outside document";
    if (ch >= 0 && length >= MAX_BLOCKS * 512UL)
        return "File full (132 KiB)";
    if (pos >> 9 < stable)
        stable = (word)(pos >> 9);
    last = PIECES;
    known_start = INVALID;
    i = locate(&pos);
    extend = ch >= 0 && !pos && i && tail && filled < CHUNK && pieces[i - 1].handle == tail &&
             pieces[i - 1].start + pieces[i - 1].length == filled;
    if (ch < 0 && pos && pos + 1 == pieces[i].length) {
        --pieces[i].length;
        --length;
        return 0;
    }
    extra = (pos != 0) + (ch >= 0 && !extend);
    if (count + extra > PIECES)
        return "Edit table full. Save to continue.";
    if (ch >= 0) {
        if (!tail || filled == CHUNK) {
            word h = heap_alloc(OWNER, CHUNK);
            if (!h)
                return "Need 2048 free bytes. Save or close.";
            tail = h;
            filled = 0;
        }
        if (!heap_put(tail, filled, &b, 1))
            return "Cannot store edit";
    }
    if (pos) {
        make_room(i + 1);
        pieces[i + 1] = pieces[i];
        pieces[i].length = pos;
        ++i;
        pieces[i].start += pos;
        pieces[i].length -= pos;
    }
    if (ch < 0) {
        ++pieces[i].start;
        if (!--pieces[i].length) {
            --count;
            for (j = i; j < count; ++j)
                pieces[j] = pieces[j + 1];
        }
        --length;
    } else {
        if (extend)
            ++pieces[i - 1].length;
        else {
            make_room(i);
            pieces[i].handle = tail;
            pieces[i].start = filled;
            pieces[i].length = 1;
        }
        ++filled;
        ++length;
    }
    return 0;
}

static int draft_block(word index, byte *out, word n)
{
    if (!fill_block(index, out, n))
        return 0;
    return index < stable ? UNCHANGED : 1;
}

const char *doc_checkpoint(Draft *record)
{
    Node saved;
    Save input;
    const char *error;
    if (!detached) {
        record->original_size = original.size;
        record->original_sum = original.sum;
    }
    clear(&input, sizeof input);
    input.size = length;
    input.fill = draft_block;
    input.saved = &saved;
    input.use_draft = stable == MAX_BLOCKS;
    error = write_draft(record, &input);
    if (!error && detached) {
        /* The old draft sectors are now free. Switch all ranges at once. */
        reset(&saved);
        detached = 1;
    }
    if (!error)
        stable = MAX_BLOCKS;
    return error;
}

const char *doc_save(char *path, int create_only)
{
    Node saved;
    Save input;
    const char *error;
    input.source = 0;
    input.line = 0;
    input.size = length;
    input.fill = fill_block;
    input.saved = &saved;
    input.create_only = create_only;
    input.use_draft = stable == MAX_BLOCKS;
    error = store(path, &input);
    if (!error)
        reset(&saved);
    return error;
}
