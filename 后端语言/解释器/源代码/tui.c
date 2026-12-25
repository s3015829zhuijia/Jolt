#include "tui.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "examples.h"
#include "util.h"
#include "workbench.h"

typedef enum {
    C_DEFAULT,
    C_BORDER,
    C_TITLE,
    C_ACCENT,
    C_COMMAND,
    C_OK,
    C_ERR,
    C_MUTED,
    C_BRAND
} Color;

typedef struct {
    char glyph[16];
    unsigned char width;
    unsigned char color;
} Cell;

typedef struct {
    size_t width;
    size_t height;
    Cell *cells;
} Screen;

typedef struct {
    char **items;
    size_t len;
    size_t cap;
} LineList;

static size_t encode_utf8(uint32_t cp, char *out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static void screen_init(Screen *s, size_t w, size_t h) {
    s->width = w ? w : 1;
    s->height = h ? h : 1;
    s->cells = xcalloc(s->width * s->height, sizeof(Cell));
    for (size_t i = 0; i < s->width * s->height; i++) {
        strcpy(s->cells[i].glyph, " ");
        s->cells[i].width = 1;
        s->cells[i].color = C_DEFAULT;
    }
}

static void screen_free(Screen *s) {
    free(s->cells);
    s->cells = NULL;
}

static Cell *cell_at(Screen *s, size_t x, size_t y) {
    return &s->cells[y * s->width + x];
}

/* Writes one UTF-8 string clipped to maxw columns and the screen edge. */
static void screen_put(Screen *s, int x, int y, const char *text, int maxw,
                       Color color) {
    if (!text || y < 0 || (size_t)y >= s->height || x >= (int)s->width || maxw <= 0)
        return;
    int start = x < 0 ? 0 : x;
    int limit = x + maxw;
    if (limit > (int)s->width) limit = (int)s->width;
    if (start >= limit) return;
    int col = start;
    size_t len = strlen(text), i = 0;
    while (i < len && col < limit) {
        uint32_t cp = 0;
        size_t n = utf8_decode((const unsigned char *)text + i, len - i, &cp);
        if (!n) {
            cp = (unsigned char)text[i];
            n = 1;
        }
        if (cp == '\t') {
            int spaces = 4 - ((col - x) % 4);
            for (int k = 0; k < spaces && col < limit; k++, col++) {
                Cell *c = cell_at(s, (size_t)col, (size_t)y);
                strcpy(c->glyph, " ");
                c->width = 1;
                c->color = (unsigned char)color;
            }
            i += n;
            continue;
        }
        if (cp < 0x20 || cp == 0x7F || cp == '\n' || cp == '\r') {
            cp = ' ';
        }
        char glyph[8] = {0};
        size_t glen = encode_utf8(cp, glyph);
        glyph[glen] = '\0';
        size_t w = utf8_columns(glyph, 2);
        if (w == 0) {
            if (col > start) {
                Cell *prev = cell_at(s, (size_t)(col - 1), (size_t)y);
                if (prev->width == 0 && col - 2 >= start)
                    prev = cell_at(s, (size_t)(col - 2), (size_t)y);
                size_t have = strlen(prev->glyph);
                if (have + glen < sizeof prev->glyph) strcat(prev->glyph, glyph);
            }
            i += n;
            continue;
        }
        if (w > 2) w = 2;
        if (col + (int)w > limit) break;
        Cell *c = cell_at(s, (size_t)col, (size_t)y);
        memset(c->glyph, 0, sizeof c->glyph);
        memcpy(c->glyph, glyph, glen + 1);
        c->width = (unsigned char)w;
        c->color = (unsigned char)color;
        if (w == 2) {
            Cell *cont = cell_at(s, (size_t)col + 1, (size_t)y);
            cont->glyph[0] = '\0';
            cont->width = 0;
            cont->color = (unsigned char)color;
        }
        col += (int)w;
        i += n;
    }
}

static void screen_hline(Screen *s, int x, int y, int w, Color color) {
    for (int i = 0; i < w && x + i < (int)s->width; i++)
        if (x + i >= 0) screen_put(s, x + i, y, "─", 1, color);
}

static void draw_box(Screen *s, int x, int y, int w, int h, const char *title,
                     Color title_color) {
    if (w < 2 || h < 2 || x >= (int)s->width || y >= (int)s->height) return;
    screen_put(s, x, y, "╭", 1, C_BORDER);
    screen_hline(s, x + 1, y, w - 2, C_BORDER);
    screen_put(s, x + w - 1, y, "╮", 1, C_BORDER);
    for (int yy = y + 1; yy < y + h - 1 && yy < (int)s->height; yy++) {
        screen_put(s, x, yy, "│", 1, C_BORDER);
        screen_put(s, x + w - 1, yy, "│", 1, C_BORDER);
    }
    screen_put(s, x, y + h - 1, "╰", 1, C_BORDER);
    screen_hline(s, x + 1, y + h - 1, w - 2, C_BORDER);
    screen_put(s, x + w - 1, y + h - 1, "╯", 1, C_BORDER);
    if (title && w > 6) {
        Buf t;
        buf_init(&t);
        buf_printf(&t, " %s ", title);
        screen_put(s, x + 2, y, t.data, w - 4, title_color);
        buf_free(&t);
    }
}

static void line_list_free(LineList *lines) {
    for (size_t i = 0; i < lines->len; i++) free(lines->items[i]);
    free(lines->items);
    lines->items = NULL;
    lines->len = lines->cap = 0;
}

static void line_list_push(LineList *lines, char *line) {
    if (lines->len == lines->cap) {
        lines->cap = lines->cap ? lines->cap * 2 : 16;
        lines->items = xrealloc(lines->items, lines->cap * sizeof(char *));
    }
    lines->items[lines->len++] = line;
}

/* Hard-wrap a UTF-8 text block into lines of at most width columns. */
static void wrap_text(const char *text, size_t width, LineList *out) {
    out->items = NULL;
    out->len = out->cap = 0;
    if (width == 0) width = 1;
    size_t len = strlen(text);
    if (len == 0) return;
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i != len && text[i] != '\n') continue;
        size_t end = i;
        if (end > start && text[end - 1] == '\r') end--;
        size_t n = end - start;
        if (n == 0) {
            if (!(i == len && len > 0)) line_list_push(out, xstrdup(""));
        } else {
            const char *p = text + start;
            size_t remaining = n;
            while (remaining > 0) {
                size_t take = utf8_take_columns(p, width);
                if (take == 0) {
                    uint32_t cp = 0;
                    take = utf8_decode((const unsigned char *)p, remaining, &cp);
                    if (!take) take = 1;
                }
                if (take > remaining) take = remaining;
                line_list_push(out, xstrndup(p, take));
                p += take;
                remaining -= take;
            }
        }
        start = i + 1;
    }
}

