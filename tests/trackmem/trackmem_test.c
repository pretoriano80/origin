/* the per-series track memory (core/trackmem.c): what is kept, how it is matched, and its bound */
#include "core/trackmem.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static TmPick sub(int kind, const char *lang, const char *label, const char *addon, int forced) {
  TmPick p;
  memset(&p, 0, sizeof p);
  p.kind = kind;
  snprintf(p.lang, sizeof p.lang, "%s", lang);
  snprintf(p.label, sizeof p.label, "%s", label);
  snprintf(p.addon, sizeof p.addon, "%s", addon);
  p.forced = forced;
  return p;
}
int main(void) {
  char k[64];
  cJSON *root = cJSON_CreateObject();
  TmPick g;
  assert(!tm_get_audio(root, "tt1", &g) && !tm_get_sub(root, "tt1", &g));

  /* a series is told by its whole id: one catalog's shows do not share a memory */
  tm_put_sub(root, "kitsu:1376", &(TmPick){ .kind = TM_SUB_OFF });
  assert(tm_get_sub(root, "kitsu:1376", &g) && !tm_get_sub(root, "kitsu:123", &g) && !tm_get_sub(root, "kitsu", &g));
  tm_put_audio(root, "kitsu:1377", "ja", "Japanese");
  assert(tm_get_audio(root, "kitsu:1377", &g) && !tm_get_audio(root, "kitsu:1376", &g));
  cJSON_Delete(root);
  root = cJSON_CreateObject();

  /* audio and subtitles are kept apart: one does not touch the other */
  tm_put_audio(root, "tt1", "ja", "Japanese 5.1");
  assert(tm_get_audio(root, "tt1", &g) && !strcmp(g.lang, "jpn") && !strcmp(g.label, "Japanese 5.1"));
  assert(!tm_get_sub(root, "tt1", &g));
  /* the audio has its own kind, so that its label counts: two Japanese tracks, the 5.1 one is the kept one */
  assert(tm_get_audio(root, "tt1", &g) && g.kind == TM_AUDIO);
  TmCand audio[] = { { "jpn", "Japanese Stereo", NULL, 0 }, { "jpn", "Japanese 5.1", NULL, 0 } };
  assert(tm_pick(&g, audio, 2) == 1);
  assert(tm_match_score(&g, &audio[0]) == 1 && tm_match_score(&g, &audio[1]) == 2);
  tm_put_sub(root, "tt1", &(TmPick){ .kind = TM_SUB_OFF });
  assert(tm_get_sub(root, "tt1", &g) && g.kind == TM_SUB_OFF); /* "Off" is a choice */
  assert(tm_get_audio(root, "tt1", &g) && !strcmp(g.lang, "jpn"));
  TmPick a = sub(TM_SUB_ADDON, "pt-BR", "Full", "Subs Addon", 0);
  tm_put_sub(root, "tt1", &a);
  assert(tm_get_sub(root, "tt1", &g) && g.kind == TM_SUB_ADDON && !strcmp(g.lang, "pob") &&
         !strcmp(g.addon, "Subs Addon"));
  /* a track without a language takes the place of the old choice and is told by its name alone */
  tm_put_audio(root, "tt1", "und", "Track 2");
  assert(tm_get_sub(root, "tt1", &g) && tm_get_audio(root, "tt1", &g) && !g.lang[0] && !strcmp(g.label, "Track 2"));
  TmCand named[] = { { "", "Track 1", NULL, 0 }, { "eng", "Track 2", NULL, 0 }, { "und", "track 2", NULL, 0 } };
  assert(tm_pick(&g, named, 3) == 2);
  /* ... or by the language its name says, however the rest of it changes */
  tm_put_audio(root, "tt1", "", "English 5.1");
  TmCand said[] = { { "", "Japanese", NULL, 0 }, { "", "English", NULL, 0 } };
  assert(tm_get_audio(root, "tt1", &g) && tm_pick(&g, said, 2) == 1);
  /* one that has neither forgets it rather than keeping an old one */
  tm_put_audio(root, "tt1", "", "");
  assert(!tm_get_audio(root, "tt1", &g));

  /* matching: language, then forced, add-on, label; never a number */
  TmCand emb[] = { { "eng", "English", NULL, 0 },
                   { "por", "Portuguese", NULL, 0 },
                   { "pob", "Brazilian forced", NULL, 1 },
                   { "pob", "Brazilian", NULL, 0 },
                   { "pob", "Brazilian SDH", NULL, 0 } };
  TmPick e = sub(TM_SUB_EMBEDDED, "pob", "Brazilian SDH", "", 0);
  assert(tm_pick(&e, emb, 5) == 4); /* the same label wins among the same language */
  e = sub(TM_SUB_EMBEDDED, "pob", "Other name", "", 0);
  assert(tm_pick(&e, emb, 5) == 3); /* none with that label: the first that matches, never the forced one */
  e = sub(TM_SUB_EMBEDDED, "pob", "x", "", 1);
  assert(tm_pick(&e, emb, 5) == 2); /* forced stays forced */
  e = sub(TM_SUB_EMBEDDED, "por", "Portuguese", "", 0);
  assert(tm_pick(&e, emb, 5) == 1); /* Portuguese (Portugal) is not Brazilian */
  e = sub(TM_SUB_EMBEDDED, "ger", "German", "", 0);
  assert(tm_pick(&e, emb, 5) == -1);
  assert(tm_pick(&(TmPick){ .kind = TM_SUB_OFF }, emb, 5) == -1);

  /* an add-on is told by its identity (what the player keeps), not by the name it shows */
  TmCand add[] = { { "pob", "Full", "addon:2", 0 },
                   { "pob", "Full", "addon:1", 0 },
                   { "eng", "Full", "addon:1", 0 },
                   { "pob", "SDH", "addon:1", 0 } };
  a = sub(TM_SUB_ADDON, "pob", "Full", "addon:1", 0);
  assert(tm_pick(&a, add, 4) == 1); /* the same label and language from another add-on cannot win */
  a = sub(TM_SUB_ADDON, "pob", "", "addon:1", 0);
  assert(tm_pick(&a, add, 4) == 1);
  a = sub(TM_SUB_ADDON, "pob", "Full", "addon:3", 0);
  assert(tm_pick(&a, add, 4) == -1); /* another add-on: not the same track */
  a = sub(TM_SUB_ADDON, "pob", "Full", "", 0);
  assert(tm_pick(&a, add, 4) == -1); /* no add-on kept: nothing is the same */
  a = sub(TM_SUB_ADDON, "jpn", "Full", "addon:1", 0);
  assert(tm_pick(&a, add, 4) == -1);

  /* a track the file does not name a language for: by its label alone */
  TmCand un[] = { { "", "Commentary", NULL, 0 }, { "", "", NULL, 0 }, { "eng", "Commentary", NULL, 0 } };
  e = sub(TM_SUB_EMBEDDED, "", "Commentary", "", 0);
  assert(tm_pick(&e, un, 3) == 0);
  e = sub(TM_SUB_EMBEDDED, "", "", "", 0);
  assert(tm_pick(&e, un, 3) == -1);

  assert(tm_same_label("Full - SDH", "full sdh") && !tm_same_label("", "") && !tm_same_label("Full", "Forced"));

  /* the bound: at most TM_MAX series, the least recently chosen in dropped */
  cJSON_Delete(root);
  root = cJSON_CreateObject();
  for (int i = 0; i < TM_MAX + 40; i++) {
    snprintf(k, sizeof k, "tt%d", 1000 + i);
    tm_put_audio(root, k, "eng", "English");
    if (i == TM_MAX + 20)
      tm_put_audio(root, "tt1000", "spa", "Spanish"); /* chosen again: it is the newest */
  }
  assert(cJSON_GetArraySize(root) == TM_MAX);
  assert(tm_get_audio(root, "tt1000", &g) && !strcmp(g.lang, "spa"));
  assert(!tm_get_audio(root, "tt1001", &g) && tm_get_audio(root, "tt1189", &g));
  /* a long label is kept whole up to its limit, and cut inside it not inside a letter */
  char longName[200];
  memset(longName, 0, sizeof longName);
  for (int i = 0; i < 60; i++)
    strcat(longName, "\xc3\xa9");
  tm_put_sub(root, "tt1", &(TmPick){ .kind = TM_SUB_EMBEDDED, .lang = "eng" });
  TmPick lp = sub(TM_SUB_EMBEDDED, "eng", longName, "", 0);
  tm_put_sub(root, "tt1", &lp);
  assert(tm_get_sub(root, "tt1", &g) && !strcmp(g.label, longName));
  const char *provider = "addon:0123456789abcdef0123456789abcdef";
  TmPick longPick = sub(TM_SUB_ADDON, "eng", longName, provider, 0);
  TmCand offered[] = { { "eng", "SDH", provider, 0 }, { "eng", longName, provider, 0 } };
  tm_put_sub(root, "tt1", &longPick);
  assert(tm_get_sub(root, "tt1", &g) && tm_pick(&g, offered, 2) == 1);
  char huge[400];
  memset(huge, 'x', sizeof huge - 1);
  huge[sizeof huge - 1] = 0;
  lp = sub(TM_SUB_EMBEDDED, "eng", huge, "", 0);
  tm_put_sub(root, "tt1", &lp);
  assert(tm_get_sub(root, "tt1", &g) && strlen(g.label) == TM_LABEL_CAP - 1);

  /* a damaged entry is no choice (and never "Off"); putting a choice keeps the other one */
  cJSON_Delete(root);
  root = cJSON_CreateObject();
  cJSON *bad = cJSON_Parse("{\"t1\":{\"s\":[\"x\",\"eng\",\"\",\"\",0]},\"t2\":{\"s\":[9,\"eng\",\"\",\"\",0]},"
                           "\"t3\":{\"s\":[1e300,\"eng\",\"\",\"\",0]},\"t4\":{\"s\":[1,\"eng\",\"\",\"\",5]},"
                           "\"t5\":{\"s\":[1.5,\"eng\",\"\",\"\",0]},\"t6\":{\"s\":[1,\"eng\",\"\",\"\",0]}}");
  assert(bad);
  for (int i = 1; i <= 5; i++) {
    snprintf(k, sizeof k, "t%d", i);
    assert(!tm_get_sub(bad, k, &g));
  }
  assert(tm_get_sub(bad, "t6", &g) && g.kind == TM_SUB_EMBEDDED);
  cJSON_Delete(bad);
  tm_put_audio(root, "tt9", "eng", "English");
  tm_put_sub(root, "tt9", &(TmPick){ .kind = TM_SUB_OFF });
  tm_put_audio(root, "tt9", "jpn", "Japanese");
  assert(tm_get_audio(root, "tt9", &g) && !strcmp(g.lang, "jpn") && tm_get_sub(root, "tt9", &g) &&
         cJSON_GetArraySize(root) == 1);
  cJSON_Delete(root);
  puts("trackmem: ok");
  return 0;
}
