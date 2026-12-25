/*
 * blitz_lua_emit.c - SteelBasic to Lua 5.1 source emitter.
 *
 * The front end supplies a semantically checked AST. This emitter keeps the
 * strict compile-time typing intact and emits Lua code that uses a small
 * private runtime helper module (__sb_*) for the cases where Lua's native
 * number/object behavior differs from the historical SteelBasic semantics.
 */

#include "blitz/blitz_lua_emit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blitz/blitz_binding.h"
#include "blitz/blitz_builtin.h"
#include "blitz/blitz_sem.h"
#include "core/str.h"

#define LUA_EMIT_MAX_GLOBALS 2048
#define LUA_EMIT_MAX_LOCALS 2048
#define LUA_EMIT_MAX_FUNCS 512
#define LUA_EMIT_MAX_TYPES 64
#define LUA_EMIT_MAX_FIELDS 64
#define LUA_EMIT_MAX_ARRAYS 256
#define LUA_EMIT_MAX_DATA 8192
#define LUA_EMIT_MAX_LABELS 512
#define LUA_EMIT_MAX_SELECTS 256
#define LUA_EMIT_MAX_REFS 512
#define LUA_EMIT_NAME 96
#define LUA_EMIT_ERROR 256
#define LUA_EMIT_BUF_INIT 2048

typedef enum {
    LK_VOID = 0,
    LK_INT,
    LK_FLOAT,
    LK_STRING,
    LK_OBJECT,
    LK_POINTER,
    LK_NULL
} lua_kind;

typedef struct {
    char name[LUA_EMIT_NAME];
    lua_kind kind;
    char type_name[LUA_EMIT_NAME];
    int offset;
    int size;
} lua_field;

typedef struct {
    char name[LUA_EMIT_NAME];
    char lua_name[LUA_EMIT_NAME];
    int id;
    blitz_type *ast;
    lua_field fields[LUA_EMIT_MAX_FIELDS];
    int field_count;
    int cells;
} lua_type;

typedef struct {
    char name[LUA_EMIT_NAME];
    char lua_name[LUA_EMIT_NAME];
    lua_kind kind;
    char type_name[LUA_EMIT_NAME];
    int is_param;
    int is_vector;
    int vector_size;
} lua_var;

typedef struct {
    lua_var vars[LUA_EMIT_MAX_LOCALS];
    int count;
} lua_scope;

typedef struct {
    char name[LUA_EMIT_NAME];
    char lua_name[LUA_EMIT_NAME];
    blitz_func *ast;
    lua_kind ret;
    char ret_type_name[LUA_EMIT_NAME];
} lua_func;

typedef struct {
    char name[LUA_EMIT_NAME];
    char lua_name[LUA_EMIT_NAME];
    lua_kind kind;
    char type_name[LUA_EMIT_NAME];
    int dims;
} lua_array;

typedef struct {
    lua_kind kind;
    blitz_expr *value;
} lua_data_item;

typedef struct {
    char name[LUA_EMIT_NAME * 2];
    int data_index;
} lua_label;

typedef struct {
    char *data;
    int len;
    int capacity;
    int failed;
} lua_out;

typedef struct {
    int id;
    lua_kind kind;
} lua_select;

struct blitz_lua_emit {
    lua_out funcs;
    lua_out body;
    lua_out out;

    lua_type types[LUA_EMIT_MAX_TYPES];
    int type_count;

    lua_func funcs_table[LUA_EMIT_MAX_FUNCS];
    int func_count;

    lua_array arrays[LUA_EMIT_MAX_ARRAYS];
    int array_count;

    lua_data_item data[LUA_EMIT_MAX_DATA];
    int data_count;

    lua_label labels[LUA_EMIT_MAX_LABELS];
    int label_count;

    lua_var globals[LUA_EMIT_MAX_GLOBALS];
    int global_count;
    blitz_var_decl *global_decls[LUA_EMIT_MAX_GLOBALS];
    int global_decl_count;

    lua_scope main_scope;
    lua_scope *scope;
    lua_func *current_func;
    lua_kind current_return;
    char current_return_type[LUA_EMIT_NAME];
    int indent;
    int next_temp;

    blitz_program *program;
    const char *source;
    int failed;
    char error[LUA_EMIT_ERROR];
    blitz_pos error_pos;
};

static int emit_expr(blitz_lua_emit *emit, blitz_expr *expr);
static int emit_unary(blitz_lua_emit *emit, blitz_expr *expr);
static int emit_value_as(blitz_lua_emit *emit, blitz_expr *expr, lua_kind target);
static int emit_object_value(blitz_lua_emit *emit, blitz_expr *expr);
static int emit_stmt(blitz_lua_emit *emit, blitz_stmt *stmt);
static int emit_stmt_list(blitz_lua_emit *emit, blitz_stmt *stmt);
static int emit_local_decls_walk(blitz_lua_emit *emit, blitz_stmt *stmt);
static int collect_expr_locals(blitz_lua_emit *emit, blitz_expr *expr);
static lua_type *type_find(blitz_lua_emit *emit, const char *name);
static lua_field *field_find(lua_type *type, const char *name);
static lua_var *var_find(blitz_lua_emit *emit, const char *name);
static lua_array *array_find(blitz_lua_emit *emit, const char *name);
static lua_func *func_find(blitz_lua_emit *emit, const char *name);
static lua_label *label_find(blitz_lua_emit *emit, const char *name);

static void out_init(lua_out *buf)
{
    buf->data = 0;
    buf->len = 0;
    buf->capacity = 0;
    buf->failed = 0;
}

static void out_free(lua_out *buf)
{
    free(buf->data);
    out_init(buf);
}

static void out_reset(lua_out *buf)
{
    buf->len = 0;
    buf->failed = 0;
    if (buf->data != 0)
        buf->data[0] = '\0';
}

static int out_reserve(lua_out *buf, int extra)
{
    int needed;
    int capacity;
    char *data;

    if (buf->failed)
        return 0;
    needed = buf->len + extra + 1;
    if (needed <= buf->capacity)
        return 1;
    capacity = buf->capacity > 0 ? buf->capacity : LUA_EMIT_BUF_INIT;
    while (capacity < needed)
        capacity *= 2;
    data = (char *)realloc(buf->data, (size_t)capacity);
    if (data == 0) {
        buf->failed = 1;
        return 0;
    }
    buf->data = data;
    buf->capacity = capacity;
    return 1;
}

static int out_write(lua_out *buf, const char *text, int length)
{
    if (length <= 0)
        return 1;
    if (!out_reserve(buf, length))
        return 0;
    memcpy(buf->data + buf->len, text, (size_t)length);
    buf->len += length;
    buf->data[buf->len] = '\0';
    return 1;
}

static int out_puts(lua_out *buf, const char *text)
{
    return out_write(buf, text != 0 ? text : "", (int)strlen(text != 0 ? text : ""));
}

static int out_putc(lua_out *buf, char c)
{
    return out_write(buf, &c, 1);
}

static int out_put_int(lua_out *buf, int value)
{
    char text[32];
    sprintf(text, "%d", value);
    return out_puts(buf, text);
}

static int emit_indent(blitz_lua_emit *emit)
{
    int i;
    for (i = 0; i < emit->indent; i++) {
        if (!out_puts(&emit->out, "  "))
            return 0;
    }
    return 1;
}

static int emit_fail(blitz_lua_emit *emit, blitz_pos pos, const char *message)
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

    for (j = 0; j < prefix_length && i < capacity - 1; j++)
        out[i++] = prefix[j];
    if (name != 0) {
        for (j = 0; name[j] != '\0' && i < capacity - 1; j++) {
            int c = (unsigned char)name[j];
            if (c >= 'A' && c <= 'Z')
                c = c - 'A' + 'a';
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')
                out[i++] = (char)c;
            else
                out[i++] = '_';
        }
    }
    if (i == prefix_length && i < capacity - 1)
        out[i++] = 'x';
    out[i] = '\0';
}

static lua_kind kind_from_tag(blitz_lua_emit *emit, const char *tag,
                              char *type_name, int capacity)
{
    type_name[0] = '\0';
    if (tag == 0 || tag[0] == '\0' || (tag[0] == '%' && tag[1] == '\0'))
        return LK_INT;
    if (tag[0] == '#' && tag[1] == '\0')
        return LK_FLOAT;
    if (tag[0] == '$' && tag[1] == '\0')
        return LK_STRING;
    if (blitz_api_is_opaque_type(tag) || blitz_api_is_raw_type(tag)) {
        str_copy(type_name, capacity, tag);
        return LK_POINTER;
    }
    if (type_find(emit, tag) != 0) {
        str_copy(type_name, capacity, tag);
        return LK_OBJECT;
    }
    return (lua_kind)-1;
}

static lua_kind expr_kind(const blitz_expr *expr)
{
    const char *name;

    if (expr == 0 || expr->sem_type == 0)
        return LK_OBJECT;
    name = blitz_sem_expr_type_name(expr);
    if (str_eq(name, "Int"))
        return LK_INT;
    if (str_eq(name, "Float"))
        return LK_FLOAT;
    if (str_eq(name, "String"))
        return LK_STRING;
    if (str_eq(name, "Void"))
        return LK_VOID;
    if (str_eq(name, "Null"))
        return LK_NULL;
    if (blitz_api_is_opaque_type(name) || blitz_api_is_raw_type(name))
        return LK_POINTER;
    return LK_OBJECT;
}

static const char *default_lua_for_kind(lua_kind kind)
{
    switch (kind) {
    case LK_FLOAT:
        return "0.0";
    case LK_STRING:
        return "\"\"";
    case LK_OBJECT:
    case LK_POINTER:
    case LK_NULL:
        return "nil";
    default:
        return "0";
    }
}

static int kind_code(lua_kind kind)
{
    switch (kind) {
    case LK_FLOAT: return 1;
    case LK_STRING: return 2;
    case LK_OBJECT: return 3;
    case LK_POINTER:
    case LK_NULL: return 4;
    default: return 0;
    }
}

static lua_type *type_find(blitz_lua_emit *emit, const char *name)
{
    int i;
    if (name == 0)
        return 0;
    for (i = 0; i < emit->type_count; i++) {
        if (blitz_name_eq(emit->types[i].name, name))
            return &emit->types[i];
    }
    return 0;
}

static lua_type *expr_type_find(blitz_lua_emit *emit, const blitz_expr *expr)
{
    return type_find(emit, blitz_sem_expr_type_name(expr));
}

static lua_field *field_find(lua_type *type, const char *name)
{
    int i;
    if (type == 0)
        return 0;
    for (i = 0; i < type->field_count; i++) {
        if (blitz_name_eq(type->fields[i].name, name))
            return &type->fields[i];
    }
    return 0;
}

static lua_var *scope_find(lua_scope *scope, const char *name)
{
    int i;
    if (scope == 0)
        return 0;
    for (i = 0; i < scope->count; i++) {
        if (blitz_name_eq(scope->vars[i].name, name))
            return &scope->vars[i];
    }
    return 0;
}

static lua_var *global_find(blitz_lua_emit *emit, const char *name)
{
    int i;
    for (i = 0; i < emit->global_count; i++) {
        if (blitz_name_eq(emit->globals[i].name, name))
            return &emit->globals[i];
    }
    return 0;
}

static lua_var *var_find(blitz_lua_emit *emit, const char *name)
{
    lua_var *var = scope_find(emit->scope, name);
    if (var == 0)
        var = global_find(emit, name);
    return var;
}

static int scope_add(blitz_lua_emit *emit, lua_scope *scope, const char *name,
                     lua_kind kind, const char *type_name, int is_param,
                     blitz_pos pos)
{
    lua_var *var;
    if (scope_find(scope, name) != 0)
        return 1;
    if (scope->count >= LUA_EMIT_MAX_LOCALS)
        return emit_fail(emit, pos, "too many local variables");
    var = &scope->vars[scope->count++];
    memset(var, 0, sizeof(*var));
    str_copy(var->name, (int)sizeof(var->name), name);
    lower_name("bl_", name, var->lua_name, (int)sizeof(var->lua_name));
    var->kind = kind;
    if (type_name != 0)
        str_copy(var->type_name, (int)sizeof(var->type_name), type_name);
    var->is_param = is_param;
    return 1;
}

static int global_add(blitz_lua_emit *emit, blitz_var_decl *decl)
{
    char type_name[LUA_EMIT_NAME];
    lua_kind kind;
    lua_var *var;

    kind = kind_from_tag(emit, decl->tag, type_name, (int)sizeof(type_name));
    if (kind == (lua_kind)-1)
        return emit_fail(emit, decl->pos, "unknown custom type");
    if (global_find(emit, decl->name) != 0)
        return emit_fail(emit, decl->pos, "duplicate global variable");
    if (emit->global_count >= LUA_EMIT_MAX_GLOBALS)
        return emit_fail(emit, decl->pos, "too many global variables");
    var = &emit->globals[emit->global_count++];
    memset(var, 0, sizeof(*var));
    str_copy(var->name, (int)sizeof(var->name), decl->name);
    lower_name("bg_", decl->name, var->lua_name, (int)sizeof(var->lua_name));
    var->kind = kind;
    str_copy(var->type_name, (int)sizeof(var->type_name), type_name);
    if (decl->is_vector) {
        if (decl->bounds == 0 || !decl->bounds->sem_const ||
            decl->bounds->sem_int <= 0 || decl->bounds->next != 0)
            return emit_fail(emit, decl->pos,
                             "global vector size must be a positive constant");
        var->is_vector = 1;
        var->vector_size = decl->bounds->sem_int;
    }
    return 1;
}

static lua_func *func_find(blitz_lua_emit *emit, const char *name)
{
    int i;
    for (i = 0; i < emit->func_count; i++) {
        if (blitz_name_eq(emit->funcs_table[i].name, name))
            return &emit->funcs_table[i];
    }
    return 0;
}

static lua_array *array_find(blitz_lua_emit *emit, const char *name)
{
    int i;
    for (i = 0; i < emit->array_count; i++) {
        if (blitz_name_eq(emit->arrays[i].name, name))
            return &emit->arrays[i];
    }
    return 0;
}

static lua_label *label_find(blitz_lua_emit *emit, const char *name)
{
    int i;
    if (name == 0)
        return 0;
    for (i = 0; i < emit->label_count; i++) {
        if (blitz_name_eq(emit->labels[i].name, name))
            return &emit->labels[i];
    }
    return 0;
}

static int add_label(blitz_lua_emit *emit, const char *name, int data_index,
                     blitz_pos pos)
{
    lua_label *label;
    if (label_find(emit, name) != 0)
        return emit_fail(emit, pos, "duplicate label");
    if (emit->label_count >= LUA_EMIT_MAX_LABELS)
        return emit_fail(emit, pos, "too many labels");
    label = &emit->labels[emit->label_count++];
    str_copy(label->name, (int)sizeof(label->name), name);
    label->data_index = data_index;
    return 1;
}

/* ---- output helpers ---------------------------------------------------- */

