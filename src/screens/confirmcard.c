/* A question before something with a cost, in the look of the other cards (the sheets' glass). OK says yes, Back says
   no, the other keys do nothing: a key flicking through a setting must not answer it by accident. */
#include "screens/confirmcard.h"
#include "screens/phone.h"
#include "core/app.h"
#include "core/form.h"
#include "core/keys.h"
#include "core/hit.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/glass.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
  int open, info; /* info: a text to read, closed with OK or Back (no question) */
  float ch;
  double at, outAt;
  char title[120], body[800], yes[64], no[64];
  char *full; /* info: the whole text */
  char page[TEXT_PAGE_WINDOW + 1]; /* the page shown (kept while the card fades out) */
  size_t *start; /* where each known page starts in full */
  int pages, cap, at_page, total; /* pages known so far; start's size; the count once the last page has been reached */
  ConfirmCb cb;
  void *ud;
} C;
static Screen *under; /* the sheet the question was asked over: it has the keys again afterwards */
static SGlass glass;
#define CW 1040.0f
#define CH0 380.0f /* the question card's height (taller only for a text that would reach the answers) */
#define PAD 56.0f
#define INFO_LINES 12 /* a page: text_draw_wrapped's most */
#define ASK_LINES 8
static void info_free(void) {
  free(C.full);
  C.full = NULL;
  free(C.start);
  C.start = NULL;
}
static void finish(int yes) {
  if (!C.open)
    return;
  C.open = 0;
  C.outAt = app_now();
  info_free();
  ConfirmCb cb = C.cb;
  C.cb = NULL;
  if (cb)
    cb(yes, C.ud);
}
static void page_cut(const char *full, size_t from, char *out, size_t *to) {
  while (full[from] == ' ' || full[from] == '\n')
    from++;
  size_t n;
  text_wrap_page(full + from, CW - 2 * PAD, INFO_LINES, 28, 400, 0, &n);
  if (n == 0 || n > TEXT_PAGE_WINDOW) {
    *to = from + strlen(full + from);
    out[0] = 0;
    return;
  }
  *to = from + n;
  while (full[from + n - 1] == ' ' || full[from + n - 1] == '\n')
    n--;
  memcpy(out, full + from, n);
  out[n] = 0;
}
static void detach(void) {
  info_free();
  app_overlay = under;
  under = NULL;
}
static void page_set(int p) {
  if (p + 1 == C.pages && C.pages == C.cap) {
    size_t *grown = realloc(C.start, 2 * C.cap * sizeof *C.start);
    if (!grown)
      return;
    C.start = grown;
    C.cap *= 2;
  }
  size_t to;
  page_cut(C.full, C.start[p], C.page, &to);
  if (C.full[to] != 0) {
    if (p + 1 == C.pages)
      C.start[C.pages++] = to;
  } else
    C.total = p + 1;
  C.at_page = p;
}
static void page_step(int d) {
  int p = C.at_page + d;
  if (C.full && p >= 0 && p < C.pages && p != C.at_page)
    page_set(p);
}
static int key(int k) {
  if (!C.open) {
    detach();
    app_key(app_mirror_key(k), 1, 0);
    return 1;
  } /* on its way out: the key is the page's */
  if (C.info && (k == K_DOWN || k == K_RIGHT))
    page_step(1);
  else if (C.info && (k == K_UP || k == K_LEFT))
    page_step(-1);
  else if (k == K_OK)
    finish(1);
  else if (k == K_BACK)
    finish(0);
  return 1;
}
static void tick(float dt) {
  sglass_tick(&glass, dt);
  if (!C.open && app_now() - C.outAt >= 0.32 && app_overlay == &confirmCard)
    detach();
}
static void on_page(int a, int b) {
  (void)a;
  (void)b;
  if (!C.full)
    return;
  if (C.at_page + 1 < C.pages)
    page_step(1);
  else
    page_set(0);
}
static void on_click(int a, int b) {
  (void)b;
  finish(a);
}
static float ease_q(float x) {
  return x <= 0 ? 0 : x >= 1 ? 1 : 1 - powf(1 - x, 4);
}
static void draw(void) {
  float op, dy, sc;
  if (C.open) {
    float k = ease_q((float)(app_now() - C.at) / 0.3f);
    op = k;
    dy = 18 * (1 - k);
    sc = 0.97f + 0.03f * k;
  } else {
    float t = (float)(app_now() - C.outAt), k = ease_q(t / 0.22f), o = t / 0.18f;
    o = o > 1 ? 1 : o;
    op = 1 - (o < 0.5f ? 2 * o * o : 1 - powf(-2 * o + 2, 2) / 2);
    dy = 14 * k;
    sc = 1 - 0.03f * k;
  }
  if (op <= 0.001f)
    return;
  if (form_touch() && !C.info) { /* a phone: the same question with a button for each answer */
    PhoneAnswer ans[2] = { { C.yes, on_click, 1 }, { C.no, on_click, 0 } };
    phone_ask(op, C.open, C.title, C.body, 0, ans, 2, on_click, 0);
    return;
  }
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float CH = C.ch, x = SB_W / 2 - CW / 2, y = SB_H / 2 - CH / 2, P = PAD, tw = CW - 2 * P,
        tx = rtl ? x + CW - P : x + P, ty = y + P;
  if (C.open)
    hit_act(0, 0, SB_W, SB_H, on_click, 0, 0); /* a click outside: no */
  gfx_opacity_push(op);
  gfx_offset_push(0, dy);
  gfx_scale_push(sc, sc, SB_W / 2, y + CH / 2);
  if (glass.ok && glass.a.v >= 0.999f)
    gfx_shadow_under(x, y + 30, CW, CH, 32, 80, BLACK_A(150), x, y, CW, CH, 32);
  else
    gfx_shadow(x, y + 30, CW, CH, 32, 80, BLACK_A(150));
  sglass_draw(&glass, x, y, CW, CH, 32);
  gfx_ring(x, y, CW, CH, 32, 1, WHITE_A(22));
  text_draw(C.title, tx, ty, 40, 700, WHITE_A(255), -0.5f, tw, al);
  ty += text_line_height(40) + 18;
  text_draw_wrapped(C.info ? C.page : C.body, tx, ty, tw, C.info ? INFO_LINES : ASK_LINES, 28, 400, WHITE_A(215), 0, al,
                    28 * 1.42f);
  float hy = y + CH - P + 6;
  if (C.info) { /* Back closes (OK too); with several pages, the page number says which one and Down turns it */
    char pg[24];
    if (C.total)
      snprintf(pg, sizeof pg, "%d / %d", C.at_page + 1, C.total);
    else
      snprintf(pg, sizeof pg, "%d", C.at_page + 1);
    float w2 = key_hint(tx, hy, K_BACK, C.no, WHITE_A(220), rtl), px = rtl ? x + P : x + CW - P,
          wp = C.pages > 1 ? key_hint(px, hy, K_DOWN, pg, WHITE_A(200), !rtl) : 0;
    if (C.open) {
      hit_act(x, y, CW, CH, NULL, 0, 0);
      hit_act(rtl ? tx - w2 : tx, hy - 30, w2, 60, on_click, 0, 0);
      if (C.pages > 1)
        hit_act(rtl ? px : px - wp, hy - 30, wp, 60, on_page, 0, 0);
    }
  } else {
    float w1 = key_hint(tx, hy, K_OK, C.yes, WHITE_A(240), rtl), gap = 56, hx2 = rtl ? tx - w1 - gap : tx + w1 + gap,
          w2 = key_hint(hx2, hy, K_BACK, C.no, WHITE_A(200), rtl);
    if (C.open) {
      hit_act(x, y, CW, CH, NULL, 0, 0);
      hit_act(rtl ? tx - w1 : tx, hy - 30, w1, 60, on_click, 1, 0);
      hit_act(rtl ? hx2 - w2 : hx2, hy - 30, w2, 60, on_click, 0, 0);
    }
  }
  gfx_scale_pop();
  gfx_offset_pop();
  gfx_opacity_pop();
}
Screen confirmCard = { NULL, NULL, key, tick, draw, NULL, NULL, NULL };
static int info_load(const char *text) {
  char *full = strdup(text);
  size_t *start = malloc(8 * sizeof *start), to;
  if (!full || !start) {
    free(full);
    free(start);
    return 0;
  }
  info_free();
  C.full = full;
  C.start = start;
  C.cap = 8;
  C.start[0] = 0;
  C.pages = 1;
  C.at_page = 0;
  C.total = 0;
  page_cut(full, 0, C.page, &to);
  if (full[to])
    C.start[C.pages++] = to;
  else
    C.total = 1;
  return 1;
}
static void show(int info, const char *title, const char *body, const char *yes, const char *no, ConfirmCb cb,
                 void *ud) {
  if (info && !info_load(body))
    return;
  snprintf(C.title, sizeof C.title, "%s", title);
  snprintf(C.yes, sizeof C.yes, "%s", yes);
  snprintf(C.no, sizeof C.no, "%s", no);
  C.cb = cb;
  C.ud = ud;
  C.info = info;
  C.ch = CH0;
  C.at = app_now();
  C.open = 1;
  if (info) { /* as tall as its first page (the fullest) */
    int lines = text_wrap_count(C.page, CW - 2 * PAD, INFO_LINES, 28, 400, 0);
    C.ch = 2 * PAD + text_line_height(40) + 18 + lines * fmaxf(28 * 1.42f, text_line_height(28)) + 12;
    if (C.ch > SB_H - 100)
      C.ch = SB_H - 100;
    glass.ok = 0; /* a solid card: the bake would rebuild its targets for the new height before the card shows */
  } else {
    snprintf(C.body, sizeof C.body, "%s", body);
    float lh = fmaxf(28 * 1.42f, text_line_height(28)); /* (a larger Text size: as text_draw_wrapped spaces them) */
    C.ch = fmaxf(CH0, 2 * PAD + text_line_height(40) + 18 +
                          text_wrap_count(C.body, CW - 2 * PAD, ASK_LINES, 28, 400, 0) * lh + 40);
    if (!form_touch())
      sglass_bake(&glass, SB_W / 2 - CW / 2, SB_H / 2 - C.ch / 2, CW, C.ch);
  }
  if (app_overlay != &confirmCard)
    under = app_overlay;
  app_overlay = &confirmCard;
}
void confirm_show(const char *title, const char *body, const char *yes, const char *no, ConfirmCb cb, void *ud) {
  show(0, title, body, yes, no, cb, ud);
}
void info_show(const char *title, const char *body, const char *close) {
  show(1, title, body, "", close, NULL, NULL);
}
