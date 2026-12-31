#include "core/httpd.h"
#include "core/collections.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/applog.h"
#include "core/logseal.h"
#include "core/sockgone.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <poll.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* the Mac: SO_NOSIGPIPE on each socket instead */
#endif
#define IDLE_SEC (15 * 60)
#define MAX_REQ 4096 /* a request line and its headers; anything longer is not one of ours */
#define MAX_CONN 8

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int alive, stopReq, nconn, netLogs;
static int port = HTTPD_PORT; /* the one the server is on (main thread) */
static double deadline; /* netLogs: the "Logs over the network" setting, pushed by the main thread (store_get is not for
                           this thread) */
static char tok[17];
static struct {
  int seq;
  char text[400];
} typed;
static unsigned hits;
static int (*keyFn)(const char *key), (*traktFn)(const char *key), (*iptvFn)(const char *body);

/* the pages speak the app's language: its translations of these, taken when a screen asks for the server
   (the server thread never reads the dictionaries, which a language change rebuilds) */
static const char *PK[] = {
  "Search on TV",
  "Search on your TV",
  "What you type or dictate appears on the TV.",
  "Film or series",
  "Sent",
  "Can\xe2\x80\x99t reach the TV",
  "Titles and descriptions",
  "Titles and descriptions in your language",
  "Paste your TMDB API key (or API Read Access Token). Get one at",
  "It stays on your TV.",
  "API key",
  "Save",
  "Checking\xe2\x80\xa6",
  "Saved. You can close this page.",
  "TMDB didn\xe2\x80\x99t accept this key.",
  "The TV could not reach TMDB. Try again in a moment.",
  "The TV could not save the TMDB key.",
  "Ratings and reviews",
  "Ratings and reviews from Trakt",
  "Paste your Trakt Client ID. To get one:",
  "open",
  "sign in, then Settings \xe2\x80\xba Your API Apps \xe2\x80\xba New Application. Any name; as the redirect URI paste",
  "then Save and copy the Client ID.",
  "Client ID",
  "Trakt didn\xe2\x80\x99t accept this id.",
  "The TV could not reach Trakt. Try again in a moment.",
  "The TV could not save the Trakt Client ID.",
  "Live TV playlists",
  "Add a Live TV playlist",
  "Paste the link of your M3U playlist, or type your Xtream login. It stays on your TV.",
  "Playlist link",
  "Name (optional)",
  "Add the link",
  "Xtream login",
  "Server, as host:port",
  "Username",
  "Password",
  "Add the login",
  "Added. You can close this page.",
  "That is not a playlist link or a login the TV can use.",
  "The TV keeps up to 3 playlists. Remove one in Settings first."
};
#define NPK (int)(sizeof PK / sizeof PK[0])
static struct {
  char lang[8];
  int rtl;
  char *t[NPK];
} str;

static double mono(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}
static void make_token(void) {
  if (tok[0])
    return;
  const char *t = getenv("SB_PHONE_TOKEN"); /* tests only: a known token */
  if (t && strlen(t) == 16 && strspn(t, "0123456789abcdef") == 16) {
    snprintf(tok, sizeof tok, "%s", t);
    return;
  }
  unsigned char b[8] = { 0 };
  if (!plat_random(b, 8)) {
    unsigned long long x =
        (unsigned long long)time(NULL) ^ ((unsigned long long)getpid() << 32) ^ (unsigned long long)(mono() * 1e9);
    for (int i = 0; i < 8; i++) {
      x ^= x << 13;
      x ^= x >> 7;
      x ^= x << 17;
      b[i] = (unsigned char)x;
    }
  }
  for (int i = 0; i < 8; i++)
    snprintf(tok + i * 2, 3, "%02x", b[i]);
}
static void take_strings(void) {
  pthread_mutex_lock(&mu);
  snprintf(str.lang, sizeof str.lang, "%s", i18n_lang());
  str.rtl = i18n_rtl();
  for (int i = 0; i < NPK; i++) {
    free(str.t[i]);
    const char *v = T(PK[i]);
    size_t n = strlen(v);
    if (n > 300 * 4)
      n = 300 * 4;
    str.t[i] = malloc(n + 1);
    memcpy(str.t[i], v, n);
    str.t[i][n] = 0;
  }
  pthread_mutex_unlock(&mu);
}
static const char *pt(const char *k) {
  for (int i = 0; i < NPK; i++)
    if (!strcmp(PK[i], k))
      return str.t[i] && *str.t[i] ? str.t[i] : k;
  return k;
}

