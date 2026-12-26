#ifndef OPENNEVERHOOD_CORE_H
#define OPENNEVERHOOD_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A sorted prefix followed by resources added since the last sort.
 * The stride lets the caller use the same search on host and retail records.
 * The first field in each record is a little-endian 32-bit resource ID. */
ptrdiff_t onh_find(const void *records, size_t stride, size_t length,
                   size_t sorted, uint32_t id);

/* Both directions of the game's integer frame clock use truncated division.
 * A zero input is invalid. */
uint32_t onh_period(uint32_t rate);
uint32_t onh_rate(uint32_t milliseconds);

#ifdef __cplusplus
}
#endif
#endif
