/**
 * @file controls.c
 * @brief A native window demonstrating the graphical SDK controls and modal dialogs.
 */
#include <errno.h>
#include <string.h>
#include <sys/resource.h>
#include <ui.h>

#define COUNT(items) (sizeof(items) / sizeof((items)[0]))
#define TABS_ROW                                                                                   \
    {.id = TAB_BAR, .kind = UI_TABS, .flags = UI_EXPAND, .data.choices = {tabs, COUNT(tabs), 0, 0}}

enum {
    TAB_BAR = 1,
    OPTIONS,
    LANGUAGE,
    DISABLED,
    GRID,
    STANDARD,
    COMPACT,
    MESSAGE,
    NAME,
    NOTES,
    TOOLS,
    LIST,
    TREE,
    MENU,
    OPEN,
    SAVE,
    SLIDER,
    SCROLL,
    PROGRESS,
    COLORS
};

static struct ui_item tabs[] = {
    {"&Basics", 0, 0, 0},
    {"&Edit", 0, 0, 0},
    {"B&rowse", 0, 0, 0},
    {"&Levels", 0, 0, 0},
};
static struct ui_item tools[] = {{"&Copy title", 0, 0, 0}, {"Cle&ar", 0, 0, 0}};
static struct ui_item folders[] = {
    {"Applications", 0, 0, 0},           {"Accessories", 1, 0, 0}, {"System", 1, 0, 0},
    {"Documents", 0, UI_ITEM_FOLDED, 0}, {"Examples", 1, 0, 0},
};
static struct ui_item files[] = {
    {"Readme", 0, 0, 0},  {"Archive", 0, UI_ITEM_DISABLED, 0},
    {"Notes", 0, 0, 0},   {"Pictures", 0, 0, 0},
    {"Letters", 0, 0, 0},
};
static struct ui_item commands[] = {{"&Open file", 0, 0, 0}, {"&Save file", 0, 0, 0}};

static char title[33] = "Project title";
static char notes[56] = "First line\nSecond line";
static char options_label[32];
static char result_path[512];
static char color_label[] = "Color 1";
static uint8_t color = 1;

