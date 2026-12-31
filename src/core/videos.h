/* Video sites: the addons that bring YouTube's channels and videos rather than films and series (the official
   channels addon, YouTubio, TubioPlus and others). Told by what they send, never by which addon it is. Pure rules over
   the addon's JSON: no network, no store. */
#ifndef SB_VIDEOS_H
#define SB_VIDEOS_H
#include <stddef.h>
#include "cJSON.h"

enum { VID_NONE, VID_VIDEO, VID_CHANNEL };
/* the id is one of YouTube's: "yt" or "youtube", then a separator ("yt_id:UC...", "yt:abc", "yt_abc") */
int vid_id(const char *id);
/* a channel's details named after their list ("Blender - Videos") get the channel's own name back */
void vid_tidy(cJSON *meta);
/* a type that names YouTube: "YouTube", "yt_search" */
int vid_type(const char *type);
/* a catalogue of videos or their channels. Films, series, anime and "tv" never are; Stremio's "channel" type (which
   live channels have too) only when every id its addon answers for is YouTube's; any other type when it names YouTube,
   or the addon's ids say so */
int vid_catalogue(const cJSON *manifest, const cJSON *cat);
/* what a catalogue's entry is, by its type, id and picture's shape ("landscape", "square"...) */
int vid_kind(const char *type, const char *id, const char *shape);
/* an entry's line, the same in every language: the date ("2026-12-03", or the year alone), the length and the channel,
   three spaces between, whichever the addon sent */
void vid_line(const cJSON *m, char *out, size_t cap);
/* that line taken apart; an absent part is "". The date may be a year alone */
typedef struct {
  char date[12], length[24], channel[96];
} VidLine;
void vid_line_parts(const char *line, VidLine *out);
/* the picture asked for: YouTube's own small ones (120 and 320 px wide) in the 480 px size, the others as they are */
void vid_picture(const char *url, char *out, size_t cap);
/* a channel's videos in the order shown: newest first, those with no date after them, in the addon's order. idx: the
   places in `videos` (max of them at most); the count. An entry that only links to a web page is left out */
int vid_order(const cJSON *videos, int *idx, int max);
/* a web address of one of YouTube's videos (its page, a short, a youtu.be link): the video's id into out; 0: not one */
int vid_link(const char *url, char *out, size_t cap);
#endif
