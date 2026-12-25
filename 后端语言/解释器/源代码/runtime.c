#include "jolt.h"
#include "syntax.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

typedef struct {
    char *name;
    Value value;
} Signal;

typedef struct {
    bool *deps;
    size_t dep_count;
    Value last;
    int dirty;
} WatcherState;

typedef struct {
    char *name;
    Value value;
} Binding;

typedef struct {
    Binding *items;
    size_t len;
} Scope;

typedef struct {
    Scope *scopes;
    size_t len;
    size_t cap;
} Env;

typedef enum {
    FLOW_NORMAL,
    FLOW_STOP,
    FLOW_RETURN
} FlowKind;

typedef struct {
    FlowKind kind;
    Value value;
} Flow;

struct Runtime {
    Program *program;
    Signal *signals;
    size_t signal_count;
    WatcherState *watches;
    char **queue;
    size_t qhead;
    size_t qtail;
    size_t qcap;
    Buf output;
    int line;
    int dispatch_depth;
    int call_depth;
    char error[1024];
};

static void rt_error(Runtime *rt, const char *fmt, ...) {
    if (rt->error[0]) return;
    char msg[768];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    snprintf(rt->error, sizeof rt->error,
             "Jolt-Fehler [Zeile %d]: %s", rt->line, msg);
}

/* ------------------------------------------------------------------------- */
/* Environments                                                              */
/* ------------------------------------------------------------------------- */

static void env_init(Env *env) {
    env->len = 1;
    env->cap = 1;
    env->scopes = xcalloc(1, sizeof(Scope));
}

static void scope_free(Scope *s) {
    for (size_t i = 0; i < s->len; i++) {
        free(s->items[i].name);
        value_free(&s->items[i].value);
    }
    free(s->items);
    s->items = NULL;
    s->len = 0;
}

static void env_free(Env *env) {
    for (size_t i = 0; i < env->len; i++) scope_free(&env->scopes[i]);
    free(env->scopes);
    env->scopes = NULL;
    env->len = env->cap = 0;
}

static void env_push(Env *env) {
    if (env->len == env->cap) {
        env->cap = env->cap ? env->cap * 2 : 4;
        env->scopes = xrealloc(env->scopes, env->cap * sizeof(Scope));
    }
    env->scopes[env->len++] = (Scope){0};
}

static void env_pop(Env *env) {
    if (env->len == 0) return;
    scope_free(&env->scopes[env->len - 1]);
    env->len--;
}

static int scope_find(const Scope *s, const char *name) {
    for (size_t i = 0; i < s->len; i++)
        if (strcmp(s->items[i].name, name) == 0) return (int)i;
    return -1;
}

static int env_get(const Env *env, const char *name, Value *out) {
    for (size_t si = env->len; si-- > 0;) {
        int idx = scope_find(&env->scopes[si], name);
        if (idx >= 0) {
            *out = value_clone(&env->scopes[si].items[idx].value);
            return 1;
        }
    }
    return 0;
}

static int env_set_existing(Env *env, const char *name, Value value) {
    for (size_t si = env->len; si-- > 0;) {
        Scope *s = &env->scopes[si];
        int idx = scope_find(s, name);
        if (idx >= 0) {
            value_free(&s->items[idx].value);
            s->items[idx].value = value;
            return 1;
        }
    }
    return 0;
}

/* Takes ownership of value and duplicates name. */
static void env_define(Env *env, const char *name, Value value) {
    Scope *s = &env->scopes[env->len - 1];
    int idx = scope_find(s, name);
    if (idx >= 0) {
        value_free(&s->items[idx].value);
        s->items[idx].value = value;
        return;
    }
    s->items = xrealloc(s->items, (s->len + 1) * sizeof(Binding));
    s->items[s->len].name = xstrdup(name);
    s->items[s->len].value = value;
    s->len++;
}

static Flow flow_normal(void) {
    Flow f;
    f.kind = FLOW_NORMAL;
    f.value = value_nil();
    return f;
}

/* ------------------------------------------------------------------------- */
/* Runtime object and queue                                                  */
/* ------------------------------------------------------------------------- */

static int find_signal(const Runtime *rt, const char *name) {
    for (size_t i = 0; i < rt->signal_count; i++)
        if (strcmp(rt->signals[i].name, name) == 0) return (int)i;
    return -1;
}

static const FunctionDecl *find_function(const Runtime *rt, const char *name) {
    for (size_t i = 0; i < rt->program->function_count; i++)
        if (strcmp(rt->program->functions[i].name, name) == 0)
            return &rt->program->functions[i];
    return NULL;
}

static void queue_push(Runtime *rt, const char *event) {
    if (rt->qtail == rt->qcap) {
        if (rt->qhead > 0) {
            size_t live = rt->qtail - rt->qhead;
            if (live) memmove(rt->queue, rt->queue + rt->qhead,
                              live * sizeof(char *));
            rt->qhead = 0;
            rt->qtail = live;
        }
        if (rt->qtail == rt->qcap) {
            rt->qcap = rt->qcap ? rt->qcap * 2 : 16;
            rt->queue = xrealloc(rt->queue, rt->qcap * sizeof(char *));
        }
    }
    rt->queue[rt->qtail++] = xstrdup(event);
}