/* ---- a growing text buffer ---------------------------------------------------------------------- */
typedef struct {
  char *p;
  size_t n, cap;
} Buf;
static void b_put(Buf *b, const char *s, size_t n) {
  if (b->n + n + 1 > b->cap) {
    size_t cap = (b->n + n + 1) * 2;
    char *np = realloc(b->p, cap);
    if (!np)
      return; /* no memory: the page stops here */
    b->p = np;
    b->cap = cap;
  }
  memcpy(b->p + b->n, s, n);
  b->n += n;
  b->p[b->n] = 0;
}
static void b_s(Buf *b, const char *s) {
  b_put(b, s, strlen(s));
}
static void hx(Buf *b, const char *s) { /* HTML text and attributes */
  for (; *s; s++) {
    switch (*s) {
    case '&':
      b_s(b, "&amp;");
      break;
    case '<':
      b_s(b, "&lt;");
      break;
    case '>':
      b_s(b, "&gt;");
      break;
    case '"':
      b_s(b, "&quot;");
      break;
    default:
      b_put(b, s, 1);
    }
  }
}
static void js(Buf *b, const char *s) { /* a JavaScript string literal; "<" escaped so no text can close the script */
  b_s(b, "\"");
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    char e[8];
    if (c == '"' || c == '\\') {
      e[0] = '\\';
      e[1] = (char)c;
      b_put(b, e, 2);
    } else if (c == '<')
      b_s(b, "\\u003c");
    else if (c < 0x20) {
      snprintf(e, sizeof e, "\\u%04x", c);
      b_s(b, e);
    } else
      b_put(b, s, 1);
  }
  b_s(b, "\"");
}

