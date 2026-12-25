#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <locale.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

static char *g_program_dir = NULL;

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fputs("Jolt: Speicher voll\n", stderr);
        exit(70);
    }
    return p;
}

void *xcalloc(size_t count, size_t size) {
    void *p = calloc(count ? count : 1, size ? size : 1);
    if (!p) {
        fputs("Jolt: Speicher voll\n", stderr);
        exit(70);
    }
    return p;
}

void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fputs("Jolt: Speicher voll\n", stderr);
        exit(70);
    }
    return q;
}

char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *p = xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

char *xstrndup(const char *s, size_t n) {
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

void buf_init(Buf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_free(Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_clear(Buf *b) {
    b->len = 0;
    if (b->data) b->data[0] = '\0';
}

void buf_reserve(Buf *b, size_t extra) {
    size_t need = b->len + extra + 1;
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    b->data = xrealloc(b->data, cap);
    b->cap = cap;
    if (b->len == 0) b->data[0] = '\0';
}

void buf_putc(Buf *b, char c) {
    buf_reserve(b, 1);
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

void buf_putn(Buf *b, const char *s, size_t n) {
    buf_reserve(b, n);
    if (n) memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void buf_puts(Buf *b, const char *s) {
    buf_putn(b, s, strlen(s));
}

void buf_printf(Buf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list cp;
    va_copy(cp, ap);
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#endif
    int n = vsnprintf(NULL, 0, fmt, cp);
#ifdef __clang__
#pragma clang diagnostic pop
#endif
    va_end(cp);
    if (n < 0) {
        va_end(ap);
        return;
    }
    buf_reserve(b, (size_t)n);
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#endif
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap);
#ifdef __clang__
#pragma clang diagnostic pop
#endif
    va_end(ap);
    b->len += (size_t)n;
}

char *buf_detach(Buf *b) {
    char *p = b->data ? b->data : xstrdup("");
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    return p;
}

char *buf_copy(const Buf *b) {
    return xstrndup(b->data ? b->data : "", b->len);
}

void jolt_init_locale(void) {
    static int ready = 0;
    if (ready) return;
    if (!setlocale(LC_CTYPE, "")) {
        if (!setlocale(LC_CTYPE, "C.UTF-8"))
            (void)setlocale(LC_CTYPE, "en_US.UTF-8");
    }
    ready = 1;
}

void jolt_set_program_dir(const char *argv0) {
    free(g_program_dir);
    g_program_dir = NULL;
    if (!argv0 || !*argv0) return;
    char *resolved = realpath(argv0, NULL);
    const char *source = resolved ? resolved : argv0;
    const char *slash = strrchr(source, '/');
    if (!slash) {
        g_program_dir = xstrdup(".");
    } else if (slash == source) {
        g_program_dir = xstrdup("/");
    } else {
        g_program_dir = xstrndup(source, (size_t)(slash - source));
    }
    free(resolved);
}

static FILE *open_with_fallback(const char *path, int *saved_errno) {
    FILE *f = fopen(path, "rb");
    if (f || path[0] == '/' || !g_program_dir) return f;
    *saved_errno = errno;
    Buf candidate;
    buf_init(&candidate);
    buf_printf(&candidate, "%s/%s", g_program_dir, path);
    f = fopen(candidate.data, "rb");
    if (!f) {
        buf_clear(&candidate);
        buf_printf(&candidate, "%s/../Resources/%s", g_program_dir, path);
        f = fopen(candidate.data, "rb");
    }
    buf_free(&candidate);
    return f;
}

char *jolt_read_file(const char *path, size_t *len, char **err) {
    if (err) *err = NULL;
    int saved_errno = 0;
    FILE *f = open_with_fallback(path, &saved_errno);
    if (!f) {
        if (err) {
            Buf e;
            buf_init(&e);
            buf_printf(&e, "%s", strerror(saved_errno ? saved_errno : ENOENT));
            *err = buf_detach(&e);
        }
        return NULL;
    }
    Buf b;
    buf_init(&b);
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, f)) > 0)
        buf_putn(&b, chunk, got);
    if (ferror(f)) {
        if (err) *err = xstrdup(strerror(errno));
        buf_free(&b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    if (!utf8_valid(b.data ? b.data : "", b.len) ||
        memchr(b.data ? b.data : "", '\0', b.len) != NULL) {
        if (err) *err = xstrdup("kein UTF-8-Text ohne NUL-Bytes");
        buf_free(&b);
        return NULL;
    }
    if (len) *len = b.len;
    return buf_detach(&b);
}

size_t utf8_decode(const unsigned char *s, size_t avail, uint32_t *cp) {
    if (!avail) return 0;
    unsigned char c = s[0];
    if (c < 0x80) {
        *cp = c;
        return 1;
    }
    size_t n;
    uint32_t v;
    if ((c & 0xE0) == 0xC0) {
        n = 2;
        v = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3;
        v = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4;
        v = c & 0x07;
    } else {
        return 0;
    }
    if (avail < n) return 0;
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        v = (v << 6) | (s[i] & 0x3F);
    }
    if ((n == 2 && v < 0x80) || (n == 3 && v < 0x800) ||
        (n == 4 && v < 0x10000) || v > 0x10FFFF ||
        (v >= 0xD800 && v <= 0xDFFF))
        return 0;
    *cp = v;
    return n;
}

int utf8_valid(const char *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        size_t n = utf8_decode((const unsigned char *)s + i, len - i, &cp);
        if (!n) return 0;
        i += n;
    }
    return 1;
}

size_t utf8_count(const char *s) {
    size_t i = 0, count = 0, len = strlen(s);
    while (i < len) {
        uint32_t cp;
        size_t n = utf8_decode((const unsigned char *)s + i, len - i, &cp);
        if (!n) {
            i++;
            count++;
        } else {
            i += n;
            count++;
        }
    }
    return count;
}

static int in_range(uint32_t cp, uint32_t a, uint32_t b) {
    return cp >= a && cp <= b;
}

int utf8_ident_start(uint32_t cp) {
    return cp == '_' || iswalpha((wint_t)cp) != 0;
}

int utf8_ident_continue(uint32_t cp) {
    return cp == '_' || iswalnum((wint_t)cp) != 0 ||
           in_range(cp, 0x0300, 0x036F) || in_range(cp, 0x1AB0, 0x1AFF) ||
           in_range(cp, 0x1DC0, 0x1DFF) || in_range(cp, 0x20D0, 0x20FF) ||
           in_range(cp, 0xFE20, 0xFE2F);
}

/* East Asian wide/fullwidth ranges are enough for this workbench's layout. */
static int cp_columns(uint32_t cp) {
    if (cp == 0) return 0;
    if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return 0;
    if (in_range(cp, 0x300, 0x36F) || in_range(cp, 0x1AB0, 0x1AFF) ||
        in_range(cp, 0x1DC0, 0x1DFF) || in_range(cp, 0x20D0, 0x20FF) ||
        in_range(cp, 0xFE20, 0xFE2F) || cp == 0x200D)
        return 0;
    if (in_range(cp, 0x1100, 0x115F) || in_range(cp, 0x2E80, 0xA4CF) ||
        in_range(cp, 0xAC00, 0xD7A3) || in_range(cp, 0xF900, 0xFAFF) ||
        in_range(cp, 0xFE10, 0xFE6F) || in_range(cp, 0xFF00, 0xFF60) ||
        in_range(cp, 0xFFE0, 0xFFE6) || in_range(cp, 0x1F300, 0x1FAFF) ||
        in_range(cp, 0x20000, 0x3FFFD))
        return 2;
    return 1;
}

size_t utf8_columns(const char *s, size_t ncols) {
    size_t i = 0, col = 0, len = strlen(s);
    while (i < len && col < ncols) {
        uint32_t cp;
        size_t n = utf8_decode((const unsigned char *)s + i, len - i, &cp);
        if (!n) {
            i++;
            col++;
        } else {
            size_t w = (size_t)cp_columns(cp);
            if (w > ncols - col) break;
            i += n;
            col += w;
        }
    }
    return col;
}

size_t utf8_take_columns(const char *s, size_t ncols) {
    size_t i = 0, col = 0, len = strlen(s);
    while (i < len) {
        uint32_t cp;
        size_t n = utf8_decode((const unsigned char *)s + i, len - i, &cp);
        size_t w;
        if (!n) {
            n = 1;
            w = 1;
        } else {
            w = (size_t)cp_columns(cp);
        }
        if (col + w > ncols) break;
        i += n;
        col += w;
    }
    return i;
}
