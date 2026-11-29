#pragma once
#include <core/string.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SubGhzProtocolStatusOk = 0,
    SubGhzProtocolStatusError = -1,
    SubGhzProtocolStatusErrorParserHeader = -2,
    SubGhzProtocolStatusErrorParserFrequency = -3,
    SubGhzProtocolStatusErrorParserPreset = -4,
    SubGhzProtocolStatusErrorParserCustomPreset = -5,
    SubGhzProtocolStatusErrorParserProtocolName = -6,
    SubGhzProtocolStatusErrorParserOthers = -7,
    SubGhzProtocolStatusErrorValueBitCount = -8,
    SubGhzProtocolStatusErrorParserKey = -9,
    SubGhzProtocolStatusErrorParserTe = -10,
    SubGhzProtocolStatusErrorEncoderGetUpload = -11,
} SubGhzProtocolStatus;

typedef enum {
    SubGhzProtocolTypeUnknown = 0,
    SubGhzProtocolTypeStatic = 1,
    SubGhzProtocolTypeDynamic = 2,
    SubGhzProtocolTypeRAW = 3,
} SubGhzProtocolType;

typedef enum {
    SubGhzProtocolFlag_315 = 1 << 0,
    SubGhzProtocolFlag_433 = 1 << 1,
    SubGhzProtocolFlag_868 = 1 << 2,
    SubGhzProtocolFlag_AM = 1 << 3,
    SubGhzProtocolFlag_FM = 1 << 4,
    SubGhzProtocolFlag_Decodable = 1 << 5,
    SubGhzProtocolFlag_Save = 1 << 6,
    SubGhzProtocolFlag_Load = 1 << 7,
    SubGhzProtocolFlag_Send = 1 << 8,
    SubGhzProtocolFlag_RAW = 1 << 9,
} SubGhzProtocolFlag;

typedef enum {
    FuriHalSubGhzPresetIDLE = 0,
    FuriHalSubGhzPresetOok270Async,
    FuriHalSubGhzPresetOok650Async,
    FuriHalSubGhzPreset2FSKDev238Async,
    FuriHalSubGhzPreset2FSKDev12KAsync,
    FuriHalSubGhzPreset2FSKDev476Async,
    FuriHalSubGhzPresetCustom,
} FuriHalSubGhzPreset;

typedef struct {
    uint32_t frequency;
    FuriString* name;
    uint8_t* data;
    size_t data_size;
} SubGhzRadioPreset;

typedef struct SubGhzProtocolRegistry SubGhzProtocolRegistry;
