/**
 * @file exec.h
 * @brief Describes the real-mode executable loader and program entry state.
 */
#ifndef CUPID16_EXEC_H
#define CUPID16_EXEC_H

#include "vfs.h"

/**
 * @brief Maximum argument count accepted by the monitor launcher.
 */
#define EXEC_ARG_LIMIT 8u
/**
 * @brief Arena owner tag for allocations made by the executable loader.
 */
#define EXEC_OWNER 0x4558u

/**
 * @brief Result of preparing or starting an application image.
 */
enum exec_status {
    EXEC_OK,             ///< Image operation completed.
    EXEC_BAD_IMAGE,      ///< Invalid executable layout, packed data or relocation.
    EXEC_IO,             ///< Filesystem I/O failed.
    EXEC_NO_MEMORY,      ///< Arena could not supply the required segments.
    EXEC_BAD_ARGUMENTS,  ///< Invalid startup vectors or strings.
    EXEC_ARGUMENT_LIMIT, ///< Arguments exceed available startup space.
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
 * @brief Load and run a foreground executable and its descendants.
 *
 * @param[in,out] table Mounted table holding the executable.
 * @param[in] descriptor Regular file positioned at the start of its header.
 * @param[in] argc Argument count including the program name, from one through
 *     EXEC_ARG_LIMIT.
 * @param[in] argv Near pointers to argc NUL-terminated strings. The first
 *     names the program.
 * @param[in] safe Nonzero to disable graphics and media writes for the group.
 * @param[out] exit_status Original program's low eight exit bits on success.
 * @return EXEC_OK when control returns to the monitor, or a load or startup
 *     error.
 */
enum exec_status exec_foreground(struct vfs_table *table, uint16_t descriptor, uint16_t argc,
                                 const char *const *argv, uint16_t safe, uint16_t *exit_status);

/**
 * @brief Stage a replacement image while the caller retains its running image.
 *
 * @param[in,out] table Mounted table holding the executable.
 * @param[in] descriptor Regular file positioned at its header.
 * @param[in] segment Caller segment containing the packed startup block.
 * @param[in] offset Byte offset of the block in that segment.
 * @param[in] length Validated block length in bytes.
 * @param[out] image Staged allocations and entry registers on success, ready
 *     for process_replace.
 * @return EXEC_OK with a complete image on success, or a load or startup error
 *     after releasing staged allocations.
 */
enum exec_status exec_prepare(struct vfs_table *table, uint16_t descriptor, uint16_t segment,
                              uint16_t offset, uint16_t length, struct exec_image *image);

#endif
