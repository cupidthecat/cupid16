/**
 * @file minix_internal.h
 * @brief Private pathname and disk helpers shared by the MINIX driver.
 */

#ifndef CUPID16_MINIX_INTERNAL_H
#define CUPID16_MINIX_INTERNAL_H

#include "minix.h"

/**
 * @brief Size of a V1 directory record with a 30-byte name, in bytes.
 */
#define DIR_ENTRY_BYTES 32u

/** @brief Path buffer size including the terminator. */
#define PATH_CAPACITY 512u

/**
 * @brief Disk inode number of the volume root.
 */
#define ROOT_INODE 1u

/**
 * @brief Mask selecting file type bits in an inode mode.
 */
#define MODE_TYPE 0170000u

/**
 * @brief File type bits for a directory inode.
 */
#define MODE_DIRECTORY 0040000u

/** @brief File type bits for a symbolic link stored in a data zone. */
#define MODE_SYMLINK 0120000u

/**
 * @brief Path component borrowed from the caller's string.
 */
struct minix_name {
    const char *text; ///< Start of the component.
    uint16_t length;  ///< Bytes before the next slash or terminator.
};

/**
 * @brief Select what to return for the final pathname component.
 */
enum minix_lookup_mode {
    LOOKUP_FOLLOW, ///< Resolve the final symbolic link to its target.
    LOOKUP_FINAL,  ///< Return the final inode itself unless a slash follows it.
    LOOKUP_PARENT, ///< Return the parent and the unconsumed name.
};

/**
 * @brief Keep resolved path storage alive while using the final component.
 */
struct minix_path_buffer {
    char paths[2][PATH_CAPACITY]; ///< Alternating buffers for link expansions.
    struct minix_name leaf;       ///< Final component for lookup or creation.
};

/**
 * @brief Read an inode found through a directory entry.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] number Allocated inode number.
 * @param[out] inode Decoded linked inode on success.
 * @return MINIX_OK, a read error, or MINIX_CORRUPT for a zero-link inode.
 */
enum minix_status minix_load_inode(struct minix_volume *volume, uint16_t number,
                                   struct minix_inode *inode);

/**
 * @brief Check a data zone and load it into the cache.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] zone Physical data zone number.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_load_zone(struct minix_volume *volume, uint16_t zone);

/**
 * @brief Resolve a file block through direct or indirect zone pointers.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Decoded inode containing the zone pointers.
 * @param[in] index Logical block number.
 * @param[out] zone Resolved zone, or zero for a hole.
 * @return MINIX_OK on success, or the filesystem error that stopped the
 *     operation.
 */
enum minix_status minix_file_zone(struct minix_volume *volume, const struct minix_inode *inode,
                                  uint32_t index, uint16_t *zone);

/**
 * @brief Finds a child or a place to insert it.
 *
 * @param[in,out] volume Mounted filesystem and its scratch buffer.
 * @param[in] directory Parent inode to search.
 * @param[in] name Name bytes to match.
 * @param[in] length Number of bytes in the name.
 * @param[out] number Inode number on a match.
 * @param[out] slot Optional offset of the match or first available slot.
 * @return MINIX_OK on a match, MINIX_MISSING if absent, or a read error.
 */
enum minix_status minix_find_child(struct minix_volume *volume, const struct minix_inode *directory,
                                   const char *name, uint16_t length, uint16_t *number,
                                   uint32_t *slot);

/**
 * @brief Recognize the reserved dot and dot-dot components.
 *
 * @param[in] name First byte of a component.
 * @param[in] length Component length in bytes.
 * @return Nonzero for either name.
 */
int minix_dot_name(const char *name, uint16_t length);

/**
 * @brief Read a V1 link's stored text into the volume buffer.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] inode Symbolic link inode to read.
 * @param[out] length Target length in bytes, excluding any terminator.
 * @return MINIX_OK, or a read or format error.
 */
enum minix_status minix_load_link_text(struct minix_volume *volume, const struct minix_inode *inode,
                                       uint16_t *length);

/**
 * @brief Resolve a path, following at most SYMLINK_LIMIT symbolic links.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Starting directory, or zero for the root.
 * @param[in] path NUL-terminated pathname.
 * @param[out] inode Located inode, or parent of the final component.
 * @param[in] mode How to handle the final component.
 * @param[out] buffer Workspace that must remain live while using its leaf.
 * @return MINIX_OK, MINIX_MISSING, or a lookup error.
 */
enum minix_status minix_resolve_path(struct minix_volume *volume, uint16_t cwd, const char *path,
                                     struct minix_inode *inode, enum minix_lookup_mode mode,
                                     struct minix_path_buffer *buffer);

/**
 * @brief Resolve an inode without retaining pathname storage.
 *
 * @param[in,out] volume Mounted volume and its caches.
 * @param[in] cwd Starting directory, or zero for the root.
 * @param[in] path NUL-terminated pathname.
 * @param[out] inode Located inode on success.
 * @param[in] mode Whether to follow the final symbolic link.
 * @return MINIX_OK or a lookup error.
 */
enum minix_status minix_lookup_path(struct minix_volume *volume, uint16_t cwd, const char *path,
                                    struct minix_inode *inode, enum minix_lookup_mode mode);

#endif