static struct ui_control basics[] = {
    TABS_ROW,
    {.kind = UI_LABEL, .label = "Commands"},
    {.id = OPTIONS, .kind = UI_BUTTON, .label = "&Options", .width = 110},
    {.id = LANGUAGE, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&German", .width = 82},
    {.id = DISABLED, .kind = UI_BUTTON, .flags = UI_INLINE | UI_DISABLED, .label = "&Unavailable"},
    {.id = GRID, .kind = UI_CHECKBOX, .label = "Show &grid"},
    {.id = STANDARD,
     .kind = UI_RADIO,
     .flags = UI_INLINE,
     .group = 1,
     .label = "Standard",
     .data.range = {1, 0}},
    {.id = COMPACT, .kind = UI_RADIO, .flags = UI_INLINE, .group = 1, .label = "Compact"},
    {.id = MESSAGE, .kind = UI_BUTTON, .label = "&Message", .width = 110},
    {.kind = UI_LABEL, .flags = UI_EXPAND, .label = "Ready"},
};
static struct ui_control editing[] = {
    TABS_ROW,
    {.id = TOOLS, .kind = UI_TOOLBAR, .width = 204, .data.choices = {tools, COUNT(tools), 0, 0}},
    {.kind = UI_LABEL, .label = "Title"},
    {.id = NAME, .kind = UI_FIELD, .flags = UI_EXPAND, .label = "&Title"},
    {.kind = UI_LABEL, .label = "Notes"},
    {.id = NOTES, .kind = UI_EDITOR, .flags = UI_EXPAND, .rows = 4, .label = "&Notes"},
};
static struct ui_control browse[] = {
    TABS_ROW,
    {.kind = UI_LABEL, .label = "Lists and folders"},
    {.id = LIST, .kind = UI_LIST, .width = 142, .data.choices = {files, COUNT(files), 0, 0}},
    {.id = TREE,
     .kind = UI_TREE,
     .flags = UI_INLINE,
     .rows = 2,
     .width = 142,
     .data.choices = {folders, COUNT(folders), 0, 0}},
    {.id = MENU,
     .kind = UI_MENU,
     .rows = 2,
     .width = 142,
     .data.choices = {commands, COUNT(commands), 0, 0}},
    {.kind = UI_LABEL, .flags = UI_INLINE | UI_EXPAND, .label = "Choose a file command"},
};
static struct ui_control levels[] = {
    TABS_ROW,
    {.kind = UI_LABEL, .label = "Slider", .width = 84},
    {.id = SLIDER, .kind = UI_SLIDER, .flags = UI_INLINE | UI_EXPAND, .data.range = {32, 100}},
    {.kind = UI_LABEL, .label = "Scrollbar", .width = 84},
    {.id = SCROLL, .kind = UI_SCROLLBAR, .flags = UI_INLINE | UI_EXPAND, .data.range = {32, 100}},
    {.kind = UI_LABEL, .label = "Progress", .width = 84},
    {.id = PROGRESS, .kind = UI_PROGRESS, .flags = UI_INLINE | UI_EXPAND, .data.range = {32, 100}},
    {.id = COLORS, .kind = UI_BUTTON, .label = "Choose &color"},
    {.kind = UI_LABEL, .flags = UI_INLINE, .label = color_label},
};

/**
 * @brief Rebind the form to the selected tab while keeping each page's control state.
 * @param[in,out] form Current window and control binding.
 * @param[in] page Index in the tab strip.
 */
static void show_page(struct ui_form *form, unsigned page) {
    static struct ui_control *const controls[] = {basics, editing, browse, levels};
    static const uint16_t counts[] = {COUNT(basics), COUNT(editing), COUNT(browse), COUNT(levels)};
    controls[page][0].data.choices.selected = page;
    ui_form_init(form, form->window, controls[page], counts[page], form->width, form->height);
}

/**
 * @brief Load the German caption from the same resource bundle an SDK build installs.
 * @return Nonzero when the caption can be used.
 */
static int load_caption(void) {
    struct resource_info info;
    int handle = resource_open("/usr/share/controls.c16r", 1, &info);
    if (handle < 0)
        return 0;
    struct resource_view view;
    int loaded = 0;
    if (info.kind == RESOURCE_STRING && info.bytes && info.bytes < sizeof options_label &&
        resource_lock(handle, &view) == 0) {
        loaded = resource_copy(&view, 0, options_label, info.bytes) == 0;
        unsigned end = info.bytes;
        while (end && (options_label[end - 1u] == '\r' || options_label[end - 1u] == '\n'))
            --end;
        options_label[end] = 0;
        loaded = loaded && end;
        resource_unlock(handle);
    }
    resource_close(handle);
    return loaded;
}

/**
 * @brief Apply a delivered command to the application model or open a shared dialog.
 * @param[in,out] form Current control form and owning window.
 * @param[in] action Delivered control action.
 */
static void apply(struct ui_form *form, struct ui_message action) {
    if (action.id == TAB_BAR) {
        show_page(form, action.value);
    } else if (action.id == LANGUAGE) {
        if (basics[2].label == options_label) {
            basics[2].label = "&Options";
            basics[3].label = "&German";
        } else if (load_caption()) {
            basics[2].label = options_label;
            basics[3].label = "&English";
        } else {
            basics[9].label = "Missing translations";
        }
        ui_layout(form, form->width, form->height);
    } else if (action.id == MESSAGE || action.id == OPTIONS) {
        int result = ui_message_dialog(form->window, "Confirm", "Apply these choices?");
        basics[9].label = result > 0    ? "Choices applied"
                          : result == 0 ? "Canceled"
                                        : "Dialog failed";
    } else if (action.id == TOOLS && action.type == UI_ACTIVATE) {
        const char *value = action.value ? "" : title;
        memcpy(notes, value, strlen(value) + 1u);
        ui_bind_text(&editing[5].data.text, notes, sizeof notes);
    } else if (action.id == MENU && action.type == UI_ACTIVATE) {
        int result =
            ui_file_dialog(form->window, "/etc", action.value ? UI_SAVE_FILE : UI_OPEN_FILE,
                           result_path, sizeof result_path);
        if (result > 0) {
            char *name = result_path;
            for (char *ch = result_path; *ch; ++ch)
                if (*ch == '/')
                    name = ch + 1;
            if (strlen(name) > 26u)
                name[26] = 0;
            for (char *ch = name; *ch; ++ch)
                if (*ch == '&')
                    *ch = '_';
            browse[5].label = name;
        } else {
            browse[5].label = result ? "File picker failed" : "Canceled";
        }
    } else if (action.id == SLIDER || action.id == SCROLL) {
        levels[2].data.range.value = levels[4].data.range.value = levels[6].data.range.value =
            action.value;
    } else if (action.id == COLORS && ui_color_dialog(form->window, &color) > 0) {
        color_label[6] = "0123456789ABCDEF"[color];
    }
}

/**
 * @brief Open the gallery and run the SDK form until it closes.
 * @return Zero on a normal close or one on an I/O error.
 */
int main(void) {
    const struct desktop_window_spec spec = {0, 382, 240, "Controls"};
    if (ui_bind_text(&editing[3].data.text, title, sizeof title) < 0 ||
        ui_bind_text(&editing[5].data.text, notes, sizeof notes) < 0)
        return 1;
    int handle = desktop_open(&spec);
    if (handle < 0)
        return 1;
    struct ui_form form = {.window = handle, .width = spec.width, .height = spec.height};
    show_page(&form, 0);
    struct desktop_event event;
    while (desktop_next_event(&event) == 0) {
        struct ui_message action = ui_dispatch(&form, &event);
        if (action.type == UI_CANCEL)
            return form.window && desktop_close(form.window) < 0;
        if (action.type == UI_IDLE)
            continue;
        if (action.type == UI_ACTIVATE || action.type == UI_CHANGE)
            apply(&form, action);
        if (ui_present(&form) < 0 && errno != EINVAL)
            return 1;
    }
    return errno == EPIPE ? 0 : 1;
}
