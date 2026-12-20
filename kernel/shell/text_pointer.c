/** @file Highlight the pointer's cell without leaving 80-column text mode. */
#include "pointer.h"

word text_attribute(word cell, word value);

word mouse_cell(void)
{
    return (mouse_y * 25 / 480) * 80 + mouse_x / 8;
}

static void paint(int show)
{
    static word saved;
    if (show)
        saved = text_attribute(mouse_cell(), 0x30);
    else
        text_attribute(mouse_cell(), saved);
}

word mouse_wait_text(void)
{
    return mouse_wait(paint, 0);
}