static int emit_lua_string_len(blitz_lua_emit *emit, const char *text, int length)
{
    int i;
    if (!out_putc(&emit->out, '"'))
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '"') {
            if (!out_puts(&emit->out, "\\\""))
                return 0;
        } else if (c == '\\') {
            if (!out_puts(&emit->out, "\\\\"))
                return 0;
        } else if (c == '\n') {
            if (!out_puts(&emit->out, "\\n"))
                return 0;
        } else if (c == '\r') {
            if (!out_puts(&emit->out, "\\r"))
                return 0;
        } else if (c == '\t') {
            if (!out_puts(&emit->out, "\\t"))
                return 0;
        } else if (c < 32 || c >= 127) {
            char buf[8];
            sprintf(buf, "\\%03u", (unsigned)c);
            if (!out_puts(&emit->out, buf))
                return 0;
        } else {
            if (!out_putc(&emit->out, (char)c))
                return 0;
        }
    }
    return out_putc(&emit->out, '"');
}

static int emit_lua_string(blitz_lua_emit *emit, const char *text)
{
    return emit_lua_string_len(emit, text != 0 ? text : "",
                               (int)strlen(text != 0 ? text : ""));
}

static unsigned int lua_float_bits(float value)
{
    union {
        float f;
        unsigned int u;
    } convert;
    convert.f = value;
    return convert.u;
}

static int emit_float_literal(blitz_lua_emit *emit, float value)
{
    char text[80];
    if (!(value == value) || value > 3.4028234e38f || value < -3.4028234e38f) {
        if (!out_puts(&emit->out, "__sb_ffrombits("))
            return 0;
        if (!out_put_int(&emit->out, (int)lua_float_bits(value)))
            return 0;
        return out_putc(&emit->out, ')');
    }
    sprintf(text, "%.17g", (double)value);
    if (!out_putc(&emit->out, '('))
        return 0;
    if (!out_puts(&emit->out, text))
        return 0;
    return out_putc(&emit->out, ')');
}

static int emit_const(blitz_lua_emit *emit, blitz_expr *expr, lua_kind kind)
{
    if (kind == LK_INT) {
        if (!out_putc(&emit->out, '('))
            return 0;
        if (!out_put_int(&emit->out, expr->sem_int))
            return 0;
        return out_putc(&emit->out, ')');
    }
    if (kind == LK_FLOAT)
        return emit_float_literal(emit, (float)expr->sem_float);
    if (kind == LK_STRING)
        return emit_lua_string(emit, expr->sem_string != 0 ? expr->sem_string : "");
    if (kind == LK_NULL)
        return out_puts(&emit->out, "nil");
    return emit_fail(emit, expr->pos, "unsupported constant type");
}

/* ---- expression helpers ------------------------------------------------ */

static int emit_float_expr(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind kind;
    if (expr == 0)
        return emit_fail(emit, emit->error_pos, "missing expression");
    kind = expr_kind(expr);
    if (kind == LK_FLOAT)
        return emit_expr(emit, expr);
    if (kind == LK_NULL)
        return out_puts(&emit->out, "0.0");
    if (kind == LK_INT) {
        if (expr->sem_const)
            return emit_float_literal(emit, (float)expr->sem_int);
        if (!out_puts(&emit->out, "__sb_itof("))
            return 0;
        if (!emit_expr(emit, expr))
            return 0;
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "expected a numeric value");
}

static int emit_int_expr(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind kind;
    if (expr == 0)
        return emit_fail(emit, emit->error_pos, "missing expression");
    kind = expr_kind(expr);
    if (kind == LK_INT)
        return emit_expr(emit, expr);
    if (kind == LK_NULL)
        return out_puts(&emit->out, "0");
    if (kind == LK_FLOAT) {
        if (!out_puts(&emit->out, "__sb_ftoi("))
            return 0;
        if (!emit_float_expr(emit, expr))
            return 0;
        return out_putc(&emit->out, ')');
    }
    if (kind == LK_STRING) {
        if (!out_puts(&emit->out, "__sb_stoi("))
            return 0;
        if (!emit_expr(emit, expr))
            return 0;
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "expected an integer value");
}

static int emit_condition(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind kind;
    if (expr == 0)
        return emit_fail(emit, emit->error_pos, "missing condition");
    kind = expr_kind(expr);
    if (kind == LK_FLOAT) {
        if (!out_putc(&emit->out, '('))
            return 0;
        if (!emit_float_expr(emit, expr))
            return 0;
        return out_puts(&emit->out, " ~= 0)");
    }
    if (kind == LK_STRING) {
        if (!out_putc(&emit->out, '('))
            return 0;
        if (!emit_expr(emit, expr))
            return 0;
        return out_puts(&emit->out, " ~= \"\")");
    }
    if (kind == LK_NULL)
        return out_puts(&emit->out, "false");
    if (!out_putc(&emit->out, '('))
        return 0;
    if (!emit_int_expr(emit, expr))
        return 0;
    return out_puts(&emit->out, " ~= 0)");
}

static int emit_object_value(blitz_lua_emit *emit, blitz_expr *expr)
{
    if (expr != 0 && expr->kind == BLITZ_EXPR_NULL)
        return out_puts(&emit->out, "nil");
    if (expr_kind(expr) == LK_NULL)
        return out_puts(&emit->out, "nil");
    if (expr_kind(expr) != LK_OBJECT && expr_kind(expr) != LK_POINTER)
        return emit_fail(emit, expr != 0 ? expr->pos : emit->error_pos,
                         "object value required");
    return emit_expr(emit, expr);
}

static int emit_value_as(blitz_lua_emit *emit, blitz_expr *expr,
                         lua_kind target)
{
    lua_kind source;
    if (expr == 0)
        return emit_fail(emit, emit->error_pos, "missing expression");
    source = expr_kind(expr);
    if (target == LK_OBJECT || target == LK_POINTER) {
        if (source == LK_NULL || (expr != 0 && expr->kind == BLITZ_EXPR_NULL))
            return out_puts(&emit->out, "nil");
        return emit_expr(emit, expr);
    }
    if (target == LK_NULL)
        return out_puts(&emit->out, "nil");
    if (target == source)
        return emit_expr(emit, expr);
    if (target == LK_INT)
        return emit_int_expr(emit, expr);
    if (target == LK_FLOAT)
        return emit_float_expr(emit, expr);
    if (target == LK_STRING) {
        if (source == LK_INT) {
            if (!out_puts(&emit->out, "__sb_itoa("))
                return 0;
            if (!emit_int_expr(emit, expr))
                return 0;
            return out_putc(&emit->out, ')');
        }
        if (source == LK_FLOAT) {
            if (!out_puts(&emit->out, "__sb_ffmt6("))
                return 0;
            if (!emit_float_expr(emit, expr))
                return 0;
            return out_putc(&emit->out, ')');
        }
        return emit_fail(emit, expr->pos, "unsupported string conversion");
    }
    return emit_fail(emit, expr->pos, "unsupported type conversion");
}

/* ---- calls ------------------------------------------------------------- */

static int emit_generic_arg(blitz_lua_emit *emit, blitz_expr *arg,
                            lua_kind target, const char *default_text,
                            blitz_pos pos)
{
    if (arg != 0)
        return emit_value_as(emit, arg, target);
    if (default_text == 0 || default_text[0] == '\0')
        return emit_fail(emit, pos, "missing argument default");
    if (target == LK_STRING) {
        int len = str_len(default_text);
        int start = default_text[0] == '"' ? 1 : 0;
        int end = len - (len > 0 && default_text[len - 1] == '"' ? 1 : 0);
        if (start > end)
            return emit_lua_string(emit, "");
        {
            char inner[LUA_EMIT_NAME * 2];
            int n = end - start;
            if (n >= (int)sizeof(inner))
                return emit_fail(emit, pos, "invalid string default");
            memcpy(inner, default_text + start, (size_t)n);
            inner[n] = '\0';
            return emit_lua_string(emit, inner);
        }
    }
    if (target == LK_FLOAT) {
        float number;
        if (!blitz_sem_parse_float(default_text, &number))
            return emit_fail(emit, pos, "invalid float default");
        return emit_float_literal(emit, number);
    }
    if (target == LK_POINTER || target == LK_OBJECT) {
        if (blitz_name_eq(default_text, "Null") || str_eq(default_text, "0"))
            return out_puts(&emit->out, "nil");
        return emit_fail(emit, pos, "invalid pointer default");
    }
    if (!out_putc(&emit->out, '('))
        return 0;
    if (!out_put_int(&emit->out, atoi(default_text)))
        return 0;
    return out_putc(&emit->out, ')');
}

static lua_kind api_param_kind(blitz_api_type type)
{
    if (type == BLITZ_API_STRING)
        return LK_STRING;
    if (type == BLITZ_API_FLOAT)
        return LK_FLOAT;
    if (type == BLITZ_API_OPAQUE || type == BLITZ_API_RAW)
        return LK_POINTER;
    return LK_INT;
}

static int emit_api_call(blitz_lua_emit *emit, blitz_expr *expr,
                         const blitz_api_func *api)
{
    blitz_expr *arg = expr->a;
    int i;
    if (!out_puts(&emit->out, api->name) || !out_putc(&emit->out, '('))
        return 0;
    for (i = 0; i < api->param_count; i++) {
        if (i != 0 && !out_puts(&emit->out, ", "))
            return 0;
        if (!emit_generic_arg(emit, arg, api_param_kind(api->params[i]),
                              api->defaults[i], expr->pos))
            return 0;
        if (arg != 0)
            arg = arg->next;
    }
    return out_putc(&emit->out, ')');
}

static int emit_builtin_call(blitz_lua_emit *emit, blitz_expr *expr,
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
    if (arg != 0)
        return emit_fail(emit, expr->pos, "too many built-in arguments");
    for (i = count; i < lang->param_count && i < 4; i++)
        args[i] = 0;

    if (blitz_name_eq(lang->name, "Abs") || blitz_name_eq(lang->name, "Sgn")) {
        blitz_expr synthetic;
        memset(&synthetic, 0, sizeof(synthetic));
        synthetic.kind = BLITZ_EXPR_UNARY;
        synthetic.pos = expr->pos;
        synthetic.op = blitz_name_eq(lang->name, "Abs") ? BLITZ_OP_ABS : BLITZ_OP_SGN;
        synthetic.a = args[0];
        synthetic.sem_type = expr->sem_type;
        if (synthetic.a == 0)
            return emit_fail(emit, expr->pos, "missing argument");
        return emit_unary(emit, &synthetic);
    }
    if (blitz_name_eq(lang->name, "Int") || blitz_name_eq(lang->name, "Float") ||
        blitz_name_eq(lang->name, "Str")) {
        blitz_expr synthetic;
        memset(&synthetic, 0, sizeof(synthetic));
        synthetic.kind = BLITZ_EXPR_CAST;
        synthetic.pos = expr->pos;
        synthetic.cast = blitz_name_eq(lang->name, "Int") ? BLITZ_CAST_INT
                         : (blitz_name_eq(lang->name, "Float") ? BLITZ_CAST_FLOAT
                                                                : BLITZ_CAST_STRING);
        synthetic.a = args[0];
        synthetic.sem_type = expr->sem_type;
        if (synthetic.a == 0)
            return emit_fail(emit, expr->pos, "missing argument");
        return emit_value_as(emit, &synthetic, expr_kind(expr));
    }
    if (blitz_name_eq(lang->name, "Exp") || blitz_name_eq(lang->name, "Log") ||
        blitz_name_eq(lang->name, "Log10")) {
        const char *name = blitz_name_eq(lang->name, "Exp") ? "__sb_math_exp"
                           : (blitz_name_eq(lang->name, "Log") ? "__sb_math_log"
                                                                : "__sb_math_log10");
        if (args[0] == 0)
            return emit_fail(emit, expr->pos, "missing argument");
        if (!out_puts(&emit->out, name) || !out_putc(&emit->out, '('))
            return 0;
        if (!emit_float_expr(emit, args[0]))
            return 0;
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "unsupported language built-in");
}

static int emit_call(blitz_lua_emit *emit, blitz_expr *expr)
{
    const blitz_api_func *api = blitz_api_find(expr->name);
    const blitz_lang_func *lang;
    lua_func *func;
    blitz_expr *arg = expr->a;

    if (api != 0)
        return emit_api_call(emit, expr, api);

    lang = blitz_lang_find(expr->name);
    if (lang != 0) {
        if (lang->kind != BLITZ_LANG_FUNCTION)
            return emit_fail(emit, expr->pos, "language keyword is not callable");
        return emit_builtin_call(emit, expr, lang);
    }

    func = func_find(emit, expr->name);
    if (func == 0)
        return emit_fail(emit, expr->pos, "unknown function");
    if (!out_puts(&emit->out, func->lua_name) || !out_putc(&emit->out, '('))
        return 0;
    {
        blitz_var_decl *param = func->ast->params;
        int index = 0;
        while (param != 0) {
            char type_name[LUA_EMIT_NAME];
            lua_kind target;
            blitz_expr *value;
            if (index != 0 && !out_puts(&emit->out, ", "))
                return 0;
            target = kind_from_tag(emit, param->tag, type_name, (int)sizeof(type_name));
            if (target == (lua_kind)-1)
                return emit_fail(emit, param->pos, "unknown parameter type");
            value = arg;
            if (arg != 0) {
                if (!emit_value_as(emit, arg, target))
                    return 0;
                arg = arg->next;
            } else if (param->init != 0) {
                if (!emit_value_as(emit, param->init, target))
                    return 0;
            } else {
                return emit_fail(emit, expr->pos, "missing function argument");
            }
            (void)value;
            param = param->next;
            index++;
        }
        if (arg != 0)
            return emit_fail(emit, expr->pos, "too many function arguments");
    }
    return out_putc(&emit->out, ')');
}

/* ---- binary/unary/cast ------------------------------------------------- */

