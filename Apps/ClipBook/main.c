/**
 * @file main.c
 * @brief Browse, name and reuse clipboard snapshots in a native window.
 */
#include "view.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

static struct clip_book book;
static struct clipboard_item incoming;
static uint8_t pending_data[CLIPBOARD_BYTES], preview_data[CLIPBOARD_BYTES];
static char name[CLIP_NAME_MAX + 1u];
static struct desktop_text_field field;
static enum clip_action prompt = CLIP_NO_ACTION;
static unsigned selected, first, page;
static int preview_valid, more, leaving;
static int mouse_x = 320, mouse_y = 240, pressed, pointer_seen;

/**
 * @brief Display the active prompt or a normal status message.
 * @param[in] message Current instruction or outcome.
 */
static void status(const char *message) {
    const struct desktop_text_field *input =
        prompt == CLIP_KEEP || prompt == CLIP_RENAME ? &field : 0;
    clip_view_status(message, input, prompt != CLIP_NO_ACTION);
}

/** @brief Render the current preview page from the already loaded snapshot. */
static void draw_preview(void) {
    const struct clip_entry *entry = book.index.count ? &book.index.entries[selected] : 0;
    more = clip_view_preview(entry, preview_valid ? preview_data : 0, page);
}

/**
 * @brief Select and load one item, keeping its row inside the visible list.
 * @param[in] row Desired index, clamped after a deletion or conflict.
 */
static void select_clip(unsigned row) {
    selected = book.index.count && row >= book.index.count ? book.index.count - 1u : row;
    if (!book.index.count)
        selected = 0;
    if (selected < first)
        first = selected;
    else if (selected >= first + CLIP_ROWS)
        first = selected - CLIP_ROWS + 1u;
    page = 0;
    preview_valid = clip_book_read(&book, selected, preview_data) == 0;
    clip_view_names(&book.index, first, selected);
    draw_preview();
}

/** @brief Stage the current clipboard snapshot before the user names it. */
static void start_keep(void) {
    if (!book.store || book.index.count >= CLIP_COUNT_MAX) {
        status(book.store ? "This collection holds 32 clips." : "The collection is unavailable.");
        return;
    }
    int bytes = clipboard_read(&incoming, pending_data, sizeof pending_data);
    if (bytes < 0 || !clip_book_accepts(incoming.format, bytes, pending_data)) {
        status("Copy text or a bitmap first.");
        return;
    }
    name[0] = 0;
    desktop_text_begin(&field, name, sizeof name, 0);
    prompt = CLIP_KEEP;
    status("Name the new clip");
}

/**
 * @brief Start a command or publish the selected entry back to the clipboard.
 * @param[in] command Command requested through the toolbar or a key.
 */
static void act(enum clip_action command) {
    if (command == CLIP_CLOSE) {
        leaving = 1;
    } else if (command == CLIP_KEEP) {
        start_keep();
    } else if (!book.index.count) {
        status("Choose a saved clip first.");
    } else if (command == CLIP_COPY) {
        const struct clip_entry *entry = &book.index.entries[selected];
        const struct clipboard_item item = {entry->format, entry->bytes, 0};
        if (!preview_valid)
            status("This clip could not be read.");
        else if (clipboard_write(&item, preview_data) < 0)
            status("Could not copy the clip.");
        else
            status("Copied. Switch to the destination and paste.");
    } else if (command == CLIP_RENAME) {
        memcpy(name, book.index.entries[selected].name, sizeof name);
        desktop_text_begin(&field, name, sizeof name, 1);
        prompt = command;
        status("Rename the clip");
    } else if (command == CLIP_DELETE) {
        prompt = command;
        status("Delete the selected clip?");
    }
}

/** @brief Commit the requested edit and reload the published selection. */
static void finish(void) {
    if (prompt != CLIP_DELETE && !field.length) {
        status("Enter a name first.");
        return;
    }
    unsigned row = selected;
    int result;
    const char *done;
    if (prompt == CLIP_KEEP) {
        result = clip_book_add(&book, name, &incoming, pending_data);
        if (!result)
            row = book.index.count - 1u;
        done = "Clip saved.";
    } else if (prompt == CLIP_RENAME) {
        result = clip_book_rename(&book, row, name);
        done = "Clip renamed.";
    } else {
        result = clip_book_delete(&book, row);
        done = "Clip deleted.";
    }
    int reason = errno;
    prompt = CLIP_NO_ACTION;
    select_clip(row);
    if (result == 0)
        status(done);
    else if (reason == EAGAIN || reason == EEXIST)
        status("Another process saved the collection. Try again.");
    else
        status("Could not save the collection.");
}

