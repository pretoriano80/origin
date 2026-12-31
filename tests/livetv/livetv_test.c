/* tests/livetv: Live TV's arithmetic (src/core/livetv.c) and how a logo is shown (logo_look in src/ui/palette.c). */
#include "core/livetv.h"
#include "ui/palette.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                          \
  do {                                                    \
    if (!(c)) {                                           \
      fails++;                                            \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
    }                                                     \
  } while (0)

static void shows(void) {
  LiveShow s[4];
  int n = 0;
  n = live_show_put(s, n, 4, "B", 200, 300);
  n = live_show_put(s, n, 4, "D", 400, 500);
  n = live_show_put(s, n, 4, "A", 100, 200);
  CHECK(n == 3 && !strcmp(s[0].title, "A") && !strcmp(s[1].title, "B") && !strcmp(s[2].title, "D"));
  CHECK(!live_on_now(s, n, 99) && !strcmp(live_up_next(s, n, 99)->title, "A"));
  CHECK(!strcmp(live_on_now(s, n, 100)->title, "A") && !strcmp(live_up_next(s, n, 100)->title, "B"));
  CHECK(!strcmp(live_on_now(s, n, 200)->title, "B")); /* the minute one ends is the next one's */
  CHECK(!live_on_now(s, n, 350) && !strcmp(live_up_next(s, n, 350)->title, "D")); /* a gap in the guide */
  CHECK(!strcmp(live_on_now(s, n, 499)->title, "D") && !live_up_next(s, n, 499) && !live_on_now(s, n, 500));
  CHECK(!live_on_now(s, 0, 100) && !live_up_next(s, 0, 100));
  n = live_show_put(s, n, 4, "C", 300, 400); /* full: the latest goes, and one later than all is not taken */
  CHECK(n == 4 && live_show_put(s, n, 4, "E", 500, 600) == 4 && !strcmp(s[3].title, "D"));
  CHECK(live_show_put(s, n, 4, "0", 50, 100) == 4 && !strcmp(s[0].title, "0") && !strcmp(s[3].title, "C"));
  LiveShow over[2] = { { 100, 300, "long" }, { 200, 250, "short" } }; /* two at once: the one that began last */
  CHECK(!strcmp(live_on_now(over, 2, 220)->title, "short") && !strcmp(live_on_now(over, 2, 260)->title, "long"));
  char many[200];
  memset(many, 'x', sizeof many - 1);
  many[sizeof many - 1] = 0;
  CHECK(live_show_put(s, 0, 4, many, 1, 2) == 1 && strlen(s[0].title) == sizeof s[0].title - 1);
  CHECK(live_progress(100, 200, 50) == 0 && live_progress(100, 200, 200) == 1 && live_progress(100, 200, 150) == .5f);
  CHECK(live_progress(200, 200, 200) == 0 && live_progress(200, 100, 150) == 0);
}
static void titles(void) {
  char name[96];
  const char *from;
  live_title("Sports \xc2\xb7 My list", name, sizeof name, &from);
  CHECK(!strcmp(name, "Sports") && !strcmp(from, "My list"));
  live_title("Sports", name, sizeof name, &from);
  CHECK(!strcmp(name, "Sports") && !*from);
  live_title("Sports \xc2\xb7 Tennis \xc2\xb7 List", name, sizeof name, NULL);
  CHECK(!strcmp(name, "Sports"));
}
static void chips(void) {
  const LiveCat c[] = { { "News \xc2\xb7 A", 0 },
                        { "Favorites", 1 },
                        { "Sports \xc2\xb7 A", 0 },
                        { "News \xc2\xb7 B", 0 },
                        { "Favourite channels", 1 } };
  LiveChip p[8];
  int of[5], out[5];
  int n = live_chips(c, 5, p, 8, of);
  CHECK(n == 4 && p[0].kind == LIVE_CHIP_ALL && p[1].kind == LIVE_CHIP_FAV);
  CHECK(p[2].kind == LIVE_CHIP_CAT && !strcmp(p[2].name, "News") && !strcmp(p[3].name, "Sports"));
  CHECK(of[0] == 2 && of[1] == 1 && of[2] == 3 && of[3] == 2 && of[4] == 1);
  CHECK(live_rows(c, of, 5, 0, out) == 5); /* all: the favourites first, the rest in their order */
  CHECK(out[0] == 1 && out[1] == 4 && out[2] == 0 && out[3] == 2 && out[4] == 3);
  CHECK(live_rows(c, of, 5, 1, out) == 2 && out[0] == 1 && out[1] == 4);
  CHECK(live_rows(c, of, 5, 2, out) == 2 && out[0] == 0 && out[1] == 3); /* one name, two playlists */
  n = live_chips(c, 1, p, 8, of);
  CHECK(n == 2 && p[1].kind == LIVE_CHIP_CAT); /* no favourites: no chip for them */
  CHECK(live_chips(c, 0, p, 8, of) == 1 && live_rows(c, of, 0, 0, out) == 0);
  n = live_chips(c, 5, p, 3, of); /* no room for a chip: its row is still under All */
  CHECK(n == 3 && of[2] == 0 && live_rows(c, of, 5, 0, out) == 5);
  const LiveCat odd = { "Favorites", 0 }; /* a category that is called so is a category */
  CHECK(live_chips(&odd, 1, p, 8, of) == 2 && p[1].kind == LIVE_CHIP_CAT);
}
static void moves(void) {
  const int n[] = { 5, 12, 0, 3 };
  int s = 0, c = 0;
  /* lines: each keeps the place it was left at */
  CHECK(live_move(n, 4, 0, &s, &c, 'l') == 0 && live_move(n, 4, 0, &s, &c, 'r') == 1 && c == 1);
  CHECK(live_move(n, 4, 0, &s, &c, 'u') == -1 && live_move(n, 4, 0, &s, &c, 'd') == 1 && s == 1 && c == -1);
  s = 3;
  c = 2;
  CHECK(live_move(n, 4, 0, &s, &c, 'd') == 0 && live_move(n, 4, 0, &s, &c, 'r') == 0 && s == 3 && c == 2);
  /* a grid of 5: 12 cards are lines of 5, 5 and 2, a second row's 3 under them */
  const int g[] = { 12, 3 };
  s = 0;
  c = 4;
  CHECK(live_move(g, 2, 5, &s, &c, 'r') == 0 && live_move(g, 2, 5, &s, &c, 'u') == -1);
  CHECK(live_move(g, 2, 5, &s, &c, 'd') == 1 && c == 9);
  CHECK(live_move(g, 2, 5, &s, &c, 'd') == 1 && s == 0 && c == 11); /* the short line's last card */
  CHECK(live_move(g, 2, 5, &s, &c, 'd') == 1 && s == 1 && c == 1);
  CHECK(live_move(g, 2, 5, &s, &c, 'd') == 0 && live_move(g, 2, 5, &s, &c, 'r') == 1 && c == 2);
  CHECK(live_move(g, 2, 5, &s, &c, 'u') == 1 && s == 0 && c == 11);
  CHECK(live_move(g, 2, 5, &s, &c, 'l') == 1 && c == 10 && live_move(g, 2, 5, &s, &c, 'l') == 0);
  CHECK(live_move(g, 2, 5, &s, &c, 'u') == 1 && c == 5);
  const int e[] = { 0 };
  s = c = 0;
  CHECK(!live_move(e, 1, 5, &s, &c, 'd') && !live_move(e, 1, 5, &s, &c, 'r') && !live_move(NULL, 0, 5, &s, &c, 'd'));
}
/* a 40 x 40 picture: a disc of one colour on nothing, or on a ground */
static LogoLook look(int r, int g, int b, int ground) {
  static unsigned char px[40 * 40 * 4];
  for (int y = 0; y < 40; y++)
    for (int x = 0; x < 40; x++) {
      unsigned char *p = px + (y * 40 + x) * 4;
      int in = (x - 20) * (x - 20) + (y - 20) * (y - 20) < 225;
      p[0] = (unsigned char)(in ? r : ground);
      p[1] = (unsigned char)(in ? g : ground);
      p[2] = (unsigned char)(in ? b : ground);
      p[3] = in || ground >= 0 ? 255 : 0;
    }
  LogoLook o;
  logo_look(px, 40, 40, &o);
  return o;
}
static void looks(void) {
  CHECK(look(255, 255, 255, -1).ground == LOGO_BARE); /* a white logo stands on the card's own colour */
  CHECK(look(230, 40, 40, -1).ground == LOGO_BARE);
  CHECK(look(12, 12, 14, -1).ground == LOGO_LIGHT); /* a black one needs a light plate */
  CHECK(look(20, 24, 90, -1).ground == LOGO_LIGHT); /* and a navy one */
  LogoLook o = look(200, 30, 30, 255); /* a picture with a ground of its own: that ground goes on around it */
  CHECK(o.ground == LOGO_OWN && o.r == 255 && o.g == 255 && o.b == 255);
  o = look(200, 30, 30, 10);
  CHECK(o.ground == LOGO_OWN && o.r == 10);
  unsigned char px[16 * 16 * 4]; /* a photograph: no one ground */
  for (int i = 0; i < 16 * 16; i++) {
    px[i * 4] = (unsigned char)(i % 16 * 16);
    px[i * 4 + 1] = (unsigned char)(i / 16 * 16);
    px[i * 4 + 2] = 90;
    px[i * 4 + 3] = 255;
  }
  logo_look(px, 16, 16, &o);
  CHECK(o.ground == LOGO_PICTURE);
  memset(px, 0, sizeof px); /* nothing in it */
  logo_look(px, 16, 16, &o);
  CHECK(o.ground == LOGO_BARE);
  /* a title's black logo on a clear ground is made white; one with a colour, or a picture, stays */
  unsigned char ink[16 * 16 * 4];
  for (int k = 0; k < 3; k++) {
    for (int i = 0; i < 16 * 16; i++) {
      int in = i % 16 > 3 && i % 16 < 12 && i / 16 > 3 && i / 16 < 12;
      ink[i * 4] = k == 1 && i % 16 == 7 ? 200 : 20;
      ink[i * 4 + 1] = ink[i * 4 + 2] = 20;
      ink[i * 4 + 3] = in || k == 2 ? 255 : 0;
    }
    int was = logo_ink(ink, 16, 16);
    CHECK(was == (k == 0));
    CHECK(ink[(8 * 16 + 8) * 4] == (k ? 20 : 245));
  }
  logo_look(px, 1, 1, &o);
  Palette p;
  float h, s, l;
  for (int i = 0; i < 16 * 16; i++) {
    px[i * 4] = 250;
    px[i * 4 + 1] = px[i * 4 + 2] = 40;
    px[i * 4 + 3] = 255;
  }
  palette_of(px, 16, 16, 1, 1, &p);
  unsigned t = logo_tint(&p);
  rgb2hsl((float)(t >> 16 & 255), (float)(t >> 8 & 255), (float)(t & 255), &h, &s, &l);
  CHECK(t && (h < 8 || h > 352) && l > .2f && l < .32f); /* red, and dark enough for white words */
  memset(px, 255, sizeof px);
  palette_of(px, 16, 16, 1, 1, &p);
  CHECK(logo_tint(&p) == 0); /* white: no colour */
}
int main(void) {
  shows();
  titles();
  chips();
  moves();
  looks();
  printf(fails ? "livetv: %d FAILED\n" : "livetv: all passed\n", fails);
  return fails != 0;
}
