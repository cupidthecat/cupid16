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
#define PAGE_UP 0x49
#define PAGE_DOWN 0x51

word video(word mode);
void span(word offset, word bytes, word height, word masks, word color);
void glyph(word offset, word ch, word color);
void trace(const char *s);

static Entry items[16];
static word types[16];
static dword sizes[16];
static word count;
static word selected;

static void box(word x, word y, word w, word h, word color)
{
    word end, masks;
    if (!w || !h || x >= 640 || y >= 480 || w > 640 - x || h > 480 - y)
        return;
    end = x + w - 1;
    masks = (255 >> (x & 7)) | (0xff00U << (7 - (end & 7)));
    span(y * 80 + x / 8, end / 8 - x / 8 + 1, h, masks, color);
}

static void label(word col, word y, word color, const char *s)
{
    while (*s && col < 80 && y <= 464)
        glyph(y * 80 + col++, (byte)*s++, color);
}

static void value(word col, word y, word color, dword n)
{
    dword place = 100000UL;
    word i, digit, started = 0;
    static const dword places[] = {10000UL, 1000UL, 100UL, 10UL, 1UL, 0};
    for (i = 0; i < 6; ++i) {
        digit = 0;
        while (n >= place) {
            n -= place;
            ++digit;
        }
        if (digit || started || i == 5) {
            glyph(y * 80 + col + i, '0' + digit, color);
            started = 1;
        }
        place = places[i];
    }
}

static void frame(word x, word y, word w, word h)
{
    box(x + 5, y + 5, w, h, BLACK);
    box(x, y, w, h, WHITE);
    box(x + 2, y + 2, w - 2, h - 2, GRAY);
    box(x + 2, y + 2, w - 4, h - 4, SILVER);
    box(x + 4, y + 4, w - 8, 24, NAVY);
}

static void icon(word y, int folder)
{
    if (folder) {
        box(64, y + 2, 8, 4, BLACK);
        box(64, y + 4, 18, 12, BLACK);
        box(65, y + 3, 6, 3, GOLD);
        box(65, y + 5, 16, 10, GOLD);
        box(65, y + 6, 16, 1, WHITE);
    } else {
        box(66, y + 1, 12, 15, BLACK);
        box(67, y + 2, 10, 13, WHITE);
        box(69, y + 5, 6, 1, GRAY);
        box(69, y + 8, 6, 1, GRAY);
        box(69, y + 11, 4, 1, GRAY);
    }
}

static void row(word i)
{
    word y = 110 + 18 * i;
    word ink = selected == i ? WHITE : BLACK;
    int folder = types[i] == DIR_NODE;
    box(53, y, 534, 18, selected == i ? NAVY : WHITE);
    icon(y, folder);
    label(12, y + 1, ink, items[i].name);
    label(48, y + 1, ink, folder ? "Folder" : "File");
    if (!folder)
        value(65, y + 1, ink, sizes[i]);
}

static int scan(const char *path)
{
    Node node;
    word i;
    if (!lookup(path, &node) || node.type != DIR_NODE ||
        !read_block(&node, 0, items))
        return 0;
    count = 0;
    for (i = 0; i < 16; ++i) {
        if (!items[i].ino)
            continue;
        if (items[i].name[NAME_SIZE - 1] || !inode(items[i].ino, &node))
            return 0;
        if (count != i)
            items[count] = items[i];
        types[count] = node.type;
        sizes[count++] = node.size;
    }
    if (selected >= count)
        selected = 0;
    return 1;
}

static void draw(const char *path)
{
    word i, len = 0;
    box(0, 0, 640, 480, TEAL);
    box(0, 0, 640, 26, WHITE);
    box(0, 26, 640, 1, BLACK);
    glyph(5 * 80 + 2, 3, RED);
    label(4, 5, BLACK, "Cupid16");
    label(15, 5, BLACK, "Files");
    label(64, 5, BLACK, "F2  Terminal");
    frame(40, 48, 560, 380);
    while (path[len])
        ++len;
    label(7, 56, WHITE, "Files");
    label(15, 56, WHITE, len > 56 ? path + len - 56 : path);
    label(12, 84, BLACK, "Name");
    label(48, 84, BLACK, "Kind");
    label(66, 84, BLACK, "Bytes");
    box(51, 106, 538, 294, GRAY);
    box(53, 108, 534, 290, WHITE);
    for (i = 0; i < count; ++i)
        row(i);
    if (!count)
        label(27, 234, GRAY, "This folder is empty.");
    value(3, 405, BLACK, count);
    label(10, 405, BLACK, count == 1 ? "item" : "items");
    label(7, 450, WHITE, "Up/Down  Select      Enter  Open      Backspace  Parent folder");
    trace("cupid-desk ");
    trace(path);
    trace("\n");
}

/* Keep one disk block and the offsets of previous pages. */
static int view(word item)
{
    Node node;
    byte buf[SECTOR];
    dword pages[128], pos;
    word page = 0, cached = 0xffff, k, x, y, index, ch;
    if (!inode(items[item].ino, &node))
        return 0;
    pages[0] = 0;
    frame(56, 66, 528, 352);
    label(9, 74, WHITE, items[item].name);
    label(10, 394, BLACK, "PgUp / PgDn   Turn page             Esc   Close");
    for (;;) {
        box(66, 102, 508, 286, WHITE);
        x = 0;
        y = 0;
        pos = pages[page];
        while (pos < node.size && y < 17) {
            index = (word)(pos >> 9);
            if (index != cached) {
                if (!read_block(&node, index, buf))
                    return 0;
                cached = index;
            }
            ch = buf[(word)pos & 511];
            ++pos;
            if (ch == '\r')
                continue;
            if (ch == '\n' || x == 60) {
                x = 0;
                ++y;
                if (ch == '\n')
                    continue;
                if (y == 17) {
                    --pos;
                    break;
                }
            }
            glyph((110 + y * 16) * 80 + 10 + x++, ch >= 32 && ch < 127 ? ch : '.', BLACK);
        }
        trace("Viewing ");
        trace(items[item].name);
        trace("\n");
        k = key() >> 8;
        if (k == 1 || k == 0x1c)
            return 1;
        if (k == PAGE_DOWN && pos < node.size && page < 127)
            pages[++page] = pos;
        if (k == PAGE_UP && page)
            --page;
    }
}

int desktop(char *cwd)
{
    word k, old;
    char path[LINE];
    selected = 0;
    if (video(0x12) != 0x12)
        goto failed;
    for (;;) {
        if (!scan(cwd))
            goto failed;
        draw(cwd);
        for (;;) {
            k = key() >> 8;
            old = selected;
            if (k == F2) {
                video(3);
                return 1;
            }
            if (k == UP && selected)
                --selected;
            if (k == DOWN && selected + 1 < count)
                ++selected;
            if (old != selected) {
                row(old);
                row(selected);
            }
            if (k == 0x0e) {
                if (!path_for("..", path))
                    goto failed;
                copy(cwd, path);
                selected = 0;
                break;
            }
            if (k == 0x1c && count) {
                if (types[selected] == DIR_NODE) {
                    if (!path_for(items[selected].name, path))
                        goto failed;
                    copy(cwd, path);
                    selected = 0;
                } else if (!view(selected))
                    goto failed;
                break;
            }
        }
    }
failed:
    video(3);
    return 0;
}
