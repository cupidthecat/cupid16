/**
 * @file layout.c
 * @brief Measure text, order controls and compute window-relative geometry.
 */
#include "internal.h"

/** @brief Fold one ASCII mnemonic letter to lowercase. */
static char fold(char value) {
    return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

unsigned ui_caption(const char *label, char *output, unsigned capacity, char *mnemonic,
                    unsigned *position) {
    unsigned length = 0;
    if (mnemonic)
        *mnemonic = 0;
    if (position)
        *position = UI_NO_INDEX;
    if (!label)
        return 0;
    while (*label && length < capacity) {
        char ch = *label++;
        if (ch == '&' && *label) {
            ch = *label++;
            char key = fold(ch);
            if (key >= 'a' && key <= 'z') {
                if (mnemonic && !*mnemonic)
                    *mnemonic = key;
                if (position && *position == UI_NO_INDEX)
                    *position = length;
            }
        }
        if (output)
            output[length] = (uint8_t)ch >= 32 && (uint8_t)ch < 127 ? ch : '?';
        ++length;
    }
    return length;
}

int ui_vertical_items(unsigned kind) {
    return kind == UI_MENU || kind == UI_LIST || kind == UI_TREE;
}

int ui_available(const struct ui_control *control) {
    return control->kind != UI_LABEL && control->kind != UI_PROGRESS && control->area.w &&
           !(control->flags & (UI_DISABLED | UI_HIDDEN));
}

unsigned ui_rows(const struct ui_control *control) {
    return control->area.h > UI_PAD ? (control->area.h - UI_PAD) / UI_LINE : 0;
}

/**
 * @brief Test a tree row against its visible ancestors.
 * @param[in] choices Tree rows in preorder.
 * @param[in] item Item index within choices.
 * @return Nonzero when a folded ancestor hides the item.
 */
static int folded(const struct ui_choices *choices, unsigned item) {
    unsigned depth = choices->items[item].depth;
    while (item && depth) {
        const struct ui_item *parent = &choices->items[--item];
        if (parent->depth < depth) {
            if (parent->flags & UI_ITEM_FOLDED)
                return 1;
            depth = parent->depth;
        }
    }
    return 0;
}

unsigned ui_visible_item(const struct ui_control *control, unsigned start) {
    unsigned count = control->data.choices.count;
    if (control->kind == UI_TREE)
        while (start < count && folded(&control->data.choices, start))
            ++start;
    return start < count ? start : count;
}

struct ui_rect ui_strip_area(struct ui_rect area, unsigned index, unsigned count) {
    unsigned left = divide_u32_u16((uint32_t)area.w * index, count, 0);
    unsigned end = divide_u32_u16((uint32_t)area.w * (index + 1u), count, 0);
    area.x += left;
    area.w = end - left;
    return area;
}

/**
 * @brief Measure the space needed by a control's visible captions.
 * @param[in] control Control descriptor and text bindings.
 * @return Preferred width before applying the form's available space.
 */
static unsigned preferred(const struct ui_control *control) {
    unsigned width = 16u + UI_CELL * ui_caption(control->label, 0, 96, 0, 0);
    if (control->kind == UI_CHECKBOX || control->kind == UI_RADIO)
        width += 24;
    if (control->kind >= UI_MENU && control->kind <= UI_TABS) {
        const struct ui_choices *choices = &control->data.choices;
        unsigned widest = 0;
        for (unsigned i = 0; i < choices->count; ++i) {
            unsigned needed = UI_CELL * ui_caption(choices->items[i].label, 0, 96, 0, 0) + 12u;
            if (control->kind == UI_TREE)
                needed += 8u * choices->items[i].depth + 12u;
            if (needed > widest)
                widest = needed;
        }
        if (!ui_vertical_items(control->kind)) {
            uint32_t total = (uint32_t)widest * choices->count;
            widest = total > 640 ? 640 : total;
        }
        if (widest > width)
            width = widest;
    }
    if ((control->kind == UI_FIELD || control->kind == UI_EDITOR || control->kind >= UI_SLIDER) &&
        width < 120)
        width = control->flags & UI_VERTICAL ? 24 : 120;
    return width < control->width ? control->width : width;
}

/**
 * @brief Give multiline controls their requested number of rows within the frame budget.
 * @param[in] control Control to measure.
 * @return Height before clipping to the window body.
 */
static unsigned preferred_height(const struct ui_control *control) {
    unsigned rows = control->rows ? control->rows : 3;
    if (rows > 8)
        rows = 8;
    return control->kind == UI_EDITOR || ui_vertical_items(control->kind) ||
                   (control->kind >= UI_SLIDER && (control->flags & UI_VERTICAL))
               ? rows * UI_LINE + UI_PAD
               : 22u;
}

/**
 * @brief Restore a usable focus after controls change or wrap out of view.
 * @param[in,out] form Current layout and preferred focus.
 */
static void verify_focus(struct ui_form *form) {
    if (form->focus < form->count && ui_available(&form->controls[form->focus]))
        return;
    form->focus = UI_NO_INDEX;
    for (unsigned i = 0; i < form->count; ++i)
        if (ui_available(&form->controls[i])) {
            form->focus = i;
            return;
        }
}

void ui_layout(struct ui_form *form, uint16_t width, uint16_t height) {
    if (width > 640)
        width = 640;
    if (height > 480)
        height = 480;
    form->width = width;
    form->height = height;
    form->capture = UI_NO_INDEX;
    for (unsigned i = 0; i < form->count; ++i)
        form->controls[i].area.w = 0;
    unsigned available = width > 2 * UI_MARGIN ? width - 2 * UI_MARGIN : 0;
    unsigned y = UI_MARGIN;
    unsigned first = 0;
    while (available && first < form->count && y + UI_MARGIN < height) {
        unsigned end = first, elements = 0, stretch = 0, used = 0, tall = 0;
        for (; end < form->count; ++end) {
            const struct ui_control *control = &form->controls[end];
            if (control->flags & UI_HIDDEN)
                continue;
            unsigned measured = preferred(control);
            if (measured > available)
                measured = available;
            unsigned added = measured + (elements ? UI_GAP : 0);
            if (elements && (!(control->flags & UI_INLINE) || added > available - used))
                break;
            ++elements;
            stretch += (control->flags & UI_EXPAND) != 0;
            used += added;
            unsigned high = preferred_height(control);
            if (high > tall)
                tall = high;
        }
        unsigned left = available - used, x = UI_MARGIN;
        for (unsigned i = first; i < end; ++i) {
            struct ui_control *control = &form->controls[i];
            if (control->flags & UI_HIDDEN)
                continue;
            unsigned measured = preferred(control);
            if (measured > available)
                measured = available;
            if (control->flags & UI_EXPAND) {
                unsigned extra = left / stretch--;
                measured += extra;
                left -= extra;
            }
            unsigned high = preferred_height(control), room = height - UI_MARGIN - y;
            control->area = (struct ui_rect){x, y, measured, high < room ? high : room};
            ui_reveal(control);
            x += measured + UI_GAP;
        }
        first = end;
        y += tall + UI_GAP;
    }
    verify_focus(form);
}

void ui_form_init(struct ui_form *form, desktop_window_t window, struct ui_control *controls,
                  uint16_t count, uint16_t width, uint16_t height) {
    *form = (struct ui_form){controls, window, count, 0, 0, UI_NO_INDEX, UI_NO_INDEX, 1};
    ui_layout(form, width, height);
}

int ui_focus(struct ui_form *form, uint16_t id) {
    for (unsigned i = 0; i < form->count; ++i)
        if (form->controls[i].id == id && ui_available(&form->controls[i])) {
            form->focus = i;
            return 1;
        }
    return 0;
}
