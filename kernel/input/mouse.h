/** @file The Files pointer and Microsoft serial mouse input. */
#ifndef CUPID_MOUSE_H
#define CUPID_MOUSE_H
#include "system.h"

extern word mouse_x, mouse_y;
word mouse_ticks(void);
void mouse_open(void);
void mouse_close(void);
int mouse_press(void);
void mouse_hide(void);
void mouse_show(void);
#endif
