/**
 * @file view.c
 * @brief Render the clip list, text pages and indexed bitmap previews.
 */
#include "view.h"

#include <graphics.h>
#include <string.h>

enum { BLACK = 0, NAVY = 1, BROWN = 6, PANEL = 7, EDGE = 8, WHITE = 15 };

enum {
    LIST_X = 48,
    LIST_W = 210,
    PREVIEW_X = 272,
    PREVIEW_W = 320,
    CONTENT_Y = 132,
    ROW_H = 13,
    PANE_H = CLIP_ROWS * ROW_H,
    TEXT_COLUMNS = 49
};

static struct graphics_canvas screen;
static struct video_rect cursor;
static uint8_t saved_pointer[35];
static int pointer_visible;

static const struct {
    int x, width;
    const char *label;
} commands[] = {
    {48, 101, "Keep Ctrl+V"}, {155, 101, "Copy Ctrl+C"}, {262, 92, "Rename F2"},
    {360, 94, "Delete Del"},  {502, 90, "Close Esc"},
};

/**
 * @brief Fill a rectangle in screen coordinates.
 * @param[in] x Left edge.
 * @param[in] y Top edge.
 * @param[in] width Pixel columns.
 * @param[in] height Pixel rows.
 * @param[in] color VGA color index.
 */
static void fill(int x, int y, int width, int height, unsigned color) {
    const struct video_rect area = {x, y, width, height};
    graphics_fill(&screen, &area, color);
}

/**
 * @brief Draw a label using the system font.
 * @param[in] x First screen column.
 * @param[in] y Top screen row.
 * @param[in] text NUL-terminated label.
 * @param[in] color VGA color index.
 */
static void label(int x, int y, const char *text, unsigned color) {
    graphics_text(&screen, &graphics_default_font, (struct graphics_point){x, y}, text,
                  strlen(text), color);
}

int clip_view_open(void) {
    if (graphics_init(&screen, VIDEO_PLANAR) < 0)
        return -1;
    fill(0, 0, 640, 480, BROWN);
    fill(34, 36, 578, 422, BLACK);
    fill(35, 37, 575, 419, PANEL);
    fill(36, 38, 573, 23, NAVY);
    label(48, 46, "Clip Book", WHITE);
    for (unsigned i = 0; i < CLIP_NO_ACTION; ++i) {
        int x = commands[i].x, width = commands[i].width;
        fill(x, 73, width, 24, EDGE);
        fill(x + 1, 74, width - 2, 22, WHITE);
        fill(x + 2, 75, width - 4, 20, PANEL);
        label(x + (width - (int)strlen(commands[i].label) * 6) / 2, 81, commands[i].label, BLACK);
    }
    label(LIST_X, 113, "Saved clips", BLACK);
    label(PREVIEW_X, 113, "Preview", BLACK);
    fill(LIST_X - 1, CONTENT_Y - 1, LIST_W + 2, PANE_H + 2, EDGE);
    fill(PREVIEW_X - 1, CONTENT_Y - 1, PREVIEW_W + 2, PANE_H + 2, EDGE);
    return 0;
}

void clip_view_names(const struct clip_index *index, unsigned first, unsigned selected) {
    fill(LIST_X, CONTENT_Y, LIST_W, PANE_H, WHITE);
    fill(LIST_X, CONTENT_Y + PANE_H + 4, LIST_W, 13, PANEL);
    if (!index->count)
        label(LIST_X + 7, CONTENT_Y + 5, "No clips saved", EDGE);
    for (unsigned i = 0; i < CLIP_ROWS && first + i < index->count; ++i) {
        int y = CONTENT_Y + i * ROW_H;
        if (first + i == selected)
            fill(LIST_X, y, LIST_W, ROW_H, NAVY);
        label(LIST_X + 7, y + 3, index->entries[first + i].name,
              first + i == selected ? WHITE : BLACK);
    }
    if (first || first + CLIP_ROWS < index->count)
        label(LIST_X, CONTENT_Y + PANE_H + 6, "Up / Down to see more", BLACK);
}

/**
 * @brief Wrap a bounded text preview by display cells, laying out tabs and line breaks.
 * @param[in] data Clipboard text without a terminator.
 * @param[in] length Number of text bytes.
 * @param[in] page Zero-based preview page.
 * @return Nonzero if the next page has content.
 */
