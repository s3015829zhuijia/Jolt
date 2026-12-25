#include "syntax.h"
#include "jolt.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

typedef enum {
    TK_IDENT,
    TK_NUM,
    TK_STR,
    TK_LBRACE,
    TK_RBRACE,
    TK_LPAREN,
    TK_RPAREN,
    TK_LBRACKET,
    TK_RBRACKET,
    TK_COMMA,
    TK_DOT,
    TK_COLON,
    TK_SEMI,
    TK_NEWLINE,
    TK_OP,
    TK_EOF
} TokenKind;

typedef struct {
    TokenKind kind;
    int line;
    char *text;
    double number;
} Token;

typedef struct {
    Token *items;
    size_t len;
    size_t cap;
} TokenVec;

static void set_error(char **error, int line, const char *fmt, ...) {
    if (error && *error) return;
    Buf b;
    buf_init(&b);
    buf_printf(&b, "Zeile %d: ", line);
    va_list ap;
    va_start(ap, fmt);
    char msg[768];
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    buf_puts(&b, msg);
    if (error) *error = buf_detach(&b);
    else buf_free(&b);
}

static void token_free(Token *t) {
    free(t->text);
    t->text = NULL;
}

static void tokens_free(TokenVec *v) {
    for (size_t i = 0; i < v->len; i++) token_free(&v->items[i]);
    free(v->items);
    v->items = NULL;
    v->len = v->cap = 0;
}

static int token_push(TokenVec *v, TokenKind kind, int line, char *text,
                      double number, char **error) {
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 64;
        v->items = xrealloc(v->items, v->cap * sizeof(Token));
    }
    Token *t = &v->items[v->len++];
    t->kind = kind;
    t->line = line;
    t->text = text;
    t->number = number;
    (void)error;
    return 1;
}

static int lex_source(const char *src, TokenVec *out, char **error) {
    size_t len = strlen(src), i = 0;
    int line = 1;
    while (i < len) {
        uint32_t cp = 0;
        size_t n = utf8_decode((const unsigned char *)src + i, len - i, &cp);
        if (!n) {
            set_error(error, line, "ungültige UTF-8-Folge");
            tokens_free(out);
            return 0;
        }
        if (cp == '\n') {
            token_push(out, TK_NEWLINE, line, NULL, 0, error);
            line++;
            i++;
            continue;
        }
        if (iswspace((wint_t)cp)) {
            i += n;
            continue;
        }
        if (cp == '/' && i + 1 < len && src[i + 1] == '/') {
            i += 2;
            while (i < len && src[i] != '\n') i++;
            continue;
        }
        if (cp == '"') {
            int start_line = line;
            i++;
            Buf b;
            buf_init(&b);
            int closed = 0;
            while (i < len) {
                uint32_t ch = 0;
                size_t clen = utf8_decode((const unsigned char *)src + i,
                                          len - i, &ch);
                if (!clen) {
                    buf_free(&b);
                    set_error(error, line, "ungültige UTF-8-Folge in Zeichenkette");
                    tokens_free(out);
                    return 0;
                }
                if (ch == '"') {
                    i++;
                    closed = 1;
                    break;
                }
                if (ch == '\\') {
                    i++;
                    if (i >= len) break;
                    uint32_t esc = 0;
                    size_t elen = utf8_decode((const unsigned char *)src + i,
                                              len - i, &esc);
                    if (!elen) {
                        buf_free(&b);
                        set_error(error, line, "ungültige UTF-8-Folge in Zeichenkette");
                        tokens_free(out);
                        return 0;
                    }
                    switch (esc) {
                    case 'n': buf_putc(&b, '\n'); break;
                    case 't': buf_putc(&b, '\t'); break;
                    case 'r': buf_putc(&b, '\r'); break;
                    case '"': buf_putc(&b, '"'); break;
                    case '\\': buf_putc(&b, '\\'); break;
                    default:
                        if (esc == '\n') line++;
                        buf_putn(&b, src + i, elen);
                        break;
                    }
                    i += elen;
                    continue;
                }
                if (ch == '\n') line++;
                buf_putn(&b, src + i, clen);
                i += clen;
            }
            if (!closed) {
                buf_free(&b);
                set_error(error, line, "Zeichenkette nicht beendet");
                tokens_free(out);
                return 0;
            }
            token_push(out, TK_STR, start_line, buf_detach(&b), 0, error);
            continue;
        }
        if (cp >= '0' && cp <= '9') {
            size_t start = i;
            while (i < len && src[i] >= '0' && src[i] <= '9') i++;
            if (i + 1 < len && src[i] == '.' &&
                src[i + 1] >= '0' && src[i + 1] <= '9') {
                i++;
                while (i < len && src[i] >= '0' && src[i] <= '9') i++;
            }
            char *text = xstrndup(src + start, i - start);
            char *end = NULL;
            errno = 0;
            double value = strtod(text, &end);
            if (!end || *end != '\0') {
                free(text);
                set_error(error, line, "ungültige Zahl");
                tokens_free(out);
                return 0;
            }
            token_push(out, TK_NUM, line, NULL, value, error);
            free(text);
            continue;
        }
        if (utf8_ident_start(cp)) {
            size_t start = i;
            i += n;
            while (i < len) {
                uint32_t next = 0;
                size_t nn = utf8_decode((const unsigned char *)src + i,
                                        len - i, &next);
                if (!nn) {
                    set_error(error, line, "ungültige UTF-8-Folge im Namen");
                    tokens_free(out);
                    return 0;
                }
                if (!utf8_ident_continue(next)) break;
                i += nn;
            }
            token_push(out, TK_IDENT, line, xstrndup(src + start, i - start),
                       0, error);
            continue;
        }
        struct {
            const char *text;
            TokenKind kind;
        } single[] = {
            {"{", TK_LBRACE}, {"}", TK_RBRACE}, {"(", TK_LPAREN},
            {")", TK_RPAREN}, {"[", TK_LBRACKET}, {"]", TK_RBRACKET},
            {",", TK_COMMA}, {".", TK_DOT}, {":", TK_COLON},
            {";", TK_SEMI}
        };
        int matched = 0;
        for (size_t k = 0; k < sizeof single / sizeof single[0]; k++) {
            if (cp == (unsigned char)single[k].text[0]) {
                token_push(out, single[k].kind, line, NULL, 0, error);
                i++;
                matched = 1;
                break;
            }
        }
        if (matched) continue;
        if (cp < 128 && strchr("+-*/%=<>", (int)cp)) {
            char *op = NULL;
            if (i + 1 < len) {
                char pair[3] = {src[i], src[i + 1], '\0'};
                if (!strcmp(pair, "==") || !strcmp(pair, "!=") ||
                    !strcmp(pair, "<=") || !strcmp(pair, ">=") ||
                    !strcmp(pair, "**")) {
                    op = xstrdup(pair);
                    i += 2;
                }
            }
            if (!op) {
                op = xstrndup(src + i, 1);
                i++;
            }
            token_push(out, TK_OP, line, op, 0, error);
            continue;
        }
        char shown[16];
        size_t show_n = n < sizeof shown - 1 ? n : sizeof shown - 1;
        memcpy(shown, src + i, show_n);
        shown[show_n] = '\0';
        set_error(error, line, "unerwartetes Zeichen '%s'", shown);
        tokens_free(out);
        return 0;
    }
    token_push(out, TK_EOF, line, NULL, 0, error);
    return 1;
}

