/* Realtek RTL8111/8168 (and the RTL8139 in C+ mode, which QEMU emulates and
 * which shares the descriptor rings). Polled: no interrupts. */
#ifndef NEBULA_RTL8169_H
#define NEBULA_RTL8169_H

#include "types.h"

/* -1 when there is no card this driver can run */
int rtl8169_init(void);
/* A whole Ethernet frame without CRC. -1 when the ring is full. */
int rtl8169_send(const uint8_t *frame, uint32_t len);
/* Copies the next received frame; returns its length, 0 when there is none. */
int rtl8169_receive(uint8_t *frame, uint32_t max);

#endif
