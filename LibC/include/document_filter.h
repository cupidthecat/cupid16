/**
 * @file document_filter.h
 * @brief Application-scoped discovery and streaming conversion of external formats.
 */
#ifndef CUPID16_DOCUMENT_FILTER_H
#define CUPID16_DOCUMENT_FILTER_H

#include <stdint.h>

/** @brief Operation used to select the available formats. */
enum document_format_direction {
    DOCUMENT_IMPORT, ///< List filters that can recognize and read a file.
    DOCUMENT_EXPORT  ///< List filters that can write a file.
};

/**
 * @brief Report completed work and offer a chance to cancel.
 * @param[in] context Caller argument.
 * @param[in] done Completed units of work.
 * @param[in] total Total units estimated by the filter.
 * @return Nonzero to cancel or zero to continue.
 */
typedef int (*document_filter_progress)(void *context, uint16_t done, uint16_t total);

/** @brief Borrowed stream and progress state, valid only during a filter callback. */
struct document_stream {
    int fd;                            ///< Seekable native file descriptor.
    document_filter_progress progress; ///< Optional cancellation and progress callback.
    void *context;                     ///< Argument passed to progress.
};

/**
 * @brief Identify a format from file contents.
 * @param[in] fd Borrowed readable descriptor positioned at zero.
 * @return One on match, zero for another format, or -1 with errno set.
 */
typedef int (*document_filter_probe)(int fd);

/**
 * @brief Decode the stream into the format's application object.
 * @param[in,out] stream Borrowed input positioned at zero.
 * @param[out] object Format-specific destination object. Preserve its old value on failure.
 * @return Zero on success or -1 with errno set.
 */
typedef int (*document_filter_reader)(const struct document_stream *stream, void *object);

/**
 * @brief Write the application object to the stream.
 * @param[in,out] stream Borrowed output positioned at zero in an empty temporary file.
 * @param[in] object Format-specific source object.
 * @return Zero on success or -1 with errno set.
 */
typedef int (*document_filter_writer)(const struct document_stream *stream, const void *object);

/** @brief Format name shown by a picker and operations implemented by the filter. */
struct document_filter {
    const char *label;            ///< Display name including the format's short name.
    const char *extension;        ///< Suggested extension, including the leading dot.
    const char *import_note;      ///< Optional picker hint about import behavior.
    const char *export_note;      ///< Optional picker hint about export behavior.
    document_filter_probe probe;  ///< Content identification, required for import.
    document_filter_reader read;  ///< Import callback, or null for export only.
    document_filter_writer write; ///< Export callback, or null for import only.
};

/** @brief A caller's registration table. Entries are borrowed for the lifetime of the table. */
struct document_filter_set {
    const struct document_filter *const *formats; ///< Filter descriptors in picker order.
    uint16_t count;                               ///< Number of pointers in formats.
};

/**
 * @brief Find the format at a picker position for one direction.
 * @param[in] filters Caller-owned registration table.
 * @param[in] direction Import or export.
 * @param[in] index Zero-based position among the filters supporting this direction.
 * @return Borrowed filter descriptor, or null if the list ends.
 */
const struct document_filter *document_filter_at(const struct document_filter_set *filters,
                                                 enum document_format_direction direction,
                                                 uint16_t index);

/**
 * @brief Find and read a supported file without changing descriptor ownership in the caller.
 *
 * The library opens and closes the file. It presents a fresh stream at byte
 * zero to each probe and to the matching decoder. Callbacks may seek and
 * transfer bytes through the borrowed descriptor.
 *
 * @param[in] filters Application's import filters.
 * @param[in] selected A registered import format, or null to identify from all imports.
 * @param[in] path Path to a regular input file.
 * @param[out] object Destination of the type accepted by the selected filter.
 * @param[in] progress Optional callback.
 * @param[in] context Argument passed to progress.
 * @return Zero on success or -1 with errno set. ENOSYS means an unsupported
 *     format, EINVAL invalid or truncated data, and EINTR cancellation.
 */
int document_filter_import(const struct document_filter_set *filters,
                           const struct document_filter *selected, const char *path, void *object,
                           document_filter_progress progress, void *context);

/**
 * @brief Publish a converted file after its writer completes successfully.
 *
 * The library owns the writer's temporary stream. If current is -1, the
 * destination must be unused. Otherwise the final rename requires the
 * destination to still name the regular file open on current.
 *
 * @param[in] filters Application's export filters.
 * @param[in] selected Registered export format.
 * @param[in] path Destination pathname.
 * @param[in] object Source of the type accepted by the selected filter.
 * @param[in] current Borrowed descriptor of an approved replacement, or -1.
 * @param[in] progress Optional callback.
 * @param[in] context Argument passed to progress.
 * @return Zero on success or -1 with errno set. EEXIST means an occupied
 *     new name, EAGAIN a changed replacement, and ENOSPC a full volume.
 */
int document_filter_export(const struct document_filter_set *filters,
                           const struct document_filter *selected, const char *path,
                           const void *object, int current, document_filter_progress progress,
                           void *context);

/**
 * @brief Read a fixed portion of a format, including across short reads.
 * @param[in] stream Borrowed input.
 * @param[out] data Near buffer with room for the requested data.
 * @param[in] bytes Required length.
 * @return Zero on success or -1 with errno set. Early EOF yields EINVAL.
 */
int document_stream_read(const struct document_stream *stream, void *data, uint16_t bytes);

/**
 * @brief Write all bytes in a portion of a format.
 * @param[in] stream Borrowed temporary output.
 * @param[in] data Near buffer containing the bytes.
 * @param[in] bytes Length to write.
 * @return Zero on success or -1 with errno set.
 */
int document_stream_write(const struct document_stream *stream, const void *data, uint16_t bytes);

/**
 * @brief Report progress before the next portion or before committing a completed conversion.
 * @param[in] stream Current conversion.
 * @param[in] done Completed units.
 * @param[in] total Total units.
 * @return Zero to continue or -1 with errno set to EINTR.
 */
int document_stream_step(const struct document_stream *stream, uint16_t done, uint16_t total);

#endif
