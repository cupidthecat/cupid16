/** @file VGA controls and document commands. */
#ifndef CUPID_DESK_H
#define CUPID_DESK_H
#include "system.h"

#define BLACK 0
#define NAVY 1
#define TEAL 3
#define SILVER 7
#define GRAY 8
#define RED 12
#define GOLD 14
#define WHITE 15
#define UP 0x48
#define DOWN 0x50
#define F2 0x3c
#define F3 0x3d
#define F4 0x3e
#define PAGE_UP 0x49
#define PAGE_DOWN 0x51

word video(word mode);
void span(word offset, word bytes, word height, word masks, word color);
void glyph(word offset, word ch, word color);
void trace(const char *s);

void box(word x, word y, word w, word h, word color);
void label(word col, word y, word color, const char *s);
void value(word col, word y, word color, dword n);
void frame(word x, word y, word w, word h);
void edit(char *path, const char *name, const Node *source, int viewing);
void draw_folder(void);
int prompt_name(char *name);
#endif