typedef struct {
    Token *toks;
    size_t len;
    size_t pos;
    int fn_depth;
    char **error;
} Parser;

static Token *peek(Parser *p) {
    return &p->toks[p->pos < p->len ? p->pos : p->len - 1];
}

static Token *advance(Parser *p) {
    Token *t = peek(p);
    if (p->pos + 1 < p->len) p->pos++;
    return t;
}

static int at_kind(Parser *p, TokenKind kind) {
    return peek(p)->kind == kind;
}

static int at_word(Parser *p, const char *word) {
    Token *t = peek(p);
    return t->kind == TK_IDENT && strcmp(t->text, word) == 0;
}

static int at_op(Parser *p, const char *op) {
    Token *t = peek(p);
    return t->kind == TK_OP && strcmp(t->text, op) == 0;
}

static void token_label(Buf *b, const Token *t) {
    switch (t->kind) {
    case TK_IDENT: buf_printf(b, "'%s'", t->text); break;
    case TK_NUM: buf_printf(b, "Zahl %.17g", t->number); break;
    case TK_STR: buf_puts(b, "Zeichenkette"); break;
    case TK_LBRACE: buf_puts(b, "'{'"); break;
    case TK_RBRACE: buf_puts(b, "'}'"); break;
    case TK_LPAREN: buf_puts(b, "'('"); break;
    case TK_RPAREN: buf_puts(b, "')'"); break;
    case TK_LBRACKET: buf_puts(b, "'['"); break;
    case TK_RBRACKET: buf_puts(b, "']'"); break;
    case TK_COMMA: buf_puts(b, "','"); break;
    case TK_DOT: buf_puts(b, "'.'"); break;
    case TK_COLON: buf_puts(b, "':'"); break;
    case TK_SEMI: buf_puts(b, "';'"); break;
    case TK_NEWLINE: buf_puts(b, "Zeilenumbruch"); break;
    case TK_OP: buf_printf(b, "'%s'", t->text); break;
    case TK_EOF: buf_puts(b, "Dateiende"); break;
    }
}

