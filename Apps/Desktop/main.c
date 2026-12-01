/**
 * @file main.c
 * @brief Compose the desktop and route keyboard and pointer events.
 */
#include "files.h"

#include <graphics.h>
#include <string.h>
#include <time.h>

/** @brief Desk, rail and footer geometry in the 640 by 480 mode. */
enum desk_bounds {
    SCREEN_WIDTH = 640,
    SCREEN_HEIGHT = 480,
    WINDOW_LEFT = 4,
    WINDOW_TOP = 32,
    WINDOW_RIGHT = 636,
    WINDOW_BOTTOM = 472,
    TITLE_HEIGHT = 22,
    CLOSE_SIDE = 16,
    CURSOR_WIDTH = 7,
    CURSOR_HEIGHT = 10,
    FONT_CELL = 6,
    LINE_HEIGHT = 12,
    FILES_ROW_TOP = 44,
    LAUNCH_X = 13,
    LAUNCH_Y = 9,
    LAUNCH_WIDTH = 150,
    LAUNCH_TITLE = 17,
    LAUNCH_ROW = 18,
    SHORTCUT_X = 550,
    SHORTCUT_Y = 12,
    SHORTCUT_WIDTH = 76,
    SHORTCUT_HEIGHT = 36
};

/** @brief Native windows in the desktop's stacking list. */
enum window_id { WINDOW_FILES, WINDOW_CLOCK, WINDOW_PREVIEW, WINDOW_COUNT };

/** @brief Launch menu actions in display order. */
enum launch_action { LAUNCH_FILES, LAUNCH_CLOCK, LAUNCH_EXIT, LAUNCH_COUNT };

/** @brief Standard palette entries used in the desktop frame. */
enum desk_color { INK = 0, SELECT = 1, BACKDROP = 6, PANEL = 7, SHADOW = 8, LIGHT = 15 };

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

/** @brief The popup's visibility and keyboard selection. */
static uint8_t launcher_open, launch_selection;
/** @brief The exit action ends the current desktop session. */
static uint8_t exit_requested;

/** @brief Finite set of windows hosted by this desktop process. */
static struct video_rect bounds[WINDOW_COUNT] = {
    {156, 80, 300, 250},
    {392, 51, 228, 118},
    {244, 164, 342, 228},
};
/** @brief Open windows, bottom to top. The last window has keyboard focus. */
static uint8_t stacking[WINDOW_COUNT];
static uint8_t shown;
static uint16_t preview_row;
static uint16_t failed;
static struct desktop_files files;

/** @brief Position, capture and double-click state for the desktop pointer. */
struct desktop_pointer {
    int16_t x, y;                     ///< Position of the cursor's hot spot.
    int16_t drag, offset_x, offset_y; ///< Captured window and hot spot within it.
    uint16_t buttons;                 ///< Previous report's button levels.
    uint16_t click_tick;              ///< Tick of the previous file click.
    uint16_t click_row;               ///< Row of the previous file click.
    uint8_t visible, click_ready;     ///< Cursor visibility and double-click eligibility.
};

static struct desktop_pointer pointer = {.x = SCREEN_WIDTH / 2, .y = SCREEN_HEIGHT / 2, .drag = -1};

