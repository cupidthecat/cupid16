/** @file Exercise real segment moves in a separate test kernel. */
#include "heap.h"
#include "document.h"

static byte pattern[4095], result[4095];

static int exercise(void)
{
    word i, a, b, c, seg, d;
    dword total, largest;
    heap_init(136);
    a = heap_alloc(1, 1024);
    b = heap_alloc(2, sizeof pattern);
    c = heap_alloc(1, 1024);
    if (!a || !b || !c || heap_alloc(1, 2049))
        return 0;
    for (i = 0; i < sizeof pattern; ++i)
        pattern[i] = (byte)(i ^ (i >> 8));
    if (!heap_put(b, 0, pattern, sizeof pattern) || heap_put(b, 4095, pattern, 1) ||
        heap_get(b, 1, result, 65535U) || heap_lock(0) || heap_unlock(b) || heap_free(1, b) ||
        heap_alloc(0, 1) || heap_alloc(1, 0))
        return 0;
    seg = heap_lock(b);
    if (!seg || heap_lock(b) != seg || !heap_unlock(b) || heap_free(2, b))
        return 0;
    heap_release(1);
    heap_stats(&total, &largest);
    if (total != 4096 || largest != 3072 || heap_alloc(1, 4096) || !heap_unlock(b))
        return 0;
    d = heap_alloc(1, 4096);
    if (!d || heap_lock(b) != seg - 64 || !heap_unlock(b) ||
        !heap_get(b, 0, result, sizeof result))
        return 0;
    if (!same_bytes(pattern, result, sizeof pattern))
        return 0;
    result[sizeof result - 1] ^= 1;
    if (same_bytes(pattern, result, sizeof pattern) ||
        !same_bytes(pattern, result, sizeof pattern - 1))
        return 0;
    result[0] ^= 1;
    if (same_bytes(pattern, result, 1) || !same_bytes(pattern, result, 0))
        return 0;
    heap_release(1);
    heap_release(2);
    heap_stats(&total, &largest);
    return total == 8192 && largest == 8192 && !heap_lock(b);
}

/* Fill a document entirely from the heap, crossing sector and allocation
   boundaries. Unlike ordinary typing, this also exercises every byte value. */
static int edit_blocks(void)
{
    dword i, pos, total, largest;
    char path[] = "/home/me/bytes";
    if (!doc_open(0, 0))
        return 0;
    for (i = 0; i < 8192; ++i)
        if (doc_change(i, (byte)i))
            return 0;
    if (!doc_change(i, 'x') || doc_size() != i || doc_byte(i - 1) != 255)
        return 0;
    if (!doc_line_start(i, &pos) || pos != 7947 || doc_save(path, 1))
        return 0;
    heap_stats(&total, &largest);
    if (total != 8192 || largest != total)
        return 0;
    for (i = 0; i < 384; ++i) {
        const char *error = doc_change(0, 'x');
        if (error)
            break;
    }
    if (i != 383 || doc_size() != 8192 + i || doc_byte(i) != 0)
        return 0;
    doc_close();
    return 1;
}

void main16(word drive, word start, word count, word kb)
{
    if (kb < 136 || !exercise()) {
        print("Heap failed\n");
        return;
    }
    print("Heap passed\n");
    if (!mount(drive, start, count) || !writable_mount(0) || !edit_blocks()) {
        print("Document failed\n");
        return;
    }
    print("Document passed\n");
}
