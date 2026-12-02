/**
 * @file main.c
 * @brief Compose the desktop and route keyboard and pointer events.
 */
#include "Clock/dial.h"
#include "Documents/host.h"
#include "Documents/session.h"
#include "Files/dialog.h"
#include "Files/files.h"
#include "Files/search.h"
#include "Files/transfer.h"
#include "Transfer/files_clipboard.h"
#include "Windows/bounds.h"
#include "Windows/clients.h"

#include <errno.h>
#include <graphics.h>
#include <string.h>
#include <sys/event_timer.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>

/** @brief Desktop and window geometry in the 640 by 480 mode. */
enum desk_bounds {
    SCREEN_WIDTH = 640,
    SCREEN_HEIGHT = 480,
    TITLE_HEIGHT = 22,
    CAPTION_BUTTON_WIDTH = 16,
    CAPTION_BUTTON_HEIGHT = 14,
    CAPTION_BUTTON_Y = 5,
    CAPTION_INSET = 4,
    RESIZE_BORDER = 3,
    MINIMIZED_Y = 432,
    MINIMIZED_WIDTH = 80,
    MINIMIZED_HEIGHT = 34,
    CURSOR_WIDTH = 7,
    CURSOR_HEIGHT = 10,
    FONT_CELL = 6,
    LINE_HEIGHT = 12,
    FILES_ROW_TOP = 44,
    FILES_UP_X = 8,
    FILES_UP_Y = 25,
    FILES_UP_WIDTH = 32,
    FILES_UP_HEIGHT = 15,
    FILES_MENU_WIDTH = 42,
    FILES_DISPLAY_WIDTH = 59,
    FILES_SCROLL_WIDTH = 16,
    FILES_SCROLL_BUTTON = 15,
    FILES_SCROLL_THUMB = 12,
    FILES_ICON_COLUMNS = 4,
    FILES_ICON_HEIGHT = 52,
    FILES_CAPTION_LINE = 8,
    FILES_SIZE_WIDTH = 72,
    FILES_DATE_WIDTH = 70,
    FILES_SORT_WIDTH = 188,
    FILE_DIALOG_WIDTH = 346,
    FILE_DIALOG_HEIGHT = 122,
    PROPERTIES_HEIGHT = 172,
    FIND_RESULT_TOP = 82,
    FIND_RESULT_HEIGHT = 16,
    FIND_NAME_WIDTH = 192,
    FIND_STATUS_Y = 190,
    FIND_BUTTON_Y = 210,
    LAUNCH_X = 13,
    LAUNCH_Y = 9,
    LAUNCH_WIDTH = 150,
    LAUNCH_TITLE = 17,
    LAUNCH_ROW = 18,
    SHORTCUT_X = 550,
    SHORTCUT_Y = 12,
    SHORTCUT_WIDTH = 76,
    SHORTCUT_HEIGHT = 36,
    DOCUMENT_TEXT_X = 12,
    DOCUMENT_TEXT_Y = 36,
    APPLICATION_MENU_WIDTH = 198
};

/** @brief Native windows in the desktop's stacking list. */
enum window_id {
    WINDOW_FILES,
    WINDOW_CLOCK,
    WINDOW_PREVIEW,
    WINDOW_FIND,
    WINDOW_DOCUMENT,
    WINDOW_CLIENT = WINDOW_DOCUMENT + DESKTOP_DOCUMENT_WINDOWS,
    WINDOW_COUNT = WINDOW_CLIENT + DESKTOP_CLIENT_VIEWS
};

/** @brief Double-click targets following the file rows in the pointer history. */
enum pointer_target {
    ICON_TARGET = DESKTOP_DIRECTORY_ROWS,
    TITLE_TARGET = ICON_TARGET + WINDOW_COUNT,
    FIND_TARGET = TITLE_TARGET + WINDOW_COUNT,
};

/** @brief Launch menu actions in display order. */
enum launch_action {
    LAUNCH_RUNNING,
    LAUNCH_FILES,
    LAUNCH_CLOCK,
    LAUNCH_APPLICATIONS,
    LAUNCH_CLIPBOOK,
    LAUNCH_EXIT,
    LAUNCH_COUNT
};

/** @brief Commands in a window's system menu. */
enum window_action {
    WIN_RESTORE,
    WIN_MOVE,
    WIN_SIZE,
    WIN_MINIMIZE,
    WIN_MAXIMIZE,
    WIN_CLOSE,
    WIN_ACTION_COUNT
};

/** @brief Popups that can receive input above the window stack. */
enum menu_kind {
    MENU_NONE,
    MENU_LAUNCHER,
    MENU_RUNNING,
    MENU_APPLICATIONS,
    MENU_OPEN_WITH,
    MENU_WINDOW,
    MENU_FILE_ACTIONS,
    MENU_FILE_DISPLAY,
    MENU_FILE_SORT,
    MENU_FILE_DRIVES
};

/** @brief Number of visible rows in the ordinary folder File menu. */
enum { FILE_MENU_ROWS = FILE_FIND + 1 };

/** @brief File menu choices when the Trash listing is open. */
enum trash_menu_row { TRASH_RESTORE, TRASH_EMPTY, TRASH_BACK, TRASH_MENU_ROWS };

/** @brief The sort submenu follows the three display modes. */
enum file_display_row { DISPLAY_SORT = FILES_VIEW_COUNT, DISPLAY_ROWS };

/** @brief An open menu and the rows it can dispatch. */
struct desktop_menu {
    struct video_rect area;        ///< Selection rows in screen coordinates.
    enum menu_kind kind;           ///< Menu receiving input.
    uint8_t selected, count;       ///< Selected row and number of rows.
    uint8_t owner;                 ///< Window whose system menu is open.
    uint8_t running[WINDOW_COUNT]; ///< Window IDs displayed in the running submenu.
};

/** @brief Standard palette entries used in the desktop frame. */
enum desk_color { INK = 0, SELECT = 1, BACKDROP = 6, PANEL = 7, SHADOW = 8, GOLD = 14, LIGHT = 15 };

/** @brief Full bounds of the launcher when its menu is open. */
static const struct video_rect launch_area = {
    .x = LAUNCH_X,
    .y = LAUNCH_Y,
    .width = LAUNCH_WIDTH,
    .height = LAUNCH_TITLE + LAUNCH_COUNT * LAUNCH_ROW + 2,
};
/** @brief Clickable bounds around the Files icon and its caption. */
static const struct video_rect files_shortcut = {
    SHORTCUT_X,
    SHORTCUT_Y,
    SHORTCUT_WIDTH,
    SHORTCUT_HEIGHT,
};
static const struct video_rect editor_shortcut = {456, SHORTCUT_Y, 84, SHORTCUT_HEIGHT};
static const struct video_rect trash_shortcut = {366, SHORTCUT_Y, 80, SHORTCUT_HEIGHT};

/** @brief Current popup and any selected minimized icon. */
static struct desktop_menu popup;
static struct document_catalog applications;
static char selected_document[CUPID16_PATH_MAX + 1u];
static struct stat selected_document_info;
static uint16_t desktop_tick;
static uint8_t editor_installed;
static int16_t selected_icon = -1;
/** @brief The exit action ends the current desktop session. */
static uint8_t exit_requested;

/** @brief Position and lifetime of a hosted window. */
struct desktop_window {
    struct video_rect area, normal; ///< Current bounds and bounds before maximizing.
    uint8_t open, minimized;        ///< Open windows stay available when minimized.
    uint8_t maximized;              ///< The window occupies the full work area.
};

/** @brief Windows hosted by this desktop process. */
static struct desktop_window windows[WINDOW_COUNT] = {
    {.area = {156, 80, 300, 250}},  {.area = {392, 51, 228, 118}},  {.area = {244, 164, 342, 228}},
    {.area = {174, 134, 444, 244}}, {.area = {203, 143, 386, 244}}, {.area = {224, 164, 386, 244}},
    {.area = {244, 184, 386, 244}},
};
/** @brief Open windows, bottom to top. The last window has keyboard focus. */
static uint8_t stacking[WINDOW_COUNT];
static uint8_t shown;
static uint16_t preview_row;
static uint16_t failed;
static struct desktop_files files;

/** @brief Controls for the search form and result navigation. */
enum find_control {
    FIND_FIELD,
    FIND_HERE,
    FIND_DISK,
    FIND_STOP,
    FIND_PREV,
    FIND_NEXT,
    FIND_SHOW,
    FIND_CONTROL_COUNT
};

/** @brief Live search cursor and input field of the Find Files window. */
static struct {
    struct file_search search;
    struct desktop_text_field field;
    char text[SEARCH_QUERY_BYTES];
    const char *notice;
    int editing;
} find;

/** @brief A zero-width dialog leaves the window stack in control of input. */
static struct video_rect dialog_area;

/** @brief File dialogs and the Drives menu claim the same input and scratch space. */
static union {
    struct mount_info drives[CUPID16_MOUNT_LIMIT]; ///< Snapshot for an open Drives menu.
    struct file_dialog dialog;                     ///< State of an open file dialog.
} overlay;

/** @brief Position, capture and double-click state for the desktop pointer. */
struct desktop_pointer {
    int16_t x, y;                 ///< Position of the cursor's hot spot.
    int16_t grab_x, grab_y;       ///< Hot spot at the start of a title or border drag.
    int16_t click_x, click_y;     ///< Hot spot of the previous eligible press.
    uint16_t buttons;             ///< Previous report's button levels.
    uint16_t click_tick;          ///< Tick of the previous press on a selectable item.
    uint16_t click_target;        ///< File row, minimized icon or window title last pressed.
    uint8_t visible, click_ready; ///< Cursor visibility and double-click eligibility.
};

static struct desktop_pointer pointer = {.x = SCREEN_WIDTH / 2, .y = SCREEN_HEIGHT / 2};

/** @brief Pointer captures other than window placement. */
enum transfer_capture {
    CAPTURE_NONE,   ///< Normal pointer dispatch.
    CAPTURE_TEXT,   ///< Extend the selection in one document.
    CAPTURE_ENTRY,  ///< A file press that can turn into a drag.
    CAPTURE_DROP,   ///< A file offer with an active drop cursor.
    CAPTURE_CLIENT, ///< Route the gesture to a client body until release.
    CAPTURE_RELEASE ///< Ignore the eventual release after cancellation.
};

/** @brief Captured source and the acceptance of the current hover target. */
static struct {
    enum transfer_capture mode; ///< Current pointer operation.
    struct stat identity;       ///< File identity from the start of a drag.
    int16_t x, y;               ///< Entry press position in screen pixels.
    uint16_t source;            ///< Document window or source file row.
    uint8_t allowed;            ///< Nonzero when the hover target accepts the offer.
} capture;

/** @brief Input that owns the pending window placement. */
enum placement_mode {
    PLACEMENT_IDLE, ///< Route input to menus and windows.
    POINTER_DRAG,   ///< Track the primary button until release.
    KEY_MOVE,       ///< Arrows shift the whole frame.
    KEY_SIZE        ///< Arrows select and adjust resize edges.
};

/** @brief Uncommitted geometry shared by pointer and keyboard placement. */
static struct {
    enum placement_mode mode;  ///< A single input source controls the preview.
    uint8_t window;            ///< Captured window while placement is active.
    uint8_t edges;             ///< Edges held during a resize.
    uint8_t step;              ///< Arrow step in pixels during keyboard placement.
    struct video_rect outline; ///< Visible proposal, empty at the original bounds.
} placement;

/** @brief Space beside the launcher for keyboard placement instructions. */
static const struct video_rect placement_hint = {176, 9, 362, 17};

static void set_menu(enum menu_kind kind, uint8_t owner);

/** @brief Return the focused window ID, or WINDOW_COUNT for the bare desktop. */
static uint8_t top_window(void) {
    return shown ? stacking[shown - 1u] : WINDOW_COUNT;
}

/** @brief Test whether a desktop slot holds an application-modal window. */
static int is_client_modal(unsigned id) {
    return id >= WINDOW_CLIENT && ((id - WINDOW_CLIENT) & 1u);
}

/**
 * @brief Find a client's content rectangle inside its desktop frame.
 * @param[in] window Outer frame in screen coordinates.
 * @return Body rectangle with the standard frame and title removed.
 */
static struct video_rect client_body(const struct video_rect *window) {
    return (struct video_rect){window->x + 3, window->y + TITLE_HEIGHT + 2, window->width - 6,
                               window->height - TITLE_HEIGHT - 5};
}

/** @brief Return the rectangular footprint of the arrow hot spot. */
static struct video_rect cursor_bounds(void) {
    return (struct video_rect){
        pointer.x, pointer.y, CURSOR_WIDTH + (capture.mode == CAPTURE_DROP ? 8 : 0), CURSOR_HEIGHT};
}

/** @brief Paint the original black and white arrow over visible desktop pixels. */
static void paint_cursor(const struct graphics_canvas *canvas) {
    enum { B = 0, W = 15, T = 255 };

    static const uint8_t pixels[] = {
        B, T, T, T, T, T, T, B, B, T, T, T, T, T, B, W, B, T, T, T, T, B, W, W,
        B, T, T, T, B, W, W, W, B, T, T, B, W, W, W, W, B, T, B, W, W, B, B, B,
        B, B, W, B, W, B, T, T, B, B, T, B, W, B, T, B, T, T, B, B, B, T,
    };
    static const struct graphics_image arrow = {pixels,        sizeof pixels, CURSOR_WIDTH,
                                                CURSOR_HEIGHT, CURSOR_WIDTH,  T};
    struct graphics_point at = {pointer.x, pointer.y};
    if (!pointer.visible || failed)
        return;
    if (graphics_blit(canvas, at, &arrow) < 0)
        failed = 1;
    if (capture.mode == CAPTURE_DROP) {
        const struct video_rect badge = {pointer.x + 7, pointer.y + 3, 7, 7};
        const struct video_rect bar = {badge.x + 1, badge.y + 3, 5, 1};
        const struct video_rect stem = {badge.x + 3, badge.y + 1, 1, 5};
        graphics_fill(canvas, &badge, capture.allowed ? 1 : 4);
        graphics_fill(canvas, &bar, 15);
        if (capture.allowed)
            graphics_fill(canvas, &stem, 15);
    }
}

/** @brief Paint one rectangle relative to the supplied canvas origin. */
static void fill(const struct graphics_canvas *canvas, int16_t x, int16_t y, int16_t w, int16_t h,
                 uint16_t color) {
    struct video_rect rect = {x, y, w, h};
    if (!failed && graphics_fill(canvas, &rect, color) < 0)
        failed = 1;
}

/** @brief Paint an explicit span of label bytes at the supplied location. */
static void label_bytes(const struct graphics_canvas *canvas, int16_t x, int16_t y,
                        const char *text, uint16_t n, uint16_t color) {
    struct graphics_point at = {x, y};
    if (!failed && graphics_text(canvas, &graphics_default_font, at, text, n, color) < 0)
        failed = 1;
}

/** @brief Paint a terminated label at the supplied location. */
static void label(const struct graphics_canvas *canvas, int16_t x, int16_t y, const char *text,
                  uint16_t color) {
    label_bytes(canvas, x, y, text, strlen(text), color);
}

/** @brief Draw a filename without interpreting control bytes as layout. */
static void filename(const struct graphics_canvas *canvas, int16_t x, int16_t y, const char *text,
                     uint16_t limit, uint16_t color) {
    char visible[SCREEN_WIDTH / FONT_CELL];
    uint16_t size = 0;
    while (size < limit && size < sizeof visible && *text) {
        uint8_t byte = (uint8_t)*text++;
        visible[size++] = byte < ' ' || byte >= 0x7f ? '?' : (char)byte;
    }
    label_bytes(canvas, x, y, visible, size, color);
}

/** @brief Return the caption for a window or a minimized icon. */
static const char *window_title(uint8_t id) {
    static const char *const titles[WINDOW_DOCUMENT] = {
        [WINDOW_FILES] = "Files",
        [WINDOW_CLOCK] = "Clock",
        [WINDOW_FIND] = "Find Files",
    };
    if (id == WINDOW_FILES && files.trash)
        return "Trash";
    if (id >= WINDOW_CLIENT)
        return client_title(id - WINDOW_CLIENT);
    if (id >= WINDOW_DOCUMENT)
        return document_window(id - WINDOW_DOCUMENT)->title;
    return id == WINDOW_PREVIEW ? files.title : titles[id];
}

/** @brief Return the desktop icon bounds for a minimized window. */
static struct video_rect minimized_icon(uint8_t id) {
    return (struct video_rect){18 + (id % WINDOW_CLIENT) * 88,
                               MINIMIZED_Y - (id / WINDOW_CLIENT) * 35, MINIMIZED_WIDTH,
                               MINIMIZED_HEIGHT};
}

/**
 * @brief Paint the proposed window frame beneath the cursor.
 * @param[in] canvas Screen canvas clipped to the current damage.
 */
static void paint_drag_outline(const struct graphics_canvas *canvas) {
    struct video_rect strips[4];
    if (!placement.outline.width)
        return;
    outline_strips(placement.outline, strips);
    for (unsigned i = 0; i < 4; ++i) {
        const struct video_rect *edge = &strips[i];
        fill(canvas, edge->x, edge->y, edge->width, edge->height, i % 2 ? INK : LIGHT);
    }
}

/** @brief Draw a one-pixel bevel inside a rectangle. */
static void bevel(const struct graphics_canvas *canvas, int16_t x, int16_t y, int16_t width,
                  int16_t height, uint16_t upper, uint16_t lower) {
    fill(canvas, x, y, width - 1, 1, upper);
    fill(canvas, x, y + 1, 1, height - 2, upper);
    fill(canvas, x, y + height - 1, width, 1, lower);
    fill(canvas, x + width - 1, y, 1, height - 1, lower);
}

/** @brief Draw the shared popup title and leave room for its launch glyph. */
static void paint_launch_title(const struct graphics_canvas *canvas) {
    fill(canvas, LAUNCH_X, LAUNCH_Y, LAUNCH_WIDTH, LAUNCH_TITLE, PANEL);
    bevel(canvas, LAUNCH_X, LAUNCH_Y, LAUNCH_WIDTH, LAUNCH_TITLE, LIGHT, SHADOW);
    bevel(canvas, LAUNCH_X + 2, LAUNCH_Y + 2, 20, LAUNCH_TITLE - 4, LIGHT, SHADOW);
    fill(canvas, LAUNCH_X + 7, LAUNCH_Y + 6, 10, 1, INK);
    fill(canvas, LAUNCH_X + 7, LAUNCH_Y + 9, 10, 1, INK);
    label(canvas, LAUNCH_X + 29, LAUNCH_Y + 5, "Cupid16", INK);
}

