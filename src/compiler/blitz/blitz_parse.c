/*
 * blitz_parse.c - SteelBasic recursive-descent parser.
 *
 * Modern/strict Blitz grammar: ':' type tags, '.' field access, ';' statement
 * separators, single-word closing keywords (EndIf, ElseIf, EndFunction,
 * EndType, EndSelect), and End as program termination.
 *
 * The tree lives in a parser-owned arena. Names and literal text are copied
 * out of the source, so include buffers can be released as soon as their file
 * has been parsed.
 */

#include "blitz_parse.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blitz/blitz_lex.h"
#include "core/arena.h"
#include "core/str.h"

#define BLITZ_ARENA_BYTES (2 * 1024 * 1024)
#define BLITZ_MAX_INCLUDES 64
#define BLITZ_PATH_MAX 160
#define BLITZ_ERROR_MAX 256
#define BLITZ_MAX_DEPTH 16

#define BLITZ_SCOPE_PROG 0
#define BLITZ_SCOPE_BLOCK 1
#define BLITZ_SCOPE_LINE 2

typedef struct blitz_dim_name {
    const char *name;
    struct blitz_dim_name *next;
} blitz_dim_name;

struct blitz_parser {
    arena arena;
    u8_t *arena_data;
    blitz_program program;
    blitz_item *item_tail;
    blitz_dim_name *dim_names;
    blitz_lexer lexer;
    blitz_token current;
    const char *file;
    char error[BLITZ_ERROR_MAX];
    blitz_pos error_pos;
    int failed;
    int include_count;
    char include_paths[BLITZ_MAX_INCLUDES][BLITZ_PATH_MAX];
    int depth;
};

static blitz_expr *parse_expr(blitz_parser *parser, int optional);
static blitz_expr *parse_expr1(blitz_parser *parser, int optional);
static blitz_expr *parse_not(blitz_parser *parser, int optional);
static blitz_expr *parse_expr2(blitz_parser *parser, int optional);
static blitz_expr *parse_expr3(blitz_parser *parser, int optional);
static blitz_expr *parse_expr4(blitz_parser *parser, int optional);
static blitz_expr *parse_expr5(blitz_parser *parser, int optional);
static blitz_expr *parse_expr6(blitz_parser *parser, int optional);
static blitz_expr *parse_unary(blitz_parser *parser, int optional);
static blitz_expr *parse_primary(blitz_parser *parser, int optional);
static blitz_expr *parse_var_tail(blitz_parser *parser, blitz_pos pos,
                                  const char *name, const char *tag);
static blitz_expr *parse_var_ident(blitz_parser *parser);
static blitz_expr *parse_expr_list(blitz_parser *parser, int allow_empty);
static int parse_stmt_list(blitz_parser *parser, int scope,
                           blitz_stmt **head, blitz_stmt **tail);
static blitz_stmt *parse_statement(blitz_parser *parser);
static blitz_stmt *parse_if_tail(blitz_parser *parser, blitz_pos pos,
                                 blitz_expr *condition, int block_if);
static int parse_var_decl(blitz_parser *parser, blitz_decl_kind kind,
                          int require_init, int allow_vector,
                          blitz_var_decl **out);
static int parse_top_into(blitz_parser *parser);
static int parse_include(blitz_parser *parser, int scope,
                         blitz_stmt **stmt_head, blitz_stmt **stmt_tail);

static int parser_expect_keyword(blitz_parser *parser, blitz_keyword keyword,
                                 const char *what);

static int ascii_lower(int c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 'a';
    }
    return c;
}

static int name_eq(const char *a, const char *b)
{
    int i;

    if (a == 0 || b == 0) {
        return a == b;
    }
    for (i = 0; a[i] != '\0' && b[i] != '\0'; i++) {
        if (ascii_lower((unsigned char)a[i]) != ascii_lower((unsigned char)b[i])) {
            return 0;
        }
    }
    return a[i] == '\0' && b[i] == '\0';
}

static int path_lower_copy(char *dest, int capacity, const char *src)
{
    int i;

    if (dest == 0 || capacity <= 0 || src == 0) {
        return 0;
    }
    for (i = 0; src[i] != '\0' && i < capacity - 1; i++) {
        dest[i] = (char)ascii_lower((unsigned char)src[i]);
    }
    dest[i] = '\0';
    return src[i] == '\0';
}

static blitz_pos parser_pos(const blitz_parser *parser)
{
    blitz_pos pos;

    pos.file = parser->file;
    pos.line = parser->current.line;
    pos.column = parser->current.column;
    return pos;
}

static void parser_fail_at(blitz_parser *parser, blitz_pos pos, const char *message)
{
    if (parser->failed) {
        return;
    }
    parser->failed = 1;
    parser->error_pos = pos;
    str_copy(parser->error, (int)sizeof(parser->error), message);
}

static void parser_fail(blitz_parser *parser, const char *message)
{
    parser_fail_at(parser, parser_pos(parser), message);
}

static void parser_oom(blitz_parser *parser)
{
    parser_fail(parser, "out of parser memory");
}

static void parser_advance(blitz_parser *parser)
{
    if (parser->failed) {
        return;
    }
    blitz_lex_next(&parser->lexer, &parser->current);
    if (parser->current.type == BLITZ_TOKEN_ERROR) {
        parser_fail(parser, parser->current.text != 0 ? parser->current.text
                                                      : "lexer error");
    }
}

static void parser_skip_separators(blitz_parser *parser, int scope)
{
    for (;;) {
        if (parser->current.type == BLITZ_TOKEN_SEMICOLON) {
            parser_advance(parser);
            continue;
        }
        if (parser->current.type == BLITZ_TOKEN_NEWLINE && scope != BLITZ_SCOPE_LINE) {
            parser_advance(parser);
            continue;
        }
        break;
    }
}

static int parser_at_term(const blitz_parser *parser)
{
    return parser->current.type == BLITZ_TOKEN_NEWLINE ||
           parser->current.type == BLITZ_TOKEN_SEMICOLON ||
           parser->current.type == BLITZ_TOKEN_EOF;
}

static int parser_at_block_end(const blitz_parser *parser)
{
    if (parser->current.type == BLITZ_TOKEN_EOF) {
        return 1;
    }
    if (parser->current.type != BLITZ_TOKEN_KEYWORD) {
        return 0;
    }
    switch (parser->current.keyword) {
    case BLITZ_KW_ENDIF:
    case BLITZ_KW_ELSE:
    case BLITZ_KW_ELSEIF:
    case BLITZ_KW_WEND:
    case BLITZ_KW_NEXT:
    case BLITZ_KW_UNTIL:
    case BLITZ_KW_FOREVER:
    case BLITZ_KW_CASE:
    case BLITZ_KW_DEFAULT:
    case BLITZ_KW_ENDSELECT:
    case BLITZ_KW_ENDFUNCTION:
    case BLITZ_KW_ENDTYPE:
        return 1;
    default:
        return 0;
    }
}

static int parser_is_program_only_keyword(const blitz_parser *parser)
{
    if (parser->current.type != BLITZ_TOKEN_KEYWORD) {
        return 0;
    }
    switch (parser->current.keyword) {
    case BLITZ_KW_TYPE:
    case BLITZ_KW_FUNCTION:
    case BLITZ_KW_CONST:
    case BLITZ_KW_GLOBAL:
    case BLITZ_KW_DATA:
        return 1;
    default:
        return 0;
    }
}

static void parser_fail_expected(blitz_parser *parser, const char *what)
{
    char message[BLITZ_ERROR_MAX];

    str_copy(message, (int)sizeof(message), "expected ");
    str_append(message, (int)sizeof(message), what);
    str_append(message, (int)sizeof(message), ", found ");
    str_append(message, (int)sizeof(message),
               blitz_token_type_name(parser->current.type));
    if (parser->current.type == BLITZ_TOKEN_KEYWORD) {
        str_append(message, (int)sizeof(message), " ");
        str_append(message, (int)sizeof(message),
                   blitz_keyword_name(parser->current.keyword));
    }
    parser_fail(parser, message);
}

static int parser_expect(blitz_parser *parser, blitz_token_type type, const char *what)
{
    if (parser->current.type != type) {
        parser_fail_expected(parser, what);
        return 0;
    }
    parser_advance(parser);
    return 1;
}

static int parser_expect_keyword(blitz_parser *parser, blitz_keyword keyword,
                                 const char *what)
{
    if (parser->current.type != BLITZ_TOKEN_KEYWORD ||
        parser->current.keyword != keyword) {
        parser_fail_expected(parser, what);
        return 0;
    }
    parser_advance(parser);
    return 1;
}

static char *parser_text(blitz_parser *parser, const char *text, int length)
{
    char *copy;

    if (length < 0) {
        length = 0;
    }
    copy = (char *)arena_alloc(&parser->arena, length + 1, 1);
    if (copy == 0) {
        parser_oom(parser);
        return 0;
    }
    if (length > 0 && text != 0) {
        memcpy(copy, text, (size_t)length);
    }
    copy[length] = '\0';
    return copy;
}

static char *parser_current_text(blitz_parser *parser)
{
    return parser_text(parser, parser->current.text, parser->current.length);
}

