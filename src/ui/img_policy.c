#include "ui/img_policy.h"
#include <string.h>
#include <fcntl.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <stdint.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

int img_pixels_ok(long long w, long long h) {
  if (w <= 0 || h <= 0 || w > IMG_MAX_PIXELS || h > IMG_MAX_PIXELS)
    return 0;
  return w * h <= IMG_MAX_PIXELS;
}

unsigned img_far_score(int row, int focusRow, unsigned age) {
  unsigned d = focusRow < 0     ? 0u
               : row < 0        ? 2u
               : row > focusRow ? (unsigned)(row - focusRow)
                                : (unsigned)(focusRow - row);
  return (d << 20) | (age < 0xfffffu ? age : 0xfffffu); /* (32 bits: 64 broke the ARM compiler) */
}
int img_budget_most(int memMb) {
  return memMb / 6;
}
int img_budget_for(int memMb, int want) {
  if (memMb <= 0)
    return 0;
  if (want > 0)
    return want < img_budget_most(memMb) ? want : img_budget_most(memMb);
  /* pictures under the RAM the TV has (the shared atlas, backdrop and text add ~20 MB). A full Home of crops is ~390
     MB: the C1 (2.6 GB, 500 MB idle) keeps ~20 rows, a PC all. */
  return memMb < 1200 ? 40 : memMb < 2000 ? 128 : memMb < 3000 ? 256 : 384;
}
long img_wait_cap(long budget) {
  if (budget >= IMG_WAIT_ROOMY)
    return 96L * 1024 * 1024;
  return budget / 3 < 32L * 1024 * 1024 ? budget / 3 : 32L * 1024 * 1024;
}
long img_ahead_cap(long budget) {
  return budget >= IMG_WAIT_ROOMY ? img_wait_cap(budget) : img_wait_cap(budget) / 2;
}
int img_rows_kept(long budget) {
  return budget < 64L * 1024 * 1024 ? 2 : 3;
}

int img_url_is_file(const char *url) {
  return url && !strncmp(url, "file://", 7);
}

static char norm(char c) {
#ifdef _WIN32
  if (c == '\\')
    return '/';
#endif
  return c;
}
static int is_abs(const char *p) {
  if (norm(p[0]) == '/')
    return 1;
#ifdef _WIN32
  return ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' && norm(p[2]) == '/';
#else
  return 0;
#endif
}

int img_file_allowed(const char *path, const char *const *roots, int n) {
  if (!path || !is_abs(path))
    return 0;
  for (const char *s = path; *s;) { /* no ".." part, whatever the separator */
    if (norm(s[0]) == '.' && s[1] == '.' && (!s[2] || norm(s[2]) == '/') && (s == path || norm(s[-1]) == '/'))
      return 0;
    s++;
  }
  for (int i = 0; i < n; i++) {
    const char *r = roots[i];
    size_t rl = r ? strlen(r) : 0;
    while (rl > 1 && norm(r[rl - 1]) == '/')
      rl--; /* (a root's own trailing slash) */
    if (rl < 2 || !is_abs(r) || r[rl - 1] == ':')
      continue; /* (no root at all, or "/": every file) */
    size_t k = 0;
    while (k < rl && norm(path[k]) == norm(r[k]))
      k++;
    if (k == rl && norm(path[rl]) == '/' && path[rl + 1])
      return 1;
  }
  return 0;
}


#define IMG_PATH_CAP 4096
#ifdef _WIN32
typedef HANDLE ImgFile;
#define IMG_BAD_FILE INVALID_HANDLE_VALUE

static ImgFile open_path(const char *path, int directory) {
  wchar_t wide[IMG_PATH_CAP];
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, IMG_PATH_CAP))
    return IMG_BAD_FILE;
  HANDLE h = CreateFileW(wide, directory ? FILE_READ_ATTRIBUTES : GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                         directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == IMG_BAD_FILE)
    return IMG_BAD_FILE;
  BY_HANDLE_FILE_INFORMATION info;
  if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
      !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory) {
    CloseHandle(h);
    return IMG_BAD_FILE;
  }
  return h;
}
static void close_path(ImgFile h) {
  CloseHandle(h);
}
static int handle_path(ImgFile h, char out[IMG_PATH_CAP]) {
  wchar_t wide[IMG_PATH_CAP];
  DWORD n = GetFinalPathNameByHandleW(h, wide, IMG_PATH_CAP, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  return n > 0 && n < IMG_PATH_CAP && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, out, IMG_PATH_CAP,
                                                         NULL, NULL) > 0;
}
static FILE *open_stream(ImgFile h) {
  int fd = _open_osfhandle((intptr_t)h, _O_BINARY | _O_RDONLY);
  if (fd < 0) {
    CloseHandle(h);
    return NULL;
  }
  FILE *f = _fdopen(fd, "rb");
  if (!f)
    _close(fd);
  return f;
}
#else
typedef int ImgFile;
#define IMG_BAD_FILE (-1)

