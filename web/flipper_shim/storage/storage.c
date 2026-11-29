#include <furi.h>
#include <storage/storage.h>

typedef struct {
    const char* path;
    const uint8_t* data;
    size_t size;
} EmbeddedAsset;

extern const EmbeddedAsset pp_embedded_assets[];
extern const size_t pp_embedded_assets_count;

typedef struct {
    char* path;
    bool is_dir;
    bool read_only;
    const uint8_t* ro_data;
    uint8_t* rw_data;
    size_t size;
    size_t cap;
    bool used;
} VfsNode;

struct Storage {
    int unused;
};

struct File {
    Storage* storage;
    VfsNode* node;
    size_t pos;
    FS_AccessMode access_mode;
    FS_Error error;
    bool is_open;
    bool is_dir_handle;
    char* dir_prefix;
    size_t dir_scan_idx;
};

static Storage g_storage_singleton = {0};
static VfsNode* g_nodes = NULL;
static size_t g_nodes_count = 0;
static size_t g_nodes_cap = 0;
static bool g_vfs_initialized = false;
static bool g_vfs_dirty = false;

static void normalize_path(const char* in, char* out, size_t out_sz) {
    if(!in || !*in) {
        snprintf(out, out_sz, "/");
        return;
    }
    const char* parts[32];
    size_t lens[32];
    int depth = 0;

    const char* p = in;
    while(*p) {
        while(*p == '/') p++;
        if(!*p) break;
        const char* start = p;
        while(*p && *p != '/') p++;
        size_t len = (size_t)(p - start);
        if(len == 1 && start[0] == '.') {
            continue;
        } else if(len == 2 && start[0] == '.' && start[1] == '.') {
            if(depth > 0) depth--;
        } else if(depth < 32) {
            parts[depth] = start;
            lens[depth] = len;
            depth++;
        }
    }

    size_t w = 0;
    if(depth == 0) {
        if(out_sz >= 2) {
            out[0] = '/';
            out[1] = '\0';
        }
        return;
    }
    for(int i = 0; i < depth; i++) {
        if(w + 1 < out_sz) out[w++] = '/';
        for(size_t j = 0; j < lens[i] && w + 1 < out_sz; j++) {
            out[w++] = parts[i][j];
        }
    }
    out[w] = '\0';
}

static VfsNode* find_node(const char* norm_path) {
    for(size_t i = 0; i < g_nodes_count; i++) {
        if(g_nodes[i].used && strcmp(g_nodes[i].path, norm_path) == 0) {
            return &g_nodes[i];
        }
    }
    return NULL;
}

static void mark_dirty_if_ext(const char* norm_path) {
    if(strncmp(norm_path, "/ext", 4) == 0) {
        g_vfs_dirty = true;
    }
}

static VfsNode* create_node(const char* norm_path, bool is_dir, bool read_only) {
    VfsNode* existing = find_node(norm_path);
    if(existing) return existing;

    for(size_t i = 0; i < g_nodes_count; i++) {
        if(!g_nodes[i].used) {
            VfsNode* n = &g_nodes[i];
            memset(n, 0, sizeof(*n));
            n->used = true;
            n->path = strdup(norm_path);
            n->is_dir = is_dir;
            n->read_only = read_only;
            return n;
        }
    }

    if(g_nodes_count >= g_nodes_cap) {
        size_t ncap = g_nodes_cap ? g_nodes_cap * 2 : 64;
        VfsNode* arr = (VfsNode*)realloc(g_nodes, ncap * sizeof(VfsNode));
        if(!arr) return NULL;
        g_nodes = arr;
        g_nodes_cap = ncap;
    }

    VfsNode* n = &g_nodes[g_nodes_count++];
    memset(n, 0, sizeof(*n));
    n->used = true;
    n->path = strdup(norm_path);
    n->is_dir = is_dir;
    n->read_only = read_only;
    return n;
}

