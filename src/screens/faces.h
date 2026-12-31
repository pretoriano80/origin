/* Faces for the title page's people strip: each name's IMDb id and photo from IMDb's name suggestions (the entry
   with exactly that name, accents aside, else the most popular one when it is plainly the same person); anyone
   IMDb has no photo for gets a free one, Wikidata's (Wikimedia Commons) by IMDb id, then the photo of their
   Wikipedia page when that page says they work in film or television. Lookups that fail are asked again up to
   three rounds; answers are kept in memory. */
#ifndef SB_FACES_H
#define SB_FACES_H
/* called once per name when it is settled: id "" = unknown; img "" = no photo anywhere */
typedef void (*FaceCb)(int i, const char *id, const char *img, void *ud);
/* a new lookup for up to 9 names; any earlier one stops answering */
void faces_find(const char *const *names, int n, FaceCb cb, void *ud);
/* what is known of name i so far, before its photo has been looked for: FACE_KNOWN fills id. FACE_LOST: no answer (it
   may still come: faces_tick asks again a few times) */
enum { FACE_ASKING, FACE_KNOWN, FACE_NONE, FACE_LOST };
int faces_person(int i, char *id, int cap);
void faces_cancel(void);
void faces_tick(void); /* the retries' clock: once a frame from the screen that asked */
/* two names in the order of the alphabet: big and small letters alike, a Latin letter with an accent beside the plain
   one (Élite between Elf and Elvis, not after Zorro) */
int name_cmp(const char *a, const char *b);
#endif
