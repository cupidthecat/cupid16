/**
 * @file clipboard.h
 * @brief System ownership of a bounded clipboard snapshot.
 */
#ifndef CUPID16_KERNEL_CLIPBOARD_H
#define CUPID16_KERNEL_CLIPBOARD_H

#include "../../LibC/include/sys/clipboard.h"

/**
 * @brief Replace the stored snapshot using a previously validated payload range.
 * @param[in] offer Kernel copy of the request header.
 * @param[in] segment Caller's data segment.
 * @param[in] data Offset of offer->bytes readable bytes in segment.
 * @return Zero on success or a negative errno.
 */
int16_t clipboard_store(const struct clipboard_item *offer, uint16_t segment, uint16_t data);

/**
 * @brief Copy the current snapshot into validated application ranges.
 * @param[in] segment Caller's data segment.
 * @param[in] item Offset of the writable metadata record.
 * @param[in] data Offset of the optional payload buffer.
 * @param[in] capacity Byte size of the payload buffer, or zero for metadata only.
 * @return Copied bytes, zero for metadata or an empty item, or a negative errno.
 */
int16_t clipboard_fetch(uint16_t segment, uint16_t item, uint16_t data, uint16_t capacity);

#endif
