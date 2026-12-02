#include "logfile.h"

#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static FILE *g_file;          /* logfile_open's file; NULL when the log is stderr itself */
static int g_to_stderr;        /* logfile_open_launch: lines go to stderr, which is the file */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_folder[128];
static char g_path[256];
static double g_start;

static int
make_logs_folder(const char *title_id)
{
   char path[192];
   snprintf(g_folder, sizeof g_folder, "/data/homebrew/%s/", title_id);
   snprintf(path, sizeof path, "%slogs", g_folder);
   if (mkdir(path, 0777) != 0 && errno != EEXIST)
      return errno;
   return 0;
}

int
logfile_open(const char *title_id, const char *name)
{
   int error = make_logs_folder(title_id);
   if (error)
      return error;
   snprintf(g_path, sizeof g_path, "%slogs/%s.txt", g_folder, name);
   g_file = fopen(g_path, "w");
   if (!g_file)
      return errno;
   g_start = now_seconds();
   return 0;
}

static int
by_name(const void *a, const void *b)
{
   return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The oldest <prefix>_*.txt beyond `keep` - 1 (the new one makes `keep`); names sort by their time. */
static void
remove_old(const char *prefix, int keep)
{
   char folder[192];
   snprintf(folder, sizeof folder, "%slogs", g_folder);
   DIR *dir = opendir(folder);
   if (!dir)
      return;
   char *names[256];
   int count = 0;
   const size_t length = strlen(prefix);
   struct dirent *entry;
   while ((entry = readdir(dir)) && count < 256)
      if (!strncmp(entry->d_name, prefix, length) && entry->d_name[length] == '_' && strstr(entry->d_name, ".txt"))
         names[count++] = strdup(entry->d_name);
   closedir(dir);
   qsort(names, (size_t)count, sizeof names[0], by_name);
   for (int i = 0; i < count; i++) {
      if (i < count - (keep - 1)) {
         char path[320];
         snprintf(path, sizeof path, "%s/%s", folder, names[i]);
         unlink(path);
      }
      free(names[i]);
   }
}

static void
on_exit_line(void)
{
   logfile_line("exit() called: the process ends");
}

int
logfile_open_launch(const char *title_id, const char *prefix, int keep)
{
   int error = make_logs_folder(title_id);
   if (error)
      return error;
   remove_old(prefix, keep);
   const time_t now = time(NULL);
   struct tm local;
   localtime_r(&now, &local);
   snprintf(g_path, sizeof g_path, "%slogs/%s_%04d-%02d-%02d_%02d-%02d-%02d.txt", g_folder, prefix,
            local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
   /* stderr becomes the file (platform_init had made it a klog stream nobody here can read) */
   if (!freopen(g_path, "a", stderr))
      return errno;
   /* Line-buffered: a line is one write. Unbuffered, the title's libc writes a line a few bytes at a
      time, and each write to /data costs about a millisecond: a 2 KB line (the settings) held the
      writer - and every thread waiting on rt::logf's lock, the menu's frame among them - for 2.7 s. */
   static char buffer[16384];
   setvbuf(stderr, buffer, _IOLBF, sizeof buffer);
   g_to_stderr = 1;
   g_start = now_seconds();
   atexit(on_exit_line);
   return 0;
}

const char *
logfile_title_folder(void)
{
   return g_folder;
}

const char *
logfile_path(void)
{
   return g_path;
}

void
logfile_line(const char *format, ...)
{
   char line[1024];
   va_list args;
   va_start(args, format);
   vsnprintf(line, sizeof line, format, args);
   va_end(args);
   pthread_mutex_lock(&g_lock);
   if (g_to_stderr) {
      fprintf(stderr, "[%9.3f ps5   ] %s\n", now_seconds() - g_start, line);
   } else {
      say("%s", line);
      if (g_file) {
         fprintf(g_file, "[%8.3f] %s\n", now_seconds() - g_start, line);
         fflush(g_file);
      }
   }
   pthread_mutex_unlock(&g_lock);
}
