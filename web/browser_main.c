#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "protopirate_app_i.h"
#include "protopirate_history.h"
#include "helpers/protopirate_txrx.h"
#include "helpers/protopirate_storage.h"
#include "helpers/protopirate_plugins.h"
#include "helpers/protopirate_protocol_plugin_host.h"
#include "protocols/protocol_items.h"
#include "protocols/bruteforce_types.h"
#include "protocols/renault_v1.h"
#include "protocols/keys.h"
#include "protocols/vag.h"

#include <dialogs/dialogs.h>
#include <furi.h>
#include <gui/gui.h>
#include <gui/modules/text_input.h>
#include <gui/view_dispatcher.h>
#include <lib/flipper_application/flipper_application.h>
#include <lib/subghz/devices/devices.h>
#include <lib/subghz/environment.h>
#include <lib/subghz/subghz_keystore.h>
#include <lib/subghz/transmitter.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

/* Defined in flipper_shim/furi.c & flipper_shim/lib/subghz/subghz_core.c */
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

extern PpVirtualCC1101 pp_vcc1101;
extern ProtoPirateApp* protopirate_app_alloc(void);
extern void protopirate_app_free(ProtoPirateApp* app);

/* ---------------- App Global State ---------------- */

static ProtoPirateApp* g_app = NULL;
static uint64_t g_unix_ms_base = 1700000000000ULL;
static uint32_t g_cur_now_ms = 0;
static uint32_t g_input_seq = 0;

/* Log ring buffer */
#define LOG_BUF_CAP 8192
static char g_log_buf[LOG_BUF_CAP];
static size_t g_log_len = 0;

/* Speaker / Tone state snapshot */
typedef struct {
    bool speaker_active;
    float speaker_freq_hz;
    float speaker_volume;
    float notify_tone_freq;
    uint32_t notify_tone_seq;
} PpAudioSnapshot;

static PpAudioSnapshot g_audio = {0};

/* Bruteforce Worker Mailbox */
static uint32_t g_bf_job_seq = 0;
static uint32_t g_bf_pending_kind = 0; /* 0=none, 1=PSA, 2=Hitag2 */
static bool g_bf_job_pending = false;
static bool g_bf_cancel_pending = false;
static BruteForceState* g_bf_active_psa = NULL;
static Hitag2BfState* g_bf_active_hitag2 = NULL;

/* ---------------- Host Hooks Overriding Weak Shim Symbols ---------------- */

uint64_t pp_host_get_unix_ms(void) {
    return g_unix_ms_base + (uint64_t)g_cur_now_ms;
}

bool pp_host_should_pause_rx(void) {
    return g_app && g_app->deferred_storage_in_progress;
}

void pp_host_speaker_event(bool start, float freq, float volume) {
    g_audio.speaker_active = start;
    g_audio.speaker_freq_hz = freq;
    g_audio.speaker_volume = volume;
}

void pp_host_notify_tone(float freq_hz, uint32_t dur_ms) {
    (void)dur_ms;
    g_audio.notify_tone_freq = freq_hz;
    g_audio.notify_tone_seq++;
}

void pp_host_log(FuriLogLevel level, const char* tag, const char* msg) {
    const char* lvl = "I";
    if(level == FuriLogLevelError) lvl = "E";
    else if(level == FuriLogLevelWarn) lvl = "W";
    else if(level == FuriLogLevelDebug) lvl = "D";
    else if(level == FuriLogLevelTrace) lvl = "T";

    char line[320];
    int n = snprintf(line, sizeof(line), "[%s][%s] %s\n", lvl, tag ? tag : "PP", msg ? msg : "");
    if(n <= 0) return;
    if((size_t)n >= LOG_BUF_CAP) return;
    if(g_log_len + (size_t)n >= LOG_BUF_CAP) {
        size_t drop = (g_log_len + (size_t)n) - (LOG_BUF_CAP / 2);
        if(drop < g_log_len) {
            memmove(g_log_buf, g_log_buf + drop, g_log_len - drop);
            g_log_len -= drop;
        } else {
            g_log_len = 0;
        }
    }
    memcpy(g_log_buf + g_log_len, line, (size_t)n);
    g_log_len += (size_t)n;
}

void pp_host_on_crash(const char* msg) {
    pp_host_log(FuriLogLevelError, "FATAL", msg ? msg : "crash");
}

bool pp_host_bf_start_psa(BruteForceState* state) {
    if(!state) return false;
    state->cancel = 0;
    state->status = BRUTEFORCE_STATUS_RUNNING;
    g_bf_active_psa = state;
    g_bf_active_hitag2 = NULL;
    g_bf_job_seq++;
    g_bf_pending_kind = 1;
    g_bf_job_pending = true;
    g_bf_cancel_pending = false;
    pp_host_log(FuriLogLevelInfo, "BF", "Queued PSA-128 bruteforce job for Web Worker");
    return true;
}

