#include "gui.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <errno.h>
#include <math.h>
#include <objc/message.h>
#include <objc/objc.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "examples.h"
#include "util.h"
#include "workbench.h"

typedef struct {
    CGFloat r, g, b, a;
} RGBA;

static const RGBA BG = {6 / 255.0, 16 / 255.0, 21 / 255.0, 1.0};
static const RGBA PANEL = {9 / 255.0, 26 / 255.0, 32 / 255.0, 1.0};
static const RGBA PANEL_BORDER = {22 / 255.0, 61 / 255.0, 69 / 255.0, 1.0};
static const RGBA DIVIDER = {19 / 255.0, 48 / 255.0, 55 / 255.0, 1.0};
static const RGBA TEXT = {216 / 255.0, 233 / 255.0, 230 / 255.0, 1.0};
static const RGBA TITLE = {94 / 255.0, 216 / 255.0, 220 / 255.0, 1.0};
static const RGBA MUTED = {89 / 255.0, 134 / 255.0, 144 / 255.0, 1.0};
static const RGBA ACCENT = {239 / 255.0, 207 / 255.0, 103 / 255.0, 1.0};
static const RGBA GREEN = {111 / 255.0, 218 / 255.0, 152 / 255.0, 1.0};
static const RGBA RED = {240 / 255.0, 115 / 255.0, 115 / 255.0, 1.0};
static const RGBA COMMENT = {84 / 255.0, 129 / 255.0, 137 / 255.0, 1.0};
static const RGBA BUTTON = {11 / 255.0, 37 / 255.0, 45 / 255.0, 1.0};
static const RGBA BUTTON_BORDER = {28 / 255.0, 74 / 255.0, 82 / 255.0, 1.0};
static const RGBA SELECTED = {16 / 255.0, 53 / 255.0, 60 / 255.0, 1.0};
static const RGBA SELECTED_BORDER = {43 / 255.0, 111 / 255.0, 118 / 255.0, 1.0};
static const RGBA CHIP = {12 / 255.0, 38 / 255.0, 45 / 255.0, 1.0};

typedef struct {
    Workbench wb;
    Buf input;
    Buf edit;
    int editing;
    int quit;
} GuiSession;

typedef struct {
    CGContextRef ctx;
    double W;
    double H;
} Painter;

typedef struct {
    const char *start;
    size_t len;
} LineSpan;

static void gui_session_init(GuiSession *s) {
    memset(s, 0, sizeof *s);
    workbench_init(&s->wb);
    buf_init(&s->input);
    buf_init(&s->edit);
}

static void gui_session_free(GuiSession *s) {
    workbench_free(&s->wb);
    buf_free(&s->input);
    buf_free(&s->edit);
}

