/*
 * blitz_sem.c - BlitzBasic semantic analysis and constant folding.
 *
 * This pass resolves names and type tags, checks function/API signatures and
 * scopes, validates field and array use, and folds constant expressions using
 * IEEE-754 single precision floats. It deliberately has no code generation.
 */

#include "blitz_sem.h"

#include <stdlib.h>
#include <string.h>

#include "blitz_binding.h"
#include "blitz_builtin.h"
#include "core/arena.h"
#include "core/float_util.h"
#include "core/str.h"

#define SEM_ARENA_BYTES (1024 * 1024)
#define SEM_MAX_DIMS 8
#define SEM_MAX_PARAMS 24
#define SEM_ERROR_MAX 256

typedef enum {
    SEM_TYPE_INT = 0,
    SEM_TYPE_FLOAT,
    SEM_TYPE_STRING,
    SEM_TYPE_OBJECT,
    SEM_TYPE_OPAQUE,
    SEM_TYPE_RAW,
    SEM_TYPE_NULL,
    SEM_TYPE_VOID
} sem_type_kind;

typedef struct sem_type sem_type;
typedef struct sem_field sem_field;

struct sem_field {
    const char *name;
    sem_type *type;
    int is_vector;
    i32_t vector_size;
    sem_field *next;
};

struct sem_type {
    sem_type_kind kind;
    const char *name;
    blitz_type *ast;
    sem_field *fields;
    sem_type *next;
};

typedef enum {
    SEM_VAR_GLOBAL = 0,
    SEM_VAR_LOCAL,
    SEM_VAR_PARAM,
    SEM_VAR_CONST
} sem_var_kind;

typedef struct sem_var {
    sem_var_kind kind;
    const char *name;
    sem_type *type;
    int is_vector;
    i32_t vector_size;
    int has_const;
    i32_t const_int;
    f32_t const_float;
    const char *const_string;
    blitz_expr *init;
    struct sem_var *next;
} sem_var;

typedef struct sem_array {
    const char *name;
    sem_type *type;
    int dims;
    i32_t sizes[SEM_MAX_DIMS];
    int has_sizes;
    blitz_expr *bounds;
    struct sem_array *next;
} sem_array;

typedef struct sem_func {
    const char *name;
    sem_type *ret;
    sem_var *params;
    blitz_func *ast;
    struct sem_func *next;
} sem_func;

typedef struct sem_label {
    const char *name;
    blitz_pos pos;
    struct sem_label *next;
} sem_label;

typedef struct sem_scope {
    sem_var *vars;
    sem_label *labels;
    int loop_depth;
    int is_main;
} sem_scope;

struct blitz_sem {
    arena arena;
    u8_t *arena_data;
    sem_type *types;
    sem_func *funcs;
    sem_var *globals;
    sem_array *arrays;
    sem_scope main_scope;
    sem_scope *scope;
    sem_func *current_func;
    blitz_program *program;
    sem_type *type_int;
    sem_type *type_float;
    sem_type *type_string;
    sem_type *type_ptr;
    sem_type *type_null;
    sem_type *type_void;
    char error[SEM_ERROR_MAX];
    blitz_pos error_pos;
    int failed;
};

static sem_type *sem_expr(blitz_sem *sem, blitz_expr *expr);
static void sem_stmt_list(blitz_sem *sem, blitz_stmt *stmt);
static void sem_stmt(blitz_sem *sem, blitz_stmt *stmt);
static sem_type *sem_lvalue(blitz_sem *sem, blitz_expr *expr);

static void *sem_alloc(blitz_sem *sem, int size)
{
    void *p = arena_alloc(&sem->arena, size, (int)sizeof(void *));

    if (p == 0) {
        if (!sem->failed) {
            sem->failed = 1;
            sem->error_pos.file = "";
            sem->error_pos.line = 1;
            sem->error_pos.column = 1;
            str_copy(sem->error, (int)sizeof(sem->error), "out of semantic memory");
        }
        return 0;
    }
    memset(p, 0, (size_t)size);
    return p;
}

static sem_type *new_type(blitz_sem *sem, sem_type_kind kind, const char *name)
{
    sem_type *type = (sem_type *)sem_alloc(sem, (int)sizeof(sem_type));

    if (type != 0) {
        type->kind = kind;
        type->name = name;
    }
    return type;
}

static sem_var *new_var(blitz_sem *sem, sem_var_kind kind, const char *name,
                        sem_type *type)
{
    sem_var *var = (sem_var *)sem_alloc(sem, (int)sizeof(sem_var));

    if (var != 0) {
        var->kind = kind;
        var->name = name;
        var->type = type;
    }
    return var;
}

static sem_array *new_array(blitz_sem *sem, const char *name, sem_type *type,
                            int dims)
{
    sem_array *array = (sem_array *)sem_alloc(sem, (int)sizeof(sem_array));

    if (array != 0) {
        array->name = name;
        array->type = type;
        array->dims = dims;
    }
    return array;
}

static sem_func *new_func(blitz_sem *sem, const char *name, sem_type *ret,
                          blitz_func *ast)
{
    sem_func *func = (sem_func *)sem_alloc(sem, (int)sizeof(sem_func));

    if (func != 0) {
        func->name = name;
        func->ret = ret;
        func->ast = ast;
    }
    return func;
}

static sem_label *new_label(blitz_sem *sem, const char *name, blitz_pos pos)
{
    sem_label *label = (sem_label *)sem_alloc(sem, (int)sizeof(sem_label));

    if (label != 0) {
        label->name = name;
        label->pos = pos;
    }
    return label;
}

static sem_scope *new_scope(blitz_sem *sem, int is_main)
{
    sem_scope *scope = (sem_scope *)sem_alloc(sem, (int)sizeof(sem_scope));

    if (scope != 0) {
        scope->is_main = is_main;
    }
    return scope;
}

static void sem_fail_at(blitz_sem *sem, blitz_pos pos, const char *message)
{
    if (sem->failed) {
        return;
    }
    sem->failed = 1;
    sem->error_pos = pos;
    str_copy(sem->error, (int)sizeof(sem->error), message);
}

static void sem_fail_expr(blitz_sem *sem, const blitz_expr *expr, const char *message)
{
    sem_fail_at(sem, expr != 0 ? expr->pos : sem->error_pos, message);
}

static void sem_fail_stmt(blitz_sem *sem, const blitz_stmt *stmt, const char *message)
{
    sem_fail_at(sem, stmt != 0 ? stmt->pos : sem->error_pos, message);
}

static int sem_numeric(const sem_type *type)
{
    return type != 0 && (type->kind == SEM_TYPE_INT || type->kind == SEM_TYPE_FLOAT);
}

static int sem_object_or_null(const sem_type *type)
{
    return type != 0 && (type->kind == SEM_TYPE_OBJECT || type->kind == SEM_TYPE_NULL);
}

static int sem_pointer_like(const sem_type *type)
{
    return type != 0 && (type->kind == SEM_TYPE_OBJECT ||
                         type->kind == SEM_TYPE_OPAQUE ||
                         type->kind == SEM_TYPE_RAW ||
                         type->kind == SEM_TYPE_NULL);
}

static int sem_can_assign(const sem_type *dest, const sem_type *src)
{
    if (dest == 0 || src == 0) {
        return 0;
    }
    if (dest == src) {
        return 1;
    }
    /* Numeric widening is allowed (int -> float), but narrowing float -> int
       requires an explicit Int() cast. Strings never convert implicitly. */
    if (dest->kind == SEM_TYPE_INT &&
        (src->kind == SEM_TYPE_INT || src->kind == SEM_TYPE_NULL)) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_FLOAT &&
        (src->kind == SEM_TYPE_FLOAT || src->kind == SEM_TYPE_INT)) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_STRING && src->kind == SEM_TYPE_STRING) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_OBJECT && src->kind == SEM_TYPE_NULL) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_NULL && src->kind == SEM_TYPE_OBJECT) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_OBJECT && src->kind == SEM_TYPE_OBJECT) {
        return dest == src;
    }
    if (dest->kind == SEM_TYPE_OPAQUE) {
        if (src == dest || src->kind == SEM_TYPE_NULL) {
            return 1;
        }
        if (dest->name != 0 && str_eq(dest->name, "Entity") &&
            src->kind == SEM_TYPE_OPAQUE && src->name != 0) {
            /* Every concrete scene node type is an Entity at the C ABI. */
            if (str_eq(src->name, "Camera") || str_eq(src->name, "Light") ||
                str_eq(src->name, "Model") || str_eq(src->name, "Sprite") ||
                str_eq(src->name, "ParticleSystem") || str_eq(src->name, "Terrain")) {
                return 1;
            }
        }
    }
    if (dest->kind == SEM_TYPE_NULL && src->kind == SEM_TYPE_OPAQUE) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_RAW &&
        (src->kind == SEM_TYPE_RAW || src->kind == SEM_TYPE_NULL)) {
        return 1;
    }
    if (dest->kind == SEM_TYPE_NULL && src->kind == SEM_TYPE_RAW) {
        return 1;
    }
    return 0;
}

static sem_type *find_type(blitz_sem *sem, const char *name)
{
    sem_type *type;

    if (name == 0) {
        return 0;
    }
    if (blitz_name_eq(name, "Int")) {
        return sem->type_int;
    }
    if (blitz_name_eq(name, "Float")) {
        return sem->type_float;
    }
    if (blitz_name_eq(name, "String")) {
        return sem->type_string;
    }
    type = sem->types;
    while (type != 0) {
        if (blitz_name_eq(type->name, name)) {
            return type;
        }
        type = type->next;
    }
    return 0;
}

static sem_func *find_func(blitz_sem *sem, const char *name)
{
    sem_func *func = sem->funcs;

    while (func != 0) {
        if (blitz_name_eq(func->name, name)) {
            return func;
        }
        func = func->next;
    }
    return 0;
}

