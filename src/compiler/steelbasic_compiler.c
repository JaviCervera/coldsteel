/*
 * steelbasic_compiler.c - in-process SteelBasic -> Lua -> Lua bytecode compiler.
 *
 * The front end (lexer, parser and semantic pass) produces a fully typed AST.
 * The Lua emitter lowers it to readable Lua 5.1 source, then the embedded Lua
 * compiler produces a precompiled chunk for embedding / data.bin / in-memory execution.
 */

#include "steelbasic_compiler.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

#include "blitz/blitz_lua_emit.h"
#include "blitz/blitz_parse.h"
#include "blitz/blitz_sem.h"
#include "core/str.h"

typedef struct {
    unsigned char *data;
    size_t size;
    size_t capacity;
    int failed;
} lua_output_buffer;

static void copy_text(char *dest, int capacity, const char *text)
{
    if (capacity <= 0)
        return;
    if (text == 0)
        text = "";
    str_copy(dest, capacity, text);
}

static void set_error(sb_compile_error *error, const char *file, int line,
                      int column, const char *message)
{
    if (error == 0)
        return;
    copy_text(error->message, (int)sizeof(error->message), message);
    copy_text(error->file, (int)sizeof(error->file), file);
    error->line = line;
    error->column = column;
}

static void set_chunk_name(char *out, int capacity, const char *filename)
{
    const char *base;
    const char *cursor;

    if (capacity <= 0)
        return;
    base = filename != 0 ? filename : "";
    for (cursor = base; *cursor != '\0'; ++cursor) {
        if (*cursor == '/' || *cursor == '\\')
            base = cursor + 1;
    }
    if (*base == '\0')
        base = "steelbasic";
    if (capacity == 1) {
        out[0] = '\0';
        return;
    }
    out[0] = '@';
    copy_text(out + 1, capacity - 1, base);
}

static char *read_text_file(const char *path, long *out_size)
{
    FILE *file = fopen(path, "rb");
    char *data;
    long size;

    if (file == 0)
        return 0;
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
    if (out_size != 0)
        *out_size = size;
    return data;
}

static int lua_writer(lua_State *L, const void *data, size_t size, void *userdata)
{
    lua_output_buffer *buffer = (lua_output_buffer *)userdata;
    size_t needed;
    size_t capacity;
    unsigned char *grown;

    (void)L;
    if (buffer->failed)
        return 1;
    needed = buffer->size + size;
    if (needed > buffer->capacity) {
        capacity = buffer->capacity > 0 ? buffer->capacity : 1024;
        while (capacity < needed)
            capacity *= 2;
        grown = (unsigned char *)realloc(buffer->data, capacity);
        if (grown == 0) {
            buffer->failed = 1;
            return 1;
        }
        buffer->data = grown;
        buffer->capacity = capacity;
    }
    if (size > 0)
        memcpy(buffer->data + buffer->size, data, size);
    buffer->size = needed;
    return 0;
}