static int parse_fail(Parser *p, int line, const char *fmt, ...) {
    if (p->error && *p->error) return 0;
    Buf b;
    buf_init(&b);
    buf_printf(&b, "Zeile %d: ", line);
    va_list ap;
    va_start(ap, fmt);
    char msg[768];
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    buf_puts(&b, msg);
    if (p->error) *p->error = buf_detach(&b);
    else buf_free(&b);
    return 0;
}

static int fail_found(Parser *p, int line, const char *fmt, const Token *found) {
    Buf b;
    buf_init(&b);
    buf_puts(&b, fmt);
    buf_puts(&b, ", gefunden ");
    token_label(&b, found);
    int ok = parse_fail(p, line, "%s", b.data ? b.data : "");
    buf_free(&b);
    return ok;
}

static void skip_newlines(Parser *p) {
    while (at_kind(p, TK_NEWLINE) || at_kind(p, TK_SEMI)) advance(p);
}

static void end_stmt(Parser *p) {
    skip_newlines(p);
}

static char *expect_ident(Parser *p, const char *what) {
    (void)what;
    int line = peek(p)->line;
    Token *t = advance(p);
    if (t->kind != TK_IDENT) {
        fail_found(p, line, "erwarte Bezeichner", t);
        return NULL;
    }
    return xstrdup(t->text);
}

static Expr *expr_new(ExprKind kind, int line) {
    Expr *e = xcalloc(1, sizeof(Expr));
    e->kind = kind;
    e->line = line;
    return e;
}

static void expr_free(Expr *e);

static void expr_array_free(Expr **items, size_t len) {
    if (!items) return;
    for (size_t i = 0; i < len; i++) expr_free(items[i]);
    free(items);
}

static void stmt_free(Stmt *s);

static void stmtlist_free(StmtList *list) {
    for (size_t i = 0; i < list->len; i++) stmt_free(list->items[i]);
    free(list->items);
    list->items = NULL;
    list->len = 0;
}

static void expr_free(Expr *e) {
    if (!e) return;
    switch (e->kind) {
    case EX_NIL:
    case EX_BOOL:
    case EX_NUM:
        break;
    case EX_STR:
    case EX_VAR:
        free(e->as.string);
        break;
    case EX_LIST:
        expr_array_free(e->as.list.items, e->as.list.len);
        break;
    case EX_RECORD:
        for (size_t i = 0; i < e->as.record.len; i++) {
            free(e->as.record.fields[i].key);
            expr_free(e->as.record.fields[i].value);
        }
        free(e->as.record.fields);
        break;
    case EX_UNARY:
        free(e->as.unary.op);
        expr_free(e->as.unary.operand);
        break;
    case EX_BINARY:
        free(e->as.binary.op);
        expr_free(e->as.binary.left);
        expr_free(e->as.binary.right);
        break;
    case EX_FIELD:
        expr_free(e->as.field.object);
        free(e->as.field.name);
        break;
    case EX_INDEX:
        expr_free(e->as.index.object);
        expr_free(e->as.index.index);
        break;
    case EX_CALL:
        free(e->as.call.name);
        expr_array_free(e->as.call.args, e->as.call.argc);
        break;
    case EX_IF:
        expr_free(e->as.ifexpr.cond);
        expr_free(e->as.ifexpr.then_expr);
        expr_free(e->as.ifexpr.else_expr);
        break;
    }
    free(e);
}

static void stmt_free(Stmt *s) {
    if (!s) return;
    switch (s->kind) {
    case ST_LET:
        free(s->as.let.name);
        expr_free(s->as.let.expr);
        break;
    case ST_ASSIGN:
        free(s->as.assign.name);
        expr_free(s->as.assign.expr);
        break;
    case ST_SAY:
        expr_free(s->as.say.expr);
        break;
    case ST_EMIT:
        free(s->as.event.event);
        break;
    case ST_DISPATCH:
        free(s->as.event.event);
        break;
    case ST_IF:
        expr_free(s->as.ifstmt.cond);
        stmtlist_free(&s->as.ifstmt.then_body);
        stmtlist_free(&s->as.ifstmt.else_body);
        break;
    case ST_REPEAT:
        expr_free(s->as.repeat.count);
        stmtlist_free(&s->as.repeat.body);
        break;
    case ST_WHILE:
        expr_free(s->as.whilestmt.cond);
        stmtlist_free(&s->as.whilestmt.body);
        break;
    case ST_CALL:
        free(s->as.call.name);
        expr_array_free(s->as.call.args, s->as.call.argc);
        break;
    case ST_RETURN:
        expr_free(s->as.ret.expr);
        break;
    case ST_STOP:
        break;
    }
    free(s);
}