static sem_var *find_var_list(sem_var *var, const char *name)
{
    while (var != 0) {
        if (blitz_name_eq(var->name, name)) {
            return var;
        }
        var = var->next;
    }
    return 0;
}

static sem_var *find_local(blitz_sem *sem, const char *name)
{
    return sem->scope != 0 ? find_var_list(sem->scope->vars, name) : 0;
}

static sem_var *find_global(blitz_sem *sem, const char *name)
{
    return find_var_list(sem->globals, name);
}

static sem_array *find_array(blitz_sem *sem, const char *name)
{
    sem_array *array = sem->arrays;

    while (array != 0) {
        if (blitz_name_eq(array->name, name)) {
            return array;
        }
        array = array->next;
    }
    return 0;
}

static sem_label *find_label(sem_scope *scope, const char *name)
{
    sem_label *label;

    if (scope == 0) {
        return 0;
    }
    label = scope->labels;
    while (label != 0) {
        if (blitz_name_eq(label->name, name)) {
            return label;
        }
        label = label->next;
    }
    return 0;
}

static int add_var(blitz_sem *sem, sem_var **head, sem_var *var, blitz_pos pos)
{
    if (find_var_list(*head, var->name) != 0) {
        sem_fail_at(sem, pos, "duplicate variable");
        return 0;
    }
    var->next = *head;
    *head = var;
    return 1;
}

static int add_global_var(blitz_sem *sem, sem_var *var, blitz_pos pos)
{
    return add_var(sem, &sem->globals, var, pos);
}

static int add_local_var(blitz_sem *sem, sem_var *var, blitz_pos pos)
{
    return add_var(sem, &sem->scope->vars, var, pos);
}

static int add_array(blitz_sem *sem, sem_array *array, blitz_pos pos)
{
    if (find_array(sem, array->name) != 0) {
        sem_fail_at(sem, pos, "duplicate array");
        return 0;
    }
    array->next = sem->arrays;
    sem->arrays = array;
    return 1;
}

static int add_label(blitz_sem *sem, const char *name, blitz_pos pos)
{
    sem_label *label;

    if (find_label(sem->scope, name) != 0) {
        sem_fail_at(sem, pos, "duplicate label");
        return 0;
    }
    label = new_label(sem, name, pos);
    if (label == 0) {
        return 0;
    }
    label->next = sem->scope->labels;
    sem->scope->labels = label;
    return 1;
}

static sem_type *get_opaque_type(blitz_sem *sem, const char *name,
                                 blitz_pos pos)
{
    sem_type *type;

    if (blitz_api_is_raw_type(name)) {
        return sem->type_ptr;
    }
    type = find_type(sem, name);
    if (type != 0) {
        if (type->kind == SEM_TYPE_OBJECT || type->kind == SEM_TYPE_OPAQUE) {
            return type;
        }
        sem_fail_at(sem, pos, "type name is not a custom type");
        return 0;
    }
    if (!blitz_api_is_opaque_type(name)) {
        sem_fail_at(sem, pos, "unknown custom type");
        return 0;
    }
    type = new_type(sem, SEM_TYPE_OPAQUE, name);
    if (type == 0) {
        return 0;
    }
    type->next = sem->types;
    sem->types = type;
    return type;
}

static sem_type *type_from_tag(blitz_sem *sem, const char *tag, sem_type *fallback,
                               blitz_pos pos)
{
    sem_type *type;

    if (tag == 0 || tag[0] == '\0') {
        return fallback != 0 ? fallback : sem->type_int;
    }
    if (strcmp(tag, "%") == 0) {
        return sem->type_int;
    }
    if (strcmp(tag, "#") == 0) {
        return sem->type_float;
    }
    if (strcmp(tag, "$") == 0) {
        return sem->type_string;
    }
    if (blitz_api_is_raw_type(tag)) {
        return sem->type_ptr;
    }
    type = find_type(sem, tag);
    if (type == 0) {
        if (!blitz_api_is_opaque_type(tag)) {
            sem_fail_at(sem, pos, "unknown custom type");
            return 0;
        }
        type = new_type(sem, SEM_TYPE_OPAQUE, tag);
        if (type == 0) {
            return 0;
        }
        type->next = sem->types;
        sem->types = type;
        return type;
    }
    if (type->kind != SEM_TYPE_OBJECT && type->kind != SEM_TYPE_OPAQUE) {
        sem_fail_at(sem, pos, "type name is not a custom type");
        return 0;
    }
    return type;
}

static sem_field *find_field(sem_type *type, const char *name)
{
    sem_field *field;

    if (type == 0 || type->kind != SEM_TYPE_OBJECT) {
        return 0;
    }
    field = type->fields;
    while (field != 0) {
        if (blitz_name_eq(field->name, name)) {
            return field;
        }
        field = field->next;
    }
    return 0;
}

static int add_field(blitz_sem *sem, sem_type *type, sem_field *field, blitz_pos pos)
{
    if (find_field(type, field->name) != 0) {
        sem_fail_at(sem, pos, "duplicate type field");
        return 0;
    }
    field->next = type->fields;
    type->fields = field;
    return 1;
}

int blitz_sem_parse_float(const char *text, f32_t *out);

static int parse_float_literal(const char *text, f32_t *out)
{
    char *end = 0;
    double value;

    if (text == 0 || text[0] == '\0') {
        return 0;
    }
    value = strtod(text, &end);
    if (end == text || (end != 0 && *end != '\0')) {
        return 0;
    }
    *out = (f32_t)value;
    return 1;
}

int blitz_sem_parse_float(const char *text, f32_t *out)
{
    return parse_float_literal(text, out);
}

static void set_const_int(blitz_expr *expr, i32_t value)
{
    expr->sem_const = 1;
    expr->sem_int = value;
    expr->sem_float = 0;
    expr->sem_string = 0;
}

static void set_const_float(blitz_expr *expr, f32_t value)
{
    expr->sem_const = 1;
    expr->sem_float = value;
    expr->sem_int = 0;
    expr->sem_string = 0;
}

static void set_const_string(blitz_expr *expr, const char *value)
{
    expr->sem_const = 1;
    expr->sem_string = value;
    expr->sem_int = 0;
    expr->sem_float = 0;
}

static int expr_const_int(const blitz_expr *expr, i32_t *out)
{
    if (expr == 0 || !expr->sem_const || expr->sem_type == 0) {
        return 0;
    }
    if (((sem_type *)expr->sem_type)->kind == SEM_TYPE_INT) {
        *out = expr->sem_int;
        return 1;
    }
    if (((sem_type *)expr->sem_type)->kind == SEM_TYPE_FLOAT) {
        *out = float_to_int_even(expr->sem_float);
        return 1;
    }
    return 0;
}

static int expr_const_float(const blitz_expr *expr, f32_t *out)
{
    if (expr == 0 || !expr->sem_const || expr->sem_type == 0) {
        return 0;
    }
    if (((sem_type *)expr->sem_type)->kind == SEM_TYPE_FLOAT) {
        *out = expr->sem_float;
        return 1;
    }
    if (((sem_type *)expr->sem_type)->kind == SEM_TYPE_INT) {
        *out = (f32_t)expr->sem_int;
        return 1;
    }
    return 0;
}

static const char *expr_const_string(const blitz_expr *expr)
{
    if (expr == 0 || !expr->sem_const || expr->sem_type == 0 ||
        ((sem_type *)expr->sem_type)->kind != SEM_TYPE_STRING) {
        return 0;
    }
    return expr->sem_string;
}

static sem_type *api_type(blitz_sem *sem, blitz_api_type type,
                          const char *type_name, blitz_pos pos)
{
    switch (type) {
    case BLITZ_API_VOID:
        return sem->type_void;
    case BLITZ_API_INT:
        return sem->type_int;
    case BLITZ_API_FLOAT:
        return sem->type_float;
    case BLITZ_API_STRING:
        return sem->type_string;
    case BLITZ_API_OPAQUE:
        if (type_name == 0 || type_name[0] == '\0') {
            sem_fail_at(sem, pos, "missing opaque type name");
            return 0;
        }
        if (!blitz_api_is_opaque_type(type_name)) {
            sem_fail_at(sem, pos, "unknown engine type");
            return 0;
        }
        {
            sem_type *type = find_type(sem, type_name);
            if (type != 0) {
                return type;
            }
            type = new_type(sem, SEM_TYPE_OPAQUE, type_name);
            if (type == 0) {
                return 0;
            }
            type->next = sem->types;
            sem->types = type;
            return type;
        }
    case BLITZ_API_RAW:
        return sem->type_ptr;
    }
    return sem->type_int;
}

static int default_value(blitz_sem *sem, const char *text, sem_type *type,
                         blitz_pos pos)
{
    if (text == 0 || text[0] == '\0') {
        return 0;
    }
    if (type == sem->type_int) {
        (void)atoi(text);
        return 1;
    }
    if (type == sem->type_float) {
        f32_t value;

        if (!parse_float_literal(text, &value)) {
            sem_fail_at(sem, pos, "invalid float default");
            return 0;
        }
        return 1;
    }
    if (type == sem->type_string) {
        if (text[0] == '"') {
            return 1;
        }
        sem_fail_at(sem, pos, "invalid string default");
        return 0;
    }
    if (type->kind == SEM_TYPE_OPAQUE || type->kind == SEM_TYPE_RAW) {
        if (str_eq(text, "0") || blitz_name_eq(text, "Null")) {
            return 1;
        }
        sem_fail_at(sem, pos, "invalid pointer default");
        return 0;
    }
    return 1;
}

static const char *type_name(const sem_type *type)
{
    return type != 0 && type->name != 0 ? type->name : "<none>";
}

static sem_type *sem_condition(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *type = sem_expr(sem, expr);

    if (type == 0) {
        return 0;
    }
    if (sem_pointer_like(type)) {
        sem_fail_expr(sem, expr, "value used as a condition");
        return 0;
    }
    return sem->type_int;
}