static int text_page(const uint8_t *data, unsigned length, unsigned page) {
    unsigned offset = 0;
    for (unsigned line = 0; line < (page + 1u) * CLIP_ROWS && offset < length; ++line) {
        char text[TEXT_COLUMNS + 1u];
        unsigned column = 0;
        while (offset < length && column < TEXT_COLUMNS) {
            unsigned ch = data[offset++];
            if (ch == '\n')
                break;
            if (ch == '\t') {
                do {
                    text[column++] = ' ';
                } while (column % 4u && column < TEXT_COLUMNS);
            } else {
                text[column++] = ch;
            }
        }
        if (column == TEXT_COLUMNS && offset < length && data[offset] == '\n')
            ++offset;
        text[column] = 0;
        if (line >= page * CLIP_ROWS)
            label(PREVIEW_X + 8, CONTENT_Y + 3 + (line - page * CLIP_ROWS) * ROW_H, text, BLACK);
    }
    return offset < length;
}

/**
 * @brief Center an enlarged bitmap and reveal transparency with two background colors.
 * @param[in] data Validated width, height and pixel bytes.
 */
static void bitmap_preview(const uint8_t *data) {
    unsigned width = data[0], height = data[1];
    unsigned cell = (PANE_H - 20u) / (width > height ? width : height);
    if (cell > 12)
        cell = 12;
    int left = PREVIEW_X + (PREVIEW_W - width * cell) / 2;
    int top = CONTENT_Y + (PANE_H - height * cell) / 2;
    fill(left - 1, top - 1, width * cell + 2, height * cell + 2, EDGE);
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x) {
            unsigned color = data[CLIPBOARD_BITMAP_HEADER + y * width + x];
            if (color == CLIPBOARD_BITMAP_CLEAR)
                color = (x ^ y) & 1 ? PANEL : WHITE;
            fill(left + x * cell, top + y * cell, cell, cell, color);
        }
}

int clip_view_preview(const struct clip_entry *item, const uint8_t *data, unsigned page) {
    fill(PREVIEW_X, CONTENT_Y, PREVIEW_W, PANE_H, WHITE);
    fill(PREVIEW_X, CONTENT_Y + PANE_H + 4, PREVIEW_W, 13, PANEL);
    if (!item) {
        label(PREVIEW_X + 8, CONTENT_Y + 5, "Copy text or a bitmap, then choose Keep.", EDGE);
        return 0;
    }
    if (!data) {
        label(PREVIEW_X + 8, CONTENT_Y + 5, "This clip could not be read.", BLACK);
        return 0;
    }
    int more = 0;
    const char *footer = "Bitmap";
    if (item->format == CLIPBOARD_TEXT) {
        more = text_page(data, item->bytes, page);
        footer = (page || more) ? "Text   Page Up / Page Down" : "Text";
    } else {
        bitmap_preview(data);
    }
    label(PREVIEW_X, CONTENT_Y + PANE_H + 6, footer, BLACK);
    return more;
}

void clip_view_status(const char *message, const struct desktop_text_field *field, int confirm) {
    fill(48, 409, 544, 32, EDGE);
    fill(49, 410, 542, 30, WHITE);
    label(57, 421, message, BLACK);
    if (field) {
        fill(222, 416, 203, 18, EDGE);
        fill(223, 417, 201, 16, field->selected ? NAVY : WHITE);
        label(227, 421, field->text, field->selected ? WHITE : BLACK);
        if (!field->selected)
            fill(227 + field->cursor * 6, 430, 5, 1, NAVY);
    }
    if (confirm)
        label(455, 421, "Enter   Esc cancels", BLACK);
}

enum clip_action clip_view_command(int x, int y) {
    if (y >= 73 && y < 97)
        for (unsigned i = 0; i < CLIP_NO_ACTION; ++i)
            if (x >= commands[i].x && x < commands[i].x + commands[i].width)
                return i;
    return CLIP_NO_ACTION;
}

unsigned clip_view_row(int x, int y) {
    if (x >= LIST_X && x < LIST_X + LIST_W && y >= CONTENT_Y && y < CONTENT_Y + PANE_H)
        return (y - CONTENT_Y) / ROW_H;
    return CLIP_ROWS;
}

void clip_view_hide_pointer(void) {
    if (pointer_visible) {
        const struct graphics_image image = {saved_pointer, sizeof saved_pointer, 5, 7, 5, -1};
        graphics_blit(&screen, (struct graphics_point){cursor.x, cursor.y}, &image);
        pointer_visible = 0;
    }
}

void clip_view_pointer(int x, int y) {
    static const uint8_t arrow[] = {
        0, 255, 255, 255, 255, 0,  0, 255, 255, 255, 0, 15, 0, 255, 255, 0,   15,  15,
        0, 255, 0,   15,  15,  15, 0, 0,   15,  0,   0, 0,  0, 0,   255, 255, 255,
    };
    cursor = (struct video_rect){x, y, 5, 7};
    if (graphics_capture(&screen, &cursor, saved_pointer, 5, sizeof saved_pointer) == 0) {
        const struct graphics_image image = {arrow, sizeof arrow, 5, 7, 5, 255};
        graphics_blit(&screen, (struct graphics_point){x, y}, &image);
        pointer_visible = 1;
    }
}
