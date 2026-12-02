/**
 * @file document_store_app.c
 * @brief Exercise large editable documents through the native SDK.
 */
#include <document_store.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

#define PAGE_COUNT 20u                           ///< Twenty 4 KiB blocks cross the 64 KiB boundary.
#define FIRST_ID 3u                              ///< Test block before the boundary.
#define HIGH_ID 57u                              ///< Test block after the boundary.
#define SHORT_BYTES (DOCUMENT_BLOCK_BYTES - 23u) ///< Length after editing the high block.

/** @brief Reused input buffer for staging one full-sized block. */
static uint8_t page[DOCUMENT_BLOCK_BYTES];

/**
 * @brief Produce repeatable data for independent read and disk checks.
 *
 * @param[in] id Application block ID.
 * @param[in] offset Byte offset within the block.
 * @param[in] revision Pattern revision.
 * @return Expected byte.
 */
static uint8_t pattern(unsigned id, unsigned offset, unsigned revision) {
    return id * 7u + offset * 3u + offset / 256u + revision * 19u;
}

/**
 * @brief Stage one block with a known pattern.
 *
 * @param[in,out] store Editable document.
 * @param[in] id Block to update.
 * @param[in] bytes New length.
 * @param[in] revision Pattern revision.
 * @return Zero on success or -1 with errno set.
 */
static int put(struct document_store *store, unsigned id, unsigned bytes, unsigned revision) {
    for (unsigned i = 0; i < bytes; ++i)
        page[i] = pattern(id, i, revision);
    return document_store_put(store, id, page, bytes);
}

/**
 * @brief Read a block in small chunks and verify every byte.
 *
 * @param[in,out] store Open document.
 * @param[in] id Block to read.
 * @param[in] bytes Expected length.
 * @param[in] revision Expected pattern revision.
 * @return Nonzero if the block and its lock lifetime are correct.
 */
static int match(struct document_store *store, unsigned id, unsigned bytes, unsigned revision) {
    struct resource_view view;
    if (document_store_lock(store, id, &view) < 0)
        return 0;
    int good = view.bytes == bytes;
    uint8_t buffer[128];
    for (unsigned offset = 0; good && offset < bytes;) {
        unsigned count = bytes - offset;
        if (count > sizeof buffer)
            count = sizeof buffer;
        if (resource_copy(&view, offset, buffer, count) < 0) {
            good = 0;
            break;
        }
        for (unsigned i = 0; i < count; ++i)
            if (buffer[i] != pattern(id, offset + i, revision))
                good = 0;
        offset += count;
    }
    return document_store_unlock(store, id) == 0 && good;
}

/**
 * @brief Create and publish a sample with sparse, stable IDs.
 *
 * @param[in] path Unused destination pathname.
 * @return Zero or a test failure code.
 */
static int create(const char *path) {
    struct document_store *store = document_store_create(path);
    if (!store || !document_store_dirty(store))
        return 10;
    for (unsigned i = PAGE_COUNT; i; --i)
        if (put(store, i * 3u, DOCUMENT_BLOCK_BYTES, 1) < 0)
            return 11;
    if (put(store, 65535u, 17, 1) < 0 || document_store_remove(store, 65535u) < 0)
        return 12;
    if (document_store_save(store, 0, 0) < 0 || document_store_dirty(store))
        return 13;
    return document_store_close(store) < 0 ? 14 : 0;
}

/**
 * @brief Cancel after writing three blocks of the replacement.
 *
 * @param[in] context Unused.
 * @param[in] written Number of complete blocks in the replacement file.
 * @param[in] total Total blocks to write.
 * @return Nonzero once an ordinary cancellation can be tested.
 */
static int cancel(void *context, uint16_t written, uint16_t total) {
    (void)context;
    return total == PAGE_COUNT && written == 3;
}

/**
 * @brief Exercise the cache with every slot pinned.
 *
 * @param[in,out] store Open sample document.
 * @return Nonzero if the pinned blocks stay valid and cannot be replaced.
 */
static int pins(struct document_store *store) {
    struct resource_view pinned[DOCUMENT_CACHE_LIMIT], extra;
    uint8_t byte;
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i)
        if (document_store_lock(store, (i + 1u) * 3u, &pinned[i]) < 0)
            return 0;
    if (document_store_lock(store, 12, &extra) >= 0 || errno != EBUSY ||
        document_store_lock(store, FIRST_ID, &extra) >= 0 || errno != EBUSY ||
        document_store_evict(store, FIRST_ID) >= 0 || errno != EBUSY ||
        document_store_put(store, FIRST_ID, page, 1) >= 0 || errno != EBUSY ||
        document_store_remove(store, FIRST_ID) >= 0 || errno != EBUSY ||
        document_store_save(store, 0, 0) >= 0 || errno != EBUSY ||
        document_store_close(store) >= 0 || errno != EBUSY || resource_compact() < 0 ||
        resource_copy(&pinned[0], 0, &byte, 1) < 0 || byte != pattern(FIRST_ID, 0, 1))
        return 0;
    for (unsigned i = 0; i < DOCUMENT_CACHE_LIMIT; ++i)
        if (document_store_unlock(store, (i + 1u) * 3u) < 0)
            return 0;
    return 1;
}