static sem_type *sem_user_call(blitz_sem *sem, blitz_expr *expr, sem_func *func)
{
    blitz_expr *arg = expr->a;
    sem_var *param = func->params;
    sem_type *ret = func->ret;

    while (param != 0) {
        if (arg != 0) {
            sem_type *arg_type = sem_expr(sem, arg);
            if (arg_type == 0) {
                return 0;
            }
            if (!sem_can_assign(param->type, arg_type)) {
                sem_fail_expr(sem, arg, "parameter type mismatch");
                return 0;
            }
            arg = arg->next;
        } else if (param->init == 0) {
            sem_fail_expr(sem, expr, "not enough parameters");
            return 0;
        }
        param = param->next;
    }
    if (arg != 0) {
        sem_fail_expr(sem, expr, "too many parameters");
        return 0;
    }
    if (expr->tag != 0 && expr->tag[0] != '\0') {
        sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
        if (tag_type == 0) {
            return 0;
        }
        if (tag_type != ret) {
            sem_fail_expr(sem, expr, "incorrect function return type");
            return 0;
        }
    }
    return ret;
}

static sem_type *sem_api_call(blitz_sem *sem, blitz_expr *expr,
                              const blitz_api_func *func)
{
    blitz_expr *arg = expr->a;
    int i;
    sem_type *ret = api_type(sem, func->ret, func->ret_type, expr->pos);

    if (ret == 0) {
        return 0;
    }
    for (i = 0; i < func->param_count; i++) {
        sem_type *param_type = api_type(sem, func->params[i],
                                        func->param_types[i], expr->pos);

        if (param_type == 0) {
            return 0;
        }

        if (arg != 0) {
            sem_type *arg_type = sem_expr(sem, arg);
            if (arg_type == 0) {
                return 0;
            }
            if (!sem_can_assign(param_type, arg_type)) {
                sem_fail_expr(sem, arg, "parameter type mismatch");
                return 0;
            }
            arg = arg->next;
        } else if (!default_value(sem, func->defaults[i], param_type, expr->pos)) {
            sem_fail_expr(sem, expr, "not enough parameters");
            return 0;
        }
    }
    if (arg != 0) {
        sem_fail_expr(sem, expr, "too many parameters");
        return 0;
    }
    if (expr->tag != 0 && expr->tag[0] != '\0') {
        sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
        if (tag_type == 0) {
            return 0;
        }
        if (tag_type != ret) {
            sem_fail_expr(sem, expr, "incorrect function return type");
            return 0;
        }
    }
    return ret;
}

static sem_type *sem_builtin_call(blitz_sem *sem, blitz_expr *expr,
                                  const blitz_lang_func *func)
{
    blitz_expr *arg = expr->a;
    int i;
    sem_type *ret;
    blitz_api_type rt = func->ret;

    if (func->kind != BLITZ_LANG_FUNCTION) {
        sem_fail_expr(sem, expr, "language keyword used as a function");
        return 0;
    }
    ret = api_type(sem, rt, "", expr->pos);
    if (ret == 0) {
        return 0;
    }
    for (i = 0; i < func->param_count; i++) {
        sem_type *param_type = api_type(sem, func->params[i], "", expr->pos);

        if (param_type == 0) {
            return 0;
        }

        if (arg != 0) {
            sem_type *arg_type = sem_expr(sem, arg);
            if (arg_type == 0) {
                return 0;
            }
            if (!sem_can_assign(param_type, arg_type)) {
                sem_fail_expr(sem, arg, "parameter type mismatch");
                return 0;
            }
            arg = arg->next;
        } else if (!default_value(sem, func->defaults[i], param_type, expr->pos)) {
            sem_fail_expr(sem, expr, "not enough parameters");
            return 0;
        }
    }
    if (arg != 0) {
        sem_fail_expr(sem, expr, "too many parameters");
        return 0;
    }
    if (expr->tag != 0 && expr->tag[0] != '\0') {
        sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
        if (tag_type == 0) {
            return 0;
        }
        if (tag_type != ret) {
            sem_fail_expr(sem, expr, "incorrect function return type");
            return 0;
        }
    }
    return ret;
}

static sem_type *sem_call(blitz_sem *sem, blitz_expr *expr)
{
    sem_func *user = find_func(sem, expr->name);
    blitz_lang_func *builtin;
    blitz_api_func *api;

    if (user != 0) {
        return sem_user_call(sem, expr, user);
    }
    builtin = (blitz_lang_func *)blitz_lang_find(expr->name);
    if (builtin != 0) {
        return sem_builtin_call(sem, expr, builtin);
    }
    api = (blitz_api_func *)blitz_api_find(expr->name);
    if (api != 0) {
        return sem_api_call(sem, expr, api);
    }
    sem_fail_expr(sem, expr, "function not found");
    return 0;
}

static sem_type *sem_var_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_array *array = find_array(sem, expr->name);
    sem_var *var = find_local(sem, expr->name);
    int count = 0;
    blitz_expr *index;

    if (var == 0) {
        var = find_global(sem, expr->name);
    }
    index = expr->a;
    while (index != 0) {
        sem_type *index_type = sem_expr(sem, index);
        if (index_type == 0) {
            return 0;
        }
        if (!sem_can_assign(sem->type_int, index_type)) {
            sem_fail_expr(sem, index, "array index must be an integer");
            return 0;
        }
        count++;
        index = index->next;
    }

    if (array != 0) {
        if (count != array->dims) {
            sem_fail_expr(sem, expr, "incorrect number of array dimensions");
            return 0;
        }
        if (expr->tag != 0 && expr->tag[0] != '\0') {
            sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
            if (tag_type == 0) {
                return 0;
            }
            if (tag_type != array->type) {
                sem_fail_expr(sem, expr, "array type mismatch");
                return 0;
            }
        }
        return array->type;
    }

    if (var != 0 && var->is_vector) {
        if (count != 1) {
            sem_fail_expr(sem, expr, "incorrect number of array dimensions");
            return 0;
        }
        if (expr->tag != 0 && expr->tag[0] != '\0') {
            sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
            if (tag_type == 0) {
                return 0;
            }
            if (tag_type != var->type) {
                sem_fail_expr(sem, expr, "array type mismatch");
                return 0;
            }
        }
        return var->type;
    }

    if (count != 0) {
        sem_fail_expr(sem, expr, "not an array");
        return 0;
    }

    if (var == 0) {
        const blitz_api_const *constant = blitz_const_find(expr->name);

        if (constant != 0) {
            if (expr->tag != 0 && expr->tag[0] != '\0' && expr->tag[0] != '%') {
                sem_fail_expr(sem, expr, "constant type mismatch");
                return 0;
            }
            set_const_int(expr, constant->value);
            return sem->type_int;
        }
    }
    if (var == 0) {
        sem_fail_expr(sem, expr, "variable is not declared");
        return 0;
    }
    if (expr->tag != 0 && expr->tag[0] != '\0') {
        sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
        if (tag_type == 0) {
            return 0;
        }
        if (tag_type != var->type) {
            sem_fail_expr(sem, expr, "variable type mismatch");
            return 0;
        }
    }
    if (var->has_const) {
        if (var->type->kind == SEM_TYPE_INT) {
            set_const_int(expr, var->const_int);
        } else if (var->type->kind == SEM_TYPE_FLOAT) {
            set_const_float(expr, var->const_float);
        } else if (var->type->kind == SEM_TYPE_STRING) {
            set_const_string(expr, var->const_string);
        }
    }
    return var->type;
}

static sem_type *sem_lvalue(blitz_sem *sem, blitz_expr *expr)
{
    if (expr->kind == BLITZ_EXPR_VAR) {
        sem_array *array = find_array(sem, expr->name);
        sem_var *var;

        if (expr->a != 0) {
            sem_type *type = sem_var_expr(sem, expr);
            if (type != 0) {
                expr->sem_type = type;
            }
            return type;
        }
        if (array != 0) {
            sem_fail_expr(sem, expr, "array used without an index");
            return 0;
        }
        var = find_local(sem, expr->name);
        if (var == 0) {
            var = find_global(sem, expr->name);
        }
        if (var != 0 && var->kind == SEM_VAR_CONST) {
            sem_fail_expr(sem, expr, "constants cannot be assigned");
            return 0;
        }
        if (var == 0 && blitz_const_find(expr->name) != 0) {
            sem_fail_expr(sem, expr, "constants cannot be assigned");
            return 0;
        }
        if (var == 0) {
            sem_type *type = type_from_tag(sem, expr->tag, sem->type_int,
                                           expr->pos);
            if (type == 0) {
                return 0;
            }
            var = new_var(sem, SEM_VAR_LOCAL, expr->name, type);
            if (var == 0 || !add_local_var(sem, var, expr->pos)) {
                return 0;
            }
            expr->sem_type = type;
            return type;
        } else if (expr->tag != 0 && expr->tag[0] != '\0') {
            sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
            if (tag_type == 0) {
                return 0;
            }
            if (tag_type != var->type) {
                sem_fail_expr(sem, expr, "variable type mismatch");
                return 0;
            }
        }
        expr->sem_type = var->type;
        return var->type;
    }
    if (expr->kind == BLITZ_EXPR_FIELD) {
        sem_type *base = sem_expr(sem, expr->a);
        sem_field *field;

        if (base == 0 || base->kind != SEM_TYPE_OBJECT) {
            sem_fail_expr(sem, expr, "field access requires a custom type");
            return 0;
        }
        field = find_field(base, expr->name);
        if (field == 0) {
            sem_fail_expr(sem, expr, "type field not found");
            return 0;
        }
        if (field->is_vector) {
            sem_fail_expr(sem, expr, "field array requires an index");
            return 0;
        }
        if (expr->tag != 0 && expr->tag[0] != '\0') {
            sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
            if (tag_type == 0) {
                return 0;
            }
            if (tag_type != field->type) {
                sem_fail_expr(sem, expr, "field type mismatch");
                return 0;
            }
        }
        expr->sem_type = field->type;
        return field->type;
    }
    if (expr->kind == BLITZ_EXPR_VECTOR) {
        sem_type *vector = sem_expr(sem, expr);
        if (vector == 0) {
            return 0;
        }
        return vector;
    }
    sem_fail_expr(sem, expr, "expression is not assignable");
    return 0;
}