static size_t append_utf8(Buf *b, uint32_t cp) {
    char out[4];
    size_t n;
    if (cp < 0x80) {
        out[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    buf_putn(b, out, n);
    return n;
}

static Buf *gui_active_buffer(GuiSession *s) {
    return s->editing ? &s->edit : &s->input;
}

static void gui_erase_last(GuiSession *s) {
    Buf *b = gui_active_buffer(s);
    size_t n = b->len;
    if (n == 0) return;
    n--;
    while (n > 0 && (((unsigned char)b->data[n] & 0xC0) == 0x80)) n--;
    b->len = n;
    b->data[n] = '\0';
}

static void gui_append_codepoint(GuiSession *s, uint32_t cp) {
    if (cp == '\n' || cp == '\r' || cp == '\t' || cp == 0x1b || cp < 0x20)
        return;
    append_utf8(gui_active_buffer(s), cp);
}

static void gui_submit(GuiSession *s) {
    if (s->editing) {
        buf_putc(&s->edit, '\n');
        return;
    }
    int rc = workbench_command(&s->wb, s->input.data ? s->input.data : "");
    buf_clear(&s->input);
    if (rc == 1) {
        s->quit = 1;
    } else if (rc == 2) {
        s->editing = 1;
        s->wb.show_help = 0;
        buf_clear(&s->edit);
        buf_puts(&s->edit, s->wb.source ? s->wb.source : "");
    }
}

static void gui_escape(GuiSession *s) {
    if (s->editing) {
        workbench_apply_source(&s->wb, s->edit.data ? s->edit.data : "");
        s->editing = 0;
        buf_clear(&s->edit);
    } else if (s->wb.show_help) {
        (void)workbench_command(&s->wb, "hilfe");
    } else {
        buf_clear(&s->input);
    }
}

static void gui_tab(GuiSession *s) {
    if (s->editing) buf_puts(&s->edit, "  ");
}

static void gui_feed_codepoint(GuiSession *s, uint32_t cp) {
    switch (cp) {
    case '\n':
    case '\r':
        gui_submit(s);
        break;
    case '\t':
        gui_tab(s);
        break;
    case '\b':
    case 0x7f:
        gui_erase_last(s);
        break;
    case 0x1b:
        gui_escape(s);
        break;
    default:
        gui_append_codepoint(s, cp);
        break;
    }
}

static void gui_feed_text(GuiSession *s, const char *text) {
    size_t len = strlen(text), i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t n = utf8_decode((const unsigned char *)text + i, len - i, &cp);
        if (!n) {
            cp = (unsigned char)text[i];
            n = 1;
        }
        gui_feed_codepoint(s, cp);
        i += n;
    }
}

static int hex_value(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decodes the documented --keys escapes: \n \t \b \e \\ \uXXXX \u{...}. */
static void gui_decode_keys(const char *keys, Buf *out) {
    size_t len = strlen(keys), i = 0;
    while (i < len) {
        if (keys[i] != '\\' || i + 1 >= len) {
            buf_putc(out, keys[i++]);
            continue;
        }
        char c = keys[i + 1];
        i += 2;
        if (c == 'n') {
            buf_putc(out, '\n');
        } else if (c == 't') {
            buf_putc(out, '\t');
        } else if (c == 'b') {
            buf_putc(out, '\b');
        } else if (c == 'e') {
            buf_putc(out, '\x1b');
        } else if (c == '\\') {
            buf_putc(out, '\\');
        } else if (c == 'u') {
            uint32_t cp = 0;
            int digits = 0;
            if (i < len && keys[i] == '{') {
                i++;
                while (i < len && keys[i] != '}' && digits < 6) {
                    int h = hex_value((unsigned char)keys[i]);
                    if (h < 0) break;
                    cp = cp * 16u + (uint32_t)h;
                    digits++;
                    i++;
                }
                if (i < len && keys[i] == '}') i++;
            } else {
                while (i < len && digits < 4) {
                    int h = hex_value((unsigned char)keys[i]);
                    if (h < 0) break;
                    cp = cp * 16u + (uint32_t)h;
                    digits++;
                    i++;
                }
            }
            if (digits > 0) append_utf8(out, cp);
        } else {
            /* Unknown escapes keep the escaped character itself. */
            buf_putc(out, c);
        }
    }
}

static void gui_replay_keys(GuiSession *s, const char *keys) {
    Buf decoded;
    buf_init(&decoded);
    gui_decode_keys(keys, &decoded);
    size_t i = 0, len = decoded.len;
    while (i < len && !s->quit) {
        unsigned char c = (unsigned char)decoded.data[i];
        if (c == '\n' || c == '\r' || c == '\t' || c == '\b' || c == 0x7f ||
            c == 0x1b) {
            gui_feed_codepoint(s, c);
            i++;
        } else {
            uint32_t cp = 0;
            size_t n = utf8_decode((const unsigned char *)decoded.data + i,
                                   len - i, &cp);
            if (!n) {
                cp = c;
                n = 1;
            }
            gui_append_codepoint(s, cp);
            i += n;
        }
    }
    buf_free(&decoded);
}

/* ------------------------------------------------------------------------- */
/* CoreGraphics / CoreText painter                                           */
/* ------------------------------------------------------------------------- */

static CGRect top_rect(double H, double x, double y, double w, double h) {
    return CGRectMake(x, H - y - h, w, h);
}

static void set_rgba(CGContextRef ctx, RGBA c) {
    CGContextSetRGBFillColor(ctx, c.r, c.g, c.b, c.a);
}

static void fill_round(Painter *p, double x, double y, double w, double h,
                       double radius, RGBA color) {
    if (w <= 0 || h <= 0) return;
    CGRect r = top_rect(p->H, x, y, w, h);
    CGFloat cr = (CGFloat)fmin(radius, fmin(w, h) / 2.0);
    CGPathRef path = CGPathCreateWithRoundedRect(r, cr, cr, NULL);
    CGContextAddPath(p->ctx, path);
    set_rgba(p->ctx, color);
    CGContextFillPath(p->ctx);
    CGPathRelease(path);
}

static void stroke_round(Painter *p, double x, double y, double w, double h,
                         double radius, RGBA color, double line_width) {
    if (w <= 0 || h <= 0) return;
    CGRect r = top_rect(p->H, x, y, w, h);
    CGFloat cr = (CGFloat)fmin(radius, fmin(w, h) / 2.0);
    CGPathRef path = CGPathCreateWithRoundedRect(r, cr, cr, NULL);
    CGContextAddPath(p->ctx, path);
    CGContextSetRGBStrokeColor(p->ctx, color.r, color.g, color.b, color.a);
    CGContextSetLineWidth(p->ctx, line_width);
    CGContextStrokePath(p->ctx);
    CGPathRelease(path);
}

static void fill_rect(Painter *p, double x, double y, double w, double h,
                      RGBA color) {
    if (w <= 0 || h <= 0) return;
    set_rgba(p->ctx, color);
    CGContextFillRect(p->ctx, top_rect(p->H, x, y, w, h));
}

static void hline(Painter *p, double x, double y, double w, RGBA color) {
    fill_rect(p, x, y, w, 1.0, color);
}

static CFStringRef cf_font_name(const char *font) {
    if (!strcmp(font, "bold")) return CFSTR("HelveticaNeue-Bold");
    if (!strcmp(font, "mono")) return CFSTR("Menlo-Regular");
    if (!strcmp(font, "monobold")) return CFSTR("Menlo-Bold");
    if (!strcmp(font, "medium")) return CFSTR("HelveticaNeue-Medium");
    return CFSTR("HelveticaNeue");
}

static CTLineRef make_line(const char *text, const char *font, double size,
                           CTFontRef *font_out, CFAttributedStringRef *attr_out) {
    CFStringRef str = CFStringCreateWithCString(kCFAllocatorDefault, text ? text : "",
                                                kCFStringEncodingUTF8);
    if (!str) str = CFStringCreateWithCString(kCFAllocatorDefault, "", kCFStringEncodingUTF8);
    CTFontRef f = CTFontCreateWithName(cf_font_name(font), (CGFloat)size, NULL);
    const void *keys[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName};
    const void *values[] = {f, kCFBooleanTrue};
    CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2,
                                               &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    CFAttributedStringRef attr = CFAttributedStringCreate(kCFAllocatorDefault, str, attrs);
    CTLineRef line = CTLineCreateWithAttributedString(attr);
    CFRelease(attrs);
    CFRelease(str);
    *font_out = f;
    *attr_out = attr;
    return line;
}

static double measure_text(const char *text, const char *font, double size) {
    if (!text || !*text) return 0;
    CTFontRef f = NULL;
    CFAttributedStringRef attr = NULL;
    CTLineRef line = make_line(text, font, size, &f, &attr);
    double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    CFRelease(attr);
    CFRelease(f);
    return width;
}

/* Draws text at (x, y) where y is the top of the line. Alignment: 0 left,
 * 1 right, 2 centered. maxw > 0 truncates with an ellipsis. Returns width. */
static double draw_text(Painter *p, const char *text, double x, double y,
                        double size, const char *font, RGBA color,
                        double maxw, int align) {
    if (!text || !*text) return 0;
    CTFontRef f = NULL;
    CFAttributedStringRef attr = NULL;
    CTLineRef line = make_line(text, font, size, &f, &attr);
    double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    if (maxw > 0.5 && width > maxw) {
        CFStringRef ell = CFSTR("…");
        CTFontRef ef = CTFontCreateWithName(cf_font_name(font), (CGFloat)size, NULL);
        const void *ek[] = {kCTFontAttributeName, kCTForegroundColorFromContextAttributeName};
        const void *ev[] = {ef, kCFBooleanTrue};
        CFDictionaryRef ea = CFDictionaryCreate(kCFAllocatorDefault, ek, ev, 2,
                                                &kCFTypeDictionaryKeyCallBacks,
                                                &kCFTypeDictionaryValueCallBacks);
        CFAttributedStringRef eattr = CFAttributedStringCreate(kCFAllocatorDefault, ell, ea);
        CTLineRef eline = CTLineCreateWithAttributedString(eattr);
        CTLineRef truncated = CTLineCreateTruncatedLine(line, maxw,
                                                       kCTLineTruncationEnd, eline);
        if (truncated) {
            CFRelease(line);
            line = truncated;
            width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
            if (width > maxw) width = maxw;
        }
        CFRelease(eline);
        CFRelease(eattr);
        CFRelease(ea);
        CFRelease(ef);
    }
    CGFloat ascent = 0, descent = 0, leading = 0;
    CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
    double draw_x = x;
    if (maxw > 0) {
        if (align == 1) draw_x = x + maxw - width;
        else if (align == 2) draw_x = x + (maxw - width) / 2.0;
    }
    double top = y + (size - (ascent + descent)) / 2.0;
    CGContextSetTextMatrix(p->ctx, CGAffineTransformIdentity);
    CGContextSetRGBFillColor(p->ctx, color.r, color.g, color.b, color.a);
    CGContextSetTextPosition(p->ctx, draw_x, p->H - top - ascent);
    CTLineDraw(line, p->ctx);
    CFRelease(line);
    CFRelease(attr);
    CFRelease(f);
    return width;
}

static void split_lines(const char *text, LineSpan **out_spans, size_t *out_count) {
    LineSpan *spans = NULL;
    size_t count = 0, len = strlen(text), start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i != len && text[i] != '\n') continue;
        if (i == len && i == start) break;
        spans = xrealloc(spans, (count + 1) * sizeof(LineSpan));
        spans[count].start = text + start;
        spans[count].len = i - start;
        if (spans[count].len && spans[count].start[spans[count].len - 1] == '\r')
            spans[count].len--;
        count++;
        start = i + 1;
    }
    *out_spans = spans;
    *out_count = count;
}

