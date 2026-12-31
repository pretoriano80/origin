/* Words typed to find a row by its name or by what it does (Settings > Find a setting): capitals, accents and the way
   some letters are written do not count. Pure functions (tests/findtext) */
#ifndef SB_FINDTEXT_H
#define SB_FINDTEXT_H
#include <stddef.h>

/* s ready to be compared: small letters without accents, one space for anything that is not a letter or a digit, and a
   space before each word and after the last. Never past cap bytes */
void find_fold(const char *s, char *out, size_t cap);
/* find_fold of s to look for what is typed in it: where that has a "+", "#" or "&" ("M+", "#0"), they count as letters
 */
void find_fold_for(const char *typed, const char *s, char *out, size_t cap);
/* 1 when what is typed is somewhere in text (the name of a channel or a language), capitals and accents aside. Signs
   alone
   ("+") are looked for as they are */
int find_in(const char *text, const char *typed);
/* How well a row answers: query, name and more (the rest of its words) as find_fold gives them. 0 when one of the
   query's words is in neither. The name counts for more than the rest, the start of a word for more than its middle */
int find_score(const char *query, const char *name, const char *more);
#endif
