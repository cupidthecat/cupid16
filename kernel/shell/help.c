/** @file Read installed help topics in the 80-column text console. */
#include "shell.h"
#include "keyboard.h"

#define GUIDE_DIR "/usr/share/doc/"
#define PAGE_ROWS 20
#define PAGE_COLUMNS 79

typedef struct {
    Node file;
    word block;
    byte data[SECTOR];
} Guide;

void clear_text(void);

/* Use the same line breaks when drawing and when finding an earlier page. */
static int page(Guide *guide, dword *pos, int draw)
{
    word rows = 0, col = 0;
    while (*pos < guide->file.size && rows < PAGE_ROWS) {
        word block = (word)(*pos >> 9);
        byte ch;
        if (block != guide->block) {
            if (!read_block(&guide->file, block, guide->data))
                return 0;
            guide->block = block;
        }
        ch = guide->data[(word)*pos & (SECTOR - 1)];
        if (ch == '\n' || (ch != '\r' && col == PAGE_COLUMNS)) {
            if (draw)
                print("\n");
            ++rows;
            col = 0;
            if (ch != '\n')
                continue;
        } else if (ch != '\r') {
            if (draw)
                putch(ch >= ' ' ? ch : ' ');
            ++col;
        }
        ++*pos;
    }
    if (draw && col)
        print("\n");
    return 1;
}

static int read_guide(Guide *guide, const char *topic)
{
    dword start = 0, end;
    for (;;) {
        word k;
        clear_text();
        print("Help: ");
        print(topic);
        print("\n\n");
        end = start;
        if (!page(guide, &end, 1))
            return 0;
        print("\n");
        if (start)
            print("Page Up  ");
        if (end < guide->file.size)
            print("Page Down / Space  ");
        print("Esc  Return to shell");
        for (;;) {
            k = key();
            if ((byte)k == 3) {
                print("\n^C\n");
                return -1;
            }
            if ((byte)k == 27 || (byte)k == 'q') {
                print("\n");
                return 1;
            }
            if (end < guide->file.size &&
                (k >> 8 == PAGE_DOWN || (byte)k == ' ' || (byte)k == '\r')) {
                start = end;
                break;
            }
            if (start && k >> 8 == PAGE_UP) {
                end = 0;
                for (;;) {
                    dword previous = end;
                    if (!page(guide, &end, 0))
                        return 0;
                    if (end >= start) {
                        start = previous;
                        break;
                    }
                }
                break;
            }
        }
    }
}

int shell_help(const char *topic)
{
    Guide guide;
    char path[sizeof GUIDE_DIR - 1 + NAME_SIZE];
    word n;
    int result;
    if (!*topic) {
        print("help mem pwd cd ls cat cp echo edit fsck desk sh status reboot\n"
              "Use ls /bin and ls /usr/bin to find programs.\n"
              "Try help programming. Other guides include\n"
              "getting-started cupid-desk cupid-sh cupid-fs memory boot native\n");
        return 0;
    }
    for (n = 0; topic[n]; ++n)
        if (n >= NAME_SIZE - 5 || topic[n] == '/') {
            print("Type help for topics.\n");
            return 1;
        }
    copy(path, GUIDE_DIR);
    copy(path + sizeof GUIDE_DIR - 1, topic);
    copy(path + sizeof GUIDE_DIR - 1 + n, ".txt");
    if (!lookup(path, &guide.file) || guide.file.type != FILE_NODE) {
        print("Guide not found. Type help for topics.\n");
        return 1;
    }
    guide.block = (word)-1;
    result = verify_file(&guide.file) ? read_guide(&guide, topic) : 0;
    if (result)
        return result < 0 ? 130 : 0;
    print("\nCannot read guide.\n");
    return 1;
}
