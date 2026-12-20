/** @file Text viewer and editor for Files. */
#include "desk.h"
#include "document.h"
#include "pointer.h"

#define ROWS 17
#define WIDTH 60
#define TEXT_X 80
#define TEXT_Y 110
#define ROW_HEIGHT 16
#define COLUMN_WIDTH 8
#define CTRL_HOME 0x77
#define CTRL_END 0x75

static dword top, cursor, length;
static byte screen[ROWS][WIDTH];
static word caret[ROWS];
static int read_error;
static Draft draft;
static Node snapshot;
static int resuming;
static const char conflict[] = "File changed. Press F4 to save under a new name.";

int recover_text(char *cwd)
{
    char path[LINE];
    word ch;
    int found = load_draft(&draft, &snapshot);
    if (!found)
        return 1;
    if (found < 0 || !path_for(draft.path, path) || !equal(path, draft.path) ||
        equal(path, DRAFT_TEXT) || equal(path, DRAFT_INFO))
        return 0;
    print("Unsaved draft  ");
    print(path);
    print("\nR  Recover     D  Discard\n");
    for (;;) {
        ch = key() & 255;
        if (ch == 'd' || ch == 'D')
            return discard_draft() == 0;
        if (ch == 'r' || ch == 'R') {
            resuming = 1;
            edit_path(cwd, path);
            return !resuming;
        }
    }
}

static const char *checkpoint(const char *path, int fresh)
{
    draft.version = 1;
    draft.fresh = fresh;
    draft.cursor = cursor;
    clear(draft.path, sizeof draft.path);
    copy(draft.path, path);
    return doc_checkpoint(&draft);
}

static int get(dword pos)
{
    int ch = doc_byte(pos);
    if (ch < 0)
        read_error = 1;
    return ch;
}

/* A soft wrap belongs to the following row. Keep the newline with the
   preceding row even when it comes just after column 60. */
static dword row_end(dword pos)
{
    word n = 0;
    while (n < WIDTH && pos < length && get(pos) != '\n') {
        ++pos;
        ++n;
    }
    return pos;
}

static dword following(dword end)
{
    if (end == length)
        return length + 1;
    return end + (get(end) == '\n');
}

word wrap_count(dword distance, word width);

static dword back_rows(dword pos, word rows)
{
    dword first, distance;
    word wraps;
    for (;;) {
        if (!doc_line_start(pos, &first)) {
            read_error = 1;
            return 0;
        }
        distance = pos - first;
        if (distance && (pos == length || get(pos) == '\n'))
            --distance;
        wraps = wrap_count(distance, WIDTH);
        if (wraps >= rows)
            return first + (dword)(wraps - rows) * WIDTH;
        if (!first)
            return 0;
        rows -= wraps + 1;
        pos = first - 1;
    }
}

static dword at_column(dword start, word column)
{
    dword end = row_end(start);
    if (end < length && get(end) != '\n')
        --end;
    return start + column < end ? start + column : end;
}

static void place_caret(void)
{
    dword pos = top;
    word row;
    if (mouse_x < TEXT_X - 1 || mouse_x >= 569 || mouse_y < TEXT_Y ||
        mouse_y >= TEXT_Y + ROWS * ROW_HEIGHT)
        return;
    row = (mouse_y - TEXT_Y) / ROW_HEIGHT;
    while (row-- && pos <= length)
        pos = following(row_end(pos));
    cursor = pos <= length ? at_column(pos, (mouse_x - (TEXT_X - 1)) / COLUMN_WIDTH)
                           : length;
}

static void vertical(int down, word rows)
{
    dword start = back_rows(cursor, 0), next;
    word col = (word)(cursor - start);
    if (down) {
        while (rows--) {
            next = following(row_end(start));
            if (next > length)
                break;
            start = next;
        }
    } else
        start = back_rows(start, rows);
    cursor = at_column(start, col);
}

static void window(void)
{
    word y;
    box(112, 0, 390, 26, WHITE);
    label(15, 5, BLACK, "Text");
    label(27, 5, BLACK, "Ctrl-Home / Ctrl-End  Jump");
    frame(56, 66, 528, 352);
    box(66, 102, 508, 286, WHITE);
    for (y = 0; y < ROWS; ++y)
        caret[y] = 0xffff;
}

