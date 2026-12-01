#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

#define ALIGNMENT _Alignof(max_align_t)

struct block {
    _Alignas(max_align_t) size_t size;
    struct block *next_free;
};

static struct block *free_list;

/** Return the header address immediately after this block's payload. */
static struct block *next_block(struct block *block)
{
    return (struct block *)((uint8_t *)(block + 1) + block->size);
}

/** Round up a nonzero request without overflowing size_t. */
static size_t aligned_size(size_t size)
{
    if (size > SIZE_MAX - (ALIGNMENT - 1u)) {
        errno = ENOMEM;
        return 0;
    }
    return (size + ALIGNMENT - 1u) & ~(ALIGNMENT - 1u);
}

/** Split off a remainder large enough for another header and payload. */
static struct block *split_block(struct block *block, size_t size)
{
    size_t remaining = block->size - size;
    struct block *tail;

    if (remaining < sizeof *block + ALIGNMENT) {
        return 0;
    }
    block->size = size;
    tail = next_block(block);
    tail->size = remaining - sizeof *tail;
    return tail;
}

/** Extend the logical heap without wrapping a near address. */
static int extend_heap(uintptr_t end, size_t extra)
{
    if (extra > UINTPTR_MAX - end) {
        errno = ENOMEM;
        return -1;
    }
    return brk((void *)(end + extra));
}

/** Reserve one aligned block at the current break. */
static void *new_block(size_t size)
{
    uintptr_t end = (uintptr_t)sbrk(0);
    size_t padding = (ALIGNMENT - end % ALIGNMENT) % ALIGNMENT;
    struct block *block;

    if (end == UINTPTR_MAX) {
        return 0;
    }
    if (padding + sizeof *block > UINTPTR_MAX - end) {
        errno = ENOMEM;
        return 0;
    }
    end += padding;
    if (extend_heap(end + sizeof *block, size) < 0) {
        return 0;
    }
    block = (struct block *)end;
    block->size = size;
    return block + 1;
}

/** Reuse the first free block large enough, or extend the near heap. */
void *malloc(size_t size)
{
    size_t capacity = aligned_size(size == 0 ? 1 : size);
    struct block **slot = &free_list;
    struct block *block;
    struct block *tail;

    if (capacity == 0) {
        return 0;
    }
    while (*slot != 0 && (*slot)->size < capacity) {
        slot = &(*slot)->next_free;
    }
    block = *slot;
    if (block == 0) {
        return new_block(capacity);
    }
    tail = split_block(block, capacity);
    if (tail != 0) {
        tail->next_free = block->next_free;
        *slot = tail;
    } else {
        *slot = block->next_free;
    }
    return block + 1;
}

/** Return a block to the address-ordered list and merge adjacent free blocks. */
void free(void *pointer)
{
    struct block *previous = 0;
    struct block **slot = &free_list;
    struct block *block;
    struct block *following;

    if (pointer == 0) {
        return;
    }
    block = (struct block *)pointer - 1;
    while (*slot != 0 && (uintptr_t)*slot < (uintptr_t)block) {
        previous = *slot;
        slot = &previous->next_free;
    }
    following = *slot;
    if (previous != 0 && next_block(previous) == block) {
        previous->size += sizeof *block + block->size;
        block = previous;
    } else {
        *slot = block;
        block->next_free = following;
    }
    if (following != 0 && next_block(block) == following) {
        block->size += sizeof *following + following->size;
        block->next_free = following->next_free;
    }
}

/** Allocate a zeroed array after checking the size multiplication. */
void *calloc(size_t count, size_t size)
{
    size_t length;
    size_t index;
    uint8_t *bytes;

    if (size != 0 && count > SIZE_MAX / size) {
        errno = ENOMEM;
        return 0;
    }
    length = count * size;
    bytes = malloc(length);
    if (bytes != 0) {
        for (index = 0; index < length; ++index) {
            bytes[index] = 0;
        }
    }
    return bytes;
}

/** Return any unused tail without changing the payload address. */
static void trim_block(struct block *block, size_t size)
{
    struct block *tail = split_block(block, size);

    if (tail != 0) {
        free(tail + 1);
    }
}

/** Grow into the next free block, or extend a block at the break. */
static int grow_block(struct block *block, size_t size)
{
    struct block *next = next_block(block);
    struct block **slot = &free_list;
    size_t extra;

    while (*slot != 0 && (uintptr_t)*slot < (uintptr_t)next) {
        slot = &(*slot)->next_free;
    }
    if (*slot == next) {
        extra = sizeof *next + next->size;
        if (extra >= size - block->size) {
            *slot = next->next_free;
            block->size += extra;
            trim_block(block, size);
            return 1;
        }
    }
    if ((uintptr_t)next == (uintptr_t)sbrk(0) &&
        extend_heap((uintptr_t)next, size - block->size) == 0) {
        block->size = size;
        return 1;
    }
    return 0;
}

/** Resize an allocation, leaving the original allocated if growth fails. */
void *realloc(void *pointer, size_t size)
{
    struct block *block;
    size_t capacity;
    size_t index;
    const uint8_t *original = pointer;
    uint8_t *replacement;

    if (pointer == 0) {
        return malloc(size);
    }
    if (size == 0) {
        free(pointer);
        return 0;
    }
    capacity = aligned_size(size);
    if (capacity == 0) {
        return 0;
    }
    block = (struct block *)pointer - 1;
    if (capacity <= block->size) {
        trim_block(block, capacity);
        return pointer;
    }
    if (grow_block(block, capacity)) {
        return pointer;
    }
    replacement = malloc(capacity);
    if (replacement == 0) {
        return 0;
    }
    for (index = 0; index < block->size; ++index) {
        replacement[index] = original[index];
    }
    free(pointer);
    return replacement;
}
