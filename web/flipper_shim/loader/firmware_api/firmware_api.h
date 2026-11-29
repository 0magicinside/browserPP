#pragma once
#include <stdint.h>

typedef struct ElfApiInterface {
    uint32_t api_version_major;
    uint32_t api_version_minor;
    void* (*resolver_callback)(const char* name);
} ElfApiInterface;

extern const ElfApiInterface* const firmware_api_interface;
