/*
 *  Address of a buffer as a 32-bit device (DMA) address.
 *
 *  Correct only while kernel memory is identity mapped below 4 GiB. The 64-bit
 *  port has to keep DMA buffers there or program the high halves as well:
 *  every place to check is a caller of dma32().
 */
#ifndef NEBULA_DMA_H
#define NEBULA_DMA_H

#include "types.h"

static inline uint32_t dma32(const volatile void *p)
{
    return (uint32_t)(uintptr_t)p;
}

#endif
