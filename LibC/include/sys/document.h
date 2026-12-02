/**
 * @file document.h
 * @brief Defines the request and reply messages for desktop document handlers.
 */

#ifndef CUPID16_SYS_DOCUMENT_H
#define CUPID16_SYS_DOCUMENT_H

#include <stdint.h>

/** @brief Version of the binary document exchange. */
#define DOCUMENT_PROTOCOL 1u
/** @brief Maximum edit or display payload in bytes. */
#define DOCUMENT_CONTENT_BYTES 2048u

/** @brief Operations sent on a document handler's standard input. */
enum document_operation {
    DOCUMENT_SHOW, ///< Open an application window without a document.
    DOCUMENT_OPEN, ///< Open the regular file identified by the attached path.
    DOCUMENT_SAVE  ///< Save the bytes associated with the open document.
};

/** @brief The result returned on the handler's standard output. */
enum document_status {
    DOCUMENT_OK,        ///< The request completed successfully.
    DOCUMENT_MISSING,   ///< The file no longer exists at the supplied path.
    DOCUMENT_CHANGED,   ///< The current file differs from the selected or opened file.
    DOCUMENT_REFUSED,   ///< The handler cannot perform the operation on this file.
    DOCUMENT_READ_ONLY, ///< The volume rejected the write.
    DOCUMENT_IO         ///< An input or output operation failed.
};

/** @brief Properties returned with a successful document open. */
enum document_format {
    DOCUMENT_EDITABLE = 1u, ///< This complete buffer can be edited and saved.
    DOCUMENT_TRUNCATED = 2u ///< Additional bytes exist past the displayed buffer.
};

/**
 * @brief Request header followed by path_bytes and then data_bytes bytes.
 *
 * The header is 24 bytes, with little-endian words. An open includes a NUL-terminated absolute path
 * and the file identity selected by the caller. Show sends neither payload.
 * Save sends the open file identity, path and replacement data.
 */
struct document_request {
    uint16_t version;    ///< DOCUMENT_PROTOCOL.
    uint16_t operation;  ///< One document_operation value.
    uint16_t path_bytes; ///< Count including the path terminator, or zero for DOCUMENT_SHOW.
    uint16_t data_bytes; ///< Count of bytes following the path.
    uint16_t device;     ///< Native volume containing the selected file.
    uint16_t reserved;   ///< Set to zero.
    uint32_t inode;      ///< File identifier on that volume.
    uint32_t size;       ///< File length in bytes at selection or the last successful save.
    uint32_t modified;   ///< File modification time in seconds since the Unix epoch.
};

/** @brief A 24-byte little-endian reply header followed by display text after a successful open. */
struct document_reply {
    uint16_t version;    ///< DOCUMENT_PROTOCOL.
    uint16_t status;     ///< One document_status value.
    uint16_t flags;      ///< Capabilities from document_format on success.
    uint16_t data_bytes; ///< Count of following display bytes, without a terminator.
    uint16_t device;     ///< Native volume after a successful open or save.
    uint16_t reserved;   ///< Set to zero.
    uint32_t inode;      ///< File identifier after a successful open or save.
    uint32_t size;       ///< File length in bytes after a successful open or save.
    uint32_t modified; ///< Modification time in Unix epoch seconds after a successful open or save.
};

#endif
