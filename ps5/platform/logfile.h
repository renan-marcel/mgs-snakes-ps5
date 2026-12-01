/* PS5: a log file in the title folder, read back over FTP: /data/homebrew/<titleId>/logs/
 * (PS5 Longshot Plus keeps its logs in the same place). The console's klog is not reachable from the PC here,
 * so the file is where a title's lines must go. */
#ifndef PS5_LOGFILE_H
#define PS5_LOGFILE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Makes /data/homebrew/<titleId>/logs/ and opens <name>.txt there, truncated; every line also goes to klog.
 * 0 on success, else errno. (The probes' log.) */
int logfile_open(const char *title_id, const char *name);

/* One log per launch: logs/<prefix>_YYYY-MM-DD_HH-MM-SS.txt, the oldest beyond `keep` removed, and stderr itself
 * made that file, unbuffered: everything the program writes to stderr (its own log lines, fatal errors, the
 * libraries' messages) is on disk before the next line runs, so a crash or a killed process loses nothing.
 * An exit() writes a last line. 0 on success, else errno. */
int logfile_open_launch(const char *title_id, const char *prefix, int keep);

/* One line (no newline needed), written and flushed at once, stamped with the seconds since the open;
 * safe from several threads. */
void logfile_line(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* The title folder (/data/homebrew/<titleId>/) with a trailing slash, after an open. */
const char *logfile_title_folder(void);

/* The open log's path ("" before an open). */
const char *logfile_path(void);

#ifdef __cplusplus
}
#endif

#endif
