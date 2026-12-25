#ifndef JOLT_H
#define JOLT_H

#include <stddef.h>

#include "util.h"

typedef enum {
    VAL_NIL,
    VAL_BOOL,
    VAL_NUM,
    VAL_STR,
    VAL_LIST,
    VAL_RECORD
} ValueType;

typedef struct Value Value;

struct Value {
    ValueType type;
    union {
        int boolean;
        double number;
        char *string;
        struct {
            Value *items;
            size_t len;
        } list;
        struct {
            char **keys;
            Value *values;
            size_t len;
        } record;
    } as;
};

Value value_nil(void);
Value value_bool(int b);
Value value_num(double n);
Value value_str_owned(char *s);
Value value_str_copy(const char *s);
Value value_list_owned(Value *items, size_t len);
Value value_record_owned(char **keys, Value *values, size_t len);
Value value_clone(const Value *v);
void value_free(Value *v);
int value_truthy(const Value *v);
int value_equal(const Value *a, const Value *b);
const char *value_type_name(const Value *v);
void value_display(Buf *out, const Value *v);
char *value_display_alloc(const Value *v);
void value_json(Buf *out, const Value *v);
void value_json_escape(Buf *out, const char *s);
void format_number(Buf *out, double n);

typedef struct Runtime Runtime;

typedef struct {
    int ok;
    Runtime *runtime;
    char *output;
    char *error;
} JoltResult;

/* Execute a complete source string. Free the result with jolt_result_free. */
void jolt_run(const char *source, JoltResult *result);
void jolt_result_free(JoltResult *result);
char *jolt_wrap_error(const char *error);

/* Dispatch one event in an existing runtime (the session HTTP API uses this). */
int runtime_dispatch_event(Runtime *rt, const char *event, char **error);
char *runtime_state_json(const Runtime *rt);
const char *runtime_output(const Runtime *rt, size_t *len);
size_t runtime_signal_count(const Runtime *rt);
const char *runtime_signal_name(const Runtime *rt, size_t i);
const Value *runtime_signal_value(const Runtime *rt, size_t i);
size_t runtime_event_count(const Runtime *rt);
const char *runtime_event_name(const Runtime *rt, size_t i);
void runtime_free(Runtime *rt);

#endif
