/* tests/imgpolicy/imgpolicy_test.c : src/ui/img_policy.c: the size a decoded picture may have, the local files a
 * file:// address may name, and which pictures go first when memory is short */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "ui/img_policy.h"

static int fails;
#define CHECK(c)                                  \
  do {                                            \
    if (!(c)) {                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c); \
      fails++;                                    \
    }                                             \
  } while (0)

#ifndef _WIN32
static void check_opened_files(const char *base) {
  char root[1024], inside[1200], outside[1024], link[1200];
  snprintf(root, sizeof root, "%s/assets", base);
  snprintf(inside, sizeof inside, "%s/local.png", root);
  snprintf(outside, sizeof outside, "%s/outside.png", base);
  snprintf(link, sizeof link, "%s/link.png", root);
  CHECK(mkdir(root, 0700) == 0);
  FILE *f = fopen(inside, "wb");
  CHECK(f != NULL);
  if (f) {
    fputs("inside", f);
    fclose(f);
  }
  f = fopen(outside, "wb");
  CHECK(f != NULL);
  if (f) {
    fputs("outside", f);
    fclose(f);
  }
  const char *roots[] = { root };
  CHECK(symlink(inside, link) == 0);
  f = img_open_local(link, roots, 1);
  CHECK(f != NULL);
  if (f) {
    CHECK(fgetc(f) == 'i');
    fclose(f);
  }
  CHECK(unlink(link) == 0);
  CHECK(symlink(outside, link) == 0);
  f = img_open_local(link, roots, 1);
  CHECK(f == NULL);
  if (f)
    fclose(f);
  f = img_open_local(root, roots, 1);
  CHECK(f == NULL);
  if (f)
    fclose(f);
}
#endif

