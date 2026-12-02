/**
 * @file host.c
 * @brief Applies document replies and maintains editable text windows.
 */

#include "host.h"
#include "session.h"

#include <string.h>
#include <sys/clipboard.h>

static struct document_view documents[DESKTOP_DOCUMENT_WINDOWS];

/** @brief Window and registration waiting for the next application reply. */
static struct {
    struct document_app app;
    char path[CUPID16_PATH_MAX + 1u];
    unsigned slot;
    enum document_operation operation;
} pending;

/**
 * @brief Find a window that can satisfy the request or a free window for it.
 * @param[in] app Installed application selected by Files or the launcher.
 * @param[in] path Document path, or null to raise an existing window.
 * @param[in] info Identity received from Files.
 * @param[out] raise Nonzero if this window can be raised immediately.
 * @return Window index, or DESKTOP_DOCUMENT_WINDOWS when no window is available.
 */
static unsigned select_window(const struct document_app *app, const char *path,
                              const struct stat *info, int *raise) {
    unsigned vacant = DESKTOP_DOCUMENT_WINDOWS;
    unsigned empty = DESKTOP_DOCUMENT_WINDOWS;
    for (unsigned i = 0; i < DESKTOP_DOCUMENT_WINDOWS; ++i) {
        const struct document_view *view = &documents[i];
        if (!view->app.id[0]) {
            if (vacant == DESKTOP_DOCUMENT_WINDOWS)
                vacant = i;
        } else if (!strcmp(view->app.id, app->id)) {
            int same_path = path && !strcmp(view->path, path);
            int unchanged = same_path && view->identity.st_dev == info->st_dev &&
                            view->identity.st_ino == info->st_ino &&
                            (view->dirty || (view->identity.st_size == info->st_size &&
                                             view->identity.st_mtime == info->st_mtime));
            if (document_same_app(&view->app, app) && (!path || unchanged)) {
                *raise = 1;
                return i;
            }
            if (!path || same_path || app->policy == DOCUMENT_REUSE_WINDOW)
                return i;
            if (!view->path[0])
                empty = i;
        }
    }
    return empty < DESKTOP_DOCUMENT_WINDOWS ? empty : vacant;
}

const char *document_open_window(const struct document_app *app, const char *path,
                                 const struct stat *info, uint16_t now, unsigned *shown) {
    int raise = 0;
    *shown = DESKTOP_DOCUMENT_WINDOWS;
    if (document_waiting())
        return "Wait for the application to answer.";
    unsigned slot = select_window(app, path, info, &raise);
    if (slot == DESKTOP_DOCUMENT_WINDOWS)
        return "Close a document window and try again.";
    if (raise) {
        *shown = slot;
        return 0;
    }
    if (documents[slot].dirty)
        return "Save or discard the open document first.";
    enum document_operation operation = path ? DOCUMENT_OPEN : DOCUMENT_SHOW;
    if (path)
        memcpy(pending.path, path, strlen(path) + 1u);
    else
        pending.path[0] = 0;
    const char *error = document_begin(app, operation, path ? pending.path : 0, info, 0, 0, now);
    if (!error) {
        pending.app = *app;
        pending.slot = slot;
        pending.operation = operation;
    }
    return error;
}

/**
 * @brief Convert an application status into an action the user can see.
 * @param[in] status Reply status from the native child.
 * @return A borrowed error message, or null on success.
 */
static const char *reply_error(unsigned status) {
    switch (status) {
        case DOCUMENT_OK:
            return 0;
        case DOCUMENT_MISSING:
            return "The document is gone.";
        case DOCUMENT_CHANGED:
            return "The document changed on disk.";
        case DOCUMENT_REFUSED:
            return "The application refused the document.";
        case DOCUMENT_READ_ONLY:
            return "This disk is read-only.";
        default:
            return "Cannot read or save the document.";
    }
}

/**
 * @brief Disconnect the child when no remaining window belongs to it.
 * @param[in] id Installed application identifier.
 */
