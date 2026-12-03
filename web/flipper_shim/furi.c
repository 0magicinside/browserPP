#include <furi.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>

#undef furi_string_equal
#undef furi_string_cmp
#undef furi_string_set
#undef furi_string_alloc_set
#undef furi_string_cat

/* Embedded assets symbol from gen_assets/embedded_assets.c */
typedef struct {
    const char* path;
    const uint8_t* data;
    size_t size;
} EmbeddedAsset;

/* Shared Virtual CC1101 state exported for subghz shim */
typedef struct {
    uint8_t regs[64];
    uint8_t pa_table[8];
    uint32_t frequency_hz;
    uint8_t marcstate;
    float injected_freq_hz;
    float injected_rssi_dbm;
    bool injected_active;
    bool tx_active;
} PpVirtualCC1101;

PpVirtualCC1101 pp_vcc1101 = {
    .frequency_hz = 433920000U,
    .marcstate = 0x01,
    .injected_freq_hz = 433920000.0f,
    .injected_rssi_dbm = -108.0f,
    .injected_active = false,
    .tx_active = false,
};

/* Weak host hooks (can be implemented in browser_main.c or left default for worker/tests) */
__attribute__((weak)) void pp_host_speaker_event(bool start, float freq, float volume) {
    (void)start;
    (void)freq;
    (void)volume;
}

__attribute__((weak)) void pp_host_log(FuriLogLevel level, const char* tag, const char* msg) {
    (void)level;
    (void)tag;
    (void)msg;
}

__attribute__((weak)) uint64_t pp_host_get_unix_ms(void) {
    return 1700000000000ULL;
}

__attribute__((weak)) void pp_host_on_crash(const char* msg) {
    (void)msg;
}

static PpLogHook g_log_hook = NULL;

void pp_furi_set_log_hook(PpLogHook hook) {
    g_log_hook = hook;
}

void furi_log_print_format(FuriLogLevel level, const char* tag, const char* format, ...) {
    char buf[384];
    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    if(g_log_hook) g_log_hook(level, tag ? tag : "", buf);
    pp_host_log(level, tag ? tag : "", buf);
}

void furi_crash(const char* message) {
    pp_host_log(FuriLogLevelError, "CRASH", message ? message : "furi_crash");
    pp_host_on_crash(message ? message : "furi_crash");
    __builtin_trap();
}

/* ---------------- Time & Ticks ---------------- */

static uint32_t g_tick_ms = 1;

uint32_t furi_get_tick(void) {
    return g_tick_ms;
}

uint32_t furi_kernel_get_tick_frequency(void) {
    return 1000U;
}

void pp_furi_advance_tick(uint32_t now_ms) {
    if(now_ms >= g_tick_ms) {
        g_tick_ms = now_ms;
    }
}

void furi_delay_ms(uint32_t milliseconds) {
    g_tick_ms += milliseconds;
}

void furi_delay_tick(uint32_t ticks) {
    g_tick_ms += ticks;
}

void furi_delay_us(uint32_t microseconds) {
    if(microseconds >= 1000U) {
        g_tick_ms += microseconds / 1000U;
    }
}

uint32_t furi_ms_to_ticks(uint32_t milliseconds) {
    return milliseconds;
}

size_t memmgr_get_free_heap(void) {
    return pp_libc_heap_free();
}

/* ---------------- FuriString ---------------- */

static void fstr_grow(FuriString* s, size_t needed) {
    if(needed + 1 <= s->cap) return;
    size_t ncap = s->cap ? s->cap * 2 : 32;
    while(ncap < needed + 1) ncap *= 2;
    char* nd = (char*)realloc(s->data, ncap);
    if(nd) {
        s->data = nd;
        s->cap = ncap;
    }
}

FuriString* furi_string_alloc(void) {
    FuriString* s = (FuriString*)malloc(sizeof(FuriString));
    if(!s) return NULL;
    s->cap = 32;
    s->size = 0;
    s->data = (char*)malloc(s->cap);
    if(!s->data) {
        free(s);
        return NULL;
    }
    s->data[0] = '\0';
    return s;
}

