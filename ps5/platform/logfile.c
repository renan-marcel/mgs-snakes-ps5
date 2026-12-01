#include "logfile.h"

#include "platform.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

static FILE *g_file;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_folder[128];
static double g_start;

int
logfile_open(const char *title_id, const char *name)
{
   char path[192];
   snprintf(g_folder, sizeof g_folder, "/data/homebrew/%s/", title_id);
   snprintf(path, sizeof path, "%slogs", g_folder);
   if (mkdir(path, 0777) != 0 && errno != EEXIST)
      return errno;
   snprintf(path, sizeof path, "%slogs/%s.txt", g_folder, name);
   g_file = fopen(path, "w");
   if (!g_file)
      return errno;
   g_start = now_seconds();
   return 0;
}

const char *
logfile_title_folder(void)
{
   return g_folder;
}

void
logfile_line(const char *format, ...)
{
   char line[1024];
   va_list args;
   va_start(args, format);
   vsnprintf(line, sizeof line, format, args);
   va_end(args);
   say("%s", line);
   pthread_mutex_lock(&g_lock);
   if (g_file) {
      fprintf(g_file, "[%8.3f] %s\n", now_seconds() - g_start, line);
      fflush(g_file);
   }
   pthread_mutex_unlock(&g_lock);
}
