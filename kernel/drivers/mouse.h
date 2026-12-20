/** @file Microsoft serial mouse events from COM1. */
#ifndef CUPID_MOUSE_H
#define CUPID_MOUSE_H
#include "system.h"

typedef struct {
    signed char dx, dy;
    byte left;
} MouseEvent;

void serial_mouse_open(void);
void serial_mouse_close(void);
/* Return one for an event, zero to wait, or -1 if input was lost. */
int serial_mouse_read(MouseEvent *event);
#endif