static int emit_binary(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind result = expr_kind(expr);
    lua_kind left = expr_kind(expr->a);
    lua_kind right = expr_kind(expr->b);
    int comparison = expr->op == BLITZ_OP_EQ || expr->op == BLITZ_OP_NE ||
                     expr->op == BLITZ_OP_LT || expr->op == BLITZ_OP_GT ||
                     expr->op == BLITZ_OP_LE || expr->op == BLITZ_OP_GE;
    const char *op = "==";

    if (result == LK_STRING) {
        if (expr->op != BLITZ_OP_ADD)
            return emit_fail(emit, expr->pos, "unsupported string operator");
        if (!out_putc(&emit->out, '('))
            return 0;
        if (!emit_value_as(emit, expr->a, LK_STRING) ||
            !out_puts(&emit->out, " .. ") ||
            !emit_value_as(emit, expr->b, LK_STRING))
            return 0;
        return out_putc(&emit->out, ')');
    }

    if (comparison) {
        switch (expr->op) {
        case BLITZ_OP_EQ: op = "=="; break;
        case BLITZ_OP_NE: op = "~="; break;
        case BLITZ_OP_LT: op = "<"; break;
        case BLITZ_OP_GT: op = ">"; break;
        case BLITZ_OP_LE: op = "<="; break;
        case BLITZ_OP_GE: op = ">="; break;
        default: break;
        }
        if (left == LK_OBJECT || right == LK_OBJECT ||
            left == LK_POINTER || right == LK_POINTER) {
            if (expr->op != BLITZ_OP_EQ && expr->op != BLITZ_OP_NE)
                return emit_fail(emit, expr->pos,
                                 "objects compare only with = and <>");
            if (!out_puts(&emit->out, "(("))
                return 0;
            if (!emit_value_as(emit, expr->a,
                               (left == LK_OBJECT || left == LK_NULL) ? LK_OBJECT : LK_POINTER) ||
                !out_puts(&emit->out, expr->op == BLITZ_OP_EQ ? " == " : " ~= ") ||
                !emit_value_as(emit, expr->b,
                               (right == LK_OBJECT || right == LK_NULL) ? LK_OBJECT : LK_POINTER))
                return 0;
            if (!out_puts(&emit->out, ") and 1 or 0)"))
                return 0;
            return 1;
        }
        if (left == LK_STRING || right == LK_STRING) {
            if (left != LK_STRING || right != LK_STRING)
                return emit_fail(emit, expr->pos,
                                 "cannot compare a string and a number");
            if (!out_puts(&emit->out, "((__sb_strcmp("))
                return 0;
            if (!emit_value_as(emit, expr->a, LK_STRING) ||
                !out_puts(&emit->out, ", ") ||
                !emit_value_as(emit, expr->b, LK_STRING) ||
                !out_puts(&emit->out, ") "))
                return 0;
            if (!out_puts(&emit->out, op) || !out_puts(&emit->out, " 0) and 1 or 0)"))
                return 0;
            return 1;
        }
        if (left == LK_FLOAT || right == LK_FLOAT) {
            if (!out_puts(&emit->out, "((__sb_fcmp(") ||
                !emit_float_expr(emit, expr->a) ||
                !out_puts(&emit->out, ", ") ||
                !emit_float_expr(emit, expr->b) ||
                !out_puts(&emit->out, ") "))
                return 0;
            if (!out_puts(&emit->out, op) || !out_puts(&emit->out, " 0) and 1 or 0)"))
                return 0;
            return 1;
        }
        if (!out_puts(&emit->out, "(("))
            return 0;
        if (!emit_int_expr(emit, expr->a) || !out_putc(&emit->out, ' ') ||
            !out_puts(&emit->out, op) || !out_putc(&emit->out, ' ') ||
            !emit_int_expr(emit, expr->b))
            return 0;
        if (!out_puts(&emit->out, ") and 1 or 0)"))
            return 0;
        return 1;
    }

    if (result == LK_FLOAT) {
        const char *fn = 0;
        switch (expr->op) {
        case BLITZ_OP_ADD: fn = "__sb_fadd"; break;
        case BLITZ_OP_SUB: fn = "__sb_fsub"; break;
        case BLITZ_OP_MUL: fn = "__sb_fmul"; break;
        case BLITZ_OP_DIV: fn = "__sb_fdiv"; break;
        case BLITZ_OP_MOD: fn = "__sb_fmod"; break;
        case BLITZ_OP_POW: fn = "__sb_fpow"; break;
        default: break;
        }
        if (fn == 0)
            return emit_fail(emit, expr->pos, "unsupported float operator");
        if (!out_puts(&emit->out, fn) || !out_putc(&emit->out, '(') ||
            !emit_float_expr(emit, expr->a) ||
            !out_puts(&emit->out, ", ") ||
            !emit_float_expr(emit, expr->b))
            return 0;
        return out_putc(&emit->out, ')');
    }

    {
        const char *fn = 0;
        switch (expr->op) {
        case BLITZ_OP_ADD: fn = "__sb_iadd"; break;
        case BLITZ_OP_SUB: fn = "__sb_isub"; break;
        case BLITZ_OP_MUL: fn = "__sb_imul"; break;
        case BLITZ_OP_DIV: fn = "__sb_idiv"; break;
        case BLITZ_OP_MOD: fn = "__sb_imod"; break;
        case BLITZ_OP_AND: fn = "__sb_iand"; break;
        case BLITZ_OP_OR: fn = "__sb_ior"; break;
        case BLITZ_OP_XOR: fn = "__sb_ixor"; break;
        case BLITZ_OP_SHL: fn = "__sb_ishl"; break;
        case BLITZ_OP_SHR: fn = "__sb_ishr"; break;
        case BLITZ_OP_SAR: fn = "__sb_isar"; break;
        default: break;
        }
        if (fn == 0)
            return emit_fail(emit, expr->pos, "unsupported integer operator");
        if (!out_puts(&emit->out, fn) || !out_putc(&emit->out, '(') ||
            !emit_int_expr(emit, expr->a) || !out_puts(&emit->out, ", ") ||
            !emit_int_expr(emit, expr->b))
            return 0;
        return out_putc(&emit->out, ')');
    }
}