static void ensure_parent_dirs(const char* norm_path, bool read_only) {
    char tmp[512];
    strncpy(tmp, norm_path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for(char* p = tmp + 1; *p; p++) {
        if(*p == '/') {
            *p = '\0';
            create_node(tmp, true, read_only);
            *p = '/';
        }
    }
}

void pp_vfs_init(void) {
    if(g_vfs_initialized) return;
    g_vfs_initialized = true;

    create_node("/", true, true);
    storage_simply_mkdir(&g_storage_singleton, "/ext/apps_data/" APP_ID "/saved");
    storage_simply_mkdir(&g_storage_singleton, "/ext/apps_data/" APP_ID "/cache/history");
    storage_simply_mkdir(&g_storage_singleton, "/ext/subghz");
    storage_simply_mkdir(&g_storage_singleton, "/app/assets/plugins");

    for(size_t i = 0; i < pp_embedded_assets_count; i++) {
        char norm[512];
        normalize_path(pp_embedded_assets[i].path, norm, sizeof(norm));
        ensure_parent_dirs(norm, true);
        VfsNode* n = create_node(norm, false, true);
        if(n) {
            n->ro_data = pp_embedded_assets[i].data;
            n->size = pp_embedded_assets[i].size;
        }
    }
    g_vfs_dirty = false;
}

Storage* pp_vfs_get_storage(void) {
    pp_vfs_init();
    return &g_storage_singleton;
}

void* pp_vfs_get_storage_record(void) {
    return pp_vfs_get_storage();
}

bool pp_vfs_is_dirty(void) {
    return g_vfs_dirty;
}

void pp_vfs_clear_dirty(void) {
    g_vfs_dirty = false;
}

File* storage_file_alloc(Storage* storage) {
    pp_vfs_init();
    File* f = (File*)calloc(1, sizeof(File));
    if(f) f->storage = storage ? storage : &g_storage_singleton;
    return f;
}

void storage_file_free(File* file) {
    if(!file) return;
    storage_file_close(file);
    free(file);
}

bool storage_file_open(
    File* file,
    const char* path,
    FS_AccessMode access_mode,
    FS_OpenMode open_mode) {
    pp_vfs_init();
    if(!file || !path) return false;
    storage_file_close(file);

    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);

    if(n && n->is_dir) {
        file->error = FSE_INVALID_NAME;
        return false;
    }

    bool wants_write = (access_mode & FSAM_WRITE) != 0;

    if(open_mode == FSOM_OPEN_EXISTING) {
        if(!n) {
            file->error = FSE_NOT_EXIST;
            return false;
        }
    } else if(open_mode == FSOM_CREATE_NEW) {
        if(n) {
            file->error = FSE_EXIST;
            return false;
        }
        ensure_parent_dirs(norm, false);
        n = create_node(norm, false, false);
        mark_dirty_if_ext(norm);
    } else if(open_mode == FSOM_CREATE_ALWAYS) {
        if(n && n->read_only) {
            file->error = FSE_DENIED;
            return false;
        }
        if(!n) {
            ensure_parent_dirs(norm, false);
            n = create_node(norm, false, false);
        }
        if(n) {
            n->size = 0;
            mark_dirty_if_ext(norm);
        }
    } else if(open_mode == FSOM_OPEN_ALWAYS || open_mode == FSOM_OPEN_APPEND) {
        if(!n) {
            ensure_parent_dirs(norm, false);
            n = create_node(norm, false, false);
            mark_dirty_if_ext(norm);
        }
    }

    if(!n) {
        file->error = FSE_INTERNAL;
        return false;
    }
    if(wants_write && n->read_only) {
        file->error = FSE_DENIED;
        return false;
    }

    file->node = n;
    file->access_mode = access_mode;
    file->pos = (open_mode == FSOM_OPEN_APPEND) ? n->size : 0;
    file->is_open = true;
    file->is_dir_handle = false;
    file->error = FSE_OK;
    return true;
}

