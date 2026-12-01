#ifndef CUPID16_EXEC_H
#define CUPID16_EXEC_H

#include "vfs.h"

#define EXEC_ARG_LIMIT 8u

enum exec_status {
    EXEC_OK,
    EXEC_BAD_IMAGE,
    EXEC_IO,
    EXEC_NO_MEMORY,
    EXEC_BAD_ARGUMENTS,
    EXEC_ARGUMENT_LIMIT,
};

struct exec_image {
    uint16_t code_segment;
    uint16_t data_segment;
    uint16_t extent;
    uint16_t data_end;
    uint16_t entry;
    uint16_t stack;
    uint16_t stack_hint;
};

/**
 * Load a split-I/D a.out image, then run it until it calls exit.
 * @param descriptor A regular file positioned at the start of its image.
 * @param argv Near strings. The first argument is the executable path.
 * @param exit_status Receives the application's low eight exit bits.
 */
enum exec_status exec_foreground(struct vfs_table *table, uint16_t descriptor,
                                  uint16_t argc, const char *const *argv, uint16_t *exit_status);

/** Load a replacement and rebase its packed startup block without touching the live image. */
enum exec_status exec_prepare(struct vfs_table *table, uint16_t descriptor, uint16_t segment,
                              uint16_t offset, uint16_t length, struct exec_image *image);

/** Install the prepared image, retaining the caller's descriptors and console return point. */
_Noreturn void exec_replace(const struct exec_image *image);

#endif
