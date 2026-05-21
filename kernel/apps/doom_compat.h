#ifndef MELONOS_DOOM_COMPAT_H
#define MELONOS_DOOM_COMPAT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

int melonos_printf(const char *fmt, ...);
int melonos_vsnprintf(char *buffer, size_t buflen, const char *fmt, va_list args);
int melonos_snprintf(char *buffer, size_t buflen, const char *fmt, ...);
int melonos_sscanf(const char *str, const char *fmt, ...);
int melonos_strcasecmp(const char *lhs, const char *rhs);
int melonos_strncasecmp(const char *lhs, const char *rhs, size_t len);
int melonos_toupper(int ch);
int melonos_tolower(int ch);
char *strdup(const char *src);

/* Large-allocation malloc/free (heap + PMM fallback) — defined in doom_compat.c */
void *malloc(size_t size);
void  free(void *ptr);

/* setjmp / longjmp — implemented in kernel/apps/doom_longjmp.asm */
typedef uint64_t jmp_buf[8];
int  setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val) __attribute__((noreturn));

#endif