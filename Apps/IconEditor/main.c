/**
 * @file main.c
 * @brief Native icon and pointer editor.
 */
#include "editor.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/clipboard.h>
#include <sys/stat.h>
#include <unistd.h>

#define UNDO_DEPTH 8 ///< Maximum number of image states retained for undo.

/** @brief Active modal prompt, with text entry prompts grouped first. */
enum dialog_kind {
    DIALOG_NONE,          ///< The editor accepts normal grid input.
    DIALOG_OPEN,          ///< Enter a pathname to open.
    DIALOG_SAVE,          ///< Enter a save destination.
    DIALOG_SIZE,          ///< Enter new dimensions.
    DIALOG_IMPORT,        ///< Enter the path to import.
    DIALOG_EXPORT,        ///< Enter the destination path for the conversion.
    DIALOG_DISCARD,       ///< Confirm leaving a modified image.
    DIALOG_REPLACE,       ///< Confirm overwriting a native image.
    DIALOG_IMPORT_FORMAT, ///< List the registered import formats.
    DIALOG_EXPORT_FORMAT, ///< List the registered export formats.
    DIALOG_EXPORT_REPLACE ///< Confirm overwriting a conversion destination.
};

static struct editor editor;
static struct graphics_sprite saved, undo[UNDO_DEPTH];
static unsigned undo_first, undo_count;
static char path[CUPID16_PATH_MAX + 1], input[CUPID16_PATH_MAX + 1];
static struct desktop_text_field field;
static enum dialog_kind dialog;
static enum edit_action pending;
static unsigned format_first, format_index;
static const struct document_filter *format;
static int export_target = -1;
static int needs_native_save;
static int running = 1, mouse_x = 320, mouse_y = 240, left_down;
static int drawing, stroke_saved, stroke_mask;

/**
 * @brief Compare against the image from the most recent open or save.
 *
 * @return Nonzero if the editable document has changed.
 */
static int modified(void) {
    return needs_native_save || !editor_equal(&editor.image, &saved);
}

/**
 * @brief Keep feedback on screen until the next operation.
 *
 * @param[in] text Brief status message, or NULL to show the modification state.
 */
static void status(const char *text) {
    editor.message = text ? text : (modified() ? "Unsaved changes" : "");
}

/** @brief Record one undo step, replacing the oldest if the history is full. */
static void remember(void) {
    if (undo_count == UNDO_DEPTH) {
        undo_first = (undo_first + 1) % UNDO_DEPTH;
        --undo_count;
    }
    undo[(undo_first + undo_count++) % UNDO_DEPTH] = editor.image;
}

/** @brief Keep selection and tool in bounds after document changes. */
static void clamp_selection(void) {
    if (editor.x >= editor.image.width)
        editor.x = editor.image.width - 1;
    if (editor.y >= editor.image.height)
        editor.y = editor.image.height - 1;
    if (editor.image.kind == SPRITE_ICON && editor.tool == EDIT_HOTSPOT)
        editor.tool = EDIT_COLOR;
}

/**
 * @brief Set the new document baseline after loading or creating an image.
 *
 * @param[in] name Validated file path, or an empty string for an untitled image.
 */
static void opened(const char *name) {
    memcpy(path, name, strlen(name) + 1);
    editor.path = *path ? path : "Untitled";
    editor.x = editor.y = 0;
    undo_first = undo_count = 0;
    needs_native_save = 0;
    saved = editor.image;
    clamp_selection();
    status(NULL);
}

/** @brief Initialize an empty 16 by 16 icon. */
static void create(void) {
    memset(&editor.image, 0, sizeof editor.image);
    editor.image.kind = SPRITE_ICON;
    editor.image.width = editor.image.height = 16;
    opened("");
}

/**
 * @brief Read a decimal number bounded before each multiply.
 *
 * @param[in,out] text Input cursor advanced past the digits on success.
 * @param[in] limit Largest allowed value.
 * @return Parsed value, or zero if absent or too large.
 */
static unsigned decimal(const char **text, unsigned limit) {
    unsigned value = 0;
    const char *at = *text;
    while (*at >= '0' && *at <= '9') {
        unsigned digit = *at++ - '0';
        if (value > limit / 10 || (value == limit / 10 && digit > limit % 10))
            return 0;
        value = value * 10 + digit;
    }
    *text = at;
    return value;
}