static void release_app(const char *id) {
    for (unsigned i = 0; i < DESKTOP_DOCUMENT_WINDOWS; ++i) {
        if (!strcmp(documents[i].app.id, id))
            return;
    }
    document_disconnect(id);
}

/**
 * @brief Set a title combining the document name and the application label.
 * @param[in,out] view New or replaced window.
 */
static void set_title(struct document_view *view) {
    if (!view->path[0]) {
        memcpy(view->title, view->app.label, strlen(view->app.label) + 1u);
        return;
    }
    const char *leaf = view->path;
    for (const char *p = leaf; *p; ++p) {
        if (*p == '/')
            leaf = p + 1;
    }
    unsigned label = strlen(view->app.label);
    unsigned length = strlen(leaf);
    if (length > sizeof view->title - label - 4u)
        length = sizeof view->title - label - 4u;
    memcpy(view->title, leaf, length);
    memcpy(view->title + length, " - ", 3);
    memcpy(view->title + length + 3u, view->app.label, label + 1u);
}

const char *document_update_windows(uint16_t now, unsigned *changed, int *raise) {
    const struct document_answer *answer;
    *changed = DESKTOP_DOCUMENT_WINDOWS;
    *raise = 0;
    enum document_progress step = document_step(now, &answer);
    if (step == DOCUMENT_IDLE || step == DOCUMENT_PENDING)
        return 0;
    const char *error = step == DOCUMENT_DISCONNECTED ? "The application closed without replying."
                                                      : reply_error(answer->reply.status);
    struct document_view *view = &documents[pending.slot];
    if (pending.operation == DOCUMENT_SAVE) {
        view->notice = error ? error : "Saved.";
        *changed = pending.slot;
    } else if (error) {
        release_app(pending.app.id);
        return error;
    } else {
        view->app = pending.app;
        memcpy(view->path, pending.path, strlen(pending.path) + 1u);
        set_title(view);
        view->flags = answer->reply.flags;
        view->length = answer->reply.data_bytes;
        view->cursor = 0;
        view->anchor = 0;
        view->first_row = 0;
        view->notice = 0;
        memcpy(view->content, answer->content, view->length);
        *changed = pending.slot;
        *raise = 1;
    }
    if (!error) {
        view->identity.st_dev = answer->reply.device;
        view->identity.st_ino = answer->reply.inode;
        view->identity.st_size = answer->reply.size;
        view->identity.st_mtime = answer->reply.modified;
        view->dirty = 0;
    }
    return 0;
}

const struct document_view *document_window(unsigned slot) {
    return &documents[slot];
}

int document_close_window(unsigned slot, int discard) {
    struct document_view *view = &documents[slot];
    if (document_waiting() && pending.slot == slot) {
        view->notice = "Wait for the application to answer.";
        return 0;
    }
    if (view->dirty && !discard) {
        view->notice = "Unsaved changes. Ctrl+S saves. Ctrl+W discards.";
        return 0;
    }
    char id[DOCUMENT_APP_ID_BYTES];
    memcpy(id, view->app.id, sizeof id);
    view->app.id[0] = 0;
    view->dirty = 0;
    release_app(id);
    return 1;
}

unsigned document_dirty_window(void) {
    for (unsigned i = 0; i < DESKTOP_DOCUMENT_WINDOWS; ++i) {
        if (documents[i].dirty)
            return i;
    }
    return DESKTOP_DOCUMENT_WINDOWS;
}

unsigned document_line(const struct document_view *view, unsigned start, unsigned columns,
                       unsigned *end) {
    *end = start;
    while (*end < view->length && *end - start < columns && view->content[*end] != '\n')
        ++*end;
    return *end == view->length || view->content[*end] == '\n' ? *end + 1u : *end;
}

unsigned document_caret(const struct document_view *view, unsigned columns, unsigned *column) {
    unsigned start = 0;
    unsigned row = 0;
    unsigned end;
    for (;;) {
        unsigned next = document_line(view, start, columns, &end);
        if (view->cursor < next || next > view->length) {
            *column = view->cursor - start;
            return row;
        }
        start = next;
        ++row;
    }
}

