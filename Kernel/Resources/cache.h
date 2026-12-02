/**
 * @file cache.h
 * @brief Own shared asset blocks and the handles issued to process images.
 */
#ifndef CUPID16_RESOURCE_CACHE_H
#define CUPID16_RESOURCE_CACHE_H

#include "../../Include/resource_wire.h"
#include "../../LibC/include/sys/resource.h"

struct syscall_state;
struct vfs_descriptor;

/**
 * @brief Retain a validated file range as a process-local resource handle.
 * @param[in] owner Process acquiring the resource.
 * @param[in] file Shared file-description slot.
 * @param[in] range Validated payload range.
 * @return Positive handle or negative errno.
 */
int16_t resource_bind(struct syscall_state *owner, uint8_t file,
                      const struct resource_range *range);

/**
 * @brief Operate on a handle held by a process.
 * @param[in] owner Process making the request.
 * @param[in] handle Process-local handle.
 * @param[in] command A resource_command value.
 * @param[out] view Receives a borrowed span when locking.
 * @return Zero or negative errno.
 */
int16_t resource_control(struct syscall_state *owner, uint16_t handle, uint16_t command,
                         struct resource_view *view);

/**
 * @brief Drop all resource handles and locks that belonged to an old image.
 * @param[in] owner Departing process image's syscall state.
 */
void resource_release_owner(struct syscall_state *owner);

/** @brief Discard every unlocked payload while keeping open handles valid. */
void resource_reclaim(void);

/** @brief Return the VFS description kept alive by a shared file slot. */
const struct vfs_descriptor *resource_file(uint8_t slot);
/** @brief Keep a resource's backing description open. */
void resource_file_hold(uint8_t slot);
/** @brief Drop the cache's claim on a backing description. */
void resource_file_drop(uint8_t slot);
/** @brief Check that the backing volume is still available. */
int16_t resource_file_ready(uint8_t slot);

#endif
