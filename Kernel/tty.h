#ifndef CUPID16_TTY_H
#define CUPID16_TTY_H

#include <stdint.h>

/** Clear input and output state before launching a foreground program. */
void tty_reset(void);

/**
 * Wait for an edited line and return up to limit bytes from it.
 * @param bytes Receives a buffer valid until the next terminal read or reset.
 * @return The number of bytes available, or zero at end of input.
 */
uint16_t tty_read(const uint8_t **bytes, uint16_t limit);

/** Write bytes to the console, turning bare LF into CRLF. */
void tty_write(const uint8_t *bytes, uint16_t count);

#endif
