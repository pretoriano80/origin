#include "core/subs.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void stub_body(const unsigned char *b, size_t n);

static int ok = 1;
static struct {
  int done, status, n;
  char text[512];
} got;
static void on_cues(int status, Cue *cues, int n, void *ud) {
  (void)ud;
  got.done = 1;
  got.status = status;
  got.n = n;
  got.text[0] = 0;
  if (n > 0)
    snprintf(got.text, sizeof got.text, "%s", cues[0].t);
  subs_free(cues, n);
}
/* the file's bytes opened the way the player does it (subs_load / subs_load_as, then subs_pump on the main thread);
   the text of the first cue as the player gets it */
static const char *open_file(const unsigned char *b, size_t n, int legacy, int viaDefault) {
  memset(&got, 0, sizeof got);
  stub_body(b, n);
  if (viaDefault)
    subs_load("http://test.invalid/sub.srt", on_cues, NULL);
  else
    subs_load_as("http://test.invalid/sub.srt", legacy, on_cues, NULL);
  for (int i = 0; i < 5000 && !got.done; i++) {
    subs_pump();
    usleep(1000);
  }
  return got.done && got.n > 0 ? got.text : "(no cue)";
}
static void expect(const char *name, const char *got_, const char *want) {
  int same = !strcmp(got_, want);
  printf("%s %s\n", same ? "ok  " : "FAIL", name);
  if (!same)
    printf("     got  %s\n     want %s\n", got_, want);
  ok &= same;
}
#define SRT(text) "1\r\n00:00:01,000 --> 00:00:03,000\r\n" text "\r\n"
#define LOAD(name, bytes, legacy, want) \
  expect(name, open_file((const unsigned char *)(bytes), sizeof(bytes) - 1, legacy, 0), want)
#define LOAD_DEFAULT(name, bytes, want) \
  expect(name, open_file((const unsigned char *)(bytes), sizeof(bytes) - 1, 0, 1), want)

