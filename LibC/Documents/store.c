/**
 * @file store.c
 * @brief Manage stable document IDs and a bounded cache of pinned blocks.
 */
#include "store_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @brief Report a store operation error.
 *
 * @param[in] code Errno value for the failure.
 * @return -1.
 */
static int fail(int code) {
    errno = code;
    return -1;
}

/**
 * @brief Keep the document path usable after the application changes directory.
 *
 * @param[in] path Path to a document.
 * @param[out] result Near buffer of CUPID16_PATH_MAX + 1 bytes.
 * @return Zero on success or -1 with errno set.
 */
static int absolute_path(const char *path, char *result) {
    if (!path || !*path)
        return fail(EINVAL);
    size_t length = strlen(path), start = 0;
    if (path[length - 1] == '/')
        return fail(EINVAL);
    if (*path != '/') {
        if (!getcwd(result, CUPID16_PATH_MAX + 1u))
            return -1;
        start = strlen(result);
        if (result[start - 1] != '/') {
            if (start == CUPID16_PATH_MAX)
                return fail(ENAMETOOLONG);
            result[start++] = '/';
        }
    }
    if (length > CUPID16_PATH_MAX - start)
        return fail(ENAMETOOLONG);
    memcpy(result + start, path, length + 1);
    return 0;
}

/**
 * @brief Read the saved index or reserve state for an unused destination.
 *
 * @param[in] path Existing or new pathname.
 * @param[in] create Nonzero to start an empty document.
 * @return Owned store or null with errno set.
 */
static struct document_store *open_store(const char *path, int create) {
    char absolute[CUPID16_PATH_MAX + 1u];
    if (absolute_path(path, absolute) < 0)
        return 0;

    struct stat named;
    int exists = lstat(absolute, &named) == 0;
    if (!exists && errno != ENOENT)
        return 0;
    if (create == exists) {
        errno = create ? EEXIST : ENOENT;
        return 0;
    }
    if (!create && !S_ISREG(named.st_mode)) {
        errno = EINVAL;
        return 0;
    }

    size_t path_bytes = strlen(absolute) + 1u;
    struct document_store *store = calloc(1, sizeof *store + path_bytes);
    if (!store)
        return 0;
    store->source = store->stage = -1;
    store->mode = 0644;
    memcpy(store->path, absolute, path_bytes);
    if (create) {
        store->changed = 1;
        return store;
    }

    struct stat opened;
    store->source = open(absolute, O_RDONLY | O_NONBLOCK);
    if (store->source >= 0 && fcntl(store->source, F_SETFD, FD_CLOEXEC) == 0 &&
        fstat(store->source, &opened) == 0) {
        if (opened.st_dev != named.st_dev || opened.st_ino != named.st_ino ||
            !S_ISREG(opened.st_mode)) {
            errno = EAGAIN;
        } else if (store_read_index(store, opened.st_size) == 0) {
            store->mode = opened.st_mode & 0777u;
            return store;
        }
    }
    int error = errno;
    if (store->source >= 0)
        close(store->source);
    free(store);
    errno = error;
    return 0;
}

struct document_store *document_store_open(const char *path) {
    return open_store(path, 0);
}

struct document_store *document_store_create(const char *path) {
    return open_store(path, 1);
}

/**
 * @brief Find an ID's entry or its sorted insertion point.
 *
 * @param[in] store Open store.
 * @param[in] id ID to look up.
 * @return Ordinal in the range zero through the current count.
 */
static unsigned locate(const struct document_store *store, uint16_t id) {
    unsigned first = 0, last = store->count;
    while (first < last) {
        unsigned middle = first + (last - first) / 2u;
        if (store->entries[middle].id < id)
            first = middle + 1u;
        else
            last = middle;
    }
    return first;
}

/**
 * @brief Find the cache slot for an ID if it is currently retained.
 *
 * @param[in,out] store Open store.
 * @param[in] id Requested block ID.
 * @return Borrowed slot or null when absent.
 */
static struct store_cache *cached(struct document_store *store, uint16_t id) {
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i)
        if (store->cache[i].handle && store->cache[i].id == id)
            return &store->cache[i];
    return 0;
}

/**
 * @brief Drop an unlocked cached resource without changing the working index.
 *
 * @param[in,out] slot Cached slot, or null for a block with no cached handle.
 * @return Zero on success or -1 with errno set.
 */
static int release(struct store_cache *slot) {
    if (!slot || !slot->handle)
        return 0;
    if (slot->pinned)
        return fail(EBUSY);
    if (resource_close(slot->handle) < 0)
        return -1;
    slot->handle = 0;
    return 0;
}

/**
 * @brief Drop cached handles once all callers have released their views.
 *
 * @param[in,out] store Open store.
 * @return Zero on success or -1 with errno set.
 */
static int clear_cache(struct document_store *store) {
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i)
        if (store->cache[i].pinned)
            return fail(EBUSY);
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i)
        if (release(&store->cache[i]) < 0)
            return -1;
    return 0;
}