bool storage_file_close(File* file) {
    if(!file) return false;
    if(file->dir_prefix) {
        free(file->dir_prefix);
        file->dir_prefix = NULL;
    }
    file->node = NULL;
    file->pos = 0;
    file->is_open = false;
    file->is_dir_handle = false;
    return true;
}

bool storage_opened(File* file) {
    return file && file->is_open;
}

size_t storage_file_read(File* file, void* buff, size_t bytes_to_read) {
    if(!file || !file->is_open || file->is_dir_handle || !file->node || !buff) return 0;
    VfsNode* n = file->node;
    if(file->pos >= n->size) return 0;
    size_t avail = n->size - file->pos;
    size_t nread = bytes_to_read < avail ? bytes_to_read : avail;
    const uint8_t* src = n->read_only ? n->ro_data : n->rw_data;
    if(src && nread > 0) {
        memcpy(buff, src + file->pos, nread);
        file->pos += nread;
        return nread;
    }
    return 0;
}

size_t storage_file_write(File* file, const void* buff, size_t bytes_to_write) {
    if(!file || !file->is_open || file->is_dir_handle || !file->node || !buff) return 0;
    if(!(file->access_mode & FSAM_WRITE) || file->node->read_only) {
        file->error = FSE_DENIED;
        return 0;
    }
    VfsNode* n = file->node;
    size_t end_pos = file->pos + bytes_to_write;
    if(end_pos > n->cap) {
        size_t ncap = n->cap ? n->cap * 2 : 256;
        while(ncap < end_pos) ncap *= 2;
        uint8_t* nd = (uint8_t*)realloc(n->rw_data, ncap);
        if(!nd) return 0;
        if(ncap > n->cap) memset(nd + n->cap, 0, ncap - n->cap);
        n->rw_data = nd;
        n->cap = ncap;
    }
    memcpy(n->rw_data + file->pos, buff, bytes_to_write);
    file->pos = end_pos;
    if(end_pos > n->size) n->size = end_pos;
    mark_dirty_if_ext(n->path);
    return bytes_to_write;
}

bool storage_file_seek(File* file, uint32_t offset, bool from_start) {
    if(!file || !file->is_open || file->is_dir_handle || !file->node) return false;
    size_t base = from_start ? 0 : file->pos;
    size_t npos = base + (size_t)offset;
    if(npos > file->node->size) npos = file->node->size;
    file->pos = npos;
    return true;
}

uint64_t storage_file_tell(File* file) {
    if(!file || !file->is_open) return 0;
    return (uint64_t)file->pos;
}

uint64_t storage_file_size(File* file) {
    if(!file || !file->is_open || !file->node) return 0;
    return (uint64_t)file->node->size;
}

bool storage_file_eof(File* file) {
    if(!file || !file->is_open || !file->node) return true;
    return file->pos >= file->node->size;
}

bool storage_file_truncate(File* file) {
    if(!file || !file->is_open || !file->node || file->node->read_only) return false;
    file->node->size = file->pos;
    mark_dirty_if_ext(file->node->path);
    return true;
}

bool storage_file_sync(File* file) {
    (void)file;
    return true;
}

FS_Error storage_file_get_error(File* file) {
    return file ? file->error : FSE_INVALID_PARAMETER;
}

bool storage_file_exists(Storage* storage, const char* path) {
    (void)storage;
    pp_vfs_init();
    if(!path) return false;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);
    return n != NULL && !n->is_dir;
}

bool storage_dir_exists(Storage* storage, const char* path) {
    (void)storage;
    pp_vfs_init();
    if(!path) return false;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);
    return n != NULL && n->is_dir;
}

bool storage_dir_open(File* file, const char* path) {
    pp_vfs_init();
    if(!file || !path) return false;
    storage_file_close(file);
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);
    if(!n || !n->is_dir) {
        file->error = FSE_NOT_EXIST;
        return false;
    }
    file->is_open = true;
    file->is_dir_handle = true;
    file->dir_prefix = strdup(norm);
    file->dir_scan_idx = 0;
    file->error = FSE_OK;
    return true;
}

