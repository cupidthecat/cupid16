/**
 * @file file_io.h
 * @brief File transfers and exclusive sibling files for native documents.
 */
#ifndef CUPID16_DOCUMENT_FILE_IO_H
#define CUPID16_DOCUMENT_FILE_IO_H

#include <sys/types.h>

#define DOCUMENT_TEMP_BYTES 12u ///< Temporary leaf capacity including the terminator.

/**
 * @brief Find the final component of a pathname.
 * @param[in] path NUL-terminated pathname.
 * @return Byte offset of the final component, which can be empty.
 */
unsigned document_leaf_offset(const char *path);

/**
 * @brief Anchor a pathname to the current directory if it is relative.
 * @param[in] path NUL-terminated pathname with a final component.
 * @param[out] result Buffer of CUPID16_PATH_MAX + 1 bytes.
 * @return Zero on success or -1 with errno set.
 */
int document_absolute_path(const char *path, char *result);

/**
 * @brief Reserve a temporary file beside its eventual destination.
 * @param[in] destination NUL-terminated path to the eventual file.
 * @param[in] kind A letter distinguishing the operation in the temporary name.
 * @param[in] mode Permission bits to use for the new file.
 * @param[out] path Buffer of CUPID16_PATH_MAX + 1 bytes for the temporary path.
 * @return Owned read/write descriptor with close-on-exec, or -1 with errno set.
 */
int document_temporary(const char *destination, char kind, mode_t mode, char *path);

/**
 * @brief Read the requested bytes, compensating for short reads.
 * @param[in] fd Readable descriptor.
 * @param[out] data Near buffer with room for bytes.
 * @param[in] bytes Exact length to read.
 * @return Zero on success or -1 with errno set. Early EOF yields EINVAL.
 */
int document_read_exact(int fd, void *data, uint16_t bytes);

/**
 * @brief Write the complete byte range, compensating for short writes.
 * @param[in] fd Writable descriptor.
 * @param[in] data Near buffer containing the bytes to write.
 * @param[in] bytes Exact length to write.
 * @return Zero on success or -1 with errno set.
 */
int document_write_all(int fd, const void *data, uint16_t bytes);

#endif