/** @brief Draw a restore icon for an open window that has been minimized. */
static void paint_minimized(const struct graphics_canvas *canvas, uint8_t id) {
    struct video_rect icon = minimized_icon(id);
    const char *title = window_title(id);
    uint16_t length = strlen(title);
    int16_t x = icon.x + 28;

    if (length > 12)
        length = 12;
    fill(canvas, x, icon.y, 24, 19, PANEL);
    bevel(canvas, x, icon.y, 24, 19, LIGHT, INK);
    fill(canvas, x + 2, icon.y + 2, 20, 4, SHADOW);
    fill(canvas, x + 3, icon.y + 8, 18, 8, LIGHT);
    x = icon.x + (icon.width - length * FONT_CELL) / 2;
    fill(canvas, x - 1, icon.y + 22, length * FONT_CELL + 2, 10,
         selected_icon == id ? SELECT : LIGHT);
    filename(canvas, x, icon.y + 23, title, length, selected_icon == id ? LIGHT : INK);
}

/**
 * @brief Paint the desktop behind its windows.
 * @param[in] canvas Screen canvas clipped to exposed pixels.
 */
static void paint_desk(const struct graphics_canvas *canvas) {
    int16_t x = SHORTCUT_X + 24, y = SHORTCUT_Y + 1;
    uint8_t id;
    fill(canvas, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, BACKDROP);
    paint_launch_title(canvas);
    if (placement.mode == KEY_MOVE || placement.mode == KEY_SIZE) {
        int16_t x = placement_hint.x, y = placement_hint.y + 4;
        label(canvas, x, y, placement.mode == KEY_MOVE ? "Move" : "Size", LIGHT);
        label(canvas, x + 30, y, placement.step == 1 ? "1 px" : "10 px", LIGHT);
        label(canvas, x + 72, y, "Arrows adjust  Space step  Enter OK  Esc cancel", LIGHT);
    }
    fill(canvas, x + 8, y, 24, 16, SELECT);
    fill(canvas, x + 5, y + 3, 24, 16, PANEL);
    bevel(canvas, x + 5, y + 3, 24, 16, LIGHT, INK);
    fill(canvas, x, y + 7, 25, 15, LIGHT);
    bevel(canvas, x, y + 7, 25, 15, PANEL, INK);
    fill(canvas, x + 3, y + 10, 19, 1, SELECT);
    fill(canvas, x + 3, y + 14, 16, 1, SHADOW);
    fill(canvas, SHORTCUT_X + 21, SHORTCUT_Y + 25, 34, 10, LIGHT);
    label(canvas, SHORTCUT_X + 23, SHORTCUT_Y + 26, "Files", INK);
    if (editor_installed) {
        int16_t x = editor_shortcut.x + 30;
        fill(canvas, x, y + 2, 22, 22, LIGHT);
        bevel(canvas, x, y + 2, 22, 22, PANEL, INK);
        fill(canvas, x + 4, y + 8, 13, 1, SELECT);
        fill(canvas, x + 4, y + 12, 13, 1, SHADOW);
        fill(canvas, x + 4, y + 16, 8, 1, SHADOW);
        fill(canvas, editor_shortcut.x + 7, SHORTCUT_Y + 25, 68, 10, LIGHT);
        label(canvas, editor_shortcut.x + 9, SHORTCUT_Y + 26, "Text Editor", INK);
    }
    x = trash_shortcut.x + 29;
    fill(canvas, x + 2, y + 6, 20, 16, PANEL);
    bevel(canvas, x + 2, y + 6, 20, 16, LIGHT, INK);
    fill(canvas, x, y + 4, 24, 3, SHADOW);
    fill(canvas, x + 8, y + 1, 8, 3, LIGHT);
    fill(canvas, x + 8, y + 9, 1, 10, SHADOW);
    fill(canvas, x + 15, y + 9, 1, 10, SHADOW);
    fill(canvas, trash_shortcut.x + 23, y + 25, 34, 10, LIGHT);
    label(canvas, trash_shortcut.x + 25, y + 26, "Trash", INK);
    for (id = 0; id < WINDOW_COUNT; ++id) {
        if (windows[id].minimized)
            paint_minimized(canvas, id);
    }
}

/** @brief Menu text and an optional shortcut or submenu hint. */
struct menu_label {
    const char *caption;
    const char *hint;
};

/** @brief Return the launcher rows below the title. */
static struct video_rect launcher_rows(void) {
    return (struct video_rect){LAUNCH_X, LAUNCH_Y + LAUNCH_TITLE, LAUNCH_WIDTH,
                               launch_area.height - LAUNCH_TITLE};
}

/**
 * @brief Check whether the current menu can dispatch a row.
 * @param[in] kind Menu containing the command.
 * @param[in] row Zero-based command index.
 * @return Nonzero when the command can run.
 */
static int menu_enabled(enum menu_kind kind, unsigned row) {
    if (kind == MENU_FILE_DRIVES)
        return !(overlay.drives[row].flags & MOUNT_UNAVAILABLE);
    if (kind == MENU_FILE_DISPLAY && row == DISPLAY_SORT && files.trash)
        return 0;
    if (kind == MENU_FILE_ACTIONS && files.trash)
        return row == TRASH_BACK || files.count;
    if (kind == MENU_FILE_ACTIONS && row != FILE_CREATE_FOLDER && row != FILE_FIND &&
        row != FILE_SHOW_TRASH) {
        if (row == FILE_COPY || row == FILE_MOVE || row == FILE_DELETE || row == FILE_PUT_TRASH)
            return files.count || files.marked_count;
        return files.count && (row != FILE_RENAME || !files.marked_count);
    }
    if (kind == MENU_LAUNCHER && row == LAUNCH_RUNNING) {
        for (unsigned id = 0; id < WINDOW_COUNT; ++id)
            if (windows[id].open)
                return 1;
        return 0;
    }
    if (kind == MENU_LAUNCHER && row == LAUNCH_APPLICATIONS)
        return applications.count != 0;
    if (kind == MENU_WINDOW) {
        if (row == WIN_MINIMIZE && is_client_modal(popup.owner))
            return 0;
        if (row == WIN_RESTORE)
            return windows[popup.owner].maximized;
        if (row == WIN_MAXIMIZE || row == WIN_MOVE || row == WIN_SIZE)
            return !windows[popup.owner].maximized;
    }
    return 1;
}

static void paint_path_tail(const struct graphics_canvas *canvas, int16_t x, int16_t y,
                            const char *path, unsigned length, unsigned cells, uint16_t ink);

/**
 * @brief Paint a popup and its selected row.
 * @param[in] canvas Screen canvas clipped to the damaged pixels.
 * @param[in] kind Menu to draw.
 * @param[in] area Menu bounds in screen coordinates.
 * @param[in] count Number of command rows.
 * @param[in] selected Highlighted row.
 */
static void paint_menu(struct graphics_canvas canvas, enum menu_kind kind, struct video_rect area,
                       uint8_t count, uint8_t selected) {
    static const struct menu_label launcher[LAUNCH_COUNT] = {
        {"Running Applications", ">"}, {"Files", "F1"},   {"Clock", "F2"},
        {"Applications", ">"},         {"Clip Book", ""}, {"Exit to shell", ""},
    };
    static const struct menu_label commands[WIN_ACTION_COUNT] = {
        [WIN_RESTORE] = {"Restore", "F5"},   [WIN_MOVE] = {"Move", ""},
        [WIN_SIZE] = {"Size", ""},           [WIN_MINIMIZE] = {"Minimize", "F4"},
        [WIN_MAXIMIZE] = {"Maximize", "F5"}, [WIN_CLOSE] = {"Close", "F3"},
    };
    static const struct menu_label actions[FILE_MENU_ROWS] = {
        [FILE_CREATE_FOLDER] = {"Create Folder", "Ins"},
        [FILE_RENAME] = {"Rename", "F9"},
        [FILE_PROPERTIES] = {"Properties", ""},
        [FILE_DELETE] = {"Delete", "Del"},
        [FILE_PUT_TRASH] = {"Move to Trash", ""},
        [FILE_SHOW_TRASH] = {"Open Trash", "^T"},
        [FILE_COPY] = {"Copy To...", ""},
        [FILE_MOVE] = {"Move To...", ""},
        [FILE_FIND] = {"Find Files...", "^F"},
    };
    static const struct menu_label trash_actions[TRASH_MENU_ROWS] = {
        {"Restore...", "Enter"},
        {"Empty Trash...", ""},
        {"Back to Files", "^T"},
    };
    static const char *const views[FILES_VIEW_COUNT] = {"Names Only", "Names and Details", "Icons"};
    static const char *const orders[FILE_ORDER_COUNT] = {
        "Name", "Extension", "Modification Date and Time", "Size", "Directory Order",
    };
    int16_t y = area.y;
    if (!intersect(canvas.clip, area, &canvas.clip))
        return;
    fill(&canvas, area.x, area.y, area.width, area.height, PANEL);
    bevel(&canvas, area.x, area.y, area.width, area.height, LIGHT, SHADOW);
    for (uint8_t row = 0; row < count; ++row, y += LAUNCH_ROW) {
        struct menu_label item = {.caption = 0, .hint = ""};
        uint16_t ink = menu_enabled(kind, row) ? INK : SHADOW;
        if (kind == MENU_LAUNCHER)
            item = launcher[row];
        else if (kind == MENU_WINDOW)
            item = commands[row];
        else if (kind == MENU_FILE_ACTIONS)
            item = files.trash ? trash_actions[row] : actions[row];
        else if (kind == MENU_FILE_DISPLAY) {
            if (row == DISPLAY_SORT) {
                item.caption = "Sort By";
                item.hint = ">";
            } else {
                item.caption = views[row];
                if (row == files.view)
                    item.hint = "*";
            }
        } else if (kind == MENU_FILE_SORT) {
            item.caption = orders[row];
            if (row == files.order)
                item.hint = "*";
        } else if (kind == MENU_FILE_DRIVES) {
            item.caption = overlay.drives[row].source;
            item.hint = overlay.drives[row].flags & MOUNT_READ_ONLY ? "RO" : "";
        } else if (kind == MENU_APPLICATIONS || kind == MENU_OPEN_WITH) {
            item.caption = applications.apps[row].label;
        } else
            item.caption = window_title(popup.running[row]);
        if (row == selected) {
            fill(&canvas, area.x + 1, y + 1, area.width - 2, LAUNCH_ROW - 1, SELECT);
            ink = LIGHT;
        }
        filename(&canvas, area.x + 9, y + 6, item.caption, (area.width - 30) / FONT_CELL, ink);
        if (kind == MENU_FILE_DRIVES) {
            const char *path = overlay.drives[row].flags & MOUNT_UNAVAILABLE
                                   ? "Unavailable"
                                   : overlay.drives[row].target;
            paint_path_tail(&canvas, area.x + 55, y + 6, path, strlen(path),
                            (area.width - 81) / FONT_CELL, ink);
        }
        label(&canvas, area.x + area.width - 19, y + 6, item.hint, ink);
    }
}

/** @brief Return the folder scrollbar bounds in window coordinates. */
static struct video_rect file_scroll(const struct video_rect *window) {
    return (struct video_rect){window->width - FILES_SCROLL_WIDTH - 7, FILES_ROW_TOP - 1,
                               FILES_SCROLL_WIDTH, window->height - FILES_ROW_TOP - 32};
}

/**
 * @brief Locate the Display button above the folder pane.
 * @param[in] window Window bounds in screen coordinates.
 * @return Button bounds relative to the window origin.
 */
static struct video_rect file_display_button(const struct video_rect *window) {
    return (struct video_rect){window->width - FILES_DISPLAY_WIDTH - 8, FILES_UP_Y,
                               FILES_DISPLAY_WIDTH, FILES_UP_HEIGHT};
}

/**
 * @brief Locate the File menu button beside Display.
 * @param[in] window Folder window bounds.
 * @return Button bounds relative to the window.
 */
static struct video_rect file_action_button(const struct video_rect *window) {
    struct video_rect display = file_display_button(window);
    return (struct video_rect){display.x - FILES_MENU_WIDTH - 4, FILES_UP_Y, FILES_MENU_WIDTH,
                               FILES_UP_HEIGHT};
}

/** @brief Locate the Drives button in the Files footer. */
static struct video_rect file_drives_button(const struct video_rect *window) {
    return (struct video_rect){window->width - 62, window->height - 20, 54, FILES_UP_HEIGHT};
}

/**
 * @brief Locate the Display menu under its button.
 * @return Display menu bounds in screen coordinates.
 */
static struct video_rect file_display_rows(void) {
    const struct video_rect *window = &windows[WINDOW_FILES].area;
    struct video_rect button = file_display_button(window);
    return (struct video_rect){window->x + button.x + button.width - LAUNCH_WIDTH,
                               window->y + button.y + button.height, LAUNCH_WIDTH,
                               DISPLAY_ROWS * LAUNCH_ROW + 2};
}

/**
 * @brief Return the same entry bounds for painting, hit testing and redraws.
 * @param[in] window Window bounds in screen coordinates.
 * @param[in] entry Zero-based index on the current page.
 * @return Entry bounds relative to the window origin.
 */
static struct video_rect file_entry_bounds(const struct video_rect *window, uint16_t entry) {
    int16_t width = file_scroll(window).x - 12;
    int16_t y = FILES_ROW_TOP;
    if (files.view == FILES_ICONS) {
        int16_t cell = width / FILES_ICON_COLUMNS;
        return (struct video_rect){10 + (entry % FILES_ICON_COLUMNS) * cell,
                                   y + (entry / FILES_ICON_COLUMNS) * FILES_ICON_HEIGHT, cell,
                                   FILES_ICON_HEIGHT};
    }
    if (files.view == FILES_DETAILS)
        y += LINE_HEIGHT;
    return (struct video_rect){10, y + entry * LINE_HEIGHT, width, LINE_HEIGHT};
}

/** @brief Place the page marker at the first, middle or last page. */
static int16_t scroll_thumb(struct video_rect bar) {
    int16_t first = bar.y + FILES_SCROLL_BUTTON;
    int16_t last = bar.y + bar.height - FILES_SCROLL_BUTTON - FILES_SCROLL_THUMB;
    if (!files.page)
        return first;
    return files.more ? (first + last) / 2 : last;
}

/** @brief Paint a filled menu or scrollbar arrow centered on the given column. */
static void paint_arrow(const struct graphics_canvas *canvas, int16_t x, int16_t top,
                        int16_t radius, int down, uint16_t ink) {
    int16_t base = down ? top : top + radius + 1;
    int16_t spread = down ? radius : radius + 1;
    struct graphics_point points[] = {
        {x, down ? top + radius + 1 : top - 1}, {x - spread, base}, {x + spread + 1, base}};
    if (!failed && graphics_fill_polygon(canvas, points, 3, GRAPHICS_EVEN_ODD, ink) < 0)
        failed = 1;
}

/** @brief Paint a scrollbar arrow and indicate when its action is available. */
static void paint_scroll_arrow(const struct graphics_canvas *canvas, int16_t x, int16_t y, int down,
                               int enabled) {
    fill(canvas, x, y, FILES_SCROLL_WIDTH, FILES_SCROLL_BUTTON, PANEL);
    bevel(canvas, x, y, FILES_SCROLL_WIDTH, FILES_SCROLL_BUTTON, LIGHT, INK);
    paint_arrow(canvas, x + 7, y + (down ? 6 : 5), 3, down, enabled ? INK : SHADOW);
}

/** @brief Paint row and page navigation beside the folder viewport. */
static void paint_file_scroll(const struct graphics_canvas *canvas, struct video_rect bar) {
    int16_t bottom = bar.y + bar.height - FILES_SCROLL_BUTTON;
    int16_t thumb = scroll_thumb(bar);
    fill(canvas, bar.x, bar.y, bar.width, bar.height, SHADOW);
    fill(canvas, bar.x, thumb, bar.width, FILES_SCROLL_THUMB, PANEL);
    bevel(canvas, bar.x, thumb, bar.width, FILES_SCROLL_THUMB, LIGHT, INK);
    paint_scroll_arrow(canvas, bar.x, bar.y, 0, files.page || files.selected);
    paint_scroll_arrow(canvas, bar.x, bottom, 1, files.more || files.selected + 1u < files.count);
}

/** @brief Format a fixed-width field in a date or clock label. */
static void digits(char *text, uint16_t number, uint16_t width) {
    while (width) {
        text[--width] = '0' + number % 10u;
        number /= 10u;
    }
}

/**
 * @brief Fill the digits of a YYYY-MM-DD label.
 *
 * @param[out] text Ten writable characters with separators already in place.
 * @param[in] parts Broken-down UTC date.
 */
static void date_digits(char *text, const struct tm *parts) {
    digits(text, parts->tm_year + 1900, 4);
    digits(text + 5, parts->tm_mon + 1, 2);
    digits(text + 8, parts->tm_mday, 2);
}

/**
 * @brief Fill the digits of an HH:MM:SS label.
 *
 * @param[out] text Eight writable characters with separators already in place.
 * @param[in] parts Broken-down UTC time.
 */
static void time_digits(char *text, const struct tm *parts) {
    digits(text, parts->tm_hour, 2);
    digits(text + 3, parts->tm_min, 2);
    digits(text + 6, parts->tm_sec, 2);
}

/**
 * @brief Draw a folder, document or symbolic link above its wrapped name.
 * @param[in] canvas Window canvas.
 * @param[in] cell Entry bounds relative to the canvas origin.
 * @param[in] entry File name and type.
 * @param[in] selected Whether to highlight the caption.
 */
