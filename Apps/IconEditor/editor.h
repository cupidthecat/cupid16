/**
 * @file editor.h
 * @brief Document state and drawing for the native icon editor.
 */
#ifndef CUPID16_ICON_EDITOR_H
#define CUPID16_ICON_EDITOR_H

#include "../Desktop/Controls/text_field.h"
#include <document_filter.h>
#include <graphics_sprite.h>

#define GRID_X 36           ///< Screen column where the first grid cell starts.
#define GRID_Y 117          ///< Screen row where the first grid cell starts.
#define FORMAT_TOP 214      ///< Screen row of the first format in the picker.
#define FORMAT_ROW 18       ///< Height of a format row in pixels.
#define FORMAT_ROWS 4       ///< Number of visible formats.
#define FORMAT_BUTTON_Y 308 ///< Screen row of the format picker's buttons.

/** @brief Tools that edit the two planes and pointer anchor independently. */
enum edit_tool {
    EDIT_COLOR,  ///< Set a palette index.
    EDIT_MASK,   ///< Show or hide pixels.
    EDIT_HOTSPOT ///< Set the pointer anchor.
};

/** @brief Toolbar actions in display order. */
enum edit_action {
    ACTION_NEW,     ///< Create an empty icon.
    ACTION_OPEN,    ///< Choose an editable file.
    ACTION_SAVE,    ///< Write to the current path.
    ACTION_SAVE_AS, ///< Choose a save destination.
    ACTION_IMPORT,  ///< Convert an external file into an editable image.
    ACTION_EXPORT,  ///< Write the image in an external format.
    ACTION_SIZE,    ///< Edit the dimensions.
    ACTION_UNDO,    ///< Restore the last recorded image.
    ACTION_QUIT,    ///< Return to the shell.
    ACTION_COUNT    ///< No toolbar action at a point.
};

/** @brief Current selection and document. */
struct editor {
    struct graphics_sprite image; ///< Editable document.
    unsigned x;                   ///< Selected column within the image.
    unsigned y;                   ///< Selected row within the image.
    unsigned color;               ///< Palette index applied by the Color tool.
    enum edit_tool tool;          ///< Operation applied by Space or the primary button.
    const char *path;             ///< Borrowed display name or pathname.
    const char *message;          ///< Borrowed status text.
};

/**
 * @brief Return the grid cell size in screen pixels.
 *
 * @param[in] editor State with valid image dimensions.
 * @return Width and height of a magnified cell in screen pixels.
 */
int editor_cell_size(const struct editor *editor);
/**
 * @brief Draw the editor, including the grid and all previews.
 *
 * @param[in] editor Document, selection and status to display.
 */
void editor_draw(const struct editor *editor);
/**
 * @brief Draw one grid cell and its selection or hotspot indicator.
 *
 * @param[in] editor Document and current selection.
 * @param[in] x Column within the image.
 * @param[in] y Row within the image.
 */
void editor_draw_cell(const struct editor *editor, unsigned x, unsigned y);
/**
 * @brief Refresh the previews after a pixel or hotspot changes.
 *
 * @param[in] editor Document to render at actual size.
 */
void editor_draw_previews(const struct editor *editor);
/**
 * @brief Refresh the selected color, tool, coordinates and document status.
 *
 * @param[in] editor Document and active controls.
 */
void editor_draw_controls(const struct editor *editor);
/**
 * @brief Refresh the current pixel coordinates and document status.
 *
 * @param[in] editor Current selection and message.
 */
void editor_draw_status(const struct editor *editor);
/**
 * @brief Draw the confirmation or text entry dialog.
 *
 * @param[in] title Prompt in the dialog title bar.
 * @param[in] field Active input field, or NULL for a confirmation.
 */
void editor_draw_dialog(const char *title, const struct desktop_text_field *field);
/**
 * @brief Draw available formats and highlight the current row.
 * @param[in] direction Operation offered by the picker.
 * @param[in] first Ordinal of the first visible format.
 * @param[in] current Ordinal of the selected format.
 */
