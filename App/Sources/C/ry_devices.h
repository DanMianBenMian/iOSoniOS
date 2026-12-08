#ifndef RY_DEVICES_H
#define RY_DEVICES_H

#include <stdint.h>

/* Minimal Apple device models needed for an XNU guest to reach SpringBoard.
 *
 * Each device is an MMIO window dispatched from ry_mmu.c. They are stubs with
 * just enough register behaviour to stop the guest faulting and to feed real
 * data back (framebuffer, touch, SEP replies). Real hardware semantics are
 * deliberately reduced to what a boot driver actually touches.
 */
#define RY_DP_BASE    0x2b0000000ull   /* AppleDisplayPipe */
#define RY_DP_SIZE    0x10000ull
#define RY_MT_BASE    0x2b1000000ull   /* MultiTouch SPI */
#define RY_MT_SIZE    0x10000ull
#define RY_SEP_BASE   0x2b2000000ull   /* Secure Enclave mailbox */
#define RY_SEP_SIZE   0x10000ull

/* ---- AppleDisplayPipe ----
 * Guest writes the framebuffer physical address + stride and enables the
 * pipe. We resolve the PA through DART (if stream translate is on) or directly
 * and point the shared framebuffer reader at it. */
#define RY_DP_FB_ADDR_LO  0x00u
#define RY_DP_FB_ADDR_HI  0x04u
#define RY_DP_STRIDE      0x08u
#define RY_DP_WIDTH       0x0cu
#define RY_DP_HEIGHT      0x10u
#define RY_DP_CTRL        0x14u
#define RY_DP_STATUS      0x18u
#define RY_DP_CTRL_ENABLE (1u << 0)

/* ---- MultiTouch (MT SPI) ----
 * A tiny ring of touch reports. Host injects, guest polls STATUS then reads
 * the next report. One report = packed x/y/type/id 32-bit words. */
#define RY_MT_STATUS     0x00u
#define RY_MT_STATUS_RDY (1u << 0)
#define RY_MT_DATA       0x04u
#define RY_MT_ACK        0x08u
#define RY_MT_QUEUE_LEN  16

/* ---- SEP mailbox ----
 * Guest writes a command word + request payload words, then sets DOORBELL.
 * Host (us) produces a reply into the response words and sets REPLY_READY. */
#define RY_SEP_CMD         0x00u
#define RY_SEP_REQ0        0x04u
#define RY_SEP_REQ1        0x08u
#define RY_SEP_DOORBELL    0x0cu
#define RY_SEP_RESP0       0x10u
#define RY_SEP_RESP1       0x14u
#define RY_SEP_STATUS      0x18u
#define RY_SEP_STATUS_REPLY (1u << 0)
#define RY_SEP_STATUS_BUSY  (1u << 1)

#ifdef __cplusplus
extern "C" {
#endif

void ry_devices_reset(void);

int ry_dp_mmio_read (uint64_t pa, unsigned size, uint64_t *out);
int ry_dp_mmio_write(uint64_t pa, unsigned size, uint64_t v);
int ry_mt_mmio_read (uint64_t pa, unsigned size, uint64_t *out);
int ry_mt_mmio_write(uint64_t pa, unsigned size, uint64_t v);
int ry_sep_mmio_read (uint64_t pa, unsigned size, uint64_t *out);
int ry_sep_mmio_write(uint64_t pa, unsigned size, uint64_t v);

/* Host injection APIs. */
void ry_mt_inject(uint32_t x, uint32_t y, uint32_t type, uint32_t id);
void ry_sep_set_reply(uint64_t r0, uint64_t r1);   /* preload next reply */

/* DisplayPipe: the framebuffer PA the guest registered (0 if none).
 * The framebuffer renderer can use this to pick the right guest memory. */
uint64_t ry_dp_framebuffer_pa(void);
int ry_dp_enabled(void);

#ifdef __cplusplus
}
#endif
#endif
