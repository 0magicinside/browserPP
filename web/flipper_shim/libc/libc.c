#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int errno = 0;

static FILE stdout_obj = {1};
static FILE stderr_obj = {2};
FILE* const stdout = &stdout_obj;
FILE* const stderr = &stderr_obj;

__attribute__((weak)) void pp_libc_puts(const char* s) {
    (void)s;
}

/* ---------------- Allocator ---------------- */

extern unsigned char __heap_base;

#define WASM_PAGE_SIZE 65536U
#define BLOCK_MAGIC 0x50504D41U

typedef struct Block {
    uint32_t magic;
    uint32_t free;
    size_t size;
    struct Block* prev;
    struct Block* next;
    uint32_t _pad[3]; /* Keep sizeof(Block) == 32 (16-byte aligned payload) */
} Block;

_Static_assert(sizeof(Block) == 32, "Block header must be 32 bytes");

static Block* heap_head = NULL;
static Block* heap_tail = NULL;
static uintptr_t heap_brk = 0;
static size_t heap_used_bytes = 0;

static inline size_t align16(size_t n) {
    return (n + 15U) & ~(size_t)15U;
}

static bool ensure_heap_space(uintptr_t needed_end) {
    uintptr_t cur_end = (uintptr_t)__builtin_wasm_memory_size(0) * WASM_PAGE_SIZE;
    if(needed_end <= cur_end) return true;
    uintptr_t diff = needed_end - cur_end;
    size_t pages = (size_t)((diff + WASM_PAGE_SIZE - 1) / WASM_PAGE_SIZE);
    if(pages < 1) pages = 1;
    int prev_pages = __builtin_wasm_memory_grow(0, pages);
    return prev_pages != -1;
}

static void heap_init(void) {
    if(heap_brk != 0) return;
    heap_brk = ((uintptr_t)&__heap_base + 15U) & ~(uintptr_t)15U;
}

static Block* split_block(Block* blk, size_t size) {
    if(blk->size >= size + sizeof(Block) + 16U) {
        Block* rem = (Block*)((uint8_t*)blk + sizeof(Block) + size);
        rem->magic = BLOCK_MAGIC;
        rem->free = 1;
        rem->size = blk->size - size - sizeof(Block);
        rem->prev = blk;
        rem->next = blk->next;
        if(blk->next) {
            blk->next->prev = rem;
        } else {
            heap_tail = rem;
        }
        blk->next = rem;
        blk->size = size;
    }
    return blk;
}

void* malloc(size_t size) {
    heap_init();
    if(size > SIZE_MAX - sizeof(Block) - 16U) {
        errno = ENOMEM;
        return NULL;
    }
    if(size == 0) size = 16;
    size = align16(size);

    for(Block* b = heap_head; b != NULL; b = b->next) {
        if(b->free && b->size >= size) {
            split_block(b, size);
            b->free = 0;
            heap_used_bytes += b->size + sizeof(Block);
            return (void*)((uint8_t*)b + sizeof(Block));
        }
    }

    /* Check if tail block is free and at heap_brk */
    if(heap_tail && heap_tail->free &&
       ((uintptr_t)heap_tail + sizeof(Block) + heap_tail->size == heap_brk)) {
        size_t extra = size - heap_tail->size;
        if(extra > UINTPTR_MAX - heap_brk) {
            errno = ENOMEM;
            return NULL;
        }
        uintptr_t new_brk = heap_brk + extra;
        if(!ensure_heap_space(new_brk)) {
            errno = ENOMEM;
            return NULL;
        }
        heap_brk = new_brk;
        heap_tail->size = size;
        heap_tail->free = 0;
        heap_used_bytes += heap_tail->size + sizeof(Block);
        return (void*)((uint8_t*)heap_tail + sizeof(Block));
    }

    uintptr_t blk_addr = heap_brk;
    if(sizeof(Block) + size > UINTPTR_MAX - blk_addr) {
        errno = ENOMEM;
        return NULL;
    }
    uintptr_t new_brk = blk_addr + sizeof(Block) + size;
    if(!ensure_heap_space(new_brk)) {
        errno = ENOMEM;
        return NULL;
    }
    heap_brk = new_brk;

    Block* b = (Block*)blk_addr;
    b->magic = BLOCK_MAGIC;
    b->free = 0;
    b->size = size;
    b->prev = heap_tail;
    b->next = NULL;
    if(heap_tail) {
        heap_tail->next = b;
    } else {
        heap_head = b;
    }
    heap_tail = b;
    heap_used_bytes += b->size + sizeof(Block);
    return (void*)((uint8_t*)b + sizeof(Block));
}

void* calloc(size_t nmemb, size_t size) {
    if(nmemb == 0 || size == 0) return malloc(16);
    if(nmemb > (SIZE_MAX / size)) {
        errno = ENOMEM;
        return NULL;
    }
    size_t total = nmemb * size;
    void* p = malloc(total);
    if(p) memset(p, 0, total);
    return p;
}