static void paint_file_icon(const struct graphics_canvas *canvas, struct video_rect cell,
                            const struct desktop_file_entry *entry, int selected) {
    const char *name = entry->name;
    uint16_t length = strlen(entry->name);
    uint16_t limit = (cell.width - 4) / FONT_CELL;
    int16_t x = cell.x + cell.width / 2;
    int16_t y = cell.y + 4;

    if (S_ISDIR(entry->mode)) {
        fill(canvas, x - 12, y + 2, 10, 5, BACKDROP);
        bevel(canvas, x - 12, y + 2, 10, 5, GOLD, INK);
        fill(canvas, x - 12, y + 6, 24, 15, BACKDROP);
        bevel(canvas, x - 12, y + 6, 24, 15, GOLD, INK);
        fill(canvas, x - 9, y + 9, 18, 9, GOLD);
    } else {
        fill(canvas, x - 9, y, 15, 21, PANEL);
        bevel(canvas, x - 9, y, 15, 21, SHADOW, INK);
        fill(canvas, x - 6, y + 2, 9, 16, LIGHT);
        fill(canvas, x - 5, y + 7, 7, 1, SHADOW);
        fill(canvas, x - 5, y + 10, 7, 1, SHADOW);
        fill(canvas, x - 5, y + 13, 5, 1, SHADOW);
        if (S_ISLNK(entry->mode)) {
            fill(canvas, x + 1, y + 13, 9, 8, SELECT);
            label(canvas, x + 3, y + 14, ">", LIGHT);
        }
    }
    for (y = cell.y + 27; length; y += FILES_CAPTION_LINE) {
        uint16_t line = length < limit ? length : limit;
        int16_t caption = x - line * FONT_CELL / 2;
        if (selected)
            fill(canvas, caption - 2, y - 1, line * FONT_CELL + 4, FILES_CAPTION_LINE, SELECT);
        filename(canvas, caption, y, name, line, selected ? LIGHT : INK);
        name += line;
        length -= line;
    }
}

/**
 * @brief Format an unsigned value without a 32-bit division routine.
 *
 * @param[out] bytes Buffer of at least eleven bytes.
 * @param[in] count Value to display.
 * @return Number of decimal digits before the terminator.
 */
static uint16_t decimal(char *bytes, uint32_t count) {
    static const uint32_t places[] = {1000000000UL, 100000000UL, 10000000UL, 1000000UL, 100000UL,
                                      10000UL,      1000UL,      100UL,      10UL,      1UL};
    char *end = bytes;
    for (unsigned i = 0; i < sizeof places / sizeof *places; ++i) {
        char digit = '0';
        while (count >= places[i]) {
            count -= places[i];
            ++digit;
        }
        if (digit != '0' || end != bytes || places[i] == 1)
            *end++ = digit;
    }
    *end = 0;
    return end - bytes;
}

/**
 * @brief Draw the byte count and UTC modification date for a detail row.
 * @param[in] canvas Window canvas.
 * @param[in] right Right edge of the file pane in window coordinates.
 * @param[in] y Text baseline origin in window coordinates.
 * @param[in] entry File metadata.
 * @param[in] ink Text color.
 */
static void paint_file_details(const struct graphics_canvas *canvas, int16_t right, int16_t y,
                               const struct desktop_file_entry *entry, uint16_t ink) {
    char bytes[11];
    char date[] = "0000-00-00";
    struct tm *stamp;

    if (!entry->mode)
        return;
    if (S_ISDIR(entry->mode)) {
        label(canvas, right - FILES_DATE_WIDTH - 24, y, "<DIR>", ink);
    } else {
        uint16_t length = decimal(bytes, entry->size);
        label_bytes(canvas, right - FILES_DATE_WIDTH + 6 - length * FONT_CELL, y, bytes, length,
                    ink);
    }
    stamp = gmtime(&entry->modified);
    date_digits(date, stamp);
    label(canvas, right - FILES_DATE_WIDTH + 10, y, date, ink);
}

/**
 * @brief Paint a toolbar button that opens a popup menu.
 * @param[in] canvas Folder window canvas.
 * @param[in] area Button bounds relative to the canvas origin.
 * @param[in] text Null-terminated button label.
 */
static void paint_file_menu_button(const struct graphics_canvas *canvas, struct video_rect area,
                                   const char *text) {
    fill(canvas, area.x, area.y, area.width, area.height, PANEL);
    bevel(canvas, area.x, area.y, area.width, area.height, LIGHT, INK);
    label(canvas, area.x + 4, area.y + 4, text, INK);
    paint_arrow(canvas, area.x + area.width - 9, area.y + 6, 2, 1, INK);
}

/** @brief Draw the current path and the scrollable folder pane. */
static void paint_files(const struct graphics_canvas *canvas, const struct video_rect *window) {
    const char *folder = files.trash ? "Trash" : files.path;
    uint16_t len = strlen(folder);
    struct video_rect actions = file_action_button(window);
    uint16_t limit = (actions.x - 53) / FONT_CELL;
    const char *path = folder + (len > limit ? len - limit : 0);
    struct video_rect bar = file_scroll(window);
    struct video_rect clip = canvas->clip;

    clip.x -= canvas->origin.x;
    clip.y -= canvas->origin.y;

    fill(canvas, FILES_UP_X, FILES_UP_Y, FILES_UP_WIDTH, FILES_UP_HEIGHT, PANEL);
    bevel(canvas, FILES_UP_X, FILES_UP_Y, FILES_UP_WIDTH, FILES_UP_HEIGHT, LIGHT, INK);
    label(canvas, FILES_UP_X + 3, FILES_UP_Y + 4, files.trash ? "Back" : "^ Up", INK);
    fill(canvas, 44, FILES_UP_Y, actions.x - 48, FILES_UP_HEIGHT, LIGHT);
    bevel(canvas, 44, FILES_UP_Y, actions.x - 48, FILES_UP_HEIGHT, SHADOW, LIGHT);
    filename(canvas, 49, FILES_UP_Y + 4, path, limit, INK);
    paint_file_menu_button(canvas, actions, "File");
    paint_file_menu_button(canvas, file_display_button(window), "Display");

    fill(canvas, 7, bar.y, bar.x - 7, bar.height, LIGHT);
    bevel(canvas, 6, bar.y - 1, window->width - 12, bar.height + 2, SHADOW, LIGHT);
    limit = (bar.x - 18) / FONT_CELL;
    if (files.view == FILES_DETAILS) {
        fill(canvas, 8, FILES_ROW_TOP, bar.x - 9, LINE_HEIGHT, PANEL);
        bevel(canvas, 8, FILES_ROW_TOP, bar.x - 9, LINE_HEIGHT, LIGHT, SHADOW);
        label(canvas, 14, FILES_ROW_TOP + 2, "Name", INK);
        label(canvas, bar.x - FILES_DATE_WIDTH - 17, FILES_ROW_TOP + 2, "Size", INK);
        label(canvas, bar.x - FILES_DATE_WIDTH + 10, FILES_ROW_TOP + 2, "Modified", INK);
        limit = (bar.x - FILES_DATE_WIDTH - FILES_SIZE_WIDTH - 14) / FONT_CELL;
    }
    for (uint16_t row = 0; row < files.count; ++row) {
        struct video_rect cell = file_entry_bounds(window, row), visible;
        const struct desktop_file_entry *entry = &files.entries[row];
        int selected = row == files.selected;
        if (!intersect(clip, cell, &visible))
            continue;
        if (files.view == FILES_ICONS) {
            paint_file_icon(canvas, cell, entry, selected);
        } else {
            if (selected)
                fill(canvas, cell.x, cell.y, cell.width, cell.height, SELECT);
            filename(canvas, cell.x + 4, cell.y + 2, entry->name, limit, selected ? LIGHT : INK);
            if (files.view == FILES_DETAILS)
                paint_file_details(canvas, bar.x, cell.y + 2, entry, selected ? LIGHT : INK);
        }
        if (desktop_files_marked(&files, entry->name))
            fill(canvas, cell.x + 1, cell.y + 2, 2, cell.height > 14 ? 10 : cell.height - 4, GOLD);
    }
    paint_file_scroll(canvas, bar);
    if (files.message)
        label(canvas, 8, window->height - 28, files.message, 4);
    else if (files.more)
        label(canvas, 8, window->height - 28, "More entries below", SELECT);
    else if (files.trash && !files.count)
        label(canvas, 14, bar.y + 12, "Trash is empty.", INK);
    if (files.trash) {
        if (files.count) {
            label(canvas, 8, window->height - 14, "From", INK);
            path = files.trash_rows[files.selected].folder;
            paint_path_tail(canvas, 38, window->height - 14, path, strlen(path),
                            (file_drives_button(window).x - 43) / FONT_CELL, INK);
        }
    } else if (files.marked_count) {
        char count[11];
        unsigned length = decimal(count, files.marked_count);
        label(canvas, 8, window->height - 14, count, INK);
        label(canvas, 8 + length * FONT_CELL, window->height - 14,
              " marked   Space toggle   Esc clear", INK);
    } else {
        label(canvas, 8, window->height - 14, "Space mark  Ctrl+C/X/V transfer", INK);
    }
    paint_file_menu_button(canvas, file_drives_button(window), "Drives");
}

/**
 * @brief Locate a field or button in dialog coordinates for drawing and hit testing.
 *
 * @param[in] control Control to locate.
 * @return Bounds within the open dialog.
 */
static struct video_rect dialog_control(enum file_control control) {
    if (control == FILE_FIELD)
        return (struct video_rect){112, 50, 222, 17};
    if (overlay.dialog.action == FILE_PROPERTIES)
        return (struct video_rect){132, dialog_area.height - 28, 82, 18};
    if (control == FILE_ACCEPT)
        return (struct video_rect){89, 94, 77, 18};
    return (struct video_rect){174, 94, 83, 18};
}

/**
 * @brief Draw a button with its keyboard focus and availability.
 *
 * @param[in] canvas Dialog canvas.
 * @param[in] control Button to draw.
 * @param[in] text Button label.
 */
static void paint_dialog_button(const struct graphics_canvas *canvas, enum file_control control,
                                const char *text) {
    struct video_rect area = dialog_control(control);
    int enabled = file_dialog_enabled(&overlay.dialog, control);
    int focused = overlay.dialog.focus == control ||
                  (overlay.dialog.focus == FILE_FIELD && control == FILE_ACCEPT);
    int16_t x = area.x + (area.width - (int16_t)strlen(text) * FONT_CELL) / 2;
    bevel(canvas, area.x, area.y, area.width, area.height, LIGHT, SHADOW);
    if (enabled && focused)
        bevel(canvas, area.x + 2, area.y + 2, area.width - 4, area.height - 4, INK, INK);
    label(canvas, x, area.y + 6, text, enabled ? INK : SHADOW);
}

/**
 * @brief Draw a labeled value, retaining the end of a long directory path.
 *
 * @param[in] canvas Dialog canvas.
 * @param[in] y Row origin.
 * @param[in] heading Row label.
 * @param[in] value NUL-terminated value, possibly a file name.
 */
static void dialog_row(const struct graphics_canvas *canvas, int16_t y, const char *heading,
                       const char *value) {
    const int16_t value_x = 102;
    const unsigned limit = (dialog_area.width - value_x - FONT_CELL) / FONT_CELL;
    unsigned length = strlen(value);
    label(canvas, 12, y, heading, INK);
    if (length > limit) {
        label(canvas, value_x, y, "...", INK);
        filename(canvas, value_x + 3 * FONT_CELL, y, value + length - (limit - 3u), limit - 3u,
                 INK);
    } else {
        filename(canvas, value_x, y, value, limit, INK);
    }
}

/**
 * @brief Show the group size or the count committed before an error.
 * @param[in] canvas Dialog canvas.
 */
static void paint_batch_count(const struct graphics_canvas *canvas) {
    char count[11];
    int finished =
        overlay.dialog.completed ||
        ((overlay.dialog.action == FILE_DELETE || overlay.dialog.action == FILE_EMPTY_TRASH) &&
         overlay.dialog.stopped);
    decimal(count, finished ? overlay.dialog.completed : overlay.dialog.batch);
    dialog_row(canvas, 32, finished ? "Completed" : "Marked entries", count);
}

/**
 * @brief Scroll a field horizontally to keep its caret visible.
 * @param[in] area Field bounds inside its dialog.
 * @param[in] field Text and caret position.
 * @return Index of the first character to display.
 */
static uint16_t field_first(const struct video_rect *area, const struct desktop_text_field *field) {
    uint16_t cells = (area->width - 9) / FONT_CELL;
    return field->cursor > cells ? field->cursor - cells : 0;
}

/**
 * @brief Draw the visible text and selection or caret inside a single-line field.
 * @param[in] canvas Dialog canvas.
 * @param[in] area Field bounds inside the dialog.
 * @param[in] field Text and caret position.
 * @param[in] focused Nonzero when the field has keyboard focus.
 */
static void paint_text_field(const struct graphics_canvas *canvas, const struct video_rect *area,
                             const struct desktop_text_field *field, int focused) {
    uint16_t first = field_first(area, field);
    uint16_t cells = (area->width - 9) / FONT_CELL;
    uint16_t visible = field->length - first;
    if (visible > cells)
        visible = cells;
    fill(canvas, area->x, area->y, area->width, area->height, LIGHT);
    bevel(canvas, area->x, area->y, area->width, area->height, SHADOW, LIGHT);
    if (field->selected)
        fill(canvas, area->x + 4, area->y + 4, visible * FONT_CELL, 9, SELECT);
    if (field->text)
        filename(canvas, area->x + 4, area->y + 5, field->text + first, visible,
                 field->selected ? LIGHT : INK);
    if (focused && !field->selected)
        fill(canvas, area->x + 3 + (field->cursor - first) * FONT_CELL, area->y + 4, 1, 9, INK);
}

/**
 * @brief Draw the editable name and its caret or selection.
 *
 * @param[in] canvas Dialog canvas.
 */
static void paint_name_field(const struct graphics_canvas *canvas) {
    struct video_rect name = dialog_control(FILE_FIELD);
    int renaming = overlay.dialog.action == FILE_RENAME;
    if (overlay.dialog.action == FILE_RESTORE) {
        dialog_row(canvas, 32, "Restore entry", trash_leaf(overlay.dialog.name));
        label(canvas, 12, name.y + 5, "Destination", INK);
    } else if (file_dialog_is_transfer(&overlay.dialog)) {
        if (overlay.dialog.batch)
            paint_batch_count(canvas);
        else
            dialog_row(canvas, 32, "Selected entry", overlay.dialog.name);
        label(canvas, 12, name.y + 5, "Destination", INK);
    } else {
        dialog_row(canvas, 32, renaming ? "Current Name" : "Current Folder",
                   renaming ? overlay.dialog.original : files.path);
        label(canvas, 12, name.y + 5, renaming ? "New Name" : "New Folder Name", INK);
    }
    paint_text_field(canvas, &name, &overlay.dialog.field, overlay.dialog.focus == FILE_FIELD);
}

/**
 * @brief Display the metadata snapshot taken when Properties opened.
 *
 * @param[in] canvas Dialog canvas.
 */
static void paint_properties(const struct graphics_canvas *canvas) {
    const struct stat *info = &overlay.dialog.info;
    char value[24], *end;
    char stamp[] = "0000-00-00 00:00:00";
    const struct tm *utc;
    const char *kind = "Other";
    dialog_row(canvas, 30, "Name", overlay.dialog.name);
    dialog_row(canvas, 44, "Folder", files.path);
    if (overlay.dialog.message) {
        label(canvas, 12, 62, overlay.dialog.message, 4);
        return;
    }
    if (S_ISDIR(info->st_mode))
        kind = "Folder";
    else if (S_ISREG(info->st_mode))
        kind = "File";
    else if (S_ISLNK(info->st_mode))
        kind = "Symbolic link";
    dialog_row(canvas, 58, "Type", kind);
    decimal(value, info->st_size);
    dialog_row(canvas, 72, "Size in bytes", value);
    utc = gmtime(&info->st_mtime);
    date_digits(stamp, utc);
    time_digits(stamp + 11, utc);
    dialog_row(canvas, 86, "Modified (UTC)", stamp);
    for (unsigned i = 0; i < 4; ++i)
        value[i] = '0' + ((info->st_mode >> (9 - 3 * i)) & 7u);
    value[4] = 0;
    dialog_row(canvas, 100, "Mode", value);
    end = value + decimal(value, info->st_uid);
    *end++ = '/';
    decimal(end, info->st_gid);
    dialog_row(canvas, 114, "Owner/group", value);
    decimal(value, info->st_nlink);
    dialog_row(canvas, 128, "Links", value);
}

/**
 * @brief Paint the file dialog above its owner, clipped to the damaged screen area.
 *
 * @param[in] canvas Screen canvas.
 */
static void paint_file_dialog(struct graphics_canvas canvas) {
    static const char *const titles[FILE_ACTION_COUNT] = {
        [FILE_CREATE_FOLDER] = "Create Folder",
        [FILE_RENAME] = "Rename",
        [FILE_PROPERTIES] = "Properties",
        [FILE_DELETE] = "Delete",
        [FILE_COPY] = "Copy To",
        [FILE_MOVE] = "Move To",
        [FILE_PUT_TRASH] = "Move to Trash",
        [FILE_RESTORE] = "Restore",
        [FILE_EMPTY_TRASH] = "Empty Trash",
    };
    static const char *const verbs[FILE_ACTION_COUNT] = {
        [FILE_CREATE_FOLDER] = "Create",
        [FILE_RENAME] = "Rename",
        [FILE_COPY] = "Copy",
        [FILE_MOVE] = "Move",
        [FILE_RESTORE] = "Restore",
    };
    const char *title = titles[overlay.dialog.action];
    struct video_rect area = dialog_area;
    if (!intersect(canvas.clip, area, &canvas.clip))
        return;
    graphics_origin(&canvas, (struct graphics_point){area.x, area.y});
    fill(&canvas, 0, 0, area.width, area.height, PANEL);
    bevel(&canvas, 0, 0, area.width, area.height, LIGHT, INK);
    bevel(&canvas, 1, 1, area.width - 2, area.height - 2, LIGHT, SHADOW);
    fill(&canvas, 2, 2, area.width - 4, 19, SHADOW);
    label(&canvas, (area.width - (int16_t)strlen(title) * FONT_CELL) / 2, 8, title, LIGHT);
    if (overlay.dialog.action == FILE_PROPERTIES) {
        paint_properties(&canvas);
        paint_dialog_button(&canvas, FILE_DISMISS, "Close");
        return;
    }
    if (overlay.dialog.action == FILE_EMPTY_TRASH) {
        if (overlay.dialog.stopped || overlay.dialog.report_paused || overlay.dialog.completed) {
            paint_batch_count(&canvas);
            if (overlay.dialog.reported) {
                dialog_row(&canvas, 46, "Removed", files.marks[overlay.dialog.report_row].name);
                if (overlay.dialog.reported > 1)
                    label(&canvas, 266, 100, "Up/Down", INK);
            }
            if (overlay.dialog.name[0])
                dialog_row(&canvas, 60, "Stopped at", overlay.dialog.name);
        } else {
            label(&canvas, 12, 32, "Permanently delete all items in Trash?", INK);
            label(&canvas, 12, 52, "Only mounted drives are included.", INK);
        }
        paint_dialog_button(&canvas, FILE_ACCEPT,
                            overlay.dialog.report_paused ? "Continue" : "Empty");
        paint_dialog_button(&canvas, FILE_DISMISS,
                            overlay.dialog.stopped || overlay.dialog.report_paused ? "Close"
                                                                                   : "Cancel");
    } else if (overlay.dialog.action == FILE_DELETE || overlay.dialog.action == FILE_PUT_TRASH) {
        if (overlay.dialog.batch)
            paint_batch_count(&canvas);
        else
            dialog_row(&canvas, 32,
                       overlay.dialog.action == FILE_DELETE ? "Delete entry" : "Move entry",
                       overlay.dialog.name);
        if (overlay.dialog.stopped && overlay.dialog.partial_delete)
            dialog_row(&canvas, 52, "Stopped at", overlay.dialog.name);
        else
            dialog_row(&canvas, 52, "From folder", files.path);
        if (overlay.dialog.includes_folder && !overlay.dialog.message)
            label(&canvas, 12, 76, "Includes files and subfolders.", INK);
        paint_dialog_button(&canvas, FILE_ACCEPT,
                            overlay.dialog.action == FILE_DELETE ? "Delete" : "Move");
        paint_dialog_button(&canvas, FILE_DISMISS, "Cancel");
    } else {
        paint_name_field(&canvas);
        paint_dialog_button(&canvas, FILE_ACCEPT, verbs[overlay.dialog.action]);
        paint_dialog_button(&canvas, FILE_DISMISS,
                            overlay.dialog.action == FILE_CREATE_FOLDER ? "Don't Create"
                                                                        : "Cancel");
    }
    if (overlay.dialog.message)
        label(&canvas, 12, 76, overlay.dialog.message, 4);
    if (overlay.dialog.partial_delete)
        label(&canvas, 12, 86, "Part of this folder was deleted.", INK);
    else if (overlay.dialog.stopped && overlay.dialog.action != FILE_EMPTY_TRASH)
        dialog_row(&canvas, 86, "Stopped at", overlay.dialog.name);
}