/* a file handed over through the official app's own server is asked for where it really is */
extern char stub_url[300];
static const char *asked(const char *url) {
  memset(&got, 0, sizeof got);
  stub_body((const unsigned char *)"1", 1);
  subs_load(url, on_cues, NULL);
  for (int i = 0; i < 5000 && !got.done; i++) {
    subs_pump();
    usleep(1000);
  }
  return stub_url;
}
int main(void) {
  expect("through the official server",
         asked("http://127.0.0.1:11470/subtitles.vtt?from=https%3A%2F%2Fa.test%2Fb%20c.srt%3Fx%3D1%26y"),
         "https://a.test/b c.srt?x=1&y");
  expect("the same, not escaped", asked("http://localhost:11470/subtitles.srt?a=1&from=http://a.test/b.srt&c=2"),
         "http://a.test/b.srt");
  expect("no address behind it", asked("http://127.0.0.1:11470/subtitles.vtt?from=file:///etc/hosts"),
         "http://127.0.0.1:11470/subtitles.vtt?from=file:///etc/hosts");
  expect("any other address", asked("https://a.test/subtitles.vtt?from=http://b.test/"),
         "https://a.test/subtitles.vtt?from=http://b.test/");
  /* Windows-1252 stays the default for a file that is not UTF: "Été" is not Cyrillic, "m³" is not Polish "mł" */
  LOAD_DEFAULT("default: cp1252 Ete", SRT("\xc9t\xe9"), "Été");
  LOAD_DEFAULT("default: cp1252 cubic metres", SRT("2 m\xb3 \xe0 5 m\xb3."), "2 m³ à 5 m³.");
  LOAD_DEFAULT("default: cp1252 French",
               SRT("O\xf9 est-ce que \xe7"
                   "a s'est pass\xe9, \x92 \xab merci \xbb !"),
               "Où est-ce que ça s'est passé, ’ « merci » !");
  LOAD_DEFAULT("default: cp1252 Spanish",
               SRT("\xbf"
                   "Qu\xe9 est\xe1s haciendo, ni\xf1o? \xa1"
                   "Ma\xf1"
                   "ana!"),
               "¿Qué estás haciendo, niño? ¡Mañana!");
  LOAD("explicit 1252: cp1252 Ete", SRT("\xc9t\xe9"), SUBS_CS_1252, "Été");
  LOAD("0 means 1252", SRT("\xc9t\xe9"), 0, "Été");
  LOAD("not a page: 1252", SRT("\xc9t\xe9"), 999, "Été");
  /* the viewer picks the page for the track that needs one */
  LOAD_DEFAULT("default: cp1250 Czech reads as 1252", SRT("D\xeckuji."), "Dìkuji.");
  LOAD("explicit 1250: Czech", SRT("D\xeckuji."), SUBS_CS_1250, "Děkuji.");
  LOAD("explicit 1250: Polish", SRT("Za\xbf\xf3\xb3\xe6 g\xea\x9cl\xb9 ja\x9f\xf1."), SUBS_CS_1250,
       "Zażółć gęślą jaźń.");
  LOAD("explicit 1250: Czech sentence",
       SRT("P\xf8\xedli\x9a \x9e"
           "lu\x9d"
           "ou\xe8k\xfd k\xf9\xf2."),
       SUBS_CS_1250, "Příliš žluťoučký kůň.");
  LOAD("explicit 1251: Russian", SRT("\xcf\xf0\xe8\xe2\xe5\xf2, \xea\xe0\xea \xe4\xe5\xeb\xe0? \xdf \xe5\xf9\xb8."),
       SUBS_CS_1251, "Привет, как дела? Я ещё.");
  LOAD_DEFAULT("default: cp1251 Russian reads as 1252", SRT("\xcf\xf0\xe8"), "Ïðè");
  /* Unicode files are never touched by the choice */
  LOAD("utf8 BOM with 1251 chosen", "\xef\xbb\xbf" SRT("\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82"),
       SUBS_CS_1251, "Привет");
  LOAD("utf8 BOM with 1250 chosen", "\xef\xbb\xbf" SRT("Za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87"), SUBS_CS_1250, "Zażółć");
  LOAD("1251 chosen: bytes that are valid UTF-8 are still 1251", SRT("\xc2\x85"), SUBS_CS_1251, "В…");
  LOAD("1250 chosen: bytes that are valid UTF-8 are still 1250", SRT("D\xc4\x9bkuji."), SUBS_CS_1250, "DÄ›kuji.");
  LOAD_DEFAULT("utf8 without BOM by default", SRT("O\xc3\xb9 \xc3\xa7"), "Où ç");
  static const unsigned char le[] = { 0xff, 0xfe, '1', 0,   '\n', 0,   '0',  0,    '0',  0,    ':',  0,   '0', 0,   '0',
                                      0,    ':',  0,   '0', 0,    '1', 0,    ',',  0,    '0',  0,    '0', 0,   '0', 0,
                                      ' ',  0,    '-', 0,   '-',  0,   '>',  0,    ' ',  0,    '0',  0,   '0', 0,   ':',
                                      0,    '0',  0,   '0', 0,    ':', 0,    '0',  0,    '3',  0,    ',', 0,   '0', 0,
                                      '0',  0,    '0', 0,   '\n', 0,   0x1b, 0x01, 0xe9, 0x00, '\n', 0 }; /* "ěé" */
  expect("utf16le BOM with 1251 chosen", open_file(le, sizeof le, SUBS_CS_1251, 0), "ěé");
  expect("utf16le BOM by default", open_file(le, sizeof le, 0, 1), "ěé");
  unsigned char be[sizeof le];
  be[0] = 0xfe;
  be[1] = 0xff;
  for (size_t i = 2; i + 1 < sizeof le; i += 2) {
    be[i] = le[i + 1];
    be[i + 1] = le[i];
  }
  expect("utf16be BOM with 1250 chosen", open_file(be, sizeof be, SUBS_CS_1250, 0), "ěé");
  /* the verdict itself */
  assert(subs_charset((const unsigned char *)"\xc9t\xe9", 3, 0) == SUBS_CS_1252);
  assert(subs_charset((const unsigned char *)"\xc9t\xe9", 3, SUBS_CS_1251) == SUBS_CS_1251);
  assert(subs_charset((const unsigned char *)"\xc3\x89t\xc3\xa9", 5, SUBS_CS_1251) == SUBS_CS_1251);
  assert(subs_charset((const unsigned char *)"\xc3\x89t\xc3\xa9", 5, 0) == SUBS_CS_UTF8);
  assert(subs_charset((const unsigned char *)"Hello", 5, 0) == SUBS_CS_UTF8);
  /* the known corners of the tables */
  assert(subs_charset_cp(SUBS_CS_1251, 0xa8) == 0x0401 && subs_charset_cp(SUBS_CS_1251, 0xb8) == 0x0451);
  assert(subs_charset_cp(SUBS_CS_1251, 0xc0) == 0x0410 && subs_charset_cp(SUBS_CS_1251, 0xff) == 0x044f);
  assert(subs_charset_cp(SUBS_CS_1250, 0x8a) == 0x0160 && subs_charset_cp(SUBS_CS_1250, 0xff) == 0x02d9);
  assert(subs_charset_cp(SUBS_CS_1252, 0x80) == 0x20ac && subs_charset_cp(SUBS_CS_1252, 0xe9) == 0xe9);
  assert(subs_charset_cp(SUBS_CS_1252, 'A') == 'A');
  puts(ok ? "charset: all passed" : "charset: FAILED");
  return ok ? 0 : 1;
}