void editor_draw_formats(enum document_format_direction direction, unsigned first,
                         unsigned current);
/**
 * @brief Report progress of an import or export on the screen.
 * @param[in] title Name of the ongoing conversion.
 * @param[in] done Completed scanlines.
 * @param[in] total Scanlines to convert, up to SPRITE_LIMIT.
 */
void editor_draw_transfer(const char *title, unsigned done, unsigned total);
/**
 * @brief Return the toolbar action under a screen point, or ACTION_COUNT.
 *
 * @param[in] x Horizontal screen coordinate.
 * @param[in] y Vertical screen coordinate.
 * @return The hit action, or ACTION_COUNT outside the toolbar.
 */
enum edit_action editor_toolbar_at(int x, int y);
/**
 * @brief Prepare the drawing canvas after activating planar graphics.
 *
 * @return Zero on success or -1 with errno set.
 */
int editor_view_init(void);
/** @brief Restore the pixels covered by the editor's mouse cursor. */
void editor_hide_cursor(void);
/**
 * @brief Save pixels under the mouse and draw its cursor.
 *
 * @param[in] x Horizontal cursor center in screen pixels.
 * @param[in] y Vertical cursor center in screen pixels.
 */
void editor_show_cursor(int x, int y);

/**
 * @brief Open a complete editable file and validate it before changing the image.
 *
 * @param[out] image Receives a decoded image on success.
 * @param[in] path Path to a regular C16I file.
 * @return Zero on success or -1 with errno set.
 */
int editor_read(struct graphics_sprite *image, const char *path);
/**
 * @brief Save an editable image atomically, replacing an existing file if authorized.
 *
 * @param[in] image Image to encode.
 * @param[in] path Path to the destination file.
 * @param[in] replace Nonzero to allow replacing a regular file.
 * @return Zero on success or -1 with errno set.
 */
int editor_write(const struct graphics_sprite *image, const char *path, int replace);
/**
 * @brief Find a registered converter available to Icon Editor.
 * @param[in] direction Import or export.
 * @param[in] index Zero-based position in the filtered list.
 * @return Borrowed filter, or null at the end of the list.
 */
const struct document_filter *editor_format(enum document_format_direction direction,
                                            unsigned index);
/**
 * @brief Import an external file with escape-to-cancel progress.
 * @param[in] format Converter selected by the picker.
 * @param[in] path Input file.
 * @param[out] image Receives the converted image on success.
 * @return Zero on success or -1 with errno set.
 */
int editor_import(const struct document_filter *format, const char *path,
                  struct graphics_sprite *image);
/**
 * @brief Export the current image without modifying its editable file.
 * @param[in] format Converter selected by the picker.
 * @param[in] path Output file.
 * @param[in] image Editable image to export.
 * @param[in] current Borrowed descriptor of an approved replacement, or -1.
 * @return Zero on success or -1 with errno set.
 */
int editor_export(const struct document_filter *format, const char *path,
                  const struct graphics_sprite *image, int current);
/**
 * @brief Resize the image, preserving the overlapping portion of both planes.
 *
 * @param[in,out] image Image to resize from its upper-left corner.
 * @param[in] width New width from 1 through SPRITE_LIMIT.
 * @param[in] height New height from 1 through SPRITE_LIMIT.
 */
void editor_resize(struct graphics_sprite *image, unsigned width, unsigned height);
/**
 * @brief Compare the editable parts of two images.
 *
 * @param[in] a First valid image.
 * @param[in] b Second valid image.
 * @return Nonzero if the dimensions, kind, hotspot and both planes agree.
 */
int editor_equal(const struct graphics_sprite *a, const struct graphics_sprite *b);
/**
 * @brief Find the final component of a native pathname.
 *
 * @param[in] path NUL-terminated pathname.
 * @return Borrowed pointer into path, possibly at its terminator.
 */
const char *editor_leaf(const char *path);

#endif