/**
 * @brief Locate a search control in window coordinates for drawing and hit testing.
 * @param[in] window Find Files bounds.
 * @param[in] control Control to locate.
 * @return Window-relative bounds.
 */
static struct video_rect find_control_area(const struct video_rect *window,
                                           enum find_control control) {
    switch (control) {
        case FIND_FIELD:
            return (struct video_rect){64, 28, window->width - 76, 18};
        case FIND_HERE:
            return (struct video_rect){10, 53, 92, 18};
        case FIND_DISK:
            return (struct video_rect){108, 53, 92, 18};
        case FIND_STOP:
            return (struct video_rect){window->width - 72, 53, 60, 18};
        case FIND_PREV:
            return (struct video_rect){10, FIND_BUTTON_Y, 70, 18};
        case FIND_NEXT:
            return (struct video_rect){86, FIND_BUTTON_Y, 70, 18};
        default:
            return (struct video_rect){window->width - 110, FIND_BUTTON_Y, 98, 18};
    }
}

/**
 * @brief Check whether a search control can be used.
 * @param[in] control Button or field to check.
 * @return Nonzero if the control accepts input.
 */
static int find_enabled(enum find_control control) {
    switch (control) {
        case FIND_HERE:
        case FIND_DISK:
            return find.text[0] && find.search.state != SEARCH_RUNNING;
        case FIND_STOP:
            return find.search.state == SEARCH_RUNNING;
        case FIND_NEXT:
            return find.search.state == SEARCH_MORE;
        case FIND_PREV:
            return find.search.page && find.search.state != SEARCH_RUNNING;
        case FIND_SHOW:
            return find.search.count != 0;
        default:
            return 1;
    }
}

/**
 * @brief Draw a path with an ellipsis before the visible tail if needed.
 * @param[in] canvas Window canvas.
 * @param[in] x Left edge of the caption.
 * @param[in] y Top of the caption.
 * @param[in] path Start of the path.
 * @param[in] length Path bytes to draw, excluding the matched name if present.
 * @param[in] cells Available text cells, at least three.
 * @param[in] ink Text palette index.
 */
static void paint_path_tail(const struct graphics_canvas *canvas, int16_t x, int16_t y,
                            const char *path, unsigned length, unsigned cells, uint16_t ink) {
    if (length > cells) {
        label(canvas, x, y, "...", ink);
        x += 3 * FONT_CELL;
        path += length - cells + 3;
        length = cells - 3;
    }
    filename(canvas, x, y, path, length, ink);
}

/**
 * @brief Draw the search form within the visible part of its window.
 * @param[in] canvas Window canvas clipped to the current damage.
 * @param[in] window Find Files bounds.
 */
static void paint_search(const struct graphics_canvas *canvas, const struct video_rect *window) {
    static const char *const buttons[FIND_CONTROL_COUNT] = {
        [FIND_HERE] = "Find Here", [FIND_DISK] = "Find Disk", [FIND_STOP] = "Stop",
        [FIND_PREV] = "Previous",  [FIND_NEXT] = "Next",      [FIND_SHOW] = "Show in Files",
    };
    static const char *const status[] = {
        [SEARCH_IDLE] = "Enter part of a name or use * and ?.",
        [SEARCH_RUNNING] = "Searching...",
        [SEARCH_MORE] = "More matches available.",
        [SEARCH_STOPPED] = "Search stopped.",
    };
    struct video_rect field = find_control_area(window, FIND_FIELD);
    const struct file_search *search = &find.search;
    label(canvas, 12, field.y + 5, "Name", INK);
    paint_text_field(canvas, &field, &find.field, find.editing);
    for (enum find_control id = FIND_HERE; id < FIND_CONTROL_COUNT; ++id) {
        struct video_rect box = find_control_area(window, id);
        int16_t x = box.x + (box.width - (int16_t)strlen(buttons[id]) * FONT_CELL) / 2;
        bevel(canvas, box.x, box.y, box.width, box.height, LIGHT, SHADOW);
        label(canvas, x, box.y + 5, buttons[id], find_enabled(id) ? INK : SHADOW);
    }

    const char *root = search->state == SEARCH_IDLE ? files.path : search->root;
    label(canvas, 208, 58, "In", INK);
    paint_path_tail(canvas, 226, 58, root, strlen(root), (window->width - 306) / FONT_CELL, INK);

    int16_t list_height = SEARCH_ROWS * FIND_RESULT_HEIGHT;
    fill(canvas, 10, FIND_RESULT_TOP, window->width - 20, list_height, LIGHT);
    bevel(canvas, 10, FIND_RESULT_TOP, window->width - 20, list_height, SHADOW, LIGHT);
    for (uint16_t row = 0; row < search->count; ++row) {
        const struct file_match *match = &search->rows[row];
        int16_t y = FIND_RESULT_TOP + row * FIND_RESULT_HEIGHT;
        int selected = row == search->selected;
        uint16_t ink = selected ? LIGHT : INK;
        if (selected)
            fill(canvas, 12, y + 2, window->width - 24, FIND_RESULT_HEIGHT - 3, SELECT);
        filename(canvas, 15, y + 5, match->path + match->leaf, FIND_NAME_WIDTH / FONT_CELL, ink);
        paint_path_tail(canvas, 15 + FIND_NAME_WIDTH, y + 5, match->path,
                        match->leaf > 1u ? match->leaf - 1u : 1u,
                        (window->width - FIND_NAME_WIDTH - 30) / FONT_CELL, ink);
    }

    const char *message = find.notice;
    if (!message && search->incomplete)
        message = "Some paths could not be searched.";
    if (!message)
        message = status[search->state];
    if (!message)
        message = search->count ? "End of results." : "No matches.";
    label(canvas, 10, FIND_STATUS_Y, message, find.notice || search->incomplete ? 4 : INK);
    if (search->state != SEARCH_IDLE) {
        char number[11];
        decimal(number, search->page + 1u);
        label(canvas, window->width - 100, FIND_STATUS_Y, "Page", INK);
        label(canvas, window->width - 68, FIND_STATUS_Y, number, INK);
    }
}

/** @brief Hardware time shared by all clipped paints of the clock. */
static time_t clock_stamp;
/** @brief Timer handle for the visible Clock window, or zero when stopped. */
static uint16_t clock_timer;

/** @brief Center the dial and its two labels in the window's client area. */
static struct video_rect clock_contents(const struct video_rect *window) {
    int16_t radius = (window->height - TITLE_HEIGHT - 12) / 2;
    int16_t horizontal = (window->width - 96) / 2;
    if (radius > horizontal)
        radius = horizontal;
    if (radius > 64)
        radius = 64;
    int16_t diameter = 2 * radius + 1;
    int16_t width = diameter + 8 + 12 * FONT_CELL;
    return (struct video_rect){(window->width - width) / 2,
                               (window->height + TITLE_HEIGHT - diameter) / 2, width, diameter};
}

/**
 * @brief Paint both clock readings from the same hardware timestamp.
 *
 * @param[in] canvas Window canvas.
 * @param[in] window Screen bounds of the Clock window.
 */
static void paint_clock(const struct graphics_canvas *canvas, const struct video_rect *window) {
    struct video_rect bounds = clock_contents(window);
    int16_t radius = bounds.height / 2;
    struct graphics_point center = {bounds.x + radius, bounds.y + radius};
    int16_t left = bounds.x + bounds.height + 8;
    char date[] = "0000-00-00";
    char reading[] = "00:00:00 UTC";
    if (clock_stamp == (time_t)-1) {
        label(canvas, bounds.x, center.y, "Clock unavailable", 4);
        return;
    }
    const struct tm *parts = gmtime(&clock_stamp);
    if (clock_draw_dial(canvas, center, radius, parts) < 0) {
        failed = 1;
        return;
    }
    date_digits(date, parts);
    time_digits(reading, parts);
    label(canvas, left, center.y - 10, reading, INK);
    label(canvas, left, center.y + 4, date, INK);
}

/** @brief Find the end of one wrapped row without inspecting past the preview. */
static uint16_t row_end(uint16_t start, uint16_t columns) {
    uint16_t end = start;
    while (end < files.preview_length && end - start < columns && files.preview[end] != '\n')
        ++end;
    return end;
}

/** @brief Advance a wrapped row past its optional newline. */
static uint16_t next_row(uint16_t end) {
    return end + (end < files.preview_length && files.preview[end] == '\n');
}

/** @brief Draw the visible rows of the read-only file preview. */
static void paint_preview(const struct graphics_canvas *canvas, const struct video_rect *window) {
    uint16_t columns = (window->width - 24) / FONT_CELL;
    uint16_t start = 0, row = 0, end;
    int16_t y = 34;

    for (; row < preview_row && start < files.preview_length; ++row)
        start = next_row(row_end(start, columns));
    for (; start < files.preview_length && y < window->height - 23; y += LINE_HEIGHT) {
        end = row_end(start, columns);
        label_bytes(canvas, 12, y, files.preview + start, end - start, 0);
        start = next_row(end);
    }
    label(canvas, 12, window->height - 16,
          files.truncated ? "First 1024 bytes   Up/Down scroll" : "Read-only   Up/Down scroll", 0);
}

/** @brief Return the number of character cells in a document row. */
static unsigned document_columns(const struct video_rect *window) {
    return (window->width - 2 * DOCUMENT_TEXT_X) / FONT_CELL;
}

/** @brief Return the number of document rows above the status line. */
static unsigned document_rows(const struct video_rect *window) {
    return (window->height - DOCUMENT_TEXT_Y - 20) / LINE_HEIGHT;
}

/** @brief Draw text, insertion point and status in a hosted application window. */
static void paint_document(const struct graphics_canvas *canvas, const struct video_rect *window,
                           unsigned slot, int focused) {
    const struct document_view *view = document_window(slot);
    unsigned columns = document_columns(window), end, start = 0;
    unsigned row = 0, column = 0;
    unsigned caret = document_caret(view, columns, &column);
    unsigned first, last;
    document_selection(view, &first, &last);
    int16_t y = DOCUMENT_TEXT_Y;
    fill(canvas, 7, 30, window->width - 14, window->height - 52, LIGHT);
    for (; row < view->first_row && start <= view->length; ++row)
        start = document_line(view, start, columns, &end);
    for (; row < view->first_row + document_rows(window) && start <= view->length;
         ++row, y += LINE_HEIGHT) {
        unsigned next = document_line(view, start, columns, &end);
        label_bytes(canvas, DOCUMENT_TEXT_X, y, view->content + start, end - start, INK);
        if (first != last && first <= end && last > start) {
            unsigned head = first > start ? first : start;
            unsigned tail = last < end ? last : end;
            unsigned mark = tail - head;
            if (last > end && end < view->length && view->content[end] == '\n' &&
                end - start < columns)
                ++mark;
            int16_t x = DOCUMENT_TEXT_X + (head - start) * FONT_CELL;
            if (mark)
                fill(canvas, x, y - 1, mark * FONT_CELL, LINE_HEIGHT - 2, focused ? 1 : 8);
            if (tail > head)
                label_bytes(canvas, x, y, view->content + head, tail - head, LIGHT);
        }
        if (first == last && focused && (view->flags & DOCUMENT_EDITABLE) && row == caret) {
            unsigned cell = column < columns ? column : columns - 1u;
            fill(canvas, DOCUMENT_TEXT_X + cell * FONT_CELL, y + 8, FONT_CELL - 1, 1, INK);
        }
        start = next;
    }
    const char *notice = view->notice;
    if (!notice) {
        if (!view->path[0])
            notice = "Open a document from Files.";
        else if (view->dirty)
            notice = "Modified. Ctrl+S saves.";
        else if (view->flags & DOCUMENT_EDITABLE)
            notice = "Ctrl+S Save";
        else
            notice = view->flags & DOCUMENT_TRUNCATED ? "Showing part of this file." : "Read-only";
    }
    filename(canvas, DOCUMENT_TEXT_X, window->height - 16, notice, columns, INK);
}

/** @brief Interactive controls on a window title bar. */
enum caption_button { CAPTION_MENU, CAPTION_MINIMIZE, CAPTION_MAXIMIZE, CAPTION_COUNT };

/** @brief Return the local x coordinate shared by painting and hit testing. */
static int16_t caption_x(int16_t width, enum caption_button button) {
    if (button == CAPTION_MENU)
        return CAPTION_INSET;
    return width - CAPTION_INSET - CAPTION_BUTTON_WIDTH -
           (button == CAPTION_MINIMIZE ? CAPTION_BUTTON_WIDTH + 3 : 0);
}

/**
 * @brief Paint a title-bar control with its current state.
 * @param[in] canvas Window-local drawing area.
 * @param[in] width Width of the caption frame.
 * @param[in] button Control to draw.
 * @param[in] maximized Nonzero for a window showing the restore action.
 * @param[in] modal Nonzero when minimizing is unavailable.
 */
static void paint_caption_button(const struct graphics_canvas *canvas, int16_t width,
                                 enum caption_button button, uint8_t maximized, int modal) {
    int16_t x = caption_x(width, button), y = CAPTION_BUTTON_Y;
    fill(canvas, x, y, CAPTION_BUTTON_WIDTH, CAPTION_BUTTON_HEIGHT, PANEL);
    bevel(canvas, x, y, CAPTION_BUTTON_WIDTH, CAPTION_BUTTON_HEIGHT, LIGHT, INK);
    if (button == CAPTION_MENU) {
        fill(canvas, x + 4, y + 5, 8, 1, INK);
        fill(canvas, x + 4, y + 8, 8, 1, INK);
    } else if (button == CAPTION_MINIMIZE) {
        fill(canvas, x + 6, y + 6, 4, 4, modal ? SHADOW : INK);
    } else if (maximized) {
        bevel(canvas, x + 6, y + 3, 7, 6, SHADOW, INK);
        fill(canvas, x + 3, y + 5, 8, 6, PANEL);
        bevel(canvas, x + 3, y + 5, 8, 6, INK, INK);
    } else {
        bevel(canvas, x + 4, y + 4, 8, 6, INK, INK);
    }
}

/** @brief Paint one window through its already clipped visible area. */
static void paint_window(struct graphics_canvas canvas, uint8_t id, int focused) {
    const struct video_rect *window = &windows[id].area;
    uint16_t length, maximum;
    int16_t title_left = CAPTION_INSET + CAPTION_BUTTON_WIDTH + 4;
    int16_t title_right = caption_x(window->width, CAPTION_MINIMIZE) - 4;
    enum caption_button button;
    const char *title = window_title(id);

    graphics_origin(&canvas, (struct graphics_point){window->x, window->y});
    fill(&canvas, 0, 0, window->width, window->height, PANEL);
    bevel(&canvas, 0, 0, window->width, window->height, LIGHT, INK);
    bevel(&canvas, 1, 1, window->width - 2, window->height - 2, LIGHT, SHADOW);
    fill(&canvas, 2, 2, window->width - 4, TITLE_HEIGHT - 2, focused ? SHADOW : PANEL);
    for (button = CAPTION_MENU; button < CAPTION_COUNT; ++button)
        paint_caption_button(&canvas, window->width, button, windows[id].maximized,
                             is_client_modal(id));
    fill(&canvas, 2, TITLE_HEIGHT, window->width - 4, 1, SHADOW);
    fill(&canvas, 2, TITLE_HEIGHT + 1, window->width - 4, 1, LIGHT);
    maximum = (title_right - title_left) / FONT_CELL;
    length = strlen(title);
    if (length > maximum)
        length = maximum;
    filename(&canvas, title_left + (title_right - title_left - length * FONT_CELL) / 2, 8, title,
             maximum, focused ? LIGHT : INK);

    switch (id) {
        case WINDOW_FILES:
            paint_files(&canvas, window);
            break;
        case WINDOW_CLOCK:
            paint_clock(&canvas, window);
            break;
        case WINDOW_PREVIEW:
            paint_preview(&canvas, window);
            break;
        case WINDOW_FIND:
            paint_search(&canvas, window);
            break;
        default:
            if (id >= WINDOW_CLIENT)
                client_paint(id - WINDOW_CLIENT, canvas, client_body(window));
            else
                paint_document(&canvas, window, id - WINDOW_DOCUMENT, focused);
            break;
    }
}

/** @brief Paint damage that no higher opaque window covers. */
static void paint_visible(struct graphics_canvas canvas, int16_t layer, uint8_t above) {
    struct video_rect clip = canvas.clip, covered = {0};
    struct video_rect section[4];
    uint8_t i;

    for (; above < shown; ++above) {
        if (intersect(clip, windows[stacking[above]].area, &covered))
            break;
    }
    if (above == shown) {
        if (layer < 0)
            paint_desk(&canvas);
        else
            paint_window(canvas, stacking[layer], layer + 1 == shown);
        return;
    }

    outside_bounds(clip, covered, section);
    for (i = 0; i < 4; ++i) {
        if (section[i].width && section[i].height) {
            canvas.clip = section[i];
            paint_visible(canvas, layer, above + 1u);
        }
    }
}