static char *parser_name(blitz_parser *parser)
{
    char *name;

    if (parser->current.type != BLITZ_TOKEN_IDENT) {
        parser_fail_expected(parser, "identifier");
        return 0;
    }
    name = parser_current_text(parser);
    parser_advance(parser);
    return name;
}

static char *parser_type_name(blitz_parser *parser)
{
    return parser_name(parser);
}

static const char *parser_tag(blitz_parser *parser)
{
    const char *tag = "";
    char *type_name;

    if (parser->current.type == BLITZ_TOKEN_PERCENT) {
        tag = "%";
        parser_advance(parser);
    } else if (parser->current.type == BLITZ_TOKEN_HASH) {
        tag = "#";
        parser_advance(parser);
    } else if (parser->current.type == BLITZ_TOKEN_DOLLAR) {
        tag = "$";
        parser_advance(parser);
    } else if (parser->current.type == BLITZ_TOKEN_COLON) {
        parser_advance(parser);
        type_name = parser_name(parser);
        if (type_name == 0) {
            return 0;
        }
        tag = type_name;
    }
    return tag;
}

static void *parser_new(blitz_parser *parser, int size)
{
    void *node;

    node = arena_alloc(&parser->arena, size, (int)sizeof(void *));
    if (node == 0) {
        parser_oom(parser);
        return 0;
    }
    memset(node, 0, (size_t)size);
    return node;
}

static blitz_expr *make_expr(blitz_parser *parser, blitz_expr_kind kind, blitz_pos pos)
{
    blitz_expr *expr = (blitz_expr *)parser_new(parser, (int)sizeof(blitz_expr));

    if (expr != 0) {
        expr->kind = kind;
        expr->pos = pos;
    }
    return expr;
}

static blitz_expr *make_unary(blitz_parser *parser, blitz_op op, blitz_pos pos,
                              blitz_expr *operand)
{
    blitz_expr *expr = make_expr(parser, BLITZ_EXPR_UNARY, pos);

    if (expr != 0) {
        expr->op = op;
        expr->a = operand;
    }
    return expr;
}

static blitz_expr *make_binary(blitz_parser *parser, blitz_op op, blitz_pos pos,
                               blitz_expr *left, blitz_expr *right)
{
    blitz_expr *expr = make_expr(parser, BLITZ_EXPR_BINARY, pos);

    if (expr != 0) {
        expr->op = op;
        expr->a = left;
        expr->b = right;
    }
    return expr;
}

static blitz_stmt *make_stmt(blitz_parser *parser, blitz_stmt_kind kind, blitz_pos pos)
{
    blitz_stmt *stmt = (blitz_stmt *)parser_new(parser, (int)sizeof(blitz_stmt));

    if (stmt != 0) {
        stmt->kind = kind;
        stmt->pos = pos;
    }
    return stmt;
}

static blitz_item *make_item(blitz_parser *parser, blitz_item_kind kind, blitz_pos pos)
{
    blitz_item *item = (blitz_item *)parser_new(parser, (int)sizeof(blitz_item));

    if (item != 0) {
        item->kind = kind;
        item->pos = pos;
    }
    return item;
}

static blitz_var_decl *make_var_decl(blitz_parser *parser, blitz_decl_kind kind,
                                     blitz_pos pos)
{
    blitz_var_decl *decl = (blitz_var_decl *)parser_new(parser,
                                                        (int)sizeof(blitz_var_decl));

    if (decl != 0) {
        decl->kind = kind;
        decl->pos = pos;
    }
    return decl;
}

static blitz_case *make_case(blitz_parser *parser, blitz_pos pos)
{
    blitz_case *case_node = (blitz_case *)parser_new(parser, (int)sizeof(blitz_case));

    if (case_node != 0) {
        case_node->pos = pos;
    }
    return case_node;
}

static void append_expr(blitz_expr **head, blitz_expr **tail, blitz_expr *expr)
{
    if (expr == 0) {
        return;
    }
    expr->next = 0;
    if (*tail != 0) {
        (*tail)->next = expr;
    } else {
        *head = expr;
    }
    *tail = expr;
}

static void append_stmt(blitz_stmt **head, blitz_stmt **tail, blitz_stmt *stmt)
{
    blitz_stmt *last;

    if (stmt == 0) {
        return;
    }
    last = stmt;
    while (last->next != 0) {
        last = last->next;
    }
    if (*tail != 0) {
        (*tail)->next = stmt;
    } else {
        *head = stmt;
    }
    *tail = last;
}

static void append_item(blitz_parser *parser, blitz_item *item)
{
    if (item == 0) {
        return;
    }
    item->next = 0;
    if (parser->item_tail != 0) {
        parser->item_tail->next = item;
    } else {
        parser->program.items = item;
    }
    parser->item_tail = item;
}

static void append_var(blitz_var_decl **head, blitz_var_decl **tail,
                       blitz_var_decl *decl)
{
    if (decl == 0) {
        return;
    }
    decl->next = 0;
    if (*tail != 0) {
        (*tail)->next = decl;
    } else {
        *head = decl;
    }
    *tail = decl;
}

static void append_case(blitz_case **head, blitz_case **tail, blitz_case *case_node)
{
    if (case_node == 0) {
        return;
    }
    case_node->next = 0;
    if (*tail != 0) {
        (*tail)->next = case_node;
    } else {
        *head = case_node;
    }
    *tail = case_node;
}

static int is_dim_name(const blitz_parser *parser, const char *name)
{
    const blitz_dim_name *dim = parser->dim_names;

    while (dim != 0) {
        if (name_eq(dim->name, name)) {
            return 1;
        }
        dim = dim->next;
    }
    return 0;
}

static int add_dim_name(blitz_parser *parser, const char *name)
{
    blitz_dim_name *dim = (blitz_dim_name *)parser_new(parser,
                                                       (int)sizeof(blitz_dim_name));

    if (dim == 0) {
        return 0;
    }
    dim->name = name;
    dim->next = parser->dim_names;
    parser->dim_names = dim;
    return 1;
}

static int can_start_expr(const blitz_parser *parser)
{
    if (parser->current.type == BLITZ_TOKEN_INT ||
        parser->current.type == BLITZ_TOKEN_FLOAT ||
        parser->current.type == BLITZ_TOKEN_STRING ||
        parser->current.type == BLITZ_TOKEN_IDENT ||
        parser->current.type == BLITZ_TOKEN_LPAREN ||
        parser->current.type == BLITZ_TOKEN_PLUS ||
        parser->current.type == BLITZ_TOKEN_MINUS ||
        parser->current.type == BLITZ_TOKEN_TILDE) {
        return 1;
    }
    if (parser->current.type == BLITZ_TOKEN_KEYWORD) {
        switch (parser->current.keyword) {
        case BLITZ_KW_NEW:
        case BLITZ_KW_FIRST:
        case BLITZ_KW_LAST:
        case BLITZ_KW_NULL:
        case BLITZ_KW_TRUE:
        case BLITZ_KW_FALSE:
        case BLITZ_KW_PI:
        case BLITZ_KW_OBJECT:
        case BLITZ_KW_HANDLE:
        case BLITZ_KW_BEFORE:
        case BLITZ_KW_AFTER:
        case BLITZ_KW_ABS:
        case BLITZ_KW_SGN:
        case BLITZ_KW_INT:
        case BLITZ_KW_FLOAT:
        case BLITZ_KW_STR:
        case BLITZ_KW_NOT:
            return 1;
        default:
            return 0;
        }
    }
    return 0;
}

static blitz_expr *parse_expr_list(blitz_parser *parser, int allow_empty)
{
    blitz_expr *head = 0;
    blitz_expr *tail = 0;

    if (allow_empty && (parser->current.type == BLITZ_TOKEN_RPAREN ||
                        parser->current.type == BLITZ_TOKEN_RBRACKET ||
                        parser_at_term(parser))) {
        return 0;
    }
    for (;;) {
        blitz_expr *expr;

        if (!can_start_expr(parser)) {
            parser_fail_expected(parser, "expression");
            return 0;
        }
        expr = parse_expr(parser, 0);
        if (expr == 0) {
            return 0;
        }
        append_expr(&head, &tail, expr);
        if (parser->current.type == BLITZ_TOKEN_COMMA) {
            parser_advance(parser);
            continue;
        }
        break;
    }
    return head;
}

static blitz_expr *parse_expr(blitz_parser *parser, int optional)
{
    if (parser->failed) {
        return 0;
    }
    return parse_expr1(parser, optional);
}

/* Logical Not binds tighter than And/Or/Xor but looser than comparisons:
   `Not a = b` is `Not (a = b)`, while `Not a And Not b` is
   `(Not a) And (Not b)`. */
static blitz_expr *parse_not(blitz_parser *parser, int optional)
{
    if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
        parser->current.keyword == BLITZ_KW_NOT) {
        blitz_pos pos = parser_pos(parser);
        blitz_expr *operand;

        parser_advance(parser);
        operand = parse_not(parser, 0);
        if (operand == 0) {
            return 0;
        }
        return make_unary(parser, BLITZ_OP_NOT, pos, operand);
    }
    return parse_expr2(parser, optional);
}