static sem_type *sem_field_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *base = sem_expr(sem, expr->a);
    sem_field *field;

    if (base == 0) {
        return 0;
    }
    if (base->kind != SEM_TYPE_OBJECT) {
        sem_fail_expr(sem, expr, "field access requires a custom type");
        return 0;
    }
    field = find_field(base, expr->name);
    if (field == 0) {
        sem_fail_expr(sem, expr, "type field not found");
        return 0;
    }
    if (expr->tag != 0 && expr->tag[0] != '\0') {
        sem_type *tag_type = type_from_tag(sem, expr->tag, 0, expr->pos);
        if (tag_type == 0) {
            return 0;
        }
        if (tag_type != field->type) {
            sem_fail_expr(sem, expr, "field type mismatch");
            return 0;
        }
    }
    return field->type;
}

static sem_type *sem_vector_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *base;
    sem_field *field;
    sem_type *index_type;
    sem_var *var;

    if (expr->a == 0) {
        sem_fail_expr(sem, expr, "index requires an array variable");
        return 0;
    }
    if (expr->a->kind == BLITZ_EXPR_FIELD) {
        base = sem_expr(sem, expr->a->a);
        if (base == 0 || base->kind != SEM_TYPE_OBJECT) {
            sem_fail_expr(sem, expr, "field array requires a custom type");
            return 0;
        }
        field = find_field(base, expr->a->name);
        if (field == 0 || !field->is_vector) {
            sem_fail_expr(sem, expr, "field is not an array");
            return 0;
        }
        index_type = sem_expr(sem, expr->b);
        if (index_type == 0) {
            return 0;
        }
        if (!sem_can_assign(sem->type_int, index_type)) {
            sem_fail_expr(sem, expr, "field array index must be an integer");
            return 0;
        }
        expr->a->sem_type = field->type;
        return field->type;
    }
    if (expr->a->kind == BLITZ_EXPR_VAR && expr->a->a == 0) {
        var = find_local(sem, expr->a->name);
        if (var == 0) {
            var = find_global(sem, expr->a->name);
        }
        if (var == 0 || !var->is_vector) {
            sem_fail_expr(sem, expr, "variable is not an array");
            return 0;
        }
        index_type = sem_expr(sem, expr->b);
        if (index_type == 0) {
            return 0;
        }
        if (!sem_can_assign(sem->type_int, index_type)) {
            sem_fail_expr(sem, expr, "array index must be an integer");
            return 0;
        }
        expr->a->sem_type = var->type;
        return var->type;
    }
    sem_fail_expr(sem, expr, "index requires an array variable");
    return 0;
}

static sem_type *sem_unary_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *operand = sem_expr(sem, expr->a);

    if (operand == 0) {
        return 0;
    }
    if (expr->op == BLITZ_OP_NOT) {
        if (operand->kind == SEM_TYPE_OBJECT || operand->kind == SEM_TYPE_NULL) {
            sem_fail_expr(sem, expr, "Not cannot be applied to an object");
            return 0;
        }
        expr->sem_type = sem->type_int;
        if (operand->kind == SEM_TYPE_INT && expr->a->sem_const) {
            set_const_int(expr, expr->a->sem_int == 0 ? 1 : 0);
        }
        return sem->type_int;
    }
    if (expr->op == BLITZ_OP_BITNOT) {
        if (!sem_can_assign(sem->type_int, operand)) {
            sem_fail_expr(sem, expr, "bitwise complement requires an integer");
            return 0;
        }
        expr->sem_type = sem->type_int;
        if (expr->a->sem_const) {
            i32_t value;
            if (expr_const_int(expr->a, &value)) {
                set_const_int(expr, ~value);
            }
        }
        return sem->type_int;
    }
    if (!sem_numeric(operand)) {
        sem_fail_expr(sem, expr, "numeric expression required");
        return 0;
    }
    expr->sem_type = operand;
    if (expr->a->sem_const) {
        if (operand->kind == SEM_TYPE_INT) {
            i32_t value = expr->a->sem_int;
            if (expr->op == BLITZ_OP_NEG) {
                set_const_int(expr, -value);
            } else if (expr->op == BLITZ_OP_ABS) {
                set_const_int(expr, value < 0 ? -value : value);
            } else if (expr->op == BLITZ_OP_SGN) {
                set_const_int(expr, value > 0 ? 1 : (value < 0 ? -1 : 0));
            } else {
                set_const_int(expr, value);
            }
        } else {
            f32_t value = expr->a->sem_float;
            if (expr->op == BLITZ_OP_NEG) {
                set_const_float(expr, -value);
            } else if (expr->op == BLITZ_OP_ABS) {
                set_const_float(expr, value < 0.0f ? -value : value);
            } else if (expr->op == BLITZ_OP_SGN) {
                set_const_float(expr, value > 0.0f ? 1.0f
                                                  : (value < 0.0f ? -1.0f : 0.0f));
            } else {
                set_const_float(expr, value);
            }
        }
    }
    return operand;
}

static sem_type *sem_binary_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *left = sem_expr(sem, expr->a);
    sem_type *right;
    sem_type *result;

    if (left == 0) {
        return 0;
    }
    right = sem_expr(sem, expr->b);
    if (right == 0) {
        return 0;
    }

    if (expr->op == BLITZ_OP_AND || expr->op == BLITZ_OP_OR ||
        expr->op == BLITZ_OP_XOR || expr->op == BLITZ_OP_SHL ||
        expr->op == BLITZ_OP_SHR || expr->op == BLITZ_OP_SAR) {
        if (!sem_can_assign(sem->type_int, left) ||
            !sem_can_assign(sem->type_int, right)) {
            sem_fail_expr(sem, expr, "bitwise operator requires integers");
            return 0;
        }
        result = sem->type_int;
    } else if (expr->op == BLITZ_OP_EQ || expr->op == BLITZ_OP_NE ||
               expr->op == BLITZ_OP_LT || expr->op == BLITZ_OP_GT ||
               expr->op == BLITZ_OP_LE || expr->op == BLITZ_OP_GE) {
        if (sem_pointer_like(left) || sem_pointer_like(right)) {
            int compatible = 0;

            if (expr->op != BLITZ_OP_EQ && expr->op != BLITZ_OP_NE) {
                sem_fail_expr(sem, expr, "illegal comparison for object or pointer");
                return 0;
            }
            if (left->kind == SEM_TYPE_NULL || right->kind == SEM_TYPE_NULL) {
                compatible = 1;
            } else if (left == right || sem_can_assign(left, right) ||
                       sem_can_assign(right, left)) {
                compatible = 1;
            }
            if (!compatible) {
                sem_fail_expr(sem, expr, "cannot compare these types");
                return 0;
            }
            result = sem->type_int;
        } else if (left->kind == SEM_TYPE_STRING || right->kind == SEM_TYPE_STRING) {
            if (!sem_can_assign(sem->type_string, left) ||
                !sem_can_assign(sem->type_string, right)) {
                sem_fail_expr(sem, expr, "cannot compare these types");
                return 0;
            }
            result = sem->type_int;
        } else if (left->kind == SEM_TYPE_FLOAT || right->kind == SEM_TYPE_FLOAT) {
            result = sem->type_int;
        } else {
            result = sem->type_int;
        }
    } else if (expr->op == BLITZ_OP_ADD &&
               (left->kind == SEM_TYPE_STRING || right->kind == SEM_TYPE_STRING)) {
        if (!sem_can_assign(sem->type_string, left) ||
            !sem_can_assign(sem->type_string, right)) {
            sem_fail_expr(sem, expr, "cannot concatenate these types");
            return 0;
        }
        result = sem->type_string;
    } else {
        if (sem_pointer_like(left) || sem_pointer_like(right)) {
            sem_fail_expr(sem, expr, "arithmetic cannot use objects or pointers");
            return 0;
        }
        if (left->kind == SEM_TYPE_STRING || right->kind == SEM_TYPE_STRING) {
            if (!sem_can_assign(sem->type_int, left) &&
                !sem_can_assign(sem->type_float, left)) {
                sem_fail_expr(sem, expr, "arithmetic requires numeric values");
                return 0;
            }
            if (!sem_can_assign(sem->type_int, right) &&
                !sem_can_assign(sem->type_float, right)) {
                sem_fail_expr(sem, expr, "arithmetic requires numeric values");
                return 0;
            }
        }
        if (expr->op == BLITZ_OP_POW || left->kind == SEM_TYPE_FLOAT ||
            right->kind == SEM_TYPE_FLOAT) {
            result = sem->type_float;
        } else {
            result = sem->type_int;
        }
    }

    expr->sem_type = result;

    if (expr->a->sem_const && expr->b->sem_const) {
        if (result->kind == SEM_TYPE_INT) {
            i32_t a_value;
            i32_t b_value;

            if (expr_const_int(expr->a, &a_value) && expr_const_int(expr->b, &b_value)) {
                switch (expr->op) {
                case BLITZ_OP_ADD:
                    set_const_int(expr, (i32_t)((u32_t)a_value + (u32_t)b_value));
                    break;
                case BLITZ_OP_SUB:
                    set_const_int(expr, (i32_t)((u32_t)a_value - (u32_t)b_value));
                    break;
                case BLITZ_OP_MUL:
                    set_const_int(expr, (i32_t)((u32_t)a_value * (u32_t)b_value));
                    break;
                case BLITZ_OP_DIV:
                    if (b_value == 0) {
                        sem_fail_expr(sem, expr, "division by zero");
                        return 0;
                    }
                    set_const_int(expr, a_value / b_value);
                    break;
                case BLITZ_OP_MOD:
                    if (b_value == 0) {
                        sem_fail_expr(sem, expr, "division by zero");
                        return 0;
                    }
                    set_const_int(expr, a_value % b_value);
                    break;
                case BLITZ_OP_AND:
                    set_const_int(expr, a_value & b_value);
                    break;
                case BLITZ_OP_OR:
                    set_const_int(expr, a_value | b_value);
                    break;
                case BLITZ_OP_XOR:
                    set_const_int(expr, a_value ^ b_value);
                    break;
                case BLITZ_OP_SHL:
                    set_const_int(expr, (i32_t)((u32_t)a_value << (b_value & 31)));
                    break;
                case BLITZ_OP_SHR:
                    set_const_int(expr, (i32_t)((u32_t)a_value >> (b_value & 31)));
                    break;
                case BLITZ_OP_SAR:
                    set_const_int(expr, a_value >> (b_value & 31));
                    break;
                case BLITZ_OP_EQ:
                    set_const_int(expr, a_value == b_value);
                    break;
                case BLITZ_OP_NE:
                    set_const_int(expr, a_value != b_value);
                    break;
                case BLITZ_OP_LT:
                    set_const_int(expr, a_value < b_value);
                    break;
                case BLITZ_OP_GT:
                    set_const_int(expr, a_value > b_value);
                    break;
                case BLITZ_OP_LE:
                    set_const_int(expr, a_value <= b_value);
                    break;
                case BLITZ_OP_GE:
                    set_const_int(expr, a_value >= b_value);
                    break;
                default:
                    break;
                }
            }
        } else if (result->kind == SEM_TYPE_FLOAT) {
            f32_t a_value;
            f32_t b_value;

            if (expr_const_float(expr->a, &a_value) &&
                expr_const_float(expr->b, &b_value)) {
                switch (expr->op) {
                case BLITZ_OP_ADD:
                    set_const_float(expr, a_value + b_value);
                    break;
                case BLITZ_OP_SUB:
                    set_const_float(expr, a_value - b_value);
                    break;
                case BLITZ_OP_MUL:
                    set_const_float(expr, a_value * b_value);
                    break;
                case BLITZ_OP_DIV:
                    if (b_value == 0.0f) {
                        sem_fail_expr(sem, expr, "division by zero");
                        return 0;
                    }
                    set_const_float(expr, a_value / b_value);
                    break;
                case BLITZ_OP_EQ:
                    set_const_int(expr, a_value == b_value);
                    expr->sem_type = sem->type_int;
                    break;
                case BLITZ_OP_NE:
                    set_const_int(expr, a_value != b_value);
                    expr->sem_type = sem->type_int;
                    break;
                case BLITZ_OP_LT:
                    set_const_int(expr, a_value < b_value);
                    expr->sem_type = sem->type_int;
                    break;
                case BLITZ_OP_GT:
                    set_const_int(expr, a_value > b_value);
                    expr->sem_type = sem->type_int;
                    break;
                case BLITZ_OP_LE:
                    set_const_int(expr, a_value <= b_value);
                    expr->sem_type = sem->type_int;
                    break;
                case BLITZ_OP_GE:
                    set_const_int(expr, a_value >= b_value);
                    expr->sem_type = sem->type_int;
                    break;
                default:
                    break;
                }
            }
        } else if (result->kind == SEM_TYPE_STRING && expr->op == BLITZ_OP_ADD) {
            const char *a_text = expr_const_string(expr->a);
            const char *b_text = expr_const_string(expr->b);

            if (a_text != 0 && b_text != 0) {
                int a_len = str_len(a_text);
                int b_len = str_len(b_text);
                char *joined = (char *)sem_alloc(sem, a_len + b_len + 1);

                if (joined != 0) {
                    memcpy(joined, a_text, (size_t)a_len);
                    memcpy(joined + a_len, b_text, (size_t)b_len);
                    joined[a_len + b_len] = '\0';
                    set_const_string(expr, joined);
                }
            }
        }
    }
    return expr->sem_type;
}

