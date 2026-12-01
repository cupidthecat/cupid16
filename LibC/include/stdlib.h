/**
 * @file stdlib.h
 * @brief Declares near-heap allocation and process termination.
 */

#ifndef CUPID16_STDLIB_H
#define CUPID16_STDLIB_H

#include <stddef.h>

/**
 * @brief Successful application exit status.
 */
#define EXIT_SUCCESS 0
/**
 * @brief General application failure status.
 */
#define EXIT_FAILURE 1

/**
 * @brief End the calling process and publish its exit status.
 *
 * @param[in] status Status whose low eight bits are returned to the parent.
 */
_Noreturn void exit(int status);

/**
 * @brief Allocate aligned storage in the near heap.
 *
 * @param[in] size Requested bytes. Zero requests a minimum-sized allocation.
 * @return Owned allocation to release with free, or null on failure.
 */
void *malloc(size_t size);

/**
 * @brief Return an allocation to the near heap.
 *
 * @param[in] pointer Live allocation from this allocator, or null for no
 *     operation.
 */
void free(void *pointer);

/**
 * @brief Allocate an array and zero its contents.
 *
 * @param[in] count Number of elements.
 * @param[in] size Bytes per element.
 * @return Owned allocation to release with free, or null on overflow or
 *     allocation failure.
 */
void *calloc(size_t count, size_t size);

/**
 * @brief Resize a near-heap allocation, preserving its initial contents.
 *
 * @param[in] pointer Live allocation or null to allocate a new block.
 * @param[in] size Requested size in bytes.
 * @return Owned replacement or null. Failure leaves the old allocation live. A
 *     zero-size request frees a nonnull pointer.
 */
void *realloc(void *pointer, size_t size);

#endif