static char *span_copy(const LineSpan *span) {
    return xstrndup(span->start, span->len);
}

static void free_spans(LineSpan *spans) {
    free(spans);
}

static void text_wrap_lines(Painter *p, const char *text, double x, double y,
                            double w, int max_rows, double size, const char *font,
                            RGBA color, int tail) {
    if (!text || !*text || max_rows <= 0) return;
    LineSpan *spans = NULL;
    size_t count = 0;
    split_lines(text, &spans, &count);
    size_t start = 0;
    if (tail && count > (size_t)max_rows) start = count - (size_t)max_rows;
    for (int row = 0; row < max_rows && start + (size_t)row < count; row++) {
        char *line = span_copy(&spans[start + (size_t)row]);
        draw_text(p, line, x, y + row * (size + 5.5), size, font, color, w, 0);
        free(line);
    }
    free_spans(spans);
}

static void draw_help_overlay(Painter *p, GuiSession *s, double x, double y,
                              double w, double h) {
    (void)s;
    fill_round(p, x, y, w, h, 11, PANEL);
    stroke_round(p, x, y, w, h, 11, SELECTED_BORDER, 1.2);
    draw_text(p, "JOLT · SPRACHE & BEFEHLE", x + 20, y + 14, 12.5, "bold", TITLE, w - 40, 0);
    hline(p, x + 20, y + 39, w - 40, DIVIDER);
    size_t count = 0;
    const char *const *lines = jolt_help_lines(&count);
    size_t start = count > 0 ? 1 : 0;
    size_t n = count - start;
    size_t mid = (n + 1) / 2;
    double col_w = (w - 56) / 2.0;
    for (size_t k = 0; k < n; k++) {
        size_t col = k < mid ? 0 : 1;
        size_t row = k < mid ? k : k - mid;
        double tx = x + 20 + (double)col * (col_w + 16);
        double ty = y + 52 + (double)row * 20.0;
        if (ty + 14 > y + h - 30) break;
        RGBA c = TEXT;
        if (lines[start + k][0] == '\0') c = MUTED;
        else if (strchr(lines[start + k], ':') &&
                 (lines[start + k][strlen(lines[start + k]) - 1] == ':' ||
                  !strncmp(lines[start + k], "Eingebaute", 10))) c = TITLE;
        draw_text(p, lines[start + k], tx, ty, 11.2, "medium", c, col_w, 0);
    }
    draw_text(p, "Esc schließt die Hilfe · hilfe oder starte wechselt zurück",
              x + 20, y + h - 23, 9.5, "medium", MUTED, w - 40, 0);
}

static void draw_top_bar(Painter *p, GuiSession *s) {
    double W = p->W;
    fill_round(p, 16, 13, 38, 38, 11, BUTTON);
    stroke_round(p, 16, 13, 38, 38, 11, SELECTED_BORDER, 1.3);
    draw_text(p, "J", 16, 19, 23, "bold", TITLE, 38, 2);
    draw_text(p, "JOLT", 63, 12, 15.5, "bold", TEXT, 90, 0);
    draw_text(p, "DRAHT · reaktive Ereignissprache", 63, 32, 9.5, "medium", MUTED, 260, 0);
    double rw = 244;
    fill_round(p, W - 16 - rw, 18, rw, 28, 14, PANEL);
    stroke_round(p, W - 16 - rw, 18, rw, 28, 14, SELECTED_BORDER, 1);
    draw_text(p, "jolt://draht", W - 16 - rw + 14, 25, 10.5, "mono", TITLE, rw - 28, 0);
    draw_text(p, "●", W - 16 - 22, 25, 10.5, "bold", GREEN, 12, 1);
    /* Toolbar */
    static const char *labels[] = {
        "starte", "beispiel 1", "leeren", "hilfe", "bearbeiten", "ende"
    };
    static const RGBA *colors[] = {&ACCENT, &TITLE, &MUTED, &GREEN, &ACCENT, &RED};
    double bx = 16;
    for (size_t i = 0; i < sizeof labels / sizeof labels[0]; i++) {
        double tw = measure_text(labels[i], "medium", 11);
        double bw = tw + 27;
        if (bw < 55) bw = 55;
        fill_round(p, bx, 68, bw, 29, 7, BUTTON);
        stroke_round(p, bx, 68, bw, 29, 7, BUTTON_BORDER, 1);
        draw_text(p, labels[i], bx, 75, 11, "medium", *colors[i], bw, 2);
        bx += bw + 8;
        if (bx > W - 330) break;
    }
    hline(p, 16, 113, W - 32, DIVIDER);
    (void)s;
}

static void draw_panel(Painter *p, double x, double y, double w, double h,
                       const char *title) {
    fill_round(p, x, y, w, h, 10, PANEL);
    stroke_round(p, x, y, w, h, 10, PANEL_BORDER, 1);
    draw_text(p, title, x + 13, y + 11, 9.7, "bold", TITLE, w - 26, 0);
    hline(p, x + 13, y + 32, w - 26, DIVIDER);
}

static double draw_chip(Painter *p, double x, double y, const char *text,
                        double size, RGBA color, double max_x) {
    double tw = measure_text(text, "mono", size);
    double w = tw + 16;
    if (x + w > max_x) return 0;
    fill_round(p, x, y, w, 20, 4.5, CHIP);
    stroke_round(p, x, y, w, 20, 4.5, PANEL_BORDER, 0.8);
    draw_text(p, text, x + 8, y + 3.5, size, "mono", color, w - 16, 0);
    return w;
}

static double chips_flow(Painter *p, double x, double y, double width,
                         double line_h, const char *const *words, size_t count,
                         double size, RGBA color) {
    double cx = x, cy = y;
    for (size_t i = 0; i < count; i++) {
        double w = measure_text(words[i], "mono", size) + 16;
        if (cx > x && cx + w > x + width) {
            cx = x;
            cy += line_h;
        }
        draw_chip(p, cx, cy, words[i], size, color, x + width + 1);
        cx += w + 5;
    }
    return cy + line_h;
}

static const char *keyword_color(const LineSpan *tok) {
    static const char *const decl[] = {"Signal", "funktion", "sei", NULL};
    static const char *const ctrl[] = {
        "bei", "beobachte", "sende", "abschicken", "wenn", "sonst",
        "wiederhole", "solange", "gib", "stopp", "sage", "und", "oder", "nicht", NULL
    };
    static const char *const lit[] = {"wahr", "falsch", "nichts", NULL};
    char *word = xstrndup(tok->start, tok->len);
    const char *kind = "text";
    for (size_t i = 0; decl[i]; i++)
        if (!strcmp(word, decl[i])) kind = "decl";
    for (size_t i = 0; ctrl[i]; i++)
        if (!strcmp(word, ctrl[i])) kind = "ctrl";
    for (size_t i = 0; lit[i]; i++)
        if (!strcmp(word, lit[i])) kind = "lit";
    free(word);
    return kind;
}

