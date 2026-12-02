/**
 * @file desktop.h
 * @brief Create windows and exchange drawing and input with the Cupid16 desktop.
 */
#ifndef CUPID16_DESKTOP_H
#define CUPID16_DESKTOP_H

#include <stdint.h>

#define DESKTOP_TITLE_BYTES 25u ///< Window title capacity, including its terminator.
#define DESKTOP_DRAW_LIMIT 16u  ///< Drawing commands in one complete presentation.
#define DESKTOP_TEXT_BYTES 144u ///< Shared storage for labels in one presentation.

/** @brief A window handle scoped to the process's connection to the desktop. */
typedef uint16_t desktop_window_t;

/** @brief An input or lifetime event sent by the desktop. */
enum desktop_event_type {
    DESKTOP_EXPOSE = 1, ///< The body is visible or resized. w and h give its current extent.
    DESKTOP_FOCUS,      ///< a is one on activation and zero on loss of keyboard focus.
    DESKTOP_KEY,        ///< a and b are the BIOS character and scan code.
    DESKTOP_POINTER,    ///< Local x and y, buttons in a and changed buttons in b.
    DESKTOP_CANCEL,     ///< An active pointer capture ended without a release.
    DESKTOP_CLOSED      ///< The desktop closed this handle. Further requests fail.
};

/** @brief One queued event. Fields unused by an event type are zero. */
struct desktop_event {
    uint16_t type;           ///< One desktop_event_type value.
    desktop_window_t window; ///< Target window.
    int16_t x;               ///< Pointer column relative to the body, possibly outside it.
    int16_t y;               ///< Pointer row relative to the body, possibly outside it.
    uint16_t w;              ///< Body width for an exposure.
    uint16_t h;              ///< Body height for an exposure.
    uint16_t a;              ///< Active buttons, activation flag, or BIOS character.
    uint16_t b;              ///< Changed buttons or BIOS scan code.
};

/** @brief Initial window size and optional owner for an application-modal window. */
struct desktop_window_spec {
    desktop_window_t owner; ///< Zero for the main window, its handle for a modal child.
    uint16_t width;         ///< Requested body width in pixels, subject to desktop bounds.
    uint16_t height;        ///< Requested body height in pixels, subject to desktop bounds.
    char title[DESKTOP_TITLE_BYTES]; ///< Printable ASCII window title.
};

/** @brief Drawing primitives replayed whenever the desktop repaints a window. */
enum desktop_primitive {
    DESKTOP_FILL = 1, ///< Solid rectangle.
    DESKTOP_LABEL,   ///< Text at its drawing origin.
    DESKTOP_CAPTION, ///< Filled rectangle with a left-aligned label.
    DESKTOP_BUTTON,  ///< Framed rectangle with a centered label.
    DESKTOP_MNEMONIC = 128 ///< Caption or button flag. Final text byte is 32 plus the underline index.
};

/** @brief One rectangle or one run of system-font glyphs in body coordinates. */
struct desktop_draw {
    uint16_t x;     ///< Left edge in body pixels.
    uint16_t y;     ///< Top edge in body pixels.
    uint16_t w;     ///< Fill width in pixels. Ignored for a label.
    uint16_t h;     ///< Fill height in pixels. Ignored for a label.
    uint8_t kind;   ///< One desktop_primitive value.
    uint8_t color;  ///< Palette index. For caption and button, background in the high nibble.
    uint8_t offset; ///< First label byte in desktop_frame.text.
    uint8_t length; ///< Number of label bytes, with no terminator required.
};

/** @brief Complete, opaque presentation retained until replaced or closed. */
struct desktop_frame {
    uint8_t background; ///< Default 16-color palette index for the body.
    uint8_t count;      ///< Populated draw entries, in back-to-front order.
    uint8_t chars;      ///< Used text bytes. Labels must use printable ASCII.
    uint8_t reserved;   ///< Zero.
    struct desktop_draw draw[DESKTOP_DRAW_LIMIT]; ///< Ordered drawing commands.
    char text[DESKTOP_TEXT_BYTES];                ///< Label storage referenced by offset.
};

/**
 * @brief Open a main or modal window over the desktop connection.
 * @param[in] spec Initial body size, title and optional owner.
 * @return Positive window handle or -1 with errno set.
 * @pre Launch the process from the desktop Applications menu.
 */
int desktop_open(const struct desktop_window_spec *spec);

/**
 * @brief Replace a complete window presentation. The caller can then reuse its buffer.
 * @param[in] window Live handle from desktop_open.
 * @param[in] frame Complete body description.
 * @return Zero on success or -1 with errno set. The last frame survives a rejected update.
 */
int desktop_present(desktop_window_t window, const struct desktop_frame *frame);

/**
 * @brief Close a window and its modal child, if present.
 * @param[in] window Live handle from desktop_open.
 * @return Zero on success or -1 with errno set.
 */
int desktop_close(desktop_window_t window);

/**
 * @brief Wait for the next event across all windows on this connection.
 * @param[out] event Receives one event on success.
 * @return Zero on success or -1 with errno set, including EPIPE when disconnected.
 */
int desktop_next_event(struct desktop_event *event);

#endif
