/**
 * @file dispatch.c
 * @brief Route desktop input to focused controls and report semantic actions.
 */
#include "internal.h"

static const struct ui_message idle = {UI_IDLE, 0, 0}, redraw = {UI_REDRAW, 0, 0};

/** @brief Test whether a point is in a control's visible rectangle. */
static int inside(struct ui_rect area, int x, int y) {
    return x >= (int)area.x && y >= (int)area.y && x < (int)(area.x + area.w) &&
           y < (int)(area.y + area.h);
}

/** @brief Walk to the next available control, wrapping at the ends. */
static void traverse(struct ui_form *form, int backward) {
    unsigned at = form->focus;
    for (unsigned i = 0; i < form->count; ++i) {
        if (at >= form->count)
            at = backward ? form->count - 1u : 0;
        else if (backward)
            at = at ? at - 1u : form->count - 1u;
        else if (++at == form->count)
            at = 0;
        if (ui_available(&form->controls[at])) {
            form->focus = at;
            return;
        }
    }
    form->focus = UI_NO_INDEX;
}

/** @brief Select an item and reveal it if the control scrolls vertically. */
static struct ui_message select_item(struct ui_control *control, unsigned index, int activate) {
    struct ui_choices *choices = &control->data.choices;
    if (index >= choices->count || choices->items[index].flags & UI_ITEM_DISABLED)
        return redraw;
    choices->selected = index;
    ui_reveal(control);
    enum ui_message_type result = activate && control->kind != UI_TABS ? UI_ACTIVATE : UI_CHANGE;
    return (struct ui_message){result, control->id, index};
}

/** @brief Invoke a focused command or selection control. */
static struct ui_message activate_control(struct ui_form *form, struct ui_control *control) {
    if (control->kind == UI_BUTTON)
        return (struct ui_message){UI_ACTIVATE, control->id, 0};
    if (control->kind == UI_CHECKBOX) {
        control->data.range.value = !control->data.range.value;
        return (struct ui_message){UI_CHANGE, control->id, control->data.range.value};
    }
    if (control->kind == UI_RADIO) {
        for (unsigned i = 0; i < form->count; ++i) {
            struct ui_control *peer = &form->controls[i];
            if (peer->kind == UI_RADIO && peer->group == control->group)
                peer->data.range.value = peer == control;
        }
        return (struct ui_message){UI_CHANGE, control->id, 1};
    }
    if (control->kind >= UI_MENU && control->kind <= UI_TABS)
        return select_item(control, control->data.choices.selected, 1);
    if (control->kind == UI_FIELD)
        return (struct ui_message){UI_ACTIVATE, control->id, 0};
    return idle;
}

/** @brief Return a range update, clamping large keyboard and pointer steps. */
static struct ui_message range_change(struct ui_control *control, int32_t proposal) {
    struct ui_value *range = &control->data.range;
    unsigned next = proposal < 0 ? 0 : proposal > range->maximum ? range->maximum : proposal;
    if (next == range->value)
        return redraw;
    range->value = next;
    return (struct ui_message){UI_CHANGE, control->id, next};
}

/** @brief Map a captured pointer position to a slider or scrollbar's inclusive range. */
static struct ui_message range_point(struct ui_control *control, int x, int y) {
    int vertical = control->flags & UI_VERTICAL;
    int span = vertical ? control->area.h : control->area.w;
    int point = vertical ? y - (int)control->area.y : x - (int)control->area.x;
    if (span <= 1 || point <= 0)
        return range_change(control, 0);
    --span;
    if (point >= span)
        point = span;
    uint32_t scaled = (uint32_t)point * control->data.range.maximum + span / 2u;
    return range_change(control, divide_u32_u16(scaled, span, 0));
}

/** @brief Change a range with navigation keys and page steps. */
static struct ui_message range_key(struct ui_control *control, unsigned scan) {
    int32_t value = control->data.range.value;
    unsigned maximum = control->data.range.maximum;
    if (scan == 0x47)
        value = 0;
    else if (scan == 0x4f)
        value = maximum;
    else if (scan == 0x4b || scan == 0x48)
        --value;
    else if (scan == 0x4d || scan == 0x50)
        ++value;
    else if (scan == 0x49)
        value -= maximum / 10u + 1u;
    else if (scan == 0x51)
        value += maximum / 10u + 1u;
    else
        return idle;
    return range_change(control, value);
}