FuriString* furi_string_alloc_set(const FuriString* str) {
    FuriString* s = furi_string_alloc();
    if(s && str) furi_string_set(s, str);
    return s;
}

FuriString* furi_string_alloc_set_str(const char* cstr) {
    FuriString* s = furi_string_alloc();
    if(s && cstr) furi_string_set_str(s, cstr);
    return s;
}

FuriString* furi_string_alloc_printf(const char* format, ...) {
    FuriString* s = furi_string_alloc();
    if(!s) return NULL;
    va_list ap;
    va_start(ap, format);
    furi_string_vprintf(s, format, ap);
    va_end(ap);
    return s;
}

void furi_string_free(FuriString* str) {
    if(!str) return;
    free(str->data);
    free(str);
}

void furi_string_reset(FuriString* str) {
    if(!str) return;
    str->size = 0;
    if(str->data) str->data[0] = '\0';
}

void furi_string_reserve(FuriString* str, size_t size) {
    if(!str) return;
    fstr_grow(str, size);
}

size_t furi_string_size(const FuriString* str) {
    return str ? str->size : 0;
}

size_t furi_string_utf8_length(const FuriString* str) {
    if(!str || !str->data) return 0;
    size_t count = 0;
    const uint8_t* p = (const uint8_t*)str->data;
    for(size_t i = 0; i < str->size; i++) {
        if((p[i] & 0xC0U) != 0x80U) count++;
    }
    return count;
}

bool furi_string_empty(const FuriString* str) {
    return !str || str->size == 0;
}

const char* furi_string_get_cstr(const FuriString* str) {
    return (str && str->data) ? str->data : "";
}

char furi_string_get_char(const FuriString* str, size_t index) {
    if(!str || index >= str->size) return '\0';
    return str->data[index];
}

void furi_string_set(FuriString* str, const FuriString* src) {
    if(!str || !src || str == src) return;
    furi_string_set_strn(str, src->data ? src->data : "", src->size);
}

void furi_string_set_str(FuriString* str, const char* cstr) {
    if(!str) return;
    if(!cstr) {
        furi_string_reset(str);
        return;
    }
    furi_string_set_strn(str, cstr, strlen(cstr));
}

void furi_string_set_strn(FuriString* str, const char* cstr, size_t len) {
    if(!str) return;
    if(!cstr || len == 0) {
        furi_string_reset(str);
        return;
    }
    fstr_grow(str, len);
    if(str->cap > len) {
        memmove(str->data, cstr, len);
        str->size = len;
        str->data[len] = '\0';
    }
}

void furi_string_move(FuriString* dst, FuriString* src) {
    if(!dst || !src || dst == src) return;
    free(dst->data);
    dst->data = src->data;
    dst->size = src->size;
    dst->cap = src->cap;
    free(src);
}

void furi_string_cat(FuriString* str, const FuriString* src) {
    if(!str || !src || !src->size) return;
    if(str == src) {
        FuriString* tmp = furi_string_alloc_set(src);
        furi_string_cat(str, tmp);
        furi_string_free(tmp);
        return;
    }
    fstr_grow(str, str->size + src->size);
    if(str->cap > str->size + src->size) {
        memcpy(str->data + str->size, src->data, src->size);
        str->size += src->size;
        str->data[str->size] = '\0';
    }
}

void furi_string_cat_str(FuriString* str, const char* cstr) {
    if(!str || !cstr) return;
    size_t add = strlen(cstr);
    if(add == 0) return;
    /* Handle aliasing if cstr points inside str->data */
    if(cstr >= str->data && cstr <= str->data + str->size) {
        FuriString* tmp = furi_string_alloc_set_str(cstr);
        furi_string_cat(str, tmp);
        furi_string_free(tmp);
        return;
    }
    fstr_grow(str, str->size + add);
    if(str->cap > str->size + add) {
        memcpy(str->data + str->size, cstr, add);
        str->size += add;
        str->data[str->size] = '\0';
    }
}

