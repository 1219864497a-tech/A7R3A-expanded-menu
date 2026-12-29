#ifndef A7R3_RT_H
#define A7R3_RT_H

/* Runtime address resolver for the A7R3A port.
 *
 * The latest upstream menu introduces hooks whose A7R3 v3.10 addresses have
 * no pre-resolved A7R3A twin in the old port table.  Rather than guessing a
 * delta, the add-on reads the camera's own /usr/lib ELF files and resolves the
 * exported symbol (or its PLT/GOT slot) by name.  Returns a library-relative
 * Offset in the same convention as the upstream #defines; 0 means failure.
 *
 * Results are cached per call site.  No heap, no libc dependency.
 */
unsigned long a7r3_rt_func(const char *lib, const char *sym);
unsigned long a7r3_rt_got(const char *lib, const char *sym);
/* The PLT stub that lives in `lib`'s .plt for the imported symbol `sym`.
 * Needed where upstream calls the stub itself (e.g. ParamList ctor through
 * viewUnified2's PLT) instead of the target function. */
unsigned long a7r3_rt_plt(const char *lib, const char *sym);

#endif /* A7R3_RT_H */
