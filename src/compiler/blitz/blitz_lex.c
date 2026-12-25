/*
 * blitz_lex.c - Blitz3D tokenizer.
 *
 * The lexer is deliberately small and pull-based: the parser keeps one token
 * of lookahead. No allocation, no source mutation, and no locale-dependent
 * character classification. Positions are 1-based lines and columns.
 */

#include "blitz_lex.h"

#include <stddef.h>

#include "core/str.h"

typedef struct {
    const char *text;
    blitz_keyword keyword;
} blitz_keyword_entry;

static const blitz_keyword_entry g_keywords[] = {
    {"dim", BLITZ_KW_DIM},
    {"goto", BLITZ_KW_GOTO},
    {"gosub", BLITZ_KW_GOSUB},
    {"return", BLITZ_KW_RETURN},
    {"exit", BLITZ_KW_EXIT},
    {"if", BLITZ_KW_IF},
    {"then", BLITZ_KW_THEN},
    {"else", BLITZ_KW_ELSE},
    {"end", BLITZ_KW_END},
    {"endif", BLITZ_KW_ENDIF},
    {"elseif", BLITZ_KW_ELSEIF},
    {"while", BLITZ_KW_WHILE},
    {"wend", BLITZ_KW_WEND},
    {"for", BLITZ_KW_FOR},
    {"to", BLITZ_KW_TO},
    {"step", BLITZ_KW_STEP},
    {"next", BLITZ_KW_NEXT},
    {"function", BLITZ_KW_FUNCTION},
    {"endfunction", BLITZ_KW_ENDFUNCTION},
    {"type", BLITZ_KW_TYPE},
    {"endtype", BLITZ_KW_ENDTYPE},
    {"each", BLITZ_KW_EACH},
    {"local", BLITZ_KW_LOCAL},
    {"global", BLITZ_KW_GLOBAL},
    {"field", BLITZ_KW_FIELD},
    {"const", BLITZ_KW_CONST},
    {"select", BLITZ_KW_SELECT},
    {"case", BLITZ_KW_CASE},
    {"default", BLITZ_KW_DEFAULT},
    {"endselect", BLITZ_KW_ENDSELECT},
    {"repeat", BLITZ_KW_REPEAT},
    {"until", BLITZ_KW_UNTIL},
    {"forever", BLITZ_KW_FOREVER},
    {"data", BLITZ_KW_DATA},
    {"read", BLITZ_KW_READ},
    {"restore", BLITZ_KW_RESTORE},
    {"abs", BLITZ_KW_ABS},
    {"sgn", BLITZ_KW_SGN},
    {"mod", BLITZ_KW_MOD},
    {"pi", BLITZ_KW_PI},
    {"true", BLITZ_KW_TRUE},
    {"false", BLITZ_KW_FALSE},
    {"int", BLITZ_KW_INT},
    {"float", BLITZ_KW_FLOAT},
    {"str", BLITZ_KW_STR},
    {"include", BLITZ_KW_INCLUDE},
    {"new", BLITZ_KW_NEW},
    {"delete", BLITZ_KW_DELETE},
    {"first", BLITZ_KW_FIRST},
    {"last", BLITZ_KW_LAST},
    {"insert", BLITZ_KW_INSERT},
    {"before", BLITZ_KW_BEFORE},
    {"after", BLITZ_KW_AFTER},
    {"null", BLITZ_KW_NULL},
    {"object", BLITZ_KW_OBJECT},
    {"handle", BLITZ_KW_HANDLE},
    {"and", BLITZ_KW_AND},
    {"or", BLITZ_KW_OR},
    {"xor", BLITZ_KW_XOR},
    {"not", BLITZ_KW_NOT},
    {"shl", BLITZ_KW_SHL},
    {"shr", BLITZ_KW_SHR},
    {"sar", BLITZ_KW_SAR}
};

