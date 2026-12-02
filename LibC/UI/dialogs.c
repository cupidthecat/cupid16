/**
 * @file dialogs.c
 * @brief Modal message, file and palette pickers using the same control dispatcher.
 */
#include "internal.h"

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { OK = 1, CANCEL, FIELD, ENTRIES, UP, PREVIOUS, NEXT, PAGE, SWATCHES };

/** @brief Open a modal child and bind its body to controls. */
static int open_dialog(struct ui_form *form, desktop_window_t owner, const char *title,
                       unsigned width, unsigned height, struct ui_control *controls,
                       unsigned count) {
    struct desktop_window_spec request = {owner, width, height, {0}};
    unsigned length = strlen(title);
    if (!owner || !length || length >= sizeof request.title) {
        errno = EINVAL;
        return -1;
    }
    memcpy(request.title, title, length);
    int handle = desktop_open(&request);
    if (handle < 0)
        return -1;
    ui_form_init(form, handle, controls, count, width, height);
    return 0;
}

/** @brief Close the child and preserve the original error if an action failed. */
static int finish_dialog(struct ui_form *form, int result) {
    int error = errno;
    if (form->window && desktop_close(form->window) < 0 && result >= 0)
        return -1;
    if (result < 0)
        errno = error;
    return result;
}

/** @brief Repaint as needed until the current modal form receives a semantic action. */
static int next_action(struct ui_form *form, struct ui_message *action) {
    struct desktop_event event;
    while (desktop_next_event(&event) == 0) {
        *action = ui_dispatch(form, &event);
        if (action->type == UI_IDLE)
            continue;
        if (action->type != UI_REDRAW)
            return 0;
        if (ui_present(form) < 0)
            return -1;
    }
    return -1;
}