/* Lightweight token coloring for the source editor. */
static void draw_code_text(Painter *p, const char *text, size_t len,
                           double x, double y, double size, double maxw) {
    if (maxw <= 0) return;
    double cx = x;
    size_t i = 0;
    while (i < len && cx < x + maxw - 0.5) {
        size_t start;
        const char *kind;
        if (text[i] == '/' && i + 1 < len && text[i + 1] == '/') {
            start = i;
            i = len;
            kind = "comment";
        } else if (text[i] == '"') {
            start = i++;
            while (i < len) {
                if (text[i] == '\\' && i + 1 < len) i += 2;
                else if (text[i] == '"') {
                    i++;
                    break;
                } else i++;
            }
            kind = "str";
        } else if ((unsigned char)text[i] >= '0' && (unsigned char)text[i] <= '9') {
            start = i;
            while (i < len && (((text[i] >= '0' && text[i] <= '9') || text[i] == '.')))
                i++;
            kind = "num";
        } else {
            uint32_t cp = 0;
            size_t n = utf8_decode((const unsigned char *)text + i, len - i, &cp);
            if (!n) {
                cp = (unsigned char)text[i];
                n = 1;
            }
            if (utf8_ident_start(cp)) {
                start = i;
                i += n;
                while (i < len) {
                    uint32_t c2 = 0;
                    size_t n2 = utf8_decode((const unsigned char *)text + i, len - i, &c2);
                    if (!n2 || !utf8_ident_continue(c2)) break;
                    i += n2;
                }
                LineSpan tok = {text + start, i - start};
                kind = keyword_color(&tok);
            } else {
                start = i;
                i += n;
                kind = "punct";
            }
        }
        if (i == start) {
            i++;
            continue;
        }
        char *segment = xstrndup(text + start, i - start);
        RGBA color = TEXT;
        if (!strcmp(kind, "comment")) color = COMMENT;
        else if (!strcmp(kind, "str")) color = ACCENT;
        else if (!strcmp(kind, "num")) color = GREEN;
        else if (!strcmp(kind, "decl")) color = TITLE;
        else if (!strcmp(kind, "ctrl")) color = TITLE;
        else if (!strcmp(kind, "lit")) color = GREEN;
        else if (!strcmp(kind, "punct")) color = MUTED;
        double remaining = x + maxw - cx;
        double got = draw_text(p, segment, cx, y, size, "mono", color,
                               remaining, 0);
        free(segment);
        if (got >= remaining - 0.5) break;
        cx += got;
    }
}

static const char *trim_example_label(const char *label, size_t *name_len) {
    const char *sep = strstr(label, " · ");
    *name_len = sep ? (size_t)(sep - label) : strlen(label);
    return sep ? sep + 3 : label + strlen(label);
}

static size_t source_line_count(const char *source) {
    if (!source || !*source) return 0;
    size_t count = 0, len = strlen(source);
    for (size_t i = 0; i < len; i++) if (source[i] == '\n') count++;
    if (source[len - 1] != '\n') count++;
    return count;
}

static void draw_left_column(Painter *p, GuiSession *s, double x, double y,
                             double w, double h) {
    double ex_h = floor(h * 0.46);
    double syn_h = h - ex_h - 10;
    draw_panel(p, x, y, w, ex_h, "BEISPIELE · 4");
    double row_h = (ex_h - 64) / 4.0;
    if (row_h < 29) row_h = 29;
    int compact = row_h < 37;
    for (size_t i = 1; i <= JOLT_EXAMPLE_COUNT; i++) {
        double ry = y + 40 + (double)(i - 1) * row_h;
        int selected = s->wb.example_index == i;
        if (selected) {
            fill_round(p, x + 8, ry, w - 16, row_h - 4, 6, SELECTED);
            stroke_round(p, x + 8, ry, w - 16, row_h - 4, 6, SELECTED_BORDER, 0.9);
            fill_round(p, x + 8, ry + 5, 3, row_h - 14, 1.5, TITLE);
        }
        char num[8];
        snprintf(num, sizeof num, "%02zu", i);
        double main_y = ry + (compact ? 6 : 5);
        draw_text(p, num, x + 17, ry + 6, 9.5, "mono", selected ? TITLE : MUTED, 25, 0);
        size_t name_len = 0;
        const char *label = jolt_example_label(i);
        const char *file = trim_example_label(label, &name_len);
        char *name = xstrndup(label, name_len);
        draw_text(p, name, x + 42, main_y, 11.2, "medium", TEXT, w - 56, 0);
        if (!compact)
            draw_text(p, file, x + 42, ry + row_h - 19, 8.6, "mono", MUTED,
                      w - 56, 0);
        free(name);
    }
    draw_text(p, "beispiel 1..4", x + 15, y + ex_h - 22, 9, "mono", MUTED,
              w - 30, 0);
    draw_panel(p, x, y + ex_h + 10, w, syn_h, "SPRACHE");
    static const char *const w_state[] = {"Signal", "sei", "beobachte"};
    static const char *const w_event[] = {"bei", "sende", "abschicken"};
    static const char *const w_ctrl[] = {"wenn", "sonst", "wiederhole", "solange", "stopp"};
    static const char *const w_fun[] = {"funktion", "gib"};
    static const char *const w_val[] = {"wahr", "falsch", "nichts"};
    const char *titles[] = {"ZUSTAND", "EREIGNISSE", "KONTROLLE", "FUNKTION", "WERTE"};
    const char *const *sets[] = {w_state, w_event, w_ctrl, w_fun, w_val};
    size_t counts[] = {3, 3, 5, 2, 3};
    double cy = y + ex_h + 10 + 40;
    double bottom = y + ex_h + 10 + syn_h - 6;
    for (size_t g = 0; g < 5 && cy < bottom - 14; g++) {
        draw_text(p, titles[g], x + 14, cy, 8.3, "bold", ACCENT, w - 28, 0);
        cy += 13;
        cy = chips_flow(p, x + 14, cy, w - 28, 25, sets[g], counts[g], 8.6, TITLE);
        cy += 4;
    }
}

