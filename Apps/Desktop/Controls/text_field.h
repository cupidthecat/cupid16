/**
 * @file text_field.h
 * @brief State and keyboard editing for a single-line desktop text field.
 */
#ifndef CUPID16_DESKTOP_TEXT_FIELD_H
#define CUPID16_DESKTOP_TEXT_FIELD_H

#include <sys/video.h>

/** @brief Caller-owned text buffer and its insertion point. */
struct desktop_text_field {
    char *text;        ///< Borrowed buffer holding the null-terminated value.
    uint16_t capacity; ///< Buffer capacity in bytes, including the terminator.
    uint16_t length;   ///< Bytes in the current value, excluding the terminator.
    uint16_t cursor;   ///< Insertion point between bytes, from zero through length.
    uint8_t selected;  ///< Nonzero when the whole value is selected.
};

/** @brief Effect of a key on a text field. */
enum desktop_text_change {
    TEXT_UNCHANGED, ///< Nothing to redraw.
    TEXT_MOVED,     ///< The insertion point moved.
    TEXT_EDITED     ///< The buffer changed.
};

/**
 * @brief Bind a field to a string and put the caret at the end.
 * @param[out] field Field to initialize.
 * @param[in] text NUL-terminated string in writable storage that must outlive the field.
 * @param[in] capacity Total bytes in the buffer, including the terminator.
 * @param[in] select_all Nonzero to select the supplied value for replacement.
 * @pre The string and its terminator fit in capacity bytes.
 */
void desktop_text_begin(struct desktop_text_field *field, char *text, uint16_t capacity,
                        int select_all);

/**
 * @brief Apply a printable ASCII character or an editing key.
 * @param[in,out] field Initialized text field.
 * @param[in] key BIOS character and scan code with extended keys represented by a zero character.
 * @return Whether the buffer or insertion point changed.
 */
enum desktop_text_change desktop_text_edit(struct desktop_text_field *field,
                                           const struct video_key *key);

#endif
