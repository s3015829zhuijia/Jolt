#include "jolt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Value value_nil(void) {
    Value v;
    v.type = VAL_NIL;
    v.as.number = 0;
    return v;
}

Value value_bool(int b) {
    Value v;
    v.type = VAL_BOOL;
    v.as.boolean = b != 0;
    return v;
}

Value value_num(double n) {
    Value v;
    v.type = VAL_NUM;
    v.as.number = n;
    return v;
}

Value value_str_owned(char *s) {
    Value v;
    v.type = VAL_STR;
    v.as.string = s;
    return v;
}

Value value_str_copy(const char *s) {
    return value_str_owned(xstrdup(s));
}

Value value_list_owned(Value *items, size_t len) {
    Value v;
    v.type = VAL_LIST;
    v.as.list.items = items;
    v.as.list.len = len;
    return v;
}

Value value_record_owned(char **keys, Value *values, size_t len) {
    Value v;
    v.type = VAL_RECORD;
    v.as.record.keys = keys;
    v.as.record.values = values;
    v.as.record.len = len;
    return v;
}

Value value_clone(const Value *v) {
    Value out = value_nil();
    switch (v->type) {
    case VAL_NIL:
        break;
    case VAL_BOOL:
        out = value_bool(v->as.boolean);
        break;
    case VAL_NUM:
        out = value_num(v->as.number);
        break;
    case VAL_STR:
        out = value_str_copy(v->as.string);
        break;
    case VAL_LIST:
        out.type = VAL_LIST;
        out.as.list.len = v->as.list.len;
        out.as.list.items = xmalloc(v->as.list.len * sizeof(Value));
        for (size_t i = 0; i < v->as.list.len; i++)
            out.as.list.items[i] = value_clone(&v->as.list.items[i]);
        break;
    case VAL_RECORD:
        out.type = VAL_RECORD;
        out.as.record.len = v->as.record.len;
        out.as.record.keys = xmalloc(v->as.record.len * sizeof(char *));
        out.as.record.values = xmalloc(v->as.record.len * sizeof(Value));
        for (size_t i = 0; i < v->as.record.len; i++) {
            out.as.record.keys[i] = xstrdup(v->as.record.keys[i]);
            out.as.record.values[i] = value_clone(&v->as.record.values[i]);
        }
        break;
    }
    return out;
}

void value_free(Value *v) {
    if (!v) return;
    switch (v->type) {
    case VAL_NIL:
    case VAL_BOOL:
    case VAL_NUM:
        break;
    case VAL_STR:
        free(v->as.string);
        break;
    case VAL_LIST:
        for (size_t i = 0; i < v->as.list.len; i++)
            value_free(&v->as.list.items[i]);
        free(v->as.list.items);
        break;
    case VAL_RECORD:
        for (size_t i = 0; i < v->as.record.len; i++) {
            free(v->as.record.keys[i]);
            value_free(&v->as.record.values[i]);
        }
        free(v->as.record.keys);
        free(v->as.record.values);
        break;
    }
    v->type = VAL_NIL;
    v->as.number = 0;
}

int value_truthy(const Value *v) {
    if (v->type == VAL_BOOL) return v->as.boolean;
    return v->type != VAL_NIL;
}

int value_equal(const Value *a, const Value *b) {
    if (a->type != b->type) return 0;
    switch (a->type) {
    case VAL_NIL:
        return 1;
    case VAL_BOOL:
        return a->as.boolean == b->as.boolean;
    case VAL_NUM:
        return a->as.number == b->as.number;
    case VAL_STR:
        return strcmp(a->as.string, b->as.string) == 0;
    case VAL_LIST:
        if (a->as.list.len != b->as.list.len) return 0;
        for (size_t i = 0; i < a->as.list.len; i++)
            if (!value_equal(&a->as.list.items[i], &b->as.list.items[i])) return 0;
        return 1;
    case VAL_RECORD:
        if (a->as.record.len != b->as.record.len) return 0;
        for (size_t i = 0; i < a->as.record.len; i++) {
            if (strcmp(a->as.record.keys[i], b->as.record.keys[i]) != 0 ||
                !value_equal(&a->as.record.values[i], &b->as.record.values[i]))
                return 0;
        }
        return 1;
    }
    return 0;
}

const char *value_type_name(const Value *v) {
    switch (v->type) {
    case VAL_NIL: return "nichts";
    case VAL_BOOL: return "wahrheitswert";
    case VAL_NUM: return "zahl";
    case VAL_STR: return "zeichenkette";
    case VAL_LIST: return "liste";
    case VAL_RECORD: return "datensatz";
    }
    return "nichts";
}

/* Expand an exponent-form decimal into plain decimal notation, like Rust's
 * Display for f64. The input is a shortest round-tripping %g result. */
