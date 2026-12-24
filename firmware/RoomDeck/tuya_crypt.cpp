#include "tuya_crypt.h"

#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
#include <psa/crypto.h>

namespace tuya {

/// A key in the security library, for as long as this object lives.
class Key {
 public:
  Key(const uint8_t* data, size_t n, psa_key_type_t type, psa_algorithm_t alg, psa_key_usage_t usage) {
    psa_crypto_init();  // may be called more than once
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, type);
    psa_set_key_algorithm(&a, alg);
    psa_set_key_usage_flags(&a, usage);
    ok = psa_import_key(&a, data, n, &id) == PSA_SUCCESS;
  }
  ~Key() {
    if (ok) psa_destroy_key(id);
  }
  Key(const Key&) = delete;
  Key& operator=(const Key&) = delete;

  psa_key_id_t id = 0;
  bool ok = false;
};

Bytes bytes(const String& s) { return Bytes(s.c_str(), s.c_str() + s.length()); }

String toHex(const uint8_t* data, size_t n) {
  static const char kDigits[] = "0123456789abcdef";
  String out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; i++) {
    out += kDigits[data[i] >> 4];
    out += kDigits[data[i] & 15];
  }
  return out;
}

bool ecbEncrypt(const uint8_t* key, const uint8_t* in, size_t n, uint8_t* out) {
  Key k(key, kBlock, PSA_KEY_TYPE_AES, PSA_ALG_ECB_NO_PADDING, PSA_KEY_USAGE_ENCRYPT);
  size_t done = 0;
  return k.ok && psa_cipher_encrypt(k.id, PSA_ALG_ECB_NO_PADDING, in, n, out, n, &done) == PSA_SUCCESS && done == n;
}

Bytes ecbSeal(const uint8_t* key, const Bytes& plain) {
  size_t pad = kBlock - plain.size() % kBlock;
  Bytes padded = plain;
  padded.insert(padded.end(), pad, (uint8_t)pad);
  Bytes out(padded.size());
  if (!ecbEncrypt(key, padded.data(), padded.size(), out.data())) out.clear();
  return out;
}

bool ecbOpen(const uint8_t* key, const uint8_t* in, size_t n, Bytes& plain) {
  if (n == 0 || n % kBlock != 0) return false;
  Key k(key, kBlock, PSA_KEY_TYPE_AES, PSA_ALG_ECB_NO_PADDING, PSA_KEY_USAGE_DECRYPT);
  plain.assign(n, 0);
  size_t done = 0;
  if (!k.ok || psa_cipher_decrypt(k.id, PSA_ALG_ECB_NO_PADDING, in, n, plain.data(), n, &done) != PSA_SUCCESS ||
      done != n) {
    return false;
  }
  uint8_t pad = plain.back();
  if (pad < 1 || pad > kBlock) return false;
  for (size_t i = n - pad; i < n; i++) {
    if (plain[i] != pad) return false;
  }
  plain.resize(n - pad);
  return true;
}

bool gcmSeal(const uint8_t* key, const uint8_t* iv, const uint8_t* head, size_t headLen, const uint8_t* in, size_t n,
             uint8_t* out) {
  Key k(key, kBlock, PSA_KEY_TYPE_AES, PSA_ALG_GCM, PSA_KEY_USAGE_ENCRYPT);
  size_t done = 0;
  return k.ok && psa_aead_encrypt(k.id, PSA_ALG_GCM, iv, kIv, head, headLen, in, n, out, n + kTag, &done) == PSA_SUCCESS;
}

bool gcmOpen(const uint8_t* key, const uint8_t* iv, const uint8_t* head, size_t headLen, const uint8_t* in, size_t n,
             uint8_t* out) {
  if (n < kTag) return false;
  Key k(key, kBlock, PSA_KEY_TYPE_AES, PSA_ALG_GCM, PSA_KEY_USAGE_DECRYPT);
  size_t done = 0;
  return k.ok && psa_aead_decrypt(k.id, PSA_ALG_GCM, iv, kIv, head, headLen, in, n, out, n - kTag, &done) == PSA_SUCCESS;
}

void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t n, uint8_t* out) {
  const psa_algorithm_t alg = PSA_ALG_HMAC(PSA_ALG_SHA_256);
  Key k(key, keyLen, PSA_KEY_TYPE_HMAC, alg, PSA_KEY_USAGE_SIGN_MESSAGE);
  size_t done = 0;
  if (!k.ok || psa_mac_compute(k.id, alg, data, n, out, kHash, &done) != PSA_SUCCESS) memset(out, 0, kHash);
}

void md5(const uint8_t* data, size_t n, uint8_t* out) {
  size_t done = 0;
  psa_crypto_init();
  if (psa_hash_compute(PSA_ALG_MD5, data, n, out, kBlock, &done) != PSA_SUCCESS) memset(out, 0, kBlock);
}

uint32_t crc32(const uint8_t* data, size_t n) {
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (crc & 1 ? 0xEDB88320 : 0);
  }
  return ~crc;
}

static void* allocate(size_t count, size_t size) {
  static const size_t kSmall = 512;
  uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, psram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  bool small = count * size <= kSmall;
  void* p = heap_caps_calloc(count, size, small ? internal : psram);
  return p != nullptr ? p : heap_caps_calloc(count, size, small ? psram : internal);
}

void useBigMemory() { mbedtls_platform_set_calloc_free(allocate, heap_caps_free); }

void randomBytes(uint8_t* out, size_t n) {
  psa_crypto_init();
  psa_generate_random(out, n);
}

}  // namespace tuya
