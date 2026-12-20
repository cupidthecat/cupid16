/** @file Console commands shared by the hard disk and rescue shells. */
#include "heap.h"
#include "keyboard.h"
#include "pointer.h"

#define TEXT_COLUMNS 80
#define TEXT_CELLS (TEXT_COLUMNS * 25)

void memory(word conventional)
{
    dword free_bytes, largest;
    heap_stats(&free_bytes, &largest);
    number(conventional);
    print(" KiB conventional, ");
    number(free_bytes);
    print(" bytes free, ");
    number(largest);
    print(" largest block\n");
}

int readline(char *line)
{
    word origin = text_position(), n = 0, mark = 0;
    int overflow = 0;
    for (;;) {
        word event = mouse_wait_text(), scan = event >> 8;
        byte c = (byte)event;
        if (event == POINTER_CLICK) {
            word cell = mouse_cell();
            if (cell >= origin && cell <= origin + n) {
                mark = cell - origin;
                text_at(cell);
            }
            continue;
        }
        if (c == 3 || c == 27) {
            if (mark != n)
                text_at(origin + n);
            print("^C\n");
            return 0;
        }
        if (c == 13) {
            if (mark != n)
                text_at(origin + n);
            print("\n");
            line[n] = 0;
            if (overflow)
                print("Line too long\n");
            return !overflow;
        }
        if (overflow)
            continue;
        if (!c && (scan == LEFT || scan == RIGHT || scan == HOME || scan == END)) {
            if (scan == LEFT && mark)
                --mark;
            if (scan == RIGHT && mark < n)
                ++mark;
            if (scan == HOME)
                mark = 0;
            if (scan == END)
                mark = n;
            text_at(origin + mark);
        } else if ((c == 8 && mark) || (!c && scan == DEL && mark < n)) {
            word i;
            mark -= c == 8;
            --n;
            for (i = mark; i < n; ++i) {
                line[i] = line[i + 1];
                text_char(origin + i, (byte)line[i]);
            }
            text_char(origin + n, ' ');
            text_at(origin + mark);
        } else if (c >= 32 && c < 127) {
            if (n + 1 >= LINE)
                overflow = 1;
            else if (mark == n) {
                line[n++] = c;
                ++mark;
                putch(c);
                if (origin + n == TEXT_CELLS)
                    origin -= TEXT_COLUMNS;
            } else {
                word i;
                for (i = n; i > mark; --i)
                    line[i] = line[i - 1];
                line[mark] = c;
                /* The BIOS scrolls when the write fills the last cell. */
                if (origin + n == TEXT_CELLS - 1) {
                    text_at(TEXT_CELLS - 1);
                    putch((byte)line[n]);
                    origin -= TEXT_COLUMNS;
                }
                for (i = mark; i <= n; ++i)
                    text_char(origin + i, (byte)line[i]);
                ++n;
                text_at(origin + ++mark);
            }
        }
    }
}

int list(const Node *node)
{
    Entry entries[16];
    word i;
    if (node->type != DIR_NODE || !read_block(node, 0, entries)) {
        print("Cannot read directory\n");
        return 0;
    }
    for (i = 0; i < 16; ++i) {
        if (entries[i].ino && !entries[i].name[NAME_SIZE - 1]) {
            print(entries[i].name);
            print("\n");
        }
    }
    return 1;
}

int cat(const Node *node)
{
    byte buf[SECTOR];
    dword left = node->size;
    word i = 0, j, sum = 0;
    while (left) {
        word n = left > SECTOR ? SECTOR : (word)left;
        if (!read_block(node, i++, buf)) {
            print("File read error\n");
            return 0;
        }
        sum = checksum(sum, buf, n);
        for (j = 0; j < n; ++j) {
            if (buf[j] == '\n')
                putch('\r');
            putch(buf[j]);
        }
        left -= n;
    }
    if (sum != node->sum) {
        print("File checksum error\n");
        return 0;
    }
    return 1;
}
