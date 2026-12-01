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