static int list_push(StmtList *list, Stmt *s) {
    list->items = xrealloc(list->items, (list->len + 1) * sizeof(Stmt *));
    list->items[list->len++] = s;
    return 1;
}

static int arg_push(Expr ***args, size_t *argc, Expr *e) {
    *args = xrealloc(*args, (*argc + 1) * sizeof(Expr *));
    (*args)[(*argc)++] = e;
    return 1;
}

static int parse_expr(Parser *p, int min_prec, Expr **out);
static Stmt *parse_stmt(Parser *p);

static int parse_call_args(Parser *p, Expr ***args, size_t *argc) {
    *args = NULL;
    *argc = 0;
    skip_newlines(p);
    if (!at_kind(p, TK_RPAREN)) {
        for (;;) {
            Expr *a = NULL;
            if (!parse_expr(p, 0, &a)) {
                expr_array_free(*args, *argc);
                *args = NULL;
                *argc = 0;
                return 0;
            }
            arg_push(args, argc, a);
            skip_newlines(p);
            if (at_kind(p, TK_COMMA)) {
                advance(p);
                skip_newlines(p);
                continue;
            }
            break;
        }
    }
    if (!at_kind(p, TK_RPAREN)) {
        fail_found(p, peek(p)->line, "erwarte ')' nach Aufrufargumenten", peek(p));
        expr_array_free(*args, *argc);
        *args = NULL;
        *argc = 0;
        return 0;
    }
    advance(p);
    return 1;
}

static Expr *parse_prefix(Parser *p) {
    Token *t = advance(p);
    int line = t->line;
    switch (t->kind) {
    case TK_NUM: {
        Expr *e = expr_new(EX_NUM, line);
        e->as.number = t->number;
        return e;
    }
    case TK_STR: {
        Expr *e = expr_new(EX_STR, line);
        e->as.string = xstrdup(t->text);
        return e;
    }
    case TK_OP:
        if (!strcmp(t->text, "-")) {
            Expr *sub = NULL;
            if (!parse_expr(p, 70, &sub)) return NULL;
            Expr *e = expr_new(EX_UNARY, line);
            e->as.unary.op = xstrdup("-");
            e->as.unary.operand = sub;
            return e;
        }
        break;
    case TK_IDENT:
        if (!strcmp(t->text, "wahr") || !strcmp(t->text, "falsch")) {
            Expr *e = expr_new(EX_BOOL, line);
            e->as.boolean = t->text[0] == 'w';
            return e;
        }
        if (!strcmp(t->text, "nichts")) return expr_new(EX_NIL, line);
        if (!strcmp(t->text, "nicht")) {
            Expr *sub = NULL;
            if (!parse_expr(p, 70, &sub)) return NULL;
            Expr *e = expr_new(EX_UNARY, line);
            e->as.unary.op = xstrdup("not");
            e->as.unary.operand = sub;
            return e;
        }
        if (!strcmp(t->text, "wenn")) {
            Expr *cond = NULL, *a = NULL, *b = NULL;
            if (!parse_expr(p, 0, &cond)) return NULL;
            if (!at_word(p, "dann")) {
                parse_fail(p, peek(p)->line, "erwarte 'dann' im wenn-Ausdruck");
                expr_free(cond);
                return NULL;
            }
            advance(p);
            if (!parse_expr(p, 0, &a)) {
                expr_free(cond);
                return NULL;
            }
            if (!at_word(p, "sonst")) {
                parse_fail(p, peek(p)->line, "erwarte 'sonst' im wenn-Ausdruck");
                expr_free(cond);
                expr_free(a);
                return NULL;
            }
            advance(p);
            if (!parse_expr(p, 0, &b)) {
                expr_free(cond);
                expr_free(a);
                return NULL;
            }
            Expr *e = expr_new(EX_IF, line);
            e->as.ifexpr.cond = cond;
            e->as.ifexpr.then_expr = a;
            e->as.ifexpr.else_expr = b;
            return e;
        }
        if (at_kind(p, TK_LPAREN)) {
            advance(p);
            Expr **args = NULL;
            size_t argc = 0;
            if (!parse_call_args(p, &args, &argc)) return NULL;
            Expr *e = expr_new(EX_CALL, line);
            e->as.call.name = xstrdup(t->text);
            e->as.call.args = args;
            e->as.call.argc = argc;
            return e;
        } else {
            Expr *e = expr_new(EX_VAR, line);
            e->as.name = xstrdup(t->text);
            return e;
        }
    case TK_LPAREN: {
        skip_newlines(p);
        Expr *e = NULL;
        if (!parse_expr(p, 0, &e)) return NULL;
        skip_newlines(p);
        if (!at_kind(p, TK_RPAREN)) {
            parse_fail(p, peek(p)->line, "erwarte ')'");
            expr_free(e);
            return NULL;
        }
        advance(p);
        return e;
    }
    case TK_LBRACKET: {
        Expr **items = NULL;
        size_t count = 0;
        skip_newlines(p);
        if (!at_kind(p, TK_RBRACKET)) {
            for (;;) {
                Expr *item = NULL;
                if (!parse_expr(p, 0, &item)) {
                    expr_array_free(items, count);
                    return NULL;
                }
                arg_push(&items, &count, item);
                skip_newlines(p);
                if (at_kind(p, TK_COMMA)) {
                    advance(p);
                    skip_newlines(p);
                    continue;
                }
                break;
            }
        }
        if (!at_kind(p, TK_RBRACKET)) {
            parse_fail(p, peek(p)->line, "erwarte ']' nach Liste");
            expr_array_free(items, count);
            return NULL;
        }
        advance(p);
        Expr *e = expr_new(EX_LIST, line);
        e->as.list.items = items;
        e->as.list.len = count;
        return e;
    }
    case TK_LBRACE: {
        RecordField *fields = NULL;
        size_t count = 0;
        skip_newlines(p);
        if (!at_kind(p, TK_RBRACE)) {
            for (;;) {
                Token *keytok = advance(p);
                if (keytok->kind != TK_IDENT && keytok->kind != TK_STR) {
                    fail_found(p, keytok->line, "erwarte Datensatz-Schlüssel", keytok);
                    goto record_fail;
                }
                char *key = xstrdup(keytok->text);
                if (!at_kind(p, TK_COLON)) {
                    parse_fail(p, peek(p)->line, "erwarte ':' nach Datensatz-Schlüssel");
                    free(key);
                    goto record_fail;
                }
                advance(p);
                Expr *val = NULL;
                if (!parse_expr(p, 0, &val)) {
                    free(key);
                    goto record_fail;
                }
                fields = xrealloc(fields, (count + 1) * sizeof(RecordField));
                fields[count].key = key;
                fields[count].value = val;
                count++;
                skip_newlines(p);
                if (at_kind(p, TK_COMMA)) {
                    advance(p);
                    skip_newlines(p);
                    continue;
                }
                break;
            }
        }
        if (!at_kind(p, TK_RBRACE)) {
            parse_fail(p, peek(p)->line, "erwarte '}' nach Datensatz");
            goto record_fail;
        }
        advance(p);
        {
            Expr *e = expr_new(EX_RECORD, line);
            e->as.record.fields = fields;
            e->as.record.len = count;
            return e;
        }
    record_fail:
        for (size_t i = 0; i < count; i++) {
            free(fields[i].key);
            expr_free(fields[i].value);
        }
        free(fields);
        return NULL;
    }
    default:
        break;
    }
    fail_found(p, line, "unerwartetes Token im Ausdruck", t);
    return NULL;
}