static sem_type *sem_cast_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *operand = sem_expr(sem, expr->a);
    sem_type *target;

    if (operand == 0) {
        return 0;
    }
    if (expr->cast == BLITZ_CAST_INT) {
        target = sem->type_int;
        if (sem_pointer_like(operand)) {
            sem_fail_expr(sem, expr, "cannot convert object or pointer to integer");
            return 0;
        }
        if (operand->kind == SEM_TYPE_STRING) {
            sem_fail_expr(sem, expr, "cannot convert string to integer; use Val");
            return 0;
        }
        if (operand->kind != SEM_TYPE_INT && operand->kind != SEM_TYPE_FLOAT) {
            sem_fail_expr(sem, expr, "cannot convert value to integer");
            return 0;
        }
        if (operand->kind == SEM_TYPE_INT && expr->a->sem_const) {
            set_const_int(expr, expr->a->sem_int);
        } else if (operand->kind == SEM_TYPE_FLOAT && expr->a->sem_const) {
            set_const_int(expr, float_to_int_even(expr->a->sem_float));
        }
    } else if (expr->cast == BLITZ_CAST_FLOAT) {
        target = sem->type_float;
        if (sem_pointer_like(operand)) {
            sem_fail_expr(sem, expr, "cannot convert object or pointer to float");
            return 0;
        }
        if (operand->kind == SEM_TYPE_STRING) {
            sem_fail_expr(sem, expr, "cannot convert string to float; use ValF");
            return 0;
        }
        if (operand->kind != SEM_TYPE_INT && operand->kind != SEM_TYPE_FLOAT) {
            sem_fail_expr(sem, expr, "cannot convert value to float");
            return 0;
        }
        if (operand->kind == SEM_TYPE_INT && expr->a->sem_const) {
            set_const_float(expr, (f32_t)expr->a->sem_int);
        } else if (operand->kind == SEM_TYPE_FLOAT && expr->a->sem_const) {
            set_const_float(expr, expr->a->sem_float);
        }
    } else {
        target = sem->type_string;
        if (sem_pointer_like(operand)) {
            sem_fail_expr(sem, expr, "cannot convert object or pointer to string");
            return 0;
        }
        if (operand->kind == SEM_TYPE_FLOAT) {
            sem_fail_expr(sem, expr, "cannot convert float to string; use StrF");
            return 0;
        }
        if (operand->kind != SEM_TYPE_INT) {
            sem_fail_expr(sem, expr, "Str expects an integer");
            return 0;
        }
        if (expr->a->sem_const) {
            char buffer[24];
            char *copy;

            str_from_int(buffer, (int)sizeof(buffer), expr->a->sem_int);
            copy = (char *)sem_alloc(sem, str_len(buffer) + 1);
            if (copy != 0) {
                str_copy(copy, str_len(buffer) + 1, buffer);
                set_const_string(expr, copy);
            }
        }
    }
    expr->sem_type = target;
    return target;
}

static sem_type *sem_expr(blitz_sem *sem, blitz_expr *expr)
{
    sem_type *type = 0;

    if (sem->failed || expr == 0) {
        return 0;
    }
    switch (expr->kind) {
    case BLITZ_EXPR_INT:
        type = sem->type_int;
        set_const_int(expr, (i32_t)expr->int_value);
        break;
    case BLITZ_EXPR_FLOAT:
        type = sem->type_float;
        {
            f32_t value;
            if (!parse_float_literal(expr->text, &value)) {
                sem_fail_expr(sem, expr, "invalid float literal");
                return 0;
            }
            set_const_float(expr, value);
        }
        break;
    case BLITZ_EXPR_STRING:
        type = sem->type_string;
        set_const_string(expr, expr->text);
        break;
    case BLITZ_EXPR_VAR:
        type = sem_var_expr(sem, expr);
        break;
    case BLITZ_EXPR_FIELD:
        type = sem_field_expr(sem, expr);
        break;
    case BLITZ_EXPR_VECTOR:
        type = sem_vector_expr(sem, expr);
        break;
    case BLITZ_EXPR_CALL:
        type = sem_call(sem, expr);
        break;
    case BLITZ_EXPR_UNARY:
        type = sem_unary_expr(sem, expr);
        break;
    case BLITZ_EXPR_BINARY:
        type = sem_binary_expr(sem, expr);
        break;
    case BLITZ_EXPR_NEW:
    case BLITZ_EXPR_FIRST:
    case BLITZ_EXPR_LAST:
        type = find_type(sem, expr->name);
        if (type == 0 || type->kind != SEM_TYPE_OBJECT) {
            sem_fail_expr(sem, expr, "custom type not found");
            return 0;
        }
        break;
    case BLITZ_EXPR_NULL:
        type = sem->type_null;
        break;
    case BLITZ_EXPR_TRUE:
        type = sem->type_int;
        set_const_int(expr, 1);
        break;
    case BLITZ_EXPR_FALSE:
        type = sem->type_int;
        set_const_int(expr, 0);
        break;
    case BLITZ_EXPR_PI:
        type = sem->type_float;
        set_const_float(expr, 3.14159265358979323846f);
        break;
    case BLITZ_EXPR_OBJECT_CAST:
        type = find_type(sem, expr->name);
        if (type == 0 || type->kind != SEM_TYPE_OBJECT) {
            sem_fail_expr(sem, expr, "custom type not found");
            return 0;
        }
        (void)sem_expr(sem, expr->a);
        break;
    case BLITZ_EXPR_HANDLE:
        type = sem->type_int;
        {
            sem_type *operand = sem_expr(sem, expr->a);
            if (operand == 0) {
                return 0;
            }
            if (operand->kind != SEM_TYPE_OBJECT && operand->kind != SEM_TYPE_NULL) {
                sem_fail_expr(sem, expr, "Handle requires an object");
                return 0;
            }
        }
        break;
    case BLITZ_EXPR_BEFORE:
    case BLITZ_EXPR_AFTER:
        type = sem_expr(sem, expr->a);
        if (type == 0) {
            return 0;
        }
        if (type->kind != SEM_TYPE_OBJECT && type->kind != SEM_TYPE_NULL) {
            sem_fail_expr(sem, expr, "Before/After requires an object");
            return 0;
        }
        break;
    case BLITZ_EXPR_CAST:
        type = sem_cast_expr(sem, expr);
        break;
    }
    if (type == 0) {
        return 0;
    }
    expr->sem_type = type;
    return type;
}