bool pp_host_bf_start_hitag2(Hitag2BfState* state) {
    if(!state) return false;
    state->cancel = 0;
    state->status = BRUTEFORCE_STATUS_RUNNING;
    g_bf_active_hitag2 = state;
    g_bf_active_psa = NULL;
    g_bf_job_seq++;
    g_bf_pending_kind = 2;
    g_bf_job_pending = true;
    g_bf_cancel_pending = false;
    pp_host_log(FuriLogLevelInfo, "BF", "Queued Renault Hitag2 bruteforce job for Web Worker");
    return true;
}

void pp_host_bf_cancel(void) {
    if(g_bf_active_psa) {
        g_bf_active_psa->cancel = 1;
        if(g_bf_active_psa->status == BRUTEFORCE_STATUS_RUNNING ||
           g_bf_active_psa->status == BRUTEFORCE_STATUS_IDLE) {
            g_bf_active_psa->status = BRUTEFORCE_STATUS_CANCELLED;
        }
        g_bf_active_psa = NULL;
    }
    if(g_bf_active_hitag2) {
        g_bf_active_hitag2->cancel = 1;
        if(g_bf_active_hitag2->status == BRUTEFORCE_STATUS_RUNNING ||
           g_bf_active_hitag2->status == BRUTEFORCE_STATUS_IDLE) {
            g_bf_active_hitag2->status = BRUTEFORCE_STATUS_CANCELLED;
        }
        g_bf_active_hitag2 = NULL;
    }
    g_bf_cancel_pending = true;
    g_bf_job_pending = false;
    pp_host_log(FuriLogLevelInfo, "BF", "Bruteforce cancel requested");
}

/* ---------------- Exported WASM API ---------------- */

__attribute__((export_name("pp_malloc")))
void* pp_malloc_export(size_t sz) {
    return malloc(sz);
}

__attribute__((export_name("pp_free")))
void pp_free_export(void* ptr) {
    free(ptr);
}

__attribute__((export_name("pp_vfs_boot")))
void pp_vfs_boot_export(void) {
    pp_vfs_init();
}

__attribute__((export_name("pp_init")))
int pp_init_export(uint32_t now_ms, double unix_ms_f64) {
    pp_vfs_init();
    g_cur_now_ms = now_ms;
    if(unix_ms_f64 > 1e12) {
        g_unix_ms_base = (uint64_t)unix_ms_f64 - (uint64_t)now_ms;
    }
    if(g_app) {
        protopirate_app_free(g_app);
        g_app = NULL;
    }
    g_app = protopirate_app_alloc();
    if(!g_app) return 0;

    scene_manager_next_scene(g_app->scene_manager, ProtoPirateSceneStart);

    pp_furi_process_timers(now_ms);
    pp_gui_render();
    pp_host_log(FuriLogLevelInfo, "WASM", "ProtoPirates WASM initialized");
    return 1;
}

__attribute__((export_name("pp_tick")))
void pp_tick_export(uint32_t now_ms) {
    g_cur_now_ms = now_ms;
    if(!g_app) return;

    if(pp_vrf_is_rx_active()) {
        pp_vrf_pump_rx(1024);
    }
    pp_view_dispatcher_process_tick(g_app->view_dispatcher, now_ms);
    pp_gui_render();
}

__attribute__((export_name("pp_input")))
void pp_input_export(uint32_t key, uint32_t type) {
    if(!g_app) return;
    if(key >= InputKeyMAX || type >= InputTypeMAX) return;
    uint32_t seq = ++g_input_seq;
    InputEvent ev = {
        .sequence = seq,
        .sequence_int = seq,
        .key = (InputKey)key,
        .type = (InputType)type,
    };
    pp_view_dispatcher_push_input(g_app->view_dispatcher, &ev);
    pp_gui_render();
}

__attribute__((export_name("pp_text_input_active")))
int pp_text_input_active_export(void) {
    return (!pp_dialogs_is_active() && pp_text_input_is_active()) ? 1 : 0;
}

__attribute__((export_name("pp_text_input_char")))
void pp_text_input_char_export(uint32_t ch) {
    pp_text_input_inject_char((char)ch);
    pp_gui_render();
}

__attribute__((export_name("pp_text_input_bs")))
void pp_text_input_bs_export(void) {
    pp_text_input_inject_backspace();
    pp_gui_render();
}

__attribute__((export_name("pp_text_input_submit")))
void pp_text_input_submit_export(void) {
    pp_text_input_inject_submit();
    pp_gui_render();
}

__attribute__((export_name("pp_get_framebuffer")))
const uint8_t* pp_get_framebuffer_export(void) {
    Gui* gui = pp_gui_get_singleton();
    return pp_canvas_get_buffer(pp_gui_get_canvas(gui));
}

