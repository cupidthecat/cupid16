#include "tty.h"

#define LINE_BYTES 128u
#define END_OF_INPUT 4u
#define DELETE 127u

extern uint16_t console_getc(void);
extern void console_file_byte(uint16_t byte);

static uint8_t line[LINE_BYTES];
static const uint8_t tab_echo[] = "        ";
static uint16_t next_byte;
static uint16_t line_end;
static uint8_t previous_output;

void tty_reset(void)
{
    next_byte = 0;
    line_end = 0;
    previous_output = 0;
}

/** Send a console byte through the same newline handling as terminal echo. */
static void put_byte(uint8_t byte)
{
    if (byte == '\n' && previous_output != '\r') {
        console_file_byte('\r');
    }
    console_file_byte(byte);
    previous_output = byte;
}

void tty_write(const uint8_t *bytes, uint16_t count)
{
    uint16_t index;

    for (index = 0; index < count; ++index) {
        put_byte(bytes[index]);
    }
}

/** Erase one displayed byte, or each of the spaces shown for a tab. */
static void erase_byte(uint8_t byte)
{
    static const uint8_t erase[] = {'\b', ' ', '\b'};
    uint16_t spaces = byte == '\t' ? sizeof tab_echo - 1u : 1u;

    while (spaces-- != 0) {
        tty_write(erase, sizeof erase);
    }
}

/** Collect one line, keeping one byte free for the newline. */
static void collect_line(void)
{
    uint8_t byte;

    next_byte = 0;
    line_end = 0;
    for (;;) {
        byte = (uint8_t)console_getc();
        if (byte == END_OF_INPUT) {
            return;
        }
        if (byte == '\n') {
            line[line_end++] = byte;
            put_byte(byte);
            return;
        }
        if (byte == '\b' || byte == DELETE) {
            if (line_end != 0) {
                erase_byte(line[--line_end]);
            }
        } else if ((byte >= ' ' || byte == '\t') && line_end < sizeof line - 1u) {
            line[line_end++] = byte;
            if (byte == '\t') {
                tty_write(tab_echo, sizeof tab_echo - 1u);
            } else {
                put_byte(byte);
            }
        }
    }
}

uint16_t tty_read(const uint8_t **bytes, uint16_t limit)
{
    uint16_t count;

    if (limit != 0 && next_byte == line_end) {
        collect_line();
    }
    count = line_end - next_byte;
    if (count > limit) {
        count = limit;
    }
    *bytes = line + next_byte;
    next_byte += count;
    return count;
}
