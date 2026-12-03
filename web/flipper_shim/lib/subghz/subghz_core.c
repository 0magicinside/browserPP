#include <ctype.h>
#include <furi.h>
#include <lib/subghz/devices/devices.h>
#include <lib/subghz/environment.h>
#include <lib/subghz/receiver.h>
#include <lib/subghz/subghz_file_encoder_worker.h>
#include <lib/subghz/subghz_keystore.h>
#include <lib/subghz/subghz_setting.h>
#include <lib/subghz/subghz_worker.h>
#include <lib/subghz/transmitter.h>
#include <storage/storage.h>
#include <stdlib.h>
#include <string.h>

/* Match struct SubGhzKeystore layout defined in protocols/keeloq_common.h */
struct SubGhzKeystore {
    SubGhzKeyArray_t data;
    const char* mfname;
    uint8_t kl_type;
    bool saw_hardware_encrypted_file;
    char last_path[128];
    char source[32];
};

/* ---------------- Built-in CC1101 Preset Register Blobs ---------------- */

const uint8_t subghz_preset_ook_270khz[] = {
    0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06, 0x14, 0x00, 0x13, 0x00, 0x12, 0x30,
    0x11, 0x32, 0x10, 0xC7, 0x15, 0x00, 0x18, 0x18, 0x19, 0x16, 0x1D, 0x91, 0x1C, 0x00,
    0x1B, 0x07, 0x20, 0xFB, 0x22, 0x11, 0x21, 0xB6, 0x00, 0x00,
    0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const uint8_t subghz_preset_ook_58khz[] = {
    0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06, 0x14, 0x00, 0x13, 0x00, 0x12, 0x30,
    0x11, 0x32, 0x10, 0xF7, 0x15, 0x00, 0x18, 0x18, 0x19, 0x16, 0x1D, 0x91, 0x1C, 0x00,
    0x1B, 0x07, 0x20, 0xFB, 0x22, 0x11, 0x21, 0xB6, 0x00, 0x00,
    0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const uint8_t subghz_preset_ook_650khz[] = {
    0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06, 0x14, 0x00, 0x13, 0x00, 0x12, 0x30,
    0x11, 0x32, 0x10, 0x17, 0x15, 0x00, 0x18, 0x18, 0x19, 0x18, 0x1D, 0x91, 0x1C, 0x00,
    0x1B, 0x07, 0x20, 0xFB, 0x22, 0x11, 0x21, 0xB6, 0x00, 0x00,
    0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t preset_2fsk_238khz[] = {
    0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06, 0x14, 0x00, 0x13, 0x00, 0x12, 0x04,
    0x11, 0x32, 0x10, 0x67, 0x15, 0x14, 0x18, 0x18, 0x19, 0x16, 0x1D, 0x92, 0x1C, 0x40,
    0x1B, 0x03, 0x20, 0xFB, 0x22, 0x10, 0x21, 0x56, 0x00, 0x00,
    0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t preset_2fsk_12khz[] = {
    0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06, 0x14, 0x00, 0x13, 0x00, 0x12, 0x04,
    0x11, 0x32, 0x10, 0x67, 0x15, 0x30, 0x18, 0x18, 0x19, 0x16, 0x1D, 0x92, 0x1C, 0x40,
    0x1B, 0x03, 0x20, 0xFB, 0x22, 0x10, 0x21, 0x56, 0x00, 0x00,
    0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const uint8_t preset_2fsk_476khz[] = {
    0x02, 0x0D, 0x03, 0x07, 0x08, 0x32, 0x0B, 0x06, 0x14, 0x00, 0x13, 0x00, 0x12, 0x04,
    0x11, 0x32, 0x10, 0xE9, 0x15, 0x32, 0x18, 0x18, 0x19, 0x16, 0x1D, 0x92, 0x1C, 0x40,
    0x1B, 0x03, 0x20, 0xFB, 0x22, 0x10, 0x21, 0x56, 0x00, 0x00,
    0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

/* ---------------- SubGhzSetting ---------------- */

typedef struct {
    const char* name;
    const uint8_t* data;
    size_t data_size;
} PresetEntry;

static const uint32_t g_default_freqs[] = {
    300000000U, 303875000U, 304250000U, 310000000U, 315000000U, 318000000U,
    390000000U, 418000000U, 433075000U, 433420000U, 433920000U, 434420000U,
    434775000U, 438900000U, 868350000U, 868865000U, 915000000U,
};

static const uint32_t g_hopper_freqs[] = {
    315000000U, 433920000U, 434420000U, 868350000U,
};

static const PresetEntry g_default_presets[] = {
    {"AM270", subghz_preset_ook_270khz, sizeof(subghz_preset_ook_270khz)},
    {"AM650", subghz_preset_ook_650khz, sizeof(subghz_preset_ook_650khz)},
    {"FM238", preset_2fsk_238khz, sizeof(preset_2fsk_238khz)},
    {"FM12K", preset_2fsk_12khz, sizeof(preset_2fsk_12khz)},
    {"FM476", preset_2fsk_476khz, sizeof(preset_2fsk_476khz)},
    /* Also map full Flipper preset names transparently in lookup */
};

struct SubGhzSetting {
    uint32_t freqs[32];
    size_t freq_count;
    size_t default_freq_idx;
    uint32_t hopper_freqs[16];
    size_t hopper_count;
};

SubGhzSetting* subghz_setting_alloc(void) {
    SubGhzSetting* s = (SubGhzSetting*)calloc(1, sizeof(SubGhzSetting));
    if(!s) return NULL;
    s->freq_count = COUNT_OF(g_default_freqs);
    memcpy(s->freqs, g_default_freqs, sizeof(g_default_freqs));
    s->default_freq_idx = 10; /* 433920000 */
    s->hopper_count = COUNT_OF(g_hopper_freqs);
    memcpy(s->hopper_freqs, g_hopper_freqs, sizeof(g_hopper_freqs));
    return s;
}

void subghz_setting_free(SubGhzSetting* instance) {
    free(instance);
}

void subghz_setting_load(SubGhzSetting* instance, const char* file_path) {
    (void)instance;
    (void)file_path;
}

size_t subghz_setting_get_frequency_count(SubGhzSetting* instance) {
    return instance ? instance->freq_count : 0;
}

uint32_t subghz_setting_get_frequency(SubGhzSetting* instance, size_t idx) {
    if(!instance || idx >= instance->freq_count) return 433920000U;
    return instance->freqs[idx];
}

size_t subghz_setting_get_frequency_default_index(SubGhzSetting* instance) {
    return instance ? instance->default_freq_idx : 0;
}

uint32_t subghz_setting_get_default_frequency(SubGhzSetting* instance) {
    if(!instance) return 433920000U;
    return instance->freqs[instance->default_freq_idx];
}

bool subghz_setting_is_frequency_valid(SubGhzSetting* instance, uint32_t frequency) {
    (void)instance;
    return furi_hal_subghz_is_frequency_valid(frequency);
}

size_t subghz_setting_get_hopper_frequency_count(SubGhzSetting* instance) {
    return instance ? instance->hopper_count : 0;
}

uint32_t subghz_setting_get_hopper_frequency(SubGhzSetting* instance, size_t idx) {
    if(!instance || idx >= instance->hopper_count) return 433920000U;
    return instance->hopper_freqs[idx];
}

size_t subghz_setting_get_preset_count(SubGhzSetting* instance) {
    (void)instance;
    return COUNT_OF(g_default_presets);
}

const char* subghz_setting_get_preset_name(SubGhzSetting* instance, size_t idx) {
    (void)instance;
    if(idx >= COUNT_OF(g_default_presets)) return "AM650";
    return g_default_presets[idx].name;
}

uint8_t* subghz_setting_get_preset_data(SubGhzSetting* instance, size_t idx) {
    (void)instance;
    if(idx >= COUNT_OF(g_default_presets)) return (uint8_t*)subghz_preset_ook_650khz;
    return (uint8_t*)g_default_presets[idx].data;
}

uint8_t subghz_protocol_decoder_base_get_hash_data(SubGhzProtocolDecoderBase* decoder_base) {
    if(decoder_base && decoder_base->protocol && decoder_base->protocol->decoder &&
       decoder_base->protocol->decoder->get_hash_data) {
        return decoder_base->protocol->decoder->get_hash_data(decoder_base);
    }
    return 0;
}

void subghz_protocol_decoder_base_get_string(
    SubGhzProtocolDecoderBase* decoder_base,
    FuriString* output) {
    if(decoder_base && decoder_base->protocol && decoder_base->protocol->decoder &&
       decoder_base->protocol->decoder->get_string) {
        decoder_base->protocol->decoder->get_string(decoder_base, output);
    }
}

SubGhzProtocolStatus subghz_protocol_decoder_base_serialize(
    SubGhzProtocolDecoderBase* decoder_base,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    if(decoder_base && decoder_base->protocol && decoder_base->protocol->decoder &&
       decoder_base->protocol->decoder->serialize) {
        return decoder_base->protocol->decoder->serialize(decoder_base, flipper_format, preset);
    }
    return SubGhzProtocolStatusError;
}

SubGhzProtocolStatus subghz_protocol_decoder_base_deserialize(
    SubGhzProtocolDecoderBase* decoder_base,
    FlipperFormat* flipper_format) {
    if(decoder_base && decoder_base->protocol && decoder_base->protocol->decoder &&
       decoder_base->protocol->decoder->deserialize) {
        return decoder_base->protocol->decoder->deserialize(decoder_base, flipper_format);
    }
    return SubGhzProtocolStatusError;
}

size_t subghz_setting_get_preset_data_size(SubGhzSetting* instance, size_t idx) {
    (void)instance;
    if(idx >= COUNT_OF(g_default_presets)) return sizeof(subghz_preset_ook_650khz);
    return g_default_presets[idx].data_size;
}

int subghz_setting_get_inx_preset_by_name(SubGhzSetting* instance, const char* preset_name) {
    (void)instance;
    if(!preset_name) return -1;
    if(strcmp(preset_name, "AM270") == 0 ||
       strcmp(preset_name, "FuriHalSubGhzPresetOok270Async") == 0)
        return 0;
    if(strcmp(preset_name, "AM650") == 0 ||
       strcmp(preset_name, "FuriHalSubGhzPresetOok650Async") == 0)
        return 1;
    if(strcmp(preset_name, "FM238") == 0 ||
       strcmp(preset_name, "FuriHalSubGhzPreset2FSKDev238Async") == 0)
        return 2;
    if(strcmp(preset_name, "FM12K") == 0 ||
       strcmp(preset_name, "FuriHalSubGhzPreset2FSKDev12KAsync") == 0)
        return 3;
    if(strcmp(preset_name, "FM476") == 0 ||
       strcmp(preset_name, "FuriHalSubGhzPreset2FSKDev476Async") == 0)
        return 4;
    return -1;
}

/* ---------------- SubGhzKeystore (Honest Encryption: 0 & Encryption: 1 handling) ---------------- */

SubGhzKeystore* subghz_keystore_alloc(void) {
    SubGhzKeystore* ks = (SubGhzKeystore*)calloc(1, sizeof(SubGhzKeystore));
    if(ks) {
        SubGhzKeyArray_init(ks->data);
        ks->mfname = "";
        ks->kl_type = 0;
    }
    return ks;
}

void subghz_keystore_free(SubGhzKeystore* instance) {
    if(!instance) return;
    for(size_t i = 0; i < SubGhzKeyArray_size(instance->data); i++) {
        SubGhzKey* k = SubGhzKeyArray_get(instance->data, i);
        if(k && k->name) furi_string_free(k->name);
    }
    SubGhzKeyArray_clear(instance->data);
    free(instance);
}

static bool parse_keystore_header(
    const uint8_t* raw,
    size_t sz,
    uint32_t* out_enc,
    size_t* out_body_offset) {
    size_t pos = 0;
    if(sz >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) {
        pos = 3;
    }
    bool saw_filetype = false;
    bool saw_enc = false;
    uint32_t enc = 0;
    while(pos < sz) {
        size_t lstart = pos;
        while(pos < sz && raw[pos] != '\n') pos++;
        size_t lend = pos;
        while(lend > lstart &&
              (raw[lend - 1] == '\r' || raw[lend - 1] == ' ' || raw[lend - 1] == '\t')) {
            lend--;
        }
        if(pos < sz && raw[pos] == '\n') pos++;
        while(lstart < lend && (raw[lstart] == ' ' || raw[lstart] == '\t')) lstart++;

        size_t llen = lend - lstart;
        char line[192];
        if(llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, raw + lstart, llen);
        line[llen] = '\0';

        if(strncmp(line, "Filetype:", 9) == 0) {
            saw_filetype = strstr(line, "Keystore") != NULL;
            if(saw_filetype && saw_enc && enc == 0) {
                *out_enc = 0;
                *out_body_offset = pos;
                return true;
            }
        } else if(strncmp(line, "Version:", 8) == 0) {
            continue;
        } else if(strncmp(line, "Encryption:", 11) == 0) {
            saw_enc = true;
            enc = (uint32_t)strtoul(line + 11, NULL, 10);
            if(enc == 0 && saw_filetype) {
                *out_enc = 0;
                *out_body_offset = pos;
                return true;
            }
        } else if(strncmp(line, "IV:", 3) == 0) {
            *out_enc = enc;
            *out_body_offset = pos;
            return saw_filetype;
        } else if(llen > 0 && line[0] != '#') {
            /* Plain data began before explicit IV */
            *out_enc = enc;
            *out_body_offset = lstart;
            return saw_filetype;
        }
    }
    *out_enc = enc;
    *out_body_offset = pos;
    return saw_filetype;
}

#define PP_RAM_VAG_MAX 512
static uint8_t g_ram_vag_bytes[PP_RAM_VAG_MAX];
static size_t g_ram_vag_len = 0;

void pp_vag_clear_ram(void) {
    memset(g_ram_vag_bytes, 0, sizeof(g_ram_vag_bytes));
    g_ram_vag_len = 0;
}

void pp_vag_set_ram(const uint8_t* data, size_t size) {
    pp_vag_clear_ram();
    if(!data || size == 0) return;
    size_t n = size;
    if(n > PP_RAM_VAG_MAX) n = PP_RAM_VAG_MAX;
    memcpy(g_ram_vag_bytes, data, n);
    g_ram_vag_len = n;
}

size_t pp_vag_get_ram_len(void) {
    return g_ram_vag_len;
}

static uint8_t* g_ram_std_bytes = NULL;
static size_t g_ram_std_len = 0;
static size_t g_ram_std_key_count = 0;

void pp_std_ks_clear_ram(void) {
    if(g_ram_std_bytes) {
        memset(g_ram_std_bytes, 0, g_ram_std_len);
        free(g_ram_std_bytes);
        g_ram_std_bytes = NULL;
    }
    g_ram_std_len = 0;
    g_ram_std_key_count = 0;
}

void subghz_keystore_clear(SubGhzKeystore* instance) {
    if(!instance) return;
    for(size_t i = 0; i < SubGhzKeyArray_size(instance->data); i++) {
        SubGhzKey* k = SubGhzKeyArray_get(instance->data, i);
        if(k && k->name) furi_string_free(k->name);
    }
    SubGhzKeyArray_clear(instance->data);
    instance->saw_hardware_encrypted_file = false;
    instance->last_path[0] = '\0';
    instance->source[0] = '\0';
}

static size_t parse_keystore_plaintext(
    SubGhzKeystore* instance,
    const uint8_t* raw,
    size_t body_off,
    size_t sz) {
    /* Parse plaintext lines: "<hex_key>:<type>:<name>" */
    size_t pos = body_off;
    size_t loaded = 0;
    while(pos < sz) {
        size_t lstart = pos;
        while(pos < sz && raw[pos] != '\n') pos++;
        size_t lend = pos;
        while(lend > lstart &&
              (raw[lend - 1] == '\r' || raw[lend - 1] == ' ' || raw[lend - 1] == '\t')) {
            lend--;
        }
        if(pos < sz && raw[pos] == '\n') pos++;
        while(lstart < lend && (raw[lstart] == ' ' || raw[lstart] == '\t')) lstart++;
        if(lstart >= lend || raw[lstart] == '#') continue;

        size_t llen = lend - lstart;
        char line[192];
        if(llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, raw + lstart, llen);
        line[llen] = '\0';

        char* c1 = strchr(line, ':');
        if(!c1) continue;
        *c1++ = '\0';
        char* c2 = strchr(c1, ':');
        if(!c2) continue;
        *c2++ = '\0';

        SubGhzKey k;
        k.key = strtoull(line, NULL, 16);
        k.type = (uint16_t)strtoul(c1, NULL, 0);
        k.name = furi_string_alloc_set_str(c2);
        SubGhzKeyArray_push_back(instance->data, k);
        loaded++;
    }
    return loaded;
}

bool subghz_keystore_load_from_memory(
    SubGhzKeystore* instance,
    const uint8_t* data,
    size_t size,
    const char* source_label) {
    if(!instance) return false;
    subghz_keystore_clear(instance);
    if(!data || size == 0) return false;

    const char* label = (source_label && source_label[0]) ? source_label : "ram";
    snprintf(instance->last_path, sizeof(instance->last_path), "%s", label);
    snprintf(instance->source, sizeof(instance->source), "%s", label);

    uint32_t enc = 0;
    size_t body_off = 0;
    if(!parse_keystore_header(data, size, &enc, &body_off)) {
        FURI_LOG_W("Keystore", "Invalid in-memory keystore header (%s)", label);
        return false;
    }
    if(enc != 0) {
        instance->saw_hardware_encrypted_file = true;
        snprintf(instance->source, sizeof(instance->source), "encrypted");
        FURI_LOG_W("Keystore", "In-memory keystore is still encrypted (Encryption: %lu)", (unsigned long)enc);
        return false;
    }

    size_t loaded = parse_keystore_plaintext(instance, data, body_off, size);
    FURI_LOG_I("Keystore", "Loaded %zu plaintext keys into RAM (%s)", loaded, label);
    return loaded > 0;
}

static char g_custom_vfs_ks_path[128] = "";
static size_t g_custom_vfs_ks_count = 0;

void pp_vfs_ks_clear_custom(void) {
    g_custom_vfs_ks_path[0] = '\0';
    g_custom_vfs_ks_count = 0;
}

const char* pp_vfs_ks_get_custom_path(void) {
    return g_custom_vfs_ks_path;
}

bool pp_vfs_ks_set_custom_path(const char* path, size_t* out_count) {
    if(out_count) *out_count = 0;
    if(!path || !path[0]) return false;

    const uint8_t* raw = NULL;
    size_t sz = 0;
    if(!pp_vfs_read_whole_file(path, &raw, &sz) || !raw || sz == 0) {
        return false;
    }

    SubGhzKeystore* tmp = subghz_keystore_alloc();
    if(!tmp) return false;
    bool ok = subghz_keystore_load_from_memory(tmp, raw, sz, "vfs-plain");
    size_t cnt = ok ? SubGhzKeyArray_size(tmp->data) : 0;
    subghz_keystore_free(tmp);
    if(!ok || cnt == 0) {
        return false;
    }

    snprintf(g_custom_vfs_ks_path, sizeof(g_custom_vfs_ks_path), "%s", path);
    g_custom_vfs_ks_count = cnt;
    if(out_count) *out_count = cnt;
    return true;
}

bool pp_std_ks_set_ram(const uint8_t* data, size_t size) {
    pp_std_ks_clear_ram();
    if(!data || size == 0) return false;
    SubGhzKeystore* tmp = subghz_keystore_alloc();
    if(!tmp) return false;
    bool ok = subghz_keystore_load_from_memory(tmp, data, size, "flipper-ram");
    size_t cnt = ok ? SubGhzKeyArray_size(tmp->data) : 0;
    subghz_keystore_free(tmp);
    if(!ok || cnt == 0) return false;

    uint8_t* copy = (uint8_t*)malloc(size);
    if(!copy) return false;
    memcpy(copy, data, size);
    g_ram_std_bytes = copy;
    g_ram_std_len = size;
    g_ram_std_key_count = cnt;
    pp_vfs_ks_clear_custom();
    return true;
}

bool subghz_keystore_load(SubGhzKeystore* instance, const char* file_name) {
    if(!instance || !file_name) return false;
    bool has_ram_keys =
        (strcmp(instance->source, "flipper-ram") == 0) &&
        (SubGhzKeyArray_size(instance->data) > 0);
    snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);

    const uint8_t* raw = NULL;
    size_t sz = 0;
    if(!pp_vfs_read_whole_file(file_name, &raw, &sz) || !raw || sz == 0) {
        if(!has_ram_keys && g_ram_std_bytes && g_ram_std_len > 0) {
            if(subghz_keystore_load_from_memory(
                   instance, g_ram_std_bytes, g_ram_std_len, "flipper-ram")) {
                snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);
                return true;
            }
        }
        if(!has_ram_keys && g_custom_vfs_ks_path[0] &&
           strcmp(file_name, g_custom_vfs_ks_path) != 0) {
            const uint8_t* cust_raw = NULL;
            size_t cust_sz = 0;
            if(pp_vfs_read_whole_file(g_custom_vfs_ks_path, &cust_raw, &cust_sz) &&
               cust_raw && cust_sz > 0 &&
               subghz_keystore_load_from_memory(instance, cust_raw, cust_sz, "vfs-plain")) {
                snprintf(
                    instance->last_path, sizeof(instance->last_path), "%s", g_custom_vfs_ks_path);
                g_custom_vfs_ks_count = SubGhzKeyArray_size(instance->data);
                return true;
            }
        }
        if(!has_ram_keys) {
            subghz_keystore_clear(instance);
            snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);
        }
        FURI_LOG_W("Keystore", "Keystore file not found: %s", file_name);
        return has_ram_keys;
    }

    uint32_t enc = 0;
    size_t body_off = 0;
    if(!parse_keystore_header(raw, sz, &enc, &body_off)) {
        if(!has_ram_keys) {
            subghz_keystore_clear(instance);
            snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);
        }
        FURI_LOG_W("Keystore", "Invalid keystore header: %s", file_name);
        return has_ram_keys;
    }

    if(enc != 0) {
        if(has_ram_keys) {
            instance->saw_hardware_encrypted_file = true;
            FURI_LOG_I(
                "Keystore",
                "Keeping Flipper RAM-unlocked keys active across encrypted keystore check (%s)",
                file_name);
            return true;
        }
        if(g_ram_std_bytes && g_ram_std_len > 0) {
            if(subghz_keystore_load_from_memory(
                   instance, g_ram_std_bytes, g_ram_std_len, "flipper-ram")) {
                instance->saw_hardware_encrypted_file = true;
                snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);
                FURI_LOG_I(
                    "Keystore",
                    "Populated %zu Flipper RAM keys into environment (%s)",
                    SubGhzKeyArray_size(instance->data),
                    file_name);
                return true;
            }
        }
        if(g_custom_vfs_ks_path[0] && strcmp(file_name, g_custom_vfs_ks_path) != 0) {
            const uint8_t* cust_raw = NULL;
            size_t cust_sz = 0;
            if(pp_vfs_read_whole_file(g_custom_vfs_ks_path, &cust_raw, &cust_sz) &&
               cust_raw && cust_sz > 0 &&
               subghz_keystore_load_from_memory(instance, cust_raw, cust_sz, "vfs-plain")) {
                snprintf(
                    instance->last_path, sizeof(instance->last_path), "%s", g_custom_vfs_ks_path);
                g_custom_vfs_ks_count = SubGhzKeyArray_size(instance->data);
                FURI_LOG_I(
                    "Keystore",
                    "Loaded %zu custom plaintext keys from %s",
                    g_custom_vfs_ks_count,
                    g_custom_vfs_ks_path);
                return true;
            }
            pp_vfs_ks_clear_custom();
        }
        subghz_keystore_clear(instance);
        instance->saw_hardware_encrypted_file = true;
        snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);
        snprintf(instance->source, sizeof(instance->source), "encrypted");
        FURI_LOG_W(
            "Keystore",
            "Hardware-encrypted keystore (%s, Encryption: %lu) requires Flipper STM32WB55 enclave. Unlock via Flipper Bridge (RAM) or upload an Encryption: 0 keystore.",
            file_name,
            (unsigned long)enc);
        return false;
    }

    subghz_keystore_clear(instance);
    snprintf(instance->last_path, sizeof(instance->last_path), "%s", file_name);
    size_t loaded = parse_keystore_plaintext(instance, raw, body_off, sz);
    snprintf(instance->source, sizeof(instance->source), "vfs-plain");
    if(loaded > 0) {
        snprintf(g_custom_vfs_ks_path, sizeof(g_custom_vfs_ks_path), "%s", file_name);
        g_custom_vfs_ks_count = loaded;
    }
    FURI_LOG_I("Keystore", "Loaded %zu plaintext keys from %s", loaded, file_name);
    return loaded > 0;
}

