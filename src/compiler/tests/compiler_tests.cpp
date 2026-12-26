#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

extern "C" {
#include "steelbasic_compiler.h"
#include "../../lua_runtime.h"
#include "lua.h"
#include "lauxlib.h"
#include "blitz/blitz_ast.h"
#include "blitz/blitz_binding.h"
#include "blitz/blitz_builtin.h"
#include "blitz/blitz_lua_emit.h"
#include "blitz/blitz_lex.h"
#include "blitz/blitz_parse.h"
#include "blitz/blitz_sem.h"
}

static int g_checks = 0;
static int g_failures = 0;

static void check(int condition, const char *expression, int line)
{
  ++g_checks;
  if (!condition)
  {
    ++g_failures;
    printf("FAIL line %d: %s\n", line, expression);
  }
}

static void checkText(const char *actual, const char *expected, int line, const char *expression)
{
  ++g_checks;
  if (!actual || !expected || strcmp(actual, expected) != 0)
  {
    ++g_failures;
    printf("FAIL line %d: %s: expected [%s], got [%s]\n", line, expression,
           expected ? expected : "(null)", actual ? actual : "(null)");
  }
}

static void checkContains(const char *haystack, const char *needle, int line, const char *expression)
{
  ++g_checks;
  if (!haystack || !needle || strstr(haystack, needle) == 0)
  {
    ++g_failures;
    printf("FAIL line %d: %s: expected to contain [%s]\n", line, expression, needle ? needle : "(null)");
  }
}

static void checkNotContains(const char *haystack, const char *needle, int line, const char *expression)
{
  ++g_checks;
  if (haystack && needle && strstr(haystack, needle) != 0)
  {
    ++g_failures;
    printf("FAIL line %d: %s: expected not to contain [%s]\n", line, expression, needle);
  }
}

#define CHECK(expr) check((expr), #expr, __LINE__)
#define CHECK_TEXT(actual, expected) checkText((actual), (expected), __LINE__, #actual)
#define CHECK_CONTAINS(haystack, needle) checkContains((haystack), (needle), __LINE__, #haystack)
#define CHECK_NOT_CONTAINS(haystack, needle) checkNotContains((haystack), (needle), __LINE__, #haystack)


static bool approxEqual(float a, float b, float epsilon = 1e-5f)
{
  return fabsf(a - b) <= epsilon;
}

// ---------------------------------------------------------------------------
// Lexer tests
// ---------------------------------------------------------------------------

static blitz_token lexNext(blitz_lexer *lexer)
{
  blitz_token token;
  blitz_lex_next(lexer, &token);
  return token;
}

static void lexInit(blitz_lexer *lexer, const char *source)
{
  blitz_lex_init(lexer, source, strlen(source));
}

static void testLexerModernSyntax()
{
  blitz_lexer lexer;
  blitz_token token;

  lexInit(&lexer, "x = 1 ' trailing comment\n/* block\ncomment */ y = 2; z = 3");
  token = lexNext(&lexer);
  CHECK(token.type == BLITZ_TOKEN_IDENT && blitz_token_equals(&token, "x"));
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_EQUAL);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_INT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_NEWLINE);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_IDENT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_EQUAL);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_INT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_SEMICOLON);
  token = lexNext(&lexer);
  CHECK(token.type == BLITZ_TOKEN_IDENT && blitz_token_equals(&token, "z"));
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_EQUAL);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_INT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_EOF);

  lexInit(&lexer, "e:Entity f$ g# h% . ;");
  token = lexNext(&lexer); CHECK(blitz_token_equals(&token, "e"));
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_COLON);
  token = lexNext(&lexer); CHECK(token.type == BLITZ_TOKEN_IDENT && blitz_token_equals(&token, "Entity"));
  token = lexNext(&lexer); CHECK(blitz_token_equals(&token, "f"));
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_DOLLAR);
  token = lexNext(&lexer); CHECK(blitz_token_equals(&token, "g"));
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_HASH);
  token = lexNext(&lexer); CHECK(blitz_token_equals(&token, "h"));
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_PERCENT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_DOT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_SEMICOLON);

  lexInit(&lexer, "EndIf ElseIf EndFunction EndType EndSelect End");
  CHECK(lexNext(&lexer).keyword == BLITZ_KW_ENDIF);
  CHECK(lexNext(&lexer).keyword == BLITZ_KW_ELSEIF);
  CHECK(lexNext(&lexer).keyword == BLITZ_KW_ENDFUNCTION);
  CHECK(lexNext(&lexer).keyword == BLITZ_KW_ENDTYPE);
  CHECK(lexNext(&lexer).keyword == BLITZ_KW_ENDSELECT);
  CHECK(lexNext(&lexer).keyword == BLITZ_KW_END);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_EOF);

  lexInit(&lexer, "x = 1 : y = 2");
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_IDENT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_EQUAL);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_INT);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_COLON);

  lexInit(&lexer, "\"don't stop\" ' comment");
  token = lexNext(&lexer);
  CHECK(token.type == BLITZ_TOKEN_STRING && token.length == 10);
  CHECK(lexNext(&lexer).type == BLITZ_TOKEN_NEWLINE ||
        lexNext(&lexer).type == BLITZ_TOKEN_EOF);
}

static void testLexerRejections()
{
  static const char *spaced[] = {
      "End If", "Else If", "End Function", "End Type", "End Select"};
  for (int i = 0; i < 5; ++i)
  {
    blitz_lexer lexer;
    blitz_token token;
    lexInit(&lexer, spaced[i]);
    token = lexNext(&lexer);
    CHECK(token.type == BLITZ_TOKEN_ERROR);
    CHECK(strstr(token.text, "spaced") != 0);
  }

  {
    blitz_lexer lexer;
    blitz_token token;
    lexInit(&lexer, "obj\\field");
    token = lexNext(&lexer);
    CHECK(token.type == BLITZ_TOKEN_IDENT);
    token = lexNext(&lexer);
    CHECK(token.type == BLITZ_TOKEN_ERROR);
    CHECK(strstr(token.text, "backslash") != 0);
  }

  {
    blitz_lexer lexer;
    blitz_token token;
    lexInit(&lexer, "/* unterminated");
    token = lexNext(&lexer);
    CHECK(token.type == BLITZ_TOKEN_ERROR);
    CHECK(strstr(token.text, "unterminated") != 0);
  }
}

// ---------------------------------------------------------------------------
// Parser tests
// ---------------------------------------------------------------------------