void document_selection(const struct document_view *view, unsigned *first, unsigned *last) {
    *first = view->cursor < view->anchor ? view->cursor : view->anchor;
    *last = view->cursor > view->anchor ? view->cursor : view->anchor;
}

/**
 * @brief Move to a wrapped row and column when that row exists.
 * @param[in,out] view Editor whose insertion point changes.
 * @param[in] row Zero-based visual row.
 * @param[in] column Preferred column in that row.
 * @param[in] columns Characters per wrapped row.
 * @param[in] past_end Nonzero to move to EOF when that row does not exist.
 */
static void move_caret(struct document_view *view, unsigned row, unsigned column, unsigned columns,
                       int past_end) {
    unsigned offset = 0;
    unsigned end;
    while (row-- && offset <= view->length)
        offset = document_line(view, offset, columns, &end);
    if (offset <= view->length) {
        document_line(view, offset, columns, &end);
        view->cursor = column > end - offset ? end : offset + column;
    } else if (past_end)
        view->cursor = view->length;
}

int document_window_point(unsigned slot, unsigned row, unsigned column, unsigned columns,
                          int extend) {
    struct document_view *view = &documents[slot];
    if (document_waiting() && pending.slot == slot)
        return 0;
    unsigned previous = view->cursor, anchor = view->anchor;
    move_caret(view, view->first_row + row, column, columns, 1);
    if (!extend)
        view->anchor = view->cursor;
    return previous != view->cursor || anchor != view->anchor;
}

void document_cancel_selection(unsigned slot) {
    struct document_view *view = &documents[slot];
    view->cursor = view->anchor;
}

/**
 * @brief Replace one span and leave the caret just after the inserted bytes.
 * @param[in,out] view Editable document.
 * @param[in] first First old byte to replace.
 * @param[in] last First old byte to keep after the replacement.
 * @param[in] text Insertion source, separate from the document buffer.
 * @param[in] bytes Insertion length, or zero for deletion.
 */
static void replace_text(struct document_view *view, unsigned first, unsigned last,
                         const char *text, unsigned bytes) {
    unsigned next = first + bytes;
    if (next > last) {
        for (unsigned end = view->length; end > last; --end)
            view->content[end - 1u + next - last] = view->content[end - 1u];
    } else {
        for (unsigned i = last; i < view->length; ++i)
            view->content[next + i - last] = view->content[i];
    }
    if (bytes)
        memcpy(view->content + first, text, bytes);
    view->length = view->length - (last - first) + bytes;
    view->cursor = view->anchor = next;
    view->dirty = 1;
    view->notice = 0;
}

/**
 * @brief Copy selected text and cut it only after publishing the clipboard snapshot.
 * @param[in,out] view Document owning the selection.
 * @param[in] cut Nonzero to remove the selected text.
 */
static void copy_text(struct document_view *view, int cut) {
    unsigned first, last;
    document_selection(view, &first, &last);
    if (first == last) {
        view->notice = "Select text first.";
        return;
    }
    const struct clipboard_item item = {CLIPBOARD_TEXT, last - first, 0};
    if (clipboard_write(&item, view->content + first) < 0) {
        view->notice = "Cannot write the clipboard.";
        return;
    }
    if (cut)
        replace_text(view, first, last, 0, 0);
    view->notice = cut ? "Text cut." : "Text copied.";
}

/**
 * @brief Paste one snapshot of compatible text into the current selection.
 * @param[in,out] view Editable document.
 */
static void paste_text(struct document_view *view) {
    char text[DOCUMENT_CONTENT_BYTES];
    struct clipboard_item item;
    int bytes = clipboard_read(&item, text, sizeof text);
    if (bytes <= 0 || item.format != CLIPBOARD_TEXT) {
        view->notice = bytes < 0 ? "Cannot read the clipboard." : "Choose text to paste.";
        return;
    }
    unsigned first, last;
    document_selection(view, &first, &last);
    if ((unsigned)bytes > sizeof view->content - (view->length - (last - first))) {
        view->notice = "This document has reached the editor limit.";
        return;
    }
    for (int i = 0; i < bytes; ++i) {
        unsigned ch = (uint8_t)text[i];
        if (ch != '\t' && ch != '\n' && (ch < 32 || ch > 126)) {
            view->notice = "Clipboard text uses unsupported characters.";
            return;
        }
    }
    replace_text(view, first, last, text, bytes);
    view->notice = "Text pasted.";
}

