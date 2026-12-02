/**
 * @file process.h
 * @brief Declares foreground process scheduling, waiting and teardown.
 */

#ifndef CUPID16_PROCESS_H
#define CUPID16_PROCESS_H

#include "exec.h"
#include "pipe.h"

/**
 * @brief Number of foreground process slots, including the group root.
 */
#define PROCESS_LIMIT 4u

/**
 * @brief Run a foreground process group and restore the caller when the group
 * finishes.
 *
 * @param[in,out] table Mounted backing table for the group.
 * @param[in] image Loaded image whose allocations transfer to the root
 *     process.
 * @param[in] scratch Kernel transfer buffer of at least 512 bytes, borrowed
 *     until return.
 * @param[in] safe Nonzero to disable graphics and media writes for the group.
 * @return Exit status of the original program.
 */
uint16_t process_run(struct vfs_table *table, const struct exec_image *image, uint8_t *scratch,
                     uint16_t safe);

/**
 * @brief Save the interrupted application's frame and select the next ready
 * process.
 *
 * @param[in] frame Offset of the saved IRQ0 frame in the active process's SS.
 */
void process_tick(uint16_t frame);

/**
 * @brief Read display input or block until an event can be delivered.
 * @param[in] offset Validated near destination in the current process.
 * @param[in] frame Current saved register frame.
 * @param[in] mixed Nonzero for display and timer events, zero for a keyboard word.
 * @param[in] ticks Maximum wait for mixed input. Zero waits indefinitely.
 * @param[in] poll Nonzero to return immediately with or without an event.
 * @return Zero for delivery on a waiting call. A poll returns one on delivery or zero if empty.
 */
int16_t process_read_input(uint16_t offset, uint16_t frame, uint16_t mixed, uint16_t ticks,
                           uint16_t poll);

/**
 * @brief Start a relative timer owned by the current process.
 * @param[in] delay Ticks before the first deadline.
 * @param[in] interval Repeat interval, or zero for one shot.
 * @return Positive handle or negative errno.
 */
int16_t process_timer_start(uint16_t delay, uint16_t interval);

/**
 * @brief Start an appointment on the real-time clock for the current process.
 * @param[in] when UTC seconds since 1970-01-01.
 * @return Positive handle or negative errno.
 */
int16_t process_timer_at(int32_t when);

/**
 * @brief Cancel an owned timer and its pending event.
 * @param[in] id Owner-local timer handle.
 * @return Zero or negative errno.
 */
int16_t process_timer_cancel(uint16_t id);

/**
 * @brief Read a timer event, optionally blocking the current process.
 * @param[in] offset Validated near destination for a timer event.
 * @param[in] frame Current saved register frame.
 * @param[in] poll Nonzero to return immediately when no event is available.
 * @return One for delivery, zero for an empty poll, or negative errno.
 */
int16_t process_read_timer(uint16_t offset, uint16_t frame, uint16_t poll);

/**
 * @brief Clone the active process and retain its descriptors and text.
 *
 * @param[in] frame Offset of the calling process's saved register frame.
 * @return Child PID for the parent, -EAGAIN for a full table or -ENOMEM for
 *     insufficient memory. The child's saved AX is zero.
 */
int16_t process_fork(uint16_t frame);

/**
 * @brief Read the active process's PID.
 *
 * @param[out] parent Optional parent PID, or zero when the console owns the
 *     process.
 * @return Positive PID of the active process.
 */
int16_t process_id(uint16_t *parent);

/**
 * @brief Check whether the active foreground leader can change system power.
 *
 * @return Zero if the caller is the leader and its peers have exited, -EPERM
 *     for any other caller or -EBUSY if another process is live.
 */
int16_t process_power_status(void);

/**
 * @brief Checks the working directories of live foreground processes.
 *
 * @param[in] volume Native volume slot to check.
 * @param[in] inode Directory inode, or zero to check the entire volume.
 * @return Nonzero if a live process has a matching working directory.
 */
int process_uses_directory(uint16_t volume, vfs_ino_t inode);

/**
 * @brief Reap a matching child, parking the caller when required.
 *
 * @param[in] pid Child PID, -1 for any child, or zero or the negated root PID
 *     for the foreground group.
 * @param[in] status Optional near offset for the encoded exit status. Zero
 *     discards it.
 * @param[in] options WNOHANG to poll, otherwise zero to wait.
 * @param[in] frame Saved caller frame offset used if this operation blocks.
 * @return Child PID, zero when polling a live child, or -ECHILD if none
 *     matches.
 */
int16_t process_wait(int16_t pid, uint16_t status, uint16_t options, uint16_t frame);

/**
 * @brief Attempt pipe I/O and park the current frame until a blocked request
 * can progress.
 *
 * @param[in,out] io Transfer request with a validated application buffer.
 * @param[in] frame Offset of the saved syscall frame.
 * @return Completed byte count or negative error. A parked process resumes
 *     with the result in AX.
 */
int16_t process_pipe(struct pipe_io *io, uint16_t frame);

/**
 * @brief Resume parked pipe requests as data, buffer space or endpoint state
 * permits.
 */
void process_service_pipes(void);

/**
 * @brief Install a staged image and resume at its entry point.
 *
 * @param[in] image Prepared image whose allocations transfer to the calling
 *     process.
 */
_Noreturn void process_replace(const struct exec_image *image);

/**
 * @brief Release the current process's resources and wake a waiting parent.
 *
 * @param[in] status Process status. The low eight bits become the exit code.
 */
_Noreturn void process_exit(uint16_t status);

/**
 * @brief End a direct child and collect its process slot.
 * @param[in] pid Child PID.
 * @return Zero on success or -ECHILD if the caller does not own the child.
 */
int16_t process_terminate_child(int16_t pid);

#endif