static blitz_parser *parseOk(const char *source, int line)
{
  blitz_parser *parser = blitz_parser_create();
  if (!parser || !blitz_parse_source(parser, "<test>", source, strlen(source)))
  {
    ++g_failures;
    ++g_checks;
    printf("FAIL line %d: parse failed: %s\n", line,
           parser ? blitz_parser_error(parser) : "out of memory");
    if (parser) blitz_parser_destroy(parser);
    return 0;
  }
  ++g_checks;
  return parser;
}

static void expectParseError(const char *source, const char *needle, int line)
{
  blitz_parser *parser = blitz_parser_create();
  ++g_checks;
  if (!parser)
  {
    ++g_failures;
    return;
  }
  if (blitz_parse_source(parser, "<test>", source, strlen(source)))
  {
    ++g_failures;
    printf("FAIL line %d: expected parse error containing [%s]\n", line, needle);
  }
  else if (strstr(blitz_parser_error(parser), needle) == 0)
  {
    ++g_failures;
    printf("FAIL line %d: parse error [%s] does not contain [%s]\n", line,
           blitz_parser_error(parser), needle);
  }
  blitz_parser_destroy(parser);
}

static void testParserModernSyntax()
{
  static const char source[] =
      "' line comment\n"
      "/* block\n"
      "   comment */\n"
      "Type Ship\n"
      "    Field x#\n"
      "    Field name$\n"
      "EndType\n"
      "Function MakeShip:Ship(x#)\n"
      "    Local s:Ship = New Ship\n"
      "    s.x = x#; s.name = \"ship\"\n"
      "    Return s\n"
      "EndFunction\n"
      "Local ship:Ship = MakeShip(1.5)\n"
      "If ship.x > 0.0 Then\n"
      "    Local h = Handle(ship)\n"
      "    Local copy:Ship = Object:Ship(h)\n"
      "    Delete copy\n"
      "ElseIf ship.x < 0.0 Then\n"
      "Else\n"
      "EndIf\n"
      "Select ship.name\n"
      "    Case \"ship\"\n"
      "        SetScreenTitle ship.name\n"
      "    Default\n"
      "EndSelect\n"
      "End 0\n";
  blitz_parser *parser = parseOk(source, __LINE__);
  if (!parser)
    return;
  blitz_program *program = blitz_parser_program(parser);
  int items = 0;
  for (blitz_item *item = program->items; item; item = item->next)
    ++items;
  CHECK(items >= 6);
  blitz_item *endItem = program->items;
  while (endItem && endItem->next)
    endItem = endItem->next;
  CHECK(endItem && endItem->kind == BLITZ_ITEM_STMT);
  CHECK(endItem->stmt->kind == BLITZ_STMT_EXPR && endItem->stmt->a->kind == BLITZ_EXPR_CALL);
  CHECK(strcmp(endItem->stmt->a->name, "End") == 0);
  CHECK(endItem->stmt->a->a != 0 && endItem->stmt->a->a->kind == BLITZ_EXPR_INT);

  parser = parseOk("End\n", __LINE__);
  if (parser)
  {
    blitz_program *p = blitz_parser_program(parser);
    CHECK(p->items && p->items->stmt && p->items->stmt->a &&
          p->items->stmt->a->kind == BLITZ_EXPR_CALL &&
          strcmp(p->items->stmt->a->name, "End") == 0 &&
          p->items->stmt->a->a == 0);
  }
  blitz_parser_destroy(parser);

  expectParseError("End If\n", "spaced", __LINE__);
  expectParseError("Else If 1 Then\n", "spaced", __LINE__);
  expectParseError("Function F()\nEnd Function\n", "spaced", __LINE__);
  expectParseError("Type T\nEnd Type\n", "spaced", __LINE__);
  expectParseError("Select 1\nCase 1\nEnd Select\n", "spaced", __LINE__);
  expectParseError("obj\\field = 1\n", "backslash", __LINE__);
  expectParseError("x = 1 : y = 2\n", "expected", __LINE__);
  expectParseError("If 1\nx = 1\n", "EndIf", __LINE__);
  expectParseError("While 1\nx = 1\n", "Wend", __LINE__);
  expectParseError("For i = 1 To 2\nx = 1\n", "Next", __LINE__);
}

// ---------------------------------------------------------------------------
// Semantic tests
// ---------------------------------------------------------------------------

static blitz_sem *semOk(const char *source, int line, blitz_parser **outParser = 0)
{
  blitz_parser *parser = parseOk(source, line);
  if (!parser)
    return 0;
  blitz_sem *sem = blitz_sem_create();
  ++g_checks;
  if (!sem || !blitz_sem_check(sem, blitz_parser_program(parser)))
  {
    ++g_failures;
    printf("FAIL line %d: semantic check failed: %s\n", line,
           sem ? blitz_sem_error(sem) : "out of memory");
    if (sem) blitz_sem_destroy(sem);
    blitz_parser_destroy(parser);
    return 0;
  }
  if (outParser)
    *outParser = parser;
  else
    blitz_parser_destroy(parser);
  return sem;
}

static void expectSemError(const char *source, const char *needle, int line)
{
  blitz_parser *parser = blitz_parser_create();
  ++g_checks;
  if (!parser)
  {
    ++g_failures;
    return;
  }
  if (!blitz_parse_source(parser, "<test>", source, strlen(source)))
  {
    ++g_failures;
    printf("FAIL line %d: parse failed before semantic test: %s\n", line,
           blitz_parser_error(parser));
    blitz_parser_destroy(parser);
    return;
  }
  blitz_sem *sem = blitz_sem_create();
  if (!sem || blitz_sem_check(sem, blitz_parser_program(parser)))
  {
    ++g_failures;
    printf("FAIL line %d: expected semantic error containing [%s], got success\n",
           line, needle);
  }
  else if (strstr(blitz_sem_error(sem), needle) == 0)
  {
    ++g_failures;
    printf("FAIL line %d: semantic error [%s] does not contain [%s]\n", line,
           blitz_sem_error(sem), needle);
  }
  if (sem) blitz_sem_destroy(sem);
  blitz_parser_destroy(parser);
}