static void draw_wrapped(Screen *s, int x, int y, int w, int maxrows,
                         const char *text, Color color, size_t *used_rows) {
    LineList lines;
    wrap_text(text, w > 0 ? (size_t)w : 1, &lines);
    size_t count = 0;
    for (size_t i = 0; i < lines.len && count < (size_t)maxrows; i++, count++)
        screen_put(s, x, y + (int)count, lines.items[i], w, color);
    line_list_free(&lines);
    if (used_rows) *used_rows = count;
}

static const char *ansi_for(Color c) {
    switch (c) {
    case C_DEFAULT: return "\x1b[0m";
    case C_BORDER: return "\x1b[38;5;67m";
    case C_TITLE: return "\x1b[38;5;117m";
    case C_ACCENT: return "\x1b[38;5;179m";
    case C_COMMAND: return "\x1b[38;5;114m";
    case C_OK: return "\x1b[38;5;114m";
    case C_ERR: return "\x1b[38;5;203m";
    case C_MUTED: return "\x1b[38;5;244m";
    case C_BRAND: return "\x1b[38;5;208m";
    }
    return "\x1b[0m";
}

static void screen_print(Screen *s, int ansi) {
    for (size_t y = 0; y < s->height; y++) {
        Color current = C_DEFAULT;
        if (ansi) fputs(ansi_for(C_DEFAULT), stdout);
        for (size_t x = 0; x < s->width; x++) {
            Cell *c = cell_at(s, x, y);
            if (c->width == 0) continue;
            Color color = (Color)c->color;
            if (ansi && color != current) {
                fputs(ansi_for(color), stdout);
                current = color;
            }
            fputs(c->glyph, stdout);
        }
        if (ansi) fputs("\x1b[0m", stdout);
        fputc('\n', stdout);
    }
}