void furi_string_push_back(FuriString* str, char c) {
    if(!str) return;
    fstr_grow(str, str->size + 1);
    if(str->cap > str->size + 1) {
        str->data[str->size++] = c;
        str->data[str->size] = '\0';
    }
}

int furi_string_vprintf(FuriString* str, const char* format, va_list args) {
    if(!str || !format) return -1;
    va_list ap1;
    va_copy(ap1, args);
    int n = vsnprintf(NULL, 0, format, ap1);
    va_end(ap1);
    if(n < 0) return n;
    fstr_grow(str, (size_t)n);
    if(!str->data || str->cap == 0) return -1;
    vsnprintf(str->data, str->cap, format, args);
    str->size = ((size_t)n < str->cap) ? (size_t)n : (str->cap - 1U);
    return n;
}

int furi_string_printf(FuriString* str, const char* format, ...) {
    va_list ap;
    va_start(ap, format);
    int r = furi_string_vprintf(str, format, ap);
    va_end(ap);
    return r;
}

int furi_string_cat_vprintf(FuriString* str, const char* format, va_list args) {
    if(!str || !format) return -1;
    va_list ap1;
    va_copy(ap1, args);
    int n = vsnprintf(NULL, 0, format, ap1);
    va_end(ap1);
    if(n < 0) return n;
    size_t old_len = str->size;
    fstr_grow(str, old_len + (size_t)n);
    if(!str->data || str->cap <= old_len) return -1;
    size_t avail = str->cap - old_len;
    vsnprintf(str->data + old_len, avail, format, args);
    size_t written = ((size_t)n < avail) ? (size_t)n : (avail - 1U);
    str->size = old_len + written;
    return n;
}

int furi_string_cat_printf(FuriString* str, const char* format, ...) {
    va_list ap;
    va_start(ap, format);
    int r = furi_string_cat_vprintf(str, format, ap);
    va_end(ap);
    return r;
}

int furi_string_cmp(const FuriString* a, const FuriString* b) {
    return strcmp(furi_string_get_cstr(a), furi_string_get_cstr(b));
}

int furi_string_cmp_str(const FuriString* a, const char* b) {
    return strcmp(furi_string_get_cstr(a), b ? b : "");
}

bool furi_string_equal(const FuriString* a, const FuriString* b) {
    return furi_string_cmp(a, b) == 0;
}

bool furi_string_equal_str(const FuriString* a, const char* b) {
    return furi_string_cmp_str(a, b) == 0;
}

bool furi_string_start_with_str(const FuriString* str, const char* prefix) {
    if(!str || !prefix) return false;
    size_t plen = strlen(prefix);
    if(str->size < plen) return false;
    return strncmp(furi_string_get_cstr(str), prefix, plen) == 0;
}

bool furi_string_end_with_str(const FuriString* str, const char* suffix) {
    if(!str || !suffix) return false;
    size_t slen = strlen(suffix);
    if(str->size < slen) return false;
    return strcmp(furi_string_get_cstr(str) + str->size - slen, suffix) == 0;
}

void furi_string_replace_all(FuriString* str, const char* old_str, const char* new_str) {
    if(!str || !old_str || !*old_str || !new_str) return;
    size_t olen = strlen(old_str);
    const char* cur = furi_string_get_cstr(str);
    if(!strstr(cur, old_str)) return;
    FuriString* out = furi_string_alloc();
    const char* p = cur;
    for(;;) {
        const char* match = strstr(p, old_str);
        if(!match) {
            furi_string_cat_str(out, p);
            break;
        }
        size_t chunk = (size_t)(match - p);
        for(size_t i = 0; i < chunk; i++) furi_string_push_back(out, p[i]);
        furi_string_cat_str(out, new_str);
        p = match + olen;
    }
    furi_string_set(str, out);
    furi_string_free(out);
}

void furi_string_left(FuriString* str, size_t size) {
    if(!str) return;
    if(size < str->size) {
        str->size = size;
        str->data[size] = '\0';
    }
}

