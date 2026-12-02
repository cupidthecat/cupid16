/**
 * @file convert.c
 * @brief Register the editor's image filters and service cancellation during conversion.
 */
#include "editor.h"

#include <graphics_bmp.h>

/** @brief Formats compatible with the editor's image representation. */
static const struct document_filter *const formats[] = {&graphics_bmp_filter};
static const struct document_filter_set filters = {formats, sizeof formats / sizeof formats[0]};

/**
 * @brief Update the progress display and check for Escape.
 * @param[in] context Title of the progress dialog.
 * @param[in] done Completed rows.
 * @param[in] total Total rows.
 * @return Nonzero if Escape was pressed.
 */
static int progress(void *context, uint16_t done, uint16_t total) {
    editor_draw_transfer(context, done, total);
    struct video_key key;
    while (video_poll_key(&key) > 0)
        if (key.character == 27)
            return 1;
    return 0;
}

const struct document_filter *editor_format(enum document_format_direction direction,
                                            unsigned index) {
    return document_filter_at(&filters, direction, index);
}

int editor_import(const struct document_filter *format, const char *path,
                  struct graphics_sprite *image) {
    return document_filter_import(&filters, format, path, image, progress, "Importing image");
}

int editor_export(const struct document_filter *format, const char *path,
                  const struct graphics_sprite *image, int current) {
    return document_filter_export(&filters, format, path, image, current, progress,
                                  "Exporting image");
}
