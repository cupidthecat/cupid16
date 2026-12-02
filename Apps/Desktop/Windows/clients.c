/**
 * @file clients.c
 * @brief Keep independent application windows and pump their bounded pipe protocol.
 */
#include "clients.h"
#include "../../../LibC/desktop_wire.h"
#include "../Processes/channel.h"
#include "bounds.h"

#include <errno.h>
#include <string.h>
#include <sys/wait.h>

enum { EVENT_LIMIT = 8, CLIENT_TIMEOUT = 90 };
enum { OLD_FRAME_COMMANDS = 8, OLD_FRAME_TEXT = 96, OLD_FRAME_BYTES = 196 };

enum link_state { REQUEST, EVENT, REPLY };

/** @brief Main and modal view slots are adjacent for each child. */
static struct client_view {
    desktop_window_t handle;
    char title[DESKTOP_TITLE_BYTES];
    struct desktop_frame frame;
} views[DESKTOP_CLIENT_VIEWS];

/** @brief Pipe state and queue owned by one child while it runs. */
static struct client {
    struct desktop_channel link;
    struct desk_packet head;

    union {
        struct desktop_window_spec spec;
        struct desktop_frame frame;
    } data;
    struct desk_reply reply;
    struct desktop_event queue[EVENT_LIMIT];
    uint16_t read_bytes, last_activity;
    uint8_t first, count, state, stalled;
} clients[DESKTOP_CLIENTS];

static desktop_window_t next_handle;

_Static_assert(sizeof(struct desk_packet) == 6 && sizeof(struct desk_reply) == 18 &&
                   sizeof(struct desktop_frame) == 340,
               "Unexpected display message layout");

unsigned clients_active(void) {
    return (clients[0].link.child != 0) + (clients[1].link.child != 0);
}

int clients_start(const char *path, uint16_t now) {
    for (unsigned i = 0; i < DESKTOP_CLIENTS; ++i) {
        struct client *client = &clients[i];
        if (!client->link.child) {
            memset(client, 0, sizeof *client);
            client->last_activity = now;
            return desktop_channel_open(&client->link, path);
        }
    }
    return 0;
}

const char *client_title(unsigned slot) {
    return views[slot].title;
}

unsigned client_modal(unsigned slot) {
    return !(slot & 1u) && views[slot + 1u].handle ? slot + 1u : slot;
}

void client_event(unsigned slot, struct desktop_event event) {
    struct client *client = &clients[slot / 2u];
    event.window = views[slot].handle;
    if (!event.window || !client->link.child || client->stalled)
        return;
    if (client->count) {
        struct desktop_event *previous =
            &client->queue[(client->first + client->count - 1u) % EVENT_LIMIT];
        if (previous->window == event.window && previous->type == event.type &&
            (event.type == DESKTOP_EXPOSE || (event.type == DESKTOP_POINTER && !previous->b &&
                                              !event.b && previous->a == event.a))) {
            *previous = event;
            return;
        }
    }
    if (client->count == EVENT_LIMIT) {
        client->stalled = 1;
        return;
    }
    client->queue[(client->first + client->count++) % EVENT_LIMIT] = event;
}

/**
 * @brief Remove one view and optionally notify its owner of a desktop close.
 * @param[in] slot Client view slot.
 * @param[in] notify Nonzero to deliver a close event for this handle.
 */
static void remove_view(unsigned slot, int notify) {
    if (!views[slot].handle)
        return;
    desktop_client_remove(slot);
    if (notify)
        client_event(slot, (struct desktop_event){.type = DESKTOP_CLOSED});
    views[slot].handle = 0;
}

void client_close(unsigned slot) {
    if (!(slot & 1u))
        remove_view(slot + 1u, 1);
    remove_view(slot, 1);
}

/**
 * @brief Remove both views and collect a child after a disconnect or timeout.
 * @param[in] index Slot in the connection table.
 */
static void disconnect(unsigned index) {
    struct desktop_channel *link = &clients[index].link;
    desktop_channel_close(link);
    if (link->child) {
        terminate_child(link->child);
        link->child = 0;
    }
    remove_view(2u * index + 1u, 0);
    remove_view(2u * index, 0);
}

void clients_stop(void) {
    for (unsigned i = 0; i < DESKTOP_CLIENTS; ++i)
        disconnect(i);
}

/**
 * @brief Validate the requested title without reading beyond the wire field.
 * @param[in] title Fixed-size caption from the window request.
 * @return Nonzero for a printable, terminated, nonempty caption.
 */
static int valid_title(const char *title) {
    for (unsigned i = 0; i < DESKTOP_TITLE_BYTES; ++i) {
        unsigned ch = (uint8_t)title[i];
        if (!ch)
            return i != 0;
        if (ch < 32 || ch > 126)
            break;
    }
    return 0;
}

/**
 * @brief Check one complete presentation before replacing the retained frame.
 * @param[in] frame Drawing data from the client.
 * @return Nonzero if colors, rectangle bounds and text references are valid.
 */
