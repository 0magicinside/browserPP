#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_power.h>
#include <furi_hal_version.h>

#include <gui/gui.h>
#include <gui/view_port.h>
#include <input/input.h>
#include <cli/cli.h>
#include <toolbox/pipe.h>
#include <toolbox/hex.h>
#include <storage/storage.h>
#include <flipper_format/flipper_format.h>
#include <flipper_format/flipper_format_i.h>
#include <toolbox/stream/stream.h>

#include <lib/subghz/devices/devices.h>
#include <lib/subghz/devices/preset.h>
#include <lib/subghz/devices/cc1101_configs.h>
#include <lib/subghz/devices/cc1101_int/cc1101_int_interconnect.h>
#include <applications/drivers/subghz/cc1101_ext/cc1101_ext_interconnect.h>
#include <lib/subghz/subghz_worker.h>
#include <lib/subghz/subghz_keystore.h>
#include <lib/subghz/subghz_file_encoder_worker.h>
#ifdef FW_ORIGIN_Momentum
#include <lib/drivers/cc1101_regs.h>
#endif

#include <ctype.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "PPBridge"

#define PP_BRIDGE_VERSION     2
#define PP_CLI_CMD_NAME       "pp_bridge"
#define PP_CLI_STACK_SIZE     (8 * 1024)
#define PP_RX_STREAM_ITEMS    1024
#define PP_MAX_TX_PULSES      4096
#define PP_CUSTOM_PRESET_MAX  128
#define PP_RAW_KS_MAX_BYTES   512
#define PP_TMP_DIR            EXT_PATH("apps_data/pp_bridge")
#define PP_TMP_FILE           EXT_PATH("apps_data/pp_bridge/.tmp_in")
#define PP_TX_SUB_TMP         EXT_PATH("apps_data/pp_bridge/.tmp_tx.sub")
#define PP_LINE_BUF_CAP       1024

static inline const char* pp_ks_name_furi(const FuriString* s) {
    return s ? furi_string_get_cstr(s) : "Key";
}

static inline const char* pp_ks_name_cstr(const char* s) {
    return s ? s : "Key";
}

#define pp_ks_name(x) \
    _Generic(         \
        (x),          \
        const char*: pp_ks_name_cstr, \
        char*: pp_ks_name_cstr,       \
        const FuriString*: pp_ks_name_furi, \
        FuriString*: pp_ks_name_furi)(x)

#define PP_KS_ABI_TAG() \
    _Generic(((SubGhzKey){0}).name, const char*: "cstr", char*: "cstr", default: "furi")

typedef enum {
    PpRadioIdle = 0,
    PpRadioRx,
    PpRadioTx,
} PpRadioMode;

typedef struct {
    Gui* gui;
    ViewPort* view_port;
    CliRegistry* cli;
    Storage* storage;
    FuriMessageQueue* ui_queue;
    FuriMutex* lock;

    volatile bool exiting;
    volatile bool session_active;
    volatile bool stop_session;
    volatile uint32_t active_cli_calls;

    /* Sub-GHz state */
    bool devices_inited;
    bool otg_enabled_by_us;
    bool charge_suppressed;
    const SubGhzDevice* device;
    SubGhzWorker* worker;
    FuriStreamBuffer* rx_stream;
    volatile bool rx_overrun;

    PpRadioMode mode;
    uint32_t freq_hz;
    bool ext_device;
    FuriHalSubGhzPreset preset_enum;
    uint8_t custom_preset[PP_CUSTOM_PRESET_MAX];
    size_t custom_preset_len;
    char preset_label[24];

    /* Stats shown on Flipper screen */
    uint32_t pulse_count;
    uint32_t keys_unlocked;
    int32_t rssi_tenths;
    char status_note[40];

    /* RAM TX builder */
    int32_t* tx_pulses;
    size_t tx_count;
    size_t tx_idx;
    uint32_t tx_repeats_left;
    uint32_t tx_freq_hz;
    bool tx_ext_device;
    FuriHalSubGhzPreset tx_preset_enum;
    uint8_t tx_custom_preset[PP_CUSTOM_PRESET_MAX];
    size_t tx_custom_preset_len;
    bool tx_ready;

    /* Streaming upload state (temp KS or huge TX .sub) */
    File* upload_file;
    size_t upload_bytes;
} PpBridgeApp;

/* ---------------- Serial Pipe Write Helpers ---------------- */

static void pp_pipe_write(PipeSide* pipe, const char* data, size_t len) {
    if(!pipe || !data || len == 0) return;
    size_t off = 0;
    while(off < len && pipe_state(pipe) == PipeStateOpen) {
        size_t chunk = len - off;
        if(chunk > 256) chunk = 256;
        size_t sent = pipe_send(pipe, data + off, chunk);
        if(sent == 0) break;
        off += sent;
    }
}

static void pp_pipe_printf(PipeSide* pipe, const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if(n > 0) {
        size_t len = (size_t)n;
        if(len >= sizeof(buf)) len = sizeof(buf) - 1;
        pp_pipe_write(pipe, buf, len);
    }
}

/* ---------------- OTG & CC1101 Preset Helpers ---------------- */

static void pp_otg_enable(PpBridgeApp* app) {
    if(!furi_hal_power_is_otg_enabled()) {
        uint8_t attempts = 0;
        while(!furi_hal_power_is_otg_enabled() && attempts++ < 5) {
            furi_hal_power_enable_otg();
            furi_delay_ms(10);
        }
        if(furi_hal_power_is_otg_enabled()) {
            app->otg_enabled_by_us = true;
        }
    }
}

static void pp_otg_disable(PpBridgeApp* app) {
    if(app->otg_enabled_by_us && furi_hal_power_is_otg_enabled()) {
        furi_hal_power_disable_otg();
    }
    app->otg_enabled_by_us = false;
}

static bool pp_hex_to_bytes(const char* hex, uint8_t* out, size_t max_out, size_t* out_len) {
    if(!hex || !out || !out_len) return false;
    size_t hlen = strlen(hex);
    if(hlen == 0 || (hlen % 2) != 0) return false;
    size_t blen = hlen / 2;
    if(blen > max_out) return false;
    for(size_t i = 0; i < blen; i++) {
        if(!hex_char_to_uint8(hex[i * 2], hex[i * 2 + 1], &out[i])) {
            return false;
        }
    }
    *out_len = blen;
    return true;
}

static bool pp_validate_custom_preset(const uint8_t* buf, size_t len) {
    if(!buf || len < 10 || len > PP_CUSTOM_PRESET_MAX) return false;
    for(size_t i = 0; i + 1 < len; i += 2) {
        if(buf[i] == 0x00 && buf[i + 1] == 0x00) {
            return (i + 2 + 8) == len;
        }
    }
    return false;
}