void furi_string_right(FuriString* str, size_t from) {
    if(!str) return;
    if(from >= str->size) {
        furi_string_reset(str);
        return;
    }
    size_t nlen = str->size - from;
    memmove(str->data, str->data + from, nlen);
    str->size = nlen;
    str->data[nlen] = '\0';
}

void furi_string_mid(FuriString* str, size_t from, size_t size) {
    if(!str) return;
    if(from >= str->size) {
        furi_string_reset(str);
        return;
    }
    size_t avail = str->size - from;
    if(size > avail) size = avail;
    memmove(str->data, str->data + from, size);
    str->size = size;
    str->data[size] = '\0';
}

void furi_string_trim(FuriString* str, const char* chars) {
    if(!str || str->size == 0) return;
    if(!chars) chars = " \n\r\t";
    size_t start = 0;
    while(start < str->size && strchr(chars, str->data[start])) start++;
    size_t end = str->size;
    while(end > start && strchr(chars, str->data[end - 1])) end--;
    size_t nlen = end - start;
    if(start > 0 && nlen > 0) memmove(str->data, str->data + start, nlen);
    str->size = nlen;
    str->data[nlen] = '\0';
}

size_t furi_string_search_char(const FuriString* str, char c, size_t start) {
    if(!str || start >= str->size) return FURI_STRING_FAILURE;
    for(size_t i = start; i < str->size; i++) {
        if(str->data[i] == c) return i;
    }
    return FURI_STRING_FAILURE;
}

size_t furi_string_search_rchar(const FuriString* str, char c, size_t start) {
    if(!str || str->size == 0) return FURI_STRING_FAILURE;
    size_t pos = (start >= str->size) ? (str->size - 1) : start;
    for(;;) {
        if(str->data[pos] == c) return pos;
        if(pos == 0) break;
        pos--;
    }
    return FURI_STRING_FAILURE;
}

size_t furi_string_search_str(const FuriString* str, const char* needle, size_t start) {
    if(!str || !needle || start >= str->size) return FURI_STRING_FAILURE;
    const char* found = strstr(str->data + start, needle);
    if(!found) return FURI_STRING_FAILURE;
    return (size_t)(found - str->data);
}

/* ---------------- Records ---------------- */

#define MAX_RECORDS 32
typedef struct {
    char* name;
    void* data;
    bool used;
} RecordEntry;

static RecordEntry g_records[MAX_RECORDS];

__attribute__((weak)) void* pp_gui_get_record(void) {
    return NULL;
}
__attribute__((weak)) void* pp_dialogs_get_record(void) {
    return NULL;
}
__attribute__((weak)) void* pp_notification_get_record(void) {
    return NULL;
}

extern void* pp_vfs_get_storage_record(void);

void furi_record_create(const char* name, void* data) {
    if(!name) return;
    for(int i = 0; i < MAX_RECORDS; i++) {
        if(g_records[i].used && strcmp(g_records[i].name, name) == 0) {
            g_records[i].data = data;
            return;
        }
    }
    for(int i = 0; i < MAX_RECORDS; i++) {
        if(!g_records[i].used) {
            g_records[i].used = true;
            g_records[i].name = strdup(name);
            g_records[i].data = data;
            return;
        }
    }
}

void furi_record_destroy(const char* name) {
    if(!name) return;
    for(int i = 0; i < MAX_RECORDS; i++) {
        if(g_records[i].used && strcmp(g_records[i].name, name) == 0) {
            free(g_records[i].name);
            g_records[i].used = false;
            g_records[i].data = NULL;
            return;
        }
    }
}

bool furi_record_exists(const char* name) {
    if(!name) return false;
    for(int i = 0; i < MAX_RECORDS; i++) {
        if(g_records[i].used && strcmp(g_records[i].name, name) == 0) return true;
    }
    return false;
}

