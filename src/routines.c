/* PCRecomp ABI boundary for native functions. The
 * generated entry remains available for nonstandard alias entries. */
#include "recomp_types.h"
#include "onh/core.h"
#include <stdio.h>
#include <stdlib.h>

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


/* The supported image starts small asynchronous resource and audio jobs.
 * The translated caller can retire a buffer while a detached host thread
 * still uses it. Run these two finite workers on the current machine and let
 * their original completion routines publish the result or free the task.
 * Leave every other worker and nonstandard entry with the original scheduler. */
extern uint32_t hle_call_guest(uint32_t va, int nargs, const uint32_t *args);
extern void onh_original_00492190(void);
static unsigned resource_jobs, stream_jobs;
ONH_ENTRY(00492190) {
    uint32_t self = g_ecx;
    if (g_alias_entry || !self || !MEM32(self)) {
        onh_original_00492190();
        return;
    }
    uint32_t method = MEM32(MEM32(self) + 8);
    if (method != 0x00492270 && method != 0x00492320) {
        onh_original_00492190();
        return;
    }
    if (MEM8(self + 5)) {
        g_eax &= ~255u;
    } else {
        if (method == 0x00492270) ++resource_jobs;
        else ++stream_jobs;
        MEM8(self + 5) = 1;
        MEM8(self + 6) = 0;
        MEM32(self + 8) = 0; /* No host thread handle to close. */
        hle_call_guest(0x00492180, 1, &self);
        /* A self-deleting worker is no longer valid here. */
        g_eax = 1;
    }
    g_esp += 4;
}

/* The lift has both of the room's platform handlers but misses the
 * intervening callback registered in a scene script. Its actor has to
 * finish a pending change of posture before taking the riding pose. */
extern void sub_0041CF10(void); /* finish posture change, optionally defer */
extern void sub_00438120(void); /* select animation and frame range */
static unsigned rides;

static void actor_call(uint32_t actor, void (*method)(void)) {
    uint32_t caller = g_cur_func;
    g_ecx = actor;
    PUSH32(g_esp, RECOMP_RETADDR);
    method();
    g_cur_func = caller;
}

ONH_ENTRY(00442460) {
    const uint32_t actor = g_ecx;
    PUSH32(g_esp, 0x00442460u);
    actor_call(actor, sub_0041CF10);
    if (!(g_eax & 255u)) {
        ++rides;
        MEM8(actor + 0xf9) = 1;
        PUSH32(g_esp, UINT32_MAX);
        PUSH32(g_esp, 0);
        PUSH32(g_esp, 0x5420e254u);
        actor_call(actor, sub_00438120);
        MEM32(actor + 4) = 0x0041c750u;    /* actor update */
        MEM32(actor + 8) = 0x0041d360u;    /* animation messages */
        MEM32(actor + 0x14) = 0x00442430u; /* follow the platform */
        MEM8(actor + 0xe5) = 1;
    }
    g_esp += 4;
}

/* At five specific surface Release sites, the caller sends a remaining
 * reference count to the HRESULT printer. Aggregate only 1. Never filter
 * a Lock or Unlock result, even when its diagnostic label is identical. */
extern void sub_00451910(void);
static unsigned collapsed;
void onh_surface_count(void) {
    static int verbose = -1;
    if (verbose < 0) verbose = getenv("ONH_RAW_DIAGNOSTICS") != NULL;
    if (verbose || MEM32(g_esp + 8) != 1) {
        sub_00451910();
        return;
    }
    ++collapsed;
    g_esp += 4; /* caller removes both arguments */
}

void onh_counters(void) {
    if (collapsed) fprintf(stderr, "[OpenNeverhood] surface refcount messages=%u\n", collapsed);
    fprintf(stderr, "[OpenNeverhood] platform rides=%u\n", rides);
    fprintf(stderr, "[OpenNeverhood] resource jobs=%u stream jobs=%u\n", resource_jobs, stream_jobs);
    fprintf(stderr, "[OpenNeverhood] native searches=%u clock sets=%u reads=%u\n", lookups, sets, reads);
}