SubGhzKeyArray_t* subghz_keystore_get_data(SubGhzKeystore* instance) {
    return instance ? &instance->data : NULL;
}

bool subghz_keystore_raw_get_data(
    const char* file_name,
    size_t offset,
    uint8_t* data,
    size_t data_size) {
    if(!file_name || !data || data_size == 0) return false;
    const uint8_t* raw = NULL;
    size_t sz = 0;
    if(pp_vfs_read_whole_file(file_name, &raw, &sz) && raw) {
        uint32_t enc = 0;
        size_t body_off = 0;
        if(parse_keystore_header(raw, sz, &enc, &body_off) && enc == 0) {
            if(body_off > sz || offset > sz - body_off || data_size > sz - body_off - offset) {
                return false;
            }
            memcpy(data, raw + body_off + offset, data_size);
            return true;
        }
    }

    if(g_ram_vag_len > 0 && strstr(file_name, "vag") != NULL) {
        if(offset > g_ram_vag_len || data_size > g_ram_vag_len - offset) return false;
        memcpy(data, g_ram_vag_bytes + offset, data_size);
        return true;
    }

    return false;
}

void pp_keystore_get_status(const SubGhzKeystore* ks, PpKeystoreStatus* out_status) {
    if(!out_status) return;
    memset(out_status, 0, sizeof(*out_status));
    out_status->ram_vag_bytes = g_ram_vag_len;
    if(!ks) {
        if(g_ram_std_len > 0 && g_ram_std_key_count > 0) {
            out_status->loaded_keys_count = g_ram_std_key_count;
            snprintf(out_status->source, sizeof(out_status->source), "flipper-ram");
            snprintf(out_status->last_path, sizeof(out_status->last_path), "flipper-ram");
        } else if(g_custom_vfs_ks_path[0] && g_custom_vfs_ks_count > 0) {
            out_status->loaded_keys_count = g_custom_vfs_ks_count;
            snprintf(out_status->source, sizeof(out_status->source), "vfs-plain");
            snprintf(out_status->last_path, sizeof(out_status->last_path), "%s", g_custom_vfs_ks_path);
        } else {
            snprintf(out_status->source, sizeof(out_status->source), "none");
        }
        return;
    }
    out_status->loaded_keys_count = SubGhzKeyArray_size(ks->data);
    out_status->saw_hardware_encrypted_file = ks->saw_hardware_encrypted_file;
    snprintf(out_status->last_path, sizeof(out_status->last_path), "%s", ks->last_path);
    const char* src = ks->source[0] ? ks->source : (out_status->loaded_keys_count > 0 ? "plain" : "none");
    snprintf(out_status->source, sizeof(out_status->source), "%s", src);
}