static void expand_decimal(Buf *out, const char *s) {
    const char *e = strchr(s, 'e');
    if (!e) e = strchr(s, 'E');
    if (!e) {
        buf_puts(out, s);
        return;
    }
    int exp = atoi(e + 1);
    const char *p = s;
    if (*p == '-' || *p == '+') {
        buf_putc(out, *p);
        p++;
    }
    char digits[64];
    size_t nd = 0;
    for (; p < e; p++)
        if (*p >= '0' && *p <= '9' && nd + 1 < sizeof digits)
            digits[nd++] = *p;
    digits[nd] = '\0';
    int point = 1 + exp;
    if (nd == 0) {
        buf_putc(out, '0');
        return;
    }
    if (point <= 0) {
        buf_puts(out, "0.");
        for (int i = 0; i < -point; i++) buf_putc(out, '0');
        buf_puts(out, digits);
    } else if ((size_t)point >= nd) {
        buf_puts(out, digits);
        for (size_t i = nd; i < (size_t)point; i++) buf_putc(out, '0');
    } else {
        buf_putn(out, digits, (size_t)point);
        buf_putc(out, '.');
        buf_puts(out, digits + point);
    }
}

void format_number(Buf *out, double n) {
    if (isnan(n)) {
        buf_puts(out, "NaN");
        return;
    }
    if (isinf(n)) {
        buf_puts(out, n < 0 ? "-inf" : "inf");
        return;
    }
    if (n == 0.0) {
        buf_puts(out, "0");
        return;
    }
    char best[64];
    best[0] = '\0';
    for (int precision = 1; precision <= 17; precision++) {
        char candidate[64];
        snprintf(candidate, sizeof candidate, "%.*g", precision, n);
        char *end = NULL;
        double back = strtod(candidate, &end);
        if (end && *end == '\0' && back == n) {
            strcpy(best, candidate);
            break;
        }
    }
    if (best[0] == '\0') snprintf(best, sizeof best, "%.17g", n);
    expand_decimal(out, best);
}

void value_display(Buf *out, const Value *v) {
    switch (v->type) {
    case VAL_NIL:
        buf_puts(out, "nichts");
        break;
    case VAL_BOOL:
        buf_puts(out, v->as.boolean ? "wahr" : "falsch");
        break;
    case VAL_NUM:
        format_number(out, v->as.number);
        break;
    case VAL_STR:
        buf_puts(out, v->as.string);
        break;
    case VAL_LIST:
        buf_putc(out, '[');
        for (size_t i = 0; i < v->as.list.len; i++) {
            if (i) buf_puts(out, ", ");
            value_display(out, &v->as.list.items[i]);
        }
        buf_putc(out, ']');
        break;
    case VAL_RECORD:
        buf_putc(out, '{');
        for (size_t i = 0; i < v->as.record.len; i++) {
            if (i) buf_puts(out, ", ");
            buf_puts(out, v->as.record.keys[i]);
            buf_puts(out, ": ");
            value_display(out, &v->as.record.values[i]);
        }
        buf_putc(out, '}');
        break;
    }
}

char *value_display_alloc(const Value *v) {
    Buf b;
    buf_init(&b);
    value_display(&b, v);
    return buf_detach(&b);
}

void value_json_escape(Buf *out, const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"': buf_puts(out, "\\\""); break;
        case '\\': buf_puts(out, "\\\\"); break;
        case '\n': buf_puts(out, "\\n"); break;
        case '\r': buf_puts(out, "\\r"); break;
        case '\t': buf_puts(out, "\\t"); break;
        default:
            if (*p < 0x20) buf_printf(out, "\\u%04x", *p);
            else buf_putc(out, (char)*p);
            break;
        }
    }
}

void value_json(Buf *out, const Value *v) {
    switch (v->type) {
    case VAL_NIL:
        buf_puts(out, "null");
        break;
    case VAL_BOOL:
        buf_puts(out, v->as.boolean ? "true" : "false");
        break;
    case VAL_NUM:
        if (isfinite(v->as.number)) format_number(out, v->as.number);
        else buf_puts(out, "null");
        break;
    case VAL_STR:
        buf_putc(out, '"');
        value_json_escape(out, v->as.string);
        buf_putc(out, '"');
        break;
    case VAL_LIST:
        buf_putc(out, '[');
        for (size_t i = 0; i < v->as.list.len; i++) {
            if (i) buf_putc(out, ',');
            value_json(out, &v->as.list.items[i]);
        }
        buf_putc(out, ']');
        break;
    case VAL_RECORD:
        buf_putc(out, '{');
        for (size_t i = 0; i < v->as.record.len; i++) {
            if (i) buf_putc(out, ',');
            buf_putc(out, '"');
            value_json_escape(out, v->as.record.keys[i]);
            buf_puts(out, "\":");
            value_json(out, &v->as.record.values[i]);
        }
        buf_putc(out, '}');
        break;
    }
}
