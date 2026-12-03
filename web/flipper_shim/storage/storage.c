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
    int node_idx;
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

static int find_node_index(const char* norm_path) {
    for(size_t i = 0; i < g_nodes_count; i++) {
        if(g_nodes[i].used && g_nodes[i].path && strcmp(g_nodes[i].path, norm_path) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static VfsNode* find_node(const char* norm_path) {
    int idx = find_node_index(norm_path);
    return (idx >= 0) ? &g_nodes[idx] : NULL;
}

static VfsNode* file_get_node(File* file) {
    if(!file || file->node_idx < 0 || (size_t)file->node_idx >= g_nodes_count) return NULL;
    VfsNode* n = &g_nodes[file->node_idx];
    return n->used ? n : NULL;
}

static void mark_dirty_if_ext(const char* norm_path) {
    if(strncmp(norm_path, "/ext", 4) == 0) {
        g_vfs_dirty = true;
    }
}

static int create_node_index(const char* norm_path, bool is_dir, bool read_only) {
    int existing = find_node_index(norm_path);
    if(existing >= 0) return existing;

    char* path_dup = strdup(norm_path);
    if(!path_dup) return -1;

    for(size_t i = 0; i < g_nodes_count; i++) {
        if(!g_nodes[i].used) {
            VfsNode* n = &g_nodes[i];
            memset(n, 0, sizeof(*n));
            n->used = true;
            n->path = path_dup;
            n->is_dir = is_dir;
            n->read_only = read_only;
            return (int)i;
        }
    }

    if(g_nodes_count >= g_nodes_cap) {
        size_t ncap = g_nodes_cap ? g_nodes_cap * 2 : 64;
        VfsNode* arr = (VfsNode*)realloc(g_nodes, ncap * sizeof(VfsNode));
        if(!arr) {
            free(path_dup);
            return -1;
        }
        g_nodes = arr;
        g_nodes_cap = ncap;
    }

    size_t idx = g_nodes_count++;
    VfsNode* n = &g_nodes[idx];
    memset(n, 0, sizeof(*n));
    n->used = true;
    n->path = path_dup;
    n->is_dir = is_dir;
    n->read_only = read_only;
    return (int)idx;
}

static VfsNode* create_node(const char* norm_path, bool is_dir, bool read_only) {
    int idx = create_node_index(norm_path, is_dir, read_only);
    return (idx >= 0) ? &g_nodes[idx] : NULL;
}

static void ensure_parent_dirs(const char* norm_path, bool read_only) {
    char tmp[512];
    strncpy(tmp, norm_path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for(char* p = tmp + 1; *p; p++) {
        if(*p == '/') {
            *p = '\0';
            create_node_index(tmp, true, read_only);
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
    if(f) {
        f->storage = storage ? storage : &g_storage_singleton;
        f->node_idx = -1;
    }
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
    int idx = find_node_index(norm);
    VfsNode* n = (idx >= 0) ? &g_nodes[idx] : NULL;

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
        idx = create_node_index(norm, false, false);
        n = (idx >= 0) ? &g_nodes[idx] : NULL;
        mark_dirty_if_ext(norm);
    } else if(open_mode == FSOM_CREATE_ALWAYS) {
        if(n && n->read_only) {
            file->error = FSE_DENIED;
            return false;
        }
        if(!n) {
            ensure_parent_dirs(norm, false);
            idx = create_node_index(norm, false, false);
            n = (idx >= 0) ? &g_nodes[idx] : NULL;
        }
        if(n) {
            n->size = 0;
            mark_dirty_if_ext(norm);
        }
    } else if(open_mode == FSOM_OPEN_ALWAYS || open_mode == FSOM_OPEN_APPEND) {
        if(!n) {
            ensure_parent_dirs(norm, false);
            idx = create_node_index(norm, false, false);
            n = (idx >= 0) ? &g_nodes[idx] : NULL;
            mark_dirty_if_ext(norm);
        }
    }

    if(idx < 0 || !n) {
        file->error = FSE_INTERNAL;
        return false;
    }
    if(wants_write && n->read_only) {
        file->error = FSE_DENIED;
        return false;
    }

    file->node_idx = idx;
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
    file->node_idx = -1;
    file->pos = 0;
    file->is_open = false;
    file->is_dir_handle = false;
    return true;
}

bool storage_opened(File* file) {
    return file && file->is_open;
}

size_t storage_file_read(File* file, void* buff, size_t bytes_to_read) {
    if(!file || !file->is_open || file->is_dir_handle || !buff) return 0;
    VfsNode* n = file_get_node(file);
    if(!n) return 0;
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
    if(!file || !file->is_open || file->is_dir_handle || !buff) return 0;
    VfsNode* n = file_get_node(file);
    if(!n) return 0;
    if(!(file->access_mode & FSAM_WRITE) || n->read_only) {
        file->error = FSE_DENIED;
        return 0;
    }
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
    if(!file || !file->is_open || file->is_dir_handle) return false;
    VfsNode* n = file_get_node(file);
    if(!n) return false;
    size_t base = from_start ? 0 : file->pos;
    size_t npos = base + (size_t)offset;
    if(npos > n->size) npos = n->size;
    file->pos = npos;
    return true;
}

uint64_t storage_file_tell(File* file) {
    if(!file || !file->is_open) return 0;
    return (uint64_t)file->pos;
}

uint64_t storage_file_size(File* file) {
    if(!file || !file->is_open) return 0;
    VfsNode* n = file_get_node(file);
    if(!n) return 0;
    return (uint64_t)n->size;
}

bool storage_file_eof(File* file) {
    if(!file || !file->is_open) return true;
    VfsNode* n = file_get_node(file);
    if(!n) return true;
    return file->pos >= n->size;
}

bool storage_file_truncate(File* file) {
    if(!file || !file->is_open) return false;
    VfsNode* n = file_get_node(file);
    if(!n || n->read_only) return false;
    n->size = file->pos;
    mark_dirty_if_ext(n->path);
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

    int src_idx = find_node_index(n_old);
    if(src_idx < 0) return FSE_NOT_EXIST;
    if(g_nodes[src_idx].read_only) return FSE_DENIED;
    if(strcmp(n_old, n_new) == 0) return FSE_OK;

    int dst_idx = find_node_index(n_new);
    if(dst_idx >= 0) {
        if(g_nodes[dst_idx].read_only) return FSE_DENIED;
        free(g_nodes[dst_idx].path);
        free(g_nodes[dst_idx].rw_data);
        memset(&g_nodes[dst_idx], 0, sizeof(VfsNode));
    }

    char* new_path_dup = strdup(n_new);
    if(!new_path_dup) return FSE_INTERNAL;

    ensure_parent_dirs(n_new, false);
    /* Re-index g_nodes[src_idx] after ensure_parent_dirs, which may realloc g_nodes */
    VfsNode* src = &g_nodes[src_idx];
    free(src->path);
    src->path = new_path_dup;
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

static bool vfs_json_escape_str(const char* src, char* dst, size_t dst_cap) {
    if(!dst || dst_cap == 0) return false;
    if(!src) {
        dst[0] = '\0';
        return true;
    }
    static const char hex[] = "0123456789abcdef";
    size_t w = 0;
    for(const unsigned char* p = (const unsigned char*)src; *p; p++) {
        unsigned char c = *p;
        if(c == '"' || c == '\\') {
            if(w + 2 >= dst_cap) return false;
            dst[w++] = '\\';
            dst[w++] = (char)c;
        } else if(c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') {
            if(w + 2 >= dst_cap) return false;
            dst[w++] = '\\';
            dst[w++] = (c == '\b') ? 'b' :
                       (c == '\f') ? 'f' :
                       (c == '\n') ? 'n' :
                       (c == '\r') ? 'r' :
                                     't';
        } else if(c < 0x20U) {
            if(w + 6 >= dst_cap) return false;
            dst[w++] = '\\';
            dst[w++] = 'u';
            dst[w++] = '0';
            dst[w++] = '0';
            dst[w++] = hex[(c >> 4) & 0x0FU];
            dst[w++] = hex[c & 0x0FU];
        } else {
            if(w + 1 >= dst_cap) return false;
            dst[w++] = (char)c;
        }
    }
    dst[w] = '\0';
    return true;
}

size_t pp_vfs_list_json(const char* prefix, char* out_buf, size_t out_cap) {
    pp_vfs_init();
    if(!out_buf || out_cap < 4) return 0;
    char norm_pref[256] = "";
    if(prefix && *prefix) normalize_path(prefix, norm_pref, sizeof(norm_pref));
    size_t plen = strlen(norm_pref);

    size_t pos = 0;
    out_buf[pos++] = '[';
    bool first = true;
    for(size_t i = 0; i < g_nodes_count; i++) {
        VfsNode* n = &g_nodes[i];
        if(!n->used || !n->path) continue;
        if(plen > 0 && strcmp(norm_pref, "/") != 0) {
            if(strcmp(n->path, norm_pref) != 0 &&
               !(strncmp(n->path, norm_pref, plen) == 0 && n->path[plen] == '/')) {
                continue;
            }
        }
        char esc_path[1024];
        if(!vfs_json_escape_str(n->path, esc_path, sizeof(esc_path))) continue;
        char entry[1152];
        int elen = snprintf(
            entry,
            sizeof(entry),
            "%s{\"path\":\"%s\",\"dir\":%s,\"ro\":%s,\"size\":%zu}",
            first ? "" : ",",
            esc_path,
            n->is_dir ? "true" : "false",
            n->read_only ? "true" : "false",
            n->size);
        if(elen > 0 && (size_t)elen < sizeof(entry) && pos + (size_t)elen + 2 <= out_cap) {
            memcpy(out_buf + pos, entry, (size_t)elen);
            pos += (size_t)elen;
            first = false;
        }
    }
    out_buf[pos++] = ']';
    out_buf[pos] = '\0';
    return pos;
}