/**
 * @brief Reserve a cache slot, preferring any empty slot over an eviction.
 *
 * @param[in,out] store Open store.
 * @return Empty slot or null with errno set.
 */
static struct store_cache *reserve(struct document_store *store) {
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i)
        if (!store->cache[i].handle)
            return &store->cache[i];
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i) {
        unsigned index = (store->next_slot + i) % DOCUMENT_CACHE_LIMIT;
        struct store_cache *slot = &store->cache[index];
        if (!slot->pinned) {
            if (release(slot) < 0)
                return 0;
            store->next_slot = (index + 1u) % DOCUMENT_CACHE_LIMIT;
            return slot;
        }
    }
    errno = EBUSY;
    return 0;
}

int document_store_close(struct document_store *store) {
    if (!store)
        return fail(EINVAL);
    if (store->publishing)
        return fail(EBUSY);
    if (clear_cache(store) < 0)
        return -1;
    int error = store_clear_stage(store) < 0 ? errno : 0;
    if (store->source >= 0 && close(store->source) < 0 && !error)
        error = errno;
    free(store);
    return error ? fail(error) : 0;
}

int document_store_entry(const struct document_store *store, uint16_t index,
                         struct document_block *block) {
    if (!store || !block)
        return fail(EINVAL);
    if (index >= store->count)
        return 0;
    const struct store_entry *entry = &store->entries[index];
    *block = (struct document_block){entry->id, entry->range.bytes & ~STORE_STAGED,
                                     (entry->range.bytes & STORE_STAGED) != 0};
    return 1;
}

int document_store_dirty(const struct document_store *store) {
    return store && store->changed;
}

int document_store_lock(struct document_store *store, uint16_t id, struct resource_view *view) {
    if (!store || !id || !view)
        return fail(EINVAL);
    if (store->publishing)
        return fail(EBUSY);
    unsigned index = locate(store, id);
    if (index == store->count || store->entries[index].id != id)
        return fail(ENOENT);
    struct store_cache *slot = cached(store, id);
    if (slot && slot->pinned)
        return fail(EBUSY);
    if (!slot) {
        slot = reserve(store);
        if (!slot)
            return -1;
        int handle = store_bind_block(store, &store->entries[index]);
        if (handle < 0)
            return -1;
        *slot = (struct store_cache){id, handle, 0};
    }
    if (resource_lock(slot->handle, view) < 0) {
        int error = errno;
        release(slot);
        return fail(error);
    }
    slot->pinned = 1;
    return 0;
}

int document_store_unlock(struct document_store *store, uint16_t id) {
    if (!store || !id)
        return fail(EINVAL);
    struct store_cache *slot = cached(store, id);
    if (!slot || !slot->pinned)
        return fail(EINVAL);
    if (resource_unlock(slot->handle) < 0)
        return -1;
    slot->pinned = 0;
    return 0;
}

int document_store_evict(struct document_store *store, uint16_t id) {
    if (!store || !id)
        return fail(EINVAL);
    if (store->publishing)
        return fail(EBUSY);
    unsigned index = locate(store, id);
    if (index == store->count || store->entries[index].id != id)
        return fail(ENOENT);
    return release(cached(store, id));
}

int document_store_put(struct document_store *store, uint16_t id, const void *data,
                       uint16_t bytes) {
    if (!store || !id || !data || !bytes || bytes > DOCUMENT_BLOCK_BYTES)
        return fail(EINVAL);
    if ((uint32_t)(uintptr_t)data + bytes > UINT32_C(65536))
        return fail(EFAULT);
    if (store->publishing)
        return fail(EBUSY);

    unsigned index = locate(store, id);
    int insert = index == store->count || store->entries[index].id != id;
    if (insert && store->count == DOCUMENT_BLOCK_LIMIT)
        return fail(ENOSPC);
    if (release(cached(store, id)) < 0)
        return -1;

    struct resource_range range;
    if (store_stage(store, data, bytes, &range) < 0)
        return -1;
    if (insert) {
        for (unsigned i = store->count++; i > index; --i)
            store->entries[i] = store->entries[i - 1];
    }
    store->entries[index] = (struct store_entry){range, id};
    store->changed = 1;
    return 0;
}

int document_store_remove(struct document_store *store, uint16_t id) {
    if (!store || !id)
        return fail(EINVAL);
    if (store->publishing)
        return fail(EBUSY);
    unsigned index = locate(store, id);
    if (index == store->count || store->entries[index].id != id)
        return fail(ENOENT);
    if (release(cached(store, id)) < 0)
        return -1;
    --store->count;
    for (unsigned i = index; i < store->count; ++i)
        store->entries[i] = store->entries[i + 1];
    store->changed = 1;
    return 0;
}

int document_store_save(struct document_store *store, document_progress progress, void *context) {
    if (!store)
        return fail(EINVAL);
    if (store->publishing)
        return fail(EBUSY);
    if (clear_cache(store) < 0)
        return -1;
    if (!store->changed)
        return 0;
    store->publishing = 1;
    int result = store_publish(store, progress, context);
    store->publishing = 0;
    return result;
}