/* ---------------- SubGhzEnvironment ---------------- */

struct SubGhzEnvironment {
    SubGhzKeystore* keystore;
    const SubGhzProtocolRegistry* protocol_registry;
};

SubGhzEnvironment* subghz_environment_alloc(void) {
    SubGhzEnvironment* env = (SubGhzEnvironment*)calloc(1, sizeof(SubGhzEnvironment));
    if(env) env->keystore = subghz_keystore_alloc();
    return env;
}

void subghz_environment_free(SubGhzEnvironment* instance) {
    if(!instance) return;
    subghz_keystore_free(instance->keystore);
    free(instance);
}

bool subghz_environment_load_keystore(SubGhzEnvironment* instance, const char* filename) {
    if(!instance || !instance->keystore) return false;
    return subghz_keystore_load(instance->keystore, filename);
}

SubGhzKeystore* subghz_environment_get_keystore(SubGhzEnvironment* instance) {
    return instance ? instance->keystore : NULL;
}

void subghz_environment_set_protocol_registry(
    SubGhzEnvironment* instance,
    const SubGhzProtocolRegistry* protocol_registry) {
    if(instance) instance->protocol_registry = protocol_registry;
}

const SubGhzProtocolRegistry* subghz_environment_get_protocol_registry(
    const SubGhzEnvironment* instance) {
    return instance ? instance->protocol_registry : NULL;
}

