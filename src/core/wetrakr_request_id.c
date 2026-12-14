#include "core/wetrakr_request_id.h"
#include "sha256.h"
#include <string.h>

int wetrakr_request_id(const char *queue_key, const char *account_id, const char *body, char out[65]) {
  static const char hex[] = "0123456789abcdef";
  if (!queue_key || !*queue_key || !account_id || !*account_id || !body || !out) return 0;
  SHA256_CTX ctx;
  unsigned char digest[SHA256_BLOCK_SIZE];
  const unsigned char separator = 0;
  sha256_init(&ctx);
  sha256_update(&ctx, (const unsigned char *)queue_key, strlen(queue_key));
  sha256_update(&ctx, &separator, 1);
  sha256_update(&ctx, (const unsigned char *)account_id, strlen(account_id));
  sha256_update(&ctx, &separator, 1);
  sha256_update(&ctx, (const unsigned char *)body, strlen(body));
  sha256_final(&ctx, digest);
  for (size_t i = 0; i < sizeof digest; i++) {
    out[i * 2] = hex[digest[i] >> 4];
    out[i * 2 + 1] = hex[digest[i] & 15];
  }
  out[64] = 0;
  memset(digest, 0, sizeof digest);
  return 1;
}
