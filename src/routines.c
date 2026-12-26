/* PCRecomp ABI boundary for three independent native functions. The
 * generated entry remains available for nonstandard alias entries. */
#include "recomp_types.h"
#include "onh/core.h"
#include <stdio.h>

extern void onh_original_00493A60(void);
extern void onh_original_00451160(void);
extern void onh_original_00451180(void);
static unsigned lookups, sets, reads;
#define ONH_ENTRY(address) void sub_##address(void)

ONH_ENTRY(00493A60) {
    if (g_alias_entry) { onh_original_00493A60(); return; }
    uint32_t base = MEM32(g_ecx);
    uint16_t total = MEM16(g_ecx + 18), sorted = MEM16(g_ecx + 20);
    uint32_t key = MEM32(g_esp + 4);
    if (sorted > total || (total && !base)) {
        onh_original_00493A60();
        return;
    }
    ++lookups;
    ptrdiff_t index = onh_find(total ? (const void *)ADDR(base) : NULL, 12, total, sorted, key);
    g_eax = index < 0 ? 0 : base + 12 * (uint32_t)index;
    g_esp += 8;
}

ONH_ENTRY(00451160) {
    if (g_alias_entry) { onh_original_00451160(); return; }
    uint32_t requested = MEM32(g_esp + 4);
    ++sets;
    g_edx = requested ? 1000u % requested : 0;
    MEM32(g_ecx + 32) = g_eax = onh_period(requested);
    g_esp += 8;
}

ONH_ENTRY(00451180) {
    if (g_alias_entry) { onh_original_00451180(); return; }
    uint32_t period = MEM32(g_ecx + 32);
    ++reads;
    g_eax = onh_rate(period);
    g_edx = period ? 1000u % period : 0;
    g_esp += 4;
}

void onh_counters(void) {
    fprintf(stderr, "[OpenNeverhood] native searches=%u clock sets=%u reads=%u\n", lookups, sets, reads);
}
