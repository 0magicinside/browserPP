#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RECORD_STORAGE "storage"

#define STORAGE_EXT_PATH_PREFIX "/ext"
#define STORAGE_INT_PATH_PREFIX "/int"
#define STORAGE_APP_DATA_PATH_PREFIX "/ext/apps_data"

#define EXT_PATH(x) "/ext/" x
#define INT_PATH(x) "/int/" x
#define ANY_PATH(x) EXT_PATH(x)

#ifndef APP_ID
#define APP_ID "proto_pirate"
#endif

#define APP_DATA_PATH(x) "/ext/apps_data/" APP_ID "/" x
#define APP_ASSETS_PATH(x) "/app/assets/" x

typedef struct Storage Storage;
typedef struct File File;

typedef enum {
    FSAM_READ = 1 << 0,
    FSAM_WRITE = 1 << 1,
    FSAM_READ_WRITE = FSAM_READ | FSAM_WRITE,
} FS_AccessMode;

typedef enum {
    FSOM_OPEN_EXISTING = 1,
    FSOM_OPEN_ALWAYS = 2,
    FSOM_OPEN_APPEND = 4,
    FSOM_CREATE_NEW = 8,
    FSOM_CREATE_ALWAYS = 16,
} FS_OpenMode;

typedef enum {
    FSE_OK = 0,
    FSE_NOT_READY,
    FSE_EXIST,
    FSE_NOT_EXIST,
    FSE_INVALID_PARAMETER,
    FSE_DENIED,
    FSE_INVALID_NAME,
    FSE_INTERNAL,
    FSE_NOT_IMPLEMENTED,
    FSE_ALREADY_OPEN,
} FS_Error;

typedef enum {
    FSF_DIRECTORY = 1 << 0,
} FS_Flags;

typedef struct {
    uint8_t flags;
    uint64_t size;
} FileInfo;

static inline bool file_info_is_dir(const FileInfo* file_info) {
    return file_info && ((file_info->flags & FSF_DIRECTORY) != 0);
}

void pp_vfs_init(void);
Storage* pp_vfs_get_storage(void);
bool pp_vfs_is_dirty(void);
void pp_vfs_clear_dirty(void);

File* storage_file_alloc(Storage* storage);
void storage_file_free(File* file);
bool storage_file_open(
    File* file,
    const char* path,
    FS_AccessMode access_mode,
    FS_OpenMode open_mode);
bool storage_file_close(File* file);
bool storage_opened(File* file);
size_t storage_file_read(File* file, void* buff, size_t bytes_to_read);
size_t storage_file_write(File* file, const void* buff, size_t bytes_to_write);
bool storage_file_seek(File* file, uint32_t offset, bool from_start);
uint64_t storage_file_tell(File* file);
uint64_t storage_file_size(File* file);
bool storage_file_eof(File* file);
bool storage_file_truncate(File* file);
bool storage_file_sync(File* file);
bool storage_file_exists(Storage* storage, const char* path);
FS_Error storage_file_get_error(File* file);

bool storage_dir_open(File* file, const char* path);
bool storage_dir_read(File* file, FileInfo* fileinfo, char* name, uint16_t name_length);
bool storage_dir_close(File* file);
bool storage_dir_exists(Storage* storage, const char* path);

FS_Error storage_common_stat(Storage* storage, const char* path, FileInfo* fileinfo);
bool storage_common_exists(Storage* storage, const char* path);
FS_Error storage_common_remove(Storage* storage, const char* path);
FS_Error storage_common_rename(Storage* storage, const char* old_path, const char* new_path);
FS_Error storage_common_mkdir(Storage* storage, const char* path);

bool storage_simply_mkdir(Storage* storage, const char* path);
bool storage_simply_remove(Storage* storage, const char* path);
bool storage_simply_remove_recursive(Storage* storage, const char* path);

/* Host/JS VFS inspection & sync helpers */
bool pp_vfs_read_whole_file(const char* path, const uint8_t** out_data, size_t* out_size);
bool pp_vfs_write_whole_file(const char* path, const uint8_t* data, size_t size);
size_t pp_vfs_list_json(const char* prefix, char* out_buf, size_t out_cap);
