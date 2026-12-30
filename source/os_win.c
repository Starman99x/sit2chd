/* libhfs OS layer for Windows (binary I/O, UTF-8 paths) and POSIX test builds */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define SEEK64 _lseeki64
#else
#include <unistd.h>
#define SEEK64 lseek
#endif
#include "libhfs.h"
#include "os.h"
#define FD(p) ((int)(intptr_t)*(p))
int os_open(void **priv, const char *path, int mode) {
  int fd, fl = (mode == HFS_MODE_RDONLY) ? O_RDONLY : O_RDWR;
#ifdef _WIN32
  wchar_t w[2048];
  if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 2048)) ERROR(EINVAL, "bad path");
  fd = _wopen(w, fl | O_BINARY);
#else
  fd = open(path, fl);
#endif
  if (fd == -1) ERROR(errno, "error opening medium");
  *priv = (void *)(intptr_t)fd; return 0;
fail: return -1;
}
int os_close(void **priv) {
  int fd = FD(priv); *priv = (void *)(intptr_t)-1;
  if (close(fd) == -1) ERROR(errno, "error closing medium");
  return 0;
fail: return -1;
}
int os_same(void **priv, const char *path) { return 0; }
unsigned long os_seek(void **priv, unsigned long off) {
  long long r;
  if (off == (unsigned long)-1) r = SEEK64(FD(priv), 0, SEEK_END);
  else r = SEEK64(FD(priv), (long long)off << HFS_BLOCKSZ_BITS, SEEK_SET);
  if (r == -1) ERROR(errno, "error seeking medium");
  return (unsigned long)(r >> HFS_BLOCKSZ_BITS);
fail: return (unsigned long)-1;
}
unsigned long os_read(void **priv, void *buf, unsigned long len) {
  int r = read(FD(priv), buf, len << HFS_BLOCKSZ_BITS);
  if (r == -1) ERROR(errno, "error reading medium");
  return (unsigned long)r >> HFS_BLOCKSZ_BITS;
fail: return (unsigned long)-1;
}
unsigned long os_write(void **priv, const void *buf, unsigned long len) {
  int r = write(FD(priv), buf, len << HFS_BLOCKSZ_BITS);
  if (r == -1) ERROR(errno, "error writing medium");
  return (unsigned long)r >> HFS_BLOCKSZ_BITS;
fail: return (unsigned long)-1;
}
