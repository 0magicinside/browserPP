#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <core/record.h>
#include <core/string.h>
#include <furi_hal.h>
#include <storage/storage.h>
#include <flipper_format/flipper_format.h>

typedef struct FlipperApplication FlipperApplication;

#ifndef UNUSED
#define UNUSED(X) (void)(X)
#endif

#ifndef COUNT_OF
#define COUNT_OF(x) (sizeof(x) / sizeof((x)[0]))
#endif

#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif

#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif

#ifndef ABS
#define ABS(x) ((x) < 0 ? -(x) : (x))
#endif

#ifndef CLAMP
#define CLAMP(x, upper, lower) (MIN(upper, MAX(x, lower)))
#endif

#ifndef bit_read
#define bit_read(value, bit) (((value) >> (bit)) & 0x01U)
#define bit_set(value, bit) ((value) |= (1ULL << (bit)))
#define bit_clear(value, bit) ((value) &= ~(1ULL << (bit)))
#define bit_write(value, bit, bitvalue) \
    ((bitvalue) ? bit_set((value), (bit)) : bit_clear((value), (bit)))
#define bit_toggle(value, bit) ((value) ^= (1ULL << (bit)))
#endif

#define FuriWaitForever 0xFFFFFFFFU

typedef enum {
    FuriStatusOk = 0,
    FuriStatusError = -1,
    FuriStatusErrorTimeout = -2,
    FuriStatusErrorResource = -3,
    FuriStatusErrorParameter = -4,
    FuriStatusErrorNoMemory = -5,
    FuriStatusErrorISR = -6,
} FuriStatus;

typedef enum {
    FuriLogLevelNone = 0,
    FuriLogLevelError = 1,
    FuriLogLevelWarn = 2,
    FuriLogLevelInfo = 3,
    FuriLogLevelDebug = 4,
    FuriLogLevelTrace = 5,
} FuriLogLevel;

void furi_log_print_format(FuriLogLevel level, const char* tag, const char* format, ...);

#define FURI_LOG_E(tag, fmt, ...) furi_log_print_format(FuriLogLevelError, tag, fmt, ##__VA_ARGS__)
#define FURI_LOG_W(tag, fmt, ...) furi_log_print_format(FuriLogLevelWarn, tag, fmt, ##__VA_ARGS__)
#define FURI_LOG_I(tag, fmt, ...) furi_log_print_format(FuriLogLevelInfo, tag, fmt, ##__VA_ARGS__)
#define FURI_LOG_D(tag, fmt, ...) furi_log_print_format(FuriLogLevelDebug, tag, fmt, ##__VA_ARGS__)
#define FURI_LOG_T(tag, fmt, ...) furi_log_print_format(FuriLogLevelTrace, tag, fmt, ##__VA_ARGS__)

void furi_crash(const char* message);

#define furi_check(expr)                     \
    do {                                     \
        if(!(expr)) {                        \
            furi_crash("furi_check failed"); \
        }                                    \
    } while(0)

#define furi_assert(expr)                     \
    do {                                      \
        if(!(expr)) {                         \
            furi_crash("furi_assert failed"); \
        }                                     \
    } while(0)

/* Time / Ticks */
uint32_t furi_get_tick(void);
uint32_t furi_kernel_get_tick_frequency(void);
void furi_delay_ms(uint32_t milliseconds);
void furi_delay_tick(uint32_t ticks);
void furi_delay_us(uint32_t microseconds);
uint32_t furi_ms_to_ticks(uint32_t milliseconds);

/* Memory */
size_t memmgr_get_free_heap(void);

/* Timer */
typedef struct FuriTimer FuriTimer;
typedef void (*FuriTimerCallback)(void* context);
typedef enum {
    FuriTimerTypeOnce = 0,
    FuriTimerTypePeriodic = 1,
} FuriTimerType;

FuriTimer* furi_timer_alloc(FuriTimerCallback func, FuriTimerType type, void* context);
void furi_timer_free(FuriTimer* instance);
FuriStatus furi_timer_start(FuriTimer* instance, uint32_t ticks);
FuriStatus furi_timer_stop(FuriTimer* instance);
uint32_t furi_timer_is_running(FuriTimer* instance);
void furi_timer_pending_callback(FuriTimer* instance);

/* Internal tick dispatcher called from browser main loop */
void pp_furi_process_timers(uint32_t now_ms);
void pp_furi_advance_tick(uint32_t now_ms);

/* Mutex */
typedef struct FuriMutex FuriMutex;
typedef enum {
    FuriMutexTypeNormal = 0,
    FuriMutexTypeRecursive = 1,
} FuriMutexType;

FuriMutex* furi_mutex_alloc(FuriMutexType type);
void furi_mutex_free(FuriMutex* instance);
FuriStatus furi_mutex_acquire(FuriMutex* instance, uint32_t timeout);
FuriStatus furi_mutex_release(FuriMutex* instance);

/* Thread */
typedef struct FuriThread FuriThread;
typedef int32_t (*FuriThreadCallback)(void* context);
typedef enum {
    FuriThreadPriorityIdle = 1,
    FuriThreadPriorityLowest = 8,
    FuriThreadPriorityLow = 16,
    FuriThreadPriorityNormal = 24,
    FuriThreadPriorityHigh = 32,
    FuriThreadPriorityHighest = 40,
} FuriThreadPriority;

FuriThread* furi_thread_alloc(void);
FuriThread* furi_thread_alloc_ex(
    const char* name,
    uint32_t stack_size,
    FuriThreadCallback callback,
    void* context);
void furi_thread_free(FuriThread* thread);
void furi_thread_set_name(FuriThread* thread, const char* name);
void furi_thread_set_stack_size(FuriThread* thread, uint32_t stack_size);
void furi_thread_set_callback(FuriThread* thread, FuriThreadCallback callback);
void furi_thread_set_context(FuriThread* thread, void* context);
void furi_thread_set_priority(FuriThread* thread, FuriThreadPriority priority);
void furi_thread_start(FuriThread* thread);
bool furi_thread_join(FuriThread* thread);
int32_t furi_thread_get_return_code(const FuriThread* thread);
void furi_thread_yield(void);

/* Host log callback setter */
typedef void (*PpLogHook)(FuriLogLevel level, const char* tag, const char* message);
void pp_furi_set_log_hook(PpLogHook hook);