static int queue_pop(Runtime *rt, char **event) {
    if (rt->qhead == rt->qtail) {
        rt->qhead = rt->qtail = 0;
        return 0;
    }
    *event = rt->queue[rt->qhead];
    rt->queue[rt->qhead++] = NULL;
    if (rt->qhead == rt->qtail) rt->qhead = rt->qtail = 0;
    return 1;
}

static int exec_block(Runtime *rt, const StmtList *body, Env *env, Flow *flow);
static int flush_watchers(Runtime *rt);

static int dispatch(Runtime *rt, const char *event, int depth) {
    rt->dispatch_depth = depth;
    for (size_t i = 0; i < rt->program->handler_count; i++) {
        HandlerDecl *h = &rt->program->handlers[i];
        if (strcmp(h->event, event) != 0) continue;
        rt->line = h->line;
        Env env;
        env_init(&env);
        Flow flow = flow_normal();
        int ok = exec_block(rt, &h->body, &env, &flow);
        env_free(&env);
        value_free(&flow.value);
        if (!ok) return 0;
    }
    if (!flush_watchers(rt)) return 0;
    if (depth <= 1) {
        char *next = NULL;
        while (queue_pop(rt, &next)) {
            int ok = dispatch(rt, next, depth + 1);
            free(next);
            next = NULL;
            if (!ok) return 0;
        }
    }
    rt->dispatch_depth = depth > 0 ? depth - 1 : 0;
    return 1;
}

static void set_signal(Runtime *rt, size_t idx, Value value) {
    value_free(&rt->signals[idx].value);
    rt->signals[idx].value = value;
    for (size_t i = 0; i < rt->program->watch_count; i++) {
        WatcherState *w = &rt->watches[i];
        if (idx < w->dep_count && w->deps[idx]) w->dirty = 1;
    }
}

static void assign_value(Runtime *rt, const char *name, Value value, Env *env) {
    if (env_set_existing(env, name, value)) return;
    int idx = find_signal(rt, name);
    if (idx >= 0) {
        set_signal(rt, (size_t)idx, value);
        return;
    }
    value_free(&value);
    rt_error(rt, "Zuweisung an nicht deklariertes Signal '%s'", name);
}

/* ------------------------------------------------------------------------- */
/* Evaluation                                                                */
/* ------------------------------------------------------------------------- */

static int eval(Runtime *rt, const Expr *e, Env *env, bool *deps, Value *out);
static int call_function(Runtime *rt, const char *name, Value *args,
                         size_t argc, Value *out);

static char *trimmed_copy(const char *s, size_t *out_len) {
    size_t len = strlen(s), i = 0, first = len, last = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t n = utf8_decode((const unsigned char *)s + i, len - i, &cp);
        if (!n) break;
        if (!iswspace((wint_t)cp)) {
            if (first == len) first = i;
            last = i + n;
        }
        i += n;
    }
    if (first == len) {
        *out_len = 0;
        return xstrdup("");
    }
    *out_len = last - first;
    return xstrndup(s + first, *out_len);
}

static int eval_binary(Runtime *rt, const char *op, const Value *a,
                       const Value *b, Value *out) {
    if (!strcmp(op, "+")) {
        if (a->type == VAL_NUM && b->type == VAL_NUM) {
            *out = value_num(a->as.number + b->as.number);
            return 1;
        }
        if (a->type == VAL_STR || b->type == VAL_STR) {
            Buf text;
            buf_init(&text);
            value_display(&text, a);
            value_display(&text, b);
            *out = value_str_owned(buf_detach(&text));
            return 1;
        }
        rt_error(rt, "'+' erfordert zwei Zahlen oder Zeichenketten");
        return 0;
    }
    if (!strcmp(op, "==") || !strcmp(op, "!=")) {
        int equal = value_equal(a, b);
        *out = value_bool(!strcmp(op, "==") ? equal : !equal);
        return 1;
    }
    if (!strcmp(op, "<") || !strcmp(op, "<=") ||
        !strcmp(op, ">") || !strcmp(op, ">=")) {
        int cmp = 0;
        if (a->type == VAL_NUM && b->type == VAL_NUM) {
            if (isnan(a->as.number) || isnan(b->as.number)) {
                rt_error(rt, "nicht vergleichbare Werte");
                return 0;
            }
            cmp = a->as.number < b->as.number ? -1 :
                  a->as.number > b->as.number ? 1 : 0;
        } else if (a->type == VAL_STR && b->type == VAL_STR) {
            cmp = strcmp(a->as.string, b->as.string);
            cmp = cmp < 0 ? -1 : cmp > 0 ? 1 : 0;
        } else {
            rt_error(rt, "Vergleich erfordert zwei Zahlen oder zwei Zeichenketten");
            return 0;
        }
        int result = !strcmp(op, "<") ? cmp < 0 :
                     !strcmp(op, "<=") ? cmp <= 0 :
                     !strcmp(op, ">") ? cmp > 0 : cmp >= 0;
        *out = value_bool(result);
        return 1;
    }
    if (a->type != VAL_NUM || b->type != VAL_NUM) {
        rt_error(rt, "'%s' erfordert Zahlen", op);
        return 0;
    }
    double x = a->as.number, y = b->as.number;
    if (!strcmp(op, "-")) {
        *out = value_num(x - y);
    } else if (!strcmp(op, "*")) {
        *out = value_num(x * y);
    } else if (!strcmp(op, "/")) {
        if (y == 0.0) {
            rt_error(rt, "Division durch null");
            return 0;
        }
        *out = value_num(x / y);
    } else if (!strcmp(op, "%")) {
        if (y == 0.0) {
            rt_error(rt, "Modulo durch null");
            return 0;
        }
        *out = value_num(fmod(x, y));
    } else if (!strcmp(op, "**")) {
        *out = value_num(pow(x, y));
    } else {
        rt_error(rt, "unbekannter Operator '%s'", op);
        return 0;
    }
    return 1;
}

