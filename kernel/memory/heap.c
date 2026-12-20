/** @file Manage conventional memory above the kernel with stable handles. */
#include "heap.h"

#define BASE 0x2000
#define SLOTS 128

/* The list follows physical address order. Zero terminates it. */
typedef struct {
    word segment, bytes, owner;
    byte next, locks;
} Block;

static Block blocks[SLOTS + 1];
static word top;

void segment_copy(word to, word dst, word from, word src, word size);
word data_segment(void);

void heap_init(word kb)
{
    top = (kb < 128 ? 128 : kb > 640 ? 640 : kb) << 6;
}

static word after(word i)
{
    return blocks[i].segment + ((blocks[i].bytes - 1) >> 4) + 1;
}

void heap_stats(dword *total, dword *largest)
{
    word pos = BASE, i = blocks[0].next;
    *total = *largest = 0;
    for (;;) {
        dword gap = (dword)((i ? blocks[i].segment : top) - pos) << 4;
        *total += gap;
        if (gap > *largest)
            *largest = gap;
        if (!i)
            return;
        pos = after(i);
        i = blocks[i].next;
    }
}

/* Pack toward low addresses. Forward copies also work for overlapping blocks.
   A locked block starts a new region and stays at its original address. */
static int place(word slot, word bytes, int compact)
{
    word pos = BASE, prev = 0, i, need = ((bytes - 1) >> 4) + 1;
    for (;;) {
        i = blocks[prev].next;
        if ((i ? blocks[i].segment : top) - pos >= need) {
            blocks[slot].segment = pos;
            blocks[slot].bytes = bytes;
            blocks[slot].next = i;
            blocks[prev].next = slot;
            return 1;
        }
        if (!i)
            return 0;
        if (compact && !blocks[i].locks && blocks[i].segment != pos) {
            segment_copy(pos, 0, blocks[i].segment, 0, blocks[i].bytes);
            blocks[i].segment = pos;
        }
        pos = after(i);
        prev = i;
    }
}

word heap_alloc(word owner, word bytes)
{
    word i;
    if (!owner || !bytes)
        return 0;
    for (i = 1; i <= SLOTS; ++i) {
        if (!blocks[i].owner) {
            if (!place(i, bytes, 0) && !place(i, bytes, 1))
                return 0;
            blocks[i].owner = owner;
            return i;
        }
    }
    return 0;
}

word heap_lock(word handle)
{
    if (handle > SLOTS || !blocks[handle].owner || blocks[handle].locks == 255)
        return 0;
    ++blocks[handle].locks;
    return blocks[handle].segment;
}

int heap_unlock(word handle)
{
    if (handle > SLOTS || !blocks[handle].locks)
        return 0;
    --blocks[handle].locks;
    return 1;
}

int heap_free(word owner, word handle)
{
    word i = 0;
    if (!owner || handle > SLOTS || blocks[handle].owner != owner || blocks[handle].locks)
        return 0;
    while (blocks[i].next != handle)
        i = blocks[i].next;
    blocks[i].next = blocks[handle].next;
    blocks[handle].owner = 0;
    return 1;
}

void heap_release(word owner)
{
    word i;
    for (i = 1; i <= SLOTS; ++i)
        if (blocks[i].owner == owner)
            heap_free(owner, i);
}

static int access_block(word h, word offset, const void *buf, word size, int write)
{
    word seg;
    if (h > SLOTS || offset > blocks[h].bytes || size > blocks[h].bytes - offset ||
        (word)buf > 65535U - (size ? size - 1 : 0))
        return 0;
    seg = heap_lock(h);
    if (!seg)
        return 0;
    if (write)
        segment_copy(seg, offset, data_segment(), (word)buf, size);
    else
        segment_copy(data_segment(), (word)buf, seg, offset, size);
    return heap_unlock(h);
}

int heap_get(word h, word offset, void *dest, word size)
{
    return access_block(h, offset, dest, size, 0);
}

int heap_put(word h, word offset, const void *src, word size)
{
    return access_block(h, offset, src, size, 1);
}