static int parse_expr(Parser *p, int min_prec, Expr **out) {
    Expr *lhs = parse_prefix(p);
    if (!lhs) return 0;
    for (;;) {
        if (at_kind(p, TK_DOT)) {
            advance(p);
            char *field = expect_ident(p, "Feldnamen");
            if (!field) {
                expr_free(lhs);
                return 0;
            }
            Expr *e = expr_new(EX_FIELD, lhs->line);
            e->as.field.object = lhs;
            e->as.field.name = field;
            lhs = e;
            continue;
        }
        if (at_kind(p, TK_LBRACKET)) {
            advance(p);
            Expr *idx = NULL;
            if (!parse_expr(p, 0, &idx)) {
                expr_free(lhs);
                return 0;
            }
            if (!at_kind(p, TK_RBRACKET)) {
                parse_fail(p, peek(p)->line, "erwarte ']' nach Index");
                expr_free(lhs);
                expr_free(idx);
                return 0;
            }
            advance(p);
            Expr *e = expr_new(EX_INDEX, lhs->line);
            e->as.index.object = lhs;
            e->as.index.index = idx;
            lhs = e;
            continue;
        }
        const char *op = NULL;
        int prec = 0, right_assoc = 0;
        Token *t = peek(p);
        if (t->kind == TK_OP) {
            op = t->text;
            if (!strcmp(op, "**")) {
                prec = 60;
                right_assoc = 1;
            } else if (!strcmp(op, "*") || !strcmp(op, "/") || !strcmp(op, "%")) {
                prec = 50;
            } else if (!strcmp(op, "+") || !strcmp(op, "-")) {
                prec = 40;
            } else if (!strcmp(op, "==") || !strcmp(op, "!=") ||
                       !strcmp(op, "<") || !strcmp(op, "<=") ||
                       !strcmp(op, ">") || !strcmp(op, ">=")) {
                prec = 30;
            }
        } else if (t->kind == TK_IDENT &&
                   (!strcmp(t->text, "und") || !strcmp(t->text, "oder"))) {
            op = t->text;
            prec = !strcmp(op, "und") ? 20 : 10;
        }
        if (!op || prec < min_prec) break;
        advance(p);
        Expr *rhs = NULL;
        if (!parse_expr(p, right_assoc ? prec : prec + 1, &rhs)) {
            expr_free(lhs);
            return 0;
        }
        Expr *e = expr_new(EX_BINARY, lhs->line);
        e->as.binary.op = xstrdup(op);
        e->as.binary.left = lhs;
        e->as.binary.right = rhs;
        lhs = e;
    }
    *out = lhs;
    return 1;
}