/* Only repaint rows whose text or caret changed. */
static void paint(word row, dword start, dword end, word mark)
{
    word x, y = TEXT_Y + ROW_HEIGHT * row;
    int changed = mark != caret[row];
    for (x = 0; x < WIDTH; ++x) {
        int ch = start + x < end ? get(start + x) : ' ';
        if (ch < 32 || ch > 126)
            ch = '.';
        if (screen[row][x] != ch) {
            screen[row][x] = (byte)ch;
            changed = 1;
        }
    }
    if (!changed)
        return;
    caret[row] = mark;
    box(TEXT_X - 1, y, 490, ROW_HEIGHT, WHITE);
    for (x = 0; x < WIDTH; ++x)
        if (screen[row][x] != ' ')
            glyph(y * 80 + TEXT_X / COLUMN_WIDTH + x, screen[row][x], BLACK);
    if (mark <= WIDTH)
        box(TEXT_X - 1 + mark * COLUMN_WIDTH, y, 2, ROW_HEIGHT, NAVY);
}

static void display(int viewing)
{
    word row;
    dword pos, end, next;
    if (cursor < top)
        top = back_rows(cursor, 0);
    pos = top;
    for (row = 0; row < ROWS && pos <= cursor; ++row)
        pos = following(row_end(pos));
    if (cursor >= pos)
        top = back_rows(cursor, ROWS - 1);
    pos = top;
    for (row = 0; row < ROWS; ++row) {
        word mark = WIDTH + 1;
        end = row_end(pos);
        next = pos > length ? pos : following(end);
        if (!viewing && cursor >= pos && cursor < next)
            mark = (word)(cursor - pos);
        paint(row, pos, end, mark);
        pos = next;
    }
}

static void message(const char *s)
{
    box(68, 392, 506, 19, SILVER);
    label(9, 394, BLACK, s);
    trace(s);
    trace("\n");
}

int prompt_name(char *name)
{
    word n = 0, ch;
    Node existing;
    char path[LINE];
    frame(112, 166, 416, 135);
    label(16, 174, WHITE, "New text file");
    label(16, 269, BLACK, "Enter  Accept                Esc  Cancel");
    trace("Filename\n");
    for (;;) {
        name[n] = 0;
        box(128, 209, 384, 22, WHITE);
        label(17, 212, BLACK, name);
        box(135 + n * 8, 212, 2, 16, NAVY);
        ch = key() & 255;
        if (ch == 27)
            return 0;
        if (ch == 8 && n)
            --n;
        else if (ch == 13) {
            if (n && !equal(name, ".") && !equal(name, "..") && path_for(name, path) &&
                !lookup(path, &existing))
                return 1;
            box(128, 237, 384, 20, SILVER);
            label(16, 240, BLACK, "Choose a different name.");
            trace("Choose a different name.\n");
        } else if (ch >= 32 && ch < 127 && ch != '/' && n < NAME_SIZE - 1)
            name[n++] = (char)ch;
    }
}

