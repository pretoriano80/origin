/* Two accounts on one device (Stremio and Nuvio) linked by WeTrakr: a title taken out of Continue Watching in the one
   in use, or put back, is so in the other one too, at once and not only when that one is used next. Main thread, never
   blocks.
   The store's "cwOther", oldest first: { id, other: the id it also goes by, at (ms), to: whose ("stremio", or a Nuvio
   profile's scope), back: 1 put back, sent: that account has it, place: what it had there, kept to put it back }.
   An entry stays until that account is used here: the copy this device keeps of it is from before */
#ifndef SB_CWOTHER_H
#define SB_CWOTHER_H
void cwother_removed(const char *type, const char *id);
void cwother_put_back(const char *id);
void cwother_settle(void); /* the account in use was just read: what was done for it while it was not in use */
void cwother_tick(void); /* after net_pump() */
#endif
