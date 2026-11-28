#pragma once
#include <stddef.h>
#include <stdint.h>
/* BK7258 emits progressive Baseline I/P, one reference, no B pictures.
 * Explicit VUI limits prevent players inferring a level-based reorder queue.
 * Return the number of rewritten SPS NALs, or -1 for an unsupported SPS. */
int ipcam_h264_low_delay(uint8_t *annexb, uint32_t *length, size_t capacity);