const SubGhzProtocol* subghz_environment_get_protocol_by_name(
    const SubGhzEnvironment* instance,
    const char* name) {
    if(!instance || !instance->protocol_registry || !name) return NULL;
    for(size_t i = 0; i < instance->protocol_registry->size; i++) {
        const SubGhzProtocol* p = instance->protocol_registry->items[i];
        if(p && p->name && strcmp(p->name, name) == 0) return p;
    }
    return NULL;
}

const char* subghz_environment_get_alps_preset_by_name(
    SubGhzEnvironment* instance,
    const char* preset_name) {
    (void)instance;
    return preset_name;
}

/* ---------------- SubGhzReceiver ---------------- */

typedef struct {
    const SubGhzProtocol* protocol;
    SubGhzProtocolDecoderBase* instance;
} ReceiverDecoderSlot;

struct SubGhzReceiver {
    SubGhzEnvironment* environment;
    const SubGhzProtocolRegistry* bound_registry;
    ReceiverDecoderSlot* slots;
    size_t slot_count;
    SubGhzReceiverCallback rx_callback;
    void* rx_context;
    uint32_t filter;
};

static void receiver_decoder_cb(SubGhzProtocolDecoderBase* decoder_base, void* context) {
    SubGhzReceiver* r = (SubGhzReceiver*)context;
    if(r && r->rx_callback) {
        r->rx_callback(r, decoder_base, r->rx_context);
    }
}

