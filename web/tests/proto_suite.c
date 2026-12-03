#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "defines.h"
#include "protopirate_app_i.h"
#include "helpers/protopirate_models.h"
#include "helpers/raw_file_reader.h"
#include "protocols/bruteforce_types.h"
#include "protocols/chrysler_v0.h"
#include "protocols/fiat_v0.h"
#include "protocols/fiat_v1.h"
#include "protocols/fiat_v2.h"
#include "protocols/ford_v0.h"
#include "protocols/ford_v1.h"
#include "protocols/ford_v2.h"
#include "protocols/ford_v3.h"
#include "protocols/honda_static.h"
#include "protocols/honda_v1.h"
#include "protocols/honda_v2.h"
#include "protocols/kia_v0.h"
#include "protocols/kia_v1.h"
#include "protocols/kia_v2.h"
#include "protocols/kia_v3_v4.h"
#include "protocols/kia_v5.h"
#include "protocols/kia_v6.h"
#include "protocols/kia_v7.h"
#include "protocols/mazda_v0.h"
#include "protocols/psa.h"
#include "protocols/renault_v0.h"
#include "protocols/renault_v1.h"
#include "protocols/scher_khan.h"
#include "protocols/star_line.h"
#include "protocols/subaru.h"
#include "protocols/vag.h"
#include "protocols/keys.h"

#include <flipper_format/flipper_format.h>
#include <furi.h>
#include <lib/subghz/devices/devices.h>
#include <lib/subghz/environment.h>
#include <lib/subghz/subghz_keystore.h>
#include <lib/subghz/subghz_setting.h>
#include <storage/storage.h>

typedef struct {
    bool decoded;
    FuriString* info_text;
    const SubGhzProtocol* proto;
} RoundtripCapture;

static void rt_callback(SubGhzProtocolDecoderBase* decoder_base, void* context) {
    RoundtripCapture* cap = (RoundtripCapture*)context;
    cap->decoded = true;
    if(decoder_base->protocol && decoder_base->protocol->decoder &&
       decoder_base->protocol->decoder->get_string) {
        if(!cap->info_text) cap->info_text = furi_string_alloc();
        decoder_base->protocol->decoder->get_string(decoder_base, cap->info_text);
    }
}

__attribute__((export_name("ts_malloc")))
void* ts_malloc_export(size_t n) {
    return malloc(n);
}

__attribute__((export_name("ts_free")))
void ts_free_export(void* p) {
    free(p);
}

__attribute__((export_name("ts_test_flipper_format_and_raw")))
int ts_test_flipper_format_and_raw(void) {
    pp_vfs_init();
    Storage* st = pp_vfs_get_storage();

    const char* path = "/ext/test_raw_suite.sub";
    FlipperFormat* ff = flipper_format_file_alloc(st);
    if(!flipper_format_file_open_always(ff, path)) return -1;
    if(!flipper_format_write_header_cstr(ff, "Flipper SubGhz RAW File", 1)) return -2;
    uint32_t freq = 433920000U;
    if(!flipper_format_write_uint32(ff, "Frequency", &freq, 1)) return -3;
    if(!flipper_format_write_string_cstr(ff, "Preset", "FuriHalSubGhzPresetOok650Async"))
        return -4;
    if(!flipper_format_write_string_cstr(ff, "Protocol", "RAW")) return -5;
    int32_t row1[] = {500, -500, 1000, -1000, 350, -700};
    int32_t row2[] = {400, -800};
    if(!flipper_format_write_int32(ff, "RAW_Data", row1, 6)) return -6;
    if(!flipper_format_write_int32(ff, "RAW_Data", row2, 2)) return -7;
    flipper_format_free(ff);

    /* Test FlipperFormat insert_or_update / delete / count */
    ff = flipper_format_string_alloc();
    flipper_format_write_header_cstr(ff, "ProtoPirate Test", 2);
    uint32_t v = 42;
    flipper_format_write_uint32(ff, "Alpha", &v, 1);
    uint8_t hx[] = {0xDE, 0xAD, 0xBE, 0xEF};
    flipper_format_write_hex(ff, "Bytes", hx, 4);
    v = 99;
    flipper_format_insert_or_update_uint32(ff, "Alpha", &v, 1);
    uint32_t rd_v = 0;
    flipper_format_rewind(ff);
    if(!flipper_format_read_uint32(ff, "Alpha", &rd_v, 1) || rd_v != 99) return -8;
    uint32_t cnt = 0;
    if(!flipper_format_get_value_count(ff, "Bytes", &cnt) || cnt != 4) return -9;
    flipper_format_delete_key(ff, "Bytes");
    if(flipper_format_key_exist(ff, "Bytes")) return -10;
    flipper_format_free(ff);

    /* Test RawFileReader streaming of the 8 pulses */
    RawFileReader* r = raw_file_reader_alloc();
    if(!raw_file_reader_open(r, path)) {
        raw_file_reader_free(r);
        return -11;
    }
    const bool exp_lvl[] = {true, false, true, false, true, false, true, false};
    const uint32_t exp_dur[] = {500, 500, 1000, 1000, 350, 700, 400, 800};
    size_t got = 0;
    bool lvl = false;
    uint32_t dur = 0;
    while(got < 8 && raw_file_reader_get_next(r, &lvl, &dur)) {
        if(lvl != exp_lvl[got] || dur != exp_dur[got]) {
            raw_file_reader_free(r);
            return -20 - (int)got;
        }
        got++;
    }
    raw_file_reader_free(r);
    return (got == 8) ? 0 : -12;
}

