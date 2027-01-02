#ifndef NEBULA_TLS_H
#define NEBULA_TLS_H
/* One HTTPS connection at a time, over the TCP client of the network stack. */
int tls_open(unsigned long ip, const char *host);   /* 0 ok, -1 failed */
int tls_send(const char *data, int len);            /* queue, 0 ok */
int tls_flush(void);
int tls_recv(char *buf, int max);                   /* bytes, <= 0 at the end */
void tls_close(void);
int tls_error(void);                                /* BearSSL error number */
#endif
