/*
 * Minimal Apple DART (T8020-style) IOMMU model.
 *
 * Register layout derived from Linux drivers/iommu/apple-dart.c and U-Boot
 * apple_dart.c (both GPL-2.0, register defs are hardware facts):
 *   DART_TCR(sid)    = 0x100 + sid*4
 *       bit7 TRANSLATE_ENABLE, bit8 BYPASS_DART, bit12 BYPASS_DAPF
 *   DART_TTBR(sid,i) = 0x200 + sid*0x10 + i*4
 *       bit31 VALID, physical table base = value << 12
 *   PARAMS2 @0x04 bit0 BYPASS_SUPPORT (we report 1)
 *
 * Page table: T8020 DART uses 3 levels of 64-bit descriptors with a
 * configurable page shift from PARAMS1[27:24]. We implement the common
 * 16 KiB page / 3-level case. Descriptor low bits:
 *   bit0 = valid, bit1 = leaf(PMD), bit2 = leaf(PTE)
 *   address = desc & ~0xfff (4 KiB aligned table base)
 *
 * The point is to give guest display/DMA drivers a DART that responds and
 * translates IOVA->PA into our fake RAM, so they don't fault on MMIO access.
 */
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "ry_dart.h"

/* Per-stream state: TCR + 4 TTBRs. */
static uint32_t g_tcr[RY_DART_STREAMS];
static uint32_t g_ttbr[RY_DART_STREAMS][RY_DART_TTBR_N];
static uint8_t *g_ram;
static uint64_t g_ram_size;
static uint32_t g_error;
static uint32_t g_config;
static int g_ready;

int ry_dart_init(void) {
    if (!g_ready) ry_dart_reset();
    g_ready = 1;
    return 0;
}

void ry_dart_shutdown(void) {
    g_ram = NULL; g_ram_size = 0; g_ready = 0;
}

void ry_dart_set_memory(uint8_t *ram, uint64_t ram_size) {
    g_ram = ram; g_ram_size = ram_size;
}

void ry_dart_reset(void) {
    for (int s = 0; s < RY_DART_STREAMS; s++) {
        g_tcr[s] = 0;
        for (int i = 0; i < RY_DART_TTBR_N; i++) g_ttbr[s][i] = 0;
    }
    g_error = 0;
    g_config = 0;
}

int ry_dart_mmio_read(uint64_t pa, unsigned size, uint64_t *out) {
    if (pa < RY_DART_BASE || pa >= RY_DART_BASE + RY_DART_SIZE) return 0;
    uint64_t off = pa - RY_DART_BASE;
    uint64_t v = 0;

    if (off == 0x04) { v = 1; }                 /* PARAMS2: bypass supported */
    else if (off == 0x00) { v = 14 << 24; }     /* PARAMS1: page shift 14 (16 KiB) */
    else if (off == RY_DART_ERROR) { v = g_error; }
    else if (off == RY_DART_CONFIG) { v = g_config; }
    else if (off >= 0x100 && off < 0x200) {
        unsigned sid = (unsigned)((off - 0x100) >> 2);
        if (sid < RY_DART_STREAMS) v = g_tcr[sid];
    } else if (off >= 0x200 && off < 0x300) {
        unsigned sid = (unsigned)((off - 0x200) >> 4);
        unsigned idx = (unsigned)(((off - 0x200) & 0xc) >> 2);
        if (sid < RY_DART_STREAMS && idx < RY_DART_TTBR_N) v = g_ttbr[sid][idx];
    }
    if (out) *out = v;
    (void)size;
    return 1;
}

int ry_dart_mmio_write(uint64_t pa, unsigned size, uint64_t v) {
    if (pa < RY_DART_BASE || pa >= RY_DART_BASE + RY_DART_SIZE) return 0;
    uint64_t off = pa - RY_DART_BASE;
    uint32_t w = (uint32_t)(v & 0xffffffffu);

    if (off == RY_DART_ERROR) { g_error = w; }
    else if (off == RY_DART_CONFIG) { g_config = w; }
    else if (off == 0x20) {
        /* STREAM_COMMAND: invalidate is a no-op for our flat tables. */
    } else if (off >= 0x100 && off < 0x200) {
        unsigned sid = (unsigned)((off - 0x100) >> 2);
        if (sid < RY_DART_STREAMS) g_tcr[sid] = w;
    } else if (off >= 0x200 && off < 0x300) {
        unsigned sid = (unsigned)((off - 0x200) >> 4);
        unsigned idx = (unsigned)(((off - 0x200) & 0xc) >> 2);
        if (sid < RY_DART_STREAMS && idx < RY_DART_TTBR_N) g_ttbr[sid][idx] = w;
    }
    (void)size;
    return 1;
}

static uint64_t read_desc(uint64_t table_pa, unsigned index) {
    if (!g_ram) return 0;
    uint64_t at = table_pa + (uint64_t)index * 8;
    if (at + 8 > g_ram_size) return 0;
    uint64_t d = 0;
    memcpy(&d, g_ram + at, 8);
    return d;
}

int ry_dart_translate(unsigned sid, uint64_t iova, uint64_t *pa) {
    if (sid >= RY_DART_STREAMS || !g_ram) return 0;

    /* Bypass mode: IOVA == PA (early boot / USB-style simple DMA). */
    uint32_t tcr = g_tcr[sid];
    if (!(tcr & RY_DART_TCR_TRANSLATE_ENABLE) || (tcr & RY_DART_TCR_BYPASS_DART)) {
        if (iova < g_ram_size) { if (pa) *pa = iova; return 1; }
        return 0;
    }

    uint32_t ttbr = 0;
    for (int i = 0; i < RY_DART_TTBR_N; i++) {
        if (g_ttbr[sid][i] & RY_DART_TTBR_VALID) { ttbr = g_ttbr[sid][i]; break; }
    }
    uint64_t table = (uint64_t)(ttbr & 0x7fffffffu) << 12;
    if (!table || table + 8 > g_ram_size) return 0;

    /* 16 KiB pages, 3 levels. IOVA bits: L1[38:30] L2[29:21] L3[20:14], off[13:0]. */
    static const unsigned shift[3] = { 30, 21, 14 };
    uint64_t phys = 0;
    for (int lvl = 0; lvl < 3; lvl++) {
        unsigned idx = (unsigned)((iova >> shift[lvl]) & 0x1ffu);
        uint64_t d = read_desc(table, idx);
        if (!(d & 1)) { g_error = 1 << 2; return 0; }   /* NO_PTE */
        uint64_t next = d & 0x0000fffffffff000ull;
        if ((d & 6) || lvl == 2) {                       /* PMD/PTE leaf */
            phys = next | (iova & 0x3fffu);
            if (phys < g_ram_size) { if (pa) *pa = phys; return 1; }
            g_error = 1 << 4; return 0;
        }
        table = next;
        if (table + 8 > g_ram_size) return 0;
    }
    return 0;
}

void ry_dart_map_stream(unsigned sid, uint64_t ttbr_pa) {
    if (sid >= RY_DART_STREAMS) return;
    g_ttbr[sid][0] = (uint32_t)((ttbr_pa >> 12) & 0x7fffffffu) | RY_DART_TTBR_VALID;
    g_tcr[sid] = RY_DART_TCR_TRANSLATE_ENABLE;
}
