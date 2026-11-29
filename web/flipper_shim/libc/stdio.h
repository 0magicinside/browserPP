#pragma once
#include <stdarg.h>
#include <stddef.h>

typedef struct {
    int unused;
} FILE;

extern FILE* const stdout;
extern FILE* const stderr;

#ifndef EOF
#define EOF (-1)
#endif

int vsnprintf(char* str, size_t size, const char* format, va_list ap);
int snprintf(char* str, size_t size, const char* format, ...);
int sprintf(char* str, const char* format, ...);
int vsprintf(char* str, const char* format, va_list ap);
int printf(const char* format, ...);
int sscanf(const char* str, const char* format, ...);
