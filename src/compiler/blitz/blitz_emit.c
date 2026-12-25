/*
 * blitz_emit.c - deterministic SteelBasic to Pawn source emitter.
 *
 * String values are owned handles at every expression boundary. Variables,
 * parameters and literals are loaded with bb_str_load; store and API argument
 * passing consume the temporary. Function parameters are owned by the callee
 * and released on every return path.
 */

#include "blitz/blitz_emit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blitz/blitz_binding.h"
#include "blitz/blitz_builtin.h"
#include "blitz/blitz_sem.h"
#include "core/float_util.h"
#include "core/str.h"
#include "../../script/script_array.h"
#include "../../script/script_object.h"

#define EMIT_MAX_GLOBALS 2048
#define EMIT_MAX_LOCALS 2048
#define EMIT_MAX_FUNCS 512
#define EMIT_MAX_LITERALS 4096
#define EMIT_MAX_TYPES 64
#define EMIT_MAX_FIELDS 64
#define EMIT_MAX_ARRAYS 256
#define EMIT_MAX_DATA 8192
#define EMIT_MAX_LABELS 512
#define EMIT_MAX_ITERATORS 256
#define EMIT_MAX_SELECTS 256
#define EMIT_MAX_STRING 4096
#define EMIT_NAME 96
#define EMIT_ERROR 256
#define EMIT_LITERAL_NAME 40
#define EMIT_MAX_MAIN_FLAT 8192
#define EMIT_MAX_GOSUB_SITES 256
#define EMIT_MAX_GOSUB_STACK 256

typedef enum {
    EMIT_VOID = 0,
    EMIT_INT,
    EMIT_FLOAT,
    EMIT_STRING,
    EMIT_OBJECT,
    EMIT_NULL
} emit_kind;

typedef struct {
    char name[EMIT_NAME];
    emit_kind kind;
    char type_name[EMIT_NAME];
    int offset;
    int size;
} emit_field;

typedef struct {
    char name[EMIT_NAME];
    char pawn[EMIT_NAME];
    int id;
    blitz_type *ast;
    emit_field fields[EMIT_MAX_FIELDS];
    int field_count;
    int cells;
} emit_type;

typedef struct {
    char name[EMIT_NAME];
    char pawn[EMIT_NAME];
    emit_kind kind;
    char type_name[EMIT_NAME];
    int is_param;
    int is_vector;
    int vector_size;
} emit_var;

typedef struct {
    emit_var vars[EMIT_MAX_LOCALS];
    int count;
} emit_scope;

typedef struct {
    char name[EMIT_NAME];
    char pawn[EMIT_NAME];
    blitz_func *ast;
    emit_kind ret;
    char ret_type_name[EMIT_NAME];
} emit_func;

typedef struct {
    char name[EMIT_NAME];
    char pawn[EMIT_NAME];
    emit_kind kind;
    char type_name[EMIT_NAME];
    int dims;
} emit_array;

typedef struct {
    emit_kind kind;
    blitz_expr *value;
} emit_data_item;

typedef struct {
    char name[EMIT_NAME];
    int data_index;
    int segment;
    int used;
} emit_label;

typedef struct {
    blitz_stmt *stmt;
    char it[EMIT_NAME];
    char next[EMIT_NAME];
} emit_iterator;

typedef struct {
    blitz_stmt *stmt;
    int id;
    char label[EMIT_NAME];
} emit_gosub_site;

typedef struct {
    blitz_stmt *stmt;
    char temp[EMIT_NAME];
    emit_kind kind;
} emit_select_temp;

typedef struct {
    char text[EMIT_MAX_STRING];
    char pawn[EMIT_LITERAL_NAME];
} emit_literal;

typedef struct outbuf {
    char *data;
    int len;
    int capacity;
    int failed;
    struct blitz_emit *owner;
} outbuf;

struct blitz_emit {
    outbuf funcs;
    outbuf main_body;
    outbuf out;

    emit_var globals[EMIT_MAX_GLOBALS];
    int global_count;
    blitz_var_decl *global_decls[EMIT_MAX_GLOBALS];
    int global_decl_count;

    emit_func funcs_table[EMIT_MAX_FUNCS];
    int func_count;

    emit_type types[EMIT_MAX_TYPES];
    int type_count;

    emit_array arrays[EMIT_MAX_ARRAYS];
    int array_count;

    emit_data_item data[EMIT_MAX_DATA];
    int data_count;
    emit_label labels[EMIT_MAX_LABELS];
    int label_count;

    blitz_stmt *main_flat[EMIT_MAX_MAIN_FLAT];
    int main_flat_count;
    int main_has_gosub;
    int flow_state_machine;
    int current_segment_next;

    emit_iterator iterators[EMIT_MAX_ITERATORS];
    int iterator_count;

    emit_select_temp selects[EMIT_MAX_SELECTS];
    int select_count;

    emit_gosub_site gosub_sites[EMIT_MAX_GOSUB_SITES];
    int gosub_site_count;
    int inline_gosub;

    emit_literal literals[EMIT_MAX_LITERALS];
    int literal_count;

    emit_scope main_scope;
    emit_scope *scope;
    emit_func *current_func;
    emit_kind current_return;
    int current_cleanup;
    int current_has_return;
    int indent;

    blitz_program *program;
    const char *source;

    int failed;
    char error[EMIT_ERROR];
    blitz_pos error_pos;
};

static int emit_fail(blitz_emit *emit, blitz_pos pos, const char *message);
static int emit_stmt(blitz_emit *emit, blitz_stmt *stmt);
static int emit_stmt_list(blitz_emit *emit, blitz_stmt *stmt);
static emit_label *label_find(blitz_emit *emit, const char *name);
static emit_label *flow_label_find(blitz_emit *emit, const char *name);
static emit_gosub_site *gosub_site_find(blitz_emit *emit, blitz_stmt *stmt);
static emit_iterator *iterator_find(blitz_emit *emit, blitz_stmt *stmt);
static emit_select_temp *select_find(blitz_emit *emit, blitz_stmt *stmt);
static int register_iterator(blitz_emit *emit, blitz_stmt *stmt,
                             const char *type_name);
static int register_select(blitz_emit *emit, blitz_stmt *stmt);

static void out_init(outbuf *buf, blitz_emit *owner)
{
    buf->data = 0;
    buf->len = 0;
    buf->capacity = 0;
    buf->failed = 0;
    buf->owner = owner;
}

static void out_free(outbuf *buf)
{
    if (buf->data != 0) {
        free(buf->data);
    }
    out_init(buf, 0);
}

static void out_drop_alias(blitz_emit *emit)
{
    if (emit->out.data != 0 &&
        (emit->out.data == emit->funcs.data ||
         emit->out.data == emit->main_body.data)) {
        out_init(&emit->out, emit);
    }
}

static int out_reserve(outbuf *buf, int extra)
{
    int needed;
    int capacity;
    char *data;

    if (buf->failed) {
        return 0;
    }
    needed = buf->len + extra + 1;
    if (needed <= buf->capacity) {
        return 1;
    }
    capacity = buf->capacity > 0 ? buf->capacity : 1024;
    while (capacity < needed) {
        capacity *= 2;
    }
    data = (char *)realloc(buf->data, (size_t)capacity);
    if (data == 0) {
        buf->failed = 1;
        if (buf->owner != 0) {
            (void)emit_fail(buf->owner, buf->owner->error_pos,
                            "out of emitter memory");
        }
        return 0;
    }
    buf->data = data;
    buf->capacity = capacity;
    return 1;
}

static int out_puts(outbuf *buf, const char *text)
{
    int length;

    if (text == 0 || text[0] == '\0') {
        return 1;
    }
    length = str_len(text);
    if (!out_reserve(buf, length)) {
        return 0;
    }
    memcpy(buf->data + buf->len, text, (size_t)length);
    buf->len += length;
    buf->data[buf->len] = '\0';
    return 1;
}

static int out_putc(outbuf *buf, char c)
{
    if (!out_reserve(buf, 1)) {
        return 0;
    }
    buf->data[buf->len++] = c;
    buf->data[buf->len] = '\0';
    return 1;
}

static int out_put_int(outbuf *buf, int value)
{
    char text[24];

    str_from_int(text, (int)sizeof(text), (i32_t)value);
    return out_puts(buf, text);
}

static int out_indent(blitz_emit *emit)
{
    int i;

    for (i = 0; i < emit->indent; i++) {
        if (!out_puts(&emit->out, "    ")) {
            return 0;
        }
    }
    return 1;
}

static int emit_fail(blitz_emit *emit, blitz_pos pos, const char *message)
{
    if (!emit->failed) {
        emit->failed = 1;
        emit->error_pos = pos;
        str_copy(emit->error, (int)sizeof(emit->error),
                 message != 0 ? message : "emitter error");
    }
    return 0;
}

static void lower_name(const char *prefix, const char *name, char *out,
                       int capacity)
{
    int i = 0;
    int j;
    int prefix_length = str_len(prefix);

    for (j = 0; j < prefix_length && i < capacity - 1; j++) {
        out[i++] = prefix[j];
    }
    if (name != 0) {
        for (j = 0; name[j] != '\0' && i < capacity - 1; j++) {
            int c = (unsigned char)name[j];

            if (c >= 'A' && c <= 'Z') {
                c = c - 'A' + 'a';
            }
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') {
                out[i++] = (char)c;
            } else {
                out[i++] = '_';
            }
        }
    }
    if (i == prefix_length && i < capacity - 1) {
        out[i++] = 'x';
    }
    out[i] = '\0';
}

static emit_type *type_find(blitz_emit *emit, const char *name)
{
    int i;

    if (name == 0) {
        return 0;
    }
    for (i = 0; i < emit->type_count; i++) {
        if (blitz_name_eq(emit->types[i].name, name)) {
            return &emit->types[i];
        }
    }
    return 0;
}

static emit_type *expr_type_find(blitz_emit *emit, const blitz_expr *expr)
{
    return type_find(emit, blitz_sem_expr_type_name(expr));
}

static emit_field *field_find(emit_type *type, const char *name)
{
    int i;

    if (type == 0) {
        return 0;
    }
    for (i = 0; i < type->field_count; i++) {
        if (blitz_name_eq(type->fields[i].name, name)) {
            return &type->fields[i];
        }
    }
    return 0;
}

static emit_array *array_find(blitz_emit *emit, const char *name)
{
    int i;

    for (i = 0; i < emit->array_count; i++) {
        if (blitz_name_eq(emit->arrays[i].name, name)) {
            return &emit->arrays[i];
        }
    }
    return 0;
}

static emit_kind expr_kind(const blitz_expr *expr);

static emit_kind kind_from_tag(const char *tag)
{
    if (tag == 0 || tag[0] == '\0' || (tag[0] == '%' && tag[1] == '\0')) {
        return EMIT_INT;
    }
    if (tag[0] == '#' && tag[1] == '\0') {
        return EMIT_FLOAT;
    }
    if (tag[0] == '$' && tag[1] == '\0') {
        return EMIT_STRING;
    }
    if (blitz_api_is_opaque_type(tag) || blitz_api_is_raw_type(tag)) {
        return EMIT_INT;
    }
    return EMIT_OBJECT;
}

static emit_kind resolve_tag(blitz_emit *emit, const char *tag,
                             char *type_name, int capacity)
{
    emit_kind kind = kind_from_tag(tag);

    type_name[0] = '\0';
    if (kind == EMIT_OBJECT && tag != 0) {
        emit_type *type = type_find(emit, tag);

        if (type == 0) {
            return (emit_kind)-1;
        }
        str_copy(type_name, capacity, type->name);
    }
    return kind;
}

static emit_kind kind_from_expr(blitz_emit *emit, const blitz_expr *expr,
                                char *type_name, int capacity)
{
    emit_kind kind = expr_kind(expr);

    type_name[0] = '\0';
    if (kind == EMIT_OBJECT && expr != 0) {
        emit_type *type = expr_type_find(emit, expr);

        if (type == 0) {
            return (emit_kind)-1;
        }
        str_copy(type_name, capacity, type->name);
    }
    return kind;
}

static emit_kind expr_kind(const blitz_expr *expr)
{
    const char *name;

    if (expr == 0) {
        return EMIT_OBJECT;
    }
    if (expr->sem_type == 0) {
        return EMIT_OBJECT;
    }
    name = blitz_sem_expr_type_name(expr);
    if (str_eq(name, "Int")) {
        return EMIT_INT;
    }
    if (str_eq(name, "Float")) {
        return EMIT_FLOAT;
    }
    if (str_eq(name, "String")) {
        return EMIT_STRING;
    }
    if (str_eq(name, "Void")) {
        return EMIT_VOID;
    }
    if (str_eq(name, "Null")) {
        return EMIT_NULL;
    }
    if (blitz_api_is_opaque_type(name) || blitz_api_is_raw_type(name)) {
        return EMIT_INT;
    }
    return EMIT_OBJECT;
}

static emit_var *scope_find(emit_scope *scope, const char *name)
{
    int i;

    if (scope == 0) {
        return 0;
    }
    for (i = 0; i < scope->count; i++) {
        if (blitz_name_eq(scope->vars[i].name, name)) {
            return &scope->vars[i];
        }
    }
    return 0;
}

static emit_var *global_find(blitz_emit *emit, const char *name)
{
    int i;

    for (i = 0; i < emit->global_count; i++) {
        if (blitz_name_eq(emit->globals[i].name, name)) {
            return &emit->globals[i];
        }
    }
    return 0;
}

static emit_var *var_find(blitz_emit *emit, const char *name)
{
    emit_var *var = scope_find(emit->scope, name);

    if (var == 0) {
        var = global_find(emit, name);
    }
    return var;
}

static int scope_add(blitz_emit *emit, emit_scope *scope, const char *name,
                     emit_kind kind, const char *type_name, int is_param,
                     blitz_pos pos)
{
    emit_var *var;

    if (scope_find(scope, name) != 0) {
        return emit_fail(emit, pos, "duplicate local variable");
    }
    if (scope->count >= EMIT_MAX_LOCALS) {
        return emit_fail(emit, pos, "too many local variables");
    }
    var = &scope->vars[scope->count++];
    memset(var, 0, sizeof(*var));
    str_copy(var->name, (int)sizeof(var->name), name);
    lower_name("bl_", name, var->pawn, (int)sizeof(var->pawn));
    var->kind = kind;
    if (type_name != 0) {
        str_copy(var->type_name, (int)sizeof(var->type_name), type_name);
    }
    var->is_param = is_param;
    return 1;
}

static int global_add(blitz_emit *emit, blitz_var_decl *decl)
{
    emit_var *var;
    char type_name[EMIT_NAME];
    emit_kind kind = resolve_tag(emit, decl->tag, type_name,
                                 (int)sizeof(type_name));

    if (kind == (emit_kind)-1) {
        return emit_fail(emit, decl->pos, "unknown custom type");
    }
    if (global_find(emit, decl->name) != 0) {
        return emit_fail(emit, decl->pos, "duplicate global variable");
    }
    if (emit->global_count >= EMIT_MAX_GLOBALS) {
        return emit_fail(emit, decl->pos, "too many global variables");
    }
    var = &emit->globals[emit->global_count++];
    memset(var, 0, sizeof(*var));
    str_copy(var->name, (int)sizeof(var->name), decl->name);
    lower_name("bg_", decl->name, var->pawn, (int)sizeof(var->pawn));
    var->kind = kind;
    str_copy(var->type_name, (int)sizeof(var->type_name), type_name);
    return 1;
}

static emit_func *func_find(blitz_emit *emit, const char *name)
{
    int i;

    for (i = 0; i < emit->func_count; i++) {
        if (blitz_name_eq(emit->funcs_table[i].name, name)) {
            return &emit->funcs_table[i];
        }
    }
    return 0;
}

