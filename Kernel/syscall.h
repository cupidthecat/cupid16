/**
 * @file syscall.h
 * @brief Defines the descriptor table and memory bounds used during system calls.
 */

#ifndef CUPID16_SYSCALL_H
#define CUPID16_SYSCALL_H

#include "Storage/mount.h"

/**
 * @brief Descriptor slots per application, including the standard streams.
 */
#define APP_FD_COUNT (VFS_DESCRIPTOR_COUNT + 3u)

/**
 * @brief Binding from a process descriptor to its backing resource.
 */
struct app_descriptor {
    uint8_t kind; ///< Resource kind.
    uint8_t slot; ///< Shared table index for files and pipes.
    uint8_t flags; ///< Per-descriptor flags copied on fork.
};

/**
 * @brief Per-process pathname, descriptor and near-memory state.
 */
struct syscall_state {
    struct app_descriptor descriptors[APP_FD_COUNT]; ///< Bindings indexed by application descriptor.
    struct mount_location cwd;                       ///< Working directory volume and inode.
    uint16_t data_segment;         ///< Segment allowed for user buffers.
    uint16_t data_extent;          ///< Data allocation size in bytes.
    uint16_t heap_floor;           ///< Lowest permitted program break.
    uint16_t heap_ceiling;         ///< Upper limit reserved for the stack.
    uint16_t program_break;        ///< First byte beyond the current heap.
};

/**
 * @brief Borrowed syscall state of the process selected to run.
 */
extern struct syscall_state *syscall_active;

/**
 * @brief Initialize the root process's standard streams and backing file
 * tables.
 *
 * @param[in] mount Mounted source of the driver and volume references.
 * @param[in] scratch Kernel buffer of at least 512 bytes, borrowed until group
 *     exit.
 * @param[in] safe Nonzero to disable graphics and media writes for the group.
 */
void syscall_begin(const struct vfs_table *mount, uint8_t *scratch, uint16_t safe);

/**
 * @brief Set data bounds and reset the break for a newly installed image.
 *
 * @param[in] segment Data segment of the active process.
 * @param[in] extent Allocated bytes in that segment.
 * @param[in] data_end First offset after initialized data and BSS.
 * @param[in] heap_limit Exclusive upper boundary reserved for the application
 *     stack.
 */
void syscall_set_memory(uint16_t segment, uint16_t extent, uint16_t data_end, uint16_t heap_limit);

/**
 * @brief Copy descriptor bindings and retain their shared file positions and
 * endpoints.
 *
 * @param[out] child Private syscall state for the new child.
 * @param[in] segment Base segment of the child's copied data.
 */
void syscall_clone(struct syscall_state *child, uint16_t segment);

/**
 * @brief Drop all descriptors still held by the active process.
 */
void syscall_close_all(void);

/**
 * @brief Detach the backing volume after the foreground group finishes.
 */
void syscall_end(void);

#endif
