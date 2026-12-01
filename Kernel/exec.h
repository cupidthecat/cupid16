/**
 * @file exec.h
 * @brief Describes the real-mode executable loader and program entry state.
 */
#ifndef CUPID16_EXEC_H
#define CUPID16_EXEC_H

#include "vfs.h"

#define EXEC_ARG_LIMIT 8u
#define EXEC_OWNER 0x4558u

enum exec_status {
    EXEC_OK,
    EXEC_BAD_IMAGE,
    EXEC_IO,
    EXEC_NO_MEMORY,
    EXEC_BAD_ARGUMENTS,
    EXEC_ARGUMENT_LIMIT,
};

/**
 * @brief Entry state and segment ownership of a loaded application.
 */
struct exec_image {
    uint16_t code_segment; ///< Shared near text and initial CS.
    uint16_t far_segment;  ///< Shared far text, or zero for a near executable.
    uint16_t data_segment; ///< Private data, heap and stack segment.
    uint16_t extent;       ///< Total bytes in the data allocation.
    uint16_t data_end;     ///< First byte after BSS.
    uint16_t entry;        ///< Entry offset in near text.
    uint16_t stack;        ///< Initial stack pointer.
    uint16_t stack_hint;   ///< Stack reservation passed in DX.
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

#endif
