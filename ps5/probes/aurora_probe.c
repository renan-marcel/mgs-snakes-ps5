/* PS5 port, M3: Aurora through Dawn on the console (from extern/aurora/examples/simple.c).
 *
 * Aurora starts with the PS5 display-plane surface (patches/aurora/0054), then clears the screen red, green
 * and blue for 2 s each (GXClear), 600 frames, and closes. The log is
 * /data/homebrew/PPSA99202/logs/aurora_probe.txt: Aurora's own lines, then "aurora_probe: ..." ones. */
#include <aurora/aurora.h>
#include <aurora/event.h>
#include <dolphin/gx.h>
#include <dolphin/gx/GXAurora.h>

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "logfile.h"
#include "platform.h"

#define TITLE_ID "PPSA99202"
#define FRAMES 600

static const char *
level_name(AuroraLogLevel level)
{
   switch (level) {
   case LOG_DEBUG: return "DEBUG";
   case LOG_INFO: return "INFO";
   case LOG_WARNING: return "WARNING";
   case LOG_ERROR: return "ERROR";
   case LOG_FATAL: return "FATAL";
   }
   return "?";
}

static void
log_callback(AuroraLogLevel level, const char *module, const char *message, unsigned int len)
{
   logfile_line("[%s %s] %.*s", level_name(level), module, (int)len, message);
}

int
main(int argc, char *argv[])
{
   platform_init("aurora_probe");
   const int log_error = logfile_open(TITLE_ID, "aurora_probe");
   logfile_line("aurora_probe: start (log file: %s)", log_error ? strerror(log_error) : "open");

   char user_path[160], cache_path[160];
   snprintf(user_path, sizeof user_path, "%suser", logfile_title_folder());
   snprintf(cache_path, sizeof cache_path, "%scache", logfile_title_folder());
   (void)mkdir(user_path, 0777);   /* (Aurora's SQLite caches open files in these) */
   (void)mkdir(cache_path, 0777);
   AuroraConfig config;
   memset(&config, 0, sizeof config);
   config.appName = "aurora_probe";
   config.userPath = user_path;
   config.cachePath = cache_path;
   config.desiredBackend = BACKEND_VULKAN;
   config.vsync = true;
   config.logCallback = &log_callback;
   config.logLevel = LOG_INFO;
   config.mem1Size = MEM1_DEFAULT_SIZE;
   config.mem2Size = ARAM_DEFAULT_SIZE;
   config.surface.type = AURORA_SURFACE_PS5_DISPLAY_PLANE;
   config.surface.width = 1920;
   config.surface.height = 1080;
   config.surface.scale = 1.0f;
   config.surface.ps5.refreshMilliHz = 59940;
   logfile_line("aurora_probe: aurora_initialize");
   const AuroraInfo info = aurora_initialize(argc, argv, &config);
   logfile_line("aurora_probe: initialised %ux%u", info.windowSize.width, info.windowSize.height);

   static const GXColor colours[3] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}};
   const double start = now_seconds();
   int frame = 0, skipped = 0;
   while (frame < FRAMES) {
      const AuroraEvent *event = aurora_update();
      int exiting = 0;
      while (event != NULL && event->type != AURORA_NONE) {
         if (event->type == AURORA_EXIT)
            exiting = 1;
         ++event;
      }
      if (exiting) {
         logfile_line("aurora_probe: AURORA_EXIT at frame %d", frame);
         break;
      }
      if (!aurora_begin_frame()) {
         if (++skipped % 60 == 1)
            logfile_line("aurora_probe: aurora_begin_frame false (%d so far)", skipped);
         continue;
      }
      /* GXSetCopyClear only stores the colour for a later GXCopyDisp; Aurora's GXClear clears the EFB now
       * (the first try showed the uncleared EFB: colours flashing) */
      GXSetCopyClear(colours[(frame / 120) % 3], GX_MAX_Z24);
      GXClear(GX_TRUE, GX_TRUE, GX_TRUE, colours[(frame / 120) % 3], GX_MAX_Z24);
      aurora_end_frame();
      if (frame % 60 == 0)
         logfile_line("aurora_probe: frame %d at %.2f s", frame, now_seconds() - start);
      frame++;
   }
   logfile_line("aurora_probe: %d frames in %.2f s (%d begin_frame refusals)", frame, now_seconds() - start, skipped);
   aurora_shutdown();
   logfile_line("aurora_probe: ends");
   return 0;
}
