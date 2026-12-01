/* PS5: libc functions no module a title loads exports, defined inside the title.
 *
 * ps5/tools/link.sh keeps these names local (the native tool refuses a title that exports libc names), as PS5
 * Longshot Plus does in host/ps5/longshot_ps5.c and its link.sh's local map. */
#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <sys/syscall.h>
#include <unistd.h>

/* abseil's raw logging (inside Dawn) writes with syscall(SYS_write, fd, buffer, length): passed to write();
 * any other number fails with ENOSYS (Longshot answers every number that way). */
int syscall(int number, ...)
{
   if (number == SYS_write) {
      va_list args;
      va_start(args, number);
      int fd = va_arg(args, int);
      const void *buffer = va_arg(args, const void *);
      size_t length = va_arg(args, size_t);
      va_end(args);
      return (int)write(fd, buffer, length);
   }
   errno = ENOSYS;
   return -1;
}

/* No terminal on the console: standard error goes to klog (Longshot's host/ps5/win32_ps5.c). */
int isatty(int fd)
{
   (void)fd;
   return 0;
}

/* No processes and no file owners on the console. Callers: SDL3's process creation (setsid, vfork), ImGui's
 * default "open in shell" (fork), SQLite's unix VFS (fchown). Each fails as a POSIX system without them would. */
pid_t fork(void)
{
   errno = ENOSYS;
   return -1;
}

pid_t vfork(void)
{
   errno = ENOSYS;
   return -1;
}

pid_t setsid(void)
{
   errno = ENOSYS;
   return -1;
}

int fchown(int fd, uid_t owner, gid_t group)
{
   (void)fd;
   (void)owner;
   (void)group;
   errno = ENOSYS;
   return -1;
}

/* The runtime's crash report (src/runtime/main.cpp): signal names, and a call stack's frames as addresses
 * (backtrace itself is the platform layer's, bound by PS5_Vulkan's link recipe). */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *strsignal(int sig)
{
   static char unknown[32];
   switch (sig) {
   case SIGSEGV: return "Segmentation fault";
   case SIGBUS: return "Bus error";
   case SIGILL: return "Illegal instruction";
   case SIGFPE: return "Floating point exception";
   case SIGABRT: return "Abort trap";
   case SIGTRAP: return "Trace/BPT trap";
   case SIGINT: return "Interrupt";
   case SIGTERM: return "Terminated";
   case SIGPIPE: return "Broken pipe";
   }
   snprintf(unknown, sizeof unknown, "Signal %d", sig);
   return unknown;
}

char **backtrace_symbols(void *const *frames, int count)
{
   if (count <= 0)
      return NULL;
   /* one block: the pointer array, then each "0x<address>" (free() releases it all, as glibc's) */
   const size_t each = 2 + 16 + 1;
   char **out = malloc((size_t)count * (sizeof(char *) + each));
   if (!out)
      return NULL;
   char *text = (char *)(out + count);
   for (int i = 0; i < count; i++) {
      out[i] = text + (size_t)i * each;
      snprintf(out[i], each, "%p", frames[i]);
   }
   return out;
}

/* No symbolic links in a title's folders: every path "is not a link" (libc++'s std::filesystem). */
ssize_t readlinkat(int fd, const char *path, char *buffer, size_t size)
{
   (void)fd;
   (void)path;
   (void)buffer;
   (void)size;
   errno = EINVAL;
   return -1;
}

/* Path limits (libc++'s std::filesystem): FreeBSD's PATH_MAX and NAME_MAX; anything else is unknown. */
long pathconf(const char *path, int name)
{
   (void)path;
   switch (name) {
   case _PC_PATH_MAX: return 1024;
   case _PC_NAME_MAX: return 255;
   }
   errno = EINVAL;
   return -1;
}

/* The working folder. A title may not chdir ("Operation not permitted") and the console's getcwd import lands on
 * an address that is not code (the first boot crashed in it: src/runtime/main.cpp logSessionHeader). The
 * working folder is taken as the title's user folder (R2_USER_DIR, ps5/game/ps5_startup.cpp), else "/". */
char *getcwd(char *buffer, size_t size)
{
   const char *dir = getenv("R2_USER_DIR");
   if (!dir || !*dir)
      dir = "/";
   const size_t length = strlen(dir);
   if (!buffer) {
      size = size ? size : length + 1;
      buffer = malloc(size);
      if (!buffer) {
         errno = ENOMEM;
         return NULL;
      }
   }
   if (length + 1 > size) {
      errno = ERANGE;
      return NULL;
   }
   memcpy(buffer, dir, length + 1);
   return buffer;
}

/* No symbolic links in a title's folders: lstat is stat. SQLite (Aurora's caches) resolves every database's path
 * with lstat first and gives up ("unable to open database file") on any error but ENOENT; the console's lstat
 * import is not to be relied on (its getcwd crashed, chdir is refused). */
#include <sys/stat.h>
int lstat(const char *path, struct stat *st)
{
   return stat(path, st);
}
