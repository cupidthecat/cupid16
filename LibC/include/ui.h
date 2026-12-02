/**
 * @file ui.h
 * @brief Caller-owned controls, keyboard and pointer routing, and shared desktop dialogs.
 */
#ifndef CUPID16_UI_H
#define CUPID16_UI_H

#include <desktop.h>

#define UI_NO_INDEX 65535u ///< No control or item is selected.

/** @brief A rectangle in window-body pixels. */
struct ui_rect {
    uint16_t x; ///< Left edge.
    uint16_t y; ///< Top edge.
    uint16_t w; ///< Width, zero when the control is outside the layout.
    uint16_t h; ///< Height.
};

/** @brief Classes understood by the shared dispatcher and renderer. */
enum ui_kind {
    UI_LABEL,     ///< Static text.
    UI_BUTTON,    ///< Momentary command.
    UI_FIELD,     ///< Single-line editable field.
    UI_EDITOR,    ///< Multiline editable text.
    UI_CHECKBOX,  ///< Independent binary choice.
    UI_RADIO,     ///< Exclusive binary choice among controls of the same group.
    UI_MENU,      ///< Vertical command menu.
    UI_TOOLBAR,   ///< Horizontal command strip.
    UI_LIST,      ///< Scrollable list of selectable items.
    UI_TREE,      ///< List with expandable branches.
    UI_TABS,      ///< Horizontal page selector.
    UI_SLIDER,    ///< Editable continuous position.
    UI_SCROLLBAR, ///< Editable scroll position.
    UI_PROGRESS   ///< Read-only progress position.
};

/** @brief Modifiers for a control's layout and availability. */
enum ui_flags {
    UI_DISABLED = 1, ///< Draw but skip on activation and traversal.
    UI_HIDDEN = 2,   ///< Omit from its row, focus and hit testing.
    UI_INLINE = 4,   ///< Place beside the preceding control if it fits.
    UI_EXPAND = 8,   ///< Share unused width with other expanding controls in the row.
    UI_VERTICAL = 16 ///< Use a vertical track for a scrollbar or slider.
};

/** @brief State of one choice in a list, menu, toolbar, tree or tab strip. */
enum ui_item_flags {
    UI_ITEM_DISABLED = 1, ///< Skip this choice during keyboard and pointer selection.
    UI_ITEM_FOLDED = 2,   ///< Hide descendant rows until the tree branch is expanded.
    UI_ITEM_COLOR = 4     ///< Use the item's palette index for its background.
};

/** @brief One choice in visual order. */
struct ui_item {
    const char *label; ///< Printable caption whose mnemonic follows an ampersand.
    uint8_t depth;     ///< Indentation in a tree, zero for root entries.
    uint8_t flags;     ///< A mask of ui_item_flags.
    uint8_t color;     ///< Palette index when UI_ITEM_COLOR is set.
};

/** @brief A writable text value, with all positions measured in bytes. */
struct ui_text {
    char *buffer;      ///< Caller-owned, NUL-terminated ASCII buffer.
    uint16_t capacity; ///< Total bytes including the terminator.
    uint16_t length;   ///< Current text length.
    uint16_t caret;    ///< Insertion position.
    uint16_t first;    ///< Offset of the first displayed character or visual row.
};

/** @brief Choices and current position for an item control. */
struct ui_choices {
    struct ui_item *items; ///< Caller-owned array. The tree dispatcher can change folding flags.
    uint16_t count;        ///< Number of entries.
    uint16_t selected;     ///< Selected item index, or UI_NO_INDEX.
    uint16_t first;        ///< Beginning of the visible vertical slice.
};

/** @brief Position for binary and range controls. */
struct ui_value {
    uint16_t value;   ///< Current position, or zero or one for a selection control.
    uint16_t maximum; ///< Inclusive range limit, ignored for selection controls.
};

/** @brief A widget and its binding to mutable application state. */
struct ui_control {
    uint16_t id;         ///< Stable action identifier chosen by the caller.
    uint8_t kind;        ///< A ui_kind value.
    uint8_t flags;       ///< A mask of ui_flags.
    uint8_t rows;        ///< Desired rows for an editor or vertical set of choices.
    uint8_t group;       ///< Radio group shared by related radio controls.
    const char *label;   ///< Optional caption. Use && for a literal ampersand.
    uint16_t width;      ///< Requested minimum width in pixels, or zero for the class default.
    struct ui_rect area; ///< Bounds computed by ui_layout.

    union {
        struct ui_text text;       ///< Field or editor binding.
        struct ui_choices choices; ///< Item control binding.
        struct ui_value range;     ///< Binary or range state.
    } data;                        ///< Read only the member matching kind.
};

