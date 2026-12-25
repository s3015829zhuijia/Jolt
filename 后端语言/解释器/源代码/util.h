#ifndef JOLT_UTIL_H
#define JOLT_UTIL_H

#include <stddef.h>
#include <stdint.h>

/* A small growable byte buffer. data is always NUL terminated after buf_put*. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buf;

void buf_init(Buf *b);
void buf_free(Buf *b);
void buf_clear(Buf *b);
void buf_reserve(Buf *b, size_t extra);
void buf_putc(Buf *b, char c);
void buf_putn(Buf *b, const char *s, size_t n);
void buf_puts(Buf *b, const char *s);
void buf_printf(Buf *b, const char *fmt, ...);
char *buf_detach(Buf *b);
char *buf_copy(const Buf *b);

void *xmalloc(size_t n);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);

/* The caller owns the returned buffer. Returns NULL and sets *err on failure. */
char *jolt_read_file(const char *path, size_t *len, char **err);

/* Decode one UTF-8 code point. Returns the byte count, or 0 on invalid input. */
size_t utf8_decode(const unsigned char *s, size_t avail, uint32_t *cp);
int utf8_valid(const char *s, size_t len);
size_t utf8_count(const char *s);
int utf8_ident_start(uint32_t cp);
int utf8_ident_continue(uint32_t cp);

/* Number of terminal columns occupied by a UTF-8 string (best effort). */
size_t utf8_columns(const char *s, size_t ncols);
/* Copy at most ncols terminal columns. Returns the number of bytes copied. */
size_t utf8_take_columns(const char *s, size_t ncols);

void jolt_init_locale(void);
/* Optional fallback root for relative file reads (e.g. Finder launches). */
void jolt_set_program_dir(const char *argv0);

#endif