/* Parses the body after '{' has been consumed and consumes the closing '}'. */
static int parse_block(Parser *p, StmtList *out) {
    out->items = NULL;
    out->len = 0;
    for (;;) {
        skip_newlines(p);
        if (at_kind(p, TK_RBRACE)) {
            advance(p);
            return 1;
        }
        if (at_kind(p, TK_EOF)) {
            parse_fail(p, peek(p)->line, "Block nicht geschlossen, erwarte '}'");
            stmtlist_free(out);
            return 0;
        }
        Stmt *st = parse_stmt(p);
        if (!st) {
            stmtlist_free(out);
            return 0;
        }
        list_push(out, st);
        end_stmt(p);
    }
}

static char *parse_event_name(Parser *p) {
    Token *t = advance(p);
    if (t->kind == TK_IDENT || t->kind == TK_STR) return xstrdup(t->text);
    fail_found(p, t->line, "erwarte Ereignisnamen", t);
    return NULL;
}

static Stmt *new_stmt(StmtKind kind, int line) {
    Stmt *s = xcalloc(1, sizeof(Stmt));
    s->kind = kind;
    s->line = line;
    return s;
}

static Stmt *parse_if_stmt(Parser *p, int line) {
    Expr *cond = NULL;
    if (!parse_expr(p, 0, &cond)) return NULL;
    skip_newlines(p);
    if (!at_kind(p, TK_LBRACE)) {
        parse_fail(p, peek(p)->line, "erwarte '{' nach wenn-Bedingung");
        expr_free(cond);
        return NULL;
    }
    advance(p);
    StmtList then_body = {0}, else_body = {0};
    if (!parse_block(p, &then_body)) {
        expr_free(cond);
        return NULL;
    }
    skip_newlines(p);
    if (at_word(p, "sonst")) {
        advance(p);
        skip_newlines(p);
        if (at_word(p, "wenn")) {
            Stmt *nested = parse_stmt(p);
            if (!nested) {
                expr_free(cond);
                stmtlist_free(&then_body);
                return NULL;
            }
            list_push(&else_body, nested);
        } else {
            if (!at_kind(p, TK_LBRACE)) {
                parse_fail(p, peek(p)->line, "erwarte '{' nach sonst");
                expr_free(cond);
                stmtlist_free(&then_body);
                return NULL;
            }
            advance(p);
            if (!parse_block(p, &else_body)) {
                expr_free(cond);
                stmtlist_free(&then_body);
                return NULL;
            }
        }
    }
    Stmt *s = new_stmt(ST_IF, line);
    s->as.ifstmt.cond = cond;
    s->as.ifstmt.then_body = then_body;
    s->as.ifstmt.else_body = else_body;
    return s;
}