static int literal_slot(blitz_emit *emit, const char *text, blitz_pos pos)
{
    int i;

    if (text == 0 || text[0] == '\0') {
        return -1;
    }
    if (str_len(text) >= EMIT_MAX_STRING) {
        (void)emit_fail(emit, pos, "string literal exceeds 511 bytes");
        return -1;
    }
    for (i = 0; i < emit->literal_count; i++) {
        if (str_eq(emit->literals[i].text, text)) {
            return i;
        }
    }
    if (emit->literal_count >= EMIT_MAX_LITERALS) {
        (void)emit_fail(emit, pos, "too many string literals");
        return -1;
    }
    i = emit->literal_count++;
    str_copy(emit->literals[i].text, (int)sizeof(emit->literals[i].text), text);
    str_copy(emit->literals[i].pawn, (int)sizeof(emit->literals[i].pawn),
             "bs_lit");
    {
        char number[16];

        str_from_int(number, (int)sizeof(number), (i32_t)i);
        str_append(emit->literals[i].pawn,
                   (int)sizeof(emit->literals[i].pawn), number);
    }
    return i;
}

static int emit_literal_ref(blitz_emit *emit, const char *text, blitz_pos pos)
{
    int index = literal_slot(emit, text, pos);

    if (index < 0) {
        if (text == 0 || text[0] == '\0') {
            return out_puts(&emit->out, "0");
        }
        return 0;
    }
    if (!out_puts(&emit->out, "bb_str_load(")) {
        return 0;
    }
    if (!out_puts(&emit->out, emit->literals[index].pawn)) {
        return 0;
    }
    return out_puts(&emit->out, ")");
}

static void pawn_string(outbuf *buf, const char *text)
{
    const char *p;

    out_putc(buf, '"');
    for (p = text != 0 ? text : ""; *p != '\0'; p++) {
        unsigned char c = (unsigned char)*p;

        if (c == '"' || c == '\\') {
            out_putc(buf, '\\');
            out_putc(buf, (char)c);
        } else if (c == '\n') {
            out_puts(buf, "\\n");
        } else if (c == '\r') {
            out_puts(buf, "\\r");
        } else if (c == '\t') {
            out_puts(buf, "\\t");
        } else if (c < 32 || c == 127) {
            static const char hex[] = "0123456789abcdef";

            out_puts(buf, "\\x");
            out_putc(buf, hex[(c >> 4) & 15]);
            out_putc(buf, hex[c & 15]);
        } else {
            out_putc(buf, (char)c);
        }
    }
    out_putc(buf, '"');
}

static int emit_expr(blitz_emit *emit, blitz_expr *expr);
static int emit_value_as(blitz_emit *emit, blitz_expr *expr, emit_kind target);
static int emit_object_value(blitz_emit *emit, blitz_expr *expr);
static int value_kind_code(emit_kind kind);

static int emit_float_literal(blitz_emit *emit, f32_t value)
{
    char buffer[64];
    char formatted[80];
    int negative = 0;
    int in_index;
    int out_index = 0;
    int dot = 0;
    int exponent = -1;

    if (value == 0.0f) {
        return out_puts(&emit->out, "(0.0)");
    }
    if (!(value == value) || value > 3.4028234e38f || value < -3.4028234e38f) {
        out_puts(&emit->out, "Float: (");
        out_put_int(&emit->out, (int)float_bits(value));
        return out_putc(&emit->out, ')');
    }
    if (value < 0.0f) {
        negative = 1;
        value = -value;
    }
    sprintf(buffer, "%.9g", (double)value);
    for (in_index = 0; buffer[in_index] != '\0' && out_index < 70; in_index++) {
        char c = buffer[in_index];
        if (c == 'e' || c == 'E') {
            exponent = in_index;
            break;
        }
        if (c == '.') {
            dot = 1;
        }
        formatted[out_index++] = c;
    }
    if (!dot) {
        formatted[out_index++] = '.';
        formatted[out_index++] = '0';
    }
    if (exponent >= 0) {
        formatted[out_index++] = 'e';
        in_index = exponent + 1;
        if (buffer[in_index] == '+') {
            in_index++;
        }
        while (buffer[in_index] != '\0' && out_index < 70) {
            formatted[out_index++] = buffer[in_index++];
        }
    }
    formatted[out_index] = '\0';
    if (negative) {
        out_puts(&emit->out, "(-");
    } else {
        out_putc(&emit->out, '(');
    }
    out_puts(&emit->out, formatted);
    out_putc(&emit->out, ')');
    return !emit->out.failed;
}

static int emit_const(blitz_emit *emit, blitz_expr *expr, emit_kind kind)
{
    if (kind == EMIT_INT) {
        out_putc(&emit->out, '(');
        out_put_int(&emit->out, expr->sem_int);
        return out_putc(&emit->out, ')');
    }
    if (kind == EMIT_FLOAT) {
        return emit_float_literal(emit, expr->sem_float);
    }
    if (kind == EMIT_STRING) {
        return emit_literal_ref(emit,
                                expr->sem_string != 0 ? expr->sem_string : "",
                                expr->pos);
    }
    return emit_fail(emit, expr->pos, "unsupported constant type");
}