void* furi_record_open(const char* name) {
    if(!name) return NULL;
    for(int i = 0; i < MAX_RECORDS; i++) {
        if(g_records[i].used && strcmp(g_records[i].name, name) == 0) {
            return g_records[i].data;
        }
    }
    void* lazy = NULL;
    if(strcmp(name, "gui") == 0)
        lazy = pp_gui_get_record();
    else if(strcmp(name, "storage") == 0)
        lazy = pp_vfs_get_storage_record();
    else if(strcmp(name, "dialogs") == 0)
        lazy = pp_dialogs_get_record();
    else if(strcmp(name, "notification") == 0)
        lazy = pp_notification_get_record();
    if(lazy) {
        furi_record_create(name, lazy);
    }
    return lazy;
}

void furi_record_close(const char* name) {
    (void)name;
}

/* ---------------- Timers ---------------- */

struct FuriTimer {
    FuriTimerCallback func;
    FuriTimerType type;
    void* context;
    uint32_t interval;
    uint32_t next_fire;
    bool running;
    struct FuriTimer* next;
};

static FuriTimer* g_timer_list = NULL;

FuriTimer* furi_timer_alloc(FuriTimerCallback func, FuriTimerType type, void* context) {
    FuriTimer* t = (FuriTimer*)calloc(1, sizeof(FuriTimer));
    if(!t) return NULL;
    t->func = func;
    t->type = type;
    t->context = context;
    t->next = g_timer_list;
    g_timer_list = t;
    return t;
}

void furi_timer_free(FuriTimer* instance) {
    if(!instance) return;
    FuriTimer** cur = &g_timer_list;
    while(*cur) {
        if(*cur == instance) {
            *cur = instance->next;
            break;
        }
        cur = &(*cur)->next;
    }
    free(instance);
}

FuriStatus furi_timer_start(FuriTimer* instance, uint32_t ticks) {
    if(!instance) return FuriStatusErrorParameter;
    instance->interval = ticks ? ticks : 1;
    instance->next_fire = g_tick_ms + instance->interval;
    instance->running = true;
    return FuriStatusOk;
}

FuriStatus furi_timer_stop(FuriTimer* instance) {
    if(!instance) return FuriStatusErrorParameter;
    instance->running = false;
    return FuriStatusOk;
}

uint32_t furi_timer_is_running(FuriTimer* instance) {
    return (instance && instance->running) ? 1U : 0U;
}

void furi_timer_pending_callback(FuriTimer* instance) {
    if(instance && instance->func) instance->func(instance->context);
}

void pp_furi_process_timers(uint32_t now_ms) {
    g_tick_ms = now_ms;
    /* Iterate carefully in case callback allocates/stops/frees timers */
    FuriTimer* t = g_timer_list;
    int guard = 0;
    while(t && guard++ < 256) {
        FuriTimer* nxt = t->next;
        if(t->running && (int32_t)(now_ms - t->next_fire) >= 0) {
            if(t->type == FuriTimerTypePeriodic) {
                t->next_fire = now_ms + t->interval;
            } else {
                t->running = false;
            }
            if(t->func) t->func(t->context);
        }
        t = nxt;
    }
}

/* ---------------- Mutex & Thread ---------------- */

struct FuriMutex {
    FuriMutexType type;
    int locked;
};

FuriMutex* furi_mutex_alloc(FuriMutexType type) {
    FuriMutex* m = (FuriMutex*)calloc(1, sizeof(FuriMutex));
    if(m) m->type = type;
    return m;
}

void furi_mutex_free(FuriMutex* instance) {
    free(instance);
}

FuriStatus furi_mutex_acquire(FuriMutex* instance, uint32_t timeout) {
    (void)timeout;
    if(!instance) return FuriStatusErrorParameter;
    instance->locked++;
    return FuriStatusOk;
}

FuriStatus furi_mutex_release(FuriMutex* instance) {
    if(!instance) return FuriStatusErrorParameter;
    if(instance->locked > 0) instance->locked--;
    return FuriStatusOk;
}

struct FuriThread {
    char* name;
    uint32_t stack_size;
    FuriThreadCallback callback;
    void* context;
    FuriThreadPriority priority;
    int32_t ret;
    bool running;
};

