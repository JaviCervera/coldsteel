/*
 * script_string.c - dynamic string pool for SteelBasic string handles.
 */

#include "script_string.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    char *text;
    int refs;
} string_slot;

static string_slot *g_strings;
static int g_slot_count;
static int g_slot_capacity;
static int g_failed;
static int g_active;

void script_string_shutdown(void)
{
    int i;

    for (i = 0; i < g_slot_count; i++) {
        if (g_strings[i].text != 0) {
            free(g_strings[i].text);
            g_strings[i].text = 0;
        }
        g_strings[i].refs = 0;
    }
    free(g_strings);
    g_strings = 0;
    g_slot_count = 0;
    g_slot_capacity = 0;
    g_active = 0;
}

void script_string_init(void)
{
    script_string_shutdown();
    g_failed = 0;
}

static string_slot *live_slot(int handle)
{
    if (handle <= 0 || handle > g_slot_count) {
        return 0;
    }
    return g_strings[handle - 1].refs > 0 ? &g_strings[handle - 1] : 0;
}

int script_string_new(const char *text)
{
    size_t length;
    int i;

    if (text == 0 || text[0] == '\0') {
        return 0;
    }
    length = strlen(text);
    for (i = 0; i < g_slot_count; i++) {
        if (g_strings[i].refs == 0) {
            char *copy = (char *)malloc(length + 1);
            if (copy == 0) {
                g_failed = 1;
                return 0;
            }
            memcpy(copy, text, length + 1);
            g_strings[i].text = copy;
            g_strings[i].refs = 1;
            g_active++;
            return i + 1;
        }
    }
    if (g_slot_count == g_slot_capacity) {
        int capacity = g_slot_capacity == 0 ? 256 : g_slot_capacity * 2;
        string_slot *grown = (string_slot *)realloc(
            g_strings, (size_t)capacity * sizeof(string_slot));
        if (grown == 0) {
            g_failed = 1;
            return 0;
        }
        g_strings = grown;
        g_slot_capacity = capacity;
    }
    {
        char *copy = (char *)malloc(length + 1);
        if (copy == 0) {
            g_failed = 1;
            return 0;
        }
        memcpy(copy, text, length + 1);
        g_strings[g_slot_count].text = copy;
        g_strings[g_slot_count].refs = 1;
        g_slot_count++;
        g_active++;
        return g_slot_count;
    }
}

int script_string_load(int handle)
{
    string_slot *slot = live_slot(handle);

    if (slot == 0) {
        return 0;
    }
    slot->refs++;
    return handle;
}

int script_string_store(int old_handle, int new_handle)
{
    script_string_release(old_handle);
    return new_handle;
}

void script_string_release(int handle)
{
    string_slot *slot = live_slot(handle);

    if (slot == 0) {
        return;
    }
    slot->refs--;
    if (slot->refs == 0) {
        free(slot->text);
        slot->text = 0;
        g_active--;
    }
}

const char *script_string_ptr(int handle)
{
    string_slot *slot = live_slot(handle);

    return slot != 0 && slot->text != 0 ? slot->text : "";
}

int script_string_concat(int left, int right)
{
    const char *a = script_string_ptr(left);
    const char *b = script_string_ptr(right);
    size_t a_length = strlen(a);
    size_t b_length = strlen(b);
    char *buffer = (char *)malloc(a_length + b_length + 1);
    int result = 0;

    if (buffer == 0) {
        g_failed = 1;
    } else {
        memcpy(buffer, a, a_length);
        memcpy(buffer + a_length, b, b_length + 1);
        result = script_string_new(buffer);
        free(buffer);
    }
    script_string_release(left);
    script_string_release(right);
    return result;
}

int script_string_compare(int left, int right)
{
    int result = strcmp(script_string_ptr(left), script_string_ptr(right));

    script_string_release(left);
    script_string_release(right);
    if (result < 0) {
        return -1;
    }
    if (result > 0) {
        return 1;
    }
    return 0;
}

int script_string_len(int handle)
{
    return (int)strlen(script_string_ptr(handle));
}

int script_string_active(void)
{
    return g_active;
}

int script_string_failed(void)
{
    return g_failed;
}
