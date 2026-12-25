#ifndef B3D_BLITZ_LEX_H
#define B3D_BLITZ_LEX_H

/*
 * SteelBasic lexer (modern/strict Blitz dialect).
 *
 * Tokens point into the caller's source buffer; the lexer never allocates and
 * never modifies the source. Type tags (%, #, $, :Type) are separate tokens.
 *
 *   - identifiers and keywords are case-insensitive and start with a letter;
 *   - ' starts a line comment; slash-star ... star-slash is a block comment;
 *   - ; separates statements on one line; newline terminates statements;
 *   - integers are decimal, $hex or %binary;
 *   - floats use a decimal point, including .5 and 1.;
 *   - strings are byte strings with no escape sequences;
 *   - closing keywords are single words only (EndIf, ElseIf, EndFunction,
 *     EndType, EndSelect); spaced Blitz forms are rejected.
 */

#include <stddef.h>

#include "core/types.h"

typedef enum {
    BLITZ_TOKEN_EOF = 0,
    BLITZ_TOKEN_ERROR,
    BLITZ_TOKEN_NEWLINE,
    BLITZ_TOKEN_IDENT,
    BLITZ_TOKEN_INT,
    BLITZ_TOKEN_FLOAT,
    BLITZ_TOKEN_STRING,
    BLITZ_TOKEN_KEYWORD,
    BLITZ_TOKEN_PLUS,
    BLITZ_TOKEN_MINUS,
    BLITZ_TOKEN_STAR,
    BLITZ_TOKEN_SLASH,
    BLITZ_TOKEN_CARET,
    BLITZ_TOKEN_TILDE,
    BLITZ_TOKEN_EQUAL,
    BLITZ_TOKEN_LT,
    BLITZ_TOKEN_GT,
    BLITZ_TOKEN_LE,
    BLITZ_TOKEN_GE,
    BLITZ_TOKEN_NE,
    BLITZ_TOKEN_LPAREN,
    BLITZ_TOKEN_RPAREN,
    BLITZ_TOKEN_COMMA,
    BLITZ_TOKEN_LBRACKET,
    BLITZ_TOKEN_RBRACKET,
    BLITZ_TOKEN_BACKSLASH,
    BLITZ_TOKEN_COLON,
    BLITZ_TOKEN_DOT,
    BLITZ_TOKEN_DOLLAR,
    BLITZ_TOKEN_HASH,
    BLITZ_TOKEN_PERCENT,
    BLITZ_TOKEN_SEMICOLON
} blitz_token_type;

typedef enum {
    BLITZ_KW_NONE = 0,
    BLITZ_KW_DIM,
    BLITZ_KW_GOTO,
    BLITZ_KW_GOSUB,
    BLITZ_KW_RETURN,
    BLITZ_KW_EXIT,
    BLITZ_KW_IF,
    BLITZ_KW_THEN,
    BLITZ_KW_ELSE,
    BLITZ_KW_ENDIF,
    BLITZ_KW_ELSEIF,
    BLITZ_KW_WHILE,
    BLITZ_KW_WEND,
    BLITZ_KW_FOR,
    BLITZ_KW_TO,
    BLITZ_KW_STEP,
    BLITZ_KW_NEXT,
    BLITZ_KW_FUNCTION,
    BLITZ_KW_ENDFUNCTION,
    BLITZ_KW_TYPE,
    BLITZ_KW_ENDTYPE,
    BLITZ_KW_EACH,
    BLITZ_KW_LOCAL,
    BLITZ_KW_GLOBAL,
    BLITZ_KW_FIELD,
    BLITZ_KW_CONST,
    BLITZ_KW_SELECT,
    BLITZ_KW_CASE,
    BLITZ_KW_DEFAULT,
    BLITZ_KW_ENDSELECT,
    BLITZ_KW_REPEAT,
    BLITZ_KW_UNTIL,
    BLITZ_KW_FOREVER,
    BLITZ_KW_DATA,
    BLITZ_KW_READ,
    BLITZ_KW_RESTORE,
    BLITZ_KW_ABS,
    BLITZ_KW_SGN,
    BLITZ_KW_MOD,
    BLITZ_KW_PI,
    BLITZ_KW_TRUE,
    BLITZ_KW_FALSE,
    BLITZ_KW_INT,
    BLITZ_KW_FLOAT,
    BLITZ_KW_STR,
    BLITZ_KW_INCLUDE,
    BLITZ_KW_NEW,
    BLITZ_KW_DELETE,
    BLITZ_KW_FIRST,
    BLITZ_KW_LAST,
    BLITZ_KW_INSERT,
    BLITZ_KW_BEFORE,
    BLITZ_KW_AFTER,
    BLITZ_KW_NULL,
    BLITZ_KW_OBJECT,
    BLITZ_KW_HANDLE,
    BLITZ_KW_AND,
    BLITZ_KW_OR,
    BLITZ_KW_XOR,
    BLITZ_KW_NOT,
    BLITZ_KW_SHL,
    BLITZ_KW_SHR,
    BLITZ_KW_SAR,
    BLITZ_KW_END
} blitz_keyword;

typedef struct {
    blitz_token_type type;
    blitz_keyword keyword;
    int line;
    int column;
    const char *text;
    int length;
    u32_t int_value;
} blitz_token;

typedef struct {
    const char *source;
    size_t length;
    size_t pos;
    int line;
    int column;
    char error[128];
} blitz_lexer;

void blitz_lex_init(blitz_lexer *lexer, const char *source, size_t length);

/* Reads the next token. At end of input this returns BLITZ_TOKEN_EOF forever. */
void blitz_lex_next(blitz_lexer *lexer, blitz_token *token);

/* Case-insensitive comparison of an identifier or keyword token with text. */
int blitz_token_equals(const blitz_token *token, const char *text);

const char *blitz_token_type_name(blitz_token_type type);
const char *blitz_keyword_name(blitz_keyword keyword);

#endif /* B3D_BLITZ_LEX_H */
