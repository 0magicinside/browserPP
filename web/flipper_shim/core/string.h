#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct FuriString {
    char* data;
    size_t size;
    size_t cap;
} FuriString;

FuriString* furi_string_alloc(void);
FuriString* furi_string_alloc_set(const FuriString* str);
FuriString* furi_string_alloc_set_str(const char* cstr);
FuriString* furi_string_alloc_printf(const char* format, ...);
void furi_string_free(FuriString* str);

void furi_string_reset(FuriString* str);
void furi_string_reserve(FuriString* str, size_t size);
size_t furi_string_size(const FuriString* str);
size_t furi_string_utf8_length(const FuriString* str);
bool furi_string_empty(const FuriString* str);

const char* furi_string_get_cstr(const FuriString* str);
char furi_string_get_char(const FuriString* str, size_t index);

void furi_string_set(FuriString* str, const FuriString* src);
void furi_string_set_str(FuriString* str, const char* cstr);
void furi_string_set_strn(FuriString* str, const char* cstr, size_t len);
void furi_string_move(FuriString* dst, FuriString* src);

void furi_string_cat(FuriString* str, const FuriString* src);
void furi_string_cat_str(FuriString* str, const char* cstr);
void furi_string_push_back(FuriString* str, char c);

int furi_string_printf(FuriString* str, const char* format, ...);
int furi_string_vprintf(FuriString* str, const char* format, va_list args);
int furi_string_cat_printf(FuriString* str, const char* format, ...);
int furi_string_cat_vprintf(FuriString* str, const char* format, va_list args);

int furi_string_cmp(const FuriString* a, const FuriString* b);
int furi_string_cmp_str(const FuriString* a, const char* b);
bool furi_string_equal(const FuriString* a, const FuriString* b);
bool furi_string_equal_str(const FuriString* a, const char* b);
bool furi_string_start_with_str(const FuriString* str, const char* prefix);
bool furi_string_end_with_str(const FuriString* str, const char* suffix);

#define furi_string_equal(a, b)                                   \
    _Generic((b),                                                 \
        const FuriString*: furi_string_equal,                     \
        FuriString*: furi_string_equal,                           \
        default: furi_string_equal_str)(a, b)

#define furi_string_cmp(a, b)                                     \
    _Generic((b),                                                 \
        const FuriString*: furi_string_cmp,                       \
        FuriString*: furi_string_cmp,                             \
        default: furi_string_cmp_str)(a, b)

#define furi_string_set(a, b)                                     \
    _Generic((b),                                                 \
        const FuriString*: furi_string_set,                       \
        FuriString*: furi_string_set,                             \
        default: furi_string_set_str)(a, b)

#define furi_string_alloc_set(a)                                  \
    _Generic((a),                                                 \
        const FuriString*: furi_string_alloc_set,                 \
        FuriString*: furi_string_alloc_set,                       \
        default: furi_string_alloc_set_str)(a)

#define furi_string_cat(a, b)                                     \
    _Generic((b),                                                 \
        const FuriString*: furi_string_cat,                       \
        FuriString*: furi_string_cat,                             \
        default: furi_string_cat_str)(a, b)

void furi_string_replace_all(FuriString* str, const char* old_str, const char* new_str);
void furi_string_left(FuriString* str, size_t size);
void furi_string_right(FuriString* str, size_t from);
void furi_string_mid(FuriString* str, size_t from, size_t size);
void furi_string_trim(FuriString* str, const char* chars);
size_t furi_string_search_char(const FuriString* str, char c, size_t start);
size_t furi_string_search_rchar(const FuriString* str, char c, size_t start);
size_t furi_string_search_str(const FuriString* str, const char* needle, size_t start);

#define FURI_STRING_FAILURE ((size_t)-1)