FuriThread* furi_thread_alloc(void) {
    return (FuriThread*)calloc(1, sizeof(FuriThread));
}

FuriThread* furi_thread_alloc_ex(
    const char* name,
    uint32_t stack_size,
    FuriThreadCallback callback,
    void* context) {
    FuriThread* th = furi_thread_alloc();
    if(!th) return NULL;
    th->name = name ? strdup(name) : NULL;
    th->stack_size = stack_size;
    th->callback = callback;
    th->context = context;
    return th;
}

void furi_thread_free(FuriThread* thread) {
    if(!thread) return;
    free(thread->name);
    free(thread);
}

void furi_thread_set_name(FuriThread* thread, const char* name) {
    if(!thread) return;
    free(thread->name);
    thread->name = name ? strdup(name) : NULL;
}

void furi_thread_set_stack_size(FuriThread* thread, uint32_t stack_size) {
    if(thread) thread->stack_size = stack_size;
}

void furi_thread_set_callback(FuriThread* thread, FuriThreadCallback callback) {
    if(thread) thread->callback = callback;
}

void furi_thread_set_context(FuriThread* thread, void* context) {
    if(thread) thread->context = context;
}

void furi_thread_set_priority(FuriThread* thread, FuriThreadPriority priority) {
    if(thread) thread->priority = priority;
}

void furi_thread_start(FuriThread* thread) {
    if(!thread) return;
    thread->running = true;
}

bool furi_thread_join(FuriThread* thread) {
    if(!thread) return false;
    thread->running = false;
    return true;
}

int32_t furi_thread_get_return_code(const FuriThread* thread) {
    return thread ? thread->ret : 0;
}

void furi_thread_yield(void) {
}

/* ---------------- HAL Implementation ---------------- */

const GpioPin gpio_speaker = {.id = 1};
const GpioPin gpio_cc1101_g0 = {.id = 2};
const FuriHalSpiBusHandle furi_hal_spi_bus_handle_subghz = {.id = 1, .miso = &gpio_cc1101_g0};

static bool g_otg_enabled = false;
static bool g_speaker_mine = false;
static uint32_t g_spi_rx_idx = 0;

void furi_hal_cortex_delay_us(uint32_t microseconds) {
    furi_delay_us(microseconds);
}

FuriHalCortexTimer furi_hal_cortex_timer_get(uint32_t timeout_us) {
    FuriHalCortexTimer t = {.start = g_tick_ms, .value = (timeout_us + 999U) / 1000U};
    if(t.value == 0) t.value = 1;
    return t;
}

bool furi_hal_cortex_timer_is_expired(FuriHalCortexTimer timer) {
    return (int32_t)(g_tick_ms - (timer.start + timer.value)) >= 0;
}

bool furi_hal_gpio_read(const GpioPin* pin) {
    (void)pin;
    return false;
}

void furi_hal_gpio_write(const GpioPin* pin, bool state) {
    (void)pin;
    (void)state;
}

void furi_hal_rtc_get_datetime(DateTime* datetime) {
    if(!datetime) return;
    uint64_t ms = pp_host_get_unix_ms();
    int64_t z = (int64_t)(ms / 1000ULL);
    int64_t days = z / 86400;
    int64_t rem = z % 86400;
    if(rem < 0) {
        rem += 86400;
        days--;
    }
    datetime->hour = (uint8_t)(rem / 3600);
    datetime->minute = (uint8_t)((rem % 3600) / 60);
    datetime->second = (uint8_t)(rem % 60);

    int64_t wd = (days + 4) % 7;
    if(wd < 0) wd += 7;
    datetime->weekday = (uint8_t)(wd == 0 ? 7 : wd);

    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    int64_t doe = days - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);

    datetime->year = (uint16_t)y;
    datetime->month = (uint8_t)m;
    datetime->day = (uint8_t)d;
}

bool furi_hal_power_is_otg_enabled(void) {
    return g_otg_enabled;
}
void furi_hal_power_enable_otg(void) {
    g_otg_enabled = true;
}
void furi_hal_power_disable_otg(void) {
    g_otg_enabled = false;
}
void furi_hal_power_suppress_charge_enter(void) {
}
void furi_hal_power_suppress_charge_exit(void) {
}