/** @brief Recompose only visible parts of the damaged screen rectangle. */
static void redraw(const struct video_rect *damage) {
    struct graphics_canvas canvas;
    uint8_t i;
    if (graphics_init(&canvas, VIDEO_PLANAR) < 0 || graphics_clip(&canvas, damage) < 0) {
        failed = 1;
        return;
    }
    paint_visible(canvas, -1, 0);
    for (i = 0; i < shown; ++i) {
        struct graphics_canvas window = canvas;
        if (intersect(canvas.clip, windows[stacking[i]].area, &window.clip))
            paint_visible(window, i, i + 1u);
    }
    if (popup.kind == MENU_RUNNING || popup.kind == MENU_APPLICATIONS)
        paint_menu(canvas, MENU_LAUNCHER, launcher_rows(), LAUNCH_COUNT,
                   popup.kind == MENU_RUNNING ? LAUNCH_RUNNING : LAUNCH_APPLICATIONS);
    else if (popup.kind == MENU_FILE_SORT)
        paint_menu(canvas, MENU_FILE_DISPLAY, file_display_rows(), DISPLAY_ROWS, DISPLAY_SORT);
    if (popup.kind != MENU_NONE)
        paint_menu(canvas, popup.kind, popup.area, popup.count, popup.selected);
    if (dialog_area.width)
        paint_file_dialog(canvas);
    paint_drag_outline(&canvas);
    paint_cursor(&canvas);
}

/**
 * @brief Recompose a list of four damage strips, skipping empty strips.
 * @param[in] strips Damage in screen coordinates.
 */
static void redraw_strips(const struct video_rect strips[4]) {
    for (unsigned i = 0; i < 4; ++i)
        if (strips[i].width && strips[i].height)
            redraw(&strips[i]);
}

/** @brief Repaint the clock only when its hardware reading changes. */
static void refresh_clock(void) {
    time_t stamp = time(0);
    if (stamp != clock_stamp) {
        const struct video_rect *window = &windows[WINDOW_CLOCK].area;
        struct video_rect damage = clock_contents(window);
        clock_stamp = stamp;
        damage.x += window->x;
        damage.y += window->y;
        redraw(&damage);
    }
}

/** @brief Read the time and arm refresh events for the visible Clock window. */
static void start_clock(void) {
    enum { CLOCK_REFRESH_TICKS = 9 };

    clock_stamp = time(0);
    if (!clock_timer) {
        int timer = event_timer_start(CLOCK_REFRESH_TICKS, CLOCK_REFRESH_TICKS);
        if (timer > 0)
            clock_timer = (uint16_t)timer;
        else
            clock_stamp = (time_t)-1;
    }
}

/** @brief Cancel the Clock timer before the window can be reopened. */
static void stop_clock(void) {
    if (clock_timer) {
        event_timer_cancel(clock_timer);
        clock_timer = 0;
    }
}

/** @brief Move the highlight between minimized icons. */
static void select_icon(int16_t id) {
    int16_t previous = selected_icon;
    if (id == previous)
        return;
    selected_icon = id;
    if (previous >= 0) {
        struct video_rect icon = minimized_icon(previous);
        redraw(&icon);
    }
    if (id >= 0) {
        struct video_rect icon = minimized_icon(id);
        redraw(&icon);
    }
}

/**
 * @brief Notify a client that its content area may need a new presentation.
 * @param[in] id Visible client window ID.
 */
static void expose_client(unsigned id) {
    struct video_rect body = client_body(&windows[id].area);
    client_event(id - WINDOW_CLIENT,
                 (struct desktop_event){.type = DESKTOP_EXPOSE, .w = body.width, .h = body.height});
}

/**
 * @brief Announce visibility changes to the clients overlapping a stack change.
 * @param[in] area Screen rectangle affected by movement or a changed stack.
 */
static void expose_damage(struct video_rect area) {
    for (unsigned at = 0; at < shown; ++at) {
        unsigned id = stacking[at];
        struct video_rect hit;
        if (id >= WINDOW_CLIENT && intersect(windows[id].area, area, &hit))
            expose_client(id);
    }
}

/**
 * @brief Send focus transitions in loss-then-activation order.
 * @param[in] previous Window that had focus before the stack changed.
 */
static void client_focus(uint8_t previous) {
    uint8_t next = top_window();
    if (previous == next)
        return;
    if (previous >= WINDOW_CLIENT && previous < WINDOW_COUNT) {
        if (capture.mode == CAPTURE_CLIENT && capture.source == previous) {
            client_event(previous - WINDOW_CLIENT, (struct desktop_event){.type = DESKTOP_CANCEL});
            capture.mode = pointer.buttons & VIDEO_BUTTON_LEFT ? CAPTURE_RELEASE : CAPTURE_NONE;
        }
        client_event(previous - WINDOW_CLIENT, (struct desktop_event){.type = DESKTOP_FOCUS});
    }
    if (next >= WINDOW_CLIENT && next < WINDOW_COUNT)
        client_event(next - WINDOW_CLIENT, (struct desktop_event){.type = DESKTOP_FOCUS, .a = 1});
}

/** @brief Open or raise a native window and invalidate its old and new focus. */
static void show_window(uint8_t id) {
    if (id >= WINDOW_CLIENT)
        id = WINDOW_CLIENT + client_modal(id - WINDOW_CLIENT);
    uint8_t previous = top_window();
    struct desktop_window *window = &windows[id];
    struct video_rect damage = window->area;
    uint8_t i = 0;
    if (shown && stacking[shown - 1u] == id)
        return;
    if (window->minimized) {
        struct video_rect icon = minimized_icon(id);
        window->minimized = 0;
        if (selected_icon == id)
            selected_icon = -1;
        redraw(&icon);
    }
    if (id == WINDOW_CLOCK)
        start_clock();
    window->open = 1;
    if (shown) {
        struct video_rect title = windows[stacking[shown - 1u]].area;
        title.height = TITLE_HEIGHT;
        damage = enclosing(damage, title);
    }
    while (i < shown && stacking[i] != id)
        ++i;
    if (i == shown)
        ++shown;
    while (i + 1u < shown) {
        stacking[i] = stacking[i + 1u];
        ++i;
    }
    stacking[shown - 1u] = id;
    client_focus(previous);
    expose_damage(window->area);
    redraw(&damage);
}

/** @brief Remove the focused window from the stack and repaint exposed regions. */
static void hide_window(uint8_t minimize, uint8_t discard) {
    uint8_t id = stacking[shown - 1u];
    struct desktop_window *window = &windows[id];
    if (id >= WINDOW_CLIENT) {
        if (!minimize) {
            client_close(id - WINDOW_CLIENT);
            return;
        }
        if (is_client_modal(id))
            return;
    }
    if (!minimize && id >= WINDOW_DOCUMENT && id < WINDOW_CLIENT &&
        !document_close_window(id - WINDOW_DOCUMENT, discard)) {
        redraw(&window->area);
        return;
    }
    --shown;
    struct video_rect damage = window->area;
    if (id == WINDOW_CLOCK)
        stop_clock();
    if (minimize) {
        struct video_rect icon = minimized_icon(id);
        window->minimized = 1;
        redraw(&icon);
    } else {
        window->open = 0;
        if (id == WINDOW_FIND) {
            file_search_stop(&find.search);
            find.search.state = SEARCH_IDLE;
        }
        if (window->maximized) {
            window->area = window->normal;
            window->maximized = 0;
        }
    }
    if (shown) {
        struct video_rect title = windows[stacking[shown - 1u]].area;
        title.height = TITLE_HEIGHT;
        redraw(&title);
    }
    client_focus(id);
    expose_damage(damage);
    redraw(&damage);
}

/** @brief Smallest supported width and height for each window body. */
static const struct video_rect minimum_size[WINDOW_COUNT] = {
    {.width = 292, .height = 234},
    {.width = 172, .height = 100},
    {.width = 224, .height = 100},
    {.width = 408, .height = 234},
    {.width = 274, .height = 112},
    {.width = 274, .height = 112},
    {.width = 274, .height = 112},
    [WINDOW_CLIENT] = {.width = 180, .height = 96},
    [WINDOW_CLIENT + 1] = {.width = 180, .height = 96},
    [WINDOW_CLIENT + 2] = {.width = 180, .height = 96},
    [WINDOW_CLIENT + 3] = {.width = 180, .height = 96},
};

void desktop_client_open(unsigned slot, const struct desktop_window_spec *spec) {
    unsigned id = WINDOW_CLIENT + slot;
    const struct video_rect *parent = &windows[id - (slot & 1u)].area;
    int16_t stagger = slot / 2u;
    int16_t x = spec->owner ? parent->x + 34 : 84 + stagger * 132;
    int16_t y = spec->owner ? parent->y + 35 : 110 + stagger * 42;
    int16_t w = spec->width > SCREEN_WIDTH - 6 ? SCREEN_WIDTH : spec->width + 6;
    int16_t h = spec->height > SCREEN_HEIGHT - TITLE_HEIGHT - 5 ? SCREEN_HEIGHT
                                                                : spec->height + TITLE_HEIGHT + 5;
    memset(&windows[id], 0, sizeof windows[id]);
    windows[id].area = bound_window((struct video_rect){x, y, w, h}, minimum_size[id]);
    if (popup.kind != MENU_NONE)
        set_menu(MENU_NONE, 0);
    show_window(id);
}

void desktop_client_remove(unsigned slot) {
    uint8_t id = WINDOW_CLIENT + slot, previous = top_window();
    struct desktop_window *window = &windows[id];
    struct video_rect area = window->minimized ? minimized_icon(id) : window->area;
    if (selected_icon == id)
        selected_icon = -1;
    if (placement.mode != PLACEMENT_IDLE && placement.window == id) {
        if (placement.outline.width)
            area = enclosing(area, placement.outline);
        placement.mode = PLACEMENT_IDLE;
        placement.outline.width = 0;
        redraw(&placement_hint);
    }
    for (unsigned i = 0; i < shown; ++i)
        if (stacking[i] == id) {
            --shown;
            while (i < shown) {
                stacking[i] = stacking[i + 1u];
                ++i;
            }
            break;
        }
    window->open = window->minimized = 0;
    if (popup.kind == MENU_RUNNING || (popup.kind == MENU_WINDOW && popup.owner == id))
        set_menu(MENU_NONE, 0);
    client_focus(previous);
    if (shown && previous == id) {
        struct video_rect title = windows[top_window()].area;
        title.height = TITLE_HEIGHT;
        redraw(&title);
    }
    expose_damage(area);
    redraw(&area);
}

void desktop_client_damage(unsigned slot) {
    const struct desktop_window *window = &windows[WINDOW_CLIENT + slot];
    struct video_rect area = client_body(&window->area);
    if (window->open && !window->minimized)
        redraw(&area);
}

/**
 * @brief Move or resize one window and recompose its new and newly exposed areas.
 * @param[in] id Window to position.
 * @param[in] proposed Desired screen bounds before applying size or position limits.
 */
static void place(uint8_t id, struct video_rect proposed) {
    struct video_rect previous = windows[id].area;
    struct video_rect next = bound_window(proposed, minimum_size[id]), overlap;
    if (same_bounds(previous, next))
        return;
    windows[id].area = next;
    expose_damage(enclosing(previous, next));
    if (intersect(previous, next, &overlap)) {
        struct video_rect strips[4];
        outside_bounds(previous, overlap, strips);
        redraw_strips(strips);
    } else {
        redraw(&previous);
    }
    redraw(&next);
}

/** @brief Toggle the work-area bounds while remembering the normal position. */
static void toggle_maximize(uint8_t id) {
    struct desktop_window *window = &windows[id];
    struct video_rect next = window->normal;
    if (!window->maximized) {
        window->normal = window->area;
        next = (struct video_rect){WINDOW_LEFT, WINDOW_TOP, WINDOW_RIGHT - WINDOW_LEFT,
                                   WINDOW_BOTTOM - WINDOW_TOP};
    }
    window->maximized = !window->maximized;
    place(id, next);
}

/** @brief Move or resize a window using a keyboard shortcut. */
static void adjust(uint8_t id, uint8_t key) {
    struct video_rect next = windows[id].area;
    if (windows[id].maximized)
        return;
    switch (key) {
        case 'a':
            next.x -= 12;
            break;
        case 'd':
            next.x += 12;
            break;
        case 'w':
            next.y -= 12;
            break;
        case 's':
            next.y += 12;
            break;
        case 'z':
            next.width -= 12;
            next.height -= 12;
            break;
        case 'x':
            next.width += 12;
            next.height += 12;
            break;
    }
    place(id, next);
}

static void open_file_dialog(enum file_action action);

/**
 * @brief Switch the Files pane between mounted Trash and the current folder.
 * @param[in] enabled Nonzero to show Trash.
 */
static void show_trash(int enabled) {
    desktop_files_show_trash(&files, enabled);
    show_window(WINDOW_FILES);
    redraw(&windows[WINDOW_FILES].area);
}

/** @brief Open or raise the ordinary folder view. */
static void show_files(void) {
    if (files.trash)
        show_trash(0);
    else
        show_window(WINDOW_FILES);
}

/** @brief Raise a document window or repaint its replaced contents. */
static void show_document(unsigned slot) {
    uint8_t id = WINDOW_DOCUMENT + slot;
    if (shown && stacking[shown - 1u] == id)
        redraw(&windows[id].area);
    else
        show_window(id);
}

/** @brief Show an application launch error or the status of an accepted request. */
static void launch_document(const struct document_app *app, const char *path,
                            const struct stat *info) {
    unsigned slot;
    const char *error = document_open_window(app, path, info, desktop_tick, &slot);
    files.message = error ? error : (slot == DESKTOP_DOCUMENT_WINDOWS ? "Opening document." : 0);
    if (error)
        show_window(WINDOW_FILES);
    if (windows[WINDOW_FILES].open)
        redraw(&windows[WINDOW_FILES].area);
    if (slot < DESKTOP_DOCUMENT_WINDOWS)
        show_document(slot);
}

/** @brief Use the installed handler to open or raise the Text Editor shortcut. */
static void open_editor_shortcut(void) {
    struct document_app editor;
    if (document_catalog_find(&editor, "textedit")) {
        launch_document(&editor, 0, 0);
    } else {
        editor_installed = 0;
        redraw(&editor_shortcut);
    }
}

/** @brief Preview the selected file or navigate to its directory. */
static void preview_selection(void) {
    if (desktop_files_open(&files)) {
        preview_row = 0;
        show_window(WINDOW_PREVIEW);
    } else {
        redraw(&windows[WINDOW_FILES].area);
    }
}

/** @brief Open a directory, or dispatch a selected regular file by name. */
static void open_selection(void) {
    if (files.trash) {
        open_file_dialog(FILE_RESTORE);
        return;
    }
    if (files.count && files.path[0] == '/') {
        const char *name = files.entries[files.selected].name;
        int has_suffix = strchr(name, '.') != 0;
        int type = has_suffix ? stat(name, &selected_document_info) : -1;
        if (type < 0 && has_suffix && errno == ENOENT) {
            files.message = "The document is gone.";
            redraw(&windows[WINDOW_FILES].area);
            return;
        }
        if (type == 0 && S_ISREG(selected_document_info.st_mode)) {
            document_catalog_load(&applications, name);
            if (applications.count) {
                unsigned prefix = strlen(files.path);
                unsigned separator = files.path[prefix - 1u] != '/';
                unsigned length = strlen(name);
                if (prefix + separator + length > CUPID16_PATH_MAX) {
                    files.message = "The document path is too long.";
                    redraw(&windows[WINDOW_FILES].area);
                    return;
                }
                memcpy(selected_document, files.path, prefix);
                if (separator)
                    selected_document[prefix++] = '/';
                memcpy(selected_document + prefix, name, length + 1u);
                if (applications.count == 1) {
                    launch_document(&applications.apps[0], selected_document,
                                    &selected_document_info);
                } else {
                    files.message = "Choose an application.";
                    redraw(&windows[WINDOW_FILES].area);
                    set_menu(MENU_OPEN_WITH, WINDOW_FILES);
                }
                return;
            }
        }
    }
    preview_selection();
}

/** @brief Repaint changed row highlights and the scroll controls. */
static void redraw_selection(const struct video_rect *window, uint16_t previous, uint16_t row) {
    struct video_rect bar = file_scroll(window);
    struct video_rect before = file_entry_bounds(window, previous);
    struct video_rect after = file_entry_bounds(window, row);
    struct video_rect damage;
    before.x += window->x;
    before.y += window->y;
    after.x += window->x;
    after.y += window->y;

    damage = enclosing(before, after);
    if ((before.x == after.x && damage.height == before.height * 2) ||
        (before.y == after.y && damage.width == before.width * 2)) {
        redraw(&damage);
    } else {
        redraw(&before);
        redraw(&after);
    }
    bar.x += window->x;
    bar.y += window->y;
    redraw(&bar);
    if (files.trash) {
        struct video_rect footer = {window->x + 8, window->y + window->height - 14,
                                    file_drives_button(window).x - 8, 9};
        redraw(&footer);
    }
}

/** @brief Move the file selection or load the adjacent page. */
static void scroll_files(int16_t distance, int by_page) {
    const struct video_rect *window = &windows[WINDOW_FILES].area;
    uint32_t previous_page = files.page;
    uint16_t previous_row = files.selected;

    int changed =
        by_page ? desktop_files_page(&files, distance) : desktop_files_move(&files, distance);
    if (!changed)
        return;
    if (files.page != previous_page)
        redraw(window);
    else
        redraw_selection(window, previous_row, files.selected);
}

/**
 * @brief Interpret cursor and page keys in the current folder view.
 * @param[in] scan BIOS scan code of the extended key.
 */
static void scroll_files_key(uint8_t scan) {
    int icons = files.view == FILES_ICONS;
    switch (scan) {
        case 0x4b:
        case 0x4d:
            if (icons)
                scroll_files(scan == 0x4b ? -1 : 1, 0);
            break;
        case 0x48:
            scroll_files(icons ? -FILES_ICON_COLUMNS : -1, 0);
            break;
        case 0x50: {
            int16_t step = icons ? FILES_ICON_COLUMNS : 1;
            uint16_t next = files.selected + step;
            if (icons && files.count && !files.more && next >= files.count &&
                next / FILES_ICON_COLUMNS == (files.count - 1u) / FILES_ICON_COLUMNS)
                step = files.count - 1u - files.selected;
            if (step)
                scroll_files(step, 0);
            break;
        }
        case 0x49:
        case 0x51:
            scroll_files(scan == 0x49 ? -1 : 1, 1);
            break;
    }
}

