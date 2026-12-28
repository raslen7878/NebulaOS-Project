#ifndef NEBULA_LWIP_PORT_H
#define NEBULA_LWIP_PORT_H
int lwip_start(void);                               /* link + DHCP, 0 ok */
int lwip_resolve(const char *host, char out[16]);   /* DNS, 0 ok */
int lwip_http_get(int secure, const char *host, const char *path,
                  char *buf, int max);
int lwip_tls_error(void);                           /* BearSSL error code */
#endif
