#include <furi.h>
#include <lib/subghz/blocks/generic.h>
#include <lib/subghz/blocks/math.h>
#include <lib/toolbox/manchester_decoder.h>
#include <lib/toolbox/manchester_encoder.h>
#include <stdlib.h>

/* ---------------- Manchester Decoder & Encoder ---------------- */

static const uint8_t manchester_transitions[4] = {0x01, 0x91, 0x9B, 0xFB};

bool manchester_advance(
    ManchesterState state,
    ManchesterEvent event,
    ManchesterState* next_state,
    bool* data) {
    bool result = false;
    ManchesterState new_state;

    if(event == ManchesterEventReset) {
        new_state = ManchesterStateMid1;
    } else {
        uint8_t idx = (uint8_t)state & 0x03U;
        uint8_t shift = (uint8_t)event & 0x06U;
        new_state = (ManchesterState)((manchester_transitions[idx] >> shift) & 0x03U);
        if(new_state == state) {
            new_state = ManchesterStateMid1;
        } else if(new_state == ManchesterStateMid0) {
            if(data) *data = false;
            result = true;
        } else if(new_state == ManchesterStateMid1) {
            if(data) *data = true;
            result = true;
        }
    }

    if(next_state) *next_state = new_state;
    return result;
}

void manchester_encoder_reset(ManchesterEncoderState* state) {
    if(!state) return;
    state->prev_bit = 0xFF;
    state->step = 0;
}

bool manchester_encoder_advance(
    ManchesterEncoderState* state,
    const bool curr_bit,
    ManchesterEncoderResult* result) {
    if(!state || !result) return false;
    if(state->prev_bit == 0xFF) {
        state->prev_bit = curr_bit ? 1 : 0;
        *result = curr_bit ? ManchesterEncoderResultShortLow : ManchesterEncoderResultShortHigh;
        state->step = 1;
        return true;
    }
    if(state->step == 1) {
        if(state->prev_bit == (curr_bit ? 1 : 0)) {
            *result = state->prev_bit ? ManchesterEncoderResultShortHigh : ManchesterEncoderResultShortLow;
            state->step = 0;
            return true;
        } else {
            *result = state->prev_bit ? ManchesterEncoderResultLongHigh : ManchesterEncoderResultLongLow;
            state->prev_bit = curr_bit ? 1 : 0;
            state->step = 1;
            return false;
        }
    } else {
        *result = curr_bit ? ManchesterEncoderResultShortLow : ManchesterEncoderResultShortHigh;
        state->prev_bit = curr_bit ? 1 : 0;
        state->step = 1;
        return true;
    }
}

LevelDuration manchester_encoder_finish(ManchesterEncoderState* state) {
    if(!state) return level_duration_reset();
    return level_duration_make(state->prev_bit == 1, 1);
}

/* ---------------- Protocol Blocks Math ---------------- */

void subghz_protocol_blocks_add_bit(SubGhzBlockDecoder* decoder, uint8_t bit) {
    if(!decoder) return;
    decoder->decode_data = (decoder->decode_data << 1) | (bit & 1U);
    decoder->decode_count_bit++;
}

uint64_t subghz_protocol_blocks_reverse_key(uint64_t key, uint8_t count_bit) {
    uint64_t key_reverse = 0;
    for(uint8_t i = 0; i < count_bit; i++) {
        key_reverse = (key_reverse << 1) | (key & 1ULL);
        key >>= 1;
    }
    return key_reverse;
}

uint8_t subghz_protocol_blocks_get_hash_data(SubGhzBlockDecoder* decoder, size_t len) {
    if(!decoder) return 0;
    uint8_t hash = 0;
    uint8_t* p = (uint8_t*)&decoder->decode_data;
    for(size_t i = 0; i < len && i < sizeof(decoder->decode_data); i++) {
        hash ^= p[i];
    }
    return hash;
}

uint8_t subghz_protocol_blocks_crc8(
    const uint8_t* message,
    size_t nBytes,
    uint8_t polynomial,
    uint8_t init) {
    uint8_t remainder = init;
    for(size_t byte = 0; byte < nBytes; byte++) {
        remainder ^= message[byte];
        for(uint8_t bit = 8; bit > 0; bit--) {
            if(remainder & 0x80U) {
                remainder = (uint8_t)((remainder << 1) ^ polynomial);
            } else {
                remainder = (uint8_t)(remainder << 1);
            }
        }
    }
    return remainder;
}