static void receiver_free_decoders(SubGhzReceiver* r) {
    for(size_t i = 0; i < r->slot_count; i++) {
        if(r->slots[i].instance && r->slots[i].protocol && r->slots[i].protocol->decoder &&
           r->slots[i].protocol->decoder->free) {
            r->slots[i].protocol->decoder->free(r->slots[i].instance);
        }
    }
    free(r->slots);
    r->slots = NULL;
    r->slot_count = 0;
    r->bound_registry = NULL;
}

static void receiver_sync_registry(SubGhzReceiver* r) {
    const SubGhzProtocolRegistry* reg =
        r->environment ? subghz_environment_get_protocol_registry(r->environment) : NULL;
    if(reg == r->bound_registry) return;

    receiver_free_decoders(r);
    r->bound_registry = reg;
    if(!reg || reg->size == 0) return;

    r->slots = (ReceiverDecoderSlot*)calloc(reg->size, sizeof(ReceiverDecoderSlot));
    if(!r->slots) return;

    for(size_t i = 0; i < reg->size; i++) {
        const SubGhzProtocol* p = reg->items[i];
        if(!p || !p->decoder || !p->decoder->alloc) continue;
        SubGhzProtocolDecoderBase* inst =
            (SubGhzProtocolDecoderBase*)p->decoder->alloc(r->environment);
        if(inst) {
            inst->protocol = p;
            inst->callback = receiver_decoder_cb;
            inst->context = r;
            if(p->decoder->reset) p->decoder->reset(inst);
            r->slots[r->slot_count].protocol = p;
            r->slots[r->slot_count].instance = inst;
            r->slot_count++;
        }
    }
}

SubGhzReceiver* subghz_receiver_alloc_init(SubGhzEnvironment* environment) {
    SubGhzReceiver* r = (SubGhzReceiver*)calloc(1, sizeof(SubGhzReceiver));
    if(!r) return NULL;
    r->environment = environment;
    r->filter = SubGhzProtocolFlag_Decodable;
    receiver_sync_registry(r);
    return r;
}

void subghz_receiver_free(SubGhzReceiver* instance) {
    if(!instance) return;
    receiver_free_decoders(instance);
    free(instance);
}

void subghz_receiver_set_rx_callback(
    SubGhzReceiver* instance,
    SubGhzReceiverCallback callback,
    void* context) {
    if(!instance) return;
    instance->rx_callback = callback;
    instance->rx_context = context;
}

void subghz_receiver_set_filter(SubGhzReceiver* instance, SubGhzProtocolFlag filter) {
    if(instance) instance->filter = (uint32_t)filter;
}

void subghz_receiver_reset(SubGhzReceiver* instance) {
    if(!instance) return;
    receiver_sync_registry(instance);
    for(size_t i = 0; i < instance->slot_count; i++) {
        if(instance->slots[i].instance && instance->slots[i].protocol->decoder->reset) {
            instance->slots[i].protocol->decoder->reset(instance->slots[i].instance);
        }
    }
}

void subghz_receiver_decode(SubGhzReceiver* instance, bool level, uint32_t duration) {
    if(!instance) return;
    receiver_sync_registry(instance);
    for(size_t i = 0; i < instance->slot_count; i++) {
        const SubGhzProtocol* p = instance->slots[i].protocol;
        if((p->flag & instance->filter) == instance->filter && p->decoder->feed) {
            p->decoder->feed(instance->slots[i].instance, level, duration);
        }
    }
}

/* ---------------- SubGhzTransmitter ---------------- */

struct SubGhzTransmitter {
    const SubGhzProtocol* protocol;
    SubGhzProtocolEncoderBase* encoder_instance;
};

SubGhzTransmitter* subghz_transmitter_alloc_init(
    SubGhzEnvironment* environment,
    const char* protocol_name) {
    if(!environment || !protocol_name) return NULL;
    const SubGhzProtocol* p = subghz_environment_get_protocol_by_name(environment, protocol_name);
    if(!p || !p->encoder || !p->encoder->alloc) return NULL;
    SubGhzProtocolEncoderBase* enc = (SubGhzProtocolEncoderBase*)p->encoder->alloc(environment);
    if(!enc) return NULL;
    SubGhzTransmitter* tx = (SubGhzTransmitter*)calloc(1, sizeof(SubGhzTransmitter));
    if(!tx) {
        if(p->encoder->free) p->encoder->free(enc);
        return NULL;
    }
    tx->protocol = p;
    tx->encoder_instance = enc;
    return tx;
}

void subghz_transmitter_free(SubGhzTransmitter* instance) {
    if(!instance) return;
    if(instance->encoder_instance && instance->protocol && instance->protocol->encoder &&
       instance->protocol->encoder->free) {
        instance->protocol->encoder->free(instance->encoder_instance);
    }
    free(instance);
}

SubGhzProtocolStatus subghz_transmitter_deserialize(
    SubGhzTransmitter* instance,
    FlipperFormat* flipper_format) {
    if(!instance || !instance->protocol || !instance->protocol->encoder ||
       !instance->protocol->encoder->deserialize) {
        return SubGhzProtocolStatusError;
    }
    return instance->protocol->encoder->deserialize(instance->encoder_instance, flipper_format);
}

void subghz_transmitter_stop(SubGhzTransmitter* instance) {
    if(!instance || !instance->protocol || !instance->protocol->encoder ||
       !instance->protocol->encoder->stop) {
        return;
    }
    instance->protocol->encoder->stop(instance->encoder_instance);
}

LevelDuration subghz_transmitter_yield(void* context) {
    SubGhzTransmitter* instance = (SubGhzTransmitter*)context;
    if(!instance || !instance->protocol || !instance->protocol->encoder ||
       !instance->protocol->encoder->yield) {
        return level_duration_reset();
    }
    return instance->protocol->encoder->yield(instance->encoder_instance);
}

SubGhzProtocolEncoderBase* subghz_transmitter_get_protocol_instance(SubGhzTransmitter* instance) {
    return instance ? instance->encoder_instance : NULL;
}

/* ---------------- SubGhzWorker ---------------- */

struct SubGhzWorker {
    SubGhzWorkerOverrunCallback overrun_cb;
    SubGhzWorkerPairCallback pair_cb;
    void* context;
    bool running;
};

SubGhzWorker* subghz_worker_alloc(void) {
    return (SubGhzWorker*)calloc(1, sizeof(SubGhzWorker));
}