bool furi_hal_speaker_acquire(uint32_t timeout) {
    (void)timeout;
    g_speaker_mine = true;
    return true;
}
void furi_hal_speaker_release(void) {
    if(g_speaker_mine) {
        pp_host_speaker_event(false, 0.0f, 0.0f);
        g_speaker_mine = false;
    }
}
bool furi_hal_speaker_is_mine(void) {
    return g_speaker_mine;
}
void furi_hal_speaker_start(float frequency, float volume) {
    if(g_speaker_mine) pp_host_speaker_event(true, frequency, volume);
}
void furi_hal_speaker_stop(void) {
    if(g_speaker_mine) pp_host_speaker_event(false, 0.0f, 0.0f);
}

static void vcc1101_update_freq_from_regs(void) {
    uint32_t freq_reg = ((uint32_t)pp_vcc1101.regs[0x0D] << 16) |
                        ((uint32_t)pp_vcc1101.regs[0x0E] << 8) |
                        (uint32_t)pp_vcc1101.regs[0x0F];
    if(freq_reg > 0) {
        uint64_t hz = ((uint64_t)freq_reg * 26000000ULL) >> 16;
        pp_vcc1101.frequency_hz = (uint32_t)hz;
    }
}

static float g_hw_rssi_dbm = -108.0f;
static bool g_hw_rssi_active = false;

void pp_vrf_set_hw_rssi(float rssi_dbm, bool active) {
    g_hw_rssi_dbm = rssi_dbm;
    g_hw_rssi_active = active;
}

bool pp_vrf_get_hw_rssi(float* out_dbm) {
    if(out_dbm) *out_dbm = g_hw_rssi_dbm;
    return g_hw_rssi_active;
}

static float vcc1101_compute_rssi(void) {
    if(g_hw_rssi_active && !pp_vcc1101.injected_active) {
        return g_hw_rssi_dbm;
    }
    float rssi = -108.0f;
    if(pp_vcc1101.injected_active) {
        float diff = fabsf((float)pp_vcc1101.frequency_hz - pp_vcc1101.injected_freq_hz);
        if(diff < 250000.0f) {
            /* Realistic CC1101 IF filter roll-off curve around carrier */
            float atten = (diff / 250000.0f) * 55.0f;
            float sig = pp_vcc1101.injected_rssi_dbm - atten;
            if(sig > rssi) rssi = sig;
        }
    }
    /* Tiny +/- 1.5 dBm thermal jitter so UI waterfall/bar looks alive */
    g_spi_rx_idx++;
    float jitter = (float)((int)(g_spi_rx_idx % 5) - 2) * 0.5f;
    return rssi + jitter;
}

static uint8_t vcc1101_rssi_to_reg(float dbm) {
    int raw = (int)((dbm + 74.0f) * 2.0f);
    return (uint8_t)(raw & 0xFF);
}

void furi_hal_spi_acquire(const FuriHalSpiBusHandle* handle) {
    (void)handle;
}

void furi_hal_spi_release(const FuriHalSpiBusHandle* handle) {
    (void)handle;
}