/** @brief Open the parent folder and refresh the view. */
static void open_parent(void) {
    desktop_files_parent(&files);
    redraw(&windows[WINDOW_FILES].area);
}

/** @brief Open or raise Find Files and focus the query editor. */
static void open_search(void) {
    if (!windows[WINDOW_FIND].open) {
        find.text[0] = 0;
        find.search.count = 0;
        find.notice = 0;
    }
    desktop_text_begin(&find.field, find.text, sizeof find.text, 1);
    find.editing = 1;
    if (shown && stacking[shown - 1u] == WINDOW_FIND)
        redraw(&windows[WINDOW_FIND].area);
    else
        show_window(WINDOW_FIND);
}

/**
 * @brief Change search state in response to a keyboard or pointer command.
 * @param[in] control Requested operation.
 */
static void search_command(enum find_control control) {
    struct file_search *search = &find.search;
    if (!find_enabled(control))
        return;
    find.notice = 0;
    switch (control) {
        case FIND_HERE:
        case FIND_DISK:
            if (strchr(find.text, '/')) {
                find.notice = "Enter a name without a folder path.";
                break;
            }
            file_search_begin(search, control == FIND_DISK ? "/" : files.path, find.text);
            find.editing = 0;
            find.field.selected = 0;
            break;
        case FIND_PREV:
        case FIND_NEXT:
            file_search_page(search, control == FIND_NEXT ? 1 : -1);
            find.editing = 0;
            find.field.selected = 0;
            break;
        case FIND_STOP:
            file_search_stop(search);
            break;
        case FIND_SHOW: {
            const struct file_match *match = &search->rows[search->selected];
            struct stat info;
            if (lstat(match->path, &info) < 0 || info.st_ino != match->inode ||
                info.st_dev != match->device || (info.st_mode & S_IFMT) != match->type) {
                find.notice = "This entry changed. Search again.";
            } else if (desktop_files_reveal(&files, match->path, match->leaf)) {
                show_window(WINDOW_FILES);
                return;
            } else {
                find.notice = "Cannot open the containing folder.";
            }
            break;
        }
        default:
            return;
    }
    redraw(&windows[WINDOW_FIND].area);
}

/**
 * @brief Route a key to Find Files before desktop shortcuts.
 * @param[in] key Character and BIOS scan code.
 * @return Nonzero if the window handled the key.
 */
static int search_key(const struct video_key *key) {
    struct file_search *search = &find.search;
    if (key->character == 27) {
        if (search->state == SEARCH_RUNNING)
            search_command(FIND_STOP);
        else
            hide_window(0, 0);
    } else if (key->character == '\r') {
        search_command(find.editing ? FIND_HERE : FIND_SHOW);
    } else if (key->character == 4) {
        search_command(FIND_DISK);
    } else if (key->character == '\t') {
        find.editing = !find.editing;
        find.field.selected = 0;
        redraw(&windows[WINDOW_FIND].area);
    } else if (!key->character && (key->scan == 0x49 || key->scan == 0x51)) {
        search_command(key->scan == 0x49 ? FIND_PREV : FIND_NEXT);
    } else if (!key->character && (key->scan == 0x48 || key->scan == 0x50)) {
        if (search->count) {
            if (key->scan == 0x48 && search->selected)
                --search->selected;
            if (key->scan == 0x50 && search->selected + 1u < search->count)
                ++search->selected;
            find.editing = 0;
            find.field.selected = 0;
            redraw(&windows[WINDOW_FIND].area);
        }
    } else if (find.editing &&
               (key->character == '\b' || (key->character >= ' ' && key->character < 127) ||
                (!key->character && key->scan && strchr("\x47\x4b\x4d\x4f\x53", key->scan)))) {
        enum desktop_text_change change = desktop_text_edit(&find.field, key);
        if (change != TEXT_UNCHANGED) {
            struct video_rect damage = windows[WINDOW_FIND].area;
            if (!find.notice) {
                damage.y += 27;
                damage.height = 46;
            }
            find.notice = 0;
            redraw(&damage);
        }
    } else {
        return 0;
    }
    return 1;
}

/** @brief Route navigation to the file browser or the preview with focus. */
static void navigate(uint8_t id, const struct video_key *key) {
    if (id == WINDOW_FILES) {
        if (key->character == ' ' && files.count) {
            desktop_files_toggle_mark(&files, files.selected);
            redraw(&windows[WINDOW_FILES].area);
        } else if (key->character == '\b')
            open_parent();
        else if (key->character == '\r')
            open_selection();
        else if (!key->character)
            scroll_files_key(key->scan);
        return;
    } else if (id == WINDOW_PREVIEW && !key->character &&
               (key->scan == 0x48 || key->scan == 0x50)) {
        uint16_t start = 0, row = 0;
        uint16_t columns = (windows[id].area.width - 24) / FONT_CELL;
        if (key->scan == 0x48) {
            if (!preview_row)
                return;
            --preview_row;
        } else {
            for (; row <= preview_row && start < files.preview_length; ++row)
                start = next_row(row_end(start, columns));
            if (start == files.preview_length)
                return;
            ++preview_row;
        }
    } else if (id == WINDOW_CLOCK && key->character == 'r') {
        refresh_clock();
        return;
    } else {
        return;
    }
    redraw(&windows[id].area);
}

/** @brief Return the visual extent of the active popup, including its parent menu. */
static struct video_rect menu_extent(void) {
    if (popup.kind == MENU_RUNNING || popup.kind == MENU_APPLICATIONS)
        return enclosing(launcher_rows(), popup.area);
    if (popup.kind == MENU_FILE_SORT)
        return enclosing(file_display_rows(), popup.area);
    return popup.area;
}

/** @brief Switch popup focus and repaint the rows that changed. */
static void set_menu(enum menu_kind kind, uint8_t owner) {
    struct video_rect previous = menu_extent();
    enum menu_kind from = popup.kind;
    popup = (struct desktop_menu){.kind = kind, .owner = owner};
    if (kind == MENU_LAUNCHER) {
        document_catalog_load(&applications, 0);
        popup.count = LAUNCH_COUNT;
        popup.area = launcher_rows();
        if (from == MENU_APPLICATIONS && applications.count)
            popup.selected = LAUNCH_APPLICATIONS;
        else if (!menu_enabled(kind, LAUNCH_RUNNING))
            popup.selected = LAUNCH_FILES;
    } else if (kind == MENU_WINDOW) {
        struct video_rect area = windows[owner].area;
        popup.count = WIN_ACTION_COUNT;
        popup.area.width = LAUNCH_WIDTH;
        popup.area.height = WIN_ACTION_COUNT * LAUNCH_ROW + 2;
        popup.area.x = clamp(area.x + CAPTION_INSET, 0, SCREEN_WIDTH - popup.area.width);
        popup.area.y = clamp(area.y + TITLE_HEIGHT, 0, SCREEN_HEIGHT - popup.area.height);
        popup.selected = windows[owner].maximized ? WIN_RESTORE : WIN_MINIMIZE;
        if (!menu_enabled(kind, popup.selected))
            popup.selected = WIN_CLOSE;
    } else if (kind == MENU_RUNNING) {
        for (uint8_t id = 0; id < WINDOW_COUNT; ++id)
            if (windows[id].open)
                popup.running[popup.count++] = id;
        popup.area = (struct video_rect){LAUNCH_X + LAUNCH_WIDTH - 1, LAUNCH_Y + LAUNCH_TITLE,
                                         LAUNCH_WIDTH, popup.count * LAUNCH_ROW + 2};
    } else if (kind == MENU_APPLICATIONS || kind == MENU_OPEN_WITH) {
        const struct video_rect *window = &windows[WINDOW_FILES].area;
        popup.count = applications.count;
        int16_t height = popup.count * LAUNCH_ROW + 2;
        popup.area = (struct video_rect){
            kind == MENU_APPLICATIONS
                ? LAUNCH_X + LAUNCH_WIDTH - 1
                : clamp(window->x + 16, 0, SCREEN_WIDTH - APPLICATION_MENU_WIDTH),
            kind == MENU_APPLICATIONS ? LAUNCH_Y + LAUNCH_TITLE + LAUNCH_APPLICATIONS * LAUNCH_ROW
                                      : clamp(window->y + 68, 0, SCREEN_HEIGHT - height),
            APPLICATION_MENU_WIDTH, height};
    } else if (kind == MENU_FILE_ACTIONS) {
        const struct video_rect *window = &windows[WINDOW_FILES].area;
        struct video_rect button = file_action_button(window);
        popup.count = files.trash ? TRASH_MENU_ROWS : FILE_MENU_ROWS;
        if (files.trash && !files.count)
            popup.selected = TRASH_BACK;
        int16_t height = popup.count * LAUNCH_ROW + 2;
        popup.area = (struct video_rect){
            clamp(window->x + button.x, 0, SCREEN_WIDTH - LAUNCH_WIDTH),
            clamp(window->y + button.y + button.height, 0, SCREEN_HEIGHT - height), LAUNCH_WIDTH,
            height};
    } else if (kind == MENU_FILE_DISPLAY) {
        popup.count = DISPLAY_ROWS;
        popup.selected = from == MENU_FILE_SORT ? DISPLAY_SORT : files.view;
        popup.area = file_display_rows();
    } else if (kind == MENU_FILE_SORT) {
        struct video_rect parent = file_display_rows();
        int16_t x = parent.x + parent.width - 1;
        if (x + FILES_SORT_WIDTH > SCREEN_WIDTH)
            x = parent.x - FILES_SORT_WIDTH + 1;
        popup.count = FILE_ORDER_COUNT;
        popup.selected = files.order;
        popup.area = (struct video_rect){x, parent.y + DISPLAY_SORT * LAUNCH_ROW, FILES_SORT_WIDTH,
                                         FILE_ORDER_COUNT * LAUNCH_ROW + 2};
    } else if (kind == MENU_FILE_DRIVES) {
        const struct video_rect *window = &windows[WINDOW_FILES].area;
        unsigned after = 0;
        while (popup.count < CUPID16_MOUNT_LIMIT &&
               get_mount(after, &overlay.drives[popup.count]) == 1)
            after = overlay.drives[popup.count++].device;
        if (popup.count && menu_enabled(kind, 0)) {
            int16_t height = popup.count * LAUNCH_ROW + 2;
            popup.area =
                (struct video_rect){window->x + 8, window->y + window->height - 20 - height,
                                    window->width - 16, height};
        } else {
            popup.kind = MENU_NONE;
            files.message = "Cannot list mounted drives.";
            redraw(window);
        }
    }
    if (popup.area.width && previous.width) {
        struct video_rect damage = enclosing(previous, menu_extent());
        redraw(&damage);
    } else if (popup.area.width) {
        struct video_rect damage = menu_extent();
        redraw(&damage);
    } else if (previous.width) {
        redraw(&previous);
    }
    if (from == MENU_OPEN_WITH && kind == MENU_NONE) {
        files.message = 0;
        redraw(&windows[WINDOW_FILES].area);
    }
}

/**
 * @brief Center a file command on its owner and give its dialog input focus.
 *
 * @param[in] action File menu command.
 */
static void open_file_dialog(enum file_action action) {
    if (files.trash ? (!files.count || (action != FILE_RESTORE && action != FILE_EMPTY_TRASH))
                    : (action >= FILE_RESTORE || !menu_enabled(MENU_FILE_ACTIONS, action)))
        return;
    const struct video_rect *owner = &windows[WINDOW_FILES].area;
    int16_t height = action == FILE_PROPERTIES ? PROPERTIES_HEIGHT : FILE_DIALOG_HEIGHT;
    int16_t x = owner->x + (owner->width - FILE_DIALOG_WIDTH) / 2;
    int16_t y = owner->y + (owner->height - height) / 2;
    set_menu(MENU_NONE, 0);
    file_dialog_begin(&overlay.dialog, &files, action);
    dialog_area = (struct video_rect){clamp(x, WINDOW_LEFT, WINDOW_RIGHT - FILE_DIALOG_WIDTH),
                                      clamp(y, WINDOW_TOP, WINDOW_BOTTOM - height),
                                      FILE_DIALOG_WIDTH, height};
    redraw(&dialog_area);
}

/** @brief Consume queued keys until Escape is found or the queue empties. */
static int transfer_canceled(void) {
    struct video_key key;
    while (video_poll_key(&key) == 1)
        if (key.character == 27)
            return 1;
    return 0;
}

/**
 * @brief Repaint the open dialog or expose its owner after dismissal.
 *
 * @param[in] result Effect of the last keyboard or pointer event.
 */
static void update_file_dialog(enum dialog_result result) {
    struct video_rect area = dialog_area;
    if (result == DIALOG_RUN) {
        if (overlay.dialog.action == FILE_COPY)
            overlay.dialog.message = "Copying. Press Esc to cancel.";
        else if (overlay.dialog.action == FILE_RESTORE)
            overlay.dialog.message = "Restoring.";
        else
            overlay.dialog.message =
                overlay.dialog.action == FILE_DELETE || overlay.dialog.action == FILE_EMPTY_TRASH
                    ? "Deleting. Press Esc to stop."
                    : "Moving. Press Esc to stop.";
        redraw(&area);
        result = file_dialog_run(&overlay.dialog, &files, transfer_canceled);
    }
    if (result == DIALOG_IDLE)
        return;
    if (result != DIALOG_REPAINT && result != DIALOG_PARTIAL)
        dialog_area.width = 0;
    if (result == DIALOG_REFRESH || result == DIALOG_PARTIAL)
        area = enclosing(area, windows[WINDOW_FILES].area);
    redraw(&area);
}

/** @brief Return to the shell after resolving any edited documents. */
static void request_exit(void) {
    unsigned slot = document_dirty_window();
    if (slot < DESKTOP_DOCUMENT_WINDOWS) {
        document_close_window(slot, 0);
        show_document(slot);
    } else {
        exit_requested = 1;
    }
}

/** @brief Give Clip Book the display and redraw this session when it closes. */
static void run_clipbook(void) {
    unsigned active = clients_active();
    if (document_waiting() || active == DESKTOP_CLIENTS) {
        files.message = active == DESKTOP_CLIENTS ? "Close an application to open Clip Book."
                                                  : "Wait for the document operation to finish.";
        show_window(WINDOW_FILES);
        redraw(&windows[WINDOW_FILES].area);
        return;
    }
    document_limit_helpers(DESKTOP_CLIENTS - 1u - active);
    if (video_mode(VIDEO_RESTORE) < 0) {
        failed = 1;
        return;
    }
    pid_t child = fork();
    if (!child) {
        char *const args[] = {"clipbook", 0};
        execve("/bin/clipbook", args, 0);
        _exit(1);
    }
    int state;
    int open_failed = child < 0 || waitpid(child, &state, 0) != child || state;
    if (video_mode(VIDEO_PLANAR) < 0) {
        failed = 1;
        return;
    }
    if (open_failed) {
        files.message = "Could not open Clip Book.";
        show_window(WINDOW_FILES);
    }
    redraw(0);
}

/**
 * @brief Check a registration and start its window connection.
 * @param[in] app Windowed application selected from the launcher.
 */
static void launch_client(const struct document_app *app) {
    unsigned active = clients_active();
    char path[CUPID16_PATH_MAX + 1u];
    if (!document_waiting() && active < DESKTOP_CLIENTS && document_app_path(app, path)) {
        document_limit_helpers(DESKTOP_CLIENTS - 1u - active);
        if (clients_start(path, desktop_tick))
            return;
    }
    files.message = "Cannot start this windowed application.";
    show_window(WINDOW_FILES);
    redraw(&windows[WINDOW_FILES].area);
}

/**
 * @brief Run the selected menu command.
 * @param[in] kind Menu that owns the row.
 * @param[in] row Zero-based command index.
 */
static void choose_menu(enum menu_kind kind, unsigned row) {
    if (!menu_enabled(kind, row))
        return;
    if (kind == MENU_RUNNING) {
        uint8_t window = popup.running[row];
        set_menu(MENU_NONE, 0);
        show_window(window);
    } else if (kind == MENU_APPLICATIONS || kind == MENU_OPEN_WITH) {
        set_menu(MENU_NONE, 0);
        if (applications.apps[row].policy == DOCUMENT_WINDOWED_APP)
            launch_client(&applications.apps[row]);
        else
            launch_document(&applications.apps[row], kind == MENU_OPEN_WITH ? selected_document : 0,
                            kind == MENU_OPEN_WITH ? &selected_document_info : 0);
    } else if (kind == MENU_LAUNCHER) {
        if (row == LAUNCH_RUNNING || row == LAUNCH_APPLICATIONS) {
            set_menu(row == LAUNCH_RUNNING ? MENU_RUNNING : MENU_APPLICATIONS, 0);
            return;
        }
        set_menu(MENU_NONE, 0);
        if (row == LAUNCH_EXIT)
            request_exit();
        else if (row == LAUNCH_CLIPBOOK)
            run_clipbook();
        else if (row == LAUNCH_FILES)
            show_files();
        else
            show_window(WINDOW_CLOCK);
    } else if (kind == MENU_WINDOW) {
        uint8_t window = popup.owner;
        set_menu(MENU_NONE, 0);
        if (row == WIN_RESTORE || row == WIN_MAXIMIZE)
            toggle_maximize(window);
        else if (row == WIN_MOVE || row == WIN_SIZE) {
            placement.mode = row == WIN_MOVE ? KEY_MOVE : KEY_SIZE;
            placement.window = window;
            placement.edges = 0;
            placement.step = 10;
            redraw(&placement_hint);
        } else
            hide_window(row == WIN_MINIMIZE, 0);
    } else if (kind == MENU_FILE_ACTIONS) {
        if (files.trash && row != TRASH_BACK) {
            open_file_dialog(row == TRASH_RESTORE ? FILE_RESTORE : FILE_EMPTY_TRASH);
        } else if ((files.trash && row == TRASH_BACK) || (!files.trash && row == FILE_SHOW_TRASH)) {
            set_menu(MENU_NONE, 0);
            show_trash(!files.trash);
        } else if (row == FILE_FIND) {
            set_menu(MENU_NONE, 0);
            open_search();
        } else {
            open_file_dialog(row);
        }
    } else if (kind == MENU_FILE_DISPLAY) {
        if (row == DISPLAY_SORT) {
            set_menu(MENU_FILE_SORT, WINDOW_FILES);
            return;
        }
        set_menu(MENU_NONE, 0);
        if (row != files.view) {
            desktop_files_set_view(&files, row);
            redraw(&windows[WINDOW_FILES].area);
        }
    } else if (kind == MENU_FILE_SORT) {
        set_menu(MENU_NONE, 0);
        if (row != files.order) {
            desktop_files_set_order(&files, row);
            redraw(&windows[WINDOW_FILES].area);
        }
    } else if (kind == MENU_FILE_DRIVES) {
        const struct mount_info *chosen = &overlay.drives[row];
        struct mount_info current;
        set_menu(MENU_NONE, 0);
        if (get_mount(chosen->device - 1u, &current) != 1 || current.device != chosen->device ||
            (current.flags & MOUNT_UNAVAILABLE) || strcmp(current.source, chosen->source) ||
            strcmp(current.target, chosen->target) || !desktop_files_go_to(&files, current.target))
            files.message = "Cannot open this drive.";
        redraw(&windows[WINDOW_FILES].area);
    }
}

