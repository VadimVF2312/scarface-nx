#pragma once
// devkitA64's newlib is not glibc: it has no pread, no fseeko and no pthread_setname_np. The runtime uses all three
// (disc.cpp reads the image at offsets, files.cpp seeks 64-bit, threads name themselves for the profiler). Force-
// included into the Switch build's C and C++ sources; switch_platform.cpp implements them.
#include <cstdio>
#include <pthread.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

ssize_t pread(int fd, void* buf, size_t count, off_t offset);
int fseeko(FILE* stream, off_t offset, int whence);
int pthread_setname_np(pthread_t thread, const char* name);
// -std=c++20 sets __STRICT_ANSI__, which hides newlib's POSIX setenv although libc has it.
int setenv(const char* name, const char* value, int overwrite);
int unsetenv(const char* name);

#ifdef __cplusplus
}
#endif