/* ---- the pages (as the helper served them) ----------------------------------------------------- */
static void head(Buf *b, const char *title) {
  b_s(b, "<!doctype html><html lang=\"");
  hx(b, str.lang);
  b_s(b, "\" dir=\"");
  b_s(b, str.rtl ? "rtl" : "ltr");
  b_s(b, "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
  /* the page in the app's accent (the colour chosen in Settings) */
  char acc[8], acc2[8], accR[24];
  snprintf(acc, sizeof acc, "#%06x", (unsigned)(ACC & 0xffffff));
  snprintf(acc2, sizeof acc2, "#%06x", (unsigned)(ACC2 & 0xffffff));
  snprintf(accR, sizeof accR, "%u,%u,%u", (unsigned)((ACC >> 16) & 255), (unsigned)((ACC >> 8) & 255),
           (unsigned)(ACC & 255));
  b_s(b, "<title>");
  hx(b, title);
  b_s(b, "</title><style>:root{--a:");
  b_s(b, acc);
  b_s(b, ";--a2:");
  b_s(b, acc2);
  b_s(b, ";--ar:");
  b_s(b, accR);
  b_s(b,
      "}body{margin:0;background:#0c0b11;color:#fff;font:17px -apple-system,Segoe UI,Roboto,\"Noto Sans Arabic\",Tahoma,sans-serif;display:flex;flex-direction:column;align-items:center;padding:52px 20px;text-align:center}"
      "h1{font-size:22px;margin:0 0 6px}p{margin:0 0 24px;color:#a9a3c0;max-width:520px;line-height:1.5}a{color:var(--a2)}input{width:100%;max-width:520px;box-sizing:border-box;font-size:19px;padding:16px 18px;border-radius:14px;border:2px solid var(--a);background:#16131f;color:#fff;outline:none}"
      "button{margin-top:14px;font-size:18px;font-weight:700;padding:14px 34px;border:0;border-radius:14px;background:var(--a);color:#fff}small{margin-top:14px;color:#a9a3c0}"
      /* the TV's two soft glows behind the page, slowly turning; sending, they sweep up towards the TV */
      "body{position:relative;overflow-x:hidden;min-height:100vh;box-sizing:border-box}body>*{position:relative;z-index:1}"
      ".g{position:fixed;z-index:0;width:120vmax;height:95vmax;border-radius:50%;pointer-events:none;background:radial-gradient(closest-side,rgba(var(--ar),.42),rgba(var(--ar),0));will-change:transform}"
      "#g1{left:-62vmax;top:-48vmax;animation:o1 70s linear infinite}#g2{right:-62vmax;bottom:-48vmax;opacity:.8;animation:o2 90s linear infinite}"
      "@keyframes o1{0%{transform:rotate(0) translate(6vmax,0)}100%{transform:rotate(360deg) translate(6vmax,0)}}@keyframes o2{0%{transform:rotate(0) translate(-6vmax,0)}100%{transform:rotate(-360deg) translate(-6vmax,0)}}"
      "#w{position:fixed;inset:0;z-index:0;pointer-events:none}"
      ".go #w{animation:up .7s cubic-bezier(.3,.7,.3,1)}@keyframes up{0%{transform:none;opacity:1}45%{transform:translateY(-14vh) scale(1.06);opacity:.55}100%{transform:none;opacity:1}}"
      "</style></head><body><div id=\"w\"><div class=\"g\" id=\"g1\"></div><div class=\"g\" id=\"g2\"></div></div>");
}
static void search_page(Buf *b) {
  head(b, pt("Search on TV"));
  b_s(b, "<h1>");
  hx(b, pt("Search on your TV"));
  b_s(b, "</h1><p>");
  hx(b, pt("What you type or dictate appears on the TV."));
  b_s(b, "</p>");
  b_s(b, "<input id=\"q\" inputmode=\"search\" enterkeyhint=\"search\" autofocus autocomplete=\"off\" placeholder=\"");
  hx(b, pt("Film or series"));
  b_s(b,
      "\"><small id=\"s\"></small><script>"
      "var q=document.getElementById(\"q\"),s=document.getElementById(\"s\"),t=null,composing=false;function send(){var x=new XMLHttpRequest();x.open(\"GET\",location.pathname+\"/q?text=\"+encodeURIComponent(q.value));"
      "var d=document.body;d.classList.remove(\"go\");void d.offsetWidth;d.classList.add(\"go\");" /* the glows sweep up
                                                                                                      towards the TV */
      "x.onload=function(){s.textContent=");
  js(b, pt("Sent"));
  b_s(b, ";};x.onerror=function(){s.textContent=");
  js(b, pt("Can\xe2\x80\x99t reach the TV"));
  b_s(b,
      ";};x.send();}"
      "setTimeout(function(){document.body.classList.add(\"go\");},250);" /* opened: the glows sweep up once, towards
                                                                             the TV */
      "function queue(){clearTimeout(t);if(!composing)t=setTimeout(send,250);}"
      "q.addEventListener(\"compositionstart\",function(){composing=true;clearTimeout(t);});"
      "q.addEventListener(\"compositionend\",function(){composing=false;queue();});"
      "q.addEventListener(\"input\",function(e){if(!e.isComposing)queue();});"
      "q.addEventListener(\"keydown\",function(e){if(e.key===\"Enter\"&&!composing&&!e.isComposing&&e.keyCode!==229){clearTimeout(t);send();q.blur();}});</script></body></html>");
}
static void tmdb_page(Buf *b) {
  head(b, pt("Titles and descriptions"));
  b_s(b, "<h1>");
  hx(b, pt("Titles and descriptions in your language"));
  b_s(b, "</h1><p>");
  hx(b, pt("Paste your TMDB API key (or API Read Access Token). Get one at"));
  b_s(b,
      " <a href=\"https://www.themoviedb.org/settings/api\" target=\"_blank\" rel=\"noopener\" dir=\"ltr\">themoviedb.org/settings/api</a>. ");
  hx(b, pt("It stays on your TV."));
  b_s(b, "</p>");
  b_s(b, "<input id=\"k\" dir=\"ltr\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("API key"));
  b_s(b, "\"><button id=\"b\">");
  hx(b, pt("Save"));
  b_s(b,
      "</button><small id=\"s\"></small><script>"
      "var k=document.getElementById(\"k\"),s=document.getElementById(\"s\");document.getElementById(\"b\").onclick=function(){s.textContent=");
  js(b, pt("Checking\xe2\x80\xa6"));
  b_s(b,
      ";var x=new XMLHttpRequest();"
      "x.open(\"POST\",location.pathname+\"/set\");x.onload=function(){s.textContent=x.status===204?");
  js(b, pt("Saved. You can close this page."));
  b_s(b, ":x.status===503?");
  js(b, pt("The TV could not reach TMDB. Try again in a moment."));
  b_s(b, ":x.status===507?");
  js(b, pt("The TV could not save the TMDB key."));
  b_s(b, ":");
  js(b, pt("TMDB didn\xe2\x80\x99t accept this key."));
  b_s(b, ";};"
         "x.onerror=function(){s.textContent=");
  js(b, pt("Can\xe2\x80\x99t reach the TV"));
  b_s(b, ";};x.send(k.value.trim());};</script></body></html>");
}
static void iptv_page(Buf *b) {
  head(b, pt("Live TV playlists"));
  b_s(b, "<h1>");
  hx(b, pt("Add a Live TV playlist"));
  b_s(b, "</h1><p>");
  hx(b, pt("Paste the link of your M3U playlist, or type your Xtream login. It stays on your TV."));
  b_s(b, "</p>");
  b_s(b, "<input id=\"n\" dir=\"ltr\" autocomplete=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("Name (optional)"));
  b_s(b,
      "\"><p></p><input id=\"u\" dir=\"ltr\" type=\"url\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("Playlist link"));
  b_s(b, "\"><button id=\"b\">");
  hx(b, pt("Add the link"));
  b_s(b, "</button><p></p><h1>");
  hx(b, pt("Xtream login"));
  b_s(b,
      "</h1><input id=\"h\" dir=\"ltr\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("Server, as host:port"));
  b_s(b,
      "\"><p></p><input id=\"x\" dir=\"ltr\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("Username"));
  b_s(b,
      "\"><p></p><input id=\"pw\" dir=\"ltr\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("Password"));
  b_s(b, "\"><button id=\"c\">");
  hx(b, pt("Add the login"));
  b_s(b, "</button><small id=\"s\"></small><script>"
         "function v(i){return document.getElementById(i).value.replace(/[\\r\\n]+/g,\" \").trim();}"
         "var s=document.getElementById(\"s\");function send(t){var x=new XMLHttpRequest();"
         "x.open(\"POST\",location.pathname+\"/set\");x.onload=function(){s.textContent=x.status===204?");
  js(b, pt("Added. You can close this page."));
  b_s(b, ":x.status===507?");
  js(b, pt("The TV keeps up to 3 playlists. Remove one in Settings first."));
  b_s(b, ":");
  js(b, pt("That is not a playlist link or a login the TV can use."));
  b_s(b, ";};x.onerror=function(){s.textContent=");
  js(b, pt("Can\xe2\x80\x99t reach the TV"));
  b_s(b,
      ";};x.send(t);}"
      "document.getElementById(\"b\").onclick=function(){send(\"m3u\\n\"+v(\"n\")+\"\\n\"+v(\"u\"));};"
      "document.getElementById(\"c\").onclick=function(){send(\"xtream\\n\"+v(\"n\")+\"\\n\"+v(\"h\")+\"\\n\"+v(\"x\")+\"\\n\"+document.getElementById(\"pw\").value);};"
      "</script></body></html>");
}
static void trakt_page(Buf *b) {
  head(b, pt("Ratings and reviews"));
  b_s(b, "<h1>");
  hx(b, pt("Ratings and reviews from Trakt"));
  b_s(b, "</h1><p>");
  hx(b, pt("Paste your Trakt Client ID. To get one:"));
  b_s(b, " ");
  hx(b, pt("open"));
  b_s(b,
      " <a href=\"https://trakt.tv/oauth/applications/new\" target=\"_blank\" rel=\"noopener\" dir=\"ltr\">trakt.tv/oauth/applications</a>, ");
  hx(b,
     pt("sign in, then Settings \xe2\x80\xba Your API Apps \xe2\x80\xba New Application. Any name; as the redirect URI paste"));
  b_s(b, " <code dir=\"ltr\">urn:ietf:wg:oauth:2.0:oob</code>, ");
  hx(b, pt("then Save and copy the Client ID."));
  b_s(b, " ");
  hx(b, pt("It stays on your TV."));
  b_s(b, "</p>");
  b_s(b, "<input id=\"k\" dir=\"ltr\" autocomplete=\"off\" autocapitalize=\"off\" spellcheck=\"false\" placeholder=\"");
  hx(b, pt("Client ID"));
  b_s(b, "\"><button id=\"b\">");
  hx(b, pt("Save"));
  b_s(b,
      "</button><small id=\"s\"></small><script>"
      "var k=document.getElementById(\"k\"),s=document.getElementById(\"s\");document.getElementById(\"b\").onclick=function(){s.textContent=");
  js(b, pt("Checking\xe2\x80\xa6"));
  b_s(b,
      ";var x=new XMLHttpRequest();"
      "x.open(\"POST\",location.pathname+\"/set\");x.onload=function(){s.textContent=x.status===204?");
  js(b, pt("Saved. You can close this page."));
  b_s(b, ":x.status===503?");
  js(b, pt("The TV could not reach Trakt. Try again in a moment."));
  b_s(b, ":x.status===507?");
  js(b, pt("The TV could not save the Trakt Client ID."));
  b_s(b, ":");
  js(b, pt("Trakt didn\xe2\x80\x99t accept this id."));
  b_s(b, ";};"
         "x.onerror=function(){s.textContent=");
  js(b, pt("Can\xe2\x80\x99t reach the TV"));
  b_s(b, ";};x.send(k.value.trim());};</script></body></html>");
}

/* Collections: paste an export or pick its file; it is checked here, and the main thread takes it in */
static void col_page(Buf *b) {
  head(b, pt("Collections"));
  b_s(b, "<h1>");
  hx(b, pt("Collections"));
  b_s(b, "</h1><p>");
  hx(b, pt("Pick a Nuvio collections export, or paste it. It stays on your TV."));
  b_s(b, "</p>");
  b_s(b,
      "<input id=\"f\" type=\"file\" accept=\".json,application/json,text/plain\"><textarea id=\"t\" rows=\"6\" dir=\"ltr\" autocomplete=\"off\" spellcheck=\"false\" style=\"width:100%;box-sizing:border-box\"></textarea><button id=\"b\">");
  hx(b, pt("Import"));
  b_s(b, "</button> <button id=\"r\">");
  hx(b, pt("Remove"));
  b_s(b,
      "</button><small id=\"s\"></small><script>"
      "var t=document.getElementById(\"t\"),s=document.getElementById(\"s\"),p=location.pathname;function send(v){s.textContent=");
  js(b, pt("Checking\xe2\x80\xa6"));
  b_s(b, ";var x=new XMLHttpRequest();x.open(\"POST\",p+\"/set\");x.setRequestHeader(\"Content-Type\",\"text/plain\");"
         "x.onload=function(){s.textContent=x.status===204?");
  js(b, pt("Saved. You can close this page."));
  b_s(b, ":");
  js(b, pt("That is not a collections export"));
  b_s(b, ";};x.onerror=function(){s.textContent=");
  js(b, pt("Can\xe2\x80\x99t reach the TV"));
  b_s(b,
      ";};x.send(v);}"
      "document.getElementById(\"f\").onchange=function(e){var r=new FileReader();r.onload=function(){send(r.result);};if(e.target.files[0])r.readAsText(e.target.files[0]);};"
      "document.getElementById(\"b\").onclick=function(){send(t.value);};document.getElementById(\"r\").onclick=function(){var x=new XMLHttpRequest();x.open(\"POST\",p+\"/clear\");x.onload=function(){s.textContent=");
  js(b, pt("Removed"));
  b_s(b, ";};x.send();};</script></body></html>");
}
static void reply(int fd, int code, const char *extra, const char *body, size_t blen);
static char *colPend; /* (under mu) the export waiting for the main thread; "" = remove them */
/* deep nesting would run this thread's small stack out while parsing: an export is only a few levels deep */
static int too_deep(const char *s) {
  int d = 0, q = 0;
  for (; *s; s++) {
    if (q) {
      if (*s == '\\' && s[1])
        s++;
      else if (*s == '"')
        q = 0;
    } else if (*s == '"')
      q = 1;
    else if (*s == '[' || *s == '{') {
      if (++d > 16)
        return 1;
    } else if (*s == ']' || *s == '}')
      d--;
  }
  return 0;
}
static void col_set(int fd, const char *got, size_t have, long want) {
  if (want <= 0 || want > COL_MAX_BYTES) {
    reply(fd, want > 0 ? 413 : 400, NULL, NULL, 0);
    return;
  }
  char *t = malloc((size_t)want + 1);
  if (!t) {
    reply(fd, 500, NULL, NULL, 0);
    return;
  }
  size_t n = have > (size_t)want ? (size_t)want : have;
  memcpy(t, got, n);
  while (n < (size_t)want) {
    ssize_t r = recv(fd, t + n, (size_t)want - n, 0);
    if (r < 0 && errno == EINTR)
      continue;
    if (r <= 0)
      break;
    n += (size_t)r;
  }
  t[n] = 0;
  ColSet s;
  int ok = n == (size_t)want && !too_deep(t) && col_parse_text(t, &s) > 0;
  if (ok)
    col_free(&s);
  if (!ok) {
    free(t);
    reply(fd, 400, NULL, NULL, 0);
    return;
  }
  pthread_mutex_lock(&mu);
  free(colPend);
  colPend = t;
  pthread_mutex_unlock(&mu);
  reply(fd, 204, NULL, NULL, 0);
}
char *httpd_take_collections(void) {
  pthread_mutex_lock(&mu);
  char *t = colPend;
  colPend = NULL;
  pthread_mutex_unlock(&mu);
  return t;
}

/* ---- requests ------------------------------------------------------------------------------------ */
static void sendall(int fd, const char *p, size_t n) {
  while (n) {
    ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
    if (w <= 0) {
      if (w < 0 && errno == EINTR)
        continue;
      return;
    }
    p += w;
    n -= (size_t)w;
  }
}
static void reply(int fd, int code, const char *extra, const char *body, size_t blen) {
  const char *st = code == 200   ? "OK"
                   : code == 204 ? "No Content"
                   : code == 302 ? "Found"
                   : code == 400 ? "Bad Request"
                   : code == 404 ? "Not Found"
                                 : "Error";
  char h[1024];
  int n = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\n%s%sContent-Length: %zu\r\nConnection: close\r\n\r\n", code, st,
                   code == 404 ? "" : "Cache-Control: no-store\r\n", extra ? extra : "", body ? blen : 0);
  sendall(fd, h, (size_t)n);
  if (body && blen)
    sendall(fd, body, blen);
}
static int hexv(int c) {
  return c >= '0' && c <= '9'   ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}
/* one query parameter, decoded as a form value ('+' is a space); "" when absent */
static void qparam(const char *q, const char *name, char *out, size_t cap) {
  size_t nl = strlen(name), o = 0;
  out[0] = 0;
  while (q && *q) {
    const char *amp = strchr(q, '&'), *end = amp ? amp : q + strlen(q);
    if ((size_t)(end - q) > nl && !strncmp(q, name, nl) && q[nl] == '=') {
      for (const char *s = q + nl + 1; s < end && o + 1 < cap; s++) {
        if (*s == '+')
          out[o++] = ' ';
        else if (*s == '%' && s + 2 < end && hexv(s[1]) >= 0 && hexv(s[2]) >= 0) {
          out[o++] = (char)(hexv(s[1]) * 16 + hexv(s[2]));
          s += 2;
        } else
          out[o++] = *s;
      }
      out[o] = 0;
      return;
    }
    q = amp ? amp + 1 : NULL;
  }
}
/* what the phone typed, as the helper kept it: 80 characters at most, control characters and <> as spaces,
   broken UTF-8 dropped */
static void clean_text(const char *in, char *out, size_t cap) {
  size_t o = 0;
  int units = 0;
  const unsigned char *s = (const unsigned char *)in;
  while (*s && units < 80) {
    unsigned c = *s;
    int n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0, ok = n > 0;
    for (int i = 1; ok && i < n; i++)
      if ((s[i] & 0xc0) != 0x80)
        ok = 0;
    if (!ok) {
      s++;
      continue;
    }
    if (o + n + 1 > cap)
      break;
    if (n == 1 && (c < 0x20 || c == '<' || c == '>'))
      out[o++] = ' ';
    else {
      memcpy(out + o, s, n);
      o += n;
    }
    units += n == 4 ? 2 : 1;
    s += n;
  }
  out[o] = 0;
}
static void handle(int fd) {
  char req[MAX_REQ + 1];
  size_t got = 0;
  while (got < MAX_REQ) {
    ssize_t r = recv(fd, req + got, MAX_REQ - got, 0);
    if (r <= 0)
      break;
    got += (size_t)r;
    req[got] = 0;
    if (strstr(req, "\r\n\r\n") || strstr(req, "\n\n"))
      break;
  }
  req[got] = 0;
  int post = !strncmp(req, "POST ", 5);
  char *he = strstr(req, "\r\n\r\n"), *cl = strcasestr(req, "\ncontent-length:");
  size_t bodyAt = he ? (size_t)(he - req) + 4 : got;
  long want = cl && (!he || cl < he) ? atol(cl + 16) : 0;
  char *sp1 = strchr(req, ' '), *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;
  if (!sp1 || !sp2 || (strncmp(req, "GET ", 4) && !post)) {
    reply(fd, 404, NULL, NULL, 0);
    return;
  }
  *sp2 = 0;
  char *target = sp1 + 1, *q = strchr(target, '?');
  if (q)
    *q++ = 0;
  /* /t/<token>, then nothing, /q, /tmdb, /tmdb/set, /trakt, /trakt/set, /iptv or /iptv/set */
  const char *rest = NULL;
  if (!strncmp(target, "/t/", 3) && strlen(target) >= 19 && !strncmp(target + 3, tok, 16)) {
    rest = target + 19;
    if (!strcmp(rest, "/logs")) {
      pthread_mutex_lock(&mu);
      int on = netLogs;
      pthread_mutex_unlock(&mu);
      if (!on)
        rest = NULL;
    } else if (*rest && strcmp(rest, "/q") && strcmp(rest, "/tmdb") && strcmp(rest, "/tmdb/set") &&
               strcmp(rest, "/trakt") && strcmp(rest, "/trakt/set") && strcmp(rest, "/iptv") &&
               strcmp(rest, "/iptv/set") && strcmp(rest, "/collections") && strcmp(rest, "/collections/set") &&
               strcmp(rest, "/collections/clear"))
      rest = NULL;
  }
  if (!rest && !post && !strcmp(target, "/logs")) {
    pthread_mutex_lock(&mu);
    if (netLogs)
      rest = "/logs";
    pthread_mutex_unlock(&mu);
  } /* the log has a plain address too: the token changes at every launch, and a test script must find it by itself */
  int keyPost = rest && (!strcmp(rest, "/tmdb/set") || !strcmp(rest, "/trakt/set") || !strcmp(rest, "/iptv/set"));
  if (!rest || post != (keyPost || !strcmp(rest, "/collections/set") || !strcmp(rest, "/collections/clear"))) {
    reply(fd, 404, NULL, NULL, 0);
    return;
  }
  if (!strcmp(rest, "/collections/set")) {
    col_set(fd, req + bodyAt, got - bodyAt, want);
    return;
  }
  if (!strcmp(rest, "/collections/clear")) {
    char *e = calloc(1, 1);
    pthread_mutex_lock(&mu);
    free(colPend);
    colPend = e;
    pthread_mutex_unlock(&mu);
    reply(fd, 204, NULL, NULL, 0);
    return;
  }
  if (!strcmp(rest, "/logs")) { /* the kept log, scrubbed as Share logs scrubs it; ?tail=N for the last N lines */
    char n[16];
    qparam(q, "tail", n, sizeof n);
    char *raw = applog_text(atoi(n)), *txt = raw ? logscrub_share(raw) : NULL;
    free(raw);
    reply(fd, 200, "Content-Type: text/plain; charset=utf-8\r\n", txt ? txt : "", txt ? strlen(txt) : 0);
    free(txt);
    return;
  }
  if (strcmp(rest, "/q") && strcmp(rest, "/tmdb/set") && strcmp(rest, "/trakt/set") && strcmp(rest, "/iptv/set")) {
    pthread_mutex_lock(&mu);
    hits++;
    pthread_mutex_unlock(&mu);
  } /* a code was opened */
  if (keyPost) {
    char key[4608]; /* (a playlist link of up to 4000 characters, and its name) */
    if (!he || q || want <= 0 || want >= (long)sizeof key) {
      reply(fd, 400, NULL, NULL, 0);
      return;
    }
    size_t n = got - bodyAt;
    if (n > (size_t)want)
      n = (size_t)want;
    memcpy(key, req + bodyAt, n);
    while (n < (size_t)want) {
      ssize_t r = recv(fd, key + n, (size_t)want - n, 0);
      if (r < 0 && errno == EINTR)
        continue;
      if (r <= 0)
        break;
      n += (size_t)r;
    }
    if (n != (size_t)want || memchr(key, 0, n)) {
      reply(fd, 400, NULL, NULL, 0);
      return;
    }
    key[n] = 0;
    pthread_mutex_lock(&mu);
    int (*fn)(const char *) = rest[1] == 'i' ? iptvFn : rest[1] == 't' && rest[2] == 'm' ? keyFn : traktFn;
    pthread_mutex_unlock(&mu);
    int r = fn ? fn(key) : 0;
    reply(fd, r > 0 ? 204 : r == -2 ? 507 : r < 0 ? 503 : 400, NULL, NULL, 0);
    return;
  }
  if (!strcmp(rest, "/q")) {
    char raw[1024], t[400];
    qparam(q, "text", raw, sizeof raw);
    clean_text(raw, t, sizeof t);
    pthread_mutex_lock(&mu);
    typed.seq++;
    snprintf(typed.text, sizeof typed.text, "%s", t);
    pthread_mutex_unlock(&mu);
    reply(fd, 204, NULL, NULL, 0);
    return;
  }
  Buf b = { 0 };
  pthread_mutex_lock(&mu);
  if (!strcmp(rest, "/tmdb"))
    tmdb_page(&b);
  else if (!strcmp(rest, "/trakt"))
    trakt_page(&b);
  else if (!strcmp(rest, "/iptv"))
    iptv_page(&b);
  else if (!strcmp(rest, "/collections"))
    col_page(&b);
  else
    search_page(&b);
  pthread_mutex_unlock(&mu);
  reply(fd, 200, "Content-Type: text/html; charset=utf-8\r\n", b.p, b.n);
  free(b.p);
}
static void *conn_main(void *arg) {
  int fd = (int)(size_t)arg;
  handle(fd);
  shutdown(fd, SHUT_WR);
  close(fd);
  pthread_mutex_lock(&mu);
  nconn--;
  pthread_mutex_unlock(&mu);
  return NULL;
}
static void sock_opts(int fd) {
  struct timeval tv = { 5, 0 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); /* a phone that stops talking frees its thread */
#ifdef SO_NOSIGPIPE
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
}
static int listen_at(int p) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons((unsigned short)p);
  a.sin_addr.s_addr = htonl(INADDR_ANY);
#if SB_PREVIEW
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* the preview: this machine only (an open port made macOS ask for network
                                                 access at every new build) */
#endif
  if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 8)) {
    int e = errno;
    close(fd);
    errno = e;
    return -1;
  }
  return fd;
}
/* the usual port, or one of the few after it when another program on the device has it */
static int listen_on(void) {
  for (int p = HTTPD_PORT; p < HTTPD_PORT + HTTPD_PORTS; p++) {
    int fd = listen_at(p);
    if (fd >= 0) {
      port = p;
      return fd;
    }
    fprintf(stderr, "[httpd] port %d: %s\n", p, strerror(errno));
  }
  return -1;
}
static void set_nonblock(int fd, int on) {
  int fl = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, on ? fl | O_NONBLOCK : fl & ~O_NONBLOCK);
}
static void *srv_main(void *arg) {
  int lfd = (int)(size_t)arg;
  set_nonblock(lfd, 1);
  for (int bad = 0;;) {
    pthread_mutex_lock(&mu);
    if (stopReq || (!netLogs && mono() > deadline)) {
      if (lfd >= 0)
        close(lfd);
      alive = 0;
      pthread_mutex_unlock(&mu);
      return NULL;
    } /* closed before it says so: a new start can bind again */
    pthread_mutex_unlock(&mu);
    struct pollfd p = { lfd, POLLIN, 0 }; /* woken every half second to see whether it should go */
    int r = poll(&p, 1, 500), c = accept(lfd, NULL, NULL); /* (asked every time: poll says nothing of a socket gone) */
    if (c < 0) {
      int gone = sock_gone(lfd, errno, &bad);
      if (bad && r)
        usleep(50000); /* (poll did not wait) */
      if (gone) { /* on the same port: the code on the screen names it */
        if (lfd >= 0)
          close(lfd);
        lfd = listen_at(port);
        if (lfd >= 0) { /* (else again in half a second) */
          set_nonblock(lfd, 1);
          fprintf(stderr, "[httpd] the system had closed port %d: open again\n", port);
        }
      }
      continue;
    }
    bad = 0;
    set_nonblock(c, 0); /* (a Mac's comes as its listener is) */
    fcntl(c, F_SETFD, FD_CLOEXEC);
    sock_opts(c);
    pthread_mutex_lock(&mu);
    int busy = nconn >= MAX_CONN;
    if (!busy)
      nconn++;
    pthread_mutex_unlock(&mu);
    if (busy) {
      close(c);
      continue;
    }
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 128 * 1024);
    if (pthread_create(&t, &at, conn_main, (void *)(size_t)c)) {
      close(c);
      pthread_mutex_lock(&mu);
      nconn--;
      pthread_mutex_unlock(&mu);
    }
    pthread_attr_destroy(&at);
  }
}

/* ---- the main thread's side ---------------------------------------------------------------------- */
int httpd_start(void) {
  make_token();
  take_strings();
  pthread_mutex_lock(&mu);
  deadline = mono() + IDLE_SEC;
  stopReq = 0;
  if (alive) {
    pthread_mutex_unlock(&mu);
    return 1;
  } /* on already (or still closing: it stays) */
  pthread_mutex_unlock(&mu);
  int fd = listen_on();
  if (fd < 0)
    return 0;
  pthread_mutex_lock(&mu);
  alive = 1;
  pthread_mutex_unlock(&mu);
  pthread_t t;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 128 * 1024);
  int bad = pthread_create(&t, &at, srv_main, (void *)(size_t)fd);
  pthread_attr_destroy(&at);
  if (bad) {
    fprintf(stderr, "[httpd] no thread for the server: %s\n", strerror(bad));
    close(fd);
    pthread_mutex_lock(&mu);
    alive = 0;
    pthread_mutex_unlock(&mu);
    return 0;
  }
  return 1;
}
/* the setting changed (or the app just started with it on): while on, the server stays up and answers /logs, with no
 * idle end */