static int emit_float_expr(blitz_emit *emit, blitz_expr *expr)
{
    emit_kind kind = expr_kind(expr);

    if (kind == EMIT_FLOAT) {
        return emit_expr(emit, expr);
    }
    if (kind == EMIT_INT) {
        if (expr->sem_const) {
            return emit_float_literal(emit, (f32_t)expr->sem_int);
        }
        out_puts(&emit->out, "float(");
        if (!emit_expr(emit, expr)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "expected a numeric value");
}

static int emit_int_expr(blitz_emit *emit, blitz_expr *expr)
{
    emit_kind kind = expr_kind(expr);

    if (kind == EMIT_INT) {
        return emit_expr(emit, expr);
    }
    if (kind == EMIT_NULL) {
        return out_puts(&emit->out, "(0)");
    }
    if (kind == EMIT_FLOAT) {
        out_puts(&emit->out, "bb_float_to_int(");
        if (!emit_float_expr(emit, expr)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (kind == EMIT_STRING) {
        out_puts(&emit->out, "bb_str_to_int(");
        if (!emit_expr(emit, expr)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "expected an integer value");
}

static int emit_condition(blitz_emit *emit, blitz_expr *expr)
{
    emit_kind kind = expr_kind(expr);

    if (kind == EMIT_FLOAT) {
        if (!out_puts(&emit->out, "(floatcmp(") ||
            !emit_float_expr(emit, expr) ||
            !out_puts(&emit->out, ", 0.0) != 0)")) {
            return 0;
        }
        return 1;
    }
    if (kind == EMIT_STRING) {
        out_putc(&emit->out, '(');
        if (!emit_expr(emit, expr)) {
            return 0;
        }
        return out_puts(&emit->out, " != 0)");
    }
    if (kind == EMIT_NULL) {
        return out_puts(&emit->out, "0");
    }
    out_putc(&emit->out, '(');
    if (!emit_int_expr(emit, expr)) {
        return 0;
    }
    return out_puts(&emit->out, " != 0)");
}

static int emit_binary(blitz_emit *emit, blitz_expr *expr)
{
    emit_kind result = expr_kind(expr);
    emit_kind left = expr_kind(expr->a);
    emit_kind right = expr_kind(expr->b);
    int comparison = expr->op == BLITZ_OP_EQ || expr->op == BLITZ_OP_NE ||
                     expr->op == BLITZ_OP_LT || expr->op == BLITZ_OP_GT ||
                     expr->op == BLITZ_OP_LE || expr->op == BLITZ_OP_GE;

    if (result == EMIT_STRING) {
        if (expr->op != BLITZ_OP_ADD) {
            return emit_fail(emit, expr->pos, "unsupported string operator");
        }
        out_puts(&emit->out, "bb_str_concat(");
        if (!emit_value_as(emit, expr->a, EMIT_STRING) ||
            !out_puts(&emit->out, ", ") ||
            !emit_value_as(emit, expr->b, EMIT_STRING)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }

    if (comparison) {
        const char *op = "==";

        if (left == EMIT_OBJECT || right == EMIT_OBJECT) {
            if (expr->op != BLITZ_OP_EQ && expr->op != BLITZ_OP_NE) {
                return emit_fail(emit, expr->pos,
                                 "objects compare only with = and <>");
            }
            out_puts(&emit->out, "(bb_obj_equal(");
            if (!emit_object_value(emit, expr->a) ||
                !out_puts(&emit->out, ", ") ||
                !emit_object_value(emit, expr->b) ||
                !out_puts(&emit->out, ") ")) {
                return 0;
            }
            return out_puts(&emit->out,
                            expr->op == BLITZ_OP_EQ ? "!= 0)" : "== 0)");
        }
        if (left == EMIT_STRING || right == EMIT_STRING) {
            if (left != EMIT_STRING || right != EMIT_STRING) {
                return emit_fail(emit, expr->pos,
                                 "cannot compare a string and a number");
            }
            out_puts(&emit->out, "(bb_str_compare(");
            if (!emit_value_as(emit, expr->a, EMIT_STRING) ||
                !out_puts(&emit->out, ", ") ||
                !emit_value_as(emit, expr->b, EMIT_STRING) ||
                !out_puts(&emit->out, ") ")) {
                return 0;
            }
            switch (expr->op) {
            case BLITZ_OP_EQ:
                op = "==";
                break;
            case BLITZ_OP_NE:
                op = "!=";
                break;
            case BLITZ_OP_LT:
                op = "<";
                break;
            case BLITZ_OP_GT:
                op = ">";
                break;
            case BLITZ_OP_LE:
                op = "<=";
                break;
            case BLITZ_OP_GE:
                op = ">=";
                break;
            default:
                break;
            }
            out_puts(&emit->out, op);
            return out_puts(&emit->out, " 0)");
        }
        if (left == EMIT_FLOAT || right == EMIT_FLOAT) {
            if (!out_puts(&emit->out, "(floatcmp(") ||
                !emit_float_expr(emit, expr->a) ||
                !out_puts(&emit->out, ", ") ||
                !emit_float_expr(emit, expr->b) ||
                !out_puts(&emit->out, ") ")) {
                return 0;
            }
            switch (expr->op) {
            case BLITZ_OP_EQ:
                return out_puts(&emit->out, "== 0)");
            case BLITZ_OP_NE:
                return out_puts(&emit->out, "!= 0)");
            case BLITZ_OP_LT:
                return out_puts(&emit->out, "< 0)");
            case BLITZ_OP_GT:
                return out_puts(&emit->out, "> 0)");
            case BLITZ_OP_LE:
                return out_puts(&emit->out, "<= 0)");
            case BLITZ_OP_GE:
                return out_puts(&emit->out, ">= 0)");
            default:
                return 0;
            }
        }
        out_putc(&emit->out, '(');
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        switch (expr->op) {
        case BLITZ_OP_EQ:
            op = "==";
            break;
        case BLITZ_OP_NE:
            op = "!=";
            break;
        case BLITZ_OP_LT:
            op = "<";
            break;
        case BLITZ_OP_GT:
            op = ">";
            break;
        case BLITZ_OP_LE:
            op = "<=";
            break;
        case BLITZ_OP_GE:
            op = ">=";
            break;
        default:
            break;
        }
        out_putc(&emit->out, ' ');
        out_puts(&emit->out, op);
        out_putc(&emit->out, ' ');
        if (!emit_int_expr(emit, expr->b)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }

    if (result == EMIT_FLOAT) {
        const char *fn = 0;

        if (expr->op == BLITZ_OP_ADD) {
            fn = "floatadd";
        } else if (expr->op == BLITZ_OP_SUB) {
            fn = "floatsub";
        } else if (expr->op == BLITZ_OP_MUL) {
            fn = "floatmul";
        } else if (expr->op == BLITZ_OP_DIV) {
            fn = "floatdiv";
        } else if (expr->op == BLITZ_OP_MOD) {
            fn = "bb_float_mod";
        } else if (expr->op == BLITZ_OP_POW) {
            fn = "floatpower";
        } else {
            return emit_fail(emit, expr->pos, "unsupported float operator");
        }
        out_puts(&emit->out, fn);
        out_putc(&emit->out, '(');
        if (!emit_float_expr(emit, expr->a) ||
            !out_puts(&emit->out, ", ") ||
            !emit_float_expr(emit, expr->b)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }

    {
        const char *op = 0;

        switch (expr->op) {
        case BLITZ_OP_ADD:
            op = "+";
            break;
        case BLITZ_OP_SUB:
            op = "-";
            break;
        case BLITZ_OP_MUL:
            op = "*";
            break;
        case BLITZ_OP_DIV:
            op = "/";
            break;
        case BLITZ_OP_MOD:
            op = "%";
            break;
        case BLITZ_OP_AND:
            op = "&";
            break;
        case BLITZ_OP_OR:
            op = "|";
            break;
        case BLITZ_OP_XOR:
            op = "^";
            break;
        case BLITZ_OP_SHL:
            op = "<<";
            break;
        case BLITZ_OP_SHR:
            op = ">>>";
            break;
        case BLITZ_OP_SAR:
            op = ">>";
            break;
        default:
            break;
        }
        if (op == 0) {
            return emit_fail(emit, expr->pos,
                             "integer power lowering is not implemented until 8.5.5");
        }
        out_putc(&emit->out, '(');
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        out_putc(&emit->out, ' ');
        out_puts(&emit->out, op);
        out_putc(&emit->out, ' ');
        if (!emit_int_expr(emit, expr->b)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
}

static int emit_unary(blitz_emit *emit, blitz_expr *expr)
{
    switch (expr->op) {
    case BLITZ_OP_POS:
        return emit_expr(emit, expr->a);
    case BLITZ_OP_NEG:
        if (expr_kind(expr->a) == EMIT_FLOAT) {
            out_puts(&emit->out, "floatsub(0.0, ");
            if (!emit_float_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        out_puts(&emit->out, "-(");
        if (!emit_expr(emit, expr->a)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    case BLITZ_OP_NOT:
        out_putc(&emit->out, '(');
        if (!emit_condition(emit, expr->a)) {
            return 0;
        }
        return out_puts(&emit->out, " == 0)");
    case BLITZ_OP_BITNOT:
        out_puts(&emit->out, "(~");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    case BLITZ_OP_ABS:
        if (expr_kind(expr) == EMIT_FLOAT) {
            out_puts(&emit->out, "floatabs(");
            if (!emit_float_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        out_puts(&emit->out, "((");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        out_puts(&emit->out, ") < 0 ? -(");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        out_puts(&emit->out, ") : (");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        return out_puts(&emit->out, "))");
    case BLITZ_OP_SGN:
        if (expr_kind(expr) == EMIT_FLOAT) {
            out_puts(&emit->out, "bb_float_sgn(");
            if (!emit_float_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        out_puts(&emit->out, "(((");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        out_puts(&emit->out, ") > 0) - ((");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        return out_puts(&emit->out, ") < 0))");
    default:
        return emit_fail(emit, expr->pos, "unsupported unary operator");
    }
}

static int emit_cast(blitz_emit *emit, blitz_expr *expr)
{
    emit_kind source = expr_kind(expr->a);

    if (expr->cast == BLITZ_CAST_INT) {
        if (source == EMIT_FLOAT) {
            out_puts(&emit->out, "bb_float_to_int(");
            if (!emit_float_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        if (source == EMIT_STRING) {
            out_puts(&emit->out, "bb_str_to_int(");
            if (!emit_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        return emit_int_expr(emit, expr->a);
    }
    if (expr->cast == BLITZ_CAST_FLOAT) {
        if (source == EMIT_STRING) {
            out_puts(&emit->out, "bb_str_to_float(");
            if (!emit_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        return emit_float_expr(emit, expr->a);
    }
    if (source == EMIT_STRING) {
        return emit_expr(emit, expr->a);
    }
    if (source == EMIT_INT) {
        out_puts(&emit->out, "bb_str_from_int(");
        if (!emit_int_expr(emit, expr->a)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (source == EMIT_FLOAT) {
        out_puts(&emit->out, "bb_str_from_float(");
        if (!emit_float_expr(emit, expr->a)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "unsupported string conversion");
}

static int emit_call_args(blitz_emit *emit, blitz_expr *arg,
                          int count, const blitz_api_type *types,
                          const char *const defaults[], blitz_pos pos)
{
    int i;

    for (i = 0; i < count; i++) {
        emit_kind target;
        blitz_expr *value = arg;

        if (i != 0) {
            out_puts(&emit->out, ", ");
        }
        if (types[i] == BLITZ_API_STRING) {
            target = EMIT_STRING;
        } else if (types[i] == BLITZ_API_FLOAT) {
            target = EMIT_FLOAT;
        } else {
            target = EMIT_INT;
        }
        if (value != 0) {
            if (!emit_value_as(emit, value, target)) {
                return 0;
            }
            arg = arg->next;
        } else {
            const char *text = defaults != 0 ? defaults[i] : 0;

            if (text == 0 || text[0] == '\0') {
                return emit_fail(emit, pos, "missing argument default");
            }
            if (target == EMIT_STRING) {
                char inner[EMIT_MAX_STRING];
                int length = str_len(text);
                int start = text[0] == '"' ? 1 : 0;
                int end = length - (length > 0 && text[length - 1] == '"' ? 1 : 0);

                if (start > end || end - start >= EMIT_MAX_STRING) {
                    return emit_fail(emit, pos, "invalid string default");
                }
                if (end > start) {
                    memcpy(inner, text + start, (size_t)(end - start));
                }
                inner[end > start ? end - start : 0] = '\0';
                if (!emit_literal_ref(emit, inner, pos)) {
                    return 0;
                }
            } else if (target == EMIT_FLOAT) {
                f32_t number;

                if (!blitz_sem_parse_float(text, &number)) {
                    return emit_fail(emit, pos, "invalid float default");
                }
                if (!emit_float_literal(emit, number)) {
                    return 0;
                }
            } else {
                i32_t number = (i32_t)atoi(text);

                out_putc(&emit->out, '(');
                out_put_int(&emit->out, number);
                out_putc(&emit->out, ')');
            }
        }
    }
    return 1;
}

static int emit_builtin(blitz_emit *emit, blitz_expr *expr,
                        const blitz_lang_func *lang)
{
    blitz_expr *args[4];
    int count = 0;
    blitz_expr *arg = expr->a;
    int i;

    while (arg != 0 && count < 4) {
        args[count++] = arg;
        arg = arg->next;
    }
    if (arg != 0) {
        return emit_fail(emit, expr->pos, "too many built-in arguments");
    }
    for (i = count; i < lang->param_count && i < 4; i++) {
        args[i] = 0;
    }

    if (blitz_name_eq(lang->name, "Len")) {
        out_puts(&emit->out, "bb_str_len(");
        if (args[0] == 0 || !emit_expr(emit, args[0])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Asc")) {
        out_puts(&emit->out, "bb_str_asc(");
        if (args[0] == 0 || !emit_expr(emit, args[0])) {
            return 0;
        }
        return out_puts(&emit->out, ", 1)");
    }
    if (blitz_name_eq(lang->name, "Chr")) {
        out_puts(&emit->out, "bb_str_chr(");
        if (args[0] == 0 || !emit_int_expr(emit, args[0])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Left") || blitz_name_eq(lang->name, "Right")) {
        out_puts(&emit->out,
                 blitz_name_eq(lang->name, "Left") ? "bb_str_left(" : "bb_str_right(");
        if (args[0] == 0 || !emit_expr(emit, args[0]) ||
            !out_puts(&emit->out, ", ") || args[1] == 0 ||
            !emit_int_expr(emit, args[1])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Mid")) {
        out_puts(&emit->out, "bb_str_mid(");
        if (args[0] == 0 || !emit_expr(emit, args[0]) ||
            !out_puts(&emit->out, ", ") || args[1] == 0 ||
            !emit_int_expr(emit, args[1]) || !out_puts(&emit->out, ", ")) {
            return 0;
        }
        if (args[2] != 0) {
            if (!emit_int_expr(emit, args[2])) {
                return 0;
            }
        } else if (!out_puts(&emit->out, "-1")) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Upper") ||
        blitz_name_eq(lang->name, "Lower") ||
        blitz_name_eq(lang->name, "Trim")) {
        out_puts(&emit->out,
                 blitz_name_eq(lang->name, "Upper")
                     ? "bb_str_upper("
                     : (blitz_name_eq(lang->name, "Lower") ? "bb_str_lower("
                                                            : "bb_str_trim("));
        if (args[0] == 0 || !emit_expr(emit, args[0])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Replace")) {
        out_puts(&emit->out, "bb_str_replace(");
        if (args[0] == 0 || !emit_expr(emit, args[0]) ||
            !out_puts(&emit->out, ", ") || args[1] == 0 ||
            !emit_expr(emit, args[1]) || !out_puts(&emit->out, ", ") ||
            args[2] == 0 || !emit_expr(emit, args[2])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "LSet") || blitz_name_eq(lang->name, "RSet")) {
        out_puts(&emit->out,
                 blitz_name_eq(lang->name, "LSet") ? "bb_str_lset("
                                                    : "bb_str_rset(");
        if (args[0] == 0 || !emit_expr(emit, args[0]) ||
            !out_puts(&emit->out, ", ") || args[1] == 0 ||
            !emit_int_expr(emit, args[1])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "String")) {
        out_puts(&emit->out, "bb_str_repeat(");
        if (args[0] == 0 || !emit_expr(emit, args[0]) ||
            !out_puts(&emit->out, ", ") || args[1] == 0 ||
            !emit_int_expr(emit, args[1])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Bin") || blitz_name_eq(lang->name, "Hex")) {
        out_puts(&emit->out,
                 blitz_name_eq(lang->name, "Bin") ? "bb_str_bin("
                                                   : "bb_str_hex(");
        if (args[0] == 0 || !emit_int_expr(emit, args[0])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Instr")) {
        out_puts(&emit->out, "bb_str_instr(");
        if (args[0] == 0 || !emit_expr(emit, args[0]) ||
            !out_puts(&emit->out, ", ") || args[1] == 0 ||
            !emit_expr(emit, args[1]) || !out_puts(&emit->out, ", ")) {
            return 0;
        }
        if (args[2] != 0) {
            if (!emit_int_expr(emit, args[2])) {
                return 0;
            }
        } else if (!out_puts(&emit->out, "1")) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Abs")) {
        blitz_expr synthetic;

        memset(&synthetic, 0, sizeof(synthetic));
        synthetic.kind = BLITZ_EXPR_UNARY;
        synthetic.pos = expr->pos;
        synthetic.op = BLITZ_OP_ABS;
        synthetic.a = args[0];
        synthetic.sem_type = expr->sem_type;
        return emit_unary(emit, &synthetic);
    }
    if (blitz_name_eq(lang->name, "Sgn")) {
        blitz_expr synthetic;

        memset(&synthetic, 0, sizeof(synthetic));
        synthetic.kind = BLITZ_EXPR_UNARY;
        synthetic.pos = expr->pos;
        synthetic.op = BLITZ_OP_SGN;
        synthetic.a = args[0];
        synthetic.sem_type = expr->sem_type;
        return emit_unary(emit, &synthetic);
    }
    if (blitz_name_eq(lang->name, "Exp") ||
        blitz_name_eq(lang->name, "Log") ||
        blitz_name_eq(lang->name, "Log10")) {
        out_puts(&emit->out,
                 blitz_name_eq(lang->name, "Exp")
                     ? "bb_math_exp("
                     : (blitz_name_eq(lang->name, "Log") ? "bb_math_log("
                                                          : "bb_math_log10("));
        if (args[0] == 0 || !emit_float_expr(emit, args[0])) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }
    if (blitz_name_eq(lang->name, "Int") ||
        blitz_name_eq(lang->name, "Float") ||
        blitz_name_eq(lang->name, "Str")) {
        blitz_expr synthetic;

        memset(&synthetic, 0, sizeof(synthetic));
        synthetic.kind = BLITZ_EXPR_CAST;
        synthetic.pos = expr->pos;
        synthetic.cast = blitz_name_eq(lang->name, "Int")
                             ? BLITZ_CAST_INT
                             : (blitz_name_eq(lang->name, "Float")
                                    ? BLITZ_CAST_FLOAT
                                    : BLITZ_CAST_STRING);
        synthetic.a = args[0];
        synthetic.sem_type = expr->sem_type;
        return emit_cast(emit, &synthetic);
    }
    return emit_fail(emit, expr->pos, "unsupported language built-in");
}

static int emit_call(blitz_emit *emit, blitz_expr *expr)
{
    const blitz_api_func *api = blitz_api_find(expr->name);
    const blitz_lang_func *lang;
    emit_func *func;
    blitz_expr *arg = expr->a;

    if (api != 0) {
        out_puts(&emit->out, api->native);
        out_putc(&emit->out, '(');
        if (!emit_call_args(emit, arg, api->param_count, api->params,
                            api->defaults, expr->pos)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    }

    lang = blitz_lang_find(expr->name);
    if (lang != 0) {
        if (lang->kind != BLITZ_LANG_FUNCTION) {
            return emit_fail(emit, expr->pos, "language keyword is not callable");
        }
        return emit_builtin(emit, expr, lang);
    }

    func = func_find(emit, expr->name);
    if (func == 0) {
        return emit_fail(emit, expr->pos, "unknown function");
    }
    out_puts(&emit->out, func->pawn);
    out_putc(&emit->out, '(');
    {
        blitz_var_decl *param = func->ast->params;
        int index = 0;

        while (param != 0) {
            if (index != 0) {
                out_puts(&emit->out, ", ");
            }
            if (arg != 0) {
                if (!emit_value_as(emit, arg, kind_from_tag(param->tag))) {
                    return 0;
                }
                arg = arg->next;
            } else if (param->init != 0) {
                if (!emit_value_as(emit, param->init, kind_from_tag(param->tag))) {
                    return 0;
                }
            } else {
                return emit_fail(emit, expr->pos, "missing function argument");
            }
            param = param->next;
            index++;
        }
        if (arg != 0) {
            return emit_fail(emit, expr->pos, "too many function arguments");
        }
    }
    return out_putc(&emit->out, ')');
}

static int expr_type_id(blitz_emit *emit, const blitz_expr *expr)
{
    emit_type *type = expr_type_find(emit, expr);

    if (type == 0) {
        return -1;
    }
    return type->id;
}

static int emit_array_indices(blitz_emit *emit, blitz_expr *index)
{
    int first = 1;

    while (index != 0) {
        if (!first) {
            out_puts(&emit->out, ", ");
        }
        first = 0;
        if (!emit_int_expr(emit, index)) {
            return 0;
        }
        index = index->next;
    }
    return 1;
}

static int emit_field_get(blitz_emit *emit, blitz_expr *expr)
{
    emit_type *type;
    emit_field *field;
    const char *kind_name;

    if (expr->a == 0) {
        return emit_fail(emit, expr->pos, "field access requires a base");
    }
    type = expr_type_find(emit, expr->a);
    field = type != 0 ? field_find(type, expr->name) : 0;
    if (field == 0) {
        return emit_fail(emit, expr->pos, "type field not found");
    }
    if (field->kind == EMIT_OBJECT) {
        kind_name = "bb_obj_get_object";
    } else if (field->kind == EMIT_STRING) {
        kind_name = "bb_obj_get_string";
    } else if (field->kind == EMIT_FLOAT) {
        kind_name = "bb_obj_get_float";
    } else {
        kind_name = "bb_obj_get_int";
    }
    out_puts(&emit->out, kind_name);
    out_putc(&emit->out, '(');
    if (!emit_expr(emit, expr->a) || !out_puts(&emit->out, ", ") ||
        !out_put_int(&emit->out, field->offset)) {
        return 0;
    }
    return out_putc(&emit->out, ')');
}

static int emit_vector_get(blitz_emit *emit, blitz_expr *expr)
{
    emit_type *type;
    emit_field *field;
    const char *kind_name;

    if (expr->a == 0 || expr->b == 0) {
        return emit_fail(emit, expr->pos, "invalid vector access");
    }
    if (expr->a->kind == BLITZ_EXPR_VAR && expr->a->a == 0) {
        emit_var *var = var_find(emit, expr->a->name);
        const char *array_name;
        int i;

        if (var == 0 || !var->is_vector) {
            return emit_fail(emit, expr->pos, "variable is not a vector");
        }
        if (var->kind == EMIT_OBJECT) {
            array_name = "bb_array_get_object";
        } else if (var->kind == EMIT_STRING) {
            array_name = "bb_array_get_string";
        } else if (var->kind == EMIT_FLOAT) {
            array_name = "bb_array_get_float";
        } else {
            array_name = "bb_array_get_int";
        }
        out_puts(&emit->out, array_name);
        out_putc(&emit->out, '(');
        out_puts(&emit->out, var->pawn);
        out_puts(&emit->out, ", ");
        if (!emit_int_expr(emit, expr->b)) {
            return 0;
        }
        for (i = 1; i < SCRIPT_ARRAY_DIMS; i++) {
            out_puts(&emit->out, ", (0)");
        }
        return out_putc(&emit->out, ')');
    }
    if (expr->a->kind != BLITZ_EXPR_FIELD ||
        expr->a->a == 0) {
        return emit_fail(emit, expr->pos, "invalid field vector access");
    }
    type = expr_type_find(emit, expr->a->a);
    field = type != 0 ? field_find(type, expr->a->name) : 0;
    if (field == 0 || !field->size) {
        return emit_fail(emit, expr->pos, "field vector not found");
    }
    if (field->kind == EMIT_OBJECT) {
        kind_name = "bb_obj_get_vec_object";
    } else if (field->kind == EMIT_STRING) {
        kind_name = "bb_obj_get_vec_string";
    } else if (field->kind == EMIT_FLOAT) {
        kind_name = "bb_obj_get_vec_float";
    } else {
        kind_name = "bb_obj_get_vec_int";
    }
    out_puts(&emit->out, kind_name);
    out_putc(&emit->out, '(');
    if (!emit_expr(emit, expr->a->a) || !out_puts(&emit->out, ", ") ||
        !out_put_int(&emit->out, field->offset) || !out_puts(&emit->out, ", ") ||
        !emit_int_expr(emit, expr->b)) {
        return 0;
    }
    return out_putc(&emit->out, ')');
}

static int emit_array_get(blitz_emit *emit, blitz_expr *expr, emit_array *array)
{
    const char *name;

    if (array->kind == EMIT_OBJECT) {
        name = "bb_array_get_object";
    } else if (array->kind == EMIT_STRING) {
        name = "bb_array_get_string";
    } else if (array->kind == EMIT_FLOAT) {
        name = "bb_array_get_float";
    } else {
        name = "bb_array_get_int";
    }
    out_puts(&emit->out, name);
    out_putc(&emit->out, '(');
    out_puts(&emit->out, array->pawn);
    out_puts(&emit->out, ", ");
    if (!emit_array_indices(emit, expr->a)) {
        return 0;
    }
    {
        int i;

        for (i = array->dims; i < SCRIPT_ARRAY_DIMS; i++) {
            out_puts(&emit->out, ", (0)");
        }
    }
    return out_putc(&emit->out, ')');
}

static int emit_object_value(blitz_emit *emit, blitz_expr *expr)
{
    if (expr != 0 && expr->kind == BLITZ_EXPR_NULL) {
        return out_puts(&emit->out, "0");
    }
    if (expr_kind(expr) != EMIT_OBJECT) {
        return emit_fail(emit, expr != 0 ? expr->pos : emit->error_pos,
                         "object value required");
    }
    return emit_expr(emit, expr);
}

static int emit_expr(blitz_emit *emit, blitz_expr *expr)
{
    emit_kind kind;

    if (expr == 0) {
        return emit_fail(emit, emit->error_pos, "missing expression");
    }
    kind = expr_kind(expr);
    if (expr->sem_const && kind != EMIT_VOID && kind != EMIT_OBJECT) {
        return emit_const(emit, expr, kind);
    }
    switch (expr->kind) {
    case BLITZ_EXPR_INT:
    case BLITZ_EXPR_FLOAT:
    case BLITZ_EXPR_STRING:
        return emit_const(emit, expr, kind);
    case BLITZ_EXPR_VAR:
        {
            emit_var *var;
            emit_array *array;

            if (expr->a != 0) {
                array = array_find(emit, expr->name);
                if (array == 0) {
                    return emit_fail(emit, expr->pos, "unresolved array");
                }
                return emit_array_get(emit, expr, array);
            }
            var = var_find(emit, expr->name);
            if (var == 0) {
                return emit_fail(emit, expr->pos, "unresolved variable");
            }
            if (var->kind == EMIT_STRING) {
                out_puts(&emit->out, "bb_str_load(");
                out_puts(&emit->out, var->pawn);
                return out_putc(&emit->out, ')');
            }
            if (var->kind == EMIT_OBJECT) {
                out_puts(&emit->out, "bb_obj_load(");
                out_puts(&emit->out, var->pawn);
                return out_putc(&emit->out, ')');
            }
            return out_puts(&emit->out, var->pawn);
        }
    case BLITZ_EXPR_FIELD:
        return emit_field_get(emit, expr);
    case BLITZ_EXPR_VECTOR:
        return emit_vector_get(emit, expr);
    case BLITZ_EXPR_CALL:
        return emit_call(emit, expr);
    case BLITZ_EXPR_UNARY:
        return emit_unary(emit, expr);
    case BLITZ_EXPR_BINARY:
        return emit_binary(emit, expr);
    case BLITZ_EXPR_CAST:
        return emit_cast(emit, expr);
    case BLITZ_EXPR_NEW:
        {
            int type_id = expr_type_id(emit, expr);

            if (type_id < 0) {
                return emit_fail(emit, expr->pos, "unknown object type");
            }
            out_puts(&emit->out, "bb_obj_new(");
            out_put_int(&emit->out, type_id);
            return out_putc(&emit->out, ')');
        }
    case BLITZ_EXPR_FIRST:
    case BLITZ_EXPR_LAST:
        {
            int type_id = expr_type_id(emit, expr);

            if (type_id < 0) {
                return emit_fail(emit, expr->pos, "unknown object type");
            }
            out_puts(&emit->out,
                     expr->kind == BLITZ_EXPR_FIRST ? "bb_obj_first("
                                                     : "bb_obj_last(");
            out_put_int(&emit->out, type_id);
            return out_putc(&emit->out, ')');
        }
    case BLITZ_EXPR_BEFORE:
    case BLITZ_EXPR_AFTER:
        out_puts(&emit->out,
                 expr->kind == BLITZ_EXPR_BEFORE ? "bb_obj_before("
                                                  : "bb_obj_after(");
        if (!emit_object_value(emit, expr->a)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    case BLITZ_EXPR_OBJECT_CAST:
        {
            int type_id = expr_type_id(emit, expr);

            if (type_id < 0) {
                return emit_fail(emit, expr->pos, "unknown object type");
            }
            out_puts(&emit->out, "bb_obj_cast(");
            out_put_int(&emit->out, type_id);
            out_puts(&emit->out, ", ");
            if (!emit_int_expr(emit, expr->a)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
    case BLITZ_EXPR_HANDLE:
        out_puts(&emit->out, "bb_obj_handle(");
        if (!emit_object_value(emit, expr->a)) {
            return 0;
        }
        return out_putc(&emit->out, ')');
    case BLITZ_EXPR_NULL:
        return out_puts(&emit->out, "0");
    default:
        return emit_fail(emit, expr->pos, "expression is not implemented until 8.5.5");
    }
}

static int emit_value_as(blitz_emit *emit, blitz_expr *expr, emit_kind target)
{
    emit_kind source = expr_kind(expr);

    if (target == EMIT_OBJECT) {
        return emit_object_value(emit, expr);
    }
    if (target == source) {
        return emit_expr(emit, expr);
    }
    if (target == EMIT_INT) {
        return emit_int_expr(emit, expr);
    }
    if (target == EMIT_FLOAT) {
        return emit_float_expr(emit, expr);
    }
    if (target == EMIT_STRING) {
        if (source == EMIT_INT) {
            out_puts(&emit->out, "bb_str_from_int(");
            if (!emit_int_expr(emit, expr)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
        if (source == EMIT_FLOAT) {
            out_puts(&emit->out, "bb_str_from_float(");
            if (!emit_float_expr(emit, expr)) {
                return 0;
            }
            return out_putc(&emit->out, ')');
        }
    }
    return emit_fail(emit, expr->pos, "type conversion is not implemented");
}

static int has_return(blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if (stmt->kind == BLITZ_STMT_RETURN) {
            return 1;
        }
        if (has_return(stmt->body) || has_return(stmt->else_body) ||
            has_return(stmt->default_body)) {
            return 1;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (has_return(case_node->body)) {
                return 1;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 0;
}

static int stmt_list_returns(blitz_stmt *stmt)
{
    while (stmt != 0) {
        if (stmt->kind == BLITZ_STMT_RETURN) {
            return 1;
        }
        if (stmt->kind == BLITZ_STMT_IF && stmt->else_body != 0 &&
            stmt_list_returns(stmt->body) &&
            stmt_list_returns(stmt->else_body)) {
            return 1;
        }
        stmt = stmt->next;
    }
    return 0;
}

static int stmt_list_returns_before(blitz_stmt *stmt, blitz_stmt *last)
{
    while (stmt != 0 && stmt != last) {
        if (stmt->kind == BLITZ_STMT_RETURN) {
            return 1;
        }
        if (stmt->kind == BLITZ_STMT_IF && stmt->else_body != 0 &&
            stmt_list_returns(stmt->body) &&
            stmt_list_returns(stmt->else_body)) {
            return 1;
        }
        stmt = stmt->next;
    }
    return 0;
}

static int emit_function_body(blitz_emit *emit, blitz_stmt *stmt)
{
    blitz_stmt *last = stmt;

    while (last != 0 && last->next != 0) {
        last = last->next;
    }
    /* The parser appends an implicit bare Return at End Function. Drop it when
       an earlier path always returns; otherwise it is the function's default
       exit and must run the string cleanup. */
    if (last != 0 && last->kind == BLITZ_STMT_RETURN && last->a == 0 &&
        stmt_list_returns_before(stmt, last)) {
        while (stmt != last) {
            if (!emit_stmt(emit, stmt)) {
                return 0;
            }
            stmt = stmt->next;
        }
        return 1;
    }
    return emit_stmt_list(emit, stmt);
}

static int collect_expr(blitz_emit *emit, blitz_expr *expr);

static int collect_local_decls(blitz_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if (stmt->kind == BLITZ_STMT_LOCAL) {
            char type_name[EMIT_NAME];
            emit_kind kind;
            emit_var *var;

            if (stmt->b != 0 && (!stmt->b->sem_const ||
                                 stmt->b->sem_int <= 0 ||
                                 stmt->b->next != 0)) {
                return emit_fail(emit, stmt->pos,
                                 "local vector size must be a positive constant");
            }
            kind = resolve_tag(emit, stmt->tag, type_name,
                               (int)sizeof(type_name));
            if (kind == (emit_kind)-1) {
                return emit_fail(emit, stmt->pos, "unknown custom type");
            }
            if (scope_find(emit->scope, stmt->name) == 0 &&
                !scope_add(emit, emit->scope, stmt->name, kind, type_name, 0,
                           stmt->pos)) {
                return 0;
            }
            var = scope_find(emit->scope, stmt->name);
            if (var == 0) {
                return emit_fail(emit, stmt->pos,
                                 "cannot allocate local vector");
            }
            if (stmt->b != 0) {
                var->is_vector = 1;
                var->vector_size = (int)stmt->b->sem_int;
            }
        }
        if (!collect_local_decls(emit, stmt->body) ||
            !collect_local_decls(emit, stmt->else_body) ||
            !collect_local_decls(emit, stmt->default_body)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_local_decls(emit, case_node->body)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        switch (stmt->kind) {
        case BLITZ_STMT_LOCAL:
            if (scope_find(emit->scope, stmt->name) == 0) {
                char type_name[EMIT_NAME];
                emit_kind kind = resolve_tag(emit, stmt->tag, type_name,
                                             (int)sizeof(type_name));

                if (kind == (emit_kind)-1) {
                    return emit_fail(emit, stmt->pos, "unknown custom type");
                }
                if (!scope_add(emit, emit->scope, stmt->name, kind, type_name,
                               0, stmt->pos)) {
                    return 0;
                }
            }
            if (stmt->b != 0) {
                emit_var *var = scope_find(emit->scope, stmt->name);

                if (var == 0 || !stmt->b->sem_const || stmt->b->sem_int <= 0 ||
                    stmt->b->next != 0) {
                    return emit_fail(emit, stmt->pos,
                                     "local vector size must be a positive constant");
                }
                var->is_vector = 1;
                var->vector_size = (int)stmt->b->sem_int;
            }
            if (stmt->a != 0 && !collect_expr(emit, stmt->a)) {
                return 0;
            }
            break;
        case BLITZ_STMT_DIM:
            break;
        case BLITZ_STMT_FOR_EACH:
            if (type_find(emit, stmt->name) == 0) {
                return emit_fail(emit, stmt->pos, "For Each type not found");
            }
            if (!register_iterator(emit, stmt, stmt->name)) {
                return 0;
            }
            break;
        case BLITZ_STMT_SELECT:
            if (!register_select(emit, stmt)) {
                return 0;
            }
            break;
        case BLITZ_STMT_GOTO:
        case BLITZ_STMT_GOSUB:
        case BLITZ_STMT_LABEL:
        case BLITZ_STMT_READ:
        case BLITZ_STMT_RESTORE:
        case BLITZ_STMT_DATA:
            break;
        default:
            break;
        }
        if (stmt->a != 0 && !collect_expr(emit, stmt->a)) {
            return 0;
        }
        if (stmt->b != 0 && !collect_expr(emit, stmt->b)) {
            return 0;
        }
        if (stmt->c != 0 && !collect_expr(emit, stmt->c)) {
            return 0;
        }
        if (stmt->d != 0 && !collect_expr(emit, stmt->d)) {
            return 0;
        }
        if (!collect_stmt(emit, stmt->body) || !collect_stmt(emit, stmt->else_body) ||
            !collect_stmt(emit, stmt->default_body)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_stmt(emit, case_node->body)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_expr(blitz_emit *emit, blitz_expr *expr)
{
    while (expr != 0) {
        if (expr->kind == BLITZ_EXPR_STRING && expr->sem_string != 0 &&
            expr->sem_string[0] != '\0') {
            if (literal_slot(emit, expr->sem_string, expr->pos) < 0) {
                return 0;
            }
        }
        if (expr->kind == BLITZ_EXPR_VAR && expr->a == 0 && !expr->sem_const) {
            if (var_find(emit, expr->name) == 0) {
                char type_name[EMIT_NAME];
                emit_kind kind = kind_from_expr(emit, expr, type_name,
                                                (int)sizeof(type_name));

                if (kind == (emit_kind)-1) {
                    return emit_fail(emit, expr->pos, "unknown custom type");
                }
                if (!scope_add(emit, emit->scope, expr->name, kind, type_name,
                               0, expr->pos)) {
                    return 0;
                }
            }
        }
        if (expr->a != 0 && !collect_expr(emit, expr->a)) {
            return 0;
        }
        if (expr->b != 0 && !collect_expr(emit, expr->b)) {
            return 0;
        }
        expr = expr->next;
    }
    return 1;
}

static int emit_local_vector_inits(blitz_emit *emit, emit_scope *scope)
{
    int i;

    for (i = 0; i < scope->count; i++) {
        emit_var *var = &scope->vars[i];
        int j;

        if (!var->is_vector) {
            continue;
        }
        if (!out_indent(emit) || !out_puts(&emit->out, var->pawn) ||
            !out_puts(&emit->out, " = bb_array_dim(0, ") ||
            !out_put_int(&emit->out, value_kind_code(var->kind)) ||
            !out_puts(&emit->out, ", 1, ") ||
            !out_put_int(&emit->out, var->vector_size)) {
            return 0;
        }
        for (j = 1; j < SCRIPT_ARRAY_DIMS; j++) {
            out_puts(&emit->out, ", (0)");
        }
        if (!out_puts(&emit->out, ")\n")) {
            return 0;
        }
    }
    return 1;
}

static int emit_cleanup(blitz_emit *emit, emit_scope *scope)
{
    int i;

    for (i = 0; i < scope->count; i++) {
        if (scope->vars[i].is_vector) {
            if (!out_indent(emit) || !out_puts(&emit->out, "bb_array_free(") ||
                !out_puts(&emit->out, scope->vars[i].pawn) ||
                !out_puts(&emit->out, ")\n")) {
                return 0;
            }
        } else if (scope->vars[i].kind == EMIT_STRING) {
            if (!out_indent(emit) || !out_puts(&emit->out, "bb_str_release(") ||
                !out_puts(&emit->out, scope->vars[i].pawn) ||
                !out_puts(&emit->out, ")\n")) {
                return 0;
            }
        } else if (scope->vars[i].kind == EMIT_OBJECT) {
            if (!out_indent(emit) || !out_puts(&emit->out, "bb_obj_release(") ||
                !out_puts(&emit->out, scope->vars[i].pawn) ||
                !out_puts(&emit->out, ")\n")) {
                return 0;
            }
        }
    }
    return 1;
}

static const char *field_set_name(emit_kind kind)
{
    if (kind == EMIT_OBJECT) {
        return "bb_obj_set_object";
    }
    if (kind == EMIT_STRING) {
        return "bb_obj_set_string";
    }
    if (kind == EMIT_FLOAT) {
        return "bb_obj_set_float";
    }
    return "bb_obj_set_int";
}

static const char *field_vec_set_name(emit_kind kind)
{
    if (kind == EMIT_OBJECT) {
        return "bb_obj_set_vec_object";
    }
    if (kind == EMIT_STRING) {
        return "bb_obj_set_vec_string";
    }
    if (kind == EMIT_FLOAT) {
        return "bb_obj_set_vec_float";
    }
    return "bb_obj_set_vec_int";
}

static const char *array_set_name(emit_kind kind)
{
    if (kind == EMIT_OBJECT) {
        return "bb_array_set_object";
    }
    if (kind == EMIT_STRING) {
        return "bb_array_set_string";
    }
    if (kind == EMIT_FLOAT) {
        return "bb_array_set_float";
    }
    return "bb_array_set_int";
}

static int emit_array_set(blitz_emit *emit, blitz_expr *target,
                          emit_array *array, blitz_expr *value)
{
    int i;

    if (!out_indent(emit) || !out_puts(&emit->out, array_set_name(array->kind)) ||
        !out_puts(&emit->out, "(") || !out_puts(&emit->out, array->pawn) ||
        !out_puts(&emit->out, ", ") ||
        !emit_array_indices(emit, target->a)) {
        return 0;
    }
    for (i = array->dims; i < SCRIPT_ARRAY_DIMS; i++) {
        out_puts(&emit->out, ", (0)");
    }
    out_puts(&emit->out, ", ");
    if (!emit_value_as(emit, value, array->kind)) {
        return 0;
    }
    return out_puts(&emit->out, ")\n");
}

static int emit_field_set(blitz_emit *emit, blitz_expr *target,
                          blitz_expr *value)
{
    emit_type *type;
    emit_field *field;

    if (target->kind == BLITZ_EXPR_FIELD) {
        if (target->a == 0) {
            return emit_fail(emit, target->pos, "field access requires a base");
        }
        type = expr_type_find(emit, target->a);
        field = type != 0 ? field_find(type, target->name) : 0;
        if (field == 0) {
            return emit_fail(emit, target->pos, "type field not found");
        }
        if (!out_indent(emit) ||
            !out_puts(&emit->out, field_set_name(field->kind)) ||
            !out_puts(&emit->out, "(") ||
            !emit_expr(emit, target->a) ||
            !out_puts(&emit->out, ", ") ||
            !out_put_int(&emit->out, field->offset) ||
            !out_puts(&emit->out, ", ") ||
            !emit_value_as(emit, value, field->kind)) {
            return 0;
        }
        return out_puts(&emit->out, ")\n");
    }
    if (target->kind != BLITZ_EXPR_VECTOR || target->a == 0 ||
        target->b == 0) {
        return emit_fail(emit, target->pos, "invalid vector assignment");
    }
    if (target->a->kind == BLITZ_EXPR_VAR && target->a->a == 0) {
        emit_var *var = var_find(emit, target->a->name);
        const char *array_name;
        int i;

        if (var == 0 || !var->is_vector) {
            return emit_fail(emit, target->pos, "variable is not a vector");
        }
        if (var->kind == EMIT_OBJECT) {
            array_name = "bb_array_set_object";
        } else if (var->kind == EMIT_STRING) {
            array_name = "bb_array_set_string";
        } else if (var->kind == EMIT_FLOAT) {
            array_name = "bb_array_set_float";
        } else {
            array_name = "bb_array_set_int";
        }
        if (!out_indent(emit) || !out_puts(&emit->out, array_name) ||
            !out_putc(&emit->out, '(') || !out_puts(&emit->out, var->pawn) ||
            !out_puts(&emit->out, ", ") ||
            !emit_int_expr(emit, target->b)) {
            return 0;
        }
        for (i = 1; i < SCRIPT_ARRAY_DIMS; i++) {
            out_puts(&emit->out, ", (0)");
        }
        out_puts(&emit->out, ", ");
        if (!emit_value_as(emit, value, var->kind)) {
            return 0;
        }
        return out_puts(&emit->out, ")\n");
    }
    if (target->a->kind != BLITZ_EXPR_FIELD || target->a->a == 0) {
        return emit_fail(emit, target->pos, "invalid field vector assignment");
    }
    type = expr_type_find(emit, target->a->a);
    field = type != 0 ? field_find(type, target->a->name) : 0;
    if (field == 0) {
        return emit_fail(emit, target->pos, "field vector not found");
    }
    if (!out_indent(emit) ||
        !out_puts(&emit->out, field_vec_set_name(field->kind)) ||
        !out_puts(&emit->out, "(") ||
        !emit_expr(emit, target->a->a) ||
        !out_puts(&emit->out, ", ") ||
        !out_put_int(&emit->out, field->offset) ||
        !out_puts(&emit->out, ", ") ||
        !emit_int_expr(emit, target->b) ||
        !out_puts(&emit->out, ", ") ||
        !emit_value_as(emit, value, field->kind)) {
        return 0;
    }
    return out_puts(&emit->out, ")\n");
}

static int emit_assignment(blitz_emit *emit, blitz_expr *target,
                           blitz_expr *value)
{
    emit_var *var;
    emit_array *array;

    if (target == 0) {
        return emit_fail(emit, emit->error_pos, "missing assignment target");
    }
    if (target->kind == BLITZ_EXPR_FIELD || target->kind == BLITZ_EXPR_VECTOR) {
        return emit_field_set(emit, target, value);
    }
    if (target->kind != BLITZ_EXPR_VAR) {
        return emit_fail(emit, target->pos, "unsupported assignment target");
    }
    if (target->a != 0) {
        array = array_find(emit, target->name);
        if (array == 0) {
            return emit_fail(emit, target->pos, "unresolved array");
        }
        return emit_array_set(emit, target, array, value);
    }
    var = var_find(emit, target->name);
    if (var == 0) {
        return emit_fail(emit, target->pos, "unresolved assignment target");
    }
    if (!out_indent(emit) || !out_puts(&emit->out, var->pawn) ||
        !out_puts(&emit->out, " = ")) {
        return 0;
    }
    if (var->kind == EMIT_STRING) {
        out_puts(&emit->out, "bb_str_store(");
        out_puts(&emit->out, var->pawn);
        out_puts(&emit->out, ", ");
        if (!emit_value_as(emit, value, EMIT_STRING)) {
            return 0;
        }
        out_puts(&emit->out, ")\n");
        return 1;
    }
    if (var->kind == EMIT_OBJECT) {
        out_puts(&emit->out, "bb_obj_store(");
        out_puts(&emit->out, var->pawn);
        out_puts(&emit->out, ", ");
        if (!emit_object_value(emit, value)) {
            return 0;
        }
        out_puts(&emit->out, ")\n");
        return 1;
    }
    if (!emit_value_as(emit, value, var->kind)) {
        return 0;
    }
    return out_putc(&emit->out, '\n');
}

static int emit_return(blitz_emit *emit, blitz_stmt *stmt)
{
    blitz_expr *value = stmt->a;

    if (emit->current_func == 0) {
        return emit_fail(emit, stmt->pos,
                         "Return outside a function is not implemented until 8.5.5");
    }
    if (emit->current_cleanup) {
        if (!out_indent(emit) || !out_puts(&emit->out, "bl__ret = ")) {
            return 0;
        }
        if (value != 0) {
            if (emit->current_return == EMIT_OBJECT) {
                if (!emit_object_value(emit, value)) {
                    return 0;
                }
            } else if (!emit_value_as(emit, value, emit->current_return)) {
                return 0;
            }
        } else if (emit->current_return == EMIT_FLOAT) {
            out_puts(&emit->out, "0.0");
        } else {
            out_puts(&emit->out, "0");
        }
        out_putc(&emit->out, '\n');
        if (!emit_cleanup(emit, emit->scope)) {
            return 0;
        }
        if (!out_indent(emit) || !out_puts(&emit->out, "return bl__ret\n")) {
            return 0;
        }
        return 1;
    }
    if (!out_indent(emit) || !out_puts(&emit->out, "return ")) {
        return 0;
    }
    if (value != 0) {
        if (emit->current_return == EMIT_OBJECT) {
            if (!emit_object_value(emit, value)) {
                return 0;
            }
        } else if (!emit_value_as(emit, value, emit->current_return)) {
            return 0;
        }
    } else if (emit->current_return == EMIT_FLOAT) {
        out_puts(&emit->out, "0.0");
    } else {
        out_puts(&emit->out, "0");
    }
    return out_putc(&emit->out, '\n');
}

static int emit_stmt_list(blitz_emit *emit, blitz_stmt *stmt);

static int value_kind_code(emit_kind kind)
{
    if (kind == EMIT_FLOAT) {
        return SCRIPT_VALUE_FLOAT;
    }
    if (kind == EMIT_STRING) {
        return SCRIPT_VALUE_STRING;
    }
    if (kind == EMIT_OBJECT) {
        return SCRIPT_VALUE_OBJECT;
    }
    return SCRIPT_VALUE_INT;
}

static int emit_dim_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    emit_array *array = array_find(emit, stmt->name);
    blitz_expr *bound;
    int i;

    if (array == 0) {
        return emit_fail(emit, stmt->pos, "unresolved array");
    }
    if (!out_indent(emit) || !out_puts(&emit->out, array->pawn) ||
        !out_puts(&emit->out, " = bb_array_dim(") ||
        !out_puts(&emit->out, array->pawn) || !out_puts(&emit->out, ", ") ||
        !out_put_int(&emit->out, value_kind_code(array->kind)) ||
        !out_puts(&emit->out, ", ") ||
        !out_put_int(&emit->out, array->dims)) {
        return 0;
    }
    bound = stmt->a;
    i = 0;
    while (bound != 0) {
        out_puts(&emit->out, ", (");
        if (!emit_int_expr(emit, bound)) {
            return 0;
        }
        out_puts(&emit->out, ") + 1");
        bound = bound->next;
        i++;
    }
    while (i < SCRIPT_ARRAY_DIMS) {
        out_puts(&emit->out, ", (0)");
        i++;
    }
    return out_puts(&emit->out, ")\n");
}

static int emit_read_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    blitz_expr *target = stmt->a;

    while (target != 0) {
        emit_var *var;
        const char *read_name;

        if (target->kind != BLITZ_EXPR_VAR || target->a != 0) {
            return emit_fail(emit, stmt->pos,
                             "Read currently supports scalar variables");
        }
        var = var_find(emit, target->name);
        if (var == 0) {
            return emit_fail(emit, target->pos, "unresolved Read target");
        }
        if (var->kind == EMIT_INT) {
            read_name = "bb_data_read_int";
        } else if (var->kind == EMIT_FLOAT) {
            read_name = "bb_data_read_float";
        } else if (var->kind == EMIT_STRING) {
            read_name = "bb_data_read_string";
        } else {
            return emit_fail(emit, target->pos,
                             "Data cannot be read into an object");
        }
        if (!out_indent(emit) || !out_puts(&emit->out, var->pawn) ||
            !out_puts(&emit->out, " = ")) {
            return 0;
        }
        if (var->kind == EMIT_STRING) {
            out_puts(&emit->out, "bb_str_store(");
            out_puts(&emit->out, var->pawn);
            out_puts(&emit->out, ", ");
        }
        out_puts(&emit->out, read_name);
        out_puts(&emit->out, "()");
        if (var->kind == EMIT_STRING) {
            out_puts(&emit->out, ")");
        }
        out_putc(&emit->out, '\n');
        target = target->next;
    }
    return 1;
}

static int emit_restore_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    int index = 0;

    if (stmt->name != 0) {
        emit_label *label = label_find(emit, stmt->name);

        if (label == 0) {
            return emit_fail(emit, stmt->pos, "undefined Restore label");
        }
        index = label->data_index;
    }
    if (!out_indent(emit) || !out_puts(&emit->out, "bb_data_restore(") ||
        !out_put_int(&emit->out, index)) {
        return 0;
    }
    return out_puts(&emit->out, ")\n");
}

static int emit_for_each_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    emit_iterator *iterator = iterator_find(emit, stmt);
    emit_type *type = type_find(emit, stmt->name);
    emit_var *var = var_find(emit, stmt->a->name);

    if (iterator == 0 || type == 0 || var == 0) {
        return emit_fail(emit, stmt->pos, "invalid For Each");
    }
    if (!out_indent(emit) || !out_puts(&emit->out, iterator->it) ||
        !out_puts(&emit->out, " = bb_obj_first(") ||
        !out_put_int(&emit->out, type->id) || !out_puts(&emit->out, ")\n") ||
        !out_indent(emit) || !out_puts(&emit->out, "while (") ||
        !out_puts(&emit->out, iterator->it) ||
        !out_puts(&emit->out, " != 0)\n") ||
        !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
        return 0;
    }
    emit->indent++;
    if (!out_indent(emit) || !out_puts(&emit->out, var->pawn) ||
        !out_puts(&emit->out, " = bb_obj_store(") ||
        !out_puts(&emit->out, var->pawn) || !out_puts(&emit->out, ", ") ||
        !out_puts(&emit->out, "bb_obj_load(") ||
        !out_puts(&emit->out, iterator->it) ||
        !out_puts(&emit->out, "))\n") ||
        !out_indent(emit) || !out_puts(&emit->out, iterator->next) ||
        !out_puts(&emit->out, " = bb_obj_after(") ||
        !out_puts(&emit->out, iterator->it) || !out_puts(&emit->out, ")\n") ||
        !out_indent(emit) || !out_puts(&emit->out, iterator->it) ||
        !out_puts(&emit->out, " = 0\n")) {
        return 0;
    }
    if (!emit_stmt_list(emit, stmt->body)) {
        return 0;
    }
    if (!out_indent(emit) || !out_puts(&emit->out, iterator->it) ||
        !out_puts(&emit->out, " = ") || !out_puts(&emit->out, iterator->next) ||
        !out_puts(&emit->out, "\n") ||
        !out_indent(emit) || !out_puts(&emit->out, iterator->next) ||
        !out_puts(&emit->out, " = 0\n")) {
        return 0;
    }
    emit->indent--;
    if (!out_indent(emit) || !out_puts(&emit->out, "}\n") ||
        !out_indent(emit) || !out_puts(&emit->out, "bb_obj_release(") ||
        !out_puts(&emit->out, iterator->next) ||
        !out_puts(&emit->out, ")\n") ||
        !out_indent(emit) || !out_puts(&emit->out, iterator->next) ||
        !out_puts(&emit->out, " = 0\n")) {
        return 0;
    }
    return 1;
}

static int emit_select_case_match(blitz_emit *emit, emit_select_temp *selected,
                                  blitz_expr *value)
{
    if (selected->kind == EMIT_STRING) {
        out_puts(&emit->out, "(bb_str_compare(bb_str_load(");
        out_puts(&emit->out, selected->temp);
        out_puts(&emit->out, "), ");
        if (!emit_value_as(emit, value, EMIT_STRING) ||
            !out_puts(&emit->out, ") == 0)")) {
            return 0;
        }
        return 1;
    }
    out_putc(&emit->out, '(');
    out_puts(&emit->out, selected->temp);
    out_puts(&emit->out, " == ");
    if (!emit_value_as(emit, value, selected->kind)) {
        return 0;
    }
    return out_putc(&emit->out, ')');
}

static int emit_select_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    emit_select_temp *selected = select_find(emit, stmt);
    blitz_case *case_node;
    int first_branch = 1;

    if (selected == 0) {
        return emit_fail(emit, stmt->pos, "invalid Select");
    }
    if (!out_indent(emit) || !out_puts(&emit->out, selected->temp) ||
        !out_puts(&emit->out, " = ")) {
        return 0;
    }
    if (selected->kind == EMIT_STRING) {
        out_puts(&emit->out, "bb_str_store(");
        out_puts(&emit->out, selected->temp);
        out_puts(&emit->out, ", ");
        if (!emit_value_as(emit, stmt->a, EMIT_STRING)) {
            return 0;
        }
        out_puts(&emit->out, ")\n");
    } else {
        if (!emit_value_as(emit, stmt->a, selected->kind)) {
            return 0;
        }
        out_putc(&emit->out, '\n');
    }
    case_node = stmt->cases;
    while (case_node != 0) {
        blitz_expr *value = case_node->values;
        int first_value = 1;

        if (!out_indent(emit)) {
            return 0;
        }
        out_puts(&emit->out, first_branch ? "if (" : "else if (");
        first_branch = 0;
        while (value != 0) {
            if (!first_value) {
                out_puts(&emit->out, " || ");
            }
            first_value = 0;
            if (!emit_select_case_match(emit, selected, value)) {
                return 0;
            }
            value = value->next;
        }
        out_puts(&emit->out, ")\n");
        if (!out_indent(emit) || !out_puts(&emit->out, "{\n")) {
            return 0;
        }
        emit->indent++;
        if (!emit_stmt_list(emit, case_node->body)) {
            return 0;
        }
        emit->indent--;
        if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
            return 0;
        }
        case_node = case_node->next;
    }
    if (stmt->default_body != 0) {
        if (!out_indent(emit) ||
            !out_puts(&emit->out, first_branch ? "{\n" : "else\n{\n")) {
            return 0;
        }
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->default_body)) {
            return 0;
        }
        emit->indent--;
        if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
            return 0;
        }
    }
    return 1;
}

static int emit_source_comment(blitz_emit *emit, blitz_stmt *stmt)
{
    if (stmt == 0 || stmt->pos.line <= 0) {
        return 1;
    }
    if (!out_puts(&emit->out, "// BB ")) {
        return 0;
    }
    if (stmt->pos.file != 0 && stmt->pos.file[0] != '\0') {
        if (!out_puts(&emit->out, stmt->pos.file)) {
            return 0;
        }
    } else {
        if (!out_puts(&emit->out, emit->source)) {
            return 0;
        }
    }
    return out_putc(&emit->out, ':') &&
           out_put_int(&emit->out, stmt->pos.line) &&
           out_putc(&emit->out, '\n');
}

static int emit_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    if (!emit_source_comment(emit, stmt)) {
        return 0;
    }
    switch (stmt->kind) {
    case BLITZ_STMT_ASSIGN:
        return emit_assignment(emit, stmt->a, stmt->b);
    case BLITZ_STMT_EXPR:
        if (stmt->a == 0 || stmt->a->kind != BLITZ_EXPR_CALL) {
            return emit_fail(emit, stmt->pos,
                             "expression statement must be a call");
        }
        if (!out_indent(emit)) {
            return 0;
        }
        if (expr_kind(stmt->a) == EMIT_STRING) {
            out_puts(&emit->out, "bb_str_release(");
            if (!emit_expr(emit, stmt->a)) {
                return 0;
            }
            out_puts(&emit->out, ")\n");
            return 1;
        }
        if (!emit_expr(emit, stmt->a)) {
            return 0;
        }
        return out_putc(&emit->out, '\n');
    case BLITZ_STMT_IF:
        if (!out_indent(emit) || !out_puts(&emit->out, "if (") ||
            !emit_condition(emit, stmt->a) || !out_puts(&emit->out, ")\n")) {
            return 0;
        }
        if (!out_indent(emit) || !out_puts(&emit->out, "{\n")) {
            return 0;
        }
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->body)) {
            return 0;
        }
        emit->indent--;
        if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
            return 0;
        }
        if (stmt->else_body != 0) {
            if (!out_indent(emit) || !out_puts(&emit->out, "else\n") ||
                !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
                return 0;
            }
            emit->indent++;
            if (!emit_stmt_list(emit, stmt->else_body)) {
                return 0;
            }
            emit->indent--;
            if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
                return 0;
            }
        }
        return 1;
    case BLITZ_STMT_WHILE:
        if (!out_indent(emit) || !out_puts(&emit->out, "while (") ||
            !emit_condition(emit, stmt->a) || !out_puts(&emit->out, ")\n") ||
            !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
            return 0;
        }
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->body)) {
            return 0;
        }
        emit->indent--;
        if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
            return 0;
        }
        return 1;
    case BLITZ_STMT_FOR:
        {
            emit_var *var;
            int step = 1;
            int negative;

            if (stmt->a == 0 || stmt->a->kind != BLITZ_EXPR_VAR ||
                stmt->a->a != 0) {
                return emit_fail(emit, stmt->pos, "For requires a scalar variable");
            }
            var = var_find(emit, stmt->a->name);
            if (var == 0 || var->kind != EMIT_INT) {
                return emit_fail(emit, stmt->pos,
                                 "For currently supports integer variables only");
            }
            if (stmt->d != 0) {
                if (!stmt->d->sem_const) {
                    return emit_fail(emit, stmt->pos, "For Step must be constant");
                }
                step = stmt->d->sem_int;
            }
            if (step == 0) {
                return emit_fail(emit, stmt->pos, "For Step must not be zero");
            }
            negative = step < 0;
            if (!out_indent(emit) || !out_puts(&emit->out, var->pawn) ||
                !out_puts(&emit->out, " = ") ||
                !emit_int_expr(emit, stmt->b) || !out_putc(&emit->out, '\n') ||
                !out_indent(emit) || !out_puts(&emit->out, "while (") ||
                !out_puts(&emit->out, var->pawn) ||
                !out_puts(&emit->out, negative ? " >= " : " <= ") ||
                !emit_int_expr(emit, stmt->c) || !out_puts(&emit->out, ")\n") ||
                !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
                return 0;
            }
            emit->indent++;
            if (!emit_stmt_list(emit, stmt->body)) {
                return 0;
            }
            if (!out_indent(emit) || !out_puts(&emit->out, var->pawn) ||
                !out_puts(&emit->out, " = ") || !out_puts(&emit->out, var->pawn) ||
                !out_puts(&emit->out, " + (") || !out_put_int(&emit->out, step) ||
                !out_puts(&emit->out, ")\n")) {
                return 0;
            }
            emit->indent--;
            if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
                return 0;
            }
            return 1;
        }
    case BLITZ_STMT_REPEAT:
        if (!out_indent(emit) || !out_puts(&emit->out, "while (1)\n") ||
            !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
            return 0;
        }
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->body)) {
            return 0;
        }
        if (stmt->a != 0) {
            if (!out_indent(emit) || !out_puts(&emit->out, "if (") ||
                !emit_condition(emit, stmt->a) ||
                !out_puts(&emit->out, ")\n")) {
                return 0;
            }
            emit->indent++;
            if (!out_indent(emit) || !out_puts(&emit->out, "break\n")) {
                return 0;
            }
            emit->indent--;
        }
        emit->indent--;
        if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
            return 0;
        }
        return 1;
    case BLITZ_STMT_EXIT:
        if (!out_indent(emit) || !out_puts(&emit->out, "break\n")) {
            return 0;
        }
        return 1;
    case BLITZ_STMT_GOTO:
    case BLITZ_STMT_GOSUB:
    case BLITZ_STMT_LABEL:
        {
            emit_label *label = flow_label_find(emit, stmt->name);
            char label_name[EMIT_NAME];

            if (label == 0) {
                                return emit_fail(emit, stmt->pos, "undefined label");
            }
            lower_name("bl_lbl_", stmt->name, label_name,
                       (int)sizeof(label_name));
            if (stmt->kind == BLITZ_STMT_GOSUB) {
                emit_gosub_site *site = gosub_site_find(emit, stmt);

                if (!emit->inline_gosub || site == 0) {
                    return emit_fail(emit, stmt->pos,
                                     "Gosub requires the main inline gosub path");
                }
                if (!out_indent(emit) ||
                    !out_puts(&emit->out, "if (bl__sp >= 256)\n") ||
                    !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
                    return 0;
                }
                emit->indent++;
                if (!out_indent(emit) ||
                    !out_puts(&emit->out, "bb_gosub_overflow()\n") ||
                    !out_indent(emit) ||
                    !out_puts(&emit->out, "goto bl__gosub_end\n")) {
                    return 0;
                }
                emit->indent--;
                if (!out_indent(emit) || !out_puts(&emit->out, "}\n") ||
                    !out_indent(emit) || !out_puts(&emit->out, "bl__stack[bl__sp] = ") ||
                    !out_put_int(&emit->out, site->id) || !out_putc(&emit->out, '\n') ||
                    !out_indent(emit) || !out_puts(&emit->out, "bl__sp++\n") ||
                    !out_indent(emit) || !out_puts(&emit->out, "goto ") ||
                    !out_puts(&emit->out, label_name) || !out_putc(&emit->out, '\n') ||
                    !out_indent(emit) || !out_puts(&emit->out, site->label) ||
                    !out_puts(&emit->out, ":\n")) {
                    return 0;
                }
                return 1;
            }
            if (stmt->kind == BLITZ_STMT_LABEL) {
                if (label->used) {
                    if (!out_indent(emit) ||
                        !out_puts(&emit->out, label_name)) {
                        return 0;
                    }
                    return out_puts(&emit->out, ":\n");
                }
                return 1;
            }
            if (!out_indent(emit) || !out_puts(&emit->out, "goto ") ||
                !out_puts(&emit->out, label_name)) {
                return 0;
            }
            return out_putc(&emit->out, '\n');
        }
    case BLITZ_STMT_RETURN:
        if (emit->current_func == 0 && emit->inline_gosub) {
            int i;

            if (!out_indent(emit) ||
                !out_puts(&emit->out, "if (bl__sp <= 0) goto bl__gosub_end\n") ||
                !out_indent(emit) || !out_puts(&emit->out, "bl__sp--\n") ||
                !out_indent(emit) || !out_puts(&emit->out, "switch (bl__stack[bl__sp])\n") ||
                !out_indent(emit) || !out_puts(&emit->out, "{\n")) {
                return 0;
            }
            emit->indent++;
            for (i = 0; i < emit->gosub_site_count; i++) {
                if (!out_indent(emit) || !out_puts(&emit->out, "case ") ||
                    !out_put_int(&emit->out, emit->gosub_sites[i].id) ||
                    !out_puts(&emit->out, ":\n")) {
                    return 0;
                }
                emit->indent++;
                if (!out_indent(emit) || !out_puts(&emit->out, "goto ") ||
                    !out_puts(&emit->out, emit->gosub_sites[i].label) ||
                    !out_putc(&emit->out, '\n')) {
                    return 0;
                }
                emit->indent--;
            }
            if (!out_indent(emit) || !out_puts(&emit->out, "default:\n")) {
                return 0;
            }
            emit->indent++;
            if (!out_indent(emit) ||
                !out_puts(&emit->out, "goto bl__gosub_end\n")) {
                return 0;
            }
            emit->indent--;
            emit->indent--;
            if (!out_indent(emit) || !out_puts(&emit->out, "}\n")) {
                return 0;
            }
            return 1;
        }
        if (emit->current_func == 0) {
            if (!out_indent(emit) || !out_puts(&emit->out, "return\n")) {
                return 0;
            }
            return 1;
        }
        return emit_return(emit, stmt);
    case BLITZ_STMT_LOCAL:
        if (stmt->b != 0) {
            return 1;
        }
        if (stmt->a != 0) {
            blitz_expr target;

            memset(&target, 0, sizeof(target));
            target.kind = BLITZ_EXPR_VAR;
            target.pos = stmt->pos;
            target.name = stmt->name;
            target.sem_type = stmt->a->sem_type;
            return emit_assignment(emit, &target, stmt->a);
        }
        return 1;
    case BLITZ_STMT_DIM:
        return emit_dim_stmt(emit, stmt);
    case BLITZ_STMT_FOR_EACH:
        return emit_for_each_stmt(emit, stmt);
    case BLITZ_STMT_SELECT:
        return emit_select_stmt(emit, stmt);
    case BLITZ_STMT_DELETE:
        if (!out_indent(emit) || !out_puts(&emit->out, "bb_obj_delete(") ||
            !emit_object_value(emit, stmt->a)) {
            return 0;
        }
        return out_puts(&emit->out, ")\n");
    case BLITZ_STMT_DELETE_EACH:
        {
            emit_type *type = type_find(emit, stmt->name);

            if (type == 0) {
                return emit_fail(emit, stmt->pos, "unknown type");
            }
            if (!out_indent(emit) ||
                !out_puts(&emit->out, "bb_obj_delete_each(") ||
                !out_put_int(&emit->out, type->id)) {
                return 0;
            }
            return out_puts(&emit->out, ")\n");
        }
    case BLITZ_STMT_INSERT:
        if (!out_indent(emit) || !out_puts(&emit->out, "bb_obj_insert(") ||
            !emit_object_value(emit, stmt->a) ||
            !out_puts(&emit->out, ", ") ||
            !emit_object_value(emit, stmt->b) ||
            !out_puts(&emit->out, ", ") ||
            !out_put_int(&emit->out,
                         (stmt->flags & BLITZ_FLAG_BEFORE) ? 0 : 1)) {
            return 0;
        }
        return out_puts(&emit->out, ")\n");
    case BLITZ_STMT_READ:
        return emit_read_stmt(emit, stmt);
    case BLITZ_STMT_RESTORE:
        return emit_restore_stmt(emit, stmt);
    case BLITZ_STMT_DATA:
        return 1;
    default:
        return emit_fail(emit, stmt->pos, "statement is not implemented yet");
    }
}

static int emit_stmt_list(blitz_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        if (!emit_stmt(emit, stmt)) {
            return 0;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int emit_function(blitz_emit *emit, emit_func *func)
{
    emit_scope scope;
    blitz_var_decl *param;
    int i;
    int cleanup;

    memset(&scope, 0, sizeof(scope));
    emit->scope = &scope;
    emit->current_func = func;
    emit->current_return = func->ret;
    emit->current_has_return = has_return(func->ast->body);

    param = func->ast->params;
    while (param != 0) {
        char type_name[EMIT_NAME];
        emit_kind kind = resolve_tag(emit, param->tag, type_name,
                                     (int)sizeof(type_name));

        if (kind == (emit_kind)-1) {
            return emit_fail(emit, param->pos, "unknown custom type");
        }
        if (!scope_add(emit, &scope, param->name, kind, type_name, 1,
                       param->pos)) {
            return 0;
        }
        param = param->next;
    }
    if (!collect_local_decls(emit, func->ast->body)) {
        return 0;
    }
    if (!collect_stmt(emit, func->ast->body)) {
        return 0;
    }
    cleanup = 0;
    for (i = 0; i < scope.count; i++) {
        if (scope.vars[i].kind == EMIT_STRING ||
            scope.vars[i].kind == EMIT_OBJECT || scope.vars[i].is_vector) {
            cleanup = 1;
            break;
        }
    }
    emit->current_cleanup = cleanup;
    emit->indent = 0;
    emit->out = emit->funcs;

    if (func->ret == EMIT_FLOAT) {
        out_puts(&emit->out, "Float:");
    }
    out_puts(&emit->out, func->pawn);
    out_putc(&emit->out, '(');
    for (i = 0; i < scope.count; i++) {
        if (!scope.vars[i].is_param) {
            continue;
        }
        if (i != 0) {
            out_puts(&emit->out, ", ");
        }
        if (scope.vars[i].kind == EMIT_FLOAT) {
            out_puts(&emit->out, "Float:");
        }
        out_puts(&emit->out, scope.vars[i].pawn);
    }
    out_puts(&emit->out, ")\n{\n");
    emit->indent = 1;
    for (i = 0; i < scope.count; i++) {
        if (scope.vars[i].is_param) {
            continue;
        }
        if (!out_indent(emit) || !out_puts(&emit->out, "new ")) {
            return 0;
        }
        if (scope.vars[i].kind == EMIT_FLOAT) {
            out_puts(&emit->out, "Float:");
        }
        out_puts(&emit->out, scope.vars[i].pawn);
        out_puts(&emit->out, ";\n");
    }
    if (cleanup && emit->current_has_return) {
        if (!out_indent(emit) || !out_puts(&emit->out, "new ")) {
            return 0;
        }
        if (func->ret == EMIT_FLOAT) {
            out_puts(&emit->out, "Float:");
        }
        out_puts(&emit->out, "bl__ret;\n");
    }
    if (!emit_local_vector_inits(emit, &scope)) {
        return 0;
    }
    if (!emit_function_body(emit, func->ast->body)) {
        return 0;
    }
    if (cleanup && !stmt_list_returns(func->ast->body) &&
        !emit_cleanup(emit, &scope)) {
        return 0;
    }
    emit->indent = 0;
    if (!out_puts(&emit->out, "}\n\n")) {
        return 0;
    }
    emit->funcs = emit->out;
    out_init(&emit->out, emit);
    emit->scope = 0;
    emit->current_func = 0;
    emit->current_cleanup = 0;
    return 1;
}

static int collect_types(blitz_emit *emit)
{
    blitz_item *item = emit->program->items;

    while (item != 0) {
        if (item->kind == BLITZ_ITEM_TYPE) {
            emit_type *type;

            if (type_find(emit, item->type->name) != 0) {
                return emit_fail(emit, item->type->pos, "duplicate type");
            }
            if (emit->type_count >= EMIT_MAX_TYPES) {
                return emit_fail(emit, item->type->pos, "too many types");
            }
            type = &emit->types[emit->type_count];
            memset(type, 0, sizeof(*type));
            type->id = emit->type_count;
            str_copy(type->name, (int)sizeof(type->name), item->type->name);
            lower_name("bt_", item->type->name, type->pawn,
                       (int)sizeof(type->pawn));
            type->ast = item->type;
            emit->type_count++;
        }
        item = item->next;
    }

    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_TYPE) {
            emit_type *type = type_find(emit, item->type->name);
            blitz_var_decl *decl = item->type->fields;

            while (decl != 0) {
                emit_field *field;
                char type_name[EMIT_NAME];
                emit_kind kind = resolve_tag(emit, decl->tag, type_name,
                                             (int)sizeof(type_name));
                int size = 1;

                if (kind == (emit_kind)-1) {
                    return emit_fail(emit, decl->pos, "unknown field type");
                }
                if (decl->is_vector) {
                    if (decl->bounds == 0 || !decl->bounds->sem_const ||
                        decl->bounds->sem_int <= 0) {
                        return emit_fail(emit, decl->pos,
                                         "field vector size must be constant");
                    }
                    size = (int)decl->bounds->sem_int;
                }
                if (type->field_count >= EMIT_MAX_FIELDS ||
                    type->cells + size > SCRIPT_OBJECT_FIELDS) {
                    return emit_fail(emit, decl->pos, "too many object fields");
                }
                field = &type->fields[type->field_count++];
                str_copy(field->name, (int)sizeof(field->name), decl->name);
                field->kind = kind;
                str_copy(field->type_name, (int)sizeof(field->type_name),
                         type_name);
                field->offset = type->cells;
                field->size = size;
                type->cells += size;
                decl = decl->next;
            }
        }
        item = item->next;
    }
    return 1;
}

static int collect_dim_arrays_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if (stmt->kind == BLITZ_STMT_DIM) {
            emit_array *array = array_find(emit, stmt->name);

            if (array == 0) {
                char type_name[EMIT_NAME];
                emit_kind kind;

                if (emit->array_count >= EMIT_MAX_ARRAYS) {
                    return emit_fail(emit, stmt->pos, "too many arrays");
                }
                kind = resolve_tag(emit, stmt->tag, type_name,
                                   (int)sizeof(type_name));
                if (kind == (emit_kind)-1) {
                    return emit_fail(emit, stmt->pos, "unknown array type");
                }
                array = &emit->arrays[emit->array_count++];
                memset(array, 0, sizeof(*array));
                str_copy(array->name, (int)sizeof(array->name), stmt->name);
                lower_name("bg_arr_", stmt->name, array->pawn,
                           (int)sizeof(array->pawn));
                array->kind = kind;
                str_copy(array->type_name, (int)sizeof(array->type_name),
                         type_name);
                {
                    blitz_expr *bound = stmt->a;

                    while (bound != 0) {
                        array->dims++;
                        bound = bound->next;
                    }
                }
            }
        }
        if (!collect_dim_arrays_stmt(emit, stmt->body) ||
            !collect_dim_arrays_stmt(emit, stmt->else_body) ||
            !collect_dim_arrays_stmt(emit, stmt->default_body)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_dim_arrays_stmt(emit, case_node->body)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_arrays(blitz_emit *emit)
{
    blitz_item *item = emit->program->items;

    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT &&
            !collect_dim_arrays_stmt(emit, item->stmt)) {
            return 0;
        }
        if (item->kind == BLITZ_ITEM_FUNCTION &&
            !collect_dim_arrays_stmt(emit, item->func->body)) {
            return 0;
        }
        item = item->next;
    }
    return 1;
}

static emit_label *label_find(blitz_emit *emit, const char *name)
{
    int i;

    if (name == 0) {
        return 0;
    }
    for (i = 0; i < emit->label_count; i++) {
        if (blitz_name_eq(emit->labels[i].name, name)) {
            return &emit->labels[i];
        }
    }
    return 0;
}

static void function_label_key(const emit_func *func, const char *name,
                               char *out, int capacity)
{
    str_copy(out, capacity, func != 0 ? func->name : "");
    str_append(out, capacity, ":");
    str_append(out, capacity, name != 0 ? name : "");
}

static emit_label *flow_label_find(blitz_emit *emit, const char *name)
{
    char key[EMIT_NAME];

    if (emit->current_func == 0) {
        return label_find(emit, name);
    }
    function_label_key(emit->current_func, name, key, (int)sizeof(key));
    return label_find(emit, key);
}

static int add_label(blitz_emit *emit, const char *name, int data_index,
                     blitz_pos pos)
{
    emit_label *label;

    if (label_find(emit, name) != 0) {
        return emit_fail(emit, pos, "duplicate label");
    }
    if (emit->label_count >= EMIT_MAX_LABELS) {
        return emit_fail(emit, pos, "too many labels");
    }
        label = &emit->labels[emit->label_count++];
    str_copy(label->name, (int)sizeof(label->name), name);
    label->data_index = data_index;
    return 1;
}

static emit_iterator *iterator_find(blitz_emit *emit, blitz_stmt *stmt)
{
    int i;

    for (i = 0; i < emit->iterator_count; i++) {
        if (emit->iterators[i].stmt == stmt) {
            return &emit->iterators[i];
        }
    }
    return 0;
}

static emit_select_temp *select_find(blitz_emit *emit, blitz_stmt *stmt)
{
    int i;

    for (i = 0; i < emit->select_count; i++) {
        if (emit->selects[i].stmt == stmt) {
            return &emit->selects[i];
        }
    }
    return 0;
}

static int register_select(blitz_emit *emit, blitz_stmt *stmt)
{
    emit_select_temp *selected;
    char type_name[EMIT_NAME];
    char number[16];
    emit_kind kind = kind_from_expr(emit, stmt->a, type_name,
                                    (int)sizeof(type_name));

    if (kind == (emit_kind)-1 || kind == EMIT_OBJECT || kind == EMIT_VOID) {
        return emit_fail(emit, stmt->pos, "Select requires a scalar expression");
    }
    if (select_find(emit, stmt) != 0) {
        return 1;
    }
    if (emit->select_count >= EMIT_MAX_SELECTS) {
        return emit_fail(emit, stmt->pos, "too many Select statements");
    }
    selected = &emit->selects[emit->select_count++];
    selected->stmt = stmt;
    selected->kind = kind;
    str_copy(selected->temp, (int)sizeof(selected->temp), "sel");
    str_from_int(number, (int)sizeof(number), emit->select_count);
    str_append(selected->temp, (int)sizeof(selected->temp), number);
    if (!scope_add(emit, emit->scope, selected->temp, kind, type_name, 0,
                   stmt->pos)) {
        return 0;
    }
    {
        emit_var *var = scope_find(emit->scope, selected->temp);

        if (var == 0) {
            return emit_fail(emit, stmt->pos, "cannot allocate Select temporary");
        }
        str_copy(selected->temp, (int)sizeof(selected->temp), var->pawn);
    }
    return 1;
}

static int register_iterator(blitz_emit *emit, blitz_stmt *stmt,
                             const char *type_name)
{
    emit_iterator *iterator;
    char name[EMIT_NAME];

    if (iterator_find(emit, stmt) != 0) {
        return 1;
    }
    if (emit->iterator_count >= EMIT_MAX_ITERATORS) {
        return emit_fail(emit, stmt->pos, "too many For Each loops");
    }
    iterator = &emit->iterators[emit->iterator_count++];
    iterator->stmt = stmt;
    {
        char number[16];
        emit_var *var;

        str_copy(name, (int)sizeof(name), "it");
        str_from_int(number, (int)sizeof(number), emit->iterator_count);
        str_append(name, (int)sizeof(name), number);
        if (!scope_add(emit, emit->scope, name, EMIT_OBJECT, type_name, 0,
                       stmt->pos)) {
            return 0;
        }
        var = scope_find(emit->scope, name);
        if (var == 0) {
            return emit_fail(emit, stmt->pos, "cannot allocate For Each iterator");
        }
        str_copy(iterator->it, (int)sizeof(iterator->it), var->pawn);
        str_copy(name, (int)sizeof(name), iterator->it);
        str_append(name, (int)sizeof(name), "n");
        if (!scope_add(emit, emit->scope, name, EMIT_OBJECT, type_name, 0,
                       stmt->pos)) {
            return 0;
        }
        var = scope_find(emit->scope, name);
        if (var == 0) {
            return emit_fail(emit, stmt->pos, "cannot allocate For Each iterator");
        }
        str_copy(iterator->next, (int)sizeof(iterator->next), var->pawn);
    }
    return 1;
}

static int collect_data_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if (stmt->kind == BLITZ_STMT_LABEL) {
            if (!add_label(emit, stmt->name, emit->data_count, stmt->pos)) {
                return 0;
            }
        } else if (stmt->kind == BLITZ_STMT_DATA) {
            blitz_expr *value = stmt->a;

            while (value != 0) {
                emit_kind kind = expr_kind(value);

                if (!collect_expr(emit, value)) {
                    return 0;
                }
                if (emit->data_count >= EMIT_MAX_DATA) {
                    return emit_fail(emit, stmt->pos, "too many Data values");
                }
                emit->data[emit->data_count].kind = kind;
                emit->data[emit->data_count].value = value;
                emit->data_count++;
                value = value->next;
            }
        }
        if (!collect_data_stmt(emit, stmt->body) ||
            !collect_data_stmt(emit, stmt->else_body) ||
            !collect_data_stmt(emit, stmt->default_body)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_data_stmt(emit, case_node->body)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_data(blitz_emit *emit)
{
    blitz_item *item = emit->program->items;

    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            blitz_stmt *stmt;

            if (!collect_data_stmt(emit, item->stmt)) {
                return 0;
            }
            for (stmt = item->stmt; stmt != 0; stmt = stmt->next) {
                if (emit->main_flat_count < (int)B3D_ARRAY_COUNT(emit->main_flat)) {
                    emit->main_flat[emit->main_flat_count++] = stmt;
                }
                if (stmt->kind == BLITZ_STMT_GOSUB) {
                    emit->main_has_gosub = 1;
                }
            }
        }
        item = item->next;
    }
    return 1;
}

static emit_gosub_site *gosub_site_find(blitz_emit *emit, blitz_stmt *stmt)
{
    int i;

    for (i = 0; i < emit->gosub_site_count; i++) {
        if (emit->gosub_sites[i].stmt == stmt) {
            return &emit->gosub_sites[i];
        }
    }
    return 0;
}

static int collect_gosub_sites_stmt(blitz_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if (stmt->kind == BLITZ_STMT_GOSUB) {
            emit_gosub_site *site;
            char number[16];

            if (emit->gosub_site_count >= (int)B3D_ARRAY_COUNT(emit->gosub_sites)) {
                return emit_fail(emit, stmt->pos, "too many Gosub sites");
            }
            site = &emit->gosub_sites[emit->gosub_site_count];
            site->stmt = stmt;
            site->id = emit->gosub_site_count;
            str_copy(site->label, (int)sizeof(site->label), "bl_ret_");
            str_from_int(number, (int)sizeof(number), site->id);
            str_append(site->label, (int)sizeof(site->label), number);
            emit->gosub_site_count++;
        }
        if (!collect_gosub_sites_stmt(emit, stmt->body) ||
            !collect_gosub_sites_stmt(emit, stmt->else_body) ||
            !collect_gosub_sites_stmt(emit, stmt->default_body)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_gosub_sites_stmt(emit, case_node->body)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_gosub_sites(blitz_emit *emit)
{
    blitz_item *item = emit->program->items;

    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!collect_gosub_sites_stmt(emit, item->stmt)) {
                return 0;
            }
        }
        item = item->next;
    }
    return 1;
}

static int collect_function_labels_stmt(blitz_emit *emit, emit_func *func,
                                        blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if (stmt->kind == BLITZ_STMT_LABEL && stmt->name != 0) {
            char key[EMIT_NAME];

            function_label_key(func, stmt->name, key, (int)sizeof(key));
            if (!add_label(emit, key, 0, stmt->pos)) {
                return 0;
            }
        }
        if (!collect_function_labels_stmt(emit, func, stmt->body) ||
            !collect_function_labels_stmt(emit, func, stmt->else_body) ||
            !collect_function_labels_stmt(emit, func, stmt->default_body)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_function_labels_stmt(emit, func, case_node->body)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_function_labels(blitz_emit *emit)
{
    int i;

    for (i = 0; i < emit->func_count; i++) {
        if (!collect_function_labels_stmt(emit, &emit->funcs_table[i],
                                          emit->funcs_table[i].ast->body)) {
            return 0;
        }
    }
    return 1;
}

static void mark_flow_label(blitz_emit *emit, const char *name, int function)
{
    char key[EMIT_NAME];
    emit_label *label;

    if (function) {
        function_label_key(emit->current_func, name, key, (int)sizeof(key));
        label = label_find(emit, key);
    } else {
        label = label_find(emit, name);
    }
    if (label != 0) {
        label->used = 1;
    }
}

static int mark_flow_labels_stmt(blitz_emit *emit, blitz_stmt *stmt,
                                 int function)
{
    while (stmt != 0) {
        blitz_case *case_node;

        if ((stmt->kind == BLITZ_STMT_GOTO ||
             stmt->kind == BLITZ_STMT_GOSUB) && stmt->name != 0) {
            mark_flow_label(emit, stmt->name, function);
        }
        if (!mark_flow_labels_stmt(emit, stmt->body, function) ||
            !mark_flow_labels_stmt(emit, stmt->else_body, function) ||
            !mark_flow_labels_stmt(emit, stmt->default_body, function)) {
            return 0;
        }
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!mark_flow_labels_stmt(emit, case_node->body, function)) {
                return 0;
            }
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static void mark_flow_labels(blitz_emit *emit)
{
    blitz_item *item = emit->program->items;
    int i;

    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            (void)mark_flow_labels_stmt(emit, item->stmt, 0);
        }
        item = item->next;
    }
    for (i = 0; i < emit->func_count; i++) {
        emit->current_func = &emit->funcs_table[i];
        (void)mark_flow_labels_stmt(emit, emit->funcs_table[i].ast->body, 1);
    }
    emit->current_func = 0;
}

static int collect_globals_and_functions(blitz_emit *emit)
{
    blitz_item *item;

    if (!collect_types(emit)) {
        return 0;
    }
    if (!collect_arrays(emit)) {
        return 0;
    }
    if (!collect_data(emit)) {
        return 0;
    }
    item = emit->program->items;

    while (item != 0) {
        if (item->kind == BLITZ_ITEM_VAR && item->var->kind == BLITZ_DECL_GLOBAL) {
            if (!global_add(emit, item->var)) {
                return 0;
            }
            if (emit->global_decl_count >= EMIT_MAX_GLOBALS) {
                return emit_fail(emit, item->var->pos, "too many globals");
            }
            emit->global_decls[emit->global_decl_count++] = item->var;
        } else if (item->kind == BLITZ_ITEM_FUNCTION) {
            emit_func *func;
            char ret_type_name[EMIT_NAME];
            emit_kind ret = resolve_tag(emit, item->func->tag, ret_type_name,
                                        (int)sizeof(ret_type_name));

            if (ret == (emit_kind)-1) {
                return emit_fail(emit, item->func->pos, "unknown return type");
            }
            if (func_find(emit, item->func->name) != 0) {
                return emit_fail(emit, item->func->pos, "duplicate function");
            }
            if (emit->func_count >= EMIT_MAX_FUNCS) {
                return emit_fail(emit, item->func->pos, "too many functions");
            }
            func = &emit->funcs_table[emit->func_count++];
            memset(func, 0, sizeof(*func));
            str_copy(func->name, (int)sizeof(func->name), item->func->name);
            lower_name("bf_", item->func->name, func->pawn,
                       (int)sizeof(func->pawn));
            func->ast = item->func;
            func->ret = ret;
            str_copy(func->ret_type_name, (int)sizeof(func->ret_type_name),
                     ret_type_name);
        }
        item = item->next;
    }
    if (!collect_gosub_sites(emit) || !collect_function_labels(emit)) {
        return 0;
    }
    mark_flow_labels(emit);
    return 1;
}

static int emit_global_inits(blitz_emit *emit)
{
    int i;

    for (i = 0; i < emit->global_decl_count; i++) {
        blitz_var_decl *decl = emit->global_decls[i];

        if (decl->init != 0) {
            blitz_expr target;

            memset(&target, 0, sizeof(target));
            target.kind = BLITZ_EXPR_VAR;
            target.pos = decl->pos;
            target.name = decl->name;
            if (!emit_assignment(emit, &target, decl->init)) {
                return 0;
            }
        }
    }
    return 1;
}

static int emit_main(blitz_emit *emit)
{
    blitz_item *item = emit->program->items;

    memset(&emit->main_scope, 0, sizeof(emit->main_scope));
    emit->scope = &emit->main_scope;
    emit->current_func = 0;
    emit->current_return = EMIT_VOID;
    emit->current_cleanup = 0;
    emit->indent = 0;

    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!collect_local_decls(emit, item->stmt)) {
                return 0;
            }
        }
        item = item->next;
    }
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!collect_stmt(emit, item->stmt)) {
                return 0;
            }
        }
        item = item->next;
    }

    emit->out = emit->main_body;
    emit->indent = 1;
    if (!emit_local_vector_inits(emit, &emit->main_scope)) {
        return 0;
    }
    if (!emit_global_inits(emit)) {
        return 0;
    }
    emit->inline_gosub = emit->main_has_gosub;
    if (emit->inline_gosub) {
        if (!out_indent(emit) || !out_puts(&emit->out, "bl__sp = 0\n")) {
            return 0;
        }
    }
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!emit_stmt_list(emit, item->stmt)) {
                return 0;
            }
        }
        item = item->next;
    }
    if (emit->inline_gosub) {
        if (!out_indent(emit) || !out_puts(&emit->out, "bl__gosub_end:\n")) {
            return 0;
        }
        emit->inline_gosub = 0;
    }
    if (!emit_cleanup(emit, &emit->main_scope)) {
        return 0;
    }
    emit->main_body = emit->out;
    out_init(&emit->out, emit);
    emit->scope = 0;
    return 1;
}

static int write_native_declarations(blitz_emit *emit)
{
    static const char *decls[] = {
        "native bb_str_new(const text[]);\n",
        "native bb_str_load(handle);\n",
        "native bb_str_store(old_handle, new_handle);\n",
        "native bb_str_release(handle);\n",
        "native bb_float_to_int(Float:value);\n",
        "native Float:bb_float_sgn(Float:value);\n",
        "native Float:bb_float_mod(Float:left, Float:right);\n",
        "native bb_str_concat(left, right);\n",
        "native bb_str_compare(left, right);\n",
        "native bb_str_from_int(value);\n",
        "native bb_str_from_float(Float:value);\n",
        "native bb_str_to_int(handle);\n",
        "native Float:bb_str_to_float(handle);\n",
        "native bb_gosub_overflow();\n",
        "native bb_obj_register_field(type_id, offset, kind, size);\n",
        "native bb_obj_new(type_id);\n",
        "native bb_obj_load(handle);\n",
        "native bb_obj_store(old_handle, new_handle);\n",
        "native bb_obj_release(handle);\n",
        "native bb_obj_delete(handle);\n",
        "native bb_obj_delete_each(type_id);\n",
        "native bb_obj_first(type_id);\n",
        "native bb_obj_last(type_id);\n",
        "native bb_obj_after(handle);\n",
        "native bb_obj_before(handle);\n",
        "native bb_obj_cast(type_id, handle);\n",
        "native bb_obj_handle(handle);\n",
        "native bb_obj_equal(left, right);\n",
        "native bb_obj_insert(object, reference, after);\n",
        "native bb_obj_get_int(base, offset);\n",
        "native Float:bb_obj_get_float(base, offset);\n",
        "native bb_obj_get_string(base, offset);\n",
        "native bb_obj_get_object(base, offset);\n",
        "native bb_obj_set_int(base, offset, value);\n",
        "native bb_obj_set_float(base, offset, Float:value);\n",
        "native bb_obj_set_string(base, offset, value);\n",
        "native bb_obj_set_object(base, offset, value);\n",
        "native bb_obj_get_vec_int(base, offset, index);\n",
        "native Float:bb_obj_get_vec_float(base, offset, index);\n",
        "native bb_obj_get_vec_string(base, offset, index);\n",
        "native bb_obj_get_vec_object(base, offset, index);\n",
        "native bb_obj_set_vec_int(base, offset, index, value);\n",
        "native bb_obj_set_vec_float(base, offset, index, Float:value);\n",
        "native bb_obj_set_vec_string(base, offset, index, value);\n",
        "native bb_obj_set_vec_object(base, offset, index, value);\n",
        "native bb_array_dim(handle, kind, dims, s0, s1, s2, s3, s4, s5, s6, s7);\n",
        "native bb_array_free(handle);\n",
        "native bb_array_get_int(handle, i0, i1, i2, i3, i4, i5, i6, i7);\n",
        "native Float:bb_array_get_float(handle, i0, i1, i2, i3, i4, i5, i6, i7);\n",
        "native bb_array_get_string(handle, i0, i1, i2, i3, i4, i5, i6, i7);\n",
        "native bb_array_get_object(handle, i0, i1, i2, i3, i4, i5, i6, i7);\n",
        "native bb_array_set_int(handle, i0, i1, i2, i3, i4, i5, i6, i7, value);\n",
        "native bb_array_set_float(handle, i0, i1, i2, i3, i4, i5, i6, i7, Float:value);\n",
        "native bb_array_set_string(handle, i0, i1, i2, i3, i4, i5, i6, i7, value);\n",
        "native bb_array_set_object(handle, i0, i1, i2, i3, i4, i5, i6, i7, value);\n",
        "native bb_data_add_int(value);\n",
        "native bb_data_add_float(Float:value);\n",
        "native bb_data_add_string(handle);\n",
        "native bb_data_read_int();\n",
        "native Float:bb_data_read_float();\n",
        "native bb_data_read_string();\n",
        "native bb_data_restore(index);\n",
        0
    };
    int i;

    for (i = 0; decls[i] != 0; i++) {
        if (!out_puts(&emit->out, decls[i])) {
            return 0;
        }
    }
    return out_putc(&emit->out, '\n');
}

static int write_forward(blitz_emit *emit, emit_func *func)
{
    blitz_var_decl *param;
    char pawn[EMIT_NAME];
    int first = 1;

    if (func->ret == EMIT_FLOAT) {
        out_puts(&emit->out, "forward Float:");
    } else {
        out_puts(&emit->out, "forward ");
    }
    out_puts(&emit->out, func->pawn);
    out_putc(&emit->out, '(');
    param = func->ast->params;
    while (param != 0) {
        emit_kind kind = kind_from_tag(param->tag);

        if (!first) {
            out_puts(&emit->out, ", ");
        }
        first = 0;
        if (kind == EMIT_FLOAT) {
            out_puts(&emit->out, "Float:");
        }
        lower_name("bl_", param->name, pawn, (int)sizeof(pawn));
        out_puts(&emit->out, pawn);
        param = param->next;
    }
    return out_puts(&emit->out, ");\n");
}

static int write_type_registration(blitz_emit *emit)
{
    int i;
    int j;

    for (i = 0; i < emit->type_count; i++) {
        emit_type *type = &emit->types[i];

        for (j = 0; j < type->field_count; j++) {
            int field_kind = 0;

            if (type->fields[j].kind == EMIT_FLOAT) {
                field_kind = SCRIPT_VALUE_FLOAT;
            } else if (type->fields[j].kind == EMIT_STRING) {
                field_kind = SCRIPT_VALUE_STRING;
            } else if (type->fields[j].kind == EMIT_OBJECT) {
                field_kind = SCRIPT_VALUE_OBJECT;
            }
            if (!out_indent(emit) ||
                !out_puts(&emit->out, "bb_obj_register_field(") ||
                !out_put_int(&emit->out, type->id) ||
                !out_puts(&emit->out, ", ") ||
                !out_put_int(&emit->out, type->fields[j].offset) ||
                !out_puts(&emit->out, ", ") ||
                !out_put_int(&emit->out, field_kind) ||
                !out_puts(&emit->out, ", ") ||
                !out_put_int(&emit->out, type->fields[j].size) ||
                !out_puts(&emit->out, ")\n")) {
                return 0;
            }
        }
    }
    return 1;
}

static int assemble(blitz_emit *emit)
{
    int i;

    emit->out = emit->out;
    out_init(&emit->out, emit);
    out_puts(&emit->out, "/*\n * Generated by BLITZCC");
    if (emit->source != 0) {
        out_puts(&emit->out, " from ");
        out_puts(&emit->out, emit->source);
    }
    out_puts(&emit->out, ". Do not edit.\n */\n\n#pragma rational Float\n#include <float>\n#include <steelbasic>\n#pragma dynamic 16384\n\n");
    if (!write_native_declarations(emit)) {
        return 0;
    }

    for (i = 0; i < emit->literal_count; i++) {
        out_puts(&emit->out, "new ");
        out_puts(&emit->out, emit->literals[i].pawn);
        out_puts(&emit->out, ";\n");
    }
    if (emit->literal_count != 0) {
        out_putc(&emit->out, '\n');
    }
    for (i = 0; i < emit->global_count; i++) {
        out_puts(&emit->out, "new ");
        if (emit->globals[i].kind == EMIT_FLOAT) {
            out_puts(&emit->out, "Float:");
        }
        out_puts(&emit->out, emit->globals[i].pawn);
        out_puts(&emit->out, ";\n");
    }
    for (i = 0; i < emit->array_count; i++) {
        out_puts(&emit->out, "new ");
        out_puts(&emit->out, emit->arrays[i].pawn);
        out_puts(&emit->out, ";\n");
    }
    if (emit->global_count != 0 || emit->array_count != 0) {
        out_putc(&emit->out, '\n');
    }
    for (i = 0; i < emit->func_count; i++) {
        if (!write_forward(emit, &emit->funcs_table[i])) {
            return 0;
        }
    }
    if (emit->func_count != 0) {
        out_putc(&emit->out, '\n');
    }
    for (i = 0; i < emit->funcs.len; i++) {
        out_putc(&emit->out, emit->funcs.data[i]);
    }
    out_puts(&emit->out, "main()\n{\n");
    emit->indent = 1;
    for (i = 0; i < emit->main_scope.count; i++) {
        if (emit->main_scope.vars[i].is_param) {
            continue;
        }
        if (!out_indent(emit) || !out_puts(&emit->out, "new ")) {
            return 0;
        }
        if (emit->main_scope.vars[i].kind == EMIT_FLOAT) {
            out_puts(&emit->out, "Float:");
        }
        out_puts(&emit->out, emit->main_scope.vars[i].pawn);
        out_puts(&emit->out, ";\n");
    }
    if (emit->main_has_gosub) {
        if (!out_indent(emit)) {
            return 0;
        }
        out_puts(&emit->out, "new bl__sp\n");
        if (!out_indent(emit)) {
            return 0;
        }
        out_puts(&emit->out, "new bl__stack[256]\n");
    }
    if (!write_type_registration(emit)) {
        return 0;
    }
    for (i = 0; i < emit->literal_count; i++) {
        if (!out_indent(emit) || !out_puts(&emit->out, emit->literals[i].pawn) ||
            !out_puts(&emit->out, " = bb_str_new(")) {
            return 0;
        }
        pawn_string(&emit->out, emit->literals[i].text);
        out_puts(&emit->out, ");\n");
    }
    for (i = 0; i < emit->data_count; i++) {
        emit_data_item *item = &emit->data[i];

        if (!out_indent(emit)) {
            return 0;
        }
        if (item->kind == EMIT_INT) {
            out_puts(&emit->out, "bb_data_add_int(");
            out_put_int(&emit->out, item->value->sem_int);
            out_puts(&emit->out, ")\n");
        } else if (item->kind == EMIT_FLOAT) {
            out_puts(&emit->out, "bb_data_add_float(");
            if (!emit_float_literal(emit, item->value->sem_float)) {
                return 0;
            }
            out_puts(&emit->out, ")\n");
        } else if (item->kind == EMIT_STRING) {
            out_puts(&emit->out, "bb_data_add_string(");
            if (!emit_literal_ref(emit,
                                  item->value->sem_string != 0
                                      ? item->value->sem_string
                                      : "",
                                  item->value->pos)) {
                return 0;
            }
            out_puts(&emit->out, ")\n");
        } else {
            return emit_fail(emit, item->value->pos,
                             "Data value is not a basic type");
        }
    }
    for (i = 0; i < emit->main_body.len; i++) {
        out_putc(&emit->out, emit->main_body.data[i]);
    }
    out_puts(&emit->out, "}\n");
    return !emit->out.failed;
}

blitz_emit *blitz_emit_create(void)
{
    blitz_emit *emit = (blitz_emit *)malloc(sizeof(blitz_emit));

    if (emit == 0) {
        return 0;
    }
    memset(emit, 0, sizeof(*emit));
    out_init(&emit->funcs, emit);
    out_init(&emit->main_body, emit);
    out_init(&emit->out, emit);
    return emit;
}

void blitz_emit_destroy(blitz_emit *emit)
{
    if (emit == 0) {
        return;
    }
    out_drop_alias(emit);
    out_free(&emit->funcs);
    out_free(&emit->main_body);
    out_free(&emit->out);
    free(emit);
}

int blitz_emit_program(blitz_emit *emit, blitz_program *program,
                       const char *source)
{
    int i;

    if (emit == 0 || program == 0) {
        return 0;
    }
    emit->program = program;
    emit->source = source != 0 ? source : "<memory>";
    emit->failed = 0;
    emit->error[0] = '\0';
    emit->error_pos.file = source;
    emit->error_pos.line = 0;
    emit->error_pos.column = 0;
    emit->global_count = 0;
    emit->global_decl_count = 0;
    emit->func_count = 0;
    emit->type_count = 0;
    emit->array_count = 0;
    emit->data_count = 0;
    emit->label_count = 0;
    emit->main_flat_count = 0;
    emit->main_has_gosub = 0;
    emit->flow_state_machine = 0;
    emit->current_segment_next = 0;
    emit->iterator_count = 0;
    emit->select_count = 0;
    emit->gosub_site_count = 0;
    emit->inline_gosub = 0;
    emit->literal_count = 0;
    memset(&emit->main_scope, 0, sizeof(emit->main_scope));
    emit->scope = 0;
    emit->current_func = 0;

    out_drop_alias(emit);
    out_free(&emit->funcs);
    out_free(&emit->main_body);
    out_free(&emit->out);
    out_init(&emit->funcs, emit);
    out_init(&emit->main_body, emit);
    out_init(&emit->out, emit);

    if (!collect_globals_and_functions(emit)) {
        goto fail;
    }
    for (i = 0; i < emit->func_count; i++) {
        if (!emit_function(emit, &emit->funcs_table[i])) {
            goto fail;
        }
    }
    if (!emit_main(emit)) {
        goto fail;
    }
    if (!assemble(emit)) {
        goto fail;
    }
    emit->error[0] = '\0';
    return !emit->failed;

fail:
    out_drop_alias(emit);
    return 0;
}

const char *blitz_emit_output(const blitz_emit *emit)
{
    if (emit == 0 || emit->out.data == 0) {
        return "";
    }
    return emit->out.data;
}

const char *blitz_emit_error(const blitz_emit *emit)
{
    return emit != 0 ? emit->error : "emitter error";
}

const blitz_pos *blitz_emit_error_pos(const blitz_emit *emit)
{
    return emit != 0 ? &emit->error_pos : 0;
}
