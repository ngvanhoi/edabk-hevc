#ifndef EDABK_TRANSFER_DRIVER_H
#define EDABK_TRANSFER_DRIVER_H
#include <stdint.h>

/* AXI-Lite interface for transfer.cpp, Vitis HLS 2024.2.
 * The caller owns the tile port for configuration and serializes requests.
 * Provide ordered MMIO primitives (e.g. BSP Xil_In32/Xil_Out32 wrappers).
 * Clean the source or clean/invalidate the destination before starting DMA.
 * Invalidate the destination after completion on non-coherent systems.
 */
typedef struct {
    uintptr_t base;
    uint32_t (*read32)(uintptr_t);
    void (*write32)(uintptr_t,uint32_t);
} edabk_transfer;

enum edabk_transfer_status {
    EDABK_OK=0, EDABK_BAD_RANGE, EDABK_BUSY, EDABK_TIMEOUT, EDABK_REJECTED
};

static inline enum edabk_transfer_status edabk_move(
    const edabk_transfer *dev,uint64_t addr,uint32_t capacity,uint32_t stride,
    unsigned w,unsigned h,unsigned write_back,uint32_t polls) {
    if (!dev || !dev->read32 || !dev->write32 || !w || w>64 || !h || h>64 ||
        stride<w || write_back>1 || !polls) return EDABK_BAD_RANGE;
    const uint64_t bytes=(uint64_t)(h-1)*stride+w;
    if (bytes>capacity || addr>UINT64_MAX-(bytes-1)) return EDABK_BAD_RANGE;
    const uintptr_t b=dev->base;
    /* Reading control also clears any stale done bit. */
    if (!(dev->read32(b)&4u)) return EDABK_BUSY;
    dev->write32(b+0x18,(uint32_t)addr);
    dev->write32(b+0x1c,(uint32_t)(addr>>32));
    dev->write32(b+0x24,capacity);
    dev->write32(b+0x2c,stride);
    dev->write32(b+0x34,w);
    dev->write32(b+0x3c,h);
    dev->write32(b+0x44,write_back);
    dev->write32(b,1);
    while (polls--) {
        if (dev->read32(b)&2u)
            return dev->read32(b+0x10)&1u ? EDABK_OK : EDABK_REJECTED;
    }
    /* Timeout does not cancel the bus operation. Keep buffers reserved. */
    return EDABK_TIMEOUT;
}
#endif