/** @brief Check whether a tree entry has descendants in the item array. */
static int is_branch(const struct ui_choices *choices, unsigned item) {
    return item + 1u < choices->count &&
           choices->items[item + 1u].depth > choices->items[item].depth;
}

/** @brief Fold or expand the selected tree branch. */
static struct ui_message tree_fold(struct ui_control *control, unsigned item, int fold) {
    struct ui_choices *choices = &control->data.choices;
    if (item >= choices->count || !is_branch(choices, item) ||
        choices->items[item].flags & UI_ITEM_DISABLED)
        return idle;
    if (fold)
        choices->items[item].flags |= UI_ITEM_FOLDED;
    else
        choices->items[item].flags &= ~UI_ITEM_FOLDED;
    return select_item(control, item, 0);
}

/** @brief Move through visible, enabled items using navigation or paging keys. */
static struct ui_message choice_key(struct ui_control *control, unsigned scan) {
    struct ui_choices *choices = &control->data.choices;
    if (control->kind == UI_TREE && (scan == 0x4b || scan == 0x4d))
        return tree_fold(control, choices->selected, scan == 0x4b);
    int direction = scan == 0x4b || scan == 0x48 || scan == 0x49 ? -1 : 1;
    unsigned moves = scan == 0x49 || scan == 0x51 ? ui_rows(control) : 1u;
    unsigned first = 0;
    unsigned limit = choices->count;
    if (scan == 0x47 || scan == 0x4f) {
        direction = scan == 0x47 ? 1 : -1;
    } else if (scan == 0x4b || scan == 0x4d || scan == 0x48 || scan == 0x50 || scan == 0x49 ||
               scan == 0x51) {
        if (choices->selected < choices->count) {
            if (direction < 0)
                limit = choices->selected;
            else
                first = choices->selected + 1u;
        }
    } else {
        return idle;
    }
    unsigned found = UI_NO_INDEX;
    for (unsigned i = 0; i < moves; ++i) {
        unsigned current = UI_NO_INDEX;
        for (unsigned at = ui_visible_item(control, first); at < limit;
             at = ui_visible_item(control, at + 1u)) {
            if (choices->items[at].flags & UI_ITEM_DISABLED)
                continue;
            current = at;
            if (direction > 0)
                break;
        }
        if (current == UI_NO_INDEX)
            break;
        found = current;
        if (direction > 0)
            first = found + 1u;
        else
            limit = found;
    }
    return found == UI_NO_INDEX ? idle : select_item(control, found, 0);
}

/** @brief Select the visible item at a pointer release. */
static struct ui_message choice_point(struct ui_control *control, int x, int y) {
    struct ui_choices *choices = &control->data.choices;
    if (!choices->count)
        return redraw;
    unsigned item;
    if (ui_vertical_items(control->kind)) {
        unsigned row = (y - control->area.y) / UI_LINE;
        if (row >= ui_rows(control))
            return redraw;
        item = ui_visible_item(control, choices->first);
        while (row-- && item < choices->count)
            item = ui_visible_item(control, item + 1u);
        if (control->kind == UI_TREE && item < choices->count && is_branch(choices, item) &&
            x < (int)(control->area.x + 16u + 8u * choices->items[item].depth))
            return tree_fold(control, item, !(choices->items[item].flags & UI_ITEM_FOLDED));
    } else {
        for (item = 0; item < choices->count; ++item)
            if (inside(ui_strip_area(control->area, item, choices->count), x, y))
                break;
    }
    return select_item(control, item, control->kind == UI_MENU || control->kind == UI_TOOLBAR);
}