bool storage_dir_read(File* file, FileInfo* fileinfo, char* name, uint16_t name_length) {
    if(!file || !file->is_open || !file->is_dir_handle || !file->dir_prefix) return false;
    size_t plen = strlen(file->dir_prefix);
    bool is_root = (plen == 1 && file->dir_prefix[0] == '/');

    while(file->dir_scan_idx < g_nodes_count) {
        VfsNode* n = &g_nodes[file->dir_scan_idx++];
        if(!n->used) continue;
        if(strcmp(n->path, file->dir_prefix) == 0) continue;

        const char* child = NULL;
        if(is_root) {
            if(n->path[0] == '/' && n->path[1] != '\0') child = n->path + 1;
        } else {
            if(strncmp(n->path, file->dir_prefix, plen) == 0 && n->path[plen] == '/') {
                child = n->path + plen + 1;
            }
        }
        if(!child || !*child) continue;
        /* Only direct children (no additional '/') */
        if(strchr(child, '/') != NULL) continue;

        if(fileinfo) {
            fileinfo->flags = n->is_dir ? FSF_DIRECTORY : 0;
            fileinfo->size = (uint64_t)n->size;
        }
        if(name && name_length > 0) {
            strncpy(name, child, name_length - 1);
            name[name_length - 1] = '\0';
        }
        return true;
    }
    return false;
}

bool storage_dir_close(File* file) {
    return storage_file_close(file);
}

FS_Error storage_common_stat(Storage* storage, const char* path, FileInfo* fileinfo) {
    (void)storage;
    pp_vfs_init();
    if(!path) return FSE_INVALID_PARAMETER;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);
    if(!n) return FSE_NOT_EXIST;
    if(fileinfo) {
        fileinfo->flags = n->is_dir ? FSF_DIRECTORY : 0;
        fileinfo->size = (uint64_t)n->size;
    }
    return FSE_OK;
}

bool storage_common_exists(Storage* storage, const char* path) {
    return storage_common_stat(storage, path, NULL) == FSE_OK;
}

FS_Error storage_common_remove(Storage* storage, const char* path) {
    (void)storage;
    pp_vfs_init();
    if(!path) return FSE_INVALID_PARAMETER;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);
    if(!n) return FSE_NOT_EXIST;
    if(n->read_only) return FSE_DENIED;
    free(n->path);
    free(n->rw_data);
    memset(n, 0, sizeof(*n));
    mark_dirty_if_ext(norm);
    return FSE_OK;
}

FS_Error storage_common_rename(Storage* storage, const char* old_path, const char* new_path) {
    (void)storage;
    pp_vfs_init();
    if(!old_path || !new_path) return FSE_INVALID_PARAMETER;
    char n_old[512], n_new[512];
    normalize_path(old_path, n_old, sizeof(n_old));
    normalize_path(new_path, n_new, sizeof(n_new));

    VfsNode* src = find_node(n_old);
    if(!src) return FSE_NOT_EXIST;
    if(src->read_only) return FSE_DENIED;
    if(strcmp(n_old, n_new) == 0) return FSE_OK;

    VfsNode* dst = find_node(n_new);
    if(dst) {
        if(dst->read_only) return FSE_DENIED;
        free(dst->path);
        free(dst->rw_data);
        memset(dst, 0, sizeof(*dst));
    }

    ensure_parent_dirs(n_new, false);
    free(src->path);
    src->path = strdup(n_new);
    mark_dirty_if_ext(n_old);
    mark_dirty_if_ext(n_new);
    return FSE_OK;
}

FS_Error storage_common_mkdir(Storage* storage, const char* path) {
    return storage_simply_mkdir(storage, path) ? FSE_OK : FSE_INTERNAL;
}

