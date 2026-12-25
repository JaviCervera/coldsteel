#ifndef STEELBASIC_SCRIPT_POINTER_H
#define STEELBASIC_SCRIPT_POINTER_H

/* Unified per-VM pointer handle table.
   Handle 0 is Null/NULL. Nonzero handles are one-based indexes. */

#ifdef __cplusplus
extern "C" {
#endif

unsigned int script_pointer_intern(void *pointer);
void *script_pointer_resolve(unsigned int handle);
void script_pointer_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* STEELBASIC_SCRIPT_POINTER_H */
