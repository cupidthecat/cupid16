#ifndef CUPID16_SYSCALL_H
#define CUPID16_SYSCALL_H

#include "vfs.h"

#define APP_FD_COUNT (VFS_DESCRIPTOR_COUNT + 3u)

struct app_descriptor {
    uint8_t kind;
    uint8_t slot;
};

struct syscall_state {
    struct app_descriptor descriptors[APP_FD_COUNT];
    uint16_t cwd;
    uint16_t data_segment;
    uint16_t data_extent;
    uint16_t heap_floor;
    uint16_t heap_ceiling;
    uint16_t program_break;
};

extern struct syscall_state *syscall_active;

/**
 * Give a foreground application its own descriptor table on the same volume.
 * @param scratch Kernel buffer with at least 512 bytes, borrowed until exit.
 */
void syscall_begin(const struct vfs_table *mount, uint8_t *scratch);

/** Set the new application's data and heap bounds without changing its open files. */
void syscall_set_memory(uint16_t segment, uint16_t extent, uint16_t data_end, uint16_t heap_limit);

/** Inherit handles with shared positions and a private descriptor table. */
void syscall_clone(struct syscall_state *child, uint16_t segment);

/** Close the current process's remaining descriptors. */
void syscall_close_all(void);

/** Detach the backing volume after the foreground group finishes. */
void syscall_end(void);

#endif
