/** @file Mouse coordinates and keyboard or pointer waits for system screens. */
#ifndef CUPID_POINTER_H
#define CUPID_POINTER_H
#include "system.h"

#define POINTER_CLICK 0xffffU

extern word mouse_x, mouse_y;
word mouse_ticks(void);
void mouse_open(void);
void mouse_close(void);
word mouse_wait(void (*paint)(int show), word ticks);
word mouse_wait_vga(word ticks);
word mouse_wait_text(void);
word mouse_cell(void);

word text_position(void);
void text_at(word cell);
void text_char(word cell, word ch);
#endif