static blitz_expr *parse_expr1(blitz_parser *parser, int optional)
{
    blitz_expr *left = parse_not(parser, optional);

    if (left == 0) {
        return 0;
    }
    for (;;) {
        blitz_op op;
        blitz_pos pos;
        blitz_expr *right;

        if (parser->current.type != BLITZ_TOKEN_KEYWORD) {
            break;
        }
        if (parser->current.keyword == BLITZ_KW_AND) {
            op = BLITZ_OP_AND;
        } else if (parser->current.keyword == BLITZ_KW_OR) {
            op = BLITZ_OP_OR;
        } else if (parser->current.keyword == BLITZ_KW_XOR) {
            op = BLITZ_OP_XOR;
        } else {
            break;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        right = parse_not(parser, 0);
        if (right == 0) {
            return 0;
        }
        left = make_binary(parser, op, pos, left, right);
        if (left == 0) {
            return 0;
        }
    }
    return left;
}

static blitz_expr *parse_expr2(blitz_parser *parser, int optional)
{
    blitz_expr *left = parse_expr3(parser, optional);

    if (left == 0) {
        return 0;
    }
    for (;;) {
        blitz_op op;
        blitz_pos pos;
        blitz_expr *right;

        switch (parser->current.type) {
        case BLITZ_TOKEN_EQUAL:
            op = BLITZ_OP_EQ;
            break;
        case BLITZ_TOKEN_NE:
            op = BLITZ_OP_NE;
            break;
        case BLITZ_TOKEN_LT:
            op = BLITZ_OP_LT;
            break;
        case BLITZ_TOKEN_GT:
            op = BLITZ_OP_GT;
            break;
        case BLITZ_TOKEN_LE:
            op = BLITZ_OP_LE;
            break;
        case BLITZ_TOKEN_GE:
            op = BLITZ_OP_GE;
            break;
        default:
            return left;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        right = parse_expr3(parser, 0);
        if (right == 0) {
            return 0;
        }
        left = make_binary(parser, op, pos, left, right);
        if (left == 0) {
            return 0;
        }
    }
}

static blitz_expr *parse_expr3(blitz_parser *parser, int optional)
{
    blitz_expr *left = parse_expr4(parser, optional);

    if (left == 0) {
        return 0;
    }
    for (;;) {
        blitz_op op;
        blitz_pos pos;
        blitz_expr *right;

        if (parser->current.type == BLITZ_TOKEN_PLUS) {
            op = BLITZ_OP_ADD;
        } else if (parser->current.type == BLITZ_TOKEN_MINUS) {
            op = BLITZ_OP_SUB;
        } else {
            return left;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        right = parse_expr4(parser, 0);
        if (right == 0) {
            return 0;
        }
        left = make_binary(parser, op, pos, left, right);
        if (left == 0) {
            return 0;
        }
    }
}

static blitz_expr *parse_expr4(blitz_parser *parser, int optional)
{
    blitz_expr *left = parse_expr5(parser, optional);

    if (left == 0) {
        return 0;
    }
    for (;;) {
        blitz_op op;
        blitz_pos pos;
        blitz_expr *right;

        if (parser->current.type != BLITZ_TOKEN_KEYWORD) {
            return left;
        }
        if (parser->current.keyword == BLITZ_KW_SHL) {
            op = BLITZ_OP_SHL;
        } else if (parser->current.keyword == BLITZ_KW_SHR) {
            op = BLITZ_OP_SHR;
        } else if (parser->current.keyword == BLITZ_KW_SAR) {
            op = BLITZ_OP_SAR;
        } else {
            return left;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        right = parse_expr5(parser, 0);
        if (right == 0) {
            return 0;
        }
        left = make_binary(parser, op, pos, left, right);
        if (left == 0) {
            return 0;
        }
    }
}

static blitz_expr *parse_expr5(blitz_parser *parser, int optional)
{
    blitz_expr *left = parse_expr6(parser, optional);

    if (left == 0) {
        return 0;
    }
    for (;;) {
        blitz_op op;
        blitz_pos pos;
        blitz_expr *right;

        if (parser->current.type == BLITZ_TOKEN_STAR) {
            op = BLITZ_OP_MUL;
        } else if (parser->current.type == BLITZ_TOKEN_SLASH) {
            op = BLITZ_OP_DIV;
        } else if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                   parser->current.keyword == BLITZ_KW_MOD) {
            op = BLITZ_OP_MOD;
        } else {
            return left;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        right = parse_expr6(parser, 0);
        if (right == 0) {
            return 0;
        }
        left = make_binary(parser, op, pos, left, right);
        if (left == 0) {
            return 0;
        }
    }
}

static blitz_expr *parse_expr6(blitz_parser *parser, int optional)
{
    blitz_expr *left = parse_unary(parser, optional);

    if (left == 0) {
        return 0;
    }
    for (;;) {
        blitz_pos pos;
        blitz_expr *right;

        if (parser->current.type != BLITZ_TOKEN_CARET) {
            return left;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        right = parse_unary(parser, 0);
        if (right == 0) {
            return 0;
        }
        left = make_binary(parser, BLITZ_OP_POW, pos, left, right);
        if (left == 0) {
            return 0;
        }
    }
}

static blitz_expr *parse_unary(blitz_parser *parser, int optional)
{
    blitz_pos pos;
    blitz_expr *operand;
    blitz_op op;

    if (parser->current.type == BLITZ_TOKEN_PLUS ||
        parser->current.type == BLITZ_TOKEN_MINUS ||
        parser->current.type == BLITZ_TOKEN_TILDE) {
        if (parser->current.type == BLITZ_TOKEN_PLUS) {
            op = BLITZ_OP_POS;
        } else if (parser->current.type == BLITZ_TOKEN_MINUS) {
            op = BLITZ_OP_NEG;
        } else {
            op = BLITZ_OP_BITNOT;
        }
        pos = parser_pos(parser);
        parser_advance(parser);
        operand = parse_unary(parser, 0);
        if (operand == 0) {
            return 0;
        }
        return make_unary(parser, op, pos, operand);
    }

    if (parser->current.type == BLITZ_TOKEN_KEYWORD) {
        if (parser->current.keyword == BLITZ_KW_NOT) {
            pos = parser_pos(parser);
            parser_advance(parser);
            operand = parse_unary(parser, 0);
            if (operand == 0) {
                return 0;
            }
            return make_unary(parser, BLITZ_OP_NOT, pos, operand);
        }
        if (parser->current.keyword == BLITZ_KW_ABS ||
            parser->current.keyword == BLITZ_KW_SGN) {
            op = parser->current.keyword == BLITZ_KW_ABS ? BLITZ_OP_ABS
                                                          : BLITZ_OP_SGN;
            pos = parser_pos(parser);
            parser_advance(parser);
            operand = parse_unary(parser, 0);
            if (operand == 0) {
                return 0;
            }
            return make_unary(parser, op, pos, operand);
        }

        if (parser->current.keyword == BLITZ_KW_INT ||
            parser->current.keyword == BLITZ_KW_FLOAT ||
            parser->current.keyword == BLITZ_KW_STR) {
            blitz_cast cast;
            blitz_expr *expr;

            if (parser->current.keyword == BLITZ_KW_INT) {
                cast = BLITZ_CAST_INT;
            } else if (parser->current.keyword == BLITZ_KW_FLOAT) {
                cast = BLITZ_CAST_FLOAT;
            } else {
                cast = BLITZ_CAST_STRING;
            }
            pos = parser_pos(parser);
            parser_advance(parser);
            if ((cast == BLITZ_CAST_INT && parser->current.type == BLITZ_TOKEN_PERCENT) ||
                (cast == BLITZ_CAST_FLOAT && parser->current.type == BLITZ_TOKEN_HASH) ||
                (cast == BLITZ_CAST_STRING && parser->current.type == BLITZ_TOKEN_DOLLAR)) {
                parser_advance(parser);
            }
            operand = parse_unary(parser, 0);
            if (operand == 0) {
                return 0;
            }
            expr = make_expr(parser, BLITZ_EXPR_CAST, pos);
            if (expr != 0) {
                expr->cast = cast;
                expr->a = operand;
            }
            return expr;
        }

        if (parser->current.keyword == BLITZ_KW_OBJECT) {
            blitz_expr *expr;
            char *type_name;

            pos = parser_pos(parser);
            parser_advance(parser);
            if (parser->current.type == BLITZ_TOKEN_COLON) {
                parser_advance(parser);
            } else {
                parser_fail_expected(parser, "':'");
                return 0;
            }
            type_name = parser_type_name(parser);
            if (type_name == 0) {
                return 0;
            }
            operand = parse_unary(parser, 0);
            if (operand == 0) {
                return 0;
            }
            expr = make_expr(parser, BLITZ_EXPR_OBJECT_CAST, pos);
            if (expr != 0) {
                expr->name = type_name;
                expr->a = operand;
            }
            return expr;
        }

        if (parser->current.keyword == BLITZ_KW_HANDLE) {
            blitz_expr *expr;

            pos = parser_pos(parser);
            parser_advance(parser);
            operand = parse_unary(parser, 0);
            if (operand == 0) {
                return 0;
            }
            expr = make_expr(parser, BLITZ_EXPR_HANDLE, pos);
            if (expr != 0) {
                expr->a = operand;
            }
            return expr;
        }

        if (parser->current.keyword == BLITZ_KW_BEFORE ||
            parser->current.keyword == BLITZ_KW_AFTER) {
            blitz_expr_kind kind = parser->current.keyword == BLITZ_KW_BEFORE
                                       ? BLITZ_EXPR_BEFORE
                                       : BLITZ_EXPR_AFTER;
            blitz_expr *expr;

            pos = parser_pos(parser);
            parser_advance(parser);
            operand = parse_unary(parser, 0);
            if (operand == 0) {
                return 0;
            }
            expr = make_expr(parser, kind, pos);
            if (expr != 0) {
                expr->a = operand;
            }
            return expr;
        }
    }

    return parse_primary(parser, optional);
}

static blitz_expr *parse_primary(blitz_parser *parser, int optional)
{
    blitz_pos pos;
    blitz_expr *expr;

    if (parser->current.type == BLITZ_TOKEN_LPAREN) {
        parser_advance(parser);
        expr = parse_expr(parser, 0);
        if (expr == 0) {
            return 0;
        }
        if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
            return 0;
        }
        return expr;
    }

    pos = parser_pos(parser);
    if (parser->current.type == BLITZ_TOKEN_INT) {
        expr = make_expr(parser, BLITZ_EXPR_INT, pos);
        if (expr != 0) {
            expr->int_value = parser->current.int_value;
            expr->text = parser_current_text(parser);
            expr->text_length = parser->current.length;
        }
        parser_advance(parser);
        return expr;
    }
    if (parser->current.type == BLITZ_TOKEN_FLOAT) {
        expr = make_expr(parser, BLITZ_EXPR_FLOAT, pos);
        if (expr != 0) {
            expr->text = parser_current_text(parser);
            expr->text_length = parser->current.length;
        }
        parser_advance(parser);
        return expr;
    }
    if (parser->current.type == BLITZ_TOKEN_STRING) {
        expr = make_expr(parser, BLITZ_EXPR_STRING, pos);
        if (expr != 0) {
            expr->text = parser_current_text(parser);
            expr->text_length = parser->current.length;
        }
        parser_advance(parser);
        return expr;
    }

    if (parser->current.type == BLITZ_TOKEN_KEYWORD) {
        if (parser->current.keyword == BLITZ_KW_NEW ||
            parser->current.keyword == BLITZ_KW_FIRST ||
            parser->current.keyword == BLITZ_KW_LAST) {
            blitz_expr_kind kind = parser->current.keyword == BLITZ_KW_NEW
                                       ? BLITZ_EXPR_NEW
                                       : (parser->current.keyword == BLITZ_KW_FIRST
                                              ? BLITZ_EXPR_FIRST
                                              : BLITZ_EXPR_LAST);
            char *type_name;

            parser_advance(parser);
            type_name = parser_type_name(parser);
            if (type_name == 0) {
                return 0;
            }
            expr = make_expr(parser, kind, pos);
            if (expr != 0) {
                expr->name = type_name;
            }
            return expr;
        }
        if (parser->current.keyword == BLITZ_KW_NULL ||
            parser->current.keyword == BLITZ_KW_TRUE ||
            parser->current.keyword == BLITZ_KW_FALSE ||
            parser->current.keyword == BLITZ_KW_PI) {
            blitz_expr_kind kind = parser->current.keyword == BLITZ_KW_NULL
                                       ? BLITZ_EXPR_NULL
                                       : (parser->current.keyword == BLITZ_KW_TRUE
                                              ? BLITZ_EXPR_TRUE
                                              : (parser->current.keyword == BLITZ_KW_FALSE
                                                     ? BLITZ_EXPR_FALSE
                                                     : BLITZ_EXPR_PI));
            parser_advance(parser);
            return make_expr(parser, kind, pos);
        }
    }

    if (parser->current.type == BLITZ_TOKEN_IDENT) {
        char *name;
        const char *tag;
        blitz_expr *call;

        name = parser_name(parser);
        if (name == 0) {
            return 0;
        }
        tag = parser_tag(parser);
        if (tag == 0) {
            return 0;
        }
        if (parser->current.type == BLITZ_TOKEN_LPAREN && !is_dim_name(parser, name)) {
            blitz_expr *args;

            parser_advance(parser);
            args = parse_expr_list(parser, 1);
            if (parser->failed) {
                return 0;
            }
            if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
                return 0;
            }
            call = make_expr(parser, BLITZ_EXPR_CALL, pos);
            if (call != 0) {
                call->name = name;
                call->tag = tag;
                call->a = args;
            }
            return call;
        }
        return parse_var_tail(parser, pos, name, tag);
    }

    if (!optional) {
        parser_fail_expected(parser, "expression");
    }
    return 0;
}

static blitz_expr *parse_var_tail(blitz_parser *parser, blitz_pos pos,
                                  const char *name, const char *tag)
{
    blitz_expr *base;

    if (parser->current.type == BLITZ_TOKEN_LPAREN) {
        blitz_expr *indices;

        parser_advance(parser);
        indices = parse_expr_list(parser, 0);
        if (parser->failed) {
            return 0;
        }
        if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
            return 0;
        }
        base = make_expr(parser, BLITZ_EXPR_VAR, pos);
        if (base != 0) {
            base->name = name;
            base->tag = tag;
            base->a = indices;
        }
    } else {
        base = make_expr(parser, BLITZ_EXPR_VAR, pos);
        if (base != 0) {
            base->name = name;
            base->tag = tag;
        }
    }
    if (base == 0) {
        return 0;
    }

    for (;;) {
        if (parser->current.type == BLITZ_TOKEN_DOT) {
            blitz_pos field_pos = parser_pos(parser);
            char *field_name;
            const char *field_tag;
            blitz_expr *field;

            parser_advance(parser);
            field_name = parser_name(parser);
            if (field_name == 0) {
                return 0;
            }
            field_tag = parser_tag(parser);
            if (field_tag == 0) {
                return 0;
            }
            field = make_expr(parser, BLITZ_EXPR_FIELD, field_pos);
            if (field == 0) {
                return 0;
            }
            field->a = base;
            field->name = field_name;
            field->tag = field_tag;
            base = field;

            if (parser->current.type == BLITZ_TOKEN_LBRACKET) {
                blitz_pos index_pos = parser_pos(parser);
                blitz_expr *index;
                blitz_expr *vector;

                parser_advance(parser);
                index = parse_expr(parser, 0);
                if (index == 0) {
                    return 0;
                }
                if (!parser_expect(parser, BLITZ_TOKEN_RBRACKET, "']'")) {
                    return 0;
                }
                vector = make_expr(parser, BLITZ_EXPR_VECTOR, index_pos);
                if (vector == 0) {
                    return 0;
                }
                vector->a = base;
                vector->b = index;
                base = vector;
            }
            continue;
        }

        if (parser->current.type == BLITZ_TOKEN_LBRACKET) {
            blitz_pos index_pos = parser_pos(parser);
            blitz_expr *index;
            blitz_expr *vector;

            parser_advance(parser);
            index = parse_expr(parser, 0);
            if (index == 0) {
                return 0;
            }
            if (!parser_expect(parser, BLITZ_TOKEN_RBRACKET, "']'")) {
                return 0;
            }
            vector = make_expr(parser, BLITZ_EXPR_VECTOR, index_pos);
            if (vector == 0) {
                return 0;
            }
            vector->a = base;
            vector->b = index;
            base = vector;
            continue;
        }
        break;
    }
    return base;
}

static blitz_expr *parse_var_ident(blitz_parser *parser)
{
    blitz_pos pos = parser_pos(parser);
    char *name = parser_name(parser);
    const char *tag;

    if (name == 0) {
        return 0;
    }
    tag = parser_tag(parser);
    if (tag == 0) {
        return 0;
    }
    return parse_var_tail(parser, pos, name, tag);
}

static int parser_paren_wrapper(blitz_parser *parser)
{
    blitz_lexer scan = parser->lexer;
    blitz_token token;
    int depth = 1;

    for (;;) {
        blitz_lex_next(&scan, &token);
        if (token.type == BLITZ_TOKEN_ERROR || token.type == BLITZ_TOKEN_EOF) {
            return 0;
        }
        if (token.type == BLITZ_TOKEN_NEWLINE || token.type == BLITZ_TOKEN_SEMICOLON) {
            return 0;
        }
        if (token.type == BLITZ_TOKEN_LPAREN) {
            depth++;
        } else if (token.type == BLITZ_TOKEN_RPAREN) {
            depth--;
            if (depth == 0) {
                blitz_lex_next(&scan, &token);
                return token.type == BLITZ_TOKEN_NEWLINE ||
                       token.type == BLITZ_TOKEN_SEMICOLON ||
                       token.type == BLITZ_TOKEN_EOF;
            }
        }
    }
}

static int parse_var_decl(blitz_parser *parser, blitz_decl_kind kind,
                          int require_init, int allow_vector,
                          blitz_var_decl **out)
{
    blitz_pos pos = parser_pos(parser);
    char *name;
    const char *tag;
    blitz_var_decl *decl;

    name = parser_name(parser);
    if (name == 0) {
        return 0;
    }
    tag = parser_tag(parser);
    if (tag == 0) {
        return 0;
    }
    decl = make_var_decl(parser, kind, pos);
    if (decl == 0) {
        return 0;
    }
    decl->name = name;
    decl->tag = tag;

    if (parser->current.type == BLITZ_TOKEN_LBRACKET) {
        blitz_expr *bounds;

        if (!allow_vector) {
            parser_fail(parser, "arrays may not be declared here");
            return 0;
        }
        parser_advance(parser);
        bounds = parse_expr(parser, 0);
        if (bounds == 0) {
            return 0;
        }
        if (!parser_expect(parser, BLITZ_TOKEN_RBRACKET, "']'")) {
            return 0;
        }
        decl->is_vector = 1;
        decl->bounds = bounds;
    } else if (parser->current.type == BLITZ_TOKEN_EQUAL) {
        parser_advance(parser);
        decl->init = parse_expr(parser, 0);
        if (decl->init == 0) {
            return 0;
        }
    } else if (require_init) {
        parser_fail_expected(parser, "'='");
        return 0;
    }
    *out = decl;
    return 1;
}

static int parse_var_items(blitz_parser *parser, blitz_decl_kind kind,
                           int require_init, int allow_vector)
{
    for (;;) {
        blitz_var_decl *decl;
        blitz_item *item;

        if (!parse_var_decl(parser, kind, require_init, allow_vector, &decl)) {
            return 0;
        }
        item = make_item(parser, BLITZ_ITEM_VAR, decl->pos);
        if (item == 0) {
            return 0;
        }
        item->var = decl;
        append_item(parser, item);
        if (parser->current.type != BLITZ_TOKEN_COMMA) {
            break;
        }
        parser_advance(parser);
    }
    return 1;
}

static blitz_func *parse_function(blitz_parser *parser)
{
    blitz_pos pos = parser_pos(parser);
    char *name;
    const char *tag;
    blitz_func *func;
    blitz_var_decl *params = 0;
    blitz_var_decl *param_tail = 0;
    blitz_stmt *body = 0;
    blitz_stmt *body_tail = 0;

    parser_advance(parser);
    name = parser_name(parser);
    if (name == 0) {
        return 0;
    }
    tag = parser_tag(parser);
    if (tag == 0) {
        return 0;
    }
    if (!parser_expect(parser, BLITZ_TOKEN_LPAREN, "'('")) {
        return 0;
    }
    if (parser->current.type != BLITZ_TOKEN_RPAREN) {
        for (;;) {
            blitz_var_decl *param;

            if (!parse_var_decl(parser, BLITZ_DECL_PARAM, 0, 1, &param)) {
                return 0;
            }
            append_var(&params, &param_tail, param);
            if (parser->current.type != BLITZ_TOKEN_COMMA) {
                break;
            }
            parser_advance(parser);
        }
    }
    if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
        return 0;
    }
    if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK, &body, &body_tail)) {
        return 0;
    }
    if (parser->current.type != BLITZ_TOKEN_KEYWORD ||
        parser->current.keyword != BLITZ_KW_ENDFUNCTION) {
        parser_fail_expected(parser, "'End Function'");
        return 0;
    }
    {
        blitz_stmt *implicit = make_stmt(parser, BLITZ_STMT_RETURN,
                                         parser_pos(parser));

        if (implicit == 0) {
            return 0;
        }
        append_stmt(&body, &body_tail, implicit);
    }
    parser_advance(parser);
    func = (blitz_func *)parser_new(parser, (int)sizeof(blitz_func));
    if (func == 0) {
        return 0;
    }
    func->pos = pos;
    func->name = name;
    func->tag = tag;
    func->params = params;
    func->body = body;
    return func;
}

