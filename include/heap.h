/** @file Movable conventional memory. Sizes and offsets are in bytes. */
#ifndef CUPID_HEAP_H
#define CUPID_HEAP_H
#include "system.h"

void heap_init(word kb);
void heap_stats(dword *total, dword *largest);
word heap_alloc(word owner, word size);
word heap_lock(word handle);
int heap_unlock(word handle);
int heap_free(word owner, word handle);
void heap_release(word owner);
int heap_get(word handle, word offset, void *dest, word size);
int heap_put(word handle, word offset, const void *src, word size);

#endif
