/*
 * Minimal Apple device models: DisplayPipe, MultiTouch SPI, SEP mailbox.
 * See ry_devices.h for the MMIO layout. Each returns 1 when it claims an
 * access, 0 when the address is outside its window (ry_mmu falls through).
 */
#include <stdint.h>
#include <string.h>
#include "ry_devices.h"

/* ---------------- AppleDisplayPipe ---------------- */
static uint32_t dp_fb_lo, dp_fb_hi, dp_stride, dp_width, dp_height;
static uint32_t dp_ctrl, dp_status;

static uint64_t dp_fb_pa(void) {
    return ((uint64_t)dp_fb_hi << 32) | dp_fb_lo;
}

uint64_t ry_dp_framebuffer_pa(void) { return dp_fb_pa(); }
int ry_dp_enabled(void) { return (dp_ctrl & RY_DP_CTRL_ENABLE) != 0; }

int ry_dp_mmio_read(uint64_t pa, unsigned size, uint64_t *out) {
    if (pa < RY_DP_BASE || pa >= RY_DP_BASE + RY_DP_SIZE) return 0;
    uint64_t off = pa - RY_DP_BASE;
    uint32_t v = 0;
    switch (off & ~3u) {
        case RY_DP_FB_ADDR_LO: v = dp_fb_lo; break;
        case RY_DP_FB_ADDR_HI: v = dp_fb_hi; break;
        case RY_DP_STRIDE:     v = dp_stride; break;
        case RY_DP_WIDTH:      v = dp_width; break;
        case RY_DP_HEIGHT:     v = dp_height; break;
        case RY_DP_CTRL:       v = dp_ctrl; break;
        case RY_DP_STATUS:     v = dp_status | (dp_fb_pa() ? 1u : 0u); break;
        default: v = 0; break;
    }
    if (out) *out = v;
    (void)size;
    return 1;
}

int ry_dp_mmio_write(uint64_t pa, unsigned size, uint64_t value) {
    if (pa < RY_DP_BASE || pa >= RY_DP_BASE + RY_DP_SIZE) return 0;
    uint64_t off = pa - RY_DP_BASE;
    uint32_t v = (uint32_t)value;
    switch (off & ~3u) {
        case RY_DP_FB_ADDR_LO: dp_fb_lo = v; break;
        case RY_DP_FB_ADDR_HI: dp_fb_hi = v; break;
        case RY_DP_STRIDE:     dp_stride = v; break;
        case RY_DP_WIDTH:      dp_width = v; break;
        case RY_DP_HEIGHT:     dp_height = v; break;
        case RY_DP_CTRL:       dp_ctrl = v; dp_status = 1; break;
        case RY_DP_STATUS:     dp_status = v; break;
        default: break;
    }
    (void)size;
    return 1;
}

/* ---------------- MultiTouch SPI ---------------- */
static uint32_t mt_queue[RY_MT_QUEUE_LEN][4];
static int mt_head, mt_tail;

void ry_mt_inject(uint32_t x, uint32_t y, uint32_t type, uint32_t id) {
    int next = (mt_tail + 1) % RY_MT_QUEUE_LEN;
    if (next == mt_head) return;             /* full */
    mt_queue[mt_tail][0] = x;
    mt_queue[mt_tail][1] = y;
    mt_queue[mt_tail][2] = type;
    mt_queue[mt_tail][3] = id;
    mt_tail = next;
}

int ry_mt_mmio_read(uint64_t pa, unsigned size, uint64_t *out) {
    if (pa < RY_MT_BASE || pa >= RY_MT_BASE + RY_MT_SIZE) return 0;
    uint64_t off = pa - RY_MT_BASE;
    uint32_t v = 0;
    if (off == RY_MT_STATUS) {
        v = (mt_head != mt_tail) ? RY_MT_STATUS_RDY : 0;
    } else if (off == RY_MT_DATA) {
        if (mt_head != mt_tail) {
            /* Guest reads 4 consecutive words; return the current report's
             * first word here, rest at +4/+8/+c via the default fallthrough. */
            v = mt_queue[mt_head][0];
        }
    } else if (off >= RY_MT_DATA + 4 && off <= RY_MT_DATA + 12) {
        unsigned i = (unsigned)((off - RY_MT_DATA) >> 2);
        v = (mt_head != mt_tail) ? mt_queue[mt_head][i] : 0;
    }
    if (out) *out = v;
    (void)size;
    return 1;
}

int ry_mt_mmio_write(uint64_t pa, unsigned size, uint64_t v) {
    if (pa < RY_MT_BASE || pa >= RY_MT_BASE + RY_MT_SIZE) return 0;
    uint64_t off = pa - RY_MT_BASE;
    if (off == RY_MT_ACK && (v & 1) && mt_head != mt_tail) {
        mt_head = (mt_head + 1) % RY_MT_QUEUE_LEN;
    }
    (void)size;
    return 1;
}

/* ---------------- SEP mailbox ---------------- */
static uint32_t sep_cmd, sep_req0, sep_req1;
static uint32_t sep_resp0, sep_resp1, sep_status;
static uint64_t sep_next_r0, sep_next_r1;

void ry_sep_set_reply(uint64_t r0, uint64_t r1) {
    sep_next_r0 = r0; sep_next_r1 = r1;
}

int ry_sep_mmio_read(uint64_t pa, unsigned size, uint64_t *out) {
    if (pa < RY_SEP_BASE || pa >= RY_SEP_BASE + RY_SEP_SIZE) return 0;
    uint64_t off = pa - RY_SEP_BASE;
    uint32_t v = 0;
    switch (off & ~3u) {
        case RY_SEP_CMD:    v = sep_cmd; break;
        case RY_SEP_REQ0:   v = sep_req0; break;
        case RY_SEP_REQ1:   v = sep_req1; break;
        case RY_SEP_RESP0:  v = sep_resp0; break;
        case RY_SEP_RESP1:  v = sep_resp1; break;
        case RY_SEP_STATUS: v = sep_status; break;
        default: break;
    }
    if (out) *out = v;
    (void)size;
    return 1;
}

int ry_sep_mmio_write(uint64_t pa, unsigned size, uint64_t value) {
    if (pa < RY_SEP_BASE || pa >= RY_SEP_BASE + RY_SEP_SIZE) return 0;
    uint64_t off = pa - RY_SEP_BASE;
    uint32_t v = (uint32_t)value;
    switch (off & ~3u) {
        case RY_SEP_CMD:  sep_cmd = v; break;
        case RY_SEP_REQ0: sep_req0 = v; break;
        case RY_SEP_REQ1: sep_req1 = v; break;
        case RY_SEP_DOORBELL:
            /* Produce a reply synchronously from the preloaded values. */
            sep_resp0 = (uint32_t)sep_next_r0;
            sep_resp1 = (uint32_t)(sep_next_r0 >> 32);
            sep_status |= RY_SEP_STATUS_REPLY;
            sep_status &= ~RY_SEP_STATUS_BUSY;
            break;
        case RY_SEP_STATUS: sep_status &= ~(uint32_t)RY_SEP_STATUS_REPLY; break;
        default: break;
    }
    (void)size;
    return 1;
}

void ry_devices_reset(void) {
    dp_fb_lo = dp_fb_hi = dp_stride = dp_width = dp_height = 0;
    dp_ctrl = dp_status = 0;
    mt_head = mt_tail = 0;
    memset(mt_queue, 0, sizeof(mt_queue));
    sep_cmd = sep_req0 = sep_req1 = sep_resp0 = sep_resp1 = sep_status = 0;
    sep_next_r0 = sep_next_r1 = 0;
}
