#ifndef ONH_SAVEFILE_H
#define ONH_SAVEFILE_H

#include <stdio.h>
#include <stdint.h>

/* The file format stays compatible with PCRecomp. Each line is one value.
 * Callback data only live for the duration of the callback. */
typedef int (*OnhRecord)(const char *key, const char *name, unsigned type,
                         const void *bytes, uint32_t size, void *context);
typedef int (*OnhWrite)(FILE *out, void *context);
int onh_load_saves(const char *file, OnhRecord accept, void *context);
int onh_replace_saves(const char *file, OnhWrite write_all, void *context);

#endif