static void testStrictMode()
{
  blitz_parser *parser = 0;
  blitz_sem *sem = semOk(
      "x = 1\n"
      "y = 1 + 2\n"
      "Local z\n"
      "w = z\n"
      "Global shared\n"
      "shared = 4\n"
      "Function ReadShared()\n"
      "    Return shared\n"
      "EndFunction\n"
      "q = ReadShared()\n",
      __LINE__, &parser);
  CHECK(sem != 0);
  if (sem)
  {
    /* Inspect a couple of folded values and inferred types. */
    blitz_item *item = blitz_parser_program(parser)->items;
    blitz_item *second = item && item->next ? item->next : 0;
    CHECK(second && second->stmt && second->stmt->kind == BLITZ_STMT_ASSIGN);
    if (second && second->stmt)
    {
      CHECK(second->stmt->b->sem_const);
      CHECK(second->stmt->b->sem_int == 3);
    }
    blitz_sem_destroy(sem);
  }
  if (parser)
    blitz_parser_destroy(parser);

  expectSemError("y = x + 1\n", "not declared", __LINE__);
  expectSemError("x = x + 1\n", "not declared", __LINE__);
  expectSemError("Function F()\n    y = x + 1\nEndFunction\n", "not declared", __LINE__);
  expectSemError("x = 1\nFunction F()\n    Return x\nEndFunction\n", "not declared", __LINE__);
  expectSemError("x = 1\nx# = 2.0\n", "variable type mismatch", __LINE__);
  expectSemError("Local x\nLocal x\n", "duplicate variable", __LINE__);
  expectSemError("x = 1\nLocal x#\n", "duplicate variable", __LINE__);

  sem = semOk("x# = 1.0\nx = 2.0\n", __LINE__);
  if (sem) blitz_sem_destroy(sem);

  sem = semOk(
      "Local cam = CreateCamera()\n"
      "Local model = CreateCubeModel()\n"
      "Local sprite = CreateSprite(Null, 0)\n"
      "SetEntityPosition(cam, 0, 0, 0)\n"
      "SetEntityPosition(model, 0, 0, 0)\n"
      "SetEntityPosition(sprite, 0, 0, 0)\n"
      "If cam <> Null Then SetEntityVisible(cam, True)\n",
      __LINE__);
  if (sem) blitz_sem_destroy(sem);
  sem = semOk(
      "Local e = CreateCamera()\n"
      "SetCameraClearColor(e, 0)\n"
      "Local empty = Null\n"
      "If empty = Null Then SetEntityVisible(e, False)\n",
      __LINE__);
  if (sem) blitz_sem_destroy(sem);

  expectSemError("Type T\nField x#\nEndType\ns:T = New T\ns.x$ = \"x\"\n",
                 "field type mismatch", __LINE__);
  expectSemError("Type T\nEndType\nLocal t:T = New T\nLocal n = 1\nt = n\n",
                 "assignment type mismatch", __LINE__);
}

static void testOpaqueTypes()
{
  blitz_sem *sem = semOk(
      "Local e = Null\n"
      "Local t = Null\n"
      "Local p = Null\n"
      "Local m = CreateMemblock(4)\n"
      "p = m\n"
      "m = Null\n"
      "e = Null\n"
      "Function MakeCamera()\n"
      "    Return Null\n"
      "EndFunction\n"
      "Local c = MakeCamera()\n",
      __LINE__);
  if (sem) blitz_sem_destroy(sem);

  sem = semOk(
      "Type Entity\n"
      "    Field x\n"
      "EndType\n"
      "Local e:Entity = New Entity\n"
      "e.x = 1\n"
      "Local cam = CreateCamera()\n"
      "SetCameraClearColor(cam, 0)\n",
      __LINE__);
  if (sem) blitz_sem_destroy(sem);

  expectSemError("Local e:Entity = Null\n", "unknown custom type", __LINE__);
  expectSemError("Local p:Ptr = Null\n", "unknown custom type", __LINE__);
  expectSemError("Local m:Memblock = Null\n", "unknown custom type", __LINE__);
  expectSemError("Function F(e:Camera)\nEndFunction\n", "unknown custom type", __LINE__);
}

static void testFloatConstants()
{
  blitz_parser *parser = 0;
  blitz_sem *sem = semOk(
      "Const Half# = 1.0 / 2.0\n"
      "Const Three# = 1.5 * 2.0\n"
      "Const Sum# = 1.25 + 2.5\n"
      "Const Rounded = Int(2.5)\n"
      "Const RoundedUp = Int(3.5)\n"
      "Const RoundedNeg = Int(-2.5)\n"
      "Const Converted# = Float(3)\n"
      "Const PiValue# = Pi\n"
      "x# = 10.0 * 2.5\n",
      __LINE__, &parser);
  CHECK(sem != 0);
  if (sem && parser)
  {
    blitz_item *item = blitz_parser_program(parser)->items;
    CHECK(item && item->var && item->var->init && item->var->init->sem_const);
    if (item && item->var && item->var->init)
      CHECK(approxEqual(item->var->init->sem_float, 0.5f));
    item = item->next;
    CHECK(item && item->var && item->var->init && item->var->init->sem_const);
    if (item && item->var && item->var->init)
      CHECK(approxEqual(item->var->init->sem_float, 3.0f));
    item = item->next;
    if (item && item->var && item->var->init)
      CHECK(approxEqual(item->var->init->sem_float, 3.75f));
    item = item->next;
    CHECK(item && item->var && item->var->init && item->var->init->sem_int == 2);
    item = item->next;
    CHECK(item && item->var && item->var->init && item->var->init->sem_int == 4);
    item = item->next;
    CHECK(item && item->var && item->var->init && item->var->init->sem_int == -2);
    item = item->next;
    if (item && item->var && item->var->init)
      CHECK(approxEqual(item->var->init->sem_float, 3.0f));
    item = item->next;
    if (item && item->var && item->var->init)
      CHECK(approxEqual(item->var->init->sem_float, 3.14159265f, 1e-6f));
    item = item->next;
    CHECK(item && item->stmt && item->stmt->b && item->stmt->b->sem_const);
    if (item && item->stmt && item->stmt->b)
      CHECK(approxEqual(item->stmt->b->sem_float, 25.0f));
    blitz_sem_destroy(sem);
  }
  if (parser)
    blitz_parser_destroy(parser);

  expectSemError("Const F# = 1.0 / 0.0\n", "division by zero", __LINE__);
}