__attribute__((export_name("ts_test_models_db")))
int ts_test_models_db(void) {
    pp_vfs_init();
    SubGhzSetting* setting = subghz_setting_alloc();
    uint16_t cnt = car_model_get_count();
    if(cnt != 11) {
        subghz_setting_free(setting);
        return -1;
    }
    for(uint16_t idx = 1; idx <= cnt; idx++) {
        ProtoPirateCarModel m = {0};
        m.preset = calloc(1, sizeof(SubGhzRadioPreset));
        m.preset->name = furi_string_alloc();
        bool ok = car_model_get_by_index(&m, idx, cnt, setting);
        if(!ok || !m.name || strlen(m.name) == 0 || m.preset->frequency == 0) {
            subghz_setting_free(setting);
            return -100 - (int)idx;
        }
        free(m.name);
        furi_string_free(m.preset->name);
        free(m.preset->data);
        free(m.preset);
    }
    subghz_setting_free(setting);
    return (int)cnt;
}

__attribute__((export_name("ts_test_keystore_honesty")))
int ts_test_keystore_honesty(void) {
    pp_vfs_init();
    SubGhzEnvironment* env = subghz_environment_alloc();
    bool enc_loaded = subghz_environment_load_keystore(env, "/app/assets/keystore/encrypted");
    SubGhzKeystore* ks = subghz_environment_get_keystore(env);
    PpKeystoreStatus st = {0};
    pp_keystore_get_status(ks, &st);
    if(enc_loaded || !st.saw_hardware_encrypted_file || st.loaded_keys_count != 0) {
        subghz_environment_free(env);
        return -1;
    }

    const char* plain_ks =
        "Filetype: Flipper SubGhz Keystore File\n"
        "Version: 0\n"
        "Encryption: 0\n"
        "A1B2C3D4E5F60718:1:StarLine\n";
    pp_vfs_write_whole_file("/ext/test_plain_sl.ks", (const uint8_t*)plain_ks, strlen(plain_ks));
    bool plain_loaded = subghz_environment_load_keystore(env, "/ext/test_plain_sl.ks");
    pp_keystore_get_status(ks, &st);
    if(!plain_loaded || st.loaded_keys_count != 1) {
        subghz_environment_free(env);
        return -2;
    }
    SubGhzKeyArray_t* arr = subghz_keystore_get_data(ks);
    SubGhzKey* k = SubGhzKeyArray_get(*arr, 0);
    if(!k || k->key != 0xA1B2C3D4E5F60718ULL || k->type != 1 ||
       !furi_string_equal_str(k->name, "StarLine")) {
        subghz_environment_free(env);
        return -3;
    }
    subghz_environment_free(env);
    return 0;
}