/** @brief Convert a valid size field and preserve the overlapping planes. */
static void resize(void) {
    const char *at = input;
    unsigned width = decimal(&at, SPRITE_LIMIT);
    unsigned height = 0;
    if (*at == 'x' || *at == 'X') {
        ++at;
        height = decimal(&at, SPRITE_LIMIT);
    }
    if (!width || !height || *at) {
        status("Use dimensions from 1 to 32");
        return;
    }
    if (width != editor.image.width || height != editor.image.height) {
        remember();
        editor_resize(&editor.image, width, height);
        clamp_selection();
    }
    status(NULL);
}

/**
 * @brief Change image kind while preserving the pixel planes.
 *
 * @param[in] kind SPRITE_ICON or SPRITE_POINTER.
 */
static void kind(unsigned kind) {
    if (editor.image.kind == kind)
        return;
    remember();
    editor.image.kind = kind;
    editor.image.hot_x = editor.image.hot_y = 0;
    clamp_selection();
    status(NULL);
    editor_draw(&editor);
}

/**
 * @brief Move the selection and repaint the old and new outlines.
 *
 * @param[in] x Target column in the image.
 * @param[in] y Target row in the image.
 */
static void select_pixel(unsigned x, unsigned y) {
    unsigned previous_x = editor.x, previous_y = editor.y;
    if (x == previous_x && y == previous_y)
        return;
    editor.x = x;
    editor.y = y;
    editor_draw_cell(&editor, previous_x, previous_y);
    editor_draw_cell(&editor, x, y);
}

/**
 * @brief Apply one tool to a pixel, lazily recording the start of the stroke.
 *
 * @param[in] x Column in the image.
 * @param[in] y Row in the image.
 */
static void paint(unsigned x, unsigned y) {
    unsigned index = y * editor.image.width + x;
    if ((editor.tool == EDIT_COLOR && editor.image.colors[index] == editor.color) ||
        (editor.tool == EDIT_MASK && editor.image.mask[index] == stroke_mask) ||
        (editor.tool == EDIT_HOTSPOT && editor.image.hot_x == x && editor.image.hot_y == y))
        return;
    if (!stroke_saved) {
        remember();
        stroke_saved = 1;
    }
    switch (editor.tool) {
        case EDIT_COLOR:
            editor.image.colors[index] = editor.color;
            break;
        case EDIT_MASK:
            editor.image.mask[index] = stroke_mask;
            break;
        case EDIT_HOTSPOT: {
            unsigned old_x = editor.image.hot_x, old_y = editor.image.hot_y;
            editor.image.hot_x = x;
            editor.image.hot_y = y;
            editor_draw_cell(&editor, old_x, old_y);
            break;
        }
    }
    editor_draw_cell(&editor, x, y);
}

/**
 * @brief Connect pointer samples in grid coordinates to avoid gaps during a stroke.
 *
 * @param[in] x Current sample column in the image.
 * @param[in] y Current sample row in the image.
 */
static void stroke(int x, int y) {
    int from_x = editor.x, from_y = editor.y;
    select_pixel(x, y);
    if (editor.tool == EDIT_HOTSPOT || (from_x == x && from_y == y)) {
        paint(x, y);
    } else {
        int step_x = from_x < x ? 1 : -1, step_y = from_y < y ? 1 : -1;
        int dx = (x - from_x) * step_x, dy = (from_y - y) * step_y;
        int error = dx + dy;
        for (;;) {
            paint(from_x, from_y);
            if (from_x == x && from_y == y)
                break;
            int twice = error * 2;
            if (twice >= dy) {
                error += dy;
                from_x += step_x;
            }
            if (twice <= dx) {
                error += dx;
                from_y += step_y;
            }
        }
    }
    status(NULL);
    editor_draw_previews(&editor);
    editor_draw_status(&editor);
}

/**
 * @brief Capture the initial mask value for an entire gesture.
 *
 * @param[in] x Starting column in the image.
 * @param[in] y Starting row in the image.
 */
static void begin_stroke(unsigned x, unsigned y) {
    stroke_saved = 0;
    stroke_mask = !editor.image.mask[y * editor.image.width + x];
    select_pixel(x, y);
    stroke(x, y);
}

