/*
 * script_data.c - SteelBasic Data/Read/Restore storage.
 */

#include "script_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "script_float.h"
#include "script_object.h"
#include "script_string.h"

typedef struct {
    int kind;
    i32_t value;
} data_item;

static data_item g_data[SCRIPT_DATA_MAX];
static int g_data_count;
static int g_cursor;
static int g_failed;

static int parse_int(const char *text)
{
    u32_t value = 0;
    int negative = 0;
    int i = 0;

    while (text[i] == ' ' || text[i] == '\t') {
        i++;
    }
    if (text[i] == '-' || text[i] == '+') {
        negative = text[i] == '-';
        i++;
    }
    while (text[i] >= '0' && text[i] <= '9') {
        value = value * 10u + (u32_t)(text[i] - '0');
        i++;
    }
    return negative ? -(int)value : (int)value;
}

static int parse_float_bits(const char *text)
{
    return (int)script_float_bits((float)strtod(text, 0));
}

static data_item *next_item(void)
{
    if (g_cursor < 0 || g_cursor >= g_data_count) {
        g_failed = 1;
        return 0;
    }
    return &g_data[g_cursor++];
}

void script_data_init(void)
{
    int i;

    for (i = 0; i < g_data_count; i++) {
        if (g_data[i].kind == SCRIPT_VALUE_STRING) {
            script_string_release((int)g_data[i].value);
        }
    }
    memset(g_data, 0, sizeof(g_data));
    g_data_count = 0;
    g_cursor = 0;
    g_failed = 0;
}

void script_data_add_int(i32_t value)
{
    if (g_data_count >= SCRIPT_DATA_MAX) {
        g_failed = 1;
        return;
    }
    g_data[g_data_count].kind = SCRIPT_VALUE_INT;
    g_data[g_data_count].value = (i32_t)value;
    g_data_count++;
}

void script_data_add_float(int bits)
{
    if (g_data_count >= SCRIPT_DATA_MAX) {
        g_failed = 1;
        return;
    }
    g_data[g_data_count].kind = SCRIPT_VALUE_FLOAT;
    g_data[g_data_count].value = (i32_t)bits;
    g_data_count++;
}

void script_data_add_string(int handle)
{
    if (g_data_count >= SCRIPT_DATA_MAX) {
        g_failed = 1;
        script_string_release(handle);
        return;
    }
    g_data[g_data_count].kind = SCRIPT_VALUE_STRING;
    g_data[g_data_count].value = (i32_t)handle;
    g_data_count++;
}

int script_data_read_int(void)
{
    data_item *item = next_item();

    if (item == 0) {
        return 0;
    }
    if (item->kind == SCRIPT_VALUE_FLOAT) {
        return script_float_to_int(
            script_float_from_bits((unsigned int)item->value));
    }
    if (item->kind == SCRIPT_VALUE_STRING) {
        return parse_int(script_string_ptr((int)item->value));
    }
    return (int)item->value;
}

int script_data_read_float(void)
{
    data_item *item = next_item();

    if (item == 0) {
        return 0;
    }
    if (item->kind == SCRIPT_VALUE_INT) {
        return (int)script_float_bits((float)item->value);
    }
    if (item->kind == SCRIPT_VALUE_STRING) {
        return parse_float_bits(script_string_ptr((int)item->value));
    }
    return (int)item->value;
}

int script_data_read_string(void)
{
    data_item *item = next_item();

    if (item == 0) {
        return 0;
    }
    if (item->kind == SCRIPT_VALUE_STRING) {
        return script_string_load((int)item->value);
    }
    {
        char text[64];

        if (item->kind == SCRIPT_VALUE_FLOAT) {
            script_format_float(
                text, (int)sizeof(text),
                script_float_from_bits((unsigned int)item->value));
        } else {
            sprintf(text, "%d", (int)item->value);
        }
        return script_string_new(text);
    }
}

void script_data_restore(int index)
{
    if (index < 0) {
        index = 0;
    }
    if (index > g_data_count) {
        index = g_data_count;
    }
    g_cursor = index;
}

int script_data_count(void)
{
    return g_data_count;
}

int script_data_failed(void)
{
    return g_failed;
}
