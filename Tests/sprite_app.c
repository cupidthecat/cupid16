/**
 * @file sprite_app.c
 * @brief Verify the SDK draws edited bundle sprites at VGA coordinates.
 */
#include <graphics_sprite.h>
#include <string.h>
#include <unistd.h>

/**
 * @brief Check one physical VGA pixel.
 *
 * @param[in] x Horizontal screen coordinate.
 * @param[in] y Vertical screen coordinate.
 * @param[in] color Expected palette index.
 * @return Nonzero if the read succeeded and the index matches.
 */
static int pixel(unsigned x, unsigned y, uint8_t color) {
    const struct video_row row = {x, y, 1};
    uint8_t actual;
    return video_read_row(&row, &actual) == 0 && actual == color;
}

/**
 * @brief Load the edited sprite and check both planes and its logical anchor.
 *
 * @param[in] path Path to the generated bundle.
 * @param[in] id Resource ID assigned by the host test.
 * @param[out] image Destination for the decoded sprite.
 * @return Nonzero if the image matches its expected data.
 */
static int load(const char *path, uint16_t id, struct graphics_sprite *image) {
    static const uint8_t colors[] = {2, 0, 0, 0, 4, 0, 0, 0, 4};
    static const uint8_t mask[] = {1, 0, 0, 0, 1, 0, 0, 0, 0};
    unsigned hotspot = id == 2;
    return graphics_sprite_load(image, path, id) == 0 && image->kind == id && image->width == 3 &&
           image->height == 3 && image->hot_x == hotspot && image->hot_y == hotspot &&
           !memcmp(image->colors, colors, sizeof colors) && !memcmp(image->mask, mask, sizeof mask);
}

/**
 * @brief Draw a sprite at the same visual origin on light and dark backgrounds.
 *
 * @param[in] canvas Planar canvas covering the screen.
 * @param[in] image Image to place in both tiles.
 * @param[in] y First row of the sprite in the tiles.
 * @return Nonzero if both previews match.
 */
static int tiles(const struct graphics_canvas *canvas, const struct graphics_sprite *image,
                 unsigned y) {
    const unsigned origin[] = {20, 68}, background[] = {15, 1};
    for (unsigned i = 0; i < 2; ++i) {
        const struct video_rect tile = {origin[i] - 2, y - 2, 12, 12};
        const struct graphics_point anchor = {origin[i] + image->hot_x, y + image->hot_y};
        if (graphics_fill(canvas, &tile, background[i]) < 0 ||
            graphics_sprite_draw(canvas, anchor, image) < 0 || !pixel(origin[i], y, 2) ||
            !pixel(origin[i] + 1, y + 1, 4) || !pixel(origin[i] + 2, y + 2, background[i]) ||
            !pixel(origin[i] - 1, y, background[i]))
            return 0;
    }
    return 1;
}

/**
 * @brief Exercise the generated bundle and report which stage failed.
 *
 * @param[in] argc Number of shell arguments including the program name.
 * @param[in] argv Program name and path to the generated bundle.
 * @return Zero when the bundle and VGA samples match, or a failure code from 1 through 6.
 */
int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    static struct graphics_sprite icon, pointer;
    if (!load(argv[1], 1, &icon) || !load(argv[1], 2, &pointer))
        return 2;
    uint8_t data[SPRITE_FILE_BYTES];
    int size = graphics_sprite_encode(&pointer, data, sizeof data);
    if (size < 0)
        return 3;
    data[6] = 33;
    if (graphics_sprite_decode(&pointer, data, size) == 0 || pointer.width != 3)
        return 4;
    if (video_mode(VIDEO_PLANAR) < 0)
        return 5;
    struct graphics_canvas canvas;
    int ok = graphics_init(&canvas, VIDEO_PLANAR) == 0 &&
             graphics_fill(&canvas, &(struct video_rect){0, 0, 640, 480}, 8) == 0 &&
             tiles(&canvas, &icon, 20) && tiles(&canvas, &pointer, 68) &&
             graphics_sprite_draw(&canvas, (struct graphics_point){0, 0}, &pointer) == 0 &&
             graphics_sprite_draw(&canvas, (struct graphics_point){639, 479}, &icon) == 0 &&
             pixel(0, 0, 4) && pixel(1, 0, 8) && pixel(0, 1, 8) && pixel(1, 1, 8) &&
             pixel(639, 479, 2) && pixel(638, 479, 8) && pixel(639, 478, 8) && pixel(0, 479, 8);
    video_mode(VIDEO_RESTORE);
    if (!ok)
        return 6;
    static const char message[] = "Sprite palette, mask, hotspot and clipping passed.\n";
    write(STDOUT_FILENO, message, sizeof message - 1);
    return 0;
}