static void testEmitterModern()
{
  static const char source[] =
      "Type Ship\n"
      "    Field x#\n"
      "    Field name$\n"
      "EndType\n"
      "Function Distance#(a#, b#)\n"
      "    Local dx# = a# - b#\n"
      "    Return Abs(dx#) * 2.0\n"
      "EndFunction\n"
      "Local s:Ship = New Ship\n"
      "s.x = Distance#(4.0, 1.5)\n"
      "s.name = \"ship\" + \"!\"\n"
      "Local e = Null\n"
      "SetScreenTitle s.name\n"
      "SetScreenTitle StrF(s.x)\n"
      "If s.x > 3.0 And s.x <> 0.0 Then\n"
      "    End 5\n"
      "EndIf\n"
      "End\n";
  blitz_parser *parser = parseOk(source, __LINE__);
  if (!parser)
    return;
  blitz_sem *sem = blitz_sem_create();
  CHECK(sem && blitz_sem_check(sem, blitz_parser_program(parser)));
  if (!sem || !blitz_sem_check(sem, blitz_parser_program(parser)))
  {
    if (sem) blitz_sem_destroy(sem);
    blitz_parser_destroy(parser);
    return;
  }
  blitz_lua_emit *emit = blitz_lua_emit_create();
  CHECK(emit && blitz_lua_emit_program(emit, blitz_parser_program(parser), "<test>"));
  if (emit && blitz_lua_emit_output(emit) != 0)
  {
    const char *out = blitz_lua_emit_output(emit);
    CHECK_CONTAINS(out, "__sb_define_type(");
    CHECK_CONTAINS(out, "local bf_distance");
    CHECK_CONTAINS(out, "__sb_fsub(");
    CHECK_CONTAINS(out, "__sb_fmul(");
    CHECK_CONTAINS(out, "__sb_fabs(");
    CHECK_CONTAINS(out, "__sb_fcmp(");
    CHECK_CONTAINS(out, "SetScreenTitle(");
    CHECK_CONTAINS(out, "End((5))");
    CHECK_CONTAINS(out, "End((0))");
    CHECK_CONTAINS(out, "__sb_new(");
    CHECK_NOT_CONTAINS(out, "#include <float>");
    CHECK_NOT_CONTAINS(out, "bb_obj_");
  }
  if (emit) blitz_lua_emit_destroy(emit);
  if (sem) blitz_sem_destroy(sem);
  blitz_parser_destroy(parser);
}

// ---------------------------------------------------------------------------
// API binding metadata tests
// ---------------------------------------------------------------------------

static void testApiBinding()
{
  CHECK(blitz_api_func_count > 500);
  CHECK(blitz_api_const_count > 200);
  const blitz_api_func *f = blitz_api_find("CreateCamera");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_INT);
    CHECK_TEXT(f->ret_type, "");
    CHECK(f->param_count == 0);
  }
  f = blitz_api_find("LockTexture");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_INT);
    CHECK_TEXT(f->ret_type, "");
    CHECK(f->param_count == 1 && f->params[0] == BLITZ_API_INT);
    CHECK_TEXT(f->param_types[0], "");
  }
  f = blitz_api_find("PeekInt");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_INT);
    CHECK(f->param_count == 2);
    CHECK(f->params[0] == BLITZ_API_INT);
    CHECK_TEXT(f->param_types[0], "");
  }
  f = blitz_api_find("PokeFloat");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->param_count == 3);
    CHECK(f->params[0] == BLITZ_API_INT);
    CHECK(f->params[1] == BLITZ_API_INT);
    CHECK(f->params[2] == BLITZ_API_FLOAT);
  }
  f = blitz_api_find("DrawText");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->param_count == 5);
    CHECK(f->params[0] == BLITZ_API_INT);
    CHECK_TEXT(f->param_types[0], "");
    CHECK(f->params[1] == BLITZ_API_STRING);
  }
  f = blitz_api_find("Print");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_VOID);
    CHECK(f->param_count == 1 && f->params[0] == BLITZ_API_STRING);
    CHECK_TEXT(f->param_types[0], "$");
  }
  f = blitz_api_find("SetPrintFont");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_VOID);
    CHECK(f->param_count == 1 && f->params[0] == BLITZ_API_INT);
  }
  f = blitz_api_find("SetPrintColor");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_VOID);
    CHECK(f->param_count == 1 && f->params[0] == BLITZ_API_INT);
  }
  f = blitz_api_find("SetPrintLocation");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_VOID);
    CHECK(f->param_count == 2 && f->params[0] == BLITZ_API_INT &&
          f->params[1] == BLITZ_API_INT);
  }
  f = blitz_api_find("DrawOval");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_VOID);
    CHECK(f->param_count == 5);
    for (int i = 0; i < 5; ++i)
      CHECK(f->params[i] == BLITZ_API_INT);
  }
  f = blitz_api_find("EntityName");
  CHECK(f != 0 && f->ret == BLITZ_API_STRING);
  f = blitz_api_find("End");
  CHECK(f != 0);
  if (f)
  {
    CHECK(f->ret == BLITZ_API_VOID);
    CHECK(f->param_count == 1 && f->params[0] == BLITZ_API_INT);
    CHECK_TEXT(f->defaults[0], "0");
  }
  f = blitz_api_find("SetEntityPosition");
  CHECK(f != 0 && f->param_count == 4 && f->params[0] == BLITZ_API_INT &&
        f->params[1] == BLITZ_API_FLOAT);
  CHECK(blitz_api_opaque_type_count == 0);
  CHECK(!blitz_api_is_opaque_type("Entity"));
  CHECK(!blitz_api_is_opaque_type("Texture"));
  CHECK(!blitz_api_is_opaque_type("Ptr"));
  CHECK(!blitz_api_is_raw_type("Ptr"));
  CHECK(!blitz_api_is_raw_type("Memblock"));
  CHECK(!blitz_api_is_raw_type("Entity"));
  CHECK(blitz_const_find("COLOR_RED") != 0 && blitz_const_find("COLOR_RED")->value == -65536);
  CHECK(blitz_const_find("KEY_A") != 0 && blitz_const_find("KEY_A")->value == 0x41);
  CHECK(blitz_const_find("SCREEN_RESIZABLE") != 0 && blitz_const_find("SCREEN_RESIZABLE")->value == 2);

  /* Standard-library duplicates are not language builtins; they are resolved
     through the generated SteelBasic API instead. */
  CHECK(blitz_lang_find("Len") == 0);
  CHECK(blitz_lang_find("Upper") == 0);
  CHECK(blitz_api_find("Len") != 0);
  CHECK(blitz_api_find("Upper") != 0);
  CHECK(blitz_api_find("Exp") != 0);
}

