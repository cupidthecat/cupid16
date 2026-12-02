/**
 * @file cache.c
 * @brief Keep reloadable assets in the movable paragraph arena.
 */
#include "cache.h"
#include "../../FileSystems/vfs.h"
#include "../../LibC/include/errno.h"
#include "../arena.h"

#define ASSET_LIMIT 8u
#define HANDLE_LIMIT 16u
#define RESOURCE_OWNER 0x5253u

/** @brief Backing range and shared storage for one asset. */
struct asset {
    struct resource_range range; ///< File interval and expected content.
    arena_handle block;          ///< Movable allocation, or zero while discarded.
    uint8_t file;                ///< Pinned shared file description.
    uint8_t references;          ///< Number of live handles.
};

/** @brief A process's independent claim on a shared asset. */
struct reference {
    struct syscall_state *owner; ///< Owner of this handle, or null when vacant.
    struct asset *asset;         ///< Shared asset held by this reference.
    uint16_t handle;             ///< Identifier returned to the process.
    uint8_t locks;               ///< Pin count acquired through this handle.
};

static struct asset assets[ASSET_LIMIT];
static struct reference references[HANDLE_LIMIT];
static uint16_t last_handle;

/** @brief Copy bytes from kernel memory into a far segment. */
extern void exec_copy_to(uint16_t segment, uint16_t offset, const void *source, uint16_t bytes);

/** @brief Look up a handle, with a null owner accepting any live reference. */
static struct reference *find_handle(struct syscall_state *owner, uint16_t handle) {
    for (unsigned i = 0; i < HANDLE_LIMIT; ++i) {
        struct reference *ref = &references[i];
        if (ref->owner && ref->handle == handle && (!owner || owner == ref->owner))
            return ref;
    }
    return 0;
}

/** @brief Release an unpinned payload while keeping its backing range. */
static int discard(struct asset *asset) {
    if (asset->block && !arena_release_movable(&kernel_arena, asset->block, RESOURCE_OWNER))
        return -EBUSY;
    asset->block = 0;
    return 0;
}

void resource_reclaim(void) {
    for (unsigned i = 0; i < ASSET_LIMIT; ++i)
        if (assets[i].references)
            discard(&assets[i]);
}

/** @brief Find shared backing by inode and exact content range, with room for a new asset. */
static struct asset *find_asset(uint8_t file, const struct resource_range *range) {
    const struct vfs_descriptor *source = resource_file(file);
    struct asset *available = 0;
    for (unsigned i = 0; i < ASSET_LIMIT; ++i) {
        struct asset *asset = &assets[i];
        if (!asset->references) {
            available = asset;
        } else if (asset->range.offset == range->offset && asset->range.bytes == range->bytes &&
                   asset->range.checksum == range->checksum) {
            const struct vfs_descriptor *known = resource_file(asset->file);
            if (known->mount == source->mount && known->number == source->number)
                return asset;
        }
    }
    return available;
}

int16_t resource_bind(struct syscall_state *owner, uint8_t file,
                      const struct resource_range *range) {
    struct reference *ref = references;
    while (ref != references + HANDLE_LIMIT && ref->owner)
        ++ref;
    if (ref == references + HANDLE_LIMIT)
        return -EMFILE;
    struct asset *asset = find_asset(file, range);
    if (!asset)
        return -ENOSPC;
    if (!asset->references) {
        *asset = (struct asset){.range = *range, .file = file};
        resource_file_hold(file);
    }
    do {
        if (++last_handle > INT16_MAX)
            last_handle = 1;
    } while (find_handle(0, last_handle));
    ++asset->references;
    *ref = (struct reference){.owner = owner, .asset = asset, .handle = last_handle};
    return last_handle;
}

/** @brief Feed a contiguous filesystem span into the CRC-32. */
static uint32_t checksum_bytes(uint32_t crc, const uint8_t *data, uint16_t bytes) {
    static const uint32_t nibble[16] = {
        0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL, 0x76dc4190UL, 0x6b6b51f4UL,
        0x4db26158UL, 0x5005713cUL, 0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
        0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL,
    };
    while (bytes--) {
        crc ^= *data++;
        crc = (crc >> 4) ^ nibble[crc & 15u];
        crc = (crc >> 4) ^ nibble[crc & 15u];
    }
    return crc;
}