static int is_alpha_char(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int is_digit_char(int c)
{
    return c >= '0' && c <= '9';
}

static int is_ident_char(int c)
{
    return is_alpha_char(c) || is_digit_char(c) || c == '_';
}

static int hex_value(int c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static char ascii_lower(int c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return (char)c;
}

static int lower_copy(char *dest, int capacity, const char *src, int length)
{
    int i;

    if (capacity <= 0) {
        return 0;
    }
    if (length >= capacity) {
        dest[0] = '\0';
        return 0;
    }
    for (i = 0; i < length; i++) {
        dest[i] = ascii_lower((unsigned char)src[i]);
    }
    dest[length] = '\0';
    return length;
}

static blitz_keyword lookup_keyword(const char *lower)
{
    int i;

    for (i = 0; i < (int)(sizeof(g_keywords) / sizeof(g_keywords[0])); i++) {
        if (str_eq(lower, g_keywords[i].text)) {
            return g_keywords[i].keyword;
        }
    }
    return BLITZ_KW_NONE;
}

static void set_token(blitz_token *token, blitz_token_type type, blitz_keyword keyword,
                      const char *text, int length, int line, int column, u32_t value)
{
    token->type = type;
    token->keyword = keyword;
    token->text = text;
    token->length = length;
    token->line = line;
    token->column = column;
    token->int_value = value;
}

static void set_error(blitz_lexer *lexer, const char *message)
{
    str_copy(lexer->error, (int)sizeof(lexer->error), message);
}

static void set_char_error(blitz_lexer *lexer, int c)
{
    char text[2];

    text[0] = (char)c;
    text[1] = '\0';
    str_copy(lexer->error, (int)sizeof(lexer->error), "unexpected character '");
    str_append(lexer->error, (int)sizeof(lexer->error), text);
    str_append(lexer->error, (int)sizeof(lexer->error), "'");
}

static int peek_char(const blitz_lexer *lexer, size_t offset)
{
    size_t at = lexer->pos + offset;

    if (at >= lexer->length) {
        return -1;
    }
    return (unsigned char)lexer->source[at];
}

static int take_char(blitz_lexer *lexer)
{
    int c;

    if (lexer->pos >= lexer->length) {
        return -1;
    }
    c = (unsigned char)lexer->source[lexer->pos++];
    if (c == '\n') {
        lexer->line++;
        lexer->column = 1;
    } else {
        lexer->column++;
    }
    return c;
}

static void advance_to(blitz_lexer *lexer, size_t target)
{
    while (lexer->pos < target) {
        (void)take_char(lexer);
    }
}

static size_t word_end(const blitz_lexer *lexer, size_t start)
{
    size_t at = start;

    if (at >= lexer->length || !is_alpha_char((unsigned char)lexer->source[at])) {
        return at;
    }
    at++;
    while (at < lexer->length && is_ident_char((unsigned char)lexer->source[at])) {
        at++;
    }
    return at;
}

static int parse_uint(const char *text, int length, int base, u32_t *value)
{
    u32_t result = 0;
    int i;
    int seen = 0;

    for (i = 0; i < length; i++) {
        int digit;

        if (base == 16) {
            digit = hex_value((unsigned char)text[i]);
        } else if (base == 2) {
            int c = (unsigned char)text[i];

            digit = (c == '0' || c == '1') ? c - '0' : -1;
        } else {
            digit = is_digit_char((unsigned char)text[i])
                        ? (unsigned char)text[i] - '0'
                        : -1;
        }
        if (digit < 0) {
            return 0;
        }
        if (base == 10) {
            if (result > (0xFFFFFFFFu - (u32_t)digit) / 10u) {
                return 0;
            }
        } else if (base == 16) {
            if (result > 0x0FFFFFFFu) {
                return 0;
            }
        } else if (result > 0x7FFFFFFFu) {
            return 0;
        }
        result = result * (u32_t)base + (u32_t)digit;
        seen = 1;
    }
    if (!seen) {
        return 0;
    }
    *value = result;
    return 1;
}

static int is_space_char(int c)
{
    return c == ' ' || c == '\t';
}

/* Rejects spaced classic closers ("End If", "Else If", ...). Returns 1 when a
   spaced closer was detected and fills `message` with a clear diagnostic. */
static int detect_spaced_closer(const blitz_lexer *lexer, size_t word_end_pos,
                                int keyword, char *message, int capacity)
{
    static const struct {
        int keyword;
        const char *next_word;
        const char *replacement;
    } closers[] = {
        {BLITZ_KW_END, "if", "EndIf"},
        {BLITZ_KW_END, "function", "EndFunction"},
        {BLITZ_KW_END, "type", "EndType"},
        {BLITZ_KW_END, "select", "EndSelect"},
        {BLITZ_KW_ELSE, "if", "ElseIf"}
    };
    size_t scan = word_end_pos;
    int i;

    while (scan < lexer->length && is_space_char((unsigned char)lexer->source[scan])) {
        scan++;
    }
    if (scan == word_end_pos) {
        return 0;
    }
    for (i = 0; i < (int)(sizeof(closers) / sizeof(closers[0])); i++) {
        size_t next_end;
        size_t next_len;
        int j;
        int match = 1;

        if (closers[i].keyword != keyword) {
            continue;
        }
        next_end = scan + str_len(closers[i].next_word);
        if (next_end > lexer->length) {
            continue;
        }
        for (j = 0; j < next_end - scan; j++) {
            if (ascii_lower((unsigned char)lexer->source[scan + j]) !=
                closers[i].next_word[j]) {
                match = 0;
                break;
            }
        }
        if (!match) {
            continue;
        }
        next_len = next_end;
        if (next_len < lexer->length &&
            is_ident_char((unsigned char)lexer->source[next_len])) {
            continue;
        }
        str_copy(message, capacity, "spaced closing keyword is not supported; use ");
        str_append(message, capacity, closers[i].replacement);
        return 1;
    }
    return 0;
}

static void lex_ident(blitz_lexer *lexer, blitz_token *token, size_t start,
                      int line, int column)
{
    size_t end = word_end(lexer, start);
    char word[64];
    int word_length = (int)(end - start);
    blitz_keyword keyword = BLITZ_KW_NONE;
    char message[128];

    if (word_length < (int)sizeof(word) &&
        lower_copy(word, (int)sizeof(word), lexer->source + start, word_length)) {
        keyword = lookup_keyword(word);
    }

    if (keyword != BLITZ_KW_NONE &&
        detect_spaced_closer(lexer, end, keyword, message, (int)sizeof(message))) {
        set_error(lexer, message);
        set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                  str_len(lexer->error), line, column, 0);
        advance_to(lexer, end);
        return;
    }

    advance_to(lexer, end);
    if (keyword != BLITZ_KW_NONE) {
        set_token(token, BLITZ_TOKEN_KEYWORD, keyword, lexer->source + start,
                  word_length, line, column, 0);
    } else {
        set_token(token, BLITZ_TOKEN_IDENT, BLITZ_KW_NONE, lexer->source + start,
                  word_length, line, column, 0);
    }
}

static void lex_number(blitz_lexer *lexer, blitz_token *token, size_t start,
                       int line, int column)
{
    int c = peek_char(lexer, 0);
    int n = peek_char(lexer, 1);
    size_t end;
    int length;
    u32_t value = 0;

    if (c == '.' && is_digit_char(n)) {
        end = start + 1;
        while (end < lexer->length && is_digit_char((unsigned char)lexer->source[end])) {
            end++;
        }
        advance_to(lexer, end);
        set_token(token, BLITZ_TOKEN_FLOAT, BLITZ_KW_NONE, lexer->source + start,
                  (int)(end - start), line, column, 0);
        return;
    }

    if (is_digit_char(c)) {
        end = start;
        while (end < lexer->length && is_digit_char((unsigned char)lexer->source[end])) {
            end++;
        }
        if (end < lexer->length && lexer->source[end] == '.') {
            end++;
            while (end < lexer->length &&
                   is_digit_char((unsigned char)lexer->source[end])) {
                end++;
            }
            advance_to(lexer, end);
            set_token(token, BLITZ_TOKEN_FLOAT, BLITZ_KW_NONE, lexer->source + start,
                      (int)(end - start), line, column, 0);
            return;
        }
        advance_to(lexer, end);
        length = (int)(end - start);
        if (!parse_uint(lexer->source + start, length, 10, &value)) {
            set_error(lexer, "integer literal out of range");
            set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                      str_len(lexer->error), line, column, 0);
            return;
        }
        set_token(token, BLITZ_TOKEN_INT, BLITZ_KW_NONE, lexer->source + start,
                  length, line, column, value);
        return;
    }

    if (c == '$' && hex_value(n) >= 0) {
        end = start + 1;
        while (end < lexer->length &&
               hex_value((unsigned char)lexer->source[end]) >= 0) {
            end++;
        }
        advance_to(lexer, end);
        if (!parse_uint(lexer->source + start + 1, (int)(end - start - 1), 16, &value)) {
            set_error(lexer, "hex literal out of range");
            set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                      str_len(lexer->error), line, column, 0);
            return;
        }
        set_token(token, BLITZ_TOKEN_INT, BLITZ_KW_NONE, lexer->source + start,
                  (int)(end - start), line, column, value);
        return;
    }

    if (c == '%' && (n == '0' || n == '1')) {
        end = start + 1;
        while (end < lexer->length) {
            int bit = (unsigned char)lexer->source[end];

            if (bit != '0' && bit != '1') {
                break;
            }
            end++;
        }
        advance_to(lexer, end);
        if (!parse_uint(lexer->source + start + 1, (int)(end - start - 1), 2, &value)) {
            set_error(lexer, "binary literal out of range");
            set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                      str_len(lexer->error), line, column, 0);
            return;
        }
        set_token(token, BLITZ_TOKEN_INT, BLITZ_KW_NONE, lexer->source + start,
                  (int)(end - start), line, column, value);
        return;
    }

    set_error(lexer, "invalid number");
    set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
              str_len(lexer->error), line, column, 0);
}