__attribute__((export_name("pp_get_led_state")))
uint32_t pp_get_led_state_export(void) {
    const PpNotificationState* st = pp_notification_get_state();
    return ((uint32_t)st->blink_mode << 24) | ((uint32_t)st->r << 16) |
           ((uint32_t)st->g << 8) | (uint32_t)st->b;
}

__attribute__((export_name("pp_is_vibro_active")))
int pp_is_vibro_active_export(void) {
    const PpNotificationState* st = pp_notification_get_state();
    return (g_cur_now_ms < st->vibro_until_ms) ? 1 : 0;
}

__attribute__((export_name("pp_get_audio_ptr")))
const PpAudioSnapshot* pp_get_audio_ptr_export(void) {
    return &g_audio;
}

__attribute__((export_name("pp_logs_read")))
size_t pp_logs_read_export(char* out_buf, size_t max_len) {
    if(!out_buf || max_len == 0 || g_log_len == 0) return 0;
    size_t n = g_log_len < (max_len - 1) ? g_log_len : (max_len - 1);
    memcpy(out_buf, g_log_buf, n);
    out_buf[n] = '\0';
    if(n < g_log_len) {
        memmove(g_log_buf, g_log_buf + n, g_log_len - n);
        g_log_len -= n;
    } else {
        g_log_len = 0;
    }
    return n;
}

/* ---------------- VFS Exports ---------------- */

__attribute__((export_name("pp_vfs_is_dirty")))
int pp_vfs_is_dirty_export(void) {
    return pp_vfs_is_dirty() ? 1 : 0;
}

__attribute__((export_name("pp_vfs_clear_dirty")))
void pp_vfs_clear_dirty_export(void) {
    pp_vfs_clear_dirty();
}

__attribute__((export_name("pp_vfs_list")))
size_t pp_vfs_list_export(const char* prefix, char* out_buf, size_t out_cap) {
    return pp_vfs_list_json(prefix, out_buf, out_cap);
}

__attribute__((export_name("pp_vfs_file_size")))
size_t pp_vfs_file_size_export(const char* path) {
    const uint8_t* d = NULL;
    size_t sz = 0;
    if(!pp_vfs_read_whole_file(path, &d, &sz)) return 0;
    return sz;
}

__attribute__((export_name("pp_vfs_read_file")))
size_t pp_vfs_read_file_export(const char* path, uint8_t* out, size_t max_len) {
    const uint8_t* d = NULL;
    size_t sz = 0;
    if(!pp_vfs_read_whole_file(path, &d, &sz) || !out) return 0;
    size_t n = sz < max_len ? sz : max_len;
    if(n > 0 && d) memcpy(out, d, n);
    return n;
}

__attribute__((export_name("pp_vfs_write_file")))
int pp_vfs_write_file_export(const char* path, const uint8_t* data, size_t len) {
    return pp_vfs_write_whole_file(path, data, len) ? 1 : 0;
}

__attribute__((export_name("pp_vfs_delete_file")))
int pp_vfs_delete_file_export(const char* path) {
    return storage_simply_remove(pp_vfs_get_storage(), path) ? 1 : 0;
}

__attribute__((export_name("pp_vfs_mkdir")))
int pp_vfs_mkdir_export(const char* path) {
    return storage_simply_mkdir(pp_vfs_get_storage(), path) ? 1 : 0;
}

__attribute__((export_name("pp_vfs_reload_keystore")))
int pp_vfs_reload_keystore_export(const char* path) {
    if(!g_app || !path) return 0;
    size_t custom_cnt = 0;
    if(!pp_vfs_ks_set_custom_path(path, &custom_cnt) || custom_cnt == 0) {
        pp_host_log(
            FuriLogLevelWarn,
            "Keystore",
            "Failed to load keystore (missing Encryption: 0 or invalid format)");
        return 0;
    }

    pp_std_ks_clear_ram();
    if(g_app->txrx && g_app->txrx->environment) {
        kia_mf_key = 0;
        kia_v6_a_key = 0;
        kia_v6_b_key = 0;
        kia_v5_key = 0;
        if(subghz_environment_load_keystore(g_app->txrx->environment, path)) {
            protopirate_keys_load(g_app->txrx->environment);
        }
    } else {
        SubGhzEnvironment* tmp_env = subghz_environment_alloc();
        if(tmp_env) {
            if(subghz_environment_load_keystore(tmp_env, path)) {
                protopirate_keys_load(tmp_env);
            }
            subghz_environment_free(tmp_env);
        }
    }
    pp_host_log(FuriLogLevelInfo, "Keystore", "Loaded custom Encryption: 0 keystore");
    return 1;
}

__attribute__((export_name("pp_vfs_clear_custom_keystore")))
void pp_vfs_clear_custom_keystore_export(void) {
    pp_vfs_ks_clear_custom();
}

