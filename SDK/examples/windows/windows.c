/**
 * @file windows.c
 * @brief Two examples of independently built windows using the public desktop API.
 */
#include <desktop.h>
#include <errno.h>
#include <string.h>

#ifndef PALETTE
#define PALETTE 0
#endif

#if PALETTE
#define WINDOW_TITLE "Colors"
#else
#define WINDOW_TITLE "Counter"
#endif

enum { NO_BUTTON = 255, BLACK = 0, NAVY = 1, PANEL = 7, WHITE = 15 };

enum { BUTTON_Y = 46, BUTTON_HEIGHT = 24, BUTTON_WIDTH = 94 };

static desktop_window_t main_window, modal_window;
static unsigned value, selected, choice, armed = NO_BUTTON;
static const char *notice = "Enter activates the selected button.";
static const char *const names[] = {"Navy", "Green", "Red", "Brown"};
static const uint8_t colors[] = {1, 2, 4, 6};

/**
 * @brief Add a solid rectangle to the frame.
 * @param[in,out] frame Presentation being assembled.
 * @param[in] x Body column.
 * @param[in] y Body row.
 * @param[in] w Width in pixels.
 * @param[in] h Height in pixels.
 * @param[in] color Palette index.
 */
static void box(struct desktop_frame *frame, unsigned x, unsigned y, unsigned w, unsigned h,
                unsigned color) {
    frame->draw[frame->count++] = (struct desktop_draw){x, y, w, h, DESKTOP_FILL, color, 0, 0};
}

/**
 * @brief Add a label and retain its bytes with the other drawing commands.
 * @param[in,out] frame Presentation being assembled.
 * @param[in] x Left edge in body pixels.
 * @param[in] y Top edge in body pixels.
 * @param[in] text Printable, terminated label.
 * @param[in] color Palette index.
 */
static void label(struct desktop_frame *frame, unsigned x, unsigned y, const char *text,
                  unsigned color) {
    unsigned length = strlen(text);
    frame->draw[frame->count++] =
        (struct desktop_draw){x, y, 0, 0, DESKTOP_LABEL, color, frame->chars, length};
    memcpy(frame->text + frame->chars, text, length);
    frame->chars += length;
}

/**
 * @brief Draw one of the counter's buttons.
 * @param[in,out] frame Presentation being assembled.
 * @param[in] index Zero for the left button, one for the right button.
 * @param[in] text Button label.
 * @param[in] active Nonzero to show the keyboard selection.
 */
static void button(struct desktop_frame *frame, unsigned index, const char *text, int active) {
    unsigned x = 12 + index * 105;
    box(frame, x, BUTTON_Y, BUTTON_WIDTH, BUTTON_HEIGHT, active ? NAVY : PANEL);
    label(frame, x + (BUTTON_WIDTH - strlen(text) * 6u) / 2u, BUTTON_Y + 8u, text,
          active ? WHITE : BLACK);
}

/**
 * @brief Draw the current palette and fill its preview with the selected color.
 * @param[in,out] frame Presentation being assembled.
 */
static void palette_frame(struct desktop_frame *frame) {
    label(frame, 12, 12, names[selected], BLACK);
    for (unsigned i = 0; i < sizeof colors; ++i)
        box(frame, 12 + i * 53, BUTTON_Y, 40, BUTTON_HEIGHT, colors[i]);
    box(frame, 12, 86, 218, 36, colors[selected]);
    label(frame, 12, 130, "Use the arrows or click a color.", BLACK);
}

/**
 * @brief Draw the counter's value and buttons, or its reset dialog.
 * @param[in,out] frame Presentation being assembled.
 * @param[in] modal Nonzero for the reset dialog.
 */
static void counter_frame(struct desktop_frame *frame, int modal) {
    char count[11] = "Count 0000";
    unsigned n = value, first = 10;
    do {
        count[--first] = '0' + n % 10u;
        n /= 10u;
    } while (n);
    unsigned target = 6;
    while (first < 10)
        count[target++] = count[first++];
    count[target] = 0;
    label(frame, 12, 12, modal ? "Reset the count to zero?" : count, BLACK);
    button(frame, 0, modal ? "Reset" : "Increment", (modal ? choice : selected) == 0);
    button(frame, 1, modal ? "Cancel" : "Reset", (modal ? choice : selected) == 1);
    if (!modal)
        label(frame, 12, 100, notice, BLACK);
}

/**
 * @brief Present a complete view if its window is still open.
 * @param[in] window Handle supplied with the event.
 * @return Nonzero if the frame was accepted or the queued event's handle just closed.
 */