void httpd_net_logs(int on) {
  pthread_mutex_lock(&mu);
  netLogs = on != 0;
  pthread_mutex_unlock(&mu);
  if (on)
    httpd_start();
}
/* a is one a phone can reach: not 0.0.0.0, the loopback or a self-assigned 169.254 one */
static int lan_addr(struct in_addr a, char *out, size_t cap) {
  unsigned h = ntohl(a.s_addr);
  if (!h || (h >> 24) == 127 || (h >> 16) == 0xa9fe)
    return 0;
  return inet_ntop(AF_INET, &a, out, (socklen_t)cap) != NULL;
}
/* the address the device's own connections leave from: a UDP socket pointed at an outside address (192.0.2.1, one no
   network uses) and asked where it is. Nothing is sent */
static int route_ip(char *out, size_t cap) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0), ok = 0;
  if (fd < 0)
    return 0;
  struct sockaddr_in a;
  socklen_t n = sizeof a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons(9);
  a.sin_addr.s_addr = htonl(0xc0000201u);
  if (!connect(fd, (struct sockaddr *)&a, sizeof a) && !getsockname(fd, (struct sockaddr *)&a, &n))
    ok = lan_addr(a.sin_addr, out, cap);
  close(fd);
  return ok;
}
/* the first IPv4 address that is up and not the loopback (nor a self-assigned 169.254 one). Where the system does not
   list its interfaces to an app, or lists none with an address (#523), the one its connections leave from */
