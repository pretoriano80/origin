/* Ratings and reviews of a title, a season or an episode, from every source the TV can reach at once: the IMDb
   rating its details carry, Rotten Tomatoes and Metacritic from Wikidata (no key), Trakt's rating, its spread and
   people's comments (the user's client id), TMDB's vote and its reviews (the user's key). Everything is asked on
   the net workers and lands on the main thread; what came is kept in memory for the session. */
#ifndef SB_REVIEWS_H
#define SB_REVIEWS_H
#define REV_MAXC 30 /* comments kept per title */
#define REV_TEXT 12000 /* bytes of one comment, at most */
typedef struct {
  char src[20], val[12];
  int rank;
} RevTile; /* one source's score as it shows it ("8.0", "85%", "78") */
typedef struct {
  char user[40], from[12];
  char *text; /* never NULL in a kept comment */
  int days, score, likes, replies, spoiler;
} RevComment; /* days: ago (-1 unknown); score 0 = none */
typedef struct {
  char key[100];
  unsigned ver;
  unsigned serial; /* this entry and no later one under the same key: an answer for one that was dropped is not its */
  int pending, asked; /* ver bumps as answers land; pending: answers still to come */
  unsigned failed; /* the sources that did not answer (no network, a server's error), a bit each: asked again later */
  int traktLater; /* it is asked once the details have said if this is a film or a series */
  int tries, tid; /* how often that was; TMDB's id, once it is known */
  double again; /* when they are asked again (monotonic seconds) */
  float score;
  int votes;
  char scoreSrc[12];
  int rank; /* the main score: the source with a spread first (Trakt), then TMDB, then IMDb */
  int dist[10], hasDist; /* how many gave 1..10 */
  RevTile tiles[6];
  int ntiles;
  RevComment *c;
  int nc;
  char poster[160], overview[1000]; /* poster, overview: a season's own (TMDB) */ /* a title's backdrop with no words on
                                                                                     it (TMDB), when there is one */
} Reviews;
/* the entry for a title (season 0, episode 0), a season (episode 0) or an episode: fetched when first asked, then
   filled in as the sources answer (watch ver); never NULL. Asked for while it shows, it asks a source that failed
   again, after a wait that grows */
const Reviews *reviews_get(const char *type, const char *id, int season, int episode);
int reviews_missing(const Reviews *r); /* no comments, and a source that may have some did not answer */
/* What to ask reviews_get for. The sources know IMDb's ids and count seasons as IMDb does; a title from an addon with
   ids of its own (kitsu:, tmdb:) names its IMDb id in its details, and each episode there can name its place in
   IMDb's count (the second season of an anime is a title of its own, with a season 1). In: the title's details, its
   id, the episode's id (NULL: the title or a season), the season and episode shown (0: none). season and episode come
   out as the title page shows them, s and e as IMDb counts them; id stays the title's own when no IMDb id is known. */
typedef struct {
  char id[64];
  int season, episode, s, e;
} RevWho;
struct cJSON;
void reviews_who(const struct cJSON *meta, const char *id, const char *vid, int season, int episode, RevWho *w);
#endif
