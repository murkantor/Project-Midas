#ifndef _IN_LOGSANITIZE_H
#define _IN_LOGSANITIZE_H

/* One line of a log or report as it may leave this machine (logsanitize.c):
 * the crash report writes every line through it (crash_report.c), the match
 * log upload every uploaded line (netlogup_io.c). No libc, no heap, no
 * state: safe in a crash handler.
 *
 * in   one line, NUL-terminated (a trailing \n is kept)
 * out  cap bytes; the result is NUL-terminated and cut to fit
 * home the home folder as the environment has it ("" or NULL = none)
 * tag  what the home folder becomes ("%USERPROFILE%" / "~")
 * Returns the length written. */
int portLogSanitize(const char *in, char *out, int cap, const char *home, const char *tag);

#endif