/** @brief Decode an Alt+letter BIOS scan and activate its available target. */
static struct ui_message mnemonic(struct ui_form *form, unsigned scan) {
    static const char letters[] = {
        [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't', [0x15] = 'y',
        [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p', [0x1e] = 'a', [0x1f] = 's',
        [0x20] = 'd', [0x21] = 'f', [0x22] = 'g', [0x23] = 'h', [0x24] = 'j', [0x25] = 'k',
        [0x26] = 'l', [0x2c] = 'z', [0x2d] = 'x', [0x2e] = 'c', [0x2f] = 'v', [0x30] = 'b',
        [0x31] = 'n', [0x32] = 'm',
    };
    if (scan >= sizeof letters || !letters[scan])
        return idle;
    for (unsigned i = 0; i < form->count; ++i) {
        struct ui_control *control = &form->controls[i];
        if (!ui_available(control))
            continue;
        char letter;
        ui_caption(control->label, 0, 96, &letter, 0);
        if (letter == letters[scan]) {
            form->focus = i;
            return control->kind == UI_FIELD || control->kind == UI_EDITOR
                       ? redraw
                       : activate_control(form, control);
        }
        if (control->kind != UI_MENU && control->kind != UI_TOOLBAR && control->kind != UI_TABS)
            continue;
        const struct ui_choices *choices = &control->data.choices;
        for (unsigned at = 0; at < choices->count; ++at) {
            ui_caption(choices->items[at].label, 0, 96, &letter, 0);
            if (letter == letters[scan] && !(choices->items[at].flags & UI_ITEM_DISABLED)) {
                form->focus = i;
                return select_item(control, at, 1);
            }
        }
    }
    return idle;
}

/** @brief Route Tab, mnemonics and command keys before class-specific editing. */
static struct ui_message keyboard(struct ui_form *form, unsigned character, unsigned scan) {
    if (character == 0xe0)
        character = 0;
    if (character == '\t' || (!character && scan == 0x0f)) {
        traverse(form, !character);
        return redraw;
    }
    if (character == 27)
        return (struct ui_message){UI_CANCEL, 0, 0};
    if (!character) {
        struct ui_message command = mnemonic(form, scan);
        if (command.type != UI_IDLE)
            return command;
    }
    if (form->focus >= form->count)
        return idle;
    struct ui_control *control = &form->controls[form->focus];
    if (!ui_available(control))
        return idle;
    if (control->kind == UI_FIELD || control->kind == UI_EDITOR) {
        if (control->kind == UI_FIELD && character == '\r')
            return activate_control(form, control);
        int changed = ui_text_key(control, character, scan);
        return changed == 2 ? (struct ui_message){UI_CHANGE, control->id, control->data.text.length}
               : changed    ? redraw
                            : idle;
    }
    if (character == '\r' || character == ' ')
        return activate_control(form, control);
    if (!character && control->kind >= UI_MENU && control->kind <= UI_TABS)
        return choice_key(control, scan);
    if (!character && (control->kind == UI_SLIDER || control->kind == UI_SCROLLBAR))
        return range_key(control, scan);
    return idle;
}

/** @brief Route a complete primary gesture and preserve a range drag outside its bounds. */
static struct ui_message pointer(struct ui_form *form, const struct desktop_event *event) {
    if ((event->a & event->b & 1u) != 0) {
        form->capture = UI_NO_INDEX;
        for (unsigned i = 0; i < form->count; ++i) {
            struct ui_control *control = &form->controls[i];
            if (!ui_available(control) || !inside(control->area, event->x, event->y))
                continue;
            form->capture = form->focus = i;
            if (control->kind == UI_FIELD || control->kind == UI_EDITOR)
                ui_text_point(control, event->x, event->y);
            break;
        }
    }
    if (form->capture >= form->count)
        return idle;
    struct ui_control *control = &form->controls[form->capture];
    if (!(event->a & 1u))
        form->capture = UI_NO_INDEX;
    if (!ui_available(control))
        return idle;
    if (control->kind == UI_SLIDER || control->kind == UI_SCROLLBAR)
        return range_point(control, event->x, event->y);
    if (event->a & 1u)
        return event->b & 1u ? redraw : idle;
    if (!inside(control->area, event->x, event->y))
        return redraw;
    if (control->kind >= UI_MENU && control->kind <= UI_TABS)
        return choice_point(control, event->x, event->y);
    if (control->kind != UI_FIELD && control->kind != UI_EDITOR)
        return activate_control(form, control);
    return redraw;
}

struct ui_message ui_dispatch(struct ui_form *form, const struct desktop_event *event) {
    if (event->window != form->window)
        return idle;
    switch (event->type) {
        case DESKTOP_EXPOSE:
            if (event->w != form->width || event->h != form->height)
                ui_layout(form, event->w, event->h);
            return redraw;
        case DESKTOP_FOCUS:
            form->active = event->a != 0;
            if (!form->active)
                form->capture = UI_NO_INDEX;
            return redraw;
        case DESKTOP_KEY:
            return keyboard(form, event->a, event->b);
        case DESKTOP_POINTER:
            return pointer(form, event);
        case DESKTOP_CANCEL:
            form->capture = UI_NO_INDEX;
            return redraw;
        case DESKTOP_CLOSED:
            form->window = 0;
            return (struct ui_message){UI_CANCEL, 0, 0};
    }
    return idle;
}