static void draw_editor_panel(Painter *p, GuiSession *s, double x, double y,
                              double w, double h) {
    const char *src = s->editing ? (s->edit.data ? s->edit.data : "")
                                 : (s->wb.source ? s->wb.source : "");
    const char *file = s->wb.example_index >= 1 && s->wb.example_index <= JOLT_EXAMPLE_COUNT
                           ? jolt_example_filename(s->wb.example_index) : "Entwurf";
    Buf title;
    buf_init(&title);
    if (s->editing)
        buf_puts(&title, "QUELLE BEARBEITEN · Esc übernimmt · Tab = 2 Leerzeichen");
    else
        buf_printf(&title, "REAKTIVES PROGRAMM · %s · %zu Zeilen", file,
                   source_line_count(src));
    draw_panel(p, x, y, w, h, title.data);
    buf_free(&title);
    double row_h = 18.2;
    int rows = (int)floor((h - 42.0) / row_h);
    if (rows < 1) return;
    LineSpan *spans = NULL;
    size_t count = 0;
    split_lines(src, &spans, &count);
    size_t start = 0;
    int show_more = 0;
    if (count > (size_t)rows) {
        if (s->editing) {
            start = count - (size_t)rows;
        } else {
            show_more = 1;
            start = 0;
        }
    }
    int visible = rows - (show_more ? 1 : 0);
    for (int row = 0; row < visible && start + (size_t)row < count; row++) {
        size_t index = start + (size_t)row;
        double ly = y + 40 + (double)row * row_h;
        char num[24];
        snprintf(num, sizeof num, "%3zu", index + 1);
        draw_text(p, num, x + 13, ly, 10.5, "mono", MUTED, 30, 0);
        draw_code_text(p, spans[index].start, spans[index].len, x + 46, ly, 11.2,
                       w - 58);
    }
    if (show_more) {
        Buf more;
        buf_init(&more);
        buf_printf(&more, "… %zu weitere Zeilen · bearbeiten zeigt und ändert den Text",
                   count - (size_t)visible);
        draw_text(p, more.data, x + 46, y + h - 25, 9.2, "medium", MUTED, w - 58, 0);
        buf_free(&more);
    }
    if (s->editing) {
        /* Cursor after the last visible line. */
        if (count > 0) {
            size_t shown_end = start + (size_t)visible - 1;
            if (shown_end >= count) shown_end = count - 1;
            size_t last = shown_end;
            char *last_line = span_copy(&spans[last]);
            double lx = x + 46 + measure_text(last_line, "mono", 11.2);
            free(last_line);
            double ly = y + 40 + (double)(last - start) * row_h;
            if (last == count - 1 && lx < x + w - 18)
                fill_rect(p, lx + 1, ly - 1, 6, 15, TITLE);
        }
    }
    free_spans(spans);
}

static void draw_output_panel(Painter *p, GuiSession *s, double x, double y,
                              double w, double h) {
    draw_panel(p, x, y, w, h, "EREIGNIS-AUSGABE");
    const char *out = s->wb.output.data ? s->wb.output.data : "";
    if (!*out) {
        draw_text(p, "— noch keine Ausgabe · starte führt den Quelltext aus —",
                  x + 14, y + 43, 11, "medium", MUTED, w - 28, 0);
        return;
    }
    int rows = (int)floor((h - 40.0) / 17.0);
    if (rows < 1) return;
    text_wrap_lines(p, out, x + 14, y + 41, w - 28, rows, 11.3, "mono",
                    s->wb.error ? RED : TEXT, 1);
}

static void draw_right_column(Painter *p, GuiSession *s, double x, double y,
                              double w, double h) {
    double sig_h = floor(h * 0.245);
    double ev_h = floor(h * 0.25);
    if (sig_h < 100) sig_h = 100;
    if (ev_h < 98) ev_h = 98;
    double build_y = y + sig_h + 10 + ev_h + 10;
    double build_h = y + h - build_y;
    draw_panel(p, x, y, w, sig_h, "SIGNALBEREICH");
    if (!s->wb.runtime) {
        draw_text(p, "— noch nicht ausgeführt —", x + 14, y + 43, 10.2, "medium", MUTED, w - 28, 0);
    } else {
        int rows = (int)floor((sig_h - 40.0) / 17.3);
        size_t count = runtime_signal_count(s->wb.runtime);
        int row = 0;
        for (size_t i = 0; i < count && row < rows; i++, row++) {
            Buf line;
            buf_init(&line);
            buf_puts(&line, runtime_signal_name(s->wb.runtime, i));
            buf_puts(&line, " = ");
            value_display(&line, runtime_signal_value(s->wb.runtime, i));
            draw_text(p, line.data, x + 14, y + 42 + row * 17.3, 10.4, "mono",
                      ACCENT, w - 28, 0);
            buf_free(&line);
        }
        if (count == 0)
            draw_text(p, "— keine Signale —", x + 14, y + 43, 10.2, "medium", MUTED, w - 28, 0);
    }
    double ey = y + sig_h + 10;
    draw_panel(p, x, ey, w, ev_h, "EREIGNISKNOTEN");
    if (!s->wb.runtime) {
        draw_text(p, "— noch nicht ausgeführt —", x + 14, ey + 43, 10.2, "medium", MUTED, w - 28, 0);
    } else {
        size_t count = runtime_event_count(s->wb.runtime);
        if (count == 0) {
            draw_text(p, "— keine Ereignisse —", x + 14, ey + 43, 10.2, "medium", MUTED, w - 28, 0);
        } else {
            double cx = x + 14, cy = ey + 42;
            for (size_t i = 0; i < count; i++) {
                const char *name = runtime_event_name(s->wb.runtime, i);
                double cw = measure_text(name, "mono", 9.2) + 16;
                if (cx + cw > x + w - 14 && cx > x + 14) {
                    cx = x + 14;
                    cy += 25;
                }
                if (cy + 20 > ey + ev_h - 8) break;
                draw_chip(p, cx, cy, name, 9.2, GREEN, x + w - 14 + 1);
                cx += cw + 5;
            }
        }
    }
    if (build_h > 54) {
        draw_panel(p, x, build_y, w, build_h, "BAUSTEINE");
        static const char *const words[] = {
            "Signal", "sei", "beobachte", "bei", "sende", "abschicken",
            "wenn", "sonst", "wiederhole", "solange", "stopp", "funktion",
            "gib", "wahr", "falsch", "nichts"
        };
        chips_flow(p, x + 14, build_y + 43, w - 28, 25, words,
                   sizeof words / sizeof words[0], 8.8, TITLE);
    }
}

