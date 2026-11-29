#pragma once
#include <loader/firmware_api/firmware_api.h>
#include <storage/storage.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct FlipperApplication FlipperApplication;

typedef enum {
    FlipperApplicationPreloadStatusSuccess = 0,
    FlipperApplicationPreloadStatusUnspecifiedError,
    FlipperApplicationPreloadStatusInvalidFile,
    FlipperApplicationPreloadStatusNotEnoughMemory,
} FlipperApplicationPreloadStatus;

typedef enum {
    FlipperApplicationLoadStatusSuccess = 0,
    FlipperApplicationLoadStatusUnspecifiedError,
    FlipperApplicationLoadStatusMissingImports,
} FlipperApplicationLoadStatus;

typedef struct {
    const char* appid;
    const uint32_t ep_api_version;
    const void* entry_point;
} FlipperAppPluginDescriptor;

FlipperApplication* flipper_application_alloc(
    Storage* storage,
    const ElfApiInterface* api_interface);
void flipper_application_free(FlipperApplication* app);
FlipperApplicationPreloadStatus flipper_application_preload(
    FlipperApplication* app,
    const char* path);
FlipperApplicationLoadStatus flipper_application_map_to_memory(FlipperApplication* app);
bool flipper_application_is_plugin(const FlipperApplication* app);
const FlipperAppPluginDescriptor* flipper_application_plugin_get_descriptor(
    const FlipperApplication* app);