static void draw_source(Screen *s, int x, int y, int w, int h,
                        const Workbench *wb) {
    if (wb->show_help) {
        size_t count = 0;
        const char *const *help = jolt_help_lines(&count);
        for (int row = 0; row < h; row++) {
            if ((size_t)row >= count) break;
            Color color = row == 0 ? C_TITLE : C_DEFAULT;
            screen_put(s, x, y + row, help[row], w, color);
        }
        return;
    }
    const char *src = wb->source ? wb->source : "";
    const char *p = src;
    size_t lineno = 1;
    for (int row = 0; row < h; row++) {
        if (!*p) break;
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len && p[len - 1] == '\r') len--;
        Buf line;
        buf_init(&line);
        buf_printf(&line, "%3zu │ ", lineno);
        size_t prefix_len = line.len;
        buf_putn(&line, p, len);
        screen_put(s, x, y + row, line.data, w, C_DEFAULT);
        /* Give line-number columns their own tint without moving the text. */
        screen_put(s, x, y + row, line.data, (int)prefix_len - 3, C_MUTED);
        buf_free(&line);
        lineno++;
        if (!nl) break;
        p = nl + 1;
    }
}

static void draw_signals(Screen *s, int x, int y, int w, int h,
                         const Workbench *wb) {
    size_t used = 0;
    if (!wb->runtime) {
        screen_put(s, x, y, "— noch nicht ausgeführt —", w, C_MUTED);
        used = 1;
    } else {
        size_t count = runtime_signal_count(wb->runtime);
        if (count == 0) {
            screen_put(s, x, y, "— keine Signale —", w, C_MUTED);
            used = 1;
        }
        for (size_t i = 0; i < count && (int)used < h; i++) {
            Buf line;
            buf_init(&line);
            buf_printf(&line, "%s = ", runtime_signal_name(wb->runtime, i));
            value_display(&line, runtime_signal_value(wb->runtime, i));
            screen_put(s, x, y + (int)used, line.data, w, C_ACCENT);
            buf_free(&line);
            used++;
        }
    }
    if (used > 0 && (int)used < h) used++; /* breathing room */
    if ((int)used >= h) return;
    screen_put(s, x, y + (int)used, "EREIGNISKNOTEN", w, C_TITLE);
    used++;
    Buf events;
    buf_init(&events);
    size_t nev = 0;
    if (!wb->runtime) {
        buf_puts(&events, "— noch nicht ausgeführt —");
    } else {
        nev = runtime_event_count(wb->runtime);
        if (nev == 0) {
            buf_puts(&events, "— keine Ereignisse —");
        } else {
            for (size_t i = 0; i < nev; i++) {
                if (i) buf_puts(&events, " · ");
                buf_puts(&events, runtime_event_name(wb->runtime, i));
            }
        }
    }
    size_t got = 0;
    if ((int)used < h)
        draw_wrapped(s, x, y + (int)used, w, h - (int)used, events.data,
                     nev ? C_COMMAND : C_MUTED, &got);
    buf_free(&events);
}

static void draw_examples(Screen *s, int x, int y, int w, int rows) {
    if (rows <= 0) return;
    screen_put(s, x, y, "BEISPIELE", w, C_TITLE);
    if (rows >= 6) {
        for (size_t i = 1; i <= JOLT_EXAMPLE_COUNT; i++) {
            Buf line;
            buf_init(&line);
            buf_printf(&line, "%zu %s", i, jolt_example_label(i));
            screen_put(s, x, y + (int)i, line.data, w, C_DEFAULT);
            buf_free(&line);
        }
        screen_put(s, x, y + 5, "beispiel 1..4", w, C_MUTED);
    } else {
        for (int i = 1; i < rows; i++) {
            Buf line;
            buf_init(&line);
            buf_printf(&line, "%d %s", i, jolt_example_label((size_t)i));
            screen_put(s, x, y + i, line.data, w, C_DEFAULT);
            buf_free(&line);
        }
    }
}