static void draw_command_bar(Painter *p, GuiSession *s) {
    double x = 16, y = p->H - 58, w = p->W - 32, h = 34;
    fill_round(p, x, y, w, h, 8, PANEL);
    stroke_round(p, x, y, w, h, 8, SELECTED_BORDER, 1);
    const char *prompt = s->editing ? "bearbeiten>" : "jolt>";
    double px = x + 12;
    double pw = draw_text(p, prompt, px, y + 9, 12, "monobold",
                          s->editing ? ACCENT : TITLE, w - 90, 0);
    double tx = px + pw + 8;
    double tx_max = p->W - 100;
    if (!s->editing) {
        const char *input = s->input.data ? s->input.data : "";
        double available = tx_max - tx;
        const char *visible = input;
        while (*visible) {
            double iw = measure_text(visible, "mono", 12);
            if (iw <= available) break;
            uint32_t cp = 0;
            size_t n = utf8_decode((const unsigned char *)visible, strlen(visible), &cp);
            visible += n ? n : 1;
        }
        double iw = draw_text(p, visible, tx, y + 9, 12, "mono", TEXT, available, 0);
        fill_round(p, tx + iw + 2, y + 8, 6, 17, 1, ACCENT);
    } else {
        draw_text(p, s->edit.len ? "Quelltext im Editor · Enter = neue Zeile"
                                 : "Quelltext im Editor",
                  tx, y + 10, 10, "medium", MUTED, tx_max - tx, 0);
    }
    const char *mode = s->editing ? "EDITOR" : s->wb.show_help ? "HILFE" : "NORMAL";
    draw_text(p, mode, p->W - 95, y + 10, 9, "mono", MUTED, 80, 1);
    /* Status line below the bar. */
    double sy = p->H - 21;
    draw_text(p, "●", x, sy, 8.5, "bold", s->wb.error ? RED : GREEN, 12, 0);
    RGBA sc = s->wb.error ? RED : GREEN;
    char *status = s->wb.error ? s->wb.status : s->wb.status;
    Buf line;
    buf_init(&line);
    buf_printf(&line, "%s · %s", s->wb.error ? "FEHLER" : "BEREIT", status);
    draw_text(p, line.data, x + 13, sy, 9.2, "medium", sc, p->W / 2 + 80, 0);
    buf_free(&line);
    draw_text(p, "JOLT · C11 · AppKit/CoreText", p->W - x - 250, sy, 9.2, "medium",
              MUTED, 250, 1);
}

static void paint_gui(CGContextRef ctx, double width, double height,
                      double scale, GuiSession *s) {
    CGContextScaleCTM(ctx, (CGFloat)scale, (CGFloat)scale);
    Painter p = {ctx, width, height};
    set_rgba(ctx, BG);
    CGContextFillRect(ctx, CGRectMake(0, 0, width, height));
    draw_top_bar(&p, s);
    double top = 122, bottom = height - 72;
    double avail = bottom - top;
    if (avail < 280) return;
    double left_w = width >= 1000 ? 228 : 202;
    double right_w = width >= 1000 ? 220 : 194;
    double gap = 12;
    double left_x = 16;
    double right_x = width - 16 - right_w;
    double main_x = left_x + left_w + gap;
    double main_w = right_x - gap - main_x;
    double edit_h = floor(avail * 0.535);
    double out_h = avail - edit_h - 10;
    draw_left_column(&p, s, left_x, top, left_w, avail);
    draw_editor_panel(&p, s, main_x, top, main_w, edit_h);
    draw_output_panel(&p, s, main_x, top + edit_h + 10, main_w, out_h);
    draw_right_column(&p, s, right_x, top, right_w, avail);
    if (s->wb.show_help) {
        double help_h = avail < 300 ? avail : 300;
        double help_y = top + (avail - help_h) / 2.0;
        draw_help_overlay(&p, s, 16, help_y, width - 32, help_h);
    }
    draw_command_bar(&p, s);
}

static unsigned char *render_rgba(GuiSession *s, int w, int h, double scale,
                                  int *out_w, int *out_h) {
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (scale < 1.0) scale = 1.0;
    int pw = (int)llround((double)w * scale);
    int ph = (int)llround((double)h * scale);
    size_t bytes = (size_t)pw * (size_t)ph * 4;
    unsigned char *pixels = xcalloc(1, bytes);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(pixels, (size_t)pw, (size_t)ph, 8,
                                             (size_t)pw * 4, cs,
                                             kCGImageAlphaPremultipliedLast |
                                             kCGBitmapByteOrder32Big);
    if (!ctx) {
        CGColorSpaceRelease(cs);
        free(pixels);
        return NULL;
    }
    CGContextSetShouldAntialias(ctx, true);
    CGContextSetAllowsAntialiasing(ctx, true);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    paint_gui(ctx, pw / scale, ph / scale, scale, s);
    CGContextFlush(ctx);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
    if (out_w) *out_w = pw;
    if (out_h) *out_h = ph;
    return pixels;
}

static int write_ppm(const char *path, int w, int h, const unsigned char *rgba) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "Jolt-Fehler: %s kann nicht geschrieben werden: %s\n",
                path, strerror(errno));
        return 0;
    }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    unsigned char *row = xmalloc((size_t)w * 3);
    int ok = 1;
    for (int y = 0; y < h && ok; y++) {
        for (int x = 0; x < w; x++) {
            const unsigned char *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
            row[(size_t)x * 3] = p[0];
            row[(size_t)x * 3 + 1] = p[1];
            row[(size_t)x * 3 + 2] = p[2];
        }
        if (fwrite(row, 1, (size_t)w * 3, f) != (size_t)w * 3) ok = 0;
    }
    free(row);
    if (fclose(f) != 0) ok = 0;
    if (!ok) fprintf(stderr, "Jolt-Fehler: Schreiben von %s fehlgeschlagen\n", path);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* Native macOS window using the AppKit / Objective-C runtime from C          */
/* ------------------------------------------------------------------------- */

static SEL gsel(const char *name) {
    return sel_registerName(name);
}

static id gclass(const char *name) {
    return (id)objc_getClass(name);
}

static id send0(id object, const char *selector) {
    return ((id (*)(id, SEL))objc_msgSend)(object, gsel(selector));
}

static id send1(id object, const char *selector, id arg) {
    return ((id (*)(id, SEL, id))objc_msgSend)(object, gsel(selector), arg);
}

static void sendv0(id object, const char *selector) {
    ((void (*)(id, SEL))objc_msgSend)(object, gsel(selector));
}

static void sendv1(id object, const char *selector, id arg) {
    ((void (*)(id, SEL, id))objc_msgSend)(object, gsel(selector), arg);
}

static void sendv_long(id object, const char *selector, long arg) {
    ((void (*)(id, SEL, long))objc_msgSend)(object, gsel(selector), arg);
}

static void sendv_ulong(id object, const char *selector, unsigned long arg) {
    ((void (*)(id, SEL, unsigned long))objc_msgSend)(object, gsel(selector), arg);
}

static void sendv_bool(id object, const char *selector, int arg) {
    ((void (*)(id, SEL, bool))objc_msgSend)(object, gsel(selector), arg != 0);
}

static void sendv_size(id object, const char *selector, CGSize size) {
    ((void (*)(id, SEL, CGSize))objc_msgSend)(object, gsel(selector), size);
}

static id make_nsstring(const char *text) {
    return send1(gclass("NSString"), "stringWithUTF8String:", (id)text);
}

static GuiSession *g_native_session = NULL;
static id g_native_view = NULL;
static id g_native_window = NULL;
static id g_native_app = NULL;

static void native_redraw(void) {
    if (!g_native_view) return;
    sendv_bool(g_native_view, "setNeedsDisplay:", 1);
    sendv0(g_native_view, "display");
}

static void native_terminate(void) {
    if (g_native_app) sendv1(g_native_app, "terminate:", nil);
}

