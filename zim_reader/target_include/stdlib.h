#ifndef ZIM_TARGET_STDLIB_H
#define ZIM_TARGET_STDLIB_H
#include <stddef.h>
unsigned long strtoul(const char *, char **, int);
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
#endif