static Stmt *parse_stmt(Parser *p) {
    Token *t = advance(p);
    int line = t->line;
    if (t->kind == TK_IDENT && !strcmp(t->text, "sei")) {
        char *name = expect_ident(p, "lokalen Namen");
        if (!name) return NULL;
        if (!at_op(p, "=")) {
            parse_fail(p, peek(p)->line, "erwarte '=' nach sei-Name");
            free(name);
            return NULL;
        }
        advance(p);
        Expr *e = NULL;
        if (!parse_expr(p, 0, &e)) {
            free(name);
            return NULL;
        }
        Stmt *s = new_stmt(ST_LET, line);
        s->as.let.name = name;
        s->as.let.expr = e;
        return s;
    }
    if (t->kind == TK_IDENT && !strcmp(t->text, "sage")) {
        Expr *e = NULL;
        if (!parse_expr(p, 0, &e)) return NULL;
        Stmt *s = new_stmt(ST_SAY, line);
        s->as.say.expr = e;
        return s;
    }
    if (t->kind == TK_IDENT &&
        (!strcmp(t->text, "sende") || !strcmp(t->text, "abschicken"))) {
        int is_emit = !strcmp(t->text, "sende");
        char *ev = parse_event_name(p);
        if (!ev) return NULL;
        Stmt *s = new_stmt(is_emit ? ST_EMIT : ST_DISPATCH, line);
        s->as.event.event = ev;
        return s;
    }
    if (t->kind == TK_IDENT && !strcmp(t->text, "wenn"))
        return parse_if_stmt(p, line);
    if (t->kind == TK_IDENT &&
        (!strcmp(t->text, "wiederhole") || !strcmp(t->text, "solange"))) {
        int is_repeat = !strcmp(t->text, "wiederhole");
        Expr *expr = NULL;
        if (!parse_expr(p, 0, &expr)) return NULL;
        skip_newlines(p);
        if (!at_kind(p, TK_LBRACE)) {
            parse_fail(p, peek(p)->line,
                       is_repeat ? "erwarte '{' nach wiederhole-Anzahl"
                                 : "erwarte '{' nach solange-Bedingung");
            expr_free(expr);
            return NULL;
        }
        advance(p);
        StmtList body = {0};
        if (!parse_block(p, &body)) {
            expr_free(expr);
            return NULL;
        }
        Stmt *s = new_stmt(is_repeat ? ST_REPEAT : ST_WHILE, line);
        if (is_repeat) {
            s->as.repeat.count = expr;
            s->as.repeat.body = body;
        } else {
            s->as.whilestmt.cond = expr;
            s->as.whilestmt.body = body;
        }
        return s;
    }
    if (t->kind == TK_IDENT && !strcmp(t->text, "gib")) {
        if (p->fn_depth == 0) {
            parse_fail(p, line, "'gib' ist nur innerhalb einer funktion erlaubt");
            return NULL;
        }
        Expr *e = NULL;
        if (!parse_expr(p, 0, &e)) return NULL;
        Stmt *s = new_stmt(ST_RETURN, line);
        s->as.ret.expr = e;
        return s;
    }
    if (t->kind == TK_IDENT && !strcmp(t->text, "stopp"))
        return new_stmt(ST_STOP, line);
    if (t->kind == TK_IDENT) {
        char *name = xstrdup(t->text);
        if (at_kind(p, TK_LPAREN)) {
            advance(p);
            Expr **args = NULL;
            size_t argc = 0;
            if (!parse_call_args(p, &args, &argc)) {
                free(name);
                return NULL;
            }
            Stmt *s = new_stmt(ST_CALL, line);
            s->as.call.name = name;
            s->as.call.args = args;
            s->as.call.argc = argc;
            return s;
        }
        if (!at_op(p, "=")) {
            parse_fail(p, peek(p)->line,
                       "erwarte '=' nach '%s'; Ausdrücke sind keine Anweisungen (Aufruf mit 'name(...)')",
                       name);
            free(name);
            return NULL;
        }
        advance(p);
        Expr *e = NULL;
        if (!parse_expr(p, 0, &e)) {
            free(name);
            return NULL;
        }
        Stmt *s = new_stmt(ST_ASSIGN, line);
        s->as.assign.name = name;
        s->as.assign.expr = e;
        return s;
    }
    fail_found(p, line, "unerwartetes Token am Anweisungsanfang", t);
    return NULL;
}

static FunctionDecl *parse_function(Parser *p, int line) {
    char *name = expect_ident(p, "Funktionsnamen");
    if (!name) return NULL;
    if (!at_kind(p, TK_LPAREN)) {
        parse_fail(p, peek(p)->line, "erwarte '(' nach Funktionsname");
        free(name);
        return NULL;
    }
    advance(p);
    char **params = NULL;
    size_t count = 0;
    skip_newlines(p);
    if (!at_kind(p, TK_RPAREN)) {
        for (;;) {
            char *param = expect_ident(p, "Parameternamen");
            if (!param) goto fn_fail;
            params = xrealloc(params, (count + 1) * sizeof(char *));
            params[count++] = param;
            skip_newlines(p);
            if (at_kind(p, TK_COMMA)) {
                advance(p);
                skip_newlines(p);
                continue;
            }
            break;
        }
    }
    if (!at_kind(p, TK_RPAREN)) {
        parse_fail(p, peek(p)->line, "erwarte ')' nach Parametern");
        goto fn_fail;
    }
    advance(p);
    skip_newlines(p);
    if (!at_kind(p, TK_LBRACE)) {
        parse_fail(p, peek(p)->line, "erwarte '{' nach Funktionskopf");
        goto fn_fail;
    }
    advance(p);
    p->fn_depth++;
    StmtList body = {0};
    int ok = parse_block(p, &body);
    p->fn_depth--;
    if (!ok) goto fn_fail;
    {
        FunctionDecl *f = xcalloc(1, sizeof(FunctionDecl));
        f->line = line;
        f->name = name;
        f->params = params;
        f->param_count = count;
        f->body = body;
        return f;
    }
fn_fail:
    free(name);
    for (size_t i = 0; i < count; i++) free(params[i]);
    free(params);
    return NULL;
}