// ---------------------------------------------------------------------------
// End-to-end compile + Lua runtime language tests
// ---------------------------------------------------------------------------

static char g_log[4096];
static int g_logLength = 0;

static int test_log_native(lua_State *L)
{
  const char *text = lua_tostring(L, 1);
  int length;
  if (!text)
    text = "";
  length = (int)strlen(text);
  if (g_logLength + length + 2 < (int)sizeof(g_log))
  {
    memcpy(g_log + g_logLength, text, (size_t)length);
    g_logLength += length;
    g_log[g_logLength++] = '\n';
    g_log[g_logLength] = '\0';
  }
  return 0;
}

static int test_strf_native(lua_State *L)
{
  char text[64];
  float value = (float)lua_tonumber(L, 1);
  sprintf(text, "%f", (double)value);
  lua_pushstring(L, text);
  return 1;
}

static int test_val_native(lua_State *L)
{
  const char *text = lua_tostring(L, 1);
  long value = strtol(text ? text : "", 0, 10);
  lua_pushnumber(L, (lua_Number)(int)value);
  return 1;
}

static int test_valf_native(lua_State *L)
{
  const char *text = lua_tostring(L, 1);
  float value = (float)strtod(text ? text : "", 0);
  lua_pushnumber(L, (lua_Number)value);
  return 1;
}

static int test_len_native(lua_State *L)
{
  const char *text = lua_tostring(L, 1);
  lua_pushnumber(L, (lua_Number)(int)strlen(text ? text : ""));
  return 1;
}

static int test_end_native(lua_State *L)
{
  (void)L;
  return 0;
}

static void registerTestGlobals(lua_State *L)
{
  lua_pushcfunction(L, test_log_native);
  lua_setglobal(L, "SetScreenTitle");
  lua_pushcfunction(L, test_strf_native);
  lua_setglobal(L, "StrF");
  lua_pushcfunction(L, test_val_native);
  lua_setglobal(L, "Val");
  lua_pushcfunction(L, test_valf_native);
  lua_setglobal(L, "ValF");
  lua_pushcfunction(L, test_len_native);
  lua_setglobal(L, "Len");
  lua_pushcfunction(L, test_end_native);
  lua_setglobal(L, "End");
}

static bool runScript(const char *source, char *errorBuffer, int errorCapacity)
{
  unsigned char *bytes = 0;
  size_t size = 0;
  sb_compile_error compileError;
  lua_State *L;
  int status;
  bool ok;

  g_log[0] = '\0';
  g_logLength = 0;
  if (errorBuffer && errorCapacity > 0)
    errorBuffer[0] = '\0';
  if (!sb_compile_source("<runtime>", source, strlen(source), &bytes, &size, &compileError))
  {
    if (errorBuffer && errorCapacity > 0)
      snprintf(errorBuffer, (size_t)errorCapacity, "%s(%d,%d): %s",
               compileError.file, compileError.line, compileError.column, compileError.message);
    return false;
  }
  L = luaL_newstate();
  if (!L)
  {
    sb_compile_free(bytes);
    return false;
  }
  if (!lua_runtime_open(L))
  {
    if (errorBuffer && errorCapacity > 0)
      snprintf(errorBuffer, (size_t)errorCapacity, "runtime initialization failed");
    lua_close(L);
    sb_compile_free(bytes);
    return false;
  }
  registerTestGlobals(L);
  status = luaL_loadbuffer(L, (const char *)bytes, size, "=runtime");
  if (status == 0)
    status = lua_pcall(L, 0, 0, 0);
  ok = status == 0 && !lua_runtime_failed();
  if (!ok && errorBuffer && errorCapacity > 0)
  {
    const char *message = status != 0 ? lua_tostring(L, -1) : lua_runtime_failure();
    snprintf(errorBuffer, (size_t)errorCapacity, "%s", message ? message : "runtime error");
  }
  lua_close(L);
  sb_compile_free(bytes);
  return ok;
}

static void runAndExpect(const char *source, const char *expected, int line)
{
  char error[512];
  bool ok = runScript(source, error, (int)sizeof(error));
  ++g_checks;
  if (!ok)
  {
    ++g_failures;
    printf("FAIL line %d: runtime error: %s\n", line, error);
    return;
  }
  if (strcmp(g_log, expected) != 0)
  {
    ++g_failures;
    printf("FAIL line %d: expected log [%s], got [%s]\n", line, expected, g_log);
  }
}

static void testRuntimeExecution()
{
  runAndExpect(
      "SetScreenTitle StrF(1.5 + 2.25 * 2.0)\n"
      "SetScreenTitle StrF(10.0 / 4.0)\n"
      "SetScreenTitle Str(Int(2.5))\n"
      "SetScreenTitle Str(Int(3.5))\n"
      "SetScreenTitle StrF(-1.25)\n",
      "6.000000\n2.500000\n2\n4\n-1.250000\n", __LINE__);

  runAndExpect(
      "Local s$ = \"a\" + \"b\"\n"
      "SetScreenTitle s$\n"
      "SetScreenTitle Str(3) + \"!\"\n"
      "If s$ = \"ab\" Then\n"
      "    SetScreenTitle \"yes\"\n"
      "Else\n"
      "    SetScreenTitle \"no\"\n"
      "EndIf\n",
      "ab\n3!\nyes\n", __LINE__);

  runAndExpect(
      "Dim a(3)\n"
      "For i = 0 To 3\n"
      "    a(i) = i * 2\n"
      "Next\n"
      "Local sum = 0\n"
      "For i = 0 To 3\n"
      "    sum = sum + a(i)\n"
      "Next\n"
      "SetScreenTitle Str(sum)\n"
      "Local k = 0\n"
      "Repeat\n"
      "    k = k + 1\n"
      "Until k = 3\n"
      "SetScreenTitle Str(k)\n",
      "12\n3\n", __LINE__);

  runAndExpect(
      "Data 1, 2.5, \"hi\"\n"
      "Read a, b#, c$\n"
      "SetScreenTitle Str(a) + \" \" + StrF(b#) + \" \" + c$\n",
      "1 2.500000 hi\n", __LINE__);

  runAndExpect(
      "Type Ship\n"
      "    Field x#\n"
      "    Field name$\n"
      "EndType\n"
      "Local s:Ship = New Ship\n"
      "s.x = 1.5\n"
      "s.name = \"alpha\"\n"
      "SetScreenTitle s.name\n"
      "SetScreenTitle StrF(s.x)\n"
      "Local h = Handle(s)\n"
      "Local copy:Ship = Object:Ship(h)\n"
      "SetScreenTitle copy.name\n"
      "Delete copy\n"
      "Delete Each Ship\n",
      "alpha\n1.500000\nalpha\n", __LINE__);

  runAndExpect(
      "Function Square#(x#)\n"
      "    Return x# * x#\n"
      "EndFunction\n"
      "SetScreenTitle StrF(Square#(3.0))\n"
      "Select 2\n"
      "    Case 1\n"
      "        SetScreenTitle \"one\"\n"
      "    Case 2\n"
      "        SetScreenTitle \"two\"\n"
      "    Default\n"
      "        SetScreenTitle \"other\"\n"
      "EndSelect\n",
      "9.000000\ntwo\n", __LINE__);

  runAndExpect(
      "SetScreenTitle \"n=\" + Str(3)\n"
      "SetScreenTitle \"f=\" + StrF(1.5)\n"
      "If 1 And Not 0 Then\n"
      "    SetScreenTitle \"not\"\n"
      "EndIf\n"
      "If Not 0 And Not 1 Then\n"
      "    SetScreenTitle \"bad\"\n"
      "Else\n"
      "    SetScreenTitle \"escaped\"\n"
      "EndIf\n"
      "If Not 0 = 1 Then\n"
      "    SetScreenTitle \"precedence\"\n"
      "EndIf\n",
      "n=3\nf=1.500000\nnot\nescaped\nprecedence\n", __LINE__);
}