static blitz_type *parse_type(blitz_parser *parser)
{
    blitz_pos pos = parser_pos(parser);
    char *name;
    blitz_var_decl *fields = 0;
    blitz_var_decl *field_tail = 0;
    blitz_type *type;

    parser_advance(parser);
    name = parser_name(parser);
    if (name == 0) {
        return 0;
    }
    while (parser->current.type == BLITZ_TOKEN_NEWLINE) {
        parser_advance(parser);
    }
    while (parser->current.type == BLITZ_TOKEN_KEYWORD &&
           parser->current.keyword == BLITZ_KW_FIELD) {
        parser_advance(parser);
        for (;;) {
            blitz_var_decl *field;

            if (!parse_var_decl(parser, BLITZ_DECL_FIELD, 0, 1, &field)) {
                return 0;
            }
            append_var(&fields, &field_tail, field);
            if (parser->current.type != BLITZ_TOKEN_COMMA) {
                break;
            }
            parser_advance(parser);
        }
        while (parser->current.type == BLITZ_TOKEN_NEWLINE) {
            parser_advance(parser);
        }
    }
    if (parser->current.type != BLITZ_TOKEN_KEYWORD ||
        parser->current.keyword != BLITZ_KW_ENDTYPE) {
        parser_fail_expected(parser, "'End Type'");
        return 0;
    }
    parser_advance(parser);
    type = (blitz_type *)parser_new(parser, (int)sizeof(blitz_type));
    if (type == 0) {
        return 0;
    }
    type->pos = pos;
    type->name = name;
    type->fields = fields;
    return type;
}

