#ifndef B3D_BLITZ_PARSE_H
#define B3D_BLITZ_PARSE_H

/*
 * BlitzBasic parser.
 *
 * The parser owns its arena; the returned program and all of its names remain
 * valid until blitz_parser_destroy(). One parser parses one translation unit
 * (a main file plus its Include files). The caller must not reuse a parser
 * after a failed parse.
 *
 * Include files are expanded in place and included once per resolved path.
 * The parser reports the first error with a file/line/column position.
 */

#include <stddef.h>

#include "blitz/blitz_ast.h"

typedef struct blitz_parser blitz_parser;

blitz_parser *blitz_parser_create(void);
void blitz_parser_destroy(blitz_parser *parser);

/* Parses a file and its Include files. Returns 1 on success, 0 on error. */
int blitz_parse_file(blitz_parser *parser, const char *path);

/* Parses an in-memory source. `name` is used for positions and includes. */
int blitz_parse_source(blitz_parser *parser, const char *name,
                       const char *source, size_t length);

blitz_program *blitz_parser_program(blitz_parser *parser);

const char *blitz_parser_error(const blitz_parser *parser);
const blitz_pos *blitz_parser_error_pos(const blitz_parser *parser);

#endif /* B3D_BLITZ_PARSE_H */