/** @brief Move menu selection, skipping commands that are unavailable. */
static void menu_key(const struct video_key *key) {
    int previous = !key->character && key->scan == 0x48;
    int next = !key->character && key->scan == 0x50;
    int right = !key->character && key->scan == 0x4d;
    int left = !key->character && key->scan == 0x4b;
    enum menu_kind parent = MENU_NONE;
    if (popup.kind == MENU_RUNNING || popup.kind == MENU_APPLICATIONS)
        parent = MENU_LAUNCHER;
    else if (popup.kind == MENU_FILE_SORT)
        parent = MENU_FILE_DISPLAY;
    if (key->character == '\r' ||
        (right && ((popup.kind == MENU_LAUNCHER &&
                    (popup.selected == LAUNCH_RUNNING || popup.selected == LAUNCH_APPLICATIONS)) ||
                   (popup.kind == MENU_FILE_DISPLAY && popup.selected == DISPLAY_SORT)))) {
        choose_menu(popup.kind, popup.selected);
    } else if (key->character == 27 || (parent != MENU_NONE && left)) {
        set_menu(parent, popup.owner);
    } else if (!key->character &&
               (key->scan == 0x44 || key->scan == 0x40 ||
                ((popup.kind == MENU_FILE_DISPLAY || popup.kind == MENU_FILE_SORT) &&
                 key->scan == 0x41) ||
                (popup.kind == MENU_FILE_ACTIONS && key->scan == 0x42))) {
        set_menu(MENU_NONE, 0);
    } else if (previous || next) {
        do {
            popup.selected = (popup.selected + (previous ? popup.count - 1u : 1u)) % popup.count;
        } while (!menu_enabled(popup.kind, popup.selected));
        redraw(&popup.area);
    }
}

/**
 * @brief Route a captured keystroke without changing windows or opening menus.
 * @param[in] key BIOS key with a zero character for navigation.
 */
static void placement_key(const struct video_key *key);
/** @brief Cancel pointer capture and restore the normal cursor and source selection. */
static void cancel_capture(void);

/** @brief Raise the next window that can take keyboard focus. */
static void cycle_windows(void) {
    for (unsigned at = 0; at + 1u < shown; ++at) {
        uint8_t id = stacking[at];
        if (id < WINDOW_CLIENT ||
            client_modal(id - WINDOW_CLIENT) == (unsigned)(id - WINDOW_CLIENT)) {
            show_window(id);
            break;
        }
    }
}

/**
 * @brief Route a key to the active operation, menu, or focused window.
 * @param[in] key BIOS character and scan code.
 */
static void dispatch(const struct video_key *key) {
    pointer.click_ready = 0;
    if (capture.mode != CAPTURE_NONE) {
        if (key->character == 27)
            cancel_capture();
        return;
    }
    if (placement.mode != PLACEMENT_IDLE) {
        placement_key(key);
        return;
    }
    if (dialog_area.width) {
        update_file_dialog(file_dialog_key(&overlay.dialog, &files, key));
        return;
    }
    if (selected_icon >= 0 && key->character == '\r') {
        show_window(selected_icon);
        return;
    }
    select_icon(-1);
    if (popup.kind != MENU_NONE) {
        menu_key(key);
    } else if (key->character == 6 && !files.trash) {
        open_search();
    } else if (shown && stacking[shown - 1u] == WINDOW_FIND && search_key(key)) {
        return;
    } else if (key->character == 27 && (!shown || top_window() < WINDOW_CLIENT)) {
        if (files.marked_count && shown && stacking[shown - 1u] == WINDOW_FILES) {
            files.marked_count = 0;
            files.message = 0;
            redraw(&windows[WINDOW_FILES].area);
        } else {
            request_exit();
        }
    } else if (!key->character && key->scan == 0x44) {
        set_menu(MENU_LAUNCHER, 0);
    } else if (!key->character && key->scan == 0x3b) {
        show_files();
    } else if (!key->character && key->scan == 0x3c) {
        show_window(WINDOW_CLOCK);
    } else if (shown) {
        uint8_t top = stacking[shown - 1u];
        if (key->character == 7 && top == WINDOW_FILES) {
            set_menu(MENU_FILE_DRIVES, top);
        } else if (key->character == 20 && top == WINDOW_FILES) {
            show_trash(!files.trash);
        } else if (key->character == 16 && top == WINDOW_FILES && !files.trash) {
            preview_selection();
        } else if (top == WINDOW_FILES && (key->character == 3 || key->character == 24)) {
            files.message = files_clipboard_copy(&files, key->character == 24 ? CLIPBOARD_MOVE
                                                                              : CLIPBOARD_COPY);
            redraw(&windows[WINDOW_FILES].area);
        } else if (top == WINDOW_FILES && key->character == 22) {
            files.message = "Pasting. Press Esc to cancel.";
            redraw(&windows[WINDOW_FILES].area);
            files.message = files_clipboard_paste(&files, transfer_canceled);
            redraw(&windows[WINDOW_FILES].area);
        } else if ((key->character == '\t' && top < WINDOW_CLIENT) ||
                   (!key->character && key->scan == 0x94)) {
            cycle_windows();
        } else if (key->character == 23 && top >= WINDOW_DOCUMENT) {
            hide_window(0, 1);
        } else if (!key->character && (key->scan == 0x3d || key->scan == 0x3e)) {
            hide_window(key->scan == 0x3e, 0);
        } else if (!key->character && key->scan == 0x3f) {
            toggle_maximize(top);
        } else if (!key->character && key->scan == 0x40) {
            set_menu(MENU_WINDOW, top);
        } else if (!key->character && key->scan == 0x41 && top == WINDOW_FILES) {
            set_menu(MENU_FILE_DISPLAY, top);
        } else if (!key->character && key->scan == 0x42 && top == WINDOW_FILES) {
            set_menu(MENU_FILE_ACTIONS, top);
        } else if (!key->character && key->scan == 0x52 && top == WINDOW_FILES) {
            open_file_dialog(FILE_CREATE_FOLDER);
        } else if (!key->character && key->scan == 0x43 && top == WINDOW_FILES && files.count) {
            open_file_dialog(FILE_RENAME);
        } else if (!key->character && key->scan == 0x53 && top == WINDOW_FILES && !files.trash) {
            open_file_dialog(FILE_DELETE);
        } else if (top >= WINDOW_CLIENT) {
            client_event(
                top - WINDOW_CLIENT,
                (struct desktop_event){.type = DESKTOP_KEY, .a = key->character, .b = key->scan});
        } else if (top >= WINDOW_DOCUMENT) {
            const struct video_rect *area = &windows[top].area;
            if (document_window_key(top - WINDOW_DOCUMENT, key, document_columns(area),
                                    document_rows(area), desktop_tick))
                redraw(area);
        } else if (key->character && strchr("wasdzx", key->character)) {
            adjust(top, key->character);
        } else {
            navigate(top, key);
        }
    }
}

/** @brief Check whether the pointer hot spot lies inside a rectangle. */
static int pointer_inside(const struct video_rect *rect) {
    return pointer.x >= rect->x && pointer.x < rect->x + rect->width && pointer.y >= rect->y &&
           pointer.y < rect->y + rect->height;
}

/** @brief Find the frontmost window containing the cursor's hot spot. */
static int16_t window_at_pointer(void) {
    uint8_t i = shown;
    while (i) {
        uint8_t id = stacking[--i];
        if (pointer_inside(&windows[id].area))
            return id;
    }
    return -1;
}

/** @brief Return the popup row under the pointer, or -1 outside its rows. */
static int16_t menu_row(const struct video_rect *area, uint8_t count) {
    int16_t row;
    if (!pointer_inside(area))
        return -1;
    row = (pointer.y - area->y) / LAUNCH_ROW;
    return row < count ? row : -1;
}

/**
 * @brief Match two nearby primary presses on the same target.
 * @param[in] tick BIOS tick at the current press, modulo 65536.
 * @param[in] target File row, minimized icon or window title.
 * @return Nonzero on the second press of a matching pair.
 */
static int double_press(uint16_t tick, uint16_t target) {
    enum { CLICK_TICKS = 9, CLICK_DISTANCE = 4 };

    int dx = pointer.x - pointer.click_x, dy = pointer.y - pointer.click_y;
    if (pointer.click_ready && target == pointer.click_target &&
        (uint16_t)(tick - pointer.click_tick) < CLICK_TICKS && dx >= -CLICK_DISTANCE &&
        dx <= CLICK_DISTANCE && dy >= -CLICK_DISTANCE && dy <= CLICK_DISTANCE) {
        pointer.click_ready = 0;
        return 1;
    }
    pointer.click_ready = 1;
    pointer.click_target = target;
    pointer.click_x = pointer.x;
    pointer.click_y = pointer.y;
    pointer.click_tick = tick;
    return 0;
}

/**
 * @brief Capture a window at the current pointer position.
 * @param[in] id Window receiving the drag.
 * @param[in] edges Resize edges, or zero to move the window.
 */
static void capture_window(uint8_t id, uint8_t edges) {
    placement.mode = POINTER_DRAG;
    placement.window = id;
    placement.edges = edges;
    pointer.grab_x = pointer.x;
    pointer.grab_y = pointer.y;
}

/** @brief Return the border edges touched by a press in a normal window. */
static uint8_t resize_edges(struct video_rect area, int16_t x, int16_t y) {
    uint8_t edges = 0;
    if (x < RESIZE_BORDER)
        edges |= EDGE_LEFT;
    else if (x >= area.width - RESIZE_BORDER)
        edges |= EDGE_RIGHT;
    if (y < RESIZE_BORDER)
        edges |= EDGE_TOP;
    else if (y >= area.height - RESIZE_BORDER)
        edges |= EDGE_BOTTOM;
    return edges;
}

/**
 * @brief Route a frame press to a caption button, title or resize border.
 * @param[in] id Window under the pointer.
 * @param[in] x Horizontal offset from the window origin.
 * @param[in] y Vertical offset from the window origin.
 * @param[in] edges Resize edges touched by this press.
 * @param[in] tick BIOS tick used to pair title presses.
 */
static void click_frame(uint8_t id, int16_t x, int16_t y, uint8_t edges, uint16_t tick) {
    struct desktop_window *window = &windows[id];
    if (edges) {
        pointer.click_ready = 0;
        capture_window(id, edges);
        return;
    }
    if (y >= CAPTION_BUTTON_Y && y < CAPTION_BUTTON_Y + CAPTION_BUTTON_HEIGHT) {
        for (enum caption_button button = CAPTION_MENU; button < CAPTION_COUNT; ++button) {
            int16_t left = caption_x(window->area.width, button);
            if (x >= left && x < left + CAPTION_BUTTON_WIDTH) {
                pointer.click_ready = 0;
                if (button == CAPTION_MENU)
                    set_menu(MENU_WINDOW, id);
                else if (button == CAPTION_MINIMIZE)
                    hide_window(1, 0);
                else
                    toggle_maximize(id);
                return;
            }
        }
    }
    if (double_press(tick, TITLE_TARGET + id))
        toggle_maximize(id);
    else if (!window->maximized)
        capture_window(id, 0);
}

/**
 * @brief Repaint the four edges exposed by removing an outline.
 * @param[in] outline Previously drawn frame in screen coordinates.
 */
static void erase_outline(struct video_rect outline) {
    struct video_rect strips[4];
    outline_strips(outline, strips);
    redraw_strips(strips);
}

/**
 * @brief Update the outline while leaving the window at its committed position.
 * @param[in] next Proposed screen bounds.
 */
static void preview_bounds(struct video_rect next) {
    struct video_rect previous = placement.outline;
    struct graphics_canvas canvas;

    if (same_bounds(next, windows[placement.window].area))
        next = (struct video_rect){0};
    if (same_bounds(next, previous))
        return;

    placement.outline = next;
    if (previous.width)
        erase_outline(previous);
    if (next.width) {
        if (graphics_init(&canvas, VIDEO_PLANAR) < 0)
            failed = 1;
        else {
            paint_drag_outline(&canvas);
            paint_cursor(&canvas);
        }
    }
}

/**
 * @brief Release placement and repaint the window at the chosen bounds.
 * @param[in] next Final rectangle, or the window's original bounds to cancel.
 */
static void finish_placement(struct video_rect next) {
    struct video_rect outline = placement.outline;
    enum placement_mode mode = placement.mode;
    placement.mode = PLACEMENT_IDLE;
    placement.outline = (struct video_rect){0};
    if (outline.width && !same_bounds(outline, next))
        erase_outline(outline);
    place(placement.window, next);
    if (mode != POINTER_DRAG)
        redraw(&placement_hint);
}

static void placement_key(const struct video_key *key) {
    struct video_rect original = windows[placement.window].area;
    struct video_rect current = placement.outline.width ? placement.outline : original;
    if (key->character == 27)
        finish_placement(original);
    else if (placement.mode != POINTER_DRAG) {
        if (key->character == '\r')
            finish_placement(current);
        else if (key->character == ' ') {
            placement.step = placement.step == 1 ? 10 : 1;
            redraw(&placement_hint);
        } else if (!key->character)
            preview_bounds(window_key_step(current, minimum_size[placement.window],
                                           &placement.edges, placement.mode == KEY_SIZE,
                                           placement.step, key->scan));
    }
}

/** @brief Apply a primary-button press to an open popup. */
static void click_menu(void) {
    int16_t row = menu_row(&popup.area, popup.count);
    if (row >= 0) {
        choose_menu(popup.kind, row);
        return;
    }
    if (popup.kind == MENU_RUNNING || popup.kind == MENU_APPLICATIONS) {
        struct video_rect parent = launcher_rows();
        row = menu_row(&parent, LAUNCH_COUNT);
        if (row >= 0) {
            int16_t open = popup.kind == MENU_RUNNING ? LAUNCH_RUNNING : LAUNCH_APPLICATIONS;
            if (row == open)
                set_menu(MENU_LAUNCHER, 0);
            else
                choose_menu(MENU_LAUNCHER, row);
            return;
        }
    } else if (popup.kind == MENU_FILE_SORT) {
        struct video_rect parent = file_display_rows();
        row = menu_row(&parent, DISPLAY_ROWS);
        if (row >= 0) {
            if (row == DISPLAY_SORT)
                set_menu(MENU_FILE_DISPLAY, WINDOW_FILES);
            else
                choose_menu(MENU_FILE_DISPLAY, row);
            return;
        }
    }
    set_menu(MENU_NONE, 0);
}

/** @brief Handle clicks in the folder toolbar or scrollbar. */
static int click_file_controls(const struct video_rect *area, int16_t x, int16_t y) {
    struct video_rect bar = file_scroll(area);
    struct video_rect display = file_display_button(area);
    struct video_rect actions = file_action_button(area);
    struct video_rect mounted = file_drives_button(area);
    if (x >= FILES_UP_X && x < FILES_UP_X + FILES_UP_WIDTH && y >= FILES_UP_Y &&
        y < FILES_UP_Y + FILES_UP_HEIGHT) {
        open_parent();
        return 1;
    }
    if (x >= display.x && x < display.x + display.width && y >= display.y &&
        y < display.y + display.height) {
        set_menu(MENU_FILE_DISPLAY, WINDOW_FILES);
        return 1;
    }
    if (x >= actions.x && x < actions.x + actions.width && y >= actions.y &&
        y < actions.y + actions.height) {
        set_menu(MENU_FILE_ACTIONS, WINDOW_FILES);
        return 1;
    }
    if (x >= mounted.x && x < mounted.x + mounted.width && y >= mounted.y &&
        y < mounted.y + mounted.height) {
        set_menu(MENU_FILE_DRIVES, WINDOW_FILES);
        return 1;
    }
    if (x < bar.x || x >= bar.x + bar.width || y < bar.y || y >= bar.y + bar.height)
        return 0;
    if (y < bar.y + FILES_SCROLL_BUTTON)
        scroll_files(-1, 0);
    else if (y >= bar.y + bar.height - FILES_SCROLL_BUTTON)
        scroll_files(1, 0);
    else {
        int16_t thumb = scroll_thumb(bar);
        if (y < thumb)
            scroll_files(-1, 1);
        else if (y >= thumb + FILES_SCROLL_THUMB)
            scroll_files(1, 1);
    }
    return 1;
}

/**
 * @brief Locate the entry under the desktop pointer.
 * @param[in] area Screen bounds of the Files window.
 * @return Row index, or the number of visible entries if the pointer misses them.
 */
static uint16_t file_row_at_pointer(const struct video_rect *area) {
    for (uint16_t row = 0; row < files.count; ++row) {
        struct video_rect cell = file_entry_bounds(area, row);
        cell.x += area->x;
        cell.y += area->y;
        if (pointer_inside(&cell))
            return row;
    }
    return files.count;
}

/** @brief One target compatible with the currently captured file. */
enum drop_site { DROP_NONE, DROP_DIRECTORY, DROP_APPLICATION };

/**
 * @brief Find the accepting site under the pointer using the captured source's file format.
 * @param[out] index Destination file row or document registration index.
 * @return Directory, application or no accepting site.
 */