static void lex_string(blitz_lexer *lexer, blitz_token *token, int line, int column)
{
    size_t content_start;

    (void)take_char(lexer);
    content_start = lexer->pos;
    while (lexer->pos < lexer->length && lexer->source[lexer->pos] != '"' &&
           lexer->source[lexer->pos] != '\n') {
        (void)take_char(lexer);
    }
    if (lexer->pos < lexer->length && lexer->source[lexer->pos] == '"') {
        size_t content_end = lexer->pos;

        (void)take_char(lexer);
        set_token(token, BLITZ_TOKEN_STRING, BLITZ_KW_NONE,
                  lexer->source + content_start, (int)(content_end - content_start),
                  line, column, 0);
    } else {
        set_error(lexer, "unterminated string literal");
        set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                  str_len(lexer->error), line, column, 0);
    }
}

static void lex_operator(blitz_lexer *lexer, blitz_token *token, size_t start,
                         int line, int column)
{
    int c = peek_char(lexer, 0);
    int n = peek_char(lexer, 1);
    blitz_token_type type = BLITZ_TOKEN_ERROR;
    int two = 0;

    if ((c == '<' && n == '>') || (c == '>' && n == '<')) {
        type = BLITZ_TOKEN_NE;
        two = 1;
    } else if ((c == '<' && n == '=') || (c == '=' && n == '<')) {
        type = BLITZ_TOKEN_LE;
        two = 1;
    } else if ((c == '>' && n == '=') || (c == '=' && n == '>')) {
        type = BLITZ_TOKEN_GE;
        two = 1;
    } else {
        switch (c) {
        case '+':
            type = BLITZ_TOKEN_PLUS;
            break;
        case '-':
            type = BLITZ_TOKEN_MINUS;
            break;
        case '*':
            type = BLITZ_TOKEN_STAR;
            break;
        case '/':
            type = BLITZ_TOKEN_SLASH;
            break;
        case '^':
            type = BLITZ_TOKEN_CARET;
            break;
        case '~':
            type = BLITZ_TOKEN_TILDE;
            break;
        case '=':
            type = BLITZ_TOKEN_EQUAL;
            break;
        case '<':
            type = BLITZ_TOKEN_LT;
            break;
        case '>':
            type = BLITZ_TOKEN_GT;
            break;
        case '(':
            type = BLITZ_TOKEN_LPAREN;
            break;
        case ')':
            type = BLITZ_TOKEN_RPAREN;
            break;
        case ',':
            type = BLITZ_TOKEN_COMMA;
            break;
        case '[':
            type = BLITZ_TOKEN_LBRACKET;
            break;
        case ']':
            type = BLITZ_TOKEN_RBRACKET;
            break;
        case ':':
            type = BLITZ_TOKEN_COLON;
            break;
        case ';':
            type = BLITZ_TOKEN_SEMICOLON;
            break;
        case '.':
            type = BLITZ_TOKEN_DOT;
            break;
        case '$':
            type = BLITZ_TOKEN_DOLLAR;
            break;
        case '#':
            type = BLITZ_TOKEN_HASH;
            break;
        case '%':
            type = BLITZ_TOKEN_PERCENT;
            break;
        default:
            break;
        }
    }

    (void)take_char(lexer);
    if (two) {
        (void)take_char(lexer);
        set_token(token, type, BLITZ_KW_NONE, lexer->source + start, 2, line, column, 0);
        return;
    }
    if (type == BLITZ_TOKEN_ERROR) {
        set_char_error(lexer, c);
        set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                  str_len(lexer->error), line, column, 0);
        return;
    }
    set_token(token, type, BLITZ_KW_NONE, lexer->source + start, 1, line, column, 0);
}