int sb_compile_source(const char *filename, const char *source, size_t length,
                      unsigned char **out_data, size_t *out_size,
                      sb_compile_error *error)
{
    blitz_parser *parser = 0;
    blitz_sem *sem = 0;
    blitz_lua_emit *emit = 0;
    lua_State *L = 0;
    lua_output_buffer buffer;
    char chunk_name[512];
    int load_status;
    int ok = 0;

    if (out_data != 0)
        *out_data = 0;
    if (out_size != 0)
        *out_size = 0;
    if (error != 0) {
        memset(error, 0, sizeof(*error));
        error->line = 0;
        error->column = 0;
    }
    if (filename == 0)
        filename = "<script>";
    if (source == 0) {
        set_error(error, filename, 1, 1, "missing source");
        return 0;
    }
    if (length == 0)
        length = strlen(source);

    parser = blitz_parser_create();
    if (parser == 0) {
        set_error(error, filename, 1, 1, "out of memory");
        return 0;
    }
    if (!blitz_parse_source(parser, filename, source, length)) {
        const blitz_pos *pos = blitz_parser_error_pos(parser);
        set_error(error,
                  pos != 0 && pos->file != 0 ? pos->file : filename,
                  pos != 0 ? pos->line : 0,
                  pos != 0 ? pos->column : 0,
                  blitz_parser_error(parser));
        blitz_parser_destroy(parser);
        return 0;
    }
    sem = blitz_sem_create();
    if (sem == 0) {
        set_error(error, filename, 1, 1, "out of memory");
        blitz_parser_destroy(parser);
        return 0;
    }
    if (!blitz_sem_check(sem, blitz_parser_program(parser))) {
        const blitz_pos *pos = blitz_sem_error_pos(sem);
        set_error(error,
                  pos != 0 && pos->file != 0 ? pos->file : filename,
                  pos != 0 ? pos->line : 0,
                  pos != 0 ? pos->column : 0,
                  blitz_sem_error(sem));
        blitz_sem_destroy(sem);
        blitz_parser_destroy(parser);
        return 0;
    }
    emit = blitz_lua_emit_create();
    if (emit == 0) {
        set_error(error, filename, 1, 1, "out of memory");
        blitz_sem_destroy(sem);
        blitz_parser_destroy(parser);
        return 0;
    }
    if (!blitz_lua_emit_program(emit, blitz_parser_program(parser), filename)) {
        const blitz_pos *pos = blitz_lua_emit_error_pos(emit);
        set_error(error,
                  pos != 0 && pos->file != 0 ? pos->file : filename,
                  pos != 0 ? pos->line : 0,
                  pos != 0 ? pos->column : 0,
                  blitz_lua_emit_error(emit));
        blitz_lua_emit_destroy(emit);
        blitz_sem_destroy(sem);
        blitz_parser_destroy(parser);
        return 0;
    }

    L = luaL_newstate();
    if (L == 0) {
        set_error(error, filename, 1, 1, "cannot initialize Lua compiler");
        blitz_lua_emit_destroy(emit);
        blitz_sem_destroy(sem);
        blitz_parser_destroy(parser);
        return 0;
    }
    set_chunk_name(chunk_name, (int)sizeof(chunk_name), filename);
    load_status = luaL_loadbuffer(L, blitz_lua_emit_output(emit),
                                  strlen(blitz_lua_emit_output(emit)),
                                  chunk_name);
    if (load_status != 0) {
        const char *message = lua_tostring(L, -1);
        set_error(error, filename, 1, 1,
                  message != 0 ? message : "Lua compilation failed");
        lua_close(L);
        blitz_lua_emit_destroy(emit);
        blitz_sem_destroy(sem);
        blitz_parser_destroy(parser);
        return 0;
    }

    buffer.data = 0;
    buffer.size = 0;
    buffer.capacity = 0;
    buffer.failed = 0;
    if (lua_dump(L, lua_writer, &buffer) != 0 || buffer.failed) {
        free(buffer.data);
        set_error(error, filename, 1, 1, "could not dump Lua bytecode");
        lua_close(L);
        blitz_lua_emit_destroy(emit);
        blitz_sem_destroy(sem);
        blitz_parser_destroy(parser);
        return 0;
    }
    lua_close(L);

    if (out_data != 0) {
        *out_data = buffer.data;
        if (out_size != 0)
            *out_size = buffer.size;
        ok = 1;
    } else {
        free(buffer.data);
        if (out_size != 0)
            *out_size = buffer.size;
        ok = 1;
    }

    blitz_lua_emit_destroy(emit);
    blitz_sem_destroy(sem);
    blitz_parser_destroy(parser);
    return ok;
}

int sb_compile_file(const char *path, unsigned char **out_data,
                    size_t *out_size, sb_compile_error *error)
{
    char *source;
    long size = 0;
    int result;

    if (out_data != 0)
        *out_data = 0;
    if (out_size != 0)
        *out_size = 0;
    if (error != 0)
        memset(error, 0, sizeof(*error));
    if (path == 0) {
        set_error(error, "", 1, 1, "missing script path");
        return 0;
    }
    source = read_text_file(path, &size);
    if (source == 0) {
        char message[600];
        str_copy(message, (int)sizeof(message), "Cannot open file: ");
        str_append(message, (int)sizeof(message), path);
        set_error(error, path, 1, 1, message);
        return 0;
    }
    result = sb_compile_source(path, source, (size_t)(size > 0 ? size : 0),
                               out_data, out_size, error);
    free(source);
    return result;
}

void sb_compile_free(unsigned char *data)
{
    free(data);
}
