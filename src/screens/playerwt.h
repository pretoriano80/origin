/* WeTrakr in the player: what plays is told to it (start, pause, seek, stop). A part of screens/player.c, included there
   once. Its state is not in P, so another source of the same title goes on as the same playback */
static struct {
  uint64_t id; /* this playback; 0 none */
  int state; /* 0 not started, 1 playing, 2 paused */
  double seekDue, seekUntil, seekTo; /* a seek is told once the picture is there */
  uint64_t seekId;
  int seekLogged;
} wt;
static void wetrakr_seeked(double to) {
  if (wt.state != 1 || !wt.id)
    return;
  wt.seekTo = to;
  wt.seekDue = now_() + 0.5;
  wt.seekUntil = now_() + 12.0;
  wt.seekId = wt.id;
  wt.seekLogged = 0;
}
/* WeTrakr metadata resolution is deliberately local and non-blocking. Catalogue IDs are
 * authoritative; optional metadata fields and the cached anime map only add identifiers. */
static long long wetrakr_id_number(const char *s, const char *prefix) {
  size_t n = strlen(prefix);
  if (!s || strncmp(s, prefix, n)) return 0;
  s += n;
  if (!*s) return 0;
  long long v = 0;
  while (*s && *s != ':') {
    if (*s < '0' || *s > '9') return 0;
    if (v > 900000000000000000LL / 10) return 0;
    v = v * 10 + (*s - '0');
    s++;
  }
  return v > 0 ? v : 0; /* anime video IDs may append :episode after the catalogue ID */
}
static long long wetrakr_meta_id(const cJSON *meta, const char *key) {
  const cJSON *v = meta ? cJSON_GetObjectItemCaseSensitive(meta, key) : NULL;
  if (cJSON_IsNumber(v) && v->valuedouble > 0 && v->valuedouble <= 900000000000000000.0)
    return (long long)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring) {
    const char *q = v->valuestring;
    long long n = 0;
    if (!*q) return 0;
    for (; *q; q++) {
      if (*q < '0' || *q > '9') return 0;
      if (n > 900000000000000000LL / 10) return 0;
      n = n * 10 + (*q - '0');
    }
    return n;
  }
  return 0;
}
static void wetrakr_resolve_media(WetrakrMedia *m, char imdb[32]) {
  memset(m, 0, sizeof *m);
  imdb[0] = 0;
  if (P.isTrailer || !P.id[0] || (!strcmp(P.type, "other"))) return;
  if (!strcmp(P.type, "movie")) m->type = WETRAKR_MEDIA_MOVIE;
  else if (episodic()) m->type = WETRAKR_MEDIA_EPISODE;
  else return;

  /* IMDb IDs may be followed by an episode suffix in Origin's video IDs. */
  const char *id = P.id;
  const char *colon = strchr(id, ':');
  size_t idlen = colon ? (size_t)(colon - id) : strlen(id);
  if (idlen > 2 && idlen < 32 && !strncmp(id, "tt", 2)) {
    int ok = 1;
    for (size_t i = 2; i < idlen; i++) if (id[i] < '0' || id[i] > '9') ok = 0;
    if (ok) { memcpy(imdb, id, idlen); imdb[idlen] = 0; }
  }
  if (!imdb[0]) {
    const char *x = js_str(P.meta, "imdb_id", "");
    if (!*x) x = js_str(P.meta, "imdb", "");
    size_t n = strcspn(x, ":");
    if (n > 2 && n < 32 && !strncmp(x, "tt", 2)) {
      int ok = 1;
      for (size_t i = 2; i < n; i++) if (x[i] < '0' || x[i] > '9') ok = 0;
      if (ok) { memcpy(imdb, x, n); imdb[n] = 0; }
    }
  }
  m->imdb = imdb[0] ? imdb : NULL;
  m->tmdb = wetrakr_id_number(P.id, "tmdb:");
  m->tvdb = wetrakr_id_number(P.id, "tvdb:");
  m->myanimelist = wetrakr_id_number(P.id, "mal:");
  if (!m->myanimelist) m->myanimelist = wetrakr_id_number(P.id, "myanimelist:");
  m->anilist = wetrakr_id_number(P.id, "anilist:");
  m->kitsu = wetrakr_id_number(P.id, "kitsu:");
  m->anidb = wetrakr_id_number(P.id, "anidb:");

  if (P.meta) {
    const cJSON *ids = js_obj(P.meta, "ids");
    if (!m->tmdb) m->tmdb = wetrakr_meta_id(P.meta, "tmdb_id");
    if (!m->tvdb) m->tvdb = wetrakr_meta_id(P.meta, "tvdb_id");
    if (!m->trakt) m->trakt = wetrakr_meta_id(P.meta, "trakt_id");
    if (!m->simkl) m->simkl = wetrakr_meta_id(P.meta, "simkl_id");
    if (!m->myanimelist) m->myanimelist = wetrakr_meta_id(P.meta, "myanimelist_id");
    if (!m->myanimelist) m->myanimelist = wetrakr_meta_id(P.meta, "mal_id");
    if (!m->anilist) m->anilist = wetrakr_meta_id(P.meta, "anilist_id");
    if (!m->kitsu) m->kitsu = wetrakr_meta_id(P.meta, "kitsu_id");
    if (!m->anidb) m->anidb = wetrakr_meta_id(P.meta, "anidb_id");
    if (ids) {
      if (!m->tmdb) m->tmdb = wetrakr_meta_id(ids, "tmdb");
      if (!m->tvdb) m->tvdb = wetrakr_meta_id(ids, "tvdb");
      if (!m->trakt) m->trakt = wetrakr_meta_id(ids, "trakt");
      if (!m->simkl) m->simkl = wetrakr_meta_id(ids, "simkl");
      if (!m->myanimelist) m->myanimelist = wetrakr_meta_id(ids, "myanimelist");
      if (!m->anilist) m->anilist = wetrakr_meta_id(ids, "anilist");
      if (!m->kitsu) m->kitsu = wetrakr_meta_id(ids, "kitsu");
      if (!m->anidb) m->anidb = wetrakr_meta_id(ids, "anidb");
    }
  }
  /* The anime map is already cached and non-blocking. If an AniList ID is known but
   * unresolved, request it for a later playback; never wait here. */
  if (m->anilist > 0 && m->anilist <= 2147483647LL) {
    int alid = (int)m->anilist;
    const char *mapped = anime_map_imdb(alid);
    if (!m->imdb && mapped && *mapped) {
      size_t n = strlen(mapped);
      if (n < 32) { memcpy(imdb, mapped, n + 1); m->imdb = imdb; }
    }
    if (!m->kitsu) m->kitsu = anime_map_kitsu(alid);
    if (!anime_map_known(alid)) anime_map_want(&alid, 1);
  }
  if (m->imdb) {
    int alids[8], kitsus[8];
    int n = anime_map_aliases(m->imdb, alids, kitsus, 8);
    if (!m->anilist) {
      int alid = anime_map_alid(m->imdb);
      if (alid > 0) m->anilist = alid;
      else if (n > 0 && alids[0] > 0) m->anilist = alids[0];
    }
    if (!m->kitsu && n > 0 && kitsus[0] > 0) m->kitsu = kitsus[0];
  }
  m->title = P.name[0] ? P.name : NULL;
  m->year = atoi(P.year);
  m->season = P.season;
  m->episode = P.episode;
  m->anime_only = m->type == WETRAKR_MEDIA_EPISODE && m->season < 0 &&
                  (m->anilist > 0 || m->kitsu > 0 || m->myanimelist > 0 || m->anidb > 0);
}
static double wetrakr_progress(void) {
  double d = dur();
  double t = video_time();
  if (d <= 0.0 || t < 0.0) return 0.0;
  double p = t * 100.0 / d;
  return p > 100.0 ? 100.0 : p;
}
static void wetrakr_player_stop(double progress) {
  if (!wt.state || !wt.id) return;
  fprintf(stderr, "[wetrakr] player STOP: state=%d progress=%.2f%% time=%.1fs duration=%.1fs playback=%llu\n",
          wt.state, progress, video_time(), dur(), (unsigned long long)wt.id);
  WetrakrMedia m;
  char imdb[32];
  wetrakr_resolve_media(&m, imdb);
  wetrakr_scrobble_stop(&m, progress, wt.id);
  wt.state = 0;
  wt.id = 0;
}
static void wetrakr_player_tick(VidState vs) {
  if (!wetrakr_connected()) {
    wt.id = 0;
    wt.state = 0;
    return;
  }
  if (!P.live || P.failed || P.closing || P.isTrailer || P.downloadKey || P.fileKey[0] || live_channel() ||
      short_clip() || clip_suspect() || (strcmp(P.type, "movie") && !episodic()))
    return;
  if (vs != VID_PLAYING && vs != VID_PAUSED) return;
  WetrakrMedia m;
  char imdb[32];
  wetrakr_resolve_media(&m, imdb);
  if (!(m.imdb && *m.imdb) && m.tmdb <= 0 && m.tvdb <= 0 && m.trakt <= 0 && m.simkl <= 0 &&
      m.myanimelist <= 0 && m.anilist <= 0 && m.kitsu <= 0 && m.anidb <= 0)
    return; /* metadata/map may arrive later; don't latch an unidentifiable session */
  if (m.type == WETRAKR_MEDIA_EPISODE &&
      (m.episode < 1 || (!m.anime_only && m.season < 0)))
    return; /* wait for usable episode numbering rather than latch a request the engine will reject */
  if (!wt.id) {
    static uint64_t sequence;
    if (++sequence == 0) ++sequence;
    wt.id = sequence;
  }
  double progress = wetrakr_progress();
  if (!wt.state) {
    fprintf(stderr, "[wetrakr] player START transition: state=0->%d progress=%.2f%% time=%.1fs duration=%.1fs playback=%llu\n",
            vs == VID_PAUSED ? 2 : 1, progress, video_time(), dur(), (unsigned long long)wt.id);
    wetrakr_scrobble_start(&m, progress, dur(), wt.id);
    wt.state = vs == VID_PAUSED ? 2 : 1;
  } else if (wt.state == 1 && vs == VID_PAUSED) {
    fprintf(stderr, "[wetrakr] player PAUSE transition: progress=%.2f%% time=%.1fs duration=%.1fs playback=%llu\n",
            progress, video_time(), dur(), (unsigned long long)wt.id);
    wetrakr_scrobble_pause(&m, progress, wt.id);
    wt.state = 2;
  } else if (wt.state == 2 && vs == VID_PLAYING) {
    fprintf(stderr, "[wetrakr] player RESUME transition: progress=%.2f%% time=%.1fs duration=%.1fs playback=%llu\n",
            progress, video_time(), dur(), (unsigned long long)wt.id);
    wetrakr_scrobble_start(&m, progress, dur(), wt.id);
    wt.state = 1;
  }
  if (wt.state == 1)
    wetrakr_scrobble_update_position(&m, wetrakr_progress(), dur(), wt.id);
}
static void wetrakr_player_seek_tick(VidState vs) {
  if (!wt.seekDue || now_() < wt.seekDue) return;
  double now = now_();
  double target = wt.seekTo;
  uint64_t playbackId = wt.seekId;
  if (!playbackId || playbackId != wt.id || wt.state != 1 ||
      !wetrakr_connected() || vs == VID_PAUSED || vs == VID_IDLE || vs == VID_ENDED || vs == VID_ERROR) {
    fprintf(stderr, "[wetrakr] seek update cancelled: playback=%llu current=%llu state=%d vs=%d connected=%d\n",
            (unsigned long long)playbackId, (unsigned long long)wt.id,
            wt.state, (int)vs, wetrakr_connected());
    wt.seekDue = wt.seekUntil = 0;
    wt.seekId = 0;
    return;
  }
  /* webOS commonly reports VID_BUFFERING immediately after a seek. This is a
   * transient state, not a reason to discard the pending WeTrakr update. */
  if (vs == VID_BUFFERING || vs == VID_LOADING) {
    if (now < wt.seekUntil) {
      if (!wt.seekLogged) {
        fprintf(stderr, "[wetrakr] seek waiting for playback state: target=%.1fs vs=%d\n", target, (int)vs);
        wt.seekLogged = 1;
      }
      wt.seekDue = now + 0.5;
      return;
    }
    fprintf(stderr, "[wetrakr] seek update timed out waiting for playback state: target=%.1fs vs=%d\n",
            target, (int)vs);
    wt.seekDue = wt.seekUntil = 0;
    wt.seekId = 0;
    return;
  }
  int settling = video_settling();
#if SB_WEBOS
  int clockSeen = video_clock_seen();
#else
  int clockSeen = 1;
#endif
  double landed = video_time();
  double tolerance = dur() > 0.0 ? dur() * 0.005 : 15.0;
  if (tolerance < 15.0) tolerance = 15.0;
  double delta = landed - target;
  if (delta < 0.0) delta = -delta;
  if (settling || !clockSeen || landed < 0.0 || delta > tolerance) {
    if (!wt.seekLogged) {
      fprintf(stderr, "[wetrakr] seek waiting: target=%.1fs landed=%.1fs settling=%d clock=%d tolerance=%.1fs\n",
              target, landed, settling, clockSeen, tolerance);
      wt.seekLogged = 1;
    }
    if (now < wt.seekUntil) {
      wt.seekDue = now + 0.5;
      return;
    }
    fprintf(stderr, "[wetrakr] seek update timed out: target=%.1fs landed=%.1fs settling=%d clock=%d tolerance=%.1fs\n",
            target, landed, settling, clockSeen, tolerance);
    wt.seekDue = wt.seekUntil = 0;
    wt.seekId = 0;
    return;
  }
  wt.seekDue = wt.seekUntil = 0;
  wt.seekId = 0;
  WetrakrMedia m;
  char imdb[32];
  wetrakr_resolve_media(&m, imdb);
  double progress = landed * 100.0 / dur();
  if (progress > 100.0) progress = 100.0;
  fprintf(stderr, "[wetrakr] confirmed seek: target=%.1fs landed=%.1fs progress=%.2f%% playback=%llu\n",
          target, landed, progress, (unsigned long long)playbackId);
  wetrakr_scrobble_seek(&m, progress, playbackId);
}