/**
 * @brief Edit opposite sides of the segment boundary and retry a canceled save.
 *
 * @param[in] path Existing sample document.
 * @return Zero or a test failure code.
 */
static int edit(const char *path) {
    struct document_store *store = document_store_open(path);
    if (!store || !pins(store))
        return 20;
    if (put(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 2) < 0 ||
        put(store, HIGH_ID, SHORT_BYTES, 2) < 0)
        return 21;
    struct document_block block;
    if (!document_store_dirty(store) ||
        document_store_entry(store, HIGH_ID / 3u - 1u, &block) != 1 || block.id != HIGH_ID ||
        block.bytes != SHORT_BYTES || !block.dirty)
        return 22;
    if (!match(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 2) ||
        !match(store, HIGH_ID, SHORT_BYTES, 2) || document_store_evict(store, FIRST_ID) < 0 ||
        document_store_evict(store, HIGH_ID) < 0 ||
        !match(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 2) || !match(store, HIGH_ID, SHORT_BYTES, 2))
        return 23;
    if (document_store_save(store, cancel, 0) >= 0 || errno != EINTR ||
        !document_store_dirty(store))
        return 24;
    struct document_store *previous = document_store_open(path);
    if (!previous || !match(previous, FIRST_ID, DOCUMENT_BLOCK_BYTES, 1) ||
        !match(previous, HIGH_ID, DOCUMENT_BLOCK_BYTES, 1) || document_store_close(previous) < 0)
        return 25;
    if (document_store_save(store, 0, 0) < 0 || document_store_dirty(store) ||
        document_store_entry(store, 0, &block) != 1 || block.dirty)
        return 26;
    return document_store_close(store) < 0 ? 27 : 0;
}

/**
 * @brief Check every saved block after reopening the document.
 *
 * @param[in] path Existing sample document.
 * @param[in] revision Expected revision for the first block.
 * @param[in] high_revision Expected revision for the high block.
 * @return Zero or a test failure code.
 */
static int check(const char *path, unsigned revision, unsigned high_revision) {
    struct document_store *store = document_store_open(path);
    if (!store || document_store_dirty(store))
        return 30;
    for (unsigned i = 0; i < PAGE_COUNT; ++i) {
        struct document_block entry;
        unsigned id = (i + 1u) * 3u;
        unsigned bytes = id == HIGH_ID && high_revision != 1 ? SHORT_BYTES : DOCUMENT_BLOCK_BYTES;
        unsigned expected = id == FIRST_ID ? revision : id == HIGH_ID ? high_revision : 1;
        if (document_store_entry(store, i, &entry) != 1 || entry.id != id || entry.dirty ||
            entry.bytes != bytes || !match(store, id, bytes, expected))
            return 31;
    }
    struct document_block extra;
    if (document_store_entry(store, PAGE_COUNT, &extra) != 0)
        return 32;
    return document_store_close(store) < 0 ? 33 : 0;
}

/**
 * @brief Publish the competing editor's version immediately before the first rename.
 *
 * @param[in,out] context Second editor's store.
 * @param[in] written Number of complete blocks.
 * @param[in] total Total blocks to write.
 * @return Nonzero if the second editor failed to save.
 */
static int publish_other(void *context, uint16_t written, uint16_t total) {
    return written == total && document_store_save(context, 0, 0) < 0;
}

/**
 * @brief Make a stale save encounter a winner published moments earlier.
 *
 * @param[in] path Existing sample document at revision two.
 * @return Zero or a test failure code.
 */
static int race(const char *path) {
    struct document_store *stale = document_store_open(path);
    struct document_store *winner = document_store_open(path);
    if (!stale || !winner || put(stale, FIRST_ID, DOCUMENT_BLOCK_BYTES, 4) < 0 ||
        put(winner, FIRST_ID, DOCUMENT_BLOCK_BYTES, 3) < 0)
        return 40;
    if (document_store_save(stale, publish_other, winner) >= 0 || errno != EAGAIN ||
        !document_store_dirty(stale) || document_store_dirty(winner) ||
        !match(stale, FIRST_ID, DOCUMENT_BLOCK_BYTES, 4) ||
        !match(winner, FIRST_ID, DOCUMENT_BLOCK_BYTES, 3))
        return 41;
    return document_store_close(winner) < 0 || document_store_close(stale) < 0 ? 42 : 0;
}

