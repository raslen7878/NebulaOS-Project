#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_CTYPE_H    1
#define LWIP_NO_UNISTD_H   1
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"
void serial_write(const char *s);
int atoi(const char *s);
#define LWIP_PLATFORM_DIAG(x)   do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { serial_write("[lwip] assert: "); serial_write(x); \
    for (;;) __asm__ volatile("cli; hlt"); } while (0)
/* weak randomness (DNS ids, ports): replace before using TLS */
unsigned int lwip_port_rand(void);
#define LWIP_RAND() lwip_port_rand()
#endif