bool furi_hal_spi_bus_trx(
    const FuriHalSpiBusHandle* handle,
    const uint8_t* tx_buffer,
    uint8_t* rx_buffer,
    size_t size,
    uint32_t timeout_ms) {
    (void)handle;
    (void)timeout_ms;
    if(!tx_buffer || size == 0) return false;

    uint8_t hdr = tx_buffer[0];
    uint8_t addr = hdr & 0x3F;
    bool is_read = (hdr & 0x80) != 0;
    bool is_burst = (hdr & 0x40) != 0;

    if(rx_buffer) rx_buffer[0] = (pp_vcc1101.marcstate == 0x0D) ? 0x10 : 0x00;

    if(size == 1 && addr >= 0x30 && addr <= 0x3D) {
        /* Command strobe */
        if(addr == 0x30) { /* SRES */
            memset(pp_vcc1101.regs, 0, sizeof(pp_vcc1101.regs));
            pp_vcc1101.marcstate = 0x01;
        } else if(addr == 0x34) { /* SRX */
            pp_vcc1101.marcstate = 0x0D;
        } else if(addr == 0x35) { /* STX */
            pp_vcc1101.marcstate = 0x13;
        } else if(addr == 0x36) { /* SIDLE */
            pp_vcc1101.marcstate = 0x01;
        } else if(addr == 0x39) { /* SPWD */
            pp_vcc1101.marcstate = 0x00;
        }
        return true;
    }

    if(is_read && is_burst && addr >= 0x30) {
        /* Status register read (e.g. PARTNUM=0x30->0x00, VERSION=0x31->0x14, RSSI=0x34, MARCSTATE=0x35) */
        uint8_t val = 0;
        if(addr == 0x30)
            val = 0x00;
        else if(addr == 0x31)
            val = 0x14;
        else if(addr == 0x34)
            val = vcc1101_rssi_to_reg(vcc1101_compute_rssi());
        else if(addr == 0x35)
            val = pp_vcc1101.marcstate;
        else
            val = pp_vcc1101.regs[addr];
        for(size_t i = 1; i < size; i++) {
            if(rx_buffer) rx_buffer[i] = val;
        }
        return true;
    }

    if(is_read) {
        for(size_t i = 1; i < size; i++) {
            uint8_t r = is_burst ? (uint8_t)((addr + (i - 1)) & 0x3F) : addr;
            if(rx_buffer) {
                if(addr == 0x3E) {
                    rx_buffer[i] = pp_vcc1101.pa_table[(i - 1) & 7];
                } else {
                    rx_buffer[i] = pp_vcc1101.regs[r];
                }
            }
        }
        return true;
    }

    /* Write register(s) */
    for(size_t i = 1; i < size; i++) {
        if(addr == 0x3E) {
            pp_vcc1101.pa_table[(i - 1) & 7] = tx_buffer[i];
        } else {
            uint8_t r = is_burst ? (uint8_t)((addr + (i - 1)) & 0x3F) : addr;
            pp_vcc1101.regs[r] = tx_buffer[i];
        }
        if(rx_buffer) rx_buffer[i] = 0x00;
    }
    if(addr == 0x0D || addr == 0x0E || addr == 0x0F || (is_burst && addr < 0x0D && addr + size > 0x0D)) {
        vcc1101_update_freq_from_regs();
    }
    return true;
}

void furi_hal_subghz_reset(void) {
    memset(pp_vcc1101.regs, 0, sizeof(pp_vcc1101.regs));
    pp_vcc1101.marcstate = 0x01;
}

void furi_hal_subghz_idle(void) {
    pp_vcc1101.marcstate = 0x01;
}

void furi_hal_subghz_sleep(void) {
    pp_vcc1101.marcstate = 0x00;
}

void furi_hal_subghz_set_path(FuriHalSubGhzPath path) {
    (void)path;
}

bool furi_hal_subghz_is_frequency_valid(uint32_t value) {
    return (value >= 300000000U && value <= 348000000U) ||
           (value >= 387000000U && value <= 464000000U) ||
           (value >= 779000000U && value <= 928000000U);
}

float furi_hal_subghz_get_rssi(void) {
    return vcc1101_compute_rssi();
}

uint32_t furi_hal_subghz_set_frequency(uint32_t value) {
    pp_vcc1101.frequency_hz = value;
    uint64_t reg = ((uint64_t)value << 16) / 26000000ULL;
    pp_vcc1101.regs[0x0D] = (uint8_t)((reg >> 16) & 0xFF);
    pp_vcc1101.regs[0x0E] = (uint8_t)((reg >> 8) & 0xFF);
    pp_vcc1101.regs[0x0F] = (uint8_t)(reg & 0xFF);
    return value;
}

void furi_hal_subghz_set_frequency_and_path(uint32_t value) {
    furi_hal_subghz_set_frequency(value);
}
