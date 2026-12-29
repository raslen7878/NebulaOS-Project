/*
 * AES-128 (FIPS 197), block and CTR mode.
 * CTR gives secrecy only (no integrity). Never reuse an (key, iv) pair.
 * S-box lookups are not constant-time against cache attacks.
 */
#ifndef AES_H
#define AES_H

#include <stdint.h>
#include <stddef.h>

void aes_encrypt_block(const uint8_t in[16], uint8_t out[16], const uint8_t key[16]);
void aes_decrypt_block(const uint8_t in[16], uint8_t out[16], const uint8_t key[16]);
/* Encrypts and decrypts. iv is the initial 128-bit counter. in may equal out. */
void aes_ctr_crypt(const uint8_t *in, uint8_t *out, size_t len,
                   const uint8_t key[16], const uint8_t iv[16]);

#endif
