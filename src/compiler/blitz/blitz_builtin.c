/*
 * blitz_builtin.c - SteelBasic language keywords and operators.
 *
 * String and math functions come from the generated SteelBasic API binding;
 * only language intrinsics that are not engine API commands live here.
 */

#include "blitz/blitz_builtin.h"

#include "blitz/blitz_binding.h"

#define LANG_KEYWORD(name) \
    {name, BLITZ_LANG_KEYWORD, BLITZ_API_VOID, 0, {BLITZ_API_VOID}, {""}}
#define LANG_OPERATOR(name) \
    {name, BLITZ_LANG_OPERATOR, BLITZ_API_VOID, 0, {BLITZ_API_VOID}, {""}}
#define LANG_STATEMENT(name) \
    {name, BLITZ_LANG_STATEMENT, BLITZ_API_VOID, 0, {BLITZ_API_VOID}, {""}}
#define LANG_CAST(name) \
    {name, BLITZ_LANG_CAST, BLITZ_API_VOID, 0, {BLITZ_API_VOID}, {""}}

const blitz_lang_func blitz_lang_funcs[] = {
    LANG_KEYWORD("After"),
    LANG_OPERATOR("And"),
    LANG_KEYWORD("Before"),
    LANG_KEYWORD("Case"),
    LANG_KEYWORD("Const"),
    LANG_STATEMENT("Data"),
    LANG_KEYWORD("Default"),
    LANG_KEYWORD("Delete"),
    LANG_KEYWORD("Dim"),
    LANG_KEYWORD("Each"),
    LANG_KEYWORD("Else"),
    LANG_KEYWORD("ElseIf"),
    LANG_KEYWORD("EndIf"),
    LANG_KEYWORD("Exit"),
    LANG_KEYWORD("False"),
    LANG_KEYWORD("Field"),
    LANG_KEYWORD("First"),
    LANG_KEYWORD("For"),
    LANG_KEYWORD("Forever"),
    LANG_KEYWORD("Function"),
    LANG_KEYWORD("Global"),
    LANG_KEYWORD("Gosub"),
    LANG_KEYWORD("Goto"),
    LANG_KEYWORD("If"),
    LANG_KEYWORD("Include"),
    LANG_KEYWORD("Insert"),
    LANG_KEYWORD("Last"),
    LANG_KEYWORD("Local"),
    LANG_CAST("Float"),
    LANG_CAST("Int"),
    LANG_KEYWORD("New"),
    LANG_KEYWORD("Next"),
    LANG_OPERATOR("Not"),
    LANG_KEYWORD("Null"),
    LANG_OPERATOR("Or"),
    LANG_KEYWORD("Pi"),
    LANG_STATEMENT("Read"),
    LANG_KEYWORD("Repeat"),
    LANG_STATEMENT("Restore"),
    LANG_KEYWORD("Return"),
    LANG_OPERATOR("Sar"),
    LANG_KEYWORD("Select"),
    LANG_OPERATOR("Shl"),
    LANG_OPERATOR("Shr"),
    LANG_KEYWORD("Step"),
    LANG_CAST("Str"),
    LANG_KEYWORD("Then"),
    LANG_KEYWORD("To"),
    LANG_KEYWORD("True"),
    LANG_KEYWORD("Type"),
    LANG_KEYWORD("Until"),
    LANG_KEYWORD("Wend"),
    LANG_KEYWORD("While"),
    LANG_OPERATOR("Xor")
};

const int blitz_lang_func_count =
    (int)(sizeof(blitz_lang_funcs) / sizeof(blitz_lang_funcs[0]));

const blitz_lang_func *blitz_lang_find(const char *name)
{
    int i;

    if (name == 0) {
        return 0;
    }
    for (i = 0; i < blitz_lang_func_count; i++) {
        if (blitz_name_eq(blitz_lang_funcs[i].name, name)) {
            return &blitz_lang_funcs[i];
        }
    }
    return 0;
}

int blitz_lang_has(const char *name)
{
    return blitz_lang_find(name) != 0;
}
