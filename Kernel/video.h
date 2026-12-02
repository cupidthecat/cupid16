/**
 * @file video.h
 * @brief Screen lifetime and clipped drawing for foreground system calls.
 */
#ifndef CUPID16_KERNEL_VIDEO_H
#define CUPID16_KERNEL_VIDEO_H

#include "../LibC/include/sys/video.h"

/** @brief Native graphics mode currently owning the screen, or zero. */
extern uint16_t graphics_active;

/**
 * @brief Copy a validated user buffer to a visible packed VGA row.
 * @param[in] offset Aperture byte for the first pixel.
 * @param[in] segment User data segment.
 * @param[in] source User offset of the first palette index.
 * @param[in] count Number of visible pixels to transfer.
 */
void vga_write_row(uint16_t offset, uint16_t segment, uint16_t source, uint16_t count);

/**
 * @brief Switch to a VGA mode and remember the display setting before acquisition.
 * @param[in] mode VIDEO_PLANAR or VIDEO_INDEXED.
 * @return Zero on success or a negative native error code.
 */
int16_t screen_mode(uint16_t mode);

/**
 * @brief Read or write a hardware palette entry after checking its index and components.
 * @param[in] index Pixel index in the active graphics mode.
 * @param[in,out] color Kernel buffer for a VGA color.
 * @param[in] write Nonzero to write the supplied color.
 * @return Zero on success or a negative error code.
 */
int16_t screen_palette(uint16_t index, struct video_rgb *color, int write);

/**
 * @brief Read a nonempty, validated span into user memory as byte indices.
 * @param[in] row Visible scanline span.
 * @param[in] segment User data segment.
 * @param[in] pixels Offset of the writable near buffer.
 */
void screen_read_row(const struct video_row *row, uint16_t segment, uint16_t pixels);

/** @brief Restore the mode saved at the beginning of the drawing session. */
void screen_restore(void);

/**
 * @brief Clip and fill a rectangle in the active graphics mode.
 * @param[in] area Rectangle copied into kernel memory.
 * @param[in] color Palette index.
 * @return Zero on success or a negative native error code.
 */
int16_t screen_fill(const struct video_rect *area, uint16_t color);

/**
 * @brief Transfer pixels after the syscall has checked display ownership.
 * @param[in] area Screen coordinates copied from the caller.
 * @param[in] mix Operation on the source and destination indices.
 * @return Zero on success or a negative error for an invalid rectangle or operation.
 */
int16_t screen_transfer(const struct video_transfer *area, uint16_t mix);

#endif
