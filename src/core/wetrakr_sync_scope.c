#include "core/wetrakr_sync_scope.h"
#include "sha256.h"
#include <stdio.h>
#include <string.h>

static void digest_hex(const void *data, size_t len, char out[65]) {
  static const char hex[] = "0123456789abcdef";
  unsigned char digest[SHA256_BLOCK_SIZE];
  SHA256_CTX ctx;
  sha256_init(&ctx);
  sha256_update(&ctx, (const unsigned char *)data, len);
  sha256_final(&ctx, digest);
  for (size_t i = 0; i < sizeof digest; i++) {
    out[i * 2] = hex[digest[i] >> 4];
    out[i * 2 + 1] = hex[digest[i] & 15];
  }
  out[64] = 0;
  memset(digest, 0, sizeof digest);
}

int wetrakr_sync_scope_hash(const char *account, const char *kind,
                            const char *origin, char out[65]) {
  if (out) out[0] = 0;
  if (!account || !*account || strlen(account) >= 128 || !kind ||
      (strcmp(kind, "nuvio") && strcmp(kind, "stremio")) || !origin || !*origin ||
      strlen(origin) >= 256 || !out) return 0;
  char input[512];
  int n = snprintf(input, sizeof input, "wetrakr-origin-scope-v1|%zu:%s|%zu:%s|%zu:%s",
                   strlen(account), account, strlen(kind), kind, strlen(origin), origin);
  if (n <= 0 || (size_t)n >= sizeof input) return 0;
  digest_hex(input, (size_t)n, out);
  memset(input, 0, sizeof input);
  return 1;
}