void blitz_lex_init(blitz_lexer *lexer, const char *source, size_t length)
{
    lexer->source = source;
    lexer->length = source != 0 ? length : 0;
    lexer->pos = 0;
    lexer->line = 1;
    lexer->column = 1;
    lexer->error[0] = '\0';
}

void blitz_lex_next(blitz_lexer *lexer, blitz_token *token)
{
    int c;
    size_t start;
    int line;
    int column;

    for (;;) {
        if (lexer->pos >= lexer->length) {
            set_token(token, BLITZ_TOKEN_EOF, BLITZ_KW_NONE, "", 0,
                      lexer->line, lexer->column, 0);
            return;
        }
        c = peek_char(lexer, 0);
        if (c == '\r' || c == ' ' || c == '\t' || c == '\f' || c == '\v') {
            (void)take_char(lexer);
            continue;
        }
        if (c == '\'') {
            while (lexer->pos < lexer->length && lexer->source[lexer->pos] != '\n') {
                (void)take_char(lexer);
            }
            continue;
        }
        if (c == '/' && peek_char(lexer, 1) == '*') {
            int start_line = lexer->line;
            int start_column = lexer->column;
            (void)take_char(lexer);
            (void)take_char(lexer);
            for (;;) {
                if (lexer->pos >= lexer->length) {
                    set_error(lexer, "unterminated block comment");
                    set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE,
                              lexer->error, str_len(lexer->error),
                              start_line, start_column, 0);
                    return;
                }
                if (peek_char(lexer, 0) == '*' && peek_char(lexer, 1) == '/') {
                    (void)take_char(lexer);
                    (void)take_char(lexer);
                    break;
                }
                (void)take_char(lexer);
            }
            continue;
        }
        if (c == '\\') {
            int start_line = lexer->line;
            int start_column = lexer->column;
            (void)take_char(lexer);
            set_error(lexer, "backslash field access is not supported; use '.'");
            set_token(token, BLITZ_TOKEN_ERROR, BLITZ_KW_NONE, lexer->error,
                      str_len(lexer->error), start_line, start_column, 0);
            return;
        }
        break;
    }

    start = lexer->pos;
    line = lexer->line;
    column = lexer->column;

    if (c == '\n') {
        (void)take_char(lexer);
        set_token(token, BLITZ_TOKEN_NEWLINE, BLITZ_KW_NONE, lexer->source + start,
                  1, line, column, 0);
        return;
    }
    if (is_alpha_char(c)) {
        lex_ident(lexer, token, start, line, column);
        return;
    }
    if (is_digit_char(c) || (c == '.' && is_digit_char(peek_char(lexer, 1))) ||
        (c == '$' && hex_value(peek_char(lexer, 1)) >= 0) ||
        (c == '%' && (peek_char(lexer, 1) == '0' || peek_char(lexer, 1) == '1'))) {
        lex_number(lexer, token, start, line, column);
        return;
    }
    if (c == '"') {
        lex_string(lexer, token, line, column);
        return;
    }
    lex_operator(lexer, token, start, line, column);
}

