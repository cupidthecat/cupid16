/**
 * @file host.h
 * @brief Keeps document windows and their outstanding application requests.
 */

#ifndef CUPID16_DESKTOP_DOCUMENT_HOST_H
#define CUPID16_DESKTOP_DOCUMENT_HOST_H

#include "catalog.h"
#include <sys/document.h>
#include <sys/stat.h>
#include <sys/video.h>

#define DESKTOP_DOCUMENT_WINDOWS 3u

/** @brief Text buffer and save state presented in one document window. */
struct document_view {
    struct document_app app;              ///< Application owning this window.
    char path[CUPID16_PATH_MAX + 1u];     ///< Absolute name of the current document.
    char title[65];                       ///< Short title for the window and its icon.
    struct stat identity;                 ///< Last version read or saved.
    char content[DOCUMENT_CONTENT_BYTES]; ///< Display text, with LF row separators.
    unsigned length, cursor, first_row;   ///< Text length, insertion offset and scroll row.
    unsigned anchor;                      ///< Fixed end of the highlighted selection.
    uint16_t flags;                       ///< Document format capabilities.
    uint8_t dirty;                        ///< Edits awaiting a successful save.
    const char *notice;                   ///< Message displayed in this window's footer.
};

/**
 * @brief Request a document or raise a window already displaying it.
 * @param[in] app Installed application selected by the caller.
 * @param[in] path Absolute document path, or null for a launcher request.
 * @param[in] info Selected file identity, or null for a launcher request.
 * @param[in] now Current desktop tick.
 * @param[out] shown Existing window slot to raise, or DESKTOP_DOCUMENT_WINDOWS for an async open.
 * @return Null on acceptance, or a message for the caller.
 */
const char *document_open_window(const struct document_app *app, const char *path,
                                 const struct stat *info, uint16_t now, unsigned *shown);

/**
 * @brief Apply an application reply to its document window.
 * @param[in] now Current desktop tick.
 * @param[out] changed Window to repaint or raise, or DESKTOP_DOCUMENT_WINDOWS if there is none.
 * @param[out] raise Nonzero when an open succeeded and its window should take focus.
 * @return A failed open's message, or null.
 */
const char *document_update_windows(uint16_t now, unsigned *changed, int *raise);

/**
 * @brief Look up a window's current text buffer.
 * @param[in] slot Window slot below DESKTOP_DOCUMENT_WINDOWS.
 * @return Borrowed state, with an empty application ID for an unused slot.
 */
const struct document_view *document_window(unsigned slot);

/**
 * @brief Close a document window and release its application if it has no other windows.
 * @param[in] slot Window slot.
 * @param[in] discard Nonzero if the user explicitly discarded unsaved edits.
 * @return Zero when edits or a pending request prevent closing.
 */
int document_close_window(unsigned slot, int discard);

/** @brief Return the first dirty window, or DESKTOP_DOCUMENT_WINDOWS when every file is saved. */
unsigned document_dirty_window(void);

/**
 * @brief Return the next visual row offset and locate the current row's end.
 * @param[in] view Displayed document.
 * @param[in] start Start offset of this visual row.
 * @param[in] columns Number of character cells in one row.
 * @param[out] end Offset just after its last visible character.
 * @return Start of the next row, or length plus one after the final row.
 */
unsigned document_line(const struct document_view *view, unsigned start, unsigned columns,
                       unsigned *end);

/**
 * @brief Find the cursor's visual position in the current window width.
 * @param[in] view Displayed document.
 * @param[in] columns Number of character cells in one row.
 * @param[out] column Cursor's character column within its row.
 * @return Zero-based row of the cursor.
 */
unsigned document_caret(const struct document_view *view, unsigned columns, unsigned *column);

/**
 * @brief Find the ordered endpoints of a document selection.
 * @param[in] view Open document.
 * @param[out] first First byte in the selection.
 * @param[out] last First byte after the selection.
 */
void document_selection(const struct document_view *view, unsigned *first, unsigned *last);

/**
 * @brief Handle one editing or scroll key.
 * @param[in] slot Focused document window.
 * @param[in] key BIOS key delivered by the desktop.
 * @param[in] columns Characters on a wrapped row.
 * @param[in] rows Visible text rows.
 * @param[in] now Current desktop tick.
 * @return Nonzero if the buffer, caret or footer needs repainting.
 */
int document_window_key(unsigned slot, const struct video_key *key, unsigned columns, unsigned rows,
                        uint16_t now);

/**
 * @brief Place a document's insertion point or extend a captured text selection.
 * @param[in] slot Focused document window.
 * @param[in] row Zero-based row in the visible area.
 * @param[in] column Zero-based character column, clamped to the row's end.
 * @param[in] columns Characters on a wrapped row.
 * @param[in] extend Nonzero to keep the original selection anchor.
 * @return Nonzero if the caret moved.
 */
int document_window_point(unsigned slot, unsigned row, unsigned column, unsigned columns,
                          int extend);

/**
 * @brief Cancel a pointer selection and return its caret to the press position.
 * @param[in] slot Captured document window.
 */
void document_cancel_selection(unsigned slot);

#endif
