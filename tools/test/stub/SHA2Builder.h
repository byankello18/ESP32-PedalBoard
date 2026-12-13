#pragma once
// Stand-in for the ESP32 core's Hash library SHA256Builder (same calls the firmware uses), backed by OpenSSL.
#include <openssl/sha.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
class SHA256Builder {
  SHA256_CTX c; uint8_t out[32];
public:
  void begin() { SHA256_Init(&c); memset(out, 0, sizeof(out)); }
  void add(const uint8_t *d, size_t n) { SHA256_Update(&c, d, n); }
  void calculate() { SHA256_Final(out, &c); }
  void getBytes(uint8_t *o) { memcpy(o, out, 32); }
};