/** @brief Return the rectangular footprint of the arrow hot spot. */
static struct video_rect cursor_bounds(void) {
    return (struct video_rect){pointer.x, pointer.y, CURSOR_WIDTH, CURSOR_HEIGHT};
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
    if (pointer.visible && !failed && graphics_blit(canvas, at, &arrow) < 0)
        failed = 1;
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

/** @brief Return the screen rectangle affected by changing between two bounds. */
static struct video_rect enclosing(struct video_rect a, struct video_rect b) {
    int16_t left = a.x < b.x ? a.x : b.x;
    int16_t top = a.y < b.y ? a.y : b.y;
    int16_t ar = a.x + a.width, br = b.x + b.width;
    int16_t ab = a.y + a.height, bb = b.y + b.height;
    return (struct video_rect){left, top, (ar > br ? ar : br) - left, (ab > bb ? ab : bb) - top};
}

/** @brief Clip previously invalidated pixels to the area of one window. */
static int intersect(struct video_rect a, struct video_rect b, struct video_rect *result) {
    int16_t left = a.x > b.x ? a.x : b.x;
    int16_t top = a.y > b.y ? a.y : b.y;
    int16_t ar = a.x + a.width, br = b.x + b.width;
    int16_t ab = a.y + a.height, bb = b.y + b.height;
    int16_t right = ar < br ? ar : br;
    int16_t bottom = ab < bb ? ab : bb;
    if (left >= right || top >= bottom)
        return 0;
    *result = (struct video_rect){left, top, right - left, bottom - top};
    return 1;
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

/** @brief Draw the backdrop, launcher title and original Files shortcut. */
static void paint_desk(const struct graphics_canvas *canvas) {
    int16_t x = SHORTCUT_X + 24, y = SHORTCUT_Y + 1;
    fill(canvas, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, BACKDROP);
    paint_launch_title(canvas);
    fill(canvas, x + 8, y, 24, 16, SELECT);
    fill(canvas, x + 5, y + 3, 24, 16, PANEL);
    bevel(canvas, x + 5, y + 3, 24, 16, LIGHT, INK);
    fill(canvas, x, y + 7, 25, 15, LIGHT);
    bevel(canvas, x, y + 7, 25, 15, PANEL, INK);
    fill(canvas, x + 3, y + 10, 19, 1, SELECT);
    fill(canvas, x + 3, y + 14, 16, 1, SHADOW);
    fill(canvas, SHORTCUT_X + 21, SHORTCUT_Y + 25, 34, 10, LIGHT);
    label(canvas, SHORTCUT_X + 23, SHORTCUT_Y + 26, "Files", INK);
}

/** @brief Draw the launcher over the window stack. */
static void paint_launcher(const struct graphics_canvas *canvas) {
    static const char *const items[LAUNCH_COUNT] = {"Files", "Clock", "Exit to shell"};
    static const char *const keys[LAUNCH_COUNT] = {"F1", "F2", ""};
    int16_t y = LAUNCH_Y + LAUNCH_TITLE;
    unsigned item;

    fill(canvas, LAUNCH_X, y, LAUNCH_WIDTH, launch_area.height - LAUNCH_TITLE, PANEL);
    bevel(canvas, LAUNCH_X, y, LAUNCH_WIDTH, launch_area.height - LAUNCH_TITLE, LIGHT, SHADOW);
    for (item = 0; item < LAUNCH_COUNT; ++item, y += LAUNCH_ROW) {
        uint16_t ink = item == launch_selection ? LIGHT : INK;
        if (item == launch_selection)
            fill(canvas, LAUNCH_X + 1, y + 1, LAUNCH_WIDTH - 2, LAUNCH_ROW - 1, SELECT);
        label(canvas, LAUNCH_X + 9, y + 6, items[item], ink);
        label(canvas, LAUNCH_X + LAUNCH_WIDTH - 19, y + 6, keys[item], ink);
    }
    paint_launch_title(canvas);
}

/** @brief Draw a directory location, selection and its available actions. */
static void paint_files(const struct graphics_canvas *canvas, const struct video_rect *window) {
    uint16_t row, len = strlen(files.path);
    uint16_t limit = (window->width - 24) / FONT_CELL;
    const char *path = files.path + (len > limit ? len - limit : 0);
    filename(canvas, 12, 29, path, limit, 0);
    for (row = 0; row < files.count; ++row) {
        int16_t y = FILES_ROW_TOP + row * LINE_HEIGHT;
        int selected = row == files.selected;
        if (selected)
            fill(canvas, 10, y, window->width - 20, LINE_HEIGHT, 1);
        filename(canvas, 14, y + 2, files.entries[row], limit, selected ? 15 : 0);
    }
    if (files.message)
        label(canvas, 12, window->height - 30, files.message, 4);
    else if (files.more)
        label(canvas, 12, window->height - 30, "More entries below", 1);
    label(canvas, 12, window->height - 16, "Up/Down select   Enter open   Backspace parent", 0);
}

/** @brief Format a fixed-width field in the clock label. */
static void digits(char *text, uint16_t number, uint16_t width) {
    while (width) {
        text[--width] = '0' + number % 10u;
        number /= 10u;
    }
}

/** @brief Read the UTC clock and display a time or an availability message. */
static void paint_clock(const struct graphics_canvas *canvas) {
    time_t now = time(0);
    const struct tm *parts = now == (time_t)-1 ? 0 : gmtime(&now);
    char label_time[] = "0000-00-00  00:00:00 UTC";
    if (parts) {
        digits(label_time, parts->tm_year + 1900, 4);
        digits(label_time + 5, parts->tm_mon + 1, 2);
        digits(label_time + 8, parts->tm_mday, 2);
        digits(label_time + 12, parts->tm_hour, 2);
        digits(label_time + 15, parts->tm_min, 2);
        digits(label_time + 18, parts->tm_sec, 2);
        label(canvas, 12, 36, label_time, 0);
    } else {
        label(canvas, 12, 36, "Clock unavailable", 4);
    }
    label(canvas, 12, 60, "R refreshes the reading", 0);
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

/** @brief Paint one window through its already clipped visible area. */
static void paint_window(struct graphics_canvas canvas, uint8_t id, int focused) {
    const struct video_rect *window = &bounds[id];
    uint16_t length, maximum;
    int16_t close_x = window->width - CLOSE_SIDE - 4;
    const char *title = id == WINDOW_FILES ? "Files" : (id == WINDOW_CLOCK ? "Clock" : files.title);

    graphics_origin(&canvas, (struct graphics_point){window->x, window->y});
    fill(&canvas, 0, 0, window->width, window->height, PANEL);
    bevel(&canvas, 0, 0, window->width, window->height, LIGHT, INK);
    bevel(&canvas, 1, 1, window->width - 2, window->height - 2, LIGHT, SHADOW);
    fill(&canvas, 2, 2, window->width - 4, TITLE_HEIGHT - 2, focused ? SHADOW : PANEL);
    fill(&canvas, close_x, 5, CLOSE_SIDE, 14, PANEL);
    bevel(&canvas, close_x, 5, CLOSE_SIDE, 14, LIGHT, INK);
    label(&canvas, close_x + 5, 9, "x", INK);
    fill(&canvas, 2, TITLE_HEIGHT, window->width - 4, 1, SHADOW);
    fill(&canvas, 2, TITLE_HEIGHT + 1, window->width - 4, 1, LIGHT);
    maximum = (close_x - 16) / FONT_CELL;
    length = strlen(title);
    if (length > maximum)
        length = maximum;
    filename(&canvas, (close_x - length * FONT_CELL) / 2, 8, title, maximum, focused ? LIGHT : INK);

    switch (id) {
        case WINDOW_FILES:
            paint_files(&canvas, window);
            break;
        case WINDOW_CLOCK:
            paint_clock(&canvas);
            break;
        case WINDOW_PREVIEW:
            paint_preview(&canvas, window);
            break;
    }
}

/** @brief Paint damage that no higher opaque window covers. */
static void paint_visible(struct graphics_canvas canvas, int16_t layer, uint8_t above) {
    struct video_rect clip = canvas.clip, covered = {0};
    struct video_rect section[4];
    int16_t right = clip.x + clip.width, bottom = clip.y + clip.height;
    int16_t cover_right, cover_bottom;
    uint8_t i;

    for (; above < shown; ++above) {
        if (intersect(clip, bounds[stacking[above]], &covered))
            break;
    }
    if (above == shown) {
        if (layer < 0)
            paint_desk(&canvas);
        else
            paint_window(canvas, stacking[layer], layer + 1 == shown);
        return;
    }

    // Subtraction leaves up to four disjoint rectangles around the cover.
    cover_right = covered.x + covered.width;
    cover_bottom = covered.y + covered.height;
    section[0] = (struct video_rect){clip.x, clip.y, clip.width, covered.y - clip.y};
    section[1] = (struct video_rect){clip.x, cover_bottom, clip.width, bottom - cover_bottom};
    section[2] = (struct video_rect){clip.x, covered.y, covered.x - clip.x, covered.height};
    section[3] = (struct video_rect){cover_right, covered.y, right - cover_right, covered.height};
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
        if (intersect(canvas.clip, bounds[stacking[i]], &window.clip))
            paint_visible(window, i, i + 1u);
    }
    if (launcher_open) {
        struct graphics_canvas menu = canvas;
        if (intersect(canvas.clip, launch_area, &menu.clip))
            paint_launcher(&menu);
    }
    paint_cursor(&canvas);
}

/** @brief Open or raise a native window and invalidate its old and new focus. */
static void show_window(uint8_t id) {
    struct video_rect damage = bounds[id];
    uint8_t i = 0;
    if (shown)
        damage = enclosing(damage, bounds[stacking[shown - 1u]]);
    while (i < shown && stacking[i] != id)
        ++i;
    if (i == shown)
        ++shown;
    while (i + 1u < shown) {
        stacking[i] = stacking[i + 1u];
        ++i;
    }
    stacking[shown - 1u] = id;
    redraw(&damage);
}

/** @brief Close the top window and redraw its exposed region. */
static void close_window(void) {
    uint8_t closed = stacking[--shown];
    struct video_rect damage = bounds[closed];
    if (pointer.drag == closed)
        pointer.drag = -1;
    if (shown)
        damage = enclosing(damage, bounds[stacking[shown - 1u]]);
    redraw(&damage);
}

/** @brief Keep one position or size within the allowed range. */
static int16_t clamp(int16_t value, int16_t low, int16_t high) {
    if (value < low)
        return low;
    return value > high ? high : value;
}

/** @brief Bound a new window rectangle and redraw its former and new footprints. */
static void place(uint8_t id, struct video_rect next) {
    static const int16_t minimum_width[WINDOW_COUNT] = {292, 172, 224};
    int16_t minimum_height = id == WINDOW_FILES ? 234 : 100;
    struct video_rect damage;
    next.width = clamp(next.width, minimum_width[id], WINDOW_RIGHT - WINDOW_LEFT);
    next.height = clamp(next.height, minimum_height, WINDOW_BOTTOM - WINDOW_TOP);
    next.x = clamp(next.x, WINDOW_LEFT, WINDOW_RIGHT - next.width);
    next.y = clamp(next.y, WINDOW_TOP, WINDOW_BOTTOM - next.height);
    damage = enclosing(bounds[id], next);
    bounds[id] = next;
    redraw(&damage);
}

/** @brief Move or resize a window using a keyboard shortcut. */
static void adjust(uint8_t id, uint8_t key) {
    struct video_rect next = bounds[id];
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

/** @brief Open the selected directory entry and display the preview if available. */
static void open_selection(void) {
    if (desktop_files_open(&files)) {
        preview_row = 0;
        show_window(WINDOW_PREVIEW);
    } else {
        redraw(&bounds[WINDOW_FILES]);
    }
}

/** @brief Route navigation to the file browser or the preview with focus. */
static void navigate(uint8_t id, const struct video_key *key) {
    if (id == WINDOW_FILES) {
        if (key->character == '\b') {
            desktop_files_parent(&files);
        } else if (key->character == '\r') {
            open_selection();
            return;
        } else if (!key->character && (key->scan == 0x48 || key->scan == 0x50)) {
            if (!desktop_files_move(&files, key->scan == 0x48 ? -1 : 1))
                return;
        } else {
            return;
        }
    } else if (id == WINDOW_PREVIEW && !key->character &&
               (key->scan == 0x48 || key->scan == 0x50)) {
        uint16_t start = 0, row = 0;
        uint16_t columns = (bounds[id].width - 24) / FONT_CELL;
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
    } else if (id != WINDOW_CLOCK || key->character != 'r') {
        return;
    }
    redraw(&bounds[id]);
}

/** @brief Open or dismiss the launcher and repaint its footprint. */
static void set_launcher(uint8_t open) {
    launcher_open = open;
    if (open)
        launch_selection = LAUNCH_FILES;
    redraw(&launch_area);
}

/** @brief Dismiss the launcher and perform the selected action. */
static void launch(unsigned item) {
    set_launcher(0);
    if (item == LAUNCH_FILES)
        show_window(WINDOW_FILES);
    else if (item == LAUNCH_CLOCK)
        show_window(WINDOW_CLOCK);
    else if (item == LAUNCH_EXIT)
        exit_requested = 1;
}

/** @brief Consume keys while the launch menu has focus. */
static void launch_key(const struct video_key *key) {
    if (key->character == '\r') {
        launch(launch_selection);
    } else if (key->character == 27 || (!key->character && key->scan == 0x44)) {
        set_launcher(0);
    } else if (!key->character && (key->scan == 0x48 || key->scan == 0x50)) {
        unsigned step = key->scan == 0x48 ? LAUNCH_COUNT - 1u : 1u;
        launch_selection = (launch_selection + step) % LAUNCH_COUNT;
        redraw(&launch_area);
    }
}

/** @brief Dispatch one graphical keyboard event to the desktop or focused window. */
static void dispatch(const struct video_key *key) {
    pointer.click_ready = 0;
    if (launcher_open) {
        launch_key(key);
    } else if (key->character == 27) {
        exit_requested = 1;
    } else if (!key->character && key->scan == 0x44) {
        set_launcher(1);
    } else if (!key->character && key->scan == 0x3b) {
        show_window(WINDOW_FILES);
    } else if (!key->character && key->scan == 0x3c) {
        show_window(WINDOW_CLOCK);
    } else if (shown) {
        uint8_t top = stacking[shown - 1u];
        if (key->character == '\t') {
            show_window(stacking[0]);
        } else if (!key->character && key->scan == 0x3d) {
            close_window();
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
        if (pointer_inside(&bounds[id]))
            return id;
    }
    return -1;
}

/** @brief Repaint the two file rows whose highlight changed. */
static void redraw_selection(const struct video_rect *window, uint16_t previous, uint16_t row) {
    struct video_rect before = {window->x + 10, window->y + FILES_ROW_TOP + previous * LINE_HEIGHT,
                                window->width - 20, LINE_HEIGHT};
    struct video_rect after = before;
    after.y = window->y + FILES_ROW_TOP + row * LINE_HEIGHT;

    if (previous + 1u == row || row + 1u == previous) {
        struct video_rect both = enclosing(before, after);
        if (intersect(both, *window, &both))
            redraw(&both);
        return;
    }
    if (intersect(before, *window, &before))
        redraw(&before);
    if (intersect(after, *window, &after))
        redraw(&after);
}

/** @brief Apply a primary-button press to the launcher or top hit window. */
static void click_pointer(uint16_t tick) {
    const struct video_rect *r;
    int16_t id, x, y;
    uint16_t row, previous;
    if (launcher_open) {
        pointer.click_ready = 0;
        if (pointer_inside(&launch_area) && pointer.y >= LAUNCH_Y + LAUNCH_TITLE) {
            row = (pointer.y - LAUNCH_Y - LAUNCH_TITLE) / LAUNCH_ROW;
            if (row < LAUNCH_COUNT) {
                launch(row);
                return;
            }
        }
        set_launcher(0);
        return;
    }
    id = window_at_pointer();
    if (id < 0) {
        if (pointer_inside(&launch_area) && pointer.y < LAUNCH_Y + LAUNCH_TITLE)
            set_launcher(1);
        else if (pointer_inside(&files_shortcut))
            show_window(WINDOW_FILES);
        pointer.click_ready = 0;
        return;
    }
    if (stacking[shown - 1u] != id)
        show_window(id);
    r = &bounds[id];
    x = pointer.x - r->x;
    y = pointer.y - r->y;
    if (y < TITLE_HEIGHT) {
        pointer.click_ready = 0;
        if (x >= r->width - CLOSE_SIDE - 4 && x < r->width - 4 && y >= 5 && y < 19) {
            close_window();
        } else {
            pointer.drag = id;
            pointer.offset_x = x;
            pointer.offset_y = y;
        }
        return;
    }
    if (id != WINDOW_FILES || x < 10 || x >= r->width - 10 || y < FILES_ROW_TOP) {
        pointer.click_ready = 0;
        return;
    }
    row = (uint16_t)(y - FILES_ROW_TOP) / LINE_HEIGHT;
    if (row >= files.count) {
        pointer.click_ready = 0;
        return;
    }
    previous = files.selected;
    files.selected = row;
    if (pointer.click_ready && row == pointer.click_row &&
        (uint16_t)(tick - pointer.click_tick) < 9) {
        pointer.click_ready = 0;
        open_selection();
        return;
    }
    pointer.click_ready = 1;
    pointer.click_row = row;
    pointer.click_tick = tick;
    if (previous != row)
        redraw_selection(r, previous, row);
}

/** @brief Redraw the previous arrow and apply relative motion with title capture. */
static void move_pointer(const struct video_pointer *event, uint16_t tick) {
    struct video_rect old = cursor_bounds();
    int visible = pointer.visible;
    uint16_t pressed = event->buttons & ~pointer.buttons;
    int moved;
    pointer.x = clamp(pointer.x + event->dx, 0, SCREEN_WIDTH - 1);
    pointer.y = clamp(pointer.y + event->dy, 0, SCREEN_HEIGHT - 1);
    pointer.visible = 1;
    moved = pointer.x != old.x || pointer.y != old.y;
    if (visible && moved)
        redraw(&old);
    if (pointer.drag >= 0 && moved) {
        struct video_rect next = bounds[pointer.drag];
        next.x = pointer.x - pointer.offset_x;
        next.y = pointer.y - pointer.offset_y;
        place(pointer.drag, next);
    }
    if (!(event->buttons & VIDEO_BUTTON_LEFT))
        pointer.drag = -1;
    pointer.buttons = event->buttons;
    if (pressed & VIDEO_BUTTON_LEFT)
        click_pointer(tick);
    if (moved || !visible) {
        struct graphics_canvas canvas;
        graphics_init(&canvas, VIDEO_PLANAR);
        paint_cursor(&canvas);
    }
}

/** @brief Open the desktop and restore the console when the session ends. */
int main(int argc, char **argv) {
    struct video_event event;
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
    shown = 2;
    redraw(0);
    while (!failed && !exit_requested) {
        struct video_key key;
        if (video_read_event(&event) < 0) {
            failed = 1;
            break;
        }
        if (event.type == VIDEO_EVENT_POINTER) {
            move_pointer(&event.data.pointer, event.tick);
            continue;
        }
        key = event.data.key;
        if (key.character >= 'A' && key.character <= 'Z')
            key.character += 'a' - 'A';
        if (key.character == 0xe0)
            key.character = 0;
        dispatch(&key);
    }
    video_mode(VIDEO_RESTORE);
    return failed ? 1 : 0;
}
