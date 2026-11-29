#pragma once
#include <stddef.h>
#include <stdint.h>

#define RAND_MAX 0x7fffffff

void* malloc(size_t size);
void* calloc(size_t nmemb, size_t size);
void* realloc(void* ptr, size_t size);
void free(void* ptr);

int abs(int j);
long labs(long j);
long long llabs(long long j);

int atoi(const char* nptr);
long atol(const char* nptr);
long long atoll(const char* nptr);
long strtol(const char* nptr, char** endptr, int base);
unsigned long strtoul(const char* nptr, char** endptr, int base);
long long strtoll(const char* nptr, char** endptr, int base);
unsigned long long strtoull(const char* nptr, char** endptr, int base);
float strtof(const char* nptr, char** endptr);
double strtod(const char* nptr, char** endptr);

int rand(void);
void srand(unsigned int seed);

void qsort(void* base, size_t nmemb, size_t size, int (*compar)(const void*, const void*));
void* bsearch(
    const void* key,
    const void* base,
    size_t nmemb,
    size_t size,
    int (*compar)(const void*, const void*));

void abort(void);

size_t pp_libc_heap_used(void);
size_t pp_libc_heap_free(void);
int pp_libc_heap_check(void);