/**
 * @brief Pause a save so the host can turn off the guest mid-write.
 *
 * @param[in] context Unused.
 * @param[in] written Number of complete blocks.
 * @param[in] total Total blocks to write.
 * @return Nonzero to cancel if input resumes the guest.
 */
static int pause_save(void *context, uint16_t written, uint16_t total) {
    (void)context;
    if (written != 3 || total != PAGE_COUNT)
        return 0;
    static const char marker[] = "Replacement contains three blocks.\n";
    char input;
    write(STDOUT_FILENO, marker, sizeof marker - 1u);
    read(STDIN_FILENO, &input, 1);
    return 1;
}

/**
 * @brief Start a save the host will interrupt after writing part of the new snapshot.
 *
 * @param[in] path Original sample file.
 * @return A failure code if the save resumes.
 */
static int interrupt(const char *path) {
    struct document_store *store = document_store_open(path);
    if (!store || put(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 8) < 0)
        return 50;
    document_store_save(store, pause_save, 0);
    return 51;
}

/**
 * @brief Check preservation of pending edits and retry after a real ENOSPC.
 *
 * @param[in] path Original sample on a nearly full volume.
 * @return Zero or a test failure code.
 */
static int full(const char *path) {
    struct document_store *store = document_store_open(path);
    if (!store || put(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 2) < 0 ||
        put(store, HIGH_ID, SHORT_BYTES, 2) < 0)
        return 60;
    if (document_store_save(store, 0, 0) >= 0 || errno != ENOSPC || !document_store_dirty(store) ||
        !match(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 2) || !match(store, HIGH_ID, SHORT_BYTES, 2))
        return 61;
    static const char marker[] = "Replacement stopped on a full volume.\n";
    write(STDOUT_FILENO, marker, sizeof marker - 1u);
    struct document_store *saved = document_store_open(path);
    if (!saved || !match(saved, FIRST_ID, DOCUMENT_BLOCK_BYTES, 1) ||
        !match(saved, HIGH_ID, DOCUMENT_BLOCK_BYTES, 1) || document_store_close(saved) < 0)
        return 62;
    if (unlink("/filler") < 0 || document_store_save(store, 0, 0) < 0 ||
        document_store_dirty(store))
        return 63;
    return document_store_close(store) < 0 ? 64 : 0;
}

/**
 * @brief Reject a truncated index or detect the corrupted block on demand.
 *
 * @param[in] path Test input installed on the disk.
 * @param[in] indexed Nonzero for the truncated index fixture.
 * @return Zero or a test failure code.
 */
static int corrupt(const char *path, int indexed) {
    struct document_store *store = document_store_open(path);
    if (indexed)
        return !store && errno == EINVAL ? 0 : 70;
    struct resource_view view;
    if (!store || !match(store, FIRST_ID, DOCUMENT_BLOCK_BYTES, 1) ||
        document_store_lock(store, HIGH_ID, &view) >= 0 || errno != EIO ||
        !match(store, HIGH_ID + 3u, DOCUMENT_BLOCK_BYTES, 1))
        return 71;
    return document_store_close(store) < 0 ? 72 : 0;
}

/**
 * @brief Run one independently invoked test scenario.
 *
 * @param[in] argc Number of command-line arguments.
 * @param[in] argv Command name, scenario name and document path.
 * @return Zero on success or a scenario-specific failure code.
 */
int main(int argc, char **argv) {
    if (argc != 3)
        return 1;
    const char *scenario = argv[1], *path = argv[2];
    int result = 2;
    if (!strcmp(scenario, "create"))
        result = create(path);
    else if (!strcmp(scenario, "edit"))
        result = edit(path);
    else if (!strcmp(scenario, "check"))
        result = check(path, 2, 2);
    else if (!strcmp(scenario, "winner"))
        result = check(path, 3, 2);
    else if (!strcmp(scenario, "race"))
        result = race(path);
    else if (!strcmp(scenario, "interrupt"))
        result = interrupt(path);
    else if (!strcmp(scenario, "full"))
        result = full(path);
    else if (!strcmp(scenario, "index") || !strcmp(scenario, "payload"))
        result = corrupt(path, !strcmp(scenario, "index"));
    if (!result) {
        static const char message[] = "Document store check passed.\n";
        write(STDOUT_FILENO, message, sizeof message - 1u);
    }
    return result;
}