/** @brief Load the payload without moving the position on the backing description. */
static int fill_asset(const struct asset *asset, uint16_t segment) {
    const struct vfs_descriptor *file = resource_file(asset->file);
    uint32_t crc = UINT32_MAX;
    uint16_t copied = 0;
    while (copied < asset->range.bytes) {
        uint16_t count;
        const uint8_t *data;
        if (file->mount->driver->read(file->mount->volume, file->number,
                                      asset->range.offset + copied, &data, &count) != VFS_OK ||
            !count)
            return -EIO;
        if (count > asset->range.bytes - copied)
            count = asset->range.bytes - copied;
        crc = checksum_bytes(crc, data, count);
        exec_copy_to(segment, copied, data, count);
        copied += count;
    }
    return (crc ^ UINT32_MAX) == asset->range.checksum ? 0 : -EIO;
}

/** @brief Pin a resident block or reload it before publishing a view. */
static int lock_asset(struct reference *ref, struct resource_view *view) {
    struct asset *asset = ref->asset;
    if (ref->locks == UINT8_MAX)
        return -EBUSY;
    int16_t result = resource_file_ready(asset->file);
    if (result < 0)
        return result;

    int reload = !asset->block;
    if (reload) {
        uint16_t paragraphs = (uint16_t)(((uint32_t)asset->range.bytes + 15u) >> 4);
        asset->block = arena_alloc_movable(&kernel_arena, paragraphs, RESOURCE_OWNER);
        if (!asset->block) {
            resource_reclaim();
            asset->block = arena_alloc_movable(&kernel_arena, paragraphs, RESOURCE_OWNER);
        }
        if (!asset->block)
            return -ENOMEM;
    }
    uint16_t segment = arena_lock(&kernel_arena, asset->block, RESOURCE_OWNER);
    if (!segment)
        return -EIO;
    if (reload && (result = fill_asset(asset, segment)) < 0) {
        arena_unlock(&kernel_arena, asset->block, RESOURCE_OWNER);
        discard(asset);
        return result;
    }
    ++ref->locks;
    *view = (struct resource_view){segment, asset->range.bytes};
    return 0;
}

/** @brief Release one pin held by this handle. */
static int unlock(struct reference *ref) {
    if (!ref->locks)
        return -EINVAL;
    arena_unlock(&kernel_arena, ref->asset->block, RESOURCE_OWNER);
    --ref->locks;
    return 0;
}

/** @brief Drop an unlocked handle with its claim on shared backing. */
static void close_handle(struct reference *ref) {
    struct asset *asset = ref->asset;
    ref->owner = 0;
    if (!--asset->references) {
        discard(asset);
        resource_file_drop(asset->file);
    }
}

int16_t resource_control(struct syscall_state *owner, uint16_t handle, uint16_t command,
                         struct resource_view *view) {
    if (command == RESOURCE_COMPACT) {
        arena_compact(&kernel_arena);
        return 0;
    }
    struct reference *ref = find_handle(owner, handle);
    if (!ref)
        return -EBADF;
    switch (command) {
        case RESOURCE_LOCK:
            return lock_asset(ref, view);
        case RESOURCE_UNLOCK:
            return unlock(ref);
        case RESOURCE_DISCARD:
            return discard(ref->asset);
        case RESOURCE_CLOSE:
            if (ref->locks)
                return -EBUSY;
            close_handle(ref);
            return 0;
        default:
            return -EINVAL;
    }
}

void resource_release_owner(struct syscall_state *owner) {
    for (unsigned i = 0; i < HANDLE_LIMIT; ++i) {
        struct reference *ref = &references[i];
        if (ref->owner == owner) {
            while (ref->locks)
                unlock(ref);
            close_handle(ref);
        }
    }
}
