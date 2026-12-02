/**
 * @file view.h
 * @brief Clip Book's VGA window, preview panes and pointer hit areas.
 */
#ifndef CUPID16_CLIPBOOK_VIEW_H
#define CUPID16_CLIPBOOK_VIEW_H

#include "../Desktop/Controls/text_field.h"
#include "book.h"

#define CLIP_ROWS 19u ///< Number of names shown at once.

/** @brief Commands available in the toolbar and through the keyboard. */
enum clip_action { CLIP_KEEP, CLIP_COPY, CLIP_RENAME, CLIP_DELETE, CLIP_CLOSE, CLIP_NO_ACTION };

/** @brief Initialize the canvas and draw the window frame. Return zero on success. */
int clip_view_open(void);

/**
 * @brief Draw the visible rows and highlight the selected name.
 * @param[in] index Saved clip list.
 * @param[in] first List index of the top row.
 * @param[in] selected List index of the focused item.
 */
void clip_view_names(const struct clip_index *index, unsigned first, unsigned selected);

/**
 * @brief Draw a single text page or bitmap preview.
 * @param[in] item Selected entry, or null for an empty book.
 * @param[in] data Loaded payload, or null if the selected clip could not be read.
 * @param[in] page Zero-based text page.
 * @return Nonzero when another text page follows.
 */
int clip_view_preview(const struct clip_entry *item, const uint8_t *data, unsigned page);

/**
 * @brief Paint the footer and optional name field.
 * @param[in] message Current status or prompt title.
 * @param[in] field Active name field, or null.
 * @param[in] confirm Nonzero when Enter confirms a prompt and Escape cancels it.
 */
void clip_view_status(const char *message, const struct desktop_text_field *field, int confirm);

/**
 * @brief Find the toolbar command at a pointer location.
 * @param[in] x Screen column.
 * @param[in] y Screen row.
 * @return Command index or CLIP_NO_ACTION.
 */
enum clip_action clip_view_command(int x, int y);

/**
 * @brief Find the name row under the pointer.
 * @param[in] x Screen column.
 * @param[in] y Screen row.
 * @return Visible row, or CLIP_ROWS outside the list.
 */
unsigned clip_view_row(int x, int y);

/** @brief Restore the saved pixels under the pointer. */
void clip_view_hide_pointer(void);

/**
 * @brief Save the pixels under the pointer and draw it at its new position.
 * @param[in] x Screen column of the hot spot.
 * @param[in] y Screen row of the hot spot.
 */
void clip_view_pointer(int x, int y);

#endif
