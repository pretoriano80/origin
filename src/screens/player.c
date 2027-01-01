#include "core/partyapp.h"
#include "core/debuglog.h"
#include "core/iptv.h"
#include "core/iptv_lists.h"
#include "core/seekpreview.h"
#include "platform/tizen/alternate_audio.h"
#include "screens/profiles.h"
#include "core/loadwatch.h"
#include "core/noticeclip.h"
#include "core/creditprompt.h"
#include "core/livewin.h"
#include "core/localfiles.h"
#include "core/postcredits.h"
#include "core/subedge.h"
#include "core/subpos.h"
#include "core/namecut.h"
#include "core/subsize.h"
#include "core/volwheel.h"
#ifndef SB_WEBOS
#define SB_WEBOS 0 /* target.h: 1 on LG webOS */
#endif
#include "screens/player.h"
#include "screens/board.h"
#include "screens/livelist.h"
#include "screens/detail.h"
#include "screens/streams.h"
#include "screens/saver.h"
#include "core/app.h"
#include "core/audmap.h"
#include "core/history.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/net.h"
#include "core/torbox.h"
#include "core/wetrakr.h"
#include "core/anime_map.h"
#include "core/store.h"
#include "core/streamid.h"
#include "core/subs.h"
#include "core/subpick.h"
#include "core/subretry.h"
#include "core/upnext.h"
#include "core/utf8fit.h"
#include "core/video.h"
#if SB_MATCH_RATE
#include "platform/tvos/displayrate.h"
#endif
#if SB_PIP
#include "platform/ios/pip_ios.h"
#endif
#include "core/logurl.h"
#include "ui/shared.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/subwrap.h"
#include "ui/subfont.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "core/touch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>
#include "core/p2p.h"
#include "core/usenet.h"
#include "core/mkvsubs.h"
#include "core/audiolang.h"
#include "core/trackmem.h"
#include "core/best.h"
#include "core/dv7.h"
#include "core/trailer.h"
#include "core/tmdb.h"
#include "core/parental.h"
#include "ui/glass.h"
#include "core/rating.h"
#include "core/dcache.h"
#include "core/hproxy.h"
#include "core/hlsrw.h"
#include "core/stallwatch.h"
#include "core/downloads.h"
#include "core/usb.h"
#include "core/addons.h"
#include "core/sleeptimer.h"
#include "core/stillthere.h"
#include "core/startbuf.h"
#include "core/subsync.h"
#include "core/clockfmt.h"
#include "core/epid.h"
#include "ui/asssubs.h"
#include "core/form.h"
#include "screens/phone.h"
#include "platform/plat.h"
#include "core/miniwin.h"
#include "core/videos.h"
#include "platform/mem.h"
#include "ui/nerds.h"
#include <math.h>
#include <SDL2/SDL.h>
#define EMB_MAX 64 /* subtitle tracks listed from the file: a streaming-service pack carries 30 or more */

#ifndef SB_WINDOWED
#define SB_WINDOWED 0
#endif
#ifndef SB_MAC_UI
#define SB_MAC_UI 0
#endif
/* the Mac's controls: not the TV's (a row of big round buttons under a wide bar, the title large at the bottom left)
   but one glass panel low in the window with the bar and the buttons in it, the title small at the top left, a button's
   name in a tooltip over it. The TV, Windows and the phone keep their own (SB_MAC_UI is set in macOS's target.h) */
#define MAC_UI (SB_MAC_UI)
#define MAC_TITLE_BOT 150 /* the Mac's title block ends about here: the rating and the peers chips go under it */
typedef struct {
  float bx; /* the left margin of the bar and the buttons */
  float rowTop, rowH; /* the buttons' row */
  float barTop, barL; /* the bar's row (the times and the track) and the times' height */
  float tx, tw; /* the track */
  float timeL, timeR; /* the times' edges: the elapsed one's left, the remaining one's right */
  float px, py, pw, ph; /* the Mac's panel (0 on the TV) */
  float tsz; /* the times' text size */
} OsdGeom;
static OsdGeom osd_geom(void) {
  OsdGeom g;
  memset(&g, 0, sizeof g);
  float W = SB_W, H = SB_H;
  if (MAC_UI) {
    float pad = 30, tw0 = 100;
    g.tsz = 22;
    g.barL = text_line_height(22);
    g.rowH = 64;
    g.ph = 24 + g.barL + 14 + g.rowH + 22;
    g.pw = fminf(W - 96, 1320);
    g.px = (W - g.pw) / 2;
    g.py = H - 40 - g.ph;
    g.bx = g.px + pad;
    g.barTop = g.py + 24;
    g.rowTop = g.barTop + g.barL + 14;
    g.timeL = g.px + pad;
    g.timeR = g.px + g.pw - pad;
    g.tx = g.px + pad + tw0 + 16;
    g.tw = g.pw - 2 * (pad + tw0 + 16);
    return g;
  }
  g.tsz = 25;
  g.bx = 72;
  g.barL = text_line_height(25);
  g.rowH = 94;
  g.rowTop = H - 54 - 94;
  g.barTop = g.rowTop - 30 - g.barL;
  g.timeL = g.bx;
  g.timeR = W - g.bx;
  g.tx = g.bx + 132 + 20;
  g.tw = W - 2 * g.bx - 2 * (132 + 20);
  return g;
}

/* ---- the stream's text, read for the info chips: resolution, HDR, audio ---- */
static void lower(const char *s, char *out, size_t cap) {
  size_t i = 0;
  for (; s[i] && i + 1 < cap; i++)
    out[i] = (char)tolower((unsigned char)s[i]);
  out[i] = 0;
}
static int has_word(const char *s, const char *w) {
  const char *p = s;
  size_t n = strlen(w);
  while ((p = strstr(p, w))) {
    int a = p == s || !isalnum((unsigned char)p[-1]), b = !isalnum((unsigned char)p[n]);
    if (a && b)
      return 1;
    p += n;
  }
  return 0;
}
static const char *res_of_video(int w, int h) {
  if (!w || !h)
    return "";
  if (w >= 6000 || h >= 3400)
    return "8K";
  if (w >= 3200 || h >= 1800)
    return "4K";
  if (w >= 2400 || h >= 1300)
    return "1440p";
  if (w >= 1700 || h >= 950)
    return "1080p";
  if (w >= 1150 || h >= 650)
    return "720p";
  return "SD";
}
static void hdr_of(const char *label, char *out, size_t cap) {
  char s[640];
  lower(label, s, sizeof s);
  for (char *c = s; *c; c++)
    if (*c == '.' || *c == '_')
      *c = ' ';
  int dv = has_word(s, "dv") || has_word(s, "dovi") || strstr(s, "dolby vision");
  out[0] = 0;
  if (dv)
    snprintf(out, cap, "DV");
  const char *h = strstr(s, "hdr10+") || strstr(s, "hdr10 plus") || has_word(s, "hdr10p") ? "HDR10+"
                  : has_word(s, "hdr10")                                                  ? "HDR10"
                  : (has_word(s, "hdr") && !dv)                                           ? "HDR"
                  : has_word(s, "hlg")                                                    ? "HLG"
                                                                                          : "";
  if (*h) {
    size_t l = strlen(out);
    snprintf(out + l, cap - l, "%s%s", l ? " · " : "", h);
  }
}
static void audio_of(const char *label, char *out, size_t cap) {
  char s[640];
  lower(label, s, sizeof s);
  for (char *c = s; *c; c++)
    if (*c == '.' || *c == '_')
      *c = ' ';
  const char *au = "";
  if (strstr(s, "truehd"))
    au = "TrueHD";
  else if (strstr(s, "dts-x") || strstr(s, "dts x") || strstr(s, "dtsx"))
    au = "DTS:X";
  else if (strstr(s, "dts-hd ma") || strstr(s, "dts-hd-ma") || strstr(s, "dts hd ma") || strstr(s, "dts-ma") ||
           strstr(s, "dtshd ma"))
    au = "DTS-HD MA";
  else if (strstr(s, "dts-hd") || strstr(s, "dts hd") || strstr(s, "dtshd"))
    au = "DTS-HD";
  else if (has_word(s, "dts"))
    au = "DTS";
  else if (has_word(s, "ddp") || strstr(s, "dd+") || strstr(s, "e-ac-3") || strstr(s, "e-ac3") || strstr(s, "eac3") ||
           strstr(s, "dolby digital plus"))
    au = "EAC3";
  else if (has_word(s, "dd") || strstr(s, "ac-3") || has_word(s, "ac3") || strstr(s, "dolby digital"))
    au = "AC3";
  else if (has_word(s, "aac") || strstr(s, "aac2"))
    au = "AAC";
  else if (has_word(s, "opus"))
    au = "Opus";
  else if (has_word(s, "flac"))
    au = "FLAC";
  else if (has_word(s, "mp3"))
    au = "MP3";
  char ch[8] = "";
  for (const char *p = s; *p; p++)
    if (p[0] >= '1' && p[0] <= '9' && (p[1] == '.' || p[1] == ' ') && (p[2] == '0' || p[2] == '1') &&
        !isdigit((unsigned char)p[3]) && (p == s || (!isdigit((unsigned char)p[-1]) && p[-1] != '.'))) {
      snprintf(ch, sizeof ch, "%c.%c", p[0], p[2]);
      break;
    }
  int atmos = strstr(s, "atmos") != NULL;
  if (*au && atmos)
    snprintf(out, cap, "%s Atmos%s%s", au, ch[0] ? " " : "", ch);
  else if (!*au && atmos)
    snprintf(out, cap, "Atmos");
  else if (*au)
    snprintf(out, cap, "%s%s%s", au, ch[0] ? " " : "", ch);
  else
    out[0] = 0;
}
static void fmt_time(double s, char *out, size_t cap) {
  int t = s < 0 ? 0 : (int)s, h = t / 3600, m = (t % 3600) / 60, x = t % 60;
  if (h)
    snprintf(out, cap, "%d:%02d:%02d", h, m, x);
  else
    snprintf(out, cap, "%d:%02d", m, x);
}
static const char *lang_name(const char *c) {
  const char *n = subs_lang_name(c);
  return n ? T(n) : "";
}
#define lang_match subs_lang_match
/* a track's language for the eyes: its name, else its code; "" where the file says that it has none or names none */
static const char *tag_lang(const char *c) {
  const char *n = lang_name(c);
  return *n ? n : subs_lang_none(c) ? "" : c;
}

/* ---- motion: the page's CSS transitions (duration, cubic-bezier, delay), retargeted from where they are ---- */
static const float C_EASE[4] = { .25f, .1f, .25f, 1 }, C_OUT[4] = { .2f, .8f, .2f, 1 },
                   C_SEEK[4] = { .23f, 1, .32f, 1 }, C_TRIN[4] = { .2f, .9f, .25f, 1 }, C_TROUT[4] = { .4f, 0, 1, 1 },
                   C_LGIN[4] = { .4f, 0, .2f, 1 }, C_INOUT[4] = { .42f, 0, .58f, 1 };
static float bez(const float *c, float x) {
  if (x <= 0)
    return 0;
  if (x >= 1)
    return 1;
  if (!c)
    return x;
  float t = x;
  for (int i = 0; i < 8; i++) {
    float u = 1 - t, b = 3 * u * u * t * c[0] + 3 * u * t * t * c[2] + t * t * t - x,
          d = 3 * u * u * c[0] + 6 * u * t * (c[2] - c[0]) + 3 * t * t * (1 - c[2]);
    if (fabsf(b) < 1e-4f || fabsf(d) < 1e-6f)
      break;
    t -= b / d;
    if (t < 0)
      t = 0;
    if (t > 1)
      t = 1;
  }
  float u = 1 - t;
  return 3 * u * u * t * c[1] + 3 * u * t * t * c[3] + t * t * t;
}
typedef struct {
  float from, to, v, t, dur;
  const float *c;
  int on;
} Mo;
static void mo_set(Mo *m, float v) {
  m->from = m->to = m->v = v;
  m->on = 0;
}
static void mo_to(Mo *m, float to, float dur, const float *c, float delay) {
  if (m->to == to && (m->on || m->v == to))
    return;
  m->from = m->v;
  m->to = to;
  dur *= ANIM_SPEED;
  delay *= ANIM_SPEED;
  m->t = -delay;
  m->dur = dur > 0 ? dur : 1e-4f;
  m->c = c;
  m->on = 1;
  if (dur <= 0 && delay <= 0) {
    m->v = to;
    m->on = 0;
  }
}
static void mo_tick(Mo *m, float dt) {
  if (!m->on)
    return;
  anim_moves++; /* (as a tween does: the frames keep their full rate) */
  m->t += dt;
  if (m->t < 0)
    return;
  float x = m->t / m->dur;
  if (x >= 1) {
    m->v = m->to;
    m->on = 0;
    return;
  }
  m->v = m->from + (m->to - m->from) * bez(m->c, x);
}
/* a keyframe entrance started at `at` (0 = none running): 0..1 */
static float kf(double at, float dur, const float *c, float delay) {
  if (!at)
    return 1;
  return bez(c, (float)((app_now() - at - delay * ANIM_SPEED) / (dur * ANIM_SPEED)));
}

/* ---- state ---- */
#define MAXBTN 11
#define MAXROW 64
#define MAXTABS 80
#define TRAY_EPS 50 /* episodes per tab in a season with more than MAXROW */
#define AUDIO_MAX AUDMAP_MAX
typedef struct {
  int k; /* 0 note 1 skel 2 ep 3 src 4 chip; ls: a subtitle row's list, 1 OpenSubtitles 2 the addons' */
  char lb[200], sub[120], ov[300], th[512], vl[48];
  int on, spin, tool;
  int i, ls;
  const cJSON *v;
  Stream *st;
  char u[SB_URL_MAX];
  float d, hh, ww, vw;
  int rows; /* the lines of a subtitle's name, or of a note */
  int below; /* a setting whose name and value do not fit side by side: the value is under the name */
  int keep; /* the bytes of a numbered name shown before its number (name_cut); -1: not cut that way, 0: not measured */
  uint32_t sw;
  unsigned mlg; /* the i18n_gen() hh, ww and vw were measured at (a language or a Text size since: measured again) */
} TItem; /* hh, ww, vw, below, keep: measured on first draw (items are made fresh, zeroed) */
static void ti_meas(TItem *it) {
  if (it->mlg != i18n_gen()) {
    it->mlg = i18n_gen();
    it->hh = it->ww = it->vw = 0;
    it->keep = 0;
  }
}
typedef struct {
  char title[64], vl[32];
  TItem *items;
  int n;
} TCol;
typedef struct {
  float x, y, w, h;
} PicRect;
static float fill_ease(double t);
typedef struct {
  int k; /* 0 none 1 intro 2 recap 3 outro 4 skip credits */
  int big, nbtn, idx, autoN;
  int ask; /* "Are you still watching?" instead of the countdown, until somebody is there */
  int waits; /* the credits card: more of the episode comes after the credits, so it does not count down */
  double t0, tick, adur; /* tick: the clock at the last frame of its countdown */
  struct {
    const char *id;
    char lb[48];
    double to;
    int main;
  } b[2];
} PPrompt;
static struct {
  int open, closing, live, failed, started;
  float partyRate;
  int downloadKey;
  char fileKey[24]; /* a file of My files (core/localfiles.h): no account, addon or service hears of it */
  int streamOn; /* a download that came after a stream: what follows it may be a stream again */
  double openedAt;
  char type[16], id[64], vid[80], name[256], logo[512], bg[512], poster[512], sname[600], saddon[96], url[SB_URL_MAX],
      alt[SB_URL_MAX];
  int altTried, p2pRetried;
  /* webOS, the TV's own player reading the link: viaApp the stream was loaded once through the app's own connection;
     nl the wait for a first picture; nlGaveUp the wait ended the stream */
  int viaApp, nlGaveUp;
  LoadWatch nl;
  LoadWatch altWait; /* the wait for a first picture while a second address (alt) is still to be tried */
  double lastPos;
  int isTrailer, isHls, liveCh;
  /* a live channel (live_tv): what can be watched of it now, the tries after a stop and when the next one is, the last
     place seen and when it last moved (some players give a channel none), how long it has played since; paused when it
     stopped: paused again once it is back; the programme on now; what the buttons were made for */
  AirWatch aw;
  int air; /* a live stream of another type than a channel: 1 it is one, -1 it is a recording, 0 not known (yet) */
  LiveWin lw;
  int lrN, lvMoved, lvPaused;
  double lrAt, lvT, lvAt, lvSteady;
  struct {
    char title[88];
    time_t start, stop;
    double at;
  } on;
  int zap, liveKey;
  int pvNoted; /* the "[seek] preview on/off" line of this play is written */
  int pvWarm; /* the index for the seek previews was asked for */
  double pvAt; /* since when the picture runs */
  double memLogAt;
  cJSON *meta;
  const cJSON *videos;
  int season, episode;
  char epTitle[256], year[8], genre[64];
  struct {
    int has;
    char vid[80], se[32], title[256], thumb[512], ov[600];
  } next;
  int sim;
  double startAt;
  int mode; /* 0 video 1 osd 2 tray 3 prompt */
  int row; /* 0 btns 1 bar */
  int bIdx;
  struct {
    const char *id;
    const char *icon;
    char lb[48];
    int big, nx;
    float x0, x, y, w, lw;
    Mo dx;
  } btns[MAXBTN];
  int nbtn, nL;
  /* the page's classes as motions: the title block, bar and buttons, the clock, the shades, the paused label, the
     spinner, the loading line, the seek pill, the knob, the prompt, the subtitles' lift */
  Mo in, artA, ttlA, ttlX, ttlY, barA, barY, btnA, btnY, topR, topY, dim, dimT, vig, pzA, bufA, lnA, skA, skS, knA, prA,
      prY, prB, subB, ccS, pgA, pgY;
  struct {
    ParGuide g;
    int age, certAge, guideIn, certIn, asked;
    unsigned sess;
    double at, askAt;
  } pg; /* the viewer notice: an age and what for, as the picture comes, gone in 5 s */
  Mo dlyA, dlyR;
  int dlyF;
  /* a phone's controls: the fade of all of them, of all but the bar (a finger on the bar), of the lock chip and of the
     menu; the lock, the menu, the chosen speed, how long the chip stays, a finger scrubbing */
  Mo phA, phS, phC, phM;
  int locked, menu, rateI, scrub;
  double chipUntil;
  double dlyAt; /* the delay card (mode 4): its showing, its focus ring's place, the focused button, when the value last
                   changed */
  double hideAt;
  int osd;
  /* the info chips: kept per place, each with its own entrance */
  struct {
    char t[100], old[100];
    const char *icon;
    int bold, sep;
    double at, xAt;
    float delay, oldW;
  } chip[8];
  int nchip; /* old, xAt, oldW: the words before a change, crossfading */
  double seekT, seekCommitAt, lastKeyAt, seekLast, seekOffset;
  int seekDir, rep, skm, skOn;
  char seekTxt[48];
  double seekTxtUntil;
  struct {
    double at;
    int down, longPress, active, pausedAtDown, play; /* play: the remote's own Play key (a tap plays, never pauses) */
  } playHold;
  Mo playHoldA;
  /* the focus pill under the buttons and its name */
  Mo focX, focY, focW, focH, focA, tipA;
  char tip[48];
  double tipAt, focFadeAt;
  int focSeen;
  int ldd, exitFade;
  char trName[128], p2pLine[160];
  Mo p2pA;

  /* prompts (shown: the one drawn, kept while it fades out) */ PPrompt prompt, shown;
  int dismissed[5];
  struct {
    int has;
    double s, e;
  } intro, recap, outro;
  PcScenes scenes; /* a mid- or post-credits scene a source names, for "Skip credits" */
  double creditsAt; /* when the credits start by a source (< 0: none says), not by an estimate */
  double sceneTo;   /* the scene "Skip credits" went to: not offered again (a seek may land a little before it, or the
                       player tell the old place for a moment) */
  int skipsAsked, skipsOk;
  /* the skip sources being asked (merged by rank when they have answered) */
  struct {
    unsigned tok;
    int pending, sent, nsrc, isEp, se, en, chapWait;
    double quickAt, endAt, d;
    struct {
      char url[440];
      int kind, tries, live;
      double retryAt;
    } job[3];
    struct {
      int rank;
      struct {
        int has;
        double s, e;
      } g[3];
      PcScenes sc;
    } src[4];
  } sk;
  int nextTried;
  int altPicking, altDelay; /* alternate audio (Tizen only; stays 0 elsewhere) */
  Stream previousEpisode;
  int ended;
  double endGoAt;
  double askEnd; /* the episode ended with "Are you still watching?" unanswered: when the player closes */
  double metaRetryAt;
  /* the paused screensaver, the file size, the picture size */
  StartBuf sb; /* held on the first picture until enough is ready (start_hold) */
  double sbHeld, sbSaid; /* since when; when the screen last said how much */
  int sbDone;
  StartBuf rb; /* held in the middle of the film, which ran dry (rebuf_tick) */
  int ownAhead; /* this link is read ahead by the app (core/dcache.c) */
  double rbHeld, rbSaid, rbDryAt, rbNextAt; /* since when; said; the picture stopped; not again before */
  double rbEndAt, rbReady; /* rbReady: seconds ready, the player's own part with them */
  long long rbFrom; /* where the player read when the hold began */
  int rbN, rbTold, rbStill; /* how many times of late; the message was shown; the picture stands still (css) */
  double liveT0, steadyAt; /* the first frame came / playing steadily since */
  int ssOn;
  double ssAt, ssCheckAt, lastAct;
  double size;
  char sizeTxt[24];
  unsigned sizeTok, sizeReq;
  int httpSt, sizeAns, canNext;
  double errAt;
  int heldOn; /* loaded again while paused: it is held once its picture is there */
  int cutOff; /* handled as an error: 1 its server went away twice at the same place, 2 it ended with nothing played */
  /* pictured: this source's picture has run at least once (a failure after it is not a stream that "didn't play");
     autoNextAt: an auto-picked stream that failed tries the next one by itself then */
  int pictured;
  double autoNextAt;
  int lastVw, lastVh;
  float layoutW, layoutH;
  PicRect picture; /* what shows of the picture, on the screen */
  PicRect whole; /* all of it: larger than the screen with Fill and Zoom */
  double aspRefreshAt;
  /* the pointer: the time bubble over the bar */ int hvOn, barDown;
  float hvP;
  Mo hvA;
  /* a desktop: the wheel's volume and its pill */ int volHm;
  double volUntil;
  Mo volA;
  int extTry, embKnown, embMayGrow, embWaitOver;
  double extRetryAt, embWaitAt;
  /* the stream as its addon gave it (headers, group, file facts); the subtitles addons installed for this video, the
     language chosen in their tab */
  Stream st;
  SubFindSource adxSources[SUBS_ADDONS_MAX];
  int nAdxSources;
  char subLang[24];
  int browseProvider; /* source order + 1, or zero to browse by language */
  unsigned ytTok;
  /* the addons' subtitles (the stream's own, then each subtitles addon's), apart from the built-in list in ext */
  SubEntry *adx;
  int nAdx, adxLoading, adxTry;
  int adxUsePreference, adxPreferredPending;
  double adxRetryAt;
  unsigned adxReq;
  /* tray */ struct {
    int kind; /* 0 none 1 eps 2 src 3 aud 4 subs 5 epsrc */
    char tabs[MAXTABS][48];
    int ntabs, tab, seasonList[MAXTABS], season; /* (season < 0: the playing episode's) */
    int fromList[MAXTABS], from; /* a long season has a tab for every TRAY_EPS episodes: the first one's */
    int zone; /* 0 row 1 tabs 2 cols */
    TItem row[MAXROW];
    int n, idx, onBtn;
    TCol cols[4];
    int ncols, c, r[4];
    char title[300], epvid[80];
    int backIdx, backTab;
    Mo open, openA;
    float ox, oy;
    Mo rowX, tabsX, colY[4], ringX, ringY, ringA, plY[4], plA[4];
    float ringW, ringH;
    int loading;
    int armed;
  } tray;
  /* the sources tray's lists: one per addon serving the video (in the user's order), each asked when first seen */
  struct {
    char vid[80];
    struct {
      StreamAddon addon;
      Stream *items;
      float *h;
      int n, st, open;
      unsigned tok;
      Mo fa, bh, ia;
      float bhT;
      int leaving, seen, touched;
    } g[ADDONS_MAX];
    int ng, on;
  } srcs; /* fa: how open its list is (alpha, slide), bh: its list's height as laid out now, ia: its rows fading in as
             they come */
  /* subs */ SubEntry *ext;
  int next_;
  int nExt, extLoading;
  char curSub[SB_URL_MAX + 8];
  struct {
    int list;
    char addon[64], lang[24];
  } pick;
  Cue *cues;
  int ncues;
  int subEnc; /* the code page the chosen external subtitle is read in when it is not UTF-8: a SUBS_CS_ value */
  double subDelay;
  VidTrack emb[EMB_MAX];
  unsigned long long embBad; /* those (by idx) whose lines could not be read: not chosen by itself again */
  int nEmb;
  int subAutoReady;
  enum { SUB_SEARCH, SUB_INTERIM, SUB_AUTO_PICKED, SUB_MANUAL } subMode;
  int forcedOn; /* the file's forced track the app put on for the sound playing, + 1 */
  unsigned subReq;
  unsigned trSubTok;
  int locDone;
  int curAud;
  int autoAudDone;
  int langLeft; /* BEST_LEFT_*: said once the film's tracks tell what language it is in */
  int langsSet; /* langPri, langFb, langFb2: the audio languages for this playback, fixed the first time asked */
  char langPri[4], langFb[4], langFb2[4];
  int subNeedWait; /* "Subtitles only if needed" waits for the file's tracks: auto_sub is asked again */
  int subNeedSaid; /* (its answer is in the log, once) */
  struct { /* the track choices remembered for this series (core/trackmem.h), read once per playback */
    int loaded, aOn, sOn, subDone, langDone, said; /* langDone: the remembered subtitle's language is given up too */
    TmPick a, s;
    double waitAt; /* an add-on's subtitle is waited for until then */
  } tm;
  int didResume;
  /* the place the load was asked to begin at until the platform confirms it (resume_verify); when the picture came */
  double loadAt, loadAtSeen, loadAtNext;
  int loadAtTries;
  struct {
    int warned;
    /* While converting, convOrd is the index among the original file's audio tracks. */
    int conv, convOrd, hevc, outCh;
    double convAt, convT0, okAt, deferUntil;
    int nativeOrd; /* file track to select after returning to the original container, plus one */
    double nativeUntil;
    int nOriginal;
    VidTrack original[AUDIO_MAX]; /* platform inventory when Matroska metadata is unavailable */
    int dv, copyA, dvTried, dvSeen; /* dv: the Dolby Vision profile sent through the local stream (7 or 5), else 0 */
    double dv7At; /* since when the original profile 7 picture has played (dv7_judge) */
    int dvOut; /* the profile the local stream signals (0 none) */
    double dvAt;
    int fellBack; /* the sound couldn't be converted: the original stream plays the TV's own way, no conversion again */
    int prevPick; /* the file track the TV was playing before one picked in Audio was converted, plus one */
    int pickAlt; /* after a fallback: a track the TV plays is to be chosen once its tracks are known */
    double pickAltAt;
    int indexed, played; /* the converted stream: in HLS segments (not one stream); its picture seen running */
    /* forced: Settings > Audio > DTS sound is Convert and this HEVC film converts although the TV once refused HEVC
       from the local stream (shorter waits; a picture that runs clears that "no"). noAlt: after a fallback no track
       the TV plays was found (1), the note that its sound can't play was shown (2). lateList: none was found before
       the TV listed its tracks: they are looked at again when it does */
    int forced, noAlt, lateList;
    StallWatch
        sw; /* the converted stream's stalls (core/stallwatch.h): given up for the original when it cannot keep up */
  } dts;
  int audioFileListed, audioNativeCount, audioFilePick;
  int assPlain; /* styled subtitles were too slow here: plain for the rest of this film */
  double lastSave;
  int marked;
  char aspect[8];
  const char *res;
  char infoKey[256];
  int pausedShown;
  int pausedIdle; /* paused and untouched for a while: the controls and the dim are gone, the film stays paused */
  double pausedAt;
  /* P2P streams: resolved by the engine first; the file's own subtitles and chapters from the stream itself */
  int isP2p, resolving;
  int awayHeld, startBack; /* paused by leaving before its picture came; found while the app was in the back */
  double posTick;
  int mkvTracksOk, chapWant;
  Nudge nudge;
  double nameAt;
  /* #81 (webOS): the native load that asked to begin at the saved place (armed: its generation, the place, when it went
     out). LG's player answers 702 "Resume error" for a Matroska file whose first SeekHead reaches the Cues only through
     a second one (mkvpropedit's in-place edits leave that), and it can't seek in one either. Such an error is held
     (holding, err its text) until the file reader says how the index is reached; for that layout the film goes, once,
     through the local converter as one stream from the place, picture and sound copied (on), each seek a reload */
  struct {
    int armed, holding, on, paused, release; /* release: the held error goes to the usual handling, whatever the
                                                state says now */
    unsigned gen, clkGen; /* clkGen: the #81 stream's load the no-picture wait was last started for */
    double target, t0;
    char err[160];
  } r81;
} P;
#if SB_AUDIO_DELAY
/* the sound earlier or later than the picture, in ms: a soundbar's or Bluetooth headphones' own delay, so it is this
   device's and stays for the next films */
#define AUD_DELAY_STEP 25
#define AUD_DELAY_MAX 2000
static int aud_delay(void) {
  int ms = atoi(store_get("audioDelay", "0"));
  return ms < -AUD_DELAY_MAX ? -AUD_DELAY_MAX : ms > AUD_DELAY_MAX ? AUD_DELAY_MAX : ms;
}
#endif
static int live_channel(void);
#if SB_MPV
static int named_as(const char *s, const char *const *ext) {
  for (; *ext; ext++)
    for (const char *p = s; (p = strcasestr(p, *ext)) != NULL; p++)
      if (!isalnum((unsigned char)p[strlen(*ext)]))
        return 1;
  return 0;
}
/* The film is in a file that says how long it is, by its name. One in a transport stream does not: when its connection
 * drops, the player cannot tell that from its end, and the episode would count as watched */
static int says_length(void) {
  static const char *const yes[] = { ".mkv", ".mp4", ".m4v", ".mov", ".avi", ".webm", NULL }, *const no[] = {
    ".ts", ".m2ts", ".mts", ".mpg", ".mpeg", NULL
  };
  char path[1024];
  snprintf(path, sizeof path, "%.*s", (int)strcspn(P.st.url, "?#"), P.st.url);
  const char *file = strrchr(path, '/');
  if (file && named_as(file, no))
    return 0;
  return (file && named_as(file, yes)) || named_as(P.st.filename, yes) || named_as(P.sname, yes);
}
#endif
/* the film's loads read ahead as Settings > Playback > Buffer ahead says (a desktop's player; #44); a trailer the
   standard way */
#if SB_AUDIO_DELAY
static void audio_langs(char *out, size_t cap);
#endif
static void pl_buffer(void) {
  video_buffer_ahead(P.isTrailer ? 0 : atoi(store_get("bufferAhead", "0")));
#if SB_MPV
  video_has_end(!P.isHls && !live_channel() && says_length() &&
                (!strcmp(P.type, "movie") || !strcmp(P.type, "series")));
#endif
#if SB_AUDIO_DELAY
  video_set_audio_delay(aud_delay());
  char langs[80];
  audio_langs(langs, sizeof langs);
  video_audio_langs(langs);
#endif
}
static void pl_load(const char *u) {
  pl_buffer();
  video_load(u);
}
static void pl_load_timed(const char *u, double d) {
  pl_buffer();
  video_load_timed(u, d);
}
/* a phone's gestures that outlive a touch event: what waits, is held or still shows (the touch code is with TP, near
   the end of the file; P starts over per film, this is dropped by player_touch_cancel()) */
static struct {
  unsigned tapAt; /* a tap on a side third that changes the controls waits out the double-tap window: when it lifted */
  int tapShow; /* ... and what it will do: 1 bring the controls in, 0 take them out */
  int arm, holdOn; /* a finger on the film that may turn into a hold or a swipe; the 2x hold in force */
  int swKind; /* this finger: 0 not decided, 1 brightness, 2 volume, -1 neither */
  int swOn, swFixed, swPct, swDirty, swSide, brSet;
  float swY0, swLv0;
  float menuOff, menuMax; /* the menu's list scrolled (dp units of the canvas) and how far it can go */
  double hudUntil;
  int pinch, pinchDone; /* two fingers down; the step made, nothing more until they lift */
  float pinchSpan0;
  int rpSide; /* the double-tap ripple: -1 left, 1 right */
  char rpTot[32], rpTime[16], toL1[32], toL2[128];
  double rpUntil, toUntil;
  Mo rpA, rpG, hudA, chipA, toA;
} GS;
static MkvSession *mkv; /* the subtitle reader of the stream playing (outside P: P starts over per source) */
static unsigned p2pTok;
static void close_player(int goNext, int goSim);
static void wetrakr_seeked(double to);
static void save_progress(int push);
static int r81_place_sure(void);
static void r81_retire(void);
static void conv_watch(void);
static void show_osd(int keepFocus);
static void ph_chip_show(void);
static void hide_osd(void);
#if SB_PIP_APP
static void pip_tick(void);
#endif
static void render_tray(int fresh);
static void tray_origin(void);
static int play_hold_key(int down, int play);
static void play_hold_tick(void);
static void speed_tick(void);
#if SB_WINDOWED
static int mini_key(int k);
static void mini_player_tick(float dt);
#endif
/* the seconds of film the player has ahead, -1 when it does not say (it then answers with the place itself) */
static double film_buffered(double t, double end) {
  return end > t + 0.05 ? end - t : video_state() == VID_BUFFERING ? 0 : -1;
}
static double now_(void) {
  return app_now();
}
/* SB_TOUCHLOG=1 (development): what a phone's fingers did to the film, and where a seek they asked for landed */
static int tlog(void) {
  static int v = -1;
  if (v < 0)
    v = getenv("SB_TOUCHLOG") != NULL;
  return v;
}
static double tlogCheckAt, tlogTarget;
/* where a looping motion (a spinner, the loading line) is in its turn: worked out in double precision, as a float clock
   steps visibly once the app has been running a while */
static float clock_ph(double period) {
  return (float)fmod(now_() / period, 1.0);
}
int player_open(void) {
  return P.open;
}
int player_leaving(void) {
  return P.open && P.closing;
}
/* what this frame has drawn along the top of the picture, for a notice to keep clear of */
static struct {
  float right, foot, a;
} topBy[4];
static int nTopBy;
static void top_by(float right, float foot, float a) {
  if (nTopBy < (int)(sizeof topBy / sizeof *topBy)) {
    topBy[nTopBy].right = right;
    topBy[nTopBy].foot = foot;
    topBy[nTopBy++].a = a;
  }
}
float player_notice_y(float x) {
  float y = 64;
  for (int i = 0; P.open && i < nTopBy; i++)
    if (topBy[i].right + 16 > x)
      y = fmaxf(y, 64 + (topBy[i].foot + 12 - 64) * topBy[i].a); /* (it moves as that one comes and goes) */
  return y;
}
int player_is(const char *id) {
  return P.open && !P.closing && !P.isTrailer && !strcmp(P.id, id);
}
static char status[400]; /* the loading screen's line */
int player_is_episode(const char *vid) {
  return P.open && !P.closing && !P.isTrailer && (!strcmp(P.vid, vid) || !strcmp(P.id, vid));
}
int player_away(void) {
  if (!P.open || P.closing)
    return 0;
  VidState s = video_state();
  if (P.sbHeld) { /* (held until enough is ready: it must not start by itself behind another app) */
    P.sbHeld = 0;
    P.sbDone = 1;
    status[0] = 0;
    return 0;
  }
  if (P.rbHeld > 0) { /* (the same: it stays paused until Play) */
    P.rbHeld = 0;
    status[0] = 0;
    video_pause();
    save_progress(1);
    return 1;
  }
  if (s == VID_PLAYING || s == VID_BUFFERING || s == VID_LOADING) {
    P.awayHeld = !P.live;
    video_pause();
    save_progress(1);
    return 1;
  }
  return 0;
}
/* the app in front again: a film that had not come up when it left goes on loading (the TV's player shows no picture
   while it is paused, and the loading screen has no Play). One that was up stays paused until Play. The waits for a
   first picture (the TV's player, the converter) count from here, not from before the app left */
void player_back(void) {
  lw_reset(&P.nl);
  lw_reset(&P.altWait);
  if (P.dts.conv)
    P.dts.convT0 = now_();
  if (P.awayHeld && P.open && !P.closing && !P.failed && !P.live)
    video_play();
  P.awayHeld = 0;
}
#if SB_BG_AUDIO
#if SB_PIP
static double dur(void);
#endif
/* the app gone to the back (the screen locked, Home, another app) with Settings > Playback > Play in the background
   on: a film that plays goes on as sound alone, its place saved now and every 10 s (player_away_save); 0 when it is
   off, nothing plays, or a trailer is up, and player_away pauses as before */
int player_away_sound(void) {
#if SB_PIP
  video_pip_closed(); /* (one closed with the app in front, long ago) */
  if (video_pip()) { /* the picture goes on too, in the system's window */
    save_progress(1);
    return 1;
  }
#endif
  if (!P.open || P.closing || P.isTrailer || strcmp(store_get("bgAudio", "false"), "true"))
    return 0;
  VidState s = video_state();
  if (s != VID_PLAYING && s != VID_BUFFERING)
    return 0;
#if SB_PIP
  if (!live_channel() && dur() > 0 && !pip_seekable())
    return 0; /* (its picture could not be taken up again where the sound had got to: see video_pip_tick) */
#endif
  save_progress(1);
  video_sound_only(1);
  return 1;
}
#endif
/* the app gone away with the film playing on (core/app.c): the place is saved when it leaves. Where the player does not
   tick then (Play in the background; a desktop window ticks on), it is saved every 10 s and the sleep timer pauses it
   here too */
static SleepTimer sleepT;
static StillThere stillT;
static double stillIn; /* the last thing done from elsewhere: another device, the media keys, the party */
static int sleepMissed; /* it went off while the film was paused */
void player_away_save(int leaving) {
  if (!P.open || P.closing)
    return;
  VidState s = video_state();
  if (!leaving && sleep_tick(&sleepT, now_()) == SLEEP_NOW) {
    P.prompt.autoN = P.prompt.ask = 0; /* (no next episode by itself on the return) */
    P.endGoAt = 0;
    if (s != VID_PAUSED) {
      video_pause();
      save_progress(1);
    } else
      sleepMissed = 1;
    return;
  }
  if (leaving ? (s == VID_PLAYING || s == VID_BUFFERING || s == VID_PAUSED)
              : (s == VID_PLAYING && now_() - P.lastSave >= 10))
    save_progress(leaving);
}
int player_sleep(void) {
  VidState s = video_state();
  if (!P.open || P.closing || !P.live || (s != VID_PLAYING && s != VID_BUFFERING))
    return 0;
  video_pause();
  save_progress(1);
  return 1;
}
int player_art_full(void) {
  return P.open && P.artA.v > 0.98f;
} /* the loading art covers the screen */
float player_cover(void) {
  return P.open ? P.in.v : 0;
}
/* the page under the player: while it covers it only partly, and while a logo flies between them over the art
   (the page's copy is the one that flies back) */
int player_page_under(void) {
  return P.open && (P.in.v < 0.999f || (sx_flying() && !P.live));
}
int player_live(void) {
  return P.open && P.live && !P.closing && P.artA.v < 0.02f;
}
static int paused(void) {
  return video_state() == VID_PAUSED;
}
int player_paused(void) {
  return P.open && !P.closing && P.live && paused() && !(P.rbHeld > 0);
} /* (the app's screensaver may come over a paused film) */
static int live_tv(void);
static float speed_chosen(void);
/* the length: a live channel's is that of the part one can move in, up to live, 0 when there is none */
static double dur(void) {
  if (live_tv())
    return P.lw.on ? livewin_edge(&P.lw) - P.lw.lo : 0;
  return video_duration();
}
/* the place the bar begins at (a live channel's moves on with it) */
static double dur_from(void) {
  return live_tv() && P.lw.on ? P.lw.lo : 0;
}

/* ---- the art screen: the title's logo breathing over its cover, a loading line, a status ---- */
/* a line of status words: it fades and slides a few px as it comes and goes, and crossfades when its words change */
typedef struct {
  char cur[400], old[400];
  double at;
} XLine;
static XLine stX[3];
/* a light line on the loading screen, sparingly: at most one per loading, only once the real status has stayed the
   same for 4 s; it shows for 3.5 s and fades back to the status; never once the picture runs, never on a failure */
static const char *const WAIT_LINES[] = { "Warming up the pixels\xe2\x80\xa6",
                                          "Asking the internet nicely\xe2\x80\xa6",
                                          "Popcorn status: ready. Stream status: almost.",
                                          "Untangling the cables\xe2\x80\xa6",
                                          "Convincing the bits to line up\xe2\x80\xa6",
                                          "Finding the remote. Oh, you have it.",
                                          "Rewinding the tape\xe2\x80\xa6 just kidding",
                                          "Dimming the lights\xe2\x80\xa6",
                                          "Good things come to those who buffer",
                                          "Polishing the frames\xe2\x80\xa6",
                                          "Telling the actors to get ready\xe2\x80\xa6",
                                          "Silencing phones in the theatre\xe2\x80\xa6",
                                          "Loading the plot twist\xe2\x80\xa6",
                                          "Almost there. Probably.",
                                          "Feeding the hamsters that run the servers\xe2\x80\xa6",
                                          "Adjusting the volume knob for drama\xe2\x80\xa6",
                                          "Rolling the opening credits\xe2\x80\xa6",
                                          "This is the part where you grab a snack" };
#define NWAIT ((int)(sizeof WAIT_LINES / sizeof *WAIT_LINES))
static unsigned loadGen; /* bumps with each new stream (prepare) */
static int same_but_digits(const char *a, const char *b) { /* "Finding peers… 4s" and "… 5s": the same message */
  while (*a || *b) {
    while (*a >= '0' && *a <= '9')
      a++;
    while (*b >= '0' && *b <= '9')
      b++;
    if (*a != *b)
      return 0;
    if (*a) {
      a++;
      b++;
    }
  }
  return 1;
}
static double clipAt; /* when a file a clip stood in for is asked for again (clip_again); 0: not waited for */
static const char *loading_line(const char *st) {
  static unsigned seen;
  static int used;
  static double since, showAt;
  static char last[400];
  static const char *pick;
  double now = app_now();
  if (seen != loadGen) {
    seen = loadGen;
    used = 0;
    showAt = 0;
    since = now;
    last[0] = 0;
  }
  if (P.live || P.failed || live_tv() || clipAt > 0 || P.sbHeld)
    return st;
  if (!same_but_digits(st, last)) {
    snprintf(last, sizeof last, "%s", st);
    since = now;
  }
  if (showAt) {
    if (now - showAt < 3.5)
      return pick;
    showAt = 0;
    since = now;
    return st;
  }
  if (!used && now - since > 4) {
    used = 1;
    showAt = now;
    pick = T(WAIT_LINES[(unsigned)(now * 1000) % NWAIT]);
    return pick;
  }
  return st;
}
static void xline_draw(XLine *x, const char *t, float tx, float y, int px, uint32_t col, float maxW, int al) {
  if (strcmp(t, x->cur)) {
    if (same_but_digits(t, x->cur) && x->cur[0])
      snprintf(x->cur, sizeof x->cur, "%s", t); /* a counter ticking: in place, no fade */
    else {
      snprintf(x->old, sizeof x->old, "%s", x->cur);
      snprintf(x->cur, sizeof x->cur, "%s", t);
      x->at = app_now();
    }
  }
  float k = clampf((float)((app_now() - x->at) / 0.26), 0, 1);
  k = 1 - (1 - k) * (1 - k) * (1 - k);
  if (k < 1 && x->old[0]) {
    gfx_opacity_push(1 - k);
    text_draw(x->old, tx, y - 6 * k, px, 600, col, 0, maxW, al);
    gfx_opacity_pop();
  }
  if (x->cur[0]) {
    if (k < 1)
      gfx_opacity_push(k);
    text_draw(x->cur, tx, y + 6 * (1 - k), px, 600, col, 0, maxW, al);
    if (k < 1)
      gfx_opacity_pop();
  }
}
static void set_status(const char *t) {
  snprintf(status, sizeof status, "%s", t ? t : "");
}
/* a stream the app chose (the best one, the next episode's, Resume's remembered one) rather than one picked from a
   list: when it fails before its picture ever ran, the next best is tried by itself, a few times at most */
#define AUTO_TRIES 5
static int autoPick, autoTries, autoFromStart; /* autoFromStart: "Watch from the beginning", kept by the retries */
static int fromMemory; /* the stream is the one Resume remembers, not a choice made now */
static int one_source(void) { /* a playlist's channel, or a file of My files: there is no other to try or to choose */
  return iptv_is_id(P.id) || P.fileKey[0];
}
/* what the last failure said, and what the source before this search ended with: when no other is left, that is the
   reason, not "No stream suits this TV" */
static char failSaid[300], failedWhy[300];
static unsigned failedSess;
static int had_played(void);
static void fail(const char *t) {
  if (t != failSaid)
    snprintf(failSaid, sizeof failSaid, "%s", t);
  fprintf(stderr, "[player] %s | %s %s %s\n", t, P.type, P.id, P.vid);
  P.failed = 1;
  video_unload();
  P.live = 0;
  P.canNext = P.st.url[0] && strcmp(P.type, "other") && !P.isTrailer && !one_source() && !P.downloadKey;
  if (P.canNext && sb_live_play(P.type, P.id, P.vid))
    best_pass(P.vid, &P.st); /* (a channel off the air: left out until it is picked again) */
  else if (P.canNext && had_played())
    best_skip_link(&P.st); /* OK asks for a fresh link to the same file first */
  else if (P.canNext)
    best_skip(&P.st); /* OK picks the best of the others */
  int autoGo = P.canNext && autoPick && !P.pictured && autoTries < AUTO_TRIES;
  if (P.isTrailer && !P.pictured && !net_link_down())
    autoGo = trailer_refused(P.url) && detail_trailer_more(P.id); /* (the title's next one, by itself) */
  P.autoNextAt = autoGo ? now_() + 1.5 : 0;
  if (autoGo && !P.isTrailer)
    fprintf(stderr, "[player] auto-picked stream failed: the next one by itself (%d of %d)\n", autoTries + 1,
            AUTO_TRIES);
  char s[400];
  if (form_touch()) /* a phone has buttons for these (ps_draw): the line says only what happened */
    snprintf(s, sizeof s, "%s", autoGo ? T("Trying the next stream…") : t);
  else
    snprintf(s, sizeof s, "%s  ·  %s", t,
             autoGo                        ? T("Trying the next stream…  ·  Back: close")
             : P.canNext                   ? T("OK: try the next stream  ·  Back: close")
             : P.st.url[0] && one_source() ? T("OK: try again  ·  Back: close")
                                           : T("Press Back to close"));
  set_status(s);
}
/* why a stream did not play, in words: what its server answered, the P2P stream's peers, then the TV's own codes
   ("202 Media Not Found; 203 AV Type Not Founded") read with what the stream's text says it is */
static int tv_code(const char *tv, int lo, int hi) {
  for (const char *p = tv; p && *p; p = strstr(p, "; "), p = p ? p + 2 : NULL) {
    int k = atoi(p);
    if (k >= lo && k <= hi)
      return 1;
  }
  return 0;
}
static const char *fail_reason(void) {
  const char *tv = video_error();
  char lab[1100];
  snprintf(lab, sizeof lab, "%s %s", P.sname, P.st.filename);
  for (char *c = lab; *c; c++)
    *c = (char)tolower((unsigned char)*c);
  const TvCaps *c = best_caps();
  int http = !P.isP2p && !strncmp(P.url, "http", 4) && P.sizeTok;
  if (P.fileKey[0] && (P.cutOff == 1 || (http && P.httpSt >= 400)))
    return T("The file can no longer be read. Is the drive still plugged in?");
  fprintf(stderr, "[player] why: tv \"%s\", %s %d, peers \"%s\"\n", log_player_message(tv),
          P.isP2p ? "P2P" : "http", P.httpSt, P.p2pLine);
  if (http && P.httpSt == 0)
    return T("The stream’s server didn’t answer");
  if (live_tv() && P.httpSt != 429) {
    if (http && (P.httpSt == 401 || P.httpSt == 403))
      return T("The channel’s server refused it");
    if ((http && P.httpSt >= 400) || !tv[0])
      return T("This channel isn’t available right now");
  }
  if (http && (P.httpSt == 401 || P.httpSt == 403))
    return T("The stream’s server refused it: check your debrid account");
  if (http && (P.httpSt == 404 || P.httpSt == 410))
    return T("The stream’s server can’t find this file");
  if (http && P.httpSt == 429)
    return T("The stream’s server is busy: try again in a moment");
  if (http && P.httpSt >= 500)
    return T("The stream’s server has a problem");
  if (http && P.httpSt >= 400)
    return T("The stream’s server didn’t send the video");
  if (P.isP2p && (!P.p2pLine[0] || atoi(P.p2pLine) < 2))
    return T("Not enough peers yet");
  if (P.cutOff == 1 || strstr(tv, "Network") || tv_code(tv, 300, 399))
    return T("The connection to the stream dropped");
  int hevc = has_word(lab, "x265") || has_word(lab, "h265") || strstr(lab, "h.265") || strstr(lab, "h 265") ||
             has_word(lab, "hevc"),
      ten = strstr(lab, "10bit") || strstr(lab, "10 bit") || strstr(lab, "10-bit") || has_word(lab, "hdr") ||
            has_word(lab, "hdr10");
  char hdr[64];
  best_hdr_of(P.sname, hdr, sizeof hdr);
  const char *res = best_res_of(P.sname);
  if (c && has_word(lab, "av1") && !c->av1)
    return T(form_touch() ? "This device can’t play AV1 video" : "This TV can’t play AV1 video");
  if (c && hevc && ten && !c->hdr)
    return T(form_touch() ? "This device can’t play HEVC 10-bit video" : "This TV can’t play HEVC 10-bit video");
  if (c && strstr(hdr, "DV") && !strstr(hdr, "HDR") && !c->dv)
    return T(form_touch() ? "This device can’t play Dolby Vision video" : "This TV can’t play Dolby Vision video");
  if (c && res && !strcmp(res, "4K") && c->maxRes && c->maxRes < 2160)
    return T(form_touch() ? "This device can’t play 4K video" : "This TV can’t play 4K video");
  int hdrS = has_word(lab, "hdr") || has_word(lab, "hdr10") || strstr(lab, "hdr10+") || has_word(lab, "hlg");
  if (c && hdrS && !c->hdr)
    return T(form_touch() ? "This device can’t show HDR video" : "This TV can’t show HDR video");
  if (video_audio_unsupported() ||
      (c && ((strstr(lab, "truehd") && !c->truehd) ||
             ((has_word(lab, "dts") || strstr(lab, "dts-hd") || strstr(lab, "dts-x")) && !c->dts))))
    if (tv_code(tv, 200, 200) || tv_code(tv, 203, 203) || video_audio_unsupported())
      return T(form_touch() ? "This device can’t play this video’s sound (DTS or TrueHD)"
                            : "This TV can’t play this video’s sound (DTS or TrueHD)");
  int refused = tv_code(tv, 201, 201) || tv_code(tv, 203, 203) || strstr(tv, "Codec"); /* (the picture's format) */
  if (refused && !strcmp(res, "8K")) /* (only then: whether the panel is an 8K one is not known) */
    return FORM_SAYS(T("This TV can’t play 8K video"), T("This device can’t play 8K video"),
                     T("This device can’t play 8K video"));
  if (refused)
    return FORM_SAYS(T("The video format isn’t supported by this TV"),
                     T("The video format isn’t supported by this computer"),
                     T("The video format isn’t supported by this device"));
  if (tv_code(tv, 202, 202) || P.nlGaveUp)
    return T(form_touch() ? "The device couldn’t open the video" : "The TV couldn’t open the video");
  return live_tv() ? T("This channel isn’t available right now") : T("Playback error");
}
/* a live channel playing: a "tv" one, or a "channel" played as itself (not one of a YouTube-like channel's videos) */
static int live_channel(void) {
  return P.air > 0 || sb_live_play(P.type, P.id, P.vid);
}
/* A stream that may be a broadcast although its type does not say so. Until that is known nothing is kept of it: its
   "end" is only as far as the broadcast has come, and a minute of a match would count as all of it seen. An episode is
   none, also while its server still converts it */
static int episodic(void);
static int air_open(void) {
  return P.isHls && !P.air && !P.isTrailer && !P.downloadKey && strcmp(P.type, "movie") && strcmp(P.type, "series") &&
         !episodic() && !sb_live_play(P.type, P.id, P.vid);
}
#if SB_APPLE_MEM_WARNING
void player_rest(int on) { /* (a live channel is not held: it is found again on the return) */
  if (!on)
    video_rest(0);
  else if (P.open && !P.closing && P.live && !P.isTrailer && !live_channel() && dur() > 0 && paused())
    video_rest(1);
}
#endif
/* ... and a broadcast, with no end to come to: not a film or a recording listed among the channels */
static int live_tv(void) {
  return live_channel() && !P.lw.file && !live_url_is_file(P.url);
}
static int speed_ok(void) { /* a speed can be chosen (a broadcast has only its own) */
  return video_rate_supported() && !live_tv();
}
/* a channel at live: there is nothing further on */
static int at_live(void) {
  return P.seekT < 0 && P.lw.on && P.lw.behind <= 0 && live_tv();
}
/* the viewer has moved in it (a seek) */
static void live_moved(void) {
  livewin_moved(&P.lw);
}
/* seconds behind live, as the bar and the title say it */
static void live_ago(double s, char *out, size_t cap) {
  char t[16];
  fmt_time(s > 0 ? s : 0, t, sizeof t);
  snprintf(out, cap, "-%s", t);
}
/* a channel with nothing to move in and no programme known has no bar */
static int bar_shown(void) {
  return !live_tv() || P.lw.on || P.on.stop > P.on.start;
}
/* A live channel's bar and the words at its ends: how far behind live and LIVE when there is a part to move in, else
   the programme on now between its times. The share of the bar that is filled. */
static float live_line(double t, char *l, size_t lcap, char *r, size_t rcap) {
  l[0] = r[0] = 0;
  if (P.lw.on) {
    double len = dur(), p = len > 0 ? (t - P.lw.lo) / len : 1, ago = P.lw.lo + len - t;
    if (P.seekT >= 0 || P.lw.behind > 0)
      live_ago(ago, l, lcap);
    snprintf(r, rcap, "%s", T("LIVE"));
    return clampf((float)p, 0, 1);
  }
  if (P.on.stop <= P.on.start)
    return 0;
  struct tm tm;
  if (localtime_r(&P.on.start, &tm))
    clock_hm(l, lcap, tm.tm_hour, tm.tm_min);
  if (localtime_r(&P.on.stop, &tm))
    clock_hm(r, rcap, tm.tm_hour, tm.tm_min);
  return clampf((float)((time(NULL) - P.lw.behind - P.on.start) / (double)(P.on.stop - P.on.start)), 0, 1);
}

#if SB_WEBOS
static void pl_load_resume(const char *u);
/* The TV's player reads a stream's link itself, with the TV's own connection, clock and certificates. Some links it
   never opens (no error and no picture, the loading ring turns for ever) or refuses at once, where the app's own
   connection reads them: the subtitle reader and the converter already do. Once per stream, before any picture, the
   same moment is loaded through the app's local address, as Tizen does. The TV's codes 200, 201 and 203 say it read the
   link and not the format: another connection does not change that. */
/* a link the TV's player reads itself: not P2P, and not already the app's local address (a stream with its own headers) */
static int native_remote_source(void) {
  return !P.isP2p && !strncmp(P.url, "http", 4) && !strstr(P.url, "://127.0.0.1:");
}
/* Settings > Playback > Open streams with the app's connection: every such link is loaded through the app's local
   address from the start, with no wait for the TV's player to give up on it first. Not live channels, trailers or HLS */
static int own_connection_first(const char *url) {
  return !strcmp(store_get("ownConnectionFirst", "false"), "true") && !strncmp(url, "http", 4) &&
         !strstr(url, "://127.0.0.1:") && !strstr(url, ".m3u8") && strcmp(P.type, "other") && !live_channel();
}
static int own_connection_retry(const char *why) {
  if (P.viaApp || P.pictured || P.isTrailer || P.isHls || P.dts.conv || P.r81.on || !native_remote_source() ||
      tv_code(why, 200, 201) || tv_code(why, 203, 203))
    return 0;
  char u[SB_URL_MAX];
  if (!hproxy_url(P.url, NULL, NULL, u, sizeof u) || !strstr(u, "://127.0.0.1:"))
    return 0;
  P.viaApp = 1;
  fprintf(stderr, "[player] the TV's player did not open the link (%s): once more through the app's own connection\n",
          why && *why ? log_player_message(why) : "no answer");
  /* the place asked and not yet reached, else the last one reached: loaded there the resume's way, so the saved place
     stays guarded (save_progress) until resume_verify sees the TV there */
  double at = P.loadAt > 0 ? P.loadAt : P.lastPos;
  P.loadAt = 0;
  lw_reset(&P.nl);
  if (at > 0) {
    P.startAt = at;
    P.didResume = 0;
    P.live = 0;
    P.liveT0 = 0;
    pl_load_resume(u);
  } else
    pl_load(u);
  return 1;
}
/* A load the TV's player never answers (core/loadwatch.h; its second address was tried before, alt_wait): no picture,
   and nothing more buffered for a while. 1 when the wait is over and the stream is given up */
static int native_load_watch(VidState vs) {
  /* (a resume load still watched for #81's 702 is watched here too: r81_tick returns before this while it holds one) */
  if (P.failed || !P.started || P.pictured || !native_remote_source() || P.dts.conv || P.dts.deferUntil ||
      P.dts.nativeOrd || P.r81.on || (P.isHls && !P.isTrailer && !P.altTried) || P.resolving || paused() ||
      video_pause_intent() || video_live() || (vs != VID_LOADING && vs != VID_BUFFERING && vs != VID_PLAYING)) {
    /* (VID_PLAYING without a picture: the TV's "bufferingEnd" before its first "playing") */
    lw_reset(&P.nl);
    return 0;
  }
  double t = now_(), b = video_buffered_end();
  if (!lw_tick(&P.nl, t, video_load_generation(), b, 0))
    return 0;
  char why[80];
  snprintf(why, sizeof why, "no picture after %.0f s", t - P.nl.t0);
  fprintf(stderr, "[player] the TV's player has shown no picture for %.0f s (%.0f s buffered): %s\n", t - P.nl.t0,
          b > 0 ? b : 0, vs == VID_LOADING ? "still loading" : "buffering");
  if (own_connection_retry(why))
    return 0;
  P.nlGaveUp = 1;
  return 1;
}
#else
static inline int own_connection_retry(const char *why) {
  (void)why;
  return 0;
}
#endif

/* ---- library / progress ---- */
/* episodes: a series, or any title whose metadata lists videos and where a video (not the title itself) plays (anime
   and channel addons give their own types: "anime", "tv"...; their ids may be "kitsu:123:5", with no season) */
static int episodic(void) {
  if (!strcmp(P.type, "series"))
    return 1;
  if (!strcmp(P.type, "movie") || !strcmp(P.type, "other") || !P.vid[0] || !strcmp(P.vid, P.id))
    return 0;
  if (P.downloadKey) /* (its details may be out of reach) */
    return 1;
  const cJSON *v = P.meta ? js_arr(P.meta, "videos") : NULL;
  return v && cJSON_GetArraySize(v) > 1;
}
/* the season and episode in the id of what plays (an anime id has no season) */
static void vid_numbers(void) {
  long se, ep;
  int kind = epid_read(P.vid, &se, &ep);
  if (!kind)
    return;
  P.season = kind == EPID_ANIME ? -1 : (int)se;
  P.episode = (int)ep;
}
static Item lib_item(void) {
  Item it;
  memset(&it, 0, sizeof it);
  snprintf(it.id, sizeof it.id, "%s", P.id);
  snprintf(it.type, sizeof it.type, "%s", P.type);
  snprintf(it.name, sizeof it.name, "%s", P.name);
  snprintf(it.poster, sizeof it.poster, "%s", P.poster);
  snprintf(it.background, sizeof it.background, "%s", P.bg);
  snprintf(it.logo, sizeof it.logo, "%s", P.logo);
  return it;
}
/* A remembered debrid link that has gone stale often plays a notice clip ("link expired", 20 s to 2 minutes) instead of
 * the title, and so does many a dead web link. A link the addon reports as debrid (behaviorHints.cached) or any other
 * file from the web (not P2P, not HLS, whose length can still grow) of a film or a series is taken for such a clip by
 * the rule in core/noticeclip.h, from the film's or the episode's own runtime (an episode with none of its own is not
 * given the series'), the length kept from an earlier play of it, and the size the addon told of
 * (behaviorHints.videoSize): most lists give an episode no runtime. With none of them the length played is believed. A
 * clip is never saved as progress or as "watched", and it does not start the next episode. */
static int runtime_of(const cJSON *o) {
  const cJSON *rt = o ? cJSON_GetObjectItemCaseSensitive(o, "runtime") : NULL;
  char b[64] = "";
  if (cJSON_IsString(rt) && rt->valuestring)
    snprintf(b, sizeof b, "%s", rt->valuestring);
  else if (cJSON_IsNumber(rt) && rt->valuedouble > 0 && rt->valuedouble < 100000)
    snprintf(b, sizeof b, "%d min", (int)rt->valuedouble);
  return sb_runtime_min(b);
}
static int meta_runtime_min(void) {
  if (!P.meta)
    return 0;
  if (!episodic())
    return runtime_of(P.meta);
  const cJSON *v = P.vid[0] ? js_arr(P.meta, "videos") : NULL, *e;
  cJSON_ArrayForEach(e, v)
    if (!strcmp(js_str(e, "id", ""), P.vid))
      return runtime_of(e);
  return 0;
} /* (0: the runtime is not known; an episode with none of its own is not given the series') */
static int debrid_link(void) {
  return !P.st.p2p && P.st.debridVerified && !strncmp(P.st.url, "http", 4);
}
static int debrid_cache_link(void) {
  /* Prefer the addon's explicit behaviorHints.cached flag and Origin's existing cached/pending labels. Some
     TorBox/debrid addons omit that hint, so their addon identifier is also accepted; never infer it from a URL or
     title, which could accidentally enable caching for an unrelated direct stream. */
  int provider = strcasestr(P.st.addon, "debrid") || strcasestr(P.st.addon, "torbox");
  return !P.st.p2p && (P.st.debridVerified || P.st.cache != STREAM_CACHE_UNKNOWN || provider) &&
         !strncmp(P.st.url, "http", 4);
}
/* how the stream about to play is read ahead: on the USB drive as its Debrid cache is set, else in memory only when
   that is switched on, else not; and what names it there. The name outlives the link (a remembered one is asked for
   again after a few hours); with nothing but the link to go by, the proxy takes that, preferring a cache miss to
   another encode of the same title. size: what the film should weigh; when the addon does not say, enough
   to tell a notice clip in its place, which would else be kept as the film */
#define CACHE_SIZE_UNKNOWN 100e6
static int debrid_cache_mode(const Stream *s, char *identity, size_t cap, double *size) {
  UsbDrive d;
  if (!debrid_cache_link())
    return HPROXY_CACHE_OFF;
  char key[128];
  snprintf(key, sizeof key, "debridCache_%s", usb_drive(&d) ? d.id : "");
  const char *mode = store_get(key, "off");
  int m = !strcmp(mode, "temporary")    ? HPROXY_CACHE_TEMPORARY
          : !strcmp(mode, "persistent") ? HPROXY_CACHE_PERSISTENT
          : !strcmp(store_get("debridAhead", "false"), "true") || atoi(store_get("startBuffer", "0")) > 0
              ? HPROXY_CACHE_MEMORY
              : HPROXY_CACHE_OFF;
  char file[360];
  *size = s->size;
  if (m && sb_stream_file_id(s, file, sizeof file)) {
    snprintf(identity, cap, "%.60s|%.76s|%.90s|%.280s", P.id, P.vid, s->addon, file);
    if (!(*size > 0))
      *size = CACHE_SIZE_UNKNOWN;
  }
  return m;
}
/* seconds of film read ahead of the player (core/dcache.h), beside what the TV's own player holds; -1: it is not */
static double ahead_sec(void) {
  DcState s;
  double d = dur();
  if (P.isP2p || P.isTrailer || !(d > 0) || !dc_state(&s) || s.total <= 0)
    return -1;
  return (double)s.ahead / ((double)s.total / d);
}
/* Settings > Playback > Load before playing. Behind the loading screen, at the place it starts from: the film is held
   on its first picture until that much is ready (core/startbuf.h), which the screen counts. OK starts it at once. 1:
   held. Once for each play, not after a skip or a reload */
static void set_status(const char *t);
static void start_hold_end(void) {
  P.sbDone = 1;
  if (!P.sbHeld)
    return;
  P.sbHeld = 0;
  fprintf(stderr, "[ahead] started with %.0f s ready, after %.1f s\n", ahead_sec(), now_() - P.sb.since);
  set_status("");
  P.steadyAt = 0;
  P.liveT0 = now_();
  if (paused())
    video_play();
}
static int hold_ok(void) {
  return !(P.isTrailer || P.isP2p || P.isHls || P.r81.on || live_tv() || partyapp_active() || !debrid_cache_link());
}
static void say_held(double *said, double ahead, double want) {
  double now = now_();
  if (now - *said < 0.5)
    return;
  char a[16], b[16];
  *said = now;
  snprintf(a, sizeof a, "%.0f", fmin(want, fmax(0, floor(ahead))));
  snprintf(b, sizeof b, "%.0f", want);
  set_status(T2("Loading ahead: {n} of {all} s. OK starts now", "n", a, "all", b));
}
static int start_hold(void) {
  if (P.sbDone)
    return 0;
  int want = atoi(store_get("startBuffer", "0"));
  if (want <= 0 || !hold_ok()) {
    P.sbDone = 1;
    return 0;
  }
  if (!P.didResume || video_settling() || !(dur() > 0))
    return P.sbHeld; /* (its place first) */
  DcState s;
  dc_playing();
  double ahead = ahead_sec(), now = now_();
  if (!startbuf_wait(&P.sb, now, want, ahead, dc_state(&s) && s.full) ||
      (P.sbHeld && now - P.sbHeld > 2 && !paused())) { /* (something else started it) */
    start_hold_end();
    return 0;
  }
  if (!P.sbHeld) {
    P.sbHeld = now;
    video_pause();
  }
  say_held(&P.sbSaid, ahead, want);
  return 1;
}
/* A Debrid film that is read ahead and ran dry in the middle, as it comes in slower than it plays: held, with the ring
   and the count under it, until enough is ready to go on for a while (rebuf_want). Not the viewer's pause: no controls,
   and nothing is told to an account. play 0: the viewer paused it, it stays so */
static void rebuf_end(int play) {
  if (!(P.rbHeld > 0))
    return;
  fprintf(stderr, "[ahead] held %.1f s after running dry: %.0f s ready\n", now_() - P.rbHeld, P.rbReady);
  P.rbHeld = 0;
  P.rbDryAt = 0;
  P.rbEndAt = now_();
  P.rbNextAt = P.rbEndAt + 5;
  set_status("");
  if (play && video_state() != VID_PLAYING)
    video_play();
}
static void rebuf_skip(void) { /* the viewer goes on with what there is: not held again at once */
  rebuf_end(1);
  P.rbNextAt = now_() + 60;
}
static void rebuf_tick(VidState vs) {
  if (!P.live || P.failed) { /* (another load: from nothing) */
    P.rbHeld = P.rbDryAt = P.rbNextAt = P.rbEndAt = 0;
    P.rbN = 0;
    return;
  }
  double now = now_();
  int seek = video_settling() || P.seekT >= 0, dry = !seek && (vs == VID_BUFFERING || P.rbStill);
  if (seek)
    P.rbNextAt = fmax(P.rbNextAt, now + 5); /* (what comes right after a seek plays first) */
  if (!(P.rbHeld > 0)) {
    if (!dry)
      P.rbDryAt = 0;
    else if (!(P.rbDryAt > 0))
      P.rbDryAt = now;
    if (!dry || now - P.rbDryAt < 0.5 || now < P.rbNextAt || !hold_ok())
      return;
  }
  DcState d = { 0 };
  double ahead = ahead_sec(), film = 0, in = 0;
  int full = 0;
  if (ahead >= 0 && dc_state(&d) && dur() > 0) {
    /* the player goes on reading while it is held, into its own buffer, which had run dry: that is ready as well (its
       first 20 s: a place far away is another part of the file) */
    if (P.rbHeld > 0 && d.total > 0)
      ahead += fmin(20, fmax(0, (double)(d.play - P.rbFrom) * dur() / (double)d.total));
    film = d.total * 8 / 1e6 / dur();
    in = d.mbps;
    full = d.full;
  }
  if (!(P.rbHeld > 0)) {
    if (P.rbN && now - P.rbEndAt > 600)
      P.rbN = 0;
    double want = rebuf_want(ahead, in, film, P.rbN);
    if (!(want > 0))
      return;
    fprintf(stderr, "[ahead] ran dry (in at %.0f Mb/s, the film has %.0f): held until %.0f s are ready\n", in, film,
            want);
    if (in > 0 && in < film && !P.rbTold) {
      P.rbTold = 1;
      toast(T("The film comes in slower than it plays. A long pause helps, or another source"), 6000, NULL);
    }
    P.rbHeld = now;
    P.rbFrom = d.play;
    ahead = 0;
    P.rbN++;
    P.rbSaid = 0;
    memset(&P.rb, 0, sizeof P.rb);
    P.rb.stuck = REBUF_STUCK;
    video_pause();
  }
  P.rbReady = ahead;
  double want = rebuf_want(0, in, film > 0 ? film : 1, P.rbN - 1);
  if (seek || vs == VID_ENDED || vs == VID_ERROR)
    rebuf_end(vs == VID_PAUSED || vs == VID_BUFFERING);
  else if (!startbuf_wait(&P.rb, now, want, ahead, full) || (now - P.rbHeld > 2 && vs == VID_PLAYING))
    rebuf_end(1); /* (or something else started it) */
  else
    say_held(&P.rbSaid, ahead, want);
}
static int web_file(void) {
  return !P.st.p2p && !P.isHls && !strncmp(P.st.url, "http", 4);
}
/* a few MB where the addon told of a whole film (most lists give an episode no runtime to go by) */
static int size_of_clip(void) {
  return web_file() && P.size > 0 && P.size < 50e6 && P.st.size > P.size * 10.0;
}
/* the length this very video had when it was played before, 0 when it was not */
static double kept_length(void) {
  const cJSON *st = js_obj(lib_get(P.id), "state");
  return !strcmp(js_str(st, "video_id", ""), P.vid) ? js_num(st, "duration", 0) / 1000 : 0;
}
static int short_clip(void) {
  double d = dur();
  if (!(d > 0 && d < NC_LONG_SEC) || P.isTrailer || P.downloadKey || P.st.p2p || strncmp(P.st.url, "http", 4))
    return 0;
  int title = !strcmp(P.type, "movie") || !strcmp(P.type, "series"); /* channels and the like can be that short */
  int from = title && (debrid_link() || web_file());
  return nc_is(d, from ? meta_runtime_min() * 60.0 : 0, from ? kept_length() : 0, size_of_clip());
}
/* a short debrid play whose runtime has not arrived: it may be a notice clip (a longer one only for the moments the
   runtime takes to come: a title that has none is believed then) */
static int short_clip_undecided(void) {
  double d = dur();
  if (!(d > 0 && d < NC_LONG_SEC) || P.isTrailer || P.downloadKey || P.meta ||
      (strcmp(P.type, "movie") && strcmp(P.type, "series")))
    return 0;
  /* (what the USB cache or Resume gives comes from such a service too) */
  return (debrid_link() || debrid_cache_link() || P.st.savedAt > 0) && (d < NC_SHORT_SEC || now_() - P.liveT0 < 20);
}
static int clip_suspect(void) {
  return short_clip() || short_clip_undecided();
}
static int resume_sane(double sec) { /* a second a film can be at */
  return isfinite(sec) && sec > 0 && sec <= 7 * 86400.0;
}
/* An end the player reports far from the length: the connection dropped for longer than the player holds and it took
 * what it had for the whole file (mpv gives up reconnecting and says "end of file"). That is no title watched to its
 * end: the same stream is asked again at the place reached. A second end within EARLY_END_SAME_SEC of it is believed (a
 * file that is shorter than it says). 0: the end is real.
 * Where the player tells a lost server from an end (video_cut_off) there is nothing to guess: it holds near the end and
 * after a jump too, and a second one at the same place is a stream that fails (-1), not a title watched. */
#define EARLY_END_LEFT_SEC 60
#define EARLY_END_SAME_SEC 10
#define CUT_OFF_LEFT_SEC 10
static struct {
  char id[80], vid[80];
  double at;
  char url[256];
} earlyEnd;
/* this stream's picture has run: in this load, or in the one before it, when it was asked for again as it had ended
   early (mpv says that of a link that has run out, and only the second load fails), or the last time, when it is the
   one Resume remembers: a debrid link of yesterday has run out, and the file is as good as it was */
static int had_played(void) {
  return P.pictured || fromMemory ||
         (earlyEnd.url[0] && !strcmp(earlyEnd.id, P.id) && !strcmp(earlyEnd.vid, P.vid) &&
          !strncmp(earlyEnd.url, P.st.url, sizeof earlyEnd.url - 1));
}
static double ended_early(void) {
  double d = dur(), at = fmax(video_time(), P.lastPos), cutAt;
  int off = video_cut_off(&cutAt);
  if (off)
    at = cutAt;
  if (P.isTrailer || !strcmp(P.type, "other") || live_channel() || !resume_sane(at) ||
      d - at < (off ? CUT_OFF_LEFT_SEC : EARLY_END_LEFT_SEC) || (!off && at > d * 0.9))
    return 0;
  if (!strcmp(earlyEnd.id, P.id) && !strcmp(earlyEnd.vid, P.vid) && fabs(earlyEnd.at - at) < EARLY_END_SAME_SEC) {
    P.lastPos = off ? at : P.lastPos; /* (the next source goes on from there) */
#if SB_WEBOS || SB_TPK
    if (at < d / 2) /* (a TV's player cannot say why it stopped: this far from the end it is no file that is shorter) */
      return -1;
#endif
    return off ? -1 : 0;
  }
  snprintf(earlyEnd.id, sizeof earlyEnd.id, "%s", P.id);
  snprintf(earlyEnd.vid, sizeof earlyEnd.vid, "%s", P.vid);
  earlyEnd.at = at;
  snprintf(earlyEnd.url, sizeof earlyEnd.url, "%s", P.st.url);
  return at;
}
/* an end with nothing played before it: a file the player could not read (mpv says "end" of an MP4 with its index last
 * on a server that cannot begin in the middle). It fails like any other: it is not an episode watched to its end */
#define UNPLAYED_MIN_SEC 10
static int ended_unplayed(void) {
  double d = dur();
  if (P.isTrailer || live_channel() || d < UNPLAYED_MIN_SEC)
    return 0;
  if (P.loadAt > 0) /* (the place asked for was never reached) */
    return d - P.loadAt >= EARLY_END_LEFT_SEC;
  return fmax(video_time(), P.lastPos) < 1;
}
/* it goes the way of a stream that does not start: the next one by itself where the app picked it, and it is not the
 * one to go on with */
static void unplayed(void) {
  if (P.cutOff == 2)
    return; /* (said already: its server is being asked why) */
  fprintf(stderr, "[player] the stream ended with nothing played (%.0f s long)\n", dur());
  P.cutOff = 2;
  P.pictured = 0;
  sb_forget_stream(P.id, P.vid);
}
static void save_progress(int push) {
  double d = dur();
  if (!P.id[0] || P.isTrailer || live_channel() || air_open() || d <= 0 || getenv("SB_PLAY_NOSAVE"))
    return; /* (SB_PLAY_NOSAVE: development plays leave the library alone) */
  if (P.loadAt > 0)
    return; /* the place asked isn't confirmed yet: the saved one stays */
  if (clip_suspect()) {
    P.lastSave = now_();
    if (push)
      SB_DEBUG_LOG("[player] place not saved: %.0f s long, a notice clip rather than the title\n", d);
    return;
  }
  if (!r81_place_sure())
    return; /* (#81: a seek is a reload; until the new stream's clock reports, the saved place stays) */
  double at = P.r81.on ? video_reported_time() : video_time();
  if (P.r81.on && !(at >= 0))
    return; /* (buffering: no clock this moment) */
  if (P.downloadKey) /* (the file's own place too: the library keeps one episode of a show) */
    downloads_save_position(P.downloadKey, at >= d - 30 ? 0 : at);
#if SB_HAS_FILES
  if (P.fileKey[0]) { /* (kept on this device only) */
    lf_save_place(P.fileKey, at, d);
    P.lastSave = now_();
    return;
  }
#endif
  Item it = lib_item();
  lib_set_progress(P.id, &it, P.vid, at * 1000, d * 1000, push);
  if (push)
    SB_DEBUG_LOG("[player] place saved: %.0f s of %.0f (%.0f%%)\n", at, d, at / d * 100);
  P.lastSave = now_();
}
/* (also for a film another app played: Settings > Playback > Player) */
static void mark_watched_of(const Item *it, const char *vid, const cJSON *videos, int eps, int season, int episode) {
  if (addon_id_lost(it->id))
    return;
  cJSON *l = lib_get(it->id);
  if (!l && !(l = lib_new_item(it)))
    return;
  if (!eps) {
    lib_set_movie_watched(l, 1);
    return;
  }
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    if (!strcmp(js_str(v, "id", ""), vid)) {
      const char *ids[1] = { vid };
      lib_set_eps_watched(l, videos, ids, 1, 1);
      return;
    }
  }
  lib_set_ep_watched(l, vid, season, episode); /* (no list, or an old one without it) */
}
static void mark_watched(int completed) {
  if (P.isTrailer || P.marked || P.fileKey[0] || live_channel() || air_open() || getenv("SB_PLAY_NOSAVE") ||
      clip_suspect())
    return;
  P.marked = 1;
  SB_DEBUG_LOG("[player] marked as watched: %s, at %.0f s of %.0f\n",
               completed ? "played to the end" : "on to the next one", video_time(), dur());
  if (completed && (episodic() || !strcmp(P.type, "movie")))
    history_completed(P.id, episodic(), P.season, P.episode);
  Item it = lib_item();
  mark_watched_of(&it, P.vid, P.videos, episodic(), P.season, P.episode);
}
/* the library's place in this very video (s), 0 when it has none to go on from */
static double lib_place(const char *id, const char *vid) {
  const cJSON *st = js_obj(lib_get(id), "state");
  if (st && !strcmp(js_str(st, "video_id", ""), vid) && js_num(st, "timeOffset", 0) > 5000) {
    double sec = js_num(st, "timeOffset", 0) / 1000, d = js_num(st, "duration", 0) / 1000;
    if (resume_sane(sec) && (!d || sec < d - 30))
      return sec;
  }
  return 0;
}
static char resumeMsg[80];
/* The stream's second address (a trailer's or a YouTube video's MP4 behind its HLS), once: the first one failed, or
   never showed a picture */
static void alt_load(const char *why) {
  P.altTried = 1;
  P.r81.release = P.cutOff = 0;
  fprintf(stderr, "[player] %s: the fallback URL\n", why);
  /* the place asked and not yet reached, else the last one reached */
  double at = P.loadAt > 0 ? P.loadAt : P.lastPos;
  P.loadAt = 0;
  if (at > 0) { /* the other URL begins there: try_resume jumps at its first picture, as for any reload */
    P.startAt = at;
    P.didResume = 0;
    P.live = 0;
    P.liveT0 = 0;
  } else
    resumeMsg[0] = 0;
  pl_load(P.alt);
}
/* 1 when the first address has shown no picture for a while, with no error to act on, and the second is untried */
static int alt_wait(VidState vs) {
  if (!P.alt[0] || P.altTried || P.failed || !P.started || P.pictured || P.dts.conv || P.dts.deferUntil || P.r81.on ||
      P.resolving || paused() || video_pause_intent() || video_live() ||
      (vs != VID_LOADING && vs != VID_BUFFERING && vs != VID_PLAYING)) {
    lw_reset(&P.altWait);
    return 0;
  }
  double stall = LW_ALT_STALL_S;
#if SB_TPK
  stall = LW_ALT_MAX_S; /* (a Samsung's player does not say what it has loaded before the film is ready) */
#endif
  return lw_left(&P.altWait, now_(), video_load_generation(), video_buffered_end(), 0, stall, LW_ALT_MAX_S) <= 0;
}
/* The second this film begins at: the one rule behind both ways of getting there (pl_load_resume asks for it with the
   load, try_resume jumps to it at the first picture), so they cannot disagree. 0: from the start. *fromLib is 1 when
   the library's saved place gives it (and the toast says so), 0 when the caller named it (P.startAt: another source,
   the same moment). A negative P.startAt is "Watch from the beginning". A saved place counts when it is of this very
   video (series: this episode), past 5 s and not within the last 30 s (or the length is unknown). Either way a place
   that is not a number or is over a week is no place: from the start. */
static double resume_sec(int *fromLib) {
  *fromLib = 0;
  if (P.isTrailer || P.startAt < 0 || live_tv())
    return 0;
  if (P.startAt != 0)
    return resume_sane(P.startAt) ? P.startAt : 0;
#if SB_HAS_FILES
  double sec = P.fileKey[0] ? lf_place(P.fileKey) : lib_place(P.id, P.vid);
#else
  double sec = lib_place(P.id, P.vid);
#endif
  *fromLib = sec > 0;
  return sec;
}
/* said as the picture comes up, not while it loads behind the art */
static void resume_say(double sec) {
  char ft[32];
  fmt_time(sec, ft, sizeof ft);
  snprintf(resumeMsg, sizeof resumeMsg, "%s%s", T("Resuming from "), ft);
}
static void try_resume(void) {
  if (P.didResume || P.isTrailer)
    return;
  double d = dur();
  if (((debrid_link() && (!isfinite(d) || d <= 0)) || short_clip_undecided()) && now_() - P.liveT0 < 10)
    return; /* (the clip check can't decide yet: tried again on the next frame) */
  P.didResume = 1;
  if (short_clip())
    return; /* a stale link's notice clip: no place of the title's is sought in it */
  int fromLib;
  double sec = resume_sec(&fromLib);
  if (sec <= 0)
    return;
  video_seek(sec);
  if (fromLib)
    resume_say(sec);
}
/* The film's first load. The saved place goes with the load when the platform can begin there: one seek less before
   the first picture (loading at 0, buffering, then a flush and a new request at the place took 1.5 to 4 s on a slow
   source, more on webOS, whose seeks wait out a pause between key presses). Then try_resume has nothing left to do
   (didResume), and loadAt keeps the place asked until the platform's first position report says it began there
   (resume_verify). A platform that can't begin at a place has loaded from 0 (video_load_at loads either way), and
   try_resume jumps at the first picture as before. Only for loads that carry no position of their own: the
   conversion's, the reloads after an audio change or an error call pl_load / pl_load_timed and keep their jump. */
static void pl_load_resume(const char *u) {
  int fromLib = 0;
  double sec = P.didResume ? 0 : resume_sec(&fromLib);
  if (sec <= 0) {
    pl_load(u);
    return;
  }
  pl_buffer();
  if (!video_load_at(u, sec))
    return;
  if (SB_WEBOS && !P.isP2p && !P.isHls && !P.isTrailer && !strncmp(u, "http", 4) && (!strcmp(u, P.url) || P.viaApp)) {
    /* (P.viaApp: the same file through the app's own connection, after the TV's player never opened it) */
    P.r81.armed = 1;
    P.r81.holding = 0;
    P.r81.gen = video_load_generation();
    P.r81.target = sec;
    P.r81.t0 = now_();
  }
  P.didResume = 1;
  P.loadAt = sec;
  P.loadAtSeen = 0;
  P.loadAtNext = 0;
  P.loadAtTries = 0;
  fprintf(stderr, "[player] loading at %.0f s: the resume place goes with the load\n", sec);
  if (fromLib)
    resume_say(sec);
}
/* The platform was asked to begin at P.loadAt: some TVs take the request and begin at 0 all the same. Its first
   position report says: before the place by more than a keyframe's worth (30 s, or half the place when that is less,
   so a 20 s place begun at 0 is caught), the jump as before, late (what try_resume would have done), checked again
   5 s later and jumped once more if the TV still is not there. Given up 10 s after the first picture (a platform that
   reports no position), the place counted as reached. A seek by the viewer drops the check (resume_drop). */
static void resume_verify(void) {
  if (P.loadAt <= 0 || !video_live())
    return;
  double dur = video_duration();
  if (video_start_dropped() || (dur > 0 && P.loadAt >= dur)) {
    P.loadAt = 0;
    resumeMsg[0] = 0;
    r81_retire();
    return;
  }
  if (!P.loadAtSeen)
    P.loadAtSeen = now_();
  if (now_() < P.loadAtNext)
    return;
  double rep = video_reported_time();
  if (rep < 0 && now_() - P.loadAtSeen < 10)
    return;
  double at = P.loadAt;
  if (rep >= 0 && rep < at - fmin(30, at / 2) && P.loadAtTries < 2) {
    P.loadAtTries++;
    P.loadAtNext = now_() + 5;
    fprintf(stderr, "[player] the TV began at %.0f s, not %.0f s: the jump, late\n", rep, at);
    video_seek(at);
    return;
  }
  double reached = rep >= 0 ? rep : at;
  if (P.lastPos < reached)
    P.lastPos = reached;
  P.loadAt = 0;
  r81_retire(); /* (#81: it began where asked) */
}
static void resume_drop(void) {
  P.loadAt = 0;
  P.seekLast = -1;
  if (P.r81.holding)
    P.r81.release = 1; /* (#81: the viewer moved on: no switch at the old place) */
  r81_retire(); /* (#81: the viewer's seek: a 702 now is not the resume's) */
}
static void say_resume(void) {
  if (!resumeMsg[0])
    return;
  toast(resumeMsg, 2500, NULL);
  resumeMsg[0] = 0;
}

/* ---- what was last chosen by hand in this series: audio and subtitle, each on its own (core/trackmem.h). Only a
   choice made in the player is kept (never one the app made); the next episode tries to match it and, with nothing
   that matches, goes on with the automatic choice, leaving what is kept as it is ---- */
/* the title's own id, whole (never an episode's: "kitsu:1376" is not "kitsu:1377"). A film's or a channel's choice is
   that title's alone: it is there again when the film is loaded again (a connection that broke, another source, the
   rest of it tomorrow) and when the channel is come back to. NULL for a trailer, a video of no such kind, or no id */
static const char *tm_key_now(void) {
  static const char *const KEPT[] = { "series", "anime", "movie", "tv", "channel" };
  if (P.isTrailer || !P.id[0] || !strcmp(P.id, "cast"))
    return NULL;
  for (size_t i = 0; i < sizeof KEPT / sizeof *KEPT; i++)
    if (!strcmp(P.type, KEPT[i]))
      return P.id;
  return NULL;
}
static void tm_load(void) {
  if (P.tm.loaded)
    return;
  P.tm.loaded = 1;
  const char *k = tm_key_now();
  cJSON *r = store_node("trackMem");
  if (!k || !cJSON_IsObject(r))
    return;
  P.tm.aOn = tm_get_audio(r, k, &P.tm.a);
  P.tm.sOn = tm_get_sub(r, k, &P.tm.s);
  if (P.tm.aOn || P.tm.sOn)
    fprintf(stderr, "[tracks] remembered for this title: audio %s, subtitles %s\n", P.tm.aOn ? P.tm.a.lang : "none",
            !P.tm.sOn                        ? "none"
            : P.tm.s.kind == TM_SUB_OFF      ? "off"
            : P.tm.s.kind == TM_SUB_EMBEDDED ? "in the file"
                                             : "from an add-on");
}
static void tm_note_audio(const char *lang, const char *name) {
  const char *k = tm_key_now();
  cJSON *r;
  if (!k || !(r = store_branch("trackMem", 0)))
    return;
  tm_put_audio(r, k, lang, name);
  store_set_node("trackMem", r); /* (changed in place: marks the store for writing) */
}
static void tm_note_sub(const TmPick *p) {
  const char *k = tm_key_now();
  cJSON *r;
  if (!k || !(r = store_branch("trackMem", 0)))
    return;
  tm_put_sub(r, k, p);
  store_set_node("trackMem", r);
}

/* ---- subtitles ---- */
static const char *want_sub(void) {
  return store_get("subsLang", "eng");
}
#define WANT_LANGS 6 /* three languages, each with its Portuguese partner */
/* the languages to look for among the subtitles, best first: Subtitles and its Portuguese partner (pob / por), then the
   second subtitle language and its partner. None with Subtitles off */
static int want_sub_order(const char *out[WANT_LANGS]) {
  const char *two[2] = { want_sub(), store_get("subsLang2", "") };
  int n = 0;
  if (!*two[0])
    return 0;
  for (int k = 0; k < 2; k++) {
    const char *pair[2] = { two[k], subs_lang_fallback(two[k]) };
    for (int i = 0; i < 2; i++) {
      int dup = !pair[i] || !*pair[i];
      for (int j = 0; j < n && !dup; j++)
        dup = !strcmp(out[j], pair[i]);
      if (!dup)
        out[n++] = pair[i];
    }
  }
  return n;
}
/* Settings > Subtitles > "Subtitles shown": All lists every language; "My languages" lists the languages this viewer
   reads: the subtitle language, the audio language (when it is picked by itself) and the app's own. A track with no
   language is always listed, and so is the one that is playing (tray_data keeps its row). With none of the three set,
   everything is listed rather than nothing */
static int sub_lang_shown(const char *lang) {
  if (!lang || !*lang)
    return 1;
  const char *mode = store_get("subsShown", "all");
  if (!strcmp(mode, "custom")) {
    const cJSON *list = store_node("subsShownLanguages"), *entry;
    int any = 0;
    cJSON_ArrayForEach(entry, (cJSON_IsArray(list) ? list : NULL)) {
      if (!cJSON_IsString(entry) || !*entry->valuestring)
        continue;
      any = 1;
      if (subs_lang_reads(entry->valuestring, lang))
        return 1;
    }
    return !any;
  }
  if (strcmp(mode, "mine"))
    return 1;
  const char *mine[4] = { want_sub(),
                          !strcmp(store_get("enableDefaultAudioTrack", "true"), "true")
                              ? store_get("defaultAudioTrack", "")
                              : "",
                          i18n_lang(), store_get("subsLang2", "") };
  int any = 0;
  for (int i = 0; i < 4; i++) {
    if (!mine[i] || !*mine[i])
      continue;
    any = 1;
    if (subs_lang_reads(mine[i], lang))
      return 1;
  }
  return !any;
}
static int size_idx(void) {
  return subsize_id(store_get("subtitleSize", "2"));
}
#define SUB_SIZES SUBSIZE_PCT
static int pos_idx(void) {
  return subpos_id(store_get("subsPos", "0"));
}
/* the picture's rectangle on the screen, as apply_aspect last placed it */
static void pic_rect(float *px, float *py, float *pw, float *ph) {
  int set = P.picture.w > 0 && P.picture.h > 0;
  *px = set ? P.picture.x : 0;
  *py = set ? P.picture.y : 0;
  *pw = set ? P.picture.w : SB_W;
  *ph = set ? P.picture.h : SB_H;
}
/* the whole picture, what Fill and Zoom cut off included: what a subtitle file places is a part of this */
static PicRect whole_rect(void) {
  return P.whole.w > 0 && P.whole.h > 0 ? P.whole : (PicRect){ 0, 0, SB_W, SB_H };
}
/* where the lines rest: 8 % above the foot of the screen, moved by the viewer's choice (Settings > Subtitles) as a
   share of the picture's height */
static float sub_rest(void) {
  float px, py, pw, ph;
  pic_rect(&px, &py, &pw, &ph);
  return SB_H * 0.08f + ph * SUBPOS_PCT[pos_idx()] / 100.0f;
}
/* (the same choices as Settings > Subtitles; silver, grey and soft yellow for dark rooms and OLED screens) */
static const char *SUB_COLORS[] = { "#ffffff", "#d0d0d0", "#a0a0a0", "#f0e2a8", "#ffe600", "#00e5ff" };
#define NSUBCOL ((int)(sizeof SUB_COLORS / sizeof *SUB_COLORS))
static const int SUB_OPS[] = { 100, 90, 80, 70, 60, 50 };
#define NSUBOP ((int)(sizeof SUB_OPS / sizeof *SUB_OPS))
static GfxLayer subLayer; /* (the lines below full opacity: sub_layer_begin) */
static int subHdrSeen; /* the stream playing was reported HDR once: kept until the next one starts (#21: some streams
                          flip between "HLG" and "none" every few seconds, and the lines' opacity flipped with them) */
static const char *hdr_sub_opacity(void) {
#if SB_WEBOS
  const char *value = store_get("subsHdrOpacity", "sdr");
  char hdr[32];
  if (!subHdrSeen && !P.isTrailer && video_state() == VID_PLAYING && video_hdr(hdr, sizeof hdr) &&
      (strcasestr(hdr, "hdr") || strcasestr(hdr, "hlg") || strcasestr(hdr, "dolby")))
    subHdrSeen = 1;
  if (strcmp(value, "sdr") && !P.isTrailer && subHdrSeen)
    return value;
#endif
  return NULL;
}
static int op_idx(void) {
  const char *hdr = hdr_sub_opacity();
  int v = atoi(hdr ? hdr : store_get("subsOpacity", "100"));
  for (int i = 0; i < NSUBOP; i++)
    if (SUB_OPS[i] == v)
      return i;
  return 0;
}
static int bg_idx(void) { /* the background's darkness in tenths (core/subedge.h) */
  return subbg_id(store_get("subsBgStyle", "0"));
}
static int color_idx(void) {
  const char *v = store_get("subsColor", "#ffffff");
  for (int i = 0; i < NSUBCOL; i++)
    if (!strcasecmp(SUB_COLORS[i], v))
      return i;
  return -1;
}
static uint32_t hexcol(const char *h) {
  return 0xff000000u | (unsigned)strtoul(h + 1, NULL, 16);
}
static void refresh_tray(int kind) {
  if (P.tray.kind == kind)
    render_tray(0);
}
static void sync_stop(int keepTimes);
static int sync_carry(Cue *cues, int n);
static void sync_auto_follow(unsigned was);
static void sync_restart(int was);
static int sync_running(void);
static unsigned cueTimesGen; /* bumped when the lines' times change in place (Auto-sync): their index is made again */
/* The chosen subtitle's progress. A token per choice (an answer for an earlier choice is dropped); while its lines
   load, the tray shows a spinner on it; a file that cannot be read says so. Each choice and its first line on screen
   go to the log ([subs]), so the TV's log tells what happened. */
static struct {
  unsigned tok;
  double at, checkAt, waitAt; /* waitAt: an embedded track ready once went back to reading then */
  int wait, tv, mkv, failed, shown, ready, pendingEnc;
  double retryAt, nativeAt;
  int nativeRejected;
} SL;
static int embKind[EMB_MAX]; /* the listed embedded tracks: 1 plain text, 2 SubStation, 0 unknown (the TV's list), from
                                EMB_PICTURE on pictures of the lines (a disc's): the platform's player draws those */
enum { EMB_PICTURE = 3 };
static const char *const EMB_PICTURES[] = { "PGS", "VobSub", "DVB" };
/* which of EMB_PICTURES a codec is, as Matroska or the platform names it; -1 none */
static int picture_codec(const char *codec) {
  static const char *const part[] = { "pgs", "vobsub", "dvb" };
  for (int k = 0; k < 3; k++)
    for (const char *c = codec; *c; c++)
      if (!strncasecmp(c, part[k], strlen(part[k])))
        return k;
  return -1;
}
static int emb_picture(int n) { /* the file's subtitle track n is one of pictures */
  for (int i = 0; i < P.nEmb; i++)
    if (P.emb[i].idx == n)
      return embKind[i] >= EMB_PICTURE;
  return 0;
}
/* an embedded track's name in the lists: its own title, else its language, else "Track 3" and what it is (some files
   name and tag none of their tracks: a bare "#" said nothing) */
static void emb_label(int i, char *out, size_t cap) {
  const VidTrack *t = &P.emb[i];
  const char *ln = tag_lang(t->lang);
  char num[8];
  snprintf(num, sizeof num, "%d", i + 1);
  if (t->name[0] && strcmp(t->name, "#"))
    snprintf(out, cap, "%s", t->name);
  else if (*ln)
    snprintf(out, cap, "%s", ln);
  else
    snprintf(out, cap, "%s", T1("Track {n}", "n", num));
  if (!(t->name[0] && strcmp(t->name, "#")) && i < EMB_MAX && embKind[i]) {
    size_t l = strlen(out);
    snprintf(out + l, cap - l, " · %s",
             embKind[i] >= EMB_PICTURE ? EMB_PICTURES[embKind[i] - EMB_PICTURE]
             : embKind[i] == 2         ? "ASS"
                                       : T("Text"));
  } /* (the format's own short name: the column is narrow) */
}
static void sub_begin(void) {
  SL.tok++;
  SL.at = now_();
  SL.checkAt = SL.nativeAt = 0;
  SL.nativeRejected = 0;
  SL.wait = 1;
  SL.retryAt = 0;
  SL.tv = SL.mkv = SL.failed = SL.shown = SL.ready = SL.pendingEnc = 0;
}
/* Only failed automatic loads need storage. Their URLs survive cumulative list replacements. */
typedef struct FailedSub {
  struct FailedSub *next;
  char url[];
} FailedSub;
static FailedSub *failedSubs;
static void sub_reset(void) {
  while (failedSubs) {
    FailedSub *next = failedSubs->next;
    free(failedSubs);
    failedSubs = next;
  }
  unsigned t = SL.tok + 1;
  memset(&SL, 0, sizeof SL);
  SL.tok = t;
  P.subEnc = SUBS_CS_1252;
  memset(embKind, 0, sizeof embKind);
}
static int tv_has_text(int n) {
  VidTrack t[EMB_MAX];
  int k = video_text_tracks(t, EMB_MAX);
  for (int i = 0; i < k; i++)
    if (t[i].idx == n)
      return 1;
  return 0;
}
/* no subtitle on */
static void subs_clear(void) {
  sync_stop(0);
  snprintf(P.curSub, sizeof P.curSub, "off");
  subs_free(P.cues, P.ncues);
  P.cues = NULL;
  P.ncues = 0;
  sub_begin();
  SL.wait = 0;
  video_select_text(-1);
  if (mkv)
    mkv_select(mkv, -1);
}
static void subs_off(void) {
  P.subMode = SUB_MANUAL;
  subs_clear();
  fprintf(stderr, "[subs] off\n");
  tm_note_sub(&(TmPick){ .kind = TM_SUB_OFF });
  refresh_tray(4);
}
static void auto_sub(void);
static void on_sub_cues(int status_, Cue *cues, int n, void *ud) {
  if (!P.open || (unsigned)(uintptr_t)ud != SL.tok || strncmp(P.curSub, "ext:", 4)) {
    subs_free(cues, n);
    return;
  } /* another choice since */
  if (n > 0) {
    int was = 0; /* a sync check under way on the old lines: made again on the new ones */
    if (SL.pendingEnc) { /* the same file in another code page: an Auto-sync's times carry over */
      was = sync_running();
      sync_stop(sync_carry(cues, n));
      P.subEnc = SL.pendingEnc;
      SL.pendingEnc = 0;
    }
    subs_free(P.cues, P.ncues);
    P.cues = cues;
    P.ncues = n;
    SL.wait = 0;
    sync_restart(was);
    fprintf(stderr, "[subs] external: %d lines read in %.1f s\n", n, now_() - SL.at);
    refresh_tray(4);
    return;
  }
  subs_free(cues, n);
  if (sub_retry_schedule(&SL.retryAt, now_(), status_)) {
    fprintf(stderr, "[subs] external: transient error %d, retry scheduled\n", status_);
    return;
  }
  if (SL.pendingEnc) {
    SL.pendingEnc = SL.wait = 0;
    fprintf(stderr, "[subs] external: re-read failed (HTTP %d), keeping the current lines\n", status_);
    toast(T("Couldn’t load these subtitles"), 3000, NULL);
    refresh_tray(4);
    return;
  }
  fprintf(stderr, "[subs] external: failed (HTTP %d, %s)\n", status_,
          status_ >= 200 && status_ < 300 ? "nothing readable in it" : "no file");
  if (P.subMode == SUB_AUTO_PICKED) {
    const char *url = P.curSub + 4;
    FailedSub *bad = malloc(sizeof *bad + strlen(url) + 1);
    if (bad) {
      strcpy(bad->url,url);
      bad->next = failedSubs;
      failedSubs = bad;
      P.subMode = SUB_SEARCH;
      fprintf(stderr, "[subs] auto: %s failed, trying next\n", P.pick.addon);
    }
  } else
    toast(T("Couldn’t load these subtitles"), 3000, NULL);
  snprintf(P.curSub, sizeof P.curSub, "off");
  SL.wait = 0;
  if (P.subMode == SUB_SEARCH)
    auto_sub();
  refresh_tray(4); /* the tray tells the truth: nothing is on */
}
/* a downloaded subtitle is known by the list it came from and its identity there (the same file can be in both lists,
   or twice in one from two addons): only that row is ticked, whatever the lists become after */
static int sub_is(int list, const SubEntry *e) {
  return list && P.pick.list == list && !strncmp(P.curSub, "ext:", 4) && !strcmp(e->url, P.curSub + 4) &&
         !strcmp(e->addon, P.pick.addon) && !strcmp(e->lang, P.pick.lang);
}
static int sub_row(int list, const SubEntry *l, int n) {
  for (int i = 0; i < n; i++)
    if (sub_is(list, &l[i]))
      return i;
  return -1;
}
/* the identity under which a subtitle's provider is kept for a series, the one the app already knows it by: the
   add-on's installation (not its name: two can share one) for the stream's own subtitles and a subtitles add-on's, the
   built-in list for OpenSubtitles; "" when none is known (it is then not kept, and never matched) */
static void tm_sub_provider(const SubEntry *e, char *key, size_t cap) {
  key[0] = 0;
  if (e->from == SUB_FALLBACK && !strcmp(e->addon, "OpenSubtitles"))
    snprintf(key, cap, "builtin:opensubtitles");
  else if (e->from == SUB_STREAM && P.st.addonKey)
    snprintf(key, cap, "stream:%llx", P.st.addonKey);
  else if (e->from == SUB_ADDON)
    for (int i = 0; i < P.nAdxSources; i++)
      if (P.adxSources[i].order == e->order && P.adxSources[i].addonKey) {
        snprintf(key, cap, "addon:%llx", P.adxSources[i].addonKey);
        return;
      }
}
/* the file on now, once more: its lines stay until the new ones are in, or for good when it does not come */
static void sub_read_again(int enc) {
  unsigned was = SL.tok;
  sub_begin();
  sync_auto_follow(was);
  SL.pendingEnc = enc;
  subs_load_as(P.curSub + 4, enc, on_sub_cues, (void *)(uintptr_t)SL.tok);
  refresh_tray(4);
}
static void set_ext_sub(int list, const SubEntry *e, int automatic) {
  const char *u = e->url;
  if (sub_is(list, e) && (P.ncues || SL.wait)) {
    if (automatic)
      return;
    P.subMode = SUB_MANUAL;
    if (!SL.wait) { /* (a download under way goes on) */
      /* an addon that translates while the film plays has more lines now, and tells the viewer to choose it again */
      fprintf(stderr, "[subs] external asked for again\n");
      sub_read_again(P.subEnc);
    }
    return;
  }
  P.subMode = automatic ? SUB_AUTO_PICKED : SUB_MANUAL;
  sync_stop(0);
  snprintf(P.curSub, sizeof P.curSub, "ext:%s", u);
  P.subEnc = SUBS_CS_1252;
  P.pick.list = list;
  snprintf(P.pick.addon, sizeof P.pick.addon, "%s", e->addon);
  snprintf(P.pick.lang, sizeof P.pick.lang, "%s", e->lang);
  subs_free(P.cues, P.ncues);
  P.cues = NULL;
  P.ncues = 0;
  video_select_text(-1);
  if (mkv)
    mkv_select(mkv, -1);
  sub_begin();
  fprintf(stderr, "[subs] chose external %s/%s\n", e->addon, e->lang);
  if (!automatic) {
    TmPick t = { .kind = TM_SUB_ADDON };
    snprintf(t.lang, sizeof t.lang, "%s", e->lang);
    snprintf(t.label, sizeof t.label, "%s", e->label[0] ? e->label : e->name);
    tm_sub_provider(e, t.addon, sizeof t.addon);
    if (t.addon[0])
      tm_note_sub(&t);
  }
  subs_load_as(u, P.subEnc, on_sub_cues, (void *)(uintptr_t)SL.tok);
  refresh_tray(4);
}
static int enc_page(int enc) {
  return enc == SUBS_CS_1250 ? 1250 : enc == SUBS_CS_1251 ? 1251 : 1252;
}
/* the viewer's choice of code page for the external subtitle on (Windows-1252, 1250 for Central European, 1251 for
   Cyrillic): the file is read again that way */
static void set_sub_enc(int enc) {
  if (strncmp(P.curSub, "ext:", 4) || P.isTrailer || SL.wait)
    return;
  fprintf(stderr, "[subs] external read as Windows-%d\n", enc_page(enc));
  sub_read_again(enc);
}
static void set_emb_sub(int n, int mode) {
  P.subMode = mode;
  sync_stop(0);
  snprintf(P.curSub, sizeof P.curSub, "emb:%d", n);
  subs_free(P.cues, P.ncues);
  P.cues = NULL;
  P.ncues = 0;
  sub_begin();
  if (P.mkvTracksOk && mkv && !emb_picture(n)) {
    SL.mkv = 1;
    video_select_text(-1);
    mkv_select(mkv, n);
    fprintf(stderr, "[subs] chose embedded #%d: read from the file\n", n);
  } /* shown once its lines are read */
  else {
    SL.wait = 0;
    SL.tv = 1;
    if (mkv)
      mkv_select(mkv, -1);
    video_select_text(n);
    fprintf(stderr, "[subs] chose embedded #%d: drawn by the TV\n", n);
  }
  refresh_tray(4);
}
/* the viewer's choice of a track in the file (the tray, or a phone): kept for the series. Not in set_emb_sub, which
   also draws again the subtitle already chosen (a repair) and must not count as a choice */
static void choose_emb_sub(int n) {
  if (!strncmp(P.curSub, "ext:", 4))
    P.subDelay = 0; /* (it was for the add-on's file: the film's own subtitle is in time) */
  set_emb_sub(n, SUB_MANUAL);
  for (int i = 0; i < P.nEmb; i++)
    if (P.emb[i].idx == n) {
      TmPick t = { .kind = TM_SUB_EMBEDDED, .forced = P.emb[i].forced };
      snprintf(t.lang, sizeof t.lang, "%s", P.emb[i].lang);
      snprintf(t.label, sizeof t.label, "%s", P.emb[i].name);
      tm_note_sub(&t);
      return;
    }
}
#if SB_NATIVE_TEXT_FIRST
static int native_available(int k) {
  if (k < 0 || embKind[k] != 1 || P.dts.conv || P.r81.on)
    return 0;
  VidTrack tracks[EMB_MAX];
  int count = video_text_tracks(tracks, EMB_MAX);
  for (int i = 0; i < count; i++)
    if (native_text_match(&P.emb[k], &tracks[i]))
      return 1;
  return 0;
}
static int native_defaults(void) {
  return !P.subDelay && size_idx() == SUBSIZE_DEF && pos_idx() == SUBPOS_DEF && !op_idx() && !bg_idx() && !color_idx() &&
         !strcmp(store_get("subsFont", "onest"), "onest") && !strcmp(store_get("subsEdge", "outline"), "outline") &&
         !strcasecmp(store_get("subsOutlineColor", "#000000"), "#000000");
}
#if !SB_TEXT_SELECTION_ACK
/* webOS names no language or codec in its list, so a track is matched by its number alone, and it cannot confirm the
   selection. Only when every subtitle track before it in the file is plain text too does that number not depend on
   whether the TV counts the bitmap or SubStation tracks it does not list: else the app's reader draws it */
static int native_order_plain(int n) {
  MkvTrack t[EMB_MAX];
  int count = mkv_tracks(mkv, t, EMB_MAX);
  for (int i = 0; i < count; i++)
    if (t[i].n < n && (!t[i].text || strstr(t[i].codec, "ASS") || strstr(t[i].codec, "SSA")))
      return 0;
  return count > 0;
}
#endif
#endif
/* the reader's progress for the chosen embedded track, a few times a second: ready (the TV lets go if it was drawing
   meanwhile), still reading (a plain text track goes to the TV after 6 s, when the TV lists it; also after a seek or a
   stall of the reader once it was ready), or given up (the TV draws it when it can, else the viewer is told) */
static void sub_check(void) {
  if (!SL.mkv || strncmp(P.curSub, "emb:", 4) || now_() < SL.checkAt)
    return;
  SL.checkAt = now_() + .25;
  int n = atoi(P.curSub + 4), st = mkv_track_status(mkv, n), k = -1;
  for (int i = 0; i < P.nEmb; i++)
    if (P.emb[i].idx == n)
      k = i;
#if SB_NATIVE_TEXT_FIRST
  /* Start plain text as soon as the backend lists it. The MKV reader stays warm so a lost
     selection, a converted stream or a change to styling/delay can hand back immediately. */
  if (st >= 0 && !SL.failed && !SL.nativeRejected && (SL.tv || !st || SL.wait)) {
    int available = native_available(k);
    int prefer = available && native_defaults();
    int release = !available || (SL.nativeAt && !prefer);
#if SB_TEXT_SELECTION_ACK
    if (prefer && !SL.tv) {
      video_select_text(n);
      SL.tv = 1;
      SL.nativeAt = now_();
      refresh_tray(4);
    }
    if (prefer && SL.nativeAt) {
      if (video_text_selected(n) || now_() - SL.nativeAt < 1.5) {
        if (st && SL.wait) {
          SL.ready = 1;
          SL.wait = 0;
          refresh_tray(4);
        }
        return;
      }
      release = 1; /* the decoder did not acknowledge the selection */
    }
#else
    /* webOS lists the track but cannot confirm selection. Hand back when the app has the lines. */
    if (prefer && !st && !SL.tv && native_order_plain(n)) {
      video_select_text(n);
      SL.tv = 1;
      SL.nativeAt = now_();
      refresh_tray(4);
    }
#endif
    if (SL.tv && release) {
      video_select_text(-1);
      SL.tv = 0;
      SL.nativeRejected = 1;
      refresh_tray(4);
    }
  }
#endif
  if (st > 0 && SL.wait) {
    SL.wait = 0;
    if (SL.tv && !SL.failed) {
      SL.tv = 0;
      SL.nativeAt = 0;
      video_select_text(-1);
      if (SL.ready)
        fprintf(stderr, "[subs] embedded #%d read again: drawn from the file\n", n);
    }
    if (!SL.ready)
      fprintf(stderr, "[subs] embedded #%d ready in %.1f s\n", n, now_() - SL.at);
    SL.ready = 1;
    refresh_tray(4);
  } else if (!st && !SL.wait && !SL.failed) {
    SL.wait = 1;
    SL.waitAt = now_();
    refresh_tray(4);
  } /* after a seek: reading the new spot */
  else if (st < 0 && !SL.failed) {
    SL.failed = 1;
    SL.wait = 0;
    int fallback = tv_has_text(n);
#if SB_NATIVE_TEXT_FIRST
    if (k >= 0 && embKind[k] == 1)
      fallback = !SL.nativeRejected && native_available(k);
#endif
    if (fallback) {
      if (!SL.tv)
        video_select_text(n);
      SL.tv = 1;
      fprintf(stderr, "[subs] embedded #%d: the file can't be read here (%s): the TV draws it\n", n, mkv_error(mkv));
    } else {
      fprintf(stderr, "[subs] embedded #%d: the file can't be read here (%s)\n", n, mkv_error(mkv));
      if (SL.tv) {
        video_select_text(-1);
        SL.tv = 0;
      }
      snprintf(P.curSub, sizeof P.curSub, "off");
      mkv_select(mkv, -1);
      if (P.subMode != SUB_MANUAL && n >= 0 && n < 64) { /* the app's own choice: it looks for another one */
        P.embBad |= 1ULL << n;
        P.subMode = SUB_SEARCH;
        P.tm.subDone = 1; /* (the series' remembered track was this one, or was not found) */
        auto_sub();
      }
      if (!strcmp(P.curSub, "off"))
        toast(T("Subtitle extraction failed"), 3000, NULL);
    }
    refresh_tray(4);
  } else if (!st && SL.wait && !SL.tv && now_() - (SL.ready ? SL.waitAt : SL.at) > 6 && k >= 0 && embKind[k] == 1 &&
#if SB_NATIVE_TEXT_FIRST
             !SL.nativeRejected && native_available(k)) {
#else
             tv_has_text(n)) { /* (#404) */
#endif
    SL.tv = 1;
    video_select_text(n);
    refresh_tray(4);
    fprintf(stderr, "[subs] embedded #%d still being read: the TV draws it meanwhile\n", n);
  }
}
/* an embedded ASS / SSA track read from the file is drawn styled (libass) while the setting says so; plain otherwise,
   and from the moment renders get too slow here */
static void ass_sync(void) {
  int n = -1, k = -1;
  if (!strncmp(P.curSub, "emb:", 4) && SL.mkv && !SL.tv && mkv && !P.assPlain &&
      strcmp(store_get("subsAssStyle", "styled"), "plain")) {
    n = atoi(P.curSub + 4);
    for (int i = 0; i < P.nEmb; i++)
      if (P.emb[i].idx == n)
        k = i;
  }
  int want = k >= 0 && embKind[k] == 2;
  static int openN = -1;
  static const void *openMkv;
  if (!want) {
    if (asssubs_on()) {
      asssubs_close();
      openN = -1;
    }
    return;
  }
  if (!asssubs_on() || openN != n || openMkv != mkv) {
    asssubs_open(mkv, n, P.url, P.emb[k].lang);
    openN = n;
    openMkv = mkv;
  }
  if (asssubs_too_slow()) {
    P.assPlain = 1;
    asssubs_close();
    openN = -1;
    mkv_style(mkv, n, 0);
    toast(T("Styled subtitles are too heavy here: shown plain"), 4000, NULL);
    return;
  }
  PicRect pic = whole_rect();
  int w = video_width(), h = video_height();
  VidState vs = video_state();
  asssubs_tick(video_time() - P.subDelay, vs == VID_PLAYING && !video_settling(), video_fps(), pic.x, pic.y, pic.w,
               pic.h, w, h, SUB_SIZES[size_idx()] / 100.0f, (float)SUBPOS_PCT[pos_idx()]);
}
static void sync_auto_arm(void);
static int auto_url_ok(const SubEntry *e) {
  for (FailedSub *bad = failedSubs; bad; bad = bad->next)
    if (!strcmp(e->url,bad->url))
      return 0;
  return 1;
}
static int auto_candidate(const SubEntry *e, const char *lang) {
  return !strcmp(e->lang, lang) && auto_url_ok(e);
}
static void auto_external(int list, const SubEntry *e, const char *why) {
  fprintf(stderr, "[subs] auto: %s -> %s/%s\n",why,e->addon,e->lang);
  set_ext_sub(list,e,1);
  sync_auto_arm();
}
/* the preferred add-on's track in this language, when it has one */
static int auto_preferred(const char *w) {
  int preferred = -1;
  for (int i = 0; i < P.nAdx; i++)
    if (P.adx[i].preferred && auto_candidate(&P.adx[i], w) &&
        (preferred < 0 || P.adx[i].preferred < P.adx[preferred].preferred))
      preferred = i;
  if (preferred < 0)
    return 0;
  auto_external(2, &P.adx[preferred], "preferred add-on");
  return 1;
}
static int wait_for_embedded_sub(int settled) {
  if (settled || P.embWaitOver)
    return 0;
  /* A live native decoder gets a short grace period for late metadata. Keep the longer
     deadline for a file index still loading, or a decoder which has not started yet. */
  double until = now_() + (P.embKnown ? 1 : 8);
  if (!P.embWaitAt || until < P.embWaitAt)
    P.embWaitAt = until;
  return 1;
}
/* the subtitle remembered for this series: 1 when it decides (Off kept, the matching track chosen, or that track still
   to come), 0 when there is none or nothing matches: the automatic choice goes on. A track in the file is matched among
   the file's, one from an add-on among the lists' (the same add-on, language and label), never by number or by address
 */
/* the add-on whose subtitle is remembered has still to answer (what the others do does not matter) */
static int tm_addon_coming(const char *key) {
  if (!strcmp(key, "builtin:opensubtitles"))
    return P.extLoading && !P.extRetryAt;
  if (!P.adxLoading || P.adxRetryAt)
    return 0;
  if (strncmp(key, "addon:", 6) || !P.nAdxSources) /* (the stream's own, or nobody has answered yet) */
    return 1;
  for (int i = 0; i < P.nAdxSources; i++) {
    char k[64];
    snprintf(k, sizeof k, "addon:%llx", P.adxSources[i].addonKey);
    if (!strcmp(k, key))
      return P.adxSources[i].pending;
  }
  return 0; /* (no longer installed, or it has nothing for this title) */
}
static int tm_auto_sub(void) {
  tm_load();
  if (!P.tm.sOn || P.tm.subDone)
    return 0;
  const TmPick *w = &P.tm.s;
  if (w->kind == TM_SUB_OFF) {
    if (!P.tm.said++)
      fprintf(stderr, "[subs] auto: off, as remembered for this series\n");
    return 1;
  }
  if (w->kind == TM_SUB_EMBEDDED) {
    TmCand c[EMB_MAX];
    for (int i = 0; i < P.nEmb; i++)
      c[i] = (TmCand){ P.emb[i].lang, P.emb[i].name, NULL, P.emb[i].forced };
    int k = tm_pick(w, c, P.nEmb);
    if (k >= 0) {
      fprintf(stderr, "[subs] auto: embedded/%s, as remembered for this series\n", P.emb[k].lang);
      set_emb_sub(P.emb[k].idx, SUB_AUTO_PICKED);
      return 1;
    }
    if (wait_for_embedded_sub(P.embKnown && !P.embMayGrow)) /* the file's list may still be coming, or growing */
      return 1;
    P.tm.subDone = 1;
    return 0;
  }
  const SubEntry *best = NULL;
  int bestList = 0, bestScore = 0; /* the strongest match of both lists: the add-ons' first among equals */
  for (int list = 2; list >= 1; list--) {
    const SubEntry *l = list == 1 ? P.ext : P.adx;
    int n = list == 1 ? P.nExt : P.nAdx;
    for (int i = 0; i < n; i++) {
      if (!auto_url_ok(&l[i])) /* (not one that failed to load) */
        continue;
      char provider[sizeof w->addon];
      tm_sub_provider(&l[i], provider, sizeof provider);
      const TmCand c = { l[i].lang, l[i].label[0] ? l[i].label : l[i].name, provider, 0 };
      int score = tm_match_score(w, &c);
      if (score > bestScore) {
        best = &l[i];
        bestList = list;
        bestScore = score;
      }
    }
  }
  if (best) {
    auto_external(bestList, best, "as remembered for this series");
    return 1;
  }
  if (tm_addon_coming(w->addon)) {
    /* up to 20 s for it, from when the first subtitle search is asked here */
    if (!P.tm.waitAt)
      P.tm.waitAt = now_() + 20;
    if (now_() < P.tm.waitAt)
      return 1;
  }
  P.tm.subDone = 1;
  return 0;
}
static void audio_lang_now(char *out, size_t cap);
static int emb_usable(VidTrack *out) { /* the file's tracks the app may choose by itself */
  int n = 0;
  for (int i = 0; i < P.nEmb; i++)
    if (P.emb[i].idx < 0 || P.emb[i].idx > 63 || !(P.embBad >> P.emb[i].idx & 1))
      out[n++] = P.emb[i];
  return n;
}
/* "Forced subtitles": when nothing else was found (or Subtitles is Off), the file's forced track in the language of the
   sound playing. 1 when it decides: that track on, or the file's list still to come */
static int auto_forced_sub(void) {
  if (strcmp(store_get("subsForced", "true"), "true"))
    return 0;
  char audio[32];
  audio_lang_now(audio, sizeof audio);
  VidTrack emb[EMB_MAX];
  const VidTrack *track = find_forced_sub(emb, emb_usable(emb), audio);
  if (!track)
    return *audio && wait_for_embedded_sub(P.embKnown);
  fprintf(stderr, "[subs] auto: forced/%s, the sound's language\n", track->lang);
  set_emb_sub(track->idx, SUB_AUTO_PICKED);
  P.forcedOn = track->idx + 1;
  return 1;
}
static int auto_sub_needed(void);
/* another sound plays: the forced subtitle the app put on for the one before goes (not one the viewer chose) */
static void forced_follow(void) {
  char audio[32], on[16];
  audio_lang_now(audio, sizeof audio);
  snprintf(on, sizeof on, "emb:%d", P.forcedOn - 1);
  if (!P.forcedOn || P.subMode != SUB_AUTO_PICKED || strcmp(P.curSub, on) || !*audio)
    return;
  for (int i = 0; i < P.nEmb; i++)
    if (P.emb[i].idx == P.forcedOn - 1 && lang_match(P.emb[i].lang, audio))
      return;
  P.forcedOn = 0;
  subs_clear();
  P.subMode = SUB_SEARCH;
  fprintf(stderr, "[subs] forced: the sound is %s now\n", audio);
  refresh_tray(4);
}
/* the automatic choice in one language: 1 when it decides (a track chosen, or one that may still come), 0 when nothing
   has the language */
static int auto_sub_in(const char *want) {
  /* "Subtitles in the file first": the file's own track in the language wins over any add-on */
  int fileFirst = !strcmp(store_get("subsFileFirst", "false"), "true");
  VidTrack emb[EMB_MAX];
  int nEmb = emb_usable(emb);
  char audio[32];
  audio_lang_now(audio, sizeof audio);
  if (fileFirst) {
    const VidTrack *track = file_first_track(emb, nEmb, want);
    if (track) {
      set_emb_sub(track->idx, SUB_AUTO_PICKED);
      return 1;
    }
    if (wait_for_embedded_sub(!P.embMayGrow) || P.subMode == SUB_INTERIM)
      return 1;
  }
  for (const char *w = want; w; w = subs_lang_after(want, w)) {
    if (P.adxUsePreference && auto_preferred(w))
      return 1;
    if (P.subMode == SUB_INTERIM)
      return 1;
    if (!fileFirst) {
      const VidTrack *track = find_embedded_sub(emb, nEmb, w);
      /* forced lines alone are enough with the sound in that language; with another one the add-ons may have it all */
      if (SB_WINDOWED && track && track_is_partial(track) && !*audio && wait_for_embedded_sub(0))
        return 1; /* (a computer's player may list the sound a moment after the file's head is read) */
      if (track && (!track_is_partial(track) || !*audio || subs_lang_match(audio, w))) {
        int interim = P.adxUsePreference && (P.adxPreferredPending || P.adxRetryAt);
        fprintf(stderr, "[subs] auto: %s -> embedded/%s\n",
                interim ? "waiting for preferred add-on" : "in file", track->lang);
        set_emb_sub(track->idx, interim ? SUB_INTERIM : SUB_AUTO_PICKED);
        return 1;
      }
      if (wait_for_embedded_sub(P.embKnown))
        return 1;
    }
    if (P.adxUsePreference && (P.adxPreferredPending || (P.extLoading && !P.extRetryAt && !P.nExt)))
      return 1;
    for (int i = 0; i < P.nExt; i++)
      if (auto_candidate(&P.ext[i], w)) {
        auto_external(1, &P.ext[i], "external language match");
        return 1;
      }
    if (P.adxUsePreference && P.adxLoading && !P.adxRetryAt)
      return 1;
    for (int i = 0; i < P.nAdx; i++)
      if (auto_candidate(&P.adx[i], w)) {
        auto_external(2, &P.adx[i], "add-on language match");
        return 1;
      }
    /* Pending lists can still supply the exact regional match. */
    if ((P.adxLoading && !P.adxRetryAt) || (P.extLoading && !P.extRetryAt))
      return 1;
  }
  return 0;
}
/* the language of the subtitle remembered for this series, when this episode does not have that same track: the
   viewer reads it, whichever source has it. Not from a forced track (signs only), and only for as long as the add-ons
   are waited for */
static const char *series_sub_lang(void) {
  const TmPick *w = &P.tm.s;
  if (!P.tm.sOn || P.tm.langDone || w->kind == TM_SUB_OFF || w->forced || !w->lang[0])
    return NULL;
  if (!P.tm.waitAt)
    P.tm.waitAt = now_() + 20;
  return w->lang;
}
static void auto_sub(void) {
  P.subNeedWait = 0;
  if (!P.subAutoReady || P.subMode == SUB_MANUAL || P.subMode == SUB_AUTO_PICKED || P.isTrailer)
    return;
  if (tm_auto_sub())
    return;
  const char *mine = series_sub_lang(), *want = want_sub(), *second = store_get("subsLang2", "");
  if (mine && auto_sub_in(mine))
    return;
  if (!*want) {
    auto_forced_sub();
    return;
  }
  if (!auto_sub_needed())
    return;
  if ((!mine || strcmp(mine, want)) && auto_sub_in(want))
    return;
  if (*second && strcmp(second, want) && (!mine || strcmp(mine, second)) && auto_sub_in(second))
    return;
  if (P.subMode != SUB_SEARCH || P.adxRetryAt || P.extRetryAt) /* (a list asked again may still have the language) */
    return;
  VidTrack emb[EMB_MAX];
  int nEmb = emb_usable(emb);
  const VidTrack *part = file_first_track(emb, nEmb, want);
  if (!part && *second)
    part = file_first_track(emb, nEmb, second);
  if (part) { /* nobody has the whole: the forced lines of the file */
    fprintf(stderr, "[subs] auto: only a part, in file -> embedded/%s\n", part->lang);
    set_emb_sub(part->idx, SUB_AUTO_PICKED);
    return;
  }
  auto_forced_sub();
}
/* a trailer's captions (IMDb's or YouTube's): handed over with the trailer, read when the CC button turns them on */
static TrailerSub trSubs[TRAILER_MAX_SUBS], trNext[TRAILER_MAX_SUBS];
static int trSubsN, trNextN;
void player_trailer_subs(const TrailerSub *subs, int n) {
  if (n > TRAILER_MAX_SUBS)
    n = TRAILER_MAX_SUBS;
  if (n < 0 || !subs)
    n = 0;
  if (n)
    memcpy(trNext, subs, n * sizeof *subs);
  trNextN = n;
}
static void on_tr_cues(Cue *cues, int n, void *ud) {
  if (!P.open || (unsigned)(uintptr_t)ud != P.trSubTok || strncmp(P.curSub, "ext:", 4)) {
    subs_free(cues, n);
    return;
  }
  subs_free(P.cues, P.ncues);
  P.cues = cues;
  P.ncues = n;
  SL.wait = 0;
  fprintf(stderr, "[subs] trailer captions: %d lines\n", n);
  if (!n)
    toast(T("Couldn’t load these subtitles"), 3000, NULL);
}
/* one press on (the language the viewer reads, else the first), one press off */
static void cc_toggle(void) {
  if (!trSubsN)
    return;
  if (strcmp(P.curSub, "off")) {
    subs_off();
    return;
  }
  const char *want[WANT_LANGS];
  int nw = want_sub_order(want), pick = -1;
  for (int k = 0; k < nw && pick < 0; k++)
    for (int i = 0; i < trSubsN && pick < 0; i++)
      if (lang_match(trSubs[i].lang, want[k]))
        pick = i;
  if (pick < 0)
    pick = 0;
  snprintf(P.curSub, sizeof P.curSub, "ext:%s", trSubs[pick].url);
  P.pick.list = 0;
  subs_free(P.cues, P.ncues);
  P.cues = NULL;
  P.ncues = 0;
  sub_begin();
  static unsigned trSubToks;
  P.trSubTok = ++trSubToks; /* (counted outside P, which starts at 0 for every trailer) */
  trailer_sub_load(&trSubs[pick], on_tr_cues, (void *)(uintptr_t)P.trSubTok);
}
/* the built-in OpenSubtitles list; no answer: asked again 15, 30 and 45 s later */
static unsigned subtitleRequest;
static void on_subs(SubEntry *subs, int n, int ok, void *ud) {
  if (!P.open || (unsigned)(uintptr_t)ud != P.subReq) {
    free(subs);
    return;
  }
  if (!ok && P.extTry < 3) {
    free(subs);
    P.extRetryAt = now_() + (P.extTry + 1) * 15;
    auto_sub();
    return;
  }
  free(P.ext);
  P.ext = subs;
  P.nExt = n;
  P.extLoading = 0;
  auto_sub();
  refresh_tray(4);
}
/* the addons' lists (the stream's own, every subtitles addon's): each answer replaces the list with all that came so
   far; nothing from anyone: asked again 15, 30 and 45 s later */
static void on_adx(SubEntry *subs, int n, int final, int ok, int preferredPending,
                   const SubFindSource *sources, int nsrc, void *ud) {
  if (!P.open || (unsigned)(uintptr_t)ud != P.adxReq) {
    free(subs);
    return;
  }
  P.adxPreferredPending = preferredPending;
  P.nAdxSources = nsrc;
  if (nsrc)
    memcpy(P.adxSources, sources, nsrc * sizeof *sources);
  if (P.browseProvider > 1) { /* order 0 is the stream's own shortcut, always valid */
    int still = 0;
    for (int i = 0; i < nsrc; i++)
      still |= sources[i].order + 1 == P.browseProvider;
    if (!still)
      P.browseProvider = 0;
  }
  if (final && !ok && !n && P.adxTry < 3 && nsrc) {
    free(subs);
    P.adxRetryAt = now_() + (P.adxTry + 1) * 15;
    auto_sub();
    refresh_tray(4);
    return;
  }
  free(P.adx);
  P.adx = subs;
  if (P.pick.list == 2 && !strncmp(P.curSub, "ext:", 4))
    for (int i = 0; i < n; i++)
      if (!strcmp(P.curSub + 4, subs[i].url)) {
        snprintf(P.pick.addon, sizeof P.pick.addon, "%s", subs[i].addon);
        snprintf(P.pick.lang, sizeof P.pick.lang, "%s", subs[i].lang);
        break;
      }
  P.nAdx = n;
  P.adxLoading = !final;
  auto_sub();
  refresh_tray(4);
}
static int hashable(const char *u) {
  return !strncmp(u, "http", 4) && !strstr(u, ".m3u8");
}
static int builtin_subs_on(void) {
  return strcmp(store_get("subsOpenSubtitles", "true"), "false") != 0;
}
static void fill_sub_query(SubQuery *q) {
  memset(q, 0, sizeof *q);
  snprintf(q->type, sizeof q->type, "%s", P.type);
  snprintf(q->vid, sizeof q->vid, "%s", P.vid);
  snprintf(q->url, sizeof q->url, "%s", P.url);
  snprintf(q->filename, sizeof q->filename, "%s", P.st.filename);
  subs_filename_from_url(P.st.url[0] ? P.st.url : P.url, q->filename, sizeof q->filename);
  snprintf(q->hash, sizeof q->hash, "%s", P.st.hash);
  q->size = P.st.size > 0 ? P.st.size : P.size;
  q->hashable = hashable(P.url);
  q->skipOpenSubtitles = !builtin_subs_on();
}
static char artName[256], artPoster[512], artBg[512],
    artLogo[512]; /* the next play's title and pictures as handed over (a phone's) */
static SubEntry castSubs[16];
static int castSubsN = -1; /* the next play's subtitles as a phone sent them (-1: none sent) */
static void load_ext_subs(int n) {
  if (!P.type[0] || !P.vid[0] || P.isTrailer)
    return;
  if (castSubsN >= 0) {
    int k = castSubsN;
    castSubsN = -1;
    SubEntry *l = calloc(16, sizeof *l);
    memcpy(l, castSubs, sizeof castSubs);
    for (int i = 0; i < k; i++)
      subs_lang_canon(castSubs[i].lang, l[i].lang, sizeof l[i].lang);
    P.subReq = ++subtitleRequest;
    on_subs(l, k, 1, (void *)(uintptr_t)P.subReq);
    return;
  } /* cast: the phone's own list; a file's: those beside it */
  if (P.fileKey[0])
    return; /* (its name is told to nobody) */
  if (getenv("SB_PLAY_SUBS")) {
    SubEntry *l = calloc(16, sizeof *l);
    int k = 0;
    char b[4096];
    snprintf(b, sizeof b, "%s", getenv("SB_PLAY_SUBS")); /* development: "url,url,..." as the external list */
    char *tokenState = NULL;
    for (char *u = strtok_r(b, ",", &tokenState); u && k < 16; u = strtok_r(NULL, ",", &tokenState)) {
      snprintf(l[k].lang, sizeof l[k].lang, "eng");
      snprintf(l[k].name, sizeof l[k].name, "English");
      snprintf(l[k].url, sizeof l[k].url, "%s", u);
      l[k].n = k + 1;
      l[k].from = SUB_FALLBACK;
      k++;
    }
    P.subReq = ++subtitleRequest;
    on_subs(l, k, 1, (void *)(uintptr_t)P.subReq);
    return;
  }
  if (!builtin_subs_on() || live_tv()) { /* (nobody has a file for a broadcast) */
    P.extLoading = 0;
    return;
  }
  P.extLoading = 1;
  P.extTry = n;
  P.subReq = ++subtitleRequest;
  subs_list(P.type, P.vid, on_subs, (void *)(uintptr_t)P.subReq);
}
static void load_addon_subs(int n) {
  if (!P.type[0] || !P.vid[0] || P.isTrailer || P.fileKey[0] || live_tv() || getenv("SB_PLAY_SUBS"))
    return;
  const char *preferred = store_get("subsProvider", "");
  P.adxUsePreference = !!*preferred;
  P.adxTry = n;
  P.adxReq = ++subtitleRequest;
  if (!n) /* a retry keeps the provider pane the viewer is in; on_adx drops it if that provider is gone */
    P.browseProvider = 0;
  SubQuery q;
  fill_sub_query(&q);
  SubEntry *own = NULL;
  int nown = sb_stream_subs(&P.st, &own);
  P.adxLoading = 1;
  subs_find(&q, own, nown, preferred, on_adx, (void *)(uintptr_t)P.adxReq);
  free(own);
}
/* the file's subtitle tracks: read from the stream itself when it is a Matroska file (named, styled, delayed like the
   others: listed as soon as its head is read, their lines follow); else the ones the TV's pipeline reports, which it
   draws itself (their numbers are the same: the order among the file's subtitle tracks). Asked every second until
   settled; the tray is redrawn only when the list changes */
static void load_emb_tracks(void) {
  int st = mkv ? mkv_state(mkv) : MKV_FALLBACK;
  unsigned sig = 0;
  for (int i = 0; i < P.nEmb; i++)
    sig = sig * 31 + (unsigned)P.emb[i].idx + 7;
  sig = sig * 3 + (unsigned)P.nEmb + (unsigned)P.embKnown * 101;
  if (mkv && st != MKV_FALLBACK && !mkv_listed(mkv)) {
    P.embMayGrow = 1;
    return; /* the file's head is still being read */
  }
  if (mkv && st != MKV_FALLBACK) {
    MkvTrack t[EMB_MAX];
    int n = mkv_tracks(mkv, t, EMB_MAX), k = 0;
    for (int i = 0; i < n && k < EMB_MAX; i++) {
      if (!t[i].text)
        continue;
      embKind[k] = strstr(t[i].codec, "ASS") || strstr(t[i].codec, "SSA") ? 2 : 1;
      VidTrack *v = &P.emb[k++];
      memset(v, 0, sizeof *v);
      snprintf(v->lang, sizeof v->lang, "%s", t[i].lang);
      snprintf(v->name, sizeof v->name, "%s", t[i].name);
      v->idx = t[i].n;
      v->forced = t[i].forced;
    }
    /* the tracks of pictures after those of text (which are chosen first, and can be styled), when the platform's
       player has them too, at the same place in its list. That list can come after the file's head */
    VidTrack tv[EMB_MAX];
    int ntv = video_text_tracks(tv, EMB_MAX), waits = 0;
    for (int i = 0; i < n && k < EMB_MAX; i++) {
      int pic = t[i].text ? -1 : picture_codec(t[i].codec);
      if (pic < 0)
        continue;
      const VidTrack *has = NULL;
      for (int j = 0; j < ntv && !has; j++)
        if (tv[j].idx == t[i].n && picture_codec(tv[j].codec) == pic)
          has = &tv[j];
      waits |= !has && ntv != VID_TEXT_TRACKS_UNSUPPORTED;
      if (!has)
        continue;
      embKind[k] = EMB_PICTURE + pic;
      VidTrack *v = &P.emb[k++];
      memset(v, 0, sizeof *v);
      snprintf(v->lang, sizeof v->lang, "%s", t[i].lang);
      snprintf(v->name, sizeof v->name, "%s", t[i].name);
      v->idx = t[i].n;
      v->forced = t[i].forced;
    }
    P.nEmb = k;
    P.embKnown = 1;
    P.mkvTracksOk = 1;
    P.embMayGrow = waits && !video_live();
  } else {
    int n = video_text_tracks(P.emb, EMB_MAX);
    P.embMayGrow = n != VID_TEXT_TRACKS_UNSUPPORTED;
    P.nEmb = P.embMayGrow ? n : 0;
    memset(embKind, 0, sizeof embKind);
    P.mkvTracksOk = 0;
    if (!P.embMayGrow || P.nEmb || video_live())
      P.embKnown = 1;
  }
  unsigned sig2 = 0;
  for (int i = 0; i < P.nEmb; i++)
    sig2 = sig2 * 31 + (unsigned)P.emb[i].idx + 7;
  sig2 = sig2 * 3 + (unsigned)P.nEmb + (unsigned)P.embKnown * 101;
  if (sig2 != sig)
    fprintf(stderr, "[subs] %d embedded track(s) %s\n", P.nEmb, P.mkvTracksOk ? "read from the file" : "from the TV");
  if (P.subMode == SUB_SEARCH)
    auto_sub();
  if (sig2 != sig)
    refresh_tray(4);
}

/* ---- Auto-sync: the subtitle on (a downloaded one) lined up with the file's own subtitle tracks, read near the
   playhead by the Matroska reader (any language: only when lines are spoken matters). They are waited for while they
   are being read (a P2P stream brings them in as its pieces arrive), up to 45 s; the matching then runs on a thread of
   its own (core/subsync). The answer applies to the lines' original times (running it again never adds up), the delay
   goes back to 0, Reset undoes it. This TV hands its sound to the screen's own decoder, so there is no audio to match
   against: a file with no text tracks (most HTTP and debrid files) is matched against another subtitle made for this
   file instead, found and read by the job itself; nothing of the kind: nothing to sync against. ---- */
static struct {
  SubSync *job;
  int phase; /* 0 idle, 1 waiting for the reference, 2 matching */
  int stage;
  double t0, nextAt, center;
  char st[160];
  double *base;
  int nbase;
  int quiet, autoWant;
  unsigned autoTok;
  double autoAt; /* quiet: the check of a subtitle the app chose by itself, unseen unless it fixes something */
} SY;
static void sync_stop(int keepTimes) {
  if (SY.job) {
    subsync_drop(SY.job);
    SY.job = NULL;
  }
  SY.phase = 0;
  SY.st[0] = 0;
  SY.quiet = 0;
  if (!keepTimes) {
    free(SY.base);
    SY.base = NULL;
    SY.nbase = 0;
  }
}
/* the same lines read again (another code page): the times an Auto-sync set are copied onto them, line for line, so
   the sync and its Reset stay. 1 when they were (the caller keeps the sync's original times) */
static int sync_carry(Cue *cues, int n) {
  if (!SY.base || SY.nbase != P.ncues || n != P.ncues)
    return 0;
  for (int i = 0; i < n; i++)
    if (cues[i].s != SY.base[2 * i] || cues[i].e != SY.base[2 * i + 1])
      return 0; /* not the same lines' times (the file changed meanwhile): the new ones stand, Reset has none to go back to */
  for (int i = 0; i < n; i++) {
    cues[i].s = P.cues[i].s;
    cues[i].e = P.cues[i].e;
  }
  cueTimesGen++;
  return 1;
}
/* the check the app makes by itself, not made yet for the subtitle's token was: it follows the same subtitle read again
   (made once the new lines are in) */
static void sync_auto_follow(unsigned was) {
  if (SY.autoWant && SY.autoTok == was)
    SY.autoTok = SL.tok;
}
/* 0: no check under way; 1: the app's own (quiet); 2: the viewer's */
static int sync_running(void) {
  return SY.phase ? (SY.quiet ? 1 : 2) : 0;
}
static void sync_run(void);
static void sync_restart(int was) {
  if (was == 1) { /* the app's own check: made again, quietly, once the new lines have settled */
    SY.autoWant = 1;
    SY.autoTok = SL.tok;
    SY.autoAt = now_();
  } else if (was == 2)
    sync_run(); /* the viewer's: started again, as if pressed */
}
static void sync_end(const char *why) {
  if (SY.job) {
    subsync_drop(SY.job);
    SY.job = NULL;
  }
  SY.phase = 0;
  if (!SY.quiet)
    snprintf(SY.st, sizeof SY.st, "%s", why);
  fprintf(stderr, "[subsync] %s%s\n", SY.quiet ? "(by itself) " : "", why);
  SY.quiet = 0;
  refresh_tray(4);
}
static void sync_undo(void) { /* Reset: the lines' own times again */
  if (SY.base && SY.nbase == P.ncues) {
    for (int i = 0; i < P.ncues; i++) {
      P.cues[i].s = SY.base[2 * i];
      P.cues[i].e = SY.base[2 * i + 1];
    }
    cueTimesGen++;
  }
  SY.autoWant = 0; /* nor does the app's own check come back later */
  sync_stop(0);
}
static void sync_run(void) {
  if (SY.phase && SY.quiet) {
    SY.quiet = 0;
    snprintf(SY.st, sizeof SY.st, "%s",
             SY.phase == 2 ? (SY.stage ? T("Looking for a matching subtitle…") : T("Syncing…")) : T("Syncing…"));
    refresh_tray(4);
    return;
  } /* the check the app was making by itself: now shown */
  if (SY.phase) {
    sync_stop(1);
    refresh_tray(4);
    return;
  } /* pressed again while it runs: it stops */
  if (strncmp(P.curSub, "ext:", 4) || P.isTrailer)
    return;
  SY.autoWant = 0; /* the viewer's own sync: the app's check, still to come, is not made after it */
  SY.phase = 1;
  SY.t0 = now_();
  SY.nextAt = 0;
  SY.center = video_time();
  snprintf(SY.st, sizeof SY.st, "%s", T("Syncing…"));
  refresh_tray(4);
  fprintf(stderr, "[subsync] asked at %.0f s\n", SY.center);
}
/* the subtitle's lines with their original times (not the ones a sync before set), for the job to copy */
static Cue *sync_xs(void) {
  Cue *xs = malloc((size_t)(P.ncues ? P.ncues : 1) * sizeof *xs);
  if (!xs)
    return NULL;
  int orig = SY.base && SY.nbase == P.ncues;
  for (int i = 0; i < P.ncues; i++) {
    xs[i] = P.cues[i];
    if (orig) {
      xs[i].s = SY.base[2 * i];
      xs[i].e = SY.base[2 * i + 1];
    }
  }
  return xs;
}
static const char *sync_wait_txt(int stage) {
  return stage ? T("Looking for a matching subtitle…") : T("Syncing…");
}
/* no text track to match against: every other subtitle listed for this video goes to the job, which keeps those made
   for this file (by hash, carried by the stream, by file name) and asks OpenSubtitles with the file's hash */
static void sync_by_ref(const char *why) {
  int cap = P.nExt + P.nAdx, n = 0;
  SyncRef *rs = calloc((size_t)(cap ? cap : 1), sizeof *rs);
  if (!rs) {
    sync_end(T("Couldn’t sync"));
    return;
  }
  for (int l = 1; l <= 2; l++) {
    const SubEntry *L = l == 1 ? P.ext : P.adx;
    int nl = l == 1 ? P.nExt : P.nAdx;
    for (int i = 0; i < nl; i++) {
      const SubEntry *e = &L[i];
      if (sub_is(l, e))
        continue;
      SyncRef *r = &rs[n++];
      snprintf(r->url, sizeof r->url, "%s", e->url);
      snprintf(r->lang, sizeof r->lang, "%s", e->lang);
      snprintf(r->rel, sizeof r->rel, "%s", e->rel[0] ? e->rel : e->label);
      snprintf(r->from, sizeof r->from, "%s", e->addon);
      r->hm = e->hm;
      r->own = e->from == SUB_STREAM;
      r->fps = e->fps;
    }
  }
  SubQuery q;
  fill_sub_query(&q);
  if (!q.hash[0])
    subs_hash_of(P.url, q.hash, &q.size);
  q.fps = video_fps();
  int canHash = !q.skipOpenSubtitles && (q.hash[0] || q.hashable) && q.type[0] && q.vid[0];
  fprintf(stderr, "[sync] %s: another subtitle made for this file as the reference (%d listed, hash %s)\n", why, n,
          q.hash[0] ? q.hash
          : canHash ? "to work out"
                    : "unknown");
  if (!n && !canHash) {
    free(rs);
    sync_end(T("Nothing to sync against"));
    return;
  }
  Cue *xs = sync_xs();
  if (!xs) {
    free(rs);
    sync_end(T("Couldn’t sync"));
    return;
  }
  SY.job = subsync_start_ref(xs, P.ncues, SY.center, &q, P.curSub + 4, P.pick.list ? P.pick.lang : "", rs, n);
  free(xs);
  free(rs); /* (it keeps its own copies) */
  if (!SY.job) {
    sync_end(T("Couldn’t sync"));
    return;
  }
  SY.phase = 2;
  SY.stage = 1;
  if (!SY.quiet)
    snprintf(SY.st, sizeof SY.st, "%s", sync_wait_txt(1));
  refresh_tray(4);
}
static void sync_auto_arm(void) {
  if (!P.nEmb && !P.isTrailer) {
    SY.autoWant = 1;
    SY.autoTok = SL.tok;
    SY.autoAt = now_();
  }
} /* (a file with subtitles of its own has them chosen instead) */
/* the subtitle the app chose by itself at the start, for a file with no subtitles of its own: checked once its lines
   are in and the lists have answered (or 15 s on), quietly; lined up only when clearly out (half a second or more, or
   the wrong speed) and the viewer has set no delay, then said in a toast */
static void sync_auto_tick(void) {
  if (!SY.autoWant || SY.phase)
    return;
  if (!strcmp(store_get("subsAutoSync", "true"), "false")) { /* Settings > Subtitles: the app's own check is off */
    SY.autoWant = 0;
    return;
  }
  if (SL.tok != SY.autoTok || strncmp(P.curSub, "ext:", 4) || P.isTrailer || P.subDelay != 0) {
    SY.autoWant = 0;
    return;
  } /* another choice since, or a delay of the viewer's */
  if (!P.ncues || SL.wait || now_() - SY.autoAt < 3 || ((P.extLoading || P.adxLoading) && now_() - SY.autoAt < 15))
    return;
  SY.autoWant = 0;
  SY.quiet = 1;
  SY.phase = 1;
  SY.t0 = now_();
  SY.nextAt = 0;
  SY.center = video_time();
  fprintf(stderr, "[sync] checking the subtitle chosen at the start, by itself (at %.0f s)\n", SY.center);
}
static void sync_tick(void) {
  sync_auto_tick();
  if (!SY.phase)
    return;
  if (SY.phase == 2) {
    SyncResult r;
    if (!subsync_poll(SY.job, &r)) {
      int sg = subsync_stage(SY.job);
      if (sg != SY.stage) {
        SY.stage = sg;
        if (!SY.quiet) {
          snprintf(SY.st, sizeof SY.st, "%s", sync_wait_txt(sg));
          refresh_tray(4);
        }
      }
      return;
    }
    subsync_drop(SY.job);
    SY.job = NULL;
    if (r.st == SYNC_NOREF) {
      sync_end(T("Nothing to sync against"));
      return;
    }
    if (r.st == SYNC_NOSUB) {
      sync_end(T("Couldn’t sync"));
      return;
    }
    if (r.st != SYNC_OK) {
      sync_end(T("Not sure: unchanged"));
      return;
    }
    double at = video_time(),
           sh = at * (r.f - 1) + r.d; /* the shift where it is watched (a speed fix moves it along the film) */
    if (SY.quiet && (P.subDelay != 0 || (fabs(sh) < 0.5 && fabs(r.f - 1) < 0.0005))) {
      fprintf(stderr, "[sync] (by itself) %s: left as it is\n",
              P.subDelay != 0 ? "a delay was set meanwhile" : "already in sync");
      sync_end("");
      return;
    }
    if (!SY.base || SY.nbase != P.ncues) {
      free(SY.base);
      SY.base = malloc((size_t)(P.ncues ? P.ncues : 1) * 2 * sizeof *SY.base);
      SY.nbase = SY.base ? P.ncues : 0;
      for (int i = 0; i < SY.nbase; i++) {
        SY.base[2 * i] = P.cues[i].s;
        SY.base[2 * i + 1] = P.cues[i].e;
      }
    }
    if (!SY.base) {
      sync_end(T("Couldn’t sync"));
      return;
    }
    for (int i = 0; i < P.ncues; i++) {
      P.cues[i].s = SY.base[2 * i] * r.f + r.d;
      P.cues[i].e = SY.base[2 * i + 1] * r.f + r.d;
    }
    cueTimesGen++;
    P.subDelay = 0;
    char n[24];
    snprintf(n, sizeof n, "%s%.1f", sh >= 0 ? "+" : "", sh);
    char st[160];
    snprintf(st, sizeof st, "%s %s%s%s", T("Synced"), T1("{n} s", "n", n), fabs(r.f - 1) > 0.001 ? "  ·  " : "",
             fabs(r.f - 1) > 0.001 ? T("speed fixed") : "");
    int q = SY.quiet;
    SY.quiet = 0;
    sync_end(st);
    toast(q ? T1("Subtitles synced {n} s", "n", n) : SY.st, 3000, NULL);
    return;
  }
  if (now_() < SY.nextAt)
    return;
  SY.nextAt = now_() + 0.5;
  /* waiting for the file's own lines near the playhead */
  int st = mkv ? mkv_state(mkv) : MKV_FALLBACK, listed = mkv && st != MKV_FALLBACK && mkv_listed(mkv);
  if (st == MKV_FALLBACK) {
    sync_by_ref("not a file whose tracks can be read");
    return;
  }
  MkvTrack tr[EMB_MAX];
  int nt = listed ? mkv_tracks(mkv, tr, EMB_MAX) : 0, ntext = 0;
  double lo = SY.center - SYNC_BEHIND_S, hi = SY.center + SYNC_AHEAD_S;
  int best = -1, bestN = 0;
  for (int i = 0; i < nt; i++) {
    if (!tr[i].text)
      continue;
    ntext++;
    int c = mkv_lines_in(mkv, tr[i].n, lo, hi, NULL, 0, NULL, 0);
    if (c > bestN) {
      bestN = c;
      best = tr[i].n;
    }
  }
  if (listed && !ntext) {
    sync_by_ref("no text track in the file");
    return;
  } /* the file has no text tracks at all */
  if (bestN >= 12) {
    int cap = bestN < 3000 ? bestN : 3000, tcap = cap * 96;
    MkvLine *ml = malloc((size_t)cap * sizeof *ml);
    char *tb = malloc((size_t)tcap);
    SyncLine *rl = malloc((size_t)cap * sizeof *rl);
    Cue *xs = sync_xs();
    if (!ml || !tb || !rl || !xs) {
      free(ml);
      free(tb);
      free(rl);
      free(xs);
      sync_end(T("Couldn’t sync"));
      return;
    }
    int k = mkv_lines_in(mkv, best, lo, hi, ml, cap, tb, tcap);
    if (k > cap)
      k = cap;
    for (int i = 0; i < k; i++) {
      rl[i].s = ml[i].s;
      rl[i].e = ml[i].e;
      rl[i].t = ml[i].t;
    }
    fprintf(stderr, "[subsync] reference: track #%d, %d lines near %.0f s after %.1f s\n", best, bestN, SY.center,
            now_() - SY.t0);
    SY.job = subsync_start(xs, P.ncues, rl, k, SY.center);
    free(ml);
    free(tb);
    free(rl);
    free(xs); /* (it keeps its own copies) */
    if (!SY.job) {
      sync_end(T("Couldn’t sync"));
      return;
    }
    SY.phase = 2;
    return;
  }
  /* its own tracks are the best reference by far: while they are being read keep waiting, up to 45 s */
  double limit = listed && st == MKV_HARVESTING ? 45 : 12;
  if (now_() - SY.t0 > limit) {
    fprintf(stderr, "[subsync] reference: %d lines near %.0f s after %.0f s\n", bestN, SY.center, now_() - SY.t0);
    if (ntext)
      sync_end(T("Still reading the film’s subtitles: try again in a minute"));
    else
      sync_by_ref("the file's tracks were not read in time");
  }
}

/* ---- audio ---- */
#define FILE_AUDIO_ID 1000
typedef struct {
  MkvAudio file[AUDIO_MAX];
  VidTrack native[AUDIO_MAX];
  int nFile, nNative;
  int map[AUDIO_MAX]; /* file ordinal to position in native[], -1 if absent or ambiguous */
} AudioTracks;

static void sound_changed(void) {
  forced_follow();
  if (P.subMode == SUB_SEARCH)
    auto_sub(); /* (Forced subtitles: the sound's language is known now) */
}
static void set_audio(int i, int fileOrd) {
  P.curAud = i;
  P.audioFilePick = fileOrd + 1;
  P.autoAudDone = 1;
  P.dts.pickAlt = P.dts.lateList = P.dts.noAlt = 0; /* (a track picked: no other chosen after a fallback) */
  P.dts.warned = 0;
  video_select_audio(i);
  if (P.dts.nativeOrd) {
    P.dts.nativeOrd = 0;
    video_play();
  }
  P.infoKey[0] = 0;
  sound_changed();
}
static int dts_allowed(int kind) { /* (DTS and TrueHD set to Off in Settings > Audio are left to the TV) */
  return kind == 2 ? !best_truehd_mode() : (kind == 1 && best_dts_mode() != 2);
}
static int aud_convert_needed(int kind) {
  int mode = best_dts_mode();
  return kind == 2 ? !best_truehd_mode()
                   : (kind == 1 && mode != 2 && (mode == 1 || best_learned("dts") == 0 || getenv("SB_DTS_CONVERT")));
}
#if SB_TPK
static void audio_map_languages(AudioTracks *a) {
  /* Some Tizen TVs report extra entries. Match a language only when both lists identify a single track. */
  for (int i = 0; i < a->nFile; i++) {
    const char *lang = a->file[i].lang;
    if (a->map[i] >= 0 || !*lang || !strcasecmp(lang, "und"))
      continue;
    int seen = 0;
    for (int k = 0; k < a->nFile; k++)
      seen += lang_match(lang, a->file[k].lang);
    if (seen != 1)
      continue;
    int match = -1;
    seen = 0;
    for (int j = 0; j < a->nNative; j++)
      if (lang_match(lang, a->native[j].lang)) {
        match = j;
        seen++;
      }
    if (seen != 1 || !audio_matches(&a->file[i], &a->native[match]))
      continue;
    int taken = 0;
    for (int k = 0; k < a->nFile; k++)
      taken |= a->map[k] == match;
    if (!taken)
      a->map[i] = match;
  }
}
#endif
static void audio_read(AudioTracks *a) {
  a->nFile = mkv_audio_tracks(mkv, a->file, AUDIO_MAX);
  a->nNative = P.dts.conv ? 0 : video_audio_tracks(a->native, AUDIO_MAX);
  if (!a->nFile && P.dts.nOriginal) {
    a->nFile = P.dts.nOriginal;
    for (int i = 0; i < a->nFile; i++) {
      const VidTrack *v = &P.dts.original[i];
      MkvAudio *t = &a->file[i];
      *t = (MkvAudio){ .channels = v->channels };
      snprintf(t->codec, sizeof t->codec, "%s", v->codec);
      snprintf(t->name, sizeof t->name, "%s", v->name);
      snprintf(t->lang, sizeof t->lang, "%s", v->lang);
    }
  }
  for (int i = 0; i < a->nFile; i++)
    a->map[i] = -1;
  if (!a->nNative)
    return;
  if (a->nNative == a->nFile) {
    audmap_same_count(a->file, a->native, a->nFile, a->map);
    return;
  }
  if (a->nNative > a->nFile) {
#if SB_TPK
    audio_map_languages(a);
#endif
    return;
  }
  /* The pipeline keeps the file's order but can omit tracks. A mapping is safe when the earliest and
     latest possible matches agree. The file ordinal is used when the converter reads the source. */
  int first[AUDIO_MAX], i = 0;
  for (int j = 0; j < a->nNative; j++) {
    while (i < a->nFile && !audio_matches(&a->file[i], &a->native[j]))
      i++;
    if (i == a->nFile) {
#if SB_TPK
      audio_map_languages(a);
#endif
      return;
    }
    first[j] = i++;
  }
  i = a->nFile - 1;
  for (int j = a->nNative - 1; j >= 0; j--) {
    while (!audio_matches(&a->file[i], &a->native[j]))
      i--;
    if (i == first[j])
      a->map[i] = j;
    i--;
  }
#if SB_TPK
  audio_map_languages(a);
#endif
}
/* the languages to look for among the file's tracks, best first: the wanted one, its Portuguese partner (pob / por),
   the next one (Force original language: the default), its partner. Fixed for this playback the first time asked, so
   an original language that comes in later never switches the sound mid-film */
static int want_order(const char *out[WANT_LANGS]) {
  if (!P.langsSet) {
    audiolang_for(P.type, P.id, P.langPri, P.langFb);
    snprintf(P.langFb2, sizeof P.langFb2, "%s", P.langPri[0] || P.langFb[0] ? store_get("defaultAudioTrack2", "") : "");
    P.langsSet = 1;
  }
  int n = 0;
  const char *three[3] = { P.langPri, P.langFb, P.langFb2 }; /* (the last: Secondary Audio Language) */
  for (int k = 0; k < 3; k++) {
    if (!three[k][0])
      continue;
    out[n++] = three[k];
    const char *f = subs_lang_fallback(three[k]);
    if (f)
      out[n++] = f;
  }
  return n;
}
/* how much a track is wanted, for every place that picks one: this series' own track (its language, its label among
   those) above everything, then the app's languages in their order (a language always above the file's own default
   flag, def), then the flag alone; 0 when none of those, -1 for a commentary or a description of the picture. The order
   of the app's languages is never changed by what a series remembers: a track of neither stays where it was */
static int audio_rank(const char *const *want, int nw, const char *lang, const char *name, int def) {
  const char *said = subs_track_lang(lang, name); /* (a file may only name its tracks) */
  tm_load();
  const TmCand candidate = { lang, name, NULL, 0 };
  int own = P.tm.aOn ? tm_match_score(&P.tm.a, &candidate) : 0;
  if (own && (own > 1 || !track_is_comment(name))) /* (a commentary only by its own label) */
    return 2 * WANT_LANGS + 2 * own + def;
  if (track_is_comment(name))
    return -1; /* (below every other track, flagged as the default or not) */
  for (int k = 0; k < nw; k++)
    if (lang_match(said, want[k]))
      return 2 * (WANT_LANGS - k) + def;
  return def;
}
/* "Subtitles only if needed" (Settings > Subtitles): a file that plays in the viewer's own language (Preferred Audio
   Language) gets no default subtitles, only a forced track in it ("Forced subtitles"). The other languages the sound
   may be in (Secondary Audio Language, the original one, what this series remembers) are heard, but read along with.
   1: go on and choose the default subtitles; 0: no more to do now. The tracks are not listed at once: asked again
   until they are, and 15 s into the picture without a list the subtitles are chosen as they always were */
static int auto_sub_needed(void) {
  if (strcmp(store_get("subsNeeded", "false"), "true") || !audiolang_auto())
    return 1;
  const char *want[WANT_LANGS];
  int nw = want_order(want);
  if (!nw)
    return 1;
  AudioTracks a;
  audio_read(&a);
  if (!a.nFile && !a.nNative) {
    if (P.liveT0 && now_() - P.liveT0 > 15)
      return 1;
    P.subNeedWait = 1;
    return 0;
  }
  const char *heard = "", *own = P.langFb[0] ? P.langFb : P.langPri; /* (Force original language: the default is next) */
  int score = 0;
  for (int i = 0; i < a.nFile + a.nNative; i++) { /* (the track auto_audio and dts_tick go for) */
    const MkvAudio *f = i < a.nFile ? &a.file[i] : NULL;
    const VidTrack *v = f ? NULL : &a.native[i - a.nFile];
    int rank = f ? audio_rank(want, nw, f->lang, f->name, f->def) : audio_rank(want, nw, v->lang, v->name, 0);
    if (rank > score) {
      score = rank;
      heard = f ? subs_track_lang(f->lang, f->name) : subs_track_lang(v->lang, v->name);
    }
  }
  int needed = !lang_match(heard, own) && !lang_match(heard, subs_lang_fallback(own));
  if (!P.subNeedSaid++)
    fprintf(stderr, "[subs] only if needed: sound in %s, own language %s: %s\n", *heard ? heard : "another language", own,
            needed ? "needed" : "not needed");
  if (!needed)
    auto_forced_sub(); /* (it waits for the embedded list by itself) */
  return needed;
}
static int audio_file_default(const AudioTracks *a) {
  const char *want[WANT_LANGS];
  int nw = want_order(want);
  int pick = 0, score = -1;
  for (int i = 0; i < a->nFile; i++) {
    int rank = audio_rank(want, nw, a->file[i].lang, a->file[i].name, a->file[i].def);
    if (rank > score) {
      score = rank;
      pick = i;
    }
  }
  return pick;
}
static int audio_native_current(void) {
  return P.curAud >= 0 ? P.curAud : video_audio_current();
}
static int audio_file_current(const AudioTracks *a) {
  if (P.dts.conv)
    return P.dts.convOrd;
  if (P.dts.nativeOrd)
    return P.dts.nativeOrd - 1;
  if (P.audioFilePick)
    return P.audioFilePick - 1;
  if (!P.autoAudDone && !SB_WINDOWED && !P.isTrailer)
    return audio_file_default(a);
  int sel = audio_native_current();
  for (int i = 0; i < a->nFile; i++)
    if (a->map[i] >= 0 && a->native[a->map[i]].idx == sel)
      return i;
  return -1;
}
/* the language of the sound playing (the one about to be chosen, before it is), "" when not known */
static void audio_lang_now(char *out, size_t cap) {
  AudioTracks a;
  audio_read(&a);
  int f = audio_file_current(&a), sel = audio_native_current();
  const char *lang = f >= 0 && f < a.nFile ? subs_track_lang(a.file[f].lang, a.file[f].name) : "";
  for (int i = 0; !*lang && i < a.nNative; i++)
    if (a.native[i].idx == sel)
      lang = subs_track_lang(a.native[i].lang, a.native[i].name);
  snprintf(out, cap, "%s", lang);
}
static void aud_format(const char *codec, int channels, char *out, size_t cap) {
  char c[32], ch[16] = "";
  snprintf(c, sizeof c, "%s", aud_codec_name(codec));
  if (!strcasecmp(c, "TRUEHD"))
    snprintf(c, sizeof c, "TrueHD");
  else
    for (char *p = c; *p; p++)
      *p = (char)toupper((unsigned char)*p);
  if (channels == 6 || channels == 8)
    snprintf(ch, sizeof ch, "%d.1", channels - 1);
  else if (channels == 1 || channels == 2)
    snprintf(ch, sizeof ch, "%d.0", channels);
  else if (channels > 0)
    snprintf(ch, sizeof ch, "%d ch", channels);
  snprintf(out, cap, "%s%s%s", c, c[0] && ch[0] ? " " : "", ch);
}
static void aud_label(const VidTrack *t, char *out, size_t cap) {
  aud_format(t->codec, t->channels, out, cap);
}
#if SB_AUDIO_DELAY
/* the languages auto_audio will look for, for the player to begin with that track (it still has the last word: names
   and what is remembered for the series count there) */
static void audio_langs(char *out, size_t cap) {
  out[0] = 0;
  if (P.isTrailer)
    return;
  tm_load();
  const char *want[6];
  int n = 0;
  if (P.tm.aOn && P.tm.a.lang[0])
    want[n++] = P.tm.a.lang;
  if (!strcmp(store_get("enableDefaultAudioTrack", "true"), "true")) {
    int was = P.langsSet, nw = want_order(want + n);
    P.langsSet = was; /* (a guess: the title's own language may still come in before the picture, and counts then) */
    n += nw;
    if (nw && SB_WINDOWED)
      want[n++] = "eng";
  }
  for (int i = 0; i < n; i++)
    if (want[i][strspn(want[i], "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")] == 0) {
      size_t l = strlen(out);
      snprintf(out + l, cap - l, "%s%s", l ? "," : "", want[i]);
    }
}
#endif
static void auto_audio(void) {
  tm_load();
  int automatic = !strcmp(store_get("enableDefaultAudioTrack", "true"), "true");
  if (P.autoAudDone || P.dts.conv || P.dts.nativeOrd || P.dts.pickAlt || /* (after a fallback dts_tick chooses) */
      (!automatic && !P.tm.aOn))
    return;
  if (!SB_WINDOWED && (video_audio_unsupported() || (mkv && (mkv_listed(mkv) || mkv_state(mkv) != MKV_FALLBACK))))
    return; /* dts_tick uses the file's tracks, including any the TV omits */
  const char *want[WANT_LANGS];
  int nw = automatic ? want_order(want) : 0; /* (Auto audio track off: only this series' own track is chosen) */
  if (!nw && !P.tm.aOn)
    return;
  VidTrack ts[AUDIO_MAX];
  int n = video_audio_tracks(ts, AUDIO_MAX), best = -1, score = 0;
  for (int i = 0; i < n; i++) {
    int rank = audio_rank(want, nw, ts[i].lang, ts[i].name, 0);
    if (!rank && nw && SB_WINDOWED && lang_match(subs_track_lang(ts[i].lang, ts[i].name), "eng"))
      rank = 1; /* (below every wanted language) */
    if (rank > score) {
      score = rank;
      best = i;
    }
  }
  if (best >= 0)
    set_audio(ts[best].idx, -1);
}
static int aud_copyable(const char *codec) {
  static const char *const formats[] = { "AC3", "EAC3", "AAC", "DTS", "TRUEHD", "MPEG/L3", "MPEG/L2", "MP3", "MP2" };
  codec = aud_codec_name(codec);
  for (size_t i = 0; i < sizeof formats / sizeof formats[0]; i++)
    if (!strncasecmp(codec, formats[i], strlen(formats[i])))
      return 1;
  return 0;
}
static int dv7_wanted(void);
static const char *audio_error(void) {
  return T("This TV can’t play this video’s sound (DTS or TrueHD)");
}
static double audio_position(void) {
  if (P.dts.conv == 1)
    return P.dts.convAt;
  if (video_has_media() && P.didResume) {
    double at = video_time();
    if (P.loadAt > 0 && at < P.loadAt - 30)
      at = P.loadAt; /* (asked at the load, the first position not reported yet: the place is the one asked) */
    return at > 0 ? at : -1;
  }
  return P.startAt;
}
static void audio_reload_at(double at) {
  P.startAt = at;
  P.live = 0;
  P.liveT0 = 0;
  P.didResume = 0;
  P.loadAt = 0; /* (this load carries no place: try_resume jumps to P.startAt) */
  P.curAud = -1;
  P.infoKey[0] = 0;
}
static void audio_open_conversion(void) {
  if (P.r81.on) { /* (#81: the file has Cues, only out of LG's reach; one stream, never segments) */
    hls_conv_start(P.url, P.dts.convOrd, HC_CONTINUOUS | (P.dts.copyA ? HC_COPYAUDIO : 0));
    return;
  }
  hls_conv_start(P.url, P.dts.convOrd,
                 (mkv_has_index(mkv) == 0 ? HC_NOINDEX : 0) | (P.dts.dv == 7 ? HC_DV81 : 0) |
                     (P.dts.copyA ? HC_COPYAUDIO : 0));
}
static void r81_fail(const char *why);
static int audio_convert(int ord, int copy, int dv, const char *why) {
  if (ord < 0 || P.dts.fellBack || P.isTrailer || P.isHls || strncmp(P.url, "http", 4) || !hls_conv_available())
    return 0;
  char vc[32] = "";
  if (P.r81.on)
    dv = 0; /* (#81's stream copies the picture as it is) */
  int hevc = dv || (mkv_video_codec(mkv, vc, sizeof vc)
                        ? strstr(vc, "HEVC") != NULL
                        : has_word(P.sname, "hevc") || has_word(P.sname, "x265") || has_word(P.sname, "h265"));
  /* (Convert in Settings tries the sound anyway; Auto and a sound copied for Dolby Vision keep the "no") */
  int forced = hevc && best_learned("hlsHevcOk") == 0 && !P.r81.on; /* (#81's one stream: not HLS) */
  if (forced && (copy || best_dts_mode() != 1))
    return 0;
  if (P.r81.on)
    P.r81.paused = video_pause_intent();
  P.dts.forced = forced && mkv_has_index(mkv) == 1; /* (one stream, not segments: not what the "no" is about) */
  P.dts.convAt = audio_position();
  P.dts.conv = 1;
  P.dts.deferUntil = 0;
  P.dts.convOrd = ord;
  P.dts.hevc = hevc;
  P.dts.convT0 = now_();
  P.dts.dv = dv;
  P.dts.copyA = copy;
  P.dts.outCh = 0;
  P.dts.indexed = P.dts.played = 0;
  P.dts.dvOut = 0;
  P.dts.dvTried = 1;
  P.autoAudDone = 1;
  if (video_state() != VID_IDLE)
    video_unload();
  audio_reload_at(P.dts.convAt);
  P.dts.nativeOrd = 0;
  audio_open_conversion();
  const char *pic = dv == 7 ? ", Dolby Vision 7 as 8.1" : "";
  if (dv == 5)
    pic = ", Dolby Vision 5";
  fprintf(stderr, "[dts] audio track %d %s (%s%s) at %.0f s\n", ord, copy ? "copied" : "converted", why, pic,
          P.dts.convAt);
  if (dv == 7 && !copy && best_learned("dv7Native") == 1)
    fprintf(stderr, "[dv] this TV plays profile 7 itself, but the sound's conversion drops the enhancement layer\n");
  if (!copy)
    toast(T("Converting the sound for this TV…"), 4000, NULL);
  refresh_tray(3);
  return 1;
}
/* ---- Dolby Vision profile 7 (Blu-ray remuxes: a base layer, an enhancement layer and the RPU in one track). Most TVs
   with Dolby Vision show such a file as HDR10 only (dv7_native_failed finds out); converted here to single-layer
   profile 8.1 (the enhancement layer dropped, each RPU rewritten, the base layer as it is) it shows as Dolby Vision,
   through the same pipeline from local HLS, with the audio track copied (converted when this TV can't decode it). Only
   for an http file whose head says profile 7, on a TV with Dolby Vision, with the setting on, and unless this TV has
   shown that HEVC from local HLS fails or that the converted picture still shows as HDR10. Anything that fails plays
   the file as before. A profile 5 picture (web copies, no enhancement layer) goes the same way with its RPU as it is:
   it has no HDR10 base layer to fall back on, so a TV that doesn't read Dolby Vision from Matroska shows it as a plain
   picture with wrong colours (washed out, green). Profile 5 has a lesson of its own, "dv5Hls": what the TV did with a
   profile 7 picture says nothing about it, and the other way round. dv7_wanted gives the profile to send (7, 5) or 0
   ---- */
/* (webOS says what it shows; SB_VID_HDR: the desktop build's stand-in, for the tests) */
#define DV7_ASKS_TV (SB_WEBOS || getenv("SB_VID_HDR"))
static const char *dv_lesson(int profile) {
  return profile == 5 ? "dv5Hls" : "dv81Hls";
}
/* what the TV says of the original stream playing now: 1 Dolby Vision, 0 anything else, -1 not known (nothing playing
   from the file, the TV doesn't report it, or the local stream is what plays) */
static int native_shows_dv(void) {
  char h[32];
  if (P.dts.conv || video_state() != VID_PLAYING || !video_live() || !video_hdr(h, sizeof h))
    return -1;
  return strcasestr(h, "dolby") != NULL;
}
static int dv7_wanted(void) {
  if (P.isTrailer || P.isHls || strncmp(P.url, "http", 4) || !hls_conv_available())
    return 0;
  if (best_learned("hlsHevcOk") == 0)
    return 0;
  const TvCaps *c = best_caps();
  if (!c || !c->dv)
    return 0;
  int el = 0, p = mkv_dovi(mkv, &el);
  if (p != 7 && !(p == 5 && !el))
    return 0;
  if (p == 7 && (!strcmp(store_get("dv7Convert", "true"), "false") || best_dv_prefer()))
    return 0; /* (a profile 7 picture stays as it is: HDR10 on the TV) */
  if (p == 5) {
    /* (a profile 5 picture that already shows as Dolby Vision stays as it is; when the TV doesn't say, only
       "dv5Convert" sends it through the local stream) */
    int shown = native_shows_dv();
    if (shown == 1 || (shown < 0 && strcmp(store_get("dv5Convert", "false"), "true")))
      return 0;
  }
  return best_learned(dv_lesson(p)) == 0 ? 0 : p;
}
/* A profile 7 picture plays as it is first: some TVs show it in Dolby Vision themselves, with its enhancement layer (a
   rooted LG with DTS Enabler), which converting would drop. 1: converted (the TV showed one as something else, now or
   before: "dv7Native"), 0: left as it is, or not known yet (asked again at the next tick). Looked at in every film, so
   a TV that no longer does it goes back to converting. Only where the TV says what it shows; elsewhere converted at
   once */
static int dv7_native_failed(void) {
  if (!DV7_ASKS_TV || best_learned("dv7Native") == 0)
    return 1;
  char h[32] = "";
  int shown = native_shows_dv(), playing = !P.dts.conv && video_state() == VID_PLAYING && video_live();
  int v = dv7_judge(playing, shown, now_(), &P.dts.dv7At);
  if (v == DV7_WAIT)
    return 0;
  video_hdr(h, sizeof h);
  fprintf(stderr, "[dv] the TV shows the original profile 7 picture as %s: %s\n", h[0] ? h : "(it doesn't say)",
          v == DV7_KEEP ? "left as it is" : "converted from here on");
  best_learn("dv7Native", v == DV7_KEEP);
  if (v == DV7_KEEP)
    P.dts.dvTried = 1; /* (settled for this film) */
  return v == DV7_CONVERT;
}
static int dv7_convert(const AudioTracks *a, int ord, const char *why) {
  int dv = P.dts.dvTried ? 0 : dv7_wanted();
  if (!dv || (dv == 7 && !dv7_native_failed()))
    return 0;
  P.dts.dvTried = 1;
  int kind = aud_kind(a->file[ord].codec);
  int copy = !aud_convert_needed(kind) && aud_copyable(a->file[ord].codec);
  return (copy || dts_allowed(kind)) && audio_convert(ord, copy, dv, why);
}
/* A stream whose text says Dolby Vision from a Blu-ray (a remux, FEL / MEL) on a TV with Dolby Vision: the first load
   waits for the file's head (a moment), so a profile 7 picture starts converted instead of switching after a second */
static int dv7_defer_wanted(void) {
  if (P.isTrailer || P.isHls || strncmp(P.url, "http", 4) || !hls_conv_available())
    return 0;
  /* (the profile isn't known yet: waiting pays when either profile could start converted) */
  int p7 = strcmp(store_get("dv7Convert", "true"), "false") && !best_dv_prefer() && best_learned("dv81Hls") != 0 &&
           (!DV7_ASKS_TV || best_learned("dv7Native") == 0); /* (else the original is played first) */
  int p5 = !strcmp(store_get("dv5Convert", "false"), "true") && best_learned("dv5Hls") != 0;
  if (best_learned("hlsHevcOk") == 0 || (!p7 && !p5))
    return 0;
  const TvCaps *c = best_caps();
  if (!c || !c->dv)
    return 0;
  char l[1100];
  snprintf(l, sizeof l, "%s %s", P.sname, P.st.filename);
  for (char *q = l; *q; q++)
    *q = (char)tolower((unsigned char)*q);
  if (!p7 && (has_word(l, "p7") || has_word(l, "dvp7")))
    return 0;
  int dv = has_word(l, "dv") || has_word(l, "dovi") || strstr(l, "dolby vision") || has_word(l, "dolbyvision");
  return dv && (strstr(l, "remux") || strstr(l, "bluray") || strstr(l, "blu-ray") || has_word(l, "bdmv") ||
                has_word(l, "fel") || has_word(l, "mel") || has_word(l, "p7") || has_word(l, "dvp7"));
}
static void audio_restore_native(int ord, double at) {
  if (P.r81.on) {
    r81_fail("the converted stream did not play");
    return;
  }
  hls_conv_stop();
  P.dts.conv = 0;
  P.dts.dv = 0;
  P.dts.nativeOrd = ord + 1;
  P.dts.nativeUntil = now_() + 20;
  audio_reload_at(at);
  pl_load(P.url);
  video_pause(); /* wait for the chosen track before resuming the original container */
  refresh_tray(3);
}
static void audio_unavailable(void) {
  toast(T("Audio track unavailable"), 4000, NULL);
}
/* The sound couldn't be converted (refused, the converter failed or took too long): the original stream the TV's own
   way rather than no film. Its decoder may play the track after all; else dts_tick picks one of the file's tracks the
   TV plays; else the picture runs without sound. Once per playback, and nothing is converted again in it. reload: the
   original isn't playing (unloaded for the conversion, or not loaded yet) and is loaded at `at`; else it plays on */
static void dts_fallback_native_note(int reload, double at, const char *why, const char *note) {
  if (P.r81.on) {
    r81_fail(why);
    return;
  }
  if (P.dts.fellBack)
    return; /* (once: nothing converts after a fallback, so nothing calls it again) */
  hls_conv_stop(); /* (a converter's late answer is dropped with it) */
  P.dts.conv = 0;
  P.dts.dv = 0;
  P.dts.copyA = 0;
  P.dts.nativeOrd = 0;
  P.dts.deferUntil = 0;
  P.dts.fellBack = 1;
  P.dts.pickAlt = 1;
  P.dts.pickAltAt = now_();
  P.dts.warned = 1; /* this toast says it: not the TV's refusal on top */
  fprintf(stderr, "[dts] the original stream, the TV's own way (%s)%s\n", why, reload ? "" : ", as it plays");
  toast(note, 6000, NULL);
  if (reload) {
    P.autoAudDone = 0;
    P.audioFilePick = P.dts.prevPick; /* a track picked in Audio failed: the one before it */
    if (video_state() != VID_IDLE)
      video_unload();
    audio_reload_at(at);
    pl_load(P.url);
  }
  P.dts.prevPick = 0;
  refresh_tray(3);
}
static void dts_fallback_native(int reload, double at, const char *why) {
  dts_fallback_native_note(reload, at, why, T("Playing the sound as it is: it may be silent on this TV"));
}
/* after a fallback, when the file's tracks aren't read: the TV's own track that isn't DTS or TrueHD, in the wanted
   language first; its idx, or -1 */
static int audio_native_playable(const AudioTracks *a) {
  const char *want[WANT_LANGS];
  int nw = want_order(want), pick = -1, score = -1;
  for (int i = 0; i < a->nNative; i++) {
    if (!a->native[i].codec[0] || aud_kind(a->native[i].codec))
      continue; /* (a track without its codec named may be the DTS one) */
    int rank = audio_rank(want, nw, a->native[i].lang, a->native[i].name, 0);
    if (rank > score) {
      score = rank;
      pick = a->native[i].idx;
    }
  }
  return pick;
}
/* after a fallback: the file's track the TV plays (not DTS or TrueHD) in the wanted language first; -1 if none */
static int audio_file_playable(const AudioTracks *a) {
  const char *want[WANT_LANGS];
  int nw = want_order(want), pick = -1, score = -1;
  for (int i = 0; i < a->nFile; i++) {
    if (aud_kind(a->file[i].codec) || a->map[i] < 0)
      continue;
    int rank = audio_rank(want, nw, a->file[i].lang, a->file[i].name, a->file[i].def);
    if (rank > score) {
      score = rank;
      pick = i;
    }
  }
  return pick;
}
static void audio_file_select(int ord) {
  AudioTracks a;
  audio_read(&a);
  if (ord < 0 || ord >= a.nFile)
    return;
  /* (chosen in the tray, or by a phone: not by the app. Kept once the choice is taken: a track that cannot be played
     leaves the one kept before) */
  const char *lang = a.file[ord].lang, *name = a.file[ord].name;
  if (P.dts.conv && ord == P.dts.convOrd) {
    tm_note_audio(lang, name);
    return;
  }
  int kind = aud_kind(a.file[ord].codec), j = a.map[ord];
  if (SB_HAS_DTS && !SB_WINDOWED && !P.dts.fellBack && (aud_convert_needed(kind) || (j < 0 && dts_allowed(kind)))) {
    int prev = P.dts.prevPick; /* converting already: the track the TV played before it */
    if (!P.dts.conv) { /* else the file's track the TV is playing now */
      prev = 0;
      for (int i = 0, sel = audio_native_current(); i < a.nFile; i++)
        if (a.map[i] >= 0 && a.native[a.map[i]].idx == sel)
          prev = i + 1;
    }
    if (audio_convert(ord, 0, P.dts.dv ? P.dts.dv : dv7_wanted(), "selected in Audio")) {
      P.dts.prevPick = prev;
      tm_note_audio(lang, name);
      sound_changed();
    } else
      audio_unavailable(); /* not converted: what plays stays */
    return;
  }
  if (P.dts.conv) {
    if (aud_copyable(a.file[ord].codec) && audio_convert(ord, 1, P.dts.dv, "selected in Audio")) {
      tm_note_audio(lang, name);
      sound_changed();
      return;
    }
    if (P.r81.on) { /* (#81: the original stream can't play this file from here) */
      audio_unavailable();
      return;
    }
    audio_restore_native(ord, audio_position());
    tm_note_audio(lang, name);
    sound_changed();
  } else if (j >= 0) {
    set_audio(a.native[j].idx, ord);
    tm_note_audio(lang, name);
  } else {
    audio_unavailable();
  }
}
static void audio_select(int id) {
  if (id >= FILE_AUDIO_ID) {
    audio_file_select(id - FILE_AUDIO_ID);
  } else if (!P.dts.conv) {
    VidTrack tracks[AUDIO_MAX];
    int n = video_audio_tracks(tracks, AUDIO_MAX);
    for (int i = 0; i < n; i++)
      if (tracks[i].idx == id) {
        tm_note_audio(tracks[i].lang, tracks[i].name);
        set_audio(id, -1);
        return;
      }
  }
}
static int audio_selected_id(const AudioTracks *a) {
  if (!a->nFile)
    return audio_native_current();
  int ord = audio_file_current(a);
  return ord >= 0 ? FILE_AUDIO_ID + ord : -1;
}
static void audio_id(int key, char *out, size_t cap) {
  if (key >= FILE_AUDIO_ID)
    snprintf(out, cap, "file:%d", key - FILE_AUDIO_ID);
  else
    snprintf(out, cap, "%d", key);
}
static int audio_row(const AudioTracks *a, int i, char *label, size_t cap, char *detail, size_t detailCap) {
  const MkvAudio *file = a->nFile ? &a->file[i] : NULL;
  const VidTrack *v = !file ? &a->native[i] : a->map[i] >= 0 ? &a->native[a->map[i]] : NULL;
  const char *lang = file && file->lang[0] ? file->lang : v ? v->lang : "";
  const char *name = file && file->name[0] ? file->name : v ? v->name : "";
  const char *ln = tag_lang(lang);
  if (*ln)
    snprintf(label, cap, "%s", ln);
  else
    snprintf(label, cap, "%s %d", T("Audio"), i + 1);
  char fmt[48];
  if (file)
    aud_format(file->codec, file->channels, fmt, sizeof fmt);
  else
    aud_label(v, fmt, sizeof fmt);
  if (!*name || !strcasecmp(name, label) || (file && !strcasecmp(name, aud_codec_name(file->codec))))
    snprintf(detail, detailCap, "%s", fmt);
  else if (!*fmt || !strncasecmp(name, fmt, strlen(fmt)))
    snprintf(detail, detailCap, "%s", name);
  else
    snprintf(detail, detailCap, "%s · %s", name, fmt);
  if (file && P.dts.conv == 2 && !P.dts.copyA && i == P.dts.convOrd) {
    size_t len = strlen(detail);
    snprintf(detail + len, detailCap - len, "%s%s", len ? " · " : "",
             P.dts.outCh >= 6 ? T("Dolby Digital 5.1 (converted)") : T("Dolby Digital 2.0 (converted)"));
  }
  return file ? FILE_AUDIO_ID + i : v->idx;
}
/* While converting, every retry keeps the same source audio ordinal. */
static void dts_conv_tick(void) {
  if (P.dts.conv == 1) {
    char url[256], why[160];
    HlsConvInfo ci;
    /* the whole opening, a Dolby Vision retry included (convT0 is set once for it); P2P: the file's parts come slower
     */
    if (now_() - P.dts.convT0 > (P.isP2p ? 60 : 30) / (P.dts.forced ? 2 : 1)) {
      dts_fallback_native(1, P.dts.convAt, "the converter took too long to open the file");
      return;
    }
    int st = hls_conv_poll(url, sizeof url, why, sizeof why, &ci);
    if (!st)
      return;
    if (st < 0 && P.r81.on) {
      r81_fail(why);
      return;
    }
    if (st > 0 && P.r81.on && (!ci.indexed || P.dts.convAt >= ci.dur)) { /* (#81: seeks need the file's index) */
      r81_fail(!ci.indexed ? "the converter found no index" : "the place is past the converted stream's end");
      return;
    }
    if (st < 0) {
      fprintf(stderr, "[dts] audio track %d: %s\n", P.dts.convOrd, why);
      if (P.dts.copyA) {
        audio_restore_native(P.dts.convOrd, P.dts.convAt);
      } else if (P.dts.dv == 7) { /* (profile 5 has no such retry: the stream would be the same) */
        P.dts.dv = 0;
        audio_open_conversion();
      } else {
        dts_fallback_native(1, P.dts.convAt, why);
      }
      return;
    }
    P.dts.conv = 2;
    sw_reset(&P.dts.sw); /* (a new converted stream: its stalls counted from its own start) */
    P.dts.outCh = ci.outCh;
    P.dts.indexed = ci.indexed && !ci.continuous; /* (HLS segments) */
    P.dts.played = 0;
    refresh_tray(3);
    P.dts.hevc = strstr(ci.vcodec, "hevc") != NULL;
    /* (the codec the converter found decides: HEVC known only now clears the "no" all the same when its picture runs;
       a name that said HEVC for H.264, or one stream rather than segments (not what the "no" is about): the usual
       wait) */
    P.dts.forced = P.dts.hevc && P.dts.indexed && best_dts_mode() == 1 && best_learned("hlsHevcOk") == 0;
    P.dts.convT0 = now_();
    P.dts.okAt = 0;
    fprintf(stderr, "[dts] playing audio track %d (%s, %s; %s) from %.0f s\n", P.dts.convOrd,
            P.dts.indexed ? "segments" : "one stream", ci.vcodec, ci.path, P.dts.convAt);
    P.dts.dvOut = ci.dvOut;
    P.dts.dvSeen = 0;
    P.dts.dvAt = 0;
    if (P.r81.on) { /* (#81: begins at the place itself; held as asked until the stream's clock says so) */
      pl_buffer();
      video_load_timed_at(url, ci.dur, P.dts.convAt, P.r81.paused);
      P.didResume = 1;
      P.loadAt = P.dts.convAt;
      P.loadAtSeen = P.loadAtNext = 0;
      P.loadAtTries = 0;
      fprintf(stderr, "[player] #81: one converted stream (picture copied, %s) from %.0f s\n",
              P.dts.copyA ? "sound copied" : "sound converted", P.dts.convAt);
    } else if (P.dts.indexed)
      pl_load(url);
    else
      pl_load_timed(url, ci.dur);
    return;
  }
  if (P.dts.conv == 2 && video_state() == VID_PLAYING && video_live())
    P.dts.played = 1;
  if (P.dts.conv == 2 && P.dts.hevc && P.dts.indexed &&
      best_learned("hlsHevcOk") != 1) { /* HEVC in local HLS: plays here or not, learned once (a conversion that
                                           plays replaces the "no") */
    if (video_state() == VID_PLAYING && video_live()) {
      if (!P.dts.okAt)
        P.dts.okAt = now_();
      else if (now_() - P.dts.okAt >= 3) {
        best_learn("hlsHevcOk", 1);
        P.dts.forced = 0;
      }
    } else
      P.dts.okAt = 0;
  }
  if (P.dts.conv == 2 && P.dts.dv && !P.dts.dvSeen) { /* the converted picture: Dolby Vision on screen, or HDR10 all the
                                                         same (then not converted again here) */
    if (video_state() == VID_PLAYING && video_live()) {
      if (!P.dts.dvAt)
        P.dts.dvAt = now_();
      else if (now_() - P.dts.dvAt >= 3) {
        char h[32];
        if (video_hdr(h, sizeof h)) {
          P.dts.dvSeen = 1;
          int yes = strcasestr(h, "dolby") != NULL;
          fprintf(stderr, "[dv] the TV shows the converted picture as %s\n", h);
          /* (profile 5 is learned only when the stream went out signalled as profile 5; shown as anything but Dolby
             Vision, "none" too, it brings nothing on this TV) */
          if (P.dts.dv == 5 ? P.dts.dvOut == 5 : (yes || strcasestr(h, "hdr")))
            best_learn(dv_lesson(P.dts.dv), yes);
          if (!yes && P.dts.dv == 5 && P.dts.copyA) /* (nothing gained: the original plays on from here; with the
                                                       sound converted the stream stays, the sound needs it) */
            audio_restore_native(P.dts.convOrd, audio_position());
        } else if (now_() - P.dts.dvAt >= 15)
          P.dts.dvSeen = 1;
      }
    } /* (this TV doesn't say) */
    else
      P.dts.dvAt = 0;
  }
}
/* the TV's player refused the HLS segments' video format (webOS: 201, or a codec named); any other error says nothing
   about the TV. videoErr: the TV's player gave an error (not a timeout, not the sound refused) */
static int hls_video_refused(const char *why, int videoErr) {
  return videoErr && !video_audio_unsupported() &&
         (tv_code(why, 201, 201) || (P.dts.dv == 5 ? strcasestr(why, "video codec or format not supported") != NULL
                                                   : (strstr(why, "Codec") || strstr(why, "codec"))));
}
static void dts_conv_failed(const char *why, int videoErr) {
  if (P.r81.on) { /* (#81: no retry, no original stream) */
    r81_fail(why);
    return;
  }
  fprintf(stderr, "[dts] audio track %d did not play (%s)\n", P.dts.convOrd, log_player_message(why));
  double at = audio_position();
  if (P.dts.dv == 7)
    best_learn("dv81Hls", 0);
  /* (profile 5 only when the TV refused the picture before any: a sound refused, another error or a timeout is this
     film's trouble, not the TV's) */
  else if (P.dts.dv == 5 && P.dts.dvOut == 5 && !P.dts.played && hls_video_refused(why, videoErr) &&
           best_learned("dv5Hls") != 1)
    best_learn("dv5Hls", 0);
  if (P.dts.copyA) {
    audio_restore_native(P.dts.convOrd, at);
    return;
  }
  if (P.dts.dv == 7) {
    video_unload();
    audio_reload_at(at);
    P.dts.conv = 1;
    P.dts.convAt = at;
    P.dts.convT0 = now_();
    P.dts.dv = 0;
    audio_open_conversion();
    return;
  }
  /* HEVC from local HLS doesn't play here: learned only when the TV's player refused the HLS segments' video format
     before any picture (webOS: 201, or a codec named). Any other error (a source that broke off, a file it couldn't
     open, a timeout) says nothing about the TV */
  if (P.dts.hevc && P.dts.indexed && !P.dts.played && !P.dts.dv && hls_video_refused(why, videoErr))
    best_learn("hlsHevcOk", 0);
  dts_fallback_native(1, at, why);
}
/* a track of the file that the TV plays as it is (not DTS or TrueHD; Dolby Digital only where the TV decodes it) */
static int audio_plays_natively_somewhere(void) {
  AudioTracks a;
  audio_read(&a);
  const TvCaps *c = best_caps();
  for (int i = 0; i < a.nFile; i++) {
    const char *cn = aud_codec_name(a.file[i].codec);
    if (aud_kind(a.file[i].codec) || !aud_copyable(a.file[i].codec))
      continue;
    if (c && ((!strncasecmp(cn, "AC3", 3) && c->noac3) || (!strncasecmp(cn, "EAC3", 4) && c->noeac3)))
      continue;
    return 1;
  }
  return 0;
}
/* The converted stream keeps running the TV's player out of film (core/stallwatch.h): the converter, or the link it
   reads, cannot keep up with this file (a UHD remux on a TV's processor). The original stream is what the TV's own
   player reads from the link itself, as any other app does. When the sound was only copied (Dolby Vision 7 was the
   reason for converting) the same track plays from the original; when it was converted (DTS / TrueHD) another track the
   TV plays is chosen once the original is up, if the file has one. With none the conversion goes on: a film with no
   sound is not better than one that waits. Once per playback. 1: went back to the original */
static int dts_stall_giveup(void) {
  double at = audio_position();
  const StallWatch *w = &P.dts.sw;
  int can = P.dts.dv != 5 && (P.dts.copyA || audio_plays_natively_somewhere()); /* (profile 5 has no picture to fall
                                                                                      back on: wrong colours) */
  fprintf(stderr, "[dts] the converted stream stalls: %.0f s of %.0f s watched buffering, %d time(s); %s\n", w->bufS,
          w->bufS + w->playS, w->nStalls,
          can             ? "back to the original stream"
          : P.dts.dv == 5 ? "Dolby Vision 5 has no picture to fall back on: converting on"
                          : "no other sound the TV plays: converting on");
  if (!can)
    return 0;
  if (P.dts.copyA) {
    toast(T("This film stalled when converted: playing the original stream"), 6000, NULL);
    audio_restore_native(P.dts.convOrd, at);
  } else
    dts_fallback_native_note(1, at, "the converted stream kept stalling",
                             T("This film stalled when converted: playing the original stream"));
  return 1;
}
/* the TV's own DTS track is surely the one playing, so what it does says what the TV decodes: Origin picked it itself
   (what the TV first reports isn't reliable) and the file has no DTS or TrueHD track the TV leaves out of its list
   (webOS reports a hidden one as its first track) */
static int dts_native_sure(const AudioTracks *a, int j) {
  if (j < 0 || P.curAud < 0 || P.curAud != a->native[j].idx || !mkv || !mkv_listed(mkv) || !a->nFile)
    return 0; /* (and the file's own track list read: without it a hidden track can't be ruled out) */
  for (int i = 0; i < a->nFile; i++)
    if (a->map[i] < 0 && aud_kind(a->file[i].codec))
      return 0;
  return 1;
}
/* The log's account of what plays, for a stalled film to be read against: the file's audio tracks once they are read
   (one line), and, when the picture first runs, which sound plays, how (converted, copied, or the TV's own decoder) and
   what happens to the picture */
static void log_audio_tracks(void) {
  MkvAudio t[AUDIO_MAX];
  int n = mkv_audio_tracks(mkv, t, AUDIO_MAX);
  char l[600] = "";
  size_t k = 0;
  for (int i = 0; i < n && k + 80 < sizeof l; i++) {
    char f[48];
    aud_format(t[i].codec, t[i].channels, f, sizeof f);
    k += (size_t)snprintf(l + k, sizeof l - k, "%s%d %s %s%s", i ? ", " : "", i, t[i].lang[0] ? t[i].lang : "und", f,
                          t[i].def ? " (default)" : "");
  }
  char vc[32] = "";
  int el = 0, dv = mkv_dovi(mkv, &el);
  fprintf(stderr, "[audio] the file's %d track(s): %s; picture %s, Dolby Vision %s\n", n, l,
          mkv_video_codec(mkv, vc, sizeof vc) ? vc : "?",
          dv > 0 ? (dv == 7 ? (el ? "profile 7 with an enhancement layer" : "profile 7") : "profile 5 or 8") : "no");
}
static void log_play_path(void) {
  AudioTracks a;
  audio_read(&a);
  int ord = a.nFile ? audio_file_current(&a) : -1;
  char f[48] = "not known", lang[8] = "";
  if (ord >= 0 && ord < a.nFile) {
    aud_format(a.file[ord].codec, a.file[ord].channels, f, sizeof f);
    snprintf(lang, sizeof lang, "%s", a.file[ord].lang);
  }
  const char *snd = P.dts.conv == 2
                        ? (P.dts.copyA ? "copied into the local stream" : "converted to Dolby Digital by Origin")
                        : "decoded by the TV itself";
  const char *pic = P.dts.conv == 2 ? (P.dts.dv == 7   ? "Dolby Vision 7 rewritten as 8.1 by Origin"
                                       : P.dts.dv == 5 ? "Dolby Vision 5 by Origin"
                                                       : "copied by Origin")
                                    : "the TV's own player, as it is";
  fprintf(stderr, "[play] picture runs: sound track %d %s %s, %s; picture %s; %s\n", ord, lang[0] ? lang : "?", f, snd,
          pic, P.isP2p ? "from the P2P stream" : "from the link");
}
/* #364: LG's hardware decoder takes HEVC in 4:2:0 only; a Blu-ray encode in 4:2:2 or 4:4:4 (Range Extensions, often
   anime) loads for ever with no error. The file's head says it (hvcC's chroma format), so before any picture the stream
   fails with the usual reason, and the next source is tried by itself when the app chose this one */
static int tv_cannot_decode_chroma(void) {
  if (!SB_WEBOS || P.pictured || P.dts.conv || video_live())
    return 0;
  int chroma = mkv_video_chroma(mkv);
  if (chroma < 2)
    return 0;
  fprintf(stderr, "[player] the file's HEVC is %s: this TV's decoder plays 4:2:0 only\n",
          chroma == 2 ? "4:2:2" : "4:4:4");
  P.dts.deferUntil = 0; /* (a load held back for the file's head is not made after the failure) */
  fail(T("The video format isn’t supported by this TV"));
  return 1;
}
/* A film starts in another language though there is a source in the viewer's: it says so. One that only has a lower
   resolution is for the switch in Settings to prefer: told a few times, not at every film, as some want it so */
#define LANG_LEFT_TOLD 3
static void lang_left_note(int is) {
  int told = atoi(store_get("langLeftTold", "0"));
  BestOrder o;
  best_order_load(&o);
  if (kids_active() || live_channel() ||
      (is == BEST_LEFT_LOWER && (told >= LANG_LEFT_TOLD || (o.n && o.c[0] == BEST_C_LANG))))
    return;
  BestLangs l;
  audiolang_langs(P.type, P.vid, &l);
  const char *name = subs_lang_name(l.pri);
  if (!name)
    return;
  if (is == BEST_LEFT_LOWER) {
    char n[8];
    snprintf(n, sizeof n, "%d", told + 1);
    store_set("langLeftTold", n);
    toast(T1("There is a source in {lang} too, in a lower resolution. To have it first: Settings \xe2\x80\xba Audio "
             "\xe2\x80\xba Prefer audio",
             "lang", i18n_lang_said(name)),
          9000, NULL);
  } else
    toast(T1("No source in {lang} plays here. This one is in another language", "lang", i18n_lang_said(name)), 7000,
          NULL);
}
/* the film's own tracks decide: a file whose name says nothing, or "MULTi", often has the language. Every track must
   name one, and none of them the viewer's; else nothing is said */
static void lang_left_tick(void) {
  if (!P.langLeft || !P.liveT0 || now_() - P.liveT0 < 3 || (mkv && !mkv_listed(mkv) && mkv_state(mkv) != MKV_FALLBACK))
    return;
  AudioTracks a;
  audio_read(&a);
  int n = a.nFile ? a.nFile : a.nNative, is = P.langLeft;
  if (!n && now_() - P.liveT0 < 20)
    return; /* (the TV can list its tracks after the picture starts) */
  P.langLeft = 0;
  BestLangs l;
  audiolang_langs(P.type, P.vid, &l);
  for (int i = 0; i < n; i++) {
    const char *lang = a.nFile ? a.file[i].lang : a.native[i].lang;
    if ((a.nFile && a.file[i].unsaid) || !subs_lang_name(lang) || lang_match(lang, l.pri))
      return;
  }
  if (n)
    lang_left_note(is);
}
static void dts_tick(void) {
  if (P.failed || P.isTrailer)
    return;
  int listed = mkv_listed(mkv);
  if (listed != P.audioFileListed) {
    P.audioFileListed = listed;
    P.infoKey[0] = 0;
    refresh_tray(3);
    if (listed)
      log_audio_tracks();
    if (listed && tv_cannot_decode_chroma())
      return;
  }
  if (P.dts.conv) {
    dts_conv_tick();
    return;
  }
  if (SB_WINDOWED || P.dts.deferUntil || (mkv && !listed && mkv_state(mkv) != MKV_FALLBACK))
    return;
  AudioTracks a;
  audio_read(&a);
  if (a.nNative != P.audioNativeCount) {
    P.audioNativeCount = a.nNative;
    refresh_tray(3);
  }
  int ord = a.nFile ? audio_file_current(&a) : -1;
  if (ord >= a.nFile)
    ord = -1;
  int j = ord >= 0 ? a.map[ord] : -1, unsup = video_audio_unsupported();
  int initial = !P.autoAudDone || P.dts.nativeOrd;
  if (ord < 0) {
    for (int i = 0, sel = audio_native_current(); i < a.nNative; i++)
      if (a.native[i].idx == sel) {
        j = i;
        break;
      }
  }
  int kind = ord >= 0 ? aud_kind(a.file[ord].codec) : j >= 0 ? aud_kind(a.native[j].codec) : 0;
  /* the TV listed its tracks only after the 15 s below, with none chosen then: chosen now, once */
  int late = P.dts.lateList && a.nNative;
  if (late) {
    P.dts.lateList = 0;
    P.dts.pickAlt = 1;
  }
  /* after a fallback, once the TV lists its tracks (15 s at most; the picture doesn't wait for it) */
  if (P.dts.pickAlt && (a.nNative || now_() - P.dts.pickAltAt > 15)) {
    P.dts.pickAlt = 0;
    /* the sound that couldn't be converted, or a track the TV doesn't list: one it plays (a late list always: webOS
       may report a hidden track as its first, so the one shown as current proves nothing) */
    if (kind || j < 0 || late) {
      int alt = a.nFile ? audio_file_playable(&a) : -1, idx = alt >= 0 ? a.native[a.map[alt]].idx : -1;
      if (alt < 0) /* (none of the file's matched surely: the TV's own list, by its codecs) */
        idx = audio_native_playable(&a);
      if (idx >= 0) {
        fprintf(stderr, "[dts] after the fallback: track %d, which the TV plays\n", alt >= 0 ? alt : idx);
        set_audio(idx, alt);
        refresh_tray(3);
        return;
      }
      P.autoAudDone = 1; /* none: the TV's own choice stays (not switched below to the track that failed) */
      P.audioFilePick = 0;
      if (P.dts.noAlt != 2)
        P.dts.noAlt = 1;
      P.dts.lateList = !a.nNative; /* (the TV's list not there yet: looked at again when it comes) */
      refresh_tray(3);
      return;
    }
  }
  /* no track the TV plays in its list, and the TV says so with the picture running: the film plays on without sound
     (the TV's own choice may still play, on a receiver too: only its refusal says it doesn't) */
  if (P.dts.noAlt == 1 && !P.dts.lateList && unsup && video_live() && video_state() == VID_PLAYING) {
    P.dts.noAlt = 2;
    fprintf(stderr, "[dts] no sound this TV plays: the picture plays on\n");
    toast(T("This TV can’t play this film’s sound. The picture plays on"), 6000, NULL);
  }
  int hidden = ord >= 0 && j < 0 && (a.nNative || video_live() || unsup);
  int rejected = !P.dts.nativeOrd && unsup && (hidden || (j >= 0 && audio_native_current() == a.native[j].idx));
  if (SB_HAS_DTS && !P.dts.fellBack && dts_allowed(kind) && (aud_convert_needed(kind) || hidden || rejected)) {
    if (kind == 1 && !best_dts_mode() && rejected && dts_native_sure(&a, j))
      best_learn("dts", 0); /* (only the TV's own DTS track, surely the one playing, refused) */
    if (ord < 0 && !a.nFile) {
      ord = j; /* the platform supplied the complete list for this container */
      P.dts.nOriginal = a.nNative;
      memcpy(P.dts.original, a.native, a.nNative * sizeof a.native[0]);
    }
    if (!audio_convert(ord, 0, dv7_wanted(), rejected ? "native audio refused" : "selected track needs conversion"))
      dts_fallback_native(0, 0, "conversion refused"); /* (nothing was unloaded: the original plays on) */
    return;
  }
  if (ord >= 0 && (kind != 1 || j >= 0) && !P.dts.nativeOrd && dv7_convert(&a, ord, "read from the file"))
    return;
  if (initial && ord >= 0 && j >= 0) {
    if (P.dts.nativeOrd || unsup || audio_native_current() != a.native[j].idx) {
      set_audio(a.native[j].idx, ord);
      refresh_tray(3);
      return;
    }
    P.autoAudDone = 1;
    P.audioFilePick = ord + 1;
    refresh_tray(3);
  }
  if (P.dts.nativeOrd && now_() >= P.dts.nativeUntil) { /* the track never came: the film plays on with the TV's */
    P.dts.nativeOrd = 0;
    P.autoAudDone = 1;
    audio_unavailable();
    video_play();
    refresh_tray(3);
    return;
  }
  if (unsup && (!kind || dts_allowed(kind)) && !P.dts.warned && !P.dts.fellBack) {
    P.dts.warned = 1;
    toast(audio_error(), 6000, NULL);
  }
  /* (no "yes" is learned from a DTS track playing: the TV doesn't confirm that the track asked for is the one it plays,
     so 3 s of another one could pass for it. A refusal can't come from a track it plays: that "no" stays) */
}

/* ---- skips: intro / recap / credits. Sources, best first, merged per segment: the file's own chapters (a reader
   hooks in below), TheIntroDB and IntroDB by IMDb id, AniSkip for anime from Kitsu-based addons. A segment that
   doesn't fit this file's length is dropped and the next source's is used. One source with something useful
   gives the others 2.5 s more; whatever answered by 14 s is used. API answers are kept 6 h; errors never ---- */
void (*player_chapters_hook)(const char *url, int p2p);
enum { SK_TIDB, SK_IDB, SK_KITSU, SK_ANI };
static struct {
  char url[440];
  double at;
  char *body;
} skCache[120];
static int skCacheN;
static unsigned skTok;
static const char *sk_cached(const char *u) {
  for (int i = 0; i < skCacheN; i++)
    if (!strcmp(skCache[i].url, u))
      return now_() - skCache[i].at < 6 * 3600 ? skCache[i].body : NULL;
  return NULL;
}
static void sk_keep(const char *u, const char *body) {
  int i = 0;
  for (; i < skCacheN; i++)
    if (!strcmp(skCache[i].url, u))
      break;
  if (i == skCacheN) {
    if (skCacheN < 120)
      skCacheN++;
    else {
      free(skCache[0].body);
      memmove(skCache, skCache + 1, sizeof skCache[0] * 119);
      i = 119;
      skCache[i].body = NULL;
    }
  }
  free(skCache[i].body);
  snprintf(skCache[i].url, sizeof skCache[i].url, "%s", u);
  skCache[i].body = strdup(body);
  skCache[i].at = now_();
}
static int sk_fits(int k, double s0, double e0) {
  double d = P.sk.d;
  if (!d)
    return 1;
  if (s0 >= d || e0 > d + 30)
    return 0;
  return k == 2 ? s0 >= d * 0.5 : s0 < d * 0.4 && e0 - s0 >= 3 && e0 - s0 <= 420;
}
static void sk_seg(int *has, double *s, double *e, double a, double b) {
  *has = a >= 0 && b > a;
  if (*has) {
    *s = a;
    *e = b;
  }
}
static void sk_add(int rank, const int has[3], const double ss[3], const double ee[3], const PcScenes *sc) {
  if (P.sk.nsrc >= 4)
    return;
  int i = P.sk.nsrc++;
  P.sk.src[i].rank = rank;
  P.sk.src[i].sc = sc ? *sc : (PcScenes){ 0 };
  int any = 0; /* (a scene alone does not cut the wait short: its button needs the credits start another may give) */
  for (int k = 0; k < 3; k++) {
    P.sk.src[i].g[k].has = has[k];
    P.sk.src[i].g[k].s = ss[k];
    P.sk.src[i].g[k].e = ee[k];
    any |= has[k];
  }
  for (int j = i; j > 0 && P.sk.src[j - 1].rank > P.sk.src[j].rank; j--) {
    __typeof__(P.sk.src[0]) t = P.sk.src[j];
    P.sk.src[j] = P.sk.src[j - 1];
    P.sk.src[j - 1] = t;
  }
  if (any && !P.sk.quickAt)
    P.sk.quickAt = now_() + 2.5;
}
static void sk_finish(void) {
  if (P.sk.sent)
    return;
  P.sk.sent = 1;
  P.sk.tok = 0;
  double d = P.sk.d;
  int has[3] = { 0 };
  double ss[3] = { 0 }, ee[3] = { 0 };
  for (int k = 0; k < 3; k++)
    for (int j = 0; j < P.sk.nsrc; j++) {
      const __typeof__(P.sk.src[0].g[0]) *g = &P.sk.src[j].g[k];
      if (g->has && sk_fits(k, g->s, g->e)) {
        has[k] = 1;
        ss[k] = g->s;
        ee[k] = g->e;
        break;
      }
    }
  if (has[2] && d && ee[2] > d)
    ee[2] = d;
  /* a scene during or after the credits: the first source (best first) with one that fits this file */
  PcScenes sc = { 0 };
  for (int j = 0; j < P.sk.nsrc && !sc.n; j++)
    for (int i = 0; i < P.sk.src[j].sc.n; i++)
      if (pc_fits(d, P.sk.src[j].sc.v[i].s, P.sk.src[j].sc.v[i].e))
        pc_add(&sc, P.sk.src[j].sc.v[i].s, P.sk.src[j].sc.v[i].e);
  double creditsAt = has[2] ? ss[2] : -1;
  /* credits learned from this show's other episodes: how long before the end they start */
  if (episodic()) {
    char lk[96];
    snprintf(lk, sizeof lk, "creditsOff_%s", P.id);
    if (has[2] && d && d - ss[2] > 10 && d - ss[2] < 600) {
      char v[16];
      snprintf(v, sizeof v, "%d", (int)(d - ss[2] + 0.5));
      store_set(lk, v);
    } else if (!has[2] && d > 600) {
      double off = atof(store_get(lk, "0"));
      if (off > 10) {
        has[2] = 1;
        ss[2] = d - episode_credit_lead(off);
        ee[2] = d;
      }
    }
  }
  fprintf(stderr, "[player] skips from %d sources: intro %.0f-%.0f recap %.0f-%.0f credits %.0f-%.0f\n", P.sk.nsrc,
          has[0] ? ss[0] : -1, ee[0], has[1] ? ss[1] : -1, ee[1], has[2] ? ss[2] : -1, ee[2]);
  if (sc.n)
    fprintf(stderr, "[player] scene after the credits: %.0f-%.0f%s\n", sc.v[0].s, sc.v[0].e,
            sc.n > 1 ? " and more" : "");
  if (!has[0] && !has[1] && !has[2] && !sc.n)
    return;
  P.scenes = sc;
  P.creditsAt = creditsAt;
  P.intro.has = has[0];
  P.intro.s = ss[0];
  P.intro.e = ee[0];
  P.recap.has = has[1];
  P.recap.s = ss[1];
  P.recap.e = ee[1];
  P.outro.has = has[2];
  P.outro.s = ss[2];
  P.outro.e = ee[2];
  P.skipsOk = 1;
}
static void sk_done(void) {
  if (--P.sk.pending <= 0)
    sk_finish();
}
static void sk_ask(int i);
static double sk_ms(const cJSON *a, const char *k, double nul) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(a, k);
  return !v || cJSON_IsNull(v) ? nul : cJSON_IsNumber(v) ? v->valuedouble / 1000 : -1;
}
static double sk_sec(const cJSON *o, const char *k, double nul) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
  return !v || cJSON_IsNull(v) ? nul
         : cJSON_IsNumber(v)   ? v->valuedouble
         : cJSON_IsString(v)   ? atof(v->valuestring)
                               : -1;
}
/* one source's answer (j NULL: nothing usable) */
static void sk_answer(int i, const cJSON *j) {
  int kind = P.sk.job[i].kind, has[3] = { 0 };
  double ss[3] = { 0 }, ee[3] = { 0 }, d = P.sk.d;
  if (kind == SK_TIDB) {
    if (!j || (P.sk.isEp && cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(j, "episode")) &&
               ((int)js_num(j, "season", -1) != P.sk.se || (int)js_num(j, "episode", -1) != P.sk.en))) {
      sk_done();
      return;
    } /* another episode: not ours */
    static const char *K[3] = { "intro", "recap", "credits" };
    for (int k = 0; k < 3; k++) {
      const cJSON *l = js_arr(j, K[k]), *a = l ? cJSON_GetArrayItem(l, 0) : NULL;
      if (!cJSON_IsObject(a))
        continue;
      double s0 = sk_ms(a, "start_ms", 0);
      sk_seg(&has[k], &ss[k], &ee[k], s0, sk_ms(a, "end_ms", k == 2 ? (d ? d : s0 + 600) : -1));
    }
    sk_add(1, has, ss, ee, NULL);
  } else if (kind == SK_IDB) {
    if (!j) {
      sk_done();
      return;
    }
    static const char *K[3] = { "intro", "recap", "outro" };
    for (int k = 0; k < 3; k++) {
      const cJSON *o = js_obj(j, K[k]);
      if (!o)
        continue;
      double s0 = sk_sec(o, "start_sec", -1);
      sk_seg(&has[k], &ss[k], &ee[k], s0, sk_sec(o, "end_sec", k == 2 ? (d ? d : s0 + 600) : -1));
    }
    PcScenes sc = { 0 }; /* the post-credits segment is the scene itself */
    const cJSON *pc = js_obj(j, "post_credits");
    double a = pc ? sk_sec(pc, "start_sec", -1) : -1, b = pc ? sk_sec(pc, "end_sec", d ? d : -1) : -1;
    /* the times are the title's, not this file's: one that does not end near this file's end is another cut's (an
       extended cut would otherwise jump into the film) */
    if (pc_title_scene_fits(d, a, b))
      pc_add(&sc, a, b);
    sk_add(2, has, ss, ee, &sc);
  } else if (kind == SK_KITSU) { /* the MyAnimeList id, then its skip times (the same job) */
    const cJSON *dt = js_arr(j, "data"), *m0 = dt ? cJSON_GetArrayItem(dt, 0) : NULL;
    const char *mal = js_str(js_obj(m0, "attributes"), "externalId", NULL);
    if (!mal) {
      sk_done();
      return;
    }
    char enc[64];
    size_t o = 0;
    for (const char *c = mal; *c && o + 4 < sizeof enc; c++) {
      if (isalnum((unsigned char)*c) || strchr("-_.~", *c))
        enc[o++] = *c;
      else
        o += snprintf(enc + o, sizeof enc - o, "%%%02X", (unsigned char)*c);
    }
    enc[o] = 0;
    P.sk.job[i].kind = SK_ANI;
    P.sk.job[i].tries = 0;
    snprintf(
        P.sk.job[i].url, sizeof P.sk.job[i].url,
        "https://api.aniskip.com/v2/skip-times/%s/%d?types=op&types=ed&types=recap&types=mixed-op&types=mixed-ed&episodeLength=0",
        enc, P.sk.en);
    sk_ask(i);
    return;
  } else {
    const cJSON *r = js_bool(j, "found", 0) ? js_arr(j, "results") : NULL, *x;
    if (r)
      cJSON_ArrayForEach(x, r) {
        const cJSON *iv = js_obj(x, "interval");
        const char *t = js_str(x, "skipType", "");
        int hs;
        double a, b;
        sk_seg(&hs, &a, &b, sk_sec(iv, "startTime", -1), sk_sec(iv, "endTime", -1));
        if (!hs)
          continue;
        int k = (!strcmp(t, "op") || !strcmp(t, "mixed-op"))   ? 0
                : (!strcmp(t, "ed") || !strcmp(t, "mixed-ed")) ? 2
                : !strcmp(t, "recap")                          ? 1
                                                               : -1;
        if (k >= 0 && !has[k]) {
          has[k] = 1;
          ss[k] = a;
          ee[k] = b;
        }
      }
    sk_add(3, has, ss, ee, NULL);
  }
  sk_done();
}
/* a real answer, or a real "nothing for this title" (kept too); anything else is asked again twice, 1.5 s apart */
static void on_sk(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  unsigned v = (unsigned)(uintptr_t)ud;
  int i = v & 3;
  if (!P.open || !P.sk.tok || v >> 2 != P.sk.tok || !P.sk.job[i].live)
    return;
  cJSON *j = st > 0 ? net_json(body) : NULL;
  const cJSON *err = cJSON_GetObjectItemCaseSensitive(j, "error");
  int real = cJSON_IsObject(j) && !err &&
             (cJSON_GetObjectItemCaseSensitive(j, "imdb_id") || cJSON_GetObjectItemCaseSensitive(j, "tmdb_id") ||
              cJSON_GetObjectItemCaseSensitive(j, "found") || (P.sk.job[i].kind == SK_KITSU && js_arr(j, "data")));
  int miss = 0;
  if (cJSON_IsString(err)) {
    char e[96];
    lower(err->valuestring, e, sizeof e);
    miss = strstr(e, "not found") != NULL;
  }
  if (!real && !miss && ++P.sk.job[i].tries < 3) {
    cJSON_Delete(j);
    P.sk.job[i].retryAt = now_() + 1.5;
    return;
  }
  if (real || miss)
    sk_keep(P.sk.job[i].url, real ? (const char *)body : "{}");
  P.sk.job[i].live = 0;
  sk_answer(i, real ? j : NULL);
  cJSON_Delete(j);
}
static void sk_ask(int i) {
  const char *c = sk_cached(P.sk.job[i].url);
  if (c) {
    cJSON *j = cJSON_Parse(c);
    P.sk.job[i].live = 0;
    int ok = cJSON_IsObject(j) && cJSON_GetArraySize(j) > 0;
    sk_answer(i, ok ? j : NULL);
    cJSON_Delete(j);
    return;
  }
  P.sk.job[i].live = 1;
  P.sk.job[i].retryAt = 0;
  net_get(P.sk.job[i].url, on_sk, (void *)(uintptr_t)((P.sk.tok << 2) | (unsigned)i));
}
static void sk_job(const char *url, int kind) {
  int i = 0;
  while (i < 3 && P.sk.job[i].url[0])
    i++;
  if (i >= 3)
    return;
  snprintf(P.sk.job[i].url, sizeof P.sk.job[i].url, "%s", url);
  P.sk.job[i].kind = kind;
  P.sk.pending++;
  sk_ask(i);
}
static void sk_tick(void) {
  if (!P.sk.tok || P.sk.sent)
    return;
  double n = now_();
  for (int i = 0; i < 3; i++)
    if (P.sk.job[i].live && P.sk.job[i].retryAt && n >= P.sk.job[i].retryAt)
      sk_ask(i);
  if (!P.sk.sent && ((P.sk.quickAt && n >= P.sk.quickAt) || n >= P.sk.endAt))
    sk_finish();
}
static void load_skips(void) {
  if (P.isTrailer || P.downloadKey || P.fileKey[0] || P.skipsAsked || !P.id[0] || live_channel())
    return;
  P.skipsAsked = 1;
  const char *ts = getenv("SB_PLAY_SKIPS"); /* development: "intro:s-e,recap:s-e,outro:s-e,scene:s-e" instead of the
                                               sources (the page's skipsForTest) */
  if (ts) {
    for (const char *c = ts; c && *c; c = strchr(c, ',') ? strchr(c, ',') + 1 : NULL) {
      double a = 0, b = 0;
      if (sscanf(strchr(c, ':') ? strchr(c, ':') + 1 : c, "%lf-%lf", &a, &b) < 2)
        continue;
      if (!strncmp(c, "scene", 5)) {
        pc_add(&P.scenes, a, b);
        continue;
      }
      __typeof__(P.intro) *g = !strncmp(c, "intro", 5) ? &P.intro : !strncmp(c, "recap", 5) ? &P.recap : &P.outro;
      g->has = 1;
      g->s = a;
      g->e = b;
    }
    P.creditsAt = P.outro.has ? P.outro.s : -1;
    P.skipsOk = 1;
    return;
  }
  memset(&P.skOn, 0, sizeof P.skOn);
  P.sk.tok = ++skTok & 0x3fffffff;
  if (!P.sk.tok)
    P.sk.tok = ++skTok;
  P.sk.d = (int)(dur() + 0.5);
  P.sk.endAt = now_() + 14;
  P.sk.pending = 1; /* 1 = still adding jobs */
  /* 0. the file's own chapters, when a reader is there */
  if (player_chapters_hook && !P.isHls) {
    P.sk.chapWait = 1;
    P.sk.pending++;
    player_chapters_hook(P.url, P.isP2p);
  }
  char u[440];
  const char *vid = P.vid;
  int ne = 0;
  const char *c = vid;
  while ((c = strchr(c, ':'))) {
    ne++;
    c++;
  }
  if (!strncmp(vid, "kitsu:", 6)) {
    const char *a = vid + 6;
    const char *b = strchr(a, ':');
    P.sk.en = b ? atoi(b + 1) : 1;
    char kid[32];
    snprintf(kid, sizeof kid, "%.*s", b ? (int)(b - a) : (int)strlen(a), a);
    if (atoi(kid) > 0) {
      snprintf(u, sizeof u,
               "https://kitsu.io/api/edge/anime/%d/mappings?filter%%5BexternalSite%%5D=myanimelist%%2Fanime",
               atoi(kid));
      sk_job(u, SK_KITSU);
    }
  }
  const char *imdb = !strncmp(P.id, "tt", 2) ? P.id : !strncmp(vid, "tt", 2) ? vid : NULL;
  if (imdb) {
    char im[24];
    int k = 2;
    while (k < 22 && isdigit((unsigned char)imdb[k]))
      k++;
    snprintf(im, sizeof im, "%.*s", k, imdb);
    P.sk.isEp = !strcmp(P.type, "series") && ne >= 2;
    if (P.sk.isEp) {
      const char *l = strrchr(vid, ':'), *pp = l - 1;
      while (pp > vid && *pp != ':')
        pp--;
      P.sk.se = atoi(pp + 1);
      P.sk.en = atoi(l + 1);
    }
    if (P.sk.isEp)
      snprintf(u, sizeof u, "https://api.theintrodb.org/v3/media?imdb_id=%s&season=%d&episode=%d", im, P.sk.se,
               P.sk.en);
    else
      snprintf(u, sizeof u, "https://api.theintrodb.org/v3/media?imdb_id=%s", im);
    sk_job(u, SK_TIDB);
    if (P.sk.isEp)
      snprintf(u, sizeof u, "https://api.introdb.app/segments?imdb_id=%s&season=%d&episode=%d", im, P.sk.se, P.sk.en);
    else
      snprintf(u, sizeof u, "https://api.introdb.app/segments?imdb_id=%s&is_movie=true", im);
    sk_job(u, SK_IDB);
  }
  if (P.sk.tok)
    sk_done();
}
/* the chapters a reader found in this file: the best skip source ("Opening", "Recap", "End Credits"...); n <= 0: none
 */
static int ch_word(const char *n, const char *const *w) {
  for (; *w; w++) {
    size_t l = strlen(*w);
    for (const char *p = n; (p = strstr(p, *w)); p++) {
      int a = p == n || !(isalnum((unsigned char)p[-1]) || p[-1] == '_'),
          b = !(isalnum((unsigned char)p[l]) || p[l] == '_');
      if (a && b)
        return 1;
    }
  }
  return 0;
}
void player_chapters(const char *url, const PlayerChapter *list, int n) {
  if (!P.open || !P.sk.chapWait || P.sk.sent || strcmp(url, P.url))
    return;
  P.sk.chapWait = 0;
  static const char *const IN[] = { "intro",       "opening",    "op",        "title sequence", "main title",
                                    "main titles", "theme song", "générique", "generique",      "genérique",
                                    "génerique",   "vorspann",   NULL };
  static const char *const RE[] = { "recap",  "previously", "résumé",    "resume",  "résume",
                                    "resumé", "rückblick",  "ruckblick", "summary", NULL };
  static const char *const CR[] = {
    "credit",  "credits",   "end credits", "endcredits",       "ending",           "ed",      "outro",
    "closing", "end title", "end titles",  "générique de fin", "generique de fin", "abspann", NULL
  };
  int has[3] = { 0 };
  double ss[3] = { 0 }, ee[3] = { 0 };
  PcScenes sc = { 0 };
  for (int i = 0; i < n; i++) {
    char nm[128];
    lower(list[i].name, nm, sizeof nm);
    if (list[i].e <= list[i].s)
      continue;
    if (pc_chapter_is_scene(nm)) { /* a mid- or post-credits scene: "Skip credits" goes to it, it is not the credits */
      pc_add(&sc, list[i].s, list[i].e);
      continue;
    }
    const char *q = nm;
    static const char *const NUM[] = { "chapter",  "chapitre", "kapitel",   "capítulo",
                                       "capitulo", "capitolo", "hoofdstuk", NULL };
    for (int k = 0; NUM[k]; k++)
      if (!strncmp(q, NUM[k], strlen(NUM[k]))) {
        q += strlen(NUM[k]);
        break;
      }
    while (*q == ' ' || *q == '\t')
      q++;
    if (*q) {
      const char *d = q;
      while (isdigit((unsigned char)*d))
        d++;
      if (d > q && !*d)
        continue;
    } /* "Chapter 3": no name */
    if (strstr(nm, "cold open") || strstr(nm, "teaser"))
      continue;
    int k = ch_word(nm, IN) && !has[0] ? 0 : ch_word(nm, RE) && !has[1] ? 1 : ch_word(nm, CR) && !has[2] ? 2 : -1;
    if (k < 0)
      continue;
    has[k] = 1;
    ss[k] = list[i].s;
    ee[k] = list[i].e;
    if (k == 2 && i + 1 < n) {
      char nx[128];
      lower(list[i + 1].name, nx, sizeof nx);
      const char *pc = strstr(nx, "post"); /* credits, then a preview / post-credits scene: stop there */
      if (strstr(nx, "preview") || strstr(nx, "next episode") || strstr(nx, "next time") || strstr(nx, "stinger") ||
          strstr(nx, "bonus") || (pc && (!strncmp(pc + 4, "credits", 7) || (pc[4] && !strncmp(pc + 5, "credits", 7)))))
        ee[k] = list[i + 1].s;
    }
  }
  if (n > 0)
    sk_add(0, has, ss, ee, &sc);
  sk_done();
}

/* Kids mode, away from the parent's Live TV: nothing an addon names is shown (see restrict_to_rated) */
static int kids_restricted(void) {
  return kids_active() && strcmp(P.type, "tv");
}
/* ---- buttons ---- */
/* Next source (#501): the video's next best stream, as Play would choose it, without going back to the list. The ones
   passed over stay out for this video only (best_pass) and are never taken for failed: one that plays may just be
   the wrong one. The button goes when the search finds nothing left (nsrcNone) */
static char nsrcNone[80];
static int next_source_ok(void) { /* (not in Kids mode, as Sources: it keeps to the stream chosen for it) */
  return P.open && !P.closing && !P.isTrailer && P.st.url[0] && strcmp(P.type, "other") && strcmp(nsrcNone, P.vid) &&
         !kids_restricted() && !one_source();
}
/* what of a live channel changes its buttons while it plays */
static int live_key(void) {
  return live_tv() ? 1 | (P.lw.behind > 0) << 1 | (P.nEmb || P.nExt) << 2 : 0;
}
/* The sleep timer (Settings > Playback > Sleep timer; a phone has it in its menu): each press of its button chooses
   the next time, then "End of the episode". When it is up the film is paused, its place saved */
static int sleep_btn_on(void) {
  return !P.isTrailer && (form_touch() || sleepT.mode || !strcmp(store_get("sleepTimer", "false"), "true"));
}
static void sleep_label(char *out, size_t cap) {
  char n[8];
  int left = sleep_left(&sleepT, now_());
  snprintf(n, sizeof n, "%d", left);
  if (!sleepT.mode)
    snprintf(out, cap, "%s", T("Sleep timer"));
  else if (sleepT.mode == SLEEP_EPISODE)
    snprintf(out, cap, "%s", T("Sleep: end of episode"));
  else
    snprintf(out, cap, "%s", T1("Sleep: {n} min", "n", n));
}
static void build_btns(void) {
  const char *fid = P.nbtn && P.bIdx < P.nbtn ? P.btns[P.bIdx].id
                                              : NULL; /* the focus stays on the same button when the row changes */
  P.nbtn = 0;
  int i = 0;
#define B(ID, IC, LB, BIG)                \
  do {                                    \
    P.btns[i].id = ID;                    \
    P.btns[i].icon = IC;                  \
    snprintf(P.btns[i].lb, 48, "%s", LB); \
    P.btns[i].big = BIG;                  \
    P.btns[i].nx = 0;                     \
    i++;                                  \
  } while (0)
  int live = live_tv(); /* a broadcast: channels instead of episodes, and nothing that needs a beginning or an end */
  P.zap = live_channel() && board_channel_step(P.id, 1, NULL);
  P.liveKey = live_key();
  B("pp", "p_pause", "", 1);
  if (live && P.zap) {
    B("chp", "p_prev", T("Previous channel"), 0);
    P.btns[i - 1].nx = 1;
    B("chn", "p_next", T("Next channel"), 0);
    P.btns[i - 1].nx = 1;
  }
  if (live && P.lw.behind > 0) {
    B("live", "p_ffx", T("Go to live"), 0);
    P.btns[i - 1].nx = 1;
  }
  if (!P.isTrailer && P.next.has) {
    B("nxt", "p_next", T("Next episode"), 0);
    P.btns[i - 1].nx = 1;
  }
  if (next_source_ok()) {
    B("nsrc", "p_nsrc", T("Next source"), 0);
    P.btns[i - 1].nx = 1;
  }
  if (!P.isTrailer && !live) {
    B("beg", "restart", T("Play from the beginning"), 0);
    P.btns[i - 1].nx = 1;
  } /* films and episodes alike */
  P.nL = i;
  if (!P.isTrailer && !P.liveCh && !P.downloadKey && (!strcmp(P.type, "movie") || !strcmp(P.type, "series")) &&
      partyapp_enabled() && !kids_restricted()) /* (a party plays what its host picks: no Kids rating) */
    B("party", "set_acct", T("Watch Together"), 0);
  /* (Kids mode: the episodes' names and pictures and the streams' names are the addons' own) */
  if (!P.isTrailer && !kids_restricted() && episodic() && P.videos && cJSON_GetArraySize(P.videos))
    B("eps", "p_eps", T("Episodes"), 0);
  if (!P.isTrailer && !kids_restricted() && !one_source())
    B("src", "p_src", T("Sources"), 0);
  if (P.isTrailer) {
    if (trSubsN)
      B("cc", "p_subs", T("Subtitles"), 0);
  } /* a trailer's captions: one press on, one off */
  else if (!live || P.nEmb || P.nExt)
    B("subs", "p_subs", T("Subtitles"), 0);
  if (!P.isTrailer)
    B("aud", "p_aud", T("Audio"), 0);
  if (sleep_btn_on()) {
    char sl[48];
    sleep_label(sl, sizeof sl);
    B("slp", "p_sleep", sl, 0);
  }
  const char *am = !strcmp(P.aspect, "fill") ? "Fill the screen" : !strcmp(P.aspect, "zoom") ? "Zoom" : "Original";
  B("asp", "p_asp", T(am), 0);
#undef B
  P.nbtn = i;
  if (P.bIdx >= i)
    P.bIdx = 0;
  if (fid)
    for (int k = 0; k < i; k++)
      if (!strcmp(P.btns[k].id, fid))
        P.bIdx = k;
  const OsdGeom og = osd_geom();
  for (int k = 0; k < i; k++) {
    P.btns[k].lw = P.btns[k].lb[0] && !MAC_UI ? text_width(P.btns[k].lb, 24, 700, 0) + 22 : 0;
    P.btns[k].w = MAC_UI ? (P.btns[k].big ? 64 : 52) : P.btns[k].big ? 94 : 78;
  }
  /* where they sit before any slides aside (76 / 92 plus a 1 px edge): the left group from the left, the right group
   * from the right */
  float x = og.bx;
  for (int k = 0; k < P.nL; k++) {
    if (P.btns[k].nx)
      x += MAC_UI ? 4 : 8;
    P.btns[k].x0 = x;
    P.btns[k].y = og.rowTop + (og.rowH - P.btns[k].w) / 2;
    x += P.btns[k].w + (P.btns[k].big ? (MAC_UI ? 10 : 20) : 0);
  }
  x = og.timeR;
  for (int k = i - 1; k >= P.nL; k--) {
    x -= P.btns[k].w;
    P.btns[k].x0 = x;
    P.btns[k].y = MAC_UI ? og.rowTop + (og.rowH - P.btns[k].w) / 2 : SB_H - 54 - 94 + 8;
    x -= MAC_UI ? 8 : 18;
  }
  for (int k = 0; k < i; k++) {
    P.btns[k].x = P.btns[k].x0 + P.btns[k].dx.v;
  }
}
static int btn_index(const char *id) {
  for (int i = 0; i < P.nbtn; i++)
    if (!strcmp(P.btns[i].id, id))
      return i;
  return -1;
}

/* ---- OSD ---- */
static void arm_hide(void) {
  P.hideAt = now_() + 5;
}
/* a paused film keeps its controls three seconds longer than a playing one, then they clear off the picture */
#define PAUSED_HIDE_EXTRA 3
static void chips_in(void);
static void show_osd(int keepFocus) {
  if (P.locked)
    return; /* locked: the controls stay away until the chip is tapped */
  if (P.mode == 0 || P.mode == 3) { /* (from a card they take the focus: with it left there they never went away) */
    P.mode = 1;
    if (!keepFocus) {
      P.row = 0;
      P.bIdx = 0;
    }
  }
  int was = P.osd;
  P.skm = 0;
  P.osd = 1;
  P.pausedIdle = 0; /* any input brings the controls (and the paused dim) back */
  arm_hide();
  if (!was)
    chips_in(); /* the info chips come in again, one after the other */
}
static void hide_osd(void) {
  P.mode = 0;
  P.osd = 0;
  P.menu = 0;
}
/* paused, its controls gone a second ago (their fade is over) and no seek on its way: nothing over the film moves */
int player_resting(void) {
  return player_paused() && P.pausedIdle && now_() >= P.hideAt + PAUSED_HIDE_EXTRA + 1 && P.seekT < 0 &&
         !video_settling();
}
int player_alone(void) {
  return player_live() && video_state() == VID_PLAYING && !video_settling() && !P.mode && !P.menu && !P.prompt.k &&
         P.seekT < 0 && now_() >= P.volUntil && !nerds_on() && !asssubs_on(); /* (a styled file's lines can move) */
}
static void toggle(void) {
  if (P.rbHeld > 0)
    rebuf_skip();
  else if (paused())
    video_play();
  else {
    video_pause();
    save_progress(1);
  }
}

/* ---- seeking: presses add up and commit after 1.2 s, or on every press with Instant seeking ---- */
static void commit_seek_mode(int instant);
static void cancel_seek(void);
static double seek_by(int dir) {
  if (P.barDown)
    return -1; /* the held scrub owns the target until release */
  double d = dur();
  if (d <= 0 || (dir > 0 && at_live())) {
    if (tlog())
      fprintf(stderr, "[touch] seek %+d NOT done: the length is unknown (dur %.1f)\n", dir, d);
    return -1;
  }
  double n = now_();
  int instant = !strcmp(store_get("instantSeek", "false"), "true");
  int step = atoi(store_get("seekStep", "10"));
  if (!step)
    step = 10;
  P.rep = (n - P.lastKeyAt < 0.4 && dir == P.seekDir) ? P.rep + 1 : 0;
  P.lastKeyAt = n;
  P.seekDir = dir;
  step *= P.rep < 4 ? 1 : P.rep < 10 ? 3 : 6;
  double from = dur_from(), base = P.seekT >= 0 ? P.seekT : video_time();
  if (instant && P.seekT < 0 && P.seekLast >= 0 && video_settling())
    base = P.seekLast; /* some players still report the old position while a seek is in flight */
  if (P.seekT < 0 && (!instant || !P.skOn || n >= P.seekTxtUntil))
    P.seekOffset = 0;
  P.seekT = base + dir * step;
  if (P.seekT < from)
    P.seekT = from;
  if (P.seekT > from + d - 1)
    P.seekT = from + d - 1;
  if (P.mode == 0)
    P.skm = 1;
  else
    arm_hide();
  P.seekOffset += P.seekT - base;
  double delta = P.seekOffset;
  int dd = (int)(delta + (delta >= 0 ? 0.5 : -0.5)), a = dd < 0 ? -dd : dd;
  char m[16], s[16];
  snprintf(m, sizeof m, "%d", a / 60);
  snprintf(s, sizeof s, "%d", a % 60);
  if (a >= 60)
    snprintf(P.seekTxt, sizeof P.seekTxt, "%s%s%s%s", dd >= 0 ? "+" : "-", T1("{m}m", "m", m), a % 60 ? " " : "",
             a % 60 ? T1("{s}s", "s", s) : "");
  else
    snprintf(P.seekTxt, sizeof P.seekTxt, "%s%s", dd >= 0 ? "+" : "-", T1("{s}s", "s", s));
  P.skOn = 1; /* the pill stays put while it is up: only its number changes */
  P.seekTxtUntil = 0;
  P.seekCommitAt = n + 1.2;
  double target = P.seekT;
  if (instant)
    commit_seek_mode(instant);
  return target;
}
static void commit_seek_mode(int instant) {
  if (P.seekT < 0)
    return;
  double t = P.seekT, was = tlog() ? video_time() : 0;
  if (!partyapp_user_seek(t)) {
    cancel_seek();
    return;
  }
  P.seekT = -1;
  resume_drop();
  live_moved();
  P.seekLast = t;
  if (instant)
    video_seek_now(t, 1);
  else
    video_seek(t);
  wetrakr_seeked(t);
  if (tlog()) {
    fprintf(stderr, "[touch] seek sent: %.1f -> %.1f\n", was, t);
    tlogTarget = t;
    tlogCheckAt = now_() + 1.5;
  }
  P.seekTxtUntil = now_() + 0.9;
}
static void commit_seek(void) {
  if (P.seekT >= 0)
    P.seekOffset = 0;
  commit_seek_mode(0);
}
static void cancel_seek(void) {
  P.seekT = -1;
  P.seekLast = -1;
  P.skm = 0;
  P.skOn = 0;
  P.seekTxtUntil = 0;
}

/* ---- picture size, three states always in this order: Original (the whole picture), Fill (fills the screen: a file
   of another shape is cropped to it; a 16:9 file, which already fills it, gets a light crop) and Zoom (a 16:9 file
   with cinema bars baked in loses them; any other shape is cropped further). Chosen per title (a show keeps it from
   episode to episode), else the default from Settings ---- */
static void aspect_key(char *k, size_t cap) {
  /* (an IMDb id ends at its first colon; in "kitsu:1376" or "tmdb:603" the part before it is every title's) */
  snprintf(k, cap, "aspect_%s%.*s", strcmp(P.type, "other") ? "" : "trailer_", /* (it has its title's id) */
           (int)(strncmp(P.id, "tt", 2) ? strlen(P.id) : strcspn(P.id, ":")), P.id);
}
static void aspect_load(void) {
  char k[96];
  aspect_key(k, sizeof k);
  const char *a = store_get(k, "");
  if (!*a)
    a = store_get("aspectMode", "fit");
  snprintf(P.aspect, sizeof P.aspect, "%s", strcmp(a, "stretch") ? a : "fit");
}
/* the web sizes the picture's box (Fill / Zoom go past the screen); a TV's plane blanks for a rectangle that leaves
   the screen, so the part of that box on the screen is shown as a crop of the frame instead */
static void apply_aspect(void) {
  int vw = video_width(), vh = video_height();
  float W = SB_W, H = SB_H;
  P.lastVw = vw;
  P.lastVh = vh;
  P.layoutW = W;
  P.layoutH = H;
  P.picture = P.whole = (PicRect){ 0, 0, W, H };
  if (!vw || !vh) {
    video_set_window(0, 0, W, H);
    return;
  }
  float fit = fminf(W / vw, H / vh), fill = fmaxf(W / vw, H / vh), k = fit;
  int wide = fabsf((float)vw / vh - W / H) < 0.03f;
  if (!strcmp(P.aspect, "fill"))
    k = wide ? fit * 1.12f : fill;
  else if (!strcmp(P.aspect, "zoom"))
    k = wide ? fit * 2.39f / (W / H) : fill * 1.15f;
  float fw = roundf(vw * fit), fh = roundf(vh * fit), fx = roundf((W - fw) / 2), fy = roundf((H - fh) / 2);
  P.picture = P.whole = (PicRect){ fx, fy, fw, fh };
  if (k == fit) {
    video_set_window(fx, fy, fw, fh);
    return;
  }
  float w = roundf(vw * k), h = roundf(vh * k), x = roundf((W - w) / 2), y = roundf((H - h) / 2);
  float dx = fmaxf(0, x), dy = fmaxf(0, y), dw = fminf(W, x + w) - dx, dh = fminf(H, y + h) - dy;
  int sx = (int)roundf((dx - x) / k), sy = (int)roundf((dy - y) / k), sw = (int)roundf(dw / k),
      sh = (int)roundf(dh / k);
  if (sx + sw > vw)
    sw = vw - sx;
  if (sy + sh > vh)
    sh = vh - sy;
  video_crop_fallback(fx, fy, fw, fh);
  if (video_set_crop(sx, sy, sw, sh, dx, dy, dw, dh)) {
    P.picture = (PicRect){ dx, dy, dw, dh };
    P.whole = (PicRect){ x, y, w, h };
  } else
    video_set_window(fx, fy, fw, fh); /* no crop on this TV: the picture stays whole */
}
static int aspect_index(void) {
  static const char *A[3] = { "fit", "fill", "zoom" };
  for (int k = 0; k < 3; k++)
    if (!strcmp(A[k], P.aspect))
      return k;
  return 0;
}
/* the size by its name ("fit", "fill" or "zoom"): kept for the title and applied */
static void set_aspect(const char *name) {
  static const char *A[3] = { "fit", "fill", "zoom" };
  static const char *N[3] = { "Original", "Fill the screen", "Zoom" };
  int n = 0;
  for (int k = 0; k < 3; k++)
    if (!strcmp(A[k], name))
      n = k;
  char key[96];
  aspect_key(key, sizeof key);
  snprintf(P.aspect, sizeof P.aspect, "%s", A[n]);
  if (strcmp(P.aspect, store_get("aspectMode", "fit"))) /* (back to what Settings say: it follows Settings again) */
    store_set(key, P.aspect);
  else
    store_remove(key);
  apply_aspect();
  /* paused: the TV shows the new size with its next frame, when play resumes (asking for the same frame again was a
     seek: the stream buffered, a trailer jumped back) */
  int b = btn_index("asp");
  if (b >= 0) {
    snprintf(P.btns[b].lb, 48, "%s", T(N[n]));
    P.btns[b].lw = text_width(P.btns[b].lb, 24, 700, 0) + 22;
  } /* the button names the mode it is in */
}
static void next_aspect(void) {
  static const char *A[3] = { "fit", "fill", "zoom" };
  set_aspect(A[(aspect_index() + 1) % 3]);
}

/* ---- prompts: skip intro / recap, the credits card ---- */
#define STILL_WAIT_S 60 /* how long an episode that ended waits for "Are you still watching?" */
static int in_seg(int has, double s, double e, double t, double tail) {
  return has && t >= s && t < e - tail;
}
static void paint_prompt(void) {
  if (P.prompt.k)
    P.shown = P.prompt;
}
static char (*shuffleIds)[80];
static int shuffleCount, shufflePos;
static void shuffle_clear(void) {
  free(shuffleIds);
  shuffleIds = NULL;
  shuffleCount = shufflePos = 0;
}
/* the queue follows whatever episode is loaded: a queued one moves the position, any other leaves the shuffle */
static void shuffle_follow(const char *vid) {
  for (int i = 0; shuffleIds && i < shuffleCount; i++)
    if (!strcmp(vid, shuffleIds[i])) {
      shufflePos = i;
      return;
    }
  shuffle_clear();
}
static void choose_prepared(const char *vid, int fromStart);
static void go_next(void);
static void next_auto(void);
/* the focus leaves a prompt: to the controls when they are up, and they go away by themselves as ever */
static void prompt_blur(void) {
  if (P.mode != 3)
    return;
  P.mode = P.osd ? 1 : 0;
  if (P.osd)
    arm_hide();
}
static void dismiss_prompt(void) {
  if (P.prompt.k)
    P.dismissed[P.prompt.k] = 1;
  P.prompt.k = 0;
  prompt_blur();
  paint_prompt();
}
static void prompt_go(int i) {
  if (!P.prompt.k || i >= P.prompt.nbtn)
    return;
  const char *id = P.prompt.b[i].id;
  if (!strcmp(id, "skip")) {
    double to = P.prompt.b[i].to;
    if (P.prompt.k != 4)
      P.dismissed[P.prompt.k] = 1; /* (skip credits comes back for the next scene) */
    else
      P.sceneTo = to;
    P.prompt.k = 0;
    prompt_blur();
    paint_prompt();
    if (partyapp_user_seek(to)) {
      cancel_seek(); /* (one still queued would undo this) */
      resume_drop();
      video_seek(to);
    }
  } else if (!strcmp(id, "credits"))
    dismiss_prompt();
  else
    go_next();
}
/* Auto-play next episode is on, there is one, and the sleep timer does not stop at the end of this one */
static int next_by_itself(void) {
  return P.next.has && sleepT.mode != SLEEP_EPISODE && strcmp(store_get("bingeWatch", "true"), "false") &&
         strcmp(store_get("enableNextVideo", "true"), "false");
}
/* when somebody last did something: here, or from another device */
static double somebody_at(void) {
  return fmax(now_() - app_idle(), stillIn);
}
static int still_wanted(void) {
  return still_ask(&stillT, somebody_at(), atoi(store_get("stillWatching", "0")));
}
static void check_prompt(void) {
  double d = dur();
  if (d <= 0 || P.seekT >= 0 || !r81_place_sure())
    return; /* (#81: the credits card and its autoplay wait for the stream's own clock) */
  double t = video_time();
  int want = 0, big = 0, waits = 0;
  if (in_seg(P.intro.has, P.intro.s, P.intro.e, t, 2) && !P.dismissed[1])
    want = 1;
  else if (in_seg(P.recap.has, P.recap.s, P.recap.e, t, 2) && !P.dismissed[2])
    want = 2;
  else if (!P.dismissed[3] && (P.next.has || P.sim) && !live_channel()) {
    int due = credit_prompt_due(d, t, P.next.has, P.outro.has, P.outro.s);
    /* (credits marked in the last seconds are waited for: the next episode is not to begin before them) */
    int late = P.outro.has && t < P.outro.s ? 0 : credit_prompt_due(d, t, 1, 0, 0);
    int card = P.next.has ? pc_card(&P.scenes, P.outro.has, P.outro.e, d, t, due, late)
                          : 2 * due; /* (something similar starts nothing by itself) */
    if (card || P.askEnd) {
      want = 3;
      big = 1;
      waits = card == 1;
    }
  }
  /* the next scene during or after the credits a source names, offered once the credits are on (the card with the next
     episode goes first: "Watch credits" brings this one) */
  double scene = want || P.dismissed[4] ? -1 : pc_target(&P.scenes, P.creditsAt, t);
  if (scene == P.sceneTo)
    scene = -1;
  if (scene >= 0)
    want = 4;
  if (want == 4 && P.prompt.k == 4) {
    P.prompt.b[0].to = scene; /* (the next one, when the playhead moved past a scene) */
    paint_prompt();
    return;
  }
  if (want == P.prompt.k && (want != 3 || waits == P.prompt.waits)) {
    if (big && P.mode == 0 && !P.osd)
      P.mode = 3; /* the controls, a panel or a jump took the focus and are gone: it is the card's again, as its two
                     keys say */
    return;
  }
  P.prompt.k = want;
  P.prompt.waits = waits;
  P.prompt.big = big;
  P.prompt.autoN = P.prompt.ask = 0;
  P.prompt.nbtn = 0;
  if (want == 1 || want == 2) {
    P.prompt.b[0].id = "skip";
    snprintf(P.prompt.b[0].lb, 48, "%s", T(want == 1 ? "Skip intro" : "Skip recap"));
    P.prompt.b[0].to = want == 1 ? P.intro.e : P.recap.e;
    P.prompt.b[0].main = 0;
    P.prompt.nbtn = 1;
    /* with "Skip intros by themselves" on, the pill fills up and skips by itself when full (about 6 s, less when the
     * part ends sooner); OK skips now, a pause stops it. Off (the default, #9): it skips only when pressed */
    if (!paused() && !partyapp_active() && /* (in a room it would move everybody, or be refused: the button does it) */
        !strcmp(store_get("autoSkipIntro", "false"), "true")) {
      double e = want == 1 ? P.intro.e : P.recap.e, dd = e - t - 1;
      P.prompt.autoN = 1;
      P.prompt.t0 = now_();
      P.prompt.adur = dd < 2.5 ? 2.5 : dd > 6 ? 6 : dd;
    }
  } else if (want == 4) {
    P.prompt.b[0].id = "skip";
    snprintf(P.prompt.b[0].lb, 48, "%s", T("Skip credits"));
    P.prompt.b[0].to = scene;
    P.prompt.b[0].main = 0;
    P.prompt.nbtn = 1;
  } else if (want == 3) {
    P.prompt.b[0].id = "credits";
    snprintf(P.prompt.b[0].lb, 48, "%s", T("Watch credits"));
    P.prompt.b[0].main = 0;
    P.prompt.b[1].id = P.next.has ? "next" : "sim";
    snprintf(P.prompt.b[1].lb, 48, "%s", T(P.next.has ? "Next episode" : "Something similar"));
    P.prompt.b[1].main = 1;
    P.prompt.nbtn = 2;
    /* credits + autoplay on: "Next episode" fills up and plays by itself unless you pick something */
    if (!waits && next_by_itself()) {
      P.prompt.ask = still_wanted();
      P.prompt.autoN = !P.prompt.ask;
      P.prompt.t0 = P.prompt.tick = now_();
      P.prompt.adur = 10;
    }
  }
  P.prompt.idx = P.prompt.nbtn ? P.prompt.nbtn - 1 : 0;
  if (want && big && P.mode == 0)
    P.mode = 3; /* the credits card takes the focus */
  if (!want)
    prompt_blur();
  paint_prompt();
}

/* ---- next episode: keep the season pack or release when it has the next file ---- */
static char closeVid[80];
static void play_stream(const Stream *s, const char *vid, double startAt);
static void prepare(const char *vid, double startAt, int keepSubs);
static int ph_rate_sync(void);
#if SB_HAS_FILES
static void file_start(double at);
#endif
/* this stream again from its link, at a place */
static void play_again(double at) {
#if SB_HAS_FILES
  if (P.fileKey[0]) {
    int was = P.live && paused();
    file_start(resume_sane(at) ? at : 0);
    P.heldOn = was;
    return;
  }
#endif
  Stream again = P.st;
  char vid[80];
  snprintf(vid, sizeof vid, "%s", P.vid);
  double delay = P.subDelay; /* (the same file, and the same subtitle by core/trackmem.h) */
  int held = P.live && paused();
  play_stream(&again, vid, resume_sane(at) ? at : 0);
  P.heldOn = held;
  P.subDelay = delay;
}
static int can_play(const Stream *s) {
  return !(s->p2p || !strncmp(s->url, "p2p://", 6)) || p2p_available();
} /* P2P streams need the engine library beside the app */
static void info_hash(const char *u, char *out) {
  out[0] = 0;
  const char *p = NULL;
  if (!strncmp(u, "p2p://", 6))
    p = u + 6;
  else if ((p = strstr(u, "ih=")))
    p += 3;
  else if ((p = strstr(u, "/torrents/")))
    p += 10;
  if (!p)
    return;
  int n = 0;
  while (n < 40 && isxdigit((unsigned char)p[n]))
    n++;
  if (n == 40) {
    for (int i = 0; i < 40; i++)
      out[i] = (char)tolower((unsigned char)p[i]);
    out[40] = 0;
  }
}
/* Compare the name on either side of SxxExx, including the encoding and release group when supplied. */
static void episode_release(const Stream *s, char out[512]) {
  const char *name = s->filename[0] ? s->filename : s->title;
  if (s->filename[0]) {
    const char *sep = strrchr(name, '/');
    if (sep)
      name = sep + 1;
  }
  size_t len = strcspn(name, "\r\n");
  snprintf(out, 512, "%.*s", (int)len, name);
  char *ext = strrchr(out, '.');
  if (ext && (!strcasecmp(ext, ".mkv") || !strcasecmp(ext, ".mp4") || !strcasecmp(ext, ".avi")))
    *ext = 0;
  size_t n = strlen(out);
  for (size_t i = 1; i + 6 < n; i++) {
    char *p = out + i;
    if (isalnum((unsigned char)p[-1]) || (p[0] != 's' && p[0] != 'S') ||
        !isdigit((unsigned char)p[1]) || !isdigit((unsigned char)p[2]) || (p[3] != 'e' && p[3] != 'E') ||
        !isdigit((unsigned char)p[4]) || !isdigit((unsigned char)p[5]))
      continue;
    size_t end = i + 6;
    while (end < n && isdigit((unsigned char)out[end]))
      end++;
    if (end < n && !isalnum((unsigned char)out[end])) {
      memmove(p + 4, out + end, n - end + 1);
      return;
    }
  }
  out[0] = 0;
}
/* a torrent whose addon does not say which file: all the episodes of a pack have this one address, and the file is
   found by the episode (p2p_episode). Where it was not, the next one would be the same file again */
static int whole_torrent(const char *url) {
  return !strncmp(url, "p2p://", 6) && strlen(url) > 47 && url[46] == '/' && (!url[47] || url[47] == '?');
}
static int next_release(const Stream *s) {
  const Stream *prev = &P.previousEpisode;
  if (!p2p_pack_wrong(s->url) && whole_torrent(prev->url) && whole_torrent(s->url) &&
      !strncasecmp(prev->url, s->url, 46))
    return 2; /* (the same pack) */
  if (!strcmp(prev->url, s->url))
    return 0;
  if (!strncmp(prev->url, "p2p://", 6) && !strncmp(s->url, "p2p://", 6) &&
      !strncasecmp(prev->url, s->url, strcspn(prev->url, "?")) &&
      strcspn(prev->url, "?") == strcspn(s->url, "?"))
    return 0; /* the same torrent file with different trackers is still the previous episode */

  char a[41], b[41];
  info_hash(prev->url, a);
  info_hash(s->url, b);
  if (*a && !strcmp(a, b))
    return 2;

  int sameAddon = prev->addonKey && s->addonKey ? prev->addonKey == s->addonKey
                                               : prev->addon[0] && !strcmp(prev->addon, s->addon);
  if (!sameAddon)
    return 0;
  if (prev->binge[0] && !strcmp(prev->binge, s->binge))
    return 1;

  char first[512], next[512];
  episode_release(prev, first);
  episode_release(s, next);
  return *first && !strcasecmp(first, next);
}
static void go_next(void) {
  if (P.next.has && !P.nextTried) {
    P.nextTried = 1;
    next_auto();
  } else if (P.next.has) {
    mark_watched(0);
    snprintf(closeVid, sizeof closeVid, "%s", P.next.vid);
    close_player(1, 0);
  } else if (P.sim)
    close_player(0, 1);
}

/* ---- trays ---- */
static int focusable(const TItem *it) {
  return it && it->k != 0 && it->k != 1;
}
static int first_on(const TItem *l, int n) {
  for (int i = 0; i < n; i++)
    if (l[i].on && focusable(&l[i]))
      return i;
  for (int i = 0; i < n; i++)
    if (focusable(&l[i]))
      return i;
  return -1;
}
static int ep_season(const cJSON *v) {
  return cJSON_GetObjectItem(v, "season") ? (int)js_num(v, "season", 1) : 1;
}
/* a season's episodes in order (the numbers read once: a list can hold a thousand, newest first) */
typedef struct {
  const cJSON *v;
  double num;
} TrayEp;
static int season_eps(int season, TrayEp *out, int max) {
  int n = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, P.videos)
    if (n < max && ep_season(v) == season) {
      TrayEp e = { v, sb_video_number(v, 0) };
      int j = n++;
      for (; j > 0 && out[j - 1].num > e.num; j--)
        out[j] = out[j - 1];
      out[j] = e;
    }
  return n;
}
static TItem *add_item(TItem *list, int *n, int max, int k) {
  if (*n >= max)
    return NULL;
  TItem *it = &list[(*n)++];
  memset(it, 0, sizeof *it);
  it->k = k;
  return it;
}
static TItem *col_add(TCol *c, int k) {
  c->items = realloc(c->items, (c->n + 1) * sizeof *c->items);
  TItem *it = &c->items[c->n++];
  memset(it, 0, sizeof *it);
  it->k = k;
  return it;
}
static void cols_clear(void) {
  for (int i = 0; i < 4; i++) {
    free(P.tray.cols[i].items);
    P.tray.cols[i].items = NULL;
    P.tray.cols[i].n = 0;
    P.tray.cols[i].vl[0] = 0; /* (a tab's column beside another's value: "Style 0.00 s") */
  }
  P.tray.ncols = 0;
}
/* ---- the sources tray: a header per addon serving the video, in the user's order; each addon is asked only when its
   header comes into view or is opened (no wait for the slowest), and everything is let go when the tray closes ---- */
typedef struct {
  int k; /* 0 a note, 1 waiting, 3 a stream, 5 an addon's header */
  int g, i;
  float y, h;
} SRow;
static struct {
  SRow *r;
  int n, cap, idx;
  int focusPlaying, playingGroup, playingItem;
  Mo y, plY, plH, plA;
  float tot;
} SR;
static unsigned srcAsk;
/* the trays' small motions, all tweens on quads already drawn: the tab pill gliding (and lighting up when focused),
   the contents swapping tabs (out and in, sliding the way of the move), the column's backdrop following the focus,
   a list fading in when what it lists changes, the tick fading in where the choice went, a value fading up when it
   changes, the lit dot of a value that cycles gliding to its place */
static const float C_GLIDE[4] = { .25f, 1, .5f, 1 }; /* GLIDE_EASE's curve, for the Mo motions */
static struct {
  Mo tabX, tabW, tabF;
  int tabSeen;
  Mo swA;
  int swDir, swPend;
  Mo colBX, colBA;
  int colBSeen;
  int quiet;
  unsigned colSig[4], rowSig;
  Mo colA[4], rowA;
  int onIdx[4], rowOn;
  Mo chkA[4], rowChk;
  int vkC;
  char vkU[8];
  Mo vkA;
  Mo dot[4];
  int dotSeen[4]; /* 0 the picture size, 1 subtitle size, 2 colour, 3 background */
  Mo swK[2];
  int swFrom[2], swCur[2],
      swSeen[2]; /* the colour and background swatches: the one before, the one now, how far it has come */
} TM;
static void tm_tick(float dt) {
  Mo *m[] = { &TM.tabX, &TM.tabW,   &TM.tabF,   &TM.swA,    &TM.colBX,  &TM.colBA,  &TM.rowA,  &TM.rowChk,
              &TM.vkA,  &TM.dot[0], &TM.dot[1], &TM.dot[2], &TM.dot[3], &TM.swK[0], &TM.swK[1] };
  for (size_t i = 0; i < sizeof m / sizeof *m; i++)
    mo_tick(m[i], dt);
  for (int i = 0; i < 4; i++) {
    mo_tick(&TM.colA[i], dt);
    mo_tick(&TM.chkA[i], dt);
  }
}
static void tm_reset(void) { /* a tray opening: everything where it is, nothing gliding in from an old place */
  TM.tabSeen = TM.colBSeen = TM.swPend = 0;
  mo_set(&TM.swA, 1);
  mo_set(&TM.colBA, 0);
  mo_set(&TM.tabF, 0);
  mo_set(&TM.vkA, 1);
  TM.vkU[0] = 0;
  for (int i = 0; i < 4; i++) {
    mo_set(&TM.colA[i], 1);
    mo_set(&TM.chkA[i], 1);
    TM.onIdx[i] = -2;
    TM.colSig[i] = 0;
  }
  mo_set(&TM.rowA, 1);
  mo_set(&TM.rowChk, 1);
  TM.rowOn = -2;
  TM.rowSig = 0;
  for (int i = 1; i < 4; i++)
    TM.dotSeen[i] = 0;
  TM.swSeen[0] = TM.swSeen[1] = 0;
}
static unsigned str_sig(unsigned h, const char *s) {
  while (*s)
    h = h * 31 + (unsigned char)*s++;
  return h * 31 + 7;
}
static int sub_filter(const TItem *it) {
  return !strncmp(it->u, "lang:", 5) || !strncmp(it->u, "provider:", 9);
}
static void browse_subs(const TItem *it) {
  P.browseProvider = 0;
  if (!strncmp(it->u, "lang:", 5))
    snprintf(P.subLang, sizeof P.subLang, "%s", it->u + 5);
  else
    P.browseProvider = it->i + 1;
}
static int item_on(const TItem *it) {
  return !sub_filter(it) ? it->on && !it->tool : it->d > 0;
}
/* after each rebuild: a list whose items changed fades in, a tick that moved fades in at its new place */
static void tm_after(void) {
  for (int c = 0; c < 4; c++) {
    unsigned h = 1;
    int on = -1;
    const TCol *col = &P.tray.cols[c];
    if (c < P.tray.ncols)
      for (int i = 0; i < col->n; i++) {
        h = str_sig(h * 13 + (unsigned)col->items[i].k, col->items[i].lb);
        if (!col->items[i].tool)
          h = str_sig(h, col->items[i].sub); /* (a tool's line under it is its state, not the list) */
        if (on < 0 && item_on(&col->items[i]))
          on = i;
      }
    if (!TM.quiet && TM.colSig[c] && h != TM.colSig[c]) {
      mo_set(&TM.colA[c], 0);
      mo_to(&TM.colA[c], 1, .22f, C_OUT, 0);
    }
    if (!TM.quiet && TM.onIdx[c] != -2 && on != TM.onIdx[c] && on >= 0) {
      mo_set(&TM.chkA[c], 0);
      mo_to(&TM.chkA[c], 1, .2f, C_EASE, 0);
    }
    TM.colSig[c] = h;
    TM.onIdx[c] = on;
  }
  unsigned h = 1;
  int on = -1;
  for (int i = 0; i < P.tray.n; i++) {
    h = str_sig(h * 13 + (unsigned)P.tray.row[i].k, P.tray.row[i].lb);
    if (on < 0 && P.tray.row[i].on)
      on = i;
  }
  if (!TM.quiet && TM.rowSig && h != TM.rowSig) {
    mo_set(&TM.rowA, 0);
    mo_to(&TM.rowA, 1, .22f, C_OUT, 0);
  }
  if (!TM.quiet && TM.rowOn != -2 && on != TM.rowOn && on >= 0) {
    mo_set(&TM.rowChk, 0);
    mo_to(&TM.rowChk, 1, .2f, C_EASE, 0);
  }
  TM.rowSig = h;
  TM.rowOn = on;
}
/* a value that cycles (the picture size, the subtitles' style): one dot per choice, the lit one gliding to the current
 */
static void cycle_dots(int which, int n, int cur, float x, float y, float gap, float r, uint32_t dim, uint32_t lit,
                       int alignRight) {
  /* the current choice is a short pill, the others dots; as the choice moves the pill flows from one into the next
     (each dot's length follows how near the gliding choice is to it), the row staying centred on x (or ending at x) */
  if (!TM.dotSeen[which]) {
    mo_set(&TM.dot[which], (float)cur);
    TM.dotSeen[which] = 1;
  } else
    mo_to(&TM.dot[which], (float)cur, GLIDE_DUR * .9f, C_GLIDE, 0);
  float d = 2 * r, L = 3.4f * d, sp = gap - d, w[8], tot = 0;
  if (n > 8)
    n = 8;
  for (int i = 0; i < n; i++) {
    float k = 1 - fabsf(i - TM.dot[which].v);
    k = k < 0 ? 0 : k;
    w[i] = d + (L - d) * k;
    tot += w[i] + (i ? sp : 0);
  }
  float xx = alignRight ? x - tot : x - tot / 2;
  for (int i = 0; i < n; i++) {
    float k = 1 - fabsf(i - TM.dot[which].v);
    k = k < 0 ? 0 : k;
    gfx_rrect(xx, y - r, w[i], d, r, k > 0.01f ? col_mix(dim, lit, k) : dim);
    xx += w[i] + sp;
  }
}
/* the subtitles' colour and background as a round swatch: the colour itself; no background a small checkerboard, that
   checkerboard darker as the background does, at the last step plain black. A new choice comes in over the old one,
   growing a little into place as the old one fades (one short ease, nothing that repeats) */
static GLuint checkTex;
static void swatch_one(int which, int v, float cx, float cy, float r, float a) {
  if (a <= 0.004f)
    return;
  uint32_t A = (uint32_t)(a * 255 + .5f) << 24;
  if (which == 0)
    gfx_circle(cx, cy, r, (hexcol(SUB_COLORS[v]) & 0xffffff) | A);
  else if (v >= SUBBG_N - 1)
    gfx_circle(cx, cy, r, A);
  else {
    if (!checkTex) {
      unsigned char px[4 * 4 * 4];
      for (int i = 0; i < 16; i++) {
        unsigned char g = ((i & 3) + (i >> 2)) & 1 ? 150 : 236;
        px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = g;
        px[i * 4 + 3] = 255;
      }
      checkTex = gfx_tex_create(px, 4, 4, 4, 0);
    }
    int g = (int)(255 * (1 - subbg_alpha(v)) + 0.5f);
    uint32_t tint = RGB(g, g, g); /* (the black over it, as dark as the background is) */
    gfx_image(checkTex, cx - r, cy - r, 2 * r, 2 * r, r, (tint & 0xffffff) | A, 0, 0, 1, 1);
  }
}
static void swatch_draw(int which, int v, float cx, float cy, float r) {
  if (!TM.swSeen[which]) {
    TM.swSeen[which] = 1;
    TM.swCur[which] = TM.swFrom[which] = v;
    mo_set(&TM.swK[which], 1);
  } else if (v != TM.swCur[which]) {
    TM.swFrom[which] = TM.swCur[which];
    TM.swCur[which] = v;
    mo_set(&TM.swK[which], 0);
    mo_to(&TM.swK[which], 1, .22f, C_OUT, 0);
  }
  float k = TM.swK[which].v;
  if (k < 1)
    swatch_one(which, TM.swFrom[which], cx, cy, r, 1 - k);
  swatch_one(which, v, cx, cy, r * (.84f + .16f * k), k < 1 ? fminf(1, k * 1.6f) : 1);
  gfx_ring(cx - r, cy - r, 2 * r, 2 * r, r, 1.5f, WHITE_A(64)); /* its edge, so black shows on the dark tray */
}
#define SRC_W 1000.0f /* the tray */
#define SRC_RW (SRC_W - 62) /* a row */
#define SRC_LH 600.0f /* the list's window at most */
#define SRC_VH      \
  (fminf(           \
      SRC_LH,       \
      fmaxf(150.0f, \
            SR.tot - 10))) /* the list's window: as tall as what is in it (groups folded, it shrinks), up to SRC_LH */
static int src_tray(void) {
  int ak = P.tray.kind < 0 ? -P.tray.kind : P.tray.kind;
  return ak == 2 || ak == 5;
}
static void srcs_free(void) {
  for (int i = 0; i < P.srcs.ng; i++) {
    free(P.srcs.g[i].items);
    free(P.srcs.g[i].h);
  }
  memset(&P.srcs, 0, sizeof P.srcs);
  free(SR.r);
  SR.r = NULL;
  SR.n = SR.cap = 0;
  SR.idx = -1;
}
static void src_rows(void);
static int src_same_addon(unsigned long long key, const char *name) {
  if (P.st.addonKey && key)
    return P.st.addonKey == key;
  return P.st.addon[0] && !strcmp(name, P.st.addon);
}
static int src_match(const Stream *s) {
  if (!s->url[0])
    return 0;
  int sameAddon = src_same_addon(s->addonKey, s->addon);
  if (!sameAddon && (P.st.addonKey || P.st.addon[0]))
    return 0;
  if (!strcmp(s->url, P.st.url) || !strcmp(s->url, P.url) || (P.altTried && !strcmp(s->url, P.alt)))
    return 3;
  if (s->p2p && P.st.p2p) {
    size_t n = strcspn(s->url, "?");
    if (strcspn(P.st.url, "?") == n && !strncasecmp(s->url, P.st.url, n))
      return 3;
  }
  if (sameAddon && P.st.hash[0] && !strcmp(s->hash, P.st.hash))
    return 2;
  if (sameAddon && P.st.filename[0] && !strcmp(s->filename, P.st.filename))
    return 1;
  if (sameAddon && P.st.title[0] && !strcmp(s->title, P.st.title) && !strcmp(s->name, P.st.name))
    return 1;
  return 0;
}
static int src_playing_group(void) {
  if (strcmp(P.srcs.vid, P.vid))
    return -1;
  for (int i = 0; i < P.srcs.ng; i++) {
    const StreamAddon *addon = &P.srcs.g[i].addon;
    if (src_same_addon(addon->key, addon->name))
      return i;
  }
  return -1;
}
static int src_find(unsigned tok) {
  if (!tok)
    return -1;
  for (int i = 0; i < P.srcs.ng; i++)
    if (P.srcs.g[i].tok == tok)
      return i;
  return -1;
}
static void on_src_part(StreamGroup *g, int gi, void *ud) {
  (void)gi;
  int k = P.open ? src_find((unsigned)(uintptr_t)ud) : -1;
  if (k < 0) {
    free(g->items);
    return;
  } /* a list for a tray since closed: dropped */
  /* "Sources in these languages only": the tray lists no other audio language (the stream playing stays) */
  g->n = best_hide_filter(g->items, g->n, k == src_playing_group() && P.st.url[0] ? src_match : NULL);
  free(P.srcs.g[k].items);
  free(P.srcs.g[k].h);
  P.srcs.g[k].items = g->items;
  P.srcs.g[k].n = g->n;
  P.srcs.g[k].h =
      calloc(g->n ? g->n : 1, sizeof(float)); /* the list is ours now; its rows measured once, as they come */
  if (!P.srcs.g[k].h) {
    free(g->items);
    P.srcs.g[k].items = NULL;
    P.srcs.g[k].n = 0;
  }
}
static void on_src_done(int total, void *ud) {
  (void)total;
  int k = P.open ? src_find((unsigned)(uintptr_t)ud) : -1;
  if (k < 0)
    return;
  P.srcs.g[k].tok = 0;
  __typeof__(P.srcs.g[0]) *g = &P.srcs.g[k];
  /* A refreshed or shortened list may omit the stream whose file is still playing. */
  if (k == src_playing_group() && P.st.url[0]) {
    int found = 0;
    for (int i = 0; i < g->n && !found; i++)
      found = src_match(&g->items[i]);
    if (!found) {
      Stream *items = realloc(g->items, (g->n + 1) * sizeof *items);
      if (items) {
        g->items = items;
        float *heights = realloc(g->h, (g->n + 1) * sizeof *heights);
        if (heights) {
          g->h = heights;
          g->h[g->n] = 0;
          g->items[g->n++] = P.st;
        }
      }
    }
  }
  g->st = g->n ? 2 : 3;
  int any = 0;
  for (int i = 0; i < g->n; i++)
    if (g->items[i].url[0])
      any = 1;
  if (!any && g->open && !g->touched) {
    g->open = 0;
    g->leaving = g->seen;
    if (g->seen)
      mo_to(&g->fa, 0, .2f, C_EASE, 0);
  } /* nothing from it: its header alone, folded (opened again on OK) */
  else if (g->seen) {
    mo_set(&g->ia, 0);
    mo_to(&g->ia, 1, .24f, C_OUT, 0);
  } /* its rows fade in where the waiting ones were */
  if (src_tray())
    src_rows();
}
/* a folded list's rows go once it has closed */
static void src_tick(float dt) {
  int gone = 0;
  for (int i = 0; i < P.srcs.ng; i++) {
    __typeof__(P.srcs.g[0]) *g = &P.srcs.g[i];
    mo_tick(&g->fa, dt);
    mo_tick(&g->bh, dt);
    mo_tick(&g->ia, dt);
    if (g->leaving && !g->fa.on && !g->bh.on) {
      g->leaving = 0;
      gone = 1;
    }
  }
  if (gone && src_tray())
    src_rows();
}
static void src_ask(int k) {
  if (k < 0 || k >= P.srcs.ng || P.srcs.g[k].st)
    return;
  P.srcs.g[k].st = 1;
  if (!++srcAsk)
    ++srcAsk;
  P.srcs.g[k].tok = srcAsk;
  src_rows();
  sb_streams_one(P.type, P.srcs.vid, k, on_src_part, on_src_done, (void *)(uintptr_t)srcAsk);
} /* (an addon that is gone answers at once: empty) */
static void srcs_begin(const char *vid) {
  if (P.srcs.on && !strcmp(P.srcs.vid, vid))
    return;
  srcs_free();
  StreamAddon *addons = malloc(ADDONS_MAX * sizeof *addons);
  if (!addons)
    return;
  snprintf(P.srcs.vid, sizeof P.srcs.vid, "%s", vid);
  P.srcs.on = 1;
  int n = sb_stream_addons(P.type, vid, addons, ADDONS_MAX);
  for (int i = 0; i < n; i++) {
    P.srcs.g[i].addon = addons[i];
    if (!P.srcs.g[i].addon.name[0])
      snprintf(P.srcs.g[i].addon.name, sizeof P.srcs.g[i].addon.name, "%s", T("Addon"));
    P.srcs.g[i].open = 1;
  }
  free(addons);
  P.srcs.ng = n;
}
/* a stream row's height: its name (up to 3 lines) and its words (up to 6), each cut with an ellipsis past that */
#define SN_PX 27 /* a stream's name: 27 px on 34 */
#define SN_LH 34.0f
#define SD_PX 24 /* its words: 24 px on 33, at most SD_MAX lines */
#define SD_LH 33.0f
#define SD_MAX 6
#define SRC_CACHE_ICO 24.0f
static float src_row_h(const Stream *s) {
  float cacheW = stream_cache_icon(s) ? SRC_CACHE_ICO + 10 : 0;
  int nl = text_wrap_count(s->name[0] ? s->name : s->addon, SRC_RW - 44 - 150 - cacheW, 3, SN_PX, 700, 0),
      dl = s->title[0] ? text_wrap_count(s->title, SRC_RW - 44, SD_MAX, SD_PX, 400, 0) : 0;
  return 18 + (nl ? nl : 1) * SN_LH + (dl ? 8 + dl * SD_LH : 0) + 18;
}
static SRow *sr_add(int k, int g, int i) {
  if (SR.n >= SR.cap) {
    int c = SR.cap ? SR.cap * 2 : 64;
    SRow *r = realloc(SR.r, c * sizeof *r);
    if (!r)
      return NULL;
    SR.r = r;
    SR.cap = c;
  }
  SRow *x = &SR.r[SR.n++];
  memset(x, 0, sizeof *x);
  x->k = k;
  x->g = g;
  x->i = i;
  return x;
}
static int src_focusable(int i) {
  return i >= 0 && i < SR.n && (SR.r[i].k == 5 || (SR.r[i].k == 3 && P.srcs.g[SR.r[i].g].open));
} /* (a folding list's rows are only drawn) */
static void src_rows(void) {
  int fk = -1, fg = -1, fi = -1;
  if (src_focusable(SR.idx)) {
    fk = SR.r[SR.idx].k;
    fg = SR.r[SR.idx].g;
    fi = SR.r[SR.idx].i;
  }
  SR.playingGroup = SR.playingItem = -1;
  if (!strcmp(P.srcs.vid, P.vid)) {
    int quality = 0;
    for (int g = 0; g < P.srcs.ng; g++)
      for (int i = 0; i < P.srcs.g[g].n; i++) {
        int match = src_match(&P.srcs.g[g].items[i]);
        if (match > quality) {
          quality = match;
          SR.playingGroup = g;
          SR.playingItem = i;
        }
      }
    if (SR.focusPlaying && SR.playingGroup >= 0 && !P.srcs.g[SR.playingGroup].open) {
      __typeof__(P.srcs.g[0]) *g = &P.srcs.g[SR.playingGroup];
      g->open = 1;
      g->leaving = 0;
      mo_to(&g->fa, 1, .26f, C_OUT, 0);
    }
  }
  SR.n = 0;
  for (int g = 0; g < P.srcs.ng; g++) {
    sr_add(5, g, -1);
    if (!P.srcs.g[g].open && !P.srcs.g[g].leaving)
      continue;
    int st = P.srcs.g[g].st;
    if (st <= 1) {
      sr_add(1, g, 0);
      sr_add(1, g, 1);
    } else {
      int any = 0;
      for (int i = 0; i < P.srcs.g[g].n; i++)
        if (P.srcs.g[g].items[i].url[0]) {
          sr_add(3, g, i);
          any = 1;
        }
      if (!any)
        sr_add(0, g, 0);
    }
  }
  if (!P.srcs.ng)
    sr_add(0, -1, 0);
  /* where each row ends up; a folding list's rows stay under their header (they take no room) */
  float y = 0, body = 0;
  int bg = -1;
  for (int i = 0; i <= SR.n; i++) {
    SRow *r = i < SR.n ? &SR.r[i] : NULL;
    if ((!r || r->k == 5) && bg >= 0) {
      __typeof__(P.srcs.g[0]) *g = &P.srcs.g[bg];
      g->bhT = g->open ? body : 0;
      if (g->open)
        y += body;
      if (!g->seen) {
        mo_set(&g->bh, g->bhT);
        mo_set(&g->fa, g->open);
        mo_set(&g->ia, 1);
        g->seen = 1;
      } else
        mo_to(&g->bh, g->bhT, GLIDE_DUR, C_GLIDE, 0);
      bg = -1;
    }
    if (!r)
      break;
    if (r->k == 5 && i)
      y += 14;
    if (r->k == 3) {
      float *h = &P.srcs.g[r->g].h[r->i];
      if (*h <= 0)
        *h = src_row_h(&P.srcs.g[r->g].items[r->i]);
      r->h = *h;
    } else
      r->h = r->k == 5 ? 60 : r->k == 1 ? 18 + SN_LH + 8 + SD_LH + 18 : 60;
    if (r->k == 5) {
      r->y = y;
      y += r->h + 10;
      bg = r->g;
      body = 0;
    } else if (bg >= 0) {
      r->y = y + body;
      body += r->h + 10;
    } else {
      r->y = y;
      y += r->h + 10;
    }
  }
  SR.tot = y;
  SR.idx = -1;
  if (SR.focusPlaying && SR.playingGroup >= 0)
    for (int i = 0; i < SR.n; i++)
      if (SR.r[i].k == 3 && SR.r[i].g == SR.playingGroup && SR.r[i].i == SR.playingItem) {
        SR.idx = i;
        SR.focusPlaying = 0;
        break;
      }
  if (SR.idx < 0 && fk >= 0)
    for (int i = 0; i < SR.n; i++)
      if (SR.r[i].k == fk && SR.r[i].g == fg && SR.r[i].i == fi) {
        SR.idx = i;
        break;
      }
  if (SR.idx < 0 && fg >= 0)
    for (int i = 0; i < SR.n; i++)
      if (SR.r[i].k == 5 && SR.r[i].g == fg) {
        SR.idx = i;
        break;
      } /* its row went: its addon's header */
  if (SR.idx < 0 && SR.focusPlaying) {
    int group = src_playing_group();
    if (group >= 0)
      for (int i = 0; i < SR.n; i++)
        if (SR.r[i].k == 5 && SR.r[i].g == group) {
          SR.idx = i;
          break;
        }
  } /* the source is still loading: wait on its addon's header */
  if (SR.idx < 0)
    for (int i = 0; i < SR.n; i++)
      if (src_focusable(i)) {
        SR.idx = i;
        break;
      }
}
static void close_tray(void);
static void alt_choose(const Stream *source) {
  if (!strncmp(source->url, "http://", 7) || !strncmp(source->url, "https://", 8)) {
    char local[SB_URL_MAX] = "";
    int wantsProxy = source->hdrs[0] || source->rhdrs[0];
    const char *url = source->url;
    if (wantsProxy && hproxy_url(url, source->hdrs, source->rhdrs, local, sizeof local))
      url = local;
    if ((!wantsProxy || local[0]) && tizen_audio_source_start(url)) {
      P.altDelay = 0;
      tizen_audio_source_sync(0);
      close_tray();
      toast(T("Opening alternate audio"), 2500, NULL);
      return;
    }
  }
  toast(T("This source cannot be used for alternate audio"), 3000, NULL);
}
/* the place another source of this same video starts at (play_stream's startAt). A place asked and not reached yet is
   kept, "from the beginning" too; so is what was asked while a notice clip plays: its seconds are not the title's */
static double place_now(void) {
  if (live_channel())
    return 0;
  if (clip_suspect())
    return P.startAt;
  int runs = P.live && P.pictured && P.didResume && !P.failed;
  double at = P.loadAt > 0 ? P.loadAt : runs ? video_time() : P.didResume ? P.lastPos : 0;
  return resume_sane(at) ? at : runs ? -1 : P.startAt;
}
static void src_choose(int i) {
  if (!src_focusable(i))
    return;
  SRow r = SR.r[i];
  if (r.k == 5) {
    __typeof__(P.srcs.g[0]) *g = &P.srcs.g[r.g];
    g->open = !g->open;
    g->touched = 1;
    g->leaving = !g->open; /* a header: its list slides and fades open or folds away, the rows below glide */
    mo_to(&g->fa, g->open, g->open ? .26f : .2f, g->open ? C_OUT : C_EASE, 0);
    if (g->open)
      src_ask(r.g);
    src_rows();
    return;
  }
  int same = P.tray.kind == 2 || !strcmp(P.tray.epvid, P.vid);
  char v[80];
  snprintf(v, sizeof v, "%s", same ? P.vid : P.tray.epvid);
  Stream s = P.srcs.g[r.g].items[r.i];
  if (P.altPicking) {
    alt_choose(&s);
    return;
  }
  s.picked = 1;
  autoPick = autoFromStart = fromMemory = 0; /* (picked from the tray) */
  play_stream(&s, v, same ? place_now() : 0);
}
/* alternate audio rows of the Audio tray (none unless the platform offers it) */
static void alt_tray_rows(void) {
  if (tizen_audio_source_available() && !P.isTrailer && dur() > 0) {
    TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
    if (x) {
      snprintf(x->lb, sizeof x->lb, "%s", T("Audio from another source"));
      snprintf(x->u, sizeof x->u, "alt-pick");
    }
    if (tizen_audio_source_status() > 0) {
      static const char *const labels[] = { "Original audio", "Sync alternate audio", "Audio earlier", "Audio later" };
      static const char *const ids[] = { "alt-original", "alt-sync", "alt-earlier", "alt-later" };
      for (int i = 0; i < 4; i++) {
        x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
        if (!x)
          break;
        snprintf(x->lb, sizeof x->lb, "%s", T(labels[i]));
        snprintf(x->u, sizeof x->u, "%s", ids[i]);
        if (i > 1)
          snprintf(x->vl, sizeof x->vl, "%+.2f s", P.altDelay / 1000.0);
      }
    }
  }
}
#if SB_AUDIO_DELAY
static void delay_tray_rows(void) {
  static const char *const labels[] = { "Audio earlier", "Audio later", "Reset" };
  static const char *const ids[] = { "delay-earlier", "delay-later", "delay-reset" };
  for (int i = 0; i < (aud_delay() ? 3 : 2) && !P.isTrailer; i++) {
    TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
    if (!x)
      return;
    x->tool = 1; /* (no tick, nor the room for it) */
    x->i = -100 - i; /* (no track's: the focus stays on it as the list is made again) */
    snprintf(x->lb, sizeof x->lb, "%s", T(labels[i]));
    snprintf(x->u, sizeof x->u, "%s", ids[i]);
    if (aud_delay() && i < 2)
      snprintf(x->vl, sizeof x->vl, "%+d ms", aud_delay());
  }
}
static int delay_tray_choose(const TItem *it) {
  if (strncmp(it->u, "delay-", 6))
    return 0;
  int ms = aud_delay() + (!strcmp(it->u, "delay-later") ? AUD_DELAY_STEP : -AUD_DELAY_STEP);
  if (!strcmp(it->u, "delay-reset"))
    ms = 0;
  char b[12];
  snprintf(b, sizeof b, "%d", ms);
  if (abs(ms) <= AUD_DELAY_MAX)
    store_set("audioDelay", b);
  video_set_audio_delay(aud_delay());
  render_tray(0);
  return 1;
}
#endif
/* one "provider:N" shortcut in the Addons tab; returns whether it is the provider being browsed */
static int provider_shortcut(TCol *c1, TCol *c2, const char *name, int order) {
  TItem *x = col_add(c1, 4);
  snprintf(x->lb, sizeof x->lb, "%s", name);
  snprintf(x->u, sizeof x->u, "provider:%d", order);
  x->i = order;
  x->on = P.browseProvider == order + 1;
  if (x->on)
    snprintf(c2->title, sizeof c2->title, "%s", name);
  return x->on;
}
/* an episode of the list whose file is on this device, as the title's page plays it */
static const Download *tray_file(const cJSON *v) {
  const char *vid = js_str(v, "id", "");
  /* (a party plays what everybody can open: its sources are listed) */
  return *vid && !kids_active() && !partyapp_active() ? downloads_ready(P.id, vid) : NULL;
}
static void tray_data(void) {
  struct {
    int kind;
  } t = { P.tray.kind };
  P.tray.ntabs = 0;
  P.tray.n = 0;
  cols_clear();
  P.tray.title[0] = 0;
  if (t.kind == 4) { /* subtitles: four columns; with subtitles addons installed (or subtitles the stream carried), a
                        second tab lists theirs by language */
    TCol *c1 = &P.tray.cols[0], *c2 = &P.tray.cols[1], *c3 = &P.tray.cols[2], *c4 = &P.tray.cols[3];
    P.tray.ncols = 4;
    int addonsTab = 0;
    if (!P.isTrailer && (P.nAdxSources > 0 || P.nAdx > 0)) {
      P.tray.ntabs = 2;
      snprintf(P.tray.tabs[0], 48, "%s", T("Subtitles"));
      snprintf(P.tray.tabs[1], 48, "%s", T("Addons"));
      if (P.tray.tab > 1)
        P.tray.tab = 0;
      addonsTab = P.tray.tab == 1;
    } else
      P.tray.tab = 0;
    snprintf(c3->title, 64, "%s", T("Style"));
    snprintf(c4->title, 64, "%s", T("Delay"));
    {
      char dl[24];
      snprintf(dl, sizeof dl, "%s%.2f", P.subDelay > 0 ? "+" : "", P.subDelay);
      snprintf(c4->vl, 32, "%s", T1("{n} s", "n", dl));
    }
    TItem *x;
    if (!addonsTab) {
      snprintf(c1->title, 64, "%s", P.isTrailer ? T("Subtitles") : T("In the file"));
      snprintf(c2->title, 64, "%s", P.isTrailer ? T("Languages") : "OpenSubtitles");
      x = col_add(c1, 4);
      snprintf(x->lb, 200, "%s", T("Off"));
      x->on = !strcmp(P.curSub, "off");
      snprintf(x->u, 1024, "off");
      if (!P.isTrailer) {
        if (!P.embKnown && !P.nEmb) {
          col_add(c1, 1);
          col_add(c1, 1);
        } /* the file's head is still being read */ else if (!P.nEmb) {
          x = col_add(c1, 0);
          snprintf(x->lb, 200, "%s", T("None in this file"));
        } else
          for (int i = 0; i < P.nEmb; i++) {
            char k[16];
            snprintf(k, sizeof k, "emb:%d", P.emb[i].idx);
            if (!sub_lang_shown(P.emb[i].lang) && strcmp(P.curSub, k))
              continue; /* (Subtitles shown: the one on stays) */
            x = col_add(c1, 4);
            emb_label(i, x->lb, 200);
            x->i = P.emb[i].idx;
            x->on = !strcmp(P.curSub, k);
            x->spin = x->on && SL.wait && !SL.tv; /* the reader can be catching up behind native text */
            snprintf(x->u, 1024, "%s", k);
          }
        if (P.nEmb && c1->n == 1) { /* only Off: the file's tracks are all in other languages */
          x = col_add(c1, 0);
          snprintf(x->lb, 200, "%s", T("None in your languages"));
        }
      }
      /* the built-in OpenSubtitles list (the addons' are in their own tab) */
      int onExt = sub_row(1, P.ext, P.nExt);
      for (int i = 0; i < P.nExt; i++) {
        if (!sub_lang_shown(P.ext[i].lang) && i != onExt)
          continue;
        int same = 0;
        for (int j = 0; j < P.nExt; j++)
          if (!strcmp(P.ext[j].lang, P.ext[i].lang))
            same++;
        x = col_add(c2, 4);
        if (same > 1)
          snprintf(x->lb, 200, "%s %d", T(P.ext[i].name), P.ext[i].n); /* the page's two spaces show as one */
        else
          snprintf(x->lb, 200, "%s", T(P.ext[i].name));
        x->on = i == onExt;
        x->spin = x->on && SL.wait;
        x->ls = 1;
        x->i = i;
        snprintf(x->u, sizeof x->u, "%s", P.ext[i].url);
      }
      if (!c2->n) {
        if (P.extLoading && !P.isTrailer) {
          col_add(c2, 1);
          col_add(c2, 1);
          col_add(c2, 1);
        } else {
          x = col_add(c2, 0);
          snprintf(x->lb, 200, "%s", T(P.nExt ? "None in your languages" : "None found"));
        }
      }
    } else {
      /* the addons' tab: their languages (the one you read first, then by name), and the chosen language's subtitles
         from every addon, each with its addon's name */
      const char *w = want_sub();
      char keys[64][24], names[64][64], onKey[24] = "";
      int cnt[64], nk = 0, onAdx = sub_row(2, P.adx, P.nAdx);
      if (onAdx >= 0)
        snprintf(onKey, sizeof onKey, "%s", P.adx[onAdx].lang);
      for (int i = 0; i < P.nAdx; i++) {
        const SubEntry *e = &P.adx[i];
        const char *k = e->lang;
        if (!sub_lang_shown(k) && i != onAdx)
          continue; /* (Subtitles shown; the language of the one on stays) */
        int f = -1;
        for (int q = 0; q < nk; q++)
          if (!strcmp(keys[q], k))
            f = q;
        if (f < 0 && nk < 64) {
          f = nk++;
          snprintf(keys[f], 24, "%s", k);
          snprintf(names[f], 64, "%s", T(e->name));
          cnt[f] = 0;
        }
        if (f >= 0)
          cnt[f]++;
      }
      for (int a = 1; a < nk; a++)
        for (int b = a; b > 0; b--) {
          int pa = lang_match(keys[b - 1], w), pb = lang_match(keys[b], w);
          if (pb > pa || (pb == pa && strcasecmp(names[b - 1], names[b]) > 0)) {
            char t1[24], t2[64];
            int tc = cnt[b];
            snprintf(t1, 24, "%s", keys[b]);
            snprintf(t2, 64, "%s", names[b]);
            snprintf(keys[b], 24, "%s", keys[b - 1]);
            snprintf(names[b], 64, "%s", names[b - 1]);
            cnt[b] = cnt[b - 1];
            snprintf(keys[b - 1], 24, "%s", t1);
            snprintf(names[b - 1], 64, "%s", t2);
            cnt[b - 1] = tc;
          } else
            break;
        }
      int have = 0;
      for (int q = 0; q < nk; q++)
        if (!strcmp(keys[q], P.subLang))
          have = 1;
      if (!have) {
        int pick = -1; /* the language of the subtitle on, else the one you read, else the first */
        if (onKey[0])
          for (int q = 0; q < nk; q++)
            if (!strcmp(keys[q], onKey))
              pick = q;
        if (pick < 0 && nk)
          pick = 0;
        if (pick >= 0)
          snprintf(P.subLang, sizeof P.subLang, "%s", keys[pick]);
      }
      snprintf(c1->title, 64, "%s", T("Language"));
      c2->title[0] = 0;
      for (int q = 0; q < nk; q++) {
        x = col_add(c1, 4);
        snprintf(x->lb, 200, "%s", names[q]);
        snprintf(x->vl, 48, "%d", cnt[q]);
        snprintf(x->u, 1024, "lang:%s", keys[q]);
        x->on = !P.browseProvider && !strcmp(keys[q], P.subLang);
        if (x->on)
          snprintf(c2->title, 64, "%s", names[q]);
        if (onKey[0] && !strcmp(onKey, keys[q]))
          x->d = 1;
      } /* d: the tick (a subtitle of this language is on); on: the language shown beside */
      int pending = P.browseProvider ? 0 : P.adxLoading;
      for (int i = 0; i < P.nAdxSources; i++)
        if (provider_shortcut(c1, c2, P.adxSources[i].name, P.adxSources[i].order))
          pending = P.adxSources[i].pending;
      if (P.nAdx && P.adx[0].from == SUB_STREAM) /* stream entries sort first, all with order 0 */
        provider_shortcut(c1, c2, P.adx[0].addon, P.adx[0].order);
      if (!nk) {
        if (P.adxLoading) {
          col_add(c1, 1);
          col_add(c1, 1);
          col_add(c1, 1);
        } else {
          x = col_add(c1, 0); /* (results exist but Subtitles shown hides every one: not "None found") */
          snprintf(x->lb, 200, "%s", T(P.nAdx ? "None in your languages" : "None found"));
        }
      }
      if (!c2->title[0])
        snprintf(c2->title, 64, "%s", T("Subtitles"));
      for (int i = 0; i < P.nAdx; i++) {
        const SubEntry *e = &P.adx[i];
        const char *k = e->lang;
        if (P.browseProvider ? P.browseProvider != e->order + 1 : strcmp(k, P.subLang))
          continue;
        x = col_add(c2, 4);
        if (e->label[0])
          snprintf(x->lb, 200, "%s", e->label);
        else if (e->n > 1)
          snprintf(x->lb, 200, "%s %d", T(e->name), e->n);
        else
          snprintf(x->lb, 200, "%s", T(e->name));
        snprintf(x->sub, 120, "%s", P.browseProvider ? T(e->name) : e->addon);
        x->on = i == onAdx;
        x->spin = x->on && SL.wait;
        x->ls = 2;
        x->i = i;
        snprintf(x->u, sizeof x->u, "%s", e->url);
      }
      if (!c2->n && pending) {
        col_add(c2, 1);
        col_add(c2, 1);
      } else if (!c2->n && (nk || P.browseProvider)) {
        x = col_add(c2, 0);
        snprintf(x->lb, 200, "%s", T("None found"));
      }
    }
    int ci = color_idx();
    x = col_add(c3, 4);
    x->tool = 1;
    snprintf(x->lb, 200, "%s", T("Size"));
    snprintf(x->vl, 48, "%d%%", SUB_SIZES[size_idx()]);
    snprintf(x->u, 1024, "size");
    x = col_add(c3, 4);
    x->tool = 1;
    snprintf(x->lb, 200, "%s", T("Colour"));
    snprintf(x->u, 1024, "color"); /* colour and background: shown by their swatch (drawn with the column) */
    x = col_add(c3, 4);
    x->tool = 1;
    snprintf(x->lb, 200, "%s", T("Opacity"));
    snprintf(x->vl, 48, "%d%%", SUB_OPS[op_idx()]);
    snprintf(x->u, 1024, "op");
    x = col_add(c3, 4);
    x->tool = 1;
    snprintf(x->lb, 200, "%s", T("Position"));
    if (pos_idx() == SUBPOS_DEF)
      snprintf(x->vl, 48, "0%%"); /* (the word leaves no room for "Position" in Spanish, for one) */
    else
      snprintf(x->vl, 48, "%+d%%", SUBPOS_PCT[pos_idx()]);
    snprintf(x->u, 1024, "pos");
    x = col_add(c3, 4);
    x->tool = 1;
    snprintf(x->lb, 200, "%s", T("Background"));
    snprintf(x->u, 1024, "bg");
    (void)ci;
    if (!P.isTrailer && !strncmp(P.curSub, "ext:", 4)) {
      x = col_add(c4, 4);
      x->tool = 1;
      snprintf(x->lb, 200, "%s", T("Auto-sync"));
      snprintf(x->sub, 120, "%s", SY.st);
      snprintf(x->u, 1024, "sync");
      x = col_add(c4, 4);
      x->tool = 1;
      snprintf(x->lb, 200, "%s", T("Encoding"));
      snprintf(x->vl, 48, "%d", enc_page(P.subEnc)); /* the page for text that shows as the wrong letters */
      snprintf(x->u, 1024, "enc");
    } /* a downloaded subtitle: lined up with the file's own */
    x = col_add(c4, 4);
    x->tool = 1;
    snprintf(x->lb, 200, "%s", T("Adjust"));
    snprintf(x->sub, 120, "%s", T("While you watch"));
    snprintf(x->u, 1024, "dlyopen"); /* the small card at the top: the film stays in view */
    x = col_add(c4, 4);
    x->tool = 1;
    x->d = 0;
    snprintf(x->lb, 200, "%s", T("Reset"));
    snprintf(x->u, 1024, "dly");
    if (P.isTrailer || (!addonsTab && !builtin_subs_on() && !P.nExt)) {
      /* One track list when the built-in provider is off; trailers put their languages under Off. */
      TCol *m = c1;
      for (int i = 0; i < c2->n; i++)
        if (c2->items[i].k == 4) {
          TItem *y = col_add(m, 4);
          *y = c2->items[i];
        }
      free(c2->items);
      P.tray.cols[1] = P.tray.cols[2];
      P.tray.cols[2] = P.tray.cols[3];
      memset(&P.tray.cols[3], 0, sizeof P.tray.cols[3]);
      P.tray.ncols = 3;
    }
  } else if (t.kind == 6) {
    PartyInfo in;
    if (!partyapp_info(&in)) {
      snprintf(P.tray.title, sizeof P.tray.title, "%s", T("Watch Together"));
      TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
      snprintf(x->lb, sizeof x->lb, "%s", T("Start a party"));
      snprintf(x->u, sizeof x->u, "create");
    } else {
      snprintf(P.tray.title, sizeof P.tray.title, "%s   %s   (%d)%s", T("Watch Together"), in.code, in.nMembers,
               in.connected ? "" : T(" • Connecting…"));
      if (in.isHost || in.behind) {
        TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
        snprintf(x->lb, sizeof x->lb, "%s", in.isHost ? T("Host controls only") : T("Catch up"));
        snprintf(x->u, sizeof x->u, "%s", in.isHost ? "host" : "catch");
        x->on = in.isHost && in.hostOnly;
      }
      TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
      snprintf(x->lb, sizeof x->lb, "%s", T("Leave party"));
      snprintf(x->u, sizeof x->u, "leave");
      if (in.isHost) {
        x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
        snprintf(x->lb, sizeof x->lb, "%s", T("End party for everyone"));
        snprintf(x->u, sizeof x->u, "end");
      }
      for (int i = 0; i < in.nMembers && P.tray.n < MAXROW; i++) {
        x = add_item(P.tray.row, &P.tray.n, MAXROW, 0);
        snprintf(x->lb, sizeof x->lb, "%s%s", in.members[i].isHost ? "★ " : "", in.members[i].name);
      }
    }
  } else if (t.kind == 3) {
    snprintf(P.tray.title, 300, "%s", T("Audio"));
    AudioTracks a;
    audio_read(&a);
    int n = a.nFile ? a.nFile : a.nNative, sel = audio_selected_id(&a);
    for (int i = 0; i < n; i++) {
      TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 4);
      x->i = audio_row(&a, i, x->lb, sizeof x->lb, x->sub, sizeof x->sub);
      x->on = x->i == sel;
    }
    if (!n) {
      TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 0);
      snprintf(x->lb, 200, "%s", T("None"));
    }
    alt_tray_rows();
#if SB_AUDIO_DELAY
    delay_tray_rows();
#endif
  } else if (t.kind == 1) { /* episodes: seasons on top, episode cards in a row */
    int ss[MAXTABS], cnt[MAXTABS], ns = 0, playing = P.season;
    const cJSON *v;
    cJSON_ArrayForEach(v, P.videos) {
      int sn = ep_season(v), f = 0;
      for (int i = 0; i < ns && !f; i++)
        if (ss[i] == sn) {
          cnt[i]++;
          f = 1;
        }
      if (!f && ns < MAXTABS) {
        cnt[ns] = 1;
        ss[ns++] = sn;
      }
      if (P.tray.season < 0 && !strcmp(js_str(v, "id", ""), P.vid))
        playing = sn;
    }
    for (int i = 1; i < ns; i++)
      for (int j = i; j > 0; j--) {
        int a = ss[j - 1], b = ss[j];
        if ((a == 0 && b != 0) || (a != 0 && b != 0 && a > b)) {
          int tmp = ss[j], tc = cnt[j];
          ss[j] = ss[j - 1];
          ss[j - 1] = tmp;
          cnt[j] = cnt[j - 1];
          cnt[j - 1] = tc;
        } else
          break;
      }
    if (P.tray.season < 0)
      P.tray.season = playing;
    int found = 0;
    for (int i = 0; i < ns; i++)
      if (ss[i] == P.tray.season)
        found = 1;
    if (!found && ns)
      P.tray.season = ss[0];
    /* a series with more tabs than there is room for (a daily one, 60 seasons of 250): the ranges only in the open
       season, every other one a single tab; opened, it gets its own */
    int all = 0;
    for (int i = 0; i < ns; i++)
      all += cnt[i] > MAXROW ? (cnt[i] + TRAY_EPS - 1) / TRAY_EPS : 1;
    TrayEp *eps = NULL; /* the open tab's episodes */
    int ne = 0, nt = 0;
    for (int i = 0; i < ns; i++) {
      TrayEp *l = malloc(cnt[i] * sizeof *l);
      int n = 0, open = ss[i] == P.tray.season, paged = cnt[i] > MAXROW && (open || all <= MAXTABS);
      if (!l)
        continue;
      if (open || paged)
        n = season_eps(ss[i], l, cnt[i]);
      if (open && P.tray.from < 0)
        for (int k = 0; k < n; k++)
          if (!strcmp(js_str(l[k].v, "id", ""), P.vid))
            P.tray.from = paged ? k / TRAY_EPS * TRAY_EPS : 0;
      if (open && (P.tray.from < 0 || P.tray.from >= n))
        P.tray.from = 0;
      for (int from = 0; nt < MAXTABS && (!from || (paged && from < n)); from += TRAY_EPS) {
        char *tab = P.tray.tabs[nt];
        P.tray.seasonList[nt] = ss[i];
        P.tray.fromList[nt] = from;
        if (ss[i] == 0)
          snprintf(tab, 48, "%s", T("Specials"));
        else {
          char sn[8];
          snprintf(sn, sizeof sn, "%d", ss[i]);
          snprintf(tab, 48, "%s", T1("Season {n}", "n", sn));
        }
        if (paged) {
          int last = from + TRAY_EPS < n ? from + TRAY_EPS : n;
          size_t at = strlen(tab);
          snprintf(tab + at, 48 - at, "  \xc2\xb7  %d\xe2\x80\x93%d", l[from].num > 0 ? (int)l[from].num : from + 1,
                   l[last - 1].num > 0 ? (int)l[last - 1].num : last);
        }
        if (open && from == P.tray.from)
          P.tray.tab = nt;
        nt++;
      }
      if (open) {
        eps = l;
        ne = paged && n - P.tray.from > TRAY_EPS ? TRAY_EPS : n - P.tray.from;
      } else
        free(l);
    }
    P.tray.ntabs = nt;
    for (int i = 0; i < ne && P.tray.n < MAXROW; i++) {
      const cJSON *e = eps[P.tray.from + i].v;
      TItem *x = add_item(P.tray.row, &P.tray.n, MAXROW, 2);
      x->v = e;
      int en = (int)sb_video_number(e, 0);
      const char *nm = js_str(e, "name", js_str(e, "title", NULL));
      if (nm)
        snprintf(x->lb, 200, "%d. %s", en, nm);
      else {
        char n[8];
        snprintf(n, sizeof n, "%d", en);
        snprintf(x->lb, 200, "%d. %s", en, T1("Episode {n}", "n", n));
      }
      const char *rel = js_str(e, "released", js_str(e, "firstAired", ""));
      char ds[64];
      sb_fmt_date(rel, ds, sizeof ds);
      int up = sb_video_unreleased(e) && ds[0]; /* (as the title page: by its hour too) */
      if (up)
        snprintf(x->sub, 120, "%s", T1("Upcoming · {d}", "d", ds));
      else
        snprintf(x->sub, 120, "%s", ds);
      if (tray_file(e)) /* (in place of the date: a card has no room for both) */
        snprintf(x->sub, sizeof x->sub, "%s", T("Downloaded"));
      snprintf(x->ov, 300, "%s", js_str(e, "overview", js_str(e, "description", "")));
      const char *th = js_str(e, "thumbnail", NULL);
      if (th && *th)
        snprintf(x->th, 512, "%s", th);
      else if (!strncmp(P.id, "tt", 2) && (cJSON_GetObjectItem(e, "episode") || cJSON_GetObjectItem(e, "number")))
        snprintf(x->th, 512, "https://episodes.metahub.space/%s/%d/%d/w300.jpg", P.id, P.tray.season, en);
      {
        char *p = strstr(x->th, "image.tmdb.org/t/p/");
        if (p) {
          p += 19;
          char *q = strchr(p, '/');
          if (q) {
            char rest[512];
            snprintf(rest, sizeof rest, "%s", q);
            snprintf(p, 512 - (p - x->th), "w300%s", rest);
          }
        }
      }
      x->on = !strcmp(js_str(e, "id", ""), P.vid);
    }
    free(eps);
  } else if (t.kind == 2 || t.kind == 5) {
    if (t.kind == 2)
      snprintf(P.tray.title, 300, "%s",
               P.altPicking ? T("Audio from another source") :
               T("Sources"));
    P.tray.ntabs = 0;
    P.tray.tab = 0;
    srcs_begin(t.kind == 5 ? P.tray.epvid : P.vid);
    src_rows();
    int group = t.kind == 2 ? src_playing_group() : -1;
    src_ask(group >= 0 ? group : 0);
  }
}
static void render_tray(int fresh) {
  if (!P.tray.kind)
    return;
  if (src_tray()) {
    if (fresh) {
      SR.idx = -1;
      SR.focusPlaying = P.tray.kind == 2;
      SR.focusPlaying &= !P.altPicking;
    }
    tray_data();
    P.tray.zone = 0;
    return;
  } /* the sources: their own list */
  char keepU[SB_URL_MAX] = "";
  char keepLb[200] = "";
  int keepK = -1, keepId = -1;
  {
    TItem *cur = NULL;
    if (P.tray.ncols)
      cur = P.tray.c < P.tray.ncols && P.tray.r[P.tray.c] >= 0 && P.tray.r[P.tray.c] < P.tray.cols[P.tray.c].n
                ? &P.tray.cols[P.tray.c].items[P.tray.r[P.tray.c]]
                : NULL;
    else
      cur = P.tray.idx >= 0 && P.tray.idx < P.tray.n ? &P.tray.row[P.tray.idx] : NULL;
    if (cur && !fresh) {
      snprintf(keepU, sizeof keepU, "%s", cur->u);
      snprintf(keepLb, sizeof keepLb, "%s", cur->lb);
      keepK = cur->k;
      keepId = cur->i;
    }
  }
  tray_data();
  if (P.tray.ncols) {
    if (fresh)
      for (int i = 0; i < P.tray.ncols; i++)
        P.tray.r[i] = first_on(P.tray.cols[i].items, P.tray.cols[i].n);
    for (int i = 0; i < P.tray.ncols; i++) {
      if (P.tray.r[i] < 0 || P.tray.r[i] >= P.tray.cols[i].n || !focusable(&P.tray.cols[i].items[P.tray.r[i]]))
        P.tray.r[i] = first_on(P.tray.cols[i].items, P.tray.cols[i].n);
      if (!fresh && keepK >= 0)
        for (int j = 0; j < P.tray.cols[i].n; j++)
          if (P.tray.cols[i].items[j].k == keepK && !strcmp(P.tray.cols[i].items[j].u, keepU) &&
              !strcmp(P.tray.cols[i].items[j].lb, keepLb)) {
            P.tray.c = i;
            P.tray.r[i] = j;
          }
    }
    if (fresh || P.tray.c >= P.tray.ncols || P.tray.r[P.tray.c] < 0) {
      P.tray.c = 0;
      for (int i = 0; i < P.tray.ncols; i++)
        if (P.tray.r[i] >= 0) {
          P.tray.c = i;
          break;
        }
    }
    if (P.tray.zone != 1 || !P.tray.ntabs)
      P.tray.zone = 2; /* (on the tabs: they keep it) */
  } else {
    int idx = -1;
    if (!fresh && keepK >= 0)
      for (int i = 0; i < P.tray.n; i++)
        if (P.tray.row[i].k == keepK &&
            (P.tray.kind == 3 ? P.tray.row[i].i == keepId : !strcmp(P.tray.row[i].lb, keepLb)) &&
            (keepK != 3 || (P.tray.row[i].st && !strcmp(P.tray.row[i].st->url, keepU)))) {
          idx = i;
          break;
        }
    if (idx < 0 && !fresh && P.tray.idx >= 0 && P.tray.idx < P.tray.n && focusable(&P.tray.row[P.tray.idx]))
      idx = P.tray.idx;
    if (idx < 0)
      idx = first_on(P.tray.row, P.tray.n);
    P.tray.idx = idx;
    if (P.tray.zone != 1 || !P.tray.ntabs)
      P.tray.zone = idx >= 0 ? 0 : (P.tray.ntabs ? 1 : 0);
  }
  tm_after();
}
static int subTab; /* the subtitle tab last used (kept while the app runs) */
static void open_tray(int kind) {
  if (kids_restricted() && (kind == 1 || kind == 2 || kind == 5))
    return; /* (the episodes and the sources: see build_btns) */
  if (kind != 2 && kind != 5)
    srcs_free();
  else {
    mo_set(&SR.y, 0);
    mo_set(&SR.plA, 0);
  }
  P.mode = 2;
  memset(&P.tray.row, 0, sizeof P.tray.row);
  P.tray.kind = kind;
  P.tray.idx = -1;
  P.tray.zone = 0;
  P.tray.onBtn = 0;
  P.tray.n = 0;
  P.tray.ntabs = 0;
  if (kind == 1)
    P.tray.season = P.tray.from = -1;
  if (kind == 4) {
    load_emb_tracks();
    P.tray.tab = subTab;
    P.tray.zone = 1;
  } /* the subtitles open on their tabs (kept when there are any) */
  tm_reset();
  TM.quiet = 1;
  render_tray(1);
  TM.quiet = 0;
  tray_origin();
  /* it starts small at its button and grows (the closing motion is set by the classes, see css()) */
  mo_set(&P.tray.open, 0.12f);
  mo_set(&P.tray.openA, 0);
  mo_set(&P.tray.rowX, 0);
  mo_set(&P.tray.tabsX, 0);
  for (int i = 0; i < 4; i++)
    mo_set(&P.tray.colY[i], 0);
  mo_set(&P.tray.ringA, 0);
  P.tray.ringW = 0;
  for (int i = 0; i < 4; i++)
    mo_set(&P.tray.plA[i], 0);
}
static int ph_item_centre(const char *id, float *x, float *y);
static void tray_origin(void) {
  int ak = P.tray.kind < 0 ? -P.tray.kind : P.tray.kind;
  const char *id = ak == 1 || ak == 5 ? "eps" : ak == 2 ? "src" : ak == 3 ? "aud" : ak == 6 ? "party" : "subs";
  if (form_touch() && ph_item_centre(id, &P.tray.ox, &P.tray.oy))
    return; /* a phone: from its item in the row (or the menu's dots, when it moved there) */
  int b = btn_index(id);
  const OsdGeom og = osd_geom();
  P.tray.ox = b >= 0 ? P.btns[b].x0 + P.btns[b].w / 2 : og.timeR - 39;
  P.tray.oy = MAC_UI ? og.py - 20 : SB_H - 54 - 47; /* (the Mac: the tray opens over the panel, not on it) */
} /* its button's centre, measured again on close: the tray may have grown since */
static void dly_open(void);
static void close_tray(void) {
  P.altPicking = 0;
  if (P.tray.kind == 4)
    subTab = P.tray.tab;
  SR.focusPlaying = 0;
  P.mode = 1;
  P.tray.kind = -P.tray.kind;
  tray_origin();
  arm_hide();
}
static void tray_back(void) {
  if (P.tray.onBtn) {
    close_tray();
    return;
  }
  if (P.tray.zone == 1 && P.tray.idx >= 0) {
    P.tray.zone = 0;
    return;
  }
  if (P.tray.kind == 5) {
    srcs_free();
    P.tray.kind = 1;
    P.tray.tab = P.tray.backTab;
    P.tray.season = P.tray.seasonList[P.tray.tab];
    P.tray.from = P.tray.fromList[P.tray.tab];
    P.tray.zone = 0;
    render_tray(1);
    P.tray.idx = P.tray.backIdx;
    return;
  }
  close_tray();
}
static void adjust(const char *k) {
  if (!strcmp(k, "size")) {
    char v[4];
    snprintf(v, sizeof v, "%d", subsize_next(size_idx()));
    store_set("subtitleSize", v);
  } else if (!strcmp(k, "color")) {
    int ci = color_idx();
    store_set("subsColor", SUB_COLORS[((ci < 0 ? 0 : ci) + 1) % NSUBCOL]);
  } else if (!strcmp(k, "op")) {
    char v[8];
    snprintf(v, sizeof v, "%d", SUB_OPS[(op_idx() + 1) % NSUBOP]);
    store_set(hdr_sub_opacity() ? "subsHdrOpacity" : "subsOpacity", v);
  } else if (!strcmp(k, "pos")) {
    char v[8];
    snprintf(v, sizeof v, "%d", SUBPOS_PCT[subpos_next(pos_idx())]);
    store_set("subsPos", v);
  } else if (!strcmp(k, "bg")) {
    char v[8];
    subbg_value((bg_idx() + 1) % SUBBG_N, v, sizeof v);
    store_set("subsBgStyle", v);
  }
  render_tray(0);
}
/* a tapped alternate-audio row: 1 when it was handled here */
static int alt_tray_choose(const TItem *it) {
  if (!strcmp(it->u, "alt-pick") && kids_restricted())
    return 1;
  if (!strcmp(it->u, "alt-pick")) {
    P.altPicking = 1;
    open_tray(2);
    return 1;
  }
  if (!strcmp(it->u, "alt-original")) {
    tizen_audio_source_stop();
    render_tray(0);
    return 1;
  }
  if (!strncmp(it->u, "alt-", 4)) {
    if (!strcmp(it->u, "alt-earlier") && P.altDelay > -5000)
      P.altDelay -= 250;
    if (!strcmp(it->u, "alt-later") && P.altDelay < 5000)
      P.altDelay += 250;
    tizen_audio_source_sync(P.altDelay);
    render_tray(0);
    return 1;
  }
  return 0;
}
/* the file of an episode, after one that was streamed: "from" is that stream, which the next one is to be like */
static const Stream *afterStream;
static int play_saved(const Download *d, const Stream *from) {
  afterStream = from;
  int ok = d && player_play_download(d->key);
  afterStream = NULL;
  return ok;
}
static void choose(TItem *it) {
  if (!it)
    return;
  if (P.tray.kind == 6) {
    if (!strcmp(it->u, "create"))
      partyapp_create(partyapp_result, NULL);
    else if (!strcmp(it->u, "host"))
      partyapp_set_host_only(!it->on);
    else if (!strcmp(it->u, "catch"))
      partyapp_catch_up();
    else if (!strcmp(it->u, "leave"))
      partyapp_leave();
    else if (!strcmp(it->u, "end"))
      partyapp_end();
    close_tray();
    return;
  }
  if (it->k == 4 && P.tray.kind == 4) {
    if (sub_filter(it)) {
      browse_subs(it);
      render_tray(0);
      if (P.tray.ncols > 1) {
        int r = first_on(P.tray.cols[1].items, P.tray.cols[1].n);
        if (r >= 0) {
          P.tray.c = 1;
          P.tray.r[1] = r;
        }
      }
    } /* its subtitles: the focus goes over */
    else if (!strcmp(it->u, "off"))
      subs_off();
    else if (!strncmp(it->u, "emb:", 4))
      choose_emb_sub(it->i);
    else if (it->tool) {
      if (strcmp(it->u, "sync")) {
        TM.vkC = P.tray.c;
        snprintf(TM.vkU, sizeof TM.vkU, "%s", it->u);
        mo_set(&TM.vkA, 0);
        mo_to(&TM.vkA, 1, .2f, C_OUT, 0);
      }
      if (!strcmp(it->u, "sync"))
        sync_run();
      else if (!strcmp(it->u, "enc")) {
        set_sub_enc(P.subEnc == SUBS_CS_1250 ? SUBS_CS_1251 : P.subEnc == SUBS_CS_1251 ? SUBS_CS_1252 : SUBS_CS_1250);
        render_tray(0);
      } else if (!strcmp(it->u, "dlyopen")) {
        dly_open();
        return;
      } else if (!strcmp(it->u, "dly")) {
        P.subDelay =
            it->d ? (double)((int)((P.subDelay + it->d) * 10 + (P.subDelay + it->d >= 0 ? 0.5 : -0.5))) / 10 : 0;
        if (!it->d)
          sync_undo();
        render_tray(0);
      } else
        adjust(it->u);
    } else if (it->ls) {
      const SubEntry *l = it->ls == 1 ? P.ext : P.adx;
      int n = it->ls == 1 ? P.nExt : P.nAdx,
          k = it->i; /* the row's entry (found again by its file if the list moved) */
      if (k < 0 || k >= n || strcmp(l[k].url, it->u))
        for (k = 0; k < n && strcmp(l[k].url, it->u); k++)
          ;
      if (k < n)
        set_ext_sub(it->ls, &l[k], 0);
    }
  } else if (it->k == 4 && P.tray.kind == 3) {
    if (alt_tray_choose(it))
      return;
#if SB_AUDIO_DELAY
    if (delay_tray_choose(it))
      return;
#endif
    tizen_audio_source_stop(); /* a no-op unless alternate audio is running */
    audio_select(it->i);
    render_tray(0);
  } else if (it->k == 2) { /* an episode: its file when it is on this device, else its sources, right here */
    const cJSON *v = it->v;
    const Download *file = strcmp(js_str(v, "id", ""), P.vid) ? tray_file(v) : NULL; /* (the one that plays: sources) */
    if (file) {
      save_progress(1);
      Stream from = P.downloadKey ? P.previousEpisode : P.st;
      if (play_saved(file, P.downloadKey && !P.streamOn ? NULL : &from))
        return;
    }
    P.tray.backIdx = P.tray.idx;
    P.tray.backTab = P.tray.tab;
    P.tray.kind = 5;
    snprintf(P.tray.epvid, sizeof P.tray.epvid, "%s", js_str(v, "id", ""));
    P.tray.idx = -1;
    P.tray.tab = 0;
    P.tray.zone = 0;
    snprintf(P.tray.title, 300, "%s  ·  %s", Tep((int)js_num(v, "season", 0), (int)sb_video_number(v, 0), ":"),
             js_str(v, "name", js_str(v, "title", "")));
    render_tray(1);
  } else if (it->k == 3) {
    int same = P.tray.kind == 2 || !strcmp(P.tray.epvid, P.vid);
    const char *vid = same ? P.vid : P.tray.epvid;
    Stream s = *it->st;
    s.picked = 1;
    autoPick = autoFromStart = fromMemory = 0; /* (picked from the tray) */
    play_stream(&s, vid, same ? place_now() : 0);
  }
}
static TItem *tray_cur(void) {
  if (P.tray.ncols)
    return P.tray.c < P.tray.ncols && P.tray.r[P.tray.c] >= 0 && P.tray.r[P.tray.c] < P.tray.cols[P.tray.c].n
               ? &P.tray.cols[P.tray.c].items[P.tray.r[P.tray.c]]
               : NULL;
  return P.tray.idx >= 0 && P.tray.idx < P.tray.n ? &P.tray.row[P.tray.idx] : NULL;
}
static int step_in(const TItem *l, int n, int from, int d) {
  for (int i = from + d; i >= 0 && i < n; i += d)
    if (focusable(&l[i]))
      return i;
  return -1;
}
/* another tab: the pill glides there at once; what it shows slides out the other way, then the new one slides in */
static void tray_tab(int to) {
  if (to == P.tray.tab || to < 0 || to >= P.tray.ntabs)
    return;
  TM.swDir = to > P.tray.tab ? 1 : -1;
  P.tray.tab = to;
  if (P.tray.kind == 1) {
    P.tray.season = P.tray.seasonList[to];
    P.tray.from = P.tray.fromList[to];
  }
  P.tray.idx = -1;
  TM.swPend = 1;
  mo_to(&TM.swA, 0, .1f, C_EASE, 0);
}
static void tray_swap_step(void) {
  if (!TM.swPend || TM.swA.on || TM.swA.v > 0.001f)
    return;
  TM.swPend = 0;
  if (P.tray.kind <= 0) {
    mo_set(&TM.swA, 1);
    return;
  }
  int z = P.tray.zone;
  TM.quiet = 1;
  render_tray(1);
  TM.quiet = 0;
  if (z == 1 && P.tray.ntabs)
    P.tray.zone = 1;
  mo_to(&TM.swA, 1, .18f, C_OUT, 0);
}
static int tray_key(int k) {
  if (P.tray.onBtn) {
    if (k == K_OK)
      close_tray();
    else if (k == K_UP)
      P.tray.onBtn = 0;
    else if (k == K_LEFT || k == K_RIGHT) {
      close_tray();
      P.bIdx = k == K_RIGHT ? (P.bIdx + 1 < P.nbtn ? P.bIdx + 1 : P.bIdx) : (P.bIdx > 0 ? P.bIdx - 1 : 0);
    } else if (k == K_BACK)
      close_tray();
    return 1;
  }
  if (src_tray()) {
    if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT || k == K_OK)
      SR.focusPlaying = 0;
    if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) {
      /* sideways: the name of the next addon, or of the one before, past all the streams between
         (its own, from a stream of the first) */
      int side = k == K_LEFT || k == K_RIGHT, d = k == K_DOWN || k == K_RIGHT ? 1 : -1, j = -1;
      int g = side && SR.idx >= 0 && SR.idx < SR.n ? SR.r[SR.idx].g : -1;
      for (int i = SR.idx + d; i >= 0 && i < SR.n; i += d)
        if (side ? SR.r[i].k == 5 && (SR.r[i].g != g || g == SR.r[0].g) : src_focusable(i)) {
          j = i;
          break;
        }
      if (j >= 0) {
        SR.idx = j;
        if (SR.r[j].k == 5 && P.srcs.g[SR.r[j].g].open)
          src_ask(SR.r[j].g);
      } else if (k == K_DOWN)
        P.tray.onBtn = 1;
      else
        nudge_start(&P.nudge, k);
    } else if (k == K_OK)
      src_choose(SR.idx);
    else if (k == K_BACK)
      tray_back();
    else
      nudge_start(&P.nudge, k);
    return 1;
  }
  if (P.tray.zone == 1) {
    if ((k == K_LEFT && P.tray.tab > 0) || (k == K_RIGHT && P.tray.tab < P.tray.ntabs - 1))
      tray_tab(P.tray.tab + (k == K_RIGHT ? 1 : -1));
    else if ((k == K_DOWN || k == K_OK) && P.tray.ncols)
      P.tray.zone = 2;
    else if ((k == K_DOWN || k == K_OK) && P.tray.idx >= 0)
      P.tray.zone = 0;
    else if (k == K_BACK)
      tray_back();
    else if (k != K_OK)
      nudge_start(&P.nudge, k);
    return 1;
  }
  if (P.tray.zone == 2) {
    TCol *col = &P.tray.cols[P.tray.c];
    if (k == K_UP || k == K_DOWN) {
      int n = step_in(col->items, col->n, P.tray.r[P.tray.c], k == K_DOWN ? 1 : -1);
      if (n >= 0)
        P.tray.r[P.tray.c] = n;
      else if (k == K_DOWN)
        P.tray.onBtn = 1;
      else if (P.tray.ntabs)
        P.tray.zone = 1;
      else
        nudge_start(&P.nudge, k);
      if (n >= 0 && P.tray.kind == 4 && sub_filter(&col->items[n])) {
        browse_subs(&col->items[n]);
        render_tray(0);
      }
    } /* the language under the focus: its subtitles beside it */
    else if (k == K_LEFT || k == K_RIGHT) {
      int c0 = P.tray.c;
      for (int c = P.tray.c + (k == K_RIGHT ? 1 : -1); c >= 0 && c < P.tray.ncols; c += k == K_RIGHT ? 1 : -1)
        if (P.tray.r[c] >= 0) {
          P.tray.c = c;
          break;
        }
      if (P.tray.c == c0)
        nudge_start(&P.nudge, k);
    } else if (k == K_OK)
      choose(tray_cur());
    else if (k == K_BACK)
      tray_back();
    return 1;
  }
  if (k == K_LEFT) {
    int a = step_in(P.tray.row, P.tray.n, P.tray.idx, -1);
    if (a >= 0)
      P.tray.idx = a;
    else
      nudge_start(&P.nudge, k);
  } else if (k == K_RIGHT) {
    int b = step_in(P.tray.row, P.tray.n, P.tray.idx, 1);
    if (b >= 0)
      P.tray.idx = b;
    else
      nudge_start(&P.nudge, k);
  } else if (k == K_UP) {
    if (P.tray.ntabs)
      P.tray.zone = 1;
    else
      nudge_start(&P.nudge, k);
  } else if (k == K_DOWN)
    P.tray.onBtn = 1;
  else if (k == K_OK && tray_cur())
    choose(tray_cur());
  else if (k == K_BACK)
    tray_back();
  return 1;
}

/* ---- keys ---- */
/* from the very start: the skips and the credits card are offered again */
static void from_start(void) {
  cancel_seek();
  if (!partyapp_user_seek(0))
    return;
  memset(P.dismissed, 0, sizeof P.dismissed);
  P.sceneTo = 0;
  P.prompt.k = 0;
  paint_prompt();
  P.ended = 0;
  P.endGoAt = P.askEnd = 0;
  resume_drop();
  P.lastPos = 0;
  video_seek(0);
  if (paused())
    video_play();
  show_osd(1);
}
static struct {
  float x[4], y, w[4], h;
} DG; /* the card's buttons, for the pointer */
static void dly_draw(void);
/* ---- the delay card: the subtitles' timing set while watching. A small card at the top with - and + (a quarter of a
   second each), the delay between them, play / pause and Done; the picture and the lines stay in view, so a change is
   seen at once. Back or Done closes it (mode 4) ---- */
#define DLY_STEP 0.25
static void dly_open(void) {
  close_tray();
  P.osd = 0;
  P.mode = 4;
  P.dlyF = 0;
  mo_set(&P.dlyR, 0);
  mo_to(&P.dlyA, 1, .28f, C_OUT, 0);
}
static void dly_close(void) {
  P.mode = 0;
  mo_to(&P.dlyA, 0, .2f, C_EASE, 0);
}
static void dly_change(double d) {
  double v = P.subDelay + d;
  v = floor(v / DLY_STEP + 0.5) * DLY_STEP;
  if (v > 120)
    v = 120;
  if (v < -120)
    v = -120;
  P.subDelay = fabs(v) < 1e-6 ? 0 : v;
  P.dlyAt = now_();
}
static void dly_act(int i) {
  P.dlyF = i;
  mo_to(&P.dlyR, (float)i, .18f, C_OUT, 0);
  if (i == 0)
    dly_change(-DLY_STEP);
  else if (i == 1)
    dly_change(DLY_STEP);
  else if (i == 2)
    toggle();
  else
    dly_close();
}
static void dly_key(int k) {
  if (k == K_LEFT) {
    if (P.dlyF > 0) {
      P.dlyF--;
      mo_to(&P.dlyR, (float)P.dlyF, .18f, C_OUT, 0);
    } else
      nudge_start(&P.nudge, k);
  } else if (k == K_RIGHT) {
    if (P.dlyF < 3) {
      P.dlyF++;
      mo_to(&P.dlyR, (float)P.dlyF, .18f, C_OUT, 0);
    } else
      nudge_start(&P.nudge, k);
  } else if (k == K_OK)
    dly_act(P.dlyF);
  else if (k == K_UP || k == K_DOWN)
    nudge_start(&P.nudge, k);
}
/* the next or previous channel of the row it was picked from, its best source, as a TV zaps (also while this one loads
   or has failed) */
static void channel_go(int dir) {
  Item it;
  if (!board_channel_step(P.id, dir, &it))
    return;
  char id[sizeof it.id], type[sizeof it.type];
  snprintf(id, sizeof id, "%s", it.id);
  snprintf(type, sizeof type, "%s", it.type);
  fprintf(stderr, "[player] channel %s: %s\n", dir > 0 ? "up" : "down", id);
  player_choose_best(type, id, id);
}
/* a live channel back behind its art, with what was open over it put away */
static void live_off(const char *st) {
  if (P.mode == 2)
    close_tray();
  if (P.mode == 4)
    dly_close();
  cancel_seek();
  hide_osd();
  P.live = 0;
  P.liveT0 = 0;
  set_status(st);
}
/* its stream asked for afresh: it begins at live */
static void live_load(const char *st) {
  live_off(st);
  P.lvMoved = 0;
  P.lrAt = P.lvAt = P.errAt = P.lvSteady = 0;
  memset(&P.lw, 0, sizeof P.lw);
  P.openedAt = now_();
  pl_load(P.altTried ? P.alt : P.url);
}
/* back to live: a seek inside what can be moved in; the stream anew when there is none, or after a pause so long that
   what is kept no longer reaches live */
static void go_live(void) {
  if (!P.lw.on || P.lw.held > 120) {
    live_load("");
    return;
  }
  P.seekT = livewin_edge(&P.lw);
  commit_seek();
  if (paused())
    video_play();
}
/* A live channel has no end: a stream that finishes, fails or stands still after it played has dropped. It is asked for
   again by itself (live_retry_wait), then the viewer is told the channel stopped. */
static void live_drop(const char *why) {
  double w = live_retry_wait(P.lrN++);
  fprintf(stderr, "[player] live channel stopped (%s): %s\n", why, w >= 0 ? "connecting again" : "given up");
  if (w < 0) {
    fail(T("The channel stopped"));
    return;
  }
  live_off(T("The channel stopped. Connecting again…"));
  if (P.lvPaused)
    P.lvPaused = 2;
  video_unload();
  P.lrAt = now_() + w;
}
static void air_tick(VidState vs, float dt) {
  if (!P.live || P.failed || !air_open())
    return;
  if (vs == VID_ENDED)
    P.air = -1; /* (over before that was known) */
  else
    P.air = livewin_air(&P.aw, video_duration(), video_time(), vs != VID_PLAYING,
                        P.seekT >= 0 || video_settling() || fabs(player_cast_rate() - 1) > 0.2, dt);
  if (!P.air)
    return;
  fprintf(stderr, "[player] a stream of type \"%s\": %s\n", P.type, P.air > 0 ? "a broadcast" : "a recording");
  if (P.air > 0) {
    P.lrN = 0;
    P.lvMoved = 0;
    P.lrAt = P.lvAt = P.lvSteady = 0;
    memset(&P.lw, 0, sizeof P.lw);
    build_btns();
  }
}
/* each frame of a live channel: 1 when it is between two connections */
static int live_tick(VidState vs, float dt) {
  if (!P.started || P.failed)
    return 0;
  if (!live_tv()) { /* what was opened as a channel turned out to be a recording: it gets a film's buttons */
    if (P.liveKey)
      build_btns();
    return 0;
  }
  double n = now_();
  if (n - P.on.at >= 5) {
    P.on.at = n;
    time_t at = time(NULL) - (time_t)P.lw.behind;
    if (!livelist_now(P.type, P.id, at, P.on.title, sizeof P.on.title, &P.on.start, &P.on.stop) &&
        (at < P.on.start || at >= P.on.stop)) { /* (the guide drops a programme that is over; one behind live is not) */
      P.on.title[0] = 0;
      P.on.start = P.on.stop = 0;
    }
  }
  if (P.lrAt) {
    if (n >= P.lrAt)
      live_load(T("The channel stopped. Connecting again…"));
    return 1;
  }
  if (!P.pictured)
    return 0;
  if (vs == VID_ERROR || vs == VID_ENDED) {
    live_drop(vs == VID_ENDED ? "its stream ended" : "an error");
    return 1;
  }
  double t = video_time();
  int still = fabs(t - P.lvT) < 0.001;
  P.lvT = t;
  if (P.live) {
    P.lvMoved |= !still;
    if (P.lvPaused == 2)
      video_pause();
    P.lvPaused = P.lvPaused == 2 || paused();
  }
  if (!P.lvAt || paused() || !still || (vs == VID_PLAYING && !P.lvMoved))
    P.lvAt = n;
  else if (n - P.lvAt >= LIVE_STALL) {
    live_drop("no picture");
    return 1;
  }
  if (P.live) {
    if (vs == VID_PLAYING && (P.lvSteady += dt) >= LIVE_STEADY)
      P.lrN = 0;
    livewin_tick(&P.lw, video_live_from(), video_duration(), t, paused(), P.seekT >= 0 || video_settling(), dt);
  }
  if (live_key() != P.liveKey)
    build_btns();
  return 0;
}
static void next_source(void);
static void sleep_press(void) {
  sleep_step(&sleepT, now_(), P.next.has);
  if (sleepT.mode == SLEEP_EPISODE && P.prompt.k == 3) {
    P.prompt.autoN = 0; /* (chosen while the card counts: this episode is the last one) */
    paint_prompt();
  }
  build_btns(); /* (its label says what is chosen) */
  arm_hide();
}
static void act(const char *id) {
  if (!strcmp(id, "pp"))
    toggle();
  else if (!strcmp(id, "party"))
    open_tray(6);
  else if (!strcmp(id, "beg"))
    from_start();
  else if (!strcmp(id, "asp"))
    next_aspect();
  else if (!strcmp(id, "slp"))
    sleep_press();
  else if (!strcmp(id, "nxt"))
    next_auto();
  else if (!strcmp(id, "nsrc"))
    next_source();
  else if (!strcmp(id, "cc"))
    cc_toggle();
  else if (!strcmp(id, "chp") || !strcmp(id, "chn"))
    channel_go(id[2] == 'n' ? 1 : -1);
  else if (!strcmp(id, "live"))
    go_live();
  else
    open_tray(!strcmp(id, "eps") ? 1 : !strcmp(id, "src") ? 2 : !strcmp(id, "aud") ? 3 : 4);
  arm_hide();
}
static void back(void) {
  if (P.closing)
    return;
  if (P.locked) {
    ph_chip_show();
    return;
  } /* locked: Back shows the chip, it doesn't leave */
  if (P.menu) {
    P.menu = 0;
    return;
  }
  if (P.mode == 2) {
    tray_back();
    return;
  }
  if (P.mode == 4) {
    dly_close();
    return;
  }
  if (P.askEnd) {
    close_player(0, 0);
    return;
  } /* (the episode is over: nothing to go back to) */
  if (P.prompt.k && P.prompt.autoN) {
    P.prompt.autoN = 0;
    paint_prompt();
    return;
  } /* a countdown running (skip, next episode): Back stops it, the controls up or not; the prompt stays */
  if (P.mode == 3) {
    dismiss_prompt();
    return;
  }
  if (P.seekT >= 0) {
    cancel_seek();
    return;
  }
  if (P.mode == 1 && !paused()) {
    hide_osd();
    return;
  }
  close_player(0, 0);
}
static void ss_exit(void) {
  P.ssOn = 0;
  P.lastAct = now_();
}
static void try_next(void);
static void channel_again(void);
static void episode_step(int dir);
void player_key(int k, int down) {
  if (!P.open)
    return;
  if (!down) {
    if (k == K_PLAYPAUSE || k == K_PLAY)
      play_hold_key(0, 0);
    return;
  }
  app_touch();
  P.lastAct = now_();
  if (P.ssOn) {
    ss_exit();
    return;
  } /* the key that wakes the screensaver does nothing else */
  if ((k == K_CH_UP || k == K_CH_DOWN) && live_channel() && !P.closing) {
    channel_go(k == K_CH_UP ? 1 : -1);
    return;
  }
  if (P.failed && P.canNext && k == K_OK) {
    try_next();
    return;
  }
  if (P.failed && k == K_OK && P.st.url[0] && one_source()) {
    channel_again();
    return;
  }
  if (P.r81.on && P.started && !P.live && !P.failed && (k == K_PLAY || k == K_PLAYPAUSE) && video_pause_intent()) {
    video_play(); /* (#81: the converted stream was loaded paused, as the film was) */
    return;
  }
  if (P.sbHeld && !P.live && !P.failed && (k == K_OK || k == K_PLAY || k == K_PLAYPAUSE)) {
    start_hold_end();
    return;
  }
  if (P.rbHeld > 0 && P.live) {
    if (k == K_PLAY || k == K_PLAYPAUSE || (k == K_OK && !P.mode && !P.menu)) {
      rebuf_skip();
      return;
    }
    if (k == K_PAUSE) { /* (a pause of the viewer's own from here on) */
      rebuf_end(0);
      video_pause();
      save_progress(1);
      show_osd(1);
      return;
    }
  }
  if (!P.started || !P.live || P.failed) {
    if (k == K_BACK || k == K_EXIT)
      close_player(0, 0);
    return;
  } /* the art is up (resolving): only Back does anything */
  P.hvOn = 0;
#if SB_WINDOWED
  if (mini_on() && mini_key(k))
    return;
#endif
  if ((k == K_PLAYPAUSE || k == K_PLAY) && play_hold_key(1, k == K_PLAY))
    return;
  if (k == K_PLAYPAUSE && app_key_held())
    return; /* (held on it would pause and go on by turns) */
  if (P.mode == 4 && (k == K_PLAY || k == K_PAUSE || k == K_PLAYPAUSE)) {
    if (k == K_PLAYPAUSE || (k == K_PLAY) == paused())
      toggle();
    else if (k == K_PAUSE)
      video_pause();
    return;
  } /* the card stays: the controls don't come */
  if (k == K_PLAY) {
    if (paused())
      video_play();
    show_osd(1);
    return;
  }
  if (k == K_PAUSE) {
    int was = paused();
    video_pause(); /* (also one that stands still while a call has the sound: it would go on by itself after it) */
    if (!was)
      save_progress(1);
    show_osd(1);
    return;
  }
  if (k == K_PLAYPAUSE) {
    toggle();
    show_osd(1);
    return;
  }
  if (k == K_STOP || k == K_EXIT) {
    close_player(0, 0);
    return;
  }
  if (k == K_NEXT_EP || k == K_PREV_EP) {
    if (!app_key_held()) /* (one press, one episode) */
      episode_step(k == K_NEXT_EP ? 1 : -1);
    return;
  }
#if !SB_WINDOWED
  if (k == K_CH_UP || k == K_CH_DOWN) {
    if (!app_key_held())
      episode_step(k == K_CH_UP ? 1 : -1);
    return;
  } /* a film or a series: Channel + / - the next episode or the one before (a computer's Page Up / Down do not) */
#endif
  if ((k == K_REW || k == K_FF) && P.mode == 3)
    P.mode = P.osd ? 1 : 0; /* (a card has the focus: the bar shows where the jump goes, and OK makes it) */
  if (k == K_REW) {
    seek_by(-1);
    return;
  }
  if (k == K_FF) {
    seek_by(1);
    return;
  }
  if (k == K_MENU && !P.isTrailer && !P.locked && P.mode <= 2) {
    /* the remote's menu key: the Subtitles tray, as the TV's own players have it; again, it closes */
    int b = btn_index("subs");
    if (P.mode == 2)
      close_tray();
    else if (b >= 0) {
      show_osd(1);
      P.row = 0;
      P.bIdx = b;
      open_tray(4);
    }
    return;
  }
  if (k == K_BACK) {
    back();
    return;
  }
  if ((k == K_YELLOW || k == K_BLUE) && !P.isTrailer && !P.locked && P.mode <= 2) {
    /* the remote's yellow key: Subtitles, blue: Audio; the same key again closes it */
    int kind = k == K_YELLOW ? 4 : 3, b = btn_index(kind == 4 ? "subs" : "aud");
    if (P.mode == 2 && P.tray.kind == kind)
      close_tray();
    else if (b >= 0) {
      if (P.mode == 2)
        close_tray(); /* (the other tray: its state is kept as a Back would) */
      show_osd(1);
      P.row = 0;
      P.bIdx = b;
      open_tray(kind);
    }
    return;
  }
  if (P.mode == 2) {
    tray_key(k);
    return;
  }
  if (P.mode == 4) {
    dly_key(k);
    return;
  }
  if (P.mode == 3) {
    if (P.prompt.k == 3 && P.next.has && (k == K_LEFT || k == K_RIGHT)) {
      nudge_start(&P.nudge, k);
      return;
    } /* the card: OK or BACK */
    if ((k == K_LEFT && P.prompt.idx == 0) || (k == K_RIGHT && P.prompt.idx >= P.prompt.nbtn - 1))
      nudge_start(&P.nudge, k);
    else if (k == K_LEFT)
      P.prompt.idx--;
    else if (k == K_RIGHT)
      P.prompt.idx++;
    else if (k == K_OK)
      prompt_go(P.prompt.idx);
    else if (k == K_UP || k == K_DOWN) {
      P.mode = 0;
      show_osd(0);
    }
    return;
  }
  if (P.mode == 0) {
    if (k == K_OK) {
      if (P.seekT >= 0)
        commit_seek();
      else if (P.prompt.k)
        prompt_go(P.prompt.idx);
      else {
        if (!live_tv())
          toggle(); /* (a channel: what is on comes up first, as on a TV; OK again pauses) */
        show_osd(0);
      }
      return;
    }
    if ((k == K_LEFT || k == K_RIGHT) && live_tv() && dur() <= 0) {
      show_osd(0); /* nothing to move in */
      return;
    }
    if (k == K_LEFT) {
      seek_by(-1);
      return;
    }
    if (k == K_RIGHT) {
      seek_by(1);
      return;
    }
    if (k == K_UP || k == K_DOWN) {
      if (P.seekT >= 0)
        commit_seek();
      show_osd(0);
      return;
    }
    return;
  }
  arm_hide();
  if (P.row == 1) {
    if (k == K_LEFT)
      seek_by(-1);
    else if (k == K_RIGHT)
      seek_by(1);
    else if (k == K_OK) {
      if (P.seekT >= 0)
        commit_seek();
      else
        toggle();
    } else if (k == K_DOWN) {
      if (P.seekT >= 0)
        commit_seek();
      P.row = 0;
    } else if (k == K_UP) {
      if (P.prompt.k) {
        P.mode = 3;
      } else
        nudge_start(&P.nudge, k);
    }
    return;
  }
  if ((k == K_LEFT && P.bIdx == 0) || (k == K_RIGHT && P.bIdx == P.nbtn - 1))
    nudge_start(&P.nudge, k); /* the row's end */
  else if (k == K_LEFT)
    P.bIdx--;
  else if (k == K_RIGHT)
    P.bIdx++;
  else if (k == K_UP && live_tv() && dur() <= 0)
    nudge_start(&P.nudge, k); /* (its bar is the programme's: nothing to move in) */
  else if (k == K_UP)
    P.row = 1;
  else if (k == K_DOWN)
    hide_osd();
  else if (k == K_OK)
    act(P.btns[P.bIdx].id);
}

/* ---- open / start / close ---- */
/* Kids mode: the one title shown is the one that was rated, under the name of the service that rated it. What an addon
   says about it (its name, pictures, genre, year, episode names and summaries) is dropped, so the loading card, the
   controls and the next-episode card carry nothing of the addon's (Live TV, when the parent allows it, excepted) */
static char kidsTitle[256];
static void restrict_to_rated(void) {
  if (!kids_active() || !strcmp(P.type, "tv"))
    return; /* (the opt-in Live TV keeps its channel names and logos) */
  snprintf(P.name, sizeof P.name, "%s", kidsTitle);
  P.logo[0] = P.poster[0] = P.bg[0] = P.epTitle[0] = P.year[0] = P.genre[0] = 0;
  P.next.title[0] = P.next.thumb[0] = P.next.ov[0] = 0;
}
static void fill_from_addon_meta(void) {
  if (shuffleIds && shufflePos + 1 < shuffleCount) {
    P.next.has = 1;
    snprintf(P.next.vid, sizeof P.next.vid, "%s", shuffleIds[shufflePos + 1]);
  }
  const cJSON *m = P.meta;
  if (!m)
    return;
  snprintf(P.name, sizeof P.name, "%s", js_str(m, "name", P.name));
  const char *lg = js_str(m, "logo", NULL);
  if (lg && *lg)
    snprintf(P.logo, sizeof P.logo, "%s", lg);
  if (!P.poster[0])
    snprintf(P.poster, sizeof P.poster, "%s", js_str(m, "poster", ""));
  snprintf(P.year, sizeof P.year, "%.4s", js_str(m, "releaseInfo", js_str(m, "year", "")));
  const cJSON *gs = js_arr(m, "genres");
  if (gs && cJSON_GetArraySize(gs) && cJSON_IsString(cJSON_GetArrayItem(gs, 0)))
    snprintf(P.genre, sizeof P.genre, "%s", cJSON_GetArrayItem(gs, 0)->valuestring);
  {
    const cJSON *vv = js_arr(m, "videos");
    if (!strcmp(P.type, "series") ||
        (vv && cJSON_GetArraySize(vv) > 1 && strcmp(P.type, "movie") && strcmp(P.type, "other") &&
         strcmp(P.type, "tv")))
      P.videos = (cJSON *)vv;
  }
  if (P.videos && strcmp(P.vid, P.id)) {
    P.season = P.episode = -1; /* from the video's own numbers; a series' id ("tt..:s:e") as the fallback (an anime id
                                  like "kitsu:123:5" is no season) */
    if (!strcmp(P.type, "series"))
      vid_numbers();
    {
      const cJSON *v0;
      cJSON_ArrayForEach(v0, P.videos)
        if (!strcmp(js_str(v0, "id", ""), P.vid)) {
          if (js_num(v0, "season", -1) >= 0)
            P.season = (int)js_num(v0, "season", 0);
          if (sb_video_number(v0, -1) >= 0)
            P.episode = (int)sb_video_number(v0, 0);
          break;
        }
    }
    const cJSON *cur = NULL, *nxt = NULL, *first = NULL, *v;
    cJSON_ArrayForEach(v, P.videos) {
      if (!strcmp(js_str(v, "id", ""), P.vid))
        cur = v;
      int s = (int)js_num(v, "season", -1), e = (int)sb_video_number(v, -1);
      if (s == P.season && e == P.episode + 1)
        nxt = v;
      if (P.season >= 0 && s == P.season + 1 && (!first || e < (int)sb_video_number(first, 0)))
        first = v;
    }
    if (!nxt && first)
      nxt = first; /* last episode of a season -> first of the next one */
    if (cur && !nxt &&
        js_num(cur, "season", -1) <
            0) { /* no seasons (anime, channels): the next in the list, by episode number when given, else in order */
      int ce = (int)sb_video_number(cur, -1), seen = 0;
      const cJSON *after = NULL;
      cJSON_ArrayForEach(v, P.videos) {
        if (ce >= 0 && (int)sb_video_number(v, -1) == ce + 1) {
          nxt = v;
          break;
        }
        if (seen && !after)
          after = v;
        if (v == cur)
          seen = 1;
      }
      if (!nxt)
        nxt = after;
    }
    if (shuffleIds) {
      nxt = NULL;
      if (shufflePos + 1 < shuffleCount)
        cJSON_ArrayForEach(v, P.videos)
          if (!strcmp(js_str(v, "id", ""), P.next.vid)) {
            nxt = v;
            break;
          }
    }
    if (nxt) {
      const char *rel = js_str(nxt, "released", "");
      struct tm tm;
      memset(&tm, 0, sizeof tm);
      if (strlen(rel) >= 10 && sscanf(rel, "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) == 3) {
        tm.tm_year -= 1900;
        tm.tm_mon--;
        if (timegm(&tm) > time(NULL))
          nxt = NULL;
      }
    } /* not out yet */
    if (cur)
      snprintf(P.epTitle, sizeof P.epTitle, "%s", js_str(cur, "name", js_str(cur, "title", "")));
    if (nxt) {
      P.next.has = 1;
      snprintf(P.next.vid, 80, "%s", js_str(nxt, "id", ""));
      if (js_num(nxt, "season", -1) >= 0)
        snprintf(P.next.se, 32, "%s", Tep((int)js_num(nxt, "season", 0), (int)sb_video_number(nxt, 0), " · "));
      else if (sb_video_number(nxt, -1) >= 0)
        snprintf(P.next.se, 32, "%s", Tep(-1, (int)sb_video_number(nxt, 0), ""));
      else
        P.next.se[0] = 0;
      snprintf(P.next.title, 256, "%s", js_str(nxt, "name", js_str(nxt, "title", "")));
      snprintf(P.next.thumb, 512, "%s", js_str(nxt, "thumbnail", ""));
      snprintf(P.next.ov, 600, "%s", js_str(nxt, "overview", js_str(nxt, "description", "")));
    }
  } else if (P.type[0] && strcmp(P.type, "other"))
    P.sim = !kids_active() && !live_channel();
}
/* "Episode name" of a download's "S1 · E2  ·  Episode name" */
static const char *download_name(const Download *d) {
  const char *n = strstr(d->label, "  ·  ");
  return n ? n + strlen("  ·  ") : d->label;
}
/* A download the viewer began with goes on with downloads only: the viewer may have no network, or no wish to use it.
   The show's list of episodes says which one is next when it is known. No network, no pictures: the name stands for the
   logo */
static void fill_download(void) {
  const Download *d = downloads_next(P.downloadKey, P.videos ? P.next.has ? P.next.vid : "" : NULL);
  P.logo[0] = P.bg[0] = 0;
  P.sim = 0;
  if (!P.streamOn && (!d || strcmp(d->vid, P.next.vid)))
    memset(&P.next, 0, sizeof P.next);
  if (!d || P.next.has)
    return;
  P.next.has = 1;
  snprintf(P.next.vid, sizeof P.next.vid, "%s", d->vid);
  snprintf(P.next.se, sizeof P.next.se, "S%d · E%d", d->season, d->episode);
  snprintf(P.next.title, sizeof P.next.title, "%s", download_name(d));
}
static void fill_from_meta(void) {
  if (P.downloadKey) /* (guessed from the files while there was no list: the list may say that nothing follows) */
    memset(&P.next, 0, sizeof P.next);
  fill_from_addon_meta();
  if (P.downloadKey)
    fill_download();
  restrict_to_rated();
}
#include "screens/playerwt.h"
/* the title's metadata: from memory at once, else from the disk cache (that answer can come back before the player
   is open) or the network; a series still missing its episodes or next episode asks again 20 s later */
static unsigned metaTok;
static void on_meta(cJSON *m, void *ud) {
  if ((unsigned)(uintptr_t)ud != metaTok || !m)
    return;
  if (P.meta && P.videos)
    return; /* nothing missing (and the open tray points into this copy) */
  if (P.meta)
    cJSON_Delete(P.meta);
  P.meta = cJSON_Duplicate(m, 1);
  fill_from_meta();
  if (P.started)
    build_btns();
}
static void ask_meta(void) {
  metaTok++;
  if (!metaTok)
    metaTok++;
  sb_meta(P.type, P.id, on_meta, (void *)(uintptr_t)metaTok);
}
static void set_size(double b) {
  P.size = b;
  torbox_size(P.id, P.vid, b);
  char n[16];
  double mb = best_size_mb(&P.st, b); /* (as the list of sources says it) */
  if (mb >= 1024) {
    snprintf(n, sizeof n, "%.*f", mb >= 10240 ? 0 : 1, mb / 1024);
    snprintf(P.sizeTxt, sizeof P.sizeTxt, "%s", T1("{n} GB", "n", n));
  } else {
    snprintf(n, sizeof n, "%d", (int)(mb + 0.5));
    snprintf(P.sizeTxt, sizeof P.sizeTxt, "%s", T1("{n} MB", "n", n));
  }
}
static void on_size(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  if (!P.open || (unsigned)(uintptr_t)ud != P.sizeTok || st < 0)
    return;
  P.sizeReq = 0;
  P.sizeAns = 1;
  P.httpSt = st;
  if (st >= 400)
    fprintf(stderr, "[player] the stream's server answers %d\n", st);
  if (st <= 0)
    return;
  double b = atof((const char *)body);
  if (b <= 0)
    return;
  set_size(b);
}
/* The size label and the server's answer come from the file reader's first read (mkv_open asks for the same link
 * anyway): the player sends no request of its own at the start. Only when a failure needs the server's answer and the
 * reader has none yet is a request sent (net_size), once, at that moment. */
static void size_from_reader(void) {
  long long sz;
  int st;
  if (!P.size && mkv && mkv_first_read(mkv, &sz, &st) && sz > 0)
    set_size((double)sz);
}
static int status_from_reader(void) {
  long long sz;
  int st;
  if (!mkv || !mkv_first_read(mkv, &sz, &st))
    return 0;
  P.sizeAns = 1;
  P.httpSt = st;
  if (st >= 400)
    fprintf(stderr, "[player] the stream's server answers %d\n", st);
  return 1;
}
static void ask_status(void) {
  if (P.sizeTok || (P.isHls && (SB_WEBOS || !P.liveCh)) || P.isTrailer || P.isP2p || strncmp(P.url, "http", 4))
    return;
  static unsigned szTok;
  P.sizeTok = ++szTok; /* (what fail_reason() reads as "an http stream whose answer was asked for") */
  if (!status_from_reader())
    P.sizeReq = net_size(P.url, on_size, (void *)(uintptr_t)P.sizeTok);
}
static void status_wait(void) {
  if (!P.sizeTok || P.sizeAns)
    return;
  if (status_from_reader()) {
    if (P.sizeReq)
      net_cancel(P.sizeReq);
    P.sizeReq = 0;
  } else if (now_() - P.errAt > 4) {
    if (P.sizeReq)
      net_cancel(P.sizeReq);
    P.sizeReq = 0;
    P.sizeTok = 0;
  }
}
/* Wait briefly for a likely unsupported soundtrack, so its first load can use the file's chosen track. */
static int dts_defer_wanted(void) {
  if (P.isTrailer || P.isHls || strncmp(P.url, "http", 4) || !hls_conv_available())
    return 0;
  char label[1100], codec[48];
  snprintf(label, sizeof label, "%s %s", P.sname, P.st.filename);
  best_audio_of(label, codec, sizeof codec);
  return aud_convert_needed(aud_kind(codec));
}
static void dts_defer_tick(void) {
  int listed = mkv_listed(mkv);
  if (!listed && mkv_state(mkv) != MKV_FALLBACK && now_() < P.dts.deferUntil)
    return;
  P.dts.deferUntil = 0;
  AudioTracks a;
  audio_read(&a);
  if (a.nFile) {
    int ord = audio_file_default(&a);
    int kind = aud_kind(a.file[ord].codec);
    if (aud_convert_needed(kind)) {
      if (!audio_convert(ord, 0, dv7_wanted(), "before loading the file"))
        dts_fallback_native(1, P.startAt, "conversion refused before loading the file");
      return;
    }
    if (kind != 1 && dv7_convert(&a, ord, "before loading the file"))
      return;
  }
  pl_load_resume(P.url);
}
/* #81: the film through the converter, from the place asked; 0 when it can't (then the TV's error stands, and nothing
   the switch would have changed is changed). Only a file the converter can take as it is: H.264 or HEVC, its chosen
   sound one the TV decodes (copied), no Dolby Vision conversion wanted */
static int r81_start(void) {
  char vc[32] = "";
  if (!mkv || !mkv_listed(mkv) || !hls_conv_available() || P.dts.conv || P.dts.fellBack ||
      !mkv_video_codec(mkv, vc, sizeof vc) || (!strstr(vc, "AVC") && !strstr(vc, "HEVC")) ||
      (dv7_wanted() && best_learned("dv7Native") != 1))
    return 0;
  AudioTracks a;
  audio_read(&a);
  int ord = a.nFile ? audio_file_default(&a) : -1;
  if (ord < 0 || !aud_copyable(a.file[ord].codec) || aud_kind(a.file[ord].codec))
    return 0; /* (DTS and TrueHD: the conversion's own rules, not this switch) */
  double startAt = P.startAt; /* (put back if it declines) */
  P.r81.on = 1;
  P.r81.paused = video_pause_intent();
  P.startAt = P.r81.target; /* (where audio_position puts the conversion) */
  P.didResume = 0;
  P.loadAt = 0;
  if (!audio_convert(ord, 1, 0, "#81: the TV can't resume this file")) {
    P.r81.on = 0;
    P.startAt = startAt;
    P.didResume = 1; /* (as the failed load left them: the error is handled as before) */
    P.loadAt = P.r81.target;
    return 0;
  }
  P.dts.convAt = P.r81.target;
  P.r81.clkGen = 0;
  /* a subtitle track the TV was drawing: read from the file instead, else off (the converted stream carries none) */
  if (!strncmp(P.curSub, "emb:", 4) && SL.tv) {
    int n = atoi(P.curSub + 4);
    if (P.mkvTracksOk && mkv)
      set_emb_sub(n, P.subMode);
    else {
      video_select_text(-1);
      SL.tv = 0;
      snprintf(P.curSub, sizeof P.curSub, "off");
      if (mkv)
        mkv_select(mkv, -1);
      toast(T("This subtitle can’t be shown here"), 4000, NULL);
      refresh_tray(4);
    }
  }
  return 1;
}
static void r81_fail(const char *why) {
  fprintf(stderr, "[player] #81: the converted stream failed (%s): the TV's error stands\n", log_player_message(why));
  hls_conv_stop();
  P.r81.on = P.r81.armed = P.r81.holding = 0;
  P.dts.conv = 0;
  P.dts.copyA = 0;
  P.dts.dv = 0;
  P.dts.fellBack = 1; /* (nothing converts again in this film) */
  P.loadAt = P.r81.target; /* (the saved place stays) */
  char m[300];
  snprintf(m, sizeof m, "%s (%s)", T("This TV couldn’t play this video from the saved place"),
           P.r81.err[0] ? P.r81.err : "702 Resume error");
  fail(m);
}
/* the converted stream's place is its own clock's: not while a seek waits or its reload has not reported yet (saving,
   marking watched, the credits card and autoplay read it); always 1 off the #81 stream */
static int r81_place_sure(void) {
  return !P.r81.on || (P.dts.conv == 2 && P.seekT < 0 && video_clock_seen() && !video_settling());
}
/* a converted stream's wait for a picture counts from the last one it showed (in a file without an index a seek is a
   new load, and it had its 25 s since the film began), and not while it is paused before a picture; the #81 stream's
   from each load of it as well. Every frame right after video_pump, before the no-picture check reads it */
static void conv_watch(void) {
  if (P.dts.conv != 2)
    return;
  if (P.r81.on && video_load_generation() != P.r81.clkGen) {
    P.r81.clkGen = video_load_generation();
    P.dts.convT0 = now_();
  }
  if (video_live() || video_pause_intent())
    P.dts.convT0 = now_();
}
/* the native resume load stops being watched for a 702 (a seek by the viewer, the place confirmed, another load) */
static void r81_retire(void) {
  P.r81.armed = P.r81.holding = 0;
}
/* each frame, with the state the error handling after it reads (one snapshot): 1 when that handling waits this frame
   (the TV's 702 held, or the #81 stream's own failure dealt with) */
static int r81_tick(VidState vs) {
  if (!SB_WEBOS || P.failed)
    return 0;
  if (P.r81.on) {
    conv_watch();
    if (!r81_place_sure()) { /* (a seek or an audio reload on its way, live or not: no automatic step meanwhile) */
      if (P.prompt.autoN)
        P.prompt.t0 = now_();
      if (P.endGoAt) {
        P.endGoAt = 0;
        P.ended = 0;
      }
    }
    if (P.dts.conv == 2) { /* its failure, latched: a pause after it can't hide it */
      unsigned eg;
      char et[160];
      int code = video_take_load_error(&eg, et, sizeof et);
      if (vs == VID_ERROR || (code && eg == video_load_generation())) {
        r81_fail(et[0] ? et : "error");
        return 1;
      }
    }
    if (P.dts.conv == 2 && vs == VID_ENDED && !video_clock_seen() && !video_settling() && P.seekT < 0) { /* ended before its clock ran: a failure, not the end */
      r81_fail("ended before playing");
      return 1;
    }
    return 0;
  }
  if (!P.r81.armed)
    return 0;
  if (video_load_generation() != P.r81.gen || P.dts.conv) {
    r81_retire(); /* (another load took its place) */
    return 0;
  }
  if (P.seekT >= 0) { /* the viewer's seek, queued: it supersedes the resume (a held or latched error goes to the usual
                        handling, whatever the state says now) */
    unsigned g;
    char et[160];
    int code = video_take_load_error(&g, et, sizeof et);
    if (P.r81.holding || (code && g == P.r81.gen))
      P.r81.release = 1;
    r81_retire();
    return 0;
  }
  int fresh = 0;
  if (!P.r81.holding) {
    unsigned g;
    char et[160];
    int code = video_take_load_error(&g, et, sizeof et); /* (latched: a pause or a later event can't hide it) */
    if (!code && vs != VID_ERROR)
      return 0; /* (retired when its place is confirmed or the viewer seeks) */
    if (g != P.r81.gen || code != 702) {
      r81_retire(); /* (another error: the usual handling reads it from the state) */
      return 0;
    }
    fresh = 1;
    P.r81.holding = 1;
    snprintf(P.r81.err, sizeof P.r81.err, "%s", et);
    fprintf(stderr, "[player] #81: the TV's 702 at %.0f s: held while the file's index is read\n", P.r81.target);
  }
  /* the deadline, 6 s from the load: a 702 that comes later recovers at once when the answer is already there; a
     held 702 whose answer comes after it is not switched for */
  int k = mkv_index_kind(mkv);
  if (now_() - P.r81.t0 >= 6) {
    if (k == MKV_IDX_PENDING || (k == MKV_IDX_CHAINED && !fresh))
      k = -1;
  } else if (k == MKV_IDX_PENDING && mkv)
    return 1;
  r81_retire();
  if (k == MKV_IDX_CHAINED && r81_start()) {
    fprintf(stderr, "[player] #81: Cues only through a second SeekHead: through the converter from %.0f s\n",
            P.r81.target);
    return 1;
  }
  static const char *const kn[] = { "pending", "unknown", "direct", "chained", "absent" };
  fprintf(stderr, "[player] #81: index %s: the TV's error stands\n",
          k < 0 ? "not known in time" : k <= 4 ? kn[k] : "?");
  P.r81.release = 1; /* (handled as any stream's error from here, even if the TV's state has moved on) */
  return 0;
}
/* Settings > Playback > Player "Another app" (Android, #507): the stream, once its address is known (a P2P stream's
   engine address, a header proxy's), goes to a video player the user picks (VLC, MX Player, Just Player, Nova, Vimu),
   told where to begin, and the player closes. The P2P engine keeps the stream until that app hands back where it
   stopped (or nothing): that place is saved as this player's would be. Not for trailers, a phone casting to this TV
   or a watch party: those need this player. 0: play here (no other video player is installed) */
static int castOpen; /* this opening came from a phone casting (player_play_at) */
#if defined(__ANDROID__)
static struct {
  int on, eps, season, episode;
  Item it;
  char vid[80];
  cJSON *videos;
} X;
static int ext_handoff(void) {
  if (strcmp(store_get("externalPlayer", "origin"), "other") || !strcmp(P.type, "other") || castOpen || P.downloadKey ||
      P.fileKey[0] || /* (a file of the app's own: no other app may read it) */
      partyapp_active() || kids_active() || /* (Kids mode stays in the app: another player has no limits) */
      usenet_is_url(P.st.url)) /* (its connections and its cache go with this player) */
    return 0;
  int fromLib;
  double at = resume_sec(&fromLib);
  char title[300];
  if (!player_window_title(title, sizeof title))
    title[0] = 0;
  if (!plat_play_external(P.url, title, at)) {
    toast(T("No other video player is installed: it plays here"), 3500, NULL);
    return 0;
  }
  cJSON_Delete(X.videos);
  memset(&X, 0, sizeof X);
  X.on = 1;
  X.it = lib_item();
  X.eps = episodic();
  X.season = P.season;
  X.episode = P.episode;
  snprintf(X.vid, sizeof X.vid, "%s", P.vid);
  X.videos = P.videos ? cJSON_Duplicate(P.videos, 1) : NULL;
  fprintf(stderr, "[player] handed to another app at %.0f s%s\n", at,
          P.isP2p ? " (the P2P engine keeps the stream until it is back)" : "");
  close_player(0, 0);
  return 1;
}
/* the other app is done: where it stopped, if it said (MX Player, VLC, Just Player...), as the library's place */
static void ext_tick(void) {
  double pos, d;
  int end;
  if (!X.on || !plat_external_done(&pos, &d, &end))
    return;
  X.on = 0;
  fprintf(stderr, "[player] back from the other app: %.0f of %.0f s%s\n", pos, d, end ? ", played to the end" : "");
  if (!P.open) {
    p2p_player_closed(); /* (the engine's idle clock starts now; a closing player does it as it ends) */
    hproxy_player_closed();
  }
  int done = end || (d > 0 && pos > d * 0.95), place = d > 0 && pos > 0;
  if (!sb_live_play(X.it.type, X.it.id, X.vid) && !getenv("SB_PLAY_NOSAVE") && (done || place)) {
    if (place)
      lib_set_progress(X.it.id, &X.it, X.vid, (done ? d : pos) * 1000, d * 1000, 1);
    if (done && (!X.eps || X.videos))
      mark_watched_of(&X.it, X.vid, X.videos, X.eps, X.season, X.episode);
    if (done && (X.eps || !strcmp(X.it.type, "movie")))
      history_completed(X.it.id, X.eps, X.season, X.episode);
    app_refresh_boards();
    if (SCR == SCR_DETAIL)
      detail_refresh_watched();
  }
  cJSON_Delete(X.videos);
  X.videos = NULL;
}
#else
static int ext_handoff(void) {
  return 0;
}
static void ext_tick(void) {}
#endif
/* http://user:password@server/... (a channel of a home server's playlist): Android's player asks for it without the
   login and is refused. It goes through the app's own local address, which sends the login to that server only; the
   other platforms' players read it from the address themselves */
static void url_login(void) {
#if defined(__ANDROID__)
  char bare[SB_URL_MAX], login[400], local[SB_URL_MAX];
  if (!hls_url_login(P.url, bare, sizeof bare, login, sizeof login) ||
      !hproxy_url(bare, login, NULL, local, sizeof local))
    return;
  snprintf(P.url, sizeof P.url, "%s", local);
  fprintf(stderr, "[player] the address has a login: through the app's own connection\n");
#endif
}
static void start_video(void) {
#if !SB_WINDOWED
  if (app_away()) { /* found after the app went to the back: nothing plays there, player_tick starts it on the return */
    fprintf(stderr, "[player] the stream is ready: it starts when the app is in front again\n");
    P.startBack = 1;
    return;
  }
#endif
  if (ext_handoff())
    return;
  url_login();
  seek_preview_clear();
  seek_preview_end();
  seek_preview_begin();
  P.pvNoted = P.pvWarm = 0;
  P.pvAt = 0;
  subHdrSeen = 0;
  P.started = 1;
  P.isTrailer = !strcmp(P.type, "other");
  P.isHls = strstr(P.url, ".m3u8") != NULL;
  P.liveCh = 0;
  P.heldOn = P.cutOff = 0;
  P.air = 0;
  memset(&P.aw, 0, sizeof P.aw);
  if ((SB_WEBOS ? live_channel() : live_tv()) && !P.isHls) {
    /* A live channel is an endless stream, not a file: its address often has no ".m3u8" (a transport stream, an
       address that redirects), and it then went down the file path: the sound conversion, a Matroska reader and the
       size probe, each with buffers sized for a film, on a TV with 1 GB or less. Read as the live stream it is (and
       with one connection: many playlists allow no second one) */
    P.isHls = 1;
    P.liveCh = 1;
  }
  if (SB_WEBOS && live_channel()) {
    int rss, swp;
    plat_mem_self(&rss, &swp);
    if (!store_flush()) {
      fail(T("Could not save your settings before starting Live TV"));
      return;
    }
    fprintf(stderr, "[player] live channel (%s): %d MB free of %d, this app %d MB (swap %d MB)\n",
            strstr(P.url, ".m3u8") ? "m3u8" : "no .m3u8 in the address", plat_mem_free_mb(), plat_mem_total_mb(), rss,
            swp);
  }
  best_caps_probe(NULL, NULL); /* (once: kept) */
  if (dts_defer_wanted() || dv7_defer_wanted())
    P.dts.deferUntil = now_() + 4;
  else
    pl_load_resume(P.url);
  build_btns();
  apply_aspect();
  P.res = best_res_of(P.sname);
  if (!P.downloadKey && (episodic() || (strcmp(P.type, "movie") && strcmp(P.type, "other") && strcmp(P.vid, P.id))) &&
      !P.isTrailer && (!P.next.has || !P.videos)) {
    ask_meta();
    P.metaRetryAt = now_() + 20;
  }
  asssubs_close();
  if (mkv) {
    mkv_close(mkv);
    mkv = NULL;
  }
  if (!P.isHls && !P.isTrailer && !strncmp(P.url, "http", 4)) {
    int fl, idx = SB_WEBOS && !P.isP2p && hls_conv_available() &&
                  (P.r81.armed || (P.dts.deferUntil && resume_sec(&fl) > 0)); /* (#81) */
    mkv = mkv_open_index(P.url, P.startAt > 0 ? P.startAt : 0, P.isP2p, idx); /* not Matroska: it gives up after one
                                                                                   small read */
    if (P.ownAhead && !P.isP2p)
      mkv_set_ready(mkv, 0); /* (the start has the line for itself) */
  }
  if (!P.downloadKey) {
    load_ext_subs(0);
    load_addon_subs(0);
  }
  load_emb_tracks();
  P.subAutoReady = 1;
  auto_sub();
}
static char nextAlt[SB_URL_MAX];
void player_fallback(const char *url) {
  snprintf(nextAlt, sizeof nextAlt, "%s", url ? url : "");
}
/* a new source / episode: the state starts over behind the title art (the art crossfades in when already playing) */
/* ---- the seek pill's time as a rolling clock: each character keeps a slot (digits as wide as the widest), only the
   ones that change roll: the old one slides down and fades, the new one comes in from above (the other way seeking
   back). A change coming faster than the roll shortens it rather than queueing ---- */
#define ROLL_MAX 24
typedef struct {
  char c[ROLL_MAX][5];
  float w[ROLL_MAX];
  int n;
  float tot;
} RollStr;
static struct {
  char key[48];
  RollStr cur, prev;
  Mo t;
  int dir;
  double at;
  float dw;
} RL;
static void roll_split(const char *s, RollStr *o) {
  o->n = 0;
  o->tot = 0;
  while (*s && o->n < ROLL_MAX) {
    int k = 1;
    unsigned char b = (unsigned char)*s;
    if (b >= 0xf0)
      k = 4;
    else if (b >= 0xe0)
      k = 3;
    else if (b >= 0xc0)
      k = 2;
    char *c = o->c[o->n];
    int i = 0;
    for (; i < k && s[i]; i++)
      c[i] = s[i];
    c[i] = 0;
    s += i;
    o->w[o->n] = c[0] >= '0' && c[0] <= '9' && !c[1] ? RL.dw : text_width(c, 25, 600, 0) + .2f;
    o->tot += o->w[o->n];
    o->n++;
  }
}
static float roll_layout(const char *txt, int dir) {
  if (RL.dw <= 0)
    for (char d = '0'; d <= '9'; d++) {
      char b[2] = { d, 0 };
      float w = text_width(b, 25, 600, 0) + .2f;
      if (w > RL.dw)
        RL.dw = w;
    }
  if (strcmp(RL.key, txt)) {
    int first = !RL.key[0];
    double now = now_();
    float d = first ? 0 : (float)fmin(.18, fmax(.07, now - RL.at)); /* held keys: the roll keeps up */
    RL.prev = RL.cur;
    snprintf(RL.key, sizeof RL.key, "%s", txt);
    roll_split(txt, &RL.cur);
    RL.dir = dir < 0 ? -1 : 1;
    RL.at = now;
    if (first) {
      RL.prev = RL.cur;
      mo_set(&RL.t, 1);
    } else {
      mo_set(&RL.t, 0);
      mo_to(&RL.t, 1, d, C_OUT, 0);
    }
  }
  return RL.cur.tot;
}
static void roll_draw(float cx, float y, float lh, uint32_t col) {
  float x = cx + RL.cur.tot / 2, t = RL.t.v, dy = lh * .55f * RL.dir;
  int n = RL.cur.n > RL.prev.n ? RL.cur.n : RL.prev.n;
  for (int j = 0; j < n; j++) {
    int ic = RL.cur.n - 1 - j, ip = RL.prev.n - 1 - j; /* slots counted from the right: the seconds stay put */
    const char *a = ic >= 0 ? RL.cur.c[ic] : NULL, *b = ip >= 0 ? RL.prev.c[ip] : NULL;
    float w = a ? RL.cur.w[ic] : RL.prev.w[ip], mx = x - w / 2;
    x -= w;
    if (t >= 1 || (a && b && !strcmp(a, b))) {
      if (a)
        text_draw(a, mx, y, 25, 600, col, 0, 0, ALIGN_CENTER);
      continue;
    }
    if (b)
      text_draw(b, mx, y + dy * t, 25, 600, col_alpha(col, 1 - t), 0, 0, ALIGN_CENTER);
    if (a)
      text_draw(a, mx, y - dy * (1 - t), 25, 600, col_alpha(col, t), 0, 0, ALIGN_CENTER);
  }
}
static void draw_osd(void);
static void draw_tray(void);
static float tdp(void);
static void ph_shades(void);
static void ph_osd_draw(void);
static void ph_gest_draw(void);
static void play_hold_draw(void);
static void ph_gest_tick(float dt);
static void ph_gest_restore(void);
/* another source or episode from inside the player: the controls as they are on screen at that moment, taken ONCE as
   a picture, fade off as the controls do (.2 s) while the art comes back over them (.45 s); freed once gone */
static GfxTarget handSnap;
static Mo handA;
static void hand_snap(void) {
  int w, h;
  gfx_screen_target_size(1280, 720, &w, &h);
  if (handSnap.fbo && (handSnap.w != w || handSnap.h != h))
    gfx_target_free(&handSnap);
  if (!handSnap.fbo && !gfx_target_create(&handSnap, w, h))
    return;
  gfx_target_begin(&handSnap, RGBA(0, 0, 0, 0));
  draw_osd();
  draw_tray();
  gfx_target_end();
  mo_set(&handA, 1);
  mo_to(&handA, 0, .2f, C_EASE, 0);
}
static void hand_tick(float dt) {
  mo_tick(&handA, dt);
  if (handSnap.fbo && !handA.on && handA.v <= 0.001f)
    gfx_target_free(&handSnap);
}
static void hand_draw(void) {
  if (handSnap.fbo && handA.v > 0.001f)
    gfx_image(handSnap.tex, 0, 0, SB_W, SB_H, 0, WHITE_A((int)(255 * handA.v + .5f)), 0, 1, 1, 0);
}
static unsigned bestTok, bestSess, nsrcSess;
/* the choice of a stream that is out ends without an answer: something else was picked, or the player closes. "Finding
   the next source" goes with it */
static unsigned freshTok; /* an old link's fresh one being asked for (fresh_ask) */
static double freshBy;
/* A debrid service that still has to fetch a file plays a short clip in its place. With no other stream to play, that
   file is asked for again a few times before the list opens */
static const int CLIP_WAIT_SEC[] = { 8, 15, 25 };
#define CLIP_TRIES (int)(sizeof CLIP_WAIT_SEC / sizeof *CLIP_WAIT_SEC)
static Stream clipSt;
static char clipVid[80]; /* the video it stood in for; "": none */
static int clipTries;
static void best_drop(void) {
  freshBy = clipAt = 0;
  if (!bestTok)
    return;
  best_choose_cancel(bestTok);
  bestTok = 0;
  if (nsrcSess == bestSess)
    toast_drop(T("Finding the next source\xe2\x80\xa6"));
}
static void prepare(const char *vid, double startAt, int keepSubs) {
  best_drop(); /* (its answer would replace what is loaded now, even with another episode's stream) */
  resumeMsg[0] = 0;
  loadGen++;
  int again = P.open;
  if (form_touch()) {
    player_touch_cancel();
    if (!again || strcmp(vid, P.vid))
      ph_gest_restore(); /* (another film: the system's brightness again; the same one loaded again keeps the user's) */
  }
  char type[16];
  snprintf(type, sizeof type, "%s", P.type);
  float artWas = again ? P.artA.v : 1; /* the art comes back from where it is (the page's .45 s), never at once */
  if (again && P.live && artWas < 0.999f && !app_away()) /* (nothing can be drawn while away) */
    hand_snap();
  if (again) {
    video_unload();
    hproxy_cache_playback_end();
    hls_conv_stop();
    P.live = 0;
    asssubs_close();
    if (mkv) {
      mkv_close(mkv);
      mkv = NULL;
    }
    if (P.isP2p || P.resolving)
      p2p_player_closed();
    usenet_player_closed();
    hproxy_player_closed();
    if (P.ytTok)
      trailer_cancel(P.ytTok);
  }
  p2pTok++; /* (a stream still being found for the last play is not this one's) */
  SubEntry *keep = NULL;
  int nkeep = 0;
  if (again && keepSubs && !strcmp(vid, P.vid) && P.nExt && builtin_subs_on()) {
    keep = P.ext;
    nkeep = P.nExt;
    P.ext = NULL;
  }
  cJSON *meta = P.meta;
  P.meta = NULL;
  subs_free(P.cues, P.ncues);
  free(P.ext);
  free(P.adx);
  srcs_free();
  cols_clear();
  char id[64];
  snprintf(id, sizeof id, "%s", P.id);
  char name[256];
  snprintf(name, sizeof name, "%s", P.name);
  char poster[512];
  snprintf(poster, sizeof poster, "%s", P.poster);
  char bg[512];
  snprintf(bg, sizeof bg, "%s", P.bg);
  char logo[512];
  snprintf(logo, sizeof logo, "%s", P.logo);
  char v[80];
  snprintf(v, sizeof v, "%s", vid && *vid ? vid : id);
  int keepRate = form_touch() && again && !strcmp(v, P.vid) ? P.rateI : 0; /* the same title keeps its speed */
  if (!again || strcmp(type, P.type) || strcmp(id, P.id) || strcmp(v, P.vid))
    wetrakr_player_stop(wetrakr_progress());
  sync_stop(0);
  memset(&P, 0, sizeof P);
  P.rateI = keepRate;
  ph_rate_sync(); /* (the player's side agrees: load() reapplies what it holds) */
  sub_reset();
  P.open = 1;
  P.openedAt = now_();
  tlogCheckAt = 0; /* (a seek's check from the last film) */
  P.seekT = -1;
  P.seekLast = -1;
  P.curAud = -1;
  snprintf(P.curSub, sizeof P.curSub, "off");
  snprintf(P.type, sizeof P.type, "%s", type);
  snprintf(P.id, sizeof P.id, "%s", id);
  snprintf(P.vid, sizeof P.vid, "%s", v);
  shuffle_follow(P.vid);
  snprintf(P.name, sizeof P.name, "%s", name);
  snprintf(P.poster, sizeof P.poster, "%s", poster);
  snprintf(P.bg, sizeof P.bg, "%s", bg);
  snprintf(P.logo, sizeof P.logo, "%s", logo);
  P.meta = meta;
  P.ext = keep;
  P.nExt = nkeep;
  P.startAt = startAt;
  aspect_load();
  set_status("");
  if (!strcmp(P.type, "series"))
    vid_numbers(); /* known from the id, the metadata or not */
  memset(&P.pg.g, 0, sizeof P.pg.g);
  P.pg.age = 0;
  P.pg.certAge = -1;
  P.pg.guideIn = P.pg.certIn = 0;
  P.pg.asked = 0;
  static unsigned pgSess;
  P.pg.sess = ++pgSess; /* (counted outside P, which starts at 0 for every title: a late answer is the last one's) */
  P.pg.at = P.pg.askAt = 0;
  mo_set(&P.pgA, 0);
  mo_set(&P.pgY, -10);
  mo_set(&P.artA, artWas);
  mo_set(&P.in, again ? 1 : 0);
  mo_set(&P.lnA, 1);
  mo_set(&P.prB, 104);
  mo_set(&P.subB, sub_rest());
  mo_set(&P.ttlX, -30);
  mo_set(&P.barY, 18);
  mo_set(&P.btnY, 24);
  mo_set(&P.topY, -12);
  mo_set(&P.prY, 20);
  mo_set(&P.skS, 0);
  mo_set(&P.ccS, 1);
  fill_from_meta();
  if (!P.logo[0] && !strncmp(P.id, "tt", 2))
    snprintf(P.logo, sizeof P.logo, "https://images.metahub.space/logo/medium/%s/img", P.id);
  if (!P.bg[0]) {
    Item it = lib_item();
    sb_bg_mid(&it, P.bg, sizeof P.bg);
  }
  restrict_to_rated();
}
static void on_p2p(void *ud, const char *url, const char *err, uint64_t size, P2pBackend backend) {
  if (!P.open || P.closing || (unsigned)(uintptr_t)ud != p2pTok)
    return;
  P.resolving = 0;
  if (!url) {
    fail(err ? err : T("No peers found for this P2P stream"));
    return;
  }
  snprintf(P.url, sizeof P.url, "%s", url);
  P.isP2p = backend == P2P_LOCAL;
  set_status("");
  if (size)
    set_size((double)size);
  start_video();
}
static void on_usenet(void *ud, const char *url, const char *err, unsigned long long size) {
  on_p2p(ud, url, err, size, P2P_LAN); /* (a plain local address, as a LAN server's: not the engine's) */
}
static void on_yt(const Trailer *t, const char *err, void *ud) {
  if (!P.open || P.closing || (unsigned)(uintptr_t)ud != p2pTok)
    return;
  P.resolving = 0;
  P.ytTok = 0;
  if (!t) {
    fprintf(stderr, "[player] YouTube: %s\n", err ? err : "?");
    /* YouTube gives other apps no address for most videos now: its own app, or the browser, shows this one */
    char page[80], id[20];
    snprintf(page, sizeof page, "https://www.youtube.com/watch?v=%s", P.url + 5);
    if (!kids_active() && !net_link_down() && vid_link(page, id, sizeof id)) {
      close_player(0, 0);
      app_open_external(page, T("Couldn’t play this YouTube video"));
    } else
      fail(T("Couldn’t play this YouTube video"));
    return;
  }
  snprintf(P.url, sizeof P.url, "%s", t->url);
  snprintf(P.alt, sizeof P.alt, "%s", t->alt);
  start_video();
}
static void play_stream(const Stream *s, const char *vid, double startAt) {
  if (!kids_playable(P.type, P.id, vid)) {
    close_player(0, 0);
    return;
  }
  if (!s->url[0]) {
    if (s->ext[0])
      app_open_external(s->ext, s->name);
    return;
  } /* a page to open elsewhere: never played here */
  if (!can_play(s)) {
    if (autoPick && !P.closing) { /* the app's pick: a failure like any other, so the next one is tried */
      prepare(vid, startAt, 1);
      P.st = *s;
      fail(T("Couldn’t start the P2P engine"));
      return;
    }
    toast(T("Couldn’t start the P2P engine"), 2500, NULL);
    return;
  }
  prepare(vid, startAt, 1);
  if (!strcmp(P.type, "other")) {
    memcpy(trSubs, trNext, sizeof trSubs);
    trSubsN = trNextN;
    snprintf(P.trName, sizeof P.trName, "%.*s", (int)strcspn(s->name, "\n"), s->name);
  } else
    trSubsN = 0;
  trNextN = 0;
  P.st = *s;
  if (episodic() || !strcmp(P.type, "movie"))
    torbox_played(s, P.id, P.vid, P.name, episodic(), P.season, P.episode);
  snprintf(P.url, sizeof P.url, "%s", s->url);
  snprintf(P.alt, sizeof P.alt, "%s", nextAlt);
  nextAlt[0] = 0;
  char cacheIdentity[512] = "";
  double cacheSize = 0;
  int cacheMode = debrid_cache_mode(s, cacheIdentity, sizeof cacheIdentity, &cacheSize);
  P.ownAhead = cacheMode != 0;
  if ((s->hdrs[0] || s->rhdrs[0] || cacheMode) && !strncmp(s->url, "http", 4)) {
    hproxy_url_ex(s->url, s->hdrs, s->rhdrs, cacheMode, cacheIdentity, cacheSize, P.url, sizeof P.url);
    char logHost[160];
    fprintf(stderr, "[player] the stream wants %s: through %s\n", cacheMode ? "to be read ahead" : "its own headers",
            log_url(P.url, logHost, sizeof logHost));
  } /* every request for it carries them */
#if SB_WEBOS
  else if (own_connection_first(s->url)) {
    char u[SB_URL_MAX], logHost[160];
    if (hproxy_url(s->url, NULL, NULL, u, sizeof u) && strstr(u, "://127.0.0.1:")) {
      snprintf(P.url, sizeof P.url, "%s", u);
      fprintf(stderr, "[player] Open streams with the app's connection is on: through %s\n",
              log_url(P.url, logHost, sizeof logHost));
    }
  }
#endif
  char info[700];
  sb_stream_info(s, info, sizeof info);
  snprintf(P.sname, sizeof P.sname, "%s", info);
  snprintf(P.saddon, sizeof P.saddon, "%s", s->addon);
  if (!strncmp(P.url, "ytid:", 5)) { /* a YouTube video: found as the trailers are, behind the title art */
    P.resolving = 1;
    set_status("");
    p2pTok++;
    P.ytTok = trailer_find(NULL, P.url + 5, 0, on_yt, (void *)(uintptr_t)p2pTok);
    return;
  }
  if (!strncmp(P.url, "p2p://",
               6)) { /* the engine finds the peers and the file while the title art shows how it goes */
    P.resolving = 1;
    set_status("");
    p2pTok++;
    p2p_episode(epid_pack_season(P.vid, P.season), episodic() ? P.episode : 0, s->filename);
    p2p_resolve(P.url, on_p2p, (void *)(uintptr_t)p2pTok);
    return;
  } /* the loading line alone while it is quick; a reason once it is slow */
  if (usenet_is_url(P.url)) { /* an NZB: the release is checked, then its parts come as the player reads */
    P.resolving = 1;
    set_status("");
    p2pTok++;
    usenet_resolve(P.url, s->usenet, on_usenet, (void *)(uintptr_t)p2pTok);
    return;
  }
  start_video();
}
/* "Play the best stream automatically": the title art comes up at once with one quiet line about the wait, Back
   cancels, and the pick plays through the normal path */
static void on_best_status(const char *t, void *ud) {
  /* (Kids mode keeps the plain wait line: the choice's line can be the chosen addon's name) */
  if (P.open && !P.closing && !P.started && bestTok && (unsigned)(uintptr_t)ud == bestSess && !kids_restricted() &&
      !live_channel())
    set_status(t);
}
/* nothing else suits: 1 when the file a clip stood in for is waited for, or the list opened after the last try */
static int clip_again(void) {
  if (!clipVid[0] || strcmp(clipVid, P.vid) || kids_active() || live_channel())
    return 0;
  if (clipTries >= CLIP_TRIES) {
    fprintf(stderr, "[player] still a clip after %d more tries: the list\n", clipTries);
    clipVid[0] = 0;
    toast(T("That link played only a short clip. Pick another source"), 6000, NULL);
    snprintf(closeVid, sizeof closeVid, "%s", P.vid);
    close_player(1, 0);
    return 1;
  }
  int wait = CLIP_WAIT_SEC[clipTries++];
  fprintf(stderr, "[player] no other stream: the file the clip stood in for again in %d s (%d of %d)\n", wait,
          clipTries, CLIP_TRIES);
  clipAt = now_() + wait;
  const char *t = T("The file is still being prepared. Trying again shortly…");
  char s[400];
  if (form_touch())
    snprintf(s, sizeof s, "%s", t);
  else
    snprintf(s, sizeof s, "%s  \xc2\xb7  %s", t, T("Press Back to close"));
  set_status(s);
  return 1;
}
static Stream brokeSt; /* the stream that broke while it played */
static int same_file(const Stream *s) {
  return s->size == brokeSt.size && !s->p2p == !brokeSt.p2p && !strcmp(s->filename, brokeSt.filename) ? 2 : 0;
}
static void on_best_done(const Stream *s, const BestRate *r, void *ud) {
  if (!P.open || P.closing || P.started || (unsigned)(uintptr_t)ud != bestSess)
    return;
  bestTok = 0;
  if (!s) {
    if (r && r->sum[0]) {
      /* "Show the list": no stream in the wanted language: straight to the sources of this title / episode (as after
         a stale link), with the line (r->sum, already translated) as a toast there */
      toast(r->sum, 6000, NULL);
      snprintf(closeVid, sizeof closeVid, "%s", P.vid);
      close_player(1, 0);
      return;
    }
    if (clip_again())
      return;
    if (failedSess == bestSess && failedWhy[0]) { /* (they were tried: what the last one ended with) */
      static char why[sizeof failedWhy];
      snprintf(why, sizeof why, "%s", failedWhy);
      fail(why);
      return;
    }
    if (kids_active() || live_channel()) { /* (there is no list to pick from) */
      fail(T(kids_active() ? "No playable source for this title" : "Could not play"));
      return;
    }
    fail(FORM_SAYS(T("No stream suits this TV. Pick one from the list"),
                   T("No stream suits this computer. Pick one from the list"),
                   T("No stream suits this device. Pick one from the list")));
    return;
  }
  fprintf(stderr, "[best] %s\n", r ? r->sum : "");
  if (r && !kids_restricted() && !live_channel())
    set_status(r->sum);
  Stream c = *s;
  if (failedSess == bestSess && brokeSt.picked && same_file(s))
    c.picked = 1; /* (the file the viewer chose, by its new link: Resume keeps it as chosen) */
  double at = 0;
  if (partyapp_active()) {
    PartyMedia media;
    char key[PARTY_KEY];
    if (player_party_describe(&media)) {
      party_media_key(&media, key);
      at = partyapp_start(key);
    }
  }
  int left = best_lang_left(P.vid);
  play_stream(&c, P.vid, at ? at : autoFromStart ? -1 : 0);
  P.langLeft = left;
}
static void next_best_done(const Stream *s, const BestRate *r, void *ud) {
  if (!s && !r && P.open && !P.closing && (unsigned)(uintptr_t)ud == bestSess) {
    bestTok = 0;
    snprintf(closeVid, sizeof closeVid, "%s", P.vid);
    close_player(1, 0);
    return;
  }
  on_best_done(s, r, ud);
}
static void next_auto(void) {
  if (!P.next.has) {
    go_next();
    return;
  }
  if (P.pictured || !P.failed) /* (one that never started was not watched) */
    mark_watched(0);
  save_progress(1);
  if (P.downloadKey) {
    const Download *d = downloads_ready(P.id, P.next.vid);
    downloads_save_position(P.downloadKey, 0); /* (seen: the credits are no place to go on from) */
    int on = P.streamOn;
    Stream from = P.previousEpisode;
    if (play_saved(d, on ? &from : NULL))
      return;
    if (!on) {
      close_player(0, 0);
      return;
    }
  }
  if (shuffleIds && shufflePos + 1 < shuffleCount) {
    choose_prepared(shuffleIds[shufflePos + 1], 1); /* prepare() moves the position */
    return;
  }
  const Download *saved = kids_active() || partyapp_active() ? NULL : downloads_ready(P.id, P.next.vid);
  Stream previous = P.downloadKey ? P.previousEpisode : P.st;
  if (!P.downloadKey && play_saved(saved, &previous))
    return; /* (it is on the device: also after an episode that was not) */
  char vid[80];
  snprintf(vid, sizeof vid, "%s", P.next.vid);
  prepare(vid, 0, 0);
  P.previousEpisode = previous;
  autoPick = 1;
  fromMemory = 0;
  autoTries = autoFromStart = 0;
  set_status(T("Finding the closest source\xe2\x80\xa6"));
  bestSess++;
  bestTok = best_choose_ex(P.type, P.vid, best_runtime(P.meta), on_best_status, next_best_done,
                           (void *)(uintptr_t)bestSess, next_release, kids_active());
}
/* the logo the page showed (its own address, which can differ from the details' one: a translated logo, a board's):
   the player shows that very picture, already loaded, so it always flies in and is never drawn again */
static char pageLogo[512], pageLogoId[64];
#if SB_WINDOWED
static int volMuted; /* Session only: prepare() resets P even on a source change or retry. */
#endif
/* local: a downloaded file, whose name is in the queue */
static void open_title(const char *type, const char *id, int local) {
  clipVid[0] = 0;
  clipTries = 0;
  shuffle_clear();
  castOpen = 0;
  if (P.open && P.rateI && strcmp(P.id, id)) {
    P.rateI = 0;
    video_set_rate(1);
  } /* another title plays at normal speed (the same one, a source change or a retry, keeps it: prepare() decides) */
  best_drop();
  if (!P.open) {
    memset(&P, 0, sizeof P);
    best_pass_clear(); /* (Next source's passes are this opening's alone) */
    nsrcNone[0] = 0;
#if SB_WINDOWED
    volMuted = 0;
#endif
    sx_begin_quick(1); /* the page's logo moves into the player */
    char sk[80];
    snprintf(sk, sizeof sk, "logo:%s", id);
    const char *u = img_src_of(sx_from_tex(sk));
    snprintf(pageLogo, sizeof pageLogo, "%s", u ? u : "");
    snprintf(pageLogoId, sizeof pageLogoId, "%s", id);
  }
  metaTok++; /* (details still on their way for the last title are not this one's) */
  if (P.open && (strcmp(P.id, id) || strcmp(P.type, type)))
    wetrakr_player_stop(wetrakr_progress()); /* (while the last title is still the one P names) */
  if (P.open && strcmp(P.id, id)) {
    P.name[0] = P.poster[0] = P.bg[0] = P.logo[0] = P.epTitle[0] = P.year[0] = P.genre[0] = 0;
    P.season = P.episode = 0;
    P.locked = P.menu = P.scrub = 0;
    if (P.meta) {
      cJSON_Delete(P.meta);
      P.meta = NULL;
    }
    P.videos = NULL;
  } /* another title while it is open (a phone casting): never the last one's art while this one loads */
  snprintf(P.type, sizeof P.type, "%s", type);
  snprintf(P.id, sizeof P.id, "%s", id);
  if (local) {
    metaTok++;
    cJSON_Delete(P.meta);
    P.meta = NULL;
    P.videos = NULL;
    P.name[0] = P.logo[0] = P.bg[0] = P.poster[0] = 0;
    return;
  }
  cJSON *m = sb_meta_cached(type, id);
  if (!m && !strcmp(type, "other")) {
    m = sb_meta_cached("movie", id);
    if (!m)
      m = sb_meta_cached("series", id);
  } /* a trailer: the title's own art */
  if (m) {
    if (P.meta)
      cJSON_Delete(P.meta);
    P.meta = cJSON_Duplicate(m, 1);
  } else if (strcmp(type, "other")) {
    if (P.meta)
      cJSON_Delete(P.meta);
    P.meta = NULL;
    P.videos = NULL;
    ask_meta();
  }
  if (P.meta) {
    snprintf(P.name, sizeof P.name, "%s", js_str(P.meta, "name", ""));
    snprintf(P.poster, sizeof P.poster, "%s", js_str(P.meta, "poster", ""));
    Item it = lib_item();
    snprintf(it.background, sizeof it.background, "%s", js_str(P.meta, "background", ""));
    sb_bg_mid(&it, P.bg, sizeof P.bg);
  } else {
    if (artBg[0])
      snprintf(P.bg, sizeof P.bg, "%s", artBg);
    if (artLogo[0])
      snprintf(P.logo, sizeof P.logo, "%s", artLogo);
    if (artPoster[0])
      snprintf(P.poster, sizeof P.poster, "%s", artPoster);
    if (artName[0] && !P.name[0])
      snprintf(P.name, sizeof P.name, "%s", artName); /* the pictures it was handed (a phone's) */
    Item it = lib_item();
    if (!P.bg[0]) {
      it.background[0] = 0;
      sb_bg_mid(&it, P.bg, sizeof P.bg);
    }
    if (!P.logo[0])
      sb_logo_of(&it, P.logo, sizeof P.logo);
  } /* else its pictures by its id while its details are on their way */
  artName[0] = artPoster[0] = artBg[0] = artLogo[0] = 0;
  {
    char pu[512], lu[512];
    Item it = lib_item();
    sb_poster_of(&it, pu, sizeof pu);
    sb_logo_of(&it, lu, sizeof lu);
    accent_scope(id, pu, lu);
  }
  restrict_to_rated();
}
/* the title's art at once, before there is anything to play (a trailer being found): status lines on it, a failure on
   it, Back closes it; the play that follows starts behind the same art */
void player_prepare(const char *type, const char *id, const char *vid, const char *trailerName) {
  if (kids_active())
    return;
  open_title(type, id, 0);
  prepare(vid, 0, 0);
  snprintf(P.trName, sizeof P.trName, "%s", trailerName ? trailerName : "");
}
void player_status(const char *text) {
  if (P.open && !P.closing)
    set_status(text);
}
void player_fail(const char *text) {
  if (P.open && !P.closing)
    fail(text);
}
void player_close(void) {
  close_player(0, 0);
}
int player_waiting(void) {
  return P.open && !P.closing && !P.started && !P.failed;
}
int player_waiting_trailer(const char *id) {
  return player_waiting() && P.trName[0] && !strcmp(P.id, id);
}
/* a playlist's channel after a failure: the same address once more */
static void channel_again(void) {
  Stream again = P.st;
  char vid[80];
  snprintf(vid, sizeof vid, "%s", P.vid);
  play_stream(&again, vid, 0);
}
/* A remembered link lapses at its host after a while (some then play a "link expired" clip): the addon it came from is
   asked for the same file again, behind the title art. No answer: the old link after all. The file gone from its list,
   or the old link seen to fail: the best of the streams, as for a title begun now */
#define FRESH_WAIT_SEC 10
static Stream freshOld, freshNew;
static int freshFailed; /* the old link was tried already */
static void choose_best_again(int (*first)(const Stream *)) {
  prepare(P.vid, 0, 0);
  set_status(T("Choosing the best stream"));
  bestSess++;
  failedSess = bestSess;
  bestTok = best_choose_ex(P.type, P.vid, best_runtime(P.meta), on_best_status, on_best_done,
                           (void *)(uintptr_t)bestSess, first, kids_active());
}
static void fresh_part(StreamGroup *g, int gi, void *ud) {
  (void)gi;
  if (freshBy > 0 && (unsigned)(uintptr_t)ud == freshTok)
    for (int i = 0; i < g->n && !freshNew.url[0]; i++)
      if (sb_stream_same(&freshOld, &g->items[i]) && !(freshFailed && !strcmp(freshOld.url, g->items[i].url)))
        freshNew = g->items[i];
  free(g->items);
}
static void fresh_done(int total, void *ud) {
  if (freshBy <= 0 || (unsigned)(uintptr_t)ud != freshTok || !P.open || P.closing || P.started)
    return;
  freshBy = 0;
  Stream s = freshNew.url[0] ? freshNew : freshOld;
  s.picked = freshOld.picked; /* (the same file: still the one picked by hand) */
  s.savedAt = 0; /* (asked once: its age counts from now) */
  if (freshNew.url[0])
    fprintf(stderr, "[resume] a fresh link for the same file\n");
  else if (freshFailed || total > 0) {
    fprintf(stderr, "[resume] the same file is not listed any more: choosing again\n");
    choose_best_again(NULL);
    return;
  } else
    fprintf(stderr, "[resume] no answer from %s: the remembered link as it is\n", freshOld.addon);
  play_stream(&s, P.vid, autoFromStart ? -1 : 0);
}
enum { ASK_OLD, ASK_FAILED, ASK_CLIP }; /* why: it is old, it did not play, or a clip stood in for its file */
static int fresh_ask(const Stream *old, const char *vid, int why) {
  StreamAddon ad[64];
  int n = sb_stream_addons(P.type, vid, ad, 64), at = sb_stream_addon_at(old, ad, n);
  if (at < 0) {
    fprintf(stderr, "[resume] %s is not among the addons for this: no fresh link to ask for\n", old->addon);
    return 0;
  }
  char v[80];
  snprintf(v, sizeof v, "%s", vid);
  Stream o = *old;
  if (o.addonKey && o.addonKey != ad[at].key)
    fprintf(stderr, "[resume] %s has another address now: known by its name\n", o.addon);
  o.addonKey = ad[at].key;
  prepare(v, 0, 0);
  freshOld = o;
  memset(&freshNew, 0, sizeof freshNew);
  freshFailed = why == ASK_FAILED;
  if (!freshFailed)
    failedWhy[0] = 0;
  freshBy = now_() + FRESH_WAIT_SEC;
  freshTok++;
  fprintf(stderr, "[resume] %s: asking %s for a fresh link\n",
          why == ASK_FAILED ? "the remembered link did not play"
          : why == ASK_CLIP ? "a clip in the file's place"
                            : "an old link",
          o.addon);
  set_status(T("Finding the closest source\xe2\x80\xa6"));
  sb_streams_one(P.type, P.vid, at, fresh_part, fresh_done, (void *)(uintptr_t)freshTok);
  return 1;
}
static void clip_retry(void) {
  Stream s = clipSt;
  clipAt = 0;
  s.savedAt = 0;
  if (!fresh_ask(&s, clipVid, ASK_CLIP))
    play_stream(&s, clipVid, autoFromStart ? -1 : 0);
}
/* after a failure: the best of the other streams, behind the same art (the failed one is left out). One that broke
   while it played: the same file under a new link first */
static void try_next(void) {
  char why[sizeof failedWhy];
  snprintf(why, sizeof why, "%s", P.failed ? failSaid : "");
  int broke = had_played() && P.st.filename[0] && P.st.size > 0;
  if (broke)
    brokeSt = P.st;
  else
    brokeSt.picked = 0;
  fromMemory = 0;
  fprintf(stderr, "[player] trying the next stream\n");
  P.autoNextAt = 0;
  if (autoPick)
    autoTries++; /* (OK during the wait counts as the try the wait was for) */
  snprintf(failedWhy, sizeof failedWhy, "%s", why);
  if (autoPick && P.st.savedAt > 0 && !P.st.p2p && !strncmp(P.st.url, "http", 4) && fresh_ask(&P.st, P.vid, ASK_FAILED))
    return;
  choose_best_again(broke ? same_file : NULL);
}
/* Next source: the film plays on while the next one is found, then that one plays from the same place (a debrid
   notice clip from the library's place); one that fails before its picture runs leads on to the next by itself */
static void on_next_source(const Stream *s, const BestRate *r, void *ud) {
  if (!P.open || P.closing || (unsigned)(uintptr_t)ud != bestSess || nsrcSess != bestSess)
    return;
  bestTok = 0;
  if (!s) {
    snprintf(nsrcNone, sizeof nsrcNone, "%s", P.vid);
    toast(T("No other source"), 3000, NULL);
    if (P.bIdx < P.nbtn && !strcmp(P.btns[P.bIdx].id, "nsrc"))
      P.bIdx = 0; /* (the focus to Play, not to the button that took its place) */
    build_btns();
    return;
  }
  char lb[300];
  const char *sum = r && r->sum[0] ? r->sum : "";
  if (!sum[0] || strstr(sum, s->addon))
    snprintf(lb, sizeof lb, "%s", sum[0] ? sum : s->addon);
  else
    snprintf(lb, sizeof lb, "%s  \xc2\xb7  %s", s->addon, sum);
  fprintf(stderr, "[player] next source: %s\n", lb);
  toast(lb, 4000, NULL);
  Stream c = *s;
  autoPick = 1;
  fromMemory = 0;
  autoTries = autoFromStart = 0;
  play_stream(&c, P.vid, place_now());
}
static void next_source(void) {
  if (!next_source_ok() || (bestTok && nsrcSess == bestSess))
    return; /* (pressed again while it looks: once is enough) */
  fprintf(stderr, "[player] next source: passing over %s\n", P.sname);
  best_pass(P.vid, &P.st);
  toast(T("Finding the next source\xe2\x80\xa6"), 30000, NULL);
  if (bestTok)
    best_choose_cancel(bestTok);
  nsrcSess = ++bestSess;
  bestTok =
      best_choose(P.type, P.vid, best_runtime(P.meta), on_best_status, on_next_source, (void *)(uintptr_t)bestSess);
}
static void choose_prepared(const char *vid, int fromStart) {
  autoPick = 1;
  fromMemory = 0;
  autoTries = 0;
  autoFromStart = fromStart;
  prepare(vid, 0, 0);
  if (!live_channel()) /* (a channel just comes on) */
    set_status(T("Choosing the best stream"));
  bestSess++;
  bestTok = best_choose_ex(P.type, P.vid, best_runtime(P.meta), on_best_status, on_best_done,
                           (void *)(uintptr_t)bestSess, NULL, kids_active());
}
void player_choose_best(const char *type, const char *id, const char *vid) {
  if (!kids_playable(type, id, vid))
    return;
  Stream r;
  if (sb_live_play(type, id, vid))
    best_pass_clear(); /* a channel picked again is tried again, with Channel + / - too: it often has one source */
  else if (!strcmp(id, vid) && !kids_active() && sb_resume_stream(id, vid, &r) && r.picked && !best_skipped(&r)) {
    app_play_auto(&r, type, id, vid, 0); /* a film's source picked by hand: that one again, however little of it was
                                            watched */
    return;
  }
  open_title(type, id, 0);
  choose_prepared(vid, 0);
}
/* Kids mode's way in: the title as the service that rated it names it (kids_playable has the rest) */
void player_choose_restricted(const char *type, const char *id, const char *vid, const char *title) {
  snprintf(kidsTitle, sizeof kidsTitle, "%s", title ? title : "");
  player_choose_best(type, id, vid);
}
static int compare_episode_ids(const void *a, const void *b) {
  return strcmp(a, b);
}
void player_shuffle_episodes(const char *type, const char *id, const cJSON *videos) {
  if (kids_active())
    return;
  int capacity = cJSON_GetArraySize(videos);
  if (capacity < 2)
    return;
  char (*ids)[80] = calloc((size_t)capacity, sizeof *ids);
  if (!ids)
    return;
  int n = 0;
  const cJSON *episode;
  cJSON_ArrayForEach(episode, videos) {
    const char *vid = js_str(episode, "id", "");
    /* Only explicit season zero is a special here. Some add-ons omit seasons for every playable episode. */
    if (*vid && strlen(vid) < sizeof *ids && !sb_video_special(episode) && !sb_video_unreleased(episode))
      snprintf(ids[n++], sizeof *ids, "%s", vid);
  }
  qsort(ids, (size_t)n, sizeof *ids, compare_episode_ids);
  int unique = 0;
  for (int i = 0; i < n; i++) {
    if (unique && !strcmp(ids[unique - 1], ids[i]))
      continue;
    if (unique != i)
      memcpy(ids[unique], ids[i], sizeof *ids);
    unique++;
  }
  if (unique < 2) {
    free(ids);
    toast(T("Not enough released episodes to shuffle"), 2500, NULL);
    return;
  }
  for (int i = unique - 1; i > 0; i--) {
    unsigned r = (unsigned)rand();
    plat_random(&r, sizeof r);
    unsigned j = r % (unsigned)(i + 1);
    char temp[80];
    memcpy(temp, ids[i], sizeof temp);
    memcpy(ids[i], ids[j], sizeof temp);
    memcpy(ids[j], temp, sizeof temp);
  }
  open_title(type, id, 0);
  shuffleIds = ids;
  shuffleCount = unique;
  choose_prepared(shuffleIds[0], 1);
}
void player_play(const Stream *s, const char *type, const char *id, const char *vid, int fromStart) {
  if (kids_active() || !iptv_allowed(id) || !iptv_allowed(vid))
    return;
  autoPick = app_play_auto_pick; /* Resume's remembered stream; one picked from a list asks first */
  fromMemory = app_play_auto_pick == 1;
  autoTries = 0;
  autoFromStart = fromStart;
  open_title(type, id, 0);
  if (autoPick && !live_channel() && kids_playable(type, id, vid) && sb_stream_stale(s, (double)time(NULL) * 1000) &&
      fresh_ask(s, vid, ASK_OLD))
    return;
  if (autoPick && s->savedAt > 1)
    SB_DEBUG_LOG("[resume] the saved link is %.1f h old: used as it is\n",
                 ((double)time(NULL) * 1000 - s->savedAt) / 3600e3);
  play_stream(s, vid, fromStart ? -1 : 0);
}
int player_play_download(int key) {
  const Download *d = downloads_get(key);
  char file[512];
  if (kids_active() || !d || !downloads_path(key, file, sizeof file))
    return 0;
  autoPick = 0;
  open_title(d->type, d->id, 1);
  cJSON *l = lib_get(d->id);
  int known = !strcmp(js_str(js_obj(l, "state"), "video_id", ""), d->vid);
  double at = downloads_start(d, lib_place(d->id, d->vid), known ? lib_watched_at(l) : 0);
  prepare(d->vid, at > 0 ? at : -1, 0);
  P.downloadKey = key;
  if (afterStream) {
    P.streamOn = 1;
    P.previousEpisode = *afterStream;
  }
  P.season = d->season;
  P.episode = d->episode;
  P.logo[0] = P.bg[0] = P.poster[0] = 0;
  snprintf(P.name, sizeof P.name, "%s", d->title);
  snprintf(P.epTitle, sizeof P.epTitle, "%s", download_name(d));
  snprintf(P.url, sizeof P.url, "file://%s", file);
  fill_download();
  ask_meta(); /* (the poster for the library, the list of episodes for the watched mark; without them it goes on) */
  start_video();
  return 1;
}
#if SB_HAS_FILES
/* My files: the one that plays, kept to load it again at a place */
static LfOpen *fileNow;
static void file_start(double at) {
  const char *urls[LF_SUBS], *langs[LF_SUBS];
  for (int i = 0; i < fileNow->nsubs; i++) {
    urls[i] = fileNow->sub[i];
    langs[i] = fileNow->lang[i];
  }
  char id[64];
  snprintf(id, sizeof id, "file:%s", fileNow->key);
  prepare(id, at, 0);
  player_next_subs(urls, langs, fileNow->nsubs);
  snprintf(P.fileKey, sizeof P.fileKey, "%s", fileNow->key);
  snprintf(P.name, sizeof P.name, "%s", fileNow->name);
  snprintf(P.sname, sizeof P.sname, "%s", fileNow->name); /* (what it is, as an addon's label: 2160p, DV, TrueHD) */
  snprintf(P.url, sizeof P.url, "%s", fileNow->url);
  start_video();
}
int player_play_file(LfOpen *o) {
  if (kids_active() || !o || !o->ok) {
    free(o);
    return 0;
  }
  free(fileNow);
  fileNow = o;
  autoPick = 0;
  char id[64];
  snprintf(id, sizeof id, "file:%s", o->key);
  open_title("file", id, 1);
  file_start(0);
  return 1;
}
#endif
/* ---- cast (core/castlink.c): a phone plays a stream here and drives it ---- */
void player_next_subs(const char *const *urls, const char *const *langs, int n) {
  memset(castSubs, 0, sizeof castSubs);
  if (n > 16)
    n = 16;
  for (int i = 0; i < n; i++) {
    SubEntry *e = &castSubs[i];
    snprintf(e->url, sizeof e->url, "%s", urls[i]);
    snprintf(e->lang, sizeof e->lang, "%s", langs[i] && *langs[i] ? langs[i] : "und");
    snprintf(e->name, sizeof e->name, "%s", e->lang);
    e->n = i + 1;
    e->from = SUB_STREAM;
  }
  castSubsN = n;
}
void player_next_art(const char *name, const char *poster, const char *bg, const char *logo) {
  snprintf(artName, sizeof artName, "%s", name ? name : "");
  snprintf(artPoster, sizeof artPoster, "%s", poster ? poster : "");
  snprintf(artBg, sizeof artBg, "%s", bg ? bg : "");
  snprintf(artLogo, sizeof artLogo, "%s", logo ? logo : "");
}
void player_play_at(const Stream *s, const char *type, const char *id, const char *vid, double pos) {
  if (kids_active() || !iptv_allowed(id) || !iptv_allowed(vid))
    return;
  autoPick = autoFromStart = fromMemory = 0; /* (a phone casting picked it) */
  open_title(type, id, 0);
  castOpen = 1;
  play_stream(s, vid, pos > 0 ? pos : 0);
}
/* the episode before the one that plays: the same season's one before, else the last of the season before (never the
   specials of season 0); in a list with no seasons, the one numbered before it, else the one listed before it. 0 when
   there is none: the first episode, a film, a trailer, a shuffle */
static int prev_episode(char *out, size_t cap) {
  out[0] = 0;
  if (!P.open || P.closing || P.isTrailer || P.downloadKey || !P.videos || shuffleIds)
    return 0;
  const cJSON *v, *cur = NULL, *before = NULL, *last = NULL, *best = NULL;
  cJSON_ArrayForEach(v, P.videos) {
    if (!cur && !strcmp(js_str(v, "id", ""), P.vid)) {
      cur = v;
      before = last;
    }
    last = v;
  }
  if (!cur)
    return 0;
  int s = (int)js_num(cur, "season", -1), e = (int)sb_video_number(cur, -1);
  if (e >= 0)
    cJSON_ArrayForEach(v, P.videos) {
      if ((int)js_num(v, "season", -1) == s && (int)sb_video_number(v, -1) == e - 1) {
        best = v;
        break;
      }
    }
  if (!best && s > 1)
    cJSON_ArrayForEach(v, P.videos) {
      if ((int)js_num(v, "season", -1) == s - 1 && (!best || sb_video_number(v, -1) > sb_video_number(best, -1)))
        best = v;
    }
  if (!best && s < 0)
    best = before;
  if (best)
    snprintf(out, cap, "%s", js_str(best, "id", ""));
  return out[0] != 0 && strcmp(out, P.vid);
}
int player_episode_steps(void) {
  char vid[80];
  if (!P.open || P.closing || P.isTrailer)
    return 0;
  if (live_channel())
    return P.zap ? 3 : 0; /* (the channels beside it) */
  return (P.next.has ? 1 : 0) | (prev_episode(vid, sizeof vid) ? 2 : 0);
}
int player_now(PlayerNow *out) {
  memset(out, 0, sizeof *out);
  out->season = -1;
  if (!P.open || P.closing)
    return 0;
  snprintf(out->id, sizeof out->id, "%s", P.id);
  snprintf(out->name, sizeof out->name, "%s", P.name);
  snprintf(out->poster, sizeof out->poster, "%s", P.poster);
  out->trailer = P.isTrailer;
  out->channel = live_channel();
  if (P.episode > 0 && !P.isTrailer && !out->channel) {
    out->season = P.season;
    out->episode = P.episode;
    snprintf(out->epTitle, sizeof out->epTitle, "%s", P.epTitle);
  }
  return 1;
}
/* the system's Next and Previous (a keyboard's media keys, Windows' media controls, a Mac's): the next episode as the
   card's "Next episode" plays it, or the one before, its source chosen the same way */
static void episode_step(int dir) {
  char vid[80];
  if (live_channel()) {
    if (P.open && !P.closing)
      channel_go(dir);
    return;
  }
  if (dir > 0) {
    if (P.open && !P.closing && !P.isTrailer && P.next.has && !P.live && !P.failed) {
      /* a second press while the next one loads: it would be marked as watched and jumped over, unseen. The remote's
         own key waits for the picture too */
      fprintf(stderr, "[player] next episode (media key): one is loading\n");
      return;
    }
    if (P.open && !P.closing && !P.isTrailer && P.next.has) {
      fprintf(stderr, "[player] next episode (media key)\n");
      next_auto();
    }
    return;
  }
  if (!prev_episode(vid, sizeof vid))
    return;
  fprintf(stderr, "[player] previous episode (media key): %s\n", vid);
  save_progress(1);
  Stream previous = P.st;
  prepare(vid, 0, 0);
  P.previousEpisode = previous;
  autoPick = 1;
  fromMemory = 0;
  autoTries = autoFromStart = 0;
  set_status(T("Finding the closest source\xe2\x80\xa6"));
  bestSess++;
  bestTok = best_choose_ex(P.type, P.vid, best_runtime(P.meta), on_best_status, next_best_done,
                           (void *)(uintptr_t)bestSess, next_release, kids_active());
}
void player_cast(int cmd, double pos) {
  if (!P.open || P.closing)
    return;
  stillIn = now_();
  if (cmd == 5 || cmd == 6) {
    episode_step(cmd == 5 ? 1 : -1);
    return;
  }
  if (cmd == 1) {
    int was = paused() && !(P.rbHeld > 0);
    rebuf_end(0);
    video_pause(); /* (as the Pause key) */
    if (!was)
      save_progress(1);
  } else if (cmd == 2 && P.rbHeld > 0)
    rebuf_skip();
  else if (cmd == 2 && paused())
    video_play();
  else if (cmd == 3 && P.live && live_tv()) {
    if (dur() > 0) {
      P.seekT = dur_from() + fmin(fmax(pos, 0), dur());
      commit_seek();
    }
  } else if (cmd == 3 && P.live) {
    if (partyapp_user_seek(pos < 0 ? 0 : pos))
      player_party_seek(pos);
  } else if (cmd == 4)
    close_player(0, 0);
}
void player_party_seek(double sec) {
  if (!P.open || P.closing || !P.live)
    return;
  cancel_seek(); /* (one still queued would undo this) */
  resume_drop();
  video_seek(sec < 0 ? 0 : sec);
}
/* the subtitles and audio as the trays list them, for a phone: ids it hands back as they are ("off", "emb:<track>",
   "ext1:<n>" the stream's and OpenSubtitles', "ext2:<n>" the addons', audio "<track>" or "file:<ordinal>") */
char *player_cast_tracks(void) {
  if (!P.open || P.closing)
    return NULL;
  cJSON *j = cJSON_CreateObject(), *sl = cJSON_AddArrayToObject(j, "subs"), *al = cJSON_AddArrayToObject(j, "audio");
  char id[48], lb[200];
  cJSON_AddStringToObject(j, "t", "tracks");
  for (int i = 0; i < P.nEmb; i++) {
    cJSON *o = cJSON_CreateObject();
    snprintf(id, sizeof id, "emb:%d", P.emb[i].idx);
    emb_label(i, lb, sizeof lb);
    cJSON_AddStringToObject(o, "id", id);
    cJSON_AddStringToObject(o, "label", lb);
    cJSON_AddStringToObject(o, "lang", P.emb[i].lang);
    cJSON_AddStringToObject(o, "from", T("Embedded"));
    cJSON_AddItemToArray(sl, o);
  }
  char cur[48] = "off";
  if (!strncmp(P.curSub, "emb:", 4))
    snprintf(cur, sizeof cur, "%s", P.curSub);
  for (int li = 1; li <= 2; li++) {
    const SubEntry *l = li == 1 ? P.ext : P.adx;
    int n = li == 1 ? P.nExt : P.nAdx;
    for (int i = 0; i < n; i++) {
      const SubEntry *e = &l[i];
      cJSON *o = cJSON_CreateObject();
      snprintf(id, sizeof id, "ext%d:%d", li, i);
      const char *ln = lang_name(e->lang);
      if (*ln)
        snprintf(lb, sizeof lb, "%s%s%s", ln, e->label[0] ? " · " : "", e->label);
      else
        snprintf(lb, sizeof lb, "%s", T(e->name));
      cJSON_AddStringToObject(o, "id", id);
      cJSON_AddStringToObject(o, "label", lb);
      cJSON_AddStringToObject(o, "lang", e->lang);
      cJSON_AddStringToObject(o, "from", e->addon[0] ? e->addon : "OpenSubtitles");
      cJSON_AddItemToArray(sl, o);
      if (P.pick.list == li && !strncmp(P.curSub, "ext:", 4) && !strcmp(P.curSub + 4, e->url))
        snprintf(cur, sizeof cur, "%s", id);
    }
  }
  cJSON_AddStringToObject(j, "sub", cur);
  AudioTracks a;
  audio_read(&a);
  int n = a.nFile ? a.nFile : a.nNative;
  for (int i = 0; i < n; i++) {
    char detail[160];
    int key = audio_row(&a, i, lb, sizeof lb, detail, sizeof detail);
    audio_id(key, id, sizeof id);
    if (detail[0]) {
      size_t len = strlen(lb);
      snprintf(lb + len, sizeof lb - len, " · %s", detail);
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", id);
    cJSON_AddStringToObject(o, "label", lb);
    cJSON_AddStringToObject(o, "lang", a.nFile ? a.file[i].lang : a.native[i].lang);
    cJSON_AddItemToArray(al, o);
  }
  audio_id(audio_selected_id(&a), id, sizeof id);
  cJSON_AddStringToObject(j, "aud", id);
  cJSON_AddNumberToObject(j, "delay", (int)lround(P.subDelay * 1000));
  char *s = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  return s;
}
/* a phone's pick, as the trays make it: kind "sub" (id or "off"), "audio" (id), "subdelay" (ms, absolute) */
void player_cast_track(const char *kind, const char *id, int ms) {
  if (!P.open || P.closing)
    return;
  if (!strcmp(kind, "subdelay")) {
    double v = ms / 1000.0;
    if (v > 120)
      v = 120;
    if (v < -120)
      v = -120;
    P.subDelay = fabs(v) < 1e-6 ? 0 : v;
    P.dlyAt = now_();
    refresh_tray(4);
    return;
  }
  if (!strcmp(kind, "sub")) {
    if (!strcmp(id, "off"))
      subs_off();
    else if (!strncmp(id, "emb:", 4))
      choose_emb_sub(atoi(id + 4));
    else if (!strncmp(id, "ext1:", 5) || !strncmp(id, "ext2:", 5)) {
      int li = id[3] - '0', k = atoi(id + 5);
      const SubEntry *l = li == 1 ? P.ext : P.adx;
      int n = li == 1 ? P.nExt : P.nAdx;
      if (k >= 0 && k < n)
        set_ext_sub(li, &l[k], 0);
    }
    refresh_tray(4);
    return;
  }
  if (!strcmp(kind, "audio")) {
    if (!strncmp(id, "file:", 5) || !strncmp(id, "conv:", 5))
      audio_file_select(atoi(id + 5));
    else
      audio_select(atoi(id));
    refresh_tray(3);
  }
}
int player_cast_state(double *pos, double *du, char *title, int cap) {
  *pos = *du = 0;
  if (title && cap)
    title[0] = 0;
  if (!P.open || P.closing)
    return 0;
  if (title && cap)
    utf8_fit(title, (size_t)cap, P.name);
  if (P.failed)
    return 5;
  VidState vs = video_state();
  if (!P.live)
    return vs == VID_ERROR ? 5 : 1;
  *pos = fmax(video_time() - dur_from(), 0);
  *du = dur();
  return vs == VID_ENDED                            ? 4
         : vs == VID_ERROR                          ? 5
         : P.rbHeld > 0                             ? 1
         : paused()                                 ? 3
         : vs == VID_LOADING || vs == VID_BUFFERING ? 1
                                                    : 2;
}
void player_media_info(char *sub, int subCap, char *poster, int posterCap) {
  sub[0] = poster[0] = 0;
  if (!P.open || P.closing || P.isTrailer)
    return;
  if (P.episode > 0 && P.season >= 0)
    snprintf(sub, (size_t)subCap, "%s%s%s", Tep(P.season, P.episode, ":"), P.epTitle[0] ? " · " : "", P.epTitle);
  else if (P.episode > 0)
    snprintf(sub, (size_t)subCap, "%s%s%s", Tep(-1, P.episode, ""), P.epTitle[0] ? " · " : "", P.epTitle);
  else if (live_tv())
    snprintf(sub, (size_t)subCap, "%s", P.on.title);
  utf8_end(sub); /* (the system's controls take whole text only: cut inside a letter it was not shown at all) */
  snprintf(poster, (size_t)posterCap, "%s", P.poster);
}
int player_party_describe(PartyMedia *m) {
  memset(m, 0, sizeof *m);
  if (!P.open || P.closing || P.failed || P.isTrailer || P.liveCh || !P.id[0] ||
      (strcmp(P.type, "movie") && strcmp(P.type, "series")))
    return 0;
  snprintf(m->type, sizeof m->type, "%s", P.type);
  snprintf(m->metaType, sizeof m->metaType, "%s", P.type);
  snprintf(m->metaId, sizeof m->metaId, "%s", P.id);
  snprintf(m->videoId, sizeof m->videoId, "%s", P.vid);
  snprintf(m->title, sizeof m->title, "%s", P.name);
  snprintf(m->episodeTitle, sizeof m->episodeTitle, "%s", P.epTitle);
  m->season = P.episode > 0 ? P.season : -1;
  m->episode = P.episode > 0 ? P.episode : -1;
  return 1;
}
void player_party_local(PartyLocal *l) {
  memset(l, 0, sizeof *l);
  PartyMedia m;
  if (!player_party_describe(&m))
    return;
  l->open = 1;
  party_media_key(&m, l->key);
  double pos, duration;
  int state = player_cast_state(&pos, &duration, NULL, 0);
  l->rendered = l->hasPos = P.live;
  l->posMs = pos * 1000;
  l->durMs = duration * 1000;
  l->playing = !paused() && state != 4;
  l->loading = state == 1;
  l->ended = state == 4;
  l->error = state == 5;
  l->seeking = video_settling();
  l->speed = player_cast_rate();
}
int player_party_open(const PartyMedia *m) {
  /* Resolve through this viewer's addons. Never play a URL from a room. */
  if (kids_restricted())
    return 0; /* (Kids mode plays only titles its own browser rated) */
  char vid[80];
  if (!party_video_id(m, vid, sizeof vid))
    return 0;
  PartyMedia now;
  char have[PARTY_KEY], want[PARTY_KEY];
  if (player_party_describe(&now)) { /* autoplay may have moved to the same episode first: it is not opened twice */
    party_media_key(&now, have);
    party_media_key(m, want);
    if (!strcmp(have, want))
      return 1;
  }
  open_title(m->metaType, m->metaId, 0);
  choose_prepared(vid, 1);
  return 1;
}
int player_window_title(char *out, int cap) {
  out[0] = 0;
  if (!P.open || P.closing || !P.name[0])
    return 0;
  if (P.episode > 0 && !P.isTrailer) {
    if (P.season >= 0)
      snprintf(out, (size_t)cap, "%s · %s", P.name, Tep(P.season, P.episode, ":"));
    else
      snprintf(out, (size_t)cap, "%s · %s", P.name, Tep(-1, P.episode, ""));
  } else
    snprintf(out, (size_t)cap, "%s", P.name);
  return 1;
}
static void finish_close(void) {
  shuffle_clear();
  sync_stop(0);
  gfx_target_free(&handSnap);
  gfx_layer_free(&subLayer);
  mo_set(&handA, 0);
  video_unload();
  asssubs_close();
  if (mkv) {
    mkv_close(mkv);
    mkv = NULL;
  }
#if defined(__ANDROID__)
  if (!X.on) /* (another app plays the stream: the engine keeps it until that app is done, ext_tick) */
#endif
  {
    p2p_player_closed();
    hproxy_player_closed();
  }
  usenet_player_closed();
  p2pTok++;
  metaTok++;
  P.open = 0;
  P.closing = 0;
  if (P.meta)
    cJSON_Delete(P.meta);
  P.meta = NULL;
  subs_free(P.cues, P.ncues);
  free(P.ext);
  free(P.adx);
  srcs_free();
  cols_clear();
  memset(&P, 0, sizeof P);
  sub_reset();
  app_refresh_boards();
  if (SCR == SCR_DETAIL)
    detail_refresh_watched(); /* (#368: the title page behind keeps its checkmarks of before the film) */
}
static int closeNext, closeSim, closeArt;
static double closeAt,
    closeT0; /* closeArt: closed on the loading screen (its line and words fade as the logo flies back) */
static void close_player(int goNext, int goSim) {
  if (!P.open || P.closing)
    return;
  wetrakr_player_stop(wetrakr_progress());
  best_drop();
  partyapp_stop();
  P.closing = 1;
  seek_preview_clear();
  seek_preview_end();
  if (form_touch()) {
    player_touch_cancel();
    ph_gest_restore();
  }
  P.rateI = 0;
  video_set_rate(1); /* (always, on both sides) */
  closeArt = !P.live && P.artA.v > 0.999f;
  closeT0 = now_();
  sx_begin_quick(0); /* the player's logo moves back to the page */
  closeNext = goNext;
  if (!goNext && sleepT.mode == SLEEP_EPISODE)
    sleepT.mode = SLEEP_OFF; /* (it was about this film, not one opened later) */
  closeSim = goSim;
  P.ssOn = 0;
  P.sk.tok = 0;
  tlogCheckAt = 0;
  if (!P.ended && short_clip()) {
    sb_forget_stream(P.id, P.vid);
    streams_invalidate_cache();
  }
  save_progress(1);
  video_pause();
  /* the title's own picture fades back over the paused frame, the video goes, then the cover fades onto the app */
  closeAt =
      now_() + (closeArt ? 0.01 : 0.26); /* the cover fades back over the paused frame (see css()); from the loading
                                            screen the art fades at once, under the logo on its way back */
}
static void close_step(void) {
  if (!P.closing || now_() < closeAt)
    return;
  if (closeAt > 0) {
    closeAt = 0;
    video_unload();
    hproxy_cache_playback_end();
    hls_conv_stop();
    P.live = 0;
    P.exitFade = 1;
    if (closeNext && closeVid[0]) {
      DetailParams p;
      memset(&p, 0, sizeof p);
      p.it = lib_item();
      snprintf(p.it.videoId, sizeof p.it.videoId, "%s", closeVid);
      p.openStreams = 1;
      p.reopenStreams = 1;
      closeVid[0] = 0;
      app_go(SCR_DETAIL, &p, 0);
    } else if (closeSim) {
      DetailParams p;
      memset(&p, 0, sizeof p);
      p.it = lib_item();
      app_go(SCR_SIM, &p, 0);
    } else {
      accent_scope(SCR == SCR_DETAIL ? P.id : NULL, P.poster, P.logo);
      if (!P.isTrailer)
        streams_played(P.vid);
    }
  }
  if (P.exitFade && P.in.v <= 0.001f && !P.in.on)
    finish_close();
}

/* ---- per frame ---- */
/* the info chips, grouped as the page groups them: [resolution] [HDR · audio format] [size] | [audio language +
   channels] [subtitles]. Kept per place: only a new chip comes in, each 0.05 s after the one before it (the subtitles'
   last); a chip whose words change (another subtitle, another audio track) crossfades them in place, its width gliding
 */
static float chip_delay(int i) {
  return i >= 1 ? 0.05f * (i < 6 ? i : 6) : 0;
}
static void chips_in(void) {
  double n = now_();
  for (int i = 0; i < P.nchip; i++) {
    P.chip[i].at = n;
    P.chip[i].delay = chip_delay(i);
    P.chip[i].xAt = 0;
  }
}
static void info_update(void) {
  if (P.isTrailer) {
    P.nchip = 0;
    return;
  }
  char key[256];
  snprintf(key, sizeof key, "%s|%d|%d%s|%s|%s|%d", P.res ? P.res : "", P.curAud, P.pick.list, P.pick.addon, P.curSub,
           P.sizeTxt, P.nEmb);
  if (!strcmp(key, P.infoKey))
    return;
  int first = !P.infoKey[0];
  snprintf(P.infoKey, sizeof P.infoKey, "%s", key);
  char hdr[32], au[48];
  hdr_of(P.sname, hdr, sizeof hdr);
  audio_of(P.sname, au, sizeof au);
  char codec[48];
  snprintf(codec, sizeof codec, "%s", au);
  char *sp = strrchr(codec, ' '), chs[8] = "";
  if (sp && sp[1] >= '0' && sp[1] <= '9' && sp[2] == '.') {
    snprintf(chs, sizeof chs, "%s", sp + 1);
    *sp = 0;
  }
  char fmt[96];
  snprintf(fmt, sizeof fmt, "%s%s%s%s", !strncmp(hdr, "DV", 2) ? "Dolby Vision" : hdr,
           !strncmp(hdr, "DV", 2) ? hdr + 2 : "", hdr[0] && codec[0] ? " · " : "",
           codec); /* the page's "  ·  " collapses to one space each side */
  char aud[96] = "";
  {
    AudioTracks tracks;
    audio_read(&tracks);
    int id = audio_selected_id(&tracks);
    if (id >= FILE_AUDIO_ID && id - FILE_AUDIO_ID < tracks.nFile) {
      const MkvAudio *track = &tracks.file[id - FILE_AUDIO_ID];
      snprintf(aud, sizeof aud, "%s", tag_lang(track->lang));
    } else if (!tracks.nFile) {
      for (int i = 0; i < tracks.nNative; i++)
        if (tracks.native[i].idx == id) {
          const char *ln = lang_name(tracks.native[i].lang);
          snprintf(aud, sizeof aud, "%s", *ln ? ln : tracks.native[i].name);
        }
    }
  }
  if (chs[0]) {
    size_t l = strlen(aud);
    snprintf(aud + l, sizeof aud - l, "%s%s", l ? " " : "", chs);
  }
  char sub[140] = "";
  if (!strncmp(P.curSub, "emb:", 4)) {
    int nn = atoi(P.curSub + 4);
    for (int i = 0; i < P.nEmb; i++)
      if (P.emb[i].idx == nn) {
        char lb[120];
        emb_label(i, lb, sizeof lb);
        snprintf(sub, sizeof sub, "%s · %s", lb, T("In the file"));
      }
  } else if (!strncmp(P.curSub, "ext:", 4)) {
    int i = sub_row(1, P.ext, P.nExt);
    if (i >= 0) {
      const char *ln = lang_name(P.ext[i].lang);
      snprintf(sub, sizeof sub, "%s · %s", *ln ? ln : T(P.ext[i].name), T("External"));
    }
    if ((i = sub_row(2, P.adx, P.nAdx)) >= 0) {
      const char *ln = lang_name(P.adx[i].lang);
      snprintf(sub, sizeof sub, "%s · %s", *ln ? ln : T(P.adx[i].name), P.adx[i].addon);
    }
  }
  struct {
    const char *t, *icon;
    int bold, sep;
  } nw[8];
  int n = 0;
  if (P.res && *P.res) {
    nw[n].t = P.res;
    nw[n].icon = NULL;
    nw[n].bold = 1;
    nw[n++].sep = 0;
  }
  if (fmt[0]) {
    nw[n].t = fmt;
    nw[n].icon = NULL;
    nw[n].bold = 0;
    nw[n++].sep = 0;
  }
  if (P.sizeTxt[0]) {
    nw[n].t = P.sizeTxt;
    nw[n].icon = NULL;
    nw[n].bold = 0;
    nw[n++].sep = 0;
  }
  if (n && (aud[0] || sub[0])) {
    nw[n].t = "|";
    nw[n].icon = NULL;
    nw[n].bold = 0;
    nw[n++].sep = 1;
  }
  if (aud[0]) {
    nw[n].t = aud;
    nw[n].icon = "p_spk";
    nw[n].bold = 0;
    nw[n++].sep = 0;
  }
  if (sub[0]) {
    nw[n].t = sub;
    nw[n].icon = "p_cc";
    nw[n].bold = 0;
    nw[n++].sep = 0;
  }
  double now = now_();
  for (int i = 0; i < n; i++) {
    int kept =
        i < P.nchip && P.chip[i].sep == nw[i].sep && P.chip[i].icon == nw[i].icon && !strcmp(P.chip[i].t, nw[i].t);
    int same = i < P.nchip && P.chip[i].sep == nw[i].sep && P.chip[i].icon == nw[i].icon && !nw[i].sep &&
               P.chip[i].at &&
               now - P.chip[i].at > P.chip[i].delay + .42; /* there and settled: only its words change */
    if (!kept && same) {
      int b = P.chip[i].bold;
      snprintf(P.chip[i].old, sizeof P.chip[i].old, "%s", P.chip[i].t);
      P.chip[i].oldW = text_width(P.chip[i].old, 24, b ? 800 : 600, b ? 0.5f : 0);
      P.chip[i].xAt = now;
      snprintf(P.chip[i].t, sizeof P.chip[i].t, "%s", nw[i].t);
    } else if (!kept) {
      snprintf(P.chip[i].t, sizeof P.chip[i].t, "%s", nw[i].t);
      P.chip[i].icon = nw[i].icon;
      P.chip[i].bold = nw[i].bold;
      P.chip[i].sep = nw[i].sep;
      P.chip[i].at = now;
      P.chip[i].delay = chip_delay(i);
      P.chip[i].xAt = 0;
    }
  }
  P.nchip = n;
  if (first)
    chips_in();
}
/* names and stories of the episodes in the app's language (TMDB), once they are known */
static void loc_apply(void) {
  if (P.locDone || P.isTrailer || P.downloadKey || strcmp(P.type, "series"))
    return;
  int st = tmdb_state(P.type, P.id, 0);
  if (st == TMDB_PENDING)
    return;
  P.locDone = 1;
  if (st != TMDB_READY)
    return;
  const TmdbLoc *L = tmdb_loc(P.type, P.id, 0);
  if (!L)
    return;
  const char *nm, *ov;
  if (P.season > 0 && P.episode > 0 && tmdb_episode(L, P.season, P.episode, &nm, &ov) && *nm)
    snprintf(P.epTitle, sizeof P.epTitle, "%s", nm);
  if (P.next.has) {
    long s = 0, e = 0;
    epid_read(P.next.vid, &s, &e);
    if (tmdb_episode(L, (int)s, (int)e, &nm, &ov)) {
      if (*nm)
        snprintf(P.next.title, sizeof P.next.title, "%s", nm);
      if (*ov)
        snprintf(P.next.ov, sizeof P.next.ov, "%s", ov);
    }
  }
}
/* a picture that stopped while the TV still says "playing": the time runs on between the TV's reports, so a frozen
   playhead shows as the time pulled back by each report (or, where it is not run on, as a time that does not move) */
static int stalled(VidState vs) {
  static double lastT = -1, backAt, sameSince;
  double t = video_time(), n = now_();
  if (vs != VID_PLAYING || P.seekT >= 0) {
    lastT = -1;
    backAt = 0;
    sameSince = 0;
    return 0;
  }
  if (lastT >= 0) {
    if (t < lastT - 0.25 && t > lastT - 5)
      backAt = n; /* (a bigger jump is a seek) */
    if (fabs(t - lastT) < 0.001) {
      if (!sameSince)
        sameSince = n;
    } else
      sameSince = 0;
  }
  lastT = t;
  return (backAt && n - backAt < 0.9) || (sameSince && n - sameSince > 0.5);
}
/* the viewer notice, asked as the picture comes (a trailer has none): IMDb's Parents Guide votes read as an age
   (any severe 16+, three severe 18+, moderate 13+, mild only 7+) and the reasons with how much; when the guide has
   nothing (or cannot be reached), the official rating's age alone (TMDB). Nothing usable within 5 s: no notice. */
static void pg_decide(void) {
  if (P.pg.at || !P.pg.asked || now_() - P.pg.askAt > 5)
    return; /* (shown once; never late) */
  if (P.pg.guideIn && P.pg.g.n) {
    int sev = 0, mod = 0;
    for (int i = 0; i < P.pg.g.n; i++) {
      sev += P.pg.g.lvl[i] == PG_SEVERE;
      mod += P.pg.g.lvl[i] == PG_MODERATE;
    }
    P.pg.age = sev >= 3 ? 18 : sev ? 16 : mod ? 13 : 7;
    P.pg.at = now_();
    return;
  }
  if (P.pg.guideIn && P.pg.certIn && P.pg.certAge >= 0) {
    P.pg.age = P.pg.certAge;
    P.pg.at = now_();
  } /* (the age alone, no reasons) */
}
static void on_pg(const ParGuide *g, void *ud) {
  if (!P.open || P.closing || (unsigned)(uintptr_t)ud != P.pg.sess)
    return;
  if (g)
    P.pg.g = *g;
  P.pg.guideIn = 1;
  fprintf(stderr, "[notice] guide: %d reasons\n", g ? g->n : -1);
  pg_decide();
}
static void on_age(const Rating *r, void *ud) {
  if (!P.open || P.closing || (unsigned)(uintptr_t)ud != P.pg.sess)
    return;
  P.pg.certAge = rating_age(r);
  P.pg.certIn = 1;
  fprintf(stderr, "[notice] rating \"%s\" -> age %d\n", r ? r->rating : "", P.pg.certAge);
  pg_decide();
}
static void pg_ask(void) {
  if (P.pg.asked || P.isTrailer || P.downloadKey || strncmp(P.id, "tt", 2))
    return;
  P.pg.asked = 1;
  P.pg.askAt = now_();
  parental_get(P.id, on_pg, (void *)(uintptr_t)P.pg.sess);
  if (kids_active()) /* (Kids mode's titles are TMDB's to rate: no IMDb ID goes to Wikidata) */
    rating_get_local(P.type, P.id, on_age, (void *)(uintptr_t)P.pg.sess);
  else
    rating_get(P.type, P.id, on_age, (void *)(uintptr_t)P.pg.sess);
}
/* the page's classes, as targets: each motion goes there with the duration, curve and delay the page gives that state
 */
static int preview_wanted(void);
static void css(void) {
  int tr = P.mode == 2 && P.tray.kind > 0, ss = P.ssOn, osd = P.osd && !ss, pz = P.pausedShown && !P.pausedIdle,
      skm = P.skm && !osd;
  if (osd && !tr) {
    mo_to(&P.ttlA, 1, .42f, C_OUT, 0);
    mo_to(&P.ttlX, 0, .42f, C_OUT, 0);
    mo_to(&P.ttlY, 0, .42f, C_OUT, 0);
  } else if (osd) {
    mo_to(&P.ttlA, 0, .42f, C_OUT, 0);
    mo_to(&P.ttlX, 0, .42f, C_OUT, 0);
    mo_to(&P.ttlY, 10, .42f, C_OUT, 0);
  } /* a tray takes its place: it sinks a little */
  else {
    mo_to(&P.ttlA, 0, .2f, C_EASE, 0);
    mo_to(&P.ttlX, -30, .2f, C_EASE, 0);
    mo_to(&P.ttlY, 0, .2f, C_EASE, 0);
  }
  if (osd) {
    mo_to(&P.barA, tr ? 0 : 1, .36f, C_EASE, .06f);
    mo_to(&P.barY, tr ? 10 : 0, .36f, C_OUT, .06f);
    mo_to(&P.btnA, 1, .36f, C_EASE, .12f);
    mo_to(&P.btnY, 0, .36f, C_OUT, .12f);
  } else {
    mo_to(&P.barA, skm ? 1 : 0, .2f, C_EASE, 0);
    mo_to(&P.barY, skm ? 0 : 18, .2f, C_EASE, 0);
    mo_to(&P.btnA, 0, .2f, C_EASE, 0);
    mo_to(&P.btnY, 24, .2f, C_EASE, 0);
  }
  if (ss)
    mo_to(&P.topR, 0, 1, C_EASE, 0);
  else {
    mo_to(&P.topR, osd ? 1 : 0, .3f, C_EASE, 0);
    mo_to(&P.topY, osd ? 0 : -12, .3f, C_EASE, 0);
  }
  if (ss) {
    mo_to(&P.dim, 0, 1, C_EASE, 0);
    mo_to(&P.dimT, 0, 1, C_EASE, 0);
  } else {
    mo_to(&P.dim, osd || pz ? 1 : skm ? .6f : 0, .3f, C_EASE, 0);
    mo_to(&P.dimT, osd || pz ? 1 : 0, .3f, C_EASE, 0);
  }
  if (form_touch()) {
    int up = osd && !tr && P.mode != 4 && !P.locked; /* a phone's controls: one fade, 0.2 s */
    mo_to(&P.phA, up ? 1 : 0, .2f, C_EASE, 0);
    mo_to(&P.phS, P.scrub ? 0 : 1, .12f, C_EASE, 0);
    mo_to(&P.phC, P.locked && now_() < P.chipUntil ? 1 : 0, .2f, C_EASE, 0);
    mo_to(&P.phM, P.menu && up ? 1 : 0, .15f, C_EASE, 0);
  }
  mo_to(&P.vig, pz ? 1 : 0, .9f, C_EASE, 0);
  mo_to(&P.pzA, pz ? 1 : 0, .3f, C_EASE, 0);
  if (!P.closing && !ss && (!P.live || P.artA.v > 0.02f)) {
    mo_set(&P.dim, 0);
    mo_set(&P.dimT, 0);
    mo_set(&P.vig, 0);
  } /* the title's art fades straight into the picture: the shades come after it */
  if (P.closing)
    mo_to(&P.artA, 1, .2f, C_EASE, 0);
  else if (ss)
    mo_to(&P.artA, 1, 1.4f, C_EASE, 0);
  else
    mo_to(&P.artA, P.live ? 0 : 1, .45f, C_EASE, 0);
  if (P.exitFade)
    mo_to(&P.in, 0, .35f, C_EASE, 0);
  else
    mo_to(&P.in, 1, .22f, C_EASE, 0);
  mo_to(&P.lnA, P.live && !P.closing ? 0 : 1, .16f, C_EASE,
        0); /* the line runs until the picture runs, then goes with the art */
  /* the spinner: loading, a seek on its way, or a picture that stopped moving; it comes after 0.3 s (a quick seek shows
     none) and goes as soon as the time moves again */
  VidState vs = video_state();
  int stopped = P.rbStill = stalled(vs);
  int wait = P.live &&
             (P.rbHeld > 0 || (!paused() && (vs == VID_BUFFERING || vs == VID_LOADING || video_settling() || stopped)));
  static int waited;
  if (wait && !waited && debug_logs_on()) {
    DcState s;
    if (dc_state(&s))
      fprintf(stderr,
              "[ahead] the player waits%s: %.0f s of film ready (%lld MB), in at %.0f Mb/s, the film has %.0f Mb/s\n",
              video_settling() ? " after a skip" : "", ahead_sec(), s.ahead >> 20, s.mbps,
              dur() > 0 ? s.total * 8 / 1e6 / dur() : 0);
  }
  waited = wait;
  if (wait)
    mo_to(&P.bufA, 1, .2f, C_EASE, .3f);
  else
    mo_to(&P.bufA, 0, .2f, C_EASE, 0);
  mo_to(&P.skA, P.skOn ? 1 : 0, .16f, C_EASE, 0);
  mo_to(&P.skS, P.skOn ? 1 : 0, .2f, C_SEEK, 0);
  mo_to(&P.knA, (P.mode == 1 && P.row == 1) || P.skOn ? 1 : 0, .15f, C_EASE, 0);

  mo_to(&P.prA, P.prompt.k ? 1 : 0, .3f, C_EASE, 0);
  mo_to(&P.prY, P.prompt.k ? 0 : 20, .3f, C_OUT, 0);
  mo_to(&P.prB, P.osd ? (form_touch() ? 200 : 440) : 104, .3f, C_EASE, 0);
  mo_to(&P.subB,
        tr      ? SB_H * 0.62f
        : P.osd ? fmaxf(form_touch() ? 230 : 420, sub_rest())
        : P.skm ? fmaxf(form_touch()       ? 200
                        : preview_wanted() ? 424
                                           : 276,
                        sub_rest())
                : sub_rest(),
        .3f, C_EASE, 0); /* (above the controls, never lower than where the viewer put them) */
  mo_to(&P.hvA, P.hvOn ? 1 : 0, .15f, C_EASE, 0);
  mo_to(&P.ccS, strcmp(P.curSub, "off") ? 0 : 1, .26f, C_OUT, 0);
  mo_to(&P.p2pA, P.isP2p && P.p2pLine[0] && osd ? 1 : 0, .3f, C_EASE, 0);
  {
    int on =
        P.pg.at > 0 && now_() - P.pg.at < 6.0; /* 6 s from when it comes, controls or not, then it fades; once only */
    mo_to(&P.pgA, on ? 1 : 0, on ? .5f : .55f, C_EASE, 0);
    mo_to(&P.pgY, on ? 0 : -14, on ? .6f : .55f, C_OUT, 0);
  }
  if (P.tray.kind > 0) {
    mo_to(&P.tray.open, 1, .38f, C_TRIN, 0);
    mo_to(&P.tray.openA, 1, .18f, C_EASE, 0);
  } else {
    mo_to(&P.tray.open, .12f, .26f, C_TROUT, 0);
    mo_to(&P.tray.openA, 0, .2f, C_EASE, .04f);
  }
}
static void foc_update(void) {
  int fi = P.bIdx;
  if (P.mode == 2 && P.tray.kind) {
    int ak = P.tray.kind < 0 ? -P.tray.kind : P.tray.kind;
    int b = btn_index(ak == 1 || ak == 5 ? "eps" : ak == 2 ? "src" : ak == 3 ? "aud" : ak == 6 ? "party" : "subs");
    if (b >= 0)
      fi = b;
  }
  if (fi >= P.nbtn)
    fi = P.nbtn - 1;
  if (fi < 0)
    return;
  /* the focused button opens into a pill with its name: the others slide aside, the pill and the name follow (0.32 s)
   */
  int show = P.live && ((P.mode == 1 && P.row == 0) || P.mode == 2);
  float lw = show && P.btns[fi].lb[0] ? P.btns[fi].lw : 0; /* (the Mac has no pill opening: lw is 0 there) */
  for (int k = 0; k < P.nbtn; k++) {
    float dx = 0;
    if (fi < P.nL && k < P.nL && k > fi)
      dx = lw;
    if (fi >= P.nL && k >= P.nL && k <= fi)
      dx = -lw;
    mo_to(&P.btns[k].dx, dx, .32f, C_OUT, 0);
  }
  float x = P.btns[fi].x0 + (fi >= P.nL ? -lw : 0), y = P.btns[fi].y, sz = P.btns[fi].w / 76;
  float fd = P.focSeen && fabsf(x - P.focX.to) > 260
                 ? .42f
                 : .32f; /* across the gap between the two groups: the same glide, a little longer (never a jump) */
  if (!P.focSeen) {
    mo_set(&P.focX, x);
    mo_set(&P.focY, y);
    mo_set(&P.focW, (76 + lw) * sz);
    mo_set(&P.focH, 76 * sz);
  } else {
    mo_to(&P.focX, x, fd, C_OUT, 0);
    mo_to(&P.focY, y, fd, C_OUT, 0);
    mo_to(&P.focW, (76 + lw) * sz, fd, C_OUT, 0);
    mo_to(&P.focH, 76 * sz, fd, C_OUT, 0);
  }
  P.focSeen = 1;
  mo_to(&P.focA, show ? 1 : 0, .18f, C_EASE, 0);
  if (strcmp(P.tip, P.btns[fi].lb)) {
    snprintf(P.tip, sizeof P.tip, "%s", P.btns[fi].lb);
    P.tipAt = now_();
  } /* a new name: its entrance again */
  mo_to(&P.tipA, lw > 0 || (MAC_UI && show && P.mode != 2 && P.btns[fi].lb[0]) ? 1 : 0, .14f, C_EASE, 0);
}
static void vol_tick(void);
static void vol_draw(void);
/* Why this play cannot show seek previews at all (NULL: it can). The words go to the log. */
static const char *preview_block(void) {
  if (P.isTrailer)
    return "trailer";
  if (P.liveCh || live_channel())
    return "live TV";
  if (P.isHls)
    return "HLS";
  if (P.isP2p)
    return "torrent (P2P)";
  if (P.dts.conv)
    return "converted audio";
  return NULL;
}
/* whether a seek in this film can have a picture above the bar */
static int preview_wanted(void) {
  return seek_preview_available() && !strcmp(store_get("seekPreview", "false"), "true") && !preview_block();
}
/* Leave both the displayed time and the actual seek target untouched. */
static double preview_time(void) {
  if (!seek_preview_available())
    return -1;
  if ((P.seekT < 0 && !P.hvOn) || !P.open || !P.started || P.closing || P.failed ||
      strcmp(store_get("seekPreview", "false"), "true"))
    return -1;
  const char *why = preview_block();
  if (!why && video_state() == VID_BUFFERING)
    why = "buffering";
  if (why) {
    seek_preview_note(why, "preview skipped: %s", why); /* (once per play for each reason) */
    return -1;
  }
  if (P.seekT >= 0)
    return P.seekT;
  if (P.hvOn && !form_touch())
    return P.hvP * dur();
  return -1;
}
/* With seek previews on, a remote's seek (1.2 s after the last press) waits for its picture: a TV can need 3 s for a
   4K one (#629). Not in a party, where others wait too, nor in the last seconds, which could end meanwhile, nor until
   the film, still playing, gets to where a short jump goes. */
static int preview_holds(void) {
#if SB_WINDOWED
  if (mini_on())
    return 0; /* (it shows no bar) */
#endif
  return !form_touch() && !partyapp_active() && P.barA.v > 0.001f && bar_shown() && preview_time() >= 0 &&
         dur() - video_time() > SP_WAIT_S + 2 && fabs(P.seekT - video_time()) > 3 &&
         seek_preview_wait(P.seekT, now_() - P.seekCommitAt);
}
/* When playback starts with the setting on: one line saying whether a preview can come, so a log shows it */
static void preview_announce(void) {
  if (P.pvNoted || !P.open || !P.started || P.closing)
    return;
  P.pvNoted = 1;
  if (strcmp(store_get("seekPreview", "false"), "true"))
    return;
  const char *why = seek_preview_available() ? preview_block() : "preview library not in the app";
  if (why)
    seek_preview_note("start", "preview off: %s", why);
  else
    seek_preview_note("start", "preview on (%d MB free)", plat_mem_free_mb());
}
/* Once the film has run for a while without a wait, its index is read for the previews: on a TV the first picture would
   otherwise come after the seek (1.2 s after the last press) */
#define PREVIEW_WARM_S 8
static void preview_warm(void) {
  if (P.pvWarm || !P.open || !P.started || P.closing || P.failed)
    return;
  if (video_state() != VID_PLAYING) {
    P.pvAt = 0;
    return;
  }
  if (P.pvAt <= 0)
    P.pvAt = now_();
  if (now_() - P.pvAt < PREVIEW_WARM_S)
    return;
  P.pvWarm = 1;
  if (seek_preview_available() && !strcmp(store_get("seekPreview", "false"), "true") && !preview_block())
    seek_preview_warm(P.url);
}
static void preview_draw(float x, float bottom, float width) {
  double t = preview_time();
  if (t < 0)
    return;
  unsigned tex = seek_preview(P.url, t);
  if (!tex)
    return;
  float w = fminf(width, fminf(SB_W - 24, (bottom - 12) * 16 / 9)), h = w * 9 / 16;
  if (w < 48)
    return;
  x = fmaxf(12, fminf(x - w / 2, SB_W - 12 - w));
  gfx_rrect(x - 2, bottom - h - 2, w + 4, h + 4, 10, RGBA(12, 12, 18, 230));
  gfx_image(tex, x, bottom - h, w, h, 8, WHITE_A(255), 0, 0, 1, 1);
}
#if SB_ROUTE_PICKER
static void route_picker_tick(void);
#endif
#if SB_PIP
/* the lines draw_subs would show now, as plain text; the ones placed or drawn by the file (signs, styled lines) with
 * them */
static void pip_sub_text(char *out, size_t cap) {
  size_t n = 0;
  double t = video_time() - P.subDelay;
  out[0] = 0;
  if (!strncmp(P.curSub, "emb:", 4)) {
    if (!SL.mkv || SL.tv || !mkv)
      return; /* (mpv draws the track itself, into the window's pictures too) */
    MkvLine ls[8];
    static char tb[4096];
    int k = mkv_lines_at(mkv, atoi(P.curSub + 4), t, ls, 8, tb, sizeof tb);
    for (int i = 0; i < k && n < cap; i++)
      n += (size_t)snprintf(out + n, cap - n, "%s%s", n ? "\n" : "", ls[i].t);
    return;
  }
  for (int i = 0; i < P.ncues && n < cap; i++)
    if (t >= P.cues[i].s && t <= P.cues[i].e)
      n += (size_t)snprintf(out + n, cap - n, "%s%s", n ? "\n" : "", P.cues[i].t);
}
void player_pip_tick(void) {
  int film = P.open && !P.closing && !P.failed && P.live && !P.isTrailer;
  video_pip_tick(film, !strcmp(store_get("pipAuto", "false"), "true"), film && (live_channel() || dur() <= 0));
  if (video_pip_failed())
    toast(T("Picture in Picture could not start"), 3500, NULL);
  if (!video_pip())
    return;
  if (app_away() && mkv) { /* (the file's subtitles are read along with the film; player_tick does not run then) */
    double t = video_time(), b = video_buffered_end();
    mkv_set_pos(mkv, t, film_buffered(t, b));
  }
  char tx[1024];
  pip_sub_text(tx, sizeof tx);
  video_pip_sub(tx);
}
#endif
#if SB_WINDOWED
static int vol_pct(void);
#endif
/* a film that falls silent at once wakes the one who sleeps: its sound goes down over the timer's last seconds. It is
   back when the film plays on, or when the timer is changed or switched off meanwhile */
static void sleep_fade_tick(int now) {
  enum { NONE, DOWN, PAUSING, PAUSED };
  static int st;
  static double at;
  int playing = P.open && P.live && !P.closing && !paused();
  double left = sleep_fading(&sleepT, now_());
  if (!P.open || (st == DOWN && !P.live)) { /* (every video starts at its own full level) */
    st = NONE;
    return;
  }
  if (now && st == DOWN) {
    st = PAUSING;
    at = now_();
  } else if (st == NONE && playing && left > 0) {
    st = DOWN;
    video_set_volume(0, (int)(left * 1000));
  } else if (st == PAUSING && paused())
    st = PAUSED;
  else if ((st == DOWN && left <= 0) || (st == PAUSED && playing) || (st == PAUSING && now_() - at > 3)) {
    st = NONE;
#if SB_WINDOWED
    video_set_volume(volMuted ? 0 : vol_pct(), 400);
#else
    video_set_volume(100, 400);
#endif
  }
}
static void sleep_timer_tick(void) {
  static int shown;
  int left = sleep_left(&sleepT, now_()), what = sleep_tick(&sleepT, now_());
  if (!P.open || P.closing || sleepT.mode)
    sleepMissed = 0;
  else if (sleepMissed && P.live && !paused()) {
    sleepMissed = 0;
    toast(T("The sleep timer has ended"), 5000, NULL); /* (the film goes on without one) */
  }
  if (what == SLEEP_NOW && P.open && !P.closing) {
    P.prompt.autoN = P.prompt.ask = 0; /* (no next episode by itself over a paused film) */
    P.endGoAt = 0;
    if (P.rbHeld > 0 || !paused()) {
      rebuf_end(0);
      video_pause();
      save_progress(1);
      toast(T("Paused by the sleep timer"), 6000, NULL);
    } else
      sleepMissed = 1;
    show_osd(0);
  } else if (what == SLEEP_WARN && P.open && P.live && !P.closing && (P.rbHeld > 0 || !paused()))
    toast(T("The sleep timer pauses in a minute"), 5000, NULL);
  sleep_fade_tick(what == SLEEP_NOW);
  if (P.open && left != shown) /* the button says how long is left */
    build_btns();
  shown = left;
}
void player_tick(float dt) {
#if SB_PIP
  player_pip_tick();
#endif
#if SB_ROUTE_PICKER
  route_picker_tick();
#endif
  preview_announce();
  preview_warm();
#if SB_WINDOWED
  mini_player_tick(dt);
#endif
  ext_tick();
  static unsigned lastParty;
  if (P.open && P.mode == 2 && P.tray.kind == 6) {
    unsigned serial = partyapp_serial();
    if (lastParty != serial)
      render_tray(0);
    lastParty = serial;
  }
  if (preview_time() < 0)
    seek_preview_clear();
  sleep_timer_tick();
  if (P.open && tizen_audio_source_failed()) {
    toast(T("Alternate audio failed. Original audio restored"), 3500, NULL);
    refresh_tray(3);
  }
  {
    static float lw, lh;
    static unsigned lg;
    if (P.open && (SB_W != lw || SB_H != lh || lg != i18n_gen())) {
      lw = SB_W;
      lh = SB_H;
      lg = i18n_gen();
      build_btns();
      if (form_touch())
        player_touch_cancel();
    }
  } /* the canvas or the Text size changed (a phone turning for the film): the buttons placed again */
  hand_tick(dt);
  subs_pump(); /* subtitle files and lists, fetched on their own threads */
  if (P.open)
    video_pump();
#if SB_MATCH_RATE
  tv_rate_follow((float)video_fps()); /* (closed too: the TV goes back to its own rate a moment after the film) */
#endif
  play_hold_tick();
  speed_tick();
#if SB_PIP_APP
  pip_tick();
#endif
  if (!P.open)
    return;
  conv_watch(); /* (a reload the pump just sent restarts the converted stream's wait for a picture) */
  sync_tick();
  css();
  if (P.failed && !P.closing && P.autoNextAt && now_() >= P.autoNextAt) {
    if (P.isTrailer) {
      P.autoNextAt = 0;
      detail_trailer_again(1);
    } else
      try_next(); /* an auto-picked stream that failed: the next one, nobody pressing OK */
    return;
  }
  vol_tick();
  Mo *mo[] = { &P.pgA,        &P.pgY,        &P.in,         &P.artA,      &P.ttlA,       &P.ttlX,      &P.ttlY,
               &P.barA,       &P.barY,       &P.btnA,       &P.btnY,      &P.topR,       &P.topY,      &P.dim,
               &P.dimT,       &P.vig,        &P.pzA,        &P.bufA,      &P.lnA,        &P.skA,       &P.skS,
               &P.knA,        &P.prA,        &P.prY,        &P.prB,       &P.subB,       &P.ccS,       &P.dlyA,
               &P.dlyR,       &P.p2pA,       &P.focX,       &P.focY,      &P.focW,       &P.focH,      &P.focA,
               &P.tipA,       &P.hvA,        &P.volA,       &P.tray.open, &P.tray.openA, &P.tray.rowX, &P.tray.tabsX,
               &P.tray.ringX, &P.tray.ringY, &P.tray.ringA, &RL.t,        &P.phA,        &P.phS,       &P.phC,
               &P.phM,        &P.playHoldA };
  if (P.skA.v <= 0.001f && !P.skOn)
    RL.key[0] = 0; /* the pill gone: its next time shows at once */
  for (size_t i = 0; i < sizeof mo / sizeof *mo; i++)
    mo_tick(mo[i], dt);
  for (int i = 0; i < 4; i++) {
    mo_tick(&P.tray.colY[i], dt);
    mo_tick(&P.tray.plY[i], dt);
    mo_tick(&P.tray.plA[i], dt);
  }
  for (int i = 0; i < P.nbtn; i++) {
    mo_tick(&P.btns[i].dx, dt);
    P.btns[i].x = P.btns[i].x0 + P.btns[i].dx.v;
  }
  nudge_tick(&P.nudge, dt);
  if (form_touch())
    ph_gest_tick(dt);
  if (P.tray.kind < 0 && !P.tray.openA.on && P.tray.openA.v <= 0.001f) {
    P.tray.kind = 0;
    cols_clear();
    srcs_free();
  } /* put away: its lists go too */
  mo_tick(&SR.y, dt);
  mo_tick(&SR.plY, dt);
  mo_tick(&SR.plH, dt);
  mo_tick(&SR.plA, dt);
  tm_tick(dt);
  tray_swap_step();
  src_tick(dt);
  if (!P.prompt.k && P.prA.v <= 0.001f)
    P.shown.k = 0;
  close_step();
  if (P.closing)
    return;
  if (P.resolving)
    usenet_pump();
  if (P.resolving) {
    const char *st = usenet_resolving() ? usenet_status() : p2p_status();
    if (strcmp(st, status))
      set_status(st);
    return;
  } /* the art: nothing for a few seconds, then why it is slow ("Finding peers…", "Getting the file list…") */
  if (P.startBack) {
    P.startBack = 0;
    if (!P.failed)
      start_video();
  }
  VidState vs = video_state();
  if (clipAt > 0 && now_() >= clipAt) {
    clip_retry();
    return;
  }
  if (freshBy > 0 && now_() >= freshBy)
    fresh_done(0, (void *)(uintptr_t)freshTok);
  if (P.started && !P.failed && autoPick && video_live() && short_clip()) {
    /* the app's pick is a notice clip: the next one at once (a clip the viewer picked plays: it may say what to do) */
    fprintf(stderr, "[player] a clip of %.0f s in the title's place\n", dur());
    clipSt = P.st;
    snprintf(clipVid, sizeof clipVid, "%s", P.vid);
    sb_forget_stream(P.id, P.vid);
    streams_invalidate_cache();
    P.pictured = 0;
    fail(T("That link played only a short clip. Pick another source"));
    return;
  }
  if (P.started && !P.failed && !P.pictured && P.cutOff != 2 && video_live()) {
    P.pictured = 1;
    autoFromStart = 0; /* (it began from the start: a later retry resumes from where it got to) */
    if (!P.isTrailer && strcmp(P.type, "other"))
      sb_remember_stream(P.id, P.vid, &P.st); /* only a stream that played is Resume's (the P2P one itself, resolved
                                                 again next time) */
  }
  if (P.started && now_() - P.posTick >= 1.0) {
    P.posTick = now_();
    double t = video_time(), b = video_buffered_end();
    if (video_live() && !video_settling() && t >= 0)
      P.lastPos = t;
    if (mkv) {
      DcState d;
      double a = ahead_sec(); /* (by the film's average: a busy scene has fewer seconds in as many bytes) */
      if (P.ownAhead && !P.isP2p)
        mkv_set_ready(mkv, dc_state(&d) ? fmax(b - t, 0) + fmax(a, 0) * 0.7 : video_live() ? -1 : 0);
      mkv_set_pos(mkv, t, film_buffered(t, b));
    }
    size_from_reader();
    dts_tick();
    lang_left_tick();
    vs = video_state();
    if (!P.isTrailer && (!P.embKnown || !P.mkvTracksOk || mkv_state(mkv) == MKV_FALLBACK))
      load_emb_tracks(); /* until the file's list settles (the TV's own list may come late) */
    if (P.isP2p) {
      /* the seconds it holds, for the P2P pace: unknown while a seek settles (webOS keeps the old buffered end until its
         next report) and on Tizen (its buffered end is a whole percent of the film: 72 s a step in a 2 h film) */
#if SB_TPK
      double ahead = -1;
#else
      double ahead = !video_settling() && t >= 0 && b > t ? b - t : -1;
#endif
      p2p_pace(vs == VID_PLAYING, vs == VID_BUFFERING || vs == VID_LOADING || video_settling(), dur(), ahead);
      char ln[160];
      int has = p2p_peer_line(ln, sizeof ln);
      snprintf(P.p2pLine, sizeof P.p2pLine, "%s", has ? ln : "");
      int waiting = (vs == VID_BUFFERING || vs == VID_LOADING) && !paused();
      const char *why = p2p_wait_reason(waiting); /* one short reason under the ring once the wait is long */
      if (waiting && P.live && !strcmp(why, T("Waiting for the next pieces…")))
        why = ""; /* mid-film the spinner says it alone */
      if (waiting && !P.failed) {
        if (strcmp(why, status))
          set_status(why);
      } else if (vs == VID_PLAYING && status[0] && !P.failed)
        set_status("");
    }
  }
  if (P.chapWant && P.sk.chapWait) {
    MkvChapter mc[64];
    int n = mkv ? mkv_chapters(mkv, mc, 64) : 0; /* the file's chapters, once its head is read */
    if (n >= 0) {
      P.chapWant = 0;
      PlayerChapter pc[64];
      for (int i = 0; i < n; i++) {
        snprintf(pc[i].name, sizeof pc[i].name, "%s", mc[i].name);
        pc[i].s = mc[i].s;
        pc[i].e = mc[i].e < 0 ? dur() : mc[i].e;
      }
      player_chapters(P.url, pc, n);
    }
  }
  if (P.dts.conv == 2 && video_live())
    P.dts.played = 1; /* (each frame: a picture that ran, however briefly, says the TV plays it) */
  if (P.dts.conv == 2 && !P.failed && !P.r81.on && !P.dts.fellBack &&
      sw_tick(&P.dts.sw, now_(), vs == VID_BUFFERING,
              P.seekT >= 0 || paused() || video_settling() || !video_live() || !P.live) &&
      dts_stall_giveup())
    return;
  if (P.dts.conv == 2 && !P.failed &&
      (vs == VID_ERROR || video_audio_unsupported() ||
       (!video_live() && !(P.r81.on && video_pause_intent()) && now_() - P.dts.convT0 > (P.dts.forced ? 15 : 25)))) {
    dts_conv_failed(vs == VID_ERROR             ? video_error()
                    : video_audio_unsupported() ? "audio refused"
                    : P.dts.forced              ? "no picture after 15 s"
                                                : "no picture after 25 s",
                    vs == VID_ERROR);
    return;
  }
  /* While a conversion is waiting for the converter to open the file, its answer is read every frame: the converted
   * stream then loads at once, not up to a second later with the 1 Hz tick above (hls_conv_poll is one short lock). The
   * same for the moment the file's track list is read (looked for in the first 30 s only, and only on builds with the
   * converter): which sound needs converting is decided then. All the rest of dts_tick stays at 1 Hz. */
  if (SB_HAS_DTS && P.started && !P.failed && !P.isTrailer) {
    if (P.dts.conv == 1)
      dts_conv_tick();
    else if (!P.dts.conv && !P.audioFileListed && mkv && now_() - P.openedAt < 30 && mkv_listed(mkv))
      dts_tick();
  }
  if (P.dts.deferUntil)
    dts_defer_tick();
  if (SB_WEBOS && P.started && live_channel() && now_() - P.memLogAt >= 5) {
    /* a live channel that takes the TV down leaves its last lines in the log: how the memory went until then */
    int rss, swp;
    P.memLogAt = now_();
    plat_mem_self(&rss, &swp);
    fprintf(stderr, "[player] live channel: %d MB free, this app %d MB (swap %d MB), %.0f s ahead\n",
            plat_mem_free_mb(), rss, swp, video_buffered_end() - video_time());
  }
  vs = video_state(); /* (one snapshot for #81 and the error handling below) */
  if (r81_tick(vs))
    return;
  air_tick(vs, dt);
  if (live_tick(vs, dt)) {
    foc_update();
    return;
  }
  if (vs == VID_ERROR && P.dts.nativeOrd)
    P.dts.nativeOrd = 0; /* the original stream failed: its error is handled as any stream's, below */
  if (vs == VID_ERROR && !P.failed && P.started && P.isP2p && !P.p2pRetried &&
      p2p_moved_recently()) { /* the P2P stream's storage moved (a USB drive pulled out): the same stream once more,
                                 same moment */
    P.p2pRetried = 1;
    P.startAt = P.loadAt > 0 ? P.loadAt : P.lastPos > 0 ? P.lastPos : 0;
    P.didResume = 0;
    P.loadAt = 0;
    P.live = 0;
    fprintf(stderr, "[player] stream error after the P2P stream storage moved: again at %.0f s\n", P.startAt);
    pl_load(P.url);
    vs = video_state();
  }
  if (alt_wait(vs)) {
    alt_load("no picture, and no error either");
    vs = video_state();
  }
#if SB_WEBOS
  if (P.nlGaveUp && (P.pictured || video_live() || video_load_generation() != P.nl.gen)) {
    /* a given-up load whose picture came while the server was asked, or that the TV loaded afresh: no failure, and its
       question is dropped before any error below could read it (a new load is watched again from the start) */
    if (P.sizeReq)
      net_cancel(P.sizeReq);
    P.sizeReq = P.sizeTok = 0;
    P.sizeAns = 0;
    P.errAt = 0;
    P.nlGaveUp = 0;
  }
#endif
  if ((vs == VID_ERROR || P.r81.release || P.cutOff) && !P.failed && P.started) {
    if (P.alt[0] && !P.altTried) {
      alt_load("error");
    } else if (vs == VID_ERROR && !P.r81.release && own_connection_retry(video_error())) {
      P.errAt = 0; /* (the TV's player gave an error before any picture: the app's own connection is tried) */
    } else {
      if (!P.errAt) {
        P.errAt = now_();
        ask_status();
      } else
        status_wait();
      if (!P.sizeTok || P.sizeAns)
        fail(fail_reason());
    }
  } /* the first URL failed: the same file the other way; the reason waits for the server's answer (4 s at most) */
#if SB_WEBOS
  /* a load that never ends: no error and no picture from the TV's player. The server is asked as for an error, and
     the stream ends (with the next one tried by itself when the app chose it) rather than the ring turning for ever */
  if (!P.failed && P.started && !P.pictured && vs != VID_ERROR && !P.r81.release &&
      (P.nlGaveUp || native_load_watch(vs))) {
    if (!P.errAt) {
      P.errAt = now_();
      ask_status();
    } else
      status_wait();
    if ((!P.sizeTok || P.sizeAns) && !video_live()) /* (the picture, last looked at just before the stream ends) */
      fail(fail_reason());
  }
#endif
  if (P.metaRetryAt && now_() >= P.metaRetryAt) {
    P.metaRetryAt = 0;
    if (!P.next.has || !P.videos)
      ask_meta();
  }
  if (P.extRetryAt && now_() >= P.extRetryAt) {
    P.extRetryAt = 0;
    load_ext_subs(P.extTry + 1);
  }
  if (P.adxRetryAt && now_() >= P.adxRetryAt) {
    P.adxRetryAt = 0;
    load_addon_subs(P.adxTry + 1);
  }
  if (P.embWaitAt && !P.embWaitOver && now_() >= P.embWaitAt) {
    P.embWaitOver = 1;
    auto_sub();
  }
  if (P.tm.waitAt && !P.tm.langDone && P.subMode == SUB_SEARCH && now_() >= P.tm.waitAt) {
    P.tm.subDone = P.tm.langDone = 1; /* the add-ons took too long: the automatic choice */
    auto_sub();
  }
  if (SL.wait && sub_retry_due(&SL.retryAt, now_()) && !strncmp(P.curSub, "ext:", 4))
    subs_load_as(P.curSub + 4, SL.pendingEnc ? SL.pendingEnc : P.subEnc, on_sub_cues, (void *)(uintptr_t)SL.tok);
  sub_check();
  ass_sync();
#if SB_TEXT_LOOK
  if (SL.tv && !strncmp(P.curSub, "emb:", 4)) {
    unsigned a = (unsigned)(SUB_OPS[op_idx()] * 255 / 100), back = (unsigned)(subbg_alpha(bg_idx()) * 255);
    VidTextLook look;
    memset(&look, 0, sizeof look);
    look.delay = P.subDelay;
    look.size = SUB_SIZES[size_idx()];
    /* as our own lines: the viewer's position, and above the controls while they show (mpv leaves some room under its
       own). A disc's pictures are placed already: they only make way */
    int pictures = 0;
    for (int i = 0; i < P.nEmb; i++)
      if (P.emb[i].idx == atoi(P.curSub + 4))
        pictures = strcasestr(P.emb[i].codec, "pgs") || strcasestr(P.emb[i].codec, "vobsub") ||
                   strcasestr(P.emb[i].codec, "dvb");
    float rest = P.subB.v;
#if SB_PIP_APP
    if (plat_pip_on())
      rest = SB_H * 0.08f;
#endif
    look.lift = (int)fmaxf(0, rest * 100 / SB_H - (pictures ? 8 : 1) + 0.5f);
    look.color = a << 24 | (hexcol(store_get("subsColor", "#ffffff")) & 0xffffff);
    look.box = back << 24;
    video_text_look(&look);
  }
#endif
  sk_tick();
  loc_apply();
  if (P.started && !P.ldd && dur() > 0)
    P.ldd = 1; /* the length is known: the loading line fades before the picture comes */
  /* the art stays until the picture really runs: the resume jump is made behind it, and it fades only once playing has
     been steady for a moment (never a frozen first frame, then a spinner) */
  if (P.liveT0 && !P.autoAudDone && now_() - P.liveT0 < 20) {
    static double audAt;
    if (now_() - audAt > 0.5) {
      audAt = now_();
      auto_audio();
    }
  } /* the TV can list its tracks after the picture starts */
  if (P.subNeedWait) {
    static double subAt;
    if (now_() - subAt > 0.5) {
      subAt = now_();
      auto_sub();
    }
  }
  resume_verify();
  if (!P.live && !P.dts.nativeOrd && video_live()) {
    if (!P.liveT0) {
      P.liveT0 = now_();
      P.steadyAt = 0;
      log_play_path();
      apply_aspect();
      auto_audio();
      load_emb_tracks();
    }
    try_resume();
    int steady = !start_hold() && (video_state() == VID_PLAYING || paused()) && !video_settling();
    if (!steady)
      P.steadyAt = 0;
    else if (!P.steadyAt)
      P.steadyAt = now_();
    if ((P.steadyAt && now_() - P.steadyAt > 0.35) || (now_() - P.liveT0 > 15 && !P.sbHeld)) {
      P.live = 1;
      if (P.heldOn)
        video_pause();
      P.heldOn = 0;
      pg_ask();
      SB_DEBUG_LOG("[player] picture running after %.1f s\n", now_() - P.liveT0);
      say_resume();
    }
  }
  if (!P.live && P.liveT0 && vs == VID_ENDED && ended_unplayed()) { /* (at once, not after the wait for its picture) */
    unplayed();
    return;
  }
  if (!video_live())
    P.liveT0 = 0;
  else if (P.live && P.liveT0) {
    try_resume(); /* (still waiting for the clip check: tried again) */
    say_resume();
  }
  int held = P.rbHeld > 0;
  rebuf_tick(vs);
  held |= P.rbHeld > 0; /* (vs is from before it: the frame a hold ends still says paused) */
  wetrakr_player_tick(held ? VID_BUFFERING : vs); /* (held to load: no pause to tell of) */
  wetrakr_player_seek_tick(held ? VID_BUFFERING : vs);
  if (P.live && !P.skipsAsked && dur() > 0)
    load_skips(); /* once the length is known: segments are checked against it */
  if (P.live) {
    int resized = P.layoutW != SB_W || P.layoutH != SB_H;
    if (resized)
      build_btns();
    if (resized || video_width() != P.lastVw || video_height() != P.lastVh)
      apply_aspect();
    if (P.aspRefreshAt && now_() >= P.aspRefreshAt) {
      P.aspRefreshAt = 0;
      if (paused())
        video_seek(video_time());
    }
    if (paused() && P.prompt.autoN && (P.prompt.k == 1 || P.prompt.k == 2)) {
      P.prompt.autoN = 0;
      paint_prompt();
    } /* paused: no skipping by itself */
    /* the screensaver: paused and untouched for the time chosen in Settings, the controls fade away and the title's
     * cover takes the screen */
    if (P.ssOn && !paused())
      ss_exit();
    /* (the player has no screensaver of its own any more: the app's one comes over a paused film) */
    int pz = paused() && P.mode != 2 && !(P.rbHeld > 0);
    if (pz && !P.pausedShown) {
      if (!P.pausedAt)
        P.pausedAt = now_();
      if (now_() - P.pausedAt > 0.35) {
        P.pausedShown = 1;
        show_osd(1);
      }
    } else if (!pz) {
      P.pausedAt = 0;
      P.pausedShown = 0;
      P.pausedIdle = 0;
    }
    if (!video_settling())
      P.seekLast = -1;
    if (P.seekT >= 0 && now_() >= P.seekCommitAt && !preview_holds())
      commit_seek();
    if (tlogCheckAt && now_() >= tlogCheckAt) {
      tlogCheckAt = 0;
      fprintf(stderr, "[touch] seek landed: at %.1f (asked %.1f, settling %d)\n", video_time(), tlogTarget,
              video_settling());
    }
    if (P.seekTxtUntil && now_() >= P.seekTxtUntil) {
      P.seekTxtUntil = 0;
      P.skOn = 0;
      P.skm = 0;
    }
    /* a paused film's controls leave too, so the text in the picture can be read (#363): the dim and the "Paused" label
     * go with them; the film stays paused and any key or touch brings them back */
    if (P.mode == 1 && now_() >= P.hideAt + (paused() ? PAUSED_HIDE_EXTRA : 0) && P.seekT < 0 && !P.menu &&
        !P.scrub) {
      if (paused())
        P.pausedIdle = 1;
      hide_osd();
      if (SB_WEBOS)
        app_pointer_rest();
    }
    if (vs == VID_PLAYING && now_() - P.lastSave >= 10) {
      save_progress(0);
      if (dur() > 0 && video_time() / dur() > 0.95 && r81_place_sure())
        mark_watched(1);
    }
    if (vs == VID_ENDED && !P.ended && r81_place_sure()) { /* (#81: not the end of a stream a seek replaces) */
      double cut = clip_suspect() ? 0 : ended_early();
      if (cut > 0) {
        fprintf(stderr, "[player] the stream ended at %.0f s of %.0f: again from there\n", cut, dur());
        if (fabs(video_time() - cut) < EARLY_END_SAME_SEC)
          save_progress(1); /* (not after a jump that failed: the clock stands at the film's end) */
        play_again(cut);
        return;
      }
      if (cut < 0) { /* its server was asked again already, and went away at the same place */
        fprintf(stderr, "[player] the stream broke off again at %.0f s of %.0f\n", P.lastPos, dur());
        P.cutOff = 1;
        return;
      }
      if (ended_unplayed()) {
        unplayed();
        return;
      }
      P.ended = 1;
      if (short_clip()) {
        /* a stale link's notice clip, not the title: nothing is saved or marked and the next episode does not start;
         * the link is forgotten (Resume would play it again) and the title's page opens the sources of that episode or
         * film */
        toast(T("That link played only a short clip. Pick another source"), 6000, NULL);
        sb_forget_stream(P.id, P.vid);
        streams_invalidate_cache();
        snprintf(closeVid, sizeof closeVid, "%s", P.vid);
        close_player(1, 0);
        return;
      }
      if (short_clip_undecided()) {
        close_player(0, 0);
        return;
      }
      wetrakr_player_stop(100.0);
      save_progress(1);
      mark_watched(1);
      if (next_by_itself() && still_wanted())
        P.askEnd = now_() + STILL_WAIT_S;
      else if (next_by_itself())
        P.endGoAt = now_() + 0.6;
      else
        close_player(0, 0);
    }
    if (P.endGoAt && !r81_place_sure()) { /* (#81: a seek after the end: the film goes on from there) */
      P.endGoAt = 0;
      P.ended = 0;
    }
    if (P.askEnd && !r81_place_sure()) /* (the same) */
      P.askEnd = P.ended = 0;
    if (P.askEnd && !still_wanted()) {
      P.askEnd = 0;
      P.endGoAt = now_(); /* somebody is there: on it goes */
    }
    if (P.endGoAt && now_() >= P.endGoAt) {
      P.endGoAt = 0;
      still_started(&stillT, now_(), somebody_at());
      go_next();
      if (!P.open || P.closing)
        return;
    }
    check_prompt();
    if (P.askEnd && (!P.prompt.k || now_() >= P.askEnd)) {
      close_player(0, 0); /* nobody answered */
      return;
    }
    if (P.prompt.ask && !P.askEnd && !still_wanted()) {
      P.prompt.ask = 0; /* somebody is there: the countdown starts */
      P.prompt.autoN = 1;
      P.prompt.t0 = P.prompt.tick = now_();
      paint_prompt();
    }
    if (P.prompt.autoN && (P.seekT >= 0 || video_settling() || !r81_place_sure()))
      P.prompt.t0 = now_(); /* a place being chosen or a seek on its way (#81: or no clock of the stream yet): the
                               countdown begins again after */
    else if (P.prompt.autoN && P.prompt.k == 3 && (paused() || P.mode == 2 || P.mode == 4 || P.menu))
      P.prompt.t0 += now_() - P.prompt.tick; /* paused, or something is being chosen in a panel: no next episode by
                                                itself, the countdown goes on after (the clock, not dt: no frames while
                                                away) */
    P.prompt.tick = now_();
    if (clip_suspect())
      P.prompt.autoN = P.prompt.ask =
          0; /* (a notice clip is not skipped through, and no credits start the next episode) */
    if (P.prompt.autoN && (P.prompt.k == 1 || P.prompt.k == 2) && now_() - P.prompt.t0 >= P.prompt.adur && !paused())
      prompt_go(0);
    else if (P.prompt.autoN && P.prompt.k == 3 && now_() - P.prompt.t0 >= 10) {
      P.prompt.autoN = 0;
      /* the credits ran out and the next episode starts by itself: this one counts as watched, so it goes to Trakt or
         Simkl once (mark_watched keeps P.marked, so the 95% rule does not send it twice). The Next Episode button and
         the media key pass 0: skipping ahead is not completion. */
      mark_watched(1);
      still_started(&stillT, now_(), somebody_at());
      next_auto();
    }
    if (!P.live)
      return; /* a new episode is being found */
    const char *r = res_of_video(video_width(), video_height());
    if (*r && !P.isTrailer)
      P.res = r;
    info_update();
  }
  foc_update();
}

/* ---- drawing ---- */
/* the drawing's words measured, upper-cased or wrapped once per text (and language), not every frame */
typedef struct {
  char s[640];
  int px, wt, n, lines;
  float tr, w, mw;
  unsigned lg;
} TMemo;
static int tm_same(TMemo *m, const char *s, int px, int wt, float tr) {
  if (m->px == px && m->wt == wt && m->tr == tr && m->lg == i18n_gen() && !strcmp(m->s, s))
    return 1; /* (i18n_gen: a new language or Text size measures again) */
  snprintf(m->s, sizeof m->s, "%s", s);
  m->lg = i18n_gen();
  m->px = px;
  m->wt = wt;
  m->tr = tr;
  return 0;
}
static float tm_width(TMemo *m, const char *s, int px, int wt, float tr) {
  if (!tm_same(m, s, px, wt, tr) || m->n != -1) {
    m->n = -1;
    m->w = text_width(s, px, wt, tr);
  }
  return m->w;
}
static int tm_wrap(TMemo *m, const char *s, float maxW, int lines, int px, int wt, float tr) {
  if (!tm_same(m, s, px, wt, tr) || m->mw != maxW || m->lines != lines) {
    m->mw = maxW;
    m->lines = lines;
    m->n = text_wrap_count(s, maxW, lines, px, wt, tr);
  }
  return m->n;
}
typedef struct {
  char src[200], up[200];
  unsigned lg;
} UMemo;
static const char *um_upper(UMemo *m, const char *s) {
  if (m->lg != i18n_gen() || strcmp(m->src, s)) {
    m->lg = i18n_gen();
    snprintf(m->src, sizeof m->src, "%s", s);
    snprintf(m->up, sizeof m->up, "%s", s);
    text_upper(m->up, sizeof m->up);
  }
  return m->up;
}
/* where the last frame put what the pointer can click (the tray's tabs, cards and columns, the prompt) */
static struct {
  int tray;
  float x, y, w, h;
  int ntab;
  float tabX[MAXTABS], tabW[MAXTABS], tabY, tabH;
  int nrow;
  float rowX[MAXROW], rowW[MAXROW], rowY, rowH;
  float colX[4], colW, colTop, colBot;
  int nit[4];
  float itY[4][300], itH[4][300];
  int prompt, card, npr;
  float prX[2], prY[2], prW[2], prH[2];
  int src;
  float srcX, srcTop;
} PG;
/* the paused vignette and the art's shade, baked once into small alpha pictures the GPU stretches, as the page draws
   them into tiny canvases: one quad each, no rings or bands */
static GLuint vigTex, shTex;
static void bake(void) {
  if (vigTex)
    return;
  int W = 384, H = 216;
  unsigned char *a = malloc((size_t)W * H);
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float px = x + .5f, py = y + .5f, dx = (px - .6f * W) / (.744f * W), dy = (py - .4f * H) / (.62f * H),
            r = sqrtf(dx * dx + dy * dy);
      float ra = r <= .45f ? 0
                 : r >= 1  ? .6f
                           : .6f * (r - .45f) / .55f,
            u = px / W, la = u < .55f ? .42f * (1 - u / .55f) : 0;
      a[y * W + x] = (unsigned char)((ra + la - ra * la) * 255 + .5f);
    }
  vigTex = gfx_tex_create(a, W, H, 1, 1);
  W = 256;
  H = 144; /* radial-gradient(ellipse at center): .28 in the middle, .92 from 78 % of the way to the corners */
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float dx = (x + .5f - W / 2.0f) / (W / 2.0f * 1.41421f), dy = (y + .5f - H / 2.0f) / (H / 2.0f * 1.41421f),
            r = sqrtf(dx * dx + dy * dy);
      a[y * W + x] = (unsigned char)((r >= .78f ? .92f : .28f + .64f * r / .78f) * 255 + .5f);
    }
  shTex = gfx_tex_create(a, W, H, 1, 1);
  free(a);
}
static float txt_sh(const char *t, float x, float y, int px, int wt, uint32_t col, float ls, float maxW, int align,
                    int sa) { /* text-shadow: 0 1px 0 */
  text_draw(t, x, y + 1, px, wt, BLACK_A(sa), ls, maxW, align);
  return text_draw(t, x, y, px, wt, col, ls, maxW, align);
}
static const char *logo_url(void) {
  if (kids_restricted())
    return P.logo; /* (empty: a page's logo left from before Kids mode is an addon's picture) */
  return pageLogo[0] && !strcmp(pageLogoId, P.id) ? pageLogo : P.logo;
}
static int
name_shown(GLuint logoTex) { /* the name only when there is no text art by 2.5 s (never for a few frames first) */
  const char *lu = logo_url();
  if (logoTex)
    return 0;
  if (lu[0] && !img_failed(lu) && now_() - P.openedAt < 2.5)
    return 0;
  if (!P.nameAt)
    P.nameAt = now_();
  return 1;
}
static GLuint logo_fit(float mw, float mh, float *w, float *h) {
  const char *lu = logo_url();
  float asp = 1;
  GLuint t = lu[0] ? img_get(lu, (int)mw, (int)mh, &asp) : 0;
  if (!t) {
    *w = *h = 0;
    return 0;
  }
  *w = mw;
  *h = mw / asp;
  if (*h > mh) {
    *h = mh;
    *w = mh * asp;
  }
  return t;
}
static const char *trailer_name(void) {
  return P.trName[0] ? P.trName : T("Trailer");
}
/* ---- a phone's loading and failure screens: a Back chevron always, and when a stream failed (or loading takes long)
   buttons in place of the TV's key hints: try the next source, choose another one from the list, try this one again.
   draw_art lays them out and keeps the rectangles; ph_start_touch reads them ---- */
enum { PSB_NONE, PSB_NEXT, PSB_SRC, PSB_RETRY, PSB_BACK };
static struct {
  struct {
    float x, y, w, h;
    int id;
  } b[4], back;
  int n, down;
} PS;
static int ps_wanted(int *ids) {
  int n = 0, src = !P.isTrailer && strcmp(P.type, "other") && !one_source();
  if (P.failed) {
    if (P.autoNextAt)
      return 0; /* the app is already trying the next one */
    if (P.canNext)
      ids[n++] = PSB_NEXT;
    if (src)
      ids[n++] = PSB_SRC;
    if (P.st.url[0])
      ids[n++] = PSB_RETRY;
  } else if (src && !P.live && now_() - P.openedAt > 8)
    ids[n++] = PSB_SRC; /* a long wait: the list is one tap away */
  return n;
}
static const char *ps_label(int id) {
  return id == PSB_NEXT ? T("Try the next source") : id == PSB_SRC ? T("Choose another source") : T("Try again");
}
/* the buttons' widths, and whether they go in a column: a row that does not fit between the screen's sides (less its
   margins and insets) stacks, every button as wide as the widest, none wider than the space */
static int ps_measure(const int *ids, int n, float *ws, float *avail) {
  float d = tdp(), st, sb, sl, sr, sum = 0, mx = 0;
  form_safe(&st, &sb, &sl, &sr);
  *avail = SB_W - 2 * (16 * d + fmaxf(sl, sr));
  for (int i = 0; i < n; i++) {
    ws[i] = text_width(ps_label(ids[i]), (int)(15 * d + 0.5f), 700, 0) + 64 * d;
    sum += ws[i];
    mx = fmaxf(mx, ws[i]);
  }
  int stack = n > 1 && sum + 12 * d * (n - 1) > *avail;
  if (stack)
    for (int i = 0; i < n; i++)
      ws[i] = fminf(mx, *avail);
  else
    for (int i = 0; i < n; i++)
      ws[i] = fminf(ws[i], *avail);
  return stack;
}
/* the buttons' height (with the gap above them) for the block's centring, and the layout from y */
static float ps_height(void) {
  int ids[4], n = ps_wanted(ids);
  if (!n)
    return 0;
  float d = tdp(), ws[4], avail;
  int stack = ps_measure(ids, n, ws, &avail);
  return 24 * d + 48 * d * (stack ? n : 1) + (stack ? 12 * d * (n - 1) : 0);
}
static void ps_layout(float y) {
  int ids[4];
  PS.n = ps_wanted(ids);
  float d = tdp(), W = SB_W, ws[4], avail, gap = 12 * d;
  int stack = ps_measure(ids, PS.n, ws, &avail);
  float sum = 0;
  for (int i = 0; i < PS.n; i++)
    sum += ws[i];
  float x = (W - sum - gap * (PS.n - 1)) / 2;
  for (int i = 0; i < PS.n; i++) {
    PS.b[i].x = stack ? (W - ws[i]) / 2 : x;
    PS.b[i].y = stack ? y + i * (48 * d + gap) : y;
    PS.b[i].w = ws[i];
    PS.b[i].h = 48 * d;
    PS.b[i].id = ids[i];
    x += ws[i] + gap;
  }
}
static void ps_draw(void) {
  float d = tdp(), st = 0, sb = 0, sl = 0, sr = 0;
  form_safe(&st, &sb, &sl, &sr);
  PS.back.x = fmaxf(40 * d, sl) - 12 * d;
  PS.back.y = st + 8 * d;
  PS.back.w = PS.back.h = 48 * d;
  PS.back.id = PSB_BACK;
  gfx_circle(PS.back.x + 24 * d, PS.back.y + 24 * d, 20 * d, PS.down == PSB_BACK ? WHITE_A(70) : BLACK_A(110));
  icon_draw("ph_back", PS.back.x + 12 * d, PS.back.y + 12 * d, 24 * d, WHITE_A(255));
  for (int i = 0; i < PS.n; i++) {
    int id = PS.b[i].id, pr = PS.down == id, first = i == 0 && id == PSB_NEXT;
    gfx_rrect(PS.b[i].x, PS.b[i].y, PS.b[i].w, PS.b[i].h, PS.b[i].h / 2,
              first ? (pr ? WHITE_A(200) : WHITE_A(255)) : (pr ? WHITE_A(70) : WHITE_A(46)));
    const char *lb = ps_label(id), *ic = id == PSB_NEXT ? "p_next" : id == PSB_SRC ? "p_src" : "restart";
    uint32_t fg = first ? RGB(18, 18, 20) : WHITE_A(255);
    float room = PS.b[i].w - 64 * d + 1; /* (a label longer than its button is cut with an ellipsis) */
    float tw = fminf(text_width(lb, (int)(15 * d + 0.5f), 700, 0), room);
    float x = PS.b[i].x + PS.b[i].w / 2 - (tw + 28 * d) / 2;
    icon_draw(ic, x, PS.b[i].y + 14 * d, 20 * d, fg);
    text_draw(lb, x + 28 * d, PS.b[i].y + 24 * d - text_line_height((int)(15 * d + 0.5f)) / 2.0f, (int)(15 * d + 0.5f),
              700, fg, 0, room, ALIGN_LEFT);
  }
}
static void draw_art(void) {
  float a = P.artA.v;
  if (a <= 0.001f)
    return;
  gfx_opacity_push(a);
  bake();
  int ss = P.ssOn && !P.closing; /* the screensaver: the cover comes back brighter and drifts very slowly (26 s each
                                    way); the logo alone */
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  float asp;
  GLuint bg = P.bg[0] ? img_get(P.bg, 1280, 720, &asp) : 0;
  if (bg) {
    float u0, v0, u1, v1;
    img_cover_uv(asp, SB_W / SB_H, 1, &u0, &v0, &u1, &v1);
    if (ss) {
      float ph = fmodf((float)(now_() - P.ssAt) / 26, 2), k = bez(C_INOUT, ph < 1 ? ph : 2 - ph),
            sc = 1.02f + 0.07f * k;
      gfx_scale_push(sc, sc, SB_W / 2, SB_H / 2);
      gfx_offset_push(SB_W * (-0.01f + 0.022f * k), SB_H * (-0.008f * k));
      gfx_image(bg, 0, 0, SB_W, SB_H, 0, WHITE_A(199), u0, v0, u1, v1);
      gfx_offset_pop();
      gfx_scale_pop();
    } else
      gfx_image(bg, 0, 0, SB_W, SB_H, 0, WHITE_A(107), u0, v0, u1, v1);
  }
  gfx_alpha_tex(shTex, 0, 0, SB_W, SB_H, PAGE);
  float bk = !P.closing ? 1
             : closeArt ? 1 - (float)((now_() - closeT0) / 0.22)
                        : 0; /* closed while loading: the rest of the block fades as the logo leaves */
  if (!P.closing && sx_flying() && sx_since() < 0.5) {
    float q = (float)((sx_since() - 0.12) / 0.3);
    bk = q < 0 ? 0 : q > 1 ? 1 : q;
    bk = bk * bk * (3 - 2 * bk);
  } /* opened: it fades into place as the logo lands */
  if (!P.closing || bk > 0.001f) { /* the title block, centred as one column: art, trailer tag, loading line, status */
    float lw, lh;
    GLuint t = logo_fit(760, 260, &lw, &lh);
    int nm = name_shown(t), nl = 0;
    static TMemo nmW;
    if (nm) {
      nl = tm_wrap(&nmW, P.name, SB_W * 0.8f, 3, 78, 800, -1.5f);
      lh = nl * 78 * 1.05f;
    }
    int tag = P.isTrailer || !strcmp(P.type, "other"), ln = !ss && !P.failed;
    int stPx = form_touch() ? (int)fmaxf(25, 15 * tdp() + 0.5f) : 25; /* a phone: as its buttons below */
    float L24 = text_line_height(24), L25 = text_line_height(stPx);
    PS.n = 0;
    float psH = form_touch() && !ss ? ps_height() : 0;
    float tot = lh + (tag && !ss ? 28 + L24 : 0) + (ln ? 49 : 0) + (ss ? 0 : 20 + fmaxf(34, L25)) + psH,
          y = SB_H / 2 - tot / 2;
    float o = 1;
    if (!P.live && !ss) {
      float p = fmodf((float)(now_() - P.openedAt) / 3.6f + .5f, 1); /* from full strength: it lands as it flew */
      o = p < .5f ? .9f + .1f * bez(C_INOUT, p * 2) : 1 - .1f * bez(C_INOUT, (p - .5f) * 2);
    } /* breathing */
    if (P.closing) {
    } /* (the page's copy flies back) */
    else if (t) {
      char sk[80];
      snprintf(sk, sizeof sk, "logo:%s", P.id);
      sx_image(sk, t, SB_W / 2 - lw / 2, y, lw, lh, 0, WHITE_A((int)(255 * o)), 0, 0, 1, 1);
    } else if (nm) {
      float k = kf(P.nameAt, .45f, C_LGIN, 0);
      {
        char sk[80];
        snprintf(sk, sizeof sk, "logo:%s", P.id);
        sx_text_wrapped(sk, P.name, SB_W / 2, y, SB_W * 0.8f, 3, 78, 800, WHITE_A((int)(255 * o * k)), -1.5f,
                        ALIGN_CENTER, 78 * 1.05f);
      }
    }
    y += lh;
    if (bk < 1)
      gfx_opacity_push(bk);
    if (tag && !ss) {
      y += 28;
      static UMemo tgU;
      static TMemo tgW;
      const char *tg = um_upper(&tgU, trailer_name());
      float tw = tm_width(&tgW, tg, 24, 700, 8), totW = 84 + 22 + tw + 14 + 84, x0 = SB_W / 2 - totW / 2,
            ly = y + L24 / 2 - 1;
      gfx_rrect_h(x0, ly, 84, 2, 0, col_alpha(ACC, 0), ACC2);
      text_draw(tg, x0 + 84 + 22, y, 24, 700, WHITE_A(255), 8, 0, ALIGN_LEFT);
      gfx_rrect_h(x0 + 84 + 22 + tw + 14, ly, 84, 2, 0, ACC2, col_alpha(ACC, 0));
      y += L24;
    }
    if (ln) {
      y += 46;
      if (P.lnA.v > 0.001f) {
        float x0 = SB_W / 2 - 130, p = bez(C_INOUT, clock_ph(1.5)),
              sx = x0 - 117 + 380.25f * p; /* 45 % of the line, from -100 % to 225 % of itself */
        gfx_opacity_push(P.lnA.v);
        gfx_clip_push(x0, y, 260, 3);
        gfx_rrect_h(sx, y, 58.5f, 3, 2, col_alpha(ACC, 0), ACC2);
        gfx_rrect_h(sx + 58.5f, y, 58.5f, 3, 2, ACC2, col_alpha(ACC, 0));
        gfx_clip_pop();
        gfx_opacity_pop();
      }
      y += 3;
    }
    if (!ss) {
      y += 20;
      const char *stLn = loading_line(status);
      float stW = stPx > 25 ? text_width(stLn, stPx, 600, 0) : 0;
      if (stW > SB_W - 200) /* a long reason: smaller, never cut */
        stPx = (int)fmaxf(25, stPx * (SB_W - 200) / stW);
      xline_draw(&stX[0], stLn, SB_W / 2, y, stPx, P.failed ? RGB(0xff, 0xb9, 0xb9) : WHITE_A(168), SB_W - 200,
                 ALIGN_CENTER);
      if (psH)
        ps_layout(y + fmaxf(34, L25) + 24 * tdp());
    }
    if (bk < 1)
      gfx_opacity_pop();
  }
  if (form_touch() && !P.live && !P.closing && !P.ssOn)
    ps_draw();
  gfx_opacity_pop();
}
/* the subtitle style, read once while the settings stay as they are */
typedef struct {
  unsigned ser;
  int px, weight;
  uint32_t col, ol;
  float bo, op;
  int edge; /* SUBEDGE_ flags: what is drawn around the letters */
} SubStyle;
static const SubStyle *sub_style(void) {
  static SubStyle st;
  float opacity = SUB_OPS[op_idx()] / 100.0f;
  if (st.ser == store_serial() && st.ser && st.op == opacity)
    return &st;
  st.ser = store_serial();
  st.weight = subfont_weight();
  st.px = (int)(38 * SUB_SIZES[size_idx()] / 100.0f + 0.5f);
  st.col = hexcol(store_get("subsColor", "#ffffff"));
  st.ol = hexcol(store_get("subsOutlineColor", "#000000"));
  st.bo = subbg_alpha(bg_idx());
  st.edge = subedge_flags(store_get("subsEdge", "outline"));
  st.op = opacity;
  return &st;
}
/* subtitles below full opacity: the lines (outline, letters, box) go into one picture, made again only when what is
   shown changes, and that picture is shown see-through. At 100 % (the default) they are drawn straight, as before */
static unsigned sub_mix(unsigned h, unsigned v) {
  return (h ^ v) * 16777619u;
}
static int sub_layer_begin(const SubStyle *st, unsigned sig) {
  if (st->op >= 0.999f) {
    if (subLayer.t.fbo)
      gfx_layer_free(&subLayer);
    return -2; /* drawn straight */
  }
  sig = sub_mix(sub_mix(sig, st->ser), (unsigned)(P.subB.v * 4)); /* the style, and where the foot of the page is */
  int r = gfx_layer_begin(&subLayer, sig ? sig : 1);
  if (r < 0)
    gfx_opacity_push(st->op); /* (no offscreen drawing: a plain fade, the outline showing through the letters) */
  return r;
}
static void sub_layer_end(const SubStyle *st, int r) {
  if (r == -2)
    return;
  if (r < 0)
    gfx_opacity_pop();
  gfx_layer_end(&subLayer, st->op, 0, 0);
}
/* the cue list's index, made once per list: whether it runs in start order, and the latest end so far at each cue */
typedef struct {
  const Cue *c;
  int n;
  const char *t0, *t1;
  int sorted;
  unsigned gen, tg;
  double *maxE;
  int cap;
} CueIx;
static const CueIx *cue_ix(void) {
  static CueIx ix;
  int n = P.ncues;
  if (ix.c == P.cues && ix.n == n && n && ix.t0 == P.cues[0].t && ix.t1 == P.cues[n - 1].t && ix.tg == cueTimesGen)
    return &ix;
  ix.c = P.cues;
  ix.n = n;
  ix.t0 = n ? P.cues[0].t : NULL;
  ix.t1 = n ? P.cues[n - 1].t : NULL;
  ix.gen++;
  ix.tg = cueTimesGen;
  ix.sorted = 0;
  if (n > ix.cap) {
    double *m = realloc(ix.maxE, (size_t)n * sizeof *m);
    if (!m)
      return &ix;
    ix.maxE = m;
    ix.cap = n;
  }
  ix.sorted = 1;
  for (int i = 0; i < n; i++) {
    if (i && P.cues[i].s < P.cues[i - 1].s)
      ix.sorted = 0;
    ix.maxE[i] = i && ix.maxE[i - 1] > P.cues[i].e ? ix.maxE[i - 1] : P.cues[i].e;
  }
  return &ix;
}
/* one line of letters with the chosen edge (Settings > Subtitles > Text edge): the outline eight times around it, as it
   always was, and/or a drop shadow under it, both in the Outline colour */
static void sub_text(const char *s, float x, float y, int px, int weight, uint32_t col, uint32_t ol, int edge, int align) {
  if (edge & SUBEDGE_SHADOW) {
    float off[3][2], al[3];
    subedge_shadow(px, off, al);
    for (int i = 2; i >= 0; i--)
      text_draw(s, x + off[i][0], y + off[i][1], px, weight, col_alpha(ol, al[i]), 0, 0, align);
  }
  if (edge & SUBEDGE_OUTLINE)
    for (int d = 0; d < 8; d++) {
      static const float ox[8] = { -2, 2, 0, 0, -1, 1, -1, 1 }, oy[8] = { 0, 0, -2, 2, -1, 1, 1, -1 };
      text_draw(s, x + ox[d], y + oy[d], px, weight, ol, 0, 0, align);
    }
  text_draw(s, x, y, px, weight, col, 0, 0, align);
}
#define SUB_MAXW (SB_W * 0.9f) /* a longer line is broken into rows (ui/subwrap.h) */
#define SUB_ROWS 12
/* one of the file's own events; returns the rows it took */
static int draw_mkv_line(const MkvLine *l, float bx, float by, int px, int weight, uint32_t col, uint32_t ol, float bo,
                         int edge, int align) {
  float lh = px * 1.35f;
  char buf[1024];
  snprintf(buf, sizeof buf, "%s", l->t);
  const char *lp[SUB_ROWS + SUBWRAP_ROWS];
  int n = 0;
  char *tokenState = NULL;
  for (char *c = strtok_r(buf, "\n", &tokenState); c && n < SUB_ROWS; c = strtok_r(NULL, "\n", &tokenState))
    n += sub_wrap(c, SUB_MAXW, px, weight, lp + n);
  if (n > SUB_ROWS)
    n = SUB_ROWS;
  int an = l->an ? l->an : 2;
  float y = an >= 7   ? by
            : an >= 4 ? by - n * lh / 2
                      : by - n * lh; /* numpad: 7-9 hang from the point, 1-3 stand on it */
  if (l->color)
    col = 0xff000000u | (l->color & 0xffffff); /* a sign keeps its own colour */
  for (int i = 0; i < n; i++) {
    float tw = text_width(lp[i], px, weight, 0), x0 = align == ALIGN_CENTER  ? bx - tw / 2
                                                   : align == ALIGN_RIGHT ? bx - tw
                                                                          : bx;
    if (bo > 0)
      gfx_rrect(x0 - 16, y - 2, tw + 32, lh + 4, 8, BLACK_A((int)(bo * 255)));
    sub_text(lp[i], bx, y + (lh - text_line_height(px)) / 2, px, weight, col, ol, edge, align);
    y += lh;
  }
  return n;
}
static void draw_subs_lines(void) {
  float bottom = P.subB.v; /* the page's bottom: 8 %, above the controls (420), the seek bar with its time (276) and its
                              picture (424), or an open tray (62 %), gliding 0.3 s */
#if SB_PIP_APP
  if (plat_pip_on()) { /* the small window shows the picture alone: on it, never on the black beside it */
    float px, py, pw, ph;
    pic_rect(&px, &py, &pw, &ph);
    bottom = fmaxf(sub_rest(), SB_H - py - ph + ph * 0.05f);
  }
#endif
  if (asssubs_on()) {
    const char *hdr = hdr_sub_opacity();
    if (hdr)
      gfx_opacity_push(SUB_OPS[op_idx()] / 100.0f);
    asssubs_draw();
    if (hdr)
      gfx_opacity_pop();
    return;
  } /* styled (libass) */
  if (!strncmp(P.curSub, "emb:", 4) && SL.mkv && !SL.tv &&
      mkv) { /* the file's own lines (the TV draws them while it holds the track) */
    MkvLine ls[8];
    static char tb[4096];
    int n = mkv_lines_at(mkv, atoi(P.curSub + 4), video_time() - P.subDelay, ls, 8, tb, sizeof tb);
    if (!n)
      return;
    if (!SL.shown) {
      SL.shown = 1;
      fprintf(stderr, "[subs] first line on screen %.1f s after the choice: \"%.40s\"\n", now_() - SL.at, ls[0].t);
    }
    const SubStyle *sst = sub_style();
    int px = sst->px;
    uint32_t col = sst->col, ol = sst->ol;
    float bo = sst->bo;
    float lh = px * 1.35f, stackY = SB_H - bottom;
    PicRect pic = whole_rect();
    unsigned sig = sub_mix(2166136261u, (unsigned)(int)pic.w ^ (unsigned)(int)pic.h << 16);
    for (int i = 0; i < n; i++) {
      for (const char *c = ls[i].t; *c; c++)
        sig = sub_mix(sig, (unsigned char)*c);
      sig =
          sub_mix(sig, (unsigned)(int)(ls[i].x * 64) ^ (unsigned)(int)(ls[i].y * 64) << 12 ^ (unsigned)ls[i].an << 24);
      sig = sub_mix(sig, ls[i].color);
    }
    int lr = sub_layer_begin(sst, sig);
    for (int i = n - 1; i >= 0 && lr; i--) {
      const MkvLine *l = &ls[i];
      int an = l->an ? l->an : 2, al = an % 3 == 1 ? ALIGN_LEFT : an % 3 == 0 ? ALIGN_RIGHT : ALIGN_CENTER;
      if (l->x >= 0 && l->y >= 0)
        draw_mkv_line(l, fminf(fmaxf(pic.x + l->x / 100 * pic.w, SB_W * 0.02f), SB_W * 0.98f),
                      fminf(fmaxf(pic.y + l->y / 100 * pic.h, SB_H * 0.02f), SB_H * 0.98f), px, sst->weight, col, ol,
                      bo, sst->edge, al); /* placed by the file */
      else if (an >= 7)
        draw_mkv_line(l,
                      al == ALIGN_LEFT    ? 80
                      : al == ALIGN_RIGHT ? SB_W - 80
                                          : SB_W / 2,
                      70, px, sst->weight, col, ol, bo, sst->edge, al);
      else if (an >= 4)
        draw_mkv_line(l,
                      al == ALIGN_LEFT    ? 80
                      : al == ALIGN_RIGHT ? SB_W - 80
                                          : SB_W / 2,
                      SB_H / 2, px, sst->weight, col, ol, bo, sst->edge, al);
      else
        stackY -= lh * draw_mkv_line(l,
                                     al == ALIGN_LEFT    ? 80
                                     : al == ALIGN_RIGHT ? SB_W - 80
                                                         : SB_W / 2,
                                     stackY, px, sst->weight, col, ol, bo, sst->edge, al);
    } /* the dialogue stacks up from the bottom */
    sub_layer_end(sst, lr);
    return;
  }
  if (!P.ncues || !strncmp(P.curSub, "emb", 3))
    return;
  double t = video_time() - P.subDelay;
  const Cue *show[2];
  int ns = 0;
  const CueIx *ix = cue_ix();
  if (!ix->sorted) {
    for (int i = 0; i < P.ncues; i++)
      if (t >= P.cues[i].s && t <= P.cues[i].e) {
        if (ns < 2)
          show[ns++] = &P.cues[i];
        else {
          show[0] = show[1];
          show[1] = &P.cues[i];
        }
      }
  } else { /* the last two cues showing at t: those starting by t (a binary search), back from there while an earlier
              one can still last until t */
    int lo = 0, hi = P.ncues;
    while (lo < hi) {
      int mid = (lo + hi) / 2;
      if (P.cues[mid].s <= t)
        lo = mid + 1;
      else
        hi = mid;
    }
    const Cue *f[2];
    int nf = 0;
    for (int i = lo - 1; i >= 0 && nf < 2; i--) {
      if (ix->maxE[i] < t)
        break;
      if (t >= P.cues[i].s && t <= P.cues[i].e)
        f[nf++] = &P.cues[i];
    }
    if (nf == 2) {
      show[0] = f[1];
      show[1] = f[0];
      ns = 2;
    } else if (nf == 1) {
      show[0] = f[0];
      ns = 1;
    }
  }
  if (!ns)
    return;
  if (!SL.shown) {
    SL.shown = 1;
    fprintf(stderr, "[subs] first line on screen %.1f s after the choice: \"%.40s\"\n", now_() - SL.at, show[0]->t);
  }
  const SubStyle *st = sub_style();
  int px = st->px;
  uint32_t col = st->col, ol = st->ol;
  float bo = st->bo;
  float lh = px * 1.35f;
  /* the shown cues' lines, split and measured once while they stay up */
  static struct {
    const Cue *a, *b;
    unsigned gen;
    int px, weight, lines;
    char buf[4096 + SUBWRAP_ROWS * SUB_ROWS];
    char *lp[SUB_ROWS];
    float mw, w;
  } SC;
  const Cue *ca = show[0], *cb = ns > 1 ? show[1] : NULL;
  if (SC.a != ca || SC.b != cb || SC.gen != ix->gen || SC.px != px || SC.weight != st->weight || SC.w != SB_W) {
    SC.a = ca;
    SC.b = cb;
    SC.gen = ix->gen;
    SC.px = px;
    SC.weight = st->weight;
    SC.w = SB_W;
    char all[4096] = "";
    for (int i = 0; i < ns; i++) {
      size_t l = strlen(all);
      snprintf(all + l, sizeof all - l, "%s%s", i ? "\n" : "", show[i]->t);
    }
    SC.lines = 0;
    char *tokenState = NULL, *to = SC.buf;
    for (char *c = strtok_r(all, "\n", &tokenState); c; c = strtok_r(NULL, "\n", &tokenState)) {
      const char *rows[SUBWRAP_ROWS];
      int n = sub_wrap(c, SUB_MAXW, px, st->weight, rows);
      for (int i = 0; i < n && SC.lines < SUB_ROWS; i++) {
        size_t l = strlen(rows[i]) + 1;
        if (l > (size_t)(SC.buf + sizeof SC.buf - to))
          break;
        SC.lp[SC.lines++] = memcpy(to, rows[i], l);
        to += l;
      }
    }
    SC.mw = 0;
    for (int i = 0; i < SC.lines; i++)
      SC.mw = fmaxf(SC.mw, text_width(SC.lp[i], px, st->weight, 0));
  }
  int lines = SC.lines;
  char **lp = SC.lp;
  float y = SB_H - bottom - lines * lh;
  int lr = sub_layer_begin(
      st, sub_mix(sub_mix(sub_mix((unsigned)(uintptr_t)SC.a, (unsigned)(uintptr_t)SC.b), SC.gen), (unsigned)px));
  if (!lr)
    lines = 0; /* (the picture already holds these lines) */
  if (bo > 0 && lines) {
    float mw = SC.mw;
    gfx_rrect(SB_W / 2 - mw / 2 - 16, y - 2, mw + 32, lines * lh + 4, 8, BLACK_A((int)(bo * 255)));
  } /* one box around the lines, as the page's span */
  for (int i = 0; i < lines; i++) {
    sub_text(lp[i], SB_W / 2, y + (lh - text_line_height(px)) / 2, px, st->weight, col, ol, st->edge, ALIGN_CENTER);
    y += lh;
  }
  sub_layer_end(st, lr);
}
static void draw_subs(void) {
  float a = src_tray() ? 1 - P.tray.openA.v : 1; /* (the list of sources lies where the lines would be) */
  if (a <= 0.01f)
    return;
  if (a < 1)
    gfx_opacity_push(a);
  draw_subs_lines();
  if (a < 1)
    gfx_opacity_pop();
}
/* the CC button of a trailer: the subtitles icon, and when they are off a slash drawn from its top-left (0.26 s) with a
 * gap cut around it */
static void cc_icon(float x, float y, float sz, uint32_t col, uint32_t gap) {
  float k = P.ccS.v, u = sz / 24;
  icon_draw("p_subs", x, y, sz, col_alpha(col, k > 0.5f && col == WHITE_A(255) ? 0.8f : 1));
  if (k <= 0.001f)
    return;
  float g = (2.6f + 17.68f * k) * u;
  gfx_clip_push(x, y, g, g);
  icon_draw("p_ccgap", x, y, sz, gap);
  gfx_clip_pop();
  float c = (3.4f + 17.68f * k + 1) * u;
  gfx_clip_push(x, y, c, c);
  icon_draw("p_ccslash", x, y, sz, col);
  gfx_clip_pop();
}
/* the Mac's title: small, top left: the name, then "S1:E2 · episode" or the year, the genre and the addon, then the
   stream's facts (resolution, HDR, audio) in one line */
static void mac_title(float a) {
  const float x = 48, y0 = 44;
  char line2[240] = "", line3[240] = "";
  if (P.isTrailer)
    snprintf(line2, sizeof line2, "%s", trailer_name());
  else if (P.episode > 0) {
    if (P.season >= 0)
      snprintf(line2, sizeof line2, "%s%s%s", Tep(P.season, P.episode, ":"), P.epTitle[0] ? " · " : "", P.epTitle);
    else
      snprintf(line2, sizeof line2, "%s%s%s", Tep(-1, P.episode, ""), P.epTitle[0] ? " · " : "", P.epTitle);
  } else if (live_tv()) {
    char ago[20];
    live_ago(P.lw.behind, ago, sizeof ago);
    snprintf(line2, sizeof line2, "%s%s%s", P.lw.behind > 0 ? ago : T("LIVE"), P.on.title[0] ? " · " : "", P.on.title);
  } else {
    const char *y = P.year, *g = P.genre[0] ? T(P.genre) : "";
    snprintf(line2, sizeof line2, "%s%s%s", y, y[0] && g[0] ? " · " : "", g);
  }
  for (int i = 0; i < P.nchip; i++) {
    if (P.chip[i].sep || !P.chip[i].t[0])
      continue;
    size_t n = strlen(line3);
    snprintf(line3 + n, sizeof line3 - n, "%s%s", n ? "  ·  " : "", P.chip[i].t);
  }
  gfx_opacity_push(a);
  float y = y0, wide = fmaxf(text_width(P.name, 34, 800, 0),
                             fmaxf(text_width(line2, 24, 600, 0), text_width(line3, 20, 500, 0)));
  top_by(x + fminf(wide, 900), MAC_TITLE_BOT - 12, a);
  txt_sh(P.name, x, y, 34, 800, WHITE_A(255), 0, 900, ALIGN_LEFT, 153);
  y += text_line_height(34);
  if (line2[0]) {
    txt_sh(line2, x, y + 2, 24, 600, WHITE_A(210), 0, 900, ALIGN_LEFT, 128);
    y += text_line_height(24) + 2;
  }
  if (line3[0])
    txt_sh(line3, x, y + 4, 20, 500, WHITE_A(160), 0, 900, ALIGN_LEFT, 128);
  gfx_opacity_pop();
}
#define CARD_H_MAX 540.0f /* the next episode's card, two lines of its story included */
static int ph_forward_in(float x, float y, float w, float h);
static void draw_osd(void) {
  {
    float t = (float)now_();
    lglass_light(0.018f * sinf(t * 0.157f) + 0.012f * sinf(t * 0.263f + 1.3f) + 0.008f * sinf(t * 0.411f + 4.1f));
  } /* the glass's light wandering, slowly and a little */
  const OsdGeom og = osd_geom();
  float W = SB_W, H = SB_H, bx = og.bx, rowTop = og.rowTop, L25 = og.barL, barTop = og.barTop, trkC = barTop + L25 / 2,
        ttlBot = barTop - 32;
  (void)rowTop;
  bake();
  /* the shades: the bottom for the controls, the top for the clock, the vignette when paused */
  if (form_touch())
    ph_shades();
  if (!form_touch() && P.dim.v > 0.001f) {
    gfx_opacity_push(P.dim.v);
    if (MAC_UI) /* (the panel carries the controls: a light shade under it, not the TV's deep one) */
      gfx_rrect_v(0, H * 0.62f, W, H * 0.38f, 0, BLACK_A(0), BLACK_A(150));
    else {
      gfx_rrect_v(0, H * 0.44f, W, H * 0.56f * 0.54f, 0, BLACK_A(0), BLACK_A(140));
      gfx_rrect_v(0, H * 0.44f + H * 0.56f * 0.54f, W, H * 0.56f * 0.46f, 0, BLACK_A(140), BLACK_A(224));
    }
    gfx_opacity_pop();
  }
  if (!form_touch() && P.dimT.v > 0.001f) {
    gfx_opacity_push(P.dimT.v);
    gfx_rrect_v(0, 0, W, MAC_UI ? 200 : 240, 0, BLACK_A(MAC_UI ? 170 : 140), BLACK_A(0));
    gfx_opacity_pop();
  }
  if (P.vig.v > 0.001f)
    gfx_alpha_tex(vigTex, 0, 0, W, H, BLACK_A((int)(255 * P.vig.v)));
#if SB_PIP
  if (video_pip() && P.live &&
      P.phA.v < 0.99f) { /* the picture is in the small window: where it went, between the controls */
    float d = tdp();
    gfx_opacity_push(1 - P.phA.v);
    icon_draw("ph_pip", W / 2 - 20 * d, H / 2 - 44 * d, 40 * d, WHITE_A(150));
    text_draw(T("Playing in Picture in Picture"), W / 2, H / 2 + 8 * d, (int)(15 * d + 0.5f), 500, WHITE_A(150), 0,
              W - 80 * d, ALIGN_CENTER);
    gfx_opacity_pop();
  }
#endif
  text_zoom_hold(1); /* (subtitles keep their own size, whatever the Text size) */
#if SB_PIP
  if (!video_pip()) /* (in the window with the picture) */
#endif
    draw_subs();
  text_zoom_hold(0);
  /* buffering: a quarter of the ring turning */
  if (P.bufA.v > 0.001f) {
    gfx_opacity_push(P.bufA.v);
    float cx = W / 2, cy = form_touch() ? H / 2 - 6 * tdp() : H / 2 - 62 + 40; /* (a phone: where play / pause is) */
    gfx_ring(cx - 40, cy - 40, 80, 80, 40, 5, WHITE_A(36));
    float ph = clock_ph(0.9) * 6.2832f;
    for (int i = 0; i <= 20; i++) {
      float an = ph - 2.356f + 1.5708f * i / 20;
      gfx_circle(cx + cosf(an) * 37.5f, cy + sinf(an) * 37.5f, 2.5f, ACC2);
    }
    xline_draw(&stX[1], status, cx, cy + 40 + 22, 24, WHITE_A(204), 0, ALIGN_CENTER);
    gfx_opacity_pop();
  }
  /* top left, as the film starts, for 6 s (under the peers chip while the controls show it): one glass pill like the
     peers chip, the age in a small accent badge, then what for, each with three small dots for how much; the reasons
     come in one after the other */
  if (P.pgA.v > 0.001f) {
    float x = (MAC_UI ? 48 : 72) + P.pgY.v, y = (MAC_UI ? MAC_TITLE_BOT : 52) + (46 + 14) * P.p2pA.v, h = 52,
          t = (float)(now_() - P.pg.at);
    if (form_touch()) { /* a phone: under the title line, the sides' width in from the edge */
      x = 40 * tdp() + P.pgY.v;
      y = (12 + 52 * P.phA.v) * tdp() + (46 + 14) * P.p2pA.v;
    }
    char ag[40];
    if (P.pg.age > 0)
      snprintf(ag, sizeof ag, "%d+", P.pg.age);
    else
      snprintf(ag, sizeof ag, "%s", T("All ages"));
    static float nw[PG_CATS];
    static unsigned lg;
    if (lg != i18n_gen() || !nw[0]) {
      lg = i18n_gen();
      for (int c = 0; c < PG_CATS; c++)
        nw[c] = text_width(parental_cat_name(c), 22, 600, 0);
    }
    float bw = text_width(ag, 25, 800, 0) + 22, /* (the age a step above the rest) */ w = 9 + bw + 16;
    for (int i = 0; i < P.pg.g.n; i++)
      w += nw[P.pg.g.cat[i]] + 9 + 2 * 10 + 7 + (i + 1 < P.pg.g.n ? 20 : 18);
    if (!P.pg.g.n)
      w = 9 + bw + 9; /* (the age alone) */
    top_by(x + w, y + h, P.pgA.v);
    gfx_opacity_push(P.pgA.v);
    lglass_shell(x, y, w, h, h / 2, RGBA(10, 12, 22, 150), 1);
    float bx = x + 7, by = y + 7;
    gfx_rrect(bx, by, bw, h - 14, (h - 14) / 2, acc_a(0.35f));
    text_draw(ag, bx + bw / 2, by + (h - 14 - text_line_height(25)) / 2, 25, 800, WHITE_A(255), 0, 0, ALIGN_CENTER);
    float rx = bx + bw + 16, ry = y + (h - text_line_height(22)) / 2, cy = y + h / 2;
    for (int i = 0; i < P.pg.g.n; i++) {
      float k = (t - 0.25f - i * 0.12f) / 0.35f;
      k = k < 0 ? 0 : k > 1 ? 1 : k;
      k = 1 - (1 - k) * (1 - k);
      int c = P.pg.g.cat[i], lv = P.pg.g.lvl[i];
      if (k > 0.004f) {
        gfx_opacity_push(k);
        text_draw(parental_cat_name(c), rx, ry, 22, 600, WHITE_A(225), 0, 0, ALIGN_LEFT);
        for (int d = 0; d < 3; d++)
          gfx_circle(rx + nw[c] + 9 + 3.5f + d * 10, cy, 3.5f,
                     d < lv ? (lv == PG_SEVERE ? RGB(0xf0, 0xb9, 0x4a) : WHITE_A(220)) : WHITE_A(55));
        gfx_opacity_pop();
      }
      rx += nw[c] + 9 + 2 * 10 + 7 + 20;
    }
    gfx_opacity_pop();
  }
  /* top left, with the controls: a P2P stream's peers and speed */
  if (P.p2pA.v > 0.001f) {
    gfx_opacity_push(P.p2pA.v);
    static TMemo p2W;
    float tw = tm_width(&p2W, P.p2pLine, 24, 600, 0), w = 16 + 10 + 12 + tw + 20 + 4;
    float cx0 = form_touch() ? 40 * tdp() : 72, cy0 = form_touch() ? (12 + 52 * P.phA.v) * tdp() : 52;
    if (MAC_UI) { /* the Mac's title is at the top left: the chip goes under it */
      cx0 = 48;
      cy0 = MAC_TITLE_BOT;
    }
    lglass_shell(cx0, cy0, w, 46, 23, RGBA(10, 12, 22, 150), 1);
    gfx_circle(cx0 + 2 + 16 + 5, cy0 + 23, 5, RGB(0x4a, 0xde, 0x80));
    xline_draw(&stX[2], P.p2pLine, cx0 + 2 + 16 + 10 + 12, cy0 + (46 - text_line_height(24)) / 2, 24, WHITE_A(255), 0,
               ALIGN_LEFT);
    gfx_opacity_pop();
  }
  /* top right: the clock, the pages' own (a new minute: only its changed digits crossfade), and when it ends */
  if (!form_touch() && P.topR.v > 0.001f) {
    gfx_opacity_push(P.topR.v);
    gfx_offset_push(0, P.topY.v);
    float fsR =
        app_fs_button(W - 38, 46 + text_line_height(38) /
                                       2); /* (Windows: the fullscreen button in the corner, the clock left of it) */
    if (fsR > 0) /* a desktop: the mini player's beside it */
      fsR += app_mini_button(W - 38 - fsR, 46 + text_line_height(38) / 2);
    app_clock_draw(W - 64 - fsR, 46, 1);
    int live = live_tv(); /* (a channel: the programme's end) */
    double d = live ? P.on.stop : dur();
    if (d > 0) {
      time_t t = live ? P.on.stop : time(NULL) + (time_t)((d - video_time()) / speed_chosen());
      static char s[64];
      static long sMin = -1;
      static unsigned sLg; /* made again when its minute or the language changes */
      if ((long)(t / 60) != sMin || sLg != i18n_gen()) {
        sMin = (long)(t / 60);
        sLg = i18n_gen();
        struct tm tm;
        localtime_r(&t, &tm);
        char e[16];
        clock_hm(e, sizeof e, tm.tm_hour, tm.tm_min);
        snprintf(s, sizeof s, "%s", T1("Ends at {t}", "t", e));
        text_upper(s, sizeof s);
      }
      txt_sh(s, W - 64 - fsR, 46 + text_line_height(38) / 2 + 38 + 14, 20, 600, WHITE_A(178), 1.6f, 0, ALIGN_RIGHT,
             128);
    } /* a quiet line just under the clock's glass, in line with the time */
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  /* bottom left: the title's art, S:E and its name, the info chips, year · genre · via addon (laid out from the bar up)
   */
  if (MAC_UI && P.ttlA.v > 0.001f) /* the Mac: the title small, at the top left */
    mac_title(P.ttlA.v);
  if (!form_touch() && !MAC_UI && P.ttlA.v > 0.001f) {
    gfx_opacity_push(P.ttlA.v);
    gfx_offset_push(P.ttlX.v, P.ttlY.v);
    static char viaSrc[96], mt2[96];
    static unsigned viaLg; /* "via addon": made when the addon or the language changes */
    if (viaLg != i18n_gen() || strcmp(viaSrc, P.saddon)) {
      viaLg = i18n_gen();
      snprintf(viaSrc, sizeof viaSrc, "%s", P.saddon);
      char via[120];
      snprintf(via, sizeof via, "%s", P.saddon);
      char *v = via;
      while (*v && !isalnum((unsigned char)*v))
        v++;
      snprintf(mt2, sizeof mt2, "%s", *v ? T1("via {a}", "a", v) : "");
    }
    const char *mt[3] = { P.isTrailer ? "" : P.year, P.isTrailer || !P.genre[0] ? "" : T(P.genre),
                          P.isTrailer || !mt2[0] || kids_restricted() || one_source() ? ""
                                                                                      : mt2 }; /* (an addon's name) */
    int hasMt = mt[0][0] || mt[1][0] || mt[2][0], live = live_tv(),
        hasSe = P.isTrailer || P.episode > 0 || live; /* (an anime episode: "E5", no season) */
    float L30 = text_line_height(30);
    float y = ttlBot, mtTop = 0, infTop = 0, seTop = 0;
    if (hasMt) {
      mtTop = y - L25;
      y = mtTop - 14;
    }
    if (P.nchip) {
      infTop = y - 46;
      y = infTop - 18;
    }
    if (hasSe) {
      seTop = y - 36;
      y = seTop - 18;
    }
    float lw, lh;
    GLuint t = logo_fit(560, 170, &lw, &lh);
    int nm = name_shown(t), nl = 0;
    static TMemo nmW;
    if (nm) {
      nl = tm_wrap(&nmW, P.name, 1100, 3, 60, 800, -1);
      lh = nl * 60 * 1.05f;
    }
    float lgTop = y - lh;
    if (P.pzA.v > 0.001f) {
      static UMemo pzU;
      static double at;
      static char line[160], in[24];
      if (now_() - at >= 1 || now_() < at) { /* and how much is loaded meanwhile */
        double s = ahead_sec();
        at = now_();
        snprintf(in, sizeof in, "%.0f", s >= 60 ? floor(s / 60) : floor(s));
        snprintf(line, sizeof line, "%s%s%s", T("Paused"), s < 1 ? "" : " \xc2\xb7 ",
                 s < 1 ? "" : T1(s >= 60 ? "{n} min ready" : "{n} s ready", "n", in));
      }
      const char *pz = um_upper(&pzU, line);
      text_draw(pz, bx, lgTop - 40, 24, 700, WHITE_A((int)(199 * P.pzA.v)), 6, 0, ALIGN_LEFT);
    }

    if (t) {
      char sk[80];
      snprintf(sk, sizeof sk, "logo:%s", P.id);
      sx_image(sk, t, bx, lgTop, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1);
    } else if (nm)
      text_draw_wrapped(P.name, bx, lgTop, 1100, 3, 60, 800, WHITE_A((int)(255 * kf(P.nameAt, .45f, C_LGIN, 0))), -1,
                        ALIGN_LEFT, 60 * 1.05f);
    if (hasSe) {
      float ty = seTop + (36 - L30) / 2;
      if (P.isTrailer) {
        static UMemo tgU;
        const char *tg = um_upper(&tgU, trailer_name());
        text_draw(tg, bx, seTop + (36 - text_line_height(22)) / 2, 22, 700, ACC2, 6, 0, ALIGN_LEFT);
      } else if (live) { /* live or how far behind it, then the programme on */
        int late = P.lw.behind > 0;
        char ago[20];
        live_ago(P.lw.behind, ago, sizeof ago);
        gfx_circle(bx + 8, seTop + 18, 8, late ? WHITE_A(120) : RGB(0xef, 0x44, 0x44));
        float w = 28 + txt_sh(late ? ago : T("LIVE"), bx + 28, ty, 30, 800, WHITE_A(255), 0.5f, 0, ALIGN_LEFT, 153);
        if (P.on.title[0]) {
          gfx_circle(bx + w + 16 + 3.5f, seTop + 18, 3.5f, ACC2);
          txt_sh(P.on.title, bx + w + 16 + 7 + 16, ty, 30, 700, WHITE_A(255), 0, 1000, ALIGN_LEFT, 153);
        }
      } else {
        char se[16];
        if (P.season >= 0)
          snprintf(se, sizeof se, "%s", Tep(P.season, P.episode, ":"));
        else
          snprintf(se, sizeof se, "%s", Tep(-1, P.episode, ""));
        float w = txt_sh(se, bx, ty, 30, 800, WHITE_A(255), 0.5f, 0, ALIGN_LEFT, 153);
        if (P.epTitle[0]) {
          gfx_circle(bx + w + 16 + 3.5f, seTop + 18, 3.5f, ACC2);
          txt_sh(P.epTitle, bx + w + 16 + 7 + 16, ty, 30, 700, WHITE_A(255), 0, 1000, ALIGN_LEFT, 153);
        }
      }
    }
    if (P.nchip) {
      float cx = bx, L24 = text_line_height(24);
      for (int i = 0; i < P.nchip; i++) {
        float k = kf(P.chip[i].at, .42f, C_OUT, P.chip[i].delay);
        if (P.chip[i].at && now_() - P.chip[i].at < P.chip[i].delay)
          k = 0; /* the entrance keeps its first frame through the delay */
        if (P.chip[i].sep) {
          cx += 4;
          gfx_rect(cx, infTop + 6 + 8 * (1 - k), 2, 34, WHITE_A((int)(115 * k)));
          cx += 2 + 16;
          continue;
        }
        static TMemo chW[8];
        int b = P.chip[i].bold;
        float tw = tm_width(&chW[i], P.chip[i].t, 24, b ? 800 : 600, b ? 0.5f : 0), cy = infTop + 8 * (1 - k);
        float xk = P.chip[i].xAt ? clampf((float)((now_() - P.chip[i].xAt) / 0.26), 0, 1) : 1;
        xk = 1 - (1 - xk) * (1 - xk) * (1 - xk);
        if (xk >= 1)
          P.chip[i].xAt = 0; /* its words changing */
        if (xk < 1)
          tw = P.chip[i].oldW + (tw - P.chip[i].oldW) * xk;
        float w = 40 + tw + (P.chip[i].icon ? 36 : 0);
        if (k > 0.001f) {
          gfx_opacity_push(k);
          gfx_rrect(cx, cy, w, 46, 23, RGBA(10, 12, 22, 140));
          gfx_ring(cx, cy, w, 46, 23, 2, WHITE_A(56));
          float tx = cx + 20, ty = cy + (46 - L24) / 2;
          if (P.chip[i].icon) {
            icon_draw(P.chip[i].icon, tx, cy + 10, 26, WHITE_A(230));
            tx += 36;
          }
          if (xk < 1) {
            gfx_clip_push(cx, cy, w, 46);
            text_draw(P.chip[i].old, tx, ty - 6 * xk, 24, b ? 800 : 600, WHITE_A((int)(255 * (1 - xk))), b ? 0.5f : 0,
                      0, ALIGN_LEFT);
            text_draw(P.chip[i].t, tx, ty + 6 * (1 - xk), 24, b ? 800 : 600, WHITE_A((int)(255 * xk)), b ? 0.5f : 0, 0,
                      ALIGN_LEFT);
            gfx_clip_pop();
          } else
            text_draw(P.chip[i].t, tx, ty, 24, b ? 800 : 600, WHITE_A(255), b ? 0.5f : 0, 0, ALIGN_LEFT);
          gfx_opacity_pop();
        }
        cx += w + 12;
      }
    }
    if (hasMt) {
      float x = bx;
      int any = 0;
      static TMemo dotW;
      float bw = tm_width(&dotW, "•", 25, 400, 0);
      for (int i = 0; i < 3; i++) {
        if (!mt[i][0])
          continue;
        if (any) {
          txt_sh("•", x + 14, mtTop, 25, 400, WHITE_A(128), 0, 0, ALIGN_LEFT, 128);
          x += 14 + bw + 14;
        }
        x += txt_sh(mt[i], x, mtTop, 25, 500, WHITE_A(191), 0, 0, ALIGN_LEFT, 128);
        any = 1;
      }
    }
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  if (MAC_UI && fmaxf(P.barA.v, P.btnA.v) > 0.001f) { /* the Mac's panel, which the bar and the buttons sit in */
    gfx_opacity_push(fmaxf(P.barA.v, P.btnA.v));
    gfx_offset_push(0, P.btnY.v);
    lglass_shell(og.px, og.py, og.pw, og.ph, 30, RGBA(16, 16, 24, 150), 1);
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  /* the bar: time, buffered, the intro / recap / credits marks, the progress, the knob, the pointer's time and the seek
   * pill */
  if (!form_touch() && P.barA.v > 0.001f && bar_shown()) {
    gfx_opacity_push(P.barA.v);
    gfx_offset_push(0, P.barY.v);
    double d = dur();
    double t = P.seekT >= 0 ? P.seekT : video_time();
    float p = d > 0 ? (float)(t / d) : 0;
    if (p < 0)
      p = 0;
    if (p > 1)
      p = 1;
    char c1[24], c2[40];
    fmt_time(t, c1, sizeof c1);
    live_ago(d - t, c2, sizeof c2);
    int live = live_tv();
    if (live)
      p = live_line(t, c1, sizeof c1, c2, sizeof c2);
    int f = P.mode == 1 && P.row == 1, sk = P.skOn;
    int hov = MAC_UI && P.hvOn; /* the pointer on the bar: the track thickens, as a Mac's slider does */
    float th = MAC_UI ? (f || sk || hov ? 8 : 5) : f || sk ? 10 : 6;
    float tx = og.tx, tw = og.tw, ty = trkC - th / 2;
    text_draw(c1, og.timeL, barTop, og.tsz, 600, WHITE_A(255), 0, 0, ALIGN_LEFT);
    text_draw(c2, og.timeR, barTop, og.tsz, 600, WHITE_A(184), 0, live ? tx - og.timeL - 12 : 0, ALIGN_RIGHT);
    gfx_rrect(tx, ty, tw, th, 3, WHITE_A(51));
    float be = d > 0 && !live ? (float)(video_buffered_end() / d) : 0;
    if (be > p)
      gfx_rrect(tx, ty, tw * (be > 1 ? 1 : be), th, 3, WHITE_A(66));
    if (P.skipsOk && d > 0) {
      struct {
        int has;
        double s, e;
      } segs[3] = { { P.intro.has, P.intro.s, P.intro.e },
                    { P.recap.has, P.recap.s, P.recap.e },
                    { P.outro.has, P.outro.s, P.outro.e } };
      for (int i = 0; i < 3; i++)
        if (segs[i].has) {
          float a = (float)(segs[i].s / d), w = (float)((segs[i].e - segs[i].s) / d);
          if (w < 0.004f)
            w = 0.004f;
          gfx_rrect(tx + tw * a, ty, tw * w, th, 3, WHITE_A(128));
        }
    }
    gfx_rrect_h(tx, ty, tw * p, th, 3, ACC, ACC2);
    float kx = tx + roundf(tw * p);
    if (P.knA.v > 0.001f && (d > 0 || !live)) {
      gfx_opacity_push(P.knA.v);
      if (MAC_UI)
        gfx_circle(kx, trkC, f || sk || hov ? 10 : 7, WHITE_A(255));
      else if (f || sk) {
        gfx_circle(kx, trkC, 22, acc_a(0.5f));
        gfx_circle(kx, trkC, 15, WHITE_A(255));
      } else
        gfx_circle(kx, trkC, 9, WHITE_A(255));
      gfx_opacity_pop();
    }
    if (d > 0 && (P.seekT >= 0 || P.hvOn))
      preview_draw(P.seekT >= 0 ? kx : tx + tw * P.hvP, ty - 92, 224);
    if (P.hvA.v > 0.001f && d > 0) {
      char ht[24];
      fmt_time(P.hvP * d, ht, sizeof ht);
      if (live)
        live_ago((1 - P.hvP) * d, ht, sizeof ht);
      float bw = text_width(ht, 24, 700, 0) + 28, bh = 14 + text_line_height(24),
            bx2 = tx + roundf(tw * P.hvP) - bw / 2, by2 = ty + th - 26 - bh;
      gfx_opacity_push(P.hvA.v);
      gfx_rrect(bx2, by2, bw, bh, 12, RGBA(14, 12, 22, 219));
      gfx_ring(bx2, by2, bw, bh, 12, 1, WHITE_A(36));
      text_draw(ht, bx2 + 14, by2 + 7, 24, 700, WHITE_A(255), 0, 0, ALIGN_LEFT);
      gfx_opacity_pop();
    }
    if (P.skA.v > 0.001f &&
        P.seekTxt[0]) { /* the pill rises and grows from the knob; the number rolls the way it moved */
      float pw = roll_layout(P.seekTxt, P.seekDir) + 32, ph = 12 + L25, pb = ty + th - 34, s = .88f + .12f * P.skS.v;
      gfx_opacity_push(P.skA.v);
      gfx_scale_push(s, s, kx, pb);
      gfx_offset_push(0, 10 * (1 - P.skS.v));
      gfx_rrect(kx - pw / 2, pb - ph, pw, ph, 20, RGBA(18, 15, 26, 199));
      gfx_ring(kx - pw / 2, pb - ph, pw, ph, 20, 1, WHITE_A(31));
      gfx_clip_push(kx - pw / 2, pb - ph, pw, ph);
      roll_draw(kx, pb - ph + 6, L25, WHITE_A(240));
      gfx_clip_pop();
      gfx_offset_pop();
      gfx_scale_pop();
      gfx_opacity_pop();
    }
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  /* the buttons: one accent pill slides under the focused one and its name fades in */
  if (!form_touch() && P.btnA.v > 0.001f) {
    gfx_opacity_push(P.btnA.v);
    gfx_offset_push(nudge_x(&P.nudge) * (P.mode == 1 && P.row == 0), P.btnY.v);
    int fi = P.mode == 1 && P.row == 0 ? P.bIdx : -1;
    if (P.mode == 2 && P.tray.kind) {
      int ak = P.tray.kind < 0 ? -P.tray.kind : P.tray.kind;
      fi = btn_index(ak == 1 || ak == 5 ? "eps" : ak == 2 ? "src" : ak == 3 ? "aud" : ak == 6 ? "party" : "subs");
    }
    float fa = P.focA.v * fminf(1, kf(P.focFadeAt, .24f, C_EASE, 0));
    {
      static float sv, lx;
      lglass_stretch(&sv, &lx, P.focX.v,
                     app_dt()); /* the lit button: accent glass that stretches as it glides and settles round */
      if (fa > 0.001f && MAC_UI) /* the Mac: a soft round highlight behind the button under the pointer or the keys */
        gfx_rrect(P.focX.v, P.focY.v, P.focW.v, P.focH.v, P.focH.v / 2, WHITE_A((int)(46 * fa)));
      else if (fa > 0.001f) {
        float w0 = P.focW.v, h0 = P.focH.v, sw = w0 * (1 + 0.16f * sv), sh = h0 * (1 - 0.08f * sv),
              px = P.focX.v + w0 / 2 - sw / 2, py = P.focY.v + h0 / 2 - sh / 2;
        lglass_accent(px, py, sw, sh, sh / 2, fa);
      }
    }
    if (MAC_UI && P.tipA.v > 0.001f && P.tip[0]) { /* the button's name in a tooltip over it */
      float tw2 = text_width(P.tip, 20, 600, 0) + 28, th2 = 12 + text_line_height(20), tcx = P.focX.v + P.focW.v / 2,
            tx2 = clampf(tcx - tw2 / 2, 12, W - 12 - tw2), ty2 = P.focY.v - 12 - th2;
      gfx_opacity_push(P.tipA.v);
      gfx_rrect(tx2, ty2, tw2, th2, 10, RGBA(14, 12, 22, 226));
      gfx_ring(tx2, ty2, tw2, th2, 10, 1, WHITE_A(36));
      text_draw(P.tip, tx2 + 14, ty2 + 6, 20, 600, WHITE_A(240), 0, 0, ALIGN_LEFT);
      gfx_opacity_pop();
    } else if (P.tipA.v > 0.001f && P.tip[0]) {
      float ta = P.tipA.v * (P.tipAt && now_() - P.tipAt < .08 ? 0 : fminf(1, kf(P.tipAt, .3f, C_EASE, .08f)));
      int cyc = fi >= 0 && !strcmp(P.btns[fi].id, "asp") &&
                !strcmp(P.tip, P.btns[fi].lb); /* a button that cycles: one dot per choice under its name, the lit one
                                                  gliding on each press */
      if (cyc) { /* the name and its dots centred together in the pill's open part, whatever the name's length */
        float cx = P.focX.v + 70 + (P.focW.v - 70 - 24) / 2;
        int ai = !strcmp(P.aspect, "fill") ? 1 : !strcmp(P.aspect, "zoom") ? 2 : 0;
        text_draw(P.tip, cx, P.focY.v + 38 - text_line_height(24) / 2.0f - 8, 24, 700, col_alpha(ACC_FG, ta), 0, 0,
                  ALIGN_CENTER);
        cycle_dots(0, 3, ai, cx, P.focY.v + 38 + text_line_height(24) / 2.0f + 2, 11, 2.5f, col_alpha(ACC_FG, .3f * ta),
                   col_alpha(ACC_FG, ta), 0);
      } else
        text_draw(P.tip, P.focX.v + 70, P.focY.v + 38 - text_line_height(24) / 2.0f, 24, 700, col_alpha(ACC_FG, ta), 0,
                  0, ALIGN_LEFT);
    }
    for (int i = 0; i < P.nbtn; i++) {
      float sz = P.btns[i].w, x = P.btns[i].x, y = P.btns[i].y;
      int f = i == fi;
      if (!f && !MAC_UI)
        lglass_shell(x, y, sz, sz, sz / 2, RGBA(16, 16, 24, 90), 0.85f); /* glass at rest */
      float isz = P.btns[i].big ? 48 : 34;
      if (MAC_UI)
        isz = P.btns[i].big ? 38 : 28;
      float ix = x + sz / 2 - isz / 2, iy = y + sz / 2 - isz / 2;
      uint32_t ic = f && !MAC_UI ? ACC_FG : WHITE_A(255);
      if (!strcmp(P.btns[i].id, "cc")) {
        cc_icon(ix, iy, isz, ic, f && !MAC_UI ? ACC : RGBA(30, 30, 34, 235));
        continue;
      }
      icon_draw(!strcmp(P.btns[i].id, "pp") ? (paused() ? "p_play" : "p_pause") : P.btns[i].icon, ix, iy, isz, ic);
    }
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  /* the prompts: the skip pill, the credits buttons, the next-up card */
  PG.prompt = 0;
  const PPrompt *pr = P.prompt.k ? &P.prompt : &P.shown;
  if (P.prA.v > 0.001f && pr->k) {
    float a = P.prA.v;
    gfx_opacity_push(a);
    gfx_offset_push(nudge_x(&P.nudge) * (P.mode == 3), P.prY.v);
    float pb = P.prB.v, rm = 72 + 40 * fminf(1, fmaxf(0, (440 - pb) / 336)); /* off the edges: further in alone, in line
                                                                                with the buttons when they show */
    PG.prompt = a > 0.5f && P.prompt.k;
    PG.card = 0;
    PG.npr = 0;
    /* a phone or a tablet lying down with the controls up: the card would lie over them (a tap on "+10 s" started the
       next episode), so its two choices are buttons */
    float cw = 540, cx = W - rm - cw;
    if (pr->k == 3 && P.next.has &&
        !(form_touch() && P.osd && ph_forward_in(cx, H - pb - CARD_H_MAX, cw, CARD_H_MAX))) {
      float artH = 286, lh2 = text_line_height(21);
      static TMemo ovW;
      float ovn = P.next.ov[0] ? tm_wrap(&ovW, P.next.ov, cw - 44, 2, 24, 400, 0) : 0;
      float ch = 16 + artH + 18 + lh2 + 6 + text_line_height(30) + (ovn ? 6 + ovn * 33 : 0) + 18 + 36 + 18;
      float cy = H - pb - ch;
      PG.card = 1;
      PG.prX[0] = cx;
      PG.prY[0] = cy;
      PG.prW[0] = cw;
      PG.prH[0] = ch;
      lglass_shell(cx, cy, cw, ch, 28, RGBA(14, 12, 22, 220), 1);
      float ax = cx + 16, ay = cy + 16;
      const char *th = P.next.thumb[0] ? P.next.thumb : P.bg;
      GLuint t = th[0] ? img_get_shaped(th, (int)(cw - 32), (int)artH, 18, 1) : 0;
      ph_picture(t, ax, ay, cw - 32, artH, 18, WHITE_A(255));
      if (pr->autoN) {
        float k = fill_ease((now_() - pr->t0) / 10);
        gfx_clip_push(ax, ay + artH - 6, (cw - 32) * k, 6);
        gfx_rrect(ax, ay + artH - 24, cw - 32, 24, 18, ACC2);
        gfx_clip_pop();
      }
      float y = ay + artH + 18;
      static UMemo upU;
      const char *up = um_upper(&upU, T(pr->ask ? "Are you still watching?" : "Next episode"));
      float w = text_draw(up, ax + 6, y, 21, 800, ACC2, 2.0f, 0, ALIGN_LEFT);
      if (pr->autoN) {
        int left = (int)(10 - (now_() - pr->t0) + 0.999);
        if (left < 0)
          left = 0;
        char n[8];
        snprintf(n, sizeof n, "%d", left);
        char s[64];
        snprintf(s, sizeof s, "%s", T1("Starts in {n} s", "n", n));
        /* (the dot apart: in Arabic it went to the far end of the words) */
        w += text_draw(" · ", ax + 6 + w, y, 21, 600, WHITE_A(204), 0.4f, 0, ALIGN_LEFT);
        text_draw(s, ax + 6 + w, y, 21, 600, WHITE_A(204), 0.4f, 0, ALIGN_LEFT);
      }
      y += lh2 + 6;
      {
        float sw = text_draw(P.next.se, ax + 6, y, 30, 800, WHITE_A(255), -0.3f, 0, ALIGN_LEFT);
        if (P.next.title[0]) {
          static TMemo mdW;
          float dw = tm_width(&mdW, "·", 30, 800, 0);
          text_draw("·", ax + 6 + sw + 12, y, 30, 800, WHITE_A(102), 0, 0, ALIGN_LEFT);
          text_draw(P.next.title, ax + 6 + sw + 12 + dw + 12, y, 30, 800, WHITE_A(255), -0.3f, cw - 44 - sw - 24 - dw,
                    ALIGN_LEFT);
        }
        y += text_line_height(30);
      }
      if (ovn) {
        text_draw_wrapped(P.next.ov, ax + 6, y + 6 + (33 - text_line_height(24)) / 2, cw - 44, 2, 24, 400, WHITE_A(199),
                          0, ALIGN_LEFT, 33);
        y += 6 + ovn * 33;
      }
      y += 18;
      {
        float hx = ax + 6, cy2 = y + 18;
        hx += key_hint(hx, cy2, K_OK, T("Next episode"), WHITE_A(230), 0) + 28;
        key_hint(hx, cy2, K_BACK, T("Watch credits"), WHITE_A(230), 0);
      }
    } /* the remote's keys, as everywhere */

    else {
      float x = W - rm;
      int focus = P.mode == 3 || (P.mode == 0 && !pr->big);
      for (int i = pr->nbtn - 1; i >= 0; i--) {
        const char *ic = !strcmp(pr->b[i].id, "next") ? "p_next" : !strcmp(pr->b[i].id, "skip") ? "p_skip" : NULL;
        static TMemo prW[2];
        float tw2 = tm_width(&prW[i & 1], pr->b[i].lb, 26, 700, 0), w = 2 + 64 + tw2 + (ic ? 42 : 0), h = 74;
        x -= w;
        float y = H - pb - h;
        int f = focus && i == pr->idx;
        int cnt = (pr->k == 1 || pr->k == 2) && pr->autoN; /* skip intro / recap counting down: the accent fills it from
                                                              the left behind the words, then it skips */
        if (f && !cnt)
          lglass_accent(x, y, w, h, 37, 1);
        else
          lglass_shell(x, y, w, h, 37, RGBA(18, 16, 28, 200), 1); /* glass: lit in the accent when focused */
        if (cnt) {
          float k = fill_ease((now_() - pr->t0) / pr->adur);
          if (k > 0) {
            float fw = h + (w - h) * k;
            gfx_opacity_push(fminf(1, k * 6));
            gfx_clip_push(x, y, fw, h);
            lglass_accent(x, y, w, h, 37, 1);
            gfx_clip_pop();
            gfx_opacity_pop();
          }
        } /* a pill growing out of its left end, eased */
        if (f)
          gfx_ring_out(x, y, w, h, 37, 4, acc_a(0.38f));
        if (pr->autoN && !strcmp(pr->b[i].id, "next")) {
          float k = fill_ease((now_() - pr->t0) / 10);
          if (k > 0) {
            gfx_opacity_push(fminf(1, k * 6));
            gfx_rrect(x, y, h + (w - h) * k, h, 37, WHITE_A(71));
            gfx_opacity_pop();
          }
        }
        if (i < 2) {
          PG.prX[i] = x;
          PG.prY[i] = y;
          PG.prW[i] = w;
          PG.prH[i] = h;
          if (PG.npr < i + 1)
            PG.npr = i + 1;
        }
        float tx2 = x + 33;
        if (ic) {
          icon_draw(ic, tx2, y + 22, 30, f && !cnt ? ACC_FG : WHITE_A(255));
          tx2 += 42;
        }
        text_draw(pr->b[i].lb, tx2, y + (h - text_line_height(26)) / 2, 26, 700, f && !cnt ? ACC_FG : WHITE_A(255), 0,
                  0, ALIGN_LEFT);
        x -= 16;
      }
    }
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  dly_draw();
  lglass_light(0);
}
/* a countdown's fill: eases in and out (sine), so it starts and lands softly */
static float fill_ease(double t) {
  if (t <= 0)
    return 0;
  if (t >= 1)
    return 1;
  return (float)(0.5 - 0.5 * cos(t * 3.14159265358979));
}
/* ---- the tray: sized by what it shows (never more than 60 % of the width), glass, over the buttons' side ---- */
static float item_w(TItem *it, int ak) {
  ti_meas(it);
  if (it->ww > 0)
    return it->ww; /* measured on the first frame it shows */
  if (it->k == 0)
    return it->ww = 20 + text_width(it->lb, 24, 400, 0) + (it->spin ? 34 : 0);
  if (it->k == 2)
    return 336;
  if (it->k == 3)
    return 400;
  float tw = text_width(it->lb, 27, 700, 0),
        sw = it->sub[0] ? text_width(it->sub, 23, 600, 0) : 0; /* (a chip's two lines: the wider one) */
  float w = 20 + (it->tool ? 0 : 36) + (tw > sw ? tw : sw) + (it->vl[0] ? 16 + text_width(it->vl, 22, 700, 0) : 0) +
            (it->sw ? 14 + 22 : 0) + 32; /* (the text ends 30 before the edge: draw_item) */
  (void)ak;
  return it->ww = w < 240 ? 240 : w;
}
/* the "Playing" tag, upper-cased and measured once per language */
static const char *playing_tag(float *nw) {
  static char now[32];
  static float w;
  static unsigned lg;
  if (lg != i18n_gen()) {
    lg = i18n_gen();
    snprintf(now, sizeof now, "%s", T("Playing"));
    text_upper(now, sizeof now);
    w = 26 + text_width(now, 20, 800, 1);
  }
  *nw = w;
  return now;
}
static float item_h(TItem *it) {
  ti_meas(it);
  if (it->k == 0)
    return 36 + text_line_height(24);
  if (it->k == 3)
    return 196;
  if (it->k == 2) {
    if (!it->hh) {
      int n = it->ov[0] ? text_wrap_count(it->ov, 300, 2, 22, 400, 0) : 0;
      it->hh = 189 + 14 + 30 + (it->sub[0] ? 4 + text_line_height(22) : 0) + (n ? 8 + n * 30 : 0) + 16;
    }
    return it->hh;
  }
  return 22 + text_line_height(27) + 2 + text_line_height(23) +
         20; /* a chip: every one as tall as one with two lines */
}
static void draw_card(TItem *it, float x, float y, float w, float h, int f) {
  int on = it->on;
  uint32_t base = f ? ((it->k == 2 || (it->k == 3 && on) || it->k == 4) ? WHITE_A(18) : 0)
                    : WHITE_A(11); /* rows: .045; focused: the plate shows through (.07 on some kinds) */
  if (it->k == 0) {
    float tx = x + 10;
    if (it->spin) {
      float cx = x + 10 + 11, cy = y + 18 + 13;
      gfx_ring(cx - 11, cy - 11, 22, 22, 11, 3, WHITE_A(51));
      float ph = clock_ph(0.9) * 6.2832f;
      for (int i = 0; i <= 8; i++) {
        float an = ph - 2.356f + 1.5708f * i / 8;
        gfx_circle(cx + cosf(an) * 9.5f, cy + sinf(an) * 9.5f, 1.5f, ACC2);
      }
      tx += 34;
    }
    text_draw(it->lb, tx, y + 18, 24, 400, WHITE_A(184), 0, 0, ALIGN_LEFT);
    return;
  }
  if (base)
    gfx_rrect(x, y, w, h, 20, base);
  if (it->k == 3 && on && !f)
    gfx_ring(x, y, w, h, 20, 2, acc_a(0.7f));
  if (it->k == 2) {
    float th = 189;
    GLuint t = it->th[0] ? img_get_shaped(it->th, (int)w, (int)th + 20, 20, 1) : 0;
    if (!t && (!it->th[0] || img_shaped_failed(it->th, (int)w, (int)th + 20, 20, 1)) && P.bg[0])
      t = img_get_shaped(P.bg, (int)w, (int)th + 20, 20, 1);
    gfx_clip_push(x, y, w, th);
    ph_picture(t, x, y, w, th + 20, 20, WHITE_A(255));
    gfx_clip_pop(); /* rounded at the top only: the lower corners are cut square */
    if (on) {
      float nw;
      const char *now = playing_tag(&nw);
      gfx_rrect(x + 12, y + 12, nw, 8 + text_line_height(20), 11, ACC);
      text_draw(now, x + 12 + 13, y + 12 + 4, 20, 800, ACC_FG, 1, 0, ALIGN_LEFT);
    }
    float ty = y + th + 14;
    text_draw(it->lb, x + 18, ty + (30 - text_line_height(24)) / 2, 24, 700, WHITE_A(255), 0, w - 36, ALIGN_LEFT);
    ty += 30;
    if (it->sub[0]) {
      text_draw(it->sub, x + 18, ty + 4, 22, 600, WHITE_A(184), 0, w - 36, ALIGN_LEFT);
      ty += 4 + text_line_height(22);
    }
    if (it->ov[0])
      text_draw_wrapped(it->ov, x + 18, ty + 8 + (30 - text_line_height(22)) / 2, w - 36, 2, 22, 400, WHITE_A(191), 0,
                        ALIGN_LEFT, 30);
    return;
  }
  if (it->k == 3) {
    gfx_clip_push(x, y, w, h);
    int n = text_draw_wrapped(it->lb, x + 22, y + 20, w - 44, 2, 24, 700, WHITE_A(255), 0, ALIGN_LEFT, 24 * 1.25f);
    if (it->ov[0])
      text_draw_wrapped(it->ov, x + 22, y + 20 + n * 24 * 1.25f + 8, w - 44, 3, 22, 400, WHITE_A(191), 0, ALIGN_LEFT,
                        30);
    if (on) {
      float nw;
      const char *now = playing_tag(&nw);
      gfx_rrect(x + w - 16 - nw, y + h - 14 - 8 - text_line_height(20), nw, 8 + text_line_height(20), 11, ACC);
      text_draw(now, x + w - 16 - nw + 13, y + h - 14 - 4 - text_line_height(20), 20, 800, ACC_FG, 1, 0, ALIGN_LEFT);
    }
    gfx_clip_pop();
    return;
  }
  /* a chip (audio): tick, name, its language, value */
  float tx = x + 20;
  if (!it->tool) {
    if (on)
      icon_draw("check", tx + 1, y + h / 2 - 11, 22, col_alpha(ACC2, TM.rowChk.v));
    tx += 24 + 12;
  }
  float right = x + w - 26;
  if (it->vl[0]) {
    ti_meas(it);
    if (it->vw <= 0)
      it->vw = text_width(it->vl, 22, 700, 0);
    float vw = it->vw;
    text_draw(it->vl, right, y + h / 2 - text_line_height(22) / 2.0f, 22, 700, ACC3, 0, 0, ALIGN_RIGHT);
    right -= vw + 16;
  }
  if (it->sw) {
    gfx_circle(right - 11, y + h / 2, 11, it->sw);
    gfx_ring(right - 22, y + h / 2 - 11, 22, 22, 11, 2, BLACK_A(77));
    right -= 22 + 14;
  }
  float L1 = text_line_height(27), L2 = text_line_height(23);
  if (it->sub[0]) {
    float ty = y + (h - L1 - 2 - L2) / 2;
    text_draw(it->lb, tx, ty, 27, 700, WHITE_A(255), 0, right - tx - 4, ALIGN_LEFT);
    text_draw(it->sub, tx, ty + L1 + 2, 23, 600, WHITE_A(173), 0, right - tx - 4, ALIGN_LEFT);
  } else
    text_draw(it->lb, tx, y + h / 2 - L1 / 2, 27, 700, WHITE_A(255), 0, right - tx - 4, ALIGN_LEFT);
}
/* the sources: an addon's header (its name, how many, or the spinner while it is asked; plus / minus folds it), its
   rows as tall as their words need (up to 3 lines of name, 8 of words, then an ellipsis), the lit plate gliding under
   the focus; an addon whose header comes into view is asked then */
static void src_spin(float cx, float cy) {
  gfx_ring(cx - 11, cy - 11, 22, 22, 11, 3, WHITE_A(51));
  float ph = clock_ph(0.9) * 6.2832f;
  for (int i = 0; i <= 8; i++) {
    float an = ph - 2.356f + 1.5708f * i / 8;
    gfx_circle(cx + cosf(an) * 9.5f, cy + sinf(an) * 9.5f, 1.5f, ACC2);
  }
}
static void draw_srcs(float ix, float top, float W) {
  (void)W;
  float RW = SRC_RW, vx = ix + 30, vy = top + 8, vh = SRC_VH;
  int fi = !P.tray.onBtn && P.tray.kind > 0 && src_focusable(SR.idx) ? SR.idx : -1;
  float want = 0;
  if (src_focusable(SR.idx)) {
    want = SR.r[SR.idx].y - 120;
    float mx = SR.tot - 10 - vh;
    if (want > mx)
      want = mx;
    if (want < 0)
      want = 0;
  }
  mo_to(&SR.y, want, .28f, C_OUT, 0);
  PG.src = 1;
  PG.srcX = vx;
  PG.srcTop = vy;
  if (fi >= 0) {
    SRow *r = &SR.r[fi];
    if (SR.plA.v <= 0.001f && !SR.plA.on) {
      mo_set(&SR.plY, r->y);
      mo_set(&SR.plH, r->h);
    } else {
      mo_to(&SR.plY, r->y, .26f, C_OUT, 0);
      mo_to(&SR.plH, r->h, .26f, C_OUT, 0);
    }
    mo_to(&SR.plA, 1, .18f, C_EASE, 0);
  } else
    mo_to(&SR.plA, 0, .18f, C_EASE, 0);
  gfx_clip_push(ix, vy, RW + 60, vh);
  gfx_offset_push(vx, vy - SR.y.v);
  if (SR.plA.v > 0.001f) {
    float py = SR.plY.v, ph = SR.plH.v;
    gfx_opacity_push(SR.plA.v);
    gfx_rrect(0, py, RW, ph, 20, WHITE_A(38));
    gfx_clip_push(0, py, 4, ph);
    gfx_rrect(0, py, RW, ph, 20, ACC2);
    gfx_clip_pop();
    gfx_opacity_pop();
  }
  int ask[16], na = 0;
  float LN = text_line_height(SN_PX), LD = text_line_height(SD_PX);
  /* laid out as the lists open and fold now: a list takes the height it has reached, its rows slide and fade with it */
  float ly = 0, bTop = 0, bT0 = 0, al = 1, sl = 0;
  int clip = 0;
  for (int i = 0; i < SR.n; i++) {
    SRow *r = &SR.r[i];
    float y, h = r->h;
    int f = i == fi;
    if (r->k == 5 || r->g < 0) {
      if (r->k == 5 && i)
        ly += 14;
      y = ly;
      ly += h + 10;
      if (r->k == 5) {
        __typeof__(P.srcs.g[0]) *g = &P.srcs.g[r->g];
        bTop = ly;
        bT0 = r->y + h + 10;
        ly += g->bh.v;
        al = g->fa.v * g->ia.v;
        sl = -18 * (1 - g->fa.v);
        clip = g->bh.on || g->fa.on || g->leaving;
      }
    } else
      y = bTop + (r->y - bT0) + sl;
    if (y - SR.y.v > vh || y + h - SR.y.v < 0)
      continue;
    int body = r->k != 5 && r->g >= 0;
    if (body && al <= 0.004f)
      continue;
    if (body) {
      gfx_opacity_push(al);
      if (clip)
        gfx_clip_push(0, bTop, RW, P.srcs.g[r->g].bh.v);
    }
#define SRC_NEXT         \
  {                      \
    if (body) {          \
      if (clip)          \
        gfx_clip_pop();  \
      gfx_opacity_pop(); \
    }                    \
    continue;            \
  }
    if (r->k == 5) {
      __typeof__(P.srcs.g[0]) *g = &P.srcs.g[r->g];
      if (g->open && !g->st && na < 16)
        ask[na++] = r->g;
      char up[120];
      snprintf(up, sizeof up, "%s", g->addon.name);
      text_upper(up, sizeof up);
      float ty = y + (h - text_line_height(22)) / 2;
      text_draw(up, 22, ty, 22, 800, f ? WHITE_A(255) : WHITE_A(199), 1.4f, RW - 200, ALIGN_LEFT);
      icon_draw(g->open ? "minus" : "plus", RW - 22 - 24, y + (h - 24) / 2, 24, f ? WHITE_A(255) : WHITE_A(176));
      if (g->st == 1)
        src_spin(RW - 22 - 24 - 20 - 11, y + h / 2);
      else if (g->st == 2) {
        char n[12];
        snprintf(n, sizeof n, "%d", g->n);
        text_draw(n, RW - 22 - 24 - 16, ty, 22, 700, WHITE_A(176), 0, 0, ALIGN_RIGHT);
      }
      continue;
    }
    if (r->k == 1) {
      gfx_rrect(0, y, RW, h, 20, WHITE_A(9));
      ph_text(22, y + 18, (RW - 44) * (r->i ? 0.34f : 0.46f), 1, SN_PX, SN_LH, ALIGN_LEFT);
      ph_text(22, y + 18 + SN_LH + 8, (RW - 44) * (r->i ? 0.62f : 0.78f), 1, SD_PX, SD_LH, ALIGN_LEFT);
      SRC_NEXT
    }
    if (r->k == 0) {
      text_draw(T("No streams found."), 22, y + (h - text_line_height(25)) / 2, 25, 400, WHITE_A(191), 0, RW - 44,
                ALIGN_LEFT);
      SRC_NEXT
    }
    const Stream *st = &P.srcs.g[r->g].items[r->i];
    int on = r->g == SR.playingGroup && r->i == SR.playingItem;
    if (!f)
      gfx_rrect(0, y, RW, h, 20, WHITE_A(11));
    if (on && !f)
      gfx_ring(0, y, RW, h, 20, 2, acc_a(0.7f));
    const char *cache = stream_cache_icon(st);
    float cacheW = cache ? SRC_CACHE_ICO + 10 : 0;
    if (cache)
      icon_draw(cache, 22, y + 18 + (SN_LH - SRC_CACHE_ICO) / 2, SRC_CACHE_ICO, WHITE_A(255));
    int nl = text_draw_wrapped(st->name[0] ? st->name : st->addon, 22 + cacheW, y + 18 + (SN_LH - LN) / 2,
                               RW - 44 - 150 - cacheW, 3, SN_PX, 700, WHITE_A(255), 0, ALIGN_LEFT, SN_LH);
    if (nl < 1)
      nl = 1;
    if (st->title[0])
      text_draw_wrapped(st->title, 22, y + 18 + nl * SN_LH + 8 + (SD_LH - LD) / 2, RW - 44, SD_MAX, SD_PX, 400,
                        WHITE_A(199), 0, ALIGN_LEFT, SD_LH);
    if (on) {
      float nw;
      const char *now = playing_tag(&nw);
      gfx_rrect(RW - 18 - nw, y + 18, nw, 8 + text_line_height(20), 11, ACC);
      text_draw(now, RW - 18 - nw + 13, y + 18 + 4, 20, 800, ACC_FG, 1, 0, ALIGN_LEFT);
    }
    SRC_NEXT
  }
#undef SRC_NEXT
  gfx_offset_pop();
  gfx_clip_pop();
  /* more above or below: the list's edges fade */
  if (SR.y.v > 2)
    gfx_rrect_v(ix, vy, RW + 60, 36, 0, RGBA(18, 16, 28, 200), RGBA(18, 16, 28, 0));
  if (ly - 10 - SR.y.v > vh + 2)
    gfx_rrect_v(ix, vy + vh - 36, RW + 60, 36, 0, RGBA(18, 16, 28, 0), RGBA(18, 16, 28, 200));
  for (int j = 0; j < na; j++)
    src_ask(ask[j]); /* (after the drawing: an answer can come at once and lay the list out again) */
}
/* whether a setting's name leaves no room for its value beside it. By the widest value it can take, not today's: the
   row keeps its height while OK goes through them */
static int val_below(const TItem *it) {
  const char *u = it->u, *w = !strcmp(u, "pos") ? T("Default") : !strcmp(u, "size") || !strcmp(u, "op") ? "100%" : "";
  return text_width(it->lb, 23, 700, 0) + fmaxf(text_width(it->vl, 22, 700, 0), text_width(w, 22, 700, 0)) >
         232 - 2 * 18 - 14;
}
static float col_name_w(const char *s) {
  return text_width(s, 24, 700, 0);
}
#define COL_NAME_W (232 - 18 - 14 - 36 - 4)
#define COL_NOTE_W 224
static int col_name_rows(const char *s) {
  return text_width(s, 24, 700, 0) > COL_NAME_W && text_wrap_count(s, COL_NAME_W, 3, 24, 700, 0) == 2 ? 2 : 1;
}
/* a subtitle's name in its column, on two lines where that shows all of it; cut, it keeps its number (two of one
   language would read the same) */
static void col_name(TItem *it, float x, float y, float room) {
  char t[sizeof it->lb + 8];
  if (it->rows == 2) {
    text_draw_wrapped(it->lb, x, y, COL_NAME_W, 2, 24, 700, WHITE_A(255), 0, ALIGN_LEFT, text_line_height(24));
    return;
  }
  if (!it->keep) {
    it->keep = name_cut(it->lb, room, col_name_w);
    if (!it->keep)
      it->keep = -1;
  }
  if (it->keep > 0)
    name_cut_text(it->lb, it->keep, t, sizeof t);
  text_draw(it->keep > 0 ? t : it->lb, x, y, 24, 700, WHITE_A(255), 0, room, ALIGN_LEFT);
}
static float col_item_h(TItem *it) {
  ti_meas(it);
  if (it->tool && it->vl[0]) {
    if (it->hh <= 0) {
      it->below = val_below(it);
      it->hh = it->below ? 24 + text_line_height(23) + 2 + text_line_height(22) : 30 + text_line_height(23);
    }
    return it->hh;
  }
  if (it->tool && it->sub[0]) {
    if (it->hh <= 0)
      it->hh = 24 + text_line_height(23) + 2 +
               fmaxf(26, text_line_height(21)) * text_wrap_count(it->sub, 6 + 232 - 18 - 24, 2, 21, 600, 0);
    return it->hh;
  }
  if (!it->tool && it->k != 1 && it->hh <= 0) {
    it->rows = it->k == 0 ? text_wrap_count(it->lb, COL_NOTE_W, 2, 23, 400, 0) : col_name_rows(it->lb);
    it->hh = it->k == 0   ? 24 + it->rows * text_line_height(23)
             : it->sub[0] ? 24 + it->rows * text_line_height(24) + 2 + text_line_height(21)
                          : 30 + it->rows * text_line_height(24);
  }
  return it->k == 1 ? 58 : it->tool ? 30 + text_line_height(23) : it->hh;
}
static void draw_tray(void) {
  int ak = P.tray.kind < 0 ? -P.tray.kind : P.tray.kind;
  PG.tray = 0;
  PG.ntab = 0;
  PG.nrow = 0;
  PG.src = 0;
  if (!ak || P.tray.openA.v <= 0.001f)
    return;
  float L24 = text_line_height(24), L30 = text_line_height(30),
        L18 = text_line_height(21); /* (the columns' headings) */
  /* the header: tabs (an episode's sources: its name above them), a title, or nothing */
  float hdH = 0, hdW = 0, tabW[MAXTABS], tabsW = 0;
  static TMemo tabM[MAXTABS], ttlM;
  if (P.tray.ntabs) {
    for (int i = 0; i < P.tray.ntabs; i++) {
      tabW[i] = 48 + tm_width(&tabM[i], P.tray.tabs[i], 24, 700, 0);
      tabsW += tabW[i] + 10;
    }
    hdW = tabsW;
    hdH = 20 + L24 + 18;
    if (ak == 5) {
      hdH += L24 + 14;
      hdW = fmaxf(hdW, tm_width(&ttlM, P.tray.title, 24, 800, 0));
    }
  } else if (P.tray.title[0]) {
    hdH = L30 + 18;
    hdW = tm_width(&ttlM, P.tray.title, 30, 800, 0);
  }
  float xs[MAXROW], ws[MAXROW], hs[MAXROW], rowH = 0, rowW = 0;
  if (ak != 4 && ak != 2 && ak != 5)
    for (int i = 0; i < P.tray.n; i++) {
      ws[i] = item_w(&P.tray.row[i], ak);
      hs[i] = item_h(&P.tray.row[i]);
      xs[i] = rowW;
      rowW += ws[i] + (P.tray.row[i].k == 0 ? 0 : 18); /* notes have no margin */
      if (hs[i] > rowH)
        rowH = hs[i];
    }
  int srcs = ak == 2 || ak == 5;
  float colH = 6 + (6 + L18 + 14) + 294 + 4, listH = ak == 4 ? colH : srcs ? SRC_VH : rowH;
  float W = ak == 4 ? 56 + (P.tray.ncols ? P.tray.ncols : 4) * 282 -
                          10 /* the last column as far from the edge as the first */
            : srcs ? SRC_W
                   : fminf(SB_W * 0.6f, 2 + 60 + fmaxf(rowW, hdW)),
        H = 2 + 22 + hdH + 8 + listH + 8 + 20, x = SB_W - 72 - W, y;
  /* every tray takes the size of what is in it, and glides there when that changes (a group folded, a tab switched) */
  {
    static Mo tH, tW;
    static int tk;
    if (tk != ak || P.tray.openA.v < 0.02f) {
      mo_set(&tH, H);
      mo_set(&tW, W);
      tk = ak;
    } else {
      if (fabsf(tH.to - H) > 0.5f)
        mo_to(&tH, H, .26f, C_OUT, 0);
      if (fabsf(tW.to - W) > 0.5f)
        mo_to(&tW, W, .26f, C_OUT, 0);
    }
    static double lt;
    double nw = now_();
    float fdt = lt ? (float)(nw - lt) : 0;
    lt = nw;
    if (fdt > 0.05f)
      fdt = 0.05f;
    mo_tick(&tH, fdt);
    mo_tick(&tW, fdt);
    H = tH.v;
    W = tW.v;
  }
  x = SB_W - 72 - W;
  y = SB_H - 178 - H;
  if (MAC_UI) { /* over the panel, its right edge on the panel's */
    const OsdGeom og = osd_geom();
    x = og.px + og.pw - W;
    y = og.py - 14 - H;
  }
  PG.tray = P.tray.kind > 0 && P.tray.openA.v > 0.5f;
  PG.x = x;
  PG.y = y;
  PG.w = W;
  PG.h = H;
  float sc = P.tray.open.v;
  gfx_opacity_push(P.tray.openA.v);
  gfx_scale_push(sc, sc, P.tray.ox, P.tray.oy);
  gfx_rrect(x, y, W, H, 28, RGBA(18, 16, 28, 204));
  gfx_rrect_v(x, y, W, H, 28, WHITE_A(20), WHITE_A(5));
  gfx_ring(x, y, W, H, 28, 1, WHITE_A(31));
  gfx_offset_push(nudge_x(&P.nudge) * (P.mode == 2), nudge_y(&P.nudge) * (P.mode == 2));
  float ix = x + 1, cy = y + 1 + 22;
  if (P.tray.ntabs) {
    if (ak == 5) {
      text_draw(P.tray.title, ix + 30, cy, 24, 800, WHITE_A(209), 0, W - 62, ALIGN_LEFT);
      cy += L24 + 14;
    }
    float vw = W - 2 - 60, xt[MAXTABS], tx = 0;
    for (int i = 0; i < P.tray.ntabs; i++) {
      xt[i] = tx;
      tx += tabW[i] + 10;
    }
    float want = 0;
    if (P.tray.tab < P.tray.ntabs) {
      want = xt[P.tray.tab] + tabW[P.tray.tab] / 2 - vw / 2;
      if (want > tabsW - vw)
        want = tabsW - vw;
      if (want < 0)
        want = 0;
    }
    mo_to(&P.tray.tabsX, want, .25f, C_EASE, 0); /* the chosen tab stays in view */
    float bh = 20 + L24;
    gfx_clip_push(ix + 30, cy, vw, bh);
    /* one pill under the chosen tab, gliding from tab to tab; lit with the accent while the tabs have the focus */
    if (P.tray.tab < P.tray.ntabs) {
      int tf = P.tray.zone == 1 && !P.tray.onBtn && P.tray.kind > 0;
      if (!TM.tabSeen) {
        mo_set(&TM.tabX, xt[P.tray.tab]);
        mo_set(&TM.tabW, tabW[P.tray.tab]);
        mo_set(&TM.tabF, tf);
        TM.tabSeen = 1;
      } else {
        mo_to(&TM.tabX, xt[P.tray.tab], GLIDE_DUR, C_GLIDE, 0);
        mo_to(&TM.tabW, tabW[P.tray.tab], GLIDE_DUR, C_GLIDE, 0);
        mo_to(&TM.tabF, tf, .2f, C_EASE, 0);
      }
      float px = ix + 30 + TM.tabX.v - P.tray.tabsX.v, pw = TM.tabW.v, k = TM.tabF.v;
      if (k < 0.999f)
        gfx_rrect(px, cy, pw, bh, 24, WHITE_A((int)(26 * (1 - k))));
      if (k > 0.001f) {
        gfx_opacity_push(k);
        gfx_rrect(px, cy, pw, bh, 24, ACC);
        gfx_rrect_h(px, cy, pw, bh, 24, WHITE_A(0), WHITE_A(56));
        gfx_ring_out(px, cy, pw, bh, 24, 4, acc_a(0.38f));
        gfx_opacity_pop();
      }
    }
    float pc = ix + 30 + TM.tabX.v - P.tray.tabsX.v + TM.tabW.v / 2;
    for (int i = 0; i < P.tray.ntabs; i++) {
      float bx = ix + 30 + xt[i] - P.tray.tabsX.v;
      PG.tabX[i] = bx;
      PG.tabW[i] = tabW[i];
      PG.tabY = cy;
      PG.tabH = bh;
      PG.ntab = i + 1;
      float u = 1 - fabsf(pc - (bx + tabW[i] / 2)) / tabW[i];
      if (u < 0)
        u = 0; /* the words under the pill take its colours as it passes */
      text_draw(P.tray.tabs[i], bx + tabW[i] / 2, cy + 10, 24, 700,
                col_mix(WHITE_A(191), col_mix(WHITE_A(255), ACC_FG, TM.tabF.v), u), 0, 0, ALIGN_CENTER);
    }
    gfx_clip_pop();
    cy += bh + 18;
  } else if (P.tray.title[0]) {
    text_draw(P.tray.title, ix + 30, cy, 30, 800, WHITE_A(255), 0, W - 62, ALIGN_LEFT);
    cy += L30 + 18;
  }
  float lstTop = cy;
  /* changing tabs: what was shown slides out the other way and fades, the new one comes in from the side of the move */
  float swa = TM.swA.v, swx = TM.swPend ? -TM.swDir * 28 * (1 - swa) : TM.swDir * 28 * (1 - swa);
  int sw = swa < 0.999f;
  if (sw) {
    gfx_opacity_push(swa);
    gfx_offset_push(swx, 0);
  }
  if (ak == 4) { /* subtitles: columns side by side (the page's last one runs a little past the tray's edge) */
    gfx_clip_push(ix, lstTop, W - 2, listH + 16);
    /* the focused column's backdrop glides from column to column */
    {
      int on = P.tray.zone == 2 && P.tray.c < P.tray.ncols;
      float tx = ix + 22 + 5 + P.tray.c * 282;
      if (on && (!TM.colBSeen || TM.colBA.v <= 0.001f)) {
        mo_set(&TM.colBX, tx);
        TM.colBSeen = 1;
      } else if (on)
        mo_to(&TM.colBX, tx, GLIDE_DUR, C_GLIDE, 0);
      mo_to(&TM.colBA, on, .2f, C_EASE, 0);
      if (TM.colBA.v > 0.001f)
        gfx_rrect(TM.colBX.v, lstTop + 8, 272, colH, 22, WHITE_A((int)(10 * TM.colBA.v + .5f)));
    }
    for (int c = 0; c < P.tray.ncols; c++) {
      TCol *col = &P.tray.cols[c];
      int cur = c == P.tray.c && P.tray.zone == 2;
      float colX = ix + 22 + 5 + c * 282, colTop = lstTop + 8;
      float near = 1 - fabsf(TM.colBX.v - colX) / 282;
      if (near < 0)
        near = 0;
      near *= TM.colBA.v;
      static UMemo colU[4][2];
      const char *h2 = um_upper(&colU[c][0], col->title);
      const char *v2 = col->vl[0] ? um_upper(&colU[c][1], col->vl) : "";
      /* (a long heading at a large Text size: smaller, so its value keeps its place beside it) */
      float hw = v2[0] ? 236 - 14 - text_width(v2, 21, 800, 0.5f) : 236;
      int hpx = 21;
      while (hpx > 15 && text_width(h2, hpx, 800, 1.8f) > hw)
        hpx--;
      text_draw(h2, colX + 18, colTop + 12 + (L18 - text_line_height(hpx)) / 2, hpx, 800,
                col_mix(WHITE_A(184), ACC2, near), 1.8f, hw, ALIGN_LEFT);
      if (v2[0]) {
        float va = TM.vkC == c && !strcmp(TM.vkU, "dly") ? TM.vkA.v : 1;
        text_draw(v2, colX + 254, colTop + 12 + 6 * (1 - va), 21, 800, WHITE_A((int)(255 * va)), 0.5f, 0, ALIGN_RIGHT);
      }
      float clTop = colTop + 6 + 6 + L18 + 14, cinX = colX + 10 + 4, cinY = clTop + 2;
      int cn = col->n < 300 ? col->n : 300;
      float iy = 0, ys[300], hh[300];
      for (int i = 0; i < cn; i++) {
        ys[i] = iy;
        hh[i] = col_item_h(&col->items[i]);
        iy += hh[i] + (col->items[i].k == 0 ? 0 : 10);
      }
      int fi = P.tray.r[c];
      if (fi >= cn)
        fi = -1;
      float want = 0;
      if (fi >= 0 && iy > 290) {
        want = ys[fi] - 145 + hh[fi] / 2;
        if (want > iy - 290)
          want = iy - 290;
        if (want < 0)
          want = 0;
      }
      mo_to(&P.tray.colY[c], -want, .25f, C_EASE, 0);
      PG.colX[c] = cinX + 6;
      PG.colW = 232;
      PG.colTop = clTop;
      PG.colBot = clTop + 294;
      PG.nit[c] = cn;
      for (int i = 0; i < cn; i++) {
        PG.itY[c][i] = cinY + P.tray.colY[c].v + ys[i];
        PG.itH[c][i] = hh[i];
      }
      gfx_clip_push(colX + 10, clTop, 252, 294);
      gfx_offset_push(cinX, cinY + P.tray.colY[c].v);
      int lfa = TM.colA[c].v < 0.999f;
      if (lfa) {
        gfx_opacity_push(TM.colA[c].v);
        gfx_offset_push(0, 10 * (1 - TM.colA[c].v));
      } /* what it lists changed: it fades in */
      /* the column's plate glides to its focused item; moving across columns it fades out here and in there */
      int pon = cur && fi >= 0 && !P.tray.onBtn && col->items[fi].k != 0;
      if (pon) {
        if (P.tray.plA[c].v <= 0.001f && !P.tray.plA[c].on)
          mo_set(&P.tray.plY[c], ys[fi]);
        else
          mo_to(&P.tray.plY[c], ys[fi], .24f, C_OUT, 0);
        mo_to(&P.tray.plA[c], 1, .2f, C_EASE, 0);
      } else
        mo_to(&P.tray.plA[c], 0, .2f, C_EASE, 0);
      if (P.tray.plA[c].v > 0.001f && fi >= 0) {
        float ph = hh[fi];
        gfx_opacity_push(P.tray.plA[c].v);
        gfx_rrect(6, P.tray.plY[c].v, 232, ph, 20, WHITE_A(41));
        gfx_clip_push(6, P.tray.plY[c].v, 4, ph);
        gfx_rrect(6, P.tray.plY[c].v, 232, ph, 20, ACC2);
        gfx_clip_pop();
        gfx_opacity_pop();
      }
      for (int i = 0; i < cn; i++) {
        if (ys[i] + P.tray.colY[c].v > 294 || ys[i] + hh[i] + P.tray.colY[c].v < 0)
          continue; /* only what shows */
        TItem *it = &col->items[i];
        int f = cur && i == fi && !P.tray.onBtn;
        float h = hh[i], yy = ys[i];
        if (it->k == 0) {
          text_draw_wrapped(it->lb, 14, yy + 12, COL_NOTE_W, 2, 23, 400, WHITE_A(184), 0, ALIGN_LEFT,
                            text_line_height(23));
          continue;
        }
        if (it->k == 1) {
          ph_box(6, yy, 232, 58, 20);
          continue;
        } /* still being found: the waiting look */
        if (!f)
          gfx_rrect(6, yy, 232, h, 20, WHITE_A(18));
        float tx = 6 + (it->tool ? 18 : 14);
        if (!it->tool) {
          if (it->spin) {
            float cx = tx + 12, cy = yy + h / 2;
            gfx_ring(cx - 11, cy - 11, 22, 22, 11, 3, WHITE_A(51));
            float ph = clock_ph(0.9) * 6.2832f;
            for (int q = 0; q <= 8; q++) {
              float an = ph - 2.356f + 1.5708f * q / 8;
              gfx_circle(cx + cosf(an) * 9.5f, cy + sinf(an) * 9.5f, 1.5f, ACC2);
            }
          } /* chosen, its lines still loading: the notes' spinner in place of the tick */
          else if (item_on(it))
            icon_draw("check", tx + 1, yy + h / 2 - 11, 22, col_alpha(ACC2, i == TM.onIdx[c] ? TM.chkA[c].v : 1));
          tx += 24 + 12;
        }
        /* a value that cycles: its dots under it, the lit one gliding along; a value just changed fades up */
        int dk = !it->tool                 ? 0
                 : !strcmp(it->u, "size")  ? 1
                 : !strcmp(it->u, "color") ? 2
                 : !strcmp(it->u, "bg")    ? 3
                                           : 0;
        /* (the value is raised over a swatch; the size, without dots now, sits centred) */
        float va = TM.vkC == c && it->tool && !strcmp(TM.vkU, it->u) ? TM.vkA.v : 1, vy0 = dk >= 2 ? -5 : 0;
        float right = 6 + 232 - 18;
        if (dk >= 2) {
          swatch_draw(dk - 2, dk == 2 ? (color_idx() < 0 ? 0 : color_idx()) : bg_idx(), right - 13, yy + h / 2, 13);
          right -= 26 + 10;
        }
        if (it->vl[0]) {
          ti_meas(it);
          if (it->vw <= 0)
            it->vw = text_width(it->vl, 22, 700, 0);
          float vw = it->vw;
          if (it->below)
            text_draw(it->vl, tx, yy + 12 + text_line_height(23) + 2 + 6 * (1 - va), 22, 700, col_alpha(ACC3, va), 0,
                      right - tx, ALIGN_LEFT);
          else {
            text_draw(it->vl, right, yy + h / 2 - text_line_height(22) / 2.0f + vy0 + 6 * (1 - va), 22, 700,
                      col_alpha(ACC3, va), 0, 0, ALIGN_RIGHT);
            /* (the size has 14 steps: its percentage says it, no dots) */
            right -= vw + 10;
          }
        }
        if (it->sw) {
          gfx_circle(right - 9, yy + h / 2, 9, it->sw);
          gfx_ring(right - 18, yy + h / 2 - 9, 18, 18, 9, 2, BLACK_A(77));
          right -= 18 + 10;
        }
        int px = it->tool ? 23 : 24;
        if (it->sub[0] && it->tool) {
          float ly = yy + 12;
          text_draw(it->lb, tx, ly, px, 700, WHITE_A(255), 0, right - tx - 4, ALIGN_LEFT);
          text_draw_wrapped(it->sub, tx, ly + text_line_height(px) + 2, 6 + 232 - 18 - tx, 2, 21, 600, WHITE_A(184), 0,
                            ALIGN_LEFT, 26);
        } /* Auto-sync: what it did, on up to two lines */
        else if (it->sub[0]) {
          float ly = yy + 12;
          col_name(it, tx, ly, right - tx - 4);
          text_draw(it->sub, tx, ly + it->rows * text_line_height(px) + 2, 21, 600, WHITE_A(184), 0, 6 + 232 - 18 - tx,
                    ALIGN_LEFT);
        }
        /* an addon's subtitle: its addon under it */
        else if (!it->tool)
          col_name(it, tx, yy + h / 2 - it->rows * text_line_height(px) / 2.0f, right - tx - 4);
        else
          text_draw(it->lb, tx, it->below ? yy + 12 : yy + h / 2 - text_line_height(px) / 2.0f, px, 700, WHITE_A(255),
                    0, right - tx - (it->below ? 0 : 4), ALIGN_LEFT);
      }
      gfx_offset_pop();
      gfx_clip_pop();
      if (lfa) {
        gfx_offset_pop();
        gfx_opacity_pop();
      }
    }
    gfx_clip_pop();
  } else if (srcs)
    draw_srcs(ix, lstTop, W);
  else { /* a row: the focused card second from the left, a lit plate (and an accent line) behind it */
    gfx_clip_push(ix, lstTop, W - 2, listH + 16);
    float want = P.tray.idx > 0 && P.tray.idx < P.tray.n ? 30 + xs[P.tray.idx - 1] - 8 : 0, mx = 60 + rowW - (W - 2);
    if (want > mx)
      want = mx;
    if (want < 0)
      want = 0;
    mo_to(&P.tray.rowX, want, .3f, C_OUT, 0);
    float ox = ix - P.tray.rowX.v, oy = lstTop + 8;
    PG.nrow = P.tray.n;
    PG.rowY = oy;
    PG.rowH = rowH;
    for (int i = 0; i < P.tray.n; i++) {
      PG.rowX[i] = ox + 30 + xs[i];
      PG.rowW[i] = ws[i];
    }
    int fi = P.tray.zone == 0 && !P.tray.onBtn ? P.tray.idx : -1;
    if (fi >= 0 && fi < P.tray.n && P.tray.row[fi].k != 0) {
      if (!P.tray.ringW) {
        mo_set(&P.tray.ringX, 0);
        mo_set(&P.tray.ringY, 0);
      }
      mo_to(&P.tray.ringX, 30 + xs[fi], .2f, C_OUT, 0);
      P.tray.ringW = ws[fi];
      P.tray.ringH = hs[fi];
      mo_to(&P.tray.ringA, 1, .15f, C_EASE, 0);
    } else
      mo_to(&P.tray.ringA, 0, .15f, C_EASE, 0);
    gfx_offset_push(ox, oy);
    if (P.tray.ringA.v > 0.001f && P.tray.ringW) {
      float rx = P.tray.ringX.v, rw = P.tray.ringW, rh = P.tray.ringH;
      gfx_opacity_push(P.tray.ringA.v);
      gfx_rrect(rx, 0, rw, rh, 20, WHITE_A(33));
      gfx_rrect(rx + rw * 0.22f, rh + 5, rw * 0.56f, 4, 2, ACC2);
      gfx_opacity_pop();
    }
    int rf = TM.rowA.v < 0.999f;
    if (rf) {
      gfx_opacity_push(TM.rowA.v);
      gfx_offset_push(0, 10 * (1 - TM.rowA.v));
    } /* what it lists changed: it fades in */
    for (int i = 0; i < P.tray.n; i++) {
      if (30 + xs[i] - P.tray.rowX.v > W || 30 + xs[i] + ws[i] - P.tray.rowX.v < 0)
        continue;
      draw_card(&P.tray.row[i], 30 + xs[i], 0, ws[i], hs[i], i == fi);
    }
    if (rf) {
      gfx_offset_pop();
      gfx_opacity_pop();
    }
    gfx_offset_pop();
    gfx_clip_pop();
  }
  if (sw) {
    gfx_offset_pop();
    gfx_opacity_pop();
  }
  gfx_offset_pop();
  gfx_scale_pop();
  gfx_opacity_pop();
}
#if SB_WINDOWED
/* ---- the mini player (core/miniwin.h): the picture, its subtitles, and with the mouse over it a few buttons that keep
   their size whatever the window's. A click on the picture plays / pauses, held it carries the window, a double click,
   Escape or the corner's button bring the window back ---- */
enum { MB_BACK, MB_PP, MB_WINDOW, MB_FF, MB_N };
static struct {
  double seen; /* the mouse last moved over it */
  Mo a;
  int over, down; /* the button under the mouse and the one pressed, + 1 */
} MP;
static void mini_box(int i, float *x, float *y, float *d) {
  float u = mini_unit(), s = i == MB_PP ? 44 * u : i == MB_WINDOW ? 28 * u : 36 * u;
  *d = s;
  *x = i == MB_WINDOW ? SB_W - 8 * u - s : SB_W / 2 - s / 2 + (i == MB_BACK ? -56 * u : i == MB_FF ? 56 * u : 0);
  *y = i == MB_WINDOW ? 8 * u : SB_H / 2 - s / 2;
}
static int mini_hit(float x, float y) {
  for (int i = 0; i < MB_N; i++) {
    float bx, by, d;
    mini_box(i, &bx, &by, &d);
    if (x >= bx && x < bx + d && y >= by && y < by + d && (i == MB_PP || i == MB_WINDOW || dur() > 0))
      return i + 1;
  }
  return 0;
}
static void mini_act(int i) {
  if (i == MB_PP)
    toggle();
  else if (i == MB_WINDOW)
    mini_set(0);
  else if (seek_by(i == MB_FF ? 1 : -1) >= 0)
    commit_seek();
}
static void mini_ptr(int type, float x, float y) {
  MP.seen = now_();
  MP.over = mini_hit(x, y);
  if (type == 1) {
    MP.down = MP.over;
    if (!MP.down)
      mini_drag(0);
  } else if (type == 0)
    mini_drag(1);
  else {
    mini_drag(2);
    if (MP.down) {
      if (MP.over == MP.down)
        mini_act(MP.down - 1);
    } else if (!mini_dragged())
      toggle();
    MP.down = 0;
  }
}
/* the keys that mean the same without the controls; 0: as in the full window (the next episode, Stop...) */
static int mini_key(int k) {
  if (k == K_BACK)
    mini_set(0);
  else if (k == K_OK)
    toggle();
  else if (k == K_LEFT || k == K_RIGHT)
    mini_act(k == K_LEFT ? MB_BACK : MB_FF);
  else
    return k == K_UP || k == K_DOWN; /* (they would open what cannot be read in it) */
  return 1;
}
static void mini_draw(void) {
  float u = mini_unit(), d;
  if (P.live) {
    text_zoom_hold(1);
    draw_subs();
    text_zoom_hold(0);
  }
  draw_art();
  int show = P.live && (now_() - MP.seen < 2 || paused());
  mo_to(&MP.a, show ? 1 : 0, .18f, C_EASE, 0);
  if (P.live && P.bufA.v > 0.001f) {
    float r = 18 * u, ph = clock_ph(0.9) * 6.2832f, cy = show ? SB_H - 34 * u : SB_H / 2;
    gfx_opacity_push(P.bufA.v);
    for (int i = 0; i <= 20; i++) {
      float an = ph - 2.356f + 1.5708f * i / 20, k = show ? 0.4f : 1;
      gfx_circle(SB_W / 2 + cosf(an) * r * k, cy + sinf(an) * r * k, 1.4f * u * k, ACC2);
    }
    gfx_opacity_pop();
  }
  if (MP.a.v <= 0.001f)
    return;
  gfx_opacity_push(MP.a.v);
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A(90));
  static const char *const IC[MB_N] = { "p_rw", NULL, "nav_unfull", "p_ff" };
  for (int i = 0; i < MB_N; i++) {
    float x, y;
    mini_box(i, &x, &y, &d);
    if ((i == MB_BACK || i == MB_FF) && dur() <= 0)
      continue; /* (a live channel) */
    if (MP.over == i + 1)
      gfx_circle(x + d / 2, y + d / 2, d / 2, WHITE_A(MP.down == i + 1 ? 70 : 46));
    float is = d * (i == MB_WINDOW ? 0.6f : 0.62f);
    icon_draw(i == MB_PP ? paused() ? "p_play" : "p_pause" : IC[i], x + (d - is) / 2, y + (d - is) / 2, is,
              WHITE_A(240));
  }
  if (dur() > 0) { /* how far it is */
    float x = 12 * u, w = SB_W - 24 * u, y = SB_H - 14 * u, h = 3 * u, k = (float)(video_time() / dur());
    gfx_rrect(x, y, w, h, h / 2, WHITE_A(70));
    gfx_rrect(x, y, w * (k < 0 ? 0 : k > 1 ? 1 : k), h, h / 2, WHITE_A(235));
  }
  gfx_opacity_pop();
}
static void mini_player_tick(float dt) {
  if (!mini_on())
    return;
  mo_tick(&MP.a, dt);
  if (!P.open || P.closing || P.failed ||
      (P.prompt.k && P.prompt.ask)) { /* over, or it needs a word with the viewer ("Are you still watching?") */
    mini_set(0);
    return;
  }
  if (P.mode == 1 || P.mode == 2 || P.mode == 4)
    hide_osd();
  int vw = video_width(), vh = video_height();
  mini_tick(vw > 0 && vh > 0 && !strcmp(P.aspect, "fit") ? (float)vw / vh : 0);
}
#endif
void player_draw(void) {
  nTopBy = 0;
  if (!P.open)
    return;
  float a = P.in.v;
#if SB_WINDOWED
  if (mini_on()) {
    mini_draw();
    return;
  }
#endif
  gfx_opacity_push(a);
  if (P.live && P.artA.v < 0.999f) {
    draw_osd();
    ph_osd_draw();
    ph_gest_draw();
    play_hold_draw();
    draw_tray();
    vol_draw();
  } else if (P.artA.v < 0.999f)
    hand_draw();
  draw_art();
  gfx_opacity_pop();
}
#if SB_PIP_APP
void player_pip_draw(void) {
  if (!P.open || P.closing)
    return;
  if (P.live && P.artA.v < 0.999f)
    draw_subs();
  draw_art();
}
/* Picture in Picture: what the film allows, told every frame, and the window's coming and going. The player ticks in it
   as ever (its place, the next episode, another source); the controls that were up are put away, an open tray stays */
static void pip_tick(void) {
  static int was;
  int on = plat_pip_on(), f = 0;
  if (P.open && !P.closing && !P.isTrailer && !P.failed && P.live) {
    VidState s = video_state();
    int plays = s == VID_PLAYING || s == VID_BUFFERING;
    f = PLAT_PIP_FILM | (plays ? PLAT_PIP_PLAYS : 0) | (dur() > 0 ? PLAT_PIP_SEEKS : 0);
    if (plays && strcmp(store_get("pictureInPicture", "true"), "false"))
      f |= PLAT_PIP_AUTO;
  }
  plat_pip_state(f);
  if (on != was) {
    was = on;
    fprintf(stderr, "[player] picture in picture %s\n", on ? "on" : "off");
    if (on && P.open) {
      player_touch_cancel();
      if (P.mode == 1)
        hide_osd();
      save_progress(1); /* (the system may end the app without a word from here on) */
    }
  }
  if (on && (!P.open || P.closing))
    plat_pip_close();
}
#endif
static void chapters_hook(const char *url, int p2p) {
  (void)url;
  (void)p2p;
  P.chapWant = 1;
}
void player_init(void) {
  video_init(SB_APP_ID);
  app_play_hook = player_play;
  player_chapters_hook = chapters_hook;
  if (getenv("SB_PLAY_ALT"))
    player_fallback(getenv("SB_PLAY_ALT")); /* development: the fallback of the SB_PLAY stream */
  if (getenv("SB_PLAY_TRSUB")) {
    TrailerSub t;
    memset(&t, 0, sizeof t);
    snprintf(t.url, sizeof t.url, "%s", getenv("SB_PLAY_TRSUB"));
    snprintf(t.lang, sizeof t.lang, "eng");
    snprintf(t.name, sizeof t.name, "English");
    snprintf(t.kind, sizeof t.kind, "srt");
    player_trailer_subs(&t, 1);
  } /* development: a caption track for an SB_PLAY trailer */
}

/* ---- the pointer in the player: moving brings the controls; pointing at a button, the bar, a prompt or a tray
   card highlights it; a click acts there as OK does: on the bar it seeks to that spot on release (a bubble shows the
   time under the pointer), on the picture it plays / pauses, beside an open tray it puts the tray away (on another
   button: that one acts) ---- */
static int in_box(float x, float y, float bx, float by, float bw, float bh) {
  return x >= bx && x <= bx + bw && y >= by && y <= by + bh;
}
static void ptr_hv(int on, float x) {
  double d = dur();
  on = on && d > 0;
  if (on) {
    const OsdGeom og = osd_geom();
    float tx = og.tx, tw = og.tw, p = (x - tx) / tw;
    P.hvP = p < 0 ? 0 : p > 1 ? 1 : p;
  }
  P.hvOn = on;
}
static void ptr_tray(float x, float y, int down) {
  for (int i = 0; i < PG.ntab && i < P.tray.ntabs; i++)
    if (in_box(x, y, PG.tabX[i], PG.tabY, PG.tabW[i], PG.tabH) && x >= PG.x && x <= PG.x + PG.w) {
      if (down && i != P.tray.tab) {
        tray_tab(i);
        P.tray.zone = 1;
      }
      return;
    }
  if (PG.src && src_tray()) {
    if (y < PG.srcTop || y > PG.srcTop + SRC_VH || x < PG.srcX || x > PG.srcX + SRC_RW)
      return;
    float ly = y - PG.srcTop + SR.y.v;
    for (int i = 0; i < SR.n; i++)
      if (ly >= SR.r[i].y && ly <= SR.r[i].y + SR.r[i].h) {
        if (!src_focusable(i))
          return;
        if (down || SR.idx != i || P.tray.onBtn)
          SR.focusPlaying = 0;
        if (SR.idx != i || P.tray.onBtn) {
          SR.idx = i;
          P.tray.onBtn = 0;
        }
        if (down)
          src_choose(i);
        return;
      }
    return;
  }
  if (P.tray.ncols) {
    for (int c = 0; c < P.tray.ncols; c++)
      if (x >= PG.colX[c] && x <= PG.colX[c] + PG.colW) {
        if (y < PG.colTop || y > PG.colBot)
          return;
        for (int i = 0; i < PG.nit[c] && i < P.tray.cols[c].n; i++)
          if (y >= PG.itY[c][i] && y <= PG.itY[c][i] + PG.itH[c][i]) {
            TItem *it = &P.tray.cols[c].items[i];
            if (!focusable(it))
              return;
            if (P.tray.c != c || P.tray.r[c] != i || P.tray.onBtn) {
              P.tray.c = c;
              P.tray.r[c] = i;
              P.tray.onBtn = 0;
              P.tray.zone = 2;
            }
            if (down)
              choose(it);
            return;
          }
        return;
      }
    return;
  }
  if (y < PG.rowY || y > PG.rowY + PG.rowH || x < PG.x || x > PG.x + PG.w)
    return;
  for (int i = 0; i < PG.nrow && i < P.tray.n; i++)
    if (x >= PG.rowX[i] && x <= PG.rowX[i] + PG.rowW[i]) {
      TItem *it = &P.tray.row[i];
      if (!focusable(it))
        return;
      if (P.tray.idx != i || P.tray.zone != 0 || P.tray.onBtn) {
        P.tray.idx = i;
        P.tray.zone = 0;
        P.tray.onBtn = 0;
      }
      if (down)
        choose(it);
      return;
    }
}
/* a desktop: the wheel over the film is its volume (5 a notch, a trackpad's swipe by its travel: core/volwheel.h; kept
   for the next film); a pill says how loud */
static int vol_pct(void) {
  int v = atoi(store_get("playerVol", "100"));
  return v < 0 ? 0 : v > 100 ? 100 : v;
}
void player_wheel(float dx, float dy) {
#if SB_WINDOWED
  static VolWheel vw;
  if (!P.open || P.closing)
    return;
#if SB_MAC_MENU
  int fine = plat_wheel_fine();
#else
  int fine = 0; /* (Windows sends a touchpad's scroll in parts of a notch) */
#endif
  int d = vw_turn(&vw, dx, dy, fine, now_());
  if (!d)
    return;
  int v = vol_pct() + d;
  v = v < 0 ? 0 : v > 100 ? 100 : v;
  char b[8];
  snprintf(b, sizeof b, "%d", v);
  store_set("playerVol", b);
  video_set_volume(v, 0);
  volMuted = 0;
  P.volUntil = now_() + 1.2;
#else
  (void)dx;
  (void)dy;
#endif
}
static void vol_tick(void) {
#if SB_WINDOWED
  int hm = video_has_media();
  if (hm && !P.volHm)
    video_set_volume(volMuted ? 0 : vol_pct(), 0);
  P.volHm = hm; /* each load starts at 100: the film's own level again */
  mo_to(&P.volA, now_() < P.volUntil ? 1 : 0, .16f, C_EASE, 0);
#endif
}
static void vol_draw(void) {
#if SB_WINDOWED
  if (P.volA.v <= 0.001f)
    return;
  int v = volMuted ? 0 : vol_pct();
  float w = 360, h = 64, x = SB_W / 2 - w / 2, y = 64;
  top_by(SB_W, y + h, P.volA.v);
  gfx_opacity_push(P.volA.v);
  gfx_rrect(x, y, w, h, h / 2, RGBA(14, 12, 22, 219));
  gfx_ring(x, y, w, h, h / 2, 1, WHITE_A(36));
  icon_draw("p_aud", x + 22, y + 14, 36, WHITE_A(v ? 230 : 110));
  float bx = x + 76, bw = w - 76 - 90, by = y + h / 2 - 4;
  gfx_rrect(bx, by, bw, 8, 4, WHITE_A(46));
  if (v > 0)
    gfx_rrect(bx, by, bw * v / 100.0f, 8, 4, WHITE_A(240));
  char t[8];
  snprintf(t, sizeof t, "%d", v);
  text_draw(t, x + w - 26, y + (h - text_line_height(26)) / 2, 26, 700, WHITE_A(255), 0, 0, ALIGN_RIGHT);
  gfx_opacity_pop();
#endif
}
/* the focused button is a pill, its name beside the icon, and all of the pill takes the pointer (#34: the icon alone
   did, so a click on the name fell through to the picture: play / pause). The pill's width is the gap opened between
   this button and the next as they slide, so it follows the slide and stops short of the next icon even when the focus
   moves mid-slide. The last button of the left group keeps its icon: nothing after it shows where its pill ends */
static float btn_ptr_w(int i) {
  float w = P.btns[i].w;
  if (i != P.bIdx || i == P.nL - 1)
    return w;
  float next_dx = i + 1 < P.nbtn ? P.btns[i + 1].dx.v : 0;
  return w + fmaxf(0, next_dx - P.btns[i].dx.v);
}
void player_ptr(int type, float x, float y) {
#if SB_WINDOWED
  if (P.open && !P.closing && mini_on()) {
    mini_ptr(type, x, y);
    return;
  }
#endif
  if (!P.open || P.closing || !P.live)
    return; /* the art is up (resolving): nothing to point at */
  const OsdGeom og = osd_geom();
  float L25 = og.barL,
        barTop = og.barTop; /* the bar's row, its times included (the track alone is a few pixels high) */
  int onBar = y >= barTop - (MAC_UI ? 8 : 0) && y <= barTop + L25 + (MAC_UI ? 8 : 0),
      onBtns = y >= og.rowTop && y <= og.rowTop + og.rowH;
  if (MAC_UI) { /* the panel only: the bar and the buttons are not where the TV's are, the picture is the rest */
    int inPanel = x >= og.px && x <= og.px + og.pw && y >= og.py && y <= og.py + og.ph;
    onBar = onBar && inPanel;
    onBtns = onBtns && inPanel;
  }
#if SB_WINDOWED
  /* a desktop: the knob follows a held button anywhere on the screen (the bar shows where it will go), the seek on
   * release */
  if (type == 0 && P.barDown) {
    ptr_hv(1, x);
    double d = dur();
    if (d > 0) {
      P.seekT = dur_from() + P.hvP * d;
      P.seekCommitAt = now_() + 1e6;
    }
    arm_hide();
    return;
  }
  if (type == 2) {
    if (P.barDown) {
      ptr_hv(1, x);
      double d = dur();
      if (d > 0) {
        P.seekT = dur_from() + P.hvP * d;
        commit_seek();
      }
      ptr_hv(onBar, x);
    }
    P.barDown = 0;
    return;
  }
#else
  if (type == 2) {
    if (P.barDown && onBar) {
      ptr_hv(1, x);
      double d = dur();
      if (d > 0) {
        P.seekT = dur_from() + P.hvP * d;
        commit_seek();
      }
    }
    P.barDown = 0;
    return;
  } /* the bar seeks on release, where the pointer is then */
#endif
  int down = type == 1;
  if (P.mode == 4) { /* the delay card: its buttons; elsewhere the picture stays as it is */
    if (DG.h > 0 && y >= DG.y && y <= DG.y + DG.h)
      for (int i = 0; i < 4; i++)
        if (x >= DG.x[i] && x <= DG.x[i] + DG.w[i]) {
          if (P.dlyF != i) {
            P.dlyF = i;
            mo_to(&P.dlyR, (float)i, .18f, C_OUT, 0);
          }
          if (down)
            dly_act(i);
          return;
        }
    return;
  }
  if (P.mode == 2) {
    if (PG.tray && in_box(x, y, PG.x, PG.y, PG.w, PG.h)) {
      ptr_tray(x, y, down);
      return;
    }
    if (down) {
      int ak = P.tray.kind < 0 ? -P.tray.kind : P.tray.kind, ob = btn_index(ak == 1 || ak == 5 ? "eps"
                                                                            : ak == 2          ? "src"
                                                                            : ak == 6          ? "party"
                                                                            : ak == 3          ? "aud"
                                                                                               : "subs");
      close_tray();
      if (onBtns)
        for (int i = 0; i < P.nbtn; i++)
          if (i != ob && x >= P.btns[i].x && x <= P.btns[i].x + P.btns[i].w) {
            P.row = 0;
            P.bIdx = i;
            act(P.btns[i].id);
            break;
          }
    }
    return;
  }
  if (P.prompt.k && PG.prompt) { /* skip intro / recap, the next-up card (all of it) */
    int pi = -1;
    if (PG.card) {
      if (in_box(x, y, PG.prX[0], PG.prY[0], PG.prW[0], PG.prH[0]))
        pi = P.prompt.nbtn - 1;
    } else
      for (int i = 0; i < PG.npr && i < P.prompt.nbtn; i++)
        if (in_box(x, y, PG.prX[i], PG.prY[i], PG.prW[i], PG.prH[i]))
          pi = i;
    if (pi >= 0) {
      if (P.mode != 3 || P.prompt.idx != pi) {
        /* (the controls stay away: they would lift the button from under the pointer, and theirs would take its place)
         */
        P.mode = 3;
        P.prompt.idx = pi;
      }
      ptr_hv(0, x);
      if (down)
        prompt_go(pi);
      return;
    }
  }
  if (P.mode == 0 || P.mode == 3) {
    if (P.mode == 3)
      P.mode = 0;
    show_osd(1);
  } else
    arm_hide(); /* moving brings the controls */
  if (onBtns)
    for (int i = 0; i < P.nbtn; i++)
      if (x >= P.btns[i].x && x <= P.btns[i].x + btn_ptr_w(i)) {
        if (P.row != 0 || P.bIdx != i) {
          P.row = 0;
          P.bIdx = i;
        }
        ptr_hv(0, x);
        if (down)
          act(P.btns[i].id);
        return;
      }
  if (onBar) {
    if (P.row != 1)
      P.row = 1;
    ptr_hv(1, x);
    if (down) {
      P.barDown = 1;
#if SB_WINDOWED
      {
        double d = dur();
        if (d > 0) {
          P.seekT = dur_from() + P.hvP * d;
          P.seekCommitAt = now_() + 1e6;
        }
      }
#endif
    }
    return;
  } /* the bar, its times included */
  ptr_hv(0, x);
#if SB_WINDOWED
  if (!down && P.mode == 1)
    P.hideAt = now_() + 2.5; /* over the picture, not a control: the controls go sooner than after a key */
#endif
  if (down) {
    if (P.seekT >= 0)
      commit_seek();
    else
      toggle();
    show_osd(1);
  } /* the picture: play / pause */
}

/* ---- a phone's fingers (core/form.h; the film is sideways, the canvas the TV's): a tap shows or hides the controls,
   the big buttons in the middle step back 10 s, play or pause and step on 10 s, a double tap on the left or right
   third steps back or on (each further tap adds a step), the bar is dragged to a place, Back is at the top left;
   the trays, the buttons' row and the prompts take a tap as a click (player_ptr).
   A double tap is timed as Android times one: the second finger lands within 300 ms of the first one lifting, on the
   events' own clock (a slow frame, such as the one that brings the controls in, must not stretch the gap) ---- */
#define DTAP_MS 300
static struct {
  int down, moved, onBar, barLater, lastSide, osdBefore, quick, menuDrag;
  float x0, y0, ylast, acc, menuOff0;
  unsigned lastUpMs, downMs, gapMs; /* when the last tap on the film lifted (0: no tap to follow); this finger's landing
                                       and how long after that lift */
} TP;
#define DTAP_HOLD_MS 450 /* a second finger left down this long is a press, not a tap */
static int ph_side(float x) {
  return x < SB_W / 3 ? -1 : x > SB_W * 2 / 3 ? 1 : 0;
}
static float tdp(void) {
  float s = gfx_scale();
  return s > 0 ? form_density() / s : 1;
} /* layout units per dp */
/* ---- a phone's controls (core/form.h): one table of rectangles, PHG, filled by ph_geo() from the canvas, the dp and
   the system's insets. The drawing and the finger's hit tests both read it, nothing else holds a number. Sizes are in
   dp (tdp() layout units each); the mockups in so/phone-player-mockups are the reference ---- */
typedef struct {
  float x, y, w, h;
} PhR;
#define PH_ACTS 8
#define PH_ROWS 12
static struct PhGeo {
  float d, W, H, sl, sr, gb; /* a dp, the canvas, the sides (cutouts) and the bottom gesture inset */
  PhR back, more, air, rw, pp, ff, band, chip, panel;
#if SB_PIP
  PhR pip;
#endif
  float topY, titleX, titleW, cy, barX, barW, barCy, timesY, k;
  int nact;
  struct {
    PhR r;
    const char *id, *icon;
    char lb[48];
    int iconOnly;
  } act[PH_ACTS];
  int nrow; /* the menu's rows: its own, then what the row had no room for */
  struct {
    PhR r;
    const char *id;
    char lb[48];
    int on;
  } row[PH_ROWS];
} PHG;
/* a rectangle reaches the "+10 s" button of a phone's controls (as they were drawn last) */
static int ph_forward_in(float x, float y, float w, float h) {
  const PhR *r = &PHG.ff;
  return r->w > 0 && x < r->x + r->w && x + w > r->x && y < r->y + r->h && y + h > r->y;
}
static const float PH_RATES[6] = {
  1, 1.25f, 1.5f, 2, 0.5f, 0.75f
}; /* a tap on Speed steps through them in this order */
static int ph_rate_sync(void) {
  P.partyRate = 0;
  return video_set_rate(GS.holdOn || P.playHold.active ? 2 : PH_RATES[P.rateI]);
}
static float speed_chosen(void) { /* the speed the film goes on at (not a held 2x, nor a party's correction) */
  return video_rate_supported() ? PH_RATES[P.rateI] : 1;
}
float player_cast_rate(void) {
  if (!P.open || P.closing || !video_rate_supported())
    return 1;
  return GS.holdOn || P.playHold.active ? 2 : P.partyRate > 0 ? P.partyRate : PH_RATES[P.rateI];
}
void player_party_set_rate(float rate) {
  if (P.open && !P.closing && video_rate_supported() && video_set_rate(rate))
    P.partyRate = rate;
}
void player_party_reset_rate(void) {
  if (P.partyRate > 0)
    ph_rate_sync();
}
int player_cast_seekable(void) {
  return P.open && !P.closing && !P.failed && P.live && dur() > 0;
}
#define PLAY_HOLD_S .45
/* ---- Play/Pause hold: a short release toggles; a long press temporarily plays at 2x ---- */
void player_key_cancel(void) {
  if (!P.playHold.down && !P.playHold.active)
    return;
  int active = P.playHold.active;
  memset(&P.playHold, 0, sizeof P.playHold);
  mo_to(&P.playHoldA, 0, .3f, C_EASE, 0);
  if (active && !ph_rate_sync())
    toast(T("Could not change playback speed"), 3000, NULL);
}
static int play_hold_valid(void) {
  int state = video_state();
  return P.open && !P.closing && P.started && P.live && !P.failed && state != VID_ENDED && state != VID_ERROR &&
         !strcmp(store_get("holdToBoost", "false"), "true") && (state == VID_PAUSED) == P.playHold.pausedAtDown;
}
static int play_hold_key(int down, int play) {
  if (!down) {
    if (!P.playHold.down)
      return 0;
    int tap = !P.playHold.longPress && now_() - P.playHold.at < PLAY_HOLD_S && play_hold_valid();
    int playKey = P.playHold.play;
    player_key_cancel();
    if (tap) {
      if (!playKey)
        toggle();
      else if (paused())
        video_play(); /* (Play on a playing film: only the controls) */
      if (P.mode != 4)
        show_osd(1);
    }
    return 1;
  }
  if (P.playHold.down)
    return 1;
  if (strcmp(store_get("holdToBoost", "false"), "true") || !speed_ok())
    return 0;
  if (!app_key_held()) {
    P.playHold.down = 1;
    P.playHold.at = now_();
    P.playHold.pausedAtDown = paused();
    P.playHold.play = play;
  }
  return 1;
}
static void play_hold_tick(void) {
  if (!P.playHold.down)
    return;
  if (!play_hold_valid()) {
    player_key_cancel();
    return;
  }
  if (!P.playHold.longPress && now_() - P.playHold.at >= PLAY_HOLD_S) {
    P.playHold.longPress = 1;
    if (!paused()) {
      if (video_set_rate(2)) {
        P.playHold.active = 1;
        mo_to(&P.playHoldA, 1, .4f, C_EASE, 0);
      } else
        toast(T("Could not change playback speed"), 3000, NULL);
    }
  }
}
/* the way the sound goes out is known only once it plays (another source, another audio track): a speed chosen before
   that the TV's own decoder can't follow is taken back, and said */
static void speed_tick(void) {
#if defined(__ANDROID__)
  if (!P.live || !P.rateI || P.partyRate > 0 || GS.holdOn || P.playHold.active || ph_rate_sync())
    return;
  P.rateI = 0;
  ph_rate_sync();
  toast(T("Could not change playback speed"), 3000, NULL);
#endif
}
static void play_hold_draw(void) {
  float a = P.playHoldA.v;
  if (a <= 0.001f || (form_touch() && GS.chipA.v > 0.01f))
    return;
  int rtl = app_rtl();
  float st = 0, sb = 0, sl = 0, sr = 0;
  form_safe(&st, &sb, &sl, &sr);
  float tw = text_width("2x", 26, 600, -0.1f), w = 56 + tw + 8 + 26, h = 72, x = (SB_W - w) / 2,
        y = -h + (st + 64 + h) * a, pen = rtl ? x + w - 28 : x + 28;
  top_by(SB_W, y + h, a);
  gfx_opacity_push(a);
  notice_card(x, y, w, h);
  text_draw("2x", pen, y + (h - text_line_height(26)) / 2, 26, 600, WHITE_A(255), -0.1f, 0,
            rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  icon_draw("p_ffx", rtl ? pen - tw - 8 - 26 : pen + tw + 8, y + (h - 26) / 2, 26, WHITE_A(255));
  gfx_opacity_pop();
}
/* ---- phone controls ---- */
static int ph_px(float sp) {
  return (int)(sp * tdp() + 0.5f);
}
static int ph_hit(const PhR *r, float x, float y) {
  return x >= r->x && x <= r->x + r->w && y >= r->y && y <= r->y + r->h;
}
static void ph_rate_text(char *out, size_t cap) {
  float r = PH_RATES[P.rateI];
  if (r == (int)r)
    snprintf(out, cap, "%d×", (int)r);
  else if (r * 10 == (int)(r * 10))
    snprintf(out, cap, "%.1f×", r);
  else
    snprintf(out, cap, "%.2f×", r);
}
#if SB_WINDOWED
/* [ and ]: the Speed choice's rates a step slower or faster, from 0.5× to 2×, said in a toast */
static void rate_step(int d) {
  if (live_tv())
    return;
  static const int order[6] = { 4, 5, 0, 1, 2, 3 }; /* PH_RATES from the slowest */
  int at = 2;
  for (int i = 0; i < 6; i++)
    if (order[i] == P.rateI)
      at = i;
  at = at + d < 0 ? 0 : at + d > 5 ? 5 : at + d;
  int was = P.rateI;
  P.rateI = order[at];
  if (!video_rate_supported() || !ph_rate_sync()) {
    P.rateI = was;
    toast(T("Could not change playback speed"), 3000, NULL);
    return;
  }
  char t[16];
  ph_rate_text(t, sizeof t);
  toast(t, 1500, NULL);
}
#endif
/* a desktop's keyboard over the film, as the character typed (so the + or [ of any layout works, and nothing typed goes
   to the page under the film): F full screen, P the mini player, M mute, + (or =) and - the volume by 5, [ and ] the speed */
void player_desk_text(const char *t) {
#if SB_WINDOWED
  if (!P.open || P.closing || !t[0] || t[1])
    return;
  int c = tolower((unsigned char)t[0]);
  if (app_text_held && (c == 'f' || c == 'm' || c == 'p'))
    return; /* a held key: + - [ ] go on stepping, a toggle does not */
  if (c == 'f')
    plat_fullscreen_toggle();
  else if (c == 'p')
    mini_set(!mini_on());
  else if (c == 'm') {
    volMuted = !volMuted;
    video_set_volume(volMuted ? 0 : vol_pct(), 0);
    P.volUntil = now_() + 1.2;
  } else if (c == '+' || c == '=' || c == '-') {
    int v = vol_pct() + (c == '-' ? -5 : 5);
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    char b[8];
    snprintf(b, sizeof b, "%d", v);
    store_set("playerVol", b);
    volMuted = 0;
    video_set_volume(v, 0);
    P.volUntil = now_() + 1.2;
  } else if (c == '[' || c == ']')
    rate_step(c == ']' ? 1 : -1);
  else if (P.mode >= 2 || !P.live || P.failed)
    return; /* (a list is open, or there is no picture to move in) */
  /* as web players have them: 0 to 9 the place in tenths of the film, J and L back and forward, K play and pause */
  else if (c >= '0' && c <= '9' && dur() > 0 && !P.barDown && !app_text_held) {
    show_osd(1); /* the bar says where it went */
    P.seekT = dur() * (c - '0') / 10;
    commit_seek();
  } else if (c == 'j' || c == 'l')
    seek_by(c == 'l' ? 1 : -1); /* (as the arrows: more presses add up) */
  else if (c == 'k' && !app_text_held) {
    player_key(K_PLAYPAUSE, 1);
    player_key(K_PLAYPAUSE, 0);
  }
#else
  (void)t;
#endif
}
/* a label's width, kept for each place in the row until its words, their size or the language change */
static float ph_lw(int slot, const char *lb) {
  static struct {
    char lb[48];
    float w, px;
    unsigned gen;
  } c[PH_ACTS + PH_ROWS];
  float px = ph_px(13);
  if (c[slot].gen != i18n_gen() || c[slot].px != px || strcmp(c[slot].lb, lb)) {
    c[slot].gen = i18n_gen();
    c[slot].px = px;
    snprintf(c[slot].lb, sizeof c[slot].lb, "%s", lb);
    c[slot].w = text_width(lb, px, 500, 0);
  }
  return c[slot].w;
}
static int ph_audio_n(void) { /* the tracks in the file, asked twice a second at most */
  static double at;
  static int n;
  if (now_() - at > 0.5 || now_() < at) {
    AudioTracks tracks;
    audio_read(&tracks);
    n = tracks.nFile ? tracks.nFile : tracks.nNative;
    at = now_();
  }
  return n;
}
/* the action row's candidates in the order the spec gives (then what the row can't hold, Sources first, Speed, the
   picture size) */
static const char *ph_item_label(const char *id, char *buf, size_t cap) {
  if (!strcmp(id, "spd")) {
    char r[16];
    ph_rate_text(r, sizeof r);
    snprintf(buf, cap, "%s (%s)", T("Speed"), r);
  } else if (!strcmp(id, "lock"))
    snprintf(buf, cap, "%s", T("Lock"));
  else if (!strcmp(id, "eps"))
    snprintf(buf, cap, "%s", T("Episodes"));
  else if (!strcmp(id, "subs") || !strcmp(id, "cc"))
    snprintf(buf, cap, "%s", T("Subtitles"));
  else if (!strcmp(id, "aud"))
    snprintf(buf, cap, "%s", T("Audio"));
  else if (!strcmp(id, "asp"))
    snprintf(buf, cap, "%s",
             !strcmp(P.aspect, "fill")   ? T("Fill")
             : !strcmp(P.aspect, "zoom") ? T("Zoom")
                                         : T("Original"));
  else if (!strcmp(id, "nxt"))
    snprintf(buf, cap, "%s", T("Next episode"));
  else if (!strcmp(id, "live"))
    snprintf(buf, cap, "%s", T("Go to live"));
  else
    snprintf(buf, cap, "%s", T("Sources"));
  return buf;
}
static const char *ph_item_icon(const char *id) {
  return !strcmp(id, "spd")    ? "p_speed"
         : !strcmp(id, "lock") ? "p_lock"
         : !strcmp(id, "eps")  ? "p_eps"
         : !strcmp(id, "aud")  ? "p_aud"
         : !strcmp(id, "asp")  ? "p_asp"
         : !strcmp(id, "nxt")  ? "p_next"
         : !strcmp(id, "live") ? "p_ffx"
         : !strcmp(id, "src")  ? "p_src"
                               : "p_subs";
}
static void ph_row_add(const char *id, const char *lb, int on) {
  if (PHG.nrow >= PH_ROWS)
    return;
  PHG.row[PHG.nrow].id = id;
  snprintf(PHG.row[PHG.nrow].lb, 48, "%s", lb);
  PHG.row[PHG.nrow].on = on;
  PHG.nrow++;
}
static int ph_item_centre(const char *id, float *x, float *y) {
  for (int i = 0; i < PHG.nact; i++)
    if (!strcmp(PHG.act[i].id, id)) {
      *x = PHG.act[i].r.x + PHG.act[i].r.w / 2;
      *y = PHG.act[i].r.y + PHG.act[i].r.h / 2;
      return 1;
    }
  if (PHG.more.w > 0) {
    *x = PHG.more.x + PHG.more.w / 2;
    *y = PHG.more.y + PHG.more.h / 2;
    return 1;
  }
  return 0;
}
static void ph_geo(void) {
  float d = tdp(), W = SB_W, H = SB_H, st = 0, sb = 0, sl = 0, sr = 0;
  form_safe(&st, &sb, &sl, &sr);
  int gl = 0, gt = 0, gr = 0, gb = 0;
  plat_gesture_insets(&gl, &gt, &gr, &gb);
  float gs = gfx_scale();
  PHG.d = d;
  PHG.W = W;
  PHG.H = H;
  PHG.sl = fmaxf(40 * d, sl);
  PHG.sr = fmaxf(40 * d, sr);
  PHG.gb = gs > 0 ? gb / gs : 0;
  float k = form_tablet() ? 1.25f : 1;
  PHG.k = k;
  /* the top: Back, the title, the menu's dots */
  PHG.topY = st;
  PHG.back = (PhR){ PHG.sl - 12 * d, st + 8 * d, 48 * d, 48 * d };
  PHG.more = (PhR){ W - fmaxf(16 * d, sr) - 48 * d, st + 8 * d, 48 * d, 48 * d };
  PHG.titleX = PHG.back.x + 56 * d;
  PHG.titleW = PHG.more.x - PHG.titleX - 8 * d;
#if SB_ROUTE_PICKER
  PHG.air = (PhR){ PHG.more.x - 44 * d, PHG.more.y + 2 * d, 44 * d, 44 * d }; /* AirPlay, left of the dots */
  PHG.titleW -= 44 * d;
#endif
#if SB_PIP
  if (video_pip_supported() && !P.isTrailer) { /* picture in picture, left of AirPlay */
    PHG.pip = (PhR){ PHG.air.x - 44 * d, PHG.air.y, 44 * d, 44 * d };
    PHG.titleW -= 44 * d;
  } else
    PHG.pip = (PhR){ 0, 0, 0, 0 };
#endif
  /* the middle */
  float gap = form_tablet() ? fminf(0.15f * W, 160 * d) : 72 * d, cx = W / 2;
  PHG.cy = H / 2 - 6 * d;
  float ps = 76 * d * k, ss = 64 * d * k, off = ps / 2 + gap + ss / 2;
  PHG.pp = (PhR){ cx - ps / 2, PHG.cy - ps / 2, ps, ps };
  PHG.rw = (PhR){ cx - off - ss / 2, PHG.cy - ss / 2, ss, ss };
  PHG.ff = (PhR){ cx + off - ss / 2, PHG.cy - ss / 2, ss, ss };
  /* the bottom, 14 dp over the screen's edge (or a cutout there): the action row, the bar, the times. The system's
     gesture strip may lie under the row: a tap there is the app's, only a swipe starting in it is the system's */
  float yb = H - sb - 14 * d, ay = yb - 48 * d;
  PHG.barX = PHG.sl;
  PHG.barW = W - PHG.sl - PHG.sr;
  PHG.barCy = ay - 6 * d - 2 * d;
  PHG.timesY = PHG.barCy - 2 * d - 8 * d - text_line_height(ph_px(12));
  PHG.band = (PhR){ PHG.barX, PHG.barCy - 24 * d, PHG.barW, fminf(48 * d, ay - (PHG.barCy - 24 * d)) };
  /* which items the row holds */
  const char *ids[PH_ACTS];
  int n = 0, trailer = P.isTrailer;
  int live = live_tv();
  if (speed_ok())
    ids[n++] = "spd";
  if (live && P.lw.behind > 0)
    ids[n++] = "live";
  ids[n++] = "lock";
  if (!trailer && episodic() && P.videos && cJSON_GetArraySize(P.videos))
    ids[n++] = "eps";
  if (trailer) {
    if (trSubsN)
      ids[n++] = "cc";
  } else if (!live || P.nEmb || P.nExt)
    ids[n++] = "subs";
  if (!trailer && ph_audio_n() > 0)
    ids[n++] = "aud";
  ids[n++] = "asp";
  if (!trailer && !one_source())
    ids[n++] = P.next.has ? "nxt" : "src";
  /* does it fit? no: Sources goes into the menu, then Speed, then the picture size; still no: icons alone */
  static const char *const moveOrder[3] = { "src", "spd", "asp" };
  const char *moved[3] = { NULL, NULL, NULL };
  int nm = 0, iconOnly = 0;
  float rowW = W - PHG.sl - PHG.sr + 20 * d, minGap = 8 * d;
  for (int pass = 0; pass < 4; pass++) {
    float sum = 0;
    for (int i = 0; i < n; i++) {
      char lb[48];
      ph_item_label(ids[i], lb, sizeof lb);
      sum += iconOnly ? 48 * d : 20 * d + 20 * d + 8 * d + ph_lw(i, lb);
    }
    if (n < 2 || sum + (n - 1) * minGap <= rowW)
      break;
    if (pass < 3) {
      int found = 0;
      for (int i = 0; i < n && !found; i++)
        if (!strcmp(ids[i], moveOrder[pass])) {
          for (int j = i; j + 1 < n; j++)
            ids[j] = ids[j + 1];
          n--;
          moved[nm++] = moveOrder[pass];
          found = 1;
        }
    } else
      iconOnly = 1;
  }
  PHG.nact = n;
  float wsum = 0, ws[PH_ACTS];
  for (int i = 0; i < n; i++) {
    char lb[48];
    ph_item_label(ids[i], lb, sizeof lb);
    ws[i] = iconOnly ? 48 * d : 20 * d + 20 * d + 8 * d + ph_lw(i, lb);
    wsum += ws[i];
    PHG.act[i].id = ids[i];
    PHG.act[i].icon = ph_item_icon(ids[i]);
    snprintf(PHG.act[i].lb, 48, "%s", lb);
    PHG.act[i].iconOnly = iconOnly;
  }
  float gp = n > 1 ? (rowW - wsum) / (n - 1) : 0, x = PHG.sl - 10 * d;
  if (n == 1)
    x = PHG.sl - 10 * d;
  for (int i = 0; i < n; i++) {
    PHG.act[i].r = (PhR){ x, ay, ws[i], 48 * d };
    x += ws[i] + gp;
  }
  /* the menu: what the player offers, then what the row moved (and, icon-only, every label) */
  PHG.nrow = 0;
  if (P.menu || P.phM.v > 0.01f) {
    if (!trailer && !live)
      ph_row_add("beg", T("Play from the beginning"), 0);
    if (!trailer && btn_index("party") >= 0)
      ph_row_add("party", T("Watch Together"), 0);
#if SB_PIP_APP
    if (!trailer && plat_pip_ok())
      ph_row_add("pip", T("Picture in Picture"), 0);
#endif
    if (next_source_ok())
      ph_row_add("nsrc", T("Next source"), 0);
    if (sleep_btn_on()) {
      char sl[48];
      sleep_label(sl, sizeof sl);
      ph_row_add("slp", sl, sleepT.mode != 0);
    }
    ph_row_add("nerd", T("Stats for nerds"), nerds_on());
    for (int i = 0; i < nm; i++) {
      char lb[48];
      ph_item_label(moved[i], lb, sizeof lb);
      ph_row_add(moved[i], lb, 0);
    }
    if (iconOnly)
      for (int i = 0; i < n; i++)
        if (strcmp(ids[i], "lock"))
          ph_row_add(ids[i], PHG.act[i].lb, 0);
    float mw = 0;
    for (int i = 0; i < PHG.nrow; i++) {
      float w = text_width(PHG.row[i].lb, ph_px(15), 500, 0);
      mw = w > mw ? w : mw;
    }
    mw = fmaxf(200 * d, mw + 32 * d + 36 * d + 8 * d);
    float px = PHG.more.x + PHG.more.w - mw, py = PHG.more.y + PHG.more.h + 4 * d;
    float full = PHG.nrow * 48 * d + 8 * d, room = H - 12 * d - py;
    if (room < fminf(full, 56 * d)) { /* (a short window: the panel moves up to stay on the screen) */
      py = H - 12 * d - fminf(full, 56 * d);
      room = H - 12 * d - py;
    }
    float ph = full > room ? room : full;
    GS.menuMax = full - ph; /* (short screens: the list scrolls inside the panel) */
    GS.menuOff = fminf(fmaxf(GS.menuOff, 0), GS.menuMax);
    PHG.panel = (PhR){ px, py, mw, ph };
    for (int i = 0; i < PHG.nrow; i++)
      PHG.row[i].r = (PhR){ px, py + 4 * d + i * 48 * d - GS.menuOff, mw, 48 * d };
  } else
    GS.menuOff = GS.menuMax = 0;
  /* the lock chip, bottom centre */
  if (P.locked) {
    const char *l1 = T("Screen locked"), *l2 = T("Tap to unlock");
    float w1 = text_width(l1, ph_px(14), 600, 0), w2 = text_width(l2, ph_px(12), 400, 0), tw = fmaxf(w1, w2);
    float cw = 16 * d + 22 * d + 12 * d + tw + 22 * d,
          ch = fmaxf(56 * d, 20 * d + text_line_height(ph_px(14)) + d + text_line_height(ph_px(12)));
    PHG.chip = (PhR){ W / 2 - cw / 2, H - fmaxf(28 * d, PHG.gb + 14 * d) - ch, cw, ch };
  }
}
#if SB_ROUTE_PICKER
/* AirPlay and the other outputs (AVRoutePickerView, platform/ios): a view of the system's own over the top row, which
   fades with the controls and goes with them (the menu open, a finger on the bar, the screen locked, the screensaver,
   the player closed); the canvas' units are handed over with the canvas' width */
static void route_picker_tick(void) {
  float a = 0;
  if (P.open && !P.closing && form_touch() && P.live && P.artA.v < 0.999f && !saver_covers())
    a = P.in.v * P.phA.v * P.phS.v * (1 - P.phM.v);
  plat_route_picker(PHG.air.x, PHG.air.y, PHG.air.w, SB_W, a > 0.01f ? a : 0);
  static int said; /* (once until the app is closed: whoever picks a speaker knows) */
  if (plat_route_sound_only() && P.open && !P.closing && !said) {
    said = 1;
    toast(T("AirPlay sends only the sound. For the picture on a TV, use Screen Mirroring in Control Center"), 7000,
          NULL);
  }
}
#endif
/* the shades: black 66 % at the top, 30 % from 24 % to 56 % of the height, 82 % at the bottom */
static void ph_shades(void) {
  float a = P.phA.v;
  if (a <= 0.001f)
    return;
  float W = SB_W, H = SB_H;
  gfx_opacity_push(a);
  gfx_rrect_v(0, 0, W, H * 0.24f, 0, BLACK_A(168), BLACK_A(77));
  gfx_rect(0, H * 0.24f, W, H * 0.32f, BLACK_A(77));
  gfx_rrect_v(0, H * 0.56f, W, H * 0.44f, 0, BLACK_A(77), BLACK_A(209));
  gfx_opacity_pop();
}
/* the time for the bar's ends and the scrub bubble: m:ss or h:mm:ss */
static void ph_clock(double s, char *out, size_t cap) {
  if (s < 0)
    s = 0;
  fmt_time(s, out, cap);
}
static void ph_osd_draw(void) {
  if (!form_touch() || !P.live)
    return;
  float a = P.phA.v, d = tdp(), H = SB_H, W = SB_W;
  /* the controls are hidden and a seek runs (a double tap): a 3 dp line along the very bottom */
  if (a <= 0.01f && P.skm && !P.osd && P.barA.v > 0.01f && dur() > 0) {
    double t = P.seekT >= 0 ? P.seekT : video_time();
    float p = fminf(1, fmaxf(0, (float)((t - dur_from()) / dur())));
    gfx_opacity_push(P.barA.v);
    gfx_rect(0, H - 3 * d, W, 3 * d, WHITE_A(71));
    gfx_rect(0, H - 3 * d, W * p, 3 * d, ACC);
    gfx_opacity_pop();
  }
  if (a > 0.01f || P.phM.v > 0.01f || (P.phC.v > 0.01f && P.locked))
    ph_geo(); /* (once a frame, and only while something of it shows) */
  if (a > 0.01f) {
    float s = P.phS.v; /* (a finger on the bar: everything else steps back) */
    gfx_opacity_push(a);
    /* the top: Back, the title over its second line, the menu's dots */
    if (s > 0.01f) {
      gfx_opacity_push(s);
      icon_draw("ph_back", PHG.back.x + 12 * d, PHG.back.y + 12 * d, 24 * d, WHITE_A(255));
      icon_draw("ph_more", PHG.more.x + 13 * d, PHG.more.y + 13 * d, 22 * d, WHITE_A(255));
#if SB_PIP
      if (PHG.pip.w > 0)
        icon_draw(video_pip() ? "ph_pipback" : "ph_pip", PHG.pip.x + 10 * d, PHG.pip.y + 10 * d, 24 * d, WHITE_A(255));
#endif
      char l2[160] = "";
      if (P.isTrailer)
        l2[0] = 0;
      else if (P.episode > 0) {
        char se[16];
        if (P.season >= 0)
          snprintf(se, sizeof se, "%s", Tep(P.season, P.episode, ":"));
        else
          snprintf(se, sizeof se, "%s", Tep(-1, P.episode, ""));
        snprintf(l2, sizeof l2, "%s%s%s", se, P.epTitle[0] ? " · " : "", P.epTitle);
      } else if (live_tv()) {
        char ago[20];
        live_ago(P.lw.behind, ago, sizeof ago);
        snprintf(l2, sizeof l2, "%s%s%s", P.lw.behind > 0 ? ago : T("LIVE"), P.on.title[0] ? " · " : "", P.on.title);
      } else {
        double du = dur();
        char rt[32] = "";
        if (du > 0) {
          char h[16], m[16];
          int mins = (int)(du / 60 + 0.5);
          snprintf(h, sizeof h, "%d", mins / 60);
          snprintf(m, sizeof m, "%d", mins % 60);
          if (mins >= 60)
            snprintf(rt, sizeof rt, "%s %s", T1("{h}h", "h", h), T1("{m}m", "m", m));
          else
            snprintf(rt, sizeof rt, "%s", T1("{m}m", "m", m));
        }
        snprintf(l2, sizeof l2, "%s%s%s", P.year, P.year[0] && rt[0] ? " · " : "", rt);
      }
      int p1 = ph_px(16), p2 = ph_px(12);
      float bh = text_line_height(p1) + d + (l2[0] ? text_line_height(p2) : 0), ty = PHG.topY + 32 * d - bh / 2;
      text_draw(P.name, PHG.titleX, ty, p1, 600, WHITE_A(255), 0, PHG.titleW, ALIGN_LEFT);
      if (l2[0])
        text_draw(l2, PHG.titleX, ty + text_line_height(p1) + d, p2, 400, WHITE_A(184), 0, PHG.titleW, ALIGN_LEFT);
      /* the middle: back and on, play / pause (the loading ring takes its place) */
      int step = atoi(store_get("seekStep", "10"));
      if (step <= 0)
        step = 10;
      char sn[8];
      snprintf(sn, sizeof sn, "%d", step);
      float isz = 50 * d * PHG.k, cx = PHG.rw.x + PHG.rw.w / 2, cy = PHG.cy;
      if (live_tv()) { /* a channel: the ones beside it instead of the steps */
        float zs = 40 * d * PHG.k;
        if (P.zap) {
          icon_draw("p_prev", cx - zs / 2, cy - zs / 2, zs, WHITE_A(255));
          icon_draw("p_next", PHG.ff.x + PHG.ff.w / 2 - zs / 2, cy - zs / 2, zs, WHITE_A(255));
        }
      } else {
        icon_draw("p_ring10", cx - isz / 2, cy - isz / 2, isz, WHITE_A(255));
        text_draw(sn, cx, cy + 0.04f * isz - text_line_height(ph_px(13 * PHG.k)) / 2.0f, ph_px(13 * PHG.k), 700,
                  WHITE_A(255), 0, 0, ALIGN_CENTER);
        cx = PHG.ff.x + PHG.ff.w / 2;
        icon_draw("p_ring10f", cx - isz / 2, cy - isz / 2, isz, WHITE_A(255));
        text_draw(sn, cx, cy + 0.04f * isz - text_line_height(ph_px(13 * PHG.k)) / 2.0f, ph_px(13 * PHG.k), 700,
                  WHITE_A(255), 0, 0, ALIGN_CENTER);
      }
      float psz = 56 * d * PHG.k, pk = 1 - fminf(1, P.bufA.v * 1.5f);
      if (pk > 0.01f) {
        gfx_opacity_push(pk);
        icon_draw(paused() ? "p_play" : "p_pause", PHG.pp.x + PHG.pp.w / 2 - psz / 2, PHG.cy - psz / 2, psz,
                  WHITE_A(255));
        gfx_opacity_pop();
      }
      /* the action row */
      for (int i = 0; i < PHG.nact; i++) {
        const PhR *r = &PHG.act[i].r;
        float ix = PHG.act[i].iconOnly ? r->x + r->w / 2 - 10 * d : r->x + 10 * d;
        icon_draw(PHG.act[i].icon, ix, r->y + 14 * d, 20 * d, WHITE_A(242));
        if (!PHG.act[i].iconOnly)
          text_draw(PHG.act[i].lb, r->x + 38 * d, r->y + (r->h - text_line_height(ph_px(13))) / 2, ph_px(13), 500,
                    WHITE_A(235), 0, 0, ALIGN_LEFT);
      }
      gfx_opacity_pop();
    }
    /* the bar: its times, the track (buffered, played), the knob; lower while a finger scrubs, the row gone */
    double du = dur(), t = P.seekT >= 0 ? P.seekT : video_time();
    float p = du > 0 ? fminf(1, fmaxf(0, (float)(t / du))) : 0, dy = 40 * d * (1 - s);
    char c1[24], c2[40];
    ph_clock(t, c1, sizeof c1);
    live_ago(du - t, c2, sizeof c2);
    int live = live_tv();
    if (live)
      p = live_line(t, c1, sizeof c1, c2, sizeof c2);
    if (bar_shown()) {
      int p12 = ph_px(12);
      float th = (P.barDown || P.scrub) ? 6 * d : 4 * d, cy = PHG.barCy + dy, ty = cy - th / 2;
      text_draw(c1, PHG.barX, PHG.timesY + dy, p12, 500, WHITE_A(224), 0, 0, ALIGN_LEFT);
      text_draw(c2, PHG.barX + PHG.barW, PHG.timesY + dy, p12, 500, WHITE_A(224), 0, 0, ALIGN_RIGHT);
      gfx_rrect(PHG.barX, ty, PHG.barW, th, th / 2, WHITE_A(71));
      float be = du > 0 && !live ? (float)(video_buffered_end() / du) : 0;
      if (be > p)
        gfx_rrect(PHG.barX, ty, PHG.barW * fminf(be, 1), th, th / 2, WHITE_A(107));
      gfx_rrect(PHG.barX, ty, PHG.barW * p, th, th / 2, ACC);
      float kx = PHG.barX + roundf(PHG.barW * p);
      if (du > 0 || !live) {
        gfx_circle(kx, cy, 7 * d + 1.5f * d, RGBA(18, 18, 20, 153));
        gfx_circle(kx, cy, 7 * d, ACC);
      }
      /* the bubble: the time it will land on over the change */
      if (P.scrub && du > 0) {
        char b1[24], b2[20], dl[16];
        double dd = t - video_time();
        if (live)
          live_ago(dur_from() + du - t, b1, sizeof b1);
        else
          ph_clock(t, b1, sizeof b1);
        ph_clock(dd < 0 ? -dd : dd, dl, sizeof dl);
        snprintf(b2, sizeof b2, "%s%s", dd < 0 ? "-" : "+", dl);
        int pa = ph_px(15), pb = ph_px(11);
        float w1 = text_width(b1, pa, 700, 0), w2 = text_width(b2, pb, 400, 0), bw = fmaxf(w1, w2) + 20 * d,
              bh = 12 * d + text_line_height(pa) + text_line_height(pb), bx = kx - bw / 2, by = cy - 41 * d - bh;
        bx = fminf(fmaxf(bx, 4 * d), W - bw - 4 * d);
        preview_draw(kx, by - 8 * d, 132 * d);
        gfx_rrect(bx, by, bw, bh, 10 * d, RGBA(18, 18, 20, 224));
        text_draw(b1, bx + bw / 2, by + 6 * d, pa, 700, WHITE_A(255), 0, 0, ALIGN_CENTER);
        text_draw(b2, bx + bw / 2, by + 6 * d + text_line_height(pa), pb, 400, WHITE_A(184), 0, 0, ALIGN_CENTER);
      }
    }
    gfx_opacity_pop();
  }
  /* the menu */
  if (P.phM.v > 0.01f) {
    gfx_opacity_push(P.phM.v);
    gfx_rrect(PHG.panel.x, PHG.panel.y, PHG.panel.w, PHG.panel.h, 12 * d, RGBA(24, 24, 28, 240));
    gfx_ring(PHG.panel.x, PHG.panel.y, PHG.panel.w, PHG.panel.h, 12 * d, 1, WHITE_A(30));
    gfx_clip_push(PHG.panel.x, PHG.panel.y + 2 * d, PHG.panel.w, PHG.panel.h - 4 * d);
    for (int i = 0; i < PHG.nrow; i++) {
      const PhR *r = &PHG.row[i].r;
      if (r->y + r->h < PHG.panel.y || r->y > PHG.panel.y + PHG.panel.h)
        continue;
      int pr = ph_px(15);
      text_draw(PHG.row[i].lb, r->x + 16 * d, r->y + (r->h - text_line_height(pr)) / 2, pr, 500, WHITE_A(240), 0, 0,
                ALIGN_LEFT); /* (the panel is as wide as its longest row: no ellipsis) */
      if (PHG.row[i].on)
        icon_draw("check", r->x + r->w - 16 * d - 20 * d, r->y + 14 * d, 20 * d, ACC);
    }
    gfx_clip_pop();
    gfx_opacity_pop();
  }
  /* the lock chip */
  if (P.phC.v > 0.01f && P.locked) {
    gfx_opacity_push(P.phC.v);
    const PhR *c = &PHG.chip;
    gfx_rrect(c->x, c->y, c->w, c->h, c->h / 2, RGBA(18, 18, 20, 209));
    icon_draw("p_lock", c->x + 16 * d, c->y + c->h / 2 - 11 * d, 22 * d, WHITE_A(255));
    int pa = ph_px(14), pb = ph_px(12);
    float th = text_line_height(pa) + d + text_line_height(pb), ty = c->y + (c->h - th) / 2,
          tx = c->x + 16 * d + 22 * d + 12 * d;
    text_draw(T("Screen locked"), tx, ty, pa, 600, WHITE_A(255), 0, 0, ALIGN_LEFT);
    text_draw(T("Tap to unlock"), tx, ty + text_line_height(pa) + d, pb, 400, WHITE_A(184), 0, 0, ALIGN_LEFT);
    gfx_opacity_pop();
  }
}
/* the lock's chip: where a tap on a locked screen shows it for 3 s */
static void ph_chip_show(void) {
  P.chipUntil = now_() + 3;
}
/* what a tap on an action item or a menu row does */
static void ph_do(const char *id) {
  if (!strcmp(id, "spd")) {
    P.rateI = (P.rateI + 1) % 6;
    if (!ph_rate_sync()) {
      P.rateI = 0;
      ph_rate_sync();
      toast(T("Could not change playback speed"), 3000, NULL);
    }
    arm_hide();
  } else if (!strcmp(id, "lock")) {
    P.locked = 1;
    P.menu = 0;
    TP.lastUpMs = 0;
    GS.tapAt = 0;
    hide_osd();
  } else if (!strcmp(id, "nerd"))
    store_set("nerdStats", nerds_on() ? "false" : "true");
  else if (!strcmp(id, "beg"))
    from_start();
#if SB_PIP_APP
  else if (!strcmp(id, "pip"))
    plat_pip_enter();
#endif
  else
    act(id);
}
/* where along the phone's bar a finger is (ptr_hv is the TV's bar, with the TV's margins) */
static void ph_hv(int on, float x) {
  on = on && dur() > 0;
  if (on) {
    ph_geo();
    float p = PHG.barW > 0 ? (x - PHG.barX) / PHG.barW : 0;
    P.hvP = p < 0 ? 0 : p > 1 ? 1 : p;
  }
  P.hvOn = on;
}
static void ph_bar_down(float x) { /* a finger takes the bar: the knob to it, the seek on its lift */
  P.row = 1;
  ph_hv(1, x);
  P.barDown = 1;
  show_osd(1);
  double du = dur();
  if (du > 0) {
    P.seekT = dur_from() + P.hvP * du;
    P.seekCommitAt = now_() + 1e6;
  }
}
/* ---- a phone's film gestures beyond the tap: a tap on a side third that waits, the double-tap ripple, the 2x hold,
   the brightness and volume swipes, the pinch. What outlives a touch event is in GS; ph_gest_tick() runs what is timed
   ---- */
#define HOLD_MS 450 /* a finger kept still this long on the film is a hold */
/* a tap on a side third that changes the controls waits out the double-tap window (a second landing makes it a step); a
   tap in the middle third acts at once */
static void ph_tap_ctl(int side, int show) {
  if (!side) {
    if (show)
      show_osd(1);
    else
      hide_osd();
    return;
  }
  GS.tapAt = TP.lastUpMs;
  GS.tapShow = show;
  if (tlog())
    fprintf(stderr, "[touch] single tap on a side: waits %d ms for a second\n", DTAP_MS);
}
/* a tap that reached the film: the controls change (after the window on a side), and it may begin a double tap */
static void ph_film_tap(int side, int show) {
  TP.lastUpMs = touch_evt_ms ? touch_evt_ms : 1;
  TP.lastSide = side;
  TP.osdBefore = P.osd;
  ph_tap_ctl(side, show);
}
static void ph_tap_fire(void) {
  if (!GS.tapAt)
    return;
  if (tlog())
    fprintf(stderr, "[touch] single tap: no second one after %u ms, the controls %s\n", SDL_GetTicks() - GS.tapAt,
            GS.tapShow ? "come up" : "go");
  GS.tapAt = 0;
  if (GS.tapShow)
    show_osd(1);
  else
    hide_osd();
}
/* is this place on a control the controls up have (they take the finger: no hold, no swipe from there)? */
static int ph_on_control(float x, float y) {
  if (!P.osd)
    return 0;
  ph_geo();
  if (ph_hit(&PHG.band, x, y) || ph_hit(&PHG.pp, x, y) || ph_hit(&PHG.rw, x, y) || ph_hit(&PHG.ff, x, y) ||
      ph_hit(&PHG.back, x, y) || ph_hit(&PHG.more, x, y))
    return 1;
#if SB_PIP
  if (ph_hit(&PHG.pip, x, y))
    return 1;
#endif
  for (int i = 0; i < PHG.nact; i++)
    if (ph_hit(&PHG.act[i].r, x, y))
      return 1;
  return 0;
}
/* is this place on one of the skip / next-up prompt's own buttons (the test player_ptr() makes)? */
static int ph_on_prompt(float x, float y) {
  if (!(P.prompt.k && PG.prompt))
    return 0;
  if (PG.card)
    return in_box(x, y, PG.prX[0], PG.prY[0], PG.prW[0], PG.prH[0]);
  for (int i = 0; i < PG.npr && i < P.prompt.nbtn; i++)
    if (in_box(x, y, PG.prX[i], PG.prY[i], PG.prW[i], PG.prH[i]))
      return 1;
  return 0;
}
/* a finger that lands on the film itself (no tray, prompt, menu or control under it): it may hold or swipe */
static int ph_film_ok(float x, float y) {
  return !P.menu && P.mode != 2 && P.mode != 4 && !ph_on_prompt(x, y) && !ph_on_control(x, y);
}
/* is anything interactive under this place, the bar's band apart (it keeps its own rule)? Only a place with nothing
   under it can be the film's: a tap on it may seed or carry on a double tap */
static int ph_interactive(float x, float y) {
  if (P.menu || P.mode == 2 || P.mode == 4 || ph_on_prompt(x, y))
    return 1;
  if (!P.osd)
    return 0;
  ph_geo();
  if (ph_hit(&PHG.pp, x, y) || ph_hit(&PHG.rw, x, y) || ph_hit(&PHG.ff, x, y) || ph_hit(&PHG.back, x, y) ||
      ph_hit(&PHG.more, x, y))
    return 1;
#if SB_PIP
  if (ph_hit(&PHG.pip, x, y))
    return 1;
#endif
  for (int i = 0; i < PHG.nact; i++)
    if (ph_hit(&PHG.act[i].r, x, y))
      return 1;
  return 0;
}
static void ph_hold_end(void) {
  GS.holdOn = 0;
  ph_rate_sync(); /* (back to what the Speed choice was, unless a key is still held) */
  if (tlog())
    fprintf(stderr, "[touch] hold ended: rate back to %.2f\n", PH_RATES[P.rateI]);
}
/* the double-tap ripple: the run's total and the time it lands on */
static void ph_ripple_step(int side, double target) {
  if (target < 0)
    return;
  snprintf(GS.rpTot, sizeof GS.rpTot, "%s", P.seekTxt);
  ph_clock(target, GS.rpTime, sizeof GS.rpTime);
  if (GS.rpA.v < 0.05f || GS.rpSide != side) {
    mo_set(&GS.rpG, 0);
    mo_to(&GS.rpG, 1, .3f, C_OUT, 0);
  }
  GS.rpSide = side;
  GS.rpUntil = now_() + 0.6;
  mo_to(&GS.rpA, 1, .1f, C_EASE, 0);
  if (tlog())
    fprintf(stderr, "[touch] ripple on the %s: %s, to %s\n", side < 0 ? "left" : "right", GS.rpTot, GS.rpTime);
}
/* is a landing outside the system's gesture edges (a swipe from an edge is the system's)? */
static int ph_outside_insets(float x, float y) {
  int gl = 0, gt = 0, gr = 0, gb = 0;
  plat_gesture_insets(&gl, &gt, &gr, &gb);
  float gs = gfx_scale();
  if (gs <= 0)
    return 1;
  return x >= gl / gs && x <= SB_W - gr / gs && y >= gt / gs && y <= SB_H - gb / gs;
}
/* the finger has moved 10 dp: mostly vertical on the left half it is brightness, on the right half volume */
static void ph_swipe_begin(float x, float y) {
  GS.swKind = -1;
  if (!GS.arm || fabsf(y - TP.y0) <= fabsf(x - TP.x0) || !ph_outside_insets(TP.x0, TP.y0))
    return;
  int left = TP.x0 < SB_W / 2, lv = left ? plat_brightness_get() : plat_sysvol_get();
  if (lv < 0)
    return; /* (not on this device: no HUD, nothing) */
  GS.swFixed = 0;
  if (!left) {
    int r = plat_sysvol_set(lv); /* (its own level back: it says whether the route can change at all) */
    if (r == -2)
      GS.swFixed = 1;
    else if (r <= 0)
      return;
  }
  GS.swKind = left ? 1 : 2;
  GS.swSide = left ? -1 : 1;
  GS.swLv0 = (float)lv;
  GS.swPct = lv;
  GS.swY0 = y; /* (from where it is: the slop does not make the level jump) */
  GS.swOn = 1;
  GS.hudUntil = 0;
  mo_to(&GS.hudA, 1, .12f, C_EASE, 0);
  if (tlog())
    fprintf(stderr, "[touch] swipe: %s from %d%%%s\n", left ? "brightness" : "volume", lv,
            GS.swFixed ? " (fixed)" : "");
}
static void ph_swipe_move(float y) {
  if (GS.swFixed)
    return;
  float lv = GS.swLv0 + (GS.swY0 - y) / SB_H * 100.0f;
  int pct = (int)(fminf(100, fmaxf(0, lv)) + 0.5f);
  if (pct != GS.swPct) {
    GS.swPct = pct;
    GS.swDirty = 1; /* (written once a frame, in the tick) */
  }
}
/* the level the finger has reached goes to its own target (brightness or volume), never with no kind */
static void ph_swipe_write(void) {
  if (!GS.swDirty)
    return;
  GS.swDirty = 0;
  if (GS.swKind != 1 && GS.swKind != 2)
    return;
  int r = GS.swKind == 1 ? plat_brightness_set(GS.swPct) : plat_sysvol_set(GS.swPct);
  if (GS.swKind == 1 && r > 0)
    GS.brSet = 1;
  if (r <= 0 && GS.swKind == 2 && r == -2)
    GS.swFixed = 1;
  else if (r <= 0) { /* it will not take: no HUD, nothing */
    GS.swOn = 0;
    GS.swKind = -1;
    GS.hudUntil = 0;
  }
}
static void ph_swipe_end(void) {
  GS.swOn = 0;
  GS.hudUntil = now_() + 0.6;
  if (tlog())
    fprintf(stderr, "[touch] swipe ended at %d%%\n", GS.swPct);
}
/* the pinch took a size: the toast names it and what the next pinch does */
static void ph_pinch_step(int i) {
  static const char *A[3] = { "fit", "fill", "zoom" };
  set_aspect(A[i]);
  snprintf(GS.toL1, sizeof GS.toL1, "%s", T(i == 0 ? "Original" : i == 1 ? "Fill" : "Zoom"));
  snprintf(GS.toL2, sizeof GS.toL2, "%s",
           T(i == 0   ? "Pinch out for Fill"
             : i == 1 ? "Pinch out for Zoom, in for Original"
                      : "Pinch in for Fill"));
  GS.toUntil = now_() + 1.2;
  mo_to(&GS.toA, 1, .12f, C_EASE, 0);
  if (tlog())
    fprintf(stderr, "[touch] pinch: picture size %s\n", A[i]);
}
static int mo_live(const Mo *m) {
  return m->on || m->v > 0.001f;
}
static void ph_gest_tick(float dt) {
  if (GS.tapAt && !P.locked && (int)(SDL_GetTicks() - GS.tapAt) >= DTAP_MS)
    ph_tap_fire();
  if (GS.arm && TP.down && !GS.holdOn && !TP.moved && !P.locked && SDL_GetTicks() - TP.downMs >= HOLD_MS) {
    GS.arm = 0;
    if (speed_ok() && !video_set_rate(2))
      toast(T("Could not change playback speed"), 3000, NULL);
    else if (speed_ok()) {
      GS.holdOn = 1;
      TP.lastUpMs = 0;
      GS.tapAt = 0;
      plat_haptic(HAPTIC_PRESS);
      mo_to(&GS.chipA, 1, .15f, C_EASE, 0);
      if (tlog())
        fprintf(stderr, "[touch] hold: rate 2\n");
    }
  }
  ph_swipe_write();
  if (!(mo_live(&GS.rpA) || mo_live(&GS.hudA) || mo_live(&GS.chipA) || mo_live(&GS.toA)))
    return;
  double n = now_();
  mo_to(&GS.rpA, n < GS.rpUntil ? 1 : 0, n < GS.rpUntil ? .1f : .25f, C_EASE, 0);
  mo_to(&GS.hudA, GS.swOn || n < GS.hudUntil ? 1 : 0, GS.swOn || n < GS.hudUntil ? .12f : .25f, C_EASE, 0);
  mo_to(&GS.chipA, GS.holdOn ? 1 : 0, .15f, C_EASE, 0);
  mo_to(&GS.toA, n < GS.toUntil ? 1 : 0, .2f, C_EASE, 0);
  mo_tick(&GS.rpA, dt);
  mo_tick(&GS.rpG, dt);
  mo_tick(&GS.hudA, dt);
  mo_tick(&GS.chipA, dt);
  mo_tick(&GS.toA, dt);
}
/* the player closes or another film opens: the system's own brightness again (the volume is the user's, left) */
static void ph_gest_restore(void) {
  if (GS.brSet)
    plat_brightness_set(-1);
  GS.brSet = 0;
  GS.hudUntil = 0;
  GS.swOn = 0;
  mo_set(&GS.hudA, 0);
  mo_set(&GS.rpA, 0);
  mo_set(&GS.chipA, 0);
  mo_set(&GS.toA, 0);
  GS.rpUntil = GS.toUntil = 0;
  if (tlog())
    fprintf(stderr, "[touch] restored: system brightness, rate %.2f\n", PH_RATES[P.rateI]);
}
/* a dark pill: the chip, the toast */
static void ph_pill(float x, float y, float w, float h) {
  gfx_rrect(x, y, w, h, fminf(28 * tdp(), h / 2), RGBA(18, 18, 20, 209));
}
static void ph_gest_draw(void) {
  if (!form_touch() || !P.live)
    return;
  float d = tdp(), W = SB_W, H = SB_H;
  /* the ripple: half of an ellipse taller than the screen, grown from the tapped edge, black 34 % */
  if (GS.rpA.v > 0.01f) {
    int left = GS.rpSide < 0;
    float w = W * 0.42f, gw = w * (0.4f + 0.6f * GS.rpG.v), b = H * 0.9f, ex = left ? 0 : W;
    uint32_t c = BLACK_A(87), cc[4] = { c, c, c, c };
    gfx_opacity_push(GS.rpA.v);
    enum { N = 40 };
    for (int i = 0; i < N; i++) {
      float y0 = H * i / N, y1 = H * (i + 1) / N, u0 = (y0 - H / 2) / b, u1 = (y1 - H / 2) / b;
      float e0 = gw * sqrtf(1 - u0 * u0), e1 = gw * sqrtf(1 - u1 * u1);
      float px[4] = { ex, left ? ex + e0 : ex - e0, left ? ex + e1 : ex - e1, ex }, py[4] = { y0, y0, y1, y1 };
      gfx_quad_pts(px, py, cc);
    }
    float cx = left ? w * 0.41f : W - w * 0.41f, isz = 28 * d;
    int pt = ph_px(15), ps = ph_px(12);
    float th = isz + 6 * d + text_line_height(pt) + 2 * d + text_line_height(ps), ty = (H - th) / 2;
    icon_draw(left ? "p_rwx" : "p_ffx", cx - isz / 2, ty, isz, WHITE_A(255));
    text_draw(GS.rpTot, cx, ty + isz + 6 * d, pt, 700, WHITE_A(255), 0, 0, ALIGN_CENTER);
    text_draw(GS.rpTime, cx, ty + isz + 8 * d + text_line_height(pt), ps, 400, WHITE_A(204), 0, 0, ALIGN_CENTER);
    gfx_opacity_pop();
  }
  /* brightness or volume: a slim pill 56 dp from the edge, an icon over a 120 dp track over the percent */
  if (GS.hudA.v > 0.01f) {
    float st = 0, sb = 0, sl = 0, sr = 0;
    form_safe(&st, &sb, &sl, &sr);
    int pl = ph_px(11);
    float w = 44 * d, h = 12 * d + 20 * d + 10 * d + 120 * d + 10 * d + text_line_height(pl) + 10 * d,
          x = GS.swSide < 0 ? fmaxf(56 * d, sl + 12 * d) : W - fmaxf(56 * d, sr + 12 * d) - w, y = (H - h) / 2;
    gfx_opacity_push(GS.hudA.v);
    gfx_rrect(x, y, w, h, 22 * d, RGBA(18, 18, 20, 184));
    icon_draw(GS.swSide < 0 ? "p_bright" : "p_spk", x + w / 2 - 10 * d, y + 12 * d, 20 * d, WHITE_A(255));
    float ty = y + 12 * d + 20 * d + 10 * d, th = 120 * d, fh = th * GS.swPct / 100.0f;
    gfx_rrect(x + w / 2 - 2 * d, ty, 4 * d, th, 2 * d, WHITE_A(64));
    if (fh > 0.5f)
      gfx_rrect(x + w / 2 - 2 * d, ty + th - fh, 4 * d, fh, 2 * d, WHITE_A(255));
    char pc[16];
    snprintf(pc, sizeof pc, "%d%%", GS.swPct);
    text_draw(GS.swFixed ? T("Fixed") : pc, x + w / 2, ty + th + 10 * d, pl, 600, WHITE_A(255), 0, 0, ALIGN_CENTER);
    gfx_opacity_pop();
  }
  /* the touch hold's chip */
  if (GS.chipA.v > 0.01f) {
    float st = 0, sb = 0, sl = 0, sr = 0;
    form_safe(&st, &sb, &sl, &sr);
    int p = ph_px(15);
    float tw = text_width("2×", p, 700, 0), h = 18 * d + fmaxf(0, text_line_height(p) - 18 * d) + 18 * d,
          w = 14 * d + 18 * d + 8 * d + tw + 18 * d, x = (W - w) / 2, y = st + 20 * d;
    gfx_opacity_push(GS.chipA.v);
    ph_pill(x, y, w, h);
    icon_draw("p_ffx", x + 14 * d, y + (h - 18 * d) / 2, 18 * d, WHITE_A(255));
    text_draw("2×", x + 14 * d + 18 * d + 8 * d, y + (h - text_line_height(p)) / 2, p, 700, WHITE_A(255), 0, 0,
              ALIGN_LEFT);
    gfx_opacity_pop();
  }
  /* the pinch's toast, in the middle */
  if (GS.toA.v > 0.01f) {
    int p1 = ph_px(14), p2 = ph_px(12);
    float room = W - (18 + 24 + 12 + 22 + 24) * d; /* (a small phone with large text: the second line wraps) */
    int n2 = text_wrap_count(GS.toL2, room, 3, p2, 400, 0);
    float tw = fminf(fmaxf(text_width(GS.toL1, p1, 600, 0), text_width(GS.toL2, p2, 400, 0)), room),
          th = text_line_height(p1) + d + n2 * text_line_height(p2), h = fmaxf(24 * d, th) + 24 * d,
          w = 18 * d + 24 * d + 12 * d + tw + 22 * d, x = (W - w) / 2, y = (H - h) / 2;
    gfx_opacity_push(GS.toA.v);
    ph_pill(x, y, w, h);
    icon_draw("p_asp", x + 18 * d, y + (h - 24 * d) / 2, 24 * d, WHITE_A(255));
    float tx = x + 18 * d + 24 * d + 12 * d, ty = y + (h - th) / 2;
    text_draw(GS.toL1, tx, ty, p1, 600, WHITE_A(255), 0, 0, ALIGN_LEFT);
    text_draw_wrapped(GS.toL2, tx, ty + text_line_height(p1) + d, tw + 1, 3, p2, 400, WHITE_A(184), 0, ALIGN_LEFT,
                      text_line_height(p2));
    gfx_opacity_pop();
  }
}
/* what the loading and failure screens' buttons do (ps_layout keeps the rectangles) */
static void ps_act(int id) {
  if (id == PSB_BACK) {
    close_player(0, 0);
  } else if (id == PSB_NEXT) {
    try_next();
  } else if (id == PSB_RETRY) {
    /* the place asked and not reached, else the last one reached (a seek moved it past the library's saved place); 0:
       the library's */
    if (P.isTrailer && !P.pictured && detail_trailer_of(P.id))
      detail_trailer_again(0); /* (looked for again; one that broke midway goes on from there) */
    else
      play_again(P.loadAt > 0 ? P.loadAt : P.lastPos);
  } else if (id == PSB_SRC) { /* the title's list of sources, over the page the player was opened from */
    char type[16], pid[64], vid[80], name[256];
    snprintf(type, sizeof type, "%s", P.type);
    snprintf(pid, sizeof pid, "%s", P.id);
    snprintf(vid, sizeof vid, "%s", P.vid);
    snprintf(name, sizeof name, "%s", P.name);
    const cJSON *videos = P.videos ? cJSON_Duplicate(P.videos, 1) : NULL;
    close_player(0, 0);
    phone_streams_open_for(type, pid, vid, name, videos);
    cJSON_Delete((cJSON *)videos);
  }
}
static int ps_at(float x, float y) {
  if (x >= PS.back.x && x <= PS.back.x + PS.back.w && y >= PS.back.y && y <= PS.back.y + PS.back.h)
    return PSB_BACK;
  for (int i = 0; i < PS.n; i++)
    if (x >= PS.b[i].x && x <= PS.b[i].x + PS.b[i].w && y >= PS.b[i].y && y <= PS.b[i].y + PS.b[i].h)
      return PS.b[i].id;
  return PSB_NONE;
}
/* a finger on the loading or failure screen: a tap on a button, pressed on it and lifted on it */
static void ph_start_touch(int type, float x, float y) {
  if (type == 0)
    PS.down = ps_at(x, y);
  else if (type == 1) {
    if (PS.down && ps_at(x, y) != PS.down)
      PS.down = PSB_NONE; /* it slid off: no tap */
  } else {
    int id = PS.down && ps_at(x, y) == PS.down ? PS.down : PSB_NONE;
    PS.down = PSB_NONE;
    if (id)
      ps_act(id);
  }
}
void player_touch(int type, float x, float y) {
  if (!P.open || P.closing)
    return;
  if (!P.live) {
    if (form_touch())
      ph_start_touch(type, x, y);
    return;
  }
  float d = tdp();
  if (tlog() && type != 1)
    fprintf(stderr, "[touch] %s t=%u ms (frame %.3f) at %.0f,%.0f osd %d mode %d dur %.1f\n", type ? "up" : "down",
            touch_evt_ms, now_(), x, y, P.osd, P.mode, dur());
  if (P.locked) { /* every finger gesture is ignored but a tap: it shows the chip, a tap on the chip unlocks */
    if (type == 0) {
      TP.down = 1;
      TP.moved = 0;
      TP.x0 = x;
      TP.y0 = y;
    } else if (type == 1) {
      if (TP.down && hypotf(x - TP.x0, y - TP.y0) > 10 * d)
        TP.moved = 1;
    } else if (TP.down) {
      TP.down = 0;
      TP.lastUpMs = 0;
      if (!TP.moved) {
        ph_geo();
        if (P.phC.v > 0.5f && P.chipUntil > now_() && ph_hit(&PHG.chip, x, y)) {
          P.locked = 0;
          P.chipUntil = 0;
          show_osd(1);
          if (tlog())
            fprintf(stderr, "[touch] locked: the chip's tap, unlocked\n");
        } else {
          ph_chip_show();
          if (tlog())
            fprintf(stderr, "[touch] locked: a tap, the chip shows\n");
        }
      }
    }
    return;
  }
  if (type == 0) {
    TP.down = 1;
    TP.moved = 0;
    TP.x0 = x;
    TP.y0 = y;
    TP.ylast = y;
    TP.acc = 0;
    /* a second tap on the same side, landing in time: it belongs to a double tap, whatever the first tap brought up
       (the controls it showed must not catch it: the bar's band runs the screen's width) */
    TP.downMs = touch_evt_ms;
    TP.gapMs = TP.lastUpMs ? touch_evt_ms - TP.lastUpMs : 0;
    TP.quick = TP.lastUpMs && ph_side(x) && ph_side(x) == TP.lastSide && TP.gapMs <= DTAP_MS && !ph_interactive(x, y);
    if (TP.quick)
      GS.tapAt = 0; /* (the first tap of a double tap: it never changes the controls) */
    else if (GS.tapAt && !GS.tapShow && ph_interactive(x, y))
      GS.tapAt = 0; /* (a waiting tap would hide the controls this finger is on: the control wins, they stay) */
    else
      ph_tap_fire(); /* (a tap that waited and found no second one: it acts now, before this finger does) */
    if (tlog() && TP.lastUpMs)
      fprintf(stderr, "[touch] landed %u ms after the last lift%s\n", TP.gapMs,
              TP.quick ? ": may be a double tap" : "");
    if (P.mode == 2)
      player_ptr(0, x, y); /* (a tray: the row under the finger is pointed at, not picked: a drag moves through its
                              column, a lift picks it) */
    int band = 0;
    if (P.osd && P.mode != 2 && P.mode != 4 && !P.menu && !ph_on_prompt(x, y)) {
      ph_geo();
      band = ph_hit(&PHG.band, x, y);
    }
    TP.menuDrag = 0;
    if (P.menu) {
      ph_geo();
      TP.menuDrag = GS.menuMax > 0 && ph_hit(&PHG.panel, x, y); /* (a drag from inside the panel scrolls its list) */
      TP.menuOff0 = GS.menuOff;
    }
    /* on the bar's band, a finger that may be a double tap's second tap only takes the bar if it moves */
    TP.onBar = band && !TP.quick;
    TP.barLater = band && TP.quick;
    if (TP.onBar && tlog())
      fprintf(stderr, "[touch] -> the bar takes it (band %.0f-%.0f)\n", PHG.band.y, PHG.band.y + PHG.band.h);
    if (TP.onBar)
      ph_bar_down(x);
    GS.swKind = 0;
    GS.arm = !TP.onBar && !TP.barLater && ph_film_ok(x, y);
    return;
  }
  if (type == 1) {
    if (!TP.down)
      return;
    if (!TP.moved && hypotf(x - TP.x0, y - TP.y0) > 10 * d) {
      TP.moved = 1;
      if (TP.onBar)
        P.scrub = 1; /* a drag along the bar: the rest of the controls step back */
      if (TP.barLater) { /* it moved: a drag along the bar after all, not a tap */
        TP.barLater = 0;
        TP.onBar = 1;
        P.scrub = 1;
        if (tlog())
          fprintf(stderr, "[touch] -> the bar takes it after all (it moved)\n");
        ph_bar_down(TP.x0);
      }
      if (!TP.onBar && !GS.holdOn)
        ph_swipe_begin(x, y);
    }
    if (GS.swOn && !GS.holdOn)
      ph_swipe_move(y);
    if (TP.menuDrag) {
      if (TP.moved)
        GS.menuOff = fminf(fmaxf(TP.menuOff0 + (TP.y0 - y), 0), GS.menuMax);
      return;
    }
    if (TP.onBar) {
      ph_hv(1, x);
      double du = dur();
      if (du > 0) {
        P.seekT = dur_from() + P.hvP * du;
        P.seekCommitAt = now_() + 1e6;
      }
      arm_hide();
      return;
    }
    if (P.mode == 2 && TP.moved) {
      TP.acc += y - TP.ylast;
      TP.ylast = y;
      float step = 30 * d; /* a tray: a drag steps through the column's rows, one per 30 dp */
      while (TP.acc <= -step) {
        TP.acc += step;
        player_key(K_DOWN, 1);
        player_key(K_DOWN, 0);
      }
      while (TP.acc >= step) {
        TP.acc -= step;
        player_key(K_UP, 1);
        player_key(K_UP, 0);
      }
    }
    return;
  }
  if (!TP.down)
    return;
  TP.down = 0;
  TP.menuDrag = 0;
  GS.arm = 0;
  ph_swipe_write(); /* (a motion and the lift before the tick: the last level is written now, to its own target) */
  if (GS.swOn)
    ph_swipe_end();
  GS.swKind = 0;
  if (GS.holdOn) { /* a hold is never also a tap */
    ph_hold_end();
    TP.lastUpMs = 0;
    return;
  }
  if (TP.onBar) {
    P.scrub = 0;
    TP.lastUpMs = 0;
    ph_hv(1, x);
    double du = dur();
    if (du > 0) {
      P.seekT = dur_from() + P.hvP * du;
      commit_seek();
    }
    P.barDown = 0;
    ph_hv(0, x);
    arm_hide();
    return;
  }
  if (TP.moved) {
    TP.lastUpMs = 0;
    if (tlog())
      fprintf(stderr, "[touch] -> moved: no tap\n");
    return;
  }
  int side = ph_side(TP.x0);
  if (TP.quick && touch_evt_ms - TP.downMs > DTAP_HOLD_MS)
    TP.quick = 0; /* held down: a press, not the double tap's second tap */
  if (tlog())
    fprintf(stderr, "[touch] film tap side %d, last side %d, held %u ms%s\n", side, TP.lastSide,
            touch_evt_ms - TP.downMs, TP.quick ? ": DOUBLE" : "");
  if (TP.quick) { /* a double tap on a side (or one more tap of it): a step back or on, each tap the same step */
    TP.lastUpMs = touch_evt_ms;
    P.rep = 0;
    double target = seek_by(side);
    if (target >= 0) {
      if (P.seekT >= 0)
        P.seekCommitAt = now_() + 0.6; /* a finger's run of taps lands sooner than a remote's presses */
      ph_ripple_step(side, target);
    }
    if (TP.osdBefore)
      show_osd(1);
    else if (P.osd) {
      hide_osd();
      P.skm = 1;
    }
    return;
  }
  TP.lastUpMs = 0; /* (only a tap that reaches the film seeds a double tap: set where it does) */
  if (P.mode == 2) {
    player_ptr(1, x, y);
    player_ptr(2, x, y);
    return;
  } /* a tray: the row picked, or beside it, the tray closed */
  if (P.mode == 4 || ph_on_prompt(x, y)) {
    player_ptr(1, x, y);
    player_ptr(2, x, y);
    return;
  }
  if (P.osd) {
    ph_geo();
    if (P.menu) { /* the menu takes the tap: a row does its thing, anywhere outside the panel closes it */
      for (int i = 0; i < PHG.nrow; i++)
        if (ph_hit(&PHG.row[i].r, x, y) && ph_hit(&PHG.panel, x, y)) {
          const char *id = PHG.row[i].id;
          P.menu = !strcmp(id, "slp"); /* (stays: each tap is the next time, its row says which) */
          ph_do(id);
          return;
        }
      if (!ph_hit(&PHG.panel, x, y))
        P.menu = 0;
      return;
    }
    if (ph_hit(&PHG.pp, x, y)) {
      if (P.seekT >= 0)
        commit_seek();
      toggle();
      show_osd(1);
      return;
    }
    if (live_tv() && (ph_hit(&PHG.rw, x, y) || ph_hit(&PHG.ff, x, y))) {
      if (P.zap)
        channel_go(ph_hit(&PHG.rw, x, y) ? -1 : 1);
      return;
    }
    if (ph_hit(&PHG.rw, x, y) || ph_hit(&PHG.ff, x, y)) {
      seek_by(ph_hit(&PHG.rw, x, y) ? -1 : 1);
      show_osd(1);
      return;
    }
    if (ph_hit(&PHG.back, x, y)) {
      close_player(0, 0);
      return;
    }
#if SB_PIP
    if (ph_hit(&PHG.pip, x, y)) {
      video_pip_toggle();
      arm_hide();
      return;
    }
#endif
    if (ph_hit(&PHG.more, x, y)) {
      P.menu = 1;
      arm_hide();
      return;
    }
    for (int i = 0; i < PHG.nact; i++)
      if (ph_hit(&PHG.act[i].r, x, y)) {
        ph_do(PHG.act[i].id);
        return;
      }
    ph_film_tap(side, 0);
    return;
  }
  ph_film_tap(side, 1);
}
void player_touch_cancel(void) {
  if (tlog())
    fprintf(stderr, "[touch] cancelled: down %d, on the bar %d, hold %d, swipe %d, tap waiting %d\n", TP.down, TP.onBar,
            GS.holdOn, GS.swOn, GS.tapAt != 0);
  TP.down = 0;
  TP.menuDrag = 0;
  TP.lastUpMs = 0;
  P.scrub = 0;
  if (TP.onBar) {
    P.barDown = 0;
    cancel_seek();
    TP.onBar = 0;
  }
  /* what the finger started: a tap waiting out the window, a hold (the speed goes back), a swipe (the level stays where
     it was set). A run of double-tap steps already asked for lands on its own */
  GS.tapAt = 0;
  GS.arm = 0;
  GS.swDirty = 0; /* (a cancelled swipe: its pending level is dropped) */
  GS.swKind = 0;
  GS.pinch = 0;
  if (GS.holdOn)
    ph_hold_end();
  if (GS.swOn)
    ph_swipe_end();
}
void player_touch2(int type, float x0, float y0, float x1, float y1) {
  if (tlog())
    fprintf(stderr, "[touch] touch2 %s at %.0f,%.0f and %.0f,%.0f\n",
            type == 0   ? "land"
            : type == 1 ? "move"
                        : "lift",
            x0, y0, x1, y1);
  float span = hypotf(x1 - x0, y1 - y0);
  if (type == 0) {
    GS.pinch = P.live && !P.locked && P.mode != 2 && P.mode != 4 && !(P.prompt.k && PG.prompt) && span > 1;
    GS.pinchDone = 0;
    GS.pinchSpan0 = span;
    return;
  }
  if (type == 1 && GS.pinch && !GS.pinchDone) {
    float k = span / GS.pinchSpan0;
    int step = k > 1.15f ? 1 : k < 0.87f ? -1 : 0, i = aspect_index() + step;
    if (step) {
      GS.pinchDone = 1; /* one step a pinch: the next waits for the fingers to lift */
      if (i >= 0 && i < 3)
        ph_pinch_step(i);
    }
  }
  if (type == 2) {
    GS.pinch = 0;
    GS.pinchDone = 0;
  }
}

/* Stats for nerds: what plays and how, a few short lines (n of them filled) */
int player_nerd_lines(char (*out)[120], int max) {
  if (!P.open || max < 1)
    return 0;
  int n = 0;
  double t = video_time(), d = dur(), buf = video_buffered_end() - t;
  const char *st = P.closing                      ? "closing"
                   : !P.started                   ? "starting"
                   : paused()                     ? "paused"
                   : video_state() == VID_PLAYING ? "playing"
                                                  : "waiting";
  snprintf(out[n++], 120, "player  %s  %d:%02d / %d:%02d", st, (int)t / 60, (int)t % 60, (int)d / 60, (int)d % 60);
  if (n < max) {
    char hdr[32] = "", fp[24] = "";
    video_hdr(hdr, sizeof hdr);
    double fps = video_fps();
    if (fps > 0)
      snprintf(fp, sizeof fp, " @ %.3g fps", fps);
    snprintf(out[n++], 120, "video  %dx%d%s%s%s", video_width(), video_height(), fp,
             hdr[0] && strcmp(hdr, "none") ? " · " : "", hdr[0] && strcmp(hdr, "none") ? hdr : "");
  }
  if (n < max) {
    VidTrack a[16];
    int na = video_audio_tracks(a, 16);
    const VidTrack *c = P.curAud >= 0 && P.curAud < na ? &a[P.curAud] : NULL;
    char ch[16] = "";
    if (c && c->channels > 0)
      snprintf(ch, sizeof ch, " · %d ch", c->channels);
    snprintf(out[n++], 120, "audio  %s%s%s", c && c->codec[0] ? c->codec : "not reported yet", ch,
             P.dts.conv ? " · converted to AC3 here" : "");
  }
  if (n < max)
    snprintf(out[n++], 120, "buffer  %.0f s ahead  ·  %s", buf > 0 ? buf : 0,
             P.isP2p    ? "P2P"
             : P.liveCh ? "live"
             : P.isHls  ? "HLS"
                        : "direct");
  if (n < max && P.isP2p) {
    char pl[96];
    if (p2p_peer_line(pl, sizeof pl))
      snprintf(out[n++], 120, "p2p  %s", pl);
  }
  if (n < max) {
    double am = asssubs_render_ms();
    if (asssubs_on())
      snprintf(out[n++], 120, "subtitles  styled, %.0f ms a render", am);
    else if (P.curSub[0])
      snprintf(out[n++], 120, "subtitles  plain");
  }
  return n;
}

static void dly_draw(void) {
  float a = P.dlyA.v;
  if (a <= 0.004f) {
    DG.h = 0;
    return;
  }
  /* [ - ]  +0.25 s  [ + ]  |  [ play ]  [ Done ]: one row, the value large between its two keys */
  const float B = 76, G = 18, VW = 230, h = 120;
  static TMemo dW;
  const char *dn = T("Done");
  float dw = tm_width(&dW, dn, 26, 700, 0) + 64;
  float w = 28 + B + G + VW + G + B + 28 + 2 + 28 + B + G + dw + 28, x = SB_W / 2 - w / 2, y = 44 - 24 * (1 - a);
  gfx_opacity_push(a);
  gfx_offset_push(nudge_x(&P.nudge), 0);
  gfx_shadow(x, y + 14, w, h, 30, 40, BLACK_A(110));
  gfx_rrect(x, y, w, h, 30, RGBA(18, 16, 28, 222));
  gfx_rrect_v(x, y, w, h, 30, WHITE_A(18), WHITE_A(4));
  gfx_ring(x, y, w, h, 30, 1, WHITE_A(36));
  float cy = y + h / 2, bx[4], bw[4];
  bx[0] = x + 28;
  bw[0] = B;
  float vx = bx[0] + B + G;
  bx[1] = vx + VW + G;
  bw[1] = B;
  float sep = bx[1] + B + 28;
  bx[2] = sep + 2 + 28;
  bw[2] = B;
  bx[3] = bx[2] + B + G;
  bw[3] = dw;
  gfx_rect(sep, cy - 30, 1.5f, 60, WHITE_A(40)); /* the timing apart from the playing */
  for (int i = 0; i < 4; i++) {
    DG.x[i] = bx[i];
    DG.w[i] = bw[i];
  }
  DG.y = cy - B / 2;
  DG.h = B;
  /* the focus: one accent shape gliding between the buttons (a circle, stretching into the Done pill) */
  {
    float k = P.dlyR.v;
    int i0 = (int)floorf(k);
    if (i0 < 0)
      i0 = 0;
    if (i0 > 2)
      i0 = 2;
    float f = k - i0;
    if (f < 0)
      f = 0;
    if (f > 1)
      f = 1;
    float fx = bx[i0] + (bx[i0 + 1] - bx[i0]) * f, fw = bw[i0] + (bw[i0 + 1] - bw[i0]) * f;
    if (k >= 3) {
      fx = bx[3];
      fw = bw[3];
    }
    gfx_rrect(fx, cy - B / 2, fw, B, B / 2, ACC);
    gfx_ring_out(fx, cy - B / 2, fw, B, B / 2, 4, acc_a(0.35f));
  }
  for (int i = 0; i < 4; i++) {
    int f = (int)floorf(P.dlyR.v + 0.5f) == i;
    uint32_t c = f ? ACC_FG : WHITE_A(240);
    if (!f)
      gfx_rrect(bx[i], cy - B / 2, bw[i], B, B / 2, WHITE_A(22));
    if (i < 2) {
      float s = 26, t = 4;
      gfx_rrect(bx[i] + B / 2 - s / 2, cy - t / 2, s, t, 2, c);
      if (i == 1)
        gfx_rrect(bx[i] + B / 2 - t / 2, cy - s / 2, t, s, 2, c);
    } /* - and + drawn: even strokes, centred */
    else if (i == 2)
      icon_draw(paused() ? "p_play" : "p_pause", bx[i] + B / 2 - 17, cy - 17, 34, c);
    else
      text_draw(dn, bx[i] + bw[i] / 2, cy - text_line_height(26) / 2.0f, 26, 700, c, 0, 0, ALIGN_CENTER);
  }
  /* the delay: large, a small lift when it changes; under it what it means */
  {
    char v[32];
    if (P.subDelay == 0)
      snprintf(v, sizeof v, "0.00 s");
    else
      snprintf(v, sizeof v, "%s%.2f s", P.subDelay > 0 ? "+" : "\xe2\x88\x92", fabs(P.subDelay));
    float e = (float)((now_() - P.dlyAt) / 0.22);
    e = e < 0 ? 0 : e > 1 ? 1 : e;
    float lift = 6 * (1 - ease_apply(EASE_OUT, e));
    text_draw(v, vx + VW / 2, cy - 30 - lift, 40, 800, WHITE_A(255), -0.4f, 0, ALIGN_CENTER);
    const char *m = P.subDelay > 0   ? T("Subtitles later")
                    : P.subDelay < 0 ? T("Subtitles earlier")
                                     : T("Subtitle delay");
    text_draw(m, vx + VW / 2, cy + 18, 20, 600, WHITE_A(160), 0.3f, VW, ALIGN_CENTER);
  }
  gfx_offset_pop();
  gfx_opacity_pop();
}