static int eval(Runtime *rt, const Expr *e, Env *env, bool *deps, Value *out) {
    *out = value_nil();
    switch (e->kind) {
    case EX_NIL:
        return 1;
    case EX_BOOL:
        *out = value_bool(e->as.boolean);
        return 1;
    case EX_NUM:
        *out = value_num(e->as.number);
        return 1;
    case EX_STR:
        *out = value_str_copy(e->as.string);
        return 1;
    case EX_VAR: {
        if (env_get(env, e->as.name, out)) return 1;
        int idx = find_signal(rt, e->as.name);
        if (idx < 0) {
            rt_error(rt, "unbekannter Name '%s'", e->as.name);
            return 0;
        }
        if (deps) deps[idx] = true;
        *out = value_clone(&rt->signals[idx].value);
        return 1;
    }
    case EX_LIST: {
        size_t len = e->as.list.len;
        Value *items = xcalloc(len, sizeof(Value));
        for (size_t i = 0; i < len; i++) {
            if (!eval(rt, e->as.list.items[i], env, deps, &items[i])) {
                for (size_t j = 0; j < i; j++) value_free(&items[j]);
                free(items);
                return 0;
            }
        }
        *out = value_list_owned(items, len);
        return 1;
    }
    case EX_RECORD: {
        size_t len = e->as.record.len;
        char **keys = xcalloc(len, sizeof(char *));
        Value *values = xcalloc(len, sizeof(Value));
        for (size_t i = 0; i < len; i++) {
            keys[i] = xstrdup(e->as.record.fields[i].key);
            if (!eval(rt, e->as.record.fields[i].value, env, deps, &values[i])) {
                for (size_t j = 0; j <= i; j++) value_free(&values[j]);
                for (size_t j = 0; j <= i; j++) free(keys[j]);
                free(keys);
                free(values);
                return 0;
            }
        }
        *out = value_record_owned(keys, values, len);
        return 1;
    }
    case EX_UNARY: {
        Value operand;
        if (!eval(rt, e->as.unary.operand, env, deps, &operand)) return 0;
        int ok = 1;
        if (!strcmp(e->as.unary.op, "-")) {
            if (operand.type == VAL_NUM) {
                *out = value_num(-operand.as.number);
            } else {
                rt_error(rt, "unäres '-' erfordert eine Zahl");
                ok = 0;
            }
        } else {
            *out = value_bool(!value_truthy(&operand));
        }
        value_free(&operand);
        return ok;
    }
    case EX_BINARY: {
        const char *op = e->as.binary.op;
        if (!strcmp(op, "und") || !strcmp(op, "oder")) {
            Value left;
            if (!eval(rt, e->as.binary.left, env, deps, &left)) return 0;
            int truth = value_truthy(&left);
            value_free(&left);
            if (!strcmp(op, "und") && !truth) {
                *out = value_bool(0);
                return 1;
            }
            if (!strcmp(op, "oder") && truth) {
                *out = value_bool(1);
                return 1;
            }
            Value right;
            if (!eval(rt, e->as.binary.right, env, deps, &right)) return 0;
            *out = value_bool(value_truthy(&right));
            value_free(&right);
            return 1;
        }
        Value left;
        if (!eval(rt, e->as.binary.left, env, deps, &left)) return 0;
        Value right;
        if (!eval(rt, e->as.binary.right, env, deps, &right)) {
            value_free(&left);
            return 0;
        }
        int ok = eval_binary(rt, op, &left, &right, out);
        value_free(&left);
        value_free(&right);
        return ok;
    }
    case EX_FIELD: {
        Value object;
        if (!eval(rt, e->as.field.object, env, deps, &object)) return 0;
        int ok = 1;
        if (object.type != VAL_RECORD) {
            rt_error(rt, "Feldzugriff erfordert einen Datensatz");
            ok = 0;
        } else {
            size_t i;
            for (i = 0; i < object.as.record.len; i++)
                if (!strcmp(object.as.record.keys[i], e->as.field.name)) break;
            if (i == object.as.record.len) {
                rt_error(rt, "Datensatz hat kein Feld '%s'", e->as.field.name);
                ok = 0;
            } else {
                *out = value_clone(&object.as.record.values[i]);
            }
        }
        value_free(&object);
        return ok;
    }
    case EX_INDEX: {
        Value object;
        if (!eval(rt, e->as.index.object, env, deps, &object)) return 0;
        Value index;
        if (!eval(rt, e->as.index.index, env, deps, &index)) {
            value_free(&object);
            return 0;
        }
        int ok = 1;
        if (object.type == VAL_LIST && index.type == VAL_NUM) {
            double n = trunc(index.as.number);
            if (!isfinite(n) || n < 0 || n >= (double)object.as.list.len) {
                rt_error(rt, "Listenindex außerhalb des Bereichs");
                ok = 0;
            } else {
                *out = value_clone(&object.as.list.items[(size_t)n]);
            }
        } else if (object.type == VAL_RECORD && index.type == VAL_STR) {
            size_t i;
            for (i = 0; i < object.as.record.len; i++)
                if (!strcmp(object.as.record.keys[i], index.as.string)) break;
            if (i == object.as.record.len) {
                rt_error(rt, "Datensatz hat kein Feld '%s'", index.as.string);
                ok = 0;
            } else {
                *out = value_clone(&object.as.record.values[i]);
            }
        } else {
            rt_error(rt, "ungültige Indexoperation");
            ok = 0;
        }
        value_free(&object);
        value_free(&index);
        return ok;
    }
    case EX_CALL: {
        size_t argc = e->as.call.argc;
        Value *args = xcalloc(argc, sizeof(Value));
        for (size_t i = 0; i < argc; i++) {
            if (!eval(rt, e->as.call.args[i], env, deps, &args[i])) {
                for (size_t j = 0; j < i; j++) value_free(&args[j]);
                free(args);
                return 0;
            }
        }
        return call_function(rt, e->as.call.name, args, argc, out);
    }
    case EX_IF: {
        Value cond;
        if (!eval(rt, e->as.ifexpr.cond, env, deps, &cond)) return 0;
        int truth = value_truthy(&cond);
        value_free(&cond);
        return eval(rt, truth ? e->as.ifexpr.then_expr : e->as.ifexpr.else_expr,
                    env, deps, out);
    }
    }
    return 0;
}