void free(void* ptr) {
    if(!ptr) return;
    Block* b = (Block*)((uint8_t*)ptr - sizeof(Block));
    if(b->magic != BLOCK_MAGIC || b->free) return;

    b->free = 1;
    heap_used_bytes -= (b->size + sizeof(Block));

    if(b->next && b->next->free &&
       ((uint8_t*)b + sizeof(Block) + b->size == (uint8_t*)b->next)) {
        Block* nxt = b->next;
        b->size += sizeof(Block) + nxt->size;
        b->next = nxt->next;
        if(nxt->next) {
            nxt->next->prev = b;
        } else {
            heap_tail = b;
        }
        nxt->magic = 0;
    }

    if(b->prev && b->prev->free &&
       ((uint8_t*)b->prev + sizeof(Block) + b->prev->size == (uint8_t*)b)) {
        Block* prv = b->prev;
        prv->size += sizeof(Block) + b->size;
        prv->next = b->next;
        if(b->next) {
            b->next->prev = prv;
        } else {
            heap_tail = prv;
        }
        b->magic = 0;
    }
}

void* realloc(void* ptr, size_t size) {
    if(!ptr) return malloc(size);
    if(size == 0) {
        free(ptr);
        return NULL;
    }
    if(size > SIZE_MAX - sizeof(Block) - 16U) {
        errno = ENOMEM;
        return NULL;
    }
    Block* b = (Block*)((uint8_t*)ptr - sizeof(Block));
    if(b->magic != BLOCK_MAGIC) return NULL;

    size_t req = align16(size);
    if(b->size >= req) return ptr;

    if(b->next && b->next->free &&
       ((uint8_t*)b + sizeof(Block) + b->size == (uint8_t*)b->next) &&
       (b->size + sizeof(Block) + b->next->size >= req)) {
        Block* nxt = b->next;
        size_t old_used = b->size + sizeof(Block);
        b->size += sizeof(Block) + nxt->size;
        b->next = nxt->next;
        if(nxt->next) {
            nxt->next->prev = b;
        } else {
            heap_tail = b;
        }
        nxt->magic = 0;
        split_block(b, req);
        heap_used_bytes += (b->size + sizeof(Block)) - old_used;
        return ptr;
    }

    void* new_ptr = malloc(size);
    if(!new_ptr) return NULL;
    size_t copy_sz = b->size < size ? b->size : size;
    memcpy(new_ptr, ptr, copy_sz);
    free(ptr);
    return new_ptr;
}

size_t pp_libc_heap_used(void) {
    return heap_used_bytes;
}

size_t pp_libc_heap_free(void) {
    const size_t virtual_cap = 64U * 1024U * 1024U;
    return (heap_used_bytes < virtual_cap) ? (virtual_cap - heap_used_bytes) : 0;
}

int pp_libc_heap_check(void) {
    if(heap_brk == 0) return 0;
    const uintptr_t heap_start = ((uintptr_t)&__heap_base + 15U) & ~(uintptr_t)15U;
    Block* prev = NULL;
    Block* b = heap_head;
    size_t steps = 0;
    while(b != NULL) {
        if(++steps > 1000000U) return -1;
        uintptr_t addr = (uintptr_t)b;
        if(addr < heap_start || addr + sizeof(Block) > heap_brk) return -2;
        if(b->magic != BLOCK_MAGIC) return -3;
        if(b->free > 1U) return -4;
        if(b->prev != prev) return -5;
        if(b->size == 0 || (b->size & 15U) != 0) return -6;
        uintptr_t end = addr + sizeof(Block) + b->size;
        if(end < addr || end > heap_brk) return -7;
        if(b->next != NULL && (uintptr_t)b->next != end) return -8;
        prev = b;
        b = b->next;
    }
    if(prev != heap_tail) return -9;
    return 0;
}

/* ---------------- Memory & String ---------------- */

void* memcpy(void* dest, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dest;
    const uint8_t* s = (const uint8_t*)src;
    while(n--) *d++ = *s++;
    return dest;
}

void* memmove(void* dest, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dest;
    const uint8_t* s = (const uint8_t*)src;
    if(d == s || n == 0) return dest;
    if(d < s) {
        while(n--) *d++ = *s++;
    } else {
        d += n;
        s += n;
        while(n--) *--d = *--s;
    }
    return dest;
}

void* memset(void* s, int c, size_t n) {
    uint8_t* p = (uint8_t*)s;
    uint8_t v = (uint8_t)c;
    while(n--) *p++ = v;
    return s;
}

int memcmp(const void* s1, const void* s2, size_t n) {
    const uint8_t* a = (const uint8_t*)s1;
    const uint8_t* b = (const uint8_t*)s2;
    for(size_t i = 0; i < n; i++) {
        if(a[i] != b[i]) return (int)a[i] - (int)b[i];
    }
    return 0;
}

void* memchr(const void* s, int c, size_t n) {
    const uint8_t* p = (const uint8_t*)s;
    uint8_t uc = (uint8_t)c;
    for(size_t i = 0; i < n; i++) {
        if(p[i] == uc) return (void*)(p + i);
    }
    return NULL;
}

size_t strlen(const char* s) {
    size_t n = 0;
    while(s && s[n]) n++;
    return n;
}

size_t strnlen(const char* s, size_t maxlen) {
    size_t n = 0;
    while(s && n < maxlen && s[n]) n++;
    return n;
}