void subghz_worker_free(SubGhzWorker* instance) {
    free(instance);
}

void subghz_worker_set_overrun_callback(
    SubGhzWorker* instance,
    SubGhzWorkerOverrunCallback callback) {
    if(instance) instance->overrun_cb = callback;
}

void subghz_worker_set_pair_callback(SubGhzWorker* instance, SubGhzWorkerPairCallback callback) {
    if(instance) instance->pair_cb = callback;
}

void subghz_worker_set_context(SubGhzWorker* instance, void* context) {
    if(instance) instance->context = context;
}

void subghz_worker_start(SubGhzWorker* instance) {
    if(instance) instance->running = true;
}

void subghz_worker_stop(SubGhzWorker* instance) {
    if(instance) instance->running = false;
}

bool subghz_worker_is_running(SubGhzWorker* instance) {
    return instance && instance->running;
}

void subghz_worker_rx_callback(bool level, uint32_t duration, void* context) {
    SubGhzWorker* w = (SubGhzWorker*)context;
    if(w && w->running && w->pair_cb) {
        w->pair_cb(w->context, level, duration);
    }
}

/* ---------------- SubGhzFileEncoderWorker (RAW .sub TX) ---------------- */

struct SubGhzFileEncoderWorker {
    bool running;
    PpPulsePair* pulses;
    size_t count;
    size_t idx;
};

SubGhzFileEncoderWorker* subghz_file_encoder_worker_alloc(void) {
    return (SubGhzFileEncoderWorker*)calloc(1, sizeof(SubGhzFileEncoderWorker));
}

void subghz_file_encoder_worker_free(SubGhzFileEncoderWorker* instance) {
    if(!instance) return;
    free(instance->pulses);
    free(instance);
}

