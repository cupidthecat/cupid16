/**
 * @file arena.h
 * @brief Defines the paragraph arena, allocation handles and locking rules.
 */

#ifndef CUPID16_ARENA_H
#define CUPID16_ARENA_H

#include <stdint.h>

/**
 * @brief Maximum live allocations tracked by one arena.
 */
#define ARENA_MAX_BLOCKS 32u

/**
 * @brief Stable identifier for a movable allocation. Zero denotes failure.
 */
typedef uint32_t arena_handle;

/**
 * @brief Extent tracked by the paragraph allocator.
 */
struct arena_block {
    uint16_t segment;    ///< Base segment.
    uint16_t paragraphs; ///< Length in 16-byte paragraphs.
    uint16_t owner;      ///< Owner tag used when locking or freeing.
    uint16_t locks;      ///< Outstanding locks that prevent compaction.
    arena_handle handle; ///< Movable block ID, or zero for a fixed block.
};

/**
 * @brief Live extents sorted by segment, with free space between them.
 */
struct arena {
    struct arena_block blocks[ARENA_MAX_BLOCKS]; ///< Allocated extents in ascending address order.
    uint16_t block_count;                        ///< Number of occupied entries.
    uint16_t end_segment;                        ///< Exclusive upper paragraph boundary.
    arena_handle last_handle;                    ///< Last movable handle issued.
};

/**
 * @brief Conventional memory arena shared by kernel clients.
 */
extern struct arena kernel_arena;

/**
 * @brief Initialize an empty arena above the kernel stack, capped at the video
 * memory boundary.
 *
 * @param[out] arena Arena metadata to initialize. Previous handles become
 *     invalid.
 * @param[in] conventional_kib BIOS conventional memory size in KiB, capped at
 *     640.
 */
void arena_init(struct arena *arena, uint16_t conventional_kib);
/**
 * @brief Allocate a fixed contiguous block.
 *
 * @param[in,out] arena Initialized arena. Serialize accesses to it.
 * @param[in] paragraphs Size in 16-byte paragraphs, from 1 through 4096.
 * @param[in] owner Nonzero identifier required to release the block.
 * @return Base segment, or zero if the request cannot be satisfied.
 */
uint16_t arena_alloc(struct arena *arena, uint16_t paragraphs, uint16_t owner);
/**
 * @brief Release a fixed allocation owned by the caller.
 *
 * @param[in,out] arena Arena containing the allocation.
 * @param[in] segment Exact segment returned by arena_alloc.
 * @param[in] owner Identifier used at allocation.
 * @return One on release, zero for an unknown base, movable block or wrong
 *     owner.
 */
uint16_t arena_release(struct arena *arena, uint16_t segment, uint16_t owner);
/**
 * @brief Allocate a movable block, compacting unlocked blocks if needed.
 *
 * @param[in,out] arena Initialized arena. Serialize accesses to it.
 * @param[in] paragraphs Size in 16-byte paragraphs, from 1 through 4096.
 * @param[in] owner Nonzero owner identifier.
 * @return Handle unique within this arena's lifetime, or zero on failure.
 */
arena_handle arena_alloc_movable(struct arena *arena, uint16_t paragraphs, uint16_t owner);
/**
 * @brief Pin a movable allocation at its current address.
 *
 * @param[in,out] arena Arena containing the allocation.
 * @param[in] handle Live movable handle.
 * @param[in] owner Allocation owner.
 * @return Base segment valid through the matching unlock, or zero for a bad
 *     handle, wrong owner or saturated lock count.
 */
uint16_t arena_lock(struct arena *arena, arena_handle handle, uint16_t owner);
/**
 * @brief Drop one lock acquired with arena_lock.
 *
 * @param[in,out] arena Arena containing the allocation.
 * @param[in] handle Handle with an outstanding lock.
 * @param[in] owner Allocation owner.
 * @return One if a lock was released, zero for an invalid request.
 */
uint16_t arena_unlock(struct arena *arena, arena_handle handle, uint16_t owner);
/**
 * @brief Release an unlocked movable allocation.
 *
 * @param[in,out] arena Arena containing the allocation.
 * @param[in] handle Live movable handle.
 * @param[in] owner Allocation owner.
 * @return One on release, zero for a missing handle, outstanding lock or wrong
 *     owner.
 */
uint16_t arena_release_movable(struct arena *arena, arena_handle handle, uint16_t owner);
/**
 * @brief Slide unlocked blocks toward lower addresses between fixed and pinned
 * blocks.
 *
 * @param[in,out] arena Arena under exclusive caller access. Each move finishes
 *     before the handle's segment changes.
 */
void arena_compact(struct arena *arena);
/**
 * @brief Count free paragraphs across all gaps.
 *
 * @param[in] arena Initialized arena.
 * @return Total free space in 16-byte paragraphs.
 */
uint16_t arena_available(const struct arena *arena);
/**
 * @brief Measure the largest contiguous gap.
 *
 * @param[in] arena Initialized arena.
 * @return Size of the largest gap in 16-byte paragraphs.
 */
uint16_t arena_largest(const struct arena *arena);

#endif
