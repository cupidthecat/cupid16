/** @file Decode serial mouse packets and draw a clipped VGA arrow. */
#include "desk.h"
#include "mouse.h"

#define ARROW_WIDTH 10
#define ARROW_HEIGHT 14

word mouse_x = 320, mouse_y = 240;
static byte received, drawn, held, bytes, height;
static byte packet[2], length;

void mouse_uart_open(void);
void mouse_uart_close(void);
int mouse_uart_read(void);
void cursor_backing(word offset, word width, word height, int restore);

void mouse_open(void)
{
    length = held = 0;
    mouse_uart_open();
}

void mouse_close(void)
{
    mouse_hide();
    mouse_uart_close();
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
    int ch;
    while ((ch = mouse_uart_read()) != -1) {
        word x, y;
        byte button;
        if (ch == -2) {
            length = held = 0;
            continue;
        }
        if (ch & 0x40) {
            packet[0] = (byte)ch;
            length = 1;
            continue;
        }
        if (!length)
            continue;
        if (length == 1) {
            packet[1] = (byte)ch;
            length = 2;
            continue;
        }
        length = 0;
        x = move(mouse_x, (signed char)(((packet[0] & 3) << 6) | packet[1]), 639);
        y = move(mouse_y, (signed char)(((packet[0] & 12) << 4) | ch), 479);
        if (x != mouse_x || y != mouse_y) {
            mouse_hide();
            mouse_x = x;
            mouse_y = y;
        }
        received = 1;
        button = packet[0] & 0x20;
        if (button && !held) {
            held = button;
            return 1;
        }
        held = button;
    }
    return 0;
}