static bool run_single_roundtrip(
    SubGhzEnvironment* env,
    const SubGhzProtocol* proto,
    uint32_t bits,
    const uint8_t key8[8],
    uint32_t serial,
    uint32_t btn,
    uint32_t cnt,
    uint32_t extra_type,
    bool has_extra_type,
    const uint8_t* extra_key2,
    char* msg_buf,
    size_t msg_cap) {
    if(!proto || !proto->encoder || !proto->encoder->alloc || !proto->decoder ||
       !proto->decoder->alloc) {
        snprintf(msg_buf, msg_cap, "missing encoder/decoder");
        return false;
    }

    FlipperFormat* ff = flipper_format_string_alloc();
    flipper_format_write_header_cstr(ff, "Flipper SubGhz Key File", 1);
    uint32_t freq = 433920000U;
    flipper_format_write_uint32(ff, "Frequency", &freq, 1);
    flipper_format_write_string_cstr(ff, "Preset", "FuriHalSubGhzPresetOok650Async");
    flipper_format_write_string_cstr(ff, "Protocol", proto->name);
    flipper_format_write_uint32(ff, "Bit", &bits, 1);
    flipper_format_write_hex(ff, "Key", key8, 8);
    if(extra_key2) {
        flipper_format_write_hex(ff, "Key_2", extra_key2, 8);
    }
    flipper_format_write_uint32(ff, "Serial", &serial, 1);
    flipper_format_write_uint32(ff, "Btn", &btn, 1);
    flipper_format_write_uint32(ff, "Cnt", &cnt, 1);
    if(has_extra_type) {
        flipper_format_write_uint32(ff, "Type", &extra_type, 1);
    }
    flipper_format_rewind(ff);

    void* enc = proto->encoder->alloc(env);
    if(!enc) {
        flipper_format_free(ff);
        snprintf(msg_buf, msg_cap, "enc alloc fail");
        return false;
    }
    SubGhzProtocolStatus dst = proto->encoder->deserialize(enc, ff);
    if(dst != SubGhzProtocolStatusOk) {
        proto->encoder->free(enc);
        flipper_format_free(ff);
        snprintf(msg_buf, msg_cap, "enc deserialize status=%d", (int)dst);
        return false;
    }

    size_t cap = 4096;
    size_t pcnt = 0;
    PpPulsePair* pairs = (PpPulsePair*)malloc(cap * sizeof(PpPulsePair));
    for(size_t i = 0; i < 8192; i++) {
        LevelDuration ld = proto->encoder->yield(enc);
        if(level_duration_is_reset(ld)) break;
        if(level_duration_is_wait(ld)) continue;
        bool lvl = level_duration_get_level(ld);
        uint32_t dur = level_duration_get_duration(ld);
        if(dur == 0) continue;
        if(pcnt > 0 && pairs[pcnt - 1].level == lvl) {
            pairs[pcnt - 1].duration_us += dur;
        } else {
            if(pcnt >= cap) {
                cap *= 2;
                pairs = (PpPulsePair*)realloc(pairs, cap * sizeof(PpPulsePair));
            }
            pairs[pcnt].level = lvl;
            pairs[pcnt].duration_us = dur;
            pcnt++;
        }
    }
    /* Ensure trailing quiet gap so end-of-frame detectors fire */
    if(pcnt > 0 && pairs[pcnt - 1].level) {
        if(pcnt < cap) {
            pairs[pcnt].level = false;
            pairs[pcnt].duration_us = 25000;
            pcnt++;
        }
    } else if(pcnt > 0) {
        pairs[pcnt - 1].duration_us += 25000;
    }

    proto->encoder->stop(enc);
    proto->encoder->free(enc);
    flipper_format_free(ff);

    if(pcnt < 10) {
        free(pairs);
        snprintf(msg_buf, msg_cap, "too few pulses=%zu", pcnt);
        return false;
    }

    SubGhzProtocolDecoderBase* dec = (SubGhzProtocolDecoderBase*)proto->decoder->alloc(env);
    RoundtripCapture capture = {0};
    dec->protocol = proto;
    dec->callback = rt_callback;
    dec->context = &capture;
    if(proto->decoder->reset) proto->decoder->reset(dec);

    for(size_t i = 0; i < pcnt; i++) {
        proto->decoder->feed(dec, pairs[i].level, pairs[i].duration_us);
    }
    /* Send final long idle reset pulse if not already triggered */
    if(!capture.decoded) {
        proto->decoder->feed(dec, false, 30000);
        proto->decoder->feed(dec, true, 100);
    }

    bool ok = capture.decoded;
    if(ok) {
        FlipperFormat* ser = flipper_format_string_alloc();
        FuriString* pname = furi_string_alloc_set_str("FuriHalSubGhzPresetOok650Async");
        SubGhzRadioPreset preset = {.frequency = 433920000U, .name = pname, .data = NULL, .data_size = 0};
        proto->decoder->serialize(dec, ser, &preset);
        furi_string_free(pname);
        flipper_format_free(ser);
        snprintf(msg_buf, msg_cap, "ok pulses=%zu", pcnt);
    } else {
        snprintf(msg_buf, msg_cap, "decoder did not fire (pulses=%zu)", pcnt);
    }

    if(capture.info_text) furi_string_free(capture.info_text);
    proto->decoder->free(dec);
    free(pairs);
    return ok;
}

typedef struct {
    const char* name;
    const SubGhzProtocol* proto;
    uint32_t bits;
    uint8_t key8[8];
    uint32_t serial;
    uint32_t btn;
    uint32_t cnt;
    uint32_t extra_type;
    bool has_extra_type;
    bool needs_starline_ks;
} ProtoVector;