static void render_workbench(Screen *s, const Workbench *wb) {
    size_t W = s->width, H = s->height;
    Buf header;
    buf_init(&header);
    buf_puts(&header, "JOLT / DRAHT");
    screen_put(s, 1, 0, header.data, (int)W - 2, C_BRAND);
    if (W >= 58) {
        screen_put(s, 16, 0, "reaktive Ereignissprache", (int)W - 42, C_MUTED);
    }
    Buf right;
    buf_init(&right);
    buf_printf(&right, "jolt://draht  ● %s", wb->error ? "FEHLER" : "BEREIT");
    int rw = (int)utf8_columns(right.data, 1000);
    if ((size_t)rw + 2 < W) {
        screen_put(s, (int)W - rw - 2, 0, right.data, rw + 1,
                   wb->error ? C_ERR : C_OK);
    }
    buf_free(&header);
    buf_free(&right);
    if (H < 9 || W < 40) {
        screen_put(s, 1, H > 2 ? (int)H - 2 : 1, wb->status, (int)W - 2,
                   wb->error ? C_ERR : C_OK);
        return;
    }
    size_t sum = H - 7;
    size_t out_h = H / 4;
    if (out_h < 3) out_h = 3;
    if (out_h > 9) out_h = 9;
    if (out_h > sum) out_h = sum;
    size_t body_h = sum - out_h;
    int right_w = W >= 96 ? 33 : W >= 80 ? 29 : (int)W / 3;
    if (right_w < 16) right_w = 16;
    int left_w = (int)W - right_w - 1;
    if (left_w < 2) left_w = (int)W;
    int left_x = 0, right_x = left_w + 1;
    draw_box(s, left_x, 1, left_w, (int)body_h + 2, "REAKTIVES PROGRAMM", C_TITLE);
    if (right_x + right_w <= (int)W)
        draw_box(s, right_x, 1, right_w, (int)body_h + 2, "SIGNALBEREICH", C_TITLE);
    if (body_h > 0) {
        draw_source(s, left_x + 2, 2, left_w - 4, (int)body_h, wb);
        if (right_x + right_w <= (int)W) {
            int rx = right_x + 2, rwi = right_w - 4;
            int rows = (int)body_h;
            int ex_rows = rows >= 10 ? 6 : rows >= 6 ? 4 : 0;
            int top_rows = rows - ex_rows;
            draw_signals(s, rx, 2, rwi, top_rows, wb);
            if (ex_rows) draw_examples(s, rx, 2 + top_rows, rwi, ex_rows);
        }
    }
    int out_y = 3 + (int)body_h;
    draw_box(s, 0, out_y, (int)W, (int)out_h + 2, "EREIGNIS-AUSGABE", C_TITLE);
    if (out_h > 0) {
        const char *output = wb->output.data ? wb->output.data : "";
        if (!*output) {
            screen_put(s, 2, out_y + 1, "— noch keine Ausgabe · starte führt den Quelltext aus —",
                       (int)W - 4, C_MUTED);
        } else {
            LineList lines;
            wrap_text(output, W > 5 ? W - 4 : 1, &lines);
            size_t show = lines.len < out_h ? lines.len : out_h;
            size_t skip = lines.len - show;
            for (size_t i = 0; i < show; i++) {
                screen_put(s, 2, out_y + 1 + (int)(out_h - show + i),
                           lines.items[skip + i], (int)W - 4,
                           wb->error ? C_ERR : C_DEFAULT);
            }
            line_list_free(&lines);
        }
    }
    int cmd_y = out_y + (int)out_h + 2;
    screen_put(s, 1, cmd_y,
               "[starte] [beispiel 1] [leeren] [hilfe] [bearbeiten] [ende]",
               (int)W - 2, C_COMMAND);
    screen_put(s, 1, cmd_y + 1, wb->status, (int)W - 2, wb->error ? C_ERR : C_OK);
}

static int parse_dimension(const char *text, size_t *out) {
    if (!text || !*text) return 0;
    char *end = NULL;
    errno = 0;
    unsigned long v = strtoul(text, &end, 10);
    if (errno || !end || *end || v == 0 || v > 1000) return 0;
    *out = (size_t)v;
    return 1;
}

static void strip_newline(char *line) {
    size_t n = strlen(line);
    if (n && line[n - 1] == '\n') line[--n] = '\0';
    if (n && line[n - 1] == '\r') line[--n] = '\0';
}

static void tty_dimensions(size_t *width, size_t *height) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 &&
        ws.ws_col >= 40 && ws.ws_row >= 12) {
        *width = ws.ws_col;
        *height = ws.ws_row;
    }
}

