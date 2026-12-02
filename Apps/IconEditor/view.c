/**
 * @file view.c
 * @brief Draw the pixel grid and actual-size previews on planar VGA.
 */
#include "editor.h"
#include <string.h>

enum {
    BLACK,
    NAVY,
    GREEN,
    CYAN,
    RED,
    PURPLE,
    BROWN,
    SILVER,
    GRAY,
    BLUE,
    LIME,
    AQUA,
    SALMON,
    PINK,
    YELLOW,
    WHITE
};

static struct graphics_canvas screen;
static struct video_rect cursor;
static uint8_t cursor_under[49];
static int cursor_visible;

static const struct {
    const char *label;
    int x, width;
} toolbar[] = {
    [ACTION_NEW] = {"New F5", 24, 52},        [ACTION_OPEN] = {"Open F3", 80, 57},
    [ACTION_SAVE] = {"Save F2", 141, 57},     [ACTION_SAVE_AS] = {"Save As F6", 202, 73},
    [ACTION_IMPORT] = {"Import F7", 279, 68}, [ACTION_EXPORT] = {"Export F8", 351, 68},
    [ACTION_SIZE] = {"Size F4", 423, 57},     [ACTION_UNDO] = {"Undo ^Z", 484, 64},
    [ACTION_QUIT] = {"Quit Esc", 552, 64},
};

/**
 * @brief Fill one rectangle in screen coordinates.
 *
 * @param[in] x Left edge in pixels.
 * @param[in] y Top edge in pixels.
 * @param[in] width Number of columns.
 * @param[in] height Number of rows.
 * @param[in] color VGA palette index.
 */
static void fill(int x, int y, int width, int height, unsigned color) {
    const struct video_rect rect = {x, y, width, height};
    graphics_fill(&screen, &rect, color);
}

/**
 * @brief Draw a one-pixel frame.
 *
 * @param[in] x Left edge in pixels.
 * @param[in] y Top edge in pixels.
 * @param[in] width Outside width in pixels.
 * @param[in] height Outside height in pixels.
 * @param[in] color VGA palette index.
 */
static void frame(int x, int y, int width, int height, unsigned color) {
    fill(x, y, width, 1, color);
    fill(x, y + height - 1, width, 1, color);
    fill(x, y + 1, 1, height - 2, color);
    fill(x + width - 1, y + 1, 1, height - 2, color);
}

/**
 * @brief Draw a label with the system font.
 *
 * @param[in] x Left edge of the first character cell.
 * @param[in] y Top edge of the text in pixels.
 * @param[in] text NUL-terminated label.
 * @param[in] color VGA palette index.
 */
static void label(int x, int y, const char *text, unsigned color) {
    graphics_text(&screen, &graphics_default_font, (struct graphics_point){x, y}, text,
                  strlen(text), color);
}

/**
 * @brief Draw a button in its normal or selected state.
 *
 * @param[in] x Left edge of the button in pixels.
 * @param[in] y Top edge of the button in pixels.
 * @param[in] width Outside width in pixels.
 * @param[in] text NUL-terminated button label.
 * @param[in] selected Nonzero for the active color scheme.
 */
static void button(int x, int y, int width, const char *text, int selected) {
    fill(x, y, width, 22, selected ? NAVY : SILVER);
    frame(x, y, width, 22, selected ? NAVY : GRAY);
    int advance = graphics_default_font.advance;
    label(x + (width - (int)strlen(text) * advance) / 2, y + 7, text, selected ? WHITE : BLACK);
}

/**
 * @brief Append a short unsigned decimal value.
 *
 * @param[out] at Buffer with room for three bytes.
 * @param[in] value Decimal number from zero through 99.
 * @return Pointer to the terminating zero.
 */
static char *number(char *at, unsigned value) {
    if (value >= 10)
        *at++ = '0' + value / 10;
    *at++ = '0' + value % 10;
    *at = 0;
    return at;
}

