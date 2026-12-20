/** @file Browse native directories on the VGA desktop. */
#include "desk.h"
#include "../graphics/pointer.h"

static Entry items[16];
static word types[16];
static dword sizes[16];
static word count;
static word selected;
static word last_click, click_tick;

void box(word x, word y, word w, word h, word color)
{
    word end, masks;
    if (!w || !h || x >= 640 || y >= 480 || w > 640 - x || h > 480 - y)
        return;
    end = x + w - 1;
    masks = (255 >> (x & 7)) | (0xff00U << (7 - (end & 7)));
    span(y * 80 + x / 8, end / 8 - x / 8 + 1, h, masks, color);
}

void label(word col, word y, word color, const char *s)
{
    while (*s && col < 80 && y <= 464)
        glyph(y * 80 + col++, (byte)*s++, color);
}

void value(word col, word y, word color, dword n)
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

void frame(word x, word y, word w, word h)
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
    label(48, y + 1, ink, folder ? "Folder" : program_name(items[i].name) ? "Program" : "File");
    if (!folder)
        value(65, y + 1, ink, sizes[i]);
}

static int scan(const char *path)
{
    Node node;
    word i;
    if (!lookup(path, &node) || node.type != DIR_NODE || !read_block(&node, 0, items))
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

static const char *folder;

void draw_folder(void)
{
    const char *path = folder;
    word i, len = 0;
    box(0, 0, 640, 480, TEAL);
    box(0, 0, 640, 26, WHITE);
    box(0, 26, 640, 1, BLACK);
    glyph(5 * 80 + 2, 3, RED);
    label(4, 5, BLACK, "Cupid16");
    label(15, 5, BLACK, "Files");
    label(28, 5, BLACK, "F3  Edit     F4  New text");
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

static char *filename(char *path)
{
    char *name = path;
    while (*path)
        if (*path++ == '/')
            name = path;
    return name;
}

static int select_name(const char *name)
{
    word i;
    for (i = 0; i < count; ++i)
        if (equal(items[i].name, name)) {
            selected = i;
            return 1;
        }
    return 0;
}

/* Start in the document's directory. Save As and F2 use this same folder. */
int edit_path(char *cwd, char *path)
{
    char saved[LINE], *name = filename(path);
    Node node;
    int exists, opened = 0;
    if (name == path + 1) {
        print("Choose a file inside a folder\n");
        return 0;
    }
    copy(saved, cwd);
    name[-1] = 0;
    copy(cwd, path);
    name[-1] = '/';
    folder = cwd;
    selected = 0;
    if (!scan(cwd)) {
        print("Cannot read directory\n");
        goto done;
    }
    exists = select_name(name);
    if (exists && (types[selected] != FILE_NODE || !inode(items[selected].ino, &node))) {
        print("Cannot open file\n");
        goto done;
    }
    if (video(0x12) == 0x12) {
        draw_folder();
        edit(path, name, exists ? &node : 0, 0);
        opened = 1;
    }
    video(3);
done:
    copy(cwd, saved);
    return opened;
}

static word click_key(void)
{
    word item, now;
    if (mouse_y < 26) {
        last_click = 16;
        if (mouse_x >= 512 && mouse_x < 608)
            return F2;
        if (mouse_x >= 224 && mouse_x < 288)
            return F3;
        if (mouse_x >= 328 && mouse_x < 424)
            return F4;
    }
    if (mouse_x >= 53 && mouse_x < 587 && mouse_y >= 110) {
        item = (mouse_y - 110) / 18;
        if (item < count) {
            now = mouse_ticks();
            selected = item;
            if (last_click == item && (word)(now - click_tick) <= 8) {
                last_click = 16;
                return 0x1c;
            }
            last_click = item;
            click_tick = now;
            return 0;
        }
    }
    last_click = 16;
    return 0;
}

int desktop(char *cwd)
{
    word k, old;
    Node source;
    char name[NAME_SIZE];
    char path[LINE];
    folder = cwd;
    selected = 0;
    if (video(0x12) != 0x12)
        goto failed;
    mouse_open();
    name[0] = 0;
    for (;;) {
        if (!scan(cwd))
            goto failed;
        if (name[0]) {
            select_name(name);
            name[0] = 0;
        }
        last_click = 16;
        draw_folder();
        for (;;) {
            old = selected;
            if (key_ready()) {
                k = key() >> 8;
                last_click = 16;
            } else if (mouse_press())
                k = click_key();
            else {
                mouse_show();
                sleep_tick();
                continue;
            }
            if (k == F2) {
                mouse_close();
                video(3);
                return 1;
            }
            if (k == UP && selected)
                --selected;
            if (k == DOWN && selected + 1 < count)
                ++selected;
            if (old != selected) {
                mouse_hide();
                row(old);
                row(selected);
            }
            if (k == 0x0e) {
                mouse_hide();
                if (!path_for("..", path))
                    goto failed;
                copy(cwd, path);
                selected = 0;
                break;
            }
            if (k == F4) {
                mouse_close();
                if (prompt_name(name) && path_for(name, path)) {
                    edit(path, name, 0, 0);
                    copy(name, filename(path));
                } else
                    name[0] = 0;
                mouse_open();
                break;
            }
            if ((k == 0x1c || k == F3) && count) {
                mouse_hide();
                if (types[selected] == DIR_NODE) {
                    if (!path_for(items[selected].name, path))
                        goto failed;
                    copy(cwd, path);
                    selected = 0;
                } else {
                    if (!inode(items[selected].ino, &source) ||
                        !path_for(items[selected].name, path))
                        goto failed;
                    mouse_close();
                    if (k != F3 && program_name(items[selected].name)) {
                        video(3);
                        launch(&source, "", 0);
                        print("\nExit status ");
                        number(program_status);
                        print(". Press a key to return to Files.\n");
                        key();
                        if (video(0x12) != 0x12)
                            goto failed;
                    } else
                        edit(path, items[selected].name, &source, k != F3);
                    mouse_open();
                    copy(name, filename(path));
                }
                break;
            }
        }
    }
failed:
    mouse_close();
    video(3);
    return 0;
}
