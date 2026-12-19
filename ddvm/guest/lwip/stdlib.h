#ifndef DDVM_FREESTANDING_STDLIB_H
#define DDVM_FREESTANDING_STDLIB_H
#include <stddef.h>
void *malloc(size_t size);
void free(void *pointer);
void abort(void);
int atoi(const char *text);
#endif