int blitz_token_equals(const blitz_token *token, const char *text)
{
    int i;

    if (token == 0 || text == 0) {
        return 0;
    }
    if (token->type != BLITZ_TOKEN_IDENT && token->type != BLITZ_TOKEN_KEYWORD) {
        return 0;
    }
    if (token->text == 0) {
        return 0;
    }
    for (i = 0; i < token->length; i++) {
        if (text[i] == '\0') {
            return 0;
        }
        if (ascii_lower((unsigned char)token->text[i]) !=
            ascii_lower((unsigned char)text[i])) {
            return 0;
        }
    }
    return text[token->length] == '\0';
}

const char *blitz_token_type_name(blitz_token_type type)
{
    switch (type) {
    case BLITZ_TOKEN_EOF:
        return "eof";
    case BLITZ_TOKEN_ERROR:
        return "error";
    case BLITZ_TOKEN_NEWLINE:
        return "newline";
    case BLITZ_TOKEN_IDENT:
        return "identifier";
    case BLITZ_TOKEN_INT:
        return "integer";
    case BLITZ_TOKEN_FLOAT:
        return "float";
    case BLITZ_TOKEN_STRING:
        return "string";
    case BLITZ_TOKEN_KEYWORD:
        return "keyword";
    case BLITZ_TOKEN_PLUS:
        return "+";
    case BLITZ_TOKEN_MINUS:
        return "-";
    case BLITZ_TOKEN_STAR:
        return "*";
    case BLITZ_TOKEN_SLASH:
        return "/";
    case BLITZ_TOKEN_CARET:
        return "^";
    case BLITZ_TOKEN_TILDE:
        return "~";
    case BLITZ_TOKEN_EQUAL:
        return "=";
    case BLITZ_TOKEN_LT:
        return "<";
    case BLITZ_TOKEN_GT:
        return ">";
    case BLITZ_TOKEN_LE:
        return "<=";
    case BLITZ_TOKEN_GE:
        return ">=";
    case BLITZ_TOKEN_NE:
        return "<>";
    case BLITZ_TOKEN_LPAREN:
        return "(";
    case BLITZ_TOKEN_RPAREN:
        return ")";
    case BLITZ_TOKEN_COMMA:
        return ",";
    case BLITZ_TOKEN_LBRACKET:
        return "[";
    case BLITZ_TOKEN_RBRACKET:
        return "]";
    case BLITZ_TOKEN_BACKSLASH:
        return "\\";
    case BLITZ_TOKEN_COLON:
        return ":";
    case BLITZ_TOKEN_DOT:
        return ".";
    case BLITZ_TOKEN_DOLLAR:
        return "$";
    case BLITZ_TOKEN_HASH:
        return "#";
    case BLITZ_TOKEN_PERCENT:
        return "%";
    case BLITZ_TOKEN_SEMICOLON:
        return ";";
    }
    return "?";
}