static int lines_builtin(Runtime *rt, Value *args, size_t argc, Value *out) {
    if (argc != 1 || args[0].type != VAL_STR) {
        rt_error(rt, argc != 1 ? "zeilen erwartet 1 Argument(e)"
                               : "zeilen() erfordert eine Zeichenkette");
        return 0;
    }
    const char *text = args[0].as.string;
    size_t len = strlen(text), start = 0;
    Value *items = NULL;
    size_t count = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i != len && text[i] != '\n') continue;
        size_t end = i;
        if (end > start && text[end - 1] == '\r') end--;
        items = xrealloc(items, (count + 1) * sizeof(Value));
        items[count++] = value_str_owned(xstrndup(text + start, end - start));
        start = i + 1;
    }
    if (count && items[count - 1].type == VAL_STR &&
        items[count - 1].as.string[0] == '\0') {
        value_free(&items[count - 1]);
        count--;
    }
    *out = value_list_owned(items, count);
    return 1;
}

static int integer_builtin(Runtime *rt, const Value *arg, Value *out) {
    if (arg->type == VAL_NUM) {
        *out = value_num(trunc(arg->as.number));
        return 1;
    }
    if (arg->type == VAL_STR) {
        size_t len = 0;
        char *text = trimmed_copy(arg->as.string, &len);
        if (len == 0) {
            free(text);
            rt_error(rt, "ganzzahl() kann Zeichenkette nicht lesen");
            return 0;
        }
        /* Accept a complete decimal number (with optional fraction/exponent);
         * reject hex floats and other strtod extensions. */
        size_t i = 0;
        if (text[i] == '+' || text[i] == '-') i++;
        int digits = 0;
        while (isdigit((unsigned char)text[i])) {
            i++;
            digits++;
        }
        if (text[i] == '.') {
            i++;
            while (isdigit((unsigned char)text[i])) {
                i++;
                digits++;
            }
        }
        if (digits == 0) {
            free(text);
            rt_error(rt, "ganzzahl() kann Zeichenkette nicht lesen");
            return 0;
        }
        if (text[i] == 'e' || text[i] == 'E') {
            i++;
            if (text[i] == '+' || text[i] == '-') i++;
            int exp_digits = 0;
            while (isdigit((unsigned char)text[i])) {
                i++;
                exp_digits++;
            }
            if (exp_digits == 0) {
                free(text);
                rt_error(rt, "ganzzahl() kann Zeichenkette nicht lesen");
                return 0;
            }
        }
        if (text[i] != '\0') {
            free(text);
            rt_error(rt, "ganzzahl() kann Zeichenkette nicht lesen");
            return 0;
        }
        char *end = NULL;
        errno = 0;
        double n = strtod(text, &end);
        if (!end || *end != '\0' || end == text || !isfinite(n)) {
            free(text);
            rt_error(rt, "ganzzahl() kann Zeichenkette nicht lesen");
            return 0;
        }
        free(text);
        *out = value_num(trunc(n));
        return 1;
    }
    rt_error(rt, "ganzzahl() erfordert eine Zahl oder Zeichenkette");
    return 0;
}