static blitz_stmt *parse_if_tail(blitz_parser *parser, blitz_pos pos,
                                 blitz_expr *condition, int block_if)
{
    blitz_stmt *stmt;
    blitz_stmt *then_body = 0;
    blitz_stmt *then_tail = 0;
    blitz_stmt *else_body = 0;
    blitz_stmt *else_tail = 0;

    if (!parse_stmt_list(parser, block_if ? BLITZ_SCOPE_BLOCK : BLITZ_SCOPE_LINE,
                         &then_body, &then_tail)) {
        return 0;
    }

    if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
        parser->current.keyword == BLITZ_KW_ELSEIF) {
        blitz_pos else_pos = parser_pos(parser);
        blitz_expr *else_condition;
        blitz_stmt *nested;

        parser_advance(parser);
        else_condition = parse_expr(parser, 0);
        if (else_condition == 0) {
            return 0;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_THEN) {
            parser_advance(parser);
        }
        nested = parse_if_tail(parser, else_pos, else_condition, block_if);
        if (nested == 0) {
            return 0;
        }
        else_body = nested;
    } else if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
               parser->current.keyword == BLITZ_KW_ELSE) {
        parser_advance(parser);
        if (!parse_stmt_list(parser,
                             block_if ? BLITZ_SCOPE_BLOCK : BLITZ_SCOPE_LINE,
                             &else_body, &else_tail)) {
            return 0;
        }
    }

    stmt = make_stmt(parser, BLITZ_STMT_IF, pos);
    if (stmt == 0) {
        return 0;
    }
    stmt->a = condition;
    stmt->body = then_body;
    stmt->else_body = else_body;
    return stmt;
}