static bool pp_resolve_preset(
    const char* name,
    const char* custom_hex,
    FuriHalSubGhzPreset* out_preset,
    uint8_t* custom_buf,
    size_t custom_cap,
    size_t* out_custom_len,
    char* out_label,
    size_t label_cap) {
    if(!name || !out_preset) return false;
    *out_custom_len = 0;

    if(strcasecmp(name, "AM270") == 0 ||
       strcmp(name, "FuriHalSubGhzPresetOok270Async") == 0) {
        *out_preset = FuriHalSubGhzPresetOok270Async;
        snprintf(out_label, label_cap, "AM270");
        return true;
    }
    if(strcasecmp(name, "AM650") == 0 ||
       strcmp(name, "FuriHalSubGhzPresetOok650Async") == 0) {
        *out_preset = FuriHalSubGhzPresetOok650Async;
        snprintf(out_label, label_cap, "AM650");
        return true;
    }
    if(strcasecmp(name, "FM238") == 0 ||
       strcmp(name, "FuriHalSubGhzPreset2FSKDev238Async") == 0) {
        *out_preset = FuriHalSubGhzPreset2FSKDev238Async;
        snprintf(out_label, label_cap, "FM238");
        return true;
    }
    if(strcasecmp(name, "FM12K") == 0 ||
       strcmp(name, "FuriHalSubGhzPreset2FSKDev12KAsync") == 0) {
#ifdef FW_ORIGIN_Momentum
        static const uint8_t fm12k_regs[] = {
            CC1101_IOCFG0,   0x0D,
            CC1101_FSCTRL1,  0x06,
            CC1101_PKTCTRL0, 0x32,
            CC1101_PKTCTRL1, 0x04,
            CC1101_MDMCFG0,  0x00,
            CC1101_MDMCFG1,  0x02,
            CC1101_MDMCFG2,  0x04,
            CC1101_MDMCFG3,  0x83,
            CC1101_MDMCFG4,  0x67,
            CC1101_DEVIATN,  0x30,
            CC1101_MCSM0,    0x18,
            CC1101_FOCCFG,   0x16,
            CC1101_AGCCTRL0, 0x91,
            CC1101_AGCCTRL1, 0x00,
            CC1101_AGCCTRL2, 0x07,
            CC1101_WORCTRL,  0xFB,
            CC1101_FREND0,   0x10,
            CC1101_FREND1,   0x56,
            0x00, 0x00,
            0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        };
        if(custom_buf && custom_cap >= sizeof(fm12k_regs)) {
            memcpy(custom_buf, fm12k_regs, sizeof(fm12k_regs));
            *out_preset = FuriHalSubGhzPresetCustom;
            *out_custom_len = sizeof(fm12k_regs);
            snprintf(out_label, label_cap, "FM12K");
            return true;
        }
        return false;
#else
        *out_preset = FuriHalSubGhzPreset2FSKDev12KAsync;
        snprintf(out_label, label_cap, "FM12K");
        return true;
#endif
    }
    if(strcasecmp(name, "FM476") == 0 ||
       strcmp(name, "FuriHalSubGhzPreset2FSKDev476Async") == 0) {
        *out_preset = FuriHalSubGhzPreset2FSKDev476Async;
        snprintf(out_label, label_cap, "FM476");
        return true;
    }
    if(strcasecmp(name, "MSK99") == 0 ||
       strcmp(name, "FuriHalSubGhzPresetMSK99_97KbAsync") == 0) {
        *out_preset = FuriHalSubGhzPresetMSK99_97KbAsync;
        snprintf(out_label, label_cap, "MSK99");
        return true;
    }
    if(strcasecmp(name, "GFSK9") == 0 ||
       strcmp(name, "FuriHalSubGhzPresetGFSK9_99KbAsync") == 0) {
        *out_preset = FuriHalSubGhzPresetGFSK9_99KbAsync;
        snprintf(out_label, label_cap, "GFSK9");
        return true;
    }
    if(strcasecmp(name, "CUSTOM") == 0 ||
       strcmp(name, "Custom") == 0 ||
       strcmp(name, "FuriHalSubGhzPresetCustom") == 0) {
        size_t blen = 0;
        if(!custom_hex || !pp_hex_to_bytes(custom_hex, custom_buf, custom_cap, &blen)) {
            return false;
        }
        if(!pp_validate_custom_preset(custom_buf, blen)) {
            return false;
        }
        *out_preset = FuriHalSubGhzPresetCustom;
        *out_custom_len = blen;
        snprintf(out_label, label_cap, "CUSTOM");
        return true;
    }
    return false;
}

/* ---------------- Radio Hardware Control ---------------- */

static void pp_rx_worker_pair_cb(void* context, bool level, uint32_t duration) {
    PpBridgeApp* app = context;
    if(!app->rx_stream || duration == 0) return;
    if(duration > 5000000UL) duration = 5000000UL;
    int32_t signed_dur = level ? (int32_t)duration : -(int32_t)duration;
    if(furi_stream_buffer_send(app->rx_stream, &signed_dur, sizeof(int32_t), 0) != sizeof(int32_t)) {
        app->rx_overrun = true;
    }
}

static void pp_rx_worker_overrun_cb(void* context) {
    PpBridgeApp* app = context;
    if(!app->rx_stream) return;
    int32_t marker = 0;
    furi_stream_buffer_send(app->rx_stream, &marker, sizeof(int32_t), 0);
    app->rx_overrun = true;
}

static void pp_radio_release(PpBridgeApp* app) {
    if(app->worker) {
        if(subghz_worker_is_running(app->worker)) {
            subghz_worker_stop(app->worker);
        }
        subghz_worker_free(app->worker);
        app->worker = NULL;
    }
    if(app->device) {
        if(app->mode == PpRadioRx) {
            subghz_devices_stop_async_rx(app->device);
        }
        subghz_devices_sleep(app->device);
        if(app->ext_device) {
            subghz_devices_end(app->device);
        }
        app->device = NULL;
    }
    if(app->devices_inited) {
        subghz_devices_deinit();
        app->devices_inited = false;
    }
    if(app->charge_suppressed) {
        furi_hal_power_suppress_charge_exit();
        app->charge_suppressed = false;
    }
    pp_otg_disable(app);
    app->mode = PpRadioIdle;
    app->rssi_tenths = -1270;
}

static bool pp_radio_acquire(PpBridgeApp* app, bool ext_device, char* err_buf, size_t err_cap) {
    if(!app->devices_inited) {
        subghz_devices_init();
        app->devices_inited = true;
    }

    const SubGhzDevice* dev = NULL;
    if(ext_device) {
        pp_otg_enable(app);
        dev = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_EXT_NAME);
        if(!dev || !subghz_devices_is_connect(dev)) {
            pp_otg_disable(app);
            snprintf(err_buf, err_cap, "External CC1101 module not connected");
            return false;
        }
    } else {
        dev = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
        if(!dev) {
            snprintf(err_buf, err_cap, "Internal CC1101 unavailable");
            return false;
        }
    }

    if(ext_device && !subghz_devices_begin(dev)) {
        pp_otg_disable(app);
        snprintf(err_buf, err_cap, "Failed to initialize External CC1101");
        return false;
    }
    app->device = dev;
    app->ext_device = ext_device;
    return true;
}