static void collect_labels_stmt(blitz_sem *sem, blitz_stmt *stmt)
{
    while (stmt != 0 && !sem->failed) {
        switch (stmt->kind) {
        case BLITZ_STMT_LABEL:
            (void)add_label(sem, stmt->name, stmt->pos);
            break;
        case BLITZ_STMT_IF:
            collect_labels_stmt(sem, stmt->body);
            collect_labels_stmt(sem, stmt->else_body);
            break;
        case BLITZ_STMT_WHILE:
        case BLITZ_STMT_FOR:
        case BLITZ_STMT_FOR_EACH:
        case BLITZ_STMT_REPEAT:
            collect_labels_stmt(sem, stmt->body);
            break;
        case BLITZ_STMT_SELECT:
            {
                blitz_case *case_node = stmt->cases;

                while (case_node != 0) {
                    collect_labels_stmt(sem, case_node->body);
                    case_node = case_node->next;
                }
                collect_labels_stmt(sem, stmt->default_body);
            }
            break;
        default:
            break;
        }
        stmt = stmt->next;
    }
}

static void collect_dim_array(blitz_sem *sem, blitz_stmt *stmt)
{
    if (stmt->kind == BLITZ_STMT_DIM) {
        sem_type *type = type_from_tag(sem, stmt->tag, sem->type_int, stmt->pos);
        int dims = 0;
        blitz_expr *bound = stmt->a;

        if (type == 0) {
            return;
        }
        while (bound != 0) {
            dims++;
            bound = bound->next;
        }
        if (dims > SEM_MAX_DIMS) {
            sem_fail_stmt(sem, stmt, "too many array dimensions");
            return;
        }
        if (find_array(sem, stmt->name) == 0) {
            sem_array *array = new_array(sem, stmt->name, type, dims);
            if (array == 0) {
                return;
            }
            array->bounds = stmt->a;
            (void)add_array(sem, array, stmt->pos);
        }
    }
}

static void collect_dims_stmt(blitz_sem *sem, blitz_stmt *stmt)
{
    while (stmt != 0 && !sem->failed) {
        switch (stmt->kind) {
        case BLITZ_STMT_DIM:
            collect_dim_array(sem, stmt);
            break;
        case BLITZ_STMT_IF:
            collect_dims_stmt(sem, stmt->body);
            collect_dims_stmt(sem, stmt->else_body);
            break;
        case BLITZ_STMT_WHILE:
        case BLITZ_STMT_FOR:
        case BLITZ_STMT_FOR_EACH:
        case BLITZ_STMT_REPEAT:
            collect_dims_stmt(sem, stmt->body);
            break;
        case BLITZ_STMT_SELECT:
            {
                blitz_case *case_node = stmt->cases;

                while (case_node != 0) {
                    collect_dims_stmt(sem, case_node->body);
                    case_node = case_node->next;
                }
                collect_dims_stmt(sem, stmt->default_body);
            }
            break;
        default:
            break;
        }
        stmt = stmt->next;
    }
}

static void collect_dims_items(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_STMT) {
            collect_dims_stmt(sem, item->stmt);
        }
        item = item->next;
    }
}

static void collect_types(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_TYPE) {
            sem_type *type;
            if (blitz_api_is_opaque_type(item->type->name) ||
                blitz_api_is_raw_type(item->type->name)) {
                sem_fail_at(sem, item->type->pos,
                            "type name conflicts with a built-in type");
                return;
            }
            if (find_type(sem, item->type->name) != 0) {
                sem_fail_at(sem, item->type->pos, "duplicate type");
                return;
            }
            type = new_type(sem, SEM_TYPE_OBJECT, item->type->name);
            if (type == 0) {
                return;
            }
            type->ast = item->type;
            type->next = sem->types;
            sem->types = type;
        }
        item = item->next;
    }
}

static void collect_functions(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_FUNCTION) {
            sem_func *func;
            sem_var *params = 0;
            sem_var *param_tail = 0;
            blitz_var_decl *decl = item->func->params;

            if (find_func(sem, item->func->name) != 0) {
                sem_fail_at(sem, item->func->pos, "duplicate function");
                return;
            }
            if (blitz_api_find(item->func->name) != 0 ||
                blitz_lang_has(item->func->name)) {
                sem_fail_at(sem, item->func->pos,
                            "function name conflicts with a command");
                return;
            }
            func = new_func(sem, item->func->name,
                            type_from_tag(sem, item->func->tag, sem->type_int,
                                          item->func->pos),
                            item->func);
            if (func == 0 || func->ret == 0) {
                return;
            }
            while (decl != 0) {
                sem_type *param_type = type_from_tag(sem, decl->tag, sem->type_int,
                                                     decl->pos);
                sem_var *param;

                if (param_type == 0) {
                    return;
                }
                param = new_var(sem, SEM_VAR_PARAM, decl->name, param_type);
                if (param == 0) {
                    return;
                }
                param->init = decl->init;
                if (find_var_list(params, decl->name) != 0) {
                    sem_fail_at(sem, decl->pos, "duplicate parameter");
                    return;
                }
                if (param_tail != 0) {
                    param_tail->next = param;
                } else {
                    params = param;
                }
                param_tail = param;
                decl = decl->next;
            }
            func->params = params;
            func->next = sem->funcs;
            sem->funcs = func;
        }
        item = item->next;
    }
}

static void collect_globals(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_VAR &&
            (item->var->kind == BLITZ_DECL_GLOBAL ||
             item->var->kind == BLITZ_DECL_CONST)) {
            sem_type *type = type_from_tag(sem, item->var->tag, sem->type_int,
                                           item->var->pos);
            sem_var *var;

            if (type == 0) {
                return;
            }
            var = new_var(sem, item->var->kind == BLITZ_DECL_CONST
                                   ? SEM_VAR_CONST
                                   : SEM_VAR_GLOBAL,
                          item->var->name, type);
            if (var == 0) {
                return;
            }
            var->init = item->var->init;
            var->is_vector = item->var->is_vector;
            if (!add_global_var(sem, var, item->var->pos)) {
                return;
            }
        }
        item = item->next;
    }
}

static void resolve_fields(blitz_sem *sem)
{
    sem_type *type = sem->types;

    while (type != 0 && !sem->failed) {
        blitz_var_decl *decl = type->ast != 0 ? type->ast->fields : 0;

        while (decl != 0 && !sem->failed) {
            sem_type *field_type = type_from_tag(sem, decl->tag, sem->type_int,
                                                 decl->pos);
            sem_field *field;

            if (field_type == 0) {
                return;
            }
            field = (sem_field *)sem_alloc(sem, (int)sizeof(sem_field));
            if (field == 0) {
                return;
            }
            field->name = decl->name;
            field->type = field_type;
            if (decl->is_vector) {
                blitz_expr *bound = decl->bounds;
                sem_type *bound_type = sem_expr(sem, bound);
                i32_t size;

                if (bound_type == 0) {
                    return;
                }
                if (bound->sem_type != sem->type_int ||
                    !expr_const_int(bound, &size) || size <= 0) {
                    sem_fail_at(sem, decl->pos,
                                "field array size must be a positive constant");
                    return;
                }
                field->is_vector = 1;
                field->vector_size = size;
            }
            if (!add_field(sem, type, field, decl->pos)) {
                return;
            }
            decl = decl->next;
        }
        type = type->next;
    }
}

static void eval_consts(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    sem->scope = &sem->main_scope;
    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_VAR && item->var->kind == BLITZ_DECL_CONST) {
            sem_var *var = find_global(sem, item->var->name);
            sem_type *init_type;

            if (var == 0) {
                item = item->next;
                continue;
            }
            if (item->var->init == 0) {
                sem_fail_at(sem, item->var->pos, "constant requires a value");
                return;
            }
            init_type = sem_expr(sem, item->var->init);
            if (init_type == 0) {
                return;
            }
            if (!sem_can_assign(var->type, init_type)) {
                sem_fail_at(sem, item->var->pos, "constant type mismatch");
                return;
            }
            if (!item->var->init->sem_const) {
                sem_fail_at(sem, item->var->pos,
                            "constant expression required");
                return;
            }
            if (var->type->kind == SEM_TYPE_INT) {
                i32_t value;
                if (!expr_const_int(item->var->init, &value)) {
                    sem_fail_at(sem, item->var->pos, "integer constant required");
                    return;
                }
                var->const_int = value;
            } else if (var->type->kind == SEM_TYPE_FLOAT) {
                f32_t value;
                if (!expr_const_float(item->var->init, &value)) {
                    sem_fail_at(sem, item->var->pos, "float constant required");
                    return;
                }
                var->const_float = value;
            } else if (var->type->kind == SEM_TYPE_STRING) {
                const char *value = expr_const_string(item->var->init);
                if (value == 0) {
                    sem_fail_at(sem, item->var->pos, "string constant required");
                    return;
                }
                var->const_string = value;
            } else {
                sem_fail_at(sem, item->var->pos, "unsupported constant type");
                return;
            }
            var->has_const = 1;
        }
        item = item->next;
    }
}

static void check_globals(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    sem->scope = &sem->main_scope;
    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_VAR && item->var->kind == BLITZ_DECL_GLOBAL) {
            sem_var *var = find_global(sem, item->var->name);

            if (var == 0) {
                item = item->next;
                continue;
            }
            if (item->var->is_vector) {
                sem_type *bound_type;
                i32_t size;
                if (item->var->bounds == 0) {
                    sem_fail_at(sem, item->var->pos,
                                "global array size must be a positive constant");
                    return;
                }
                bound_type = sem_expr(sem, item->var->bounds);
                if (bound_type == 0) {
                    return;
                }
                if (!sem_can_assign(sem->type_int, bound_type) ||
                    !expr_const_int(item->var->bounds, &size) || size <= 0) {
                    sem_fail_at(sem, item->var->pos,
                                "global array size must be a positive constant");
                    return;
                }
                var->vector_size = size;
            }
            if (item->var->init != 0) {
                sem_type *init_type = sem_expr(sem, item->var->init);
                if (init_type == 0) {
                    return;
                }
                if (!sem_can_assign(var->type, init_type)) {
                    sem_fail_at(sem, item->var->pos, "global type mismatch");
                    return;
                }
            }
        }
        item = item->next;
    }
}

