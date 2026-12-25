#ifndef B3D_BLITZ_AST_H
#define B3D_BLITZ_AST_H

/*
 * BlitzBasic syntax tree.
 *
 * The tree is allocated from the parser's arena and is read-only afterwards.
 * Lists are singly linked through `next`. Names and literal text are copied
 * into the arena and NUL-terminated; they keep the source spelling (the
 * semantic pass matches case-insensitively).
 *
 * Type tags are stored as "" (none), "%", "#", "$" or a custom type name.
 * A tag is an assertion about a name, not part of the name.
 */

#include "core/types.h"

typedef struct {
    const char *file;
    int line;
    int column;
} blitz_pos;

typedef enum {
    BLITZ_OP_ADD = 0,
    BLITZ_OP_SUB,
    BLITZ_OP_MUL,
    BLITZ_OP_DIV,
    BLITZ_OP_MOD,
    BLITZ_OP_POW,
    BLITZ_OP_AND,
    BLITZ_OP_OR,
    BLITZ_OP_XOR,
    BLITZ_OP_SHL,
    BLITZ_OP_SHR,
    BLITZ_OP_SAR,
    BLITZ_OP_EQ,
    BLITZ_OP_NE,
    BLITZ_OP_LT,
    BLITZ_OP_GT,
    BLITZ_OP_LE,
    BLITZ_OP_GE,
    BLITZ_OP_NEG,
    BLITZ_OP_POS,
    BLITZ_OP_BITNOT,
    BLITZ_OP_NOT,
    BLITZ_OP_ABS,
    BLITZ_OP_SGN
} blitz_op;

typedef enum {
    BLITZ_CAST_INT = 0,
    BLITZ_CAST_FLOAT,
    BLITZ_CAST_STRING
} blitz_cast;

typedef enum {
    BLITZ_EXPR_INT = 0,
    BLITZ_EXPR_FLOAT,
    BLITZ_EXPR_STRING,
    BLITZ_EXPR_VAR,
    BLITZ_EXPR_FIELD,
    BLITZ_EXPR_VECTOR,
    BLITZ_EXPR_CALL,
    BLITZ_EXPR_UNARY,
    BLITZ_EXPR_BINARY,
    BLITZ_EXPR_NEW,
    BLITZ_EXPR_FIRST,
    BLITZ_EXPR_LAST,
    BLITZ_EXPR_NULL,
    BLITZ_EXPR_TRUE,
    BLITZ_EXPR_FALSE,
    BLITZ_EXPR_PI,
    BLITZ_EXPR_OBJECT_CAST,
    BLITZ_EXPR_HANDLE,
    BLITZ_EXPR_BEFORE,
    BLITZ_EXPR_AFTER,
    BLITZ_EXPR_CAST
} blitz_expr_kind;

typedef struct blitz_expr {
    blitz_expr_kind kind;
    blitz_pos pos;
    struct blitz_expr *next;

    /* VAR/CALL/FIELD/NEW/FIRST/LAST/OBJECT_CAST */
    const char *name;
    const char *tag;

    /* FLOAT/STRING literal text, or the original spelling of an integer. */
    const char *text;
    int text_length;

    /* Integer value or bit pattern. */
    u32_t int_value;

    /* Operator or cast target. */
    blitz_op op;
    blitz_cast cast;

    /*
     * Operand links:
     *   VAR: a = index list (NULL for a plain variable)
     *   FIELD: a = base
     *   VECTOR: a = base, b = index
     *   CALL: a = argument list
     *   UNARY/BEFORE/AFTER/HANDLE/OBJECT_CAST/CAST: a = operand
     *   BINARY: a, b
     */
    struct blitz_expr *a;
    struct blitz_expr *b;

    /*
     * Filled in by blitz_sem_check(): the resolved type (opaque to the parser)
     * and, for constant expressions, the folded value. The emitter reads these
     * fields; the parser leaves them zeroed.
     */
    void *sem_type;
    int sem_const;
    i32_t sem_int;
    f32_t sem_float;
    const char *sem_string;
} blitz_expr;