static int emit_unary(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind result = expr_kind(expr);
    switch (expr->op) {
    case BLITZ_OP_POS:
        return emit_expr(emit, expr->a);
    case BLITZ_OP_NEG:
        if (expr_kind(expr->a) == LK_FLOAT) {
            if (!out_puts(&emit->out, "__sb_fsub(0.0, ") ||
                !emit_float_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
        if (!out_puts(&emit->out, "__sb_ineg(") ||
            !emit_int_expr(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    case BLITZ_OP_NOT:
        if (!out_puts(&emit->out, "((") ||
            !emit_condition(emit, expr->a) ||
            !out_puts(&emit->out, ") and 0 or 1)"))
            return 0;
        return 1;
    case BLITZ_OP_BITNOT:
        if (!out_puts(&emit->out, "__sb_inot(") ||
            !emit_int_expr(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    case BLITZ_OP_ABS:
        if (result == LK_FLOAT) {
            if (!out_puts(&emit->out, "__sb_fabs("))
                return 0;
            if (!emit_float_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
        if (!out_puts(&emit->out, "__sb_iabs("))
            return 0;
        if (!emit_int_expr(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    case BLITZ_OP_SGN:
        if (result == LK_FLOAT) {
            if (!out_puts(&emit->out, "__sb_fsgn("))
                return 0;
            if (!emit_float_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
        if (!out_puts(&emit->out, "__sb_isgn("))
            return 0;
        if (!emit_int_expr(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    default:
        return emit_fail(emit, expr->pos, "unsupported unary operator");
    }
}

static int emit_cast(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind source = expr_kind(expr->a);
    if (expr->cast == BLITZ_CAST_INT) {
        if (source == LK_FLOAT) {
            if (!out_puts(&emit->out, "__sb_ftoi("))
                return 0;
            if (!emit_float_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
        if (source == LK_STRING) {
            if (!out_puts(&emit->out, "__sb_stoi("))
                return 0;
            if (!emit_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
        return emit_int_expr(emit, expr->a);
    }
    if (expr->cast == BLITZ_CAST_FLOAT) {
        if (source == LK_STRING) {
            if (!out_puts(&emit->out, "__sb_stof("))
                return 0;
            if (!emit_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
        return emit_float_expr(emit, expr->a);
    }
    if (source == LK_STRING)
        return emit_expr(emit, expr->a);
    if (source == LK_INT) {
        if (!out_puts(&emit->out, "__sb_itoa("))
            return 0;
        if (!emit_int_expr(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    }
    if (source == LK_FLOAT) {
        if (!out_puts(&emit->out, "__sb_ffmt6("))
            return 0;
        if (!emit_float_expr(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    }
    return emit_fail(emit, expr->pos, "unsupported string conversion");
}

/* ---- expression dispatch ----------------------------------------------- */

static int emit_array_get(blitz_lua_emit *emit, blitz_expr *expr,
                          lua_array *array)
{
    blitz_expr *index;
    blitz_expr *indices[8];
    int count = 0;
    int i;

    index = expr->a;
    while (index != 0 && count < 8) {
        indices[count++] = index;
        index = index->next;
    }
    if (!out_puts(&emit->out, "__sb_aget(") ||
        !out_puts(&emit->out, array->lua_name))
        return 0;
    for (i = 0; i < count; i++) {
        if (!out_puts(&emit->out, ", ") ||
            !emit_int_expr(emit, indices[i]))
            return 0;
    }
    return out_putc(&emit->out, ')');
}

static int emit_expr(blitz_lua_emit *emit, blitz_expr *expr)
{
    lua_kind kind;
    if (expr == 0)
        return emit_fail(emit, emit->error_pos, "missing expression");
    kind = expr_kind(expr);
    if (expr->sem_const && kind != LK_VOID && kind != LK_OBJECT &&
        kind != LK_POINTER)
        return emit_const(emit, expr, kind);

    switch (expr->kind) {
    case BLITZ_EXPR_INT:
    case BLITZ_EXPR_FLOAT:
    case BLITZ_EXPR_STRING:
        return emit_const(emit, expr, kind);
    case BLITZ_EXPR_TRUE:
    case BLITZ_EXPR_FALSE:
        return out_puts(&emit->out, expr->kind == BLITZ_EXPR_TRUE ? "(1)" : "(0)");
    case BLITZ_EXPR_PI:
        return emit_float_literal(emit, 3.14159265358979323846f);
    case BLITZ_EXPR_NULL:
        return out_puts(&emit->out, "nil");
    case BLITZ_EXPR_VAR:
        if (expr->a != 0) {
            lua_array *array = array_find(emit, expr->name);
            if (array == 0)
                return emit_fail(emit, expr->pos, "unresolved array");
            return emit_array_get(emit, expr, array);
        }
        {
            lua_var *var = var_find(emit, expr->name);
            if (var == 0)
                return emit_fail(emit, expr->pos, "unresolved variable");
            return out_puts(&emit->out, var->lua_name);
        }
    case BLITZ_EXPR_FIELD:
        {
            lua_type *type;
            lua_field *field;
            if (expr->a == 0)
                return emit_fail(emit, expr->pos, "field access requires a base");
            type = expr_type_find(emit, expr->a);
            field = type != 0 ? field_find(type, expr->name) : 0;
            if (field == 0)
                return emit_fail(emit, expr->pos, "type field not found");
            if (!out_puts(&emit->out, "__sb_field_get(") ||
                !emit_object_value(emit, expr->a) ||
                !out_puts(&emit->out, ", ") ||
                !out_put_int(&emit->out, field->offset) ||
                !out_puts(&emit->out, ", ") ||
                !out_puts(&emit->out, default_lua_for_kind(field->kind)) ||
                !out_putc(&emit->out, ')'))
                return 0;
            return 1;
        }
    case BLITZ_EXPR_VECTOR:
        {
            if (expr->a == 0 || expr->b == 0)
                return emit_fail(emit, expr->pos, "invalid vector access");
            if (expr->a->kind == BLITZ_EXPR_VAR && expr->a->a == 0) {
                lua_var *var = var_find(emit, expr->a->name);
                if (var == 0 || !var->is_vector)
                    return emit_fail(emit, expr->pos, "variable is not a vector");
                if (!out_puts(&emit->out, "__sb_aget(") ||
                    !out_puts(&emit->out, var->lua_name) ||
                    !out_puts(&emit->out, ", ") ||
                    !emit_int_expr(emit, expr->b))
                    return 0;
                return out_putc(&emit->out, ')');
            }
            if (expr->a->kind != BLITZ_EXPR_FIELD || expr->a->a == 0)
                return emit_fail(emit, expr->pos, "invalid field vector access");
            {
                lua_type *type = expr_type_find(emit, expr->a->a);
                lua_field *field = type != 0 ? field_find(type, expr->a->name) : 0;
                if (field == 0 || field->size <= 0)
                    return emit_fail(emit, expr->pos, "field vector not found");
                if (!out_puts(&emit->out, "__sb_field_vec_get(") ||
                    !emit_object_value(emit, expr->a->a) ||
                    !out_puts(&emit->out, ", ") ||
                    !out_put_int(&emit->out, field->offset) ||
                    !out_puts(&emit->out, ", ") ||
                    !emit_int_expr(emit, expr->b) ||
                    !out_puts(&emit->out, ", ") ||
                    !out_puts(&emit->out, default_lua_for_kind(field->kind)) ||
                    !out_putc(&emit->out, ')'))
                    return 0;
                return 1;
            }
        }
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
            lua_type *type = type_find(emit, expr->name);
            if (type == 0)
                return emit_fail(emit, expr->pos, "unknown object type");
            if (!out_puts(&emit->out, "__sb_new(") ||
                !out_put_int(&emit->out, type->id))
                return 0;
            return out_putc(&emit->out, ')');
        }
    case BLITZ_EXPR_FIRST:
    case BLITZ_EXPR_LAST:
        {
            lua_type *type = type_find(emit, expr->name);
            if (type == 0)
                return emit_fail(emit, expr->pos, "unknown object type");
            if (!out_puts(&emit->out, expr->kind == BLITZ_EXPR_FIRST
                                           ? "__sb_first("
                                           : "__sb_last(") ||
                !out_put_int(&emit->out, type->id))
                return 0;
            return out_putc(&emit->out, ')');
        }
    case BLITZ_EXPR_BEFORE:
    case BLITZ_EXPR_AFTER:
        if (!out_puts(&emit->out, expr->kind == BLITZ_EXPR_BEFORE
                                       ? "__sb_before("
                                       : "__sb_after(") ||
            !emit_object_value(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    case BLITZ_EXPR_OBJECT_CAST:
        {
            lua_type *type = type_find(emit, expr->name);
            if (type == 0)
                return emit_fail(emit, expr->pos, "unknown object type");
            if (!out_puts(&emit->out, "__sb_cast(") ||
                !out_put_int(&emit->out, type->id) ||
                !out_puts(&emit->out, ", ") ||
                !emit_int_expr(emit, expr->a))
                return 0;
            return out_putc(&emit->out, ')');
        }
    case BLITZ_EXPR_HANDLE:
        if (!out_puts(&emit->out, "__sb_handle(") ||
            !emit_object_value(emit, expr->a))
            return 0;
        return out_putc(&emit->out, ')');
    default:
        return emit_fail(emit, expr->pos, "unsupported expression");
    }
}

/* ---- statements -------------------------------------------------------- */

static lua_kind var_target_kind(blitz_lua_emit *emit, blitz_expr *target,
                                lua_var **out_var, lua_array **out_array,
                                lua_field **out_field)

{
    *out_var = 0;
    *out_array = 0;
    *out_field = 0;
    if (target->kind == BLITZ_EXPR_VAR) {
        if (target->a != 0) {
            lua_array *array = array_find(emit, target->name);
            if (array == 0)
                return (lua_kind)-1;
            *out_array = array;
            return array->kind;
        }
        {
            lua_var *var = var_find(emit, target->name);
            if (var == 0)
                return (lua_kind)-1;
            *out_var = var;
            return var->kind;
        }
    }
    if (target->kind == BLITZ_EXPR_FIELD) {
        lua_type *type = expr_type_find(emit, target->a);
        lua_field *field = type != 0 ? field_find(type, target->name) : 0;
        if (field == 0)
            return (lua_kind)-1;
        *out_field = field;
        return field->kind;
    }
    if (target->kind == BLITZ_EXPR_VECTOR) {
        if (target->a == 0)
            return (lua_kind)-1;
        if (target->a->kind == BLITZ_EXPR_VAR && target->a->a == 0) {
            lua_var *var = var_find(emit, target->a->name);
            if (var == 0)
                return (lua_kind)-1;
            *out_var = var;
            return var->kind;
        }
        if (target->a->kind == BLITZ_EXPR_FIELD && target->a->a != 0) {
            lua_type *type = expr_type_find(emit, target->a->a);
            lua_field *field = type != 0 ? field_find(type, target->a->name) : 0;
            if (field == 0)
                return (lua_kind)-1;
            *out_field = field;
            return field->kind;
        }
    }
    return (lua_kind)-1;
}

static int emit_assign(blitz_lua_emit *emit, blitz_expr *target,
                       blitz_expr *value)
{
    lua_var *var;
    lua_array *array;
    lua_field *field;
    lua_kind target_kind;

    if (target == 0)
        return emit_fail(emit, emit->error_pos, "missing assignment target");
    target_kind = var_target_kind(emit, target, &var, &array, &field);
    if (target_kind == (lua_kind)-1)
        return emit_fail(emit, target->pos, "unresolved assignment target");

    if (target->kind == BLITZ_EXPR_VAR && target->a != 0) {
        blitz_expr *indices[8];
        blitz_expr *index = target->a;
        int count = 0;
        int i;
        if (!emit_indent(emit) ||
            !out_puts(&emit->out, "__sb_aset(") ||
            !out_puts(&emit->out, array->lua_name) ||
            !out_puts(&emit->out, ", "))
            return 0;
        if (!emit_value_as(emit, value, target_kind))
            return 0;
        while (index != 0 && count < 8) {
            indices[count++] = index;
            index = index->next;
        }
        for (i = 0; i < count; i++) {
            if (!out_puts(&emit->out, ", ") ||
                !emit_int_expr(emit, indices[i]))
                return 0;
        }
        return out_puts(&emit->out, ")\n");
    }
    if (target->kind == BLITZ_EXPR_FIELD) {
        if (!emit_indent(emit) || !out_puts(&emit->out, "__sb_field_set(") ||
            !emit_object_value(emit, target->a) ||
            !out_puts(&emit->out, ", ") ||
            !out_put_int(&emit->out, field->offset) ||
            !out_puts(&emit->out, ", "))
            return 0;
        if (!emit_value_as(emit, value, target_kind))
            return 0;
        return out_puts(&emit->out, ")\n");
    }
    if (target->kind == BLITZ_EXPR_VECTOR) {
        if (target->a->kind == BLITZ_EXPR_VAR) {
            if (!emit_indent(emit) ||
                !out_puts(&emit->out, "__sb_aset(") ||
                !out_puts(&emit->out, var->lua_name) ||
                !out_puts(&emit->out, ", "))
                return 0;
            if (!emit_value_as(emit, value, target_kind) ||
                !out_puts(&emit->out, ", ") ||
                !emit_int_expr(emit, target->b) ||
                !out_puts(&emit->out, ")\n"))
                return 0;
            return 1;
        }
        if (!emit_indent(emit) || !out_puts(&emit->out, "__sb_field_vec_set(") ||
            !emit_object_value(emit, target->a->a) ||
            !out_puts(&emit->out, ", ") ||
            !out_put_int(&emit->out, field->offset) ||
            !out_puts(&emit->out, ", ") ||
            !emit_int_expr(emit, target->b) ||
            !out_puts(&emit->out, ", "))
            return 0;
        if (!emit_value_as(emit, value, target_kind))
            return 0;
        return out_puts(&emit->out, ")\n");
    }

    if (!emit_indent(emit) || !out_puts(&emit->out, var->lua_name) ||
        !out_puts(&emit->out, " = "))
        return 0;
    if (!emit_value_as(emit, value, target_kind))
        return 0;
    return out_putc(&emit->out, '\n');
}

static int emit_stmt(blitz_lua_emit *emit, blitz_stmt *stmt)
{
    if (stmt == 0)
        return 1;
    switch (stmt->kind) {
    case BLITZ_STMT_ASSIGN:
        return emit_assign(emit, stmt->a, stmt->b);
    case BLITZ_STMT_EXPR:
        if (stmt->a == 0 || stmt->a->kind != BLITZ_EXPR_CALL)
            return emit_fail(emit, stmt->pos,
                             "expression statement must be a call");
        if (!emit_indent(emit) || !emit_expr(emit, stmt->a))
            return 0;
        return out_putc(&emit->out, '\n');
    case BLITZ_STMT_IF:
        if (!emit_indent(emit) || !out_puts(&emit->out, "if ") ||
            !emit_condition(emit, stmt->a) || !out_puts(&emit->out, " then\n"))
            return 0;
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->body))
            return 0;
        emit->indent--;
        if (stmt->else_body != 0) {
            if (!emit_indent(emit) || !out_puts(&emit->out, "else\n"))
                return 0;
            emit->indent++;
            if (!emit_stmt_list(emit, stmt->else_body))
                return 0;
            emit->indent--;
        }
        if (!emit_indent(emit) || !out_puts(&emit->out, "end\n"))
            return 0;
        return 1;
    case BLITZ_STMT_WHILE:
        if (!emit_indent(emit) || !out_puts(&emit->out, "while ") ||
            !emit_condition(emit, stmt->a) || !out_puts(&emit->out, " do\n"))
            return 0;
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->body))
            return 0;
        emit->indent--;
        return emit_indent(emit) && out_puts(&emit->out, "end\n");
    case BLITZ_STMT_FOR:
        {
            lua_var *var;
            int step = 1;
            int negative;
            if (stmt->a == 0 || stmt->a->kind != BLITZ_EXPR_VAR || stmt->a->a != 0)
                return emit_fail(emit, stmt->pos, "For requires a scalar variable");
            var = var_find(emit, stmt->a->name);
            if (var == 0 || var->kind != LK_INT)
                return emit_fail(emit, stmt->pos, "For requires an integer variable");
            if (stmt->d != 0) {
                if (!stmt->d->sem_const)
                    return emit_fail(emit, stmt->pos, "For Step must be constant");
                step = stmt->d->sem_int;
            }
            if (step == 0)
                return emit_fail(emit, stmt->pos, "For Step must not be zero");
            negative = step < 0;
            if (!emit_indent(emit) || !out_puts(&emit->out, var->lua_name) ||
                !out_puts(&emit->out, " = ") || !emit_int_expr(emit, stmt->b) ||
                !out_putc(&emit->out, '\n'))
                return 0;
            if (!emit_indent(emit) || !out_puts(&emit->out, "while ") ||
                !out_puts(&emit->out, var->lua_name) ||
                !out_puts(&emit->out, negative ? " >= " : " <= ") ||
                !emit_int_expr(emit, stmt->c) ||
                !out_puts(&emit->out, " do\n"))
                return 0;
            emit->indent++;
            if (!emit_stmt_list(emit, stmt->body))
                return 0;
            if (!emit_indent(emit) ||
                !out_puts(&emit->out, var->lua_name) ||
                !out_puts(&emit->out, " = __sb_iadd(") ||
                !out_puts(&emit->out, var->lua_name) ||
                !out_puts(&emit->out, ", ") ||
                !out_put_int(&emit->out, step) ||
                !out_puts(&emit->out, ")\n"))
                return 0;
            emit->indent--;
            return emit_indent(emit) && out_puts(&emit->out, "end\n");
        }
    case BLITZ_STMT_REPEAT:
        if (stmt->a == 0) {
            if (!emit_indent(emit) || !out_puts(&emit->out, "while true do\n"))
                return 0;
            emit->indent++;
            if (!emit_stmt_list(emit, stmt->body))
                return 0;
            emit->indent--;
            return emit_indent(emit) && out_puts(&emit->out, "end\n");
        }
        if (!emit_indent(emit) || !out_puts(&emit->out, "repeat\n"))
            return 0;
        emit->indent++;
        if (!emit_stmt_list(emit, stmt->body))
            return 0;
        emit->indent--;
        if (!emit_indent(emit) || !out_puts(&emit->out, "until ") ||
            !emit_condition(emit, stmt->a) || !out_putc(&emit->out, '\n'))
            return 0;
        return 1;
    case BLITZ_STMT_SELECT:
        {
            int id = emit->next_temp++;
            char temp[32];
            blitz_case *case_node;
            lua_kind kind = expr_kind(stmt->a);
            if (kind == LK_OBJECT || kind == LK_POINTER || kind == LK_NULL ||
                kind == LK_VOID)
                return emit_fail(emit, stmt->pos, "Select requires a scalar expression");
            sprintf(temp, "__sel%d", id);
            if (!emit_indent(emit) || !out_puts(&emit->out, "local ") ||
                !out_puts(&emit->out, temp) || !out_puts(&emit->out, " = ") ||
                !emit_value_as(emit, stmt->a,
                               kind == LK_VOID ? LK_INT : kind) ||
                !out_putc(&emit->out, '\n'))
                return 0;
            case_node = stmt->cases;
            while (case_node != 0) {
                blitz_expr *value = case_node->values;
                int first_value = 1;
                if (!emit_indent(emit) ||
                    !out_puts(&emit->out, case_node == stmt->cases ? "if " : "elseif ") ||
                    !out_putc(&emit->out, '('))
                    return 0;
                while (value != 0) {
                    if (!first_value && !out_puts(&emit->out, " or "))
                        return 0;
                    first_value = 0;
                    if (!out_putc(&emit->out, '(') ||
                        !out_puts(&emit->out, temp) ||
                        !out_puts(&emit->out, " == ") ||
                        !emit_value_as(emit, value, kind) ||
                        !out_putc(&emit->out, ')'))
                        return 0;
                    value = value->next;
                }
                if (!out_puts(&emit->out, ") then\n"))
                    return 0;
                emit->indent++;
                if (!emit_stmt_list(emit, case_node->body))
                    return 0;
                emit->indent--;
                case_node = case_node->next;
            }
            if (stmt->default_body != 0) {
                if (stmt->cases == 0) {
                    if (!emit_indent(emit) || !out_puts(&emit->out, "do\n"))
                        return 0;
                    emit->indent++;
                    if (!emit_stmt_list(emit, stmt->default_body))
                        return 0;
                    emit->indent--;
                    return emit_indent(emit) && out_puts(&emit->out, "end\n");
                }
                if (!emit_indent(emit) || !out_puts(&emit->out, "else\n"))
                    return 0;
                emit->indent++;
                if (!emit_stmt_list(emit, stmt->default_body))
                    return 0;
                emit->indent--;
            }
            if (stmt->cases != 0) {
                if (!emit_indent(emit) || !out_puts(&emit->out, "end\n"))
                    return 0;
            }
            return 1;
        }
    case BLITZ_STMT_EXIT:
        return emit_indent(emit) && out_puts(&emit->out, "do break end\n");
    case BLITZ_STMT_RETURN:
        if (!emit_indent(emit) || !out_puts(&emit->out, "do return"))
            return 0;
        if (stmt->a != 0) {
            if (!out_putc(&emit->out, ' '))
                return 0;
            if (emit->current_func == 0) {
                if (!emit_expr(emit, stmt->a))
                    return 0;
            } else if (!emit_value_as(emit, stmt->a, emit->current_return))
                return 0;
        } else if (emit->current_func != 0 && emit->current_return != LK_VOID) {
            if (!out_puts(&emit->out, " ") ||
                !out_puts(&emit->out, default_lua_for_kind(emit->current_return)))
                return 0;
        }
        return out_puts(&emit->out, " end\n");
    case BLITZ_STMT_DELETE:
        if (!emit_indent(emit) || !out_puts(&emit->out, "__sb_delete(") ||
            !emit_object_value(emit, stmt->a) || !out_puts(&emit->out, ")\n"))
            return 0;
        return 1;
    case BLITZ_STMT_DELETE_EACH:
        {
            lua_type *type = type_find(emit, stmt->name);
            if (type == 0)
                return emit_fail(emit, stmt->pos, "unknown type");
            if (!emit_indent(emit) || !out_puts(&emit->out, "__sb_delete_each(") ||
                !out_put_int(&emit->out, type->id) || !out_puts(&emit->out, ")\n"))
                return 0;
            return 1;
        }
    case BLITZ_STMT_INSERT:
        if (!emit_indent(emit) || !out_puts(&emit->out, "__sb_insert(") ||
            !emit_object_value(emit, stmt->a) || !out_puts(&emit->out, ", ") ||
            !emit_object_value(emit, stmt->b) || !out_puts(&emit->out, ", ") ||
            !out_put_int(&emit->out, (stmt->flags & BLITZ_FLAG_BEFORE) ? 0 : 1) ||
            !out_puts(&emit->out, ")\n"))
            return 0;
        return 1;
    case BLITZ_STMT_READ:
        {
            blitz_expr *target = stmt->a;
            while (target != 0) {
                lua_var *var;
                const char *read_fn;
                if (target->kind != BLITZ_EXPR_VAR || target->a != 0)
                    return emit_fail(emit, stmt->pos, "Read requires scalar variables");
                var = var_find(emit, target->name);
                if (var == 0)
                    return emit_fail(emit, target->pos, "unresolved Read target");
                if (var->kind == LK_INT)
                    read_fn = "__sb_data_read_int()";
                else if (var->kind == LK_FLOAT)
                    read_fn = "__sb_data_read_float()";
                else if (var->kind == LK_STRING)
                    read_fn = "__sb_data_read_string()";
                else
                    return emit_fail(emit, target->pos,
                                     "Data cannot be read into an object");
                if (!emit_indent(emit) || !out_puts(&emit->out, var->lua_name) ||
                    !out_puts(&emit->out, " = ") ||
                    !out_puts(&emit->out, read_fn) || !out_putc(&emit->out, '\n'))
                    return 0;
                target = target->next;
            }
            return 1;
        }
    case BLITZ_STMT_RESTORE:
        {
            int index = 0;
            if (stmt->name != 0) {
                lua_label *label = label_find(emit, stmt->name);
                if (label == 0)
                    return emit_fail(emit, stmt->pos, "undefined Restore label");
                index = label->data_index;
            }
            if (!emit_indent(emit) || !out_puts(&emit->out, "__sb_data_restore(") ||
                !out_put_int(&emit->out, index) || !out_puts(&emit->out, ")\n"))
                return 0;
            return 1;
        }
    case BLITZ_STMT_DATA:
        return 1;
    case BLITZ_STMT_DIM:
        {
            lua_array *array = array_find(emit, stmt->name);
            blitz_expr *bound;
            int count = 0;
            if (array == 0)
                return emit_fail(emit, stmt->pos, "unresolved array");
            if (!emit_indent(emit) || !out_puts(&emit->out, array->lua_name) ||
                !out_puts(&emit->out, " = __sb_dim(") ||
                !out_put_int(&emit->out, kind_code(array->kind)) ||
                !out_puts(&emit->out, ", ") ||
                !out_put_int(&emit->out, array->dims))
                return 0;
            bound = stmt->a;
            while (bound != 0) {
                if (!out_puts(&emit->out, ", __sb_iadd(") ||
                    !emit_int_expr(emit, bound) ||
                    !out_puts(&emit->out, ", 1)"))
                    return 0;
                bound = bound->next;
                count++;
            }
            if (count != array->dims)
                return emit_fail(emit, stmt->pos, "array dimension mismatch");
            return out_puts(&emit->out, ")\n");
        }
    case BLITZ_STMT_LOCAL:
        if (stmt->b != 0)
            return 1;
        if (stmt->a != 0) {
            blitz_expr target;
            memset(&target, 0, sizeof(target));
            target.kind = BLITZ_EXPR_VAR;
            target.pos = stmt->pos;
            target.name = stmt->name;
            return emit_assign(emit, &target, stmt->a);
        }
        return 1;
    case BLITZ_STMT_FOR_EACH:
        {
            lua_type *type = type_find(emit, stmt->name);
            lua_var *var = stmt->a != 0 ? var_find(emit, stmt->a->name) : 0;
            int id = emit->next_temp++;
            char it[32];
            char nx[32];
            if (type == 0 || var == 0)
                return emit_fail(emit, stmt->pos, "invalid For Each");
            sprintf(it, "__it%d", id);
            sprintf(nx, "__nx%d", id);
            if (!emit_indent(emit) || !out_puts(&emit->out, "local ") ||
                !out_puts(&emit->out, it) || !out_puts(&emit->out, " = __sb_first(") ||
                !out_put_int(&emit->out, type->id) || !out_puts(&emit->out, ")\n"))
                return 0;
            if (!emit_indent(emit) || !out_puts(&emit->out, "while ") ||
                !out_puts(&emit->out, it) || !out_puts(&emit->out, " ~= nil do\n"))
                return 0;
            emit->indent++;
            if (!emit_indent(emit) || !out_puts(&emit->out, "local ") ||
                !out_puts(&emit->out, nx) || !out_puts(&emit->out, " = __sb_after(") ||
                !out_puts(&emit->out, it) || !out_puts(&emit->out, ")\n"))
                return 0;
            if (!emit_indent(emit) || !out_puts(&emit->out, var->lua_name) ||
                !out_puts(&emit->out, " = ") || !out_puts(&emit->out, it) ||
                !out_putc(&emit->out, '\n'))
                return 0;
            if (!emit_stmt_list(emit, stmt->body))
                return 0;
            if (!emit_indent(emit) || !out_puts(&emit->out, it) ||
                !out_puts(&emit->out, " = ") || !out_puts(&emit->out, nx) ||
                !out_putc(&emit->out, '\n'))
                return 0;
            emit->indent--;
            return emit_indent(emit) && out_puts(&emit->out, "end\n");
        }
    case BLITZ_STMT_LABEL:
        return 1;
    case BLITZ_STMT_GOTO:
    case BLITZ_STMT_GOSUB:
        return emit_fail(emit, stmt->pos, "Goto/Gosub are not supported");
    default:
        return emit_fail(emit, stmt->pos, "statement is not supported");
    }
}

static int emit_stmt_list(blitz_lua_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        if (!emit_stmt(emit, stmt))
            return 0;
        stmt = stmt->next;
    }
    return 1;
}

/* ---- unstructured control flow (Goto/Gosub) ---------------------------- */

/*
 * Lua 5.1 has no goto statement. Units that contain Goto/Gosub are lowered
 * into a small explicit state machine (one Lua `if` branch per basic block).
 * All other units continue to use structured emission above.
 */

typedef struct {
    int id;
    lua_out out;
    int terminated;
} flow_state;

typedef struct {
    int state;
    int offset;
    char label[LUA_EMIT_NAME * 2];
    blitz_pos pos;
} flow_patch;

typedef struct {
    char name[LUA_EMIT_NAME * 2];
    int state;
} flow_label_state;

typedef struct {
    char name[40];
} flow_temp;

typedef struct {
    blitz_lua_emit *emit;
    flow_state *states;
    int state_count;
    int state_cap;
    flow_patch *patches;
    int patch_count;
    int patch_cap;
    flow_label_state *labels;
    int label_count;
    int label_cap;
    flow_temp *temps;
    int temp_count;
    int temp_cap;
    int loop_exits[64];
    int loop_depth;
    int base_indent;
    int is_main;
    int has_gosub;
    int write_state;
    lua_out saved_out;
    int saved_indent;
    int failed;
} flow_builder;

static int flow_compile_stmt(flow_builder *fb, blitz_stmt *stmt, int *state);
static int flow_compile_list(flow_builder *fb, blitz_stmt *stmt, int *state);

static int flow_scan_list(blitz_stmt *stmt)
{
    int mask = 0;
    while (stmt != 0) {
        blitz_case *case_node;
        if (stmt->kind == BLITZ_STMT_GOTO)
            mask |= 1;
        else if (stmt->kind == BLITZ_STMT_GOSUB)
            mask |= 2;
        mask |= flow_scan_list(stmt->body);
        mask |= flow_scan_list(stmt->else_body);
        mask |= flow_scan_list(stmt->default_body);
        case_node = stmt->cases;
        while (case_node != 0) {
            mask |= flow_scan_list(case_node->body);
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return mask;
}

static int flow_write_indent(blitz_lua_emit *emit, int level)
{
    int i;
    for (i = 0; i < level; i++) {
        if (!out_puts(&emit->out, "  "))
            return 0;
    }
    return 1;
}

static flow_builder *flow_create(blitz_lua_emit *emit, int is_main,
                                 int has_gosub, int base_indent)
{
    flow_builder *fb = (flow_builder *)malloc(sizeof(flow_builder));
    if (fb == 0) {
        emit_fail(emit, emit->error_pos, "out of memory");
        return 0;
    }
    memset(fb, 0, sizeof(*fb));
    fb->emit = emit;
    fb->base_indent = base_indent;
    fb->is_main = is_main;
    fb->has_gosub = has_gosub;
    fb->write_state = -1;
    return fb;
}

static void flow_destroy(flow_builder *fb)
{
    int i;
    if (fb == 0)
        return;
    for (i = 0; i < fb->state_count; i++)
        out_free(&fb->states[i].out);
    free(fb->states);
    free(fb->patches);
    free(fb->labels);
    free(fb->temps);
    free(fb);
}

static int flow_new_state(flow_builder *fb)
{
    flow_state *grown;
    int capacity;
    int id;
    if (fb->failed || fb->emit->failed)
        return -1;
    if (fb->state_count >= fb->state_cap) {
        capacity = fb->state_cap > 0 ? fb->state_cap * 2 : 16;
        grown = (flow_state *)realloc(fb->states,
                                      (size_t)capacity * sizeof(flow_state));
        if (grown == 0) {
            fb->failed = 1;
            emit_fail(fb->emit, fb->emit->error_pos, "out of memory");
            return -1;
        }
        fb->states = grown;
        fb->state_cap = capacity;
    }
    id = fb->state_count++;
    memset(&fb->states[id], 0, sizeof(flow_state));
    fb->states[id].id = id;
    out_init(&fb->states[id].out);
    return id;
}

static int flow_begin_write(flow_builder *fb, int state, int extra)
{
    if (state < 0 || state >= fb->state_count) {
        fb->failed = 1;
        return 0;
    }
    fb->write_state = state;
    fb->saved_out = fb->emit->out;
    fb->saved_indent = fb->emit->indent;
    fb->emit->out = fb->states[state].out;
    fb->emit->indent = fb->base_indent + 2 + extra;
    return 1;
}

static int flow_end_write(flow_builder *fb)
{
    int state = fb->write_state;
    int ok;
    if (state < 0)
        return 0;
    fb->states[state].out = fb->emit->out;
    fb->emit->out = fb->saved_out;
    fb->emit->indent = fb->saved_indent;
    fb->write_state = -1;
    ok = !fb->states[state].out.failed && !fb->emit->failed;
    if (!ok)
        fb->failed = 1;
    return ok;
}

static int flow_add_patch(flow_builder *fb, int state, int offset,
                          const char *label, blitz_pos pos)
{
    flow_patch *grown;
    int capacity;
    if (fb->patch_count >= fb->patch_cap) {
        capacity = fb->patch_cap > 0 ? fb->patch_cap * 2 : 16;
        grown = (flow_patch *)realloc(fb->patches,
                                      (size_t)capacity * sizeof(flow_patch));
        if (grown == 0) {
            fb->failed = 1;
            emit_fail(fb->emit, pos, "out of memory");
            return 0;
        }
        fb->patches = grown;
        fb->patch_cap = capacity;
    }
    memset(&fb->patches[fb->patch_count], 0, sizeof(flow_patch));
    fb->patches[fb->patch_count].state = state;
    fb->patches[fb->patch_count].offset = offset;
    str_copy(fb->patches[fb->patch_count].label,
             (int)sizeof(fb->patches[fb->patch_count].label),
             label != 0 ? label : "");
    fb->patches[fb->patch_count].pos = pos;
    fb->patch_count++;
    return 1;
}

static int flow_add_label(flow_builder *fb, const char *name, int state,
                          blitz_pos pos)
{
    flow_label_state *grown;
    int capacity;
    int i;
    for (i = 0; i < fb->label_count; i++) {
        if (blitz_name_eq(fb->labels[i].name, name))
            return emit_fail(fb->emit, pos, "duplicate label");
    }
    if (fb->label_count >= fb->label_cap) {
        capacity = fb->label_cap > 0 ? fb->label_cap * 2 : 16;
        grown = (flow_label_state *)realloc(
            fb->labels, (size_t)capacity * sizeof(flow_label_state));
        if (grown == 0) {
            fb->failed = 1;
            emit_fail(fb->emit, pos, "out of memory");
            return 0;
        }
        fb->labels = grown;
        fb->label_cap = capacity;
    }
    memset(&fb->labels[fb->label_count], 0, sizeof(flow_label_state));
    str_copy(fb->labels[fb->label_count].name,
             (int)sizeof(fb->labels[fb->label_count].name),
             name != 0 ? name : "");
    fb->labels[fb->label_count].state = state;
    fb->label_count++;
    return 1;
}

static int flow_find_label(flow_builder *fb, const char *name)
{
    int i;
    for (i = 0; i < fb->label_count; i++) {
        if (blitz_name_eq(fb->labels[i].name, name))
            return fb->labels[i].state;
    }
    return -1;
}

static int flow_add_temp(flow_builder *fb, const char *name, blitz_pos pos)
{
    flow_temp *grown;
    int capacity;
    if (fb->temp_count >= fb->temp_cap) {
        capacity = fb->temp_cap > 0 ? fb->temp_cap * 2 : 16;
        grown = (flow_temp *)realloc(fb->temps,
                                     (size_t)capacity * sizeof(flow_temp));
        if (grown == 0) {
            fb->failed = 1;
            emit_fail(fb->emit, pos, "out of memory");
            return 0;
        }
        fb->temps = grown;
        fb->temp_cap = capacity;
    }
    memset(&fb->temps[fb->temp_count], 0, sizeof(flow_temp));
    str_copy(fb->temps[fb->temp_count].name,
             (int)sizeof(fb->temps[fb->temp_count].name), name);
    fb->temp_count++;
    return 1;
}

static int flow_new_temp(flow_builder *fb, const char *prefix, char *out,
                         int capacity, blitz_pos pos)
{
    char name[32];
    sprintf(name, "%s%d", prefix, fb->emit->next_temp++);
    str_copy(out, capacity, name);
    return flow_add_temp(fb, name, pos);
}

static int flow_append_pc(flow_builder *fb, int state, int target)
{
    if (!flow_begin_write(fb, state, 0))
        return 0;
    if (!flow_write_indent(fb->emit, fb->base_indent + 2) ||
        !out_puts(&fb->emit->out, "__pc = ") ||
        !out_put_int(&fb->emit->out, target) ||
        !out_putc(&fb->emit->out, '\n')) {
        flow_end_write(fb);
        return 0;
    }
    if (!flow_end_write(fb))
        return 0;
    fb->states[state].terminated = 1;
    return 1;
}

static int flow_link_state(flow_builder *fb, int from, int to)
{
    if (from < 0 || from >= fb->state_count)
        return 1;
    if (fb->states[from].terminated)
        return 1;
    return flow_append_pc(fb, from, to);
}

static int flow_patch_jump(flow_builder *fb, int state, const char *label,
                           blitz_pos pos)
{
    int offset;
    if (!flow_begin_write(fb, state, 0))
        return 0;
    if (!flow_write_indent(fb->emit, fb->base_indent + 2) ||
        !out_puts(&fb->emit->out, "__pc = ")) {
        flow_end_write(fb);
        return 0;
    }
    offset = fb->emit->out.len;
    if (!out_puts(&fb->emit->out, "0000000000\n")) {
        flow_end_write(fb);
        return 0;
    }
    if (!flow_add_patch(fb, state, offset, label, pos)) {
        flow_end_write(fb);
        return 0;
    }
    if (!flow_end_write(fb))
        return 0;
    fb->states[state].terminated = 1;
    return 1;
}

static int flow_emit_simple(flow_builder *fb, blitz_stmt *stmt, int state)
{
    int ok;
    if (!flow_begin_write(fb, state, 0))
        return 0;
    ok = emit_stmt(fb->emit, stmt);
    if (!flow_end_write(fb))
        return 0;
    return ok;
}

static int flow_compile_if(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int then_state = flow_new_state(fb);
    int else_state = flow_new_state(fb);
    int join_state = flow_new_state(fb);
    int ok = 1;
    if (then_state < 0 || else_state < 0 || join_state < 0)
        return 0;
    if (!flow_begin_write(fb, cur, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "if ") &&
         emit_condition(fb->emit, stmt->a) &&
         out_puts(&fb->emit->out, " then\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, then_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, else_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    fb->states[cur].terminated = 1;
    {
        int body_state = then_state;
        if (!flow_compile_list(fb, stmt->body, &body_state) ||
            !flow_link_state(fb, body_state, join_state))
            return 0;
        body_state = else_state;
        if (stmt->else_body != 0 &&
            !flow_compile_list(fb, stmt->else_body, &body_state))
            return 0;
        if (!flow_link_state(fb, body_state, join_state))
            return 0;
    }
    *state = join_state;
    return 1;
}

static int flow_compile_while(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cond_state = flow_new_state(fb);
    int body_state = flow_new_state(fb);
    int exit_state = flow_new_state(fb);
    int cur = *state;
    int ok = 1;
    if (cond_state < 0 || body_state < 0 || exit_state < 0)
        return 0;
    if (!flow_link_state(fb, cur, cond_state))
        return 0;
    if (!flow_begin_write(fb, cond_state, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "if ") &&
         emit_condition(fb->emit, stmt->a) &&
         out_puts(&fb->emit->out, " then\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, body_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, exit_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    fb->states[cond_state].terminated = 1;
    if (fb->loop_depth >= (int)(sizeof(fb->loop_exits) / sizeof(fb->loop_exits[0])))
        return emit_fail(fb->emit, stmt->pos, "loops are nested too deeply");
    fb->loop_exits[fb->loop_depth++] = exit_state;
    {
        int end_state = body_state;
        if (!flow_compile_list(fb, stmt->body, &end_state)) {
            fb->loop_depth--;
            return 0;
        }
        fb->loop_depth--;
        if (!flow_link_state(fb, end_state, cond_state))
            return 0;
    }
    *state = exit_state;
    return 1;
}

static int flow_compile_for(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    lua_var *var;
    int step = 1;
    int negative;
    int cur = *state;
    int init_state;
    int cond_state = flow_new_state(fb);
    int body_state = flow_new_state(fb);
    int exit_state = flow_new_state(fb);
    int ok = 1;

    if (stmt->a == 0 || stmt->a->kind != BLITZ_EXPR_VAR || stmt->a->a != 0)
        return emit_fail(fb->emit, stmt->pos, "For requires a scalar variable");
    var = var_find(fb->emit, stmt->a->name);
    if (var == 0 || var->kind != LK_INT)
        return emit_fail(fb->emit, stmt->pos, "For requires an integer variable");
    if (stmt->d != 0) {
        if (!stmt->d->sem_const)
            return emit_fail(fb->emit, stmt->pos, "For Step must be constant");
        step = stmt->d->sem_int;
    }
    if (step == 0)
        return emit_fail(fb->emit, stmt->pos, "For Step must not be zero");
    negative = step < 0;
    if (cond_state < 0 || body_state < 0 || exit_state < 0)
        return 0;

    init_state = flow_new_state(fb);
    if (init_state < 0)
        return 0;
    if (!flow_link_state(fb, cur, init_state))
        return 0;
    if (!flow_begin_write(fb, init_state, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, var->lua_name) &&
         out_puts(&fb->emit->out, " = ") &&
         emit_int_expr(fb->emit, stmt->b) &&
         out_putc(&fb->emit->out, '\n');
    if (!flow_end_write(fb) || !ok)
        return 0;
    if (!flow_link_state(fb, init_state, cond_state))
        return 0;
    if (!flow_begin_write(fb, cond_state, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "if ") &&
         out_puts(&fb->emit->out, var->lua_name) &&
         out_puts(&fb->emit->out, negative ? " >= " : " <= ") &&
         emit_int_expr(fb->emit, stmt->c) &&
         out_puts(&fb->emit->out, " then\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, body_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, exit_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    fb->states[cond_state].terminated = 1;

    if (fb->loop_depth >= (int)(sizeof(fb->loop_exits) / sizeof(fb->loop_exits[0])))
        return emit_fail(fb->emit, stmt->pos, "loops are nested too deeply");
    fb->loop_exits[fb->loop_depth++] = exit_state;
    {
        int end_state = body_state;
        int update_state = flow_new_state(fb);
        if (update_state < 0) {
            fb->loop_depth--;
            return 0;
        }
        if (!flow_compile_list(fb, stmt->body, &end_state)) {
            fb->loop_depth--;
            return 0;
        }
        fb->loop_depth--;
        if (!flow_link_state(fb, end_state, update_state))
            return 0;
        if (!flow_begin_write(fb, update_state, 0))
            return 0;
        ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
             out_puts(&fb->emit->out, var->lua_name) &&
             out_puts(&fb->emit->out, " = __sb_iadd(") &&
             out_puts(&fb->emit->out, var->lua_name) &&
             out_puts(&fb->emit->out, ", ") &&
             out_put_int(&fb->emit->out, step) &&
             out_puts(&fb->emit->out, ")\n");
        if (!flow_end_write(fb) || !ok)
            return 0;
        if (!flow_link_state(fb, update_state, cond_state))
            return 0;
    }
    *state = exit_state;
    return 1;
}

static int flow_compile_repeat(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int body_state = flow_new_state(fb);
    int exit_state = flow_new_state(fb);
    int cond_state = stmt->a != 0 ? flow_new_state(fb) : -1;
    int ok = 1;
    if (body_state < 0 || exit_state < 0 || (stmt->a != 0 && cond_state < 0))
        return 0;
    if (!flow_link_state(fb, cur, body_state))
        return 0;
    if (fb->loop_depth >= (int)(sizeof(fb->loop_exits) / sizeof(fb->loop_exits[0])))
        return emit_fail(fb->emit, stmt->pos, "loops are nested too deeply");
    fb->loop_exits[fb->loop_depth++] = exit_state;
    {
        int end_state = body_state;
        if (!flow_compile_list(fb, stmt->body, &end_state)) {
            fb->loop_depth--;
            return 0;
        }
        fb->loop_depth--;
        if (stmt->a == 0) {
            if (!flow_link_state(fb, end_state, body_state))
                return 0;
        } else {
            if (!flow_link_state(fb, end_state, cond_state))
                return 0;
            if (!flow_begin_write(fb, cond_state, 0))
                return 0;
            ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
                 out_puts(&fb->emit->out, "if ") &&
                 emit_condition(fb->emit, stmt->a) &&
                 out_puts(&fb->emit->out, " then\n") &&
                 flow_write_indent(fb->emit, fb->base_indent + 3) &&
                 out_puts(&fb->emit->out, "__pc = ") &&
                 out_put_int(&fb->emit->out, exit_state) &&
                 out_putc(&fb->emit->out, '\n') &&
                 flow_write_indent(fb->emit, fb->base_indent + 2) &&
                 out_puts(&fb->emit->out, "else\n") &&
                 flow_write_indent(fb->emit, fb->base_indent + 3) &&
                 out_puts(&fb->emit->out, "__pc = ") &&
                 out_put_int(&fb->emit->out, body_state) &&
                 out_putc(&fb->emit->out, '\n') &&
                 flow_write_indent(fb->emit, fb->base_indent + 2) &&
                 out_puts(&fb->emit->out, "end\n");
            if (!flow_end_write(fb) || !ok)
                return 0;
            fb->states[cond_state].terminated = 1;
        }
    }
    *state = exit_state;
    return 1;
}

static int flow_compile_foreach(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    lua_type *type = type_find(fb->emit, stmt->name);
    lua_var *var = stmt->a != 0 ? var_find(fb->emit, stmt->a->name) : 0;
    char it[32];
    char nx[32];
    int cur = *state;
    int cond_state = flow_new_state(fb);
    int body_state = flow_new_state(fb);
    int update_state = flow_new_state(fb);
    int exit_state = flow_new_state(fb);
    int ok = 1;
    if (type == 0 || var == 0)
        return emit_fail(fb->emit, stmt->pos, "invalid For Each");
    if (cond_state < 0 || body_state < 0 || update_state < 0 ||
        exit_state < 0)
        return 0;
    if (!flow_new_temp(fb, "__it", it, (int)sizeof(it), stmt->pos) ||
        !flow_new_temp(fb, "__nx", nx, (int)sizeof(nx), stmt->pos))
        return 0;
    if (!flow_begin_write(fb, cur, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, it) &&
         out_puts(&fb->emit->out, " = __sb_first(") &&
         out_put_int(&fb->emit->out, type->id) &&
         out_puts(&fb->emit->out, ")\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    if (!flow_link_state(fb, cur, cond_state))
        return 0;
    if (!flow_begin_write(fb, cond_state, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "if ") &&
         out_puts(&fb->emit->out, it) &&
         out_puts(&fb->emit->out, " ~= nil then\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, body_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, exit_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    fb->states[cond_state].terminated = 1;
    if (!flow_begin_write(fb, body_state, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, nx) &&
         out_puts(&fb->emit->out, " = __sb_after(") &&
         out_puts(&fb->emit->out, it) &&
         out_puts(&fb->emit->out, ")\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, var->lua_name) &&
         out_puts(&fb->emit->out, " = ") &&
         out_puts(&fb->emit->out, it) &&
         out_putc(&fb->emit->out, '\n');
    if (!flow_end_write(fb) || !ok)
        return 0;
    if (fb->loop_depth >= (int)(sizeof(fb->loop_exits) / sizeof(fb->loop_exits[0])))
        return emit_fail(fb->emit, stmt->pos, "loops are nested too deeply");
    fb->loop_exits[fb->loop_depth++] = exit_state;
    {
        int end_state = body_state;
        if (!flow_compile_list(fb, stmt->body, &end_state)) {
            fb->loop_depth--;
            return 0;
        }
        fb->loop_depth--;
        if (!flow_link_state(fb, end_state, update_state))
            return 0;
    }
    if (!flow_begin_write(fb, update_state, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, it) &&
         out_puts(&fb->emit->out, " = ") &&
         out_puts(&fb->emit->out, nx) &&
         out_putc(&fb->emit->out, '\n');
    if (!flow_end_write(fb) || !ok)
        return 0;
    if (!flow_link_state(fb, update_state, cond_state))
        return 0;
    *state = exit_state;
    return 1;
}

static int flow_compile_select(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    lua_kind kind = expr_kind(stmt->a);
    char temp[32];
    int cur = *state;
    blitz_case *case_node;
    int case_count = 0;
    int *body_ids;
    int join_state;
    int default_state;
    int i;
    int ok = 1;
    if (kind == LK_OBJECT || kind == LK_POINTER || kind == LK_NULL ||
        kind == LK_VOID)
        return emit_fail(fb->emit, stmt->pos,
                         "Select requires a scalar expression");
    if (!flow_new_temp(fb, "__sel", temp, (int)sizeof(temp), stmt->pos))
        return 0;
    case_node = stmt->cases;
    while (case_node != 0) {
        case_count++;
        case_node = case_node->next;
    }
    if (case_count == 0) {
        if (!flow_begin_write(fb, cur, 0))
            return 0;
        ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
             out_puts(&fb->emit->out, temp) &&
             out_puts(&fb->emit->out, " = ") &&
             emit_value_as(fb->emit, stmt->a, kind) &&
             out_putc(&fb->emit->out, '\n');
        if (!flow_end_write(fb) || !ok)
            return 0;
        if (stmt->default_body != 0 &&
            !flow_compile_list(fb, stmt->default_body, state))
            return 0;
        return 1;
    }
    body_ids = (int *)malloc((size_t)case_count * sizeof(int));
    if (body_ids == 0) {
        fb->failed = 1;
        return emit_fail(fb->emit, stmt->pos, "out of memory");
    }
    join_state = flow_new_state(fb);
    if (join_state < 0) {
        free(body_ids);
        return 0;
    }
    default_state = stmt->default_body != 0 ? flow_new_state(fb) : join_state;
    if (default_state < 0) {
        free(body_ids);
        return 0;
    }
    case_node = stmt->cases;
    for (i = 0; i < case_count; i++) {
        body_ids[i] = flow_new_state(fb);
        if (body_ids[i] < 0) {
            free(body_ids);
            return 0;
        }
        case_node = case_node->next;
    }
    if (!flow_begin_write(fb, cur, 0)) {
        free(body_ids);
        return 0;
    }
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, temp) &&
         out_puts(&fb->emit->out, " = ") &&
         emit_value_as(fb->emit, stmt->a, kind) &&
         out_putc(&fb->emit->out, '\n');
    case_node = stmt->cases;
    for (i = 0; ok && i < case_count; i++) {
        blitz_expr *value = case_node->values;
        int first_value = 1;
        ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
             out_puts(&fb->emit->out, i == 0 ? "if " : "elseif ") &&
             out_putc(&fb->emit->out, '(');
        while (ok && value != 0) {
            if (!first_value)
                ok = out_puts(&fb->emit->out, " or ");
            first_value = 0;
            ok = ok && out_putc(&fb->emit->out, '(') &&
                 out_puts(&fb->emit->out, temp) &&
                 out_puts(&fb->emit->out, " == ") &&
                 emit_value_as(fb->emit, value, kind) &&
                 out_putc(&fb->emit->out, ')');
            value = value->next;
        }
        ok = ok && out_puts(&fb->emit->out, ") then\n") &&
             flow_write_indent(fb->emit, fb->base_indent + 3) &&
             out_puts(&fb->emit->out, "__pc = ") &&
             out_put_int(&fb->emit->out, body_ids[i]) &&
             out_putc(&fb->emit->out, '\n');
        case_node = case_node->next;
    }
    ok = ok && flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ") &&
         out_put_int(&fb->emit->out, default_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok) {
        free(body_ids);
        return 0;
    }
    fb->states[cur].terminated = 1;

    case_node = stmt->cases;
    for (i = 0; i < case_count; i++) {
        int end_state = body_ids[i];
        if (!flow_compile_list(fb, case_node->body, &end_state) ||
            !flow_link_state(fb, end_state, join_state)) {
            free(body_ids);
            return 0;
        }
        case_node = case_node->next;
    }
    if (stmt->default_body != 0) {
        int end_state = default_state;
        if (!flow_compile_list(fb, stmt->default_body, &end_state) ||
            !flow_link_state(fb, end_state, join_state)) {
            free(body_ids);
            return 0;
        }
    }
    free(body_ids);
    *state = join_state;
    return 1;
}

static int flow_compile_return(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int next_state = flow_new_state(fb);
    int ok = 1;
    if (next_state < 0)
        return 0;
    if (!fb->is_main || !fb->has_gosub) {
        if (!flow_begin_write(fb, cur, 0))
            return 0;
        ok = emit_stmt(fb->emit, stmt);
        if (!flow_end_write(fb) || !ok)
            return 0;
        fb->states[cur].terminated = 1;
        *state = next_state;
        return 1;
    }
    if (!flow_begin_write(fb, cur, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "if #__stack > 0 then\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = __stack[#__stack]\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__stack[#__stack] = nil\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = -1\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    fb->states[cur].terminated = 1;
    *state = next_state;
    return 1;
}

static int flow_compile_goto(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int next_state = flow_new_state(fb);
    if (next_state < 0)
        return 0;
    if (!flow_patch_jump(fb, cur, stmt->name, stmt->pos))
        return 0;
    *state = next_state;
    return 1;
}

static int flow_compile_gosub(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int return_state = flow_new_state(fb);
    int ok = 1;
    int offset;
    if (!fb->is_main || !fb->has_gosub)
        return emit_fail(fb->emit, stmt->pos,
                         "Gosub is only valid in the main program");
    if (return_state < 0)
        return 0;
    if (!flow_begin_write(fb, cur, 0))
        return 0;
    ok = flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "if #__stack >= 256 then\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__sb_fail()\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = -1\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "else\n") &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__stack[#__stack + 1] = ") &&
         out_put_int(&fb->emit->out, return_state) &&
         out_putc(&fb->emit->out, '\n') &&
         flow_write_indent(fb->emit, fb->base_indent + 3) &&
         out_puts(&fb->emit->out, "__pc = ");
    offset = fb->emit->out.len;
    ok = ok && out_puts(&fb->emit->out, "0000000000\n") &&
         flow_add_patch(fb, cur, offset, stmt->name, stmt->pos) &&
         flow_write_indent(fb->emit, fb->base_indent + 2) &&
         out_puts(&fb->emit->out, "end\n");
    if (!flow_end_write(fb) || !ok)
        return 0;
    fb->states[cur].terminated = 1;
    *state = return_state;
    return 1;
}

static int flow_compile_label(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int label_state = flow_new_state(fb);
    if (label_state < 0)
        return 0;
    if (!flow_link_state(fb, cur, label_state))
        return 0;
    if (!flow_add_label(fb, stmt->name, label_state, stmt->pos))
        return 0;
    *state = label_state;
    return 1;
}

static int flow_compile_exit(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    int cur = *state;
    int next_state = flow_new_state(fb);
    if (next_state < 0)
        return 0;
    if (fb->loop_depth <= 0)
        return emit_fail(fb->emit, stmt->pos, "Exit outside a loop");
    if (!flow_append_pc(fb, cur, fb->loop_exits[fb->loop_depth - 1]))
        return 0;
    *state = next_state;
    return 1;
}

static int flow_compile_stmt(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    if (fb->failed || fb->emit->failed || stmt == 0)
        return !fb->failed && !fb->emit->failed;
    switch (stmt->kind) {
    case BLITZ_STMT_IF:
        return flow_compile_if(fb, stmt, state);
    case BLITZ_STMT_WHILE:
        return flow_compile_while(fb, stmt, state);
    case BLITZ_STMT_FOR:
        return flow_compile_for(fb, stmt, state);
    case BLITZ_STMT_FOR_EACH:
        return flow_compile_foreach(fb, stmt, state);
    case BLITZ_STMT_REPEAT:
        return flow_compile_repeat(fb, stmt, state);
    case BLITZ_STMT_SELECT:
        return flow_compile_select(fb, stmt, state);
    case BLITZ_STMT_EXIT:
        return flow_compile_exit(fb, stmt, state);
    case BLITZ_STMT_RETURN:
        return flow_compile_return(fb, stmt, state);
    case BLITZ_STMT_GOTO:
        return flow_compile_goto(fb, stmt, state);
    case BLITZ_STMT_GOSUB:
        return flow_compile_gosub(fb, stmt, state);
    case BLITZ_STMT_LABEL:
        return flow_compile_label(fb, stmt, state);
    case BLITZ_STMT_ASSIGN:
    case BLITZ_STMT_EXPR:
    case BLITZ_STMT_DELETE:
    case BLITZ_STMT_DELETE_EACH:
    case BLITZ_STMT_INSERT:
    case BLITZ_STMT_READ:
    case BLITZ_STMT_RESTORE:
    case BLITZ_STMT_DATA:
    case BLITZ_STMT_DIM:
    case BLITZ_STMT_LOCAL:
        return flow_emit_simple(fb, stmt, *state);
    default:
        return emit_fail(fb->emit, stmt->pos,
                         "statement is not supported in flow unit");
    }
}

static int flow_compile_list(flow_builder *fb, blitz_stmt *stmt, int *state)
{
    while (stmt != 0) {
        if (!flow_compile_stmt(fb, stmt, state))
            return 0;
        stmt = stmt->next;
    }
    return 1;
}

static int flow_finish(flow_builder *fb, int entry_state)
{
    int i;
    blitz_lua_emit *emit = fb->emit;

    if (fb->failed || emit->failed)
        return 0;
    for (i = 0; i < fb->state_count; i++) {
        if (!fb->states[i].terminated &&
            !flow_link_state(fb, i, -1))
            return 0;
    }
    for (i = 0; i < fb->patch_count; i++) {
        int target = flow_find_label(fb, fb->patches[i].label);
        char digits[16];
        flow_patch *patch = &fb->patches[i];
        if (target < 0 || target >= fb->state_count)
            return emit_fail(emit, patch->pos, "undefined label");
        sprintf(digits, "%010d", target);
        if (patch->offset < 0 ||
            patch->offset + 10 > fb->states[patch->state].out.len ||
            fb->states[patch->state].out.data == 0)
            return emit_fail(emit, patch->pos, "invalid label patch");
        memcpy(fb->states[patch->state].out.data + patch->offset, digits, 10);
    }

    if (!flow_write_indent(emit, fb->base_indent) ||
        !out_puts(&emit->out, "local __pc = ") ||
        !out_put_int(&emit->out, entry_state) ||
        !out_putc(&emit->out, '\n'))
        return 0;
    for (i = 0; i < fb->temp_count; i++) {
        if (!flow_write_indent(emit, fb->base_indent) ||
            !out_puts(&emit->out, "local ") ||
            !out_puts(&emit->out, fb->temps[i].name) ||
            !out_putc(&emit->out, '\n'))
            return 0;
    }
    if (fb->has_gosub) {
        if (!flow_write_indent(emit, fb->base_indent) ||
            !out_puts(&emit->out, "local __stack = {}\n"))
            return 0;
    }
    if (!flow_write_indent(emit, fb->base_indent) ||
        !out_puts(&emit->out, "while __pc >= 0 do\n"))
        return 0;
    for (i = 0; i < fb->state_count; i++) {
        if (!flow_write_indent(emit, fb->base_indent + 1) ||
            !out_puts(&emit->out, i == 0 ? "if " : "elseif ") ||
            !out_puts(&emit->out, "__pc == ") ||
            !out_put_int(&emit->out, fb->states[i].id) ||
            !out_puts(&emit->out, " then\n") ||
            !out_write(&emit->out, fb->states[i].out.data,
                       fb->states[i].out.len))
            return 0;
    }
    if (!flow_write_indent(emit, fb->base_indent + 1) ||
        !out_puts(&emit->out, "else\n") ||
        !flow_write_indent(emit, fb->base_indent + 2) ||
        !out_puts(&emit->out, "__pc = -1\n") ||
        !flow_write_indent(emit, fb->base_indent + 1) ||
        !out_puts(&emit->out, "end\n") ||
        !flow_write_indent(emit, fb->base_indent) ||
        !out_puts(&emit->out, "end\n"))
        return 0;
    return !emit->out.failed;
}

static int emit_flow_function_body(blitz_lua_emit *emit, blitz_stmt *body,
                                   int base_indent)
{
    flow_builder *fb = flow_create(emit, 0, 0, base_indent);
    int state;
    int result;
    if (fb == 0)
        return 0;
    state = flow_new_state(fb);
    if (state < 0) {
        flow_destroy(fb);
        return 0;
    }
    result = flow_compile_list(fb, body, &state) &&
             flow_finish(fb, 0);
    flow_destroy(fb);
    return result;
}

static int emit_flow_main_items(blitz_lua_emit *emit, blitz_program *program,
                                int base_indent, int has_gosub)
{
    flow_builder *fb = flow_create(emit, 1, has_gosub, base_indent);
    blitz_item *item;
    int state;
    int result;
    if (fb == 0)
        return 0;
    state = flow_new_state(fb);
    if (state < 0) {
        flow_destroy(fb);
        return 0;
    }
    result = 1;
    item = program->items;
    while (item != 0 && result) {
        if (item->kind == BLITZ_ITEM_STMT)
            result = flow_compile_list(fb, item->stmt, &state);
        item = item->next;
    }
    if (result)
        result = flow_finish(fb, 0);
    flow_destroy(fb);
    return result;
}

/* ---- collection -------------------------------------------------------- */

static int collect_types(blitz_lua_emit *emit)
{
    blitz_item *item;
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_TYPE) {
            lua_type *type;
            if (type_find(emit, item->type->name) != 0)
                return emit_fail(emit, item->type->pos, "duplicate type");
            if (emit->type_count >= LUA_EMIT_MAX_TYPES)
                return emit_fail(emit, item->type->pos, "too many types");
            type = &emit->types[emit->type_count];
            memset(type, 0, sizeof(*type));
            type->id = emit->type_count;
            str_copy(type->name, (int)sizeof(type->name), item->type->name);
            lower_name("bt_", item->type->name, type->lua_name,
                       (int)sizeof(type->lua_name));
            type->ast = item->type;
            emit->type_count++;
        }
        item = item->next;
    }
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_TYPE) {
            lua_type *type = type_find(emit, item->type->name);
            blitz_var_decl *decl = item->type->fields;
            while (decl != 0) {
                lua_field *field;
                char type_name[LUA_EMIT_NAME];
                lua_kind kind = kind_from_tag(emit, decl->tag, type_name,
                                              (int)sizeof(type_name));
                int size = 1;
                if (kind == (lua_kind)-1)
                    return emit_fail(emit, decl->pos, "unknown field type");
                if (decl->is_vector) {
                    if (decl->bounds == 0 || !decl->bounds->sem_const ||
                        decl->bounds->sem_int <= 0)
                        return emit_fail(emit, decl->pos,
                                         "field vector size must be constant");
                    size = decl->bounds->sem_int;
                }
                if (type->field_count >= LUA_EMIT_MAX_FIELDS ||
                    type->cells + size > 64)
                    return emit_fail(emit, decl->pos, "too many object fields");
                field = &type->fields[type->field_count++];
                str_copy(field->name, (int)sizeof(field->name), decl->name);
                field->kind = kind;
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

static int collect_dim_arrays_stmt(blitz_lua_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;
        if (stmt->kind == BLITZ_STMT_DIM) {
            lua_array *array = array_find(emit, stmt->name);
            if (array == 0) {
                char type_name[LUA_EMIT_NAME];
                lua_kind kind;
                blitz_expr *bound;
                if (emit->array_count >= LUA_EMIT_MAX_ARRAYS)
                    return emit_fail(emit, stmt->pos, "too many arrays");
                kind = kind_from_tag(emit, stmt->tag, type_name,
                                     (int)sizeof(type_name));
                if (kind == (lua_kind)-1)
                    return emit_fail(emit, stmt->pos, "unknown array type");
                array = &emit->arrays[emit->array_count++];
                memset(array, 0, sizeof(*array));
                str_copy(array->name, (int)sizeof(array->name), stmt->name);
                lower_name("bg_arr_", stmt->name, array->lua_name,
                           (int)sizeof(array->lua_name));
                array->kind = kind;
                str_copy(array->type_name, (int)sizeof(array->type_name), type_name);
                bound = stmt->a;
                while (bound != 0) {
                    array->dims++;
                    bound = bound->next;
                }
            }
        }
        if (!collect_dim_arrays_stmt(emit, stmt->body) ||
            !collect_dim_arrays_stmt(emit, stmt->else_body) ||
            !collect_dim_arrays_stmt(emit, stmt->default_body))
            return 0;
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_dim_arrays_stmt(emit, case_node->body))
                return 0;
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_arrays(blitz_lua_emit *emit)
{
    blitz_item *item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT &&
            !collect_dim_arrays_stmt(emit, item->stmt))
            return 0;
        if (item->kind == BLITZ_ITEM_FUNCTION &&
            !collect_dim_arrays_stmt(emit, item->func->body))
            return 0;
        item = item->next;
    }
    return 1;
}

static int collect_data_stmt(blitz_lua_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;
        if (stmt->kind == BLITZ_STMT_LABEL) {
            if (!add_label(emit, stmt->name, emit->data_count, stmt->pos))
                return 0;
        } else if (stmt->kind == BLITZ_STMT_DATA) {
            blitz_expr *value = stmt->a;
            while (value != 0) {
                lua_kind kind = expr_kind(value);
                if (emit->data_count >= LUA_EMIT_MAX_DATA)
                    return emit_fail(emit, stmt->pos, "too many Data values");
                emit->data[emit->data_count].kind = kind;
                emit->data[emit->data_count].value = value;
                emit->data_count++;
                value = value->next;
            }
        }
        if (!collect_data_stmt(emit, stmt->body) ||
            !collect_data_stmt(emit, stmt->else_body) ||
            !collect_data_stmt(emit, stmt->default_body))
            return 0;
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_data_stmt(emit, case_node->body))
                return 0;
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_data(blitz_lua_emit *emit)
{
    blitz_item *item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT &&
            !collect_data_stmt(emit, item->stmt))
            return 0;
        item = item->next;
    }
    return 1;
}

static void function_label_key(const lua_func *func, const char *name,
                               char *out, int capacity)
{
    str_copy(out, capacity, func != 0 ? func->name : "");
    str_append(out, capacity, ":");
    str_append(out, capacity, name != 0 ? name : "");
}

static int collect_function_labels_stmt(blitz_lua_emit *emit, lua_func *func,
                                        blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;
        if (stmt->kind == BLITZ_STMT_LABEL && stmt->name != 0) {
            char key[LUA_EMIT_NAME * 2];
            function_label_key(func, stmt->name, key, (int)sizeof(key));
            if (!add_label(emit, key, 0, stmt->pos))
                return 0;
        }
        if (!collect_function_labels_stmt(emit, func, stmt->body) ||
            !collect_function_labels_stmt(emit, func, stmt->else_body) ||
            !collect_function_labels_stmt(emit, func, stmt->default_body))
            return 0;
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_function_labels_stmt(emit, func, case_node->body))
                return 0;
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_function_labels(blitz_lua_emit *emit)
{
    int i;
    for (i = 0; i < emit->func_count; i++) {
        if (!collect_function_labels_stmt(emit, &emit->funcs_table[i],
                                          emit->funcs_table[i].ast->body))
            return 0;
    }
    return 1;
}

static int collect_globals_and_functions(blitz_lua_emit *emit)
{
    blitz_item *item;
    if (!collect_types(emit) || !collect_arrays(emit) || !collect_data(emit))
        return 0;
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_VAR && item->var->kind == BLITZ_DECL_GLOBAL) {
            if (!global_add(emit, item->var))
                return 0;
            if (emit->global_decl_count >= LUA_EMIT_MAX_GLOBALS)
                return emit_fail(emit, item->var->pos, "too many globals");
            emit->global_decls[emit->global_decl_count++] = item->var;
        } else if (item->kind == BLITZ_ITEM_FUNCTION) {
            lua_func *func;
            char type_name[LUA_EMIT_NAME];
            lua_kind ret;
            if (func_find(emit, item->func->name) != 0)
                return emit_fail(emit, item->func->pos, "duplicate function");
            if (emit->func_count >= LUA_EMIT_MAX_FUNCS)
                return emit_fail(emit, item->func->pos, "too many functions");
            ret = kind_from_tag(emit, item->func->tag, type_name,
                                (int)sizeof(type_name));
            if (ret == (lua_kind)-1)
                return emit_fail(emit, item->func->pos, "unknown return type");
            func = &emit->funcs_table[emit->func_count++];
            memset(func, 0, sizeof(*func));
            str_copy(func->name, (int)sizeof(func->name), item->func->name);
            lower_name("bf_", item->func->name, func->lua_name,
                       (int)sizeof(func->lua_name));
            func->ast = item->func;
            func->ret = ret;
            str_copy(func->ret_type_name, (int)sizeof(func->ret_type_name),
                     type_name);
        }
        item = item->next;
    }
    return collect_function_labels(emit);
}

static int collect_expr_locals(blitz_lua_emit *emit, blitz_expr *expr)
{
    while (expr != 0) {
        if (expr->kind == BLITZ_EXPR_VAR && expr->a == 0 && !expr->sem_const) {
            if (var_find(emit, expr->name) == 0) {
                char type_name[LUA_EMIT_NAME];
                const char *tname = blitz_sem_expr_type_name(expr);
                lua_kind kind = expr_kind(expr);
                str_copy(type_name, (int)sizeof(type_name),
                         (kind == LK_OBJECT || kind == LK_POINTER) ? tname : "");
                if (!scope_add(emit, emit->scope, expr->name, kind, type_name, 0,
                               expr->pos))
                    return 0;
            }
        }
        if (expr->a != 0 && !collect_expr_locals(emit, expr->a))
            return 0;
        if (expr->b != 0 && !collect_expr_locals(emit, expr->b))
            return 0;
        expr = expr->next;
    }
    return 1;
}

static int collect_explicit_decls(blitz_lua_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;
        if (stmt->kind == BLITZ_STMT_LOCAL) {
            char type_name[LUA_EMIT_NAME];
            lua_kind kind;
            lua_var *var;
            kind = kind_from_tag(emit, stmt->tag, type_name, (int)sizeof(type_name));
            if (kind == (lua_kind)-1)
                return emit_fail(emit, stmt->pos, "unknown local type");
            if (scope_find(emit->scope, stmt->name) == 0) {
                if (!scope_add(emit, emit->scope, stmt->name, kind, type_name, 0,
                               stmt->pos))
                    return 0;
            }
            var = scope_find(emit->scope, stmt->name);
            if (stmt->b != 0) {
                if (!stmt->b->sem_const || stmt->b->sem_int <= 0 ||
                    stmt->b->next != 0)
                    return emit_fail(emit, stmt->pos,
                                     "local vector size must be a positive constant");
                var->is_vector = 1;
                var->vector_size = stmt->b->sem_int;
            }
        }
        if (!collect_explicit_decls(emit, stmt->body) ||
            !collect_explicit_decls(emit, stmt->else_body) ||
            !collect_explicit_decls(emit, stmt->default_body))
            return 0;
        case_node = stmt->cases;
        while (case_node != 0) {
            if (!collect_explicit_decls(emit, case_node->body))
                return 0;
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int collect_stmt_locals(blitz_lua_emit *emit, blitz_stmt *stmt)
{
    while (stmt != 0) {
        blitz_case *case_node;
        if (stmt->a != 0 && !collect_expr_locals(emit, stmt->a))
            return 0;
        if (stmt->b != 0 && !collect_expr_locals(emit, stmt->b))
            return 0;
        if (stmt->c != 0 && !collect_expr_locals(emit, stmt->c))
            return 0;
        if (stmt->d != 0 && !collect_expr_locals(emit, stmt->d))
            return 0;
        if (!collect_stmt_locals(emit, stmt->body) ||
            !collect_stmt_locals(emit, stmt->else_body) ||
            !collect_stmt_locals(emit, stmt->default_body))
            return 0;
        case_node = stmt->cases;
        while (case_node != 0) {
            blitz_expr *value = case_node->values;
            while (value != 0) {
                if (!collect_expr_locals(emit, value))
                    return 0;
                value = value->next;
            }
            if (!collect_stmt_locals(emit, case_node->body))
                return 0;
            case_node = case_node->next;
        }
        stmt = stmt->next;
    }
    return 1;
}

static int emit_var_declarations(blitz_lua_emit *emit, lua_scope *scope,
                                 int include_params)
{
    int i;
    for (i = 0; i < scope->count; i++) {
        lua_var *var = &scope->vars[i];
        if (!include_params && var->is_param)
            continue;
        if (!emit_indent(emit) || !out_puts(&emit->out, "local ") ||
            !out_puts(&emit->out, var->lua_name) || !out_puts(&emit->out, " = "))
            return 0;
        if (var->is_vector) {
            if (!out_puts(&emit->out, "__sb_dim(") ||
                !out_put_int(&emit->out, kind_code(var->kind)) ||
                !out_puts(&emit->out, ", 1, ") ||
                !out_put_int(&emit->out, var->vector_size) ||
                !out_putc(&emit->out, ')'))
                return 0;
        } else if (!out_puts(&emit->out, default_lua_for_kind(var->kind))) {
            return 0;
        }
        if (!out_putc(&emit->out, '\n'))
            return 0;
    }
    return 1;
}

static int emit_function(blitz_lua_emit *emit, lua_func *func)
{
    lua_scope scope;
    blitz_var_decl *param;
    int first = 1;

    memset(&scope, 0, sizeof(scope));
    emit->scope = &scope;
    emit->current_func = func;
    emit->current_return = func->ret;
    str_copy(emit->current_return_type, (int)sizeof(emit->current_return_type),
             func->ret_type_name);

    param = func->ast->params;
    while (param != 0) {
        char type_name[LUA_EMIT_NAME];
        lua_kind kind = kind_from_tag(emit, param->tag, type_name,
                                      (int)sizeof(type_name));
        if (kind == (lua_kind)-1)
            return emit_fail(emit, param->pos, "unknown parameter type");
        if (!scope_add(emit, &scope, param->name, kind, type_name, 1, param->pos))
            return 0;
        param = param->next;
    }
    if (!collect_explicit_decls(emit, func->ast->body) ||
        !collect_stmt_locals(emit, func->ast->body))
        return 0;

    if (!out_puts(&emit->out, func->lua_name) || !out_puts(&emit->out, " = function("))
        return 0;
    param = func->ast->params;
    while (param != 0) {
        lua_var *var = scope_find(&scope, param->name);
        if (!first && !out_puts(&emit->out, ", "))
            return 0;
        first = 0;
        if (var == 0 || !out_puts(&emit->out, var->lua_name))
            return 0;
        param = param->next;
    }
    if (!out_puts(&emit->out, ")\n"))
        return 0;
    emit->indent = 1;
    if (!emit_var_declarations(emit, &scope, 0))
        return 0;
    if ((flow_scan_list(func->ast->body) & 1) != 0) {
        if (!emit_flow_function_body(emit, func->ast->body, 1))
            return 0;
    } else if (!emit_stmt_list(emit, func->ast->body)) {
        return 0;
    }
    emit->indent = 0;
    if (!out_puts(&emit->out, "end\n\n"))
        return 0;
    emit->scope = 0;
    emit->current_func = 0;
    return 1;
}

static int emit_type_definitions(blitz_lua_emit *emit)
{
    int i, j;
    for (i = 0; i < emit->type_count; i++) {
        lua_type *type = &emit->types[i];
        if (!out_puts(&emit->out, "__sb_define_type(") ||
            !out_put_int(&emit->out, type->id))
            return 0;
        if (type->field_count > 0) {
            if (!out_puts(&emit->out, ", {"))
                return 0;
            for (j = 0; j < type->field_count; j++) {
                lua_field *field = &type->fields[j];
                if (j != 0 && !out_puts(&emit->out, ", "))
                    return 0;
                if (!out_putc(&emit->out, '{') ||
                    !out_put_int(&emit->out, field->offset) ||
                    !out_puts(&emit->out, ", ") ||
                    !out_put_int(&emit->out, kind_code(field->kind)) ||
                    !out_puts(&emit->out, ", ") ||
                    !out_put_int(&emit->out, field->size) ||
                    !out_putc(&emit->out, '}'))
                    return 0;
            }
            if (!out_putc(&emit->out, '}'))
                return 0;
        }
        if (!out_puts(&emit->out, ")\n"))
            return 0;
    }
    if (emit->type_count > 0 && !out_putc(&emit->out, '\n'))
        return 0;
    return 1;
}

static int emit_global_inits(blitz_lua_emit *emit)
{
    int i;
    for (i = 0; i < emit->global_count; i++) {
        lua_var *var = &emit->globals[i];
        if (!out_puts(&emit->out, var->lua_name) || !out_puts(&emit->out, " = "))
            return 0;
        if (var->is_vector) {
            if (!out_puts(&emit->out, "__sb_dim(") ||
                !out_put_int(&emit->out, kind_code(var->kind)) ||
                !out_puts(&emit->out, ", 1, ") ||
                !out_put_int(&emit->out, var->vector_size) ||
                !out_putc(&emit->out, ')'))
                return 0;
        } else if (!out_puts(&emit->out, default_lua_for_kind(var->kind))) {
            return 0;
        }
        if (!out_putc(&emit->out, '\n'))
            return 0;
    }
    for (i = 0; i < emit->global_decl_count; i++) {
        blitz_var_decl *decl = emit->global_decls[i];
        if (decl->init != 0) {
            blitz_expr target;
            memset(&target, 0, sizeof(target));
            target.kind = BLITZ_EXPR_VAR;
            target.pos = decl->pos;
            target.name = decl->name;
            if (!emit_assign(emit, &target, decl->init))
                return 0;
        }
    }
    return 1;
}

static int emit_data_setup(blitz_lua_emit *emit)
{
    int i;
    if (!out_puts(&emit->out, "__sb_data_reset()\n"))
        return 0;
    for (i = 0; i < emit->data_count; i++) {
        lua_data_item *item = &emit->data[i];
        if (item->kind == LK_INT) {
            if (!out_puts(&emit->out, "__sb_data_add_int(") ||
                !out_put_int(&emit->out, item->value->sem_int) ||
                !out_puts(&emit->out, ")\n"))
                return 0;
        } else if (item->kind == LK_FLOAT) {
            if (!out_puts(&emit->out, "__sb_data_add_float(") ||
                !emit_float_literal(emit, item->value->sem_float) ||
                !out_puts(&emit->out, ")\n"))
                return 0;
        } else if (item->kind == LK_STRING) {
            if (!out_puts(&emit->out, "__sb_data_add_string(") ||
                !emit_lua_string(emit, item->value->sem_string != 0
                                          ? item->value->sem_string : "") ||
                !out_puts(&emit->out, ")\n"))
                return 0;
        } else {
            return emit_fail(emit, item->value->pos,
                             "Data value is not a basic type");
        }
    }
    return 1;
}

static int emit_main(blitz_lua_emit *emit)
{
    blitz_item *item;
    int i;

    memset(&emit->main_scope, 0, sizeof(emit->main_scope));
    emit->scope = &emit->main_scope;
    emit->current_func = 0;
    emit->current_return = LK_VOID;
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!collect_explicit_decls(emit, item->stmt))
                return 0;
        }
        item = item->next;
    }
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!collect_stmt_locals(emit, item->stmt))
                return 0;
        }
        item = item->next;
    }
    emit->indent = 0;
    if (!emit_var_declarations(emit, &emit->main_scope, 0))
        return 0;
    if (!emit_data_setup(emit))
        return 0;
    if (!emit_global_inits(emit))
        return 0;
    {
        int flow_mask = 0;
        item = emit->program->items;
        while (item != 0) {
            if (item->kind == BLITZ_ITEM_STMT)
                flow_mask |= flow_scan_list(item->stmt);
            item = item->next;
        }
        if (flow_mask != 0) {
            if (!emit_flow_main_items(emit, emit->program, emit->indent,
                                      (flow_mask & 2) != 0))
                return 0;
            emit->scope = 0;
            return 1;
        }
    }
    item = emit->program->items;
    while (item != 0) {
        if (item->kind == BLITZ_ITEM_STMT) {
            if (!emit_stmt_list(emit, item->stmt))
                return 0;
        }
        item = item->next;
    }
    (void)i;
    emit->scope = 0;
    return 1;
}

static int assemble(blitz_lua_emit *emit)
{
    int i;
    out_reset(&emit->out);
    if (!out_puts(&emit->out, "-- Generated by SteelBasic Lua emitter\n") ||
        !out_puts(&emit->out, "-- Private runtime helpers are supplied by the host.\n\n"))
        return 0;
    if (!emit_type_definitions(emit))
        return 0;
    if (emit->func_count > 0) {
        if (!out_puts(&emit->out, "local "))
            return 0;
        for (i = 0; i < emit->func_count; i++) {
            if (i != 0 && !out_puts(&emit->out, ", "))
                return 0;
            if (!out_puts(&emit->out, emit->funcs_table[i].lua_name))
                return 0;
        }
        if (!out_puts(&emit->out, "\n\n"))
            return 0;
    }
    if (emit->funcs.len > 0 && !out_write(&emit->out, emit->funcs.data, emit->funcs.len))
        return 0;
    if (emit->body.len > 0 && !out_write(&emit->out, emit->body.data, emit->body.len))
        return 0;
    return !emit->out.failed;
}

blitz_lua_emit *blitz_lua_emit_create(void)
{
    blitz_lua_emit *emit = (blitz_lua_emit *)malloc(sizeof(blitz_lua_emit));
    if (emit == 0)
        return 0;
    memset(emit, 0, sizeof(*emit));
    out_init(&emit->funcs);
    out_init(&emit->body);
    out_init(&emit->out);
    return emit;
}

void blitz_lua_emit_destroy(blitz_lua_emit *emit)
{
    if (emit == 0)
        return;
    out_free(&emit->funcs);
    out_free(&emit->body);
    out_free(&emit->out);
    free(emit);
}

int blitz_lua_emit_program(blitz_lua_emit *emit, blitz_program *program,
                           const char *source)
{
    int i;
    if (emit == 0 || program == 0)
        return 0;
    emit->program = program;
    emit->source = source != 0 ? source : "<memory>";
    emit->failed = 0;
    emit->error[0] = '\0';
    emit->error_pos.file = emit->source;
    emit->error_pos.line = 0;
    emit->error_pos.column = 0;
    emit->type_count = 0;
    emit->func_count = 0;
    emit->array_count = 0;
    emit->data_count = 0;
    emit->label_count = 0;
    emit->global_count = 0;
    emit->global_decl_count = 0;
    emit->next_temp = 0;
    out_reset(&emit->funcs);
    out_reset(&emit->body);
    out_reset(&emit->out);

    if (!collect_globals_and_functions(emit))
        return 0;

    emit->out = emit->funcs;
    out_init(&emit->funcs);
    emit->indent = 0;
    for (i = 0; i < emit->func_count; i++) {
        if (!emit_function(emit, &emit->funcs_table[i])) {
            emit->funcs = emit->out;
            out_init(&emit->out);
            return 0;
        }
    }
    emit->funcs = emit->out;
    out_init(&emit->out);

    if (!emit_main(emit)) {
        emit->body = emit->out;
        out_init(&emit->out);
        return 0;
    }
    emit->body = emit->out;
    out_init(&emit->out);
    return assemble(emit);
}

const char *blitz_lua_emit_output(const blitz_lua_emit *emit)
{
    return emit != 0 && emit->out.data != 0 ? emit->out.data : "";
}

const char *blitz_lua_emit_error(const blitz_lua_emit *emit)
{
    return emit != 0 ? emit->error : "emitter error";
}

const blitz_pos *blitz_lua_emit_error_pos(const blitz_lua_emit *emit)
{
    return emit != 0 ? &emit->error_pos : 0;
}