__attribute__((export_name("pp_keystore_load_ram")))
int pp_keystore_load_ram_export(
    const uint8_t* ks_bytes,
    size_t ks_len,
    const uint8_t* vag_bytes,
    size_t vag_len) {
    if(!g_app) return -1;
    SubGhzEnvironment* env = (g_app->txrx) ? g_app->txrx->environment : NULL;
    SubGhzKeystore* ks = env ? subghz_environment_get_keystore(env) : NULL;

    int vag_loaded = 0;
    if(vag_bytes && vag_len > 0) {
        pp_vag_set_ram(vag_bytes, vag_len);
        vag_loaded = protopirate_vag_reload_keys();
    } else {
        vag_loaded = protopirate_vag_get_loaded_count();
    }

    if(ks_bytes && ks_len > 0) {
        kia_mf_key = 0;
        kia_v6_a_key = 0;
        kia_v6_b_key = 0;
        kia_v5_key = 0;
        if(pp_std_ks_set_ram(ks_bytes, ks_len) && ks) {
            if(subghz_keystore_load_from_memory(ks, ks_bytes, ks_len, "flipper-ram")) {
                protopirate_keys_load(env);
            }
        }
    }

    PpKeystoreStatus st = {0};
    pp_keystore_get_status(ks, &st);
    size_t std_loaded = st.loaded_keys_count;

    pp_host_log(
        FuriLogLevelInfo,
        "Keystore",
        "RAM keystore state updated (std+hw keys in volatile browser RAM)");
    return (int)std_loaded + (vag_loaded > 0 ? vag_loaded : 0);
}

__attribute__((export_name("pp_keystore_clear_ram")))
void pp_keystore_clear_ram_export(void) {
    pp_std_ks_clear_ram();
    pp_vag_clear_ram();
    protopirate_vag_reload_keys();
    kia_mf_key = 0;
    kia_v6_a_key = 0;
    kia_v6_b_key = 0;
    kia_v5_key = 0;
    if(g_app && g_app->txrx && g_app->txrx->environment) {
        SubGhzKeystore* ks = subghz_environment_get_keystore(g_app->txrx->environment);
        if(ks) subghz_keystore_clear(ks);
    }
}

__attribute__((export_name("pp_set_hw_rssi")))
void pp_set_hw_rssi_export(float rssi_dbm, int active) {
    pp_vrf_set_hw_rssi(rssi_dbm, active != 0);
}

__attribute__((export_name("pp_get_preset_regs_hex")))
size_t pp_get_preset_regs_hex_export(char* out_buf, size_t out_cap) {
    if(out_buf && out_cap > 0) out_buf[0] = '\0';
    if(!out_buf || out_cap == 0 || !g_app || !g_app->txrx || !g_app->txrx->preset) {
        return 0;
    }
    SubGhzRadioPreset* p = g_app->txrx->preset;
    if(!p->data || p->data_size == 0) return 0;
    if(out_cap < (p->data_size * 2 + 1)) return 0;
    static const char hex_chars[] = "0123456789ABCDEF";
    for(size_t i = 0; i < p->data_size; i++) {
        out_buf[i * 2] = hex_chars[(p->data[i] >> 4) & 0x0F];
        out_buf[i * 2 + 1] = hex_chars[p->data[i] & 0x0F];
    }
    out_buf[p->data_size * 2] = '\0';
    return p->data_size * 2;
}

__attribute__((export_name("pp_get_tx_custom_preset_hex")))
size_t pp_get_tx_custom_preset_hex_export(char* out_buf, size_t out_cap) {
    if(!pp_vrf_get_tx_custom_preset_hex(out_buf, out_cap)) return 0;
    return strlen(out_buf);
}

/* ---------------- Virtual RF Injection & TX Waveform Exports ---------------- */

__attribute__((export_name("pp_inject_carrier")))
void pp_inject_carrier_export(uint32_t freq_hz, float rssi_dbm, int active) {
    pp_vcc1101.injected_freq_hz = (float)freq_hz;
    pp_vcc1101.injected_rssi_dbm = rssi_dbm;
    pp_vcc1101.injected_active = (active != 0);
}

static inline uint32_t abs_i32_to_u32(int32_t d) {
    return d < 0 ? (uint32_t)(-(int64_t)d) : (uint32_t)d;
}

