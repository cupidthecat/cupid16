/**
 * @file mount.h
 * @brief Native calls for attaching and releasing external filesystems.
 */
#ifndef CUPID16_SYS_MOUNT_H
#define CUPID16_SYS_MOUNT_H

#include <stdint.h>

/** @brief Disallow all writes through the new mount. */
#define MOUNT_READ_ONLY 1u
/** @brief The attached medium or its path is unavailable. Returned by get_mount. */
#define MOUNT_UNAVAILABLE 2u
/** @brief Maximum number of attached volumes, including the system volume. */
#define CUPID16_MOUNT_LIMIT 4u

/** @brief One attached filesystem in the native path namespace. */
struct mount_info {
    uint16_t device;  ///< Device number reported by stat on this volume.
    uint16_t flags;   ///< Read-only and availability flags.
    char source[6];   ///< Device name accepted by umount, or "root".
    char target[512]; ///< Current absolute mount path, or empty if inaccessible.
};

/**
 * @brief Attach a filesystem over an existing directory.
 * @param[in] source External device name such as fd1 or hd1:1.
 * @param[in] target Path of an existing directory where the volume will appear.
 * @param[in] flags Zero for read-write or MOUNT_READ_ONLY for read-only access.
 * @return Zero on success or -1 with errno set.
 */
int mount(const char *source, const char *target, unsigned flags);

/**
 * @brief Detach a mounted volume with no open files, working directories or child mounts.
 * @param[in] target Path naming the mounted volume's root, or its device name.
 * @return Zero on success or -1 with errno set.
 */
int umount(const char *target);

/**
 * @brief Get the next attached volume in ascending device order.
 * @param[in] after Last device returned, or zero to start at the system volume.
 * @param[out] info Mount details when the return value is one.
 * @return One for a record, zero at the end or -1 with errno set.
 */
int get_mount(unsigned after, struct mount_info *info);

#endif
