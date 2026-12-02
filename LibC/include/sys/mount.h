/**
 * @file mount.h
 * @brief Native calls for attaching and releasing external filesystems.
 */
#ifndef CUPID16_SYS_MOUNT_H
#define CUPID16_SYS_MOUNT_H

/** @brief Disallow all writes through the new mount. */
#define MOUNT_READ_ONLY 1u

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

#endif