int editor_view_init(void) {
    return graphics_init(&screen, VIDEO_PLANAR);
}

int editor_cell_size(const struct editor *editor) {
    unsigned longest =
        editor->image.width > editor->image.height ? editor->image.width : editor->image.height;
    unsigned cell = 288 / longest;
    return cell > 24 ? 24 : cell;
}

enum edit_action editor_toolbar_at(int x, int y) {
    if (y >= 50 && y < 72)
        for (unsigned i = 0; i < ACTION_COUNT; ++i)
            if (x >= toolbar[i].x && x < toolbar[i].x + toolbar[i].width)
                return i;
    return ACTION_COUNT;
}

void editor_draw_cell(const struct editor *editor, unsigned x, unsigned y) {
    int cell = editor_cell_size(editor);
    int left = GRID_X + x * cell, top = GRID_Y + y * cell;
    unsigned index = y * editor->image.width + x;
    unsigned color = editor->image.colors[index];
    if (editor->image.mask[index])
        fill(left, top, cell - 1, cell - 1, color);
    else {
        fill(left, top, cell - 1, cell - 1, (x + y) & 1 ? WHITE : SILVER);
        if (color)
            fill(left + cell - 7, top + cell - 7, 4, 4, color);
    }
    if (editor->image.kind == SPRITE_POINTER && x == editor->image.hot_x &&
        y == editor->image.hot_y) {
        fill(left + 1, top + 1, cell - 3, 1, PINK);
        fill(left + 1, top + 2, 1, cell - 4, PINK);
    }
    if (x == editor->x && y == editor->y)
        frame(left, top, cell - 1, cell - 1, BLUE);
}

/**
 * @brief Draw a centered or edge-clipped sprite in a preview tile.
 *
 * @param[in] editor Document to preview.
 * @param[in] tile Interior of the preview in screen pixels.
 * @param[in] background VGA index of the tile background.
 * @param[in] edge Nonzero to place the sprite anchor at the tile's top-left edge.
 */
static void preview(const struct editor *editor, struct video_rect tile, int background, int edge) {
    const struct graphics_sprite *image = &editor->image;
    struct graphics_canvas clipped = screen;
    fill(tile.x, tile.y, tile.width, tile.height, background);
    graphics_clip(&clipped, &tile);
    struct graphics_point anchor = {tile.x, tile.y};
    if (!edge) {
        anchor.x += (tile.width - image->width) / 2 + image->hot_x;
        anchor.y += (tile.height - image->height) / 2 + image->hot_y;
    }
    graphics_sprite_draw(&clipped, anchor, image);
}

void editor_draw_previews(const struct editor *editor) {
    preview(editor, (struct video_rect){376, 130, 104, 59}, WHITE, 0);
    preview(editor, (struct video_rect){500, 130, 104, 59}, NAVY, 0);
    preview(editor, (struct video_rect){376, 210, 228, 42}, GRAY, 1);
}

void editor_draw_controls(const struct editor *editor) {
    for (unsigned color = 0; color < 16; ++color) {
        int x = 376 + (color % 8) * 29, y = 286 + (color / 8) * 23;
        fill(x, y, 25, 19, color);
        frame(x, y, 25, 19, color == editor->color ? BLUE : GRAY);
        if (color == editor->color)
            frame(x + 1, y + 1, 23, 17, color < 8 ? WHITE : BLACK);
    }
    button(376, 340, 68, "Color", editor->tool == EDIT_COLOR);
    button(452, 340, 69, "Mask", editor->tool == EDIT_MASK);
    button(529, 340, 75, "Hotspot", editor->tool == EDIT_HOTSPOT);
    button(376, 375, 110, "Icon", editor->image.kind == SPRITE_ICON);
    button(494, 375, 110, "Pointer", editor->image.kind == SPRITE_POINTER);
    editor_draw_status(editor);
}