static int lan_ip(char *out, size_t cap) {
  static int said;
  struct ifaddrs *ifs = NULL, *i;
  out[0] = 0;
  int bad = getifaddrs(&ifs) ? errno : 0;
  if (bad)
    ifs = NULL;
  for (i = ifs; i && !out[0]; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
      continue;
    lan_addr(((struct sockaddr_in *)i->ifa_addr)->sin_addr, out, cap);
  }
  if (ifs)
    freeifaddrs(ifs);
  if (out[0])
    return 1;
  int ok = route_ip(out, cap);
  if (!said++) /* (once: the search page asks again every few seconds) */
    fprintf(stderr, "[httpd] no network address in the interface list (%s): %s\n", bad ? strerror(bad) : "none is up",
            ok ? "the one connections leave from is used" : "none from a connection either");
  return ok;
}
int httpd_url(const char *suffix, char *out, size_t cap) {
  char ip[64];
  out[0] = 0;
  if (!httpd_start() || !lan_ip(ip, sizeof ip))
    return 0;
  snprintf(out, cap, "http://%s:%d/t/%s%s", ip, port, tok, suffix ? suffix : "");
  return 1;
}
void httpd_url_shown(const char *url, char *out, size_t cap) {
  const char *t = strstr(url, "/t/");
  if (!t) {
    snprintf(out, cap, "%s", url);
    return;
  }
  const char *e = t + 3;
  while ((*e >= '0' && *e <= '9') || (*e >= 'a' && *e <= 'f'))
    e++;
  snprintf(out, cap, "%.*s/t/\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2%s", (int)(t - url), url, e);
}
int httpd_typed(int since, char *out, size_t cap) {
  pthread_mutex_lock(&mu);
  int s = typed.seq;
  if (s > since && out && cap)
    snprintf(out, cap, "%s", typed.text);
  pthread_mutex_unlock(&mu);
  return s;
}
unsigned httpd_hits(void) {
  pthread_mutex_lock(&mu);
  unsigned h = hits;
  pthread_mutex_unlock(&mu);
  return h;
}
void httpd_set_key_handler(int (*fn)(const char *key)) {
  pthread_mutex_lock(&mu);
  keyFn = fn;
  pthread_mutex_unlock(&mu);
}
void httpd_set_iptv_handler(int (*fn)(const char *body)) {
  pthread_mutex_lock(&mu);
  iptvFn = fn;
  pthread_mutex_unlock(&mu);
}
void httpd_set_trakt_handler(int (*fn)(const char *key)) {
  pthread_mutex_lock(&mu);
  traktFn = fn;
  pthread_mutex_unlock(&mu);
}
