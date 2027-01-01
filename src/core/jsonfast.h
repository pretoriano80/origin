/* cJSON_PrintUnformatted, byte for byte the same text in a third of the time. cJSON writes each time in milliseconds
   (any number over 2^31) with sprintf and reads it back with sscanf, grows its text from 256 bytes, and looks at each
   string twice or more: a library of 1500 titles took two frames on a TV. Free the text as cJSON's. NULL: no memory,
   or something cJSON does not print either */
#ifndef SB_JSONFAST_H
#define SB_JSONFAST_H
#include "cJSON.h"
#include <string.h>

typedef struct {
  char *b;
  size_t n, cap;
} JsonFast;
static inline int jf_room(JsonFast *j, size_t more) {
  if (j->cap - j->n > more)
    return 1;
  size_t cap = j->cap * 2 > j->n + more + 1 ? j->cap * 2 : j->n + more + 1;
  char *b = cJSON_malloc(cap); /* (cJSON's own, as its text is) */
  if (!b)
    return 0;
  if (j->n)
    memcpy(b, j->b, j->n);
  cJSON_free(j->b);
  j->b = b;
  j->cap = cap;
  return 1;
}
static inline int jf_put(JsonFast *j, const char *s, size_t n) {
  if (!jf_room(j, n))
    return 0;
  memcpy(j->b + j->n, s, n);
  j->n += n;
  return 1;
}
static inline int jf_str(JsonFast *j, const char *s) {
  if (!s)
    return jf_put(j, "\"\"", 2);
  size_t len = strlen(s);
  if (!jf_room(j, len * 6 + 2)) /* (the worst: each one an escape of six) */
    return 0;
  char *o = j->b + j->n;
  *o++ = '"';
  const unsigned char *p = (const unsigned char *)s, *end = p + len;
  for (; p < end; p++) {
    /* a word at a time while none of its bytes is under 32, a quote or a backslash (the top bit says so for each; a
       byte beside one may be said too, which only means the slow way) */
    size_t w, ones = (size_t)-1 / 255, top = ones * 128;
    while ((size_t)(end - p) >= sizeof w) {
      memcpy(&w, p, sizeof w);
      size_t q = w ^ (ones * '"'), k = w ^ (ones * '\\');
      if ((((w - ones * 32) & ~w) | ((q - ones) & ~q) | ((k - ones) & ~k)) & top)
        break;
      memcpy(o, &w, sizeof w);
      o += sizeof w;
      p += sizeof w;
    }
    if (p == end)
      break;
    unsigned char c = *p;
    if (c > 31 && c != '"' && c != '\\') {
      *o++ = (char)c;
      continue;
    }
    *o++ = '\\';
    switch (c) {
    case '"':
    case '\\':
      *o++ = (char)c;
      break;
    case '\b':
      *o++ = 'b';
      break;
    case '\f':
      *o++ = 'f';
      break;
    case '\n':
      *o++ = 'n';
      break;
    case '\r':
      *o++ = 'r';
      break;
    case '\t':
      *o++ = 't';
      break;
    default:
      *o++ = 'u';
      *o++ = '0';
      *o++ = '0';
      *o++ = (char)('0' + (c >> 4));
      *o++ = "0123456789abcdef"[c & 15];
    }
  }
  *o++ = '"';
  j->n = (size_t)(o - j->b);
  return 1;
}
static inline int jf_num(JsonFast *j, const cJSON *it) {
  double d = it->valuedouble;
  if (d > -1e15 && d < 1e15 && d == (double)(long long)d) { /* a whole number that %1.15g writes out in full */
    char t[24], *p = t + sizeof t;
    unsigned long long v = (unsigned long long)(d < 0 ? -d : d);
    do
      *--p = (char)('0' + v % 10);
    while (v /= 10);
    if (d < 0)
      *--p = '-';
    return jf_put(j, p, (size_t)(t + sizeof t - p));
  }
  char *t = cJSON_PrintUnformatted(it);
  int ok = t && jf_put(j, t, strlen(t));
  cJSON_free(t);
  return ok;
}
static inline int jf_value(JsonFast *j, const cJSON *it) {
  const cJSON *c;
  switch (it->type & 0xFF) {
  case cJSON_NULL:
    return jf_put(j, "null", 4);
  case cJSON_False:
    return jf_put(j, "false", 5);
  case cJSON_True:
    return jf_put(j, "true", 4);
  case cJSON_Number:
    return jf_num(j, it);
  case cJSON_Raw:
    return it->valuestring && jf_put(j, it->valuestring, strlen(it->valuestring));
  case cJSON_String:
    return jf_str(j, it->valuestring);
  case cJSON_Array:
  case cJSON_Object: {
    int obj = (it->type & 0xFF) == cJSON_Object;
    if (!jf_put(j, obj ? "{" : "[", 1))
      return 0;
    for (c = it->child; c; c = c->next)
      if ((obj && (!jf_str(j, c->string) || !jf_put(j, ":", 1))) || !jf_value(j, c) || (c->next && !jf_put(j, ",", 1)))
        return 0;
    return jf_put(j, obj ? "}" : "]", 1);
  }
  default:
    return 0;
  }
}
/* `hint`: about how long the text will be (0: not known) */
static inline char *json_print_fast(const cJSON *it, size_t hint) {
  JsonFast j = { NULL, 0, 0 };
  if (!it || !jf_room(&j, hint + 1024) || !jf_value(&j, it)) {
    cJSON_free(j.b);
    return NULL;
  }
  j.b[j.n] = 0;
  return j.b;
}
#endif