static bool parse_bounded_i32(
    const char* vp,
    const char* vend,
    int32_t* out_val,
    const char** out_next) {
    const char* p = vp;
    bool neg = false;
    if(p < vend && (*p == '-' || *p == '+')) {
        neg = (*p == '-');
        p++;
    }
    if(p >= vend || *p < '0' || *p > '9') return false;
    uint64_t acc = 0;
    const uint64_t limit = neg ? ((uint64_t)INT32_MAX + 1ULL) : (uint64_t)INT32_MAX;
    while(p < vend && *p >= '0' && *p <= '9') {
        uint64_t digit = (uint64_t)(*p - '0');
        if(acc > (limit - digit) / 10ULL) {
            acc = limit;
        } else {
            acc = acc * 10ULL + digit;
        }
        p++;
    }
    if(neg) {
        *out_val = (acc >= (uint64_t)INT32_MAX + 1ULL) ? INT32_MIN : -(int32_t)acc;
    } else {
        *out_val = (acc >= (uint64_t)INT32_MAX) ? INT32_MAX : (int32_t)acc;
    }
    *out_next = p;
    return true;
}

__attribute__((export_name("pp_inject_raw_pulses")))
void pp_inject_raw_pulses_export(const int32_t* raw_durs, size_t count, uint32_t freq_hz) {
    if(!raw_durs || count == 0) return;
    PpPulsePair* pairs = (PpPulsePair*)malloc(count * sizeof(PpPulsePair));
    if(!pairs) return;
    size_t valid = 0;
    for(size_t i = 0; i < count; i++) {
        int32_t d = raw_durs[i];
        if(d == 0) continue;
        bool lvl = (d > 0);
        uint32_t dur = abs_i32_to_u32(d);
        if(valid > 0 && pairs[valid - 1].level == lvl) {
            pairs[valid - 1].duration_us += dur;
        } else {
            pairs[valid].level = lvl;
            pairs[valid].duration_us = dur;
            valid++;
        }
    }
    if(valid > 0) {
        pp_vrf_enqueue_rx_pulses(pairs, valid, freq_hz);
        pp_host_log(FuriLogLevelInfo, "VRF", "Injected raw RF pulse train into CC1101 RX");
    }
    free(pairs);
}

__attribute__((export_name("pp_stream_raw_pulses")))
size_t pp_stream_raw_pulses_export(const int32_t* raw_durs, size_t count, uint32_t freq_hz) {
    if(!raw_durs || count == 0) return 0;
    PpPulsePair* pairs = (PpPulsePair*)malloc(count * sizeof(PpPulsePair));
    if(!pairs) return 0;
    size_t valid = 0;
    for(size_t i = 0; i < count; i++) {
        int32_t d = raw_durs[i];
        if(d == 0) continue;
        bool lvl = (d > 0);
        uint32_t dur = abs_i32_to_u32(d);
        if(valid > 0 && pairs[valid - 1].level == lvl) {
            pairs[valid - 1].duration_us += dur;
        } else {
            pairs[valid].level = lvl;
            pairs[valid].duration_us = dur;
            valid++;
        }
    }
    if(valid > 0) {
        pp_vrf_append_rx_pulses(pairs, valid, freq_hz);
        if(pp_vrf_is_rx_active()) {
            pp_vrf_pump_rx(2048);
        }
    }
    free(pairs);
    return valid;
}