static int read_editor(Workbench *wb, int tty) {
    Buf source;
    buf_init(&source);
    if (!tty) fputs("bearbeiten> ", stdout);
    else fputs("bearbeiten> ", stdout);
    fflush(stdout);
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    while ((n = getline(&line, &cap, stdin)) >= 0) {
        (void)n;
        strip_newline(line);
        if (!strcmp(line, ":ende")) break;
        buf_puts(&source, line);
        buf_putc(&source, '\n');
        fputs(tty ? "bearbeiten> " : "bearbeiten> ", stdout);
        fflush(stdout);
    }
    free(line);
    workbench_apply_source(wb, source.data ? source.data : "");
    buf_free(&source);
    return 0;
}

int tui_run(int argc, char **argv) {
    size_t width = 100, height = 30;
    int dump = 0, width_set = 0, height_set = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--dump")) {
            dump = 1;
        } else if (!strcmp(argv[i], "--width") && i + 1 < argc) {
            if (!parse_dimension(argv[++i], &width)) {
                fputs("Jolt: --width erwartet eine Zahl von 1 bis 1000\n", stderr);
                return 2;
            }
            width_set = 1;
        } else if (!strcmp(argv[i], "--height") && i + 1 < argc) {
            if (!parse_dimension(argv[++i], &height)) {
                fputs("Jolt: --height erwartet eine Zahl von 1 bis 1000\n", stderr);
                return 2;
            }
            height_set = 1;
        } else {
            fprintf(stderr, "Jolt: unbekannte ui-Option '%s'\n", argv[i]);
            return 2;
        }
    }
    int tty = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    if (!dump && tty) {
        if (!width_set || !height_set) {
            size_t dw = width, dh = height;
            tty_dimensions(&dw, &dh);
            if (!width_set) width = dw;
            if (!height_set) height = dh;
        }
    }
    Workbench wb;
    workbench_init(&wb);
    if (dump) {
        Screen screen;
        screen_init(&screen, width, height);
        render_workbench(&screen, &wb);
        screen_print(&screen, 0);
        screen_free(&screen);
        workbench_free(&wb);
        return 0;
    }
    char *line = NULL;
    size_t cap = 0;
    if (tty) fputs("\x1b[2J\x1b[H", stdout);
    for (;;) {
        size_t render_h = tty && height > 2 ? height - 1 : height;
        Screen screen;
        screen_init(&screen, width, render_h);
        render_workbench(&screen, &wb);
        if (tty) {
            fputs("\x1b[2J\x1b[H", stdout);
            screen_print(&screen, 1);
            screen_free(&screen);
            printf("\x1b[%zu;1H\x1b[2K", height);
        } else {
            screen_print(&screen, 0);
            screen_free(&screen);
        }
        fputs("jolt> ", stdout);
        fflush(stdout);
        ssize_t got = getline(&line, &cap, stdin);
        if (got < 0) break;
        strip_newline(line);
        int rc = workbench_command(&wb, line);
        if (rc == 1) break;
        if (rc == 2) {
            if (tty) {
                printf("\x1b[%zu;1H\x1b[2K", height);
                fputs("Mehrzeilige Eingabe · :ende beendet die Bearbeitung\n", stdout);
            } else {
                fputc('\n', stdout);
            }
            read_editor(&wb, tty);
        }
    }
    free(line);
    if (tty) {
        fputs("\x1b[2J\x1b[HJolt beendet.\n", stdout);
        fflush(stdout);
    }
    workbench_free(&wb);
    return 0;
}

char *tui_summary(void) {
    Buf b;
    buf_init(&b);
    buf_puts(&b,
             "JOLT DRAHT · Terminal-UI-Kurzfassung\n"
             "Titel: JOLT / DRAHT\n"
             "Raster: 100 Spalten × 30 Zeilen (Standard)\n"
             "Wurzel: spalte hülle\n"
             "  zeile kopf: marke · adresse · anzeige\n"
             "  zeile rumpf: spalte links (editor, konsole) · spalte rechts (signale, ereignisse, beispiele)\n"
             "  zeile befehle: aktion starte · aktion beispiel:1 · aktion leeren · aktion hilfe · aktion bearbeiten · aktion ende\n"
             "  kasten meldung: statusleiste\n"
             "Darstellung: reines C, Zeichenraster mit ANSI-Farben im Terminal\n"
             "Grafikbrowser: Jolt.app (AppKit, CoreGraphics und CoreText)\n");
    return buf_detach(&b);
}
