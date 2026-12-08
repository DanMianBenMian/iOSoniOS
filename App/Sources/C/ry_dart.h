#ifndef RY_DART_H
#define RY_DART_H

#include <stdint.h>

/* Minimal Apple DART (T8020-style, as used on A-series such as A14/T8101).
 *
 * DART is the IOMMU that sits between DMA-capable devices (DisplayPipe, USB,
 * etc.) and physical memory. A device hands the DART an IOVA (stream id + IO
 * virtual address); the DART walks a per-stream page table and yields the
 * physical address. This model is enough for guest drivers that program the
 * DART registers and then expect DMA to "just work" in our fake hardware.
 *
 * Register layout mirrors Linux/U-Boot apple-dart.c (T8020 variant):
 *   TCR(sid)   = 0x100 + sid*4     bit7 TRANSLATE_ENABLE, bit8 BYPASS_DART
 *   TTBR(sid,i)= 0x200 + sid*0x10 + i*4   bit31 VALID, PA = value << 12
 *   CONFIG     = 0x060
 *   ERROR      = 0x040
 * 16 streams, 4 TTBRs per stream, 3-level 16 KiB-page table walk.
 */
#define RY_DART_BASE   0x2ac000000ull
#define RY_DART_SIZE   0x100000ull

#define RY_DART_STREAMS 16
#define RY_DART_TTBR_N  4

#define RY_DART_TCR(sid)    (0x100u + (sid) * 4u)
#define RY_DART_TTBR(sid,i) (0x200u + (sid) * 0x10u + (i) * 4u)
#define RY_DART_CONFIG      0x060u
#define RY_DART_ERROR       0x040u

#define RY_DART_TCR_TRANSLATE_ENABLE (1u << 7)
#define RY_DART_TCR_BYPASS_DART      (1u << 8)
#define RY_DART_TTBR_VALID           (1u << 31)

#ifdef __cplusplus
extern "C" {
#endif

int ry_dart_init(void);
void ry_dart_shutdown(void);
void ry_dart_reset(void);

/* Bind the guest RAM that DART page tables live in (called by engine init). */
void ry_dart_set_memory(uint8_t *ram, uint64_t ram_size);

/* MMIO hooks (called from ry_mmu device-window dispatch). */
int ry_dart_mmio_read (uint64_t pa, unsigned size, uint64_t *out);
int ry_dart_mmio_write(uint64_t pa, unsigned size, uint64_t v);

/* Translate device IOVA -> physical. sid selects the stream's page table.
 * Returns 1 and fills *pa on success, 0 when unmapped/bypassed. */
int ry_dart_translate(unsigned sid, uint64_t iova, uint64_t *pa);

/* Host-side setup: point a stream's TTBR0 at a page table we built, for the
 * framebuffer/DMA tests. Used by fake device models, not by the guest. */
void ry_dart_map_stream(unsigned sid, uint64_t ttbr_pa);

#ifdef __cplusplus
}
#endif
#endif