static int valid_frame(const struct desktop_frame *frame) {
    if (frame->background > 15 || frame->count > DESKTOP_DRAW_LIMIT ||
        frame->chars > DESKTOP_TEXT_BYTES || frame->reserved)
        return 0;
    for (unsigned i = 0; i < frame->chars; ++i)
        if ((uint8_t)frame->text[i] < 32 || (uint8_t)frame->text[i] > 126)
            return 0;
    for (unsigned i = 0; i < frame->count; ++i) {
        const struct desktop_draw *draw = &frame->draw[i];
        unsigned kind = draw->kind & ~DESKTOP_MNEMONIC;
        int mnemonic = draw->kind & DESKTOP_MNEMONIC;
        if (!kind || kind > DESKTOP_BUTTON || draw->x >= 640 || draw->y >= 480 ||
            (kind < DESKTOP_CAPTION && (draw->color > 15 || mnemonic)))
            return 0;
        if (kind != DESKTOP_LABEL) {
            if (!draw->w || draw->w > 640 || !draw->h || draw->h > 480)
                return 0;
        }
        unsigned end = draw->offset + draw->length;
        if (kind != DESKTOP_FILL && end > frame->chars)
            return 0;
        if (mnemonic && (draw->length < 2 || frame->text[end - 1u] - 32u >= draw->length - 1u))
            return 0;
    }
    return 1;
}

/**
 * @brief Create a new view for the connection after checking its owner.
 * @param[in] base The client's main view slot.
 * @param[in] spec Window request body.
 * @return Positive handle or negative errno.
 */
static int open_view(unsigned base, const struct desktop_window_spec *spec) {
    if (!spec->width || !spec->height || !valid_title(spec->title) ||
        (spec->owner && spec->owner != views[base].handle))
        return -EINVAL;
    unsigned slot = base + (spec->owner != 0);
    struct client_view *view = &views[slot];
    if (view->handle || next_handle == 32767u)
        return -ENOSPC;
    view->handle = ++next_handle;
    memcpy(view->title, spec->title, sizeof view->title);
    view->frame = (struct desktop_frame){.background = 7};
    desktop_client_open(slot, spec);
    return view->handle;
}

/**
 * @brief Handle a validated request and return its immediate result.
 * @param[in,out] client Request and pending reply storage.
 * @param[in] base Connection's first view slot.
 * @return Nonnegative result or negative errno.
 */
static int handle(struct client *client, unsigned base) {
    if (client->head.operation == DESK_OPEN)
        return open_view(base, &client->data.spec);
    desktop_window_t wanted = client->head.window;
    unsigned slot = base;
    if (views[slot].handle != wanted)
        ++slot;
    if (!wanted || views[slot].handle != wanted)
        return -EINVAL;
    if (client->head.operation == DESK_CLOSE) {
        client_close(slot);
    } else {
        if (client->head.bytes == OLD_FRAME_BYTES) {
            struct desktop_frame *frame = &client->data.frame;
            if (frame->count > OLD_FRAME_COMMANDS || frame->chars > OLD_FRAME_TEXT)
                return -EINVAL;
            memcpy(frame->text, (const char *)&frame->draw[OLD_FRAME_COMMANDS], frame->chars);
        }
        if (!valid_frame(&client->data.frame))
            return -EINVAL;
        views[slot].frame = client->data.frame;
        desktop_client_damage(slot);
    }
    return 0;
}

/**
 * @brief Validate the fixed wire header before reading any payload.
 * @param[in] head Request header.
 * @return Nonzero when its length and addressing fields match its operation.
 */
static int valid_packet(const struct desk_packet *head) {
    switch (head->operation) {
        case DESK_OPEN:
            return !head->window && head->bytes == sizeof(struct desktop_window_spec);
        case DESK_PRESENT:
            return head->window &&
                   (head->bytes == OLD_FRAME_BYTES || head->bytes == sizeof(struct desktop_frame));
        case DESK_CLOSE:
            return head->window && !head->bytes;
        case DESK_NEXT:
            return !head->window && !head->bytes;
    }
    return 0;
}

/**
 * @brief Read at most one bounded request and queue its reply or event wait.
 * @param[in,out] client Connection decoding one header and payload.
 * @param[in] base Connection's first view slot.
 * @return Negative on disconnect, one on progress, or zero when idle.
 */
static int read_request(struct client *client, unsigned base) {
    unsigned at = client->read_bytes;
    unsigned length = sizeof client->head;
    char *data = (char *)&client->head;
    if (at >= sizeof client->head) {
        at -= sizeof client->head;
        data = (char *)&client->data;
        length = client->head.bytes;
    }
    int count = read(client->link.incoming, data + at, length - at);
    if (count <= 0)
        return count < 0 && errno == EAGAIN ? 0 : -1;
    client->read_bytes += count;
    if (client->read_bytes < sizeof client->head)
        return 1;
    if (!valid_packet(&client->head))
        return -1;
    if (client->read_bytes < sizeof client->head + client->head.bytes)
        return 1;
    client->read_bytes = 0;
    if (client->head.operation == DESK_NEXT) {
        client->state = EVENT;
    } else {
        client->reply = (struct desk_reply){.result = handle(client, base)};
        client->state = REPLY;
    }
    return 1;
}

