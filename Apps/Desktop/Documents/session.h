/**
 * @file session.h
 * @brief Exchanges document requests with installed native children.
 */

#ifndef CUPID16_DESKTOP_DOCUMENT_SESSION_H
#define CUPID16_DESKTOP_DOCUMENT_SESSION_H

#include "catalog.h"
#include <sys/document.h>
#include <sys/stat.h>

/** @brief Outcome of polling the active exchange. */
enum document_progress {
    DOCUMENT_IDLE,
    DOCUMENT_PENDING,
    DOCUMENT_ANSWERED,
    DOCUMENT_DISCONNECTED
};

/** @brief A complete reply owned by the session module. */
struct document_answer {
    struct document_reply reply;
    char content[DOCUMENT_CONTENT_BYTES];
};

/**
 * @brief Start one exchange, reusing the application child when available.
 * @param[in] app Registered native application to contact.
 * @param[in] operation Protocol operation.
 * @param[in] path Stable absolute document path until the reply, or null for DOCUMENT_SHOW.
 * @param[in] selected Expected file identity, or null for DOCUMENT_SHOW.
 * @param[in] content Save buffer retained by the caller until the reply. May be null if empty.
 * @param[in] length Number of bytes in content.
 * @param[in] now BIOS tick at the start of the request.
 * @return Null if queued, or a message describing a failure before delivery.
 */
const char *document_begin(const struct document_app *app, enum document_operation operation,
                           const char *path, const struct stat *selected, const char *content,
                           unsigned length, uint16_t now);

/**
 * @brief Advance partial writes and reads without holding up desktop input.
 * @param[in] now Current BIOS tick.
 * @param[out] answer On DOCUMENT_ANSWERED, a borrowed reply valid until the next begin.
 * @return Current exchange status. An answer or disconnect is reported once.
 */
enum document_progress document_step(uint16_t now, const struct document_answer **answer);

/** @brief Return nonzero while an application owes a reply. */
int document_waiting(void);

/**
 * @brief Disconnect an application whose last window closed.
 * @param[in] id Manifest identifier, or null to drain all children at desktop exit.
 */
void document_disconnect(const char *id);

/**
 * @brief Retire enough idle helpers to leave the given number of document processes.
 * @param[in] remaining Number of application transport slots left for documents.
 * @pre The desktop owns the display and has no pending document exchange.
 * @note Document windows keep their content and reconnect on the next request.
 */
void document_limit_helpers(unsigned remaining);

#endif