/**
 * @brief Check that a path fits in the editor's buffer.
 *
 * @param[in] name Path from the command line or input field.
 * @return Nonzero if the path is nonempty and within the native limit.
 */
static int usable_path(const char *name) {
    return *name && strlen(name) <= CUPID16_PATH_MAX;
}

/**
 * @brief Check whether the picker is showing its format list.
 * @return Nonzero when a format list owns input.
 */
static int choosing_format(void) {
    return dialog == DIALOG_IMPORT_FORMAT || dialog == DIALOG_EXPORT_FORMAT;
}

/**
 * @brief Choose the registry direction of the format list currently on screen.
 * @return DOCUMENT_IMPORT or DOCUMENT_EXPORT.
 */
static enum document_format_direction format_direction(void) {
    return dialog == DIALOG_IMPORT_FORMAT ? DOCUMENT_IMPORT : DOCUMENT_EXPORT;
}

/** @brief Draw the current modal prompt and its input field when present. */
static void draw_dialog(void) {
    static const char *const titles[] = {
        [DIALOG_OPEN] = "Open image",
        [DIALOG_SAVE] = "Save image",
        [DIALOG_SIZE] = "Image size (width x height)",
        [DIALOG_IMPORT] = "Import image",
        [DIALOG_EXPORT] = "Export image",
        [DIALOG_DISCARD] = "Discard unsaved changes?",
        [DIALOG_REPLACE] = "Replace existing file?",
        [DIALOG_EXPORT_REPLACE] = "Replace existing export?",
    };
    if (choosing_format())
        editor_draw_formats(format_direction(), format_first, format_index);
    else
        editor_draw_dialog(titles[dialog], dialog <= DIALOG_EXPORT ? &field : NULL);
}

/**
 * @brief Begin a modal operation with an optional selected text value.
 *
 * @param[in] type Dialog to display.
 * @param[in] value Initial text, or NULL for a confirmation.
 */
static void prompt(enum dialog_kind type, const char *value) {
    dialog = type;
    if (value) {
        memcpy(input, value, strlen(value) + 1);
        desktop_text_begin(&field, input, sizeof input, 1);
    }
    draw_dialog();
}

/**
 * @brief Save to the requested file and update the baseline on success.
 *
 * @param[in] name Destination path.
 * @param[in] replace Nonzero if replacement is authorized.
 */
static void save(const char *name, int replace) {
    if (editor_write(&editor.image, name, replace) == 0) {
        if (name != path)
            memcpy(path, name, strlen(name) + 1);
        editor.path = path;
        saved = editor.image;
        needs_native_save = 0;
        status("Saved");
    } else if (errno == EEXIST && !replace) {
        prompt(DIALOG_REPLACE, NULL);
    } else {
        status("Could not save image");
    }
}

/**
 * @brief Change the selected format, scrolling when it moves beyond the visible rows.
 * @param[in] index Requested ordinal in the current format list.
 */
static void select_format(unsigned index) {
    if (!editor_format(format_direction(), index))
        return;
    format_index = index;
    if (index < format_first)
        format_first = index;
    if (index >= format_first + FORMAT_ROWS)
        format_first = index - FORMAT_ROWS + 1u;
    draw_dialog();
}

/**
 * @brief Pick a default export name based on the current editable file.
 * @param[out] name Buffer of CUPID16_PATH_MAX + 1 bytes.
 */
static void export_name(char *name) {
    const char *base = *path ? path : "untitled";
    const char *suffix = base + strlen(base);
    for (const char *at = editor_leaf(base); *at; ++at)
        if (*at == '.')
            suffix = at;
    unsigned stem = suffix - base, extension = strlen(format->extension);
    if (stem == 0 || stem + extension > CUPID16_PATH_MAX) {
        base = "untitled";
        stem = strlen(base);
    }
    memcpy(name, base, stem);
    memcpy(name + stem, format->extension, extension + 1u);
}

/**
 * @brief Check the export extension without treating case as significant.
 * @return Nonzero if the entered file name has the selected extension.
 */
static int export_extension(void) {
    const char *leaf = editor_leaf(input);
    unsigned length = strlen(leaf), suffix = strlen(format->extension);
    if (length <= suffix)
        return 0;
    leaf += length - suffix;
    for (unsigned i = 0; i < suffix; ++i) {
        unsigned ch = leaf[i];
        if (ch >= 'A' && ch <= 'Z')
            ch += 'a' - 'A';
        if (ch != (unsigned)format->extension[i])
            return 0;
    }
    return 1;
}