static Program *parse_program_tokens(Parser *p) {
    Program *program = xcalloc(1, sizeof(Program));
    for (;;) {
        skip_newlines(p);
        if (at_kind(p, TK_EOF)) break;
        int line = peek(p)->line;
        if (at_word(p, "Signal")) {
            advance(p);
            char *name = expect_ident(p, "Signalnamen");
            if (!name) goto fail;
            if (!at_op(p, "=")) {
                parse_fail(p, peek(p)->line, "erwarte '=' nach Signalname");
                free(name);
                goto fail;
            }
            advance(p);
            Expr *expr = NULL;
            if (!parse_expr(p, 0, &expr)) {
                free(name);
                goto fail;
            }
            program->signals = xrealloc(program->signals,
                                        (program->signal_count + 1) * sizeof(SignalDecl));
            SignalDecl *sd = &program->signals[program->signal_count++];
            sd->name = name;
            sd->expr = expr;
            sd->line = line;
            end_stmt(p);
            continue;
        }
        if (at_word(p, "funktion")) {
            advance(p);
            FunctionDecl *f = parse_function(p, line);
            if (!f) goto fail;
            program->functions = xrealloc(program->functions,
                                          (program->function_count + 1) * sizeof(FunctionDecl));
            program->functions[program->function_count++] = *f;
            free(f);
            end_stmt(p);
            continue;
        }
        if (at_word(p, "bei")) {
            advance(p);
            char *event = parse_event_name(p);
            if (!event) goto fail;
            skip_newlines(p);
            if (!at_kind(p, TK_LBRACE)) {
                parse_fail(p, peek(p)->line, "erwarte '{' nach bei-Ereignis");
                free(event);
                goto fail;
            }
            advance(p);
            StmtList body = {0};
            if (!parse_block(p, &body)) {
                free(event);
                goto fail;
            }
            program->handlers = xrealloc(program->handlers,
                                         (program->handler_count + 1) * sizeof(HandlerDecl));
            HandlerDecl *h = &program->handlers[program->handler_count++];
            h->event = event;
            h->body = body;
            h->line = line;
            end_stmt(p);
            continue;
        }
        if (at_word(p, "beobachte")) {
            advance(p);
            Expr *expr = NULL;
            if (!parse_expr(p, 0, &expr)) goto fail;
            skip_newlines(p);
            if (!at_kind(p, TK_LBRACE)) {
                parse_fail(p, peek(p)->line, "erwarte '{' nach beobachte-Ausdruck");
                expr_free(expr);
                goto fail;
            }
            advance(p);
            StmtList body = {0};
            if (!parse_block(p, &body)) {
                expr_free(expr);
                goto fail;
            }
            program->watches = xrealloc(program->watches,
                                        (program->watch_count + 1) * sizeof(WatchDecl));
            WatchDecl *w = &program->watches[program->watch_count++];
            w->expr = expr;
            w->body = body;
            w->line = line;
            end_stmt(p);
            continue;
        }
        Stmt *s = parse_stmt(p);
        if (!s) goto fail;
        list_push(&program->top, s);
        end_stmt(p);
    }
    return program;
fail:
    program_free(program);
    return NULL;
}

Program *jolt_parse(const char *source, char **error) {
    if (error) *error = NULL;
    TokenVec toks = {0};
    if (!lex_source(source, &toks, error)) return NULL;
    Parser p = {0};
    p.toks = toks.items;
    p.len = toks.len;
    p.pos = 0;
    p.fn_depth = 0;
    p.error = error;
    Program *program = parse_program_tokens(&p);
    tokens_free(&toks);
    return program;
}

void program_free(Program *p) {
    if (!p) return;
    for (size_t i = 0; i < p->signal_count; i++) {
        free(p->signals[i].name);
        expr_free(p->signals[i].expr);
    }
    free(p->signals);
    for (size_t i = 0; i < p->function_count; i++) {
        free(p->functions[i].name);
        for (size_t j = 0; j < p->functions[i].param_count; j++)
            free(p->functions[i].params[j]);
        free(p->functions[i].params);
        stmtlist_free(&p->functions[i].body);
    }
    free(p->functions);
    for (size_t i = 0; i < p->handler_count; i++) {
        free(p->handlers[i].event);
        stmtlist_free(&p->handlers[i].body);
    }
    free(p->handlers);
    for (size_t i = 0; i < p->watch_count; i++) {
        expr_free(p->watches[i].expr);
        stmtlist_free(&p->watches[i].body);
    }
    free(p->watches);
    stmtlist_free(&p->top);
    free(p);
}