static int builtin(Runtime *rt, const char *name, Value *args, size_t argc,
                   Value *out) {
    int ok = 0;
    if (!strcmp(name, "zeichenkette")) {
        if (argc != 1) {
            rt_error(rt, "zeichenkette erwartet 1 Argument(e)");
            goto done;
        }
        *out = value_str_owned(value_display_alloc(&args[0]));
        ok = 1;
    } else if (!strcmp(name, "ganzzahl")) {
        if (argc != 1) {
            rt_error(rt, "ganzzahl erwartet 1 Argument(e)");
            goto done;
        }
        ok = integer_builtin(rt, &args[0], out);
    } else if (!strcmp(name, "länge")) {
        if (argc != 1) {
            rt_error(rt, "länge erwartet 1 Argument(e)");
            goto done;
        }
        if (args[0].type == VAL_STR) {
            *out = value_num((double)utf8_count(args[0].as.string));
            ok = 1;
        } else if (args[0].type == VAL_LIST) {
            *out = value_num((double)args[0].as.list.len);
            ok = 1;
        } else if (args[0].type == VAL_RECORD) {
            *out = value_num((double)args[0].as.record.len);
            ok = 1;
        } else {
            rt_error(rt, "länge() erfordert Zeichenkette, Liste oder Datensatz");
        }
    } else if (!strcmp(name, "betrag") || !strcmp(name, "abrunden") ||
               !strcmp(name, "wurzel")) {
        if (argc != 1) {
            rt_error(rt, "%s erwartet 1 Argument(e)", name);
            goto done;
        }
        if (args[0].type != VAL_NUM) {
            rt_error(rt, "%s() erfordert eine Zahl", name);
            goto done;
        }
        double x = args[0].as.number;
        if (!strcmp(name, "wurzel") && x < 0.0) {
            rt_error(rt, "wurzel() aus negativer Zahl");
            goto done;
        }
        *out = value_num(!strcmp(name, "betrag") ? fabs(x) :
                         !strcmp(name, "abrunden") ? floor(x) : sqrt(x));
        ok = 1;
    } else if (!strcmp(name, "minimum") || !strcmp(name, "maximum")) {
        if (argc != 2) {
            rt_error(rt, "%s erwartet 2 Argument(e)", name);
            goto done;
        }
        if (args[0].type != VAL_NUM || args[1].type != VAL_NUM) {
            rt_error(rt, "minimum/maximum erfordern Zahlen");
            goto done;
        }
        double a = args[0].as.number, b = args[1].as.number;
        if (isnan(a)) *out = value_num(b);
        else if (isnan(b)) *out = value_num(a);
        else *out = value_num(!strcmp(name, "minimum") ? (a < b ? a : b)
                                                       : (a > b ? a : b));
        ok = 1;
    } else if (!strcmp(name, "typ")) {
        if (argc != 1) {
            rt_error(rt, "typ erwartet 1 Argument(e)");
            goto done;
        }
        *out = value_str_copy(value_type_name(&args[0]));
        ok = 1;
    } else if (!strcmp(name, "lies")) {
        if (argc != 1) {
            rt_error(rt, "lies erwartet 1 Argument(e)");
            goto done;
        }
        if (args[0].type != VAL_STR) {
            rt_error(rt, "lies() erfordert einen Dateipfad als Zeichenkette");
            goto done;
        }
        char *error = NULL;
        size_t len = 0;
        char *text = jolt_read_file(args[0].as.string, &len, &error);
        if (!text) {
            rt_error(rt, "lies(): '%s' kann nicht gelesen werden: %s",
                     args[0].as.string, error ? error : "Dateifehler");
            free(error);
            goto done;
        }
        *out = value_str_owned(text);
        ok = 1;
    } else if (!strcmp(name, "zeilen")) {
        ok = lines_builtin(rt, args, argc, out);
    } else {
        rt_error(rt, "unbekannte Funktion '%s' (weder eingebaut noch definiert)", name);
    }
done:
    for (size_t i = 0; i < argc; i++) value_free(&args[i]);
    free(args);
    return ok;
}

