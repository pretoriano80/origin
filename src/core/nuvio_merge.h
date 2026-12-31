/* The Nuvio merge: what came down for a profile (library, watch progress, watched) against this device's copy of its
   library. Pure work on trees it is given: no store, no network, no drawing, so it runs on a thread of its own and is
   tested alone (tests/nuvio). Nuvio replaces a profile's whole list on each push, so what goes back is always the
   whole merged list, and never one built from a partial answer. */
#ifndef SB_NUVIO_MERGE_H
#define SB_NUVIO_MERGE_H
#include "cJSON.h"

typedef struct {
  cJSON *lib; /* this device's library, a copy: object keyed by id, changed in place */
  const cJSON *rLib, *rProg, *rWat; /* the rows that came down (arrays) */
  const cJSON *prevIds, *prevW; /* what came down last time (arrays of strings, or NULL) */
  const cJSON *prevLocalIds; /* titles saved here after the previous merge */
  const cJSON *prevSent; /* marks of prevW that were sent up, with no word yet that the account took them */
  int oldKeys; /* the kept lists are an older version's: they do not say what was only sent */
  double last, now; /* ms: the last finished sync as lib_change_ms counts (0 when never); the date of this one */
  int profile; /* p_profile_id */
  const char *client; /* p_origin_client_id */
  int tell; /* a watched mark, or a title saved there, that came since the last sync, or was taken back, is noted on its
             * title
             * ("_wetrakrTell", core/wetrakr_lib.c)
             */
  int libCapped, watCapped; /* the list was longer than we fetch: nothing is pushed or inferred from it */
  int libShort, watShort; /* some rows came down twice, so others did not (nm_rows_from_pages): what is missing is not
                             taken as removed there, and what Nuvio had last time does not go up again */
} NmIn;

typedef struct {
  cJSON **changed;
  int nChanged; /* items of in->lib that differ from what the device had */
  char *pushProg, *delProg, *pushW, *delW; /* JSON bodies ready to send, NULL when nothing to do */
  char **pushLib, **delLib; /* the Library's: only the titles that are new or gained details, and the keys of the ones
                               removed here, NM_LIB_BATCH a body */
  int nPushLib, nDelLib; /* how many bodies */
  int nLib, nLibDel, nProg, nW; /* the rows in those pushes (the log) */
  int nTold; /* marks noted (NmIn.tell) */
  int nDated; /* of nW: rows already there that get the date they were watched */
  cJSON *libIds, *wKeys; /* to keep for next time (prevIds, prevW); owned here */
  cJSON *libLocalIds; /* titles saved here after this merge, and those whose removal here is on its way; owned here */
  cJSON *wOn, *wOff; /* the marks pushW adds (in wKeys too) and those delW takes off; owned here */
  int refusedShrink; /* a library push that would have emptied most of the list: not sent */
} NmOut;

#define NM_LIB_BATCH 500 /* the most rows one library request takes */
void nm_merge(const NmIn *in, NmOut *out);
/* a title changed here after the snapshot (since, as lib_change_ms counts), so the merged copy cannot take its place:
   the marks and the place in the Library that came down go into live, but for those the viewer has set since. The lists
   kept for next time say this device has them: left out, a mark or a title taken off elsewhere would go up again */
void nm_into_live(cJSON *live, const cJSON *merged, double since);
/* and what that merge noted for WeTrakr; now: NmIn.now */
void nm_tell_into_live(cJSON *live, const cJSON *merged, double since, double now);
/* the pulled pages (JSON arrays) into rows[kind] as one array each, made here; each body is freed and set to NULL as
   it is read. 0 when a page is not an array (no memory to parse it, a body cut short): such a pull is not to be
   merged, as the titles of the missing page would read as removed elsewhere and be removed, here and on the push.
   again[kind]: the rows a page repeats from one before, left out. The server sorts by date alone, and rows of one date
   may stand in another order for each page: one that comes twice took the place of one that did not come */
int nm_rows_from_pages(char **bodies, const int *kind, int nb, cJSON *rows[3], int again[3]);
void nm_out_free(NmOut *out);

/* times as Nuvio's rows carry them: epoch ms, epoch seconds or ISO text */
double nm_row_ms(const cJSON *v);
void nm_ms_iso(double ms, char *out, size_t cap);
#endif