static blitz_stmt *parse_statement(blitz_parser *parser)
{
    blitz_pos pos = parser_pos(parser);

    switch (parser->current.type) {
    case BLITZ_TOKEN_IDENT:
        {
            char *name;
            const char *tag;

            name = parser_name(parser);
            if (name == 0) {
                return 0;
            }
            tag = parser_tag(parser);
            if (tag == 0) {
                return 0;
            }

            if (!is_dim_name(parser, name) &&
                parser->current.type != BLITZ_TOKEN_EQUAL &&
                parser->current.type != BLITZ_TOKEN_DOT &&
                parser->current.type != BLITZ_TOKEN_LBRACKET) {
                blitz_expr *call;
                blitz_expr *args = 0;
                blitz_stmt *stmt;

                if (parser->current.type == BLITZ_TOKEN_LPAREN &&
                    parser_paren_wrapper(parser)) {
                    parser_advance(parser);
                    args = parse_expr_list(parser, 1);
                    if (parser->failed) {
                        return 0;
                    }
                    if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
                        return 0;
                    }
                } else {
                    args = parse_expr_list(parser, 1);
                    if (parser->failed) {
                        return 0;
                    }
                }
                call = make_expr(parser, BLITZ_EXPR_CALL, pos);
                if (call == 0) {
                    return 0;
                }
                call->name = name;
                call->tag = tag;
                call->a = args;
                stmt = make_stmt(parser, BLITZ_STMT_EXPR, pos);
                if (stmt == 0) {
                    return 0;
                }
                stmt->a = call;
                return stmt;
            } else {
                blitz_expr *var;
                blitz_expr *value;
                blitz_stmt *stmt;

                var = parse_var_tail(parser, pos, name, tag);
                if (var == 0) {
                    return 0;
                }
                if (!parser_expect(parser, BLITZ_TOKEN_EQUAL, "'='")) {
                    return 0;
                }
                value = parse_expr(parser, 0);
                if (value == 0) {
                    return 0;
                }
                stmt = make_stmt(parser, BLITZ_STMT_ASSIGN, pos);
                if (stmt == 0) {
                    return 0;
                }
                stmt->a = var;
                stmt->b = value;
                return stmt;
            }
        }

    case BLITZ_TOKEN_DOT:
        {
            char *name;
            blitz_stmt *stmt;

            parser_advance(parser);
            name = parser_name(parser);
            if (name == 0) {
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_LABEL, pos);
            if (stmt != 0) {
                stmt->name = name;
            }
            return stmt;
        }

    default:
        break;
    }

    if (parser->current.type != BLITZ_TOKEN_KEYWORD) {
        parser_fail_expected(parser, "statement");
        return 0;
    }

    switch (parser->current.keyword) {
    case BLITZ_KW_END:
        {
            blitz_expr *args = 0;
            blitz_expr *call;
            blitz_stmt *stmt;

            parser_advance(parser);
            if (parser->current.type == BLITZ_TOKEN_LPAREN) {
                parser_advance(parser);
                if (parser->current.type != BLITZ_TOKEN_RPAREN) {
                    args = parse_expr_list(parser, 0);
                    if (args == 0) {
                        return 0;
                    }
                }
                if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
                    return 0;
                }
            } else if (!parser_at_term(parser) && !parser_at_block_end(parser)) {
                args = parse_expr(parser, 0);
                if (args == 0) {
                    return 0;
                }
            }
            call = make_expr(parser, BLITZ_EXPR_CALL, pos);
            if (call == 0) {
                return 0;
            }
            call->name = "End";
            call->tag = "";
            call->a = args;
            stmt = make_stmt(parser, BLITZ_STMT_EXPR, pos);
            if (stmt == 0) {
                return 0;
            }
            stmt->a = call;
            return stmt;
        }

    case BLITZ_KW_IF:
        {
            blitz_expr *condition;
            blitz_stmt *stmt;
            int block_if;

            parser_advance(parser);
            condition = parse_expr(parser, 0);
            if (condition == 0) {
                return 0;
            }
            if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                parser->current.keyword == BLITZ_KW_THEN) {
                parser_advance(parser);
            }
            block_if = parser_at_term(parser);
            stmt = parse_if_tail(parser, pos, condition, block_if);
            if (stmt == 0) {
                return 0;
            }
            if (block_if) {
                if (!parser_expect_keyword(parser, BLITZ_KW_ENDIF, "'EndIf'")) {
                    return 0;
                }
            } else if (parser->current.type != BLITZ_TOKEN_NEWLINE &&
                       parser->current.type != BLITZ_TOKEN_EOF) {
                parser_fail_expected(parser, "end of line");
                return 0;
            }
            return stmt;
        }

    case BLITZ_KW_WHILE:
        {
            blitz_expr *condition;
            blitz_stmt *body = 0;
            blitz_stmt *body_tail = 0;
            blitz_stmt *stmt;

            parser_advance(parser);
            condition = parse_expr(parser, 0);
            if (condition == 0) {
                return 0;
            }
            if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK, &body, &body_tail)) {
                return 0;
            }
            if (!parser_expect_keyword(parser, BLITZ_KW_WEND, "'Wend'")) {
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_WHILE, pos);
            if (stmt != 0) {
                stmt->a = condition;
                stmt->body = body;
            }
            return stmt;
        }

    case BLITZ_KW_REPEAT:
        {
            blitz_stmt *body = 0;
            blitz_stmt *body_tail = 0;
            blitz_stmt *stmt;
            blitz_expr *until = 0;
            int forever = 0;

            parser_advance(parser);
            if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK, &body, &body_tail)) {
                return 0;
            }
            if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                parser->current.keyword == BLITZ_KW_UNTIL) {
                parser_advance(parser);
                until = parse_expr(parser, 0);
                if (until == 0) {
                    return 0;
                }
            } else if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                       parser->current.keyword == BLITZ_KW_FOREVER) {
                forever = 1;
                parser_advance(parser);
            } else {
                parser_fail_expected(parser, "'Until' or 'Forever'");
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_REPEAT, pos);
            if (stmt != 0) {
                stmt->body = body;
                stmt->a = until;
                stmt->flags = forever ? BLITZ_FLAG_FOREVER : BLITZ_FLAG_NONE;
            }
            return stmt;
        }

    case BLITZ_KW_SELECT:
        {
            blitz_expr *selector;
            blitz_case *cases = 0;
            blitz_case *case_tail = 0;
            blitz_stmt *default_body = 0;
            blitz_stmt *default_tail = 0;
            blitz_stmt *stmt;
            int saw_default = 0;

            parser_advance(parser);
            selector = parse_expr(parser, 0);
            if (selector == 0) {
                return 0;
            }
            for (;;) {
                parser_skip_separators(parser, BLITZ_SCOPE_BLOCK);
                if (parser->failed) {
                    return 0;
                }
                if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                    parser->current.keyword == BLITZ_KW_CASE) {
                    blitz_pos case_pos = parser_pos(parser);
                    blitz_expr *values;
                    blitz_stmt *body = 0;
                    blitz_stmt *body_tail = 0;
                    blitz_case *case_node;

                    if (saw_default) {
                        parser_fail(parser, "Case after Default");
                        return 0;
                    }
                    parser_advance(parser);
                    values = parse_expr_list(parser, 0);
                    if (values == 0) {
                        return 0;
                    }
                    if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK, &body, &body_tail)) {
                        return 0;
                    }
                    case_node = make_case(parser, case_pos);
                    if (case_node == 0) {
                        return 0;
                    }
                    case_node->values = values;
                    case_node->body = body;
                    append_case(&cases, &case_tail, case_node);
                    continue;
                }
                if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                    parser->current.keyword == BLITZ_KW_DEFAULT) {
                    if (saw_default) {
                        parser_fail(parser, "duplicate Default");
                        return 0;
                    }
                    saw_default = 1;
                    parser_advance(parser);
                    if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK,
                                         &default_body, &default_tail)) {
                        return 0;
                    }
                    continue;
                }
                if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                    parser->current.keyword == BLITZ_KW_ENDSELECT) {
                    parser_advance(parser);
                    break;
                }
                parser_fail_expected(parser, "'Case', 'Default' or 'End Select'");
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_SELECT, pos);
            if (stmt != 0) {
                stmt->a = selector;
                stmt->cases = cases;
                stmt->default_body = default_body;
            }
            return stmt;
        }

    case BLITZ_KW_FOR:
        {
            blitz_expr *var;
            blitz_expr *from;
            blitz_expr *to;
            blitz_expr *step = 0;
            blitz_stmt *body = 0;
            blitz_stmt *body_tail = 0;
            blitz_stmt *stmt;

            parser_advance(parser);
            var = parse_var_ident(parser);
            if (var == 0) {
                return 0;
            }
            if (!parser_expect(parser, BLITZ_TOKEN_EQUAL, "'='")) {
                return 0;
            }
            if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                parser->current.keyword == BLITZ_KW_EACH) {
                char *type_name;

                parser_advance(parser);
                type_name = parser_type_name(parser);
                if (type_name == 0) {
                    return 0;
                }
                if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK, &body, &body_tail)) {
                    return 0;
                }
                if (!parser_expect_keyword(parser, BLITZ_KW_NEXT, "'Next'")) {
                    return 0;
                }
                stmt = make_stmt(parser, BLITZ_STMT_FOR_EACH, pos);
                if (stmt != 0) {
                    stmt->a = var;
                    stmt->name = type_name;
                    stmt->body = body;
                }
                return stmt;
            }
            from = parse_expr(parser, 0);
            if (from == 0) {
                return 0;
            }
            if (!parser_expect_keyword(parser, BLITZ_KW_TO, "'To'")) {
                return 0;
            }
            to = parse_expr(parser, 0);
            if (to == 0) {
                return 0;
            }
            if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                parser->current.keyword == BLITZ_KW_STEP) {
                parser_advance(parser);
                step = parse_expr(parser, 0);
                if (step == 0) {
                    return 0;
                }
            }
            if (!parse_stmt_list(parser, BLITZ_SCOPE_BLOCK, &body, &body_tail)) {
                return 0;
            }
            if (!parser_expect_keyword(parser, BLITZ_KW_NEXT, "'Next'")) {
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_FOR, pos);
            if (stmt != 0) {
                stmt->a = var;
                stmt->b = from;
                stmt->c = to;
                stmt->d = step;
                stmt->body = body;
            }
            return stmt;
        }

    case BLITZ_KW_EXIT:
        parser_advance(parser);
        return make_stmt(parser, BLITZ_STMT_EXIT, pos);

    case BLITZ_KW_GOTO:
    case BLITZ_KW_GOSUB:
        {
            blitz_stmt_kind kind = parser->current.keyword == BLITZ_KW_GOTO
                                       ? BLITZ_STMT_GOTO
                                       : BLITZ_STMT_GOSUB;
            char *name;
            blitz_stmt *stmt;

            parser_advance(parser);
            name = parser_name(parser);
            if (name == 0) {
                return 0;
            }
            stmt = make_stmt(parser, kind, pos);
            if (stmt != 0) {
                stmt->name = name;
            }
            return stmt;
        }

    case BLITZ_KW_RETURN:
        {
            blitz_expr *value = 0;
            blitz_stmt *stmt;

            parser_advance(parser);
            if (!parser_at_term(parser)) {
                value = parse_expr(parser, 1);
                if (parser->failed) {
                    return 0;
                }
            }
            stmt = make_stmt(parser, BLITZ_STMT_RETURN, pos);
            if (stmt != 0) {
                stmt->a = value;
            }
            return stmt;
        }

    case BLITZ_KW_DELETE:
        {
            blitz_stmt *stmt;

            parser_advance(parser);
            if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                parser->current.keyword == BLITZ_KW_EACH) {
                char *type_name;

                parser_advance(parser);
                type_name = parser_type_name(parser);
                if (type_name == 0) {
                    return 0;
                }
                stmt = make_stmt(parser, BLITZ_STMT_DELETE_EACH, pos);
                if (stmt != 0) {
                    stmt->name = type_name;
                }
                return stmt;
            }
            {
                blitz_expr *object = parse_expr(parser, 0);

                if (object == 0) {
                    return 0;
                }
                stmt = make_stmt(parser, BLITZ_STMT_DELETE, pos);
                if (stmt != 0) {
                    stmt->a = object;
                }
                return stmt;
            }
        }

    case BLITZ_KW_INSERT:
        {
            blitz_expr *object;
            blitz_expr *reference;
            blitz_stmt *stmt;
            int before = 0;

            parser_advance(parser);
            object = parse_expr(parser, 0);
            if (object == 0) {
                return 0;
            }
            if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
                (parser->current.keyword == BLITZ_KW_BEFORE ||
                 parser->current.keyword == BLITZ_KW_AFTER)) {
                before = parser->current.keyword == BLITZ_KW_BEFORE;
                parser_advance(parser);
            } else {
                parser_fail_expected(parser, "'Before' or 'After'");
                return 0;
            }
            reference = parse_expr(parser, 0);
            if (reference == 0) {
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_INSERT, pos);
            if (stmt != 0) {
                stmt->a = object;
                stmt->b = reference;
                stmt->flags = before ? BLITZ_FLAG_BEFORE : BLITZ_FLAG_NONE;
            }
            return stmt;
        }

    case BLITZ_KW_READ:
        {
            blitz_expr *vars = 0;
            blitz_expr *var_tail = 0;
            blitz_stmt *stmt;

            parser_advance(parser);
            for (;;) {
                blitz_expr *var = parse_var_ident(parser);

                if (var == 0) {
                    return 0;
                }
                append_expr(&vars, &var_tail, var);
                if (parser->current.type != BLITZ_TOKEN_COMMA) {
                    break;
                }
                parser_advance(parser);
            }
            stmt = make_stmt(parser, BLITZ_STMT_READ, pos);
            if (stmt != 0) {
                stmt->a = vars;
            }
            return stmt;
        }

    case BLITZ_KW_RESTORE:
        {
            blitz_stmt *stmt;

            parser_advance(parser);
            stmt = make_stmt(parser, BLITZ_STMT_RESTORE, pos);
            if (stmt == 0) {
                return 0;
            }
            if (parser->current.type == BLITZ_TOKEN_IDENT) {
                stmt->name = parser_name(parser);
                if (stmt->name == 0) {
                    return 0;
                }
            }
            return stmt;
        }

    case BLITZ_KW_DATA:
        {
            blitz_expr *values;
            blitz_stmt *stmt;

            parser_advance(parser);
            values = parse_expr_list(parser, 0);
            if (values == 0) {
                return 0;
            }
            stmt = make_stmt(parser, BLITZ_STMT_DATA, pos);
            if (stmt != 0) {
                stmt->a = values;
            }
            return stmt;
        }

    case BLITZ_KW_DIM:
        {
            blitz_stmt *head = 0;
            blitz_stmt *tail = 0;

            parser_advance(parser);
            for (;;) {
                char *name;
                const char *tag;
                blitz_expr *bounds;
                blitz_stmt *stmt;

                name = parser_name(parser);
                if (name == 0) {
                    return 0;
                }
                tag = parser_tag(parser);
                if (tag == 0) {
                    return 0;
                }
                if (!parser_expect(parser, BLITZ_TOKEN_LPAREN, "'('")) {
                    return 0;
                }
                bounds = parse_expr_list(parser, 0);
                if (bounds == 0) {
                    return 0;
                }
                if (!parser_expect(parser, BLITZ_TOKEN_RPAREN, "')'")) {
                    return 0;
                }
                if (!add_dim_name(parser, name)) {
                    return 0;
                }
                stmt = make_stmt(parser, BLITZ_STMT_DIM, pos);
                if (stmt == 0) {
                    return 0;
                }
                stmt->name = name;
                stmt->tag = tag;
                stmt->a = bounds;
                append_stmt(&head, &tail, stmt);
                if (parser->current.type != BLITZ_TOKEN_COMMA) {
                    break;
                }
                parser_advance(parser);
            }
            return head;
        }

    case BLITZ_KW_LOCAL:
        {
            blitz_stmt *head = 0;
            blitz_stmt *tail = 0;

            parser_advance(parser);
            for (;;) {
                blitz_pos decl_pos = parser_pos(parser);
                char *name;
                const char *tag;
                blitz_expr *init = 0;
                blitz_expr *bounds = 0;
                blitz_stmt *stmt;

                name = parser_name(parser);
                if (name == 0) {
                    return 0;
                }
                tag = parser_tag(parser);
                if (tag == 0) {
                    return 0;
                }
                if (parser->current.type == BLITZ_TOKEN_LBRACKET) {
                    parser_advance(parser);
                    bounds = parse_expr(parser, 0);
                    if (bounds == 0) {
                        return 0;
                    }
                    if (!parser_expect(parser, BLITZ_TOKEN_RBRACKET, "']'")) {
                        return 0;
                    }
                } else if (parser->current.type == BLITZ_TOKEN_EQUAL) {
                    parser_advance(parser);
                    init = parse_expr(parser, 0);
                    if (init == 0) {
                        return 0;
                    }
                }
                stmt = make_stmt(parser, BLITZ_STMT_LOCAL, decl_pos);
                if (stmt == 0) {
                    return 0;
                }
                stmt->name = name;
                stmt->tag = tag;
                stmt->a = init;
                stmt->b = bounds;
                append_stmt(&head, &tail, stmt);
                if (parser->current.type != BLITZ_TOKEN_COMMA) {
                    break;
                }
                parser_advance(parser);
            }
            return head;
        }

    default:
        break;
    }

    parser_fail_expected(parser, "statement");
    return 0;
}