/**
 * @brief Queue a save and retain the edited bytes until the child acknowledges them.
 * @param[in,out] view Editor sending its current changes.
 * @param[in] slot Index of view in documents.
 * @param[in] now Current desktop tick.
 */
static void request_save(struct document_view *view, unsigned slot, uint16_t now) {
    const char *error = document_begin(&view->app, DOCUMENT_SAVE, view->path, &view->identity,
                                       view->content, view->length, now);
    view->notice = error ? error : "Saving.";
    if (!error) {
        pending.app = view->app;
        pending.slot = slot;
        pending.operation = DOCUMENT_SAVE;
    }
}

int document_window_key(unsigned slot, const struct video_key *key, unsigned columns, unsigned rows,
                        uint16_t now) {
    struct document_view *view = &documents[slot];
    unsigned column;
    unsigned row = document_caret(view, columns, &column);
    unsigned character = key->character;
    if (document_waiting() && pending.slot == slot)
        return 0;
    if (character == 1) {
        view->anchor = 0;
        view->cursor = view->length;
        return 1;
    }
    if (character == 3) {
        copy_text(view, 0);
        return 1;
    }
    if (!(view->flags & DOCUMENT_EDITABLE)) {
        if (character == 22 || character == 24) {
            view->notice = "This document is read-only.";
            return 1;
        }
        if (!character && key->scan == 0x48 && view->first_row) {
            --view->first_row;
        } else if (!character && key->scan == 0x50) {
            unsigned offset = 0, end;
            for (unsigned i = 0; i <= view->first_row && offset <= view->length; ++i)
                offset = document_line(view, offset, columns, &end);
            if (offset > view->length)
                return 0;
            ++view->first_row;
        } else {
            return 0;
        }
        return 1;
    }

    if (character == 19) {
        if (view->dirty)
            request_save(view, slot, now);
        return 1;
    }
    unsigned first, last;
    document_selection(view, &first, &last);
    if (character == 24) {
        copy_text(view, 1);
    } else if (character == 22) {
        paste_text(view);
    } else if (character == 8 || (!character && key->scan == 0x53)) {
        if (first == last) {
            if (character && first)
                --first;
            else if (!character && last < view->length)
                ++last;
            else
                return 0;
        }
        replace_text(view, first, last, 0, 0);
    } else if (character == '\r' || (character >= 32u && character <= 126u)) {
        if (first == last && view->length == sizeof view->content) {
            view->notice = "This document has reached the editor limit.";
            return 1;
        }
        char byte = character == '\r' ? '\n' : character;
        replace_text(view, first, last, &byte, 1);
    } else if (!character) {
        if (key->scan == 0x4b && first != last)
            view->cursor = first;
        else if (key->scan == 0x4d && first != last)
            view->cursor = last;
        else if (key->scan == 0x4b && view->cursor)
            --view->cursor;
        else if (key->scan == 0x4d && view->cursor < view->length)
            ++view->cursor;
        else if (key->scan == 0x48 && row)
            move_caret(view, row - 1u, column, columns, 0);
        else if (key->scan == 0x50)
            move_caret(view, row + 1u, column, columns, 0);
        else if (key->scan == 0x47 || key->scan == 0x4f)
            move_caret(view, row, key->scan == 0x47 ? 0 : columns, columns, 0);
        else
            return 0;
        view->anchor = view->cursor;
    } else {
        return 0;
    }
    row = document_caret(view, columns, &column);
    if (row < view->first_row)
        view->first_row = row;
    else if (row >= view->first_row + rows)
        view->first_row = row - rows + 1u;
    return 1;
}