/** @brief Focus, geometry and capture for a caller-owned control array. */
struct ui_form {
    struct ui_control *controls; ///< Borrowed control storage.
    desktop_window_t window;     ///< Desktop window whose events belong to this form.
    uint16_t count;              ///< Number of declared controls.
    uint16_t width;              ///< Current body width in pixels.
    uint16_t height;             ///< Current body height in pixels.
    uint16_t focus;              ///< Focused control index or UI_NO_INDEX.
    uint16_t capture;            ///< Pressed control index or UI_NO_INDEX.
    uint8_t active;              ///< Nonzero when the form's window has keyboard focus.
};

/** @brief Semantic result returned to the application after dispatch. */
enum ui_message_type {
    UI_IDLE,     ///< Nothing changed.
    UI_REDRAW,   ///< Focus or geometry changed.
    UI_ACTIVATE, ///< A command or current choice was invoked.
    UI_CHANGE,   ///< Text, selection or range state changed.
    UI_CANCEL,   ///< Escape or window closure requested dismissal.
};

/** @brief One action and its source. */
struct ui_message {
    enum ui_message_type type; ///< Result from the current event.
    uint16_t id;               ///< Control ID for an activation or change.
    uint16_t value;            ///< Item index or new value when applicable.
};

/**
 * @brief Initialize a field or editor binding around existing text.
 * @param[out] text Binding to initialize.
 * @param[in,out] buffer Writable NUL-terminated text.
 * @param[in] capacity Buffer size including its terminator.
 * @return Zero on success or -1 with errno set.
 */
int ui_bind_text(struct ui_text *text, char *buffer, uint16_t capacity);

/**
 * @brief Bind controls and lay them out in an already opened window.
 * @param[out] form Form state to initialize.
 * @param[in] window Open desktop handle.
 * @param[in,out] controls Array that must outlive the form.
 * @param[in] count Number of controls.
 * @param[in] width Initial body width.
 * @param[in] height Initial body height.
 */
void ui_form_init(struct ui_form *form, desktop_window_t window, struct ui_control *controls,
                  uint16_t count, uint16_t width, uint16_t height);

/**
 * @brief Measure captions and flow controls into rows that fit the current body.
 * @param[in,out] form Form to lay out, including its focus target.
 * @param[in] width Current body width.
 * @param[in] height Current body height.
 */
void ui_layout(struct ui_form *form, uint16_t width, uint16_t height);

/**
 * @brief Move focus to an available control by ID.
 * @param[in,out] form Form whose control gets focus.
 * @param[in] id Caller-assigned control ID.
 * @return Nonzero if focus could be assigned.
 */
int ui_focus(struct ui_form *form, uint16_t id);

/**
 * @brief Route one desktop event and update the control that receives it.
 * @param[in,out] form Form owning the event's target.
 * @param[in] event Event read with desktop_next_event.
 * @return Semantic result. UI_IDLE covers events for another window.
 */
struct ui_message ui_dispatch(struct ui_form *form, const struct desktop_event *event);

/**
 * @brief Build and submit a clipped presentation of the form.
 * @param[in] form Form and current control state to render.
 * @return Zero on success or -1 with errno set. ENOSPC preserves the previous frame.
 */
int ui_present(const struct ui_form *form);

/** @brief Mode for the shared file picker. */
enum ui_file_mode {
    UI_OPEN_FILE, ///< Accept an existing regular file.
    UI_SAVE_FILE  ///< Accept an existing regular file or an unused path.
};

/**
 * @brief Show a modal message with an OK and a Cancel button.
 * @param[in] owner Main window that owns the dialog.
 * @param[in] title Caption within DESKTOP_TITLE_BYTES.
 * @param[in] message Printable message shown in the body.
 * @return One for OK, zero for cancellation or -1 with errno set.
 */
int ui_message_dialog(desktop_window_t owner, const char *title, const char *message);

/**
 * @brief Browse from an initial directory and accept an open or save path.
 * @param[in] owner Main window that owns the dialog.
 * @param[in] directory Absolute directory to open first, or null for the working directory.
 * @param[in] mode File validation policy.
 * @param[out] path Caller-owned output changed only on success.
 * @param[in] capacity Space for the absolute path and its terminator.
 * @return One for acceptance, zero for cancellation or -1 with errno set.
 */
int ui_file_dialog(desktop_window_t owner, const char *directory, enum ui_file_mode mode,
                   char *path, uint16_t capacity);

/**
 * @brief Choose a color from the desktop's 16-color palette.
 * @param[in] owner Main window that owns the dialog.
 * @param[in,out] color Initial palette index, replaced only on acceptance.
 * @return One for acceptance, zero for cancellation or -1 with errno set.
 */
int ui_color_dialog(desktop_window_t owner, uint8_t *color);

#endif
