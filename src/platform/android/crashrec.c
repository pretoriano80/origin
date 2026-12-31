#include "platform/android/crashrec.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FRAMES 24 /* the deepest first; what follows is the way in, the same every time */
#define MAX_FILE (16u << 20)

/* ---- protobuf, as much of it as the record needs ---- */
typedef struct {
  const unsigned char *p, *end;
} Pb;
typedef struct {
  int field, wire;
  uint64_t v; /* a number */
  Pb sub; /* a text or a message */
} PbF;
static int pb_varint(Pb *b, uint64_t *v) {
  *v = 0;
  for (int s = 0; s < 70; s += 7) {
    if (b->p >= b->end)
      return 0;
    unsigned char c = *b->p++;
    if (s < 64)
      *v |= (uint64_t)(c & 127) << s;
    if (!(c & 128))
      return 1;
  }
  return 0;
}
static int pb_next(Pb *b, PbF *f) { /* 0 at the end, and at the first thing that does not fit */
  uint64_t k;
  memset(f, 0, sizeof *f);
  if (b->p >= b->end || !pb_varint(b, &k) || k >> 3 == 0 || k >> 3 > 536870911u)
    return 0;
  f->field = (int)(k >> 3);
  f->wire = (int)(k & 7);
  size_t left;
  switch (f->wire) {
  case 0:
    return pb_varint(b, &f->v);
  case 2:
    if (!pb_varint(b, &f->v) || f->v > (left = (size_t)(b->end - b->p)))
      return 0;
    f->sub.p = b->p;
    f->sub.end = b->p += (size_t)f->v;
    return 1;
  case 1:
  case 5:
    left = f->wire == 1 ? 8 : 4;
    if ((size_t)(b->end - b->p) < left)
      return 0;
    b->p += left;
    return 1;
  }
  return 0;
}
static void pb_text(Pb s, char *o, size_t cap) { /* one line, no control characters */
  size_t n = 0;
  for (; s.p < s.end && n + 1 < cap; s.p++)
    o[n++] = *s.p < 32 || *s.p == 127 ? ' ' : (char)*s.p;
  while (n && ((unsigned char)o[n - 1] & 0xc0) == 0x80 && s.p < s.end)
    n--; /* (cut inside a character) */
  if (n && (unsigned char)o[n - 1] >= 0xc0 && s.p < s.end)
    n--;
  o[n] = 0;
}