/**
 * @brief Show a conversion or destination error in the status bar.
 * @param[in] writing Nonzero when exporting.
 */
static void conversion_error(int writing) {
    switch (errno) {
        case ENOSYS:
            status("Unsupported image format");
            break;
        case EINVAL:
            status(writing ? "Choose a regular file" : "Invalid or truncated image");
            break;
        case ERANGE:
            status("Use dimensions from 1 to 32");
            break;
        case ENOSPC:
            status("Disk is full");
            break;
        case ENOENT:
            status("File or folder not found");
            break;
        case EROFS:
            status("Disk is read-only");
            break;
        case EAGAIN:
            status("Destination changed");
            break;
        case EINTR:
            status("Conversion canceled");
            break;
        default:
            status(writing ? "Could not export image" : "Could not import image");
            break;
    }
}

/** @brief Import the selected image as unsaved native work. */
static void import_image(void) {
    if (!usable_path(input)) {
        status("Enter a file name");
    } else if (editor_import(format, input, &editor.image) == 0) {
        opened("");
        needs_native_save = 1;
        status("Imported image");
    } else {
        conversion_error(0);
    }
}

/**
 * @brief Retain a regular destination without racing the path the user sees.
 * @return Open target descriptor or -1 with errno set.
 */
static int open_export_target(void) {
    struct stat named, opened, editable;
    if (lstat(input, &named) < 0)
        return -1;
    if (!S_ISREG(named.st_mode)) {
        errno = EINVAL;
        return -1;
    }
    int fd = open(input, O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return -1;
    int error = 0;
    if (fstat(fd, &opened) < 0)
        error = errno;
    else if (opened.st_dev != named.st_dev || opened.st_ino != named.st_ino)
        error = EAGAIN;
    else if (*path && stat(path, &editable) == 0 && opened.st_dev == editable.st_dev &&
             opened.st_ino == editable.st_ino)
        error = EEXIST;
    if (error) {
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

/**
 * @brief Export to the selected path, offering confirmation for an existing destination.
 * @param[in] current Approved open destination file, or -1.
 */
static void export_image(int current) {
    if (!usable_path(input)) {
        status("Enter a file name");
        return;
    }
    if (!export_extension()) {
        status("Use the selected file extension");
        return;
    }
    if (*path && !strcmp(path, input)) {
        status("Choose another file name");
        return;
    }
    if (editor_export(format, input, &editor.image, current) == 0) {
        status("Exported image");
        return;
    }
    if (current < 0 && errno == EEXIST) {
        export_target = open_export_target();
        if (export_target >= 0) {
            prompt(DIALOG_EXPORT_REPLACE, NULL);
            return;
        }
        if (errno == EEXIST) {
            status("Choose another file name");
            return;
        }
    }
    conversion_error(1);
}

/**
 * @brief Format the current dimensions for the size dialog.
 *
 * @param[out] value Buffer with room for six bytes or more.
 */
static void size_text(char *value) {
    unsigned dimensions[] = {editor.image.width, editor.image.height};
    for (unsigned i = 0; i < 2; ++i) {
        if (dimensions[i] >= 10)
            *value++ = '0' + dimensions[i] / 10;
        *value++ = '0' + dimensions[i] % 10;
        *value++ = i ? '\0' : 'x';
    }
}

/**
 * @brief Run a toolbar action after any discard prompt has been resolved.
 *
 * @param[in] command Toolbar action to perform.
 * @param[in] discard Nonzero if the user confirmed discarding edits.
 */
static void action(enum edit_action command, int discard) {
    if (!discard && modified() &&
        (command == ACTION_NEW || command == ACTION_OPEN || command == ACTION_IMPORT ||
         command == ACTION_QUIT)) {
        pending = command;
        prompt(DIALOG_DISCARD, NULL);
        return;
    }
    switch (command) {
        case ACTION_NEW:
            create();
            break;
        case ACTION_OPEN:
            prompt(DIALOG_OPEN, path);
            return;
        case ACTION_SAVE:
            if (*path) {
                save(path, 1);
                break;
            }
            /* Fall through to the Save As prompt for a new image. */
        case ACTION_SAVE_AS:
            prompt(DIALOG_SAVE, *path ? path : "untitled.c16i");
            return;
        case ACTION_IMPORT:
        case ACTION_EXPORT:
            format_first = format_index = 0;
            prompt(command == ACTION_IMPORT ? DIALOG_IMPORT_FORMAT : DIALOG_EXPORT_FORMAT, NULL);
            return;
        case ACTION_SIZE: {
            char value[7];
            size_text(value);
            prompt(DIALOG_SIZE, value);
            return;
        }
        case ACTION_UNDO:
            if (undo_count) {
                editor.image = undo[(undo_first + --undo_count) % UNDO_DEPTH];
                clamp_selection();
                status(NULL);
            } else {
                status("Nothing to undo");
            }
            break;
        case ACTION_QUIT:
            running = 0;
            return;
        case ACTION_COUNT:
            return;
    }
    editor_draw(&editor);
}

/**
 * @brief Apply or dismiss the current dialog.
 *
 * @param[in] accept Nonzero when the user accepts the prompt.
 */
static void finish_dialog(int accept) {
    enum dialog_kind previous = dialog;
    dialog = DIALOG_NONE;
    if (accept) {
        switch (previous) {
            case DIALOG_OPEN:
                if (usable_path(input) && editor_read(&editor.image, input) == 0)
                    opened(input);
                else
                    status("Could not open image");
                break;
            case DIALOG_SAVE:
                if (usable_path(input))
                    save(input, !strcmp(input, path));
                else
                    status("Enter a file name");
                break;
            case DIALOG_SIZE:
                resize();
                break;
            case DIALOG_IMPORT:
                import_image();
                break;
            case DIALOG_EXPORT:
                export_image(-1);
                break;
            case DIALOG_IMPORT_FORMAT:
            case DIALOG_EXPORT_FORMAT: {
                int importing = previous == DIALOG_IMPORT_FORMAT;
                format = editor_format(importing ? DOCUMENT_IMPORT : DOCUMENT_EXPORT, format_index);
                if (!format) {
                    status("No formats available");
                    break;
                }
                editor_draw(&editor);
                if (importing) {
                    prompt(DIALOG_IMPORT, "");
                } else {
                    char suggested[CUPID16_PATH_MAX + 1];
                    export_name(suggested);
                    prompt(DIALOG_EXPORT, suggested);
                }
                return;
            }
            case DIALOG_DISCARD:
                action(pending, 1);
                return;
            case DIALOG_REPLACE:
                save(input, 1);
                break;
            case DIALOG_EXPORT_REPLACE:
                export_image(export_target);
                break;
            case DIALOG_NONE:
                break;
        }
    }
    if (previous == DIALOG_EXPORT_REPLACE) {
        close(export_target);
        export_target = -1;
    }
    if (!dialog)
        editor_draw(&editor);
}

/**
 * @brief Select a tool, keeping hotspot editing exclusive to pointers.
 *
 * @param[in] value Tool selected by the user.
 */
static void tool(enum edit_tool value) {
    if (value == EDIT_HOTSPOT && editor.image.kind == SPRITE_ICON) {
        status("Choose Pointer to set a hotspot");
    } else {
        editor.tool = value;
        status(NULL);
    }
    editor_draw_controls(&editor);
}

/** @brief Publish the visible pixels and transparency as a bitmap. */
static void copy_bitmap(void) {
    struct clipboard_bitmap bitmap;
    bitmap.width = editor.image.width;
    bitmap.height = editor.image.height;
    unsigned pixels = bitmap.width * bitmap.height;
    for (unsigned i = 0; i < pixels; ++i)
        bitmap.pixels[i] = editor.image.mask[i] ? editor.image.colors[i] : CLIPBOARD_BITMAP_CLEAR;
    const struct clipboard_item item = {CLIPBOARD_BITMAP, CLIPBOARD_BITMAP_HEADER + pixels, 0};
    status(clipboard_write(&item, &bitmap) == 0 ? "Bitmap copied" : "Copy failed");
    editor_draw_status(&editor);
}

/** @brief Paste a compatible bitmap into the document as one undoable edit. */
static void paste_bitmap(void) {
    uint8_t data[CLIPBOARD_BYTES];
    struct clipboard_item item;
    int bytes = clipboard_read(&item, data, sizeof data);
    if (bytes < 0 || item.format != CLIPBOARD_BITMAP || !clipboard_bitmap_valid(data, bytes)) {
        status("Choose a bitmap to paste");
        editor_draw_status(&editor);
        return;
    }
    remember();
    editor_resize(&editor.image, data[0], data[1]);
    unsigned count = data[0] * data[1];
    for (unsigned i = 0; i < count; ++i) {
        unsigned color = data[CLIPBOARD_BITMAP_HEADER + i];
        editor.image.mask[i] = color != CLIPBOARD_BITMAP_CLEAR;
        editor.image.colors[i] = color != CLIPBOARD_BITMAP_CLEAR ? color : 0;
    }
    clamp_selection();
    status("Bitmap pasted");
    editor_draw(&editor);
}

/**
 * @brief Handle modal, toolbar and grid keyboard operations.
 * @param[in] key BIOS keyboard event.
 */
static void keyboard(const struct video_key *key) {
    unsigned character = key->character;
    drawing = 0;
    if (dialog) {
        if (character == 13 || character == 27)
            finish_dialog(character == 13);
        else if (choosing_format() && !character) {
            if (key->scan == 0x48 && format_index)
                select_format(format_index - 1u);
            if (key->scan == 0x50)
                select_format(format_index + 1u);
        } else if (dialog <= DIALOG_EXPORT && desktop_text_edit(&field, key) != TEXT_UNCHANGED)
            draw_dialog();
        return;
    }
    if (!character && key->scan >= 0x3c && key->scan <= 0x42) {
        static const enum edit_action keys[] = {ACTION_SAVE,  ACTION_OPEN,    ACTION_SIZE,
                                                ACTION_NEW,   ACTION_SAVE_AS, ACTION_IMPORT,
                                                ACTION_EXPORT};

        action(keys[key->scan - 0x3c], 0);
        return;
    }
    if (character >= 'A' && character <= 'Z')
        character += 'a' - 'A';
    switch (character) {
        case 0: {
            int x = editor.x, y = editor.y;
            switch (key->scan) {
                case 0x48:
                    --y;
                    break;
                case 0x50:
                    ++y;
                    break;
                case 0x4b:
                    --x;
                    break;
                case 0x4d:
                    ++x;
                    break;
                default:
                    return;
            }
            if (x >= 0 && x < editor.image.width && y >= 0 && y < editor.image.height) {
                select_pixel(x, y);
                editor_draw_status(&editor);
            }
            break;
        }
        case 27:
            action(ACTION_QUIT, 0);
            break;
        case 3:
            copy_bitmap();
            break;
        case 22:
            paste_bitmap();
            break;
        case 26:
            action(ACTION_UNDO, 0);
            break;
        case ' ':
            begin_stroke(editor.x, editor.y);
            break;
        case 'c':
            tool(EDIT_COLOR);
            break;
        case 'm':
            tool(EDIT_MASK);
            break;
        case 'h':
            tool(EDIT_HOTSPOT);
            break;
        case 'i':
            kind(SPRITE_ICON);
            break;
        case 'p':
            kind(SPRITE_POINTER);
            break;
        case '[':
        case ']':
            editor.color = (editor.color + (character == ']' ? 1 : 15)) % 16;
            editor_draw_controls(&editor);
            break;
    }
}

/** @brief Dispatch a primary pointer press outside the grid. */
static void click(void) {
    int x = mouse_x, y = mouse_y;
    if (dialog) {
        if (choosing_format() && x >= 152 && x < 488 && y >= FORMAT_TOP &&
            y < FORMAT_TOP + FORMAT_ROWS * FORMAT_ROW) {
            select_format(format_first + (y - FORMAT_TOP) / FORMAT_ROW);
            return;
        }
        int top = choosing_format() ? FORMAT_BUTTON_Y : 252;
        if (y >= top && y < top + 22 && ((x >= 320 && x < 400) || (x >= 408 && x < 488)))
            finish_dialog(x < 400);
        return;
    }
    enum edit_action command = editor_toolbar_at(x, y);
    if (command != ACTION_COUNT) {
        action(command, 0);
    } else if (x >= 376 && x < 604 && y >= 286 && y < 328 && (x - 376) % 29 < 25 &&
               (y - 286) % 23 < 19) {
        editor.color = (x - 376) / 29 + 8 * ((y - 286) / 23);
        editor_draw_controls(&editor);
    } else if (y >= 340 && y < 362) {
        if (x >= 376 && x < 444)
            tool(EDIT_COLOR);
        else if (x >= 452 && x < 521)
            tool(EDIT_MASK);
        else if (x >= 529 && x < 604)
            tool(EDIT_HOTSPOT);
    } else if (y >= 375 && y < 397) {
        if (x >= 376 && x < 486)
            kind(SPRITE_ICON);
        else if (x >= 494 && x < 604)
            kind(SPRITE_POINTER);
    }
}

/**
 * @brief Apply signed mouse motion without overflow at the display edges.
 *
 * @param[in] previous Cursor coordinate before the motion.
 * @param[in] delta Signed change in screen pixels.
 * @param[in] last Last visible coordinate on that axis.
 * @return The new coordinate clamped to the screen.
 */
static int move(int previous, int delta, int last) {
    int32_t value = (int32_t)previous + delta;
    return value < 0 ? 0 : value > last ? last : (int)value;
}

/**
 * @brief Dispatch mouse motion, toolbar presses and drag strokes.
 *
 * @param[in] event Relative mouse report.
 */
static void pointer(const struct video_pointer *event) {
    mouse_x = move(mouse_x, event->dx, 639);
    mouse_y = move(mouse_y, event->dy, 479);
    int down = event->buttons & VIDEO_BUTTON_LEFT;
    int cell = editor_cell_size(&editor);
    int x = (mouse_x - GRID_X) / cell, y = (mouse_y - GRID_Y) / cell;
    int in_grid = !dialog && mouse_x >= GRID_X && mouse_y >= GRID_Y && x < editor.image.width &&
                  y < editor.image.height;
    if (down && !left_down) {
        drawing = in_grid;
        if (drawing)
            begin_stroke(x, y);
        else
            click();
    } else if (down && drawing && in_grid && (x != (int)editor.x || y != (int)editor.y)) {
        stroke(x, y);
    }
    if (!down)
        drawing = 0;
    left_down = down;
}

/**
 * @brief Report a startup failure while the shell console is visible.
 *
 * @param[in] message Complete diagnostic ending in a newline.
 * @return The process failure status.
 */
static int error(const char *message) {
    write(STDERR_FILENO, message, strlen(message));
    return 1;
}

/**
 * @brief Open the requested document and run the planar editor.
 *
 * @param[in] argc Number of shell arguments including the command name.
 * @param[in] argv Shell argument vector.
 * @return Zero on normal exit, or one on startup or input failure.
 */
int main(int argc, char **argv) {
    create();
    if (argc == 2 && usable_path(argv[1])) {
        if (editor_read(&editor.image, argv[1]) < 0)
            return error("iconedit: could not open image\n");
        opened(argv[1]);
    } else if (argc == 4 && !strcmp(argv[1], "--bundle")) {
        const char *at = argv[3];
        unsigned id = decimal(&at, 65535u);
        if (!id || *at || graphics_sprite_load(&editor.image, argv[2], id) < 0)
            return error("iconedit: could not open bundle resource\n");
        opened("");
        status("Opened bundle resource");
    } else if (argc != 1) {
        return error("Usage: iconedit [path] or iconedit --bundle path id\n");
    }
    if (video_mode(VIDEO_PLANAR) < 0)
        return error("iconedit: planar VGA is unavailable\n");
    if (editor_view_init() < 0) {
        video_mode(VIDEO_RESTORE);
        return error("iconedit: could not initialize the canvas\n");
    }
    editor_draw(&editor);
    struct video_event event;
    int have_pointer = 0;
    int result = 0;
    while (running && (result = video_read_event(&event)) == 0) {
        editor_hide_cursor();
        if (event.type == VIDEO_EVENT_KEY)
            keyboard(&event.data.key);
        else if (event.type == VIDEO_EVENT_POINTER) {
            pointer(&event.data.pointer);
            have_pointer = 1;
        }
        if (running && have_pointer)
            editor_show_cursor(mouse_x, mouse_y);
    }
    video_mode(VIDEO_RESTORE);
    return result < 0 ? error("iconedit: could not read input\n") : 0;
}