typedef enum {
    BLITZ_STMT_ASSIGN = 0,
    BLITZ_STMT_EXPR,
    BLITZ_STMT_IF,
    BLITZ_STMT_WHILE,
    BLITZ_STMT_FOR,
    BLITZ_STMT_FOR_EACH,
    BLITZ_STMT_REPEAT,
    BLITZ_STMT_SELECT,
    BLITZ_STMT_EXIT,
    BLITZ_STMT_GOTO,
    BLITZ_STMT_GOSUB,
    BLITZ_STMT_RETURN,
    BLITZ_STMT_DELETE,
    BLITZ_STMT_DELETE_EACH,
    BLITZ_STMT_INSERT,
    BLITZ_STMT_READ,
    BLITZ_STMT_RESTORE,
    BLITZ_STMT_DATA,
    BLITZ_STMT_DIM,
    BLITZ_STMT_LOCAL,
    BLITZ_STMT_LABEL
} blitz_stmt_kind;

#define BLITZ_FLAG_NONE 0
#define BLITZ_FLAG_FOREVER 1
#define BLITZ_FLAG_BEFORE 2

typedef struct blitz_case {
    blitz_pos pos;
    struct blitz_case *next;
    blitz_expr *values;
    struct blitz_stmt *body;
} blitz_case;

typedef struct blitz_stmt {
    blitz_stmt_kind kind;
    blitz_pos pos;
    struct blitz_stmt *next;

    /* GOTO/GOSUB/LABEL/DELETE_EACH/FOR_EACH/DIM/LOCAL */
    const char *name;
    const char *tag;

    /*
     * Operand links:
     *   ASSIGN: a = variable, b = value
     *   EXPR: a = expression
     *   IF: a = condition, body = then, else_body = else
     *   WHILE: a = condition, body
     *   FOR: a = variable, b = from, c = to, d = step, body
     *   FOR_EACH: a = variable, name = type, body
     *   REPEAT: body, a = until (NULL for Forever)
     *   SELECT: a = selector, cases, default_body
     *   RETURN: a = optional value
     *   DELETE: a = object
     *   INSERT: a = object, b = reference, flags = BEFORE/AFTER
     *   READ: a = variable list
     *   DATA: a = value list
     *   DIM: a = bound list
     *   LOCAL: a = initializer, b = vector bound list
     */
    blitz_expr *a;
    blitz_expr *b;
    blitz_expr *c;
    blitz_expr *d;
    struct blitz_stmt *body;
    struct blitz_stmt *else_body;
    blitz_case *cases;
    struct blitz_stmt *default_body;
    int flags;
} blitz_stmt;

typedef enum {
    BLITZ_DECL_PARAM = 0,
    BLITZ_DECL_FIELD,
    BLITZ_DECL_GLOBAL,
    BLITZ_DECL_CONST
} blitz_decl_kind;

typedef struct blitz_var_decl {
    blitz_decl_kind kind;
    blitz_pos pos;
    struct blitz_var_decl *next;
    const char *name;
    const char *tag;
    blitz_expr *init;
    blitz_expr *bounds; /* field vector or parameter/local vector bound */
    int is_vector;
} blitz_var_decl;

typedef struct blitz_func {
    blitz_pos pos;
    struct blitz_func *next;
    const char *name;
    const char *tag;
    blitz_var_decl *params;
    blitz_stmt *body;
} blitz_func;

typedef struct blitz_type {
    blitz_pos pos;
    struct blitz_type *next;
    const char *name;
    blitz_var_decl *fields;
} blitz_type;

typedef enum {
    BLITZ_ITEM_STMT = 0,
    BLITZ_ITEM_FUNCTION,
    BLITZ_ITEM_TYPE,
    BLITZ_ITEM_VAR
} blitz_item_kind;

typedef struct blitz_item {
    blitz_item_kind kind;
    blitz_pos pos;
    struct blitz_item *next;
    blitz_stmt *stmt;
    blitz_func *func;
    blitz_type *type;
    blitz_var_decl *var;
} blitz_item;

typedef struct blitz_program {
    blitz_item *items;
} blitz_program;

#endif /* B3D_BLITZ_AST_H */
