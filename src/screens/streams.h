/* The streams sheet: slides in from the right over the title page. */
#ifndef SB_STREAMS_H
#define SB_STREAMS_H
void streams_empty_note(const char *text); /* after streams_show: the words instead of "No streams found." */
void streams_from_start(void); /* after streams_show: what is picked begins at 0, not at the saved place */
void streams_show(const char *type, const char *id, const char *vid, const char *title, const char *epLabel);
void streams_close(int instant);
int streams_open(void);
void streams_played(const char *vid); /* the player closes after this video: a list of another one, still under it since
                                         that one was picked here, goes (the next episodes played by themselves) */
void streams_invalidate_cache(void); /* the next streams_show asks the addons again */
#endif