/**
 * @brief Poll one connection once without waiting on either pipe.
 * @param[in,out] client Connection with its partial request or reply.
 * @param[in] base Connection's first view slot.
 * @return Negative on disconnect, one on progress, or zero when idle.
 */
static int step(struct client *client, unsigned base) {
    if (client->state == REQUEST)
        return read_request(client, base);
    if (client->state == EVENT) {
        if (!client->count)
            return 0;
        client->reply = (struct desk_reply){0, client->queue[client->first]};
        client->first = (client->first + 1u) % EVENT_LIMIT;
        --client->count;
        client->state = REPLY;
    }
    int bytes = write(client->link.outgoing, &client->reply, sizeof client->reply);
    if (bytes == (int)sizeof client->reply) {
        client->state = REQUEST;
        return 1;
    }
    return bytes < 0 && errno == EAGAIN ? 0 : -1;
}

void clients_step(uint16_t now) {
    for (unsigned i = 0; i < DESKTOP_CLIENTS; ++i) {
        struct client *client = &clients[i];
        if (!client->link.child)
            continue;
        int result = -1;
        if (!client->stalled && !desktop_channel_reap(&client->link)) {
            for (unsigned turn = 0; turn < 4; ++turn) {
                result = step(client, i * 2u);
                if (result <= 0)
                    break;
                client->last_activity = now;
            }
            if (views[i * 2u].handle && !client->count && client->state != REPLY &&
                !client->read_bytes)
                client->last_activity = now;
        }
        if (result < 0 || (uint16_t)(now - client->last_activity) >= CLIENT_TIMEOUT)
            disconnect(i);
    }
}

/**
 * @brief Paint a boxed label and clip its text to the rectangle.
 * @param[in] canvas Canvas clipped to the damaged part of the window body.
 * @param[in] draw A validated caption or button command.
 * @param[in] text Start of the label bytes.
 */
static void paint_caption(struct graphics_canvas canvas, const struct desktop_draw *draw,
                          const char *text) {
    struct video_rect rect = {draw->x, draw->y, draw->w, draw->h};
    unsigned bg = draw->color >> 4u;
    int button = (draw->kind & ~DESKTOP_MNEMONIC) == DESKTOP_BUTTON;
    if (button && draw->w > 2 && draw->h > 2) {
        graphics_fill(&canvas, &rect, 8);
        --rect.width;
        --rect.height;
        graphics_fill(&canvas, &rect, 15);
        ++rect.x;
        ++rect.y;
        --rect.width;
        --rect.height;
    }
    graphics_fill(&canvas, &rect, bg);
    if (draw->w <= 8 || draw->h < graphics_default_font.height)
        return;
    unsigned cells = (draw->w - 8u) / graphics_default_font.advance;
    unsigned length = draw->length - ((draw->kind & DESKTOP_MNEMONIC) != 0);
    unsigned count = length < cells ? length : cells;
    int16_t x = button ? draw->x + (draw->w - count * graphics_default_font.advance) / 2u
                       : draw->x + 4u;
    int16_t y = draw->y + (draw->h - graphics_default_font.height) / 2u;
    graphics_text(&canvas, &graphics_default_font, (struct graphics_point){x, y}, text, count,
                  draw->color & 15u);
    if (draw->kind & DESKTOP_MNEMONIC && draw->h > graphics_default_font.height) {
        unsigned position = text[length] - 32u;
        if (position < count) {
            rect = (struct video_rect){x + position * graphics_default_font.advance,
                                       y + graphics_default_font.height, 5, 1};
            graphics_fill(&canvas, &rect, draw->color & 15u);
        }
    }
}

void client_paint(unsigned slot, struct graphics_canvas canvas, struct video_rect body) {
    struct video_rect clip;
    if (!intersect(canvas.clip, body, &clip))
        return;
    canvas.clip = clip;
    graphics_origin(&canvas, (struct graphics_point){body.x, body.y});
    struct video_rect rect = {0, 0, body.width, body.height};
    const struct desktop_frame *frame = &views[slot].frame;
    graphics_fill(&canvas, &rect, frame->background);
    for (unsigned i = 0; i < frame->count; ++i) {
        const struct desktop_draw *draw = &frame->draw[i];
        if (draw->kind == DESKTOP_FILL) {
            rect = (struct video_rect){draw->x, draw->y, draw->w, draw->h};
            graphics_fill(&canvas, &rect, draw->color);
        } else if (draw->kind == DESKTOP_LABEL) {
            graphics_text(&canvas, &graphics_default_font,
                          (struct graphics_point){draw->x, draw->y}, frame->text + draw->offset,
                          draw->length, draw->color);
        } else
            paint_caption(canvas, draw, frame->text + draw->offset);
    }
}