int ui_message_dialog(desktop_window_t owner, const char *title, const char *message) {
    struct ui_control controls[] = {
        {.kind = UI_LABEL, .flags = UI_EXPAND, .label = message},
        {.id = OK, .kind = UI_BUTTON, .label = "&OK", .width = 70},
        {.id = CANCEL, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&Cancel", .width = 70},
    };
    struct ui_form form;
    unsigned width = 32u + 6u * ui_caption(message, 0, 96, 0, 0);
    if (width < 230)
        width = 230;
    if (open_dialog(&form, owner, title, width, 96, controls, 3) < 0)
        return -1;
    struct ui_message action;
    while (next_action(&form, &action) == 0) {
        if (action.type == UI_CANCEL || action.id == CANCEL)
            return finish_dialog(&form, 0);
        if (action.type == UI_ACTIVATE && action.id == OK)
            return finish_dialog(&form, 1);
    }
    return finish_dialog(&form, -1);
}

/** @brief Update the palette's current eight swatches and indicate the selected color. */
static void palette_page(struct ui_form *form, struct ui_item *items, unsigned first,
                         unsigned selected) {
    static const char *const names[] = {"0", "1", "2", "3", "4", "5", "6", "7",
                                        "8", "9", "A", "B", "C", "D", "E", "F"};
    form->controls[0].label = first ? "Colors 8 to F" : "Colors 0 to 7";
    for (unsigned i = 0; i < 8; ++i)
        items[i] = (struct ui_item){names[first + i], 0, UI_ITEM_COLOR, first + i};
    form->controls[1].data.choices.selected =
        selected >= first && selected < first + 8u ? selected - first : UI_NO_INDEX;
}

int ui_color_dialog(desktop_window_t owner, uint8_t *color) {
    unsigned selected = *color & 15u, first = selected & 8u;
    struct ui_item items[8] = {0};
    struct ui_control controls[] = {
        {.kind = UI_LABEL, .flags = UI_EXPAND},
        {.id = SWATCHES, .kind = UI_TOOLBAR, .flags = UI_EXPAND, .data.choices = {items, 8, 0, 0}},
        {.id = PAGE, .kind = UI_BUTTON, .label = "&More colors"},
        {.id = OK, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&OK", .width = 65},
        {.id = CANCEL, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&Cancel", .width = 65},
    };
    struct ui_form form;
    if (open_dialog(&form, owner, "Choose Color", 320, 108, controls, 5) < 0)
        return -1;
    palette_page(&form, items, first, selected);
    struct ui_message action;
    while (next_action(&form, &action) == 0) {
        if (action.type == UI_CANCEL || action.id == CANCEL)
            return finish_dialog(&form, 0);
        if (action.id == OK) {
            int result = finish_dialog(&form, 1);
            if (result > 0)
                *color = selected;
            return result;
        }
        if (action.id == PAGE)
            first ^= 8u;
        else if (action.id == SWATCHES)
            selected = first + action.value;
        palette_page(&form, items, first, selected);
        if (ui_present(&form) < 0)
            break;
    }
    return finish_dialog(&form, -1);
}

enum { FILE_ROWS = 3, FILE_LABEL_BYTES = 16 };

/** @brief A single page of directory names and the path displayed above it. */
struct picker {
    char folder[CUPID16_PATH_MAX + 1u];      ///< Directory being browsed.
    char input[CUPID16_PATH_MAX + 1u];       ///< Typed absolute or relative path.
    char path[CUPID16_PATH_MAX + 1u];        ///< Candidate used to check or accept input.
    char names[FILE_ROWS][FILE_LABEL_BYTES]; ///< Short labels for the visible list.
    off_t position[FILE_ROWS];               ///< Full-name offsets in the directory stream.
    uint16_t page;                           ///< Zero-based page number.
};

/** @brief Load one page of names while retaining offsets for opening a full name. */
static void list_files(struct picker *picker, struct ui_form *form) {
    struct ui_control *list = &form->controls[2];
    struct ui_choices *choices = &list->data.choices;
    choices->count = choices->first = 0;
    choices->selected = UI_NO_INDEX;
    DIR *directory = opendir(picker->folder);
    int readable = directory != 0;
    int more = 0;
    if (directory) {
        uint32_t skip = (uint32_t)picker->page * FILE_ROWS;
        struct dirent_long entry;
        for (;;) {
            off_t at = telldir(directory);
            if (at < 0 || !readdir_long(directory, &entry))
                break;
            if (!strcmp(entry.d_name, ".") || !strcmp(entry.d_name, ".."))
                continue;
            if (skip) {
                --skip;
                continue;
            }
            unsigned i = choices->count;
            if (i == FILE_ROWS) {
                more = 1;
                break;
            }
            char *label = picker->names[i];
            unsigned bytes = 0, read = 0;
            for (; read < entry.d_namlen; ++read) {
                unsigned escaped = entry.d_name[read] == '&';
                if (bytes + escaped >= FILE_LABEL_BYTES - 2u)
                    break;
                if (escaped)
                    label[bytes++] = '&';
                label[bytes++] = entry.d_name[read];
            }
            if (read < entry.d_namlen)
                label[bytes++] = '~';
            label[bytes] = 0;
            choices->items[i] = (struct ui_item){picker->names[i], 0, 0, 0};
            picker->position[i] = at;
            ++choices->count;
        }
        closedir(directory);
    }
    list->flags = UI_EXPAND | (choices->count ? 0 : UI_DISABLED);
    form->controls[4].flags = UI_INLINE | (picker->page ? 0 : UI_DISABLED);
    form->controls[5].flags = UI_INLINE | (more && picker->page < 65535u ? 0 : UI_DISABLED);
    form->controls[0].label = readable ? "File path" : "Folder unavailable";
    ui_layout(form, form->width, form->height);
}

/** @brief Build a candidate absolute path without changing the process working directory. */
static int join_path(struct picker *picker, const char *input) {
    unsigned length = strlen(input), prefix = 0;
    if (!length)
        return 0;
    if (*input != '/') {
        prefix = strlen(picker->folder);
        unsigned separator = picker->folder[prefix - 1u] != '/';
        if (prefix + separator + length > CUPID16_PATH_MAX)
            return 0;
        memcpy(picker->path, picker->folder, prefix);
        if (separator)
            picker->path[prefix++] = '/';
    }
    memcpy(picker->path + prefix, input, length + 1u);
    return 1;
}

/** @brief Copy the selected full filename from its stable directory offset into the field. */
static int choose_name(struct picker *picker, struct ui_form *form, unsigned index) {
    DIR *directory = opendir(picker->folder);
    if (!directory)
        return 0;
    seekdir(directory, picker->position[index]);
    struct dirent_long entry;
    int ok = readdir_long(directory, &entry) && join_path(picker, entry.d_name);
    closedir(directory);
    if (!ok)
        return 0;
    memcpy(picker->input, picker->path, strlen(picker->path) + 1u);
    struct ui_control *field = &form->controls[1];
    if (ui_bind_text(&field->data.text, picker->input, sizeof picker->input) < 0)
        return 0;
    ui_reveal(field);
    return 1;
}

/** @brief Go to the candidate directory and restart browsing from its first page. */
static void enter_folder(struct picker *picker, struct ui_form *form) {
    unsigned length = strlen(picker->path);
    while (length > 1 && picker->path[length - 1u] == '/')
        --length;
    picker->path[length] = 0;
    memcpy(picker->folder, picker->path, length + 1u);
    memcpy(picker->input, picker->path, length + 1u);
    ui_bind_text(&form->controls[1].data.text, picker->input, sizeof picker->input);
    picker->page = 0;
    list_files(picker, form);
}

/** @brief Validate a file choice or browse a directory typed in the path field. */
static int accept_file(struct picker *picker, struct ui_form *form, enum ui_file_mode mode) {
    if (!join_path(picker, picker->input))
        return 0;
    struct stat info;
    if (stat(picker->path, &info) == 0) {
        if (S_ISDIR(info.st_mode)) {
            enter_folder(picker, form);
            return 2;
        }
        return S_ISREG(info.st_mode) != 0;
    }
    if (mode != UI_SAVE_FILE || errno != ENOENT)
        return 0;
    unsigned last = strlen(picker->path), parent = last;
    while (parent && picker->path[parent - 1u] != '/')
        --parent;
    if (parent == last)
        return 0;
    unsigned end = parent > 1 ? parent - 1u : parent;
    char saved = picker->path[end];
    picker->path[end] = 0;
    int ok = stat(picker->path, &info) == 0 && S_ISDIR(info.st_mode);
    picker->path[end] = saved;
    return ok;
}

int ui_file_dialog(desktop_window_t owner, const char *directory, enum ui_file_mode mode,
                   char *path, uint16_t capacity) {
    if (!path || !capacity || (mode != UI_OPEN_FILE && mode != UI_SAVE_FILE)) {
        errno = EINVAL;
        return -1;
    }
    struct picker picker;
    if (directory) {
        unsigned length = strlen(directory);
        if (directory[0] != '/' || length > CUPID16_PATH_MAX) {
            errno = EINVAL;
            return -1;
        }
        memcpy(picker.folder, directory, length + 1u);
    } else if (!getcwd(picker.folder, sizeof picker.folder)) {
        return -1;
    }
    picker.page = 0;
    memcpy(picker.input, picker.folder, strlen(picker.folder) + 1u);
    struct ui_item items[FILE_ROWS];
    struct ui_control controls[] = {
        {.kind = UI_LABEL, .flags = UI_EXPAND, .label = "File path"},
        {.id = FIELD, .kind = UI_FIELD, .width = 288},
        {.id = ENTRIES,
         .kind = UI_LIST,
         .flags = UI_EXPAND,
         .rows = FILE_ROWS,
         .data.choices = {items, 0, UI_NO_INDEX, 0}},
        {.id = UP, .kind = UI_BUTTON, .label = "&Up"},
        {.id = PREVIOUS, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&Previous"},
        {.id = NEXT, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&Next"},
        {.id = OK, .kind = UI_BUTTON, .label = "&OK", .width = 70},
        {.id = CANCEL, .kind = UI_BUTTON, .flags = UI_INLINE, .label = "&Cancel", .width = 70},
    };
    struct ui_form form;
    if (ui_bind_text(&controls[1].data.text, picker.input, sizeof picker.input) < 0 ||
        open_dialog(&form, owner, mode == UI_SAVE_FILE ? "Save File" : "Open File", 326, 182,
                    controls, 8) < 0)
        return -1;
    list_files(&picker, &form);
    struct ui_message action;
    while (next_action(&form, &action) == 0) {
        if (action.type == UI_CANCEL || action.id == CANCEL)
            return finish_dialog(&form, 0);
        if (action.id == ENTRIES && !choose_name(&picker, &form, action.value))
            controls[0].label = "Could not read that entry";
        else if (action.id == NEXT || action.id == PREVIOUS) {
            picker.page += action.id == NEXT ? 1 : -1;
            list_files(&picker, &form);
        } else if (action.id == UP) {
            unsigned length = strlen(picker.folder);
            while (length > 1 && picker.folder[length - 1u] == '/')
                --length;
            while (length > 1 && picker.folder[length - 1u] != '/')
                --length;
            if (length > 1)
                --length;
            memcpy(picker.path, picker.folder, length);
            picker.path[length] = 0;
            enter_folder(&picker, &form);
        } else if (action.type == UI_ACTIVATE &&
                   (action.id == OK || action.id == FIELD || action.id == ENTRIES)) {
            int result = accept_file(&picker, &form, mode);
            if (result == 1) {
                unsigned bytes = strlen(picker.path) + 1u;
                if (bytes > capacity) {
                    errno = ERANGE;
                    return finish_dialog(&form, -1);
                }
                result = finish_dialog(&form, 1);
                if (result > 0)
                    memcpy(path, picker.path, bytes);
                return result;
            }
            if (!result)
                controls[0].label = "Choose a valid file path";
        }
        if (ui_present(&form) < 0)
            break;
    }
    return finish_dialog(&form, -1);
}