/* ---- a native crash ---- */
static int frame_line(Pb m, int i, FILE *out) {
  char fn[160] = "", file[256] = "";
  uint64_t pc = 0, off = 0;
  for (PbF f; pb_next(&m, &f);) {
    if (f.field == 1 && f.wire == 0)
      pc = f.v;
    else if (f.field == 4 && f.wire == 2)
      pb_text(f.sub, fn, sizeof fn);
    else if (f.field == 5 && f.wire == 0)
      off = f.v;
    else if (f.field == 6 && f.wire == 2)
      pb_text(f.sub, file, sizeof file);
  }
  const char *base = strrchr(file, '/'); /* (the folder of an installed app is a long random name) */
  base = base ? base + 1 : file;
  if (fn[0])
    fprintf(out, "[android]   #%02d %s+%llx (%s+%llu)\n", i, *base ? base : "?", (unsigned long long)pc, fn,
            (unsigned long long)off);
  else
    fprintf(out, "[android]   #%02d %s+%llx\n", i, *base ? base : "?", (unsigned long long)pc);
  return 1;
}
int crashrec_native(const unsigned char *d, size_t n, FILE *out) {
  Pb all = { d, d + n }, b = all, sig = { 0 }, abortMsg = { 0 }, cause = { 0 }, th = { 0 };
  uint64_t tid = 0, up = 0;
  int lines = 0, haveSig = 0;
  for (PbF f; pb_next(&b, &f);) {
    if (f.field == 6 && f.wire == 0)
      tid = f.v;
    else if (f.field == 20 && f.wire == 0)
      up = f.v;
    else if (f.wire == 2 && f.field == 10) {
      sig = f.sub;
      haveSig = 1;
    } else if (f.wire == 2 && f.field == 14)
      abortMsg = f.sub;
    else if (f.wire == 2 && f.field == 15 && !cause.p)
      cause = f.sub;
  }
  b = all;
  for (PbF f; !th.p && pb_next(&b, &f);) { /* the threads: a map from the number to the thread */
    if (f.field != 16 || f.wire != 2)
      continue;
    uint64_t id = 0;
    Pb v = { 0 };
    for (PbF e; pb_next(&f.sub, &e);)
      if (e.field == 1 && e.wire == 0)
        id = e.v;
      else if (e.field == 2 && e.wire == 2)
        v = e.sub;
    if (v.p && tid && id == tid)
      th = v;
  }
  if (!haveSig && !th.p)
    return 0;
  char name[64] = "", sname[32] = "", cname[32] = "", t[480];
  uint64_t no = 0, code = 0, addr = 0;
  int haveAddr = 0;
  for (PbF f; pb_next(&sig, &f);) {
    if (f.wire == 0 && f.field == 1)
      no = f.v;
    else if (f.wire == 0 && f.field == 3)
      code = f.v;
    else if (f.wire == 0 && f.field == 8)
      haveAddr = f.v != 0;
    else if (f.wire == 0 && f.field == 9)
      addr = f.v;
    else if (f.wire == 2 && f.field == 2)
      pb_text(f.sub, sname, sizeof sname);
    else if (f.wire == 2 && f.field == 4)
      pb_text(f.sub, cname, sizeof cname);
  }
  b = th;
  for (PbF f; pb_next(&b, &f);)
    if (f.field == 2 && f.wire == 2)
      pb_text(f.sub, name, sizeof name);
  fprintf(out,
          "[android] the system's crash record: signal %d (%s), code %d (%s), thread \"%s\", %llu s after the start",
          (int)no, sname, (int)code, cname, name, (unsigned long long)up);
  if (haveAddr)
    fprintf(out, ", address %llx", (unsigned long long)addr);
  fputc('\n', out);
  lines++;
  if (abortMsg.p < abortMsg.end) {
    pb_text(abortMsg, t, sizeof t);
    fprintf(out, "[android]   abort message: %s\n", t);
    lines++;
  }
  for (PbF f; pb_next(&cause, &f);)
    if (f.field == 1 && f.wire == 2) {
      pb_text(f.sub, t, sizeof t);
      fprintf(out, "[android]   cause: %s\n", t);
      lines++;
    }
  int i = 0;
  for (PbF f; i < FRAMES && pb_next(&th, &f);)
    if (f.field == 4 && f.wire == 2)
      lines += frame_line(f.sub, i++, out);
  return lines;
}

/* ---- "not responding": the two threads that can hold the app up ---- */
int crashrec_anr(const char *d, size_t n, FILE *out) {
  static const char *const want[] = { "\"main\" ", "\"SDLThread\" " };
  int lines = 0, in = 0;
  const char *end = d + n;
  for (const char *l = d, *e; l < end; l = e < end ? e + 1 : end) {
    e = memchr(l, '\n', (size_t)(end - l));
    if (!e)
      e = end;
    size_t len = (size_t)(e - l);
    if (len >= 9 && !memcmp(l, "----- end", 9))
      break; /* (other processes come after this one) */
    if (!len) {
      in = 0;
      continue;
    }
    if (*l == '"') {
      in = 0;
      for (int i = 0; i < 2; i++)
        if (len > strlen(want[i]) && !memcmp(l, want[i], strlen(want[i])))
          in = 1;
    } else if (in && !((len > 5 && !memcmp(l, "  at ", 5)) || (len > 4 && !memcmp(l, "  - ", 4)) ||
                       (len > 10 && !memcmp(l, "  native: ", 10))))
      continue; /* (the lines about its state: "  | group=...") */
    if (!in || in > FRAMES + 1)
      continue;
    char t[320];
    pb_text((Pb){ (const unsigned char *)l, (const unsigned char *)e }, t, sizeof t);
    fprintf(out, "[android] %s%s\n", in == 1 ? "not responding: " : "", t);
    in++;
    lines++;
  }
  return lines;
}

void crashrec_log(const char *path, int anr, FILE *out) {
  FILE *f = path && *path ? fopen(path, "rb") : NULL;
  if (!f)
    return;
  long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
  unsigned char *d = n > 0 && (unsigned long)n <= MAX_FILE ? malloc((size_t)n) : NULL;
  if (d) {
    rewind(f);
    size_t got = fread(d, 1, (size_t)n, f);
    if (!(anr ? crashrec_anr((char *)d, got, out) : crashrec_native(d, got, out)))
      fprintf(out, "[android] the system's record of it could not be read (%ld bytes)\n", n);
    free(d);
  }
  fclose(f);
  unlink(path);
}
