/** @file Save the VGA pixels under the mouse arrow and paint the sprite. */
#include "pointer.h"

#define ARROW_WIDTH 13
#define ARROW_HEIGHT 20

void cursor_backing(word offset, word width, word height, int restore);
void cursor_draw(word offset, word shift, word width, word height);

static void paint(int show)
{
    word offset = mouse_y * 80 + mouse_x / 8;
    word width = ((mouse_x & 7) + ARROW_WIDTH + 7) / 8;
    word height = 480 - mouse_y;
    if (width > 80 - mouse_x / 8)
        width = 80 - mouse_x / 8;
    if (height > ARROW_HEIGHT)
        height = ARROW_HEIGHT;
    cursor_backing(offset, width, height, !show);
    if (show)
        cursor_draw(offset, mouse_x & 7, width, height);
}

word mouse_wait_vga(word ticks)
{
    return mouse_wait(paint, ticks);
}