__attribute__((export_name("ts_test_all_roundtrips")))
int ts_test_all_roundtrips(char* report_buf, size_t report_cap) {
    pp_vfs_init();
    SubGhzEnvironment* env = subghz_environment_alloc();

    /* Load a plaintext Encryption: 0 StarLine key into env for StarLine test */
    const char* sl_ks =
        "Filetype: Flipper SubGhz Keystore File\n"
        "Version: 0\n"
        "Encryption: 0\n"
        "0123456789ABCDEF:1:StarLine\n";
    pp_vfs_write_whole_file("/ext/rt_starline.ks", (const uint8_t*)sl_ks, strlen(sl_ks));
    subghz_environment_load_keystore(env, "/ext/rt_starline.ks");

    static const uint8_t k_def[8] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0};
    static const uint8_t k_kiav7[8] = {0x4C, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF1};

    const ProtoVector tests[] = {
        {"Subaru", &subaru_protocol, 64, {0x41, 0x12, 0x34, 0x56, 0x00, 0x05, 0x00, 0x00}, 0x123456, 1, 5, 0, false, false},
        {"Kia V0", &kia_protocol_v0, 61, {0}, 0x1234567, 2, 0x0042, 0, false, false},
        {"Kia V1", &kia_protocol_v1, 57, {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xE0}, 0x123456, 1, 3, 0, false, false},
        {"Kia V2", &kia_protocol_v2, 53, {0x00, 0x12, 0x34, 0x56, 0x01, 0x02, 0x03, 0x04}, 0x123456, 1, 7, 0, false, false},
        {"Kia V7", &kia_protocol_v7, 64, {0x4C, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF1}, 0x123456, 1, 9, 0, false, false},
        {"Fiat V0", &fiat_protocol_v0, 64, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Fiat V1", &fiat_v1_protocol, 102, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Ford V0", &ford_protocol_v0, 64, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Ford V1", &ford_protocol_v1, 136, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Ford V2", &ford_protocol_v2, 104, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Honda Static", &honda_static_protocol, 64, {0xAA, 0x55, 0x12, 0x34, 0x56, 0x78, 0x9A, 0x01}, 0x123456, 1, 0, 0, false, false},
        {"Honda V1", &honda_v1_protocol, 68, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Honda V2", &honda_v2_protocol, 81, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Mazda V0", &mazda_v0_protocol, 64, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Chrysler V0", &chrysler_protocol_v0, 64, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"Renault V0", &renault_v0_protocol, 64, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, false},
        {"StarLine(Enc0)", &subghz_protocol_star_line, 64, {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0x01}, 0x123456, 1, 4, 0, false, true},
    };
    (void)k_kiav7;

    size_t pos = 0;
    int passed = 0;
    int total = (int)(sizeof(tests) / sizeof(tests[0]));

    for(int i = 0; i < total; i++) {
        char msg[128] = {0};
        bool ok = run_single_roundtrip(
            env,
            tests[i].proto,
            tests[i].bits,
            tests[i].key8,
            tests[i].serial,
            tests[i].btn,
            tests[i].cnt,
            tests[i].extra_type,
            tests[i].has_extra_type,
            k_def,
            msg,
            sizeof(msg));
        if(ok) passed++;
        if(report_buf && pos + 160 < report_cap) {
            pos += (size_t)snprintf(
                report_buf + pos,
                report_cap - pos,
                "%s: %s (%s)\n",
                tests[i].name,
                ok ? "PASS" : "INFO/FAIL",
                msg);
        }
    }

    subghz_environment_free(env);
    return passed;
}

static size_t s_dummy_tx_step = 0;
static LevelDuration dummy_custom_tx_cb(void* ctx) {
    (void)ctx;
    if(s_dummy_tx_step == 0) {
        s_dummy_tx_step++;
        return level_duration_make(true, 450);
    }
    if(s_dummy_tx_step == 1) {
        s_dummy_tx_step++;
        return level_duration_make(false, 900);
    }
    return level_duration_reset();
}

__attribute__((export_name("ts_test_ram_keystore_and_custom_preset")))
int ts_test_ram_keystore_and_custom_preset(void) {
    pp_vfs_init();
    SubGhzEnvironment* env = subghz_environment_alloc();
    if(!env) return -1;
    SubGhzKeystore* ks = subghz_environment_get_keystore(env);
    if(!ks) {
        subghz_environment_free(env);
        return -2;
    }

    const char* mem_ks =
        "Filetype: Flipper SubGhz Keystore File\n"
        "Version: 0\n"
        "Encryption: 0\n"
        "AABBCCDDEEFF0011:1:TestRAMBrand\n"
        "1234567890ABCDEF:2:SecondRAMBrand\n";

    if(!subghz_keystore_load_from_memory(
           ks, (const uint8_t*)mem_ks, strlen(mem_ks), "flipper-ram")) {
        subghz_environment_free(env);
        return -3;
    }

    /* Reloading must replace cleanly without accumulating duplicates */
    if(!subghz_keystore_load_from_memory(
           ks, (const uint8_t*)mem_ks, strlen(mem_ks), "flipper-ram")) {
        subghz_environment_free(env);
        return -4;
    }

    PpKeystoreStatus st = {0};
    pp_keystore_get_status(ks, &st);
    if(st.loaded_keys_count != 2) {
        subghz_environment_free(env);
        return -5;
    }
    if(strcmp(st.source, "flipper-ram") != 0 || st.saw_hardware_encrypted_file) {
        subghz_environment_free(env);
        return -6;
    }

    /* Test 0x00-byte preservation & valid AUT64 unpacking in volatile VAG RAM keystore */
    uint8_t vag_buf[64];
    for(size_t k = 0; k < 4; k++) {
        uint8_t* p = vag_buf + k * 16;
        p[0] = (uint8_t)k; /* includes 0x00 on k=0 */
        p[1] = 0x00;       /* includes 0x00 byte inside key nibble */
        p[2] = (uint8_t)(0x12 + k);
        p[3] = 0x34;
        p[4] = 0x56;
        /* Identity pbox permutation {0..7}: 0x05, 0x39, 0x77 */
        p[5] = 0x05;
        p[6] = 0x39;
        p[7] = 0x77;
        /* Identity sbox permutation {0..15} */
        p[8] = 0x01;
        p[9] = 0x23;
        p[10] = 0x45;
        p[11] = 0x67;
        p[12] = 0x89;
        p[13] = 0xAB;
        p[14] = 0xCD;
        p[15] = 0xEF;
    }
    pp_vag_set_ram(vag_buf, sizeof(vag_buf));
    if(pp_vag_get_ram_len() != 64) {
        subghz_environment_free(env);
        return -7;
    }
    if(protopirate_vag_reload_keys() != 3 || protopirate_vag_get_loaded_count() != 3) {
        subghz_environment_free(env);
        return -8;
    }

    uint8_t check_vag[64] = {0};
    if(!subghz_keystore_raw_get_data("/app/assets/keystore/vag", 0, check_vag, sizeof(check_vag))) {
        subghz_environment_free(env);
        return -9;
    }
    if(memcmp(check_vag, vag_buf, sizeof(vag_buf)) != 0) {
        subghz_environment_free(env);
        return -10;
    }

    pp_vag_clear_ram();
    if(pp_vag_get_ram_len() != 0 || protopirate_vag_reload_keys() != 0) {
        subghz_environment_free(env);
        return -11;
    }

    /* Test Custom CC1101 Preset (46-byte Honda-like table) preservation across TX */
    uint8_t custom_regs[46] = {
        0x02, 0x0D, 0x03, 0x47, 0x08, 0x32, 0x0B, 0x06, 0x15, 0x35,
        0x14, 0x00, 0x13, 0x00, 0x12, 0x00, 0x11, 0x32, 0x10, 0x67,
        0x18, 0x18, 0x19, 0x16, 0x1D, 0x92, 0x1C, 0x40, 0x1B, 0x03,
        0x20, 0xFB, 0x22, 0x10, 0x21, 0x56,
        0x00, 0x00,
        0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    const SubGhzDevice* dev = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
    subghz_devices_load_preset(dev, FuriHalSubGhzPresetCustom, custom_regs);
    subghz_devices_set_frequency(dev, 433920000U);
    s_dummy_tx_step = 0;
    if(!subghz_devices_start_async_tx(dev, dummy_custom_tx_cb, NULL)) {
        subghz_environment_free(env);
        return -12;
    }
    subghz_devices_stop_async_tx(dev);
    if(strcmp(pp_vrf_get_tx_preset_name(), "FuriHalSubGhzPresetCustom") != 0) {
        subghz_environment_free(env);
        return -13;
    }
    char hex_out[128] = {0};
    if(!pp_vrf_get_tx_custom_preset_hex(hex_out, sizeof(hex_out))) {
        subghz_environment_free(env);
        return -14;
    }
    if(strlen(hex_out) != 92 || strncmp(hex_out, "020D0347", 8) != 0) {
        subghz_environment_free(env);
        return -15;
    }

    /* Test Hardware RSSI passthrough without synthetic jitter */
    pp_vrf_set_hw_rssi(-52.5f, true);
    float r = furi_hal_subghz_get_rssi();
    pp_vrf_set_hw_rssi(-108.0f, false);
    if(r < -52.6f || r > -52.4f) {
        subghz_environment_free(env);
        return -16;
    }

    subghz_keystore_clear(ks);
    pp_keystore_get_status(ks, &st);
    if(st.loaded_keys_count != 0) {
        subghz_environment_free(env);
        return -17;
    }

    subghz_environment_free(env);
    return 0;
}

extern ProtoPirateApp* protopirate_app_alloc(void);

bool pp_host_bf_start_psa(BruteForceState* state) {
    (void)state;
    return false;
}
bool pp_host_bf_start_hitag2(Hitag2BfState* state) {
    (void)state;
    return false;
}
void pp_host_bf_cancel(void) {
}

static bool ts_verify_emulate_header_pixels(const char* expected_proto_name) {
    pp_gui_render();
    Canvas* live_canvas = pp_gui_get_canvas(NULL);
    if(!live_canvas) return false;
    const uint8_t* live_fb = pp_canvas_get_buffer(live_canvas);

    Canvas* ref = pp_canvas_create();
    if(!ref) return false;
    canvas_clear(ref);
    canvas_draw_box(ref, 0, 0, 128, 11);
    canvas_invert_color(ref);
    canvas_set_font(ref, FontSecondary);
    canvas_draw_str_aligned(ref, 64, 2, AlignCenter, AlignTop, expected_proto_name);
    canvas_invert_color(ref);

    const uint8_t* ref_fb = pp_canvas_get_buffer(ref);
    bool match = (memcmp(live_fb, ref_fb, CANVAS_WIDTH * 11U) == 0);
    pp_canvas_destroy(ref);
    return match;
}

static int ts_run_emulate_protocol_case(
    ProtoPirateApp* app,
    const char* vfs_path,
    const char* sub_content,
    const char* expected_header_name,
    uint32_t* now_ms,
    char* err_buf,
    size_t err_cap) {
    if(!pp_vfs_write_whole_file(vfs_path, (const uint8_t*)sub_content, strlen(sub_content))) {
        snprintf(err_buf, err_cap, "failed to write fixture %s", vfs_path);
        return -10;
    }

    if(app->loaded_file_path) {
        free(app->loaded_file_path);
        app->loaded_file_path = NULL;
    }
    app->loaded_file_path = strdup(vfs_path);
    if(!app->loaded_file_path) {
        snprintf(err_buf, err_cap, "strdup loaded_file_path failed");
        return -11;
    }

    int hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "heap corrupt before emulate enter (%d)", hc);
        return -12;
    }

    const uint32_t tx_gen_before = pp_vrf_get_tx_generation();
    scene_manager_next_scene(app->scene_manager, ProtoPirateSceneEmulate);

    hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "HEAP OVERFLOW detected after emulate enter (heap_check=%d)", hc);
        return -13;
    }

    if(!ts_verify_emulate_header_pixels(expected_header_name)) {
        snprintf(
            err_buf,
            err_cap,
            "emulate LCD header did not match expected protocol '%s'",
            expected_header_name);
        return -16;
    }

    /* Trigger TX attempt via InputKeyOk Press/Release -> ProtoPirateCustomEventEmulateTransmit */
    InputEvent ev_press = {.sequence = 1, .sequence_int = 1, .key = InputKeyOk, .type = InputTypePress};
    pp_view_dispatcher_push_input(app->view_dispatcher, &ev_press);
    *now_ms += 20U;
    pp_view_dispatcher_process_tick(app->view_dispatcher, *now_ms);
    InputEvent ev_rel = {.sequence = 2, .sequence_int = 2, .key = InputKeyOk, .type = InputTypeRelease};
    pp_view_dispatcher_push_input(app->view_dispatcher, &ev_rel);
    *now_ms += 20U;
    pp_view_dispatcher_process_tick(app->view_dispatcher, *now_ms);

    hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "HEAP OVERFLOW detected after emulate TX attempt (heap_check=%d)", hc);
        return -14;
    }

    if(app->txrx->txrx_state != ProtoPirateTxRxStateIDLE) {
        snprintf(err_buf, err_cap, "unexpected TX state %d for invalid protocol", (int)app->txrx->txrx_state);
        return -15;
    }

    if(pp_vrf_get_tx_generation() != tx_gen_before) {
        snprintf(err_buf, err_cap, "TX unexpectedly triggered for invalid protocol '%s'", expected_header_name);
        return -18;
    }

    scene_manager_previous_scene(app->scene_manager);
    *now_ms += 20U;
    pp_view_dispatcher_process_tick(app->view_dispatcher, *now_ms);

    hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "heap corrupt after emulate exit (heap_check=%d)", hc);
        return -17;
    }
    return 0;
}

