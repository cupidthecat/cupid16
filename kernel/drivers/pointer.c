/** @file Share one mouse position across the desktop and text consoles. */
#include "pointer.h"
#include "mouse.h"

word mouse_x = 320, mouse_y = 240;
static byte received, held;

void mouse_open(void)
{
    held = 0;
    serial_mouse_open();
}

void mouse_close(void)
{
    serial_mouse_close();
}

static word move(word position, signed char delta, int last)
{
    int next = (int)position + delta;
    if (next < 0)
        return 0;
    return next > last ? (word)last : (word)next;
}

/* The pointer covers a stable screen only while waiting. Restore its saved
   background before returning control for a redraw, scroll or mode change. */
word mouse_wait(void (*paint)(int show), word ticks)
{
    MouseEvent event;
    word start = ticks ? mouse_ticks() : 0, result = 0;
    int drawn = 0;
    for (;;) {
        int state;
        if (key_ready()) {
            result = key();
            break;
        }
        while ((state = serial_mouse_read(&event)) != 0) {
            word x, y;
            int press;
            if (state < 0) {
                held = 0;
                continue;
            }
            x = move(mouse_x, event.dx, 639);
            y = move(mouse_y, event.dy, 479);
            press = event.left && !held;
            held = event.left;
            received = 1;
            if (drawn && (x != mouse_x || y != mouse_y || press)) {
                paint(0);
                drawn = 0;
            }
            mouse_x = x;
            mouse_y = y;
            if (press)
                return POINTER_CLICK;
        }
        if (ticks && (word)(mouse_ticks() - start) >= ticks)
            break;
        if (!drawn && received) {
            paint(1);
            drawn = 1;
        }
        sleep_tick();
    }
    if (drawn)
        paint(0);
    return result;
}