void editor_draw_status(const struct editor *editor) {
    unsigned index = editor->y * editor->image.width + editor->x;
    char pixel[24] = "Color ";
    char *suffix = number(pixel + 6, editor->image.colors[index]);
    const char *visibility = editor->image.mask[index] ? "  Visible" : "  Hidden";
    memcpy(suffix, visibility, strlen(visibility) + 1);
    fill(376, 400, 228, 12, WHITE);
    label(376, 402, pixel, BLACK);

    char position[34] = "Pixel ";
    char *at = number(position + 6, editor->x);
    *at++ = ',';
    at = number(at, editor->y);
    if (editor->image.kind == SPRITE_POINTER) {
        memcpy(at, "  Hotspot ", 10);
        at = number(at + 10, editor->image.hot_x);
        *at++ = ',';
        number(at, editor->image.hot_y);
    }
    const char *path = editor_leaf(editor->path);
    unsigned length = strlen(path);
    fill(24, 425, 592, 23, WHITE);
    frame(24, 425, 592, 23, GRAY);
    label(36, 433, position, BLACK);
    label(274, 433, editor->message, BLACK);
    graphics_text(&screen, &graphics_default_font, (struct graphics_point){472, 433}, path,
                  length > 17 ? 17 : length, BLACK);
}

void editor_draw(const struct editor *editor) {
    fill(0, 0, 640, 480, SILVER);
    fill(24, 18, 592, 24, NAVY);
    label(36, 26, "Icon Editor", WHITE);
    label(24, 458, "Ctrl+C copies bitmap   Ctrl+V pastes bitmap", BLACK);
    for (unsigned i = 0; i < ACTION_COUNT; ++i)
        button(toolbar[i].x, 50, toolbar[i].width, toolbar[i].label, 0);

    fill(24, 86, 320, 328, WHITE);
    frame(24, 86, 320, 328, GRAY);
    label(36, 98, "Pixel grid", BLACK);
    char size[7];
    char *at = number(size, editor->image.width);
    *at++ = 'x';
    number(at, editor->image.height);
    label(280, 98, size, BLACK);
    int cell = editor_cell_size(editor);
    fill(GRID_X - 1, GRID_Y - 1, editor->image.width * cell + 1, editor->image.height * cell + 1,
         GRAY);
    for (unsigned y = 0; y < editor->image.height; ++y)
        for (unsigned x = 0; x < editor->image.width; ++x)
            editor_draw_cell(editor, x, y);

    fill(364, 86, 252, 328, WHITE);
    frame(364, 86, 252, 328, GRAY);
    label(376, 98, "Actual size", BLACK);
    label(376, 118, "Light", GRAY);
    label(500, 118, "Dark", GRAY);
    frame(375, 129, 106, 61, GRAY);
    frame(499, 129, 106, 61, GRAY);
    label(376, 198, "Edge preview", GRAY);
    label(376, 272, "VGA palette", BLACK);
    label(36, 458, "Arrows move  Space edits  C/M/H tools  [ / ] colors  I/P kind", BLACK);
    editor_draw_previews(editor);
    editor_draw_controls(editor);
}

/**
 * @brief Draw the frame common to all editor dialogs.
 * @param[in] title NUL-terminated window title.
 * @param[in] height Window height in screen pixels.
 */
static void dialog_frame(const char *title, int height) {
    const struct video_rect area = {140, 180, 360, height};
    fill(144, 184, 360, height, GRAY);
    fill(area.x, area.y, area.width, area.height, SILVER);
    frame(area.x, area.y, area.width, area.height, GRAY);
    fill(141, 181, 358, 24, NAVY);
    label(152, 189, title, WHITE);
}

