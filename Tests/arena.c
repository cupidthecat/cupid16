#include "arena.h"

/*
 * SYNOPSIS:    Exercise the arena using the same 16-bit C code as the kernel.
 * RETURN:      Zero for success, or the failing check number.
 * STRATEGY:    Use a private arena to force fragmentation and table exhaustion.
 */
uint16_t arena_test(void)
{
    struct arena test;
    uint16_t first;
    uint16_t second;
    uint16_t third;
    uint16_t index;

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
    return 0;
}
