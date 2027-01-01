/* NebulaOS network stack: ARP, IPv4, ICMP echo and a DHCP client. */
#ifndef NEBULA_NETWORK_H
#define NEBULA_NETWORK_H

#include "types.h"

/* addresses are kept with the first octet in the top byte */
typedef struct {
    uint8_t mac[6];
    uint32_t ip, netmask, gateway, dns;
    int up;                             /* the card is running */
} net_interface_t;

/* Starts the card. -1 when there is none the driver supports. */
int net_init(void);
const net_interface_t *net_state(void);
/* Handles what has arrived: ARP, echo requests, replies we wait for. */
void net_poll(void);
/* Asks the network for an address. -1 when nobody answers. */
int net_dhcp(void);
/* 0 answered (round trip in ms), -1 cannot reach it, -2 no reply. */
int net_ping(uint32_t ip, uint32_t *ms);

/* IPv4 address of a host name through the DNS server, 0 when not found */
uint32_t net_resolve(const char *name);

/* One TCP connection at a time. */
int net_tcp_connect(uint32_t ip, uint16_t port);    /* 0 connected, -1 not */
int net_tcp_send(const void *data, uint32_t len);   /* 0 delivered, -1 not */
/* bytes read, 0 at the end of the data, -1 on error or timeout */
int net_tcp_recv(void *buf, uint32_t max);
void net_tcp_close(void);

/* "a.b.c.d" to a number, 0 when it is not an address */
uint32_t net_aton(const char *text);
/* out must hold 16 characters */
void net_ntoa(uint32_t ip, char *out);

#endif