static ImgFile open_path(const char *path, int directory) {
  int fd = open(path, O_RDONLY | O_CLOEXEC | (directory ? O_DIRECTORY : O_NONBLOCK));
  if (fd < 0)
    return IMG_BAD_FILE;
  struct stat st;
  if (fstat(fd, &st) || (directory ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode))) {
    close(fd);
    return IMG_BAD_FILE;
  }
  return fd;
}
static void close_path(ImgFile fd) {
  close(fd);
}
static int handle_path(ImgFile fd, char out[IMG_PATH_CAP]) {
#ifdef __APPLE__
  return fcntl(fd, F_GETPATH, out) == 0;
#else
  char link[64];
  snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(link, out, IMG_PATH_CAP);
  if (n <= 0 || n >= IMG_PATH_CAP)
    return 0;
  out[n] = 0;
  return 1;
#endif
}
static FILE *open_stream(ImgFile fd) {
  FILE *f = fdopen(fd, "rb");
  if (!f)
    close(fd);
  return f;
}
#endif

FILE *img_open_local(const char *path, const char *const *roots, int n) {
  ImgFile file = open_path(path, 0);
  if (file == IMG_BAD_FILE)
    return NULL;

  char opened[IMG_PATH_CAP], root[IMG_PATH_CAP];
  if (handle_path(file, opened)) {
    for (int i = 0; i < n; i++) {
      if (!roots[i] || !roots[i][0])
        continue;
      ImgFile dir = open_path(roots[i], 1);
      if (dir == IMG_BAD_FILE)
        continue;
      const char *allowed[] = { root };
      int inside = handle_path(dir, root) && img_file_allowed(opened, allowed, 1);
      close_path(dir);
      if (inside)
        return open_stream(file); /* Read from the same handle that was validated. */
    }
  }
  close_path(file);
  return NULL;
}

void img_url_mend(const char *url, char *out, size_t cap) {
  size_t n = 0, len;
  while (*url && (unsigned char)*url <= ' ')
    url++;
  len = strlen(url);
  while (len && (unsigned char)url[len - 1] <= ' ')
    len--;
  out[0] = 0;
  if (len > 2 && url[0] == '/' && url[1] == '/')
    n = (size_t)snprintf(out, cap, "https:");
  for (size_t i = 0; i < len && n + 4 < cap; i++)
    if ((unsigned char)url[i] <= ' ')
      n += (size_t)snprintf(out + n, cap - n, "%%%02X", (unsigned char)url[i]);
    else {
      out[n++] = url[i];
      out[n] = 0;
    }
}

int img_webp_first(const unsigned char *data, size_t len, size_t *at, size_t *n) {
  if (len < 30 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WEBPVP8X", 8) || !(data[20] & 2))
    return 0;
  for (size_t p = 12; len - p > 8;) {
    size_t size = data[p + 4] | (size_t)data[p + 5] << 8 | (size_t)data[p + 6] << 16 | (size_t)data[p + 7] << 24;
    size_t left = len - p - 8;
    if (!memcmp(data + p, "ANMF", 4)) { /* 16 bytes about the frame, then its chunks */
      if (size > left)
        size = left;
      if (size <= 16)
        return 0;
      *at = p + 8 + 16;
      *n = size - 16;
      return 1;
    }
    if (size >= left)
      return 0;
    p += 8 + size + (size & 1);
    if (p >= len)
      return 0;
  }
  return 0;
}

int img_is_blank(const unsigned char *rgba, int w, int h) {
  if (w < 4 && h < 4)
    return 1;
  for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; i++)
    if (rgba[i * 4 + 3] > 16)
      return 0;
  return 1;
}

static int jpeg_progressive(const unsigned char *d, size_t n) { /* its frame header: SOF2, before the first scan */
  if (n < 4 || d[0] != 0xff || d[1] != 0xd8)
    return 0;
  for (size_t i = 2; i + 4 <= n;) {
    if (d[i] != 0xff || d[i + 1] == 0xff || !d[i + 1]) {
      i++; /* (filling, or bytes between two segments) */
      continue;
    }
    int m = d[i + 1];
    if (m == 0xc2)
      return 1;
    if (m == 0xc0 || m == 0xc1 || m == 0xda || m == 0xd9)
      return 0;
    if (m == 1 || (m >= 0xd0 && m <= 0xd8))
      i += 2; /* (markers with no length) */
    else
      i += 2 + ((size_t)d[i + 2] << 8 | d[i + 3]);
  }
  return 0;
}
long long img_decode_bytes(const unsigned char *data, size_t len, long long w, long long h) {
  if (!img_pixels_ok(w, h))
    return 0; /* (it is not decoded) */
  return w * h * (jpeg_progressive(data, len) ? 13 : 6);
}
