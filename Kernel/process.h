#ifndef CUPID16_PROCESS_H
#define CUPID16_PROCESS_H

#include "exec.h"
#include "pipe.h"

#define PROCESS_LIMIT 4u

/** Run an image and its children, then return the original program's status. */
uint16_t process_run(struct vfs_table *table, const struct exec_image *image, uint8_t *scratch);

/** Save an IRQ0 frame and select the next runnable application. */
void process_tick(uint16_t frame);

/** Clone the calling application and return its child's PID. */
int16_t process_fork(uint16_t frame);

/** Return the active PID and optionally report its parent PID. */
int16_t process_id(uint16_t *parent);

/**
 * @brief Checks the working directories of live foreground processes.
 * @param[in] inode Directory inode on the foreground volume.
 * @return Nonzero if a live process uses the directory.
 */
int process_uses_directory(uint16_t inode);

/** Wait for a matching child or report its exit status immediately. */
int16_t process_wait(int16_t pid, uint16_t status, uint16_t options, uint16_t frame);

/** Transfer pipe data or park the current process until its endpoint can progress. */
int16_t process_pipe(struct pipe_io *io, uint16_t frame);

/** Complete pending reads and writes after a pipe changes. */
void process_service_pipes(void);

/** Keep handles while installing a prepared executable image. */
_Noreturn void process_replace(const struct exec_image *image);

/** Release the caller's resources and wake a parent waiting for its status. */
_Noreturn void process_exit(uint16_t status);

#endif