__attribute__((export_name("pp_inject_sub_file")))
int pp_inject_sub_file_export(const char* vfs_path) {
    if(!vfs_path) return 0;
    const uint8_t* raw = NULL;
    size_t sz = 0;
    if(!pp_vfs_read_whole_file(vfs_path, &raw, &sz) || !raw) return 0;

    FlipperFormat* ff = flipper_format_file_alloc(pp_vfs_get_storage());
    if(!flipper_format_file_open_existing(ff, vfs_path)) {
        flipper_format_free(ff);
        return 0;
    }

    FuriString* proto = furi_string_alloc();
    uint32_t freq = 433920000U;
    flipper_format_read_uint32(ff, "Frequency", &freq, 1);
    flipper_format_read_string(ff, "Protocol", proto);

    if(furi_string_equal_str(proto, "RAW")) {
        size_t cap = 1024;
        size_t cnt = 0;
        PpPulsePair* pairs = (PpPulsePair*)malloc(cap * sizeof(PpPulsePair));
        bool oom = (pairs == NULL);
        const char* p = (const char*)raw;
        const char* end = p + sz;
        while(p < end && !oom) {
            const char* nl = (const char*)memchr(p, '\n', (size_t)(end - p));
            size_t llen = nl ? (size_t)(nl - p) : (size_t)(end - p);
            if(llen > 9 && strncmp(p, "RAW_Data:", 9) == 0) {
                const char* vp = p + 9;
                const char* vend = p + llen;
                while(vp < vend) {
                    while(vp < vend && (*vp == ' ' || *vp == '\t' || *vp == '\r')) vp++;
                    if(vp >= vend) break;
                    int32_t d = 0;
                    const char* endp = NULL;
                    if(!parse_bounded_i32(vp, vend, &d, &endp)) break;
                    vp = endp;
                    if(d == 0) continue;
                    bool lvl = (d > 0);
                    uint32_t dur = abs_i32_to_u32(d);
                    if(cnt > 0 && pairs[cnt - 1].level == lvl) {
                        pairs[cnt - 1].duration_us += dur;
                    } else {
                        if(cnt >= cap) {
                            size_t ncap = cap * 2;
                            PpPulsePair* np = (PpPulsePair*)realloc(pairs, ncap * sizeof(PpPulsePair));
                            if(!np) {
                                oom = true;
                                break;
                            }
                            pairs = np;
                            cap = ncap;
                        }
                        pairs[cnt].level = lvl;
                        pairs[cnt].duration_us = dur;
                        cnt++;
                    }
                }
            }
            p = nl ? (nl + 1) : end;
        }
        int ok = 0;
        if(!oom && pairs && cnt > 0) {
            pp_vrf_enqueue_rx_pulses(pairs, cnt, freq);
            pp_host_log(FuriLogLevelInfo, "VRF", "Injected RAW .sub file into CC1101 RX");
            ok = (int)cnt;
        }
        free(pairs);
        furi_string_free(proto);
        flipper_format_free(ff);
        return ok;
    }

    /* Protocol .sub -> encode via real TX plugin protocol encoder and inject pulses */
    const char* tx_key = protopirate_protocol_catalog_tx_key(furi_string_get_cstr(proto));
    if(!tx_key || !g_app || !g_app->txrx || !g_app->txrx->environment) {
        furi_string_free(proto);
        flipper_format_free(ff);
        return 0;
    }

    char plugin_path[96];
    snprintf(plugin_path, sizeof(plugin_path), "/app/assets/plugins/tx_%s.fal", tx_key);
    FlipperApplication* fal = flipper_application_alloc(pp_vfs_get_storage(), firmware_api_interface);
    const SubGhzProtocolRegistry* prev_reg =
        subghz_environment_get_protocol_registry(g_app->txrx->environment);
    int encoded_cnt = 0;

    if(flipper_application_preload(fal, plugin_path) == FlipperApplicationPreloadStatusSuccess &&
       flipper_application_map_to_memory(fal) == FlipperApplicationLoadStatusSuccess) {
        const FlipperAppPluginDescriptor* desc = flipper_application_plugin_get_descriptor(fal);
        const ProtoPirateProtocolPlugin* pplug =
            desc ? (const ProtoPirateProtocolPlugin*)desc->entry_point : NULL;
        if(pplug && pplug->registry) {
            subghz_environment_set_protocol_registry(g_app->txrx->environment, pplug->registry);
            SubGhzTransmitter* tx =
                subghz_transmitter_alloc_init(g_app->txrx->environment, furi_string_get_cstr(proto));
            if(tx) {
                flipper_format_rewind(ff);
                if(subghz_transmitter_deserialize(tx, ff) == SubGhzProtocolStatusOk) {
                    size_t cap = 2048;
                    size_t cnt = 0;
                    PpPulsePair* pairs = (PpPulsePair*)malloc(cap * sizeof(PpPulsePair));
                    bool oom = (pairs == NULL);
                    while(!oom && cnt < 8192) {
                        LevelDuration ld = subghz_transmitter_yield(tx);
                        if(level_duration_is_reset(ld)) break;
                        if(level_duration_is_wait(ld)) continue;
                        bool lvl = level_duration_get_level(ld);
                        uint32_t dur = level_duration_get_duration(ld);
                        if(dur == 0) continue;
                        if(cnt > 0 && pairs[cnt - 1].level == lvl) {
                            pairs[cnt - 1].duration_us += dur;
                        } else {
                            if(cnt >= cap) {
                                size_t ncap = cap * 2;
                                PpPulsePair* np =
                                    (PpPulsePair*)realloc(pairs, ncap * sizeof(PpPulsePair));
                                if(!np) {
                                    oom = true;
                                    break;
                                }
                                pairs = np;
                                cap = ncap;
                            }
                            pairs[cnt].level = lvl;
                            pairs[cnt].duration_us = dur;
                            cnt++;
                        }
                    }
                    if(!oom && pairs && cnt > 0) {
                        pp_vrf_enqueue_rx_pulses(pairs, cnt, freq);
                        encoded_cnt = (int)cnt;
                        pp_host_log(
                            FuriLogLevelInfo,
                            "VRF",
                            "Encoded protocol .sub via C encoder and injected into CC1101 RX");
                    }
                    free(pairs);
                }
                subghz_transmitter_stop(tx);
                subghz_transmitter_free(tx);
            }
        }
    }

    subghz_environment_set_protocol_registry(g_app->txrx->environment, prev_reg);
    flipper_application_free(fal);
    furi_string_free(proto);
    flipper_format_free(ff);
    return encoded_cnt;
}

