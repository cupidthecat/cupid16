/**
 * @file edit.c
 * @brief Bounded single-line and multiline text editing for SDK controls.
 */
#include "internal.h"

#include <errno.h>

int ui_bind_text(struct ui_text *text, char *buffer, uint16_t capacity) {
    if (!text || !buffer) {
        errno = EINVAL;
        return -1;
    }
    unsigned length = 0;
    while (length < capacity && buffer[length])
        ++length;
    if (length == capacity) {
        errno = EINVAL;
        return -1;
    }
    *text = (struct ui_text){buffer, capacity, length, length, 0};
    return 0;
}

unsigned ui_columns(const struct ui_control *control) {
    return control->area.w > 2 * UI_PAD + UI_CELL ? (control->area.w - 2 * UI_PAD) / UI_CELL : 1;
}

unsigned ui_text_line(const struct ui_text *text, unsigned start, unsigned columns, unsigned *end) {
    unsigned at = start;
    while (at < text->length && at - start < columns && text->buffer[at] != '\n')
        ++at;
    *end = at;
    return at == text->length || text->buffer[at] == '\n' ? at + 1u : at;
}

/**
 * @brief Find the row containing the caret and the row that precedes it.
 * @param[in] text Text with a valid caret offset.
 * @param[in] columns Characters in a wrapped row.
 * @param[out] prior Beginning of the previous row, or UI_NO_INDEX for the first.
 * @return Beginning of the row containing the caret.
 */
static unsigned caret_line(const struct ui_text *text, unsigned columns, unsigned *prior) {
    unsigned start = 0, end;
    *prior = UI_NO_INDEX;
    for (;;) {
        unsigned next = ui_text_line(text, start, columns, &end);
        if (next > text->caret)
            return start;
        *prior = start;
        start = next;
    }
}

/**
 * @brief Scroll a text binding just far enough to expose its caret.
 * @param[in,out] control Field or editor whose text must remain reachable.
 */
static void reveal_text(struct ui_control *control) {
    struct ui_text *text = &control->data.text;
    if (!text->buffer)
        return;
    unsigned columns = ui_columns(control);
    if (control->kind == UI_FIELD) {
        if (text->caret < text->first)
            text->first = text->caret;
        else if (text->caret - text->first >= columns)
            text->first = text->caret - columns + 1u;
        return;
    }
    unsigned previous;
    unsigned current = caret_line(text, columns, &previous);
    unsigned first = 0, end;
    while (first < text->first && first < current) {
        unsigned next = ui_text_line(text, first, columns, &end);
        if (next > text->first)
            break;
        first = next;
    }
    unsigned limit = first;
    for (unsigned row = 0; row < ui_rows(control) && limit <= current; ++row)
        limit = ui_text_line(text, limit, columns, &end);
    while (limit <= current && first < current) {
        first = ui_text_line(text, first, columns, &end);
        limit = ui_text_line(text, limit, columns, &end);
    }
    text->first = first;
}

void ui_reveal(struct ui_control *control) {
    if (control->kind == UI_FIELD || control->kind == UI_EDITOR) {
        reveal_text(control);
    } else if (ui_vertical_items(control->kind)) {
        struct ui_choices *choices = &control->data.choices;
        if (choices->selected >= choices->count)
            return;
        if (choices->selected < choices->first)
            choices->first = choices->selected;
        unsigned at = ui_visible_item(control, choices->first);
        for (unsigned i = 0; i < ui_rows(control) && at <= choices->selected; ++i)
            at = ui_visible_item(control, at + 1u);
        while (at <= choices->selected && choices->first < choices->selected) {
            choices->first = ui_visible_item(control, choices->first + 1u);
            at = ui_visible_item(control, at + 1u);
        }
    }
}

/**
 * @brief Resolve a navigation key against the caret's current visual row.
 * @param[in] control Field or editor involved in navigation.
 * @param[in] scan BIOS navigation key.
 * @return New caret offset, equal to the current offset for unsupported keys.
 */
static unsigned navigate(const struct ui_control *control, unsigned scan) {
    const struct ui_text *text = &control->data.text;
    unsigned caret = text->caret;
    if (scan == 0x4b)
        return caret ? caret - 1u : caret;
    if (scan == 0x4d)
        return caret < text->length ? caret + 1u : caret;
    if (control->kind == UI_FIELD)
        return scan == 0x47 ? 0 : scan == 0x4f ? text->length : caret;
    unsigned columns = ui_columns(control), prior, end;
    unsigned row = caret_line(text, columns, &prior);
    unsigned next = ui_text_line(text, row, columns, &end);
    if (scan == 0x47)
        return row;
    if (scan == 0x4f)
        return next == end ? end - 1u : end;
    if (scan == 0x48 && prior != UI_NO_INDEX)
        next = prior;
    else if (scan != 0x50 || next > text->length)
        return caret;
    unsigned following = ui_text_line(text, next, columns, &end);
    if (following == end)
        --end;
    unsigned column = caret - row;
    return column < end - next ? next + column : end;
}

int ui_text_key(struct ui_control *control, unsigned character, unsigned scan) {
    struct ui_text *text = &control->data.text;
    if (!text->buffer)
        return 0;
    int result = 1;
    if ((character >= ' ' && character < 127) ||
        (character == '\r' && control->kind == UI_EDITOR)) {
        if (text->length + 1u >= text->capacity)
            return 0;
        for (unsigned i = text->length + 1u; i > text->caret; --i)
            text->buffer[i] = text->buffer[i - 1u];
        text->buffer[text->caret++] = character == '\r' ? '\n' : character;
        ++text->length;
        result = 2;
    } else if ((character == '\b' && text->caret) ||
               (!character && scan == 0x53 && text->caret < text->length)) {
        if (character)
            --text->caret;
        for (unsigned i = text->caret; i < text->length; ++i)
            text->buffer[i] = text->buffer[i + 1u];
        --text->length;
        result = 2;
    } else if (!character) {
        unsigned caret = navigate(control, scan);
        if (caret == text->caret)
            return 0;
        text->caret = caret;
    } else {
        return 0;
    }
    reveal_text(control);
    return result;
}

void ui_text_point(struct ui_control *control, int x, int y) {
    struct ui_text *text = &control->data.text;
    if (!text->buffer)
        return;
    x -= control->area.x + UI_PAD;
    y -= control->area.y + UI_PAD / 2;
    unsigned column = x > 0 ? (x + UI_CELL / 2) / UI_CELL : 0;
    unsigned start = text->first, end = text->length;
    if (control->kind == UI_EDITOR) {
        unsigned rows = y > 0 ? y / UI_LINE : 0;
        unsigned columns = ui_columns(control);
        while (rows--) {
            unsigned next = ui_text_line(text, start, columns, &end);
            if (next > text->length)
                break;
            start = next;
        }
        unsigned next = ui_text_line(text, start, columns, &end);
        if (next == end)
            --end;
    }
    text->caret = column < end - start ? start + column : end;
    reveal_text(control);
}
