/**
 * @file Tests/arena.c
 * @brief Checks allocation ownership, locks and compaction in conventional memory.
 */

#include "arena.h"

/**
 * @brief Read a 16-bit word from the selected arena block.
 *
 * @param[in] segment Block segment.
 * @param[in] offset Byte offset in the segment.
 * @return Word stored at the given offset.
 */
extern uint16_t arena_probe_read(uint16_t segment, uint16_t offset);
/**
 * @brief Store a 16-bit word in an arena block.
 *
 * @param[in] segment Block segment.
 * @param[in] offset Byte offset in the segment.
 * @param[in] value Test word to store.
 */
extern void arena_probe_write(uint16_t segment, uint16_t offset, uint16_t value);

/**
 * @brief Exercise real moves between fixed and pinned blocks.
 *
 * @param[in,out] test Private arena metadata backed by unused conventional
 *     memory.
 * @return Zero on success or the number of the failed check.
 */
static uint16_t test_movable(struct arena *test)
{
    uint16_t head;
    uint16_t gap;
    uint16_t fixed;
    uint16_t pinned_segment;
    uint16_t moving_segment;
    arena_handle pinned;
    arena_handle moving;
    arena_handle retry;

    arena_init(test, 132);
    test->last_handle = UINT16_MAX;
    head = arena_alloc(test, 16, 1);
    pinned = arena_alloc_movable(test, 40, 2);
    gap = arena_alloc(test, 48, 1);
    moving = arena_alloc_movable(test, 80, 2);
    fixed = arena_alloc(test, 16, 1);
    pinned_segment = arena_lock(test, pinned, 2);
    moving_segment = arena_lock(test, moving, 2);
    if (head != 0x2000 || gap != 0x2038 || fixed != 0x20b8 ||
        pinned != UINT32_C(0x10000) || moving != UINT32_C(0x10001) ||
        pinned_segment != 0x2010 || moving_segment != 0x2068 ||
        arena_lock(test, pinned, 2) != pinned_segment) {
        return 8;
    }
    arena_probe_write(pinned_segment, 0, 0x7234);
    arena_probe_write(moving_segment, 0, 0x1234);
    arena_probe_write(moving_segment, 638, 0x5678);
    arena_probe_write(moving_segment, 1278, 0x9abc);
    arena_probe_write(fixed, 0, 0xdef0);

    if (arena_lock(test, 0, 2) || arena_lock(test, pinned, 3) ||
        arena_unlock(test, pinned, 3) || arena_release_movable(test, pinned, 3) ||
        arena_release_movable(test, pinned, 2) || arena_release(test, pinned_segment, 2) ||
        !arena_release(test, head, 1) || !arena_release(test, gap, 1) ||
        !arena_unlock(test, moving, 2) || arena_unlock(test, moving, 2) ||
        arena_available(test) != 120 || arena_largest(test) != 56) {
        return 9;
    }
    if (arena_alloc_movable(test, 96, 2) || !arena_unlock(test, pinned, 2) ||
        arena_lock(test, moving, 2) != 0x2038 ||
        arena_probe_read(pinned_segment, 0) != 0x7234 ||
        arena_probe_read(0x2038, 638) != 0x5678 ||
        !arena_unlock(test, moving, 2)) {
        return 10;
    }

    arena_compact(test);
    if (arena_lock(test, pinned, 2) != pinned_segment ||
        !arena_unlock(test, pinned, 2) || !arena_unlock(test, pinned, 2)) {
        return 11;
    }
    retry = arena_alloc_movable(test, 64, 2);
    if (retry == 0 || arena_lock(test, retry, 2) != 0x2078 ||
        arena_lock(test, pinned, 2) != 0x2000 || arena_lock(test, moving, 2) != 0x2028 ||
        arena_probe_read(0x2000, 0) != 0x7234 ||
        arena_probe_read(0x2028, 0) != 0x1234 ||
        arena_probe_read(0x2028, 638) != 0x5678 ||
        arena_probe_read(0x2028, 1278) != 0x9abc ||
        arena_probe_read(fixed, 0) != 0xdef0) {
        return 12;
    }
    if (!arena_unlock(test, retry, 2) || !arena_unlock(test, pinned, 2) ||
        !arena_unlock(test, moving, 2) || !arena_release_movable(test, pinned, 2) ||
        arena_lock(test, pinned, 2) || arena_release_movable(test, pinned, 2) ||
        !arena_release_movable(test, retry, 2) || !arena_release_movable(test, moving, 2) ||
        !arena_release(test, fixed, 1) || arena_available(test) != 256 ||
        arena_alloc_movable(test, 1, 2) <= retry) {
        return 13;
    }
    return 0;
}

