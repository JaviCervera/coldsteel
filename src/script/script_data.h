#ifndef STEELBASIC_SCRIPT_DATA_H
#define STEELBASIC_SCRIPT_DATA_H

/*
 * script_data.h - SteelBasic Data/Read/Restore storage.
 *
 * Data values are registered in source order at startup. Read consumes the
 * global cursor and converts to the requested basic type. String data entries
 * are owned by the table and returned as new string handles. Float cells use
 * IEEE-754 single-precision bit patterns.
 */

#include "../compiler/core/types.h"

#define SCRIPT_DATA_MAX 16384

#ifdef __cplusplus
extern "C" {
#endif

void script_data_init(void);
void script_data_add_int(i32_t value);
void script_data_add_float(int bits);
void script_data_add_string(int handle);

int script_data_read_int(void);
int script_data_read_float(void);
int script_data_read_string(void);
void script_data_restore(int index);
int script_data_count(void);
int script_data_failed(void);

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_SCRIPT_DATA_H */
