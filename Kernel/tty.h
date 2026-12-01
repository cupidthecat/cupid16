/**
 * @file tty.h
 * @brief Declares the foreground terminal's line input and console output
 * interfaces.
 */

#ifndef CUPID16_TTY_H
#define CUPID16_TTY_H

#include <stdint.h>

/**
 * @brief Discard queued input and reset newline handling before a foreground
 * launch.
 */
void tty_reset(void);

/**
 * @brief Read from the current edited line, waiting for input if necessary.
 *
 * @param[out] bytes Borrowed bytes valid until the next terminal read or
 *     reset.
 * @param[in] limit Maximum number of bytes to return.
 * @return Byte count, or zero for end of input or a zero limit.
 */
uint16_t tty_read(const uint8_t **bytes, uint16_t limit);

/**
 * @brief Send bytes to the console, translating bare LF to CRLF.
 *
 * @param[in] bytes Input range of at least count bytes.
 * @param[in] count Number of bytes to write.
 */
void tty_write(const uint8_t *bytes, uint16_t count);

#endif