static int paint(desktop_window_t window) {
    struct desktop_frame frame = {.background = WHITE};
    if (PALETTE)
        palette_frame(&frame);
    else
        counter_frame(&frame, window == modal_window);
    return desktop_present(window, &frame) == 0 || errno == EINVAL;
}

/**
 * @brief Run a counter action or open its reset dialog.
 * @param[in] window Main window or reset dialog receiving the action.
 * @param[in] index Activated button.
 * @return Nonzero if the action completed.
 */
static int activate(desktop_window_t window, unsigned index) {
    if (window == modal_window) {
        if (!index) {
            value = 0;
            notice = "Count reset.";
        }
        return desktop_close(window) == 0;
    }
    if (!index) {
        value = (value + 1u) % 10000u;
        notice = "Count increased.";
    } else {
        struct desktop_window_spec spec = {main_window, 220, 90, "Reset Count"};
        int handle = desktop_open(&spec);
        if (handle < 0)
            return 0;
        choice = 1;
        modal_window = handle;
    }
    return 1;
}

/**
 * @brief Apply traversal and activation in the focused view.
 * @param[in] event Keyboard event.
 * @return Nonzero while the application can continue handling events.
 */
static int keyboard(const struct desktop_event *event) {
    if (PALETTE) {
        if (!event->a && event->b == 0x4b)
            selected = (selected + 3u) % sizeof colors;
        else if ((!event->a && event->b == 0x4d) || event->a == '\t')
            selected = (selected + 1u) % sizeof colors;
        else
            return 1;
    } else {
        unsigned *focus = event->window == modal_window ? &choice : &selected;
        if (event->a == '\t')
            *focus ^= 1u;
        else if (event->a == '\r' || event->a == ' ')
            return activate(event->window, *focus) && paint(event->window);
        else if (event->a == 27 && event->window == modal_window)
            return desktop_close(modal_window) == 0;
        else
            return 1;
    }
    return paint(event->window);
}

/**
 * @brief Find the button under the pointer in its window.
 * @param[in] event Pointer event with body-relative coordinates.
 * @return Button index or NO_BUTTON outside the controls.
 */
static unsigned hit(const struct desktop_event *event) {
    unsigned count = PALETTE ? sizeof colors : 2u;
    if (event->y >= BUTTON_Y && event->y < BUTTON_Y + BUTTON_HEIGHT) {
        for (unsigned i = 0; i < count; ++i) {
            int x = 12 + i * (PALETTE ? 53 : 105);
            if (event->x >= x && event->x < x + (PALETTE ? 40 : BUTTON_WIDTH))
                return i;
        }
    }
    return NO_BUTTON;
}

/**
 * @brief Activate a button when a captured press releases over it.
 * @param[in] event Pointer state or button transition.
 * @return Nonzero while the application can continue handling events.
 */
static int point(const struct desktop_event *event) {
    if (!(event->b & 1u))
        return 1;
    unsigned button_id = hit(event);
    if (event->a & 1u) {
        armed = button_id;
        return 1;
    }
    unsigned old = armed;
    armed = NO_BUTTON;
    if (old == NO_BUTTON)
        return 1;
    if (button_id != old) {
        if (!PALETTE && event->window == main_window)
            notice = "Released outside the button.";
    } else if (PALETTE) {
        selected = old;
    } else if (!activate(event->window, old)) {
        return 0;
    }
    return paint(event->window);
}

/**
 * @brief Open one independent window and respond to the desktop's input queue.
 * @return Zero on close, or one on a failed startup or command.
 */
int main(void) {
    const struct desktop_window_spec spec = {0, 242, 148, WINDOW_TITLE};
    int handle = desktop_open(&spec);
    if (handle < 0)
        return 1;
    main_window = handle;
    struct desktop_event event;
    while (desktop_next_event(&event) == 0) {
        switch (event.type) {
            case DESKTOP_EXPOSE:
                if (!paint(event.window))
                    return 1;
                break;
            case DESKTOP_KEY:
                if (!keyboard(&event))
                    return 1;
                break;
            case DESKTOP_POINTER:
                if (!point(&event))
                    return 1;
                break;
            case DESKTOP_CANCEL:
                armed = NO_BUTTON;
                if (!PALETTE && event.window == main_window) {
                    notice = "Pointer capture canceled.";
                    if (!paint(event.window))
                        return 1;
                }
                break;
            case DESKTOP_CLOSED:
                if (event.window == main_window)
                    return 0;
                if (event.window == modal_window) {
                    modal_window = 0;
                    if (!paint(main_window))
                        return 1;
                }
                break;
        }
    }
    return errno == EPIPE ? 0 : 1;
}
