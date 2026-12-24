#pragma once
// MD5 (RFC 1321), for checking content from EA's server against the Content-MD5 it sends.
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t a, b, c, d;
    uint64_t len;                // bytes so far
    uint8_t buf[64];
} Md5;

void md5_init(Md5 *m);
void md5_update(Md5 *m, const void *data, size_t n);
void md5_final(Md5 *m, uint8_t out[16]);

// Base64 (RFC 4648) to bytes; returns the number of bytes, or -1 if the text is not base64.
int base64_decode(const char *text, uint8_t *out, size_t cap);