static int parse_stmt_list(blitz_parser *parser, int scope,
                           blitz_stmt **head, blitz_stmt **tail)
{
    for (;;) {
        blitz_stmt *stmt;

        if (parser->failed) {
            return 0;
        }
        parser_skip_separators(parser, scope);
        if (parser->failed) {
            return 0;
        }
        if (parser->current.type == BLITZ_TOKEN_EOF) {
            return 1;
        }
        if (scope == BLITZ_SCOPE_LINE &&
            parser->current.type == BLITZ_TOKEN_NEWLINE) {
            return 1;
        }
        if (parser_at_block_end(parser)) {
            return 1;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_INCLUDE) {
            if (scope == BLITZ_SCOPE_LINE) {
                parser_fail(parser, "Include is not allowed in a single-line block");
                return 0;
            }
            if (!parse_include(parser, scope, head, tail)) {
                return 0;
            }
            continue;
        }
        if (parser_is_program_only_keyword(parser)) {
            parser_fail(parser, "only allowed in the main program");
            return 0;
        }
        stmt = parse_statement(parser);
        if (stmt == 0) {
            return 0;
        }
        append_stmt(head, tail, stmt);
    }
}

static int parse_top_into(blitz_parser *parser)
{
    for (;;) {
        blitz_stmt *stmt;

        if (parser->failed) {
            return 0;
        }
        parser_skip_separators(parser, BLITZ_SCOPE_PROG);
        if (parser->failed) {
            return 0;
        }
        if (parser->current.type == BLITZ_TOKEN_EOF) {
            return 1;
        }
        if (parser_at_block_end(parser)) {
            parser_fail_expected(parser, "top-level declaration or statement");
            return 0;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_INCLUDE) {
            if (!parse_include(parser, BLITZ_SCOPE_PROG, 0, 0)) {
                return 0;
            }
            continue;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_FUNCTION) {
            blitz_func *func = parse_function(parser);
            blitz_item *item;

            if (func == 0) {
                return 0;
            }
            item = make_item(parser, BLITZ_ITEM_FUNCTION, func->pos);
            if (item == 0) {
                return 0;
            }
            item->func = func;
            append_item(parser, item);
            continue;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_TYPE) {
            blitz_type *type = parse_type(parser);
            blitz_item *item;

            if (type == 0) {
                return 0;
            }
            item = make_item(parser, BLITZ_ITEM_TYPE, type->pos);
            if (item == 0) {
                return 0;
            }
            item->type = type;
            append_item(parser, item);
            continue;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_CONST) {
            parser_advance(parser);
            if (!parse_var_items(parser, BLITZ_DECL_CONST, 1, 0)) {
                return 0;
            }
            continue;
        }
        if (parser->current.type == BLITZ_TOKEN_KEYWORD &&
            parser->current.keyword == BLITZ_KW_GLOBAL) {
            parser_advance(parser);
            if (!parse_var_items(parser, BLITZ_DECL_GLOBAL, 0, 1)) {
                return 0;
            }
            continue;
        }
        stmt = parse_statement(parser);
        if (stmt == 0) {
            return 0;
        }
        while (stmt != 0) {
            blitz_stmt *next = stmt->next;
            blitz_item *item = make_item(parser, BLITZ_ITEM_STMT, stmt->pos);

            if (item == 0) {
                return 0;
            }
            stmt->next = 0;
            item->stmt = stmt;
            append_item(parser, item);
            stmt = next;
        }
    }
}

