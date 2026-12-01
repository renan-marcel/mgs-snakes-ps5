/* PS5: a log file in the title folder, read back over FTP: /data/homebrew/<titleId>/logs/<name>.txt
 * (PS5 Longshot Plus keeps its logs in the same place). Every line also goes to klog (platform.h say()). */
#ifndef PS5_LOGFILE_H
#define PS5_LOGFILE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Makes /data/homebrew/<titleId>/logs/ and opens <name>.txt there, truncated. 0 on success, else errno. */
int logfile_open(const char *title_id, const char *name);

/* One line (no newline needed), written and flushed at once; safe from several threads. */
void logfile_line(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* The title folder (/data/homebrew/<titleId>/) with a trailing slash, after logfile_open. */
const char *logfile_title_folder(void);

#ifdef __cplusplus
}
#endif

#endif