static int call_function(Runtime *rt, const char *name, Value *args,
                         size_t argc, Value *out) {
    const FunctionDecl *f = find_function(rt, name);
    if (!f) return builtin(rt, name, args, argc, out);
    if (argc != f->param_count) {
        rt_error(rt, "%s erwartet %zu Argument(e), erhalten %zu",
                 name, f->param_count, argc);
        for (size_t i = 0; i < argc; i++) value_free(&args[i]);
        free(args);
        return 0;
    }
    if (rt->call_depth >= 256) {
        rt_error(rt, "Rekursionstiefe (256) überschritten");
        for (size_t i = 0; i < argc; i++) value_free(&args[i]);
        free(args);
        return 0;
    }
    rt->call_depth++;
    Env env;
    env_init(&env);
    for (size_t i = 0; i < argc; i++) {
        env_define(&env, f->params[i], args[i]);
        args[i] = value_nil();
    }
    free(args);
    int saved_line = rt->line;
    rt->line = f->line;
    Flow flow = flow_normal();
    int ok = exec_block(rt, &f->body, &env, &flow);
    env_free(&env);
    rt->call_depth--;
    if (!ok) {
        value_free(&flow.value);
        return 0;
    }
    rt->line = saved_line;
    if (flow.kind == FLOW_RETURN) {
        *out = flow.value;
        return 1;
    }
    value_free(&flow.value);
    if (flow.kind == FLOW_STOP) {
        rt_error(rt, "'stopp' ohne umgebende Schleife in Funktion");
        return 0;
    }
    *out = value_nil();
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Statements, watchers, run                                                 */
/* ------------------------------------------------------------------------- */

static int exec_stmts(Runtime *rt, const StmtList *list, Env *env, Flow *flow) {
    for (size_t i = 0; i < list->len; i++) {
        Stmt *st = list->items[i];
        rt->line = st->line;
        switch (st->kind) {
        case ST_LET: {
            Value value;
            if (!eval(rt, st->as.let.expr, env, NULL, &value)) return 0;
            env_define(env, st->as.let.name, value);
            break;
        }
        case ST_ASSIGN: {
            Value value;
            if (!eval(rt, st->as.assign.expr, env, NULL, &value)) return 0;
            int before = rt->error[0] != '\0';
            assign_value(rt, st->as.assign.name, value, env);
            if (!before && rt->error[0]) return 0;
            break;
        }
        case ST_SAY: {
            Value value;
            if (!eval(rt, st->as.say.expr, env, NULL, &value)) return 0;
            value_display(&rt->output, &value);
            buf_putc(&rt->output, '\n');
            value_free(&value);
            break;
        }
        case ST_EMIT:
            queue_push(rt, st->as.event.event);
            break;
        case ST_DISPATCH: {
            int next_depth = rt->dispatch_depth + 1;
            if (next_depth > 64) {
                rt_error(rt, "abschicken-Tiefenlimit (64) überschritten");
                return 0;
            }
            if (!dispatch(rt, st->as.event.event, next_depth)) return 0;
            break;
        }
        case ST_IF: {
            Value cond;
            if (!eval(rt, st->as.ifstmt.cond, env, NULL, &cond)) return 0;
            int truth = value_truthy(&cond);
            value_free(&cond);
            const StmtList *branch = truth ? &st->as.ifstmt.then_body
                                           : &st->as.ifstmt.else_body;
            Flow sub = flow_normal();
            if (!exec_block(rt, branch, env, &sub)) return 0;
            if (sub.kind != FLOW_NORMAL) {
                *flow = sub;
                return 1;
            }
            value_free(&sub.value);
            break;
        }
        case ST_REPEAT: {
            Value count_value;
            if (!eval(rt, st->as.repeat.count, env, NULL, &count_value)) return 0;
            if (count_value.type != VAL_NUM) {
                value_free(&count_value);
                rt_error(rt, "wiederhole-Anzahl muss eine Zahl sein");
                return 0;
            }
            double n = count_value.as.number;
            value_free(&count_value);
            if (!isfinite(n) || n < 0.0 || floor(n) != n ||
                n > (double)ULLONG_MAX) {
                rt_error(rt, "wiederhole-Anzahl muss eine nichtnegative Ganzzahl sein");
                return 0;
            }
            unsigned long long count = (unsigned long long)n;
            for (unsigned long long k = 0; k < count; k++) {
                Flow sub = flow_normal();
                if (!exec_block(rt, &st->as.repeat.body, env, &sub)) return 0;
                if (sub.kind == FLOW_RETURN) {
                    *flow = sub;
                    return 1;
                }
                if (sub.kind == FLOW_STOP) {
                    value_free(&sub.value);
                    break;
                }
                value_free(&sub.value);
            }
            break;
        }
        case ST_WHILE: {
            unsigned long long iterations = 0;
            for (;;) {
                rt->line = st->line;
                Value cond;
                if (!eval(rt, st->as.whilestmt.cond, env, NULL, &cond)) return 0;
                int truth = value_truthy(&cond);
                value_free(&cond);
                if (!truth) break;
                iterations++;
                if (iterations > 1000000ULL) {
                    rt_error(rt, "solange-Schleife nach 1000000 Durchläufen abgebrochen");
                    return 0;
                }
                Flow sub = flow_normal();
                if (!exec_block(rt, &st->as.whilestmt.body, env, &sub)) return 0;
                if (sub.kind == FLOW_RETURN) {
                    *flow = sub;
                    return 1;
                }
                if (sub.kind == FLOW_STOP) {
                    value_free(&sub.value);
                    break;
                }
                value_free(&sub.value);
            }
            break;
        }
        case ST_RETURN: {
            Value value;
            if (!eval(rt, st->as.ret.expr, env, NULL, &value)) return 0;
            flow->kind = FLOW_RETURN;
            flow->value = value;
            return 1;
        }
        case ST_CALL: {
            size_t argc = st->as.call.argc;
            Value *args = xcalloc(argc, sizeof(Value));
            for (size_t j = 0; j < argc; j++) {
                if (!eval(rt, st->as.call.args[j], env, NULL, &args[j])) {
                    for (size_t k = 0; k < j; k++) value_free(&args[k]);
                    free(args);
                    return 0;
                }
            }
            Value ignored;
            if (!call_function(rt, st->as.call.name, args, argc, &ignored)) return 0;
            value_free(&ignored);
            break;
        }
        case ST_STOP:
            flow->kind = FLOW_STOP;
            return 1;
        }
    }
    return 1;
}

static int exec_block(Runtime *rt, const StmtList *body, Env *env, Flow *flow) {
    env_push(env);
    int ok = exec_stmts(rt, body, env, flow);
    env_pop(env);
    return ok;
}

static int flush_watchers(Runtime *rt) {
    int iterations = 0;
    for (;;) {
        int any = 0;
        for (size_t i = 0; i < rt->program->watch_count; i++)
            if (rt->watches[i].dirty) any = 1;
        if (!any) break;
        iterations++;
        if (iterations > 100) {
            rt_error(rt, "reaktive Schleife erkannt (100 Beobachter-Iterationen)");
            return 0;
        }
        for (size_t i = 0; i < rt->program->watch_count; i++) {
            WatcherState *w = &rt->watches[i];
            if (!w->dirty) continue;
            WatchDecl *decl = &rt->program->watches[i];
            rt->line = decl->line;
            bool *deps = xcalloc(rt->signal_count, sizeof(bool));
            Env env;
            env_init(&env);
            Value value = value_nil();
            int ok = eval(rt, decl->expr, &env, deps, &value);
            env_free(&env);
            if (!ok) {
                free(deps);
                return 0;
            }
            free(w->deps);
            w->deps = deps;
            w->dep_count = rt->signal_count;
            if (!value_equal(&value, &w->last)) {
                value_free(&w->last);
                w->last = value;
                w->dirty = 0;
                Env body_env;
                env_init(&body_env);
                Flow flow = flow_normal();
                ok = exec_block(rt, &decl->body, &body_env, &flow);
                env_free(&body_env);
                value_free(&flow.value);
                if (!ok) return 0;
            } else {
                value_free(&value);
                w->dirty = 0;
            }
        }
    }
    return 1;
}

static Runtime *runtime_build(Program *program, char **error) {
    Runtime *rt = xcalloc(1, sizeof(Runtime));
    rt->program = program;
    rt->line = 1;
    buf_init(&rt->output);
    rt->signals = xcalloc(program->signal_count, sizeof(Signal));
    for (size_t i = 0; i < program->signal_count; i++) {
        SignalDecl *decl = &program->signals[i];
        rt->line = decl->line;
        for (size_t j = 0; j < i; j++) {
            if (!strcmp(rt->signals[j].name, decl->name)) {
                rt_error(rt, "doppeltes Signal '%s'", decl->name);
                goto fail;
            }
        }
        Env env;
        env_init(&env);
        Value value = value_nil();
        int ok = eval(rt, decl->expr, &env, NULL, &value);
        env_free(&env);
        if (!ok) goto fail;
        rt->signals[i].name = xstrdup(decl->name);
        rt->signals[i].value = value;
        rt->signal_count++;
    }
    rt->watches = xcalloc(program->watch_count, sizeof(WatcherState));
    for (size_t i = 0; i < program->watch_count; i++) {
        WatchDecl *decl = &program->watches[i];
        rt->line = decl->line;
        WatcherState *w = &rt->watches[i];
        w->deps = xcalloc(rt->signal_count, sizeof(bool));
        w->dep_count = rt->signal_count;
        w->last = value_nil();
        w->dirty = 0;
        Env env;
        env_init(&env);
        int ok = eval(rt, decl->expr, &env, w->deps, &w->last);
        env_free(&env);
        if (!ok) {
            /* Signal count is used as the allocation bound during cleanup. */
            goto fail;
        }
    }
    return rt;
fail:
    if (error) *error = xstrdup(rt->error);
    rt->signal_count = program->signal_count;
    runtime_free(rt);
    return NULL;
}

static int runtime_run(Runtime *rt) {
    rt->error[0] = '\0';
    rt->line = 1;
    int has_start = 0;
    for (size_t i = 0; i < rt->program->handler_count; i++)
        if (!strcmp(rt->program->handlers[i].event, "start")) has_start = 1;
    if (has_start && !dispatch(rt, "start", 1)) return 0;
    Env env;
    env_init(&env);
    Flow flow = flow_normal();
    int ok = exec_stmts(rt, &rt->program->top, &env, &flow);
    env_free(&env);
    value_free(&flow.value);
    if (!ok) return 0;
    if (!flush_watchers(rt)) return 0;
    char *event = NULL;
    while (queue_pop(rt, &event)) {
        ok = dispatch(rt, event, 1);
        free(event);
        event = NULL;
        if (!ok) return 0;
    }
    return 1;
}

char *jolt_wrap_error(const char *error) {
    Buf b;
    buf_init(&b);
    if (!strncmp(error, "Jolt-Fehler", 11)) {
        buf_puts(&b, error);
    } else if (!strncmp(error, "Zeile ", 6)) {
        int line = atoi(error + 6);
        const char *colon = strchr(error, ':');
        buf_printf(&b, "Jolt-Fehler [Zeile %d]:%s", line, colon ? colon + 1 : "");
    } else {
        buf_printf(&b, "Jolt-Fehler: %s", error);
    }
    return buf_detach(&b);
}

void jolt_run(const char *source, JoltResult *result) {
    memset(result, 0, sizeof *result);
    char *parse_error = NULL;
    Program *program = jolt_parse(source, &parse_error);
    if (!program) {
        result->error = jolt_wrap_error(parse_error ? parse_error : "Syntaxfehler");
        free(parse_error);
        return;
    }
    char *build_error = NULL;
    Runtime *rt = runtime_build(program, &build_error);
    if (!rt) {
        result->error = build_error ? build_error : xstrdup("Jolt-Fehler: Aufbau fehlgeschlagen");
        return;
    }
    if (!runtime_run(rt)) {
        result->error = xstrdup(rt->error[0] ? rt->error : "Jolt-Fehler: Ausführung fehlgeschlagen");
        runtime_free(rt);
        return;
    }
    result->ok = 1;
    result->runtime = rt;
    result->output = buf_copy(&rt->output);
}

void jolt_result_free(JoltResult *result) {
    if (!result) return;
    runtime_free(result->runtime);
    free(result->output);
    free(result->error);
    memset(result, 0, sizeof *result);
}

void runtime_free(Runtime *rt) {
    if (!rt) return;
    for (size_t i = 0; i < rt->signal_count; i++) {
        free(rt->signals[i].name);
        value_free(&rt->signals[i].value);
    }
    free(rt->signals);
    if (rt->watches) {
        for (size_t i = 0; i < rt->program->watch_count; i++) {
            free(rt->watches[i].deps);
            value_free(&rt->watches[i].last);
        }
    }
    free(rt->watches);
    if (rt->queue) {
        for (size_t i = rt->qhead; i < rt->qtail; i++) free(rt->queue[i]);
    }
    free(rt->queue);
    buf_free(&rt->output);
    program_free(rt->program);
    free(rt);
}

int runtime_dispatch_event(Runtime *rt, const char *event, char **error) {
    if (error) *error = NULL;
    rt->error[0] = '\0';
    rt->dispatch_depth = 0;
    rt->call_depth = 0;
    if (!dispatch(rt, event, 1)) {
        if (error) *error = xstrdup(rt->error[0] ? rt->error : "Jolt-Fehler: Ereignisfehler");
        return 0;
    }
    return 1;
}

char *runtime_state_json(const Runtime *rt) {
    Buf b;
    buf_init(&b);
    buf_puts(&b, "{\"ready\":true,\"events\":[");
    int first = 1;
    for (size_t i = 0; i < rt->program->handler_count; i++) {
        const char *event = rt->program->handlers[i].event;
        int seen = 0;
        for (size_t j = 0; j < i; j++)
            if (!strcmp(rt->program->handlers[j].event, event)) seen = 1;
        if (seen) continue;
        if (!first) buf_putc(&b, ',');
        first = 0;
        buf_putc(&b, '"');
        value_json_escape(&b, event);
        buf_putc(&b, '"');
    }
    buf_puts(&b, "],\"signals\":{");
    for (size_t i = 0; i < rt->signal_count; i++) {
        if (i) buf_putc(&b, ',');
        buf_putc(&b, '"');
        value_json_escape(&b, rt->signals[i].name);
        buf_puts(&b, "\":");
        value_json(&b, &rt->signals[i].value);
    }
    buf_puts(&b, "}}");
    return buf_detach(&b);
}

const char *runtime_output(const Runtime *rt, size_t *len) {
    if (len) *len = rt->output.len;
    return rt->output.data ? rt->output.data : "";
}

size_t runtime_signal_count(const Runtime *rt) {
    return rt->signal_count;
}

const char *runtime_signal_name(const Runtime *rt, size_t i) {
    return i < rt->signal_count ? rt->signals[i].name : NULL;
}

const Value *runtime_signal_value(const Runtime *rt, size_t i) {
    return i < rt->signal_count ? &rt->signals[i].value : NULL;
}

size_t runtime_event_count(const Runtime *rt) {
    size_t count = 0;
    for (size_t i = 0; i < rt->program->handler_count; i++) {
        const char *event = rt->program->handlers[i].event;
        int seen = 0;
        for (size_t j = 0; j < i; j++)
            if (!strcmp(rt->program->handlers[j].event, event)) seen = 1;
        if (!seen) count++;
    }
    return count;
}

const char *runtime_event_name(const Runtime *rt, size_t index) {
    size_t count = 0;
    for (size_t i = 0; i < rt->program->handler_count; i++) {
        const char *event = rt->program->handlers[i].event;
        int seen = 0;
        for (size_t j = 0; j < i; j++)
            if (!strcmp(rt->program->handlers[j].event, event)) seen = 1;
        if (seen) continue;
        if (count++ == index) return event;
    }
    return NULL;
}
