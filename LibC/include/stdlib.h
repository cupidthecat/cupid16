#ifndef CUPID16_STDLIB_H
#define CUPID16_STDLIB_H

#include <stddef.h>

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

/** End the program and return its status to the caller. */
_Noreturn void exit(int status);

/** Allocate size bytes in the near heap. Return null on failure. */
void *malloc(size_t size);

/** Release an allocation. A null pointer has no effect. */
void free(void *pointer);

/** Allocate an array of count objects and clear its bytes. */
void *calloc(size_t count, size_t size);

/** Resize an allocation and preserve its contents up to the new size. */
void *realloc(void *pointer, size_t size);

#endif
