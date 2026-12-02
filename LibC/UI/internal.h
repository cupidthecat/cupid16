/**
 * @file internal.h
 * @brief Metrics and shared queries used by the toolkit's layout, input and renderer.
 */
#ifndef CUPID16_UI_INTERNAL_H
#define CUPID16_UI_INTERNAL_H

#include "../scale.h"
#include <ui.h>

enum { UI_MARGIN = 10, UI_GAP = 6, UI_CELL = 6, UI_LINE = 12, UI_PAD = 4 };

/** @brief Copy visible caption bytes and optionally return the folded mnemonic. */
unsigned ui_caption(const char *label, char *output, unsigned capacity, char *mnemonic,
                    unsigned *position);
/** @brief Test whether a control owns a vertical collection of choices. */
int ui_vertical_items(unsigned kind);
/** @brief Test whether a control can take focus in this layout. */
int ui_available(const struct ui_control *control);
/** @brief Return the number of complete text rows that fit in the area. */
unsigned ui_rows(const struct ui_control *control);
/** @brief Return the next item at or after start, skipping folded descendants. */
unsigned ui_visible_item(const struct ui_control *control, unsigned start);
/** @brief Return an evenly divided horizontal item's area. */
struct ui_rect ui_strip_area(struct ui_rect area, unsigned index, unsigned count);
/** @brief Return the maximum number of visible glyphs in a text field. */
unsigned ui_columns(const struct ui_control *control);
/** @brief Locate the end of one wrapped row and return the next row's first byte. */
unsigned ui_text_line(const struct ui_text *text, unsigned start, unsigned columns, unsigned *end);
/** @brief Edit or navigate text. Return two for an edit, one for movement, or zero. */
int ui_text_key(struct ui_control *control, unsigned character, unsigned scan);
/** @brief Position the insertion point under a pointer press in the control. */
void ui_text_point(struct ui_control *control, int x, int y);
/** @brief Keep the current insertion point or selected item visible after layout changes. */
void ui_reveal(struct ui_control *control);

#endif