static void testRuntimeFloatSemantics()
{
  /* Constant folding and runtime IEEE arithmetic must agree. */
  char error[512];
  bool ok = runScript(
      "SetScreenTitle StrF(1.0 / 3.0)\n"
      "SetScreenTitle StrF(0.1 + 0.2)\n"
      "SetScreenTitle StrF(2.0 ^ 10.0)\n",
      error, (int)sizeof(error));
  CHECK(ok);
  if (ok)
  {
    CHECK(strstr(g_log, "0.333333") != 0);
    CHECK(strstr(g_log, "1024.000000") != 0);
  }

  runAndExpect(
      "SetScreenTitle Str(42)\n"
      "SetScreenTitle StrF(1.5)\n"
      "SetScreenTitle Str(Val(\"123\"))\n"
      "SetScreenTitle StrF(ValF(\"2.5\"))\n",
      "42\n1.500000\n123\n2.500000\n", __LINE__);
}

static bool bytesContainText(const unsigned char *data, size_t size, const char *text)
{
  const size_t textLength = strlen(text);
  if (textLength == 0 || size < textLength)
    return false;
  for (size_t i = 0; i + textLength <= size; ++i)
  {
    if (memcmp(data + i, text, textLength) == 0)
      return true;
  }
  return false;
}

static void testBytecodeChunkName()
{
  unsigned char *bytes = 0;
  size_t size = 0;
  sb_compile_error error;
  const char *path = "C:/Users/developer/secret-project/scripts/main.sb";
  const char *source = "End 3\n";

  CHECK(sb_compile_source(path, source, strlen(source), &bytes, &size, &error));
  CHECK(bytes != 0 && size > 0);
  CHECK(!bytesContainText(bytes, size, path));
  CHECK(!bytesContainText(bytes, size, "C:/Users/developer"));
  CHECK(!bytesContainText(bytes, size, "secret-project"));
  CHECK(bytesContainText(bytes, size, "@main.sb"));
  sb_compile_free(bytes);
}

static void testStrictConversions()
{
  blitz_sem *sem = semOk(
      "Local f# = 1\n"
      "Local g# = 2.5\n"
      "Function Widen#(value#)\n"
      "    Return 1\n"
      "EndFunction\n"
      "f# = Widen#(3)\n"
      "f# = g# + 1\n"
      "Print \"hello\"\n"
      "SetPrintFont 0\n"
      "SetPrintColor COLOR_WHITE\n"
      "SetPrintLocation 0, 0\n",
      __LINE__);
  if (sem) blitz_sem_destroy(sem);

  expectSemError("Print 1\n", "parameter type mismatch", __LINE__);
  expectSemError("Local s$ = 1\n", "local type mismatch", __LINE__);
  expectSemError("Local s$ = 1.5\n", "local type mismatch", __LINE__);
  expectSemError("Local n = \"1\"\n", "local type mismatch", __LINE__);
  expectSemError("Local n = 1.5\n", "local type mismatch", __LINE__);
  expectSemError("s$ = 1\n", "assignment type mismatch", __LINE__);
  expectSemError("n = 1.5\n", "assignment type mismatch", __LINE__);
  expectSemError("Function F(value)\nEndFunction\nF(1.5)\n",
                 "parameter type mismatch", __LINE__);
  expectSemError("Function F#()\n    Return \"x\"\nEndFunction\n",
                 "return type mismatch", __LINE__);
  expectSemError("Function F()\n    Return 1.0\nEndFunction\n",
                 "return type mismatch", __LINE__);
  expectSemError("Function F(value)\nEndFunction\nF(\"1\")\n",
                 "parameter type mismatch", __LINE__);
  expectSemError("If 1 + \"2\" Then\nEndIf\n", "cannot concatenate these types", __LINE__);
  expectSemError("If \"x\" = 1 Then\nEndIf\n", "cannot compare these types", __LINE__);
  expectSemError("Local x = 1 * \"2\"\n", "arithmetic requires numeric values", __LINE__);
  expectSemError("SetScreenTitle Str(1.5)\n", "use StrF", __LINE__);
  expectSemError("Local x = Int(\"123\")\n", "use Val", __LINE__);
  expectSemError("Local x# = Float(\"1.5\")\n", "use ValF", __LINE__);
  expectSemError("SetScreenTitle StrF(\"1.5\")\n", "parameter type mismatch", __LINE__);
  expectSemError("Local x = Val(123)\n", "parameter type mismatch", __LINE__);
  expectSemError("Dim a(1.5)\n", "array bound must be an integer", __LINE__);
}