uint16_t subghz_protocol_blocks_crc16(
    const uint8_t* message,
    size_t nBytes,
    uint16_t polynomial,
    uint16_t init) {
    uint16_t remainder = init;
    for(size_t byte = 0; byte < nBytes; byte++) {
        remainder ^= (uint16_t)message[byte] << 8;
        for(uint8_t bit = 8; bit > 0; bit--) {
            if(remainder & 0x8000U) {
                remainder = (uint16_t)((remainder << 1) ^ polynomial);
            } else {
                remainder = (uint16_t)(remainder << 1);
            }
        }
    }
    return remainder;
}

uint8_t subghz_protocol_blocks_parity8(uint8_t byte) {
    byte ^= byte >> 4;
    byte ^= byte >> 2;
    byte ^= byte >> 1;
    return byte & 1U;
}

/* ---------------- Generic Block Serialize / Deserialize ---------------- */

SubGhzProtocolStatus subghz_block_generic_serialize(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    if(!instance || !flipper_format) return SubGhzProtocolStatusError;

    if(preset) {
        uint32_t freq = preset->frequency;
        const char* pname = (preset->name && !furi_string_empty(preset->name)) ?
                                furi_string_get_cstr(preset->name) :
                                "FuriHalSubGhzPresetOok650Async";
        if(!flipper_format_write_uint32(flipper_format, "Frequency", &freq, 1)) {
            return SubGhzProtocolStatusError;
        }
        if(!flipper_format_write_string_cstr(flipper_format, "Preset", pname)) {
            return SubGhzProtocolStatusError;
        }
        if(strcmp(pname, "FuriHalSubGhzPresetCustom") == 0 && preset->data && preset->data_size > 0) {
            flipper_format_write_string_cstr(flipper_format, "Custom_preset_module", "CC1101");
            flipper_format_write_hex(
                flipper_format, "Custom_preset_data", preset->data, (uint32_t)preset->data_size);
        }
    }

    if(!flipper_format_write_string_cstr(
           flipper_format, "Protocol", instance->protocol_name ? instance->protocol_name : "")) {
        return SubGhzProtocolStatusError;
    }

    uint32_t bit = instance->data_count_bit;
    if(!flipper_format_write_uint32(flipper_format, "Bit", &bit, 1)) {
        return SubGhzProtocolStatusError;
    }

    uint8_t key_data[8];
    for(int i = 0; i < 8; i++) {
        key_data[i] = (uint8_t)((instance->data >> (8 * (7 - i))) & 0xFFU);
    }
    if(!flipper_format_write_hex(flipper_format, "Key", key_data, sizeof(key_data))) {
        return SubGhzProtocolStatusError;
    }

    return SubGhzProtocolStatusOk;
}

SubGhzProtocolStatus subghz_block_generic_deserialize(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format) {
    if(!instance || !flipper_format) return SubGhzProtocolStatusError;

    uint32_t temp_u32 = 0;
    if(!flipper_format_read_uint32(flipper_format, "Bit", &temp_u32, 1)) {
        return SubGhzProtocolStatusErrorParserOthers;
    }
    instance->data_count_bit = (uint16_t)temp_u32;

    uint8_t key_data[8] = {0};
    if(!flipper_format_read_hex(flipper_format, "Key", key_data, sizeof(key_data))) {
        return SubGhzProtocolStatusErrorParserKey;
    }
    uint64_t val = 0;
    for(int i = 0; i < 8; i++) {
        val = (val << 8) | key_data[i];
    }
    instance->data = val;

    return SubGhzProtocolStatusOk;
}

SubGhzProtocolStatus subghz_block_generic_deserialize_check_count_bit(
    SubGhzBlockGeneric* instance,
    FlipperFormat* flipper_format,
    uint16_t min_count_bit_for_found) {
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize(instance, flipper_format);
    if(ret != SubGhzProtocolStatusOk) return ret;
    if(instance->data_count_bit < min_count_bit_for_found) {
        return SubGhzProtocolStatusErrorValueBitCount;
    }
    return SubGhzProtocolStatusOk;
}

__attribute__((weak)) bool subghz_block_generic_global_counter_override_get(uint32_t* cnt_p) {
    (void)cnt_p;
    return false;
}
