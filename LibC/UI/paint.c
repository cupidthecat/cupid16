/**
 * @file paint.c
 * @brief Turn control state into one bounded desktop presentation.
 */
#include "internal.h"

#include <errno.h>
#include <string.h>

enum { INK, FOCUS, PANEL = 7, SHADOW, PAPER = 15 };

/** @brief An unpublished frame with a sticky overflow flag. */
struct painter {
    struct desktop_frame frame; ///< Commands built for one repaint.
    int overflow;               ///< Set if a requested visible command could not fit.
};

/** @brief Append a visible rectangle or text span to the unpublished frame. */
static void draw(struct painter *paint, struct ui_rect area, unsigned kind, unsigned color,
                 const char *text, unsigned count) {
    if (!area.w || !area.h)
        return;
    struct desktop_frame *frame = &paint->frame;
    if (frame->count >= DESKTOP_DRAW_LIMIT || count > DESKTOP_TEXT_BYTES - frame->chars) {
        paint->overflow = 1;
        return;
    }
    frame->draw[frame->count++] =
        (struct desktop_draw){area.x, area.y, area.w, area.h, kind, color, frame->chars, count};
    for (unsigned i = 0; i < count; ++i) {
        unsigned ch = (uint8_t)text[i];
        frame->text[frame->chars++] = ch < 32 || ch > 126 ? '?' : ch;
    }
}

/** @brief Draw a boxed caption with an optional short marker before its text. */
static void caption(struct painter *paint, struct ui_rect area, unsigned kind, unsigned fg,
                    unsigned bg, const char *label, const char *prefix) {
    char text[104];
    unsigned cells = area.w > 2 * UI_PAD ? (area.w - 2 * UI_PAD) / UI_CELL : 0;
    unsigned leading = prefix ? strlen(prefix) : 0;
    if (cells >= sizeof text)
        cells = sizeof text - 1u;
    if (leading > cells)
        leading = cells;
    if (leading)
        memcpy(text, prefix, leading);
    unsigned mnemonic;
    unsigned count = ui_caption(label, text + leading, cells - leading, 0, &mnemonic) + leading;
    if (mnemonic < 95u && leading + mnemonic < 95u) {
        text[count++] = 32u + leading + mnemonic;
        kind |= DESKTOP_MNEMONIC;
    }
    draw(paint, area, kind, fg | (bg << 4u), text, count);
}

/** @brief Paint the selection state of a label, button, checkbox or radio control. */
static void paint_command(struct painter *paint, const struct ui_control *control, int focused) {
    unsigned fg = focused ? PAPER : control->flags & UI_DISABLED ? SHADOW : INK;
    unsigned bg = focused ? FOCUS : PANEL;
    unsigned kind = control->kind == UI_BUTTON ? DESKTOP_BUTTON : DESKTOP_CAPTION;
    const char *marker = 0;
    if (control->kind == UI_CHECKBOX)
        marker = control->data.range.value ? "[x] " : "[ ] ";
    if (control->kind == UI_RADIO)
        marker = control->data.range.value ? "(*) " : "( ) ";
    caption(paint, control->area, kind, fg, bg, control->label, marker);
}

/** @brief Draw the current text slice and its insertion point. */
static void paint_text(struct painter *paint, const struct ui_control *control, int focused) {
    const struct ui_text *text = &control->data.text;
    struct ui_rect area = control->area;
    int disabled = control->flags & UI_DISABLED;
    draw(paint, area, DESKTOP_FILL, disabled ? PANEL : PAPER, 0, 0);
    if (!text->buffer || area.w <= 2 * UI_PAD || area.h < UI_LINE)
        return;
    unsigned columns = ui_columns(control), start = text->first;
    unsigned rows = control->kind == UI_FIELD ? 1 : ui_rows(control);
    unsigned y = area.y + (control->kind == UI_FIELD ? (area.h - 8u) / 2u : UI_PAD / 2u);
    for (unsigned i = 0; i < rows && start <= text->length; ++i, y += UI_LINE) {
        unsigned end = text->length;
        unsigned next = end + 1u;
        if (control->kind == UI_EDITOR)
            next = ui_text_line(text, start, columns, &end);
        if (end - start > columns)
            end = start + columns;
        struct ui_rect line = {area.x + UI_PAD, y, area.w - 2 * UI_PAD, 8};
        if (end > start)
            draw(paint, line, DESKTOP_LABEL, disabled ? SHADOW : INK, text->buffer + start,
                 end - start);
        if (focused && text->caret >= start && text->caret < next && text->caret <= end) {
            unsigned x = line.x + (text->caret - start) * UI_CELL;
            draw(paint, (struct ui_rect){x, y + 8u, UI_CELL - 1u, 1}, DESKTOP_FILL, FOCUS, 0, 0);
        }
        start = next;
    }
}