void edit(char *path, const char *name, const Node *source, int viewing)
{
    char filename[NAME_SIZE], target[LINE];
    int dirty = resuming, fresh = resuming ? draft.fresh : !source, closing = 0;
    int pending = 0, changed = 0;
    dword previous;
    word raw, scan, ch;
    const char *status = 0;
    copy(filename, name);
    window();
    if (equal(path, DRAFT_TEXT) || equal(path, DRAFT_INFO)) {
        message("Reserved for editor recovery. Press a key.");
        key();
        return;
    }
    if (resuming) {
        changed = fresh ? source != 0
                        : !source || source->sum != draft.original_sum ||
                              source->size != draft.original_size || !verify_file(source);
        status = changed ? conflict : "Draft recovered. Ctrl-S saves. F4 saves a copy.";
    }
    if (!doc_open(resuming ? &snapshot : source, resuming)) {
        message("Cannot read file or checksum failed. Press a key.");
        key();
        return;
    }
    top = 0;
    cursor = resuming ? draft.cursor : 0;
    resuming = 0;
    length = doc_size();
    for (;;) {
        read_error = 0;
        display(viewing);
        box(64, 72, 504, 19, NAVY);
        label(9, 74, WHITE, viewing ? "View" : "Edit");
        label(14, 74, WHITE, dirty ? "*" : " ");
        label(15, 74, WHITE, filename);
        label(45, 74, WHITE, "Byte");
        value(50, 74, WHITE, cursor);
        label(56, 74, WHITE, "/");
        value(57, 74, WHITE, length);
        if (read_error)
            status = "Read error. Esc to close.";
        if (status)
            message(status);
        else if (viewing)
            message("PgUp / PgDn  Turn page     F3  Edit     Esc  Close");
        else
            message("Ctrl-S  Save    F4  Save as    Esc  Close    PgUp / PgDn");
        trace(viewing ? "Viewing " : "Editing ");
        trace(filename);
        trace("\n");
        previous = cursor;
        raw = mouse_wait_vga(pending ? 36 : 0);
        if (!raw && pending) {
            pending = 0;
            status = checkpoint(path, fresh);
            if (!status)
                status = changed ? conflict : "Recovery copy updated. Ctrl-S saves the file.";
            continue;
        }
        scan = raw >> 8;
        ch = raw & 255;
        status = 0;
        if (ch == 27 || (viewing && ch == 13)) {
            if (!dirty)
                break;
            message("Save changes?   Y  Save    N  Discard    Esc  Cancel");
            ch = key() & 255;
            if (ch == 'n' || ch == 'N') {
                status = discard_draft();
                if (status) {
                    message(status);
                    key();
                }
                break;
            }
            if (ch != 'y' && ch != 'Y')
                continue;
            closing = 1;
            ch = 19;
            scan = 0;
        }
        if (read_error && !closing)
            continue;
        if (raw == POINTER_CLICK) {
            if (!viewing)
                place_caret();
        } else if (scan == F2) {
            if (pending) {
                status = checkpoint(path, fresh);
                pending = 0;
            }
            video(3);
            if (status) {
                print(status);
                print("\n");
            }
            do {
                document_shell(path);
                if (video(0x12) == 0x12)
                    break;
                video(3);
                print("VGA unavailable. Draft held in RAM.\n");
            } while (1);
            draw_folder();
            window();
        } else if (scan == F3)
            viewing = 0;
        else if (scan == CTRL_HOME)
            cursor = top = 0;
        else if (scan == CTRL_END) {
            cursor = length;
            top = back_rows(cursor, ROWS - 1);
        } else if (scan == HOME)
            cursor = back_rows(cursor, 0);
        else if (scan == END)
            cursor = at_column(back_rows(cursor, 0), WIDTH);
        else if (scan == LEFT && cursor)
            --cursor;
        else if (scan == RIGHT && cursor < length)
            ++cursor;
        else if (scan == UP || scan == DOWN)
            vertical(scan == DOWN, 1);
        else if (scan == PAGE_DOWN || scan == PAGE_UP) {
            vertical(scan == PAGE_DOWN, ROWS);
            top = back_rows(cursor, 0);
        } else if (viewing)
            continue;
        else if (ch == 19 || scan == F4) {
            int save_as = scan == F4;
            char other[NAME_SIZE];
            if (changed && !save_as) {
                closing = 0;
                status = conflict;
                continue;
            }
            if (save_as) {
                int ok = prompt_name(other);
                window();
                if (!ok || !path_for(other, target))
                    continue;
            }
            if (dirty || fresh || save_as)
                status = doc_save(save_as ? target : path, fresh || save_as);
            if (!status) {
                if (save_as) {
                    copy(filename, other);
                    copy(path, target);
                }
                fresh = dirty = pending = changed = 0;
                if (closing)
                    break;
                status = "Saved";
            }
            closing = 0;
        } else if ((ch == 8 && cursor) || (scan == DEL && cursor < length) ||
                   (ch >= 32 && ch < 127) || ch == 13 || ch == 9) {
            int remove = ch == 8 || scan == DEL;
            dword at = cursor - (ch == 8);
            status = doc_change(at, remove ? -1 : ch == 13 ? '\n' : (int)ch);
            if (!status) {
                cursor = at + !remove;
                pending = dirty = 1;
                length = doc_size();
                if (at < top)
                    top = back_rows(at, 0);
            }
        }
        if (dirty && cursor != previous)
            pending = 1;
    }
    doc_close();
}
