/* Share logs, sealed to several people: a log sealed to 3 keys opens with each of the 3 private keys and not with a
   fourth, a log in the first format (one recipient) still opens, any change to a sealed page is caught, the list in
   core/logkeys.inc is sound, and the largest list still fits the page. The keys are made here and thrown away. The
   reader below is written apart from the sealing (as tools/unseal-log.js is) so the two agree only if the format does.
   With a directory as the argument it also leaves keys, pages and the text there for tests/logseal/unseal_test.js. */
#include "core/logseal.h"
#include "sbcrypto.h"
#include "uecc/uECC.h"
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int fails;
#define CHECK(c, ...)                             \
  do {                                            \
    if (!(c)) {                                   \
      fails++;                                    \
      printf("FAIL %s:%d  ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                        \
      printf("\n");                               \
    }                                             \
  } while (0)

int plat_random(void *buf, int n) {
  FILE *f = fopen("/dev/urandom", "rb");
  if (!f)
    return 0;
  size_t g = fread(buf, 1, (size_t)n, f);
  fclose(f);
  return g == (size_t)n;
}
static int rng(uint8_t *d, unsigned n) {
  return plat_random(d, (int)n);
}

typedef struct {
  uint8_t priv[32], pub[65];
} Key;
static void key_new(Key *k) {
  k->pub[0] = 4;
  if (!uECC_make_key(k->pub + 1, k->priv, uECC_secp256r1()))
    exit(2);
}

static char *b64(const unsigned char *d, size_t n) {
  static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char *o = malloc((n + 2) / 3 * 4 + 1), *p = o;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    *p++ = A[v >> 18 & 63];
    *p++ = A[v >> 12 & 63];
    *p++ = i + 1 < n ? A[v >> 6 & 63] : '=';
    *p++ = i + 2 < n ? A[v & 63] : '=';
  }
  *p = 0;
  return o;
}
static char *gunzip(const unsigned char *in, size_t n, size_t *outLen) {
  z_stream z;
  memset(&z, 0, sizeof z);
  if (inflateInit2(&z, 15 + 16) != Z_OK)
    return NULL;
  size_t cap = 1 << 20, len = 0;
  char *o = malloc(cap);
  z.next_in = (Bytef *)in;
  z.avail_in = (uInt)n;
  int rc;
  do {
    if (len == cap)
      o = realloc(o, cap *= 2);
    z.next_out = (Bytef *)o + len;
    z.avail_out = (uInt)(cap - len);
    rc = inflate(&z, Z_NO_FLUSH);
    len = cap - z.avail_out;
  } while (rc == Z_OK);
  inflateEnd(&z);
  if (rc != Z_STREAM_END) {
    free(o);
    return NULL;
  }
  *outLen = len;
  return o;
}

/* the reader: the plain text of a page for this key, or NULL */
static char *open_page(const char *code, const unsigned char *b, size_t bl, const Key *me, size_t *outLen) {
  const struct uECC_Curve_t *cv = uECC_secp256r1();
  uint8_t sh[32], key[32], pre[256], plain[1 << 17];
  char aad[4096]; /* (a header of 32 recipients is 2118 bytes) */
  int pl = snprintf((char *)pre, 64, "stremioorigin-logs-%s|%s|", !memcmp(b, "SBL3", 4) ? "v1" : "v2", code);
  if (bl < 97)
    return NULL;
  if (!memcmp(b, "SBL3", 4)) {
    if (!uECC_shared_secret(b + 5, me->priv, sh, cv))
      return NULL;
    memcpy(pre + pl, b + 4, 65);
    memcpy(pre + pl + 65, sh, 32);
    sbc_sha256(pre, (size_t)pl + 97, key);
    int al = snprintf(aad, sizeof aad, "SBL3|%s", code);
    if (bl - 97 > sizeof plain ||
        !sbc_gcm_decrypt(key, 256, b + 69, (uint8_t *)aad, (size_t)al, b + 97, bl - 97, b + 81, plain))
      return NULL;
    return gunzip(plain, bl - 97, outLen);
  }
  if (memcmp(b, "SBL4", 4) || !b[4])
    return NULL;
  size_t n = b[4], hl = 70 + 64 * n;
  if (bl < hl + 28 || bl - hl - 28 > sizeof plain)
    return NULL;
  uint8_t kid[32], cek[32];
  sbc_sha256(me->pub, 65, kid);
  for (size_t i = 0; i < n; i++) {
    const uint8_t *w = b + 70 + 64 * i;
    if (memcmp(w, kid, 4) || !uECC_shared_secret(b + 6, me->priv, sh, cv))
      continue;
    memcpy(pre + pl, b + 5, 65);
    memcpy(pre + pl + 65, me->pub, 65);
    memcpy(pre + pl + 130, sh, 32);
    sbc_sha256(pre, (size_t)pl + 162, key);
    char wa[32];
    int wl = snprintf(wa, sizeof wa, "SBL4w|%s", code);
    if (!sbc_gcm_decrypt(key, 256, w + 4, (uint8_t *)wa, (size_t)wl, w + 16, 32, w + 48, cek))
      continue;
    int al = snprintf(aad, 64, "SBL4|%s|", code);
    if (hl + (size_t)al > sizeof aad)
      return NULL;
    memcpy(aad + al, b, hl);
    if (!sbc_gcm_decrypt(cek, 256, b + hl, (uint8_t *)aad, (size_t)al + hl, b + hl + 28, bl - hl - 28, b + hl + 12,
                         plain))
      return NULL;
    return gunzip(plain, bl - hl - 28, outLen);
  }
  return NULL;
}
static char *open_b64(const char *code, const char *page, const Key *k, size_t *outLen) {
  size_t cap = strlen(page), bl;
  unsigned char *b = malloc(cap);
  bl = logseal_unb64(page, b, cap);
  char *r = open_page(code, b, bl, k, outLen);
  free(b);
  return r;
}
static int opens(const char *code, const char *page, const Key *k, const char *text) {
  size_t n = 0;
  char *r = open_b64(code, page, k, &n);
  int ok = r && n == strlen(text) && !memcmp(r, text, n);
  free(r);
  return ok;
}

/* the first format, as the app sealed before: one recipient, 'SBL3' | one-time key | iv | tag | sealed */
static char *seal_v1(const char *code, const Key *dev, const char *text) {
  const struct uECC_Curve_t *cv = uECC_secp256r1();
  uint8_t eph[65], pr[32], sh[32], key[32], km[200];
  eph[0] = 4;
  uECC_make_key(eph + 1, pr, cv);
  uECC_shared_secret(dev->pub + 1, pr, sh, cv);
  int pl = snprintf((char *)km, 64, "stremioorigin-logs-v1|%s|", code);
  memcpy(km + pl, eph, 65);
  memcpy(km + pl + 65, sh, 32);
  sbc_sha256(km, (size_t)pl + 97, key);
  z_stream z;
  memset(&z, 0, sizeof z);
  deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
  size_t cap = deflateBound(&z, (uLong)strlen(text));
  unsigned char *gz = malloc(cap), *out = malloc(cap + 97);
  z.next_in = (Bytef *)text;
  z.avail_in = (uInt)strlen(text);
  z.next_out = gz;
  z.avail_out = (uInt)cap;
  deflate(&z, Z_FINISH);
  size_t gl = z.total_out;
  deflateEnd(&z);
  memcpy(out, "SBL3", 4);
  memcpy(out + 4, eph, 65);
  plat_random(out + 69, 12);
  char aad[32];
  int al = snprintf(aad, sizeof aad, "SBL3|%s", code);
  sbc_gcm_encrypt(key, 256, out + 69, (uint8_t *)aad, (size_t)al, gz, gl, out + 97, out + 81);
  char *r = b64(out, 97 + gl);
  free(gz);
  free(out);
  return r;
}

static void save(const char *dir, const char *name, const void *d, size_t n) {
  if (!dir)
    return;
  char p[512];
  snprintf(p, sizeof p, "%s/%s", dir, name);
  FILE *f = fopen(p, "wb");
  if (!f)
    exit(2);
  fwrite(d, 1, n, f);
  fclose(f);
}

int main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : NULL;
  uECC_set_rng(rng);

  /* the list the app seals to */
  {
    size_t n = logkeys_count();
    CHECK(n >= 1 && n <= LOGSEAL_MAX_RECIPIENTS, "the list has %zu lines", n);
    unsigned char(*all)[65] = malloc(n * 65);
    for (size_t i = 0; i < n; i++) {
      const char *who = NULL;
      CHECK(logkeys_get(i, all[i], &who), "line %zu of logkeys.inc is not a valid P-256 public key", i + 1);
      CHECK(who && *who && !strpbrk(who, "\"\\"), "line %zu of logkeys.inc has no usable name", i + 1);
      for (size_t j = 0; j < i; j++)
        CHECK(memcmp(all[i], all[j], 65), "lines %zu and %zu of logkeys.inc are the same key", j + 1, i + 1);
    }
    CHECK(logkeys_load(all, n) == n, "logkeys_load drops a line");
    free(all);
    printf("logkeys.inc: %zu recipient(s)\n", n);
  }

  /* 3 recipients and a stranger */
  Key k[4];
  for (int i = 0; i < 4; i++)
    key_new(&k[i]);
  unsigned char pubs[3][65];
  for (int i = 0; i < 3; i++)
    memcpy(pubs[i], k[i].pub, 65);
  const char *code = "5NKM", *text = "[net] GET https://addon.example/manifest.json\nsecond line \xc3\xa9\n";
  char *page = logseal_seal(code, (const unsigned char(*)[65])pubs, 3, text, strlen(text));
  CHECK(page != NULL, "seal to 3 recipients");
  if (!page)
    return 1;
  for (int i = 0; i < 3; i++)
    CHECK(opens(code, page, &k[i], text), "recipient %d cannot open", i + 1);
  CHECK(!opens(code, page, &k[3], text), "a fourth key opened it");
  CHECK(!opens("5NKN", page, &k[0], text), "another code opened it");
  CHECK(!strstr(page, "addon.example"), "the text shows in the page");
  char *page2 = logseal_seal(code, (const unsigned char(*)[65])pubs, 3, text, strlen(text));
  CHECK(page2 && strcmp(page, page2), "two seals of the same text are the same page");
  printf("3 recipients: %zu base64 chars for a %zu byte text\n", strlen(page), strlen(text));
  save(dir, "page4.txt", page, strlen(page));
  save(dir, "text.txt", text, strlen(text));
  for (int i = 0; i < 4; i++) {
    char nm[32], *s = b64(k[i].priv, 32);
    snprintf(nm, sizeof nm, "key%d.txt", i + 1);
    save(dir, nm, s, strlen(s));
    free(s);
  }

  /* the longest code the seal takes (16 characters): its AADs and key derivation are longer than a card's code's */
  {
    const char *lc = "0123456789ABCDEF";
    char *lp = logseal_seal(lc, (const unsigned char(*)[65])pubs, 3, text, strlen(text));
    CHECK(lp && opens(lc, lp, &k[0], text) && opens(lc, lp, &k[2], text) && !opens(code, lp, &k[0], text),
          "a 16-character code");
    if (lp)
      save(dir, "page16.txt", lp, strlen(lp));
    free(lp);
  }

  /* one recipient is a list of one */
  {
    char *one = logseal_seal(code, (const unsigned char(*)[65])pubs + 1, 1, text, strlen(text));
    CHECK(one && opens(code, one, &k[1], text) && !opens(code, one, &k[0], text), "a list of one");
    free(one);
  }

  /* every byte of a page is guarded: changing any bit, for any recipient, is caught */
  {
    size_t cap = strlen(page), bl;
    unsigned char *b = malloc(cap);
    bl = logseal_unb64(page, b, cap);
    int missed = 0;
    for (size_t i = 0; i < bl; i++) {
      for (int r = 0; r < 3; r += 2) {
        b[i] ^= 1 << (i % 8);
        size_t n;
        char *o = open_page(code, b, bl, &k[r], &n);
        if (o)
          missed++;
        free(o);
        b[i] ^= 1 << (i % 8);
      }
    }
    CHECK(!missed, "%d changes to the page went unnoticed", missed);
    CHECK(bl > 0, "empty page");
    size_t n;
    char *o = open_page(code, b, bl - 1, &k[0], &n); /* cut short */
    CHECK(!o, "a cut page opened");
    free(o);
    b[4] = 2; /* a recipient dropped from the count only */
    o = open_page(code, b, bl, &k[0], &n);
    CHECK(!o, "a changed recipient count opened");
    free(o);
    free(b);
  }

  /* the first format opens, and the new reader does not mistake it */
  {
    char *old = seal_v1(code, &k[0], text);
    CHECK(opens(code, old, &k[0], text) && !opens(code, old, &k[1], text), "the first format (SBL3)");
    save(dir, "page3.txt", old, strlen(old));
    free(old);
  }

  /* refused: no recipient, too many, a key that is not on the curve, a code too long */
  {
    unsigned char bad[1][65] = { { 4 } };
    CHECK(!logseal_seal(code, (const unsigned char(*)[65])pubs, 0, text, strlen(text)), "no recipients");
    CHECK(!logseal_seal(code, (const unsigned char(*)[65])bad, 1, text, strlen(text)), "a key off the curve");
    CHECK(!logseal_seal("ABCDEFGHJKMNPQRSTVWXYZ", (const unsigned char(*)[65])pubs, 3, text, strlen(text)),
          "a long code");
  }

  /* the most recipients and the least compressible log still fit the page (about 64 KB) */
  {
    unsigned char(*many)[65] = malloc((LOGSEAL_MAX_RECIPIENTS + 1) * 65);
    Key mk[LOGSEAL_MAX_RECIPIENTS + 1];
    for (int i = 0; i <= LOGSEAL_MAX_RECIPIENTS; i++) {
      key_new(&mk[i]);
      memcpy(many[i], mk[i].pub, 65);
    }
    size_t len = 400000;
    char *big = malloc(len + 1);
    unsigned char *rb = malloc(len);
    plat_random(rb, (int)len);
    for (size_t i = 0; i < len; i++)
      big[i] = (char)('!' + rb[i] % 90); /* printable noise */
    free(rb);
    big[len] = 0;
    char *pg = logseal_seal(code, (const unsigned char(*)[65])many, LOGSEAL_MAX_RECIPIENTS, big, len);
    CHECK(pg != NULL, "seal to the most recipients");
    if (pg) {
      CHECK(strlen(pg) < 60000, "the page is %zu characters", strlen(pg));
      size_t n = 0;
      char *o = open_b64(code, pg, &mk[LOGSEAL_MAX_RECIPIENTS - 1], &n);
      CHECK(o && n > 1000 && !memcmp(big + len - n, o, n), "the last of %d recipients opens the newest part",
            LOGSEAL_MAX_RECIPIENTS);
      free(o);
      printf("%d recipients, hardly compressible log: %zu chars, %zu of %zu bytes kept\n", LOGSEAL_MAX_RECIPIENTS,
             strlen(pg), n, len);
    }
    free(pg);
    CHECK(!logseal_seal(code, (const unsigned char(*)[65])many, LOGSEAL_MAX_RECIPIENTS + 1, text, strlen(text)),
          "more than the most recipients");
    free(big);
    free(many);
  }
  /* the name of the user's own folder stays out of the line on disk and out of what is shared */
  static const char *HOMES[][2] = {
    { "data C:/Users/Maria Perez/AppData/Local/Origin, assets C:/Program Files/a",
      "data C:/Users/~/AppData/Local/Origin, assets C:/Program Files/a" },
    { "open C:\\Users\\maria\\Videos\\a.mkv", "open C:\\Users\\~\\Videos\\a.mkv" },
    { "data /Users/maria/Library/x and /home/jos\xc3\xa9/.config", "data /Users/~/Library/x and /home/~/.config" },
    { "file:///Users/maria/a.srt", "file:///Users/~/a.srt" },
    { "/Users/Shared/a /Users/ /home/ x /home", "/Users/Shared/a /Users/ /home/ x /home" },
    { "GET https://example.com/home/films/list", "GET https://example.com/home/films/list" },
  };
  for (size_t i = 0; i < sizeof HOMES / sizeof HOMES[0]; i++) {
    char *l = logscrub_line(HOMES[i][0]), *s = logscrub_share(HOMES[i][0]);
    CHECK(!strcmp(l, HOMES[i][1]), "the line: %s", l);
    CHECK(!strcmp(s, HOMES[i][1]), "shared: %s", s);
    free(l);
    free(s);
  }
  free(page);
  free(page2);
  printf(fails ? "\n%d FAILED\n" : "\nall ok\n", fails);
  return fails ? 1 : 0;
}
