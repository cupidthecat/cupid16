#ifndef CUPID16_SYSCALL_H
#define CUPID16_SYSCALL_H

#include "vfs.h"

/**
 * Give a foreground application its own descriptor table on the same volume.
 * @param data_end First byte beyond initialized data and BSS.
 * @param heap_limit Lowest offset reserved for the application stack.
 * @param scratch Kernel buffer with at least 512 bytes, borrowed until exit.
 */
void syscall_begin(const struct vfs_table *mount, uint16_t segment, uint16_t extent,
                   uint16_t data_end, uint16_t heap_limit, uint8_t *scratch);

/** Close all remaining application descriptors and release its mount. */
void syscall_end(void);

#endif