__attribute__((export_name("pp_loopback_last_tx")))
int pp_loopback_last_tx_export(void) {
    size_t cnt = pp_vrf_get_tx_pulse_count();
    const PpPulsePair* pulses = pp_vrf_get_tx_pulses();
    uint32_t freq = pp_vrf_get_tx_frequency();
    if(!pulses || cnt == 0) return 0;
    pp_vrf_enqueue_rx_pulses(pulses, cnt, freq);
    pp_host_log(FuriLogLevelInfo, "VRF", "Looped captured TX pulses back into CC1101 RX");
    return (int)cnt;
}

__attribute__((export_name("pp_get_tx_pulses_ptr")))
const PpPulsePair* pp_get_tx_pulses_ptr_export(void) {
    return pp_vrf_get_tx_pulses();
}

__attribute__((export_name("pp_get_tx_pulses_count")))
size_t pp_get_tx_pulses_count_export(void) {
    return pp_vrf_get_tx_pulse_count();
}

__attribute__((export_name("pp_get_tx_frequency")))
uint32_t pp_get_tx_frequency_export(void) {
    return pp_vrf_get_tx_frequency();
}

__attribute__((export_name("pp_get_tx_generation")))
uint32_t pp_get_tx_generation_export(void) {
    return pp_vrf_get_tx_generation();
}

/* ---------------- Bruteforce Web Worker Mailbox Exports ---------------- */

__attribute__((export_name("pp_bf_psa_state_size")))
size_t pp_bf_psa_state_size_export(void) {
    return sizeof(BruteForceState);
}

__attribute__((export_name("pp_bf_hitag2_state_size")))
size_t pp_bf_hitag2_state_size_export(void) {
    return sizeof(Hitag2BfState);
}

__attribute__((export_name("pp_bf_poll_job")))
int32_t pp_bf_poll_job_export(uint32_t* out_kind, uint8_t* out_payload, size_t max_len) {
    if(g_bf_cancel_pending) {
        g_bf_cancel_pending = false;
        return -1;
    }
    if(!g_bf_job_pending) return 0;
    g_bf_job_pending = false;

    if(out_kind) *out_kind = g_bf_pending_kind;
    if(g_bf_pending_kind == 1 && g_bf_active_psa && out_payload &&
       max_len >= sizeof(BruteForceState)) {
        memcpy(out_payload, g_bf_active_psa, sizeof(BruteForceState));
        return (int32_t)g_bf_job_seq;
    }
    if(g_bf_pending_kind == 2 && g_bf_active_hitag2 && out_payload &&
       max_len >= sizeof(Hitag2BfState)) {
        memcpy(out_payload, g_bf_active_hitag2, sizeof(Hitag2BfState));
        return (int32_t)g_bf_job_seq;
    }
    return 0;
}

__attribute__((export_name("pp_bf_push_result")))
void pp_bf_push_result_export(
    uint32_t job_id,
    uint32_t cur,
    uint32_t total,
    uint8_t status,
    const uint8_t* result_struct,
    size_t result_len) {
    if(job_id != g_bf_job_seq) return;
    if(g_bf_active_psa && result_struct && result_len >= sizeof(BruteForceState)) {
        BruteForceState incoming;
        memcpy(&incoming, result_struct, sizeof(BruteForceState));
        incoming.on_done = g_bf_active_psa->on_done;
        incoming.on_done_ctx = g_bf_active_psa->on_done_ctx;
        *g_bf_active_psa = incoming;
        g_bf_active_psa->progress_current = cur;
        g_bf_active_psa->progress_total = total;
        g_bf_active_psa->status = status;
    } else if(g_bf_active_hitag2 && result_struct && result_len >= sizeof(Hitag2BfState)) {
        Hitag2BfState incoming;
        memcpy(&incoming, result_struct, sizeof(Hitag2BfState));
        incoming.on_done = g_bf_active_hitag2->on_done;
        incoming.on_done_ctx = g_bf_active_hitag2->on_done_ctx;
        *g_bf_active_hitag2 = incoming;
        g_bf_active_hitag2->progress_current = cur;
        g_bf_active_hitag2->progress_total = total;
        g_bf_active_hitag2->status = status;
    }
}

__attribute__((export_name("pp_bf_cancel")))
void pp_bf_cancel_export(uint32_t job_id) {
    if(job_id != 0 && job_id != g_bf_job_seq) return;
    pp_host_bf_cancel();
    g_bf_cancel_pending = false;
}

/* ---------------- Status Telemetry Export ---------------- */