static CGImageRef image_from_rgba(const unsigned char *pixels, int w, int h) {
    size_t bytes = (size_t)w * (size_t)h * 4;
    CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, pixels, bytes, NULL);
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)w * 4,
                                     space,
                                     kCGImageAlphaPremultipliedLast |
                                     kCGBitmapByteOrder32Big,
                                     provider, NULL, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    return image;
}

static void native_draw_rect(id self, SEL selector, CGRect dirty) {
    (void)selector;
    (void)dirty;
    if (!g_native_session || !g_native_window) return;
    CGRect bounds = ((CGRect (*)(id, SEL))objc_msgSend)(self, gsel("bounds"));
    CGFloat scale = ((CGFloat (*)(id, SEL))objc_msgSend)(g_native_window,
                                                         gsel("backingScaleFactor"));
    if (scale < 1.0) scale = 1.0;
    int points_w = (int)llround(bounds.size.width);
    int points_h = (int)llround(bounds.size.height);
    if (points_w < 64 || points_h < 64) return;
    int pw = 0, ph = 0;
    unsigned char *pixels = render_rgba(g_native_session, points_w, points_h, scale,
                                        &pw, &ph);
    if (!pixels) return;
    id context = send0(gclass("NSGraphicsContext"), "currentContext");
    CGContextRef ctx = ((CGContextRef (*)(id, SEL))objc_msgSend)(context, gsel("CGContext"));
    if (ctx) {
        CGImageRef image = image_from_rgba(pixels, pw, ph);
        if (image) {
            CGContextSaveGState(ctx);
            CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
            CGContextDrawImage(ctx, CGRectMake(0, 0, bounds.size.width, bounds.size.height), image);
            CGContextRestoreGState(ctx);
            CGImageRelease(image);
        }
    }
    free(pixels);
}

static bool native_accepts_first_responder(id self, SEL selector) {
    (void)self;
    (void)selector;
    return true;
}

/* Handles one already-decoded key event. Kept separate from AppKit delivery so
 * the C test suite can exercise the exact routing used by the window. */
static void gui_handle_key_event(GuiSession *session, unsigned short keycode,
                                 unsigned long flags, const char *chars) {
    unsigned long command_mod = 1UL << 20;
    unsigned long control_mod = 1UL << 18;
    if (keycode == 12 && (flags & (command_mod | control_mod))) {
        session->quit = 1;
        return;
    }
    int handled = 1;
    switch (keycode) {
    case 36:
    case 76:
        gui_submit(session);
        break;
    case 48:
        gui_tab(session);
        break;
    case 51:
        gui_erase_last(session);
        break;
    case 53:
        gui_escape(session);
        break;
    default:
        handled = 0;
        break;
    }
    if (!handled && !(flags & (command_mod | control_mod))) {
        if (chars) gui_feed_text(session, chars);
    }
}

static void native_key_down(id self, SEL selector, id event) {
    (void)self;
    (void)selector;
    if (!g_native_session) return;
    unsigned short keycode = ((unsigned short (*)(id, SEL))objc_msgSend)(event, gsel("keyCode"));
    unsigned long flags = ((unsigned long (*)(id, SEL))objc_msgSend)(event, gsel("modifierFlags"));
    id chars = send0(event, "characters");
    const char *text = chars
                           ? ((const char *(*)(id, SEL))objc_msgSend)(chars, gsel("UTF8String"))
                           : NULL;
    gui_handle_key_event(g_native_session, keycode, flags, text);
    if (g_native_session->quit) {
        native_terminate();
        return;
    }
    native_redraw();
}

static bool native_should_close(id self, SEL selector, id sender) {
    (void)self;
    (void)selector;
    (void)sender;
    return true;
}

static bool native_terminate_after_last_window(id self, SEL selector, id sender) {
    (void)self;
    (void)selector;
    (void)sender;
    return true;
}

#ifdef JOLT_NATIVE_KEY_TEST
/* Compiled only into the native interaction test harness. It injects real
 * NSEvent key-down events through NSApplication's own event queue, then stops
 * the run loop from an NSTimer so the test process can inspect the session. */
static const char *g_native_test_keys = NULL;

static void native_test_timer_fire(id self, SEL selector, id timer) {
    (void)self;
    (void)selector;
    (void)timer;
    if (g_native_app) sendv1(g_native_app, "stop:", nil);
    id wake = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
                       long, id, short, long, long))
                   objc_msgSend)(gclass("NSEvent"),
                                 gsel("otherEventWithType:location:modifierFlags:"
                                      "timestamp:windowNumber:context:subtype:data1:data2:"),
                                 15UL, CGPointMake(0, 0), 0UL, 0.0, 0L, nil,
                                 (short)0, 0L, 0L);
    if (wake) {
        ((void (*)(id, SEL, id, bool))objc_msgSend)(
            g_native_app, gsel("postEvent:atStart:"), wake, true);
    }
}

static void native_test_prepare_events(void) {
    Buf decoded;
    buf_init(&decoded);
    gui_decode_keys(g_native_test_keys, &decoded);
    long window_number = ((long (*)(id, SEL))objc_msgSend)(g_native_window,
                                                            gsel("windowNumber"));
    SEL factory = gsel("keyEventWithType:location:modifierFlags:timestamp:"
                       "windowNumber:context:characters:charactersIgnoringModifiers:"
                       "isARepeat:keyCode:");
    size_t i = 0;
    while (i < decoded.len) {
        unsigned short code = 0;
        const char *event_text = "";
        char one_cp[5] = {0};
        unsigned char c = (unsigned char)decoded.data[i];
        if (c == '\n' || c == '\r') {
            code = 36;
            event_text = "\r";
            i++;
        } else if (c == '\t') {
            code = 48;
            event_text = "\t";
            i++;
        } else if (c == '\b' || c == 0x7f) {
            code = 51;
            event_text = "\x7f";
            i++;
        } else if (c == 0x1b) {
            code = 53;
            event_text = "\x1b";
            i++;
        } else {
            uint32_t cp = 0;
            size_t n = utf8_decode((const unsigned char *)decoded.data + i,
                                   decoded.len - i, &cp);
            if (!n) {
                cp = c;
                n = 1;
            }
            memcpy(one_cp, decoded.data + i, n);
            one_cp[n] = '\0';
            event_text = one_cp;
            i += n;
        }
        id chars = make_nsstring(event_text);
        id event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
                            double, long, id, id, id, bool, unsigned short))
                        objc_msgSend)(gclass("NSEvent"), factory, 10UL,
                                      CGPointMake(0, 0), 0UL, 0.0, window_number,
                                      nil, chars, chars, false, code);
        if (event) {
            ((void (*)(id, SEL, id, bool))objc_msgSend)(
                g_native_app, gsel("postEvent:atStart:"), event, false);
        }
    }
    buf_free(&decoded);
    Class timer_class = objc_allocateClassPair((Class)gclass("NSObject"),
                                                "JoltNativeKeyTestTimer", 0);
    if (timer_class) {
        class_addMethod(timer_class, gsel("fire:"), (IMP)native_test_timer_fire,
                        "v@:@");
        objc_registerClassPair(timer_class);
    }
    id target = send0(send0((id)timer_class, "alloc"), "init");
    (void)((id (*)(id, SEL, double, id, SEL, id, bool))objc_msgSend)(
        gclass("NSTimer"),
        gsel("scheduledTimerWithTimeInterval:target:selector:userInfo:repeats:"),
        4.0, target, gsel("fire:"), nil, false);
}
#endif