int strcmp(const char* s1, const char* s2) {
    while(*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return (int)(uint8_t)*s1 - (int)(uint8_t)*s2;
}

int strncmp(const char* s1, const char* s2, size_t n) {
    for(size_t i = 0; i < n; i++) {
        uint8_t a = (uint8_t)s1[i];
        uint8_t b = (uint8_t)s2[i];
        if(a != b) return (int)a - (int)b;
        if(a == 0) return 0;
    }
    return 0;
}

int strcasecmp(const char* s1, const char* s2) {
    while(*s1 && tolower((uint8_t)*s1) == tolower((uint8_t)*s2)) {
        s1++;
        s2++;
    }
    return tolower((uint8_t)*s1) - tolower((uint8_t)*s2);
}

int strncasecmp(const char* s1, const char* s2, size_t n) {
    for(size_t i = 0; i < n; i++) {
        int a = tolower((uint8_t)s1[i]);
        int b = tolower((uint8_t)s2[i]);
        if(a != b) return a - b;
        if(a == 0) return 0;
    }
    return 0;
}

char* strcpy(char* dest, const char* src) {
    char* d = dest;
    while((*d++ = *src++)) {
    }
    return dest;
}

char* strncpy(char* dest, const char* src, size_t n) {
    size_t i = 0;
    for(; i < n && src[i] != '\0'; i++) dest[i] = src[i];
    for(; i < n; i++) dest[i] = '\0';
    return dest;
}

char* strcat(char* dest, const char* src) {
    char* d = dest + strlen(dest);
    strcpy(d, src);
    return dest;
}

char* strncat(char* dest, const char* src, size_t n) {
    char* d = dest + strlen(dest);
    size_t i = 0;
    while(i < n && src[i]) {
        d[i] = src[i];
        i++;
    }
    d[i] = '\0';
    return dest;
}

char* strchr(const char* s, int c) {
    char ch = (char)c;
    while(*s) {
        if(*s == ch) return (char*)s;
        s++;
    }
    return (ch == '\0') ? (char*)s : NULL;
}

char* strrchr(const char* s, int c) {
    char ch = (char)c;
    const char* last = NULL;
    while(*s) {
        if(*s == ch) last = s;
        s++;
    }
    if(ch == '\0') return (char*)s;
    return (char*)last;
}

char* strstr(const char* haystack, const char* needle) {
    if(!*needle) return (char*)haystack;
    size_t nlen = strlen(needle);
    for(; *haystack; haystack++) {
        if(*haystack == *needle && strncmp(haystack, needle, nlen) == 0) {
            return (char*)haystack;
        }
    }
    return NULL;
}

size_t strspn(const char* s, const char* accept) {
    size_t n = 0;
    while(s[n] && strchr(accept, s[n])) n++;
    return n;
}

size_t strcspn(const char* s, const char* reject) {
    size_t n = 0;
    while(s[n] && !strchr(reject, s[n])) n++;
    return n;
}

char* strdup(const char* s) {
    if(!s) return NULL;
    size_t len = strlen(s) + 1;
    char* copy = (char*)malloc(len);
    if(copy) memcpy(copy, s, len);
    return copy;
}

char* strndup(const char* s, size_t n) {
    if(!s) return NULL;
    size_t len = strnlen(s, n);
    char* copy = (char*)malloc(len + 1);
    if(copy) {
        memcpy(copy, s, len);
        copy[len] = '\0';
    }
    return copy;
}

char* strtok_r(char* str, const char* delim, char** saveptr) {
    char* s = str ? str : *saveptr;
    if(!s) return NULL;
    s += strspn(s, delim);
    if(*s == '\0') {
        *saveptr = NULL;
        return NULL;
    }
    char* tok = s;
    s += strcspn(s, delim);
    if(*s) {
        *s = '\0';
        *saveptr = s + 1;
    } else {
        *saveptr = NULL;
    }
    return tok;
}

char* strtok(char* str, const char* delim) {
    static char* saved = NULL;
    return strtok_r(str, delim, &saved);
}

char* strerror(int errnum) {
    (void)errnum;
    return "Error";
}

/* ---------------- Math & Stdlib Helpers ---------------- */

int abs(int j) {
    return j < 0 ? -j : j;
}
long labs(long j) {
    return j < 0 ? -j : j;
}
long long llabs(long long j) {
    return j < 0 ? -j : j;
}

float fabsf(float x) {
    return __builtin_fabsf(x);
}
double fabs(double x) {
    return __builtin_fabs(x);
}
float floorf(float x) {
    return __builtin_floorf(x);
}
double floor(double x) {
    return __builtin_floor(x);
}
float ceilf(float x) {
    return __builtin_ceilf(x);
}
double ceil(double x) {
    return __builtin_ceil(x);
}
float roundf(float x) {
    return (x >= 0.0f) ? floorf(x + 0.5f) : ceilf(x - 0.5f);
}
double round(double x) {
    return (x >= 0.0) ? floor(x + 0.5) : ceil(x - 0.5);
}
float sqrtf(float x) {
    return __builtin_sqrtf(x);
}
double sqrt(double x) {
    return __builtin_sqrt(x);
}
float fminf(float a, float b) {
    return a < b ? a : b;
}
float fmaxf(float a, float b) {
    return a > b ? a : b;
}

static uint32_t rng_state = 1u;

void srand(unsigned int seed) {
    rng_state = seed ? (uint32_t)seed : 1u;
}

int rand(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return (int)(rng_state & 0x7fffffffu);
}

void abort(void) {
    __builtin_trap();
}

static int digit_val(char c) {
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'z') return c - 'a' + 10;
    if(c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

static uint64_t strto_core(const char* nptr, char** endptr, int base, bool is_signed, bool* neg_out, bool* ovf_out) {
    const char* s = nptr;
    while(isspace((uint8_t)*s)) s++;

    bool neg = false;
    if(*s == '-') {
        neg = true;
        s++;
    } else if(*s == '+') {
        s++;
    }

    if((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') &&
       digit_val(s[2]) < 16) {
        s += 2;
        base = 16;
    } else if(base == 0 && s[0] == '0') {
        base = 8;
    } else if(base == 0) {
        base = 10;
    }

    uint64_t acc = 0;
    bool any = false;
    bool ovf = false;
    uint64_t cutoff = UINT64_MAX / (uint64_t)base;
    uint64_t cutlim = UINT64_MAX % (uint64_t)base;

    while(*s) {
        int d = digit_val(*s);
        if(d >= base) break;
        any = true;
        if(acc > cutoff || (acc == cutoff && (uint64_t)d > cutlim)) {
            ovf = true;
        } else {
            acc = acc * (uint64_t)base + (uint64_t)d;
        }
        s++;
    }

    if(endptr) *endptr = (char*)(any ? s : nptr);
    (void)is_signed;
    *neg_out = neg;
    *ovf_out = ovf;
    return acc;
}

unsigned long long strtoull(const char* nptr, char** endptr, int base) {
    bool neg = false, ovf = false;
    uint64_t v = strto_core(nptr, endptr, base, false, &neg, &ovf);
    if(ovf) {
        errno = ERANGE;
        return ULLONG_MAX;
    }
    return neg ? (unsigned long long)(-(long long)v) : v;
}

long long strtoll(const char* nptr, char** endptr, int base) {
    bool neg = false, ovf = false;
    uint64_t v = strto_core(nptr, endptr, base, true, &neg, &ovf);
    if(ovf || (!neg && v > (uint64_t)LLONG_MAX) || (neg && v > (uint64_t)LLONG_MAX + 1ULL)) {
        errno = ERANGE;
        return neg ? LLONG_MIN : LLONG_MAX;
    }
    if(neg) {
        return (v == (uint64_t)LLONG_MAX + 1ULL) ? LLONG_MIN : -(long long)v;
    }
    return (long long)v;
}

unsigned long strtoul(const char* nptr, char** endptr, int base) {
    unsigned long long v = strtoull(nptr, endptr, base);
    if(v > ULONG_MAX) {
        errno = ERANGE;
        return ULONG_MAX;
    }
    return (unsigned long)v;
}

long strtol(const char* nptr, char** endptr, int base) {
    long long v = strtoll(nptr, endptr, base);
    if(v > LONG_MAX) {
        errno = ERANGE;
        return LONG_MAX;
    }
    if(v < LONG_MIN) {
        errno = ERANGE;
        return LONG_MIN;
    }
    return (long)v;
}

int atoi(const char* nptr) {
    return (int)strtol(nptr, NULL, 10);
}
long atol(const char* nptr) {
    return strtol(nptr, NULL, 10);
}
long long atoll(const char* nptr) {
    return strtoll(nptr, NULL, 10);
}

double strtod(const char* nptr, char** endptr) {
    const char* s = nptr;
    while(isspace((uint8_t)*s)) s++;
    bool neg = false;
    if(*s == '-') {
        neg = true;
        s++;
    } else if(*s == '+') {
        s++;
    }

    if(strncasecmp(s, "nan", 3) == 0) {
        if(endptr) *endptr = (char*)(s + 3);
        return (double)NAN;
    }
    if(strncasecmp(s, "inf", 3) == 0) {
        if(endptr) *endptr = (char*)(s + 3);
        return neg ? -(double)INFINITY : (double)INFINITY;
    }

    double val = 0.0;
    bool any = false;
    while(isdigit((uint8_t)*s)) {
        any = true;
        val = val * 10.0 + (*s - '0');
        s++;
    }
    if(*s == '.') {
        s++;
        double frac = 0.1;
        while(isdigit((uint8_t)*s)) {
            any = true;
            val += (*s - '0') * frac;
            frac *= 0.1;
            s++;
        }
    }
    if(any && (*s == 'e' || *s == 'E')) {
        const char* exp_start = s;
        s++;
        bool eneg = false;
        if(*s == '-') {
            eneg = true;
            s++;
        } else if(*s == '+') {
            s++;
        }
        if(isdigit((uint8_t)*s)) {
            int exp = 0;
            while(isdigit((uint8_t)*s)) {
                if(exp < 400) exp = exp * 10 + (*s - '0');
                s++;
            }
            if(exp >= 400) {
                val = eneg ? 0.0 : (val == 0.0 ? 0.0 : (double)INFINITY);
            } else {
                double pow10 = 1.0;
                while(exp-- > 0) pow10 *= 10.0;
                val = eneg ? (val / pow10) : (val * pow10);
            }
        } else {
            s = exp_start;
        }
    }
    if(endptr) *endptr = (char*)(any ? s : nptr);
    return neg ? -val : val;
}

float strtof(const char* nptr, char** endptr) {
    return (float)strtod(nptr, endptr);
}

static void swap_bytes(uint8_t* a, uint8_t* b, size_t size) {
    for(size_t i = 0; i < size; i++) {
        uint8_t tmp = a[i];
        a[i] = b[i];
        b[i] = tmp;
    }
}

void qsort(void* base, size_t nmemb, size_t size, int (*compar)(const void*, const void*)) {
    if(nmemb < 2 || size == 0) return;
    uint8_t* arr = (uint8_t*)base;
    /* Iterative heapsort (O(n log n), zero extra stack/heap risk) */
    for(size_t start = nmemb / 2; start > 0;) {
        start--;
        size_t root = start;
        while(root * 2 + 1 < nmemb) {
            size_t child = root * 2 + 1;
            if(child + 1 < nmemb && compar(arr + child * size, arr + (child + 1) * size) < 0) {
                child++;
            }
            if(compar(arr + root * size, arr + child * size) < 0) {
                swap_bytes(arr + root * size, arr + child * size, size);
                root = child;
            } else {
                break;
            }
        }
    }
    for(size_t end = nmemb; end > 1;) {
        end--;
        swap_bytes(arr, arr + end * size, size);
        size_t root = 0;
        while(root * 2 + 1 < end) {
            size_t child = root * 2 + 1;
            if(child + 1 < end && compar(arr + child * size, arr + (child + 1) * size) < 0) {
                child++;
            }
            if(compar(arr + root * size, arr + child * size) < 0) {
                swap_bytes(arr + root * size, arr + child * size, size);
                root = child;
            } else {
                break;
            }
        }
    }
}

void* bsearch(
    const void* key,
    const void* base,
    size_t nmemb,
    size_t size,
    int (*compar)(const void*, const void*)) {
    const uint8_t* arr = (const uint8_t*)base;
    size_t lo = 0, hi = nmemb;
    while(lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const void* elem = arr + mid * size;
        int cmp = compar(key, elem);
        if(cmp == 0) return (void*)elem;
        if(cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return NULL;
}

/* ---------------- Formatted Output (vsnprintf) ---------------- */

typedef struct {
    char* buf;
    size_t cap;
    size_t pos;
} FmtOut;

static void out_ch(FmtOut* o, char c) {
    if(o->buf && o->pos + 1 < o->cap) {
        o->buf[o->pos] = c;
    }
    o->pos++;
}

static void out_rep(FmtOut* o, char c, int count) {
    for(int i = 0; i < count; i++) out_ch(o, c);
}

static void out_str(FmtOut* o, const char* s, size_t len) {
    for(size_t i = 0; i < len; i++) out_ch(o, s[i]);
}

enum {
    FL_LEFT = 1 << 0,
    FL_PLUS = 1 << 1,
    FL_SPACE = 1 << 2,
    FL_ALT = 1 << 3,
    FL_ZERO = 1 << 4,
};

enum {
    LEN_NONE = 0,
    LEN_HH,
    LEN_H,
    LEN_L,
    LEN_LL,
    LEN_Z,
};

static int fmt_uint(
    FmtOut* o,
    uint64_t val,
    bool neg,
    bool has_sign,
    unsigned base,
    bool upper,
    int flags,
    int width,
    int prec) {
    char tmp[64];
    int n = 0;
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

    if(val == 0 && prec == 0) {
        n = 0;
    } else if(val == 0) {
        tmp[n++] = '0';
    } else {
        while(val > 0) {
            tmp[n++] = digits[val % base];
            val /= base;
        }
    }

    char prefix[4];
    int plen = 0;
    if(has_sign) {
        if(neg)
            prefix[plen++] = '-';
        else if(flags & FL_PLUS)
            prefix[plen++] = '+';
        else if(flags & FL_SPACE)
            prefix[plen++] = ' ';
    } else if((flags & FL_ALT) && n > 0) {
        if(base == 16) {
            prefix[plen++] = '0';
            prefix[plen++] = upper ? 'X' : 'x';
        } else if(base == 8 && tmp[n - 1] != '0') {
            prefix[plen++] = '0';
        }
    }

    int zero_pad = (prec > n) ? (prec - n) : 0;
    int total_len = plen + zero_pad + n;
    int space_pad = (width > total_len) ? (width - total_len) : 0;

    if(!(flags & FL_LEFT)) {
        if((flags & FL_ZERO) && prec < 0) {
            zero_pad += space_pad;
            space_pad = 0;
        }
        out_rep(o, ' ', space_pad);
    }

    out_str(o, prefix, (size_t)plen);
    out_rep(o, '0', zero_pad);
    for(int i = n - 1; i >= 0; i--) out_ch(o, tmp[i]);

    if(flags & FL_LEFT) {
        out_rep(o, ' ', space_pad);
    }
    return 0;
}

static void fmt_float(FmtOut* o, double v, int flags, int width, int prec, bool is_g, bool upper) {
    if(isnan(v)) {
        const char* s = upper ? "NAN" : "nan";
        out_str(o, s, 3);
        return;
    }
    bool neg = false;
    if(v < 0.0 || (v == 0.0 && __builtin_signbit(v))) {
        neg = true;
        v = -v;
    }
    if(isinf(v)) {
        if(neg) out_ch(o, '-');
        const char* s = upper ? "INF" : "inf";
        out_str(o, s, 3);
        return;
    }

    if(prec < 0) prec = 6;
    if(is_g) {
        int sig = (prec == 0) ? 1 : prec;
        int ipart_digits = 1;
        double t = v;
        if(t >= 1.0) {
            ipart_digits = 0;
            while(t >= 1.0 && ipart_digits < 18) {
                t /= 10.0;
                ipart_digits++;
            }
        }
        prec = (sig > ipart_digits) ? (sig - ipart_digits) : 0;
    }
    if(prec > 9) prec = 9;

    if(v >= 1e19) {
        int exp10 = 0;
        double m = v;
        while(m >= 10.0) {
            m /= 10.0;
            exp10++;
        }
        int mprec = (prec > 6) ? 6 : prec;
        uint64_t mscale = 1;
        for(int i = 0; i < mprec; i++) mscale *= 10ULL;
        uint64_t mscaled = (uint64_t)(m * (double)mscale + 0.5);
        if(mscaled >= 10ULL * mscale) {
            mscaled /= 10ULL;
            exp10++;
        }
        uint64_t mint = mscaled / mscale;
        uint64_t mfrac = mscaled % mscale;
        char ebuf[40];
        int epos = 0;
        if(neg)
            ebuf[epos++] = '-';
        else if(flags & FL_PLUS)
            ebuf[epos++] = '+';
        else if(flags & FL_SPACE)
            ebuf[epos++] = ' ';
        ebuf[epos++] = (char)('0' + (mint % 10ULL));
        if(mprec > 0) {
            char ftmp[8];
            int fl = mprec;
            for(int i = mprec - 1; i >= 0; i--) {
                ftmp[i] = (char)('0' + (mfrac % 10ULL));
                mfrac /= 10ULL;
            }
            if(is_g && !(flags & FL_ALT)) {
                while(fl > 0 && ftmp[fl - 1] == '0') fl--;
            }
            if(fl > 0 || (flags & FL_ALT)) {
                ebuf[epos++] = '.';
                for(int i = 0; i < fl; i++) ebuf[epos++] = ftmp[i];
            }
        }
        ebuf[epos++] = upper ? 'E' : 'e';
        ebuf[epos++] = '+';
        if(exp10 >= 100) {
            ebuf[epos++] = (char)('0' + (exp10 / 100) % 10);
        }
        ebuf[epos++] = (char)('0' + (exp10 / 10) % 10);
        ebuf[epos++] = (char)('0' + (exp10 % 10));
        int pad = (width > epos) ? (width - epos) : 0;
        if(!(flags & FL_LEFT)) out_rep(o, ' ', pad);
        out_str(o, ebuf, (size_t)epos);
        if(flags & FL_LEFT) out_rep(o, ' ', pad);
        return;
    }

    uint64_t scale = 1;
    for(int i = 0; i < prec; i++) scale *= 10ULL;

    uint64_t int_part = (uint64_t)v;
    double rem = v - (double)int_part;
    if(rem < 0.0) rem = 0.0;
    uint64_t frac_part = (uint64_t)(rem * (double)scale + 0.5);
    if(frac_part >= scale) {
        frac_part -= scale;
        int_part++;
    }

    char ibuf[32];
    int ilen = 0;
    if(int_part == 0) {
        ibuf[ilen++] = '0';
    } else {
        uint64_t x = int_part;
        while(x > 0) {
            ibuf[ilen++] = (char)('0' + (x % 10));
            x /= 10;
        }
    }

    char fbuf[16];
    int flen = prec;
    if(prec > 0) {
        uint64_t f = frac_part;
        for(int i = prec - 1; i >= 0; i--) {
            fbuf[i] = (char)('0' + (f % 10));
            f /= 10;
        }
        if(is_g && !(flags & FL_ALT)) {
            while(flen > 0 && fbuf[flen - 1] == '0') flen--;
        }
    }

    bool show_dot = (flen > 0) || ((flags & FL_ALT) != 0);
    int sign_len = (neg || (flags & (FL_PLUS | FL_SPACE))) ? 1 : 0;
    int body_len = sign_len + ilen + (show_dot ? 1 : 0) + flen;
    int pad = (width > body_len) ? (width - body_len) : 0;

    if(!(flags & FL_LEFT) && !(flags & FL_ZERO)) out_rep(o, ' ', pad);
    if(neg)
        out_ch(o, '-');
    else if(flags & FL_PLUS)
        out_ch(o, '+');
    else if(flags & FL_SPACE)
        out_ch(o, ' ');

    if(!(flags & FL_LEFT) && (flags & FL_ZERO)) out_rep(o, '0', pad);
    for(int i = ilen - 1; i >= 0; i--) out_ch(o, ibuf[i]);
    if(show_dot) {
        out_ch(o, '.');
        out_str(o, fbuf, (size_t)flen);
    }
    if(flags & FL_LEFT) out_rep(o, ' ', pad);
}

int vsnprintf(char* str, size_t size, const char* format, va_list ap) {
    FmtOut o = {.buf = str, .cap = size, .pos = 0};
    va_list args;
    va_copy(args, ap);

    const char* p = format;
    while(*p) {
        if(*p != '%') {
            out_ch(&o, *p++);
            continue;
        }
        p++;
        if(*p == '%') {
            out_ch(&o, '%');
            p++;
            continue;
        }

        int flags = 0;
        for(;;) {
            if(*p == '-')
                flags |= FL_LEFT;
            else if(*p == '+')
                flags |= FL_PLUS;
            else if(*p == ' ')
                flags |= FL_SPACE;
            else if(*p == '#')
                flags |= FL_ALT;
            else if(*p == '0')
                flags |= FL_ZERO;
            else
                break;
            p++;
        }

        int width = 0;
        if(*p == '*') {
            width = va_arg(args, int);
            if(width < 0) {
                flags |= FL_LEFT;
                width = -width;
            }
            p++;
        } else {
            while(isdigit((uint8_t)*p)) {
                width = width * 10 + (*p - '0');
                p++;
            }
        }

        int prec = -1;
        if(*p == '.') {
            p++;
            prec = 0;
            if(*p == '*') {
                prec = va_arg(args, int);
                if(prec < 0) prec = -1;
                p++;
            } else {
                while(isdigit((uint8_t)*p)) {
                    prec = prec * 10 + (*p - '0');
                    p++;
                }
            }
        }

        int len_mod = LEN_NONE;
        if(p[0] == 'h' && p[1] == 'h') {
            len_mod = LEN_HH;
            p += 2;
        } else if(p[0] == 'h') {
            len_mod = LEN_H;
            p++;
        } else if(p[0] == 'l' && p[1] == 'l') {
            len_mod = LEN_LL;
            p += 2;
        } else if(p[0] == 'l') {
            len_mod = LEN_L;
            p++;
        } else if(p[0] == 'z' || p[0] == 't') {
            len_mod = LEN_Z;
            p++;
        } else if(p[0] == 'j') {
            len_mod = LEN_LL;
            p++;
        }

        char spec = *p ? *p++ : '\0';
        switch(spec) {
        case 'd':
        case 'i': {
            int64_t sval = 0;
            if(len_mod == LEN_LL)
                sval = va_arg(args, long long);
            else if(len_mod == LEN_L)
                sval = va_arg(args, long);
            else if(len_mod == LEN_Z)
                sval = (int64_t)va_arg(args, ptrdiff_t);
            else if(len_mod == LEN_H)
                sval = (short)va_arg(args, int);
            else if(len_mod == LEN_HH)
                sval = (signed char)va_arg(args, int);
            else
                sval = va_arg(args, int);
            bool neg = sval < 0;
            uint64_t uval = neg ? (uint64_t)(-(sval + 1)) + 1ULL : (uint64_t)sval;
            fmt_uint(&o, uval, neg, true, 10, false, flags, width, prec);
            break;
        }
        case 'u':
        case 'o':
        case 'x':
        case 'X': {
            uint64_t uval = 0;
            if(len_mod == LEN_LL)
                uval = va_arg(args, unsigned long long);
            else if(len_mod == LEN_L)
                uval = va_arg(args, unsigned long);
            else if(len_mod == LEN_Z)
                uval = (uint64_t)va_arg(args, size_t);
            else if(len_mod == LEN_H)
                uval = (unsigned short)va_arg(args, unsigned int);
            else if(len_mod == LEN_HH)
                uval = (unsigned char)va_arg(args, unsigned int);
            else
                uval = va_arg(args, unsigned int);
            unsigned base = (spec == 'u') ? 10 : (spec == 'o') ? 8 : 16;
            fmt_uint(&o, uval, false, false, base, spec == 'X', flags, width, prec);
            break;
        }
        case 'p': {
            uintptr_t ptr = (uintptr_t)va_arg(args, void*);
            fmt_uint(&o, (uint64_t)ptr, false, false, 16, false, flags | FL_ALT, width, prec);
            break;
        }
        case 'c': {
            char c = (char)va_arg(args, int);
            int pad = (width > 1) ? (width - 1) : 0;
            if(!(flags & FL_LEFT)) out_rep(&o, ' ', pad);
            out_ch(&o, c);
            if(flags & FL_LEFT) out_rep(&o, ' ', pad);
            break;
        }
        case 's': {
            const char* s = va_arg(args, const char*);
            if(!s) s = "(null)";
            size_t slen = (prec >= 0) ? strnlen(s, (size_t)prec) : strlen(s);
            int pad = (width > (int)slen) ? (width - (int)slen) : 0;
            if(!(flags & FL_LEFT)) out_rep(&o, ' ', pad);
            out_str(&o, s, slen);
            if(flags & FL_LEFT) out_rep(&o, ' ', pad);
            break;
        }
        case 'f':
        case 'F':
        case 'g':
        case 'G': {
            double v = va_arg(args, double);
            fmt_float(
                &o, v, flags, width, prec, (spec == 'g' || spec == 'G'), (spec == 'F' || spec == 'G'));
            break;
        }
        case 'n': {
            int* np = va_arg(args, int*);
            if(np) *np = (int)o.pos;
            break;
        }
        default:
            if(spec) out_ch(&o, spec);
            break;
        }
    }

    va_end(args);
    if(str && size > 0) {
        size_t nul_pos = (o.pos < size) ? o.pos : (size - 1);
        str[nul_pos] = '\0';
    }
    return (int)o.pos;
}

int snprintf(char* str, size_t size, const char* format, ...) {
    va_list ap;
    va_start(ap, format);
    int r = vsnprintf(str, size, format, ap);
    va_end(ap);
    return r;
}

int sprintf(char* str, const char* format, ...) {
    va_list ap;
    va_start(ap, format);
    int r = vsnprintf(str, (size_t)0x7fffffff, format, ap);
    va_end(ap);
    return r;
}

int vsprintf(char* str, const char* format, va_list ap) {
    return vsnprintf(str, (size_t)0x7fffffff, format, ap);
}

int printf(const char* format, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, format);
    int r = vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    pp_libc_puts(buf);
    return r;
}

int sscanf(const char* str, const char* format, ...) {
    va_list ap;
    va_start(ap, format);
    const char* s = str;
    const char* f = format;
    int assigned = 0;

    while(*f) {
        if(isspace((uint8_t)*f)) {
            while(isspace((uint8_t)*f)) f++;
            while(isspace((uint8_t)*s)) s++;
            continue;
        }
        if(*f != '%') {
            if(*s != *f) break;
            s++;
            f++;
            continue;
        }
        f++;
        if(*f == '%') {
            if(*s != '%') break;
            s++;
            f++;
            continue;
        }
        bool suppress = false;
        if(*f == '*') {
            suppress = true;
            f++;
        }
        int width = 0;
        while(isdigit((uint8_t)*f)) {
            width = width * 10 + (*f - '0');
            f++;
        }
        int len_mod = LEN_NONE;
        if(f[0] == 'h' && f[1] == 'h') {
            len_mod = LEN_HH;
            f += 2;
        } else if(f[0] == 'h') {
            len_mod = LEN_H;
            f++;
        } else if(f[0] == 'l' && f[1] == 'l') {
            len_mod = LEN_LL;
            f += 2;
        } else if(f[0] == 'l') {
            len_mod = LEN_L;
            f++;
        }
        char spec = *f++;
        if(spec == 'n') {
            if(!suppress) {
                int* np = va_arg(ap, int*);
                if(np) *np = (int)(s - str);
            }
            continue;
        }
        if(spec != 'c') {
            while(isspace((uint8_t)*s)) s++;
        }
        if(!*s) break;

        if(spec == 's') {
            char* dst = suppress ? NULL : va_arg(ap, char*);
            int i = 0;
            while(*s && !isspace((uint8_t)*s) && (width == 0 || i < width)) {
                if(dst) dst[i] = *s;
                s++;
                i++;
            }
            if(i == 0) break;
            if(dst) dst[i] = '\0';
            if(!suppress) assigned++;
        } else if(spec == 'c') {
            int cnt = (width > 0) ? width : 1;
            char* dst = suppress ? NULL : va_arg(ap, char*);
            int i = 0;
            while(*s && i < cnt) {
                if(dst) dst[i] = *s;
                s++;
                i++;
            }
            if(i < cnt) break;
            if(!suppress) assigned++;
        } else if(spec == 'f') {
            char* endp = NULL;
            double v = strtod(s, &endp);
            if(endp == s) break;
            s = endp;
            if(!suppress) {
                if(len_mod == LEN_L)
                    *va_arg(ap, double*) = v;
                else
                    *va_arg(ap, float*) = (float)v;
                assigned++;
            }
        } else if(spec == 'd' || spec == 'i' || spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o') {
            int base = (spec == 'x' || spec == 'X') ? 16 : (spec == 'o') ? 8 : (spec == 'i') ? 0 : 10;
            char tmpbuf[64];
            const char* parse_src = s;
            size_t adv = 0;
            if(width > 0 && width < (int)sizeof(tmpbuf)) {
                strncpy(tmpbuf, s, (size_t)width);
                tmpbuf[width] = '\0';
                parse_src = tmpbuf;
            }
            char* endp = NULL;
            if(spec == 'd' || spec == 'i') {
                long long v = strtoll(parse_src, &endp, base);
                if(endp == parse_src) break;
                adv = (size_t)(endp - parse_src);
                if(!suppress) {
                    if(len_mod == LEN_LL)
                        *va_arg(ap, long long*) = v;
                    else if(len_mod == LEN_L)
                        *va_arg(ap, long*) = (long)v;
                    else if(len_mod == LEN_H)
                        *va_arg(ap, short*) = (short)v;
                    else if(len_mod == LEN_HH)
                        *va_arg(ap, signed char*) = (signed char)v;
                    else
                        *va_arg(ap, int*) = (int)v;
                    assigned++;
                }
            } else {
                unsigned long long v = strtoull(parse_src, &endp, base);
                if(endp == parse_src) break;
                adv = (size_t)(endp - parse_src);
                if(!suppress) {
                    if(len_mod == LEN_LL)
                        *va_arg(ap, unsigned long long*) = v;
                    else if(len_mod == LEN_L)
                        *va_arg(ap, unsigned long*) = (unsigned long)v;
                    else if(len_mod == LEN_H)
                        *va_arg(ap, unsigned short*) = (unsigned short)v;
                    else if(len_mod == LEN_HH)
                        *va_arg(ap, unsigned char*) = (unsigned char)v;
                    else
                        *va_arg(ap, unsigned int*) = (unsigned int)v;
                    assigned++;
                }
            }
            s += adv;
        } else {
            break;
        }
    }

    va_end(ap);
    return assigned;
}
