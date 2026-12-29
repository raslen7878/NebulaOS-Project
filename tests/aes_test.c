/* Host test: gcc -iquote include tests/aes_test.c security/aes.c -o aes_test && ./aes_test */
#include <stdio.h>
#include <string.h>
#include "aes.h"

int main(void)
{
    /* FIPS 197, appendix C.1 */
    uint8_t key[16], pt[16], out[16], back[16];
    const uint8_t ct[16] = {0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,
                            0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    for (int i = 0; i < 16; i++) { key[i] = i; pt[i] = i * 0x11; }
    aes_encrypt_block(pt, out, key);
    aes_decrypt_block(out, back, key);
    if (memcmp(out, ct, 16) || memcmp(back, pt, 16)) { puts("FAIL block"); return 1; }

    /* CTR: odd length, counter wrap-around, in place */
    uint8_t iv[16], buf[37], orig[37];
    memset(iv, 0xff, 16);
    for (int i = 0; i < 37; i++) buf[i] = orig[i] = i;
    aes_ctr_crypt(buf, buf, 37, key, iv);
    if (!memcmp(buf, orig, 37)) { puts("FAIL ctr"); return 1; }
    aes_ctr_crypt(buf, buf, 37, key, iv);
    if (memcmp(buf, orig, 37)) { puts("FAIL ctr roundtrip"); return 1; }
    puts("AES tests passed");
    return 0;
}
