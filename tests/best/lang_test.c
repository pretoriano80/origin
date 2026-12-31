/* The audio-language order of streams (Settings > Audio): how each stream's text fits the wanted languages, and that
   the pick prefers the wanted one. tests/best/lang.sh builds and runs it. */
#include "core/best.h"
#include <stdio.h>
#include <string.h>

const char *T(const char *en) {
  return en;
}
const char *Tn(const char *en, long n) {
  (void)n;
  return en;
}
const char *T1(const char *en, const char *k, const char *v) {
  (void)k;
  (void)v;
  return en;
}
const TvCaps *best_caps(void) {
  return NULL;
}
double best_net_mbps(void) {
  return 0;
}

static int fails;
static Stream mk(const char *name, const char *title) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.name, sizeof s.name, "%s", name);
  snprintf(s.title, sizeof s.title, "%s", title);
  snprintf(s.url, sizeof s.url, "https://x/%s", title);
  return s;
}
static void tier(const char *title, const BestLangs *L, int want) {
  Stream s = mk("Addon", title);
  int got = best_lang_tier(&s, L);
  if (got != want) {
    printf("FAIL tier(\"%s\", %s/%s) = %d, want %d\n", title, L->pri, L->fb, got, want);
    fails++;
  }
}
/* "Sources in these languages only": 1 when the stream is hidden for the chosen codes */
static void hidden(const char *title, const char *const *codes, int n, int want) {
  Stream s = mk("Addon", title);
  int got = best_audio_hidden(&s, codes, n);
  if (got != want) {
    printf("FAIL hidden(\"%s\", %s...) = %d, want %d\n", title, codes[0], got, want);
    fails++;
  }
}
static void only_tests(void) {
  const char *es[] = { "spa" }, *esen[] = { "spa", "eng" }, *none[] = { "xyz" }, *br[] = { "pob" };
  hidden("Movie 2024 1080p BluRay ENG DTS", es, 1, 1);
  hidden("Movie 2024 1080p BluRay English", es, 1, 1);
  hidden("Movie 2024 1080p BluRay Castellano", es, 1, 0);
  hidden("Movie 2024 1080p WEB-DL Latino DD5.1", es, 1, 0);
  hidden("Movie 2024 1080p WEB-DL Spanish", es, 1, 0);
  hidden("Movie 2024 1080p \xf0\x9f\x87\xaa\xf0\x9f\x87\xb8", es, 1, 0); /* the flag */
  hidden("Movie 2024 1080p \xf0\x9f\x87\xac\xf0\x9f\x87\xa7", es, 1, 1);
  hidden("Movie 2024 1080p \xe2\x9c\x93 ES \xc2\xb7 SUB (EN)", es, 1, 0);
  hidden("Movie 2024 1080p \xe2\x9c\x93 EN \xc2\xb7 SUB (ES)", es, 1, 1); /* Spanish only as subtitles */
  hidden("Movie 2024 1080p English Spanish subs", es, 1, 1); /* "Spanish subs" are subtitles */
  hidden("Movie 2024 1080p ENG SUB ESP", es, 1, 0); /* "ENG SUB" reads as subtitles too: no audio named, kept */
  hidden("Movie 2024 1080p Spanish English", es, 1, 0); /* names a chosen one beside another */
  hidden("Movie 2024 1080p BluRay x264", es, 1, 0); /* names no language: kept */
  hidden("Movie 2024 1080p MULTI", es, 1, 0);
  hidden("Movie 2024 1080p MULTI FRENCH ENGLISH", es, 1, 0); /* multi audio: tracks rarely listed, kept */
  hidden("Movie 2024 1080p Dual Audio", es, 1, 0);
  hidden("Movie 2024 1080p Russian Dub", es, 1, 1);
  hidden("Movie 2024 1080p ENG", esen, 2, 0); /* English chosen too */
  hidden("Movie 2024 1080p French", esen, 2, 1);
  hidden("Movie 2024 1080p ENG", none, 1, 0); /* only unknown codes: no filter */
  hidden("Movie 2024 1080p Portuguese", br, 1, 0); /* Brazilian counts as Portuguese */
  hidden("Movie 2024 1080p ENG", br, 1, 1);
  hidden("Movie 2024 1080p ENG", es, 0, 0); /* nothing chosen: no filter */
}
/* names of films with a language in them, subtitles beside the sound, and the short tags of releases */
static void names_tests(void) {
  BestLangs en = { "eng", "", "" }, es = { "spa", "", "" }, fr = { "fre", "", "" }, it = { "ita", "", "" },
            pl = { "pol", "", "" }, hi = { "hin", "", "" }, pt = { "por", "", "" }, sv = { "swe", "", "" },
            de = { "ger", "", "" };
  const char *onlyEn[] = { "eng" }, *onlyEs[] = { "spa" };
#define F_GB "\xf0\x9f\x87\xac\xf0\x9f\x87\xa7"
#define F_JP "\xf0\x9f\x87\xaf\xf0\x9f\x87\xb5"
#define F_FR "\xf0\x9f\x87\xab\xf0\x9f\x87\xb7"
#define F_ES "\xf0\x9f\x87\xaa\xf0\x9f\x87\xb8"
#define F_RU "\xf0\x9f\x87\xb7\xf0\x9f\x87\xba"
#define F_US "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8"
#define MEMO "\xf0\x9f\x93\x9d"
  hidden("The.Italian.Job.2003.1080p.BluRay.x264.DTS-FGT", onlyEn, 1, 0);
  hidden("Russian.Doll.S01E01.1080p.NF.WEB-DL", onlyEn, 1, 0);
  hidden("My.Big.Fat.Greek.Wedding.2002.1080p", onlyEn, 1, 0);
  hidden("The.English.Patient.1996.1080p.BluRay", onlyEs, 1, 0);
  tier("The.Italian.Job.2003.1080p.BluRay.x264", &it, 2);
  tier("The.Italian.Job.2003.ITA.AC3.1080p", &it, 0);
  tier("The.Italian.Job.2003.iTALiAN.1080p", &it, 0);
  tier("The Danish Girl 1x02 French", &fr, 0);
  tier("Dune Spanish Dub 2021 1080p", &es, 0); /* said of the sound */
  tier("[Hindi] Pushpa 2024 1080p", &hi, 0);
  tier("Spanish 2024 1080p", &es, 0); /* nothing else before the year */
  tier("1080p | Spanish 2024", &es, 0);
  tier("Spanish 1080p", &es, 0); /* no year: as before */
  /* subtitles on a line without a label */
  tier("Movie 2024\n" F_GB " / " F_JP " Subs / " F_FR " / " F_ES, &fr, 2);
  tier("Movie 2024\n" F_GB " / " F_JP " Subs / " F_FR " / " F_ES, &en, 0);
  tier("Movie 2024\nLanguages: English, Japanese | Subtitles: English, French, Spanish", &fr, 2);
  tier("Movie 2024\n\xf0\x9f\x8c\x8e English" MEMO " French | Spanish", &fr, 2);
  tier("Movie 2024\n\xf0\x9f\x8c\x90 " F_GB MEMO " " F_FR " / " F_ES, &es, 2);
  tier("Movie 2024\n\xf0\x9f\x94\x8a 5.1 \xf0\x9f\x97\xa3\xef\xb8\x8f " F_GB MEMO " " F_FR, &fr, 2);
  tier(MEMO " Movie 2024 French", &fr, 0); /* the mark of a line, not of subtitles */
  hidden("Movie 2024 English Multi-Subs", onlyEs, 1, 1);
  hidden("Movie 2024 English Multi", onlyEs, 1, 0);
  hidden("Dune.2021.German.DL.1080p.BluRay", onlyEn, 1, 0); /* two languages */
  hidden("Dune.2021.German.1080p.WEB-DL", onlyEn, 1, 1);
  /* short tags */
  tier("Barbie.2023.1080p.WEB-DL.LAT", &es, 0);
  tier("Barbie.2023.1080p.Dual-Lat", &es, 0);
  tier("Barbie.2023.1080p.BluRay.CAST.x265", &es, 0);
  tier("Barbie.2023.1080p.WEB-DL.es-419", &es, 0);
  tier("CAST.Away.2000.1080p", &es, 2);
  tier("Barbie.2023.1080p.x264-CAST", &es, 2); /* a group */
  tier("Diuna.2021.PL.1080p.BluRay", &pl, 0);
  tier("Diuna.2021.PLDUB.1080p.BluRay", &pl, 0);
  tier("Diuna.2021.1080p.NAPISY.PL", &pl, 2); /* subtitles */
  tier("Diuna.2021.1080p.SUB.PL", &pl, 2);
  tier("Dune.2021.MULTi.VF2.1080p", &fr, 0);
  tier("Dune.2021.1080p.2xRus.Eng", &(BestLangs){ "rus", "", "" }, 0);
  tier("Duna.2021.1080p.PT-BR.EN", &pt, 0);
  tier("Duna.2021.1080p.PT-BR.EN", &en, 0);
  /* a release's language right before the year, the season or the episode */
  tier("13.Assassins.German.2010.DL.1080p.BluRay.x264-GRP", &de, 0);
  tier("127.Hours.GERMAN.2010.DL.PAL.DVDR-OldsMan", &de, 0);
  tier("1978.German.DL.2024.AC3.BDRip.x264-TM", &de, 0);
  tier("Show.German.S01E02.1080p.WEB", &de, 0);
  tier("Leo Tamil Hindi (2023) HDRip", &hi, 0);
  tier("Parasite KOREAN 2019 1080p", &(BestLangs){ "kor", "", "" }, 0);
  hidden("13.Assassins.German.2010.AC3.DVDRip", onlyEn, 1, 1);
  hidden("Russian.Doll.S01.1080p.NF.WEB-DL", onlyEn, 1, 0); /* a season, no year */
  /* a year after the resolution, or a size, ends no title */
  tier("Film 1080p Hindi 2048 MB", &hi, 0);
  tier("Film Hindi 2048 MB", &hi, 0);
  tier("Film Hindi + English 5.1 WEB-DL 1080p 2023", &hi, 0);
  /* words of other languages for subtitles, and lists after them */
  tier("Film.2024.1080p.WEB-DL.CZ.titulky.mkv", &(BestLangs){ "cze", "", "" }, 2);
  tier("Film.2024.1080p.WEB-DL.CZ.mkv", &(BestLangs){ "cze", "", "" }, 0);
  tier("Film 2024 1080p Leg PT-BR", &pt, 2);
  tier("Film.2024.1080p.SUBTITULADO.LAT", &es, 2);
  tier("Film 2024 1080p Subs en-US, pt-BR", &pt, 2);
  BestLangs nl = { "dut", "", "" };
  tier("Film 2024 1080p\nOndertitels: NL, EN", &nl, 2);
  tier("Film 2024 1080p\nOndertiteling: NL", &nl, 2);
  tier("Film 2024 1080p\nAudio (2): English, German / Subs (4): Dutch, French", &nl, 2);
  tier("Film 2024 1080p\nAudio (2): English, Dutch / Subs (1): German", &nl, 0);
  tier("Film 2024 1080p\nSubtitles (3): German, Dutch", &nl, 2);
  tier("Film 2024 1080p (Multi-Subs, en-US, pt-BR, es-419)", &pt, 2);
  tier("Film 2024 1080p (Multi-Subs, en-US, pt-BR, es-419)", &es, 2);
  tier("Film.2024.ORIGINAL.CAST.1080p", &es, 2);
  /* the sound named after the subtitles, and signs that are not theirs */
  tier("Film 2024\n\xf0\x9f\x92\xbe 2 GB | Subs: EN | Audio: French", &fr, 0);
  tier("Film 2024\n\xf0\x9f\x92\xbe 2 GB | Subs: French | Audio: EN", &fr, 2);
  tier("Film 2024 " F_GB " \xf0\x9f\x92\xac " F_ES " \xf0\x9f\x94\x8a " F_FR, &fr, 0);
  tier("Film 2024 " F_GB " \xf0\x9f\x92\xac " F_ES " \xf0\x9f\x94\x8a " F_FR, &es, 3);
  tier("Movie, Sub Italian, Audio French", &fr, 0);
  tier("Show S01E01 1080p Subtitles: English, pt-BR, es-ES", &pt, 2);
  tier("1080p " MEMO " Film.2024.FRENCH.1080p.WEB.mkv", &fr, 0);
  tier("\xd0\x94\xd0\xbe\xd0\xbc Sub (2020) Russian Dub", &(BestLangs){ "rus", "", "" }, 0);
  /* flags without a space between them */
  tier("Movie 2024 " F_GB F_RU, &pt, 2);
  tier("Movie 2024 " F_US F_ES, &sv, 2);
  tier("Movie 2024 " F_US F_ES, &es, 0);
  /* a dub named before the year or the episode, with the release's own words after it */
  const BestLangs po = { "pol", "", "" }, cz = { "cze", "", "" };
  tier("Film.Lektor.PL.2019.1080p.WEB-DL.x264", &po, 0);
  tier("Serial.Lektor.PL.S01E01.1080p.WEB-DL", &po, 0);
  tier("Film Napisy Lektor PL 2019", &po, 0);
  tier("Vetrelec Dabing CZ 2017 1080p", &cz, 0);
  tier("Joker.TRUEFRENCH.BDRip.XviD.2019", &fr, 0);
  tier("Joker FRENCH HDRiP 2019", &fr, 0);
  tier("Pelicula Castellano HDRip 2019", &es, 0);
  tier("La Casa Latino T1 S01E01 1080p", &es, 0);
  tier("Castellano - La Casa (2019) 1080p", &es, 0);
  tier("Latino - La Casa S01E01", &es, 0);
  tier("Film Italiano HDTVMux S01E01", &it, 0);
  tier("Un Espa\xc3\xb1ol en Par\xc3\xads 2019 1080p", &es, 2); /* a title, with its accent */
  tier("El Franc\xc3\xa9s que vino 2015 1080p", &fr, 2);
  /* "VOSE" beside a dub: both are there; joined names after "Subs" are the subtitles' */
  tier("Film 2024 1080p Castellano VOSE", &es, 0);
  tier("Film 2024 1080p [Castellano][VOSE]", &es, 0);
  tier("Film 2024 1080p VOSE [ESP]", &es, 2);
  tier("Film 2024 1080p VO Subs Esp-Ing", &es, 2);
  tier("Film 2024 1080p Subs Eng CAST 5.1", &es, 0); /* the list of subtitles is over: this is the sound */
  tier("Film.2024.1080p.Sub.ESP.CAST.DTS.5.1", &es, 0);
  tier("Film 2024 1080p Subs Eng CAST DD5.1", &es, 0);
  tier("Film 2024 1080p Subs CAST 5.1", &es, 2);
  tier("Film 2024 1080p VO Subs Eng CAST", &es, 2);
  tier("Film 2024 1080p VO Subs Eng-CAST 5.1", &es, 2);
  tier("Film 2024 1080p Subs: Esp-Ing", &es, 2);
  tier("Film 2024 1080p Sub Eng-Esp", &es, 2);
  tier("Film 2024 1080p Lat-Cas", &es, 0);
}
int main(void) {
  only_tests();
  names_tests();
  BestLangs kor = { "kor", "eng", "" }, hin = { "hin", "", "" }, tel = { "tel", "hin", "" }, off = { "", "", "" };
  /* Force original language on a Korean film, English the default */
  tier("Parasite 2019 1080p KOR WEB-DL", &kor, 0);
  tier("Parasite 2019 1080p Korean DDP5.1", &kor, 0);
  tier("Parasite 2019 1080p ENG Dub", &kor, 1);
  tier("Parasite 2019 1080p BluRay x264", &kor, 2); /* none named: the original */
  tier("Parasite 2019 1080p MULTI", &kor, 2);
  tier("Parasite 2019 1080p Russian Dub", &kor, 3);
  tier("Parasite 2019 1080p \xf0\x9f\x87\xb0\xf0\x9f\x87\xb7", &kor, 0); /* the flag */
  /* Hindi the default */
  tier("Movie 2024 1080p Hindi DD5.1", &hin, 0);
  tier("Movie 2024 1080p [Hindi + English]", &hin, 0);
  tier("Movie 2024 1080p English", &hin, 2);
  tier("Movie 2024 1080p Tamil", &hin, 3);
  /* subtitles are not the sound */
  tier("Movie 2024 1080p English Hindi Subs", &hin, 2);
  tier("Movie 2024 1080p English ESub Hindi", &hin, 2);
  tier("Movie 2024 1080p Tamil Subtitles", &tel, 2);
  /* Indian languages by name; the India flag is Hindi only when no other is named */
  tier("RRR 2022 1080p Telugu", &tel, 0);
  tier("RRR 2022 1080p Hindi", &tel, 1);
  tier("RRR 2022 1080p Telugu \xf0\x9f\x87\xae\xf0\x9f\x87\xb3", &tel, 0);
  tier("RRR 2022 1080p Malayalam \xf0\x9f\x87\xae\xf0\x9f\x87\xb3", &tel, 3);
  tier("RRR 2022 1080p \xf0\x9f\x87\xae\xf0\x9f\x87\xb3", &tel, 1);
  tier("Hotel Mumbai 2018 1080p", &tel, 2); /* "tel" in a word is no Telugu */
  /* two-letter codes, as addons list them */
  tier("Parasite 1080P Remux \xe2\x9c\x93 KO \xc2\xb7 SUB (EN)", &kor, 0); /* SELection's own words */
  tier("Parasite 1080P \xe2\x9c\x93 EN \xc2\xb7 SUB (KO)", &kor, 1);
  tier("Movie 1080p \xf0\x9f\x97\xa3 HI | TA | TE", &tel, 0);
  tier("Movie 1080p EN / HI", &hin, 0); /* beside another code */
  tier("Movie 1080p SUB EN \xc2\xb7 HI", &hin, 2); /* subtitles */
  tier("Movie 1080p \xe2\x9c\x93 RU \xc2\xb7 SUB (KO)", &kor, 3);
  tier("IT 2017 1080p BluRay", &kor, 2); /* a name, not Italian */
  tier("Say HI to the Movie 1080p", &hin, 2);
  tier("IT \xc2\xb7 2017 1080p", &kor, 2); /* a separator alone isn't a list */
  /* lines an addon labels (AIOStreams in Nuvio): the audio line says the sound, the subtitle line only the subtitles */
  BestLangs br = { "pob", "", "" }, brEs = { "pob", "spa", "" };
#define BR "\xf0\x9f\x87\xa7\xf0\x9f\x87\xb7"
#define GB "\xf0\x9f\x87\xac\xf0\x9f\x87\xa7"
#define DOT " \xc2\xb7 "
  tier("Filme 2024\n4K" DOT "DUBLADO\n\xc3\x81udio" DOT BR " " GB, &br, 0);
  tier("Filme 2024\n4K" DOT "LEGENDADO\n\xc3\x81udio" DOT GB
       " \xf0\x9f\x87\xaa\xf0\x9f\x87\xb8 \xf0\x9f\x87\xab\xf0\x9f\x87\xb7 "
       "\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa \xf0\x9f\x87\xae\xf0\x9f\x87\xb9\nLegendas" DOT "pt-BR" DOT "en" DOT "es",
       &br, 2); /* English audio, Portuguese subtitles */
  tier("Filme 2024\n4K" DOT "LEGENDADO\n\xc3\x81udio" DOT GB " \xf0\x9f\x87\xaa\xf0\x9f\x87\xb8\nLegendas" DOT "pt-BR",
       &brEs, 1);
  tier("Filme 2024 4K\nAudio: " GB "\nSubtitles: " BR " " GB, &br, 2); /* the flag only among the subtitles */
  tier("Filme 2024 4K Russian\n\xf0\x9f\x92\xac " BR, &br, 3);
  tier("Filme 2024 4K\nLegendas" DOT BR, &br, 2); /* subtitles only: none named */
  tier("Filme 2024\n\xc3\x81udio" DOT "pt-BR" DOT "en", &br, 0); /* codes in either case on a labelled line */
  tier("Filme 2024\nAudio: DDP 5.1 Atmos\n" BR " " GB, &br, 0); /* an audio line naming no language: the rest counts */
  tier("Filme 2024 4K" DOT "DUBLADO", &br, 0); /* no audio line: the release word */
  tier("Filme 2024 4K" DOT "LEGENDADO " BR, &br, 2); /* subtitled: its flag is the subtitles' */
  tier("Filme 2024 1080p " BR " " GB, &br, 0); /* no labels: flags as before */
  tier("Sub Zero 2024 1080p " BR, &br, 0); /* a title, not a label */
  {
    BestLangs es = { "spa", "", "" }, pt = { "por", "", "" }, de = { "ger", "", "" }, no = { "nor", "", "" };
    /* subtitles on the audio line are subtitles: English audio, not Spanish */
    tier("Movie 2024\n\xf0\x9f\x94\x8a EN" DOT "SUB (ES)", &es, 2);
    tier("Movie 2024\n\xf0\x9f\x97\xa3 EN | \xf0\x9f\x92\xac ES", &es, 2);
    tier("Movie 2024\nAudio: EN | Subs: ES", &es, 2);
    /* a two-letter word of a sentence is no code */
    tier("Filme 2024\n\xc3\x81udio: Portugu\xc3\xaas de Portugal", &pt, 0);
    tier("Filme 2024\n\xc3\x81udio: Portugu\xc3\xaas de Portugal", &de, 3); /* no German */
    tier("Movie 2024\nAudio: Latino, pista de 5.1", &es, 0);
    tier("Movie 2024\nAudio: Latino, pista de 5.1", &de, 3);
    tier("Movie 2024\nAudio: no info", &no, 2);
    tier("Movie 2024\nAudio: es-AR", &es, 0);
  }
  {
    const char *pob[] = { "pob" };
    hidden("Filme 2024\n4K" DOT "LEGENDADO\n\xc3\x81udio" DOT GB "\nLegendas" DOT "pt-BR" DOT BR, pob, 1, 1);
    hidden("Filme 2024\n4K" DOT "DUBLADO\n\xc3\x81udio" DOT BR " " GB, pob, 1, 0);
  }
  /* Auto audio track off: no order */
  tier("Parasite KOR", &off, 2);
  tier("Parasite Russian", &off, 2);
  if (!best_lang_known("tam") || !best_lang_known("pob") || best_lang_known("xyz") || best_lang_known("")) {
    printf("FAIL best_lang_known\n");
    fails++;
  }
  /* the Sources-only picker lists a code only if it is known: the ones it offers all are */
  static const char *const offered[] = { "eng", "ara", "fre", "spa", "ger", "ita", "por", "pob", "rus", "tur", "pol", "dut",
                                         "swe", "heb", "hin", "tam", "tel", "mal", "kan", "ben", "mar", "pan", "jpn", "kor", "chi" };
  for (size_t i = 0; i < sizeof offered / sizeof *offered; i++)
    if (!best_lang_known(offered[i])) {
      printf("FAIL picker language %s not known\n", offered[i]);
      fails++;
    }
  /* as the addons write them: codes behind a globe, small capitals, an ear, a dancer, other flags; a globe for several
   */
  static const struct {
    const char *name, *title, *lang;
    int tier;
  } SAID[] = {
    { "Easynews++", "Movie 2024 1080p WEB-DL\n\xf0\x9f\x8c\x90 dut", "dut", 0 },
    { "Easynews++", "Movie 2024 1080p WEB-DL\n\xf0\x9f\x8c\x90 eng, dan", "dan", 0 },
    { "Easynews++", "Movie 2024 1080p WEB-DL\n\xf0\x9f\x8c\x90 dan", "dut", 3 },
    { "Addon", "The Dan and Fin Movie 2024 1080p WEB-DL", "dan", 2 },
    { "Addon",
      "Movie 2024 1080p \xe2\x9c\x93 \xe1\xb4\x87\xc9\xb4 \xc2\xb7 \xd2\x93\xca\x80 \xc2\xb7 s\xe1\xb4\x9c\xca\x99 "
      "(\xe1\xb4\x87s)",
      "fre", 0 },
    { "Addon", "Movie 2024 1080p \xe2\x9c\x93 \xd2\x93\xca\x80 \xc2\xb7 s\xe1\xb4\x9c\xca\x99 (\xe1\xb4\x87s)", "spa",
      3 },
    { "Addon", "Movie 2024 1080p \xe2\x9c\x93 \xe1\xb4\x87s", "spa", 0 },
    { "Addon", "Movie 2024 1080p \xe2\x9b\xbf \xd2\x93\xca\x80", "fre", 0 },
    { "ORION",
      "Movie 2024 1080p \xf0\x9f\x91\x82"
      "EN FR ES",
      "spa", 0 },
    { "ORION",
      "Movie 2024 1080p \xf0\x9f\x91\x82"
      "FR IT",
      "spa", 3 },
    { "Comet", "Movie 2024 1080p \xf0\x9f\x92\x83\xf0\x9f\x8f\xbb", "spa", 0 },
    { "Jackettio", "Movie 2024 1080p \xf0\x9f\x87\xa6\xf0\x9f\x87\xaa", "ara", 0 },
    { "Torrentio", "Movie 2024 1080p \xf0\x9f\x87\xb9\xf0\x9f\x87\xbc", "chi", 0 },
    /* two languages in one run of tags: neither alone */
    /* Spanish sites and trackers */
    { "Addon", "Film 2023 BDRip 1080p Espa\xc3\xb1ol Ingl\xc3\xa9s AC3 5.1", "spa", 0 },
    { "Addon", "Film 2023 BDRip 1080p Espa\xc3\xb1ol Ingl\xc3\xa9s AC3 5.1", "eng", 0 },
    { "Addon", "Film 2023 ESPA\xc3\x91OL", "spa", 0 },
    { "Addon", "Film 2024 1080p WEB-DL Cast-Ing", "spa", 0 },
    { "Addon", "Film 2024 1080p WEB-DL Cast-Ing", "eng", 0 },
    { "Addon", "Film 1080p WEB-DL Cast/Ing", "spa", 0 },
    { "Addon", "Film.S03E01.1080p.WEB-DL.Lat-Ing", "spa", 0 },
    { "Addon", "Film 2024 1080p [Cast]", "spa", 0 },
    { "Addon", "Film 2019 1080p [ES] Subs", "spa", 2 },
    { "Addon", "Film 2019 1080p Eng-Esp Subs", "spa", 2 },
    { "Addon", "Film 2019 1080p Subs Esp-Eng", "spa", 2 },
    { "Addon", "Film 2019 1080p [ES] WEB-DL", "spa", 0 },
    { "Addon", "Pelicula Latino 5.1 2019 1080p", "spa", 0 },
    { "Addon", "Pelicula Latino DD 2019 1080p", "spa", 0 },
    { "Addon", "Film Italiano AC3 5.1 2019 1080p", "ita", 0 },
    { "Addon", "Film 1080p WEB-DL (ES)", "spa", 0 },
    { "Addon", "Film.2023.1080p.WEB-DL.ES-EN.x264.mkv", "spa", 0 },
    { "Addon", "Film.2023.1080p.WEB-DL.ES-EN.x264.mkv", "eng", 0 },
    { "Addon", "Film 2024 1080p Castellano-Catal\xc3\xa1n", "spa", 0 },
    { "Addon", "Film 2024 1080p Catal\xc3\xa1n", "spa", 3 },
    { "Addon", "Film 2024 1080p Catal\xc3\xa0", "cat", 0 },
    { "Addon", "Film 2024 1080p Gallego", "spa", 3 },
    { "Addon", "Film 2024 1080p Euskera", "spa", 3 },
    { "Addon", "Film 2024 1080p Ingl\xc3\xa9s", "spa", 2 },
    { "Addon", "Film 2024 1080p VOSE Castellano", "spa", 2 },
    { "Addon", "Film 2024 1080p Subt\xc3\xadtulos en Espa\xc3\xb1ol", "spa", 2 },
    { "Addon", "Film 2024 1080p Subs Espa\xc3\xb1ol", "spa", 2 },
    { "Addon", "Film S03E01 1080p\nDual Audio / \xf0\x9f\x87\xac\xf0\x9f\x87\xa7 / \xf0\x9f\x87\xaa\xf0\x9f\x87\xb8",
      "spa", 0 },
    { "Addon", "The Latino List 2011 1080p WEB-DL", "spa", 2 },
    { "Addon", "Un italiano en Madrid 2015 1080p WEB-DL", "ita", 2 },
    { "Addon", "Dune Castellano 2024 1080p", "spa", 0 },
    { "Addon", "Cast.Away.2000.1080p.BluRay.x264-GRP.mkv", "spa", 2 },
    { "Addon",
      "Film 2024 1080p Fran\xc3\xa7"
      "ais",
      "fre", 0 },
    { "Addon", "Film 2024 1080p HI-FI", "hin", 2 },
    { "Addon", "Film (1977)(CZ/EN)[1080p]", "eng", 0 },
    { "Addon", "Film (1977)(CZ/SK/EN)[1080p]", "eng", 0 },
    { "Addon", "Film 1977 1080p CZ, EN", "eng", 0 },
    { "Addon", "Film 1977 1080p EN+CZ", "eng", 0 },
    { "Addon", "Film 1977 1080p [EN][LAT]", "eng", 0 },
    { "Addon", "Film 1977 1080p en-US, pt-BR", "eng", 0 },
    { "Addon", "Film 1977 1080p es-419, en-US", "eng", 0 },
    { "Addon", "Film 1977 1080p CZ x264", "eng", 3 },
    { "Addon", "Film 1977 1080p CZ WEB-DL", "cze", 0 },
    /* a dub's language with words between it and the year, and titles that hold a language's name */
    { "Addon", "Film.German.AC3D.DL.2010.1080p.BluRay", "eng", 3 },
    { "Addon", "Film.German.DTS.DL.2010.1080p.BluRay", "ger", 0 },
    { "Addon", "Film.FRENCH.EXTENDED.2010.1080p", "fre", 0 },
    { "Addon", "Les.Choristes.FRENCH.DVDRip.2004", "fre", 0 },
    { "Addon", "Film Name Hindi Full Movie 2019 1080p", "hin", 0 },
    { "Addon", "Show Hindi Complete Season 1 S01E01 1080p", "hin", 0 },
    { "Addon", "Show.German.NF.WEB-DL.S01E01.1080p", "ger", 0 },
    { "Addon", "Film.German.WEB-DL.2023.1080p", "ger", 0 },
    { "Addon", "Show Hindi AMZN WEB-DL S01E01 1080p", "hin", 0 },
    { "Addon", "Film Hindi HQ HDRip (2024) 720p", "hin", 0 },
    { "Addon", "Leo Tamil PreDVD (2023) 720p", "tam", 0 },
    { "Addon", "Film.Hindi.4K.2024", "hin", 0 },
    { "Addon", "Film.Hindi.CAMRip.2024.720p", "hin", 0 },
    { "Addon", "Film.German.DL.Atmos.2019.1080p", "ger", 0 },
    { "Addon", "The.Italian.Job.Extended.2003.1080p", "eng", 2 },
    { "Addon", "The.French.Connection.REMASTERED.1971.1080p", "eng", 2 },
    { "WebStreamr \xf0\x9f\x8c\x90 \xf0\x9f\x87\xa9\xf0\x9f\x87\xaa 1080p", "Movie", "ita", 2 },
    { "Comet", "Movie 2024 1080p \xf0\x9f\x8c\x8e/\xf0\x9f\x87\xab\xf0\x9f\x87\xb7", "spa", 2 },
    { "Addon", "Movie 2024 1080p\n\xf0\x9f\x8c\x90 \xf0\x9f\x87\xab\xf0\x9f\x87\xb7", "spa", 3 },
  };
  for (size_t i = 0; i < sizeof SAID / sizeof *SAID; i++) {
    Stream s = mk(SAID[i].name, SAID[i].title);
    BestLangs L = { "", "", "" };
    snprintf(L.pri, sizeof L.pri, "%s", SAID[i].lang);
    int got = best_lang_tier(&s, &L);
    if (got != SAID[i].tier) {
      printf("FAIL said %zu (%s): %d, want %d\n", i, SAID[i].lang, got, SAID[i].tier);
      fails++;
    }
  }
  /* the pick: same quality, the wanted language wins */
  Stream a = mk("Addon", "Parasite 2019 1080p WEB-DL ENG"), b = mk("Addon", "Parasite 2019 1080p WEB-DL KOR");
  const Stream *l[2] = { &a, &b };
  const Stream *p = best_pick_l(l, 2, 130, NULL, 100, NULL, &kor);
  if (p != &b) {
    printf("FAIL pick: %s\n", p ? p->title : "none");
    fails++;
  }
  p = best_pick_l(l, 2, 130, NULL, 100, NULL, &hin);
  if (p != &a) { /* English beats a language named that isn't wanted */
    printf("FAIL pick hin: %s\n", p ? p->title : "none");
    fails++;
  }
  /* the subtitle line's language is the wanted subtitles' */
  BestLangs enEs = { "eng", "", "spa" };
  Stream c = mk("Addon", "Movie 2024 1080p WEB-DL\nAudio: EN"),
         d = mk("Addon", "Movie 2024 1080p WEB-DL\nAudio: EN\nSubtitles: ES");
  const Stream *cd[2] = { &c, &d };
  p = best_pick_l(cd, 2, 130, NULL, 100, NULL, &enEs);
  if (p != &d) {
    printf("FAIL pick subs: %s\n", p ? p->title : "none");
    fails++;
  }
  printf(fails ? "%d failed\n" : "all passed\n", fails);
  return fails != 0;
}
