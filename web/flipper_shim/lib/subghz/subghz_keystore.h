#pragma once
#include <core/string.h>
#include <m-array.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    FuriString* name;
    uint64_t key;
    uint16_t type;
} SubGhzKey;

ARRAY_DEF(SubGhzKeyArray, SubGhzKey, M_POD_OPLIST)

typedef struct SubGhzKeystore SubGhzKeystore;

SubGhzKeystore* subghz_keystore_alloc(void);
void subghz_keystore_free(SubGhzKeystore* instance);
bool subghz_keystore_load(SubGhzKeystore* instance, const char* file_name);
SubGhzKeyArray_t* subghz_keystore_get_data(SubGhzKeystore* instance);
bool subghz_keystore_raw_get_data(
    const char* file_name,
    size_t offset,
    uint8_t* data,
    size_t data_size);

/* Browser diagnostic inspection of loaded keystore state */
typedef struct {
    size_t loaded_keys_count;
    bool saw_hardware_encrypted_file;
    char last_path[128];
    char source[32];
    size_t ram_vag_bytes;
} PpKeystoreStatus;

void pp_keystore_get_status(const SubGhzKeystore* ks, PpKeystoreStatus* out_status);
void subghz_keystore_clear(SubGhzKeystore* instance);
bool subghz_keystore_load_from_memory(
    SubGhzKeystore* instance,
    const uint8_t* data,
    size_t size,
    const char* source_label);
void pp_vag_set_ram(const uint8_t* data, size_t size);
void pp_vag_clear_ram(void);
size_t pp_vag_get_ram_len(void);
bool pp_std_ks_set_ram(const uint8_t* data, size_t size);
void pp_std_ks_clear_ram(void);
bool pp_vfs_ks_set_custom_path(const char* path, size_t* out_count);
void pp_vfs_ks_clear_custom(void);
const char* pp_vfs_ks_get_custom_path(void);
