/**
 * @file text_field.c
 * @brief Edit a bounded single-line value in place.
 */
#include "text_field.h"

void desktop_text_reset(struct desktop_text_field *field, char *text, uint16_t capacity) {
    *field = (struct desktop_text_field){.text = text, .capacity = capacity};
    text[0] = '\0';
}

/**
 * @brief Delete the character at the insertion point.
 * @param[in,out] field Field with a character at the current cursor position.
 * @return TEXT_EDITED.
 */
static enum desktop_text_change erase(struct desktop_text_field *field) {
    for (uint16_t i = field->cursor; i < field->length; ++i)
        field->text[i] = field->text[i + 1u];
    --field->length;
    return TEXT_EDITED;
}

enum desktop_text_change desktop_text_edit(struct desktop_text_field *field,
                                           const struct video_key *key) {
    uint16_t cursor = field->cursor;
    if (!key->character) {
        switch (key->scan) {
            case 0x47:
                cursor = 0;
                break;
            case 0x4b:
                if (cursor)
                    --cursor;
                break;
            case 0x4d:
                if (cursor < field->length)
                    ++cursor;
                break;
            case 0x4f:
                cursor = field->length;
                break;
            case 0x53:
                if (cursor < field->length)
                    return erase(field);
                break;
        }
        if (cursor == field->cursor)
            return TEXT_UNCHANGED;
        field->cursor = cursor;
        return TEXT_MOVED;
    }
    if (key->character == '\b' && cursor) {
        --field->cursor;
        return erase(field);
    }
    if (key->character < ' ' || key->character >= 0x7f || field->length + 1u >= field->capacity)
        return TEXT_UNCHANGED;
    for (uint16_t i = field->length + 1u; i > cursor; --i)
        field->text[i] = field->text[i - 1u];
    field->text[field->cursor++] = (char)key->character;
    ++field->length;
    return TEXT_EDITED;
}
