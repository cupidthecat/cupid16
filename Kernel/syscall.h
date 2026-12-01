#ifndef CUPID16_SYSCALL_H
#define CUPID16_SYSCALL_H

#include "vfs.h"

/**
 * Give a foreground application its own descriptor table on the same volume.
 * @param scratch Kernel buffer with at least 512 bytes, borrowed until exit.
 */
void syscall_begin(const struct vfs_table *mount, uint8_t *scratch);

/** Set the new application's data and heap bounds without changing its open files. */
void syscall_set_memory(uint16_t segment, uint16_t extent, uint16_t data_end, uint16_t heap_limit);

/** Close all remaining application descriptors and release its mount. */
void syscall_end(void);

#endif
