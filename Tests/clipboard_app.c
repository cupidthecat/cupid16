/**
 * @file clipboard_app.c
 * @brief Exercise clipboard ownership across separately loaded native clients.
 */
#include <errno.h>
#include <string.h>
#include <sys/clipboard.h>
#include <sys/resource.h>
#include <unistd.h>

/** @brief Text copied by the first client before it exits. */
static const char text[] = "Text survives its source.\nReady to paste.";
/** @brief Buffer for the largest publishable payload. */
static uint8_t scratch[CLIPBOARD_BYTES + 1u];

/**
 * @brief Set text and confirm that a rejected write leaves it in place.
 * @return Zero or a diagnostic exit code.
 */
static int publish(void) {
    struct clipboard_item atom = {CLIPBOARD_TEXT, sizeof text - 1u, 0};
    memcpy(scratch, text, atom.bytes);
    if (clipboard_write(&atom, scratch) < 0)
        return 1;
    memset(scratch, 0, atom.bytes);
    atom.bytes = sizeof scratch;
    if (clipboard_write(&atom, scratch) >= 0 || errno != EINVAL)
        return 2;
    atom.format = 124;
    atom.bytes = 1;
    if (clipboard_write(&atom, scratch) >= 0 || errno != EINVAL)
        return 3;
    return 0;
}

/**
 * @brief Read the first client's text, then publish a maximum-size application item.
 * @return Zero or a diagnostic exit code.
 */
static int receive(void) {
    struct clipboard_item atom;
    if (clipboard_read(&atom, 0, 0) != 0 || atom.format != CLIPBOARD_TEXT ||
        atom.bytes != sizeof text - 1u || !atom.revision || resource_compact() < 0)
        return 10;
    uint16_t previous = atom.revision;
    struct clipboard_item untouched = {99, 10, 11};
    uint8_t byte = 42;
    if (clipboard_read(&untouched, &byte, 1) >= 0 || errno != ERANGE || untouched.format != 99 ||
        untouched.bytes != 10 || untouched.revision != 11 || byte != 42)
        return 11;
    if (clipboard_read(&atom, scratch, sizeof scratch) != sizeof text - 1 ||
        atom.revision != previous || memcmp(scratch, text, sizeof text - 1u))
        return 12;
    struct clipboard_item offer = {CLIPBOARD_PRIVATE + 7, CLIPBOARD_BYTES, previous};
    for (unsigned i = 0; i < sizeof scratch; ++i)
        scratch[i] = i * 17u + i / 256u;
    if (clipboard_write(&offer, scratch) < 0)
        return 13;
    const struct clipboard_item stale = {CLIPBOARD_EMPTY, 0, previous};
    if (clipboard_write(&stale, 0) >= 0 || errno != EAGAIN)
        return 14;
    return 0;
}

/**
 * @brief Confirm private data, negotiated effects and conditional clear.
 * @return Zero or a diagnostic exit code.
 */
static int finish(void) {
    struct clipboard_item atom;
    if (clipboard_read(&atom, scratch, sizeof scratch) != CLIPBOARD_BYTES ||
        atom.format != CLIPBOARD_PRIVATE + 7 || atom.bytes != CLIPBOARD_BYTES)
        return 20;
    for (unsigned i = 0; i < CLIPBOARD_BYTES; ++i)
        if (scratch[i] != (uint8_t)(i * 17u + i / 256u))
            return 21;
    const struct clipboard_acceptance choices[] = {
        {CLIPBOARD_TEXT, CLIPBOARD_COPY}, {CLIPBOARD_FILES, CLIPBOARD_COPY | CLIPBOARD_MOVE}};
    if (clipboard_negotiate(atom.format, CLIPBOARD_COPY, choices, 2) ||
        clipboard_negotiate(CLIPBOARD_TEXT, CLIPBOARD_MOVE, choices, 2) ||
        clipboard_negotiate(CLIPBOARD_FILES, CLIPBOARD_MOVE, choices, 2) != CLIPBOARD_MOVE ||
        clipboard_negotiate(CLIPBOARD_FILES, CLIPBOARD_COPY | CLIPBOARD_MOVE, choices, 2) !=
            CLIPBOARD_COPY)
        return 22;
    atom.format = CLIPBOARD_EMPTY;
    atom.bytes = 0;
    if (clipboard_write(&atom, 0) < 0 || clipboard_read(&atom, scratch, sizeof scratch) != 0 ||
        atom.format != CLIPBOARD_EMPTY || atom.bytes)
        return 23;
    return 0;
}

/**
 * @brief Select the role of this client.
 * @param[in] argc Number of arguments.
 * @param[in] argv Program name and optional role.
 * @return Zero on success or a diagnostic exit code.
 */
int main(int argc, char **argv) {
    if (argc != 2)
        return 24;
    if (!strcmp(argv[1], "write"))
        return publish();
    if (!strcmp(argv[1], "read"))
        return receive();
    if (!strcmp(argv[1], "finish"))
        return finish();
    return 25;
}
