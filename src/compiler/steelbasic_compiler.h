#ifndef STEELBASIC_COMPILER_H
#define STEELBASIC_COMPILER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sb_compile_error {
    char message[768];
    char file[512];
    int line;
    int column;
} sb_compile_error;

/* Compiles SteelBasic source to a precompiled Lua bytecode buffer. Returns 1
   on success. The caller frees *out_data with sb_compile_free(). */
int sb_compile_source(const char *filename, const char *source, size_t length,
                      unsigned char **out_data, size_t *out_size,
                      sb_compile_error *error);

/* Loads and compiles a SteelBasic source file. */
int sb_compile_file(const char *path, unsigned char **out_data,
                    size_t *out_size, sb_compile_error *error);

void sb_compile_free(unsigned char *data);

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_COMPILER_H */