static void sem_dims(blitz_sem *sem, blitz_stmt *stmt)
{
    sem_array *array = find_array(sem, stmt->name);
    blitz_expr *bound = stmt->a;
    int dims = 0;
    sem_type *type = 0;

    if (stmt->tag != 0 && stmt->tag[0] != '\0') {
        type = type_from_tag(sem, stmt->tag, sem->type_int, stmt->pos);
        if (type == 0) {
            return;
        }
    }
    while (bound != 0) {
        sem_type *bound_type = sem_expr(sem, bound);
        if (bound_type == 0) {
            return;
        }
        if (!sem_can_assign(sem->type_int, bound_type)) {
            sem_fail_stmt(sem, stmt, "array bound must be an integer");
            return;
        }
        dims++;
        bound = bound->next;
    }
    if (dims > SEM_MAX_DIMS) {
        sem_fail_stmt(sem, stmt, "too many array dimensions");
        return;
    }
    if (array == 0) {
        if (sem->scope == 0 || !sem->scope->is_main) {
            sem_fail_stmt(sem, stmt, "array not declared in main program");
            return;
        }
        array = new_array(sem, stmt->name, type != 0 ? type : sem->type_int, dims);
        if (array == 0) {
            return;
        }
        array->bounds = stmt->a;
        if (!add_array(sem, array, stmt->pos)) {
            return;
        }
    } else {
        if (type != 0 && array->type != type) {
            sem_fail_stmt(sem, stmt, "array type mismatch");
            return;
        }
        if (array->dims != dims) {
            sem_fail_stmt(sem, stmt, "array dimension mismatch");
            return;
        }
    }
}

static void sem_local(blitz_sem *sem, blitz_stmt *stmt)
{
    sem_type *type = type_from_tag(sem, stmt->tag, sem->type_int, stmt->pos);
    sem_var *var;
    int is_vector = 0;
    i32_t vector_size = 0;

    if (type == 0) {
        return;
    }
    if (stmt->b != 0) {
        sem_type *bound_type = sem_expr(sem, stmt->b);
        i32_t size;
        if (bound_type == 0) {
            return;
        }
        if (!expr_const_int(stmt->b, &size) || size <= 0) {
            sem_fail_stmt(sem, stmt, "local array size must be a positive constant");
            return;
        }
        is_vector = 1;
        vector_size = size;
    }
    var = new_var(sem, SEM_VAR_LOCAL, stmt->name, type);
    if (var == 0 || !add_local_var(sem, var, stmt->pos)) {
        return;
    }
    var->is_vector = is_vector;
    var->vector_size = vector_size;
    if (stmt->a != 0) {
        sem_type *init_type = sem_expr(sem, stmt->a);
        if (init_type == 0) {
            return;
        }
        if (!sem_can_assign(type, init_type)) {
            sem_fail_stmt(sem, stmt, "local type mismatch");
            return;
        }
    }
}

static void sem_foreach_var(blitz_sem *sem, blitz_stmt *stmt, sem_type *type)
{
    blitz_expr *var_expr = stmt->a;

    if (var_expr == 0 || var_expr->kind != BLITZ_EXPR_VAR) {
        sem_fail_stmt(sem, stmt, "For Each requires a variable");
        return;
    }
    if (var_expr->a != 0) {
        sem_fail_stmt(sem, stmt, "For Each requires a scalar variable");
        return;
    }
    if (find_array(sem, var_expr->name) != 0) {
        sem_fail_stmt(sem, stmt, "For Each requires a scalar variable");
        return;
    }
    if (var_expr->tag != 0 && var_expr->tag[0] != '\0') {
        sem_type *tag_type = type_from_tag(sem, var_expr->tag, 0, var_expr->pos);
        if (tag_type == 0) {
            return;
        }
        if (tag_type != type) {
            sem_fail_stmt(sem, stmt, "For Each variable type mismatch");
            return;
        }
    }
    if (find_local(sem, var_expr->name) == 0 &&
        find_global(sem, var_expr->name) == 0) {
        sem_var *var = new_var(sem, SEM_VAR_LOCAL, var_expr->name, type);
        if (var == 0 || !add_local_var(sem, var, var_expr->pos)) {
            return;
        }
    } else {
        sem_var *var = find_local(sem, var_expr->name);
        if (var == 0) {
            var = find_global(sem, var_expr->name);
        }
        if (var->is_vector) {
            sem_fail_stmt(sem, stmt, "For Each requires a scalar variable");
            return;
        }
        if (var->type != type) {
            sem_fail_stmt(sem, stmt, "For Each variable type mismatch");
            return;
        }
    }
    var_expr->sem_type = type;
}

static void sem_stmt(blitz_sem *sem, blitz_stmt *stmt)
{
    if (sem->failed || stmt == 0) {
        return;
    }
    switch (stmt->kind) {
    case BLITZ_STMT_ASSIGN:
        {
            sem_type *var_type;
            sem_type *value_type;
            int implicit_target = 0;

            if (stmt->a != 0 && stmt->a->kind == BLITZ_EXPR_VAR &&
                stmt->a->a == 0 &&
                find_local(sem, stmt->a->name) == 0 &&
                find_global(sem, stmt->a->name) == 0 &&
                find_array(sem, stmt->a->name) == 0 &&
                blitz_const_find(stmt->a->name) == 0) {
                implicit_target = 1;
            }
            if (implicit_target) {
                value_type = sem_expr(sem, stmt->b);
                if (value_type == 0) {
                    return;
                }
                var_type = sem_lvalue(sem, stmt->a);
                if (var_type == 0) {
                    return;
                }
            } else {
                var_type = sem_lvalue(sem, stmt->a);
                if (var_type == 0) {
                    return;
                }
                value_type = sem_expr(sem, stmt->b);
                if (value_type == 0) {
                    return;
                }
            }
            if (!sem_can_assign(var_type, value_type)) {
                sem_fail_stmt(sem, stmt, "assignment type mismatch");
            }
        }
        break;
    case BLITZ_STMT_EXPR:
        (void)sem_expr(sem, stmt->a);
        break;
    case BLITZ_STMT_IF:
        (void)sem_condition(sem, stmt->a);
        if (sem->failed) {
            return;
        }
        sem_stmt_list(sem, stmt->body);
        sem_stmt_list(sem, stmt->else_body);
        break;
    case BLITZ_STMT_WHILE:
        (void)sem_condition(sem, stmt->a);
        if (sem->failed) {
            return;
        }
        sem->scope->loop_depth++;
        sem_stmt_list(sem, stmt->body);
        sem->scope->loop_depth--;
        break;
    case BLITZ_STMT_FOR:
        {
            sem_type *var_type;
            sem_type *from_type;
            sem_type *to_type;
            sem_type *step_type = sem->type_int;

            from_type = sem_expr(sem, stmt->b);
            to_type = sem_expr(sem, stmt->c);
            if (from_type == 0 || to_type == 0) {
                return;
            }
            if (stmt->d != 0) {
                step_type = sem_expr(sem, stmt->d);
                if (step_type == 0) {
                    return;
                }
                if (!stmt->d->sem_const) {
                    sem_fail_stmt(sem, stmt, "For Step must be constant");
                    return;
                }
            }
            var_type = sem_lvalue(sem, stmt->a);
            if (var_type == 0) {
                return;
            }
            if (var_type->kind != SEM_TYPE_INT && var_type->kind != SEM_TYPE_FLOAT) {
                sem_fail_stmt(sem, stmt, "For variable must be numeric");
                return;
            }
            if (!sem_can_assign(var_type, from_type) ||
                !sem_can_assign(var_type, to_type)) {
                sem_fail_stmt(sem, stmt, "For bounds type mismatch");
                return;
            }
            if (stmt->d != 0 &&
                !sem_can_assign(var_type, step_type)) {
                sem_fail_stmt(sem, stmt, "For Step type mismatch");
                return;
            }
            sem->scope->loop_depth++;
            sem_stmt_list(sem, stmt->body);
            sem->scope->loop_depth--;
        }
        break;
    case BLITZ_STMT_FOR_EACH:
        {
            sem_type *type = find_type(sem, stmt->name);
            if (type == 0 || type->kind != SEM_TYPE_OBJECT) {
                sem_fail_stmt(sem, stmt, "For Each type not found");
                return;
            }
            sem_foreach_var(sem, stmt, type);
            if (sem->failed) {
                return;
            }
            sem->scope->loop_depth++;
            sem_stmt_list(sem, stmt->body);
            sem->scope->loop_depth--;
        }
        break;
    case BLITZ_STMT_REPEAT:
        sem->scope->loop_depth++;
        sem_stmt_list(sem, stmt->body);
        sem->scope->loop_depth--;
        if (stmt->a != 0) {
            (void)sem_condition(sem, stmt->a);
        }
        break;
    case BLITZ_STMT_SELECT:
        {
            sem_type *selector = sem_expr(sem, stmt->a);
            blitz_case *case_node;

            if (selector == 0) {
                return;
            }
            if (sem_pointer_like(selector)) {
                sem_fail_stmt(sem, stmt, "Select cannot use an object or pointer");
                return;
            }
            case_node = stmt->cases;
            while (case_node != 0 && !sem->failed) {
                blitz_expr *value = case_node->values;
                while (value != 0) {
                    sem_type *value_type = sem_expr(sem, value);
                    if (value_type == 0) {
                        return;
                    }
                    if (!sem_can_assign(selector, value_type)) {
                        sem_fail_stmt(sem, stmt, "Case type mismatch");
                        return;
                    }
                    value = value->next;
                }
                sem_stmt_list(sem, case_node->body);
                case_node = case_node->next;
            }
            sem_stmt_list(sem, stmt->default_body);
        }
        break;
    case BLITZ_STMT_EXIT:
        if (sem->scope == 0 || sem->scope->loop_depth == 0) {
            sem_fail_stmt(sem, stmt, "Exit outside a loop");
        }
        break;
    case BLITZ_STMT_GOTO:
    case BLITZ_STMT_GOSUB:
        if (stmt->kind == BLITZ_STMT_GOSUB &&
            (sem->scope == 0 || !sem->scope->is_main)) {
            sem_fail_stmt(sem, stmt, "Gosub is only valid in the main program");
            return;
        }
        if (find_label(sem->scope, stmt->name) == 0) {
            sem_fail_stmt(sem, stmt, "undefined label");
        }
        break;
    case BLITZ_STMT_RETURN:
        if (sem->current_func != 0) {
            if (stmt->a != 0) {
                sem_type *value_type = sem_expr(sem, stmt->a);
                if (value_type == 0) {
                    return;
                }
                if (!sem_can_assign(sem->current_func->ret, value_type)) {
                    sem_fail_stmt(sem, stmt, "return type mismatch");
                }
            }
        } else if (stmt->a != 0) {
            sem_fail_stmt(sem, stmt, "main program cannot return a value");
        }
        break;
    case BLITZ_STMT_DELETE:
        {
            sem_type *object = sem_expr(sem, stmt->a);
            if (object == 0) {
                return;
            }
            if (object->kind != SEM_TYPE_OBJECT && object->kind != SEM_TYPE_NULL) {
                sem_fail_stmt(sem, stmt, "Delete requires an object");
            }
        }
        break;
    case BLITZ_STMT_DELETE_EACH:
        {
            sem_type *type = find_type(sem, stmt->name);
            if (type == 0 || type->kind != SEM_TYPE_OBJECT) {
                sem_fail_stmt(sem, stmt, "Delete Each type not found");
            }
        }
        break;
    case BLITZ_STMT_INSERT:
        {
            sem_type *object = sem_expr(sem, stmt->a);
            sem_type *reference = sem_expr(sem, stmt->b);
            if (object == 0 || reference == 0) {
                return;
            }
            if (object->kind != SEM_TYPE_OBJECT ||
                reference->kind != SEM_TYPE_OBJECT ||
                object != reference) {
                sem_fail_stmt(sem, stmt, "Insert requires matching objects");
            }
        }
        break;
    case BLITZ_STMT_READ:
        {
            blitz_expr *var = stmt->a;
            while (var != 0) {
                sem_type *type = sem_lvalue(sem, var);
                if (type == 0) {
                    return;
                }
                if (sem_pointer_like(type)) {
                    sem_fail_stmt(sem, stmt, "Data cannot be read into an object or pointer");
                    return;
                }
                var = var->next;
            }
        }
        break;
    case BLITZ_STMT_RESTORE:
        if (stmt->name != 0) {
            sem_scope *scope = (sem->scope != 0 && !sem->scope->is_main)
                                   ? &sem->main_scope
                                   : sem->scope;
            if (find_label(scope, stmt->name) == 0) {
                sem_fail_stmt(sem, stmt, "undefined Restore label");
            }
        }
        break;
    case BLITZ_STMT_DATA:
        {
            blitz_expr *value = stmt->a;
            while (value != 0) {
                sem_type *type = sem_expr(sem, value);
                if (type == 0) {
                    return;
                }
                if (!value->sem_const) {
                    sem_fail_stmt(sem, stmt, "Data values must be constant");
                    return;
                }
                if (type->kind == SEM_TYPE_OBJECT ||
                    type->kind == SEM_TYPE_OPAQUE ||
                    type->kind == SEM_TYPE_RAW ||
                    type->kind == SEM_TYPE_NULL ||
                    type->kind == SEM_TYPE_VOID) {
                    sem_fail_stmt(sem, stmt, "Data values must be basic types");
                    return;
                }
                value = value->next;
            }
        }
        break;
    case BLITZ_STMT_DIM:
        sem_dims(sem, stmt);
        break;
    case BLITZ_STMT_LOCAL:
        sem_local(sem, stmt);
        break;
    case BLITZ_STMT_LABEL:
        break;
    }
}

