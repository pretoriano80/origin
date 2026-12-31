#include "core/subpick.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  VidTrack file = { .lang = "eng", .idx = 2 };
  VidTrack backend = { .lang = "en", .codec = "srt", .idx = 2 };
  assert(native_text_match(&file, &backend));
  backend.idx = 1;
  assert(!native_text_match(&file, &backend));
  backend.idx = 2;
  strcpy(backend.codec, "pgs");
  assert(!native_text_match(&file, &backend));
  backend.codec[0] = 0;
  strcpy(backend.lang, "es");
  assert(!native_text_match(&file, &backend));
  backend.lang[0] = 0;
  assert(native_text_match(&file, &backend));
  static const char *cases[][2] = { { "pob", "pob" },
                                    { "pt-BR", "pob" },
                                    { "pt_BR", "pob" },
                                    { "pt-br", "pob" },
                                    { "ptbr", "pob" },
                                    { "por-BR", "pob" },
                                    { "scc", "srp" },
                                    { "scr", "hrv" },
                                    { "Portuguese (Brazil)", "pob" },
                                    { "Portuguese (BR)", "pob" },
                                    { "Português (Brasil)", "pob" },
                                    { "Brazilian", "pob" },
                                    { "Brazilian Portuguese", "pob" },
                                    { "por", "por" },
                                    { "pt", "por" },
                                    { "pt-PT", "por" },
                                    { "Portuguese", "por" },
                                    { "Português", "por" },
                                    { "English", "eng" },
                                    { "SPANISH", "spa" },
                                    { "hr", "hrv" },
                                    { "sr-Latn", "srp" },
                                    { "CY-GB", "wel" },
                                    { "mri", "mao" },
                                    { "French", "fre" },
                                    { "fra", "fre" },
                                    { "en-US", "eng" },
                                    { "Make English subtitles", "Make English subtitles" },
                                    { "Unlisted_Name", "Unlisted_Name" } };
  VidTrack tracks[] = { {.lang = "und-Latn", .name = "Por"}, {.lang = "pt-BR", .forced = 1},
                        {.name = "Brazilian Portuguese"}, {.lang = "eng", .name = "Por"} };
  assert(file_first_track(tracks, 3, "pob") == tracks + 2);
  assert(file_first_track(tracks, 2, "pob") == tracks + 1);
  assert(file_first_track(tracks, 1, "pob") == tracks);
  assert(!find_embedded_sub(tracks + 3, 1, "por"));
  /* Forced subtitles: only a forced track, in the sound's language (its name when it has none), never for "und" */
  VidTrack forced[] = { { .lang = "eng" },
                        { .lang = "spa", .forced = 1 },
                        { .lang = "und", .name = "English", .forced = 1 },
                        { .lang = "pt-PT", .forced = 1 } };
  assert(find_forced_sub(forced, 4, "en") == forced + 2);
  assert(find_forced_sub(forced, 4, "Spanish") == forced + 1);
  assert(find_forced_sub(forced, 4, "pob") == forced + 3);
  assert(!find_forced_sub(forced, 1, "eng"));
  assert(!find_forced_sub(forced, 4, "und") && !find_forced_sub(forced, 4, "") && !find_forced_sub(forced, 4, NULL));
  assert(!find_forced_sub(forced, 4, "fre"));
  /* what only a name says: the signs and songs, a commentary or a forced track after the whole one, wherever it is */
  VidTrack named[] = { { .lang = "eng", .name = "Signs & Songs" },
                       { .lang = "eng", .name = "Commentary by the director" },
                       { .lang = "eng", .name = "Dialogue + Signs" },
                       { .lang = "spa", .name = "Spanish (Forced)" },
                       { .lang = "spa", .name = "Spanish" } };
  assert(find_embedded_sub(named, 5, "eng") == named + 2);
  assert(find_embedded_sub(named, 2, "eng") == named); /* (the only ones there are) */
  assert(find_embedded_sub(named, 5, "spa") == named + 4);
  assert(find_forced_sub(named, 5, "spa") == named + 3 && find_forced_sub(named, 5, "eng") == named);
  /* "Forced" is forced whatever else the name says of its lines; "Non-Forced" is not */
  VidTrack foreign[] = { { .lang = "eng", .name = "Forced (Foreign Dialogue)" }, { .lang = "eng", .name = "English" } };
  assert(find_embedded_sub(foreign, 2, "eng") == foreign + 1 && find_forced_sub(foreign, 2, "eng") == foreign);
  static const char *const whole[] = {
    "English Non-Forced", "English (non forced)", "Not Forced",           "Unforced",
    "Nonforced",          "No forzados",          "VF non forc\xc3\xa9s", "Full + Signs"
  };
  for (size_t i = 0; i < sizeof whole / sizeof *whole; i++) {
    VidTrack t = { .lang = "eng", .name = "" };
    strcpy(t.name, whole[i]);
    assert(!track_is_forced(&t) && !find_forced_sub(&t, 1, "eng"));
    t.forced = 1; /* (the file's own flag is believed) */
    assert(track_is_forced(&t));
  }
  static const char *const part[] = { "Forced",       "English-Forced", "NO Forced",          "Forzados",
                                      "Canon Forced", "Full (Forced)",  "Signs (Non-Forced)", "Non-English Forced",
                                      "S&S" };
  for (size_t i = 0; i < sizeof part / sizeof *part; i++) {
    VidTrack t = { .lang = "eng", .name = "" };
    strcpy(t.name, part[i]);
    assert(track_is_forced(&t));
  }
  /* FRC is forced beside a whole track in its language, else maybe French (Canada) */
  VidTrack frc[] = { { .lang = "eng", .name = "BTM FRC" },
                     { .lang = "eng", .name = "BTM" },
                     { .lang = "eng", .name = "BTM SDH" } };
  assert(find_embedded_sub(frc, 3, "eng") == frc + 1 && find_forced_sub(frc, 3, "eng") == frc);
  assert(find_embedded_sub(frc, 1, "eng") == frc && !find_forced_sub(frc, 1, "eng"));
  VidTrack fr[] = { { .lang = "fre", .name = "FRC" },
                    { .lang = "eng", .name = "Full" },
                    { .lang = "fre", .name = "VFF" } };
  assert(find_embedded_sub(fr, 2, "fre") == fr && !find_forced_sub(fr, 2, "fre")); /* (the only French one) */
  assert(find_embedded_sub(fr, 3, "fre") == fr + 2 && !find_forced_sub(fr, 3, "fre"));
  VidTrack few[] = { { .lang = "eng", .name = "Commentary" }, { .lang = "eng", .name = "FRC" } };
  assert(find_embedded_sub(few, 2, "eng") == few + 1); /* (nothing whole beside it) */
  assert(track_says_frc("[FRC]") && track_says_frc("eng.frc") && !track_says_frc("FRCE") && !track_says_frc("AFRC") &&
         !track_says_frc(""));
  assert(track_is_comment("Director's Commentary") && track_is_comment("English - Audio Description") &&
         track_is_comment("DVS") && track_is_comment("Comentarios del director"));
  static const char *const spoken[] = { "Castellano (AD)",         "AD",
                                        "Español para invidentes", "Descripción de audio",
                                        "Français malvoyants",     "Italiano non vedenti",
                                        "Hörfilmfassung",          "French AD 2.0" };
  static const char *const sounds[] = {
    "Castellano",       "ADN", "CAD", "Adventure", "AD4 5.1", "Ad free (web)", "Español (descripción de sonidos)",
    "Español de España"
  };
  for (size_t i = 0; i < sizeof spoken / sizeof *spoken; i++)
    assert(track_is_comment(spoken[i]));
  for (size_t i = 0; i < sizeof sounds / sizeof *sounds; i++)
    assert(!track_is_comment(sounds[i]));
  assert(track_is_comment("DESCRIPCI\xc3\x93N DE AUDIO") && track_is_comment("Deutsch (H\xc3\x96RFILM)") &&
         track_is_comment("Castellano A.D.") && track_is_comment("English (Visually Impaired)") &&
         track_is_comment("Audiodesc. 2.0") &&
         track_is_comment("Fran\xc3\xa7"
                          "ais Audiovision"));
  assert(!track_is_comment("Castellano (sin AD)") && !track_is_comment("English, no AD") &&
         track_is_comment("Latino AD"));
  assert(!track_is_comment("") && !track_is_comment("English 5.1") && !track_is_comment("Surround (Original)"));
  char buf[64];
  for (size_t i = 0; i < sizeof cases/sizeof cases[0]; i++) {
    assert(!strcmp(subs_lang_canon(cases[i][0],buf,sizeof buf),cases[i][1]));
    assert(subs_lang_match(cases[i][0],cases[i][1]));
  }
  /* a track with no language: what its name says */
  static const char *const titled[][3] = {
    { "", "English", "eng" },
    { "und", "Russian", "rus" },
    { "und-x", "Japanese 5.1", "jpn" },
    { "", "ENG", "eng" },
    { "", "French (Canada)", "fre" },
    { "", "Portuguese (BR)", "pob" },
    { "ger", "English", "ger" },
    { "", "DTS 5.1", "" },
    { "", "Dub", "" },
    { "", "Track 2", "" },
    { "", "Commentary", "" },
    { "", "HE-AAC 2.0", "" },
    { "", "Hi-Res", "" },
    { "", "No dialogue", "" },
    { "", "ES 5.1", "" },
    { "", "es", "spa" },
    { "", "pt-BR", "pob" },
    { "", "", "" },
  };
  for (size_t i = 0; i < sizeof titled / sizeof *titled; i++)
    if (strcmp(subs_track_lang(titled[i][0], titled[i][1]), titled[i][2])) {
      printf("FAILED: %s: %s\n", titled[i][1], subs_track_lang(titled[i][0], titled[i][1]));
      return 1;
    }
  assert(!*subs_track_lang(NULL, NULL));
  assert(!subs_lang_match("pt-BR","por"));
  assert(!subs_lang_match("pt-PT","pob"));
  assert(subs_lang_match("pt-PT",subs_lang_fallback("pob")));
  assert(subs_lang_match("pt_BR",subs_lang_fallback("por")));
  assert(subs_lang_match("Por", subs_lang_fallback("pob")));
  assert(subs_lang_match("Brazilian Portuguese", subs_lang_fallback("por")));
  assert(!subs_lang_fallback("eng"));
  static const char *const near[][2] = { { "nor", "nb-NO" }, { "nob", "no" },  { "nno", "nor" }, { "tgl", "fil" },
                                         { "chi", "cmn" },   { "may", "zsm" }, { "per", "pes" }, { "hrv", "hbs" },
                                         { "srp", "sh" },    { "bos", "HBS" } };
  for (size_t i = 0; i < sizeof near / sizeof *near; i++)
    assert(!subs_lang_match(near[i][0], near[i][1]) && subs_lang_match(near[i][1], subs_lang_fallback(near[i][0])));
  /* Chinese has more than one other code; the rest have one at most */
  const char *chi = "chi", *l = chi;
  static const char *const chinese[] = { "chi", "cmn", "zht", "zhe", "ze", "zhc" };
  for (size_t i = 0; i < 6; i++, l = subs_lang_after(chi, l))
    assert(l && !strcmp(l, chinese[i]));
  assert(!l && !strcmp(subs_lang_after(chinese[0], chinese[0]), "cmn"));
  const char *por = "por", *eng = "eng";
  assert(!strcmp(subs_lang_after(por, por), "pob") && !subs_lang_after(por, "pob") && !subs_lang_after(eng, eng));
  assert(subs_lang_reads("zh", "zht") && subs_lang_reads("chi", "zhe") && subs_lang_reads("chi", "zh-TW"));
  assert(subs_lang_reads("nob", "nor") && subs_lang_reads("en", "eng") && !subs_lang_reads("por", "pob"));
  assert(subs_lang_reads("hr", "hbs") && subs_lang_reads("srp", "sh") && !subs_lang_reads("hrv", "srp"));
  assert(!subs_lang_reads("eng", "zht") && !subs_lang_reads("", "eng") && !subs_lang_reads("eng", ""));
  assert(!subs_lang_match("Make English subtitles","eng"));
  assert(!subs_lang_match("Translate to Portuguese","pob"));
  assert(!subs_lang_match(NULL,"eng"));
  assert(subs_lang_none(NULL) && subs_lang_none("") && subs_lang_none("und") && subs_lang_none("UND-Latn"));
  assert(subs_lang_none("mis") && subs_lang_none("zxx") && !subs_lang_none("unde") && !subs_lang_none("eng"));
  assert(!subs_lang_match("",""));
  assert(!strcmp(subs_sub_name("pt-BR"),"Portuguese (BR)"));
  assert(!strcmp(subs_lang_name("pt-PT"),"Portuguese"));
  assert(!strcmp(subs_sub_name("spl"),"Spanish (LA)"));
  assert(!strcmp(subs_lang_name("sh"), "Serbo-Croatian"));
  assert(!strcmp(subs_lang_name("spl"), "Selepet"));
  assert(!strcmp(subs_sub_name("spn"), "Spanish (EU)") && !strcmp(subs_lang_name("spn"), "Sanapaná"));
  assert(!strcmp(subs_sub_name("zhc"), "Chinese (Cantonese)"));
  assert(!strcmp(subs_lang_name("hr"), "Croatian"));
  assert(!strcmp(subs_lang_name("sr"), "Serbian"));
  assert(!strcmp(subs_lang_iso2("spa"), "es") && !strcmp(subs_lang_iso2("es-ES"), "es"));
  assert(!strcmp(subs_lang_iso2("pob"), "pt") && !strcmp(subs_lang_iso2("ukr"), "uk"));
  assert(!strcmp(subs_lang_iso2("chi"), "zh") && !strcmp(subs_lang_iso2("zho"), "zh"));
  assert(!subs_lang_iso2("zxx") && !subs_lang_iso2("") && !subs_lang_iso2(NULL));
  assert(subs_lang_count() > 7000);
  for (int i = 0; i < subs_lang_count(); i++) {
    const char *name;
    const char *code = subs_lang_option(i, &name);
    assert(*name && (strlen(code) == 2 || strlen(code) == 3));
    assert(!strcmp(subs_lang_canon(code, buf, sizeof buf), code));
  }
  puts("Subtitle language tests passed");
  return 0;
}