static bool pp_radio_start_rx(
    PpBridgeApp* app,
    uint32_t freq_hz,
    bool ext_device,
    FuriHalSubGhzPreset preset,
    const uint8_t* custom_buf,
    size_t custom_len,
    const char* label,
    char* err_buf,
    size_t err_cap) {
    pp_radio_release(app);

    if(!pp_radio_acquire(app, ext_device, err_buf, err_cap)) {
        return false;
    }
    if(!subghz_devices_is_frequency_valid(app->device, freq_hz)) {
        pp_radio_release(app);
        snprintf(err_buf, err_cap, "Invalid frequency %lu Hz", (unsigned long)freq_hz);
        return false;
    }

    if(!app->rx_stream) {
        app->rx_stream = furi_stream_buffer_alloc(sizeof(int32_t) * PP_RX_STREAM_ITEMS, sizeof(int32_t));
    } else {
        furi_stream_buffer_reset(app->rx_stream);
    }
    app->rx_overrun = false;

    app->worker = subghz_worker_alloc();
    if(!app->worker || !app->rx_stream) {
        pp_radio_release(app);
        snprintf(err_buf, err_cap, "Out of memory allocating SubGhzWorker");
        return false;
    }
    subghz_worker_set_overrun_callback(app->worker, pp_rx_worker_overrun_cb);
    subghz_worker_set_pair_callback(app->worker, pp_rx_worker_pair_cb);
    subghz_worker_set_context(app->worker, app);

    subghz_devices_reset(app->device);
    subghz_devices_idle(app->device);

    if(preset == FuriHalSubGhzPresetCustom && custom_buf && custom_len > 0) {
        memcpy(app->custom_preset, custom_buf, custom_len);
        app->custom_preset_len = custom_len;
        subghz_devices_load_preset(app->device, FuriHalSubGhzPresetCustom, app->custom_preset);
    } else {
        app->custom_preset_len = 0;
        subghz_devices_load_preset(app->device, preset, NULL);
    }

    uint32_t real_freq = subghz_devices_set_frequency(app->device, freq_hz);
    subghz_devices_flush_rx(app->device);

    furi_hal_power_suppress_charge_enter();
    app->charge_suppressed = true;

    subghz_devices_set_rx(app->device);
    subghz_devices_start_async_rx(app->device, subghz_worker_rx_callback, app->worker);
    subghz_worker_start(app->worker);

    app->mode = PpRadioRx;
    app->freq_hz = real_freq ? real_freq : freq_hz;
    app->preset_enum = preset;
    snprintf(app->preset_label, sizeof(app->preset_label), "%s", label);
    snprintf(app->status_note, sizeof(app->status_note), "RX %s", label);
    return true;
}

static bool pp_radio_retune_rx(PpBridgeApp* app, uint32_t freq_hz, char* err_buf, size_t err_cap) {
    if(app->mode != PpRadioRx || !app->device || !app->worker) {
        snprintf(err_buf, err_cap, "RX not active");
        return false;
    }
    if(!subghz_devices_is_frequency_valid(app->device, freq_hz)) {
        snprintf(err_buf, err_cap, "Invalid frequency %lu Hz", (unsigned long)freq_hz);
        return false;
    }

    subghz_worker_stop(app->worker);
    subghz_devices_stop_async_rx(app->device);
    subghz_devices_idle(app->device);

    uint32_t real_freq = subghz_devices_set_frequency(app->device, freq_hz);
    subghz_devices_flush_rx(app->device);
    if(app->rx_stream) {
        furi_stream_buffer_reset(app->rx_stream);
    }

    subghz_devices_set_rx(app->device);
    subghz_devices_start_async_rx(app->device, subghz_worker_rx_callback, app->worker);
    subghz_worker_start(app->worker);

    app->freq_hz = real_freq ? real_freq : freq_hz;
    return true;
}

/* ---------------- Async TX Helpers ---------------- */

static LevelDuration pp_tx_ram_yield_cb(void* context) {
    PpBridgeApp* app = context;
    if(app->exiting || app->stop_session || app->tx_repeats_left == 0 || app->tx_count == 0) {
        return level_duration_reset();
    }
    if(app->tx_idx >= app->tx_count) {
        app->tx_repeats_left--;
        if(app->tx_repeats_left == 0) {
            return level_duration_reset();
        }
        app->tx_idx = 0;
        return level_duration_make(false, 25000);
    }
    int32_t d = app->tx_pulses[app->tx_idx++];
    bool lvl = (d > 0);
    uint32_t dur = (uint32_t)(d < 0 ? -(int64_t)d : (int64_t)d);
    if(dur == 0) dur = 1;
    if(dur > 0x7FFFFFFDU) dur = 0x7FFFFFFDU;
    return level_duration_make(lvl, dur);
}