/**
 * @brief Verify a downward overlapping move of a full 64 KiB block.
 *
 * @param[in,out] test Private arena metadata backed by unused conventional
 *     memory.
 * @return Zero on success or the number of the failed check.
 */
static uint16_t test_full_segment(struct arena *test)
{
    uint16_t gap;
    uint16_t segment;
    arena_handle handle;

    arena_init(test, 193);
    gap = arena_alloc(test, 1, 1);
    handle = arena_alloc_movable(test, 4096, 1);
    segment = arena_lock(test, handle, 1);
    if (gap != 0x2000 || segment != 0x2001) {
        return 14;
    }
    arena_probe_write(segment, 0, 0x1122);
    arena_probe_write(segment, 0x8000, 0x3344);
    arena_probe_write(segment, 0xfffe, 0x5566);
    if (!arena_unlock(test, handle, 1) || !arena_release(test, gap, 1)) {
        return 15;
    }
    arena_compact(test);
    if (arena_lock(test, handle, 1) != 0x2000 ||
        arena_probe_read(0x2000, 0) != 0x1122 ||
        arena_probe_read(0x2000, 0x8000) != 0x3344 ||
        arena_probe_read(0x2000, 0xfffe) != 0x5566) {
        return 16;
    }
    return 0;
}

/**
 * @brief Exercise allocation and locking with private arena metadata.
 *
 * @return Zero on success or the number of the failed check. Real moves
 *     require an empty kernel arena.
 */
uint16_t arena_test(void)
{
    struct arena test;
    uint16_t first;
    uint16_t second;
    uint16_t third;
    uint16_t index;
    uint16_t result;

    arena_init(&test, 127);
    if (arena_available(&test) != 0 || arena_alloc(&test, 1, 1) != 0) {
        return 1;
    }
    arena_init(&test, 129);
    first = arena_alloc(&test, 24, 1);
    second = arena_alloc(&test, 24, 2);
    third = arena_alloc(&test, 16, 1);
    if (first != 0x2000 || second != 0x2018 || third != 0x2030 ||
        arena_available(&test) != 0 || arena_alloc(&test, 1, 1) != 0 ||
        arena_alloc(&test, 0, 1) != 0 || arena_alloc(&test, 1, 0) != 0) {
        return 2;
    }
    if (arena_release(&test, second, 1) != 0 ||
        arena_release(&test, second + 1, 2) != 0 ||
        arena_release(&test, first, 1) != 1 || arena_release(&test, third, 1) != 1 ||
        arena_available(&test) != 40 || arena_largest(&test) != 24 ||
        arena_alloc(&test, 40, 3) != 0 || arena_release(&test, second, 2) != 1 ||
        arena_release(&test, second, 2) != 0 || arena_largest(&test) != 64 ||
        arena_alloc(&test, 64, 3) != first || arena_available(&test) != 0) {
        return 3;
    }
    arena_init(&test, 641);
    if (arena_alloc(&test, 4097, 1) != 0 ||
        arena_alloc(&test, 4096, 1) != 0x2000 ||
        arena_release(&test, 0x2000, 1) != 1) {
        return 4;
    }
    for (index = 0; index < 32; ++index) {
        if (arena_alloc(&test, 1, index + 1) != 0x2000 + index) {
            return 5;
        }
    }
    if (arena_available(&test) != 32768u - 32u ||
        arena_alloc(&test, 1, 33) != 0 ||
        arena_release(&test, 0x200a, 11) != 1 ||
        arena_alloc(&test, 1, 33) != 0x200a) {
        return 6;
    }
    if (kernel_arena.block_count != 0 || arena_available(&kernel_arena) < 4160) {
        return 7;
    }
    result = test_movable(&test);
    return result != 0 ? result : test_full_segment(&test);
}