static int parser_path_dir(const char *path, char *out, int capacity)
{
    int last = -1;
    int i;

    if (path == 0 || out == 0 || capacity <= 0) {
        return 0;
    }
    for (i = 0; path[i] != '\0'; i++) {
        if (path[i] == '/' || path[i] == '\\') {
            last = i;
        }
    }
    if (last < 0) {
        out[0] = '\0';
        return 1;
    }
    if (last >= capacity) {
        return 0;
    }
    memcpy(out, path, (size_t)last);
    out[last] = '\0';
    return 1;
}

static int parser_path_join(const char *base, const char *name,
                            char *out, int capacity)
{
    char separator = '\\';
    int i;

    if (name == 0 || out == 0 || capacity <= 0) {
        return 0;
    }
    if (name[0] == '/' || name[0] == '\\' ||
        (name[0] != '\0' && name[1] == ':')) {
        if (str_len(name) >= capacity) {
            return 0;
        }
        str_copy(out, capacity, name);
        return 1;
    }
    for (i = 0; base != 0 && base[i] != '\0'; i++) {
        if (base[i] == '/') {
            separator = '/';
            break;
        }
    }
    out[0] = '\0';
    if (base != 0 && base[0] != '\0') {
        int base_len = str_len(base);
        int name_len = str_len(name);

        if (base_len + 1 + name_len >= capacity) {
            return 0;
        }
        memcpy(out, base, (size_t)base_len);
        out[base_len] = separator;
        out[base_len + 1] = '\0';
        str_append(out, capacity, name);
        return 1;
    }
    if (str_len(name) >= capacity) {
        return 0;
    }
    str_copy(out, capacity, name);
    return 1;
}

static char *parser_read_file(const char *path, size_t *length)
{
    FILE *file;
    long size;
    char *data;

    file = fopen(path, "rb");
    if (file == 0) {
        return 0;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0;
    }
    size = ftell(file);
    if (size < 0) {
        fclose(file);
        return 0;
    }
    rewind(file);
    data = (char *)malloc((size_t)size + 1);
    if (data == 0) {
        fclose(file);
        return 0;
    }
    if (size > 0 && fread(data, 1, (size_t)size, file) != (size_t)size) {
        free(data);
        fclose(file);
        return 0;
    }
    data[size] = '\0';
    fclose(file);
    *length = (size_t)size;
    return data;
}

static int parser_seen_include(blitz_parser *parser, const char *path)
{
    char key[BLITZ_PATH_MAX];
    int i;

    if (!path_lower_copy(key, (int)sizeof(key), path)) {
        return 0;
    }
    for (i = 0; i < parser->include_count; i++) {
        if (str_eq(parser->include_paths[i], key)) {
            return 1;
        }
    }
    return 0;
}

static int parser_add_include(blitz_parser *parser, const char *path)
{
    char key[BLITZ_PATH_MAX];
    int i;

    if (parser->include_count >= BLITZ_MAX_INCLUDES) {
        parser_fail(parser, "too many include files");
        return 0;
    }
    if (!path_lower_copy(key, (int)sizeof(key), path)) {
        parser_fail(parser, "include path too long");
        return 0;
    }
    for (i = 0; i < parser->include_count; i++) {
        if (str_eq(parser->include_paths[i], key)) {
            return 1;
        }
    }
    str_copy(parser->include_paths[parser->include_count],
             (int)sizeof(parser->include_paths[parser->include_count]), key);
    parser->include_count++;
    return 1;
}

static int parse_include(blitz_parser *parser, int scope,
                         blitz_stmt **stmt_head, blitz_stmt **stmt_tail)
{
    blitz_pos include_pos = parser_pos(parser);
    char *relative;
    char directory[BLITZ_PATH_MAX];
    char resolved[BLITZ_PATH_MAX];
    char *source;
    size_t length = 0;
    blitz_lexer saved_lexer;
    blitz_token saved_token;
    const char *saved_file;
    int ok = 0;

    parser_advance(parser);
    if (parser->current.type != BLITZ_TOKEN_STRING) {
        parser_fail_expected(parser, "include filename");
        return 0;
    }
    relative = parser_current_text(parser);
    if (relative == 0) {
        return 0;
    }
    parser_advance(parser);

    if (!parser_path_dir(parser->file, directory, (int)sizeof(directory)) ||
        !parser_path_join(directory, relative, resolved, (int)sizeof(resolved))) {
        parser_fail_at(parser, include_pos, "include path too long");
        return 0;
    }
    if (parser_seen_include(parser, resolved)) {
        return 1;
    }
    if (parser->depth >= BLITZ_MAX_DEPTH) {
        parser_fail_at(parser, include_pos, "include nesting too deep");
        return 0;
    }
    source = parser_read_file(resolved, &length);
    if (source == 0) {
        parser_fail_at(parser, include_pos, "cannot open include file");
        return 0;
    }
    if (!parser_add_include(parser, resolved)) {
        free(source);
        return 0;
    }

    saved_lexer = parser->lexer;
    saved_token = parser->current;
    saved_file = parser->file;
    parser->file = parser_text(parser, resolved, str_len(resolved));
    if (parser->file == 0) {
        free(source);
        parser->lexer = saved_lexer;
        parser->current = saved_token;
        parser->file = saved_file;
        return 0;
    }
    parser->depth++;
    blitz_lex_init(&parser->lexer, source, length);
    parser_advance(parser);
    if (!parser->failed) {
        if (scope == BLITZ_SCOPE_PROG) {
            ok = parse_top_into(parser);
        } else {
            ok = parse_stmt_list(parser, scope, stmt_head, stmt_tail);
            if (ok && parser->current.type != BLITZ_TOKEN_EOF) {
                parser_fail(parser, "expected end of include file");
                ok = 0;
            }
        }
    }
    parser->depth--;
    parser->lexer = saved_lexer;
    parser->current = saved_token;
    parser->file = saved_file;
    free(source);
    return ok && !parser->failed;
}

static void parser_reset(blitz_parser *parser)
{
    arena_reset(&parser->arena);
    parser->program.items = 0;
    parser->item_tail = 0;
    parser->dim_names = 0;
    parser->failed = 0;
    parser->error[0] = '\0';
    parser->error_pos.file = "";
    parser->error_pos.line = 1;
    parser->error_pos.column = 1;
    parser->file = "";
    parser->include_count = 0;
    parser->depth = 0;
    memset(&parser->current, 0, sizeof(parser->current));
    parser->current.type = BLITZ_TOKEN_EOF;
    parser->current.line = 1;
    parser->current.column = 1;
}

blitz_parser *blitz_parser_create(void)
{
    blitz_parser *parser = (blitz_parser *)malloc(sizeof(blitz_parser));

    if (parser == 0) {
        return 0;
    }
    memset(parser, 0, sizeof(*parser));
    parser->arena_data = (u8_t *)malloc(BLITZ_ARENA_BYTES);
    if (parser->arena_data == 0) {
        free(parser);
        return 0;
    }
    arena_init(&parser->arena, parser->arena_data, BLITZ_ARENA_BYTES);
    parser_reset(parser);
    return parser;
}

void blitz_parser_destroy(blitz_parser *parser)
{
    if (parser == 0) {
        return;
    }
    free(parser->arena_data);
    free(parser);
}

int blitz_parse_file(blitz_parser *parser, const char *path)
{
    char *source;
    size_t length = 0;
    char *name;

    if (parser == 0) {
        return 0;
    }
    parser_reset(parser);
    if (path == 0) {
        parser_fail(parser, "invalid source path");
        return 0;
    }
    name = parser_text(parser, path, str_len(path));
    if (name == 0) {
        return 0;
    }
    parser->file = name;
    source = parser_read_file(path, &length);
    if (source == 0) {
        parser_fail(parser, "cannot open source file");
        return 0;
    }
    blitz_lex_init(&parser->lexer, source, length);
    parser_advance(parser);
    if (!parser->failed) {
        (void)parse_top_into(parser);
    }
    free(source);
    return !parser->failed;
}

int blitz_parse_source(blitz_parser *parser, const char *name,
                       const char *source, size_t length)
{
    char *file_name;

    if (parser == 0 || source == 0) {
        return 0;
    }
    parser_reset(parser);
    file_name = parser_text(parser, name, str_len(name));
    if (file_name == 0) {
        return 0;
    }
    parser->file = file_name;
    blitz_lex_init(&parser->lexer, source, length);
    parser_advance(parser);
    if (!parser->failed) {
        (void)parse_top_into(parser);
    }
    return !parser->failed;
}

blitz_program *blitz_parser_program(blitz_parser *parser)
{
    return parser != 0 ? &parser->program : 0;
}

const char *blitz_parser_error(const blitz_parser *parser)
{
    return parser != 0 ? parser->error : "";
}

const blitz_pos *blitz_parser_error_pos(const blitz_parser *parser)
{
    return parser != 0 ? &parser->error_pos : 0;
}