static bool vrf_parse_bounded_i32(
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

bool subghz_file_encoder_worker_start(
    SubGhzFileEncoderWorker* instance,
    const char* file_path,
    const char* radio_device_name) {
    (void)radio_device_name;
    if(!instance || !file_path) return false;
    free(instance->pulses);
    instance->pulses = NULL;
    instance->count = 0;
    instance->idx = 0;

    const uint8_t* raw = NULL;
    size_t sz = 0;
    if(!pp_vfs_read_whole_file(file_path, &raw, &sz) || !raw) return false;

    /* Parse all RAW_Data integer pairs */
    size_t cap = 512;
    instance->pulses = (PpPulsePair*)malloc(cap * sizeof(PpPulsePair));
    if(!instance->pulses) return false;
    const char* p = (const char*)raw;
    const char* end = p + sz;
    while(p < end) {
        const char* nl = (const char*)memchr(p, '\n', (size_t)(end - p));
        size_t llen = nl ? (size_t)(nl - p) : (size_t)(end - p);
        if(llen > 9 && strncmp(p, "RAW_Data:", 9) == 0) {
            const char* vp = p + 9;
            const char* vend = p + llen;
            while(vp < vend) {
                while(vp < vend && (*vp == ' ' || *vp == '\t' || *vp == '\r')) vp++;
                if(vp >= vend) break;
                int32_t dur = 0;
                const char* endp = NULL;
                if(!vrf_parse_bounded_i32(vp, vend, &dur, &endp)) break;
                vp = endp;
                if(dur == 0) continue;
                if(instance->count >= cap) {
                    size_t ncap = cap * 2;
                    PpPulsePair* np =
                        (PpPulsePair*)realloc(instance->pulses, ncap * sizeof(PpPulsePair));
                    if(!np) {
                        free(instance->pulses);
                        instance->pulses = NULL;
                        instance->count = 0;
                        return false;
                    }
                    instance->pulses = np;
                    cap = ncap;
                }
                instance->pulses[instance->count].level = (dur > 0);
                uint32_t abs_dur = (uint32_t)(dur < 0 ? -(int64_t)dur : (int64_t)dur);
                if(abs_dur >= LevelDurationWait) abs_dur = LevelDurationWait - 1U;
                instance->pulses[instance->count].duration_us = abs_dur;
                instance->count++;
            }
        }
        p = nl ? (nl + 1) : end;
    }
    instance->running = (instance->count > 0);
    return instance->count > 0;
}

void subghz_file_encoder_worker_stop(SubGhzFileEncoderWorker* instance) {
    if(instance) instance->running = false;
}

bool subghz_file_encoder_worker_is_running(SubGhzFileEncoderWorker* instance) {
    return instance && instance->running;
}

LevelDuration subghz_file_encoder_worker_get_level_duration(void* context) {
    SubGhzFileEncoderWorker* w = (SubGhzFileEncoderWorker*)context;
    if(!w || !w->running || w->idx >= w->count) return level_duration_reset();
    PpPulsePair p = w->pulses[w->idx++];
    return level_duration_make(p.level, p.duration_us);
}

/* ---------------- Virtual RF / CC1101 SubGhzDevices ---------------- */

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

__attribute__((weak)) bool pp_host_should_pause_rx(void) {
    return false;
}

static void dummy_mirror_pin(const GpioPin* pin) {
    (void)pin;
}

static const SubGhzDeviceInterconnect g_vcc1101_interconnect = {
    .set_async_mirror_pin = dummy_mirror_pin,
};

static const SubGhzDevice g_device_int = {
    .name = SUBGHZ_DEVICE_CC1101_INT_NAME,
    .interconnect = &g_vcc1101_interconnect,
    .is_ext = false,
};

static const SubGhzDevice g_device_ext = {
    .name = SUBGHZ_DEVICE_CC1101_EXT_NAME,
    .interconnect = &g_vcc1101_interconnect,
    .is_ext = true,
};

static bool g_ext_connected = false;
static bool g_rx_active = false;
static SubGhzDeviceAsyncRxCallback g_rx_cb = NULL;
static void* g_rx_ctx = NULL;

static PpPulsePair* g_rx_queue = NULL;
static size_t g_rx_q_head = 0;
static size_t g_rx_q_tail = 0;
static size_t g_rx_q_cap = 0;

static PpPulsePair* g_tx_capture = NULL;
static size_t g_tx_count = 0;
static size_t g_tx_cap = 0;
static uint32_t g_tx_freq_hz = 433920000U;
static uint32_t g_tx_generation = 0;
static char g_tx_preset_name[64] = "FuriHalSubGhzPresetOok650Async";
static FuriHalSubGhzPreset g_loaded_preset_enum = FuriHalSubGhzPresetIDLE;
static uint8_t g_loaded_custom_data[128];
static size_t g_loaded_custom_len = 0;
static uint8_t g_tx_custom_data[128];
static size_t g_tx_custom_len = 0;

static size_t measure_custom_preset_len(const uint8_t* data) {
    if(!data) return 0;
    for(size_t i = 0; i + 9 < sizeof(g_loaded_custom_data); i += 2) {
        if(data[i] == 0x00 && data[i + 1] == 0x00) {
            return i + 2 + 8;
        }
    }
    return 0;
}

void subghz_devices_init(void) {
}
void subghz_devices_deinit(void) {
}

const SubGhzDevice* subghz_devices_get_by_name(const char* device_name) {
    if(device_name && strcmp(device_name, SUBGHZ_DEVICE_CC1101_EXT_NAME) == 0) {
        return &g_device_ext;
    }
    return &g_device_int;
}

const char* subghz_devices_get_name(const SubGhzDevice* device) {
    return device ? device->name : SUBGHZ_DEVICE_CC1101_INT_NAME;
}

bool subghz_devices_begin(const SubGhzDevice* device) {
    (void)device;
    return true;
}

void subghz_devices_end(const SubGhzDevice* device) {
    (void)device;
}

bool subghz_devices_is_connect(const SubGhzDevice* device) {
    if(!device) return false;
    return device->is_ext ? g_ext_connected : true;
}

void subghz_devices_reset(const SubGhzDevice* device) {
    (void)device;
    furi_hal_subghz_reset();
}

void subghz_devices_sleep(const SubGhzDevice* device) {
    (void)device;
    furi_hal_subghz_sleep();
}

void subghz_devices_idle(const SubGhzDevice* device) {
    (void)device;
    furi_hal_subghz_idle();
}

void subghz_devices_load_preset(
    const SubGhzDevice* device,
    FuriHalSubGhzPreset preset,
    uint8_t* preset_data) {
    (void)device;
    const uint8_t* src = preset_data;
    FuriHalSubGhzPreset resolved = preset;
    g_loaded_custom_len = 0;

    if(!src) {
        if(preset == FuriHalSubGhzPresetOok270Async) src = subghz_preset_ook_270khz;
        else if(preset == FuriHalSubGhzPresetOok650Async) src = subghz_preset_ook_650khz;
        else if(preset == FuriHalSubGhzPreset2FSKDev238Async) src = preset_2fsk_238khz;
        else if(preset == FuriHalSubGhzPreset2FSKDev12KAsync) src = preset_2fsk_12khz;
        else if(preset == FuriHalSubGhzPreset2FSKDev476Async) src = preset_2fsk_476khz;
    } else if(preset == FuriHalSubGhzPresetCustom) {
        size_t len = measure_custom_preset_len(src);
        if(len == sizeof(subghz_preset_ook_270khz) &&
           memcmp(src, subghz_preset_ook_270khz, len) == 0) {
            resolved = FuriHalSubGhzPresetOok270Async;
        } else if(
            len == sizeof(subghz_preset_ook_650khz) &&
            memcmp(src, subghz_preset_ook_650khz, len) == 0) {
            resolved = FuriHalSubGhzPresetOok650Async;
        } else if(
            len == sizeof(preset_2fsk_238khz) &&
            memcmp(src, preset_2fsk_238khz, len) == 0) {
            resolved = FuriHalSubGhzPreset2FSKDev238Async;
        } else if(
            len == sizeof(preset_2fsk_12khz) &&
            memcmp(src, preset_2fsk_12khz, len) == 0) {
            resolved = FuriHalSubGhzPreset2FSKDev12KAsync;
        } else if(
            len == sizeof(preset_2fsk_476khz) &&
            memcmp(src, preset_2fsk_476khz, len) == 0) {
            resolved = FuriHalSubGhzPreset2FSKDev476Async;
        } else if(len >= 10 && len <= sizeof(g_loaded_custom_data)) {
            memcpy(g_loaded_custom_data, src, len);
            g_loaded_custom_len = len;
        }
    }
    g_loaded_preset_enum = resolved;

    if(src) {
        for(size_t i = 0; i + 9 < sizeof(g_loaded_custom_data); i += 2) {
            if(src[i] == 0x00 && src[i + 1] == 0x00) {
                memcpy(pp_vcc1101.pa_table, src + i + 2, 8);
                break;
            }
            pp_vcc1101.regs[src[i] & 0x3F] = src[i + 1];
        }
    }
}

uint32_t subghz_devices_set_frequency(const SubGhzDevice* device, uint32_t value) {
    (void)device;
    return furi_hal_subghz_set_frequency(value);
}

bool subghz_devices_is_frequency_valid(const SubGhzDevice* device, uint32_t value) {
    (void)device;
    return furi_hal_subghz_is_frequency_valid(value);
}

void subghz_devices_set_rx(const SubGhzDevice* device) {
    (void)device;
    pp_vcc1101.marcstate = 0x0D;
}

bool subghz_devices_set_tx(const SubGhzDevice* device) {
    (void)device;
    pp_vcc1101.marcstate = 0x13;
    return true;
}

void subghz_devices_flush_rx(const SubGhzDevice* device) {
    (void)device;
}

float subghz_devices_get_rssi(const SubGhzDevice* device) {
    (void)device;
    return furi_hal_subghz_get_rssi();
}

void subghz_devices_set_async_mirror_pin(const SubGhzDevice* device, const GpioPin* pin) {
    (void)device;
    (void)pin;
}

void subghz_devices_start_async_rx(
    const SubGhzDevice* device,
    SubGhzDeviceAsyncRxCallback callback,
    void* context) {
    (void)device;
    g_rx_cb = callback;
    g_rx_ctx = context;
    g_rx_active = true;
}

void subghz_devices_stop_async_rx(const SubGhzDevice* device) {
    (void)device;
    g_rx_active = false;
    g_rx_cb = NULL;
    g_rx_ctx = NULL;
    pp_vcc1101.injected_active = false;
}

bool subghz_devices_start_async_tx(
    const SubGhzDevice* device,
    SubGhzDeviceAsyncTxCallback callback,
    void* context) {
    (void)device;
    if(!callback) return false;

    g_tx_count = 0;
    g_tx_freq_hz = pp_vcc1101.frequency_hz;
    {
        const char* pname = "FuriHalSubGhzPresetOok650Async";
        g_tx_custom_len = 0;
        if(g_loaded_preset_enum == FuriHalSubGhzPresetCustom && g_loaded_custom_len >= 10) {
            pname = "FuriHalSubGhzPresetCustom";
            memcpy(g_tx_custom_data, g_loaded_custom_data, g_loaded_custom_len);
            g_tx_custom_len = g_loaded_custom_len;
        } else if(g_loaded_preset_enum == FuriHalSubGhzPresetOok270Async) {
            pname = "FuriHalSubGhzPresetOok270Async";
        } else if(g_loaded_preset_enum == FuriHalSubGhzPresetOok650Async) {
            pname = "FuriHalSubGhzPresetOok650Async";
        } else if(g_loaded_preset_enum == FuriHalSubGhzPreset2FSKDev238Async) {
            pname = "FuriHalSubGhzPreset2FSKDev238Async";
        } else if(g_loaded_preset_enum == FuriHalSubGhzPreset2FSKDev12KAsync) {
            pname = "FuriHalSubGhzPreset2FSKDev12KAsync";
        } else if(g_loaded_preset_enum == FuriHalSubGhzPreset2FSKDev476Async) {
            pname = "FuriHalSubGhzPreset2FSKDev476Async";
        } else {
            uint8_t mod = (pp_vcc1101.regs[0x12] >> 4) & 0x07;
            if(mod == 3) {
                pname = (pp_vcc1101.regs[0x10] == 0xC7) ? "FuriHalSubGhzPresetOok270Async" :
                                                          "FuriHalSubGhzPresetOok650Async";
            } else {
                uint8_t dev = pp_vcc1101.regs[0x15];
                if(dev == 0x14) {
                    pname = "FuriHalSubGhzPreset2FSKDev238Async";
                } else if(dev == 0x30) {
                    pname = "FuriHalSubGhzPreset2FSKDev12KAsync";
                } else {
                    pname = "FuriHalSubGhzPreset2FSKDev476Async";
                }
            }
        }
        snprintf(g_tx_preset_name, sizeof(g_tx_preset_name), "%s", pname);
    }
    pp_vcc1101.tx_active = true;
    pp_vcc1101.marcstate = 0x13;

    const size_t max_pulses = 16384;
    for(size_t i = 0; i < max_pulses; i++) {
        LevelDuration ld = callback(context);
        if(level_duration_is_reset(ld)) break;
        if(level_duration_is_wait(ld)) continue;
        bool lvl = level_duration_get_level(ld);
        uint32_t dur = level_duration_get_duration(ld);
        if(dur == 0) continue;

        /* Coalesce adjacent identical logic levels just like real CC1101 RF carrier pin */
        if(g_tx_count > 0 && g_tx_capture[g_tx_count - 1].level == lvl) {
            g_tx_capture[g_tx_count - 1].duration_us += dur;
        } else {
            if(g_tx_count >= g_tx_cap) {
                size_t ncap = g_tx_cap ? g_tx_cap * 2 : 1024;
                PpPulsePair* arr = (PpPulsePair*)realloc(g_tx_capture, ncap * sizeof(PpPulsePair));
                if(!arr) break;
                g_tx_capture = arr;
                g_tx_cap = ncap;
            }
            g_tx_capture[g_tx_count].level = lvl;
            g_tx_capture[g_tx_count].duration_us = dur;
            g_tx_count++;
        }
    }
    g_tx_generation++;
    return true;
}

void subghz_devices_stop_async_tx(const SubGhzDevice* device) {
    (void)device;
    pp_vcc1101.tx_active = false;
    pp_vcc1101.marcstate = 0x01;
}

/* ---------------- Browser Virtual RF Queue & Inspection ---------------- */

void pp_vrf_set_ext_connected(bool connected) {
    g_ext_connected = connected;
}

void pp_vrf_clear_rx_queue(void) {
    g_rx_q_head = 0;
    g_rx_q_tail = 0;
    pp_vcc1101.injected_active = false;
}

void pp_vrf_enqueue_rx_pulses(const PpPulsePair* pulses, size_t count, uint32_t freq_hz) {
    if(!pulses || count == 0) return;
    pp_vrf_clear_rx_queue();
    if(count > g_rx_q_cap) {
        PpPulsePair* arr = (PpPulsePair*)realloc(g_rx_queue, count * sizeof(PpPulsePair));
        if(!arr) return;
        g_rx_queue = arr;
        g_rx_q_cap = count;
    }
    memcpy(g_rx_queue, pulses, count * sizeof(PpPulsePair));
    g_rx_q_head = 0;
    g_rx_q_tail = count;
    pp_vcc1101.injected_freq_hz = (float)(freq_hz ? freq_hz : 433920000U);
    pp_vcc1101.injected_rssi_dbm = -42.0f;
    pp_vcc1101.injected_active = true;
}

void pp_vrf_append_rx_pulses(const PpPulsePair* pulses, size_t count, uint32_t freq_hz) {
    if(!pulses || count == 0) return;

    /* Compact already-consumed head entries cleanly */
    if(g_rx_q_head > 0) {
        size_t rem = (g_rx_q_tail > g_rx_q_head) ? (g_rx_q_tail - g_rx_q_head) : 0;
        if(rem > 0) {
            memmove(g_rx_queue, g_rx_queue + g_rx_q_head, rem * sizeof(PpPulsePair));
        }
        g_rx_q_head = 0;
        g_rx_q_tail = rem;
    }

    /* Cap queue backlog to prevent unbounded memory growth if RX scene isn't active */
    const size_t max_backlog = 32768;
    if(count >= max_backlog) {
        pulses += (count - max_backlog);
        count = max_backlog;
        g_rx_q_tail = 0;
    } else if(g_rx_q_tail + count > max_backlog) {
        size_t drop = (g_rx_q_tail + count) - max_backlog;
        if(drop < g_rx_q_tail) {
            memmove(g_rx_queue, g_rx_queue + drop, (g_rx_q_tail - drop) * sizeof(PpPulsePair));
            g_rx_q_tail -= drop;
        } else {
            g_rx_q_tail = 0;
        }
    }

    size_t needed = g_rx_q_tail + count;
    if(needed > g_rx_q_cap) {
        size_t ncap = g_rx_q_cap ? g_rx_q_cap : 1024;
        while(ncap < needed) ncap *= 2;
        PpPulsePair* arr = (PpPulsePair*)realloc(g_rx_queue, ncap * sizeof(PpPulsePair));
        if(!arr) return;
        g_rx_queue = arr;
        g_rx_q_cap = ncap;
    }

    for(size_t i = 0; i < count; i++) {
        if(pulses[i].duration_us == 0) continue;
        if(g_rx_q_tail > 0 && g_rx_queue[g_rx_q_tail - 1].level == pulses[i].level) {
            g_rx_queue[g_rx_q_tail - 1].duration_us += pulses[i].duration_us;
        } else {
            g_rx_queue[g_rx_q_tail++] = pulses[i];
        }
    }

    pp_vcc1101.injected_freq_hz = (float)(freq_hz ? freq_hz : 433920000U);
}

void pp_vrf_pump_rx(size_t max_pulses_per_tick) {
    if(!g_rx_active || !g_rx_cb || g_rx_q_head >= g_rx_q_tail) {
        if(g_rx_q_head >= g_rx_q_tail) pp_vcc1101.injected_active = false;
        return;
    }
    if(pp_host_should_pause_rx()) return;

    size_t sent = 0;
    while(g_rx_active && g_rx_cb && g_rx_q_head < g_rx_q_tail && sent < max_pulses_per_tick) {
        if(pp_host_should_pause_rx()) break;
        PpPulsePair p = g_rx_queue[g_rx_q_head++];
        g_rx_cb(p.level, p.duration_us, g_rx_ctx);
        sent++;
    }
    if(g_rx_q_head >= g_rx_q_tail) {
        pp_vcc1101.injected_active = false;
    }
}

size_t pp_vrf_rx_queue_remaining(void) {
    return (g_rx_q_tail > g_rx_q_head) ? (g_rx_q_tail - g_rx_q_head) : 0;
}

bool pp_vrf_is_rx_active(void) {
    return g_rx_active;
}

size_t pp_vrf_get_tx_pulse_count(void) {
    return g_tx_count;
}

const PpPulsePair* pp_vrf_get_tx_pulses(void) {
    return g_tx_capture;
}

uint32_t pp_vrf_get_tx_frequency(void) {
    return g_tx_freq_hz;
}

uint32_t pp_vrf_get_tx_generation(void) {
    return g_tx_generation;
}

const char* pp_vrf_get_tx_preset_name(void) {
    return g_tx_preset_name;
}

bool pp_vrf_get_tx_custom_preset_hex(char* out_buf, size_t cap) {
    if(out_buf && cap > 0) out_buf[0] = '\0';
    if(!out_buf || g_tx_custom_len < 10 || cap < (g_tx_custom_len * 2 + 1)) {
        return false;
    }
    if(strcmp(g_tx_preset_name, "FuriHalSubGhzPresetCustom") != 0) {
        return false;
    }
    static const char hex_chars[] = "0123456789ABCDEF";
    for(size_t i = 0; i < g_tx_custom_len; i++) {
        out_buf[i * 2] = hex_chars[(g_tx_custom_data[i] >> 4) & 0x0F];
        out_buf[i * 2 + 1] = hex_chars[g_tx_custom_data[i] & 0x0F];
    }
    out_buf[g_tx_custom_len * 2] = '\0';
    return true;
}