static enum drop_site drop_site(unsigned *index) {
    int16_t id = window_at_pointer();
    static const struct clipboard_acceptance accept = {CLIPBOARD_FILES, CLIPBOARD_COPY};
    if (id == WINDOW_FILES) {
        unsigned row = file_row_at_pointer(&windows[id].area);
        if (row < files.count && row != capture.source && S_ISDIR(files.entries[row].mode)) {
            *index = row;
            return DROP_DIRECTORY;
        }
    } else if (id >= WINDOW_DOCUMENT && id < WINDOW_CLIENT && !document_waiting() &&
               clipboard_negotiate(CLIPBOARD_FILES, CLIPBOARD_COPY, &accept, 1)) {
        const struct document_view *view = document_window(id - WINDOW_DOCUMENT);
        if (!view->dirty) {
            for (unsigned i = 0; i < applications.count; ++i)
                if (document_same_app(&view->app, &applications.apps[i])) {
                    *index = i;
                    return DROP_APPLICATION;
                }
        }
    }
    return DROP_NONE;
}

/**
 * @brief Revalidate and deliver the captured file without changing the shared clipboard.
 * @param[in] site Target type under the released pointer.
 * @param[in] index Destination row or registration.
 */
static void deliver_drop(enum drop_site site, unsigned index) {
    const char *name = files.entries[capture.source].name;
    struct stat current;
    if (site == DROP_NONE) {
        files.message = "Drop rejected.";
    } else if (lstat(name, &current) < 0 || !desktop_entry_matches(&capture.identity, &current) ||
               capture.identity.st_size != current.st_size ||
               capture.identity.st_mtime != current.st_mtime) {
        files.message = "The dragged entry changed.";
    } else if (site == DROP_DIRECTORY) {
        const char *destination = files.entries[index].name;
        struct stat folder;
        int changed;
        if (lstat(destination, &folder) < 0 || !S_ISDIR(folder.st_mode)) {
            files.message = "Drop rejected.";
        } else {
            files.message = "Copying. Press Esc to cancel.";
            redraw(&windows[WINDOW_FILES].area);
            const char *error = desktop_transfer(files.path, name, &current, destination, 0,
                                                 &changed, transfer_canceled);
            desktop_files_refresh(&files);
            files.message = error ? error : "File copied.";
        }
    } else {
        unsigned prefix = strlen(files.path);
        memcpy(selected_document, files.path, prefix + 1u);
        if (desktop_path_append(selected_document, prefix, name) == 0)
            launch_document(&applications.apps[index], selected_document, &current);
        else
            files.message = "The document path is too long.";
    }
    redraw(&windows[WINDOW_FILES].area);
}

/**
 * @brief Route the pointer to the captured document, clamping it to visible text.
 * @param[in] id Document window receiving the selection.
 * @param[in] extend Nonzero when continuing the selection.
 */
static void point_document(unsigned id, int extend) {
    const struct video_rect *area = &windows[id].area;
    unsigned columns = document_columns(area), rows = document_rows(area);
    int x = pointer.x - area->x - DOCUMENT_TEXT_X, y = pointer.y - area->y - DOCUMENT_TEXT_Y;
    unsigned row = clamp(y, 0, rows * LINE_HEIGHT - 1u) / LINE_HEIGHT;
    unsigned column = clamp(x, 0, columns * FONT_CELL) / FONT_CELL;
    if (document_window_point(id - WINDOW_DOCUMENT, row, column, columns, extend))
        redraw(area);
}

/**
 * @brief Send screen coordinates translated to one application's content area.
 * @param[in] id Captured or focused client window.
 * @param[in] changed Button levels that changed in this report.
 */
static void point_client(unsigned id, unsigned changed) {
    struct video_rect area = client_body(&windows[id].area);
    client_event(id - WINDOW_CLIENT, (struct desktop_event){.type = DESKTOP_POINTER,
                                                            .x = pointer.x - area.x,
                                                            .y = pointer.y - area.y,
                                                            .a = pointer.buttons,
                                                            .b = changed});
}

/** @brief Cancel the captured gesture and suppress its eventual primary-button release. */
static void cancel_capture(void) {
    if (capture.mode == CAPTURE_RELEASE)
        return;
    struct video_rect old = cursor_bounds();
    if (capture.mode == CAPTURE_TEXT) {
        document_cancel_selection(capture.source - WINDOW_DOCUMENT);
        redraw(&windows[capture.source].area);
    } else if (capture.mode == CAPTURE_CLIENT) {
        client_event(capture.source - WINDOW_CLIENT,
                     (struct desktop_event){.type = DESKTOP_CANCEL});
    } else if (capture.mode == CAPTURE_DROP) {
        files.message = "Drag canceled.";
        redraw(&windows[WINDOW_FILES].area);
    }
    capture.mode = CAPTURE_RELEASE;
    redraw(&old);
}

/**
 * @brief Advance a captured selection or file drag regardless of pointer location.
 * @param[in] moved Nonzero when the pointer moved in this report.
 * @param[in] changed Button levels that changed in this report.
 */
static void track_capture(int moved, unsigned changed) {
    int down = pointer.buttons & VIDEO_BUTTON_LEFT;
    if (capture.mode == CAPTURE_CLIENT && (moved || changed))
        point_client(capture.source, changed);
    if (capture.mode == CAPTURE_TEXT && moved)
        point_document(capture.source, 1);
    if (capture.mode == CAPTURE_ENTRY && down && moved) {
        int dx = pointer.x - capture.x, dy = pointer.y - capture.y;
        if (dx < -4 || dx > 4 || dy < -4 || dy > 4) {
            const char *name = files.entries[capture.source].name;
            pointer.click_ready = 0;
            if (lstat(name, &capture.identity) < 0) {
                files.message = "The dragged entry is gone.";
                redraw(&windows[WINDOW_FILES].area);
                capture.mode = CAPTURE_RELEASE;
            } else {
                if (files.message) {
                    files.message = 0;
                    redraw(&windows[WINDOW_FILES].area);
                }
                applications.count = 0;
                if (S_ISREG(capture.identity.st_mode))
                    document_catalog_load(&applications, name);
                capture.mode = CAPTURE_DROP;
            }
        }
    }
    if (capture.mode == CAPTURE_DROP) {
        unsigned index = 0;
        enum drop_site site = drop_site(&index);
        if (down) {
            capture.allowed = site != DROP_NONE;
        } else {
            struct video_rect old = cursor_bounds();
            capture.mode = CAPTURE_NONE;
            redraw(&old);
            deliver_drop(site, index);
        }
    }
    if (!down)
        capture.mode = CAPTURE_NONE;
}

/** @brief Toggle a mark with the secondary pointer button over a Files entry. */
static void mark_at_pointer(void) {
    if (dialog_area.width || popup.kind != MENU_NONE || window_at_pointer() != WINDOW_FILES)
        return;
    const struct video_rect *area = &windows[WINDOW_FILES].area;
    uint16_t row = file_row_at_pointer(area);
    if (row == files.count)
        return;
    show_window(WINDOW_FILES);
    pointer.click_ready = 0;
    desktop_files_toggle_mark(&files, row);
    redraw(area);
}

/** @brief Activate the button under the pointer or position the caret in the name field. */
static void click_file_dialog(void) {
    for (enum file_control control = FILE_FIELD; control < FILE_CONTROL_COUNT; ++control) {
        struct video_rect hit = dialog_control(control);
        hit.x += dialog_area.x;
        hit.y += dialog_area.y;
        if (!file_dialog_enabled(&overlay.dialog, control) || !pointer_inside(&hit))
            continue;
        if (control == FILE_FIELD) {
            int16_t inset = pointer.x - hit.x - 4;
            int16_t cell =
                field_first(&hit, &overlay.dialog.field) + (inset + FONT_CELL / 2) / FONT_CELL;
            overlay.dialog.field.cursor = clamp(cell, 0, overlay.dialog.field.length);
            overlay.dialog.field.selected = 0;
            overlay.dialog.focus = FILE_FIELD;
            redraw(&dialog_area);
        } else {
            update_file_dialog(file_dialog_press(&overlay.dialog, &files, control));
        }
        return;
    }
}

/**
 * @brief Handle a click in Find Files.
 * @param[in] window Find Files screen bounds.
 * @param[in] x Horizontal position relative to the window.
 * @param[in] y Vertical position relative to the window.
 * @param[in] tick Current input tick for double-click detection.
 */
static void click_search(const struct video_rect *window, int16_t x, int16_t y, uint16_t tick) {
    for (enum find_control id = FIND_FIELD; id < FIND_CONTROL_COUNT; ++id) {
        struct video_rect box = find_control_area(window, id);
        if (x < box.x || x >= box.x + box.width || y < box.y || y >= box.y + box.height)
            continue;
        pointer.click_ready = 0;
        if (id == FIND_FIELD) {
            uint16_t first = field_first(&box, &find.field);
            find.field.cursor =
                clamp(first + (x - box.x - 4 + FONT_CELL / 2) / FONT_CELL, 0, find.field.length);
            find.field.selected = 0;
            find.editing = 1;
            redraw(window);
        } else {
            search_command(id);
        }
        return;
    }
    if (x >= 10 && x < window->width - 10 && y >= FIND_RESULT_TOP) {
        unsigned row = (y - FIND_RESULT_TOP) / FIND_RESULT_HEIGHT;
        if (row < find.search.count) {
            find.search.selected = row;
            find.editing = 0;
            find.field.selected = 0;
            if (double_press(tick, FIND_TARGET + row))
                search_command(FIND_SHOW);
            else
                redraw(window);
            return;
        }
    }
    pointer.click_ready = 0;
}

/**
 * @brief Apply a primary-button press to the desktop or a window.
 * @param[in] tick BIOS tick of the press.
 */
static void click_pointer(uint16_t tick) {
    const struct video_rect *area;
    int16_t id, x, y;
    uint8_t edges;
    uint16_t row, previous;

    if (dialog_area.width) {
        pointer.click_ready = 0;
        click_file_dialog();
        return;
    }
    if (popup.kind != MENU_NONE) {
        pointer.click_ready = 0;
        click_menu();
        return;
    }
    id = window_at_pointer();
    if (id < 0) {
        for (uint8_t icon = 0; icon < WINDOW_COUNT; ++icon) {
            struct video_rect hit = minimized_icon(icon);
            if (windows[icon].minimized && pointer_inside(&hit)) {
                select_icon(icon);
                if (double_press(tick, ICON_TARGET + icon))
                    show_window(icon);
                return;
            }
        }
        select_icon(-1);
        if (pointer_inside(&launch_area) && pointer.y < LAUNCH_Y + LAUNCH_TITLE)
            set_menu(MENU_LAUNCHER, 0);
        else if (pointer_inside(&files_shortcut))
            show_files();
        else if (pointer_inside(&trash_shortcut))
            show_trash(1);
        else if (editor_installed && pointer_inside(&editor_shortcut))
            open_editor_shortcut();
        pointer.click_ready = 0;
        return;
    }
    select_icon(-1);
    if (id >= WINDOW_CLIENT && client_modal(id - WINDOW_CLIENT) != (unsigned)(id - WINDOW_CLIENT)) {
        show_window(id);
        return;
    }
    if (stacking[shown - 1u] != id)
        show_window(id);
    area = &windows[id].area;
    x = pointer.x - area->x;
    y = pointer.y - area->y;
    edges = windows[id].maximized ? 0 : resize_edges(*area, x, y);
    if (y < TITLE_HEIGHT || edges) {
        click_frame(id, x, y, edges, tick);
        return;
    }
    if (id == WINDOW_FIND) {
        click_search(area, x, y, tick);
        return;
    }
    if (id >= WINDOW_CLIENT) {
        struct video_rect body = client_body(area);
        if (pointer_inside(&body)) {
            capture.mode = CAPTURE_CLIENT;
            capture.source = id;
            point_client(id, VIDEO_BUTTON_LEFT);
        }
        return;
    }
    if (id >= WINDOW_DOCUMENT && x >= DOCUMENT_TEXT_X && x < area->width - DOCUMENT_TEXT_X &&
        y >= DOCUMENT_TEXT_Y &&
        (unsigned)(y - DOCUMENT_TEXT_Y) / LINE_HEIGHT < document_rows(area)) {
        point_document(id, 0);
        capture.mode = CAPTURE_TEXT;
        capture.source = id;
        return;
    }
    if (id != WINDOW_FILES || click_file_controls(area, x, y)) {
        pointer.click_ready = 0;
        return;
    }
    row = file_row_at_pointer(area);
    if (row >= files.count) {
        pointer.click_ready = 0;
        return;
    }
    previous = files.selected;
    files.selected = row;
    if (double_press(tick, row)) {
        open_selection();
        return;
    }
    if (previous != row)
        redraw_selection(area, previous, row);
    if (!files.trash) {
        capture.mode = CAPTURE_ENTRY;
        capture.source = row;
        capture.x = pointer.x;
        capture.y = pointer.y;
    }
}

/**
 * @brief Update the cursor and route button changes to the active window operation.
 * @param[in] event Relative pointer motion and current button levels.
 * @param[in] tick Input tick used to recognize double-clicks.
 */
static void move_pointer(const struct video_pointer *event, uint16_t tick) {
    struct video_rect old = cursor_bounds();
    int visible = pointer.visible;
    uint16_t pressed = event->buttons & ~pointer.buttons;
    uint16_t changed = event->buttons ^ pointer.buttons;
    int moved;
    pointer.x = clamp(pointer.x + event->dx, 0, SCREEN_WIDTH - 1);
    pointer.y = clamp(pointer.y + event->dy, 0, SCREEN_HEIGHT - 1);
    moved = pointer.x != old.x || pointer.y != old.y;
    if (moved) {
        pointer.visible = 0;
        if (visible)
            redraw(&old);
    }
    if (placement.mode == POINTER_DRAG) {
        uint8_t id = placement.window;
        if (moved)
            pointer.click_ready = 0;
        struct video_rect next =
            window_offset(windows[id].area, minimum_size[id], placement.edges,
                          pointer.x - pointer.grab_x, pointer.y - pointer.grab_y);
        if (!(event->buttons & VIDEO_BUTTON_LEFT))
            finish_placement(next);
        else if (moved)
            preview_bounds(next);
    }
    if (moved && popup.kind != MENU_NONE) {
        int16_t row = menu_row(&popup.area, popup.count);
        if (row >= 0 && popup.selected != row && menu_enabled(popup.kind, row)) {
            popup.selected = row;
            redraw(&popup.area);
        }
    }
    pointer.buttons = event->buttons;
    if (capture.mode != CAPTURE_NONE) {
        track_capture(moved, changed);
    } else if (placement.mode == PLACEMENT_IDLE) {
        if (pressed & VIDEO_BUTTON_LEFT)
            click_pointer(tick);
        else if (shown && top_window() >= WINDOW_CLIENT && popup.kind == MENU_NONE &&
                 !dialog_area.width && (moved || changed)) {
            uint8_t id = top_window();
            struct video_rect body = client_body(&windows[id].area);
            if (pointer_inside(&body))
                point_client(id, changed);
        } else if (pressed & VIDEO_BUTTON_RIGHT) {
            mark_at_pointer();
        }
    }
    if (moved || !visible) {
        struct graphics_canvas canvas;
        pointer.visible = 1;
        if (graphics_init(&canvas, VIDEO_PLANAR) < 0)
            failed = 1;
        else
            paint_cursor(&canvas);
    }
}

/**
 * @brief Open the desktop and restore text mode when the session ends.
 * @param[in] argc Argument count including the program name.
 * @param[in] argv Program name and optional starting directory.
 * @return Zero on exit, one on a display failure or two for an invalid argument count.
 */
int main(int argc, char **argv) {
    struct video_event event;
    uint16_t last_search = 0;
    int first_frame = 1;
    if (argc > 2) {
        static const char usage[] = "usage: desktop [directory]\n";
        write(STDERR_FILENO, usage, sizeof usage - 1u);
        return 2;
    }
    desktop_files_begin(&files, argc == 2 ? argv[1] : ".");
    if (video_mode(VIDEO_PLANAR) < 0) {
        static const char message[] = "desktop: cannot acquire the VGA display\n";
        write(STDERR_FILENO, message, sizeof message - 1u);
        return 1;
    }
    stacking[0] = WINDOW_CLOCK;
    stacking[1] = WINDOW_FILES;
    windows[WINDOW_CLOCK].open = 1;
    windows[WINDOW_FILES].open = 1;
    shown = 2;
    while (!failed && !exit_requested) {
        struct video_key key;

        int searching = find.search.state == SEARCH_RUNNING;
        uint16_t ticks = first_frame || searching || document_waiting() || clients_active() ? 1 : 0;
        // The first mixed wait initializes the shared keyboard and mouse controller.
        if (video_wait_event(&event, ticks) < 0) {
            failed = 1;
            break;
        }
        desktop_tick = event.tick;
        if (first_frame) {
            first_frame = 0;
            start_clock();
            redraw(0);
            struct document_app editor;
            editor_installed = document_catalog_find(&editor, "textedit");
            if (editor_installed)
                redraw(&editor_shortcut);
        } else if (event.type == VIDEO_EVENT_TIMER && event.data.timer.id == clock_timer) {
            refresh_clock();
        }
        if (event.type == VIDEO_EVENT_POINTER) {
            move_pointer(&event.data.pointer, event.tick);
        } else if (event.type == VIDEO_EVENT_KEY) {
            key = event.data.key;
            int editing =
                shown && stacking[shown - 1u] >= WINDOW_DOCUMENT && popup.kind == MENU_NONE;
            if (!dialog_area.width && !editing && key.character >= 'A' && key.character <= 'Z')
                key.character += 'a' - 'A';
            if (key.character == 0xe0)
                key.character = 0;
            dispatch(&key);
        }
        unsigned document;
        int raise_document;
        const char *open_error = document_update_windows(desktop_tick, &document, &raise_document);
        if (open_error || raise_document) {
            files.message = open_error;
            if (open_error)
                show_window(WINDOW_FILES);
            if (windows[WINDOW_FILES].open)
                redraw(&windows[WINDOW_FILES].area);
        }
        if (document < DESKTOP_DOCUMENT_WINDOWS) {
            const struct desktop_window *window = &windows[WINDOW_DOCUMENT + document];
            if (raise_document)
                show_document(document);
            else if (!window->minimized)
                redraw(&window->area);
        }
        clients_step(desktop_tick);
        if (searching && find.search.state == SEARCH_RUNNING && last_search != event.tick &&
            !exit_requested) {
            last_search = event.tick;
            if (file_search_step(&find.search) && !windows[WINDOW_FIND].minimized) {
                struct video_rect damage = windows[WINDOW_FIND].area;
                damage.y += 52;
                damage.height -= 52;
                redraw(&damage);
            }
        }
    }
    clients_stop();
    document_disconnect(0);
    file_search_stop(&find.search);
    stop_clock();
    video_mode(VIDEO_RESTORE);
    return failed ? 1 : 0;
}
