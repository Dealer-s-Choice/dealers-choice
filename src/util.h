/*
 util.h
 https://github.com/Dealer-s-Choice/dealers_choice

 MIT License

 Copyright (c) 2025 Andy Alt

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.

*/

#ifndef __UTIL_H
#define __UTIL_H

extern bool verbose;
extern bool dc_debug;     /* level-2 verbosity (--debug); gates DC_LOG_DEBUG */
extern bool dc_test_mode; /* deterministic test mode; set from the DC_TEST env var */

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))

/* The value of a macro, as a string literal. */
#define DC_STR(x) DC_STR_(x)
#define DC_STR_(x) #x

#ifdef _MSC_VER
#define strcasecmp _stricmp
#else
#include <strings.h> /* strcasecmp */
#endif

typedef struct {
  char data[2048];
  char config[2048];
  char *server_conf_name;
} Path_t;

typedef enum {
  PATH_EXISTS = 1,
  PATH_NOT_FOUND = 2,
  PATH_ERROR = -1,
} EPathState;

/* The absolute path of the running program. Returns false if it does not fit or
 * the system cannot tell (OpenBSD). */
bool get_exe_path(char *buf, size_t size);

/* Find the game data: DEALERSCHOICE_DATADIR in the environment, then places
 * relative to the program, then the path set at build time. Exits if there is
 * none. */
void get_data_dir(Path_t *path);

EPathState check_pathname_state(const char *pathname);

EPathState check_pathname_state(const char *pathname);

int make_directory_recursive(const char *path);

/* Calls fn with the name (no path) of each file in dir that ends in suffix, until fn
 * returns false. Does nothing if dir cannot be read. */
void for_each_file(const char *dir, const char *suffix, bool (*fn)(const char *name, void *data),
                   void *data);

void *real_calloc_wrap(const size_t n, const size_t size, const char *func, int line);
void *real_malloc_wrap(const size_t size, const char *func, int line);

#define calloc_wrap(n, size) real_calloc_wrap(n, size, __func__, __LINE__)
#define malloc_wrap(size) real_malloc_wrap(size, __func__, __LINE__)

void verbose_printf(const char *fmt, ...);

void verbose_puts(const char *s);

typedef enum {
  DC_LOG_DEBUG,
  DC_LOG_INFO,
  DC_LOG_WARN,
  DC_LOG_ERROR,
} DCLogLevel_t;

/* Timestamped logger: prints "YYYY-MM-DD HH:MM:SS [LEVEL] <msg>\n" to stderr.
 * DEBUG is gated by --debug; INFO, WARN and ERROR always print.
 * The message must NOT include a trailing newline (dc_log appends one). */
/* Use the gnu_printf archetype on MinGW: its default "printf" archetype is
 * ms_printf, which rejects C99 conversions like %z (UCRT supports them at
 * runtime, so it's only the compile-time format check that's wrong). gnu_printf
 * is the GNU/glibc behaviour gcc and clang already use elsewhere. */
#if defined(__MINGW32__)
void dc_log(DCLogLevel_t level, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));
#elif defined(__GNUC__)
void dc_log(DCLogLevel_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#else
void dc_log(DCLogLevel_t level, const char *fmt, ...);
#endif

/* Redirect dc_log output to a file (appended, line-buffered). Used by
 * --log-file, mainly so GUI clients with no console can capture diagnostics. */
void dc_log_set_file(const char *path); /* keeps the pointer */
const char *dc_log_get_file(void);      /* NULL if messages go to stderr */

void parse_signed(const char *s, long minv, long maxv, long *out);

void parse_unsigned(const char *s, unsigned long maxv, unsigned long *out);

char *dc_strdup(const char *s);

char *expand_tilde(const char *path);

#endif