static void testRuntimeIsolation()
{
  static const char *const hidden[] = {
      "print", "pairs", "ipairs", "next", "require", "dofile", "loadfile",
      "loadstring", "load", "pcall", "xpcall", "setmetatable", "getmetatable",
      "collectgarbage", "string", "table", "math", "io", "os", "debug", "jit",
      "bit", 0};
  lua_State *L = luaL_newstate();
  int i;
  CHECK(L != 0);
  if (!L)
    return;
  CHECK(lua_runtime_open(L));
  for (i = 0; hidden[i] != 0; i++) {
    lua_getglobal(L, hidden[i]);
    CHECK(lua_isnil(L, -1));
    lua_pop(L, 1);
  }
  lua_getglobal(L, "__sb_iadd");
  CHECK(lua_isfunction(L, -1));
  lua_pop(L, 1);
  lua_close(L);
}

static void testRuntimeLanguageParity()
{
  runAndExpect(
      "Local m = -7\n"
      "Local n = 2\n"
      "Local p = 7\n"
      "Local q = -2\n"
      "SetScreenTitle Str(2000000000 + 2000000000)\n"
      "SetScreenTitle Str(m / n)\n"
      "SetScreenTitle Str(m Mod n)\n"
      "SetScreenTitle Str(p / q)\n"
      "SetScreenTitle Str(p Mod q)\n"
      "SetScreenTitle Str(1 Shl 31)\n"
      "SetScreenTitle Str(-1 Shr 1)\n"
      "SetScreenTitle Str(-8 Sar 1)\n"
      "SetScreenTitle Str(5 Xor 3)\n"
      "SetScreenTitle Str(Abs(-5))\n"
      "SetScreenTitle Str(Sgn(-5))\n",
      "-294967296\n-4\n1\n-4\n-1\n-2147483648\n2147483647\n-4\n6\n5\n-1\n",
      __LINE__);

  runAndExpect(
      "Local a# = 1.0 / 3.0\n"
      "SetScreenTitle StrF(a#)\n"
      "SetScreenTitle Str(Int(2.5))\n"
      "SetScreenTitle Str(Int(3.5))\n"
      "SetScreenTitle Str(Int(-2.5))\n"
      "SetScreenTitle StrF(2.0 ^ 10.0)\n"
      "SetScreenTitle StrF(7.5 Mod 2.0)\n"
      "SetScreenTitle StrF(Abs(-1.5))\n"
      "SetScreenTitle StrF(Sgn(-1.5))\n",
      "0.333333\n2\n4\n-2\n1024.000000\n1.500000\n1.500000\n-1.000000\n",
      __LINE__);

  runAndExpect(
      "Local a$ = \"abc\"\n"
      "Local b$ = \"abd\"\n"
      "If a$ < b$ Then\n"
      "    SetScreenTitle \"lt\"\n"
      "EndIf\n"
      "If a$ <> b$ Then\n"
      "    SetScreenTitle \"ne\"\n"
      "EndIf\n"
      "If \"\" Then\n"
      "    SetScreenTitle \"bad\"\n"
      "Else\n"
      "    SetScreenTitle \"empty\"\n"
      "EndIf\n"
      "If ((1 Or 4) = 5) And (Not 0) Then\n"
      "    SetScreenTitle \"bits\"\n"
      "EndIf\n"
      "If ((1 = 1) = 1) And (((1 = 1) = 0) = 0) Then\n"
      "    SetScreenTitle \"cmp\"\n"
      "EndIf\n"
      "If ((Not 1) = 0) And ((Not 0) = 1) Then\n"
      "    SetScreenTitle \"notcmp\"\n"
      "EndIf\n",
      "lt\nne\nempty\nbits\ncmp\nnotcmp\n", __LINE__);

  runAndExpect(
      "Global g = 5\n"
      "Function Fact(n)\n"
      "    If n <= 1 Then\n"
      "        Return 1\n"
      "    EndIf\n"
      "    Return n * Fact(n - 1)\n"
      "EndFunction\n"
      "Function Add(a, b = 10)\n"
      "    Return a + b\n"
      "EndFunction\n"
      "Function NoRet()\n"
      "    Local x = 3\n"
      "EndFunction\n"
      "SetScreenTitle Str(Fact(5))\n"
      "SetScreenTitle Str(Add(2))\n"
      "SetScreenTitle Str(Add(2, 3))\n"
      "SetScreenTitle Str(NoRet())\n"
      "SetScreenTitle Str(g)\n",
      "120\n12\n5\n0\n5\n", __LINE__);

  runAndExpect(
      "Dim a(2, 1)\n"
      "a(1, 0) = 5\n"
      "SetScreenTitle Str(a(1, 0) + a(2, 1))\n"
      "Dim s$(2)\n"
      "s$(1) = \"hi\"\n"
      "SetScreenTitle s$(1) + \"-\" + s$(2)\n"
      "Dim f#(2)\n"
      "f#(1) = 1.5\n"
      "SetScreenTitle StrF(f#(1) + f#(2))\n"
      "Local v[4]\n"
      "v[1] = 7\n"
      "SetScreenTitle Str(v[1] + v[2])\n"
      "Global gv[2]\n"
      "gv[1] = 9\n"
      "SetScreenTitle Str(gv[1] + gv[0])\n",
      "5\nhi-\n1.500000\n7\n9\n", __LINE__);

  runAndExpect(
      "Type Node\n"
      "    Field value\n"
      "    Field name$\n"
      "    Field pos#[3]\n"
      "EndType\n"
      "Local a:Node = New Node\n"
      "Local b:Node = New Node\n"
      "Local c:Node = New Node\n"
      "a.value = 1\n"
      "b.value = 2\n"
      "c.value = 3\n"
      "a.pos[1] = 4.5\n"
      "Insert c Before a\n"
      "Local f:Node = First Node\n"
      "Local l:Node = Last Node\n"
      "SetScreenTitle Str(f.value) + \",\" + Str(l.value)\n"
      "Local total = 0\n"
      "For n:Node = Each Node\n"
      "    total = total + n.value\n"
      "Next\n"
      "SetScreenTitle Str(total)\n"
      "SetScreenTitle Str(f.value) + \",\" + StrF(a.pos[1])\n"
      "Local h = Handle(a)\n"
      "Delete a\n"
      "Local d:Node = Object:Node(h)\n"
      "SetScreenTitle Str(d.value)\n"
      "Delete Each Node\n"
      "Local empty:Node = First Node\n"
      "If empty = Null Then\n"
      "    SetScreenTitle \"gone\"\n"
      "EndIf\n",
      "3,2\n6\n3,4.500000\n1\ngone\n", __LINE__);

  runAndExpect(
      "Type Box\n"
      "    Field x\n"
      "    Field f#\n"
      "    Field s$\n"
      "EndType\n"
      "Local t:Box = Null\n"
      "SetScreenTitle Str(t.x) + \"|\" + StrF(t.f#) + \"|\" + t.s$ + \"|\"\n"
      "t.x = 2\n"
      "SetScreenTitle Str(t.x)\n",
      "0|0.000000||\n0\n", __LINE__);

  runAndExpect(
      "Data 10, \"20\", 3.5, \"hello\"\n"
      "Read a, b$, c#, d$\n"
      "SetScreenTitle Str(a) + \"|\" + b$ + \"|\" + StrF(c#) + \"|\" + d$\n"
      "Restore\n"
      "Read x\n"
      "SetScreenTitle Str(x)\n"
      "Select \"b\"\n"
      "    Case \"a\"\n"
      "        SetScreenTitle \"A\"\n"
      "    Case \"b\", \"c\"\n"
      "        SetScreenTitle \"BC\"\n"
      "    Default\n"
      "        SetScreenTitle \"D\"\n"
      "EndSelect\n"
      "Local i = 0\n"
      "While True\n"
      "    i = i + 1\n"
      "    If i = 3 Then Exit\n"
      "Wend\n"
      "SetScreenTitle Str(i)\n"
      "Repeat\n"
      "    i = i + 1\n"
      "    If i = 5 Then Exit\n"
      "Forever\n"
      "SetScreenTitle Str(i)\n"
      "For j = 3 To 1 Step -1\n"
      "    SetScreenTitle Str(j)\n"
      "Next\n",
      "10|20|3.500000|hello\n10\nBC\n3\n5\n3\n2\n1\n", __LINE__);

  runAndExpect(
      "Local x = 0\n"
      "x = 1\n"
      "Goto Skip\n"
      "x = 2\n"
      ".Skip\n"
      "SetScreenTitle Str(x)\n"
      "Local count = 0\n"
      "Gosub AddTwo\n"
      "Gosub AddTwo\n"
      "SetScreenTitle Str(count)\n"
      "Goto Done\n"
      ".AddTwo\n"
      "count = count + 2\n"
      "Return\n"
      ".Done\n",
      "1\n4\n", __LINE__);

  runAndExpect(
      "Type Item\n"
      "    Field v\n"
      "EndType\n"
      "Function FindFirst()\n"
      "    For i = 1 To 5\n"
      "        If i = 3 Then Goto Found\n"
      "    Next\n"
      "    Return -1\n"
      ".Found\n"
      "    Return i\n"
      "EndFunction\n"
      "Function CountDown()\n"
      "    Local n = 0\n"
      ".Top\n"
      "    n = n + 1\n"
      "    If n < 4 Then Goto Top\n"
      "    Return n\n"
      "EndFunction\n"
      "Function FlowMix()\n"
      "    Local sum = 0\n"
      "    For i = 1 To 3\n"
      "        sum = sum + i\n"
      "    Next\n"
      "    Local k = 0\n"
      "    While k < 2\n"
      "        k = k + 1\n"
      "        sum = sum + k\n"
      "    Wend\n"
      "    Repeat\n"
      "        k = k - 1\n"
      "        sum = sum + 10\n"
      "    Until k = 0\n"
      "    Select \"b\"\n"
      "        Case \"a\"\n"
      "            sum = sum + 100\n"
      "        Case \"b\"\n"
      "            sum = sum + 7\n"
      "        Default\n"
      "            sum = sum + 200\n"
      "    EndSelect\n"
      "    Goto Done\n"
      "    sum = sum + 1000\n"
      ".Done\n"
      "    Return sum\n"
      "EndFunction\n"
      "Function CountItems()\n"
      "    Local total = 0\n"
      "    For item:Item = Each Item\n"
      "        total = total + item.v\n"
      "    Next\n"
      "    Goto Done\n"
      ".Done\n"
      "    Return total\n"
      "EndFunction\n"
      "Local a:Item = New Item\n"
      "Local b:Item = New Item\n"
      "a.v = 1\n"
      "b.v = 5\n"
      "SetScreenTitle Str(FindFirst())\n"
      "SetScreenTitle Str(CountDown())\n"
      "SetScreenTitle Str(FlowMix())\n"
      "SetScreenTitle Str(CountItems())\n"
      "Local g = 0\n"
      "If 1 Then\n"
      "    Gosub Increment\n"
      "EndIf\n"
      "For i = 1 To 10\n"
      "    If i = 4 Then Exit\n"
      "    g = g + i\n"
      "Next\n"
      "SetScreenTitle Str(g)\n"
      "Goto Finish\n"
      ".Increment\n"
      "g = g + 500\n"
      "Return\n"
      ".Finish\n",
      "3\n4\n36\n6\n506\n", __LINE__);

  {
    char error[512];
    bool ok = runScript("Dim a(1)\nLocal x = a(5)\n", error, (int)sizeof(error));
    CHECK(!ok);
    CHECK_CONTAINS(error, "language");
  }
}