__attribute__((export_name("ts_test_emulate_protocol_name_bounds")))
int ts_test_emulate_protocol_name_bounds(char* err_buf, size_t err_cap) {
    pp_vfs_init();
    if(err_buf && err_cap > 0U) err_buf[0] = '\0';

    int hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "heap corrupt before app alloc (%d)", hc);
        return -1;
    }

    ProtoPirateApp* app = protopirate_app_alloc();
    if(!app) {
        snprintf(err_buf, err_cap, "protopirate_app_alloc failed");
        return -2;
    }
    app->emulate_feature_enabled = true;
    scene_manager_next_scene(app->scene_manager, ProtoPirateSceneStart);
    uint32_t now_ms = 1000U;
    pp_view_dispatcher_process_tick(app->view_dispatcher, now_ms);

    /* Case 1: 200-char Protocol: value (far exceeds PROTOPIRATE_PROTOCOL_NAME_MAX == 15) */
    char long_proto[201];
    const char* prefix = "OverlongProto_"; /* 14 chars == PROTOPIRATE_PROTOCOL_NAME_MAX - 1 */
    memcpy(long_proto, prefix, 14U);
    memset(long_proto + 14U, 'A', 186U);
    long_proto[200] = '\0';

    char sub_overlong[512];
    snprintf(
        sub_overlong,
        sizeof(sub_overlong),
        "Filetype: Flipper SubGhz Key File\n"
        "Version: 1\n"
        "Frequency: 433920000\n"
        "Preset: FuriHalSubGhzPresetOok650Async\n"
        "Protocol: %s\n"
        "Bit: 64\n"
        "Key: 41 12 34 56 00 05 00 00\n"
        "Serial: 1193046\n"
        "Btn: 1\n"
        "Cnt: 5\n",
        long_proto);

    int rc = ts_run_emulate_protocol_case(
        app,
        "/ext/apps_data/proto_pirate/saved/t1_overlong_protocol.sub",
        sub_overlong,
        "OverlongProto_",
        &now_ms,
        err_buf,
        err_cap);
    if(rc != 0) {
        return rc;
    }

    /* Case 2: Exact boundary 15-char Protocol: value -> truncated to 14 chars + NUL */
    const char* sub_boundary =
        "Filetype: Flipper SubGhz Key File\n"
        "Version: 1\n"
        "Frequency: 433920000\n"
        "Preset: FuriHalSubGhzPresetOok650Async\n"
        "Protocol: BoundaryProto15\n"
        "Bit: 64\n"
        "Key: 41 12 34 56 00 05 00 00\n"
        "Serial: 1193046\n"
        "Btn: 1\n"
        "Cnt: 5\n";

    rc = ts_run_emulate_protocol_case(
        app,
        "/ext/apps_data/proto_pirate/saved/t1_boundary_protocol.sub",
        sub_boundary,
        "BoundaryProto1",
        &now_ms,
        err_buf,
        err_cap);
    if(rc != 0) {
        return rc - 100;
    }

    /* Case 3: Missing Protocol: key -> must keep "Unknown" fallback instead of overwriting with "" */
    const char* sub_missing =
        "Filetype: Flipper SubGhz Key File\n"
        "Version: 1\n"
        "Frequency: 433920000\n"
        "Preset: FuriHalSubGhzPresetOok650Async\n"
        "Bit: 64\n"
        "Key: 41 12 34 56 00 05 00 00\n"
        "Serial: 1193046\n"
        "Btn: 1\n"
        "Cnt: 5\n";

    rc = ts_run_emulate_protocol_case(
        app,
        "/ext/apps_data/proto_pirate/saved/t1_missing_protocol.sub",
        sub_missing,
        "Unknown",
        &now_ms,
        err_buf,
        err_cap);
    if(rc != 0) {
        return rc - 200;
    }

    protopirate_app_free(app);
    hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "heap corrupt after app free (%d)", hc);
        return -300;
    }
    return 0;
}