bool storage_simply_mkdir(Storage* storage, const char* path) {
    (void)storage;
    pp_vfs_init();
    if(!path) return false;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    ensure_parent_dirs(norm, false);
    VfsNode* existing = find_node(norm);
    if(existing) return existing->is_dir;
    bool ro = (strncmp(norm, "/app", 4) == 0);
    create_node(norm, true, ro);
    mark_dirty_if_ext(norm);
    return true;
}

bool storage_simply_remove(Storage* storage, const char* path) {
    return storage_common_remove(storage, path) == FSE_OK;
}

bool storage_simply_remove_recursive(Storage* storage, const char* path) {
    (void)storage;
    pp_vfs_init();
    if(!path) return false;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    size_t nlen = strlen(norm);
    bool removed = false;
    for(size_t i = 0; i < g_nodes_count; i++) {
        VfsNode* n = &g_nodes[i];
        if(!n->used || n->read_only) continue;
        if(strcmp(n->path, norm) == 0 ||
           (strncmp(n->path, norm, nlen) == 0 && n->path[nlen] == '/')) {
            free(n->path);
            free(n->rw_data);
            memset(n, 0, sizeof(*n));
            removed = true;
        }
    }
    if(removed) mark_dirty_if_ext(norm);
    return removed;
}

/* Host/JS helpers */
bool pp_vfs_read_whole_file(const char* path, const uint8_t** out_data, size_t* out_size) {
    pp_vfs_init();
    if(!path || !out_data || !out_size) return false;
    char norm[512];
    normalize_path(path, norm, sizeof(norm));
    VfsNode* n = find_node(norm);
    if(!n || n->is_dir) return false;
    *out_data = n->read_only ? n->ro_data : n->rw_data;
    *out_size = n->size;
    return true;
}

bool pp_vfs_write_whole_file(const char* path, const uint8_t* data, size_t size) {
    pp_vfs_init();
    if(!path) return false;
    File* f = storage_file_alloc(&g_storage_singleton);
    if(!f) return false;
    bool ok = storage_file_open(f, path, FSAM_WRITE, FSOM_CREATE_ALWAYS);
    if(ok && data && size > 0) {
        size_t wr = storage_file_write(f, data, size);
        ok = (wr == size);
    }
    storage_file_free(f);
    return ok;
}

size_t pp_vfs_list_json(const char* prefix, char* out_buf, size_t out_cap) {
    pp_vfs_init();
    if(!out_buf || out_cap < 4) return 0;
    char norm_pref[256] = "";
    if(prefix && *prefix) normalize_path(prefix, norm_pref, sizeof(norm_pref));
    size_t plen = strlen(norm_pref);

    size_t pos = 0;
    pos += (size_t)snprintf(out_buf + pos, out_cap - pos, "[");
    bool first = true;
    for(size_t i = 0; i < g_nodes_count; i++) {
        VfsNode* n = &g_nodes[i];
        if(!n->used) continue;
        if(plen > 0 && strcmp(norm_pref, "/") != 0) {
            if(strcmp(n->path, norm_pref) != 0 &&
               !(strncmp(n->path, norm_pref, plen) == 0 && n->path[plen] == '/')) {
                continue;
            }
        }
        char entry[640];
        int elen = snprintf(
            entry,
            sizeof(entry),
            "%s{\"path\":\"%s\",\"dir\":%s,\"ro\":%s,\"size\":%zu}",
            first ? "" : ",",
            n->path,
            n->is_dir ? "true" : "false",
            n->read_only ? "true" : "false",
            n->size);
        if(elen > 0 && pos + (size_t)elen + 2 < out_cap) {
            memcpy(out_buf + pos, entry, (size_t)elen);
            pos += (size_t)elen;
            first = false;
        }
    }
    pos += (size_t)snprintf(out_buf + pos, out_cap - pos, "]");
    return pos;
}
