/** @file Decode Microsoft serial mouse packets. */
#include "mouse.h"

static byte packet[2], length;

void mouse_uart_open(void);
int mouse_uart_read(void);

void serial_mouse_open(void)
{
    length = 0;
    mouse_uart_open();
}

int serial_mouse_read(MouseEvent *event)
{
    int ch;
    while ((ch = mouse_uart_read()) >= 0) {
        if (ch & 0x40) {
            packet[0] = (byte)ch;
            length = 1;
        } else if (length == 1) {
            packet[1] = (byte)ch;
            length = 2;
        } else if (length == 2) {
            length = 0;
            event->dx = (signed char)(((packet[0] & 3) << 6) | packet[1]);
            event->dy = (signed char)(((packet[0] & 12) << 4) | ch);
            event->left = packet[0] & 0x20;
            return 1;
        }
    }
    if (ch == -2) {
        length = 0;
        return -1;
    }
    return 0;
}