static void sem_stmt_list(blitz_sem *sem, blitz_stmt *stmt)
{
    while (stmt != 0 && !sem->failed) {
        sem_stmt(sem, stmt);
        stmt = stmt->next;
    }
}

static void check_function_body(blitz_sem *sem, sem_func *func)
{
    sem_scope *scope = new_scope(sem, 0);
    sem_var *param;
    sem_scope *old_scope = sem->scope;
    sem_func *old_func = sem->current_func;

    if (scope == 0) {
        return;
    }
    scope->vars = func->params;
    sem->scope = scope;
    sem->current_func = func;
    collect_labels_stmt(sem, func->ast->body);
    param = func->params;
    while (param != 0 && !sem->failed) {
        if (param->init != 0) {
            sem_type *init_type = sem_expr(sem, param->init);
            if (init_type == 0) {
                break;
            }
            if (!param->init->sem_const) {
                sem_fail_expr(sem, param->init, "parameter default must be constant");
                break;
            }
            if (!sem_can_assign(param->type, init_type)) {
                sem_fail_expr(sem, param->init, "parameter default type mismatch");
                break;
            }
        }
        param = param->next;
    }
    if (!sem->failed) {
        sem_stmt_list(sem, func->ast->body);
    }
    sem->scope = old_scope;
    sem->current_func = old_func;
}

static void collect_main_labels(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    sem->scope = &sem->main_scope;
    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_STMT) {
            collect_labels_stmt(sem, item->stmt);
        }
        item = item->next;
    }
}

static void check_main(blitz_sem *sem)
{
    blitz_item *item = sem->program->items;

    sem->scope = &sem->main_scope;
    sem->current_func = 0;
    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_STMT) {
            sem_stmt_list(sem, item->stmt);
        }
        item = item->next;
    }
}

int blitz_sem_check(blitz_sem *sem, blitz_program *program)
{
    blitz_item *item;

    if (sem == 0 || program == 0) {
        return 0;
    }
    sem->program = program;
    sem->types = 0;
    sem->funcs = 0;
    sem->globals = 0;
    sem->arrays = 0;
    sem->main_scope.vars = 0;
    sem->main_scope.labels = 0;
    sem->main_scope.loop_depth = 0;
    sem->main_scope.is_main = 1;
    sem->scope = &sem->main_scope;
    sem->current_func = 0;
    sem->failed = 0;
    sem->error[0] = '\0';
    sem->error_pos.file = "";
    sem->error_pos.line = 1;
    sem->error_pos.column = 1;

    collect_types(sem);
    if (sem->failed) {
        return 0;
    }
    collect_functions(sem);
    if (sem->failed) {
        return 0;
    }
    collect_globals(sem);
    if (sem->failed) {
        return 0;
    }
    collect_dims_items(sem);
    if (sem->failed) {
        return 0;
    }
    eval_consts(sem);
    if (sem->failed) {
        return 0;
    }
    resolve_fields(sem);
    if (sem->failed) {
        return 0;
    }
    check_globals(sem);
    if (sem->failed) {
        return 0;
    }
    collect_main_labels(sem);
    if (sem->failed) {
        return 0;
    }
    item = sem->program->items;
    while (item != 0 && !sem->failed) {
        if (item->kind == BLITZ_ITEM_FUNCTION) {
            sem_func *func = find_func(sem, item->func->name);
            if (func != 0) {
                check_function_body(sem, func);
            }
        }
        item = item->next;
    }
    if (sem->failed) {
        return 0;
    }
    check_main(sem);
    return !sem->failed;
}

blitz_sem *blitz_sem_create(void)
{
    blitz_sem *sem = (blitz_sem *)malloc(sizeof(blitz_sem));

    if (sem == 0) {
        return 0;
    }
    memset(sem, 0, sizeof(*sem));
    sem->arena_data = (u8_t *)malloc(SEM_ARENA_BYTES);
    if (sem->arena_data == 0) {
        free(sem);
        return 0;
    }
    arena_init(&sem->arena, sem->arena_data, SEM_ARENA_BYTES);
    sem->type_int = new_type(sem, SEM_TYPE_INT, "Int");
    sem->type_float = new_type(sem, SEM_TYPE_FLOAT, "Float");
    sem->type_string = new_type(sem, SEM_TYPE_STRING, "String");
    sem->type_ptr = new_type(sem, SEM_TYPE_RAW, "Ptr");
    sem->type_null = new_type(sem, SEM_TYPE_NULL, "Null");
    sem->type_void = new_type(sem, SEM_TYPE_VOID, "Void");
    if (sem->type_int == 0 || sem->type_float == 0 || sem->type_string == 0 ||
        sem->type_ptr == 0 || sem->type_null == 0 || sem->type_void == 0) {
        free(sem->arena_data);
        free(sem);
        return 0;
    }
    return sem;
}

void blitz_sem_destroy(blitz_sem *sem)
{
    if (sem == 0) {
        return;
    }
    free(sem->arena_data);
    free(sem);
}

const char *blitz_sem_error(const blitz_sem *sem)
{
    return sem != 0 ? sem->error : "";
}

const blitz_pos *blitz_sem_error_pos(const blitz_sem *sem)
{
    return sem != 0 ? &sem->error_pos : 0;
}

const char *blitz_sem_type_name(const void *type)
{
    return type != 0 ? type_name((const sem_type *)type) : "<none>";
}

const char *blitz_sem_expr_type_name(const blitz_expr *expr)
{
    return expr != 0 ? blitz_sem_type_name(expr->sem_type) : "<none>";
}
