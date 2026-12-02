/**
 * @file clients.h
 * @brief Window ownership and event delivery for separate desktop processes.
 */
#ifndef CUPID16_DESKTOP_CLIENTS_H
#define CUPID16_DESKTOP_CLIENTS_H

#include <desktop.h>
#include <graphics.h>

#define DESKTOP_CLIENTS 2u      ///< Process slots shared with document applications.
#define DESKTOP_CLIENT_VIEWS 4u ///< Each client can own one normal and one modal window.

/** @brief Count child connections currently owned by the desktop. */
unsigned clients_active(void);

/**
 * @brief Start a windowed application on a fresh channel.
 * @param[in] path Resolved executable name.
 * @param[in] now Current BIOS tick for the startup deadline.
 * @return Nonzero when the desktop is waiting for its first window.
 */
int clients_start(const char *path, uint16_t now);

/**
 * @brief Advance each channel without waiting for a child.
 * @param[in] now Current BIOS tick.
 */
void clients_step(uint16_t now);

/** @brief Close channels and release their children during desktop shutdown. */
void clients_stop(void);

/**
 * @brief Look up a window's caption.
 * @param[in] slot Client view slot.
 * @return Window title owned by the client table, or an empty string.
 */
const char *client_title(unsigned slot);

/**
 * @brief Resolve the actual target for activation within this application.
 * @param[in] slot View the user requested.
 * @return The modal child when present, otherwise slot.
 */
unsigned client_modal(unsigned slot);

/**
 * @brief Deliver a desktop event to one live view.
 * @param[in] slot Target client view slot.
 * @param[in] event Event whose handle is filled by the router.
 */
void client_event(unsigned slot, struct desktop_event event);

/**
 * @brief Replay the most recent frame within the body and current damage clip.
 * @param[in] slot Client view slot.
 * @param[in] canvas Screen canvas for the visible damage.
 * @param[in] body Client body in screen coordinates.
 */
void client_paint(unsigned slot, struct graphics_canvas canvas, struct video_rect body);

/**
 * @brief Close the view from the desktop and queue its final event.
 * @param[in] slot Client view slot.
 */
void client_close(unsigned slot);

/**
 * @brief Insert a client's new view into the desktop's window stack.
 * @param[in] slot Client view slot.
 * @param[in] spec Initial title, size and ownership.
 */
void desktop_client_open(unsigned slot, const struct desktop_window_spec *spec);

/**
 * @brief Remove a client's view and invalidate its old area.
 * @param[in] slot Client view slot.
 */
void desktop_client_remove(unsigned slot);

/**
 * @brief Repaint a changed client presentation.
 * @param[in] slot Client view slot.
 */
void desktop_client_damage(unsigned slot);

#endif
