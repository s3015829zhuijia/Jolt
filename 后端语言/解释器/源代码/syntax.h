#ifndef JOLT_SYNTAX_H
#define JOLT_SYNTAX_H

#include <stddef.h>

typedef struct Expr Expr;
typedef struct Stmt Stmt;

typedef enum {
    EX_NIL,
    EX_BOOL,
    EX_NUM,
    EX_STR,
    EX_VAR,
    EX_LIST,
    EX_RECORD,
    EX_UNARY,
    EX_BINARY,
    EX_FIELD,
    EX_INDEX,
    EX_CALL,
    EX_IF
} ExprKind;

typedef struct {
    char *key;
    Expr *value;
} RecordField;

struct Expr {
    ExprKind kind;
    int line;
    union {
        int boolean;
        double number;
        char *string;
        char *name;
        struct {
            Expr **items;
            size_t len;
        } list;
        struct {
            RecordField *fields;
            size_t len;
        } record;
        struct {
            char *op;
            Expr *operand;
        } unary;
        struct {
            char *op;
            Expr *left;
            Expr *right;
        } binary;
        struct {
            Expr *object;
            char *name;
        } field;
        struct {
            Expr *object;
            Expr *index;
        } index;
        struct {
            char *name;
            Expr **args;
            size_t argc;
        } call;
        struct {
            Expr *cond;
            Expr *then_expr;
            Expr *else_expr;
        } ifexpr;
    } as;
};

typedef struct {
    Stmt **items;
    size_t len;
} StmtList;

typedef enum {
    ST_LET,
    ST_ASSIGN,
    ST_SAY,
    ST_EMIT,
    ST_DISPATCH,
    ST_IF,
    ST_REPEAT,
    ST_WHILE,
    ST_CALL,
    ST_RETURN,
    ST_STOP
} StmtKind;

struct Stmt {
    StmtKind kind;
    int line;
    union {
        struct {
            char *name;
            Expr *expr;
        } let;
        struct {
            char *name;
            Expr *expr;
        } assign;
        struct {
            Expr *expr;
        } say;
        struct {
            char *event;
        } event;
        struct {
            Expr *cond;
            StmtList then_body;
            StmtList else_body;
        } ifstmt;
        struct {
            Expr *count;
            StmtList body;
        } repeat;
        struct {
            Expr *cond;
            StmtList body;
        } whilestmt;
        struct {
            char *name;
            Expr **args;
            size_t argc;
        } call;
        struct {
            Expr *expr;
        } ret;
    } as;
};

typedef struct {
    char *name;
    Expr *expr;
    int line;
} SignalDecl;

typedef struct {
    char *name;
    char **params;
    size_t param_count;
    StmtList body;
    int line;
} FunctionDecl;

typedef struct {
    char *event;
    StmtList body;
    int line;
} HandlerDecl;

typedef struct {
    Expr *expr;
    StmtList body;
    int line;
} WatchDecl;

typedef struct {
    SignalDecl *signals;
    size_t signal_count;
    FunctionDecl *functions;
    size_t function_count;
    HandlerDecl *handlers;
    size_t handler_count;
    WatchDecl *watches;
    size_t watch_count;
    StmtList top;
} Program;

/* Parse and take ownership of the returned program. NULL means error. */
Program *jolt_parse(const char *source, char **error);
void program_free(Program *program);

#endif
