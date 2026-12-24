// Encryption for Smart Life devices (Tuya). All keys are 16 bytes (AES-128).
#pragma once

#include <Arduino.h>
#include <vector>

namespace tuya {

typedef std::vector<uint8_t> Bytes;

static const size_t kBlock = 16;
static const size_t kIv = 12;
static const size_t kTag = 16;
static const size_t kHash = 32;

Bytes bytes(const String& s);
String toHex(const uint8_t* data, size_t n);

// ---- AES-ECB ----
/// Without padding: n is a multiple of 16.
bool ecbEncrypt(const uint8_t* key, const uint8_t* in, size_t n, uint8_t* out);
/// With PKCS7 padding.
Bytes ecbSeal(const uint8_t* key, const Bytes& plain);
/// Removes the padding; false when key or contents are wrong.
bool ecbOpen(const uint8_t* key, const uint8_t* in, size_t n, Bytes& plain);

// ---- AES-GCM; the tag of 16 bytes comes after the contents ----
bool gcmSeal(const uint8_t* key, const uint8_t* iv, const uint8_t* head, size_t headLen, const uint8_t* in, size_t n,
             uint8_t* out);
bool gcmOpen(const uint8_t* key, const uint8_t* iv, const uint8_t* head, size_t headLen, const uint8_t* in, size_t n,
             uint8_t* out);

// ---- Checksums ----
void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t n, uint8_t* out);
void md5(const uint8_t* data, size_t n, uint8_t* out);
uint32_t crc32(const uint8_t* data, size_t n);

/// Makes the security library take its large blocks from PSRAM. A secure connection
/// needs two blocks of 16 kB, and the internal memory does not have those.
void useBigMemory();

/// Unpredictable bytes.
void randomBytes(uint8_t* out, size_t n);

}  // namespace tuya
