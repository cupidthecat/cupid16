#ifndef CUPID16_SYSCALL_H
#define CUPID16_SYSCALL_H

#include "vfs.h"

/**
 * Give a foreground application its own descriptor table on the same volume.
 * @param scratch Kernel buffer with at least 512 bytes, borrowed until exit.
 */
void syscall_begin(const struct vfs_table *mount, uint16_t segment, uint16_t extent,
                   uint8_t *scratch);

/** Close all remaining application descriptors and release its mount. */
void syscall_end(void);

#endif
