#include "onh/core.h"

static uint32_t id_at(const unsigned char *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

ptrdiff_t onh_find(const void *records, size_t stride, size_t length,
                   size_t sorted, uint32_t id) {
    if (!records || stride < 4 || sorted > length || length > PTRDIFF_MAX / stride)
        return -1;
    const unsigned char *bytes = records;
    size_t first = 0, end = sorted;
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        uint32_t candidate = id_at(bytes + mid * stride);
        if (candidate == id) return (ptrdiff_t)mid;
        if (id < candidate) end = mid;
        else first = mid + 1;
    }
    for (size_t i = sorted; i < length; ++i)
        if (id_at(bytes + i * stride) == id) return (ptrdiff_t)i;
    return -1;
}

uint32_t onh_period(uint32_t rate) { return rate ? 1000u / rate : 0; }
uint32_t onh_rate(uint32_t milliseconds) { return milliseconds ? 1000u / milliseconds : 0; }