static int mends(const char *in, const char *want) {
  char out[80];
  img_url_mend(in, out, sizeof out);
  if (strcmp(out, want))
    printf("  %s -> %s\n", in, out);
  return !strcmp(out, want);
}
static void check_pictures(void) {
  CHECK(mends("http://h/logos/Canal 5.png", "http://h/logos/Canal%205.png"));
  CHECK(mends("  http://h/a.png\r\n", "http://h/a.png"));
  CHECK(mends("//h/a.png", "https://h/a.png"));
  CHECK(mends("https://h/a%20b.png?x=1&y=%C3%B1", "https://h/a%20b.png?x=1&y=%C3%B1"));
  CHECK(mends("", "") && mends("  ", "") && mends("//", "//"));
  char lng[200], out[80];
  memset(lng, ' ', sizeof lng - 1);
  lng[0] = lng[sizeof lng - 2] = 'a';
  lng[sizeof lng - 1] = 0;
  img_url_mend(lng, out, sizeof out);
  CHECK(strlen(out) < sizeof out);

  unsigned char w[] = "RIFF\x40\0\0\0WEBPVP8X\x0a\0\0\0\x02\0\0\0\0\0\0\0\0\0"
                      "ANIM\x06\0\0\0\0\0\0\0\0\0"
                      "ANMF\x18\0\0\0abcdefghijklmnopVP8 1234";
  size_t at = 0, n = 0, len = sizeof w - 1;
  CHECK(img_webp_first(w, len, &at, &n) && n == 8 && !memcmp(w + at, "VP8 1234", 8));
  CHECK(img_webp_first(w, len - 3, &at, &n) && at + n == len - 3); /* (cut short) */
  for (size_t k = 0; k < len; k++) { /* cut anywhere: never past the end */
    unsigned char *c = malloc(k ? k : 1);
    memcpy(c, w, k);
    CHECK(!img_webp_first(c, k, &at, &n) || at + n <= k);
    free(c);
  }
  w[37] = 0xff; /* a chunk that claims 4 GB */
  CHECK(!img_webp_first(w, len, &at, &n));
  w[37] = 0;
  w[20] = 0;
  CHECK(!img_webp_first(w, len, &at, &n)); /* a still one */

  unsigned char px[8 * 8 * 4] = { 0 };
  CHECK(img_is_blank(px, 8, 8));
  px[8 * 4 * 5 + 3] = 200;
  CHECK(!img_is_blank(px, 8, 8));
  memset(px, 255, sizeof px);
  CHECK(img_is_blank(px, 1, 1) && !img_is_blank(px, 8, 8) && !img_is_blank(px, 1, 8));
}
int main(int argc, char **argv) {
  check_pictures();
  /* pixel cap */
  CHECK(img_pixels_ok(1, 1));
  CHECK(img_pixels_ok(500, 750));
  CHECK(img_pixels_ok(3840, 2160));
  CHECK(img_pixels_ok(4000, 4000)); /* exactly 16 megapixels */
  CHECK(!img_pixels_ok(4001, 4000)); /* one column over */
  CHECK(!img_pixels_ok(0, 100));
  CHECK(!img_pixels_ok(100, 0));
  CHECK(!img_pixels_ok(-1, -1)); /* two negatives do not make a positive */
  CHECK(!img_pixels_ok(60000, 60000));
  CHECK(!img_pixels_ok(2147483647LL, 2147483647LL)); /* the product does not wrap */
  CHECK(!img_pixels_ok(1LL << 62, 4));
  CHECK(img_pixels_ok(IMG_MAX_PIXELS, 1));
  CHECK(!img_pixels_ok(IMG_MAX_PIXELS + 1, 1));

  /* what goes first when memory is short */
  CHECK(img_far_score(9, 5, 0) > img_far_score(8, 5, 5000)); /* the farther row, however lately asked for */
  CHECK(img_far_score(1, 5, 0) == img_far_score(9, 5, 0)); /* above as below */
  CHECK(img_far_score(5, 5, 10) > img_far_score(5, 5, 9)); /* in a row, the one asked for longest ago */
  CHECK(img_far_score(-1, 5, 7) == img_far_score(7, 5, 7));
  CHECK(img_far_score(40, -1, 7) == img_far_score(2, -1, 7)); /* no row in focus: the age alone */
  CHECK(img_far_score(6, 5, 0xffffffffu) < img_far_score(7, 5, 0)); /* (an age never reaches into the rows) */
  CHECK(img_wait_cap(30L * 1024 * 1024) == 10L * 1024 * 1024);
  CHECK(img_wait_cap(96L * 1024 * 1024) == 32L * 1024 * 1024);
  CHECK(img_wait_cap(128L * 1024 * 1024) == 96L * 1024 * 1024 && img_wait_cap(384L * 1024 * 1024) == 96L * 1024 * 1024);
  CHECK(img_ahead_cap(96L * 1024 * 1024) == 16L * 1024 * 1024); /* half of it on a small one, */
  CHECK(img_ahead_cap(128L * 1024 * 1024) == 96L * 1024 * 1024); /* all of it where there is room */
  CHECK(img_rows_kept(40L * 1024 * 1024) == 2 && img_rows_kept(96L * 1024 * 1024) == 3);

  /* URL kind */
  CHECK(img_url_is_file("file:///a/b.webp"));
  CHECK(!img_url_is_file("https://example.com/a.jpg"));
  CHECK(!img_url_is_file("FILE:///a"));
  CHECK(!img_url_is_file("file:/a"));
  CHECK(!img_url_is_file(NULL));

  /* what a decode takes: a progressive JPEG twice as much */
  static const unsigned char plain[] = { 0xff, 0xd8, 0xff, 0xe0, 0, 4, 0xff, 0xc2, 0xff, 0xc0, 0, 11 },
                             prog[] = { 0xff, 0xd8, 0xff, 0xdb, 0, 3, 9, 0xff, 0xff, 0xc2, 0, 11 };
  CHECK(img_decode_bytes(plain, sizeof plain, 1000, 1000) == 6000000); /* (FFC2 inside a segment is no marker) */
  CHECK(img_decode_bytes(prog, sizeof prog, 1000, 1000) == 13000000);
  CHECK(img_decode_bytes(prog, sizeof prog, 60000, 60000) == 0);
  CHECK(img_decode_bytes((const unsigned char *)"RIFF", 4, 100, 100) == 60000);
  for (size_t k = 0; k <= sizeof prog; k++) { /* cut anywhere */
    unsigned char *c = malloc(k ? k : 1);
    memcpy(c, prog, k);
    img_decode_bytes(c, k, 10, 10);
    free(c);
  }

  /* file policy */
  const char *roots[] = { "/opt/origin/assets", "/var/cache/origin/" };
  CHECK(img_file_allowed("/opt/origin/assets/guide/a.webp", roots, 2));
  CHECK(img_file_allowed("/opt/origin/assets/icon.png", roots, 2));
  CHECK(img_file_allowed("/var/cache/origin/xx/yy", roots, 2)); /* a root's trailing slash does not matter */
  CHECK(!img_file_allowed("/opt/origin/assets", roots, 2)); /* the folder itself is no file */
  CHECK(!img_file_allowed("/opt/origin/assets/", roots, 2));
  CHECK(!img_file_allowed("/opt/origin/assets-evil/a.png", roots, 2)); /* a longer name with the same start */
  CHECK(!img_file_allowed("/opt/origin/assetsX", roots, 2));
  CHECK(!img_file_allowed("/etc/passwd", roots, 2));
  CHECK(!img_file_allowed("/opt/origin/assets/../../../etc/passwd", roots, 2));
  CHECK(!img_file_allowed("/opt/origin/assets/guide/..", roots, 2));
  CHECK(img_file_allowed("/opt/origin/assets/guide/a..b.png", roots, 2)); /* ".." inside a name is only a name */
  CHECK(img_file_allowed("/opt/origin/assets/.hidden/x.png", roots, 2));
#ifdef _WIN32
  CHECK(!img_file_allowed("/opt/origin/assets/..\\..\\x", roots, 2)); /* a backslash separates too */
#else
  CHECK(!img_file_allowed("/opt/origin/assets\\outside.png", roots, 2)); /* backslash belongs to a POSIX basename */
#endif
  CHECK(!img_file_allowed("assets/guide/a.webp", roots, 2)); /* a relative path */
  CHECK(!img_file_allowed("", roots, 2));
  CHECK(!img_file_allowed(NULL, roots, 2));
  CHECK(!img_file_allowed("/opt/origin/assets/a.png", roots, 0)); /* no root: nothing */
  const char *bad[] = { NULL, "", "/", "relative/dir" };
  CHECK(!img_file_allowed("/etc/passwd", bad, 4)); /* a root that is empty, "/" or relative lets nothing in */
  CHECK(!img_file_allowed("/opt/origin/assets/a.png", bad, 4));
#ifdef _WIN32
  const char *win[] = { "C:\\Program Files\\Origin\\assets" };
  CHECK(img_file_allowed("C:/Program Files/Origin/assets/icon.png", win, 1));
  CHECK(img_file_allowed("C:\\Program Files\\Origin\\assets\\icon.png", win, 1));
  CHECK(!img_file_allowed("C:/Windows/win.ini", win, 1));
#else
  CHECK(argc == 2);
  if (argc == 2)
    check_opened_files(argv[1]);
#endif

  CHECK(img_budget_for(0, 0) == 0 && img_budget_for(0, 256) == 0);
  CHECK(img_budget_for(641, 0) == 40 && img_budget_for(1500, 0) == 128 && img_budget_for(1982, 0) == 128);
  CHECK(img_budget_for(2600, 0) == 256 && img_budget_for(8192, 0) == 384);
  CHECK(img_budget_for(1982, 256) == 256 && img_budget_for(1982, 64) == 64);
  CHECK(img_budget_for(641, 384) == 106); /* (no more than a sixth of the RAM) */

  if (fails)
    return 1;
  printf("imgpolicy: all checks passed\n");
  return 0;
}