void editor_draw_dialog(const char *title, const struct desktop_text_field *field) {
    dialog_frame(title, 108);
    if (field) {
        unsigned first = field->cursor > 40 ? field->cursor - 40 : 0;
        unsigned visible = field->length - first;
        if (visible > 40)
            visible = 40;
        unsigned background = field->selected ? NAVY : WHITE;
        fill(152, 219, 336, 22, background);
        frame(152, 219, 336, 22, GRAY);
        graphics_text(&screen, &graphics_default_font, (struct graphics_point){158, 226},
                      field->text + first, visible, field->selected ? WHITE : BLACK);
        if (!field->selected)
            fill(158 + (field->cursor - first) * graphics_default_font.advance, 235, 5, 1, NAVY);
    }
    button(320, 252, 80, "Enter", 1);
    button(408, 252, 80, "Esc", 0);
}

/**
 * @brief Draw a format label or note within the width of the picker.
 * @param[in] x Starting screen column.
 * @param[in] y Starting screen row.
 * @param[in] text NUL-terminated text.
 * @param[in] color VGA palette index.
 */
static void format_label(int x, int y, const char *text, unsigned color) {
    unsigned count = strlen(text);
    if (count > 54)
        count = 54;
    graphics_text(&screen, &graphics_default_font, (struct graphics_point){x, y}, text, count,
                  color);
}

void editor_draw_formats(enum document_format_direction direction, unsigned first,
                         unsigned current) {
    dialog_frame(direction == DOCUMENT_IMPORT ? "Import format" : "Export format", 160);
    fill(152, FORMAT_TOP, 336, FORMAT_ROWS * FORMAT_ROW, WHITE);
    for (unsigned row = 0; row < FORMAT_ROWS; ++row) {
        const struct document_filter *filter = editor_format(direction, first + row);
        if (!filter)
            break;
        int y = FORMAT_TOP + row * FORMAT_ROW;
        int selected = first + row == current;
        if (selected)
            fill(152, y, 336, FORMAT_ROW, NAVY);
        format_label(158, y + 5, filter->label, selected ? WHITE : BLACK);
    }
    frame(152, FORMAT_TOP, 336, FORMAT_ROWS * FORMAT_ROW, GRAY);
    const struct document_filter *filter = editor_format(direction, current);
    if (filter) {
        const char *note = direction == DOCUMENT_IMPORT ? filter->import_note : filter->export_note;
        if (note)
            format_label(152, 292, note, BLACK);
    }
    button(320, FORMAT_BUTTON_Y, 80, "Enter", 1);
    button(408, FORMAT_BUTTON_Y, 80, "Esc", 0);
}

void editor_draw_transfer(const char *title, unsigned done, unsigned total) {
    if (!done) {
        dialog_frame(title, 92);
        frame(152, 219, 336, 14, GRAY);
        label(152, 244, "Esc cancels", BLACK);
    }
    unsigned width = total ? 334u * done / total : 0;
    fill(153, 220, 334, 12, WHITE);
    if (width)
        fill(153, 220, width, 12, NAVY);
}

void editor_hide_cursor(void) {
    if (!cursor_visible)
        return;
    const struct graphics_image restore = {cursor_under, sizeof cursor_under, 7, 7, 7, -1};
    graphics_blit(&screen, (struct graphics_point){cursor.x, cursor.y}, &restore);
    cursor_visible = 0;
}

void editor_show_cursor(int x, int y) {
    static const uint8_t cross[] = {255, 255, 255, 0,   255, 255, 255, 255, 255, 0,   15,  0, 255,
                                    255, 255, 0,   255, 15,  255, 0,   255, 0,   15,  15,  0, 15,
                                    15,  0,   255, 0,   255, 15,  255, 0,   255, 255, 255, 0, 15,
                                    0,   255, 255, 255, 255, 255, 0,   255, 255, 255};
    cursor = (struct video_rect){x - 3, y - 3, 7, 7};
    if (graphics_capture(&screen, &cursor, cursor_under, 7, sizeof cursor_under) == 0) {
        const struct graphics_image image = {cross, sizeof cross, 7, 7, 7, 255};
        graphics_blit(&screen, (struct graphics_point){cursor.x, cursor.y}, &image);
        cursor_visible = 1;
    }
}