static void json_escape_str(const char* src, char* dst, size_t dst_cap) {
    if(!dst || dst_cap == 0) return;
    if(!src) {
        dst[0] = '\0';
        return;
    }
    static const char hex[] = "0123456789abcdef";
    size_t w = 0;
    for(const unsigned char* p = (const unsigned char*)src; *p; p++) {
        unsigned char c = *p;
        if(c == '"' || c == '\\') {
            if(w + 2 >= dst_cap) break;
            dst[w++] = '\\';
            dst[w++] = (char)c;
        } else if(c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') {
            if(w + 2 >= dst_cap) break;
            dst[w++] = '\\';
            dst[w++] = (c == '\b') ? 'b' :
                       (c == '\f') ? 'f' :
                       (c == '\n') ? 'n' :
                       (c == '\r') ? 'r' :
                                     't';
        } else if(c < 0x20U) {
            if(w + 6 >= dst_cap) break;
            dst[w++] = '\\';
            dst[w++] = 'u';
            dst[w++] = '0';
            dst[w++] = '0';
            dst[w++] = hex[(c >> 4) & 0x0FU];
            dst[w++] = hex[c & 0x0FU];
        } else {
            if(w + 1 >= dst_cap) break;
            dst[w++] = (char)c;
        }
    }
    dst[w] = '\0';
}

static size_t clamp_snprintf_len(int n, size_t cap) {
    if(n <= 0 || cap == 0) return 0;
    return ((size_t)n >= cap) ? (cap - 1U) : (size_t)n;
}

__attribute__((export_name("pp_get_radio_status_json")))
size_t pp_get_radio_status_json_export(char* out_buf, size_t out_cap) {
    if(!out_buf || out_cap < 8) return 0;
    if(!g_app) {
        int n = snprintf(out_buf, out_cap, "{\"ready\":false}");
        return clamp_snprintf_len(n, out_cap);
    }

    uint32_t freq = 433920000U;
    const char* preset_name = "AM650";
    size_t preset_bytes = 0;
    bool hopping = false;
    bool rx_active = pp_vrf_is_rx_active();
    uint16_t hist_cnt = 0;
    PpKeystoreStatus ks = {0};

    if(g_app->txrx) {
        if(g_app->txrx->preset) {
            freq = g_app->txrx->preset->frequency;
            if(g_app->txrx->preset->name && !furi_string_empty(g_app->txrx->preset->name)) {
                preset_name = furi_string_get_cstr(g_app->txrx->preset->name);
            }
            if(g_app->txrx->preset->data) {
                preset_bytes = g_app->txrx->preset->data_size;
            }
        }
        hopping = (g_app->txrx->hopper_state != ProtoPirateHopperStateOFF);
        if(g_app->txrx->history) {
            hist_cnt = protopirate_history_get_item(g_app->txrx->history);
        }
    }
    SubGhzKeystore* active_ks =
        (g_app->txrx && g_app->txrx->environment) ?
            subghz_environment_get_keystore(g_app->txrx->environment) :
            NULL;
    pp_keystore_get_status(active_ks, &ks);

    int vag_keys = protopirate_vag_get_loaded_count();
    const char* ks_source = ks.source[0] ? ks.source : "none";

    char esc_preset[128];
    char esc_tx_preset[128];
    char esc_ks_path[256];
    char esc_ks_source[64];
    json_escape_str(preset_name, esc_preset, sizeof(esc_preset));
    json_escape_str(pp_vrf_get_tx_preset_name(), esc_tx_preset, sizeof(esc_tx_preset));
    json_escape_str(ks.last_path, esc_ks_path, sizeof(esc_ks_path));
    json_escape_str(ks_source, esc_ks_source, sizeof(esc_ks_source));

    int n = snprintf(
        out_buf,
        out_cap,
        "{\"ready\":true,\"frequency\":%lu,\"preset\":\"%s\",\"preset_bytes\":%zu,\"hopping\":%s,"
        "\"rx_active\":%s,\"rx_queue\":%zu,\"rssi\":%.1f,\"history_count\":%u,"
        "\"emulate_unlocked\":%s,\"tx_generation\":%lu,\"tx_pulses\":%zu,\"tx_freq\":%lu,"
        "\"tx_preset\":\"%s\",\"keystore_keys\":%zu,\"vag_keys\":%d,\"keystore_hw_encrypted\":%s,"
        "\"keystore_path\":\"%s\",\"keystore_source\":\"%s\",\"heap_free\":%zu}",
        (unsigned long)freq,
        esc_preset,
        preset_bytes,
        hopping ? "true" : "false",
        rx_active ? "true" : "false",
        pp_vrf_rx_queue_remaining(),
        (double)furi_hal_subghz_get_rssi(),
        (unsigned)hist_cnt,
        g_app->emulate_feature_enabled ? "true" : "false",
        (unsigned long)pp_vrf_get_tx_generation(),
        pp_vrf_get_tx_pulse_count(),
        (unsigned long)pp_vrf_get_tx_frequency(),
        esc_tx_preset,
        ks.loaded_keys_count,
        vag_keys,
        ks.saw_hardware_encrypted_file ? "true" : "false",
        esc_ks_path,
        esc_ks_source,
        memmgr_get_free_heap());
    return clamp_snprintf_len(n, out_cap);
}