static int run_browser(GuiSession *session) {
    g_native_session = session;
    id app = send0(gclass("NSApplication"), "sharedApplication");
    g_native_app = app;
    sendv_long(app, "setActivationPolicy:", 0);
    sendv0(app, "finishLaunching");

    Class delegate_class = objc_allocateClassPair((Class)gclass("NSObject"),
                                                   "JoltAppDelegate", 0);
    if (delegate_class) {
        class_addMethod(delegate_class, gsel("windowShouldClose:"),
                        (IMP)native_should_close, "B@:@");
        class_addMethod(delegate_class,
                        gsel("applicationShouldTerminateAfterLastWindowClosed:"),
                        (IMP)native_terminate_after_last_window, "B@:@");
        objc_registerClassPair(delegate_class);
    }
    id delegate = send0(send0((id)delegate_class, "alloc"), "init");
    sendv1(app, "setDelegate:", delegate);

    Class view_class = objc_allocateClassPair((Class)gclass("NSView"),
                                               "JoltCanvasView", 0);
    if (view_class) {
        class_addMethod(view_class, gsel("drawRect:"), (IMP)native_draw_rect,
                        "v@:{CGRect={CGPoint=dd}{CGSize=dd}}");
        class_addMethod(view_class, gsel("keyDown:"), (IMP)native_key_down, "v@:@");
        class_addMethod(view_class, gsel("acceptsFirstResponder"),
                        (IMP)native_accepts_first_responder, "B@:@");
        objc_registerClassPair(view_class);
    }
    CGRect frame = CGRectMake(120, 100, 1040, 700);
    id view = ((id (*)(id, SEL, CGRect))objc_msgSend)(
        send0((id)view_class, "alloc"), gsel("initWithFrame:"), frame);
    sendv_ulong(view, "setAutoresizingMask:", 2UL | 16UL);

    id window = ((id (*)(id, SEL, CGRect, unsigned long, unsigned long, bool))
                     objc_msgSend)(send0(gclass("NSWindow"), "alloc"),
                                   gsel("initWithContentRect:styleMask:backing:defer:"),
                                   frame, 15UL, 2UL, false);
    g_native_window = window;
    g_native_view = view;
    sendv_bool(window, "setReleasedWhenClosed:", 0);
    sendv1(window, "setTitle:", make_nsstring("Jolt — jolt://draht"));
    sendv_size(window, "setContentMinSize:", CGSizeMake(880, 600));
    sendv1(window, "setContentView:", view);
    sendv1(window, "setDelegate:", delegate);
    id appearance = send1(gclass("NSAppearance"), "appearanceNamed:",
                          make_nsstring("NSAppearanceNameDarkAqua"));
    if (appearance) sendv1(window, "setAppearance:", appearance);
    sendv0(window, "center");
    sendv1(window, "makeKeyAndOrderFront:", nil);
    sendv1(window, "makeFirstResponder:", view);
    sendv1(app, "activateIgnoringOtherApps:", (id)1);
#ifdef JOLT_NATIVE_KEY_TEST
    if (g_native_test_keys) native_test_prepare_events();
#endif
    sendv0(app, "run");
    g_native_view = NULL;
    g_native_window = NULL;
    g_native_session = NULL;
    return 0;
}

static int browser_entry(int argc, char **argv) {
    long example = 1;
    int run_example = 0;
    for (int i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "-psn_", 5)) continue; /* legacy LaunchServices argv */
        if (!strcmp(argv[i], "--example") && i + 1 < argc) {
            char *end = NULL;
            example = strtol(argv[++i], &end, 10);
            if (!end || *end || example < 1 || example > JOLT_EXAMPLE_COUNT) {
                fputs("Jolt: --example erwartet eine Zahl von 1 bis 4\n", stderr);
                return 2;
            }
            run_example = 1;
        } else {
            fprintf(stderr, "Jolt: unbekannte browser-Option '%s'\n", argv[i]);
            return 2;
        }
    }
    GuiSession session;
    gui_session_init(&session);
    if (run_example) workbench_load_example(&session.wb, example);
    int rc = run_browser(&session);
    gui_session_free(&session);
    return rc;
}

static int render_entry(int argc, char **argv) {
    const char *out_path = NULL;
    const char *keys = NULL;
    int width = 1040, height = 700;
    long example = 1;
    int run_example = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) {
            out_path = argv[++i];
        } else if (!strcmp(argv[i], "--keys") && i + 1 < argc) {
            keys = argv[++i];
        } else if (!strcmp(argv[i], "--width") && i + 1 < argc) {
            char *end = NULL;
            long v = strtol(argv[++i], &end, 10);
            if (!end || *end || v < 64 || v > 4096) {
                fputs("Jolt: --width erwartet eine Zahl von 64 bis 4096\n", stderr);
                return 2;
            }
            width = (int)v;
        } else if (!strcmp(argv[i], "--height") && i + 1 < argc) {
            char *end = NULL;
            long v = strtol(argv[++i], &end, 10);
            if (!end || *end || v < 64 || v > 4096) {
                fputs("Jolt: --height erwartet eine Zahl von 64 bis 4096\n", stderr);
                return 2;
            }
            height = (int)v;
        } else if (!strcmp(argv[i], "--example") && i + 1 < argc) {
            char *end = NULL;
            example = strtol(argv[++i], &end, 10);
            if (!end || *end || example < 1 || example > JOLT_EXAMPLE_COUNT) {
                fputs("Jolt: --example erwartet eine Zahl von 1 bis 4\n", stderr);
                return 2;
            }
            run_example = 1;
        } else {
            fprintf(stderr, "Jolt: unbekannte render-Option '%s'\n", argv[i]);
            return 2;
        }
    }
    if (!out_path) {
        fputs("Jolt-Fehler: render erwartet --out PFAD\n", stderr);
        return 2;
    }
    GuiSession session;
    gui_session_init(&session);
    if (run_example) workbench_load_example(&session.wb, example);
    if (keys) gui_replay_keys(&session, keys);
    int pw = 0, ph = 0;
    unsigned char *pixels = render_rgba(&session, width, height, 1.0, &pw, &ph);
    int rc = 1;
    if (pixels) {
        rc = write_ppm(out_path, pw, ph, pixels) ? 0 : 1;
        free(pixels);
    }
    gui_session_free(&session);
    return rc;
}

int gui_command(int argc, char **argv, int render_only) {
    return render_only ? render_entry(argc, argv) : browser_entry(argc, argv);
}

int gui_main(int argc, char **argv) {
    jolt_init_locale();
    jolt_set_program_dir(argc > 0 ? argv[0] : NULL);
    return browser_entry(argc - 1, argv + 1);
}