static bool pp_radio_tx_ram(PpBridgeApp* app, char* err_buf, size_t err_cap) {
    if(!app->tx_ready || !app->tx_pulses || app->tx_count == 0) {
        snprintf(err_buf, err_cap, "No TX pulses queued");
        return false;
    }

    /* Snapshot previous RX state so we can restore seamlessly */
    bool was_rx = (app->mode == PpRadioRx);
    uint32_t prev_freq = app->freq_hz;
    bool prev_ext = app->ext_device;
    FuriHalSubGhzPreset prev_preset = app->preset_enum;
    uint8_t prev_custom[PP_CUSTOM_PRESET_MAX];
    size_t prev_custom_len = app->custom_preset_len;
    char prev_label[24];
    if(prev_custom_len > 0) memcpy(prev_custom, app->custom_preset, prev_custom_len);
    snprintf(prev_label, sizeof(prev_label), "%s", app->preset_label);

    pp_radio_release(app);

    if(!pp_radio_acquire(app, app->tx_ext_device, err_buf, err_cap)) {
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    if(!subghz_devices_is_frequency_valid(app->device, app->tx_freq_hz)) {
        pp_radio_release(app);
        snprintf(err_buf, err_cap, "Invalid TX frequency %lu Hz", (unsigned long)app->tx_freq_hz);
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    subghz_devices_reset(app->device);
    subghz_devices_idle(app->device);
    if(app->tx_preset_enum == FuriHalSubGhzPresetCustom && app->tx_custom_preset_len > 0) {
        subghz_devices_load_preset(app->device, FuriHalSubGhzPresetCustom, app->tx_custom_preset);
    } else {
        subghz_devices_load_preset(app->device, app->tx_preset_enum, NULL);
    }
    subghz_devices_set_frequency(app->device, app->tx_freq_hz);

    furi_hal_power_suppress_charge_enter();
    app->charge_suppressed = true;
    app->mode = PpRadioTx;
    snprintf(app->status_note, sizeof(app->status_note), "TX %lu", (unsigned long)(app->tx_freq_hz / 1000000UL));
    if(app->view_port) view_port_update(app->view_port);

    app->tx_idx = 0;
    bool tx_ok = subghz_devices_start_async_tx(app->device, pp_tx_ram_yield_cb, app);
    if(!tx_ok) {
        pp_radio_release(app);
        snprintf(err_buf, err_cap, "Transmission on this frequency is restricted in your region");
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    uint32_t waited = 0;
    while(!subghz_devices_is_async_complete_tx(app->device) &&
          !app->exiting && !app->stop_session && waited < 15000) {
        furi_delay_ms(5);
        waited += 5;
    }
    subghz_devices_stop_async_tx(app->device);
    pp_radio_release(app);

    if(was_rx && !app->exiting && !app->stop_session) {
        char ig[64];
        pp_radio_start_rx(
            app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
    } else {
        snprintf(app->status_note, sizeof(app->status_note), "Idle");
    }
    return true;
}

static bool pp_radio_tx_file(
    PpBridgeApp* app,
    const char* file_path,
    uint32_t repeat,
    bool ext_device,
    char* err_buf,
    size_t err_cap) {
    bool was_rx = (app->mode == PpRadioRx);
    uint32_t prev_freq = app->freq_hz;
    bool prev_ext = app->ext_device;
    FuriHalSubGhzPreset prev_preset = app->preset_enum;
    uint8_t prev_custom[PP_CUSTOM_PRESET_MAX];
    size_t prev_custom_len = app->custom_preset_len;
    char prev_label[24];
    if(prev_custom_len > 0) memcpy(prev_custom, app->custom_preset, prev_custom_len);
    snprintf(prev_label, sizeof(prev_label), "%s", app->preset_label);

    pp_radio_release(app);

    FlipperFormat* ff = flipper_format_file_alloc(app->storage);
    FuriString* temp_str = furi_string_alloc();
    uint32_t freq = 433920000U;
    FuriHalSubGhzPreset preset = FuriHalSubGhzPresetOok650Async;
    uint8_t custom_data[PP_CUSTOM_PRESET_MAX];
    size_t custom_len = 0;
    char lbl[24];
    bool ok = false;

    do {
        if(!flipper_format_file_open_existing(ff, file_path)) {
            snprintf(err_buf, err_cap, "Unable to open %s", file_path);
            break;
        }
        if(!flipper_format_read_header(ff, temp_str, &freq)) {
            snprintf(err_buf, err_cap, "Invalid .sub header");
            break;
        }
        if(!flipper_format_read_uint32(ff, "Frequency", &freq, 1)) {
            snprintf(err_buf, err_cap, "Missing Frequency");
            break;
        }
        if(!flipper_format_read_string(ff, "Preset", temp_str)) {
            snprintf(err_buf, err_cap, "Missing Preset");
            break;
        }

        if(strcmp(furi_string_get_cstr(temp_str), "FuriHalSubGhzPresetCustom") == 0) {
            uint32_t cnt = 0;
            flipper_format_rewind(ff);
            if(!flipper_format_get_value_count(ff, "Custom_preset_data", &cnt) ||
               cnt < 10 || cnt > PP_CUSTOM_PRESET_MAX) {
                snprintf(err_buf, err_cap, "Invalid Custom_preset_data count");
                break;
            }
            flipper_format_rewind(ff);
            if(!flipper_format_read_hex(ff, "Custom_preset_data", custom_data, cnt) ||
               !pp_validate_custom_preset(custom_data, cnt)) {
                snprintf(err_buf, err_cap, "Invalid Custom_preset_data");
                break;
            }
            preset = FuriHalSubGhzPresetCustom;
            custom_len = cnt;
        } else {
            if(!pp_resolve_preset(
                   furi_string_get_cstr(temp_str), NULL, &preset, custom_data, sizeof(custom_data), &custom_len, lbl, sizeof(lbl))) {
                snprintf(err_buf, err_cap, "Unsupported preset: %s", furi_string_get_cstr(temp_str));
                break;
            }
        }
        ok = true;
    } while(false);

    flipper_format_free(ff);
    furi_string_free(temp_str);

    if(!ok) {
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    if(!pp_radio_acquire(app, ext_device, err_buf, err_cap)) {
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    if(!subghz_devices_is_frequency_valid(app->device, freq)) {
        pp_radio_release(app);
        snprintf(err_buf, err_cap, "Invalid TX frequency %lu Hz", (unsigned long)freq);
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    subghz_devices_reset(app->device);
    subghz_devices_idle(app->device);
    subghz_devices_load_preset(
        app->device, preset, (preset == FuriHalSubGhzPresetCustom) ? custom_data : NULL);
    subghz_devices_set_frequency(app->device, freq);

    furi_hal_power_suppress_charge_enter();
    app->charge_suppressed = true;
    app->mode = PpRadioTx;

    SubGhzFileEncoderWorker* enc = subghz_file_encoder_worker_alloc();
    if(!enc) {
        pp_radio_release(app);
        snprintf(err_buf, err_cap, "Out of memory");
        if(was_rx) {
            char ig[64];
            pp_radio_start_rx(
                app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
        }
        return false;
    }

    bool tx_success = false;
    if(repeat == 0) repeat = 1;
    if(repeat > 20) repeat = 20;
    for(uint32_t r = 0; r < repeat && !app->exiting && !app->stop_session; r++) {
        if(!subghz_file_encoder_worker_start(enc, file_path, subghz_devices_get_name(app->device))) {
            snprintf(err_buf, err_cap, "Failed to start SubGhzFileEncoderWorker");
            tx_success = false;
            break;
        }
        furi_delay_ms(5);
        if(!subghz_devices_start_async_tx(
               app->device, subghz_file_encoder_worker_get_level_duration, enc)) {
            subghz_file_encoder_worker_stop(enc);
            snprintf(err_buf, err_cap, "Transmission on this frequency is restricted in your region");
            tx_success = false;
            break;
        }
        uint32_t waited = 0;
        while(!subghz_devices_is_async_complete_tx(app->device) &&
              !app->exiting && !app->stop_session && waited < 15000) {
            furi_delay_ms(10);
            waited += 10;
        }
        subghz_devices_stop_async_tx(app->device);
        subghz_file_encoder_worker_stop(enc);
        tx_success = true;
    }
    subghz_file_encoder_worker_free(enc);
    pp_radio_release(app);

    if(was_rx && !app->exiting && !app->stop_session) {
        char ig[64];
        pp_radio_start_rx(
            app, prev_freq, prev_ext, prev_preset, prev_custom, prev_custom_len, prev_label, ig, sizeof(ig));
    }
    return tx_success;
}

/* ---------------- Keystore Decryption (Enclave -> USB Session) ---------------- */

static void pp_cmd_ks_std(PpBridgeApp* app, PipeSide* pipe, const char* path) {
    SubGhzKeystore* ks = subghz_keystore_alloc();
    if(!ks) {
        pp_pipe_printf(pipe, "ERR Out of memory\r\n");
        return;
    }
    if(!subghz_keystore_load(ks, path)) {
        subghz_keystore_free(ks);
        pp_pipe_printf(pipe, "ERR Failed to load keystore: %s\r\n", path);
        return;
    }
    SubGhzKeyArray_t* arr = subghz_keystore_get_data(ks);
    size_t count = arr ? SubGhzKeyArray_size(*arr) : 0;
    pp_pipe_printf(pipe, "KS_STD_BEGIN %zu\r\n", count);
    for(size_t i = 0; i < count; i++) {
        SubGhzKey* k = SubGhzKeyArray_get(*arr, i);
        uint32_t hi = (uint32_t)(k->key >> 32);
        uint32_t lo = (uint32_t)(k->key & 0xFFFFFFFFULL);
        pp_pipe_printf(
            pipe,
            "K %08lX%08lX:%u:%s\r\n",
            (unsigned long)hi,
            (unsigned long)lo,
            (unsigned)k->type,
            pp_ks_name(k->name));
    }
    app->keys_unlocked += (uint32_t)count;
    subghz_keystore_free(ks);
    pp_pipe_printf(pipe, "KS_STD_END %zu\r\n", count);
}

static void pp_cmd_ks_raw(PpBridgeApp* app, PipeSide* pipe, const char* path) {
    FlipperFormat* ff = flipper_format_file_alloc(app->storage);
    FuriString* ftype = furi_string_alloc();
    FuriString* temp = furi_string_alloc();
    uint32_t version = 0;
    uint32_t enc = 0;
    size_t data_size = 0;
    bool header_ok = false;

    do {
        if(!flipper_format_file_open_existing(ff, path)) break;
        if(!flipper_format_read_header(ff, ftype, &version)) break;
        if(strcmp(furi_string_get_cstr(ftype), "Flipper SubGhz Keystore RAW File") != 0 ||
           version != 0) {
            break;
        }
        if(!flipper_format_read_uint32(ff, "Encryption", &enc, 1)) break;

        Stream* stream = flipper_format_get_raw_stream(ff);
        if(enc == 0) {
            /* Plain binary payload directly after header / Encrypt_data */
            uint8_t iv_skip[16];
            flipper_format_read_hex(ff, "IV", iv_skip, 16);
            flipper_format_read_string(ff, "Encrypt_data", temp);
            uint8_t nl = 0;
            if(stream_read(stream, &nl, 1) == 1) {
                if(nl == '\r') {
                    uint8_t lf = 0;
                    if(stream_read(stream, &lf, 1) == 1 && lf != '\n') {
                        stream_seek(stream, -1, StreamOffsetFromCurrent);
                    }
                } else if(nl != '\n') {
                    stream_seek(stream, -1, StreamOffsetFromCurrent);
                }
            }
            size_t total_sz = stream_size(stream);
            size_t cur_pos = stream_tell(stream);
            data_size = (total_sz > cur_pos) ? (total_sz - cur_pos) : 0;
            header_ok = (data_size > 0 && data_size <= PP_RAW_KS_MAX_BYTES);
            if(header_ok) {
                uint8_t* raw = malloc(data_size);
                if(raw) {
                    size_t got = stream_read(stream, raw, data_size);
                    if(got > 0) {
                        size_t hex_cap = got * 2 + 32;
                        char* hex_line = malloc(hex_cap);
                        if(hex_line) {
                            size_t pos = (size_t)snprintf(hex_line, hex_cap, "KS_RAW %zu ", got);
                            static const char hx[] = "0123456789ABCDEF";
                            for(size_t i = 0; i < got && pos + 2 < hex_cap; i++) {
                                hex_line[pos++] = hx[(raw[i] >> 4) & 0xF];
                                hex_line[pos++] = hx[raw[i] & 0xF];
                            }
                            hex_line[pos++] = '\r';
                            hex_line[pos++] = '\n';
                            pp_pipe_write(pipe, hex_line, pos);
                            free(hex_line);
                        } else {
                            pp_pipe_printf(pipe, "ERR Out of memory\r\n");
                        }
                    } else {
                        pp_pipe_printf(pipe, "ERR Empty RAW payload\r\n");
                    }
                    free(raw);
                } else {
                    pp_pipe_printf(pipe, "ERR Out of memory\r\n");
                }
                flipper_format_free(ff);
                furi_string_free(ftype);
                furi_string_free(temp);
                return;
            }
            break;
        }

        uint8_t iv_discard[16];
        if(!flipper_format_read_hex(ff, "IV", iv_discard, 16)) break;
        if(!flipper_format_read_string(ff, "Encrypt_data", temp)) break;

        uint8_t ch = 0;
        if(stream_read(stream, &ch, 1) != 1) break;
        if(ch == '\r') stream_read(stream, &ch, 1);
        /* If first byte was already hex (no newline skipped above), step back 1 byte */
        if(ch != '\n') stream_seek(stream, -1, StreamOffsetFromCurrent);

        size_t hex_count = 0;
        while(stream_read(stream, &ch, 1) == 1) {
            if(isxdigit((unsigned char)ch)) {
                hex_count++;
            } else {
                break;
            }
        }
        data_size = (hex_count / 2) & ~(size_t)0x0F;
        header_ok = (data_size >= 16 && data_size <= PP_RAW_KS_MAX_BYTES);
    } while(false);

    flipper_format_free(ff);
    furi_string_free(ftype);
    furi_string_free(temp);

    if(!header_ok) {
        pp_pipe_printf(pipe, "ERR Invalid or missing RAW keystore: %s\r\n", path);
        return;
    }

    uint8_t* buf = malloc(data_size);
    if(!buf) {
        pp_pipe_printf(pipe, "ERR Out of memory\r\n");
        return;
    }

    /* IMPORTANT: Always read 16-byte aligned blocks so official subghz_keystore_raw_get_data
     * never triggers its `bufer_size = ((len/16)+2)*32` assert at file end! */
    bool ok = true;
    for(size_t off = 0; off < data_size; off += 16) {
        size_t chunk = (data_size - off >= 16) ? 16 : (data_size - off);
        if(!subghz_keystore_raw_get_data(path, off, buf + off, chunk)) {
            ok = false;
            break;
        }
    }

    if(!ok) {
        free(buf);
        pp_pipe_printf(pipe, "ERR Failed to decrypt RAW keystore: %s\r\n", path);
        return;
    }

    /* Emit up to 512 bytes as hex safely (0x00 safe!) */
    size_t out_cap = data_size * 2 + 32;
    char* out = malloc(out_cap);
    if(!out) {
        free(buf);
        pp_pipe_printf(pipe, "ERR Out of memory\r\n");
        return;
    }
    size_t pos = (size_t)snprintf(out, out_cap, "KS_RAW %zu ", data_size);
    static const char hx[] = "0123456789ABCDEF";
    for(size_t i = 0; i < data_size && pos + 2 < out_cap; i++) {
        out[pos++] = hx[(buf[i] >> 4) & 0xF];
        out[pos++] = hx[buf[i] & 0xF];
    }
    out[pos++] = '\r';
    out[pos++] = '\n';
    pp_pipe_write(pipe, out, pos);
    free(out);
    free(buf);
}

static void pp_close_upload(PpBridgeApp* app) {
    if(app->upload_file) {
        storage_file_close(app->upload_file);
        storage_file_free(app->upload_file);
        app->upload_file = NULL;
    }
    app->upload_bytes = 0;
}

/* ---------------- Interactive Session Command Dispatch ---------------- */

static void pp_dispatch_line(PpBridgeApp* app, PipeSide* pipe, char* line) {
    /* Skip leading whitespace */
    char* p = line;
    while(*p == ' ' || *p == '\t') p++;
    if(!*p) return;

    /* TX_DATA carries many pulse durations on one line (48+), so parse directly without the 8-token argv cap */
    if(strncmp(p, "TX_DATA", 7) == 0 && (p[7] == ' ' || p[7] == '\t' || p[7] == '\0')) {
        if(!app->tx_ready || !app->tx_pulses) {
            pp_pipe_printf(pipe, "ERR TX_BEGIN not called\r\n");
            return;
        }
        char* cur = p + 7;
        while(*cur) {
            while(*cur == ' ' || *cur == '\t') cur++;
            if(!*cur) break;
            char* end = NULL;
            long v = strtol(cur, &end, 10);
            if(end == cur) {
                while(*cur && *cur != ' ' && *cur != '\t') cur++;
                continue;
            }
            if(v != 0) {
                if(app->tx_count >= PP_MAX_TX_PULSES) {
                    pp_pipe_printf(pipe, "ERR TX buffer full (max %d)\r\n", PP_MAX_TX_PULSES);
                    return;
                }
                app->tx_pulses[app->tx_count++] = (int32_t)v;
            }
            cur = end;
        }
        pp_pipe_printf(pipe, "OK TX_CHUNK %zu\r\n", app->tx_count);
        return;
    }

    /* Split whitespace tokens cleanly for all fixed-arity commands */
    char* argv[8] = {0};
    int argc = 0;
    while(*p && argc < 8) {
        while(*p == ' ' || *p == '\t') p++;
        if(!*p) break;
        argv[argc++] = p;
        while(*p && *p != ' ' && *p != '\t') p++;
        if(*p) *p++ = '\0';
    }
    if(argc == 0) return;

    const char* cmd = argv[0];

    if(strcmp(cmd, "PING") == 0) {
        pp_pipe_printf(pipe, "PONG pp_bridge %d ks=%s\r\n", PP_BRIDGE_VERSION, PP_KS_ABI_TAG());
        return;
    }

    if(strcmp(cmd, "QUIT") == 0) {
        app->stop_session = true;
        pp_pipe_printf(pipe, "OK BYE\r\n");
        return;
    }

    if(strcmp(cmd, "RX_START") == 0) {
        if(argc < 4) {
            pp_pipe_printf(pipe, "ERR Usage: RX_START <freq> <ext> <preset> [custom_hex]\r\n");
            return;
        }
        uint32_t freq = (uint32_t)strtoul(argv[1], NULL, 10);
        bool ext = (atoi(argv[2]) != 0);
        const char* preset_name = argv[3];
        const char* custom_hex = (argc >= 5) ? argv[4] : NULL;

        FuriHalSubGhzPreset preset = FuriHalSubGhzPresetOok650Async;
        uint8_t custom_buf[PP_CUSTOM_PRESET_MAX];
        size_t custom_len = 0;
        char lbl[24];
        if(!pp_resolve_preset(
               preset_name, custom_hex, &preset, custom_buf, sizeof(custom_buf), &custom_len, lbl, sizeof(lbl))) {
            pp_pipe_printf(pipe, "ERR Invalid preset %s\r\n", preset_name);
            return;
        }

        char err_buf[96] = {0};
        if(pp_radio_start_rx(
               app, freq, ext, preset, custom_buf, custom_len, lbl, err_buf, sizeof(err_buf))) {
            pp_pipe_printf(
                pipe,
                "OK RX %lu %s %d\r\n",
                (unsigned long)app->freq_hz,
                app->preset_label,
                app->ext_device ? 1 : 0);
        } else {
            pp_pipe_printf(pipe, "ERR %s\r\n", err_buf);
        }
        if(app->view_port) view_port_update(app->view_port);
        return;
    }

    if(strcmp(cmd, "RX_TUNE") == 0) {
        if(argc < 2) {
            pp_pipe_printf(pipe, "ERR Usage: RX_TUNE <freq>\r\n");
            return;
        }
        uint32_t freq = (uint32_t)strtoul(argv[1], NULL, 10);
        char err_buf[96] = {0};
        if(pp_radio_retune_rx(app, freq, err_buf, sizeof(err_buf))) {
            pp_pipe_printf(pipe, "OK TUNE %lu\r\n", (unsigned long)app->freq_hz);
        } else {
            pp_pipe_printf(pipe, "ERR %s\r\n", err_buf);
        }
        if(app->view_port) view_port_update(app->view_port);
        return;
    }

    if(strcmp(cmd, "RX_STOP") == 0) {
        pp_radio_release(app);
        snprintf(app->status_note, sizeof(app->status_note), "Idle");
        if(app->view_port) view_port_update(app->view_port);
        pp_pipe_printf(pipe, "OK RX_STOP\r\n");
        return;
    }

    if(strcmp(cmd, "RSSI") == 0) {
        if(app->mode == PpRadioRx && app->device) {
            float rssi = subghz_devices_get_rssi(app->device);
            app->rssi_tenths = (int32_t)(rssi * 10.0f);
            pp_pipe_printf(pipe, "R %ld\r\n", (long)app->rssi_tenths);
        } else {
            pp_pipe_printf(pipe, "R -1270\r\n");
        }
        return;
    }

    if(strcmp(cmd, "TX_BEGIN") == 0) {
        if(argc < 5) {
            pp_pipe_printf(pipe, "ERR Usage: TX_BEGIN <freq> <ext> <repeat> <preset> [custom_hex]\r\n");
            return;
        }
        uint32_t freq = (uint32_t)strtoul(argv[1], NULL, 10);
        bool ext = (atoi(argv[2]) != 0);
        uint32_t repeat = (uint32_t)strtoul(argv[3], NULL, 10);
        if(repeat == 0) repeat = 1;
        if(repeat > 20) repeat = 20;
        const char* preset_name = argv[4];
        const char* custom_hex = (argc >= 6) ? argv[5] : NULL;

        FuriHalSubGhzPreset preset = FuriHalSubGhzPresetOok650Async;
        size_t custom_len = 0;
        char lbl[24];
        if(!pp_resolve_preset(
               preset_name,
               custom_hex,
               &preset,
               app->tx_custom_preset,
               sizeof(app->tx_custom_preset),
               &custom_len,
               lbl,
               sizeof(lbl))) {
            pp_pipe_printf(pipe, "ERR Invalid TX preset %s\r\n", preset_name);
            return;
        }

        if(!app->tx_pulses) {
            app->tx_pulses = malloc(sizeof(int32_t) * PP_MAX_TX_PULSES);
        }
        if(!app->tx_pulses) {
            pp_pipe_printf(pipe, "ERR Out of memory for TX buffer\r\n");
            return;
        }
        app->tx_count = 0;
        app->tx_freq_hz = freq;
        app->tx_ext_device = ext;
        app->tx_repeats_left = repeat;
        app->tx_preset_enum = preset;
        app->tx_custom_preset_len = custom_len;
        app->tx_ready = true;
        pp_pipe_printf(pipe, "OK TX_READY\r\n");
        return;
    }

    if(strcmp(cmd, "TX_COMMIT") == 0) {
        char err_buf[96] = {0};
        size_t cnt = app->tx_count;
        uint32_t rep = app->tx_repeats_left;
        bool ok = pp_radio_tx_ram(app, err_buf, sizeof(err_buf));
        app->tx_ready = false;
        app->tx_count = 0;
        free(app->tx_pulses);
        app->tx_pulses = NULL;
        if(ok) {
            pp_pipe_printf(pipe, "OK TX_DONE %zu %lu\r\n", cnt, (unsigned long)rep);
        } else {
            pp_pipe_printf(pipe, "ERR %s\r\n", err_buf);
        }
        if(app->view_port) view_port_update(app->view_port);
        return;
    }

    if(strcmp(cmd, "TX_FILE") == 0) {
        if(argc < 2) {
            pp_pipe_printf(pipe, "ERR Usage: TX_FILE <path> [repeat] [ext]\r\n");
            return;
        }
        uint32_t repeat = (argc >= 3) ? (uint32_t)strtoul(argv[2], NULL, 10) : 1;
        bool ext = (argc >= 4) ? (atoi(argv[3]) != 0) : false;
        char err_buf[96] = {0};
        if(pp_radio_tx_file(app, argv[1], repeat, ext, err_buf, sizeof(err_buf))) {
            pp_pipe_printf(pipe, "OK TX_DONE file %lu\r\n", (unsigned long)repeat);
        } else {
            pp_pipe_printf(pipe, "ERR %s\r\n", err_buf);
        }
        return;
    }

    if(strcmp(cmd, "KS_STD") == 0) {
        if(argc < 2) {
            pp_pipe_printf(pipe, "ERR Usage: KS_STD <path>\r\n");
            return;
        }
        pp_cmd_ks_std(app, pipe, argv[1]);
        return;
    }

    if(strcmp(cmd, "KS_RAW") == 0) {
        if(argc < 2) {
            pp_pipe_printf(pipe, "ERR Usage: KS_RAW <path>\r\n");
            return;
        }
        pp_cmd_ks_raw(app, pipe, argv[1]);
        return;
    }

    if(strcmp(cmd, "UPLOAD_BEGIN") == 0) {
        pp_close_upload(app);
        storage_simply_mkdir(app->storage, PP_TMP_DIR);
        const char* dest = (argc >= 2 && strcmp(argv[1], "txsub") == 0) ? PP_TX_SUB_TMP : PP_TMP_FILE;
        app->upload_file = storage_file_alloc(app->storage);
        if(!app->upload_file ||
           !storage_file_open(app->upload_file, dest, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
            pp_close_upload(app);
            pp_pipe_printf(pipe, "ERR Cannot open temp file %s\r\n", dest);
            return;
        }
        pp_pipe_printf(pipe, "OK UPLOAD_READY\r\n");
        return;
    }

    if(strcmp(cmd, "UPLOAD_HEX") == 0) {
        if(!app->upload_file || argc < 2) {
            pp_pipe_printf(pipe, "ERR No active upload\r\n");
            return;
        }
        uint8_t* bin = malloc(512);
        if(!bin) {
            pp_pipe_printf(pipe, "ERR Out of memory\r\n");
            return;
        }
        size_t blen = 0;
        if(!pp_hex_to_bytes(argv[1], bin, 512, &blen)) {
            free(bin);
            pp_pipe_printf(pipe, "ERR Invalid hex chunk\r\n");
            return;
        }
        size_t wr = storage_file_write(app->upload_file, bin, blen);
        free(bin);
        if(wr != blen) {
            pp_pipe_printf(pipe, "ERR SD write failed\r\n");
            return;
        }
        app->upload_bytes += wr;
        pp_pipe_printf(pipe, "OK UPLOAD_CHUNK %zu\r\n", app->upload_bytes);
        return;
    }

    if(strcmp(cmd, "DECRYPT_STD_TMP") == 0) {
        size_t sz = app->upload_bytes;
        pp_close_upload(app);
        if(sz == 0) {
            storage_simply_remove(app->storage, PP_TMP_FILE);
            pp_pipe_printf(pipe, "ERR Empty upload\r\n");
            return;
        }
        pp_cmd_ks_std(app, pipe, PP_TMP_FILE);
        storage_simply_remove(app->storage, PP_TMP_FILE);
        return;
    }

    if(strcmp(cmd, "DECRYPT_RAW_TMP") == 0) {
        size_t sz = app->upload_bytes;
        pp_close_upload(app);
        if(sz == 0) {
            storage_simply_remove(app->storage, PP_TMP_FILE);
            pp_pipe_printf(pipe, "ERR Empty upload\r\n");
            return;
        }
        pp_cmd_ks_raw(app, pipe, PP_TMP_FILE);
        storage_simply_remove(app->storage, PP_TMP_FILE);
        return;
    }

    if(strcmp(cmd, "TX_FILE_TMP") == 0) {
        size_t sz = app->upload_bytes;
        pp_close_upload(app);
        if(sz == 0) {
            storage_simply_remove(app->storage, PP_TX_SUB_TMP);
            pp_pipe_printf(pipe, "ERR Empty .sub upload\r\n");
            return;
        }
        uint32_t repeat = (argc >= 2) ? (uint32_t)strtoul(argv[1], NULL, 10) : 1;
        bool ext = (argc >= 3) ? (atoi(argv[2]) != 0) : false;
        char err_buf[96] = {0};
        bool ok = pp_radio_tx_file(app, PP_TX_SUB_TMP, repeat, ext, err_buf, sizeof(err_buf));
        storage_simply_remove(app->storage, PP_TX_SUB_TMP);
        if(ok) {
            pp_pipe_printf(pipe, "OK TX_DONE file %lu\r\n", (unsigned long)repeat);
        } else {
            pp_pipe_printf(pipe, "ERR %s\r\n", err_buf);
        }
        return;
    }

    pp_pipe_printf(pipe, "ERR Unknown cmd: %s\r\n", cmd);
}

static __attribute__((noinline)) void pp_flush_rx_pulses(PpBridgeApp* app, PipeSide* pipe) {
    if(!app->rx_stream || app->mode != PpRadioRx) return;

    int32_t items[64];
    size_t got_bytes = furi_stream_buffer_receive(app->rx_stream, items, sizeof(items), 0);
    if(got_bytes < sizeof(int32_t) && !app->rx_overrun) return;

    size_t count = got_bytes / sizeof(int32_t);
    char out[768];
    size_t pos = 0;
    out[pos++] = 'P';

    if(app->rx_overrun) {
        app->rx_overrun = false;
        out[pos++] = ' ';
        out[pos++] = '.';
    }

    for(size_t i = 0; i < count; i++) {
        if(pos + 16 >= sizeof(out)) {
            out[pos++] = '\r';
            out[pos++] = '\n';
            pp_pipe_write(pipe, out, pos);
            pos = 0;
            out[pos++] = 'P';
        }
        int32_t d = items[i];
        if(d == 0) {
            out[pos++] = ' ';
            out[pos++] = '.';
        } else {
            app->pulse_count++;
            int n = snprintf(out + pos, sizeof(out) - pos, " %ld", (long)d);
            if(n > 0) pos += (size_t)n;
        }
    }

    if(pos > 1) {
        out[pos++] = '\r';
        out[pos++] = '\n';
        pp_pipe_write(pipe, out, pos);
    }
}

/* ---------------- CLI Command Callback ---------------- */

static void pp_bridge_cli(PipeSide* pipe, FuriString* args, void* context) {
    PpBridgeApp* app = context;
    if(!app) return;

    app->active_cli_calls++;
    do {
        if(app->exiting) {
            pp_pipe_printf(pipe, "ERR Exiting\r\n");
            break;
        }

        furi_string_trim(args);
        const char* arg_cstr = furi_string_get_cstr(args);

        if(strcmp(arg_cstr, "ping") == 0) {
            pp_pipe_printf(
                pipe,
                "PONG %s %d ks=%s\r\n",
                PP_CLI_CMD_NAME,
                PP_BRIDGE_VERSION,
                PP_KS_ABI_TAG());
            break;
        }

        if(strcmp(arg_cstr, "exit") == 0) {
            app->exiting = true;
            app->stop_session = true;
            pp_pipe_printf(pipe, "OK EXIT\r\n");
            break;
        }

        if(strcmp(arg_cstr, "session") != 0 && arg_cstr[0] != '\0') {
            pp_pipe_printf(pipe, "Usage: %s [ping|session|exit]\r\n", PP_CLI_CMD_NAME);
            break;
        }

        /* Enter interactive session mode */
        app->stop_session = false;
        app->session_active = true;
        if(app->view_port) view_port_update(app->view_port);

        pp_pipe_printf(pipe, "OK SESSION %d\r\n", PP_BRIDGE_VERSION);

        char* line_buf = malloc(PP_LINE_BUF_CAP);
        size_t line_len = 0;
        bool line_overflow = false;
        uint32_t last_rssi_tick = furi_get_tick();
        uint32_t last_ui_tick = last_rssi_tick;

        while(line_buf && !app->exiting && !app->stop_session &&
              pipe_state(pipe) == PipeStateOpen) {
            size_t avail = pipe_bytes_available(pipe);
            if(avail > 0) {
                uint8_t rx[128];
                size_t want = (avail > sizeof(rx)) ? sizeof(rx) : avail;
                size_t got = pipe_receive(pipe, rx, want);
                for(size_t i = 0; i < got; i++) {
                    uint8_t c = rx[i];
                    if(c == 0x03) { /* Ctrl+C */
                        app->stop_session = true;
                        break;
                    } else if(c == '\r' || c == '\n') {
                        if(line_overflow) {
                            line_overflow = false;
                            line_len = 0;
                        } else if(line_len > 0) {
                            line_buf[line_len] = '\0';
                            pp_dispatch_line(app, pipe, line_buf);
                            line_len = 0;
                        }
                    } else if(c >= 0x20 && c < 0x7F) {
                        if(line_overflow) continue;
                        if(line_len + 1 < PP_LINE_BUF_CAP) {
                            line_buf[line_len++] = (char)c;
                        } else {
                            line_len = 0;
                            line_overflow = true;
                            pp_pipe_printf(pipe, "ERR Line too long\r\n");
                        }
                    }
                }
            }

            if(app->mode == PpRadioRx) {
                pp_flush_rx_pulses(app, pipe);
                uint32_t now = furi_get_tick();
                if(now - last_rssi_tick >= furi_ms_to_ticks(150)) {
                    last_rssi_tick = now;
                    if(app->device) {
                        float rssi = subghz_devices_get_rssi(app->device);
                        app->rssi_tenths = (int32_t)(rssi * 10.0f);
                        pp_pipe_printf(pipe, "R %ld\r\n", (long)app->rssi_tenths);
                    }
                }
                if(now - last_ui_tick >= furi_ms_to_ticks(250)) {
                    last_ui_tick = now;
                    if(app->view_port) view_port_update(app->view_port);
                }
            } else {
                furi_delay_ms(5);
            }
        }

        if(line_buf) free(line_buf);

        if(app->exiting && pipe_state(pipe) == PipeStateOpen) {
            pp_pipe_printf(pipe, "EVT BYE\r\n");
        }

        pp_close_upload(app);
        storage_simply_remove(app->storage, PP_TMP_FILE);
        storage_simply_remove(app->storage, PP_TX_SUB_TMP);
        free(app->tx_pulses);
        app->tx_pulses = NULL;
        app->tx_ready = false;
        app->tx_count = 0;
        pp_radio_release(app);

        app->session_active = false;
        if(app->view_port) view_port_update(app->view_port);
    } while(false);

    app->active_cli_calls--;
}

/* ---------------- GUI ViewPort Callbacks ---------------- */

static void pp_draw_cb(Canvas* canvas, void* context) {
    PpBridgeApp* app = context;
    canvas_clear(canvas);

    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 11, "ProtoPirate USB Bridge");
    canvas_draw_line(canvas, 0, 14, 127, 14);

    canvas_set_font(canvas, FontSecondary);
    char line[64];
    snprintf(
        line,
        sizeof(line),
        "USB: %s  Ext:%s",
        app->session_active ? "SESSION ON" : "CLI READY",
        app->ext_device ? "ON" : "INT");
    canvas_draw_str(canvas, 2, 25, line);

    if(app->mode == PpRadioRx) {
        int32_t whole = app->rssi_tenths / 10;
        int32_t frac = abs((int)(app->rssi_tenths % 10));
        snprintf(
            line,
            sizeof(line),
            "RX %lu.%02luM %s (%ld.%lddBm)",
            (unsigned long)(app->freq_hz / 1000000UL),
            (unsigned long)((app->freq_hz % 1000000UL) / 10000UL),
            app->preset_label,
            (long)whole,
            (long)frac);
    } else if(app->mode == PpRadioTx) {
        snprintf(line, sizeof(line), "TX Active (%lu Hz)", (unsigned long)app->tx_freq_hz);
    } else {
        snprintf(line, sizeof(line), "Radio: Idle (FM/AM/Custom)");
    }
    canvas_draw_str(canvas, 2, 37, line);

    snprintf(
        line,
        sizeof(line),
        "Pulses:%lu  Keys:%lu",
        (unsigned long)app->pulse_count,
        (unsigned long)app->keys_unlocked);
    canvas_draw_str(canvas, 2, 49, line);

    canvas_draw_line(canvas, 0, 52, 127, 52);
    canvas_draw_str(canvas, 2, 62, "[Back] Stop Bridge & Exit");
}

static void pp_input_cb(InputEvent* event, void* context) {
    PpBridgeApp* app = context;
    if(event->type == InputTypeShort || event->type == InputTypeLong) {
        uint8_t k = (uint8_t)event->key;
        furi_message_queue_put(app->ui_queue, &k, 0);
    }
}

/* ---------------- App Entrypoint ---------------- */

int32_t pp_bridge_app(void* p) {
    UNUSED(p);

    PpBridgeApp* app = calloc(1, sizeof(PpBridgeApp));
    if(!app) return -1;
    app->lock = furi_mutex_alloc(FuriMutexTypeNormal);
    app->ui_queue = furi_message_queue_alloc(8, sizeof(uint8_t));
    app->gui = furi_record_open(RECORD_GUI);
    app->cli = furi_record_open(RECORD_CLI);
    app->storage = furi_record_open(RECORD_STORAGE);
    app->rssi_tenths = -1270;
    snprintf(app->preset_label, sizeof(app->preset_label), "IDLE");
    snprintf(app->status_note, sizeof(app->status_note), "CLI Ready");

    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, pp_draw_cb, app);
    view_port_input_callback_set(app->view_port, pp_input_cb, app);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    cli_registry_add_command_ex(
        app->cli,
        PP_CLI_CMD_NAME,
        CliCommandFlagParallelSafe | CliCommandFlagInsomniaSafe,
        pp_bridge_cli,
        app,
        PP_CLI_STACK_SIZE);

    uint8_t key = 0;
    while(!app->exiting) {
        if(furi_message_queue_get(app->ui_queue, &key, 150) == FuriStatusOk) {
            if(key == InputKeyBack) {
                app->exiting = true;
                app->stop_session = true;
            }
        }
    }

    /* Unregister command first so no new invocation starts, then wait for any active CLI call */
    cli_registry_delete_command(app->cli, PP_CLI_CMD_NAME);
    while(app->active_cli_calls > 0) {
        furi_delay_ms(10);
    }

    pp_close_upload(app);
    pp_radio_release(app);
    if(app->rx_stream) {
        furi_stream_buffer_free(app->rx_stream);
        app->rx_stream = NULL;
    }
    if(app->tx_pulses) {
        free(app->tx_pulses);
        app->tx_pulses = NULL;
    }

    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    app->view_port = NULL;

    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_CLI);
    furi_record_close(RECORD_GUI);
    furi_message_queue_free(app->ui_queue);
    furi_mutex_free(app->lock);
    free(app);

    return 0;
}
