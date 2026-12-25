#ifndef STEELBASIC_SCRIPT_STRING_H
#define STEELBASIC_SCRIPT_STRING_H

/*
 * script_string.h - dynamic string pool for the SteelBasic ABI.
 *
 * Strings are 32-bit handles. Handle 0 is the empty string and is always
 * valid. A nonzero handle owns one reference to a slot; the emitter transfers
 * owned references into store/API arguments and releases temporaries.
 * Slots grow dynamically as needed; allocation failure sets the failure flag.
 */

#ifdef __cplusplus
extern "C" {
#endif

void script_string_init(void);
void script_string_shutdown(void);

/* Creates a new owned reference. Empty text returns 0. */
int script_string_new(const char *text);

/* Adds one reference and returns the handle; invalid handles become 0. */
int script_string_load(int handle);

/* Consumes `new_handle`, releases `old_handle`, returns the stored handle. */
int script_string_store(int old_handle, int new_handle);

void script_string_release(int handle);

/* Borrowed pointer; invalid handles return the empty string. */
const char *script_string_ptr(int handle);

/* Consumes both inputs and returns a new owned concatenation. */
int script_string_concat(int left, int right);

/* Consumes both inputs; returns -1, 0 or 1. */
int script_string_compare(int left, int right);

/* Inspects without consuming. */
int script_string_len(int handle);
int script_string_active(void);

/* Nonzero after an allocation failure. */
int script_string_failed(void);

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_SCRIPT_STRING_H */