const char *blitz_keyword_name(blitz_keyword keyword)
{
    switch (keyword) {
    case BLITZ_KW_NONE:
        return "";
    case BLITZ_KW_DIM:
        return "dim";
    case BLITZ_KW_GOTO:
        return "goto";
    case BLITZ_KW_GOSUB:
        return "gosub";
    case BLITZ_KW_RETURN:
        return "return";
    case BLITZ_KW_EXIT:
        return "exit";
    case BLITZ_KW_IF:
        return "if";
    case BLITZ_KW_THEN:
        return "then";
    case BLITZ_KW_ELSE:
        return "else";
    case BLITZ_KW_ENDIF:
        return "endif";
    case BLITZ_KW_ELSEIF:
        return "elseif";
    case BLITZ_KW_WHILE:
        return "while";
    case BLITZ_KW_WEND:
        return "wend";
    case BLITZ_KW_FOR:
        return "for";
    case BLITZ_KW_TO:
        return "to";
    case BLITZ_KW_STEP:
        return "step";
    case BLITZ_KW_NEXT:
        return "next";
    case BLITZ_KW_FUNCTION:
        return "function";
    case BLITZ_KW_ENDFUNCTION:
        return "endfunction";
    case BLITZ_KW_TYPE:
        return "type";
    case BLITZ_KW_ENDTYPE:
        return "endtype";
    case BLITZ_KW_EACH:
        return "each";
    case BLITZ_KW_LOCAL:
        return "local";
    case BLITZ_KW_GLOBAL:
        return "global";
    case BLITZ_KW_FIELD:
        return "field";
    case BLITZ_KW_CONST:
        return "const";
    case BLITZ_KW_SELECT:
        return "select";
    case BLITZ_KW_CASE:
        return "case";
    case BLITZ_KW_DEFAULT:
        return "default";
    case BLITZ_KW_ENDSELECT:
        return "endselect";
    case BLITZ_KW_REPEAT:
        return "repeat";
    case BLITZ_KW_UNTIL:
        return "until";
    case BLITZ_KW_FOREVER:
        return "forever";
    case BLITZ_KW_DATA:
        return "data";
    case BLITZ_KW_READ:
        return "read";
    case BLITZ_KW_RESTORE:
        return "restore";
    case BLITZ_KW_ABS:
        return "abs";
    case BLITZ_KW_SGN:
        return "sgn";
    case BLITZ_KW_MOD:
        return "mod";
    case BLITZ_KW_PI:
        return "pi";
    case BLITZ_KW_TRUE:
        return "true";
    case BLITZ_KW_FALSE:
        return "false";
    case BLITZ_KW_INT:
        return "int";
    case BLITZ_KW_FLOAT:
        return "float";
    case BLITZ_KW_STR:
        return "str";
    case BLITZ_KW_INCLUDE:
        return "include";
    case BLITZ_KW_NEW:
        return "new";
    case BLITZ_KW_DELETE:
        return "delete";
    case BLITZ_KW_FIRST:
        return "first";
    case BLITZ_KW_LAST:
        return "last";
    case BLITZ_KW_INSERT:
        return "insert";
    case BLITZ_KW_BEFORE:
        return "before";
    case BLITZ_KW_AFTER:
        return "after";
    case BLITZ_KW_NULL:
        return "null";
    case BLITZ_KW_OBJECT:
        return "object";
    case BLITZ_KW_HANDLE:
        return "handle";
    case BLITZ_KW_AND:
        return "and";
    case BLITZ_KW_OR:
        return "or";
    case BLITZ_KW_XOR:
        return "xor";
    case BLITZ_KW_NOT:
        return "not";
    case BLITZ_KW_SHL:
        return "shl";
    case BLITZ_KW_SHR:
        return "shr";
    case BLITZ_KW_SAR:
        return "sar";
    case BLITZ_KW_END:
        return "end";
    }
    return "";
}
