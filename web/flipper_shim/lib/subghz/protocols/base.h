#pragma once
#include <flipper_format/flipper_format.h>
#include <lib/subghz/types.h>
#include <lib/toolbox/level_duration.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SubGhzEnvironment SubGhzEnvironment;
typedef struct SubGhzProtocol SubGhzProtocol;
typedef struct SubGhzProtocolDecoderBase SubGhzProtocolDecoderBase;
typedef struct SubGhzProtocolEncoderBase SubGhzProtocolEncoderBase;

typedef void (*SubGhzProtocolDecoderBaseCallback)(
    SubGhzProtocolDecoderBase* decoder_base,
    void* context);

struct SubGhzProtocolDecoderBase {
    const SubGhzProtocol* protocol;
    SubGhzProtocolDecoderBaseCallback callback;
    void* context;
};

struct SubGhzProtocolEncoderBase {
    const SubGhzProtocol* protocol;
};

typedef void* (*SubGhzProtocolDecoderAlloc)(SubGhzEnvironment* environment);
typedef void (*SubGhzProtocolDecoderFree)(void* context);
typedef void (*SubGhzProtocolDecoderFeed)(void* context, bool level, uint32_t duration);
typedef void (*SubGhzProtocolDecoderReset)(void* context);
typedef uint8_t (*SubGhzProtocolDecoderGetHashData)(void* context);
typedef SubGhzProtocolStatus (*SubGhzProtocolDecoderSerialize)(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);
typedef SubGhzProtocolStatus (*SubGhzProtocolDecoderDeserialize)(
    void* context,
    FlipperFormat* flipper_format);
typedef void (*SubGhzProtocolDecoderGetString)(void* context, FuriString* output);

typedef struct SubGhzProtocolDecoder {
    SubGhzProtocolDecoderAlloc alloc;
    SubGhzProtocolDecoderFree free;
    SubGhzProtocolDecoderFeed feed;
    SubGhzProtocolDecoderReset reset;
    SubGhzProtocolDecoderGetHashData get_hash_data;
    SubGhzProtocolDecoderSerialize serialize;
    SubGhzProtocolDecoderDeserialize deserialize;
    SubGhzProtocolDecoderGetString get_string;
} SubGhzProtocolDecoder;

typedef void* (*SubGhzProtocolEncoderAlloc)(SubGhzEnvironment* environment);
typedef void (*SubGhzProtocolEncoderFree)(void* context);
typedef SubGhzProtocolStatus (*SubGhzProtocolEncoderDeserialize)(
    void* context,
    FlipperFormat* flipper_format);
typedef void (*SubGhzProtocolEncoderStop)(void* context);
typedef LevelDuration (*SubGhzProtocolEncoderYield)(void* context);

typedef struct SubGhzProtocolEncoder {
    SubGhzProtocolEncoderAlloc alloc;
    SubGhzProtocolEncoderFree free;
    SubGhzProtocolEncoderDeserialize deserialize;
    SubGhzProtocolEncoderStop stop;
    SubGhzProtocolEncoderYield yield;
} SubGhzProtocolEncoder;

struct SubGhzProtocol {
    const char* name;
    SubGhzProtocolType type;
    uint32_t flag;
    const SubGhzProtocolDecoder* decoder;
    const SubGhzProtocolEncoder* encoder;
    void* filter_to_protocol;
};

typedef struct SubGhzProtocolRegistry {
    const SubGhzProtocol* const* items;
    size_t size;
} SubGhzProtocolRegistry;

uint8_t subghz_protocol_decoder_base_get_hash_data(SubGhzProtocolDecoderBase* decoder_base);
void subghz_protocol_decoder_base_get_string(
    SubGhzProtocolDecoderBase* decoder_base,
    FuriString* output);
SubGhzProtocolStatus subghz_protocol_decoder_base_serialize(
    SubGhzProtocolDecoderBase* decoder_base,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);
SubGhzProtocolStatus subghz_protocol_decoder_base_deserialize(
    SubGhzProtocolDecoderBase* decoder_base,
    FlipperFormat* flipper_format);