/**
 * @brief Route editing keys, navigation and clip commands.
 * @param[in] key Current BIOS key event.
 */
static void keyboard(const struct video_key *key) {
    struct video_key input = *key;
    if (input.character == 0xe0)
        input.character = 0;
    unsigned ch = input.character;
    if (prompt != CLIP_NO_ACTION) {
        if (ch == 27) {
            prompt = CLIP_NO_ACTION;
            status("Canceled.");
        } else if (ch == 13) {
            finish();
        } else if (prompt != CLIP_DELETE && desktop_text_edit(&field, &input) != TEXT_UNCHANGED) {
            status(prompt == CLIP_KEEP ? "Name the new clip" : "Rename the clip");
        }
        return;
    }
    if (ch == 27)
        act(CLIP_CLOSE);
    else if (ch == 3 || ch == 13)
        act(CLIP_COPY);
    else if (ch == 22)
        act(CLIP_KEEP);
    else if (ch == 0) {
        switch (key->scan) {
            case 0x3c:
                act(CLIP_RENAME);
                break;
            case 0x53:
                act(CLIP_DELETE);
                break;
            case 0x48:
                if (selected) {
                    select_clip(selected - 1u);
                    status("");
                }
                break;
            case 0x50:
                if (selected + 1u < book.index.count) {
                    select_clip(selected + 1u);
                    status("");
                }
                break;
            case 0x49:
                if (page) {
                    --page;
                    draw_preview();
                }
                break;
            case 0x51:
                if (more) {
                    ++page;
                    draw_preview();
                }
                break;
        }
    }
}

/**
 * @brief Apply relative pointer movement within one screen axis.
 * @param[in] at Previous coordinate.
 * @param[in] change Relative movement.
 * @param[in] end Last coordinate on the screen.
 * @return Clamped coordinate.
 */
static int move_axis(int at, int change, int end) {
    if (change < -at)
        return 0;
    return change > end - at ? end : at + change;
}

/**
 * @brief Route a new primary press to its toolbar command or name row.
 * @param[in] event Pointer report from the active display.
 */
static void pointer(const struct video_pointer *event) {
    mouse_x = move_axis(mouse_x, event->dx, 639);
    mouse_y = move_axis(mouse_y, event->dy, 479);
    int down = (event->buttons & VIDEO_BUTTON_LEFT) != 0;
    if (down && !pressed && prompt == CLIP_NO_ACTION) {
        enum clip_action command = clip_view_command(mouse_x, mouse_y);
        unsigned row = clip_view_row(mouse_x, mouse_y);
        if (command != CLIP_NO_ACTION)
            act(command);
        else if (row < CLIP_ROWS && first + row < book.index.count && first + row != selected) {
            select_clip(first + row);
            status("");
        }
    }
    pressed = down;
    pointer_seen = 1;
}

/**
 * @brief Run Clip Book using the default collection or a supplied pathname.
 * @param[in] argc Number of shell arguments including the program name.
 * @param[in] argv Shell argument vector.
 * @return Zero on normal close, two for invalid arguments or one on startup or input failure.
 */
int main(int argc, char **argv) {
    const char *error;
    if (argc > 2)
        error = "Usage: clipbook [collection]\n";
    else if (clip_book_open(&book, argc == 2 ? argv[1] : "/home/clips.c16") < 0)
        error = "clipbook: could not open the collection\n";
    else if (video_mode(VIDEO_PLANAR) < 0)
        error = "clipbook: could not acquire VGA\n";
    else {
        int result = clip_view_open();
        if (!result) {
            select_clip(0);
            status("");
            struct video_event event;
            while (!leaving && (result = video_read_event(&event)) == 0) {
                clip_view_hide_pointer();
                if (event.type == VIDEO_EVENT_KEY)
                    keyboard(&event.data.key);
                else if (event.type == VIDEO_EVENT_POINTER)
                    pointer(&event.data.pointer);
                if (!leaving && pointer_seen)
                    clip_view_pointer(mouse_x, mouse_y);
            }
        }
        video_mode(VIDEO_RESTORE);
        if (result == 0) {
            clip_book_close(&book);
            return 0;
        }
        error = "clipbook: display or input failed\n";
    }
    clip_book_close(&book);
    write(STDERR_FILENO, error, strlen(error));
    return argc > 2 ? 2 : 1;
}
