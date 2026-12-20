/** @file Console commands shared by the hard disk and rescue shells. */
#include "heap.h"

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
    word n = 0, c;
    int overflow = 0;
    for (;;) {
        c = key() & 255;
        if (c == 3 || c == 27) {
            print("^C\n");
            return 0;
        }
        if (c == 13) {
            print("\n");
            line[n] = 0;
            if (overflow)
                print("Line too long\n");
            return !overflow;
        }
        if (overflow)
            continue;
        if (c == 8 && n) {
            print("\b \b");
            --n;
        } else if (c >= 32 && c < 127) {
            if (n + 1 >= LINE)
                overflow = 1;
            else {
                line[n++] = c;
                putch(c);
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