/** @brief Paint a row or cell, including its selection, swatch and tree marker. */
static void paint_item(struct painter *paint, const struct ui_control *control, struct ui_rect area,
                       unsigned index, int focused) {
    const struct ui_choices *choices = &control->data.choices;
    const struct ui_item *item = &choices->items[index];
    int selected = index == choices->selected;
    int disabled = (control->flags & UI_DISABLED) || (item->flags & UI_ITEM_DISABLED);
    unsigned fg = disabled ? SHADOW : selected ? PAPER : INK;
    unsigned bg = selected && !disabled ? (focused ? FOCUS : SHADOW) : PAPER;
    const char *prefix = 0;
    if (control->kind == UI_TREE) {
        unsigned indent = 8u * item->depth;
        if (indent >= area.w)
            return;
        area.x += indent;
        area.w -= indent;
        int children =
            index + 1u < choices->count && choices->items[index + 1u].depth > item->depth;
        prefix = children ? (item->flags & UI_ITEM_FOLDED ? "+ " : "- ") : "  ";
    }
    if (item->flags & UI_ITEM_COLOR) {
        bg = item->color & 15u;
        fg = bg >= 7u ? INK : PAPER;
        if (selected)
            prefix = "*";
    }
    unsigned kind = ui_vertical_items(control->kind) ? DESKTOP_CAPTION : DESKTOP_BUTTON;
    caption(paint, area, kind, fg, bg, item->label, prefix);
}

/** @brief Paint the visible part of a list or the cells of a command strip. */
static void paint_choices(struct painter *paint, const struct ui_control *control, int focused) {
    const struct ui_choices *choices = &control->data.choices;
    if (!ui_vertical_items(control->kind)) {
        for (unsigned i = 0; i < choices->count; ++i) {
            struct ui_rect box = ui_strip_area(control->area, i, choices->count);
            if (box.w > 1)
                --box.w;
            paint_item(paint, control, box, i, focused);
        }
        return;
    }
    draw(paint, control->area, DESKTOP_FILL, PAPER, 0, 0);
    unsigned index = ui_visible_item(control, choices->first);
    for (unsigned row = 0; row < ui_rows(control) && index < choices->count; ++row) {
        struct ui_rect box = {control->area.x + 1u, control->area.y + row * UI_LINE + 1u,
                              control->area.w - 2u, UI_LINE};
        if (control->area.w > 2)
            paint_item(paint, control, box, index, focused);
        index = ui_visible_item(control, index + 1u);
    }
}

/** @brief Paint a progress fill or one position along a scrollbar or slider track. */
static void paint_range(struct painter *paint, const struct ui_control *control, int focused) {
    struct ui_rect area = control->area;
    unsigned value = control->data.range.value, max = control->data.range.maximum;
    if (value > max)
        value = max;
    int vertical = control->flags & UI_VERTICAL;
    if (vertical && area.w > 16) {
        area.x += (area.w - 16u) / 2u;
        area.w = 16;
    } else if (!vertical && area.h > 14) {
        area.y += (area.h - 14u) / 2u;
        area.h = 14;
    }
    struct ui_rect track = area;
    unsigned surface = PAPER;
    if (control->kind == UI_SLIDER) {
        if (vertical && track.w > 4) {
            track.x += (track.w - 4u) / 2u;
            track.w = 4;
        } else if (!vertical && track.h > 4) {
            track.y += (track.h - 4u) / 2u;
            track.h = 4;
        }
        surface = SHADOW;
    }
    draw(paint, track, DESKTOP_FILL, surface, 0, 0);
    uint16_t *span = vertical ? &area.h : &area.w;
    uint16_t *position = vertical ? &area.y : &area.x;
    unsigned thumb = control->kind == UI_PROGRESS ? 0 : (*span < 8 ? *span : 8);
    unsigned extent = max ? divide_u32_u16((uint32_t)(*span - thumb) * value, max, 0) : 0;
    *span = thumb ? thumb : extent;
    if (thumb)
        *position += extent;
    draw(paint, area, DESKTOP_FILL, focused || control->kind == UI_PROGRESS ? FOCUS : SHADOW, 0, 0);
}

int ui_present(const struct ui_form *form) {
    struct painter paint = {0};
    paint.frame.background = PANEL;
    for (unsigned i = 0; i < form->count; ++i) {
        const struct ui_control *control = &form->controls[i];
        if (!control->area.w || (control->flags & UI_HIDDEN))
            continue;
        int focused = form->active && form->focus == i && ui_available(control);
        if (control->kind == UI_FIELD || control->kind == UI_EDITOR)
            paint_text(&paint, control, focused);
        else if (control->kind >= UI_MENU && control->kind <= UI_TABS)
            paint_choices(&paint, control, focused);
        else if (control->kind >= UI_SLIDER)
            paint_range(&paint, control, focused);
        else
            paint_command(&paint, control, focused);
    }
    if (paint.overflow) {
        errno = ENOSPC;
        return -1;
    }
    return desktop_present(form->window, &paint.frame);
}