static int checkFiles(int argc, char **argv)
{
  int failed = 0;
  for (int i = 2; i < argc; ++i)
  {
    unsigned char *data = 0;
    size_t size = 0;
    sb_compile_error error;
    if (!sb_compile_file(argv[i], &data, &size, &error))
    {
      printf("%s(%d,%d): %s\n", error.file, error.line, error.column, error.message);
      failed = 1;
    }
    else
    {
      printf("OK %s (%u bytes)\n", argv[i], (unsigned)size);
      sb_compile_free(data);
    }
  }
  return failed;
}

int main(int argc, char **argv)
{
  if (argc > 1 && strcmp(argv[1], "--check") == 0)
    return checkFiles(argc, argv);
  testLexerModernSyntax();
  testLexerRejections();
  testParserModernSyntax();
  testStrictMode();
  testOpaqueTypes();
  testFloatConstants();
  testEmitterModern();
  testApiBinding();
  testRuntimeExecution();
  testRuntimeFloatSemantics();
  testRuntimeIsolation();
  testRuntimeLanguageParity();
  testBytecodeChunkName();
  testStrictConversions();

  if (g_failures > 0)
  {
    printf("%d of %d checks failed\n", g_failures, g_checks);
    return 1;
  }
  printf("All %d checks passed\n", g_checks);
  return 0;
}
