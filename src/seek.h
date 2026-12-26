/* The indexed image and six-bit palette immediately BEFORE a Smacker frame.
 * The target frame (including its sound and palette) is always handled by
 * the decoder. Only silent replay of earlier deltas can be skipped. */
#ifndef ONH_SEEK_H
#define ONH_SEEK_H
#include <stdint.h>
#include <stddef.h>

uint32_t onh_restore_prefix(uint32_t handle, uint32_t target, uint8_t *pixels,
                            size_t size, uint8_t *palette);
void onh_store_prefix(uint32_t handle, uint32_t frame, uint32_t target,
                      const uint8_t *pixels, size_t size, const uint8_t *palette);
void onh_close_prefix(uint32_t handle);
void onh_report_seeks(void);
#endif
