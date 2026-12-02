/**
 * @file trash.h
 * @brief Store recoverable Files entries on their source volume.
 */
#ifndef CUPID16_DESKTOP_TRASH_H
#define CUPID16_DESKTOP_TRASH_H

#include <sys/stat.h>
#include <unistd.h>

/** @brief Address of a slot while the volume is mounted. */
struct trash_key {
    dev_t device;  ///< Current system device number of the volume.
    uint16_t slot; ///< Slot number on this volume.
};

/** @brief One published entry in Trash. */
struct trash_record {
    struct trash_key key;                 ///< Location of the stored entry.
    struct stat info;                     ///< Identity and metadata of the payload.
    char original[CUPID16_PATH_MAX + 1u]; ///< Absolute path within the source volume.
};

/**
 * @brief Return the final component of a stored path.
 * @param[in] original Validated volume-relative Trash pathname.
 * @return Borrowed pointer into original.
 */
const char *trash_leaf(const char *original);

/**
 * @brief Move a verified entry into a reserved slot on its own volume.
 * @param[in] folder Canonical absolute path of the source directory.
 * @param[in] name Single component within folder.
 * @param[in] expected Snapshot used to verify the selected entry's identity.
 * @param[in] canceled Optional callback checked before writing and before renaming.
 * @return Zero after the rename or minus one with errno set.
 * @note If a disk error interrupts a rename, the persisted record is retained whenever
 *     the payload might have moved. A filesystem check may be needed before retrying.
 */
int trash_move(const char *folder, const char *name, const struct stat *expected,
               int (*canceled)(void));

/**
 * @brief Visit recoverable entries on the volumes currently mounted.
 * @param[in] visit Callback receiving the record and its current mount point.
 * @param[in,out] context Caller state passed to the callback.
 * @return Zero after scanning, the callback's nonzero stop code, or minus one with errno set.
 */
int trash_scan(int (*visit)(const struct trash_record *record, const char *mount, void *context),
               void *context);

/**
 * @brief Join the mount point to the saved parent directory.
 * @param[in] record Published entry with a volume-relative pathname.
 * @param[in] mount Absolute path where the volume is mounted.
 * @param[out] folder Buffer with room for CUPID16_PATH_MAX plus one bytes.
 * @return Zero or minus one if the assembled path exceeds that limit.
 */
int trash_mounted_folder(const struct trash_record *record, const char *mount, char *folder);

/**
 * @brief Read one published record from its current mount.
 * @param[in] key Address of the visible entry.
 * @param[out] record Record to populate on success.
 * @return Zero or minus one with errno set.
 */
int trash_read(struct trash_key key, struct trash_record *record);

/**
 * @brief Return the original parent at the volume's current mount point.
 * @param[in] record Published entry with stored volume-relative pathname.
 * @param[out] folder Buffer with room for CUPID16_PATH_MAX plus one bytes.
 * @return Zero even if the parent is missing, or minus one if the mount path is unavailable.
 */
int trash_original_folder(const struct trash_record *record, char *folder);

/**
 * @brief Restore a verified entry without replacing any destination.
 * @param[in] record Snapshot of the selected Trash entry.
 * @param[in] folder Alternate canonical absolute folder on the source volume, or null
 *     for the original folder.
 * @param[in] canceled Optional callback checked before the rename.
 * @return Zero after restoring the entry or minus one with errno set.
 * @note If the rename succeeds, a later metadata cleanup failure does not undo the restore.
 */
int trash_restore(const struct trash_record *record, const char *folder, int (*canceled)(void));

/**
 * @brief Permanently remove one stored entry after Empty Trash is confirmed.
 * @param[in] record Snapshot of the entry to verify before removing its payload.
 * @param[out] changed Nonzero if at least one payload name was removed.
 * @param[in] canceled Callback checked before and during removal.
 * @return Null for a removed payload, or a borrowed message if removal stopped.
 */
const char *trash_purge(const struct trash_record *record, int *changed, int (*canceled)(void));

/**
 * @brief Describe an error returned by a Trash storage operation.
 * @param[in] error Native errno value.
 * @return Borrowed display message.
 */
const char *trash_error(int error);

#endif
