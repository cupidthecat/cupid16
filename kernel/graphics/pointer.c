/** @file Track the Files pointer and draw a clipped VGA arrow. */
#include "desk.h"
#include "pointer.h"
#include "../drivers/mouse.h"

#define ARROW_WIDTH 10
#define ARROW_HEIGHT 14

word mouse_x = 320, mouse_y = 240;
static byte received, drawn, held, bytes, height;

void cursor_backing(word offset, word width, word height, int restore);

void mouse_open(void)
{
    held = 0;
    serial_mouse_open();
}

void mouse_close(void)
{
    mouse_hide();
    serial_mouse_close();
}

void mouse_hide(void)
{
    if (drawn) {
        cursor_backing(mouse_y * 80 + mouse_x / 8, bytes, height, 1);
        drawn = 0;
    }
}

static void arrow_row(word y, word x, word width, word color)
{
    x += mouse_x;
    if (x < 640) {
        if (width > 640 - x)
            width = 640 - x;
        box(x, mouse_y + y, width, 1, color);
    }
}

void mouse_show(void)
{
    word i;
    static const byte outline[][2] = {
        {0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}, {0, 6}, {0, 7}, {0, 8},
        {0, 9}, {0, 10}, {0, 7}, {0, 8}, {4, 4}, {5, 2}
    };
    static const byte fill[][2] = {
        {0, 0}, {0, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6},
        {1, 7}, {1, 4}, {1, 1}, {5, 2}, {5, 2}, {0, 0}
    };
    if (!received || drawn)
        return;
    bytes = ((mouse_x & 7) + ARROW_WIDTH + 7) / 8;
    if (bytes > 80 - mouse_x / 8)
        bytes = 80 - mouse_x / 8;
    height = 480 - mouse_y < ARROW_HEIGHT ? 480 - mouse_y : ARROW_HEIGHT;
    cursor_backing(mouse_y * 80 + mouse_x / 8, bytes, height, 0);
    for (i = 0; i < height; ++i) {
        arrow_row(i, outline[i][0], outline[i][1], BLACK);
        if (fill[i][1])
            arrow_row(i, fill[i][0], fill[i][1], WHITE);
    }
    drawn = 1;
}

static word move(word position, signed char delta, int last)
{
    int next = (int)position + delta;
    if (next < 0)
        return 0;
    return next > last ? (word)last : (word)next;
}

/* Drain motion up to the next left-button press. Keep the click's position
   even when later motion has already arrived in the UART queue. */
int mouse_press(void)
{
    MouseEvent event;
    int result;
    while ((result = serial_mouse_read(&event)) != 0) {
        word x, y;
        if (result < 0) {
            held = 0;
            continue;
        }
        x = move(mouse_x, event.dx, 639);
        y = move(mouse_y, event.dy, 479);
        if (x != mouse_x || y != mouse_y) {
            mouse_hide();
            mouse_x = x;
            mouse_y = y;
        }
        received = 1;
        if (event.left && !held) {
            held = event.left;
            return 1;
        }
        held = event.left;
    }
    return 0;
}