static int s_rx_reentrant_calls = 0;
static const SubGhzDevice* s_rx_reentrant_dev = NULL;

static void ts_rx_stop_on_first_pulse_cb(bool level, uint32_t duration, void* context) {
    (void)level;
    (void)duration;
    (void)context;
    s_rx_reentrant_calls++;
    subghz_devices_stop_async_rx(s_rx_reentrant_dev);
}

__attribute__((export_name("ts_test_shim_hardening")))
int ts_test_shim_hardening(char* err_buf, size_t err_cap) {
    pp_vfs_init();
    if(err_buf && err_cap > 0U) err_buf[0] = '\0';

    Storage* st = pp_vfs_get_storage();

    /* 1. VFS open File* and storage_common_rename across g_nodes reallocations (64 -> 128 -> 256) */
    File* open_f = storage_file_alloc(st);
    if(!open_f ||
       !storage_file_open(open_f, "/ext/test_uaf/open_handle.txt", FSAM_READ_WRITE, FSOM_CREATE_ALWAYS)) {
        storage_file_free(open_f);
        snprintf(err_buf, err_cap, "failed to open open_handle.txt");
        return -1;
    }
    if(storage_file_write(open_f, "HEAD:", 5) != 5) {
        storage_file_free(open_f);
        snprintf(err_buf, err_cap, "failed initial write to open_handle.txt");
        return -2;
    }

    char path_buf[128];
    for(int i = 0; i < 140; i++) {
        snprintf(path_buf, sizeof(path_buf), "/ext/test_uaf/dir_%03d/f_%03d.txt", i / 10, i);
        const char* body = "x";
        if(!pp_vfs_write_whole_file(path_buf, (const uint8_t*)body, 1)) {
            storage_file_free(open_f);
            snprintf(err_buf, err_cap, "failed creating VFS node %d", i);
            return -3;
        }
    }

    if(storage_file_write(open_f, "TAIL", 4) != 4) {
        storage_file_free(open_f);
        snprintf(err_buf, err_cap, "write to open File* after g_nodes realloc failed");
        return -4;
    }
    storage_file_seek(open_f, 0, true);
    char rd[16] = {0};
    size_t got = storage_file_read(open_f, rd, sizeof(rd) - 1);
    storage_file_free(open_f);
    if(got != 9 || strcmp(rd, "HEAD:TAIL") != 0) {
        snprintf(err_buf, err_cap, "open File* corrupted across realloc: got='%s' (%zu)", rd, got);
        return -5;
    }

    /* Rename source into brand-new deep parent directories while crossing g_nodes realloc threshold */
    const char* rename_payload = "ATOMIC_PAYLOAD_123";
    if(!pp_vfs_write_whole_file(
           "/ext/test_uaf/rename_src.txt", (const uint8_t*)rename_payload, strlen(rename_payload))) {
        snprintf(err_buf, err_cap, "failed writing rename_src.txt");
        return -6;
    }
    for(int i = 0; i < 120; i++) {
        snprintf(path_buf, sizeof(path_buf), "/ext/test_uaf/pad_%03d.txt", i);
        pp_vfs_write_whole_file(path_buf, (const uint8_t*)"p", 1);
    }
    FS_Error ren_err = storage_common_rename(
        st,
        "/ext/test_uaf/rename_src.txt",
        "/ext/test_uaf/new_a/new_b/new_c/new_d/new_e/new_f/renamed.txt");
    if(ren_err != FSE_OK) {
        snprintf(err_buf, err_cap, "storage_common_rename failed (%d)", (int)ren_err);
        return -7;
    }
    if(storage_common_exists(st, "/ext/test_uaf/rename_src.txt")) {
        snprintf(err_buf, err_cap, "old rename path still exists");
        return -8;
    }
    const uint8_t* rdata = NULL;
    size_t rsz = 0;
    if(!pp_vfs_read_whole_file(
           "/ext/test_uaf/new_a/new_b/new_c/new_d/new_e/new_f/renamed.txt", &rdata, &rsz) ||
       rsz != strlen(rename_payload) || memcmp(rdata, rename_payload, rsz) != 0) {
        snprintf(err_buf, err_cap, "renamed file content mismatch");
        return -9;
    }

    /* 2. Exact 256-byte (non-NUL-terminated cap) RAW file + INT32_MIN in SubGhzFileEncoderWorker */
    const char* raw_tail = "RAW_Data: 500 -500 -2147483648 400";
    char raw_exact[256];
    const char* raw_hdr =
        "Filetype: Flipper SubGhz RAW File\nVersion: 1\nFrequency: 433920000\nProtocol: RAW\n# ";
    size_t hdr_len = strlen(raw_hdr);
    size_t tail_len = strlen(raw_tail);
    size_t pad_len = sizeof(raw_exact) - hdr_len - 1U - tail_len;
    memcpy(raw_exact, raw_hdr, hdr_len);
    memset(raw_exact + hdr_len, '9', pad_len);
    raw_exact[hdr_len + pad_len] = '\n';
    memcpy(raw_exact + hdr_len + pad_len + 1U, raw_tail, tail_len);

    if(!pp_vfs_write_whole_file(
           "/ext/test_uaf/exact256_raw.sub", (const uint8_t*)raw_exact, sizeof(raw_exact))) {
        snprintf(err_buf, err_cap, "failed writing exact256_raw.sub");
        return -10;
    }
    SubGhzFileEncoderWorker* enc_w = subghz_file_encoder_worker_alloc();
    if(!enc_w || !subghz_file_encoder_worker_start(enc_w, "/ext/test_uaf/exact256_raw.sub", NULL)) {
        subghz_file_encoder_worker_free(enc_w);
        snprintf(err_buf, err_cap, "subghz_file_encoder_worker_start failed on exact256_raw.sub");
        return -11;
    }
    uint32_t expect_durs[4] = {500U, 500U, LevelDurationWait - 1U, 400U};
    bool expect_lvls[4] = {true, false, false, true};
    for(int i = 0; i < 4; i++) {
        LevelDuration ld = subghz_file_encoder_worker_get_level_duration(enc_w);
        if(level_duration_is_reset(ld) || level_duration_get_level(ld) != expect_lvls[i] ||
           level_duration_get_duration(ld) != expect_durs[i]) {
            subghz_file_encoder_worker_free(enc_w);
            snprintf(
                err_buf,
                err_cap,
                "RAW encoder pulse %d mismatch: lvl=%d dur=%lu",
                i,
                (int)level_duration_get_level(ld),
                (unsigned long)level_duration_get_duration(ld));
            return -12;
        }
    }
    if(!level_duration_is_reset(subghz_file_encoder_worker_get_level_duration(enc_w))) {
        subghz_file_encoder_worker_free(enc_w);
        snprintf(err_buf, err_cap, "RAW encoder did not terminate cleanly after 4 pulses");
        return -13;
    }
    subghz_file_encoder_worker_free(enc_w);

    /* 3. pp_vrf_pump_rx re-entrancy when callback calls subghz_devices_stop_async_rx */
    s_rx_reentrant_calls = 0;
    s_rx_reentrant_dev = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
    PpPulsePair q_pulses[4] = {{true, 300}, {false, 300}, {true, 300}, {false, 300}};
    pp_vrf_enqueue_rx_pulses(q_pulses, 4, 433920000U);
    subghz_devices_start_async_rx(s_rx_reentrant_dev, ts_rx_stop_on_first_pulse_cb, NULL);
    pp_vrf_pump_rx(10);
    pp_vrf_clear_rx_queue();
    if(s_rx_reentrant_calls != 1) {
        snprintf(err_buf, err_cap, "re-entrant RX stop fired %d times (expected 1)", s_rx_reentrant_calls);
        return -14;
    }

    /* 4. libc hardening: fmt_float large values (no WASM MVP trap), strtod huge exp, strtoll LLONG_MIN, malloc wrap */
    char fbuf[64];
    snprintf(fbuf, sizeof(fbuf), "%.6f", 1e15);
    if(strcmp(fbuf, "1000000000000000.000000") != 0) {
        snprintf(err_buf, err_cap, "fmt_float 1e15 mismatch: '%s'", fbuf);
        return -15;
    }
    snprintf(fbuf, sizeof(fbuf), "%.2f", 1e30);
    if(strcmp(fbuf, "1.00e+30") != 0) {
        snprintf(err_buf, err_cap, "fmt_float 1e30 mismatch: '%s'", fbuf);
        return -16;
    }
    char* endp = NULL;
    double big_d = strtod("1e999999999", &endp);
    if(!isinf(big_d) || big_d <= 0.0) {
        snprintf(err_buf, err_cap, "strtod 1e999999999 did not return +inf");
        return -17;
    }
    double tiny_d = strtod("1e-999999999", &endp);
    if(tiny_d != 0.0) {
        snprintf(err_buf, err_cap, "strtod 1e-999999999 did not return 0.0");
        return -18;
    }
    long long min_ll = strtoll("-9223372036854775808", &endp, 10);
    if(min_ll != LLONG_MIN) {
        snprintf(err_buf, err_cap, "strtoll LLONG_MIN mismatch");
        return -19;
    }
    void* (*volatile raw_malloc)(size_t) = malloc;
    void* wrap_p = raw_malloc((size_t)-4);
    if(wrap_p != NULL) {
        free(wrap_p);
        snprintf(err_buf, err_cap, "malloc((size_t)-4) unexpectedly succeeded");
        return -20;
    }

    /* Cleanup test directory & verify allocator integrity */
    storage_simply_remove_recursive(st, "/ext/test_uaf");
    int hc = pp_libc_heap_check();
    if(hc != 0) {
        snprintf(err_buf, err_cap, "heap corrupt after shim hardening tests (%d)", hc);
        return -21;
    }
    return 0;
}



