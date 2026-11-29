#include <flipper_format/flipper_format_i.h>
#include <toolbox/stream/stream.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- Stream Implementation ---------------- */

typedef enum {
    StreamKindString = 0,
    StreamKindFile = 1,
} StreamKind;

struct Stream {
    StreamKind kind;
    FuriString* str;
    size_t pos;

    /* File-backed stream fields */
    Storage* storage;
    File* file;
    char* path;
    FS_AccessMode access_mode;
    bool loaded_into_str;
    bool dirty;
};

static void stream_ensure_loaded(Stream* s) {
    if(!s || s->kind != StreamKindFile || s->loaded_into_str) return;
    s->loaded_into_str = true;
    if(!s->file || !storage_opened(s->file)) return;
    uint64_t fsz = storage_file_size(s->file);
    storage_file_seek(s->file, 0, true);
    if(fsz > 0) {
        size_t sz = (size_t)fsz;
        furi_string_reserve(s->str, sz);
        uint8_t chunk[1024];
        size_t remaining = sz;
        while(remaining > 0) {
            size_t want = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
            size_t got = storage_file_read(s->file, chunk, want);
            if(got == 0) break;
            for(size_t i = 0; i < got; i++) furi_string_push_back(s->str, (char)chunk[i]);
            remaining -= got;
        }
    }
    storage_file_seek(s->file, 0, true);
}

static void stream_flush_file(Stream* s) {
    if(!s || s->kind != StreamKindFile || !s->dirty || !s->file || !storage_opened(s->file)) return;
    if(!(s->access_mode & FSAM_WRITE)) return;
    storage_file_seek(s->file, 0, true);
    storage_file_truncate(s->file);
    size_t len = furi_string_size(s->str);
    if(len > 0) {
        storage_file_write(s->file, furi_string_get_cstr(s->str), len);
    }
    s->dirty = false;
}

Stream* string_stream_alloc(void) {
    Stream* s = (Stream*)calloc(1, sizeof(Stream));
    if(!s) return NULL;
    s->kind = StreamKindString;
    s->str = furi_string_alloc();
    s->pos = 0;
    s->loaded_into_str = true;
    return s;
}

Stream* file_stream_alloc(Storage* storage) {
    Stream* s = (Stream*)calloc(1, sizeof(Stream));
    if(!s) return NULL;
    s->kind = StreamKindFile;
    s->str = furi_string_alloc();
    s->storage = storage ? storage : pp_vfs_get_storage();
    s->file = storage_file_alloc(s->storage);
    return s;
}

bool file_stream_open(
    Stream* stream,
    const char* path,
    FS_AccessMode access_mode,
    FS_OpenMode open_mode) {
    if(!stream || stream->kind != StreamKindFile || !path) return false;
    file_stream_close(stream);
    if(!storage_file_open(stream->file, path, access_mode, open_mode)) {
        return false;
    }
    free(stream->path);
    stream->path = strdup(path);
    stream->access_mode = access_mode;
    stream->pos = (open_mode == FSOM_OPEN_APPEND) ? (size_t)storage_file_size(stream->file) : 0;
    stream->loaded_into_str = false;
    stream->dirty = false;
    furi_string_reset(stream->str);
    stream_ensure_loaded(stream);
    if(open_mode == FSOM_OPEN_APPEND) {
        stream->pos = furi_string_size(stream->str);
    }
    return true;
}

bool file_stream_close(Stream* stream) {
    if(!stream || stream->kind != StreamKindFile) return false;
    stream_flush_file(stream);
    if(stream->file) storage_file_close(stream->file);
    free(stream->path);
    stream->path = NULL;
    stream->loaded_into_str = false;
    stream->dirty = false;
    stream->pos = 0;
    furi_string_reset(stream->str);
    return true;
}

void stream_free(Stream* stream) {
    if(!stream) return;
    if(stream->kind == StreamKindFile) {
        file_stream_close(stream);
        storage_file_free(stream->file);
    }
    furi_string_free(stream->str);
    free(stream);
}

void stream_clean(Stream* stream) {
    if(!stream) return;
    furi_string_reset(stream->str);
    stream->pos = 0;
    stream->dirty = true;
    stream_flush_file(stream);
}

bool stream_eof(Stream* stream) {
    if(!stream) return true;
    stream_ensure_loaded(stream);
    return stream->pos >= furi_string_size(stream->str);
}

bool stream_rewind(Stream* stream) {
    if(!stream) return false;
    stream->pos = 0;
    return true;
}

bool stream_seek(Stream* stream, int32_t offset, StreamOffset offset_type) {
    if(!stream) return false;
    stream_ensure_loaded(stream);
    int64_t base = 0;
    size_t sz = furi_string_size(stream->str);
    if(offset_type == StreamOffsetFromCurrent)
        base = (int64_t)stream->pos;
    else if(offset_type == StreamOffsetFromEnd)
        base = (int64_t)sz;
    int64_t npos = base + (int64_t)offset;
    if(npos < 0 || npos > (int64_t)sz) return false;
    stream->pos = (size_t)npos;
    return true;
}

size_t stream_tell(Stream* stream) {
    return stream ? stream->pos : 0;
}

size_t stream_size(Stream* stream) {
    if(!stream) return 0;
    stream_ensure_loaded(stream);
    return furi_string_size(stream->str);
}

size_t stream_write(Stream* stream, const uint8_t* data, size_t size) {
    if(!stream || !data || size == 0) return 0;
    stream_ensure_loaded(stream);
    if(stream->kind == StreamKindFile && !(stream->access_mode & FSAM_WRITE)) return 0;

    size_t cur_len = furi_string_size(stream->str);
    if(stream->pos == cur_len) {
        furi_string_reserve(stream->str, cur_len + size);
        for(size_t i = 0; i < size; i++) furi_string_push_back(stream->str, (char)data[i]);
    } else {
        size_t overlap = (stream->pos + size <= cur_len) ? size : (cur_len - stream->pos);
        pp_stream_replace_range(stream, stream->pos, overlap, data, size);
    }
    stream->pos += size;
    stream->dirty = true;
    return size;
}

size_t stream_read(Stream* stream, uint8_t* data, size_t count) {
    if(!stream || !data || count == 0) return 0;
    stream_ensure_loaded(stream);
    size_t sz = furi_string_size(stream->str);
    if(stream->pos >= sz) return 0;
    size_t avail = sz - stream->pos;
    size_t n = count < avail ? count : avail;
    memcpy(data, furi_string_get_cstr(stream->str) + stream->pos, n);
    stream->pos += n;
    return n;
}

bool stream_write_char(Stream* stream, char c) {
    return stream_write(stream, (const uint8_t*)&c, 1) == 1;
}

bool stream_write_string(Stream* stream, const FuriString* string) {
    if(!string) return false;
    size_t len = furi_string_size(string);
    if(len == 0) return true;
    return stream_write(stream, (const uint8_t*)furi_string_get_cstr(string), len) == len;
}

bool stream_write_cstring(Stream* stream, const char* string) {
    if(!string) return false;
    size_t len = strlen(string);
    if(len == 0) return true;
    return stream_write(stream, (const uint8_t*)string, len) == len;
}

bool stream_write_format(Stream* stream, const char* format, ...) {
    if(!stream || !format) return false;
    FuriString* tmp = furi_string_alloc();
    va_list ap;
    va_start(ap, format);
    furi_string_vprintf(tmp, format, ap);
    va_end(ap);
    bool ok = stream_write_string(stream, tmp);
    furi_string_free(tmp);
    return ok;
}

bool stream_read_line(Stream* stream, FuriString* str_result) {
    if(!stream || !str_result) return false;
    stream_ensure_loaded(stream);
    furi_string_reset(str_result);
    size_t sz = furi_string_size(stream->str);
    if(stream->pos >= sz) return false;
    const char* buf = furi_string_get_cstr(stream->str);
    while(stream->pos < sz) {
        char c = buf[stream->pos++];
        furi_string_push_back(str_result, c);
        if(c == '\n') break;
    }
    return true;
}

const char* pp_stream_get_buffer(Stream* stream, size_t* out_size) {
    if(!stream) {
        if(out_size) *out_size = 0;
        return "";
    }
    stream_ensure_loaded(stream);
    if(out_size) *out_size = furi_string_size(stream->str);
    return furi_string_get_cstr(stream->str);
}

void pp_stream_replace_range(
    Stream* stream,
    size_t start,
    size_t old_len,
    const uint8_t* replacement,
    size_t rep_len) {
    if(!stream) return;
    stream_ensure_loaded(stream);
    size_t sz = furi_string_size(stream->str);
    if(start > sz) start = sz;
    if(start + old_len > sz) old_len = sz - start;

    size_t new_len = sz - old_len + rep_len;
    FuriString* rebuilt = furi_string_alloc();
    furi_string_reserve(rebuilt, new_len);
    const char* old_buf = furi_string_get_cstr(stream->str);
    for(size_t i = 0; i < start; i++) furi_string_push_back(rebuilt, old_buf[i]);
    for(size_t i = 0; i < rep_len; i++) furi_string_push_back(rebuilt, (char)replacement[i]);
    for(size_t i = start + old_len; i < sz; i++) furi_string_push_back(rebuilt, old_buf[i]);
    furi_string_set(stream->str, rebuilt);
    furi_string_free(rebuilt);
    stream->dirty = true;
}

void pp_stream_set_pos(Stream* stream, size_t pos) {
    if(stream) stream->pos = pos;
}

size_t pp_stream_pos(Stream* stream) {
    return stream ? stream->pos : 0;
}

/* ---------------- FlipperFormat Implementation ---------------- */

struct FlipperFormat {
    Stream* stream;
    bool strict_mode;
};

FlipperFormat* flipper_format_file_alloc(Storage* storage) {
    FlipperFormat* ff = (FlipperFormat*)calloc(1, sizeof(FlipperFormat));
    if(!ff) return NULL;
    ff->stream = file_stream_alloc(storage);
    ff->strict_mode = false;
    return ff;
}

FlipperFormat* flipper_format_string_alloc(void) {
    FlipperFormat* ff = (FlipperFormat*)calloc(1, sizeof(FlipperFormat));
    if(!ff) return NULL;
    ff->stream = string_stream_alloc();
    ff->strict_mode = false;
    return ff;
}

void flipper_format_free(FlipperFormat* ff) {
    if(!ff) return;
    stream_free(ff->stream);
    free(ff);
}

void flipper_format_set_strict_mode(FlipperFormat* ff, bool strict_mode) {
    if(ff) ff->strict_mode = strict_mode;
}

bool flipper_format_file_open_existing(FlipperFormat* ff, const char* path) {
    if(!ff) return false;
    return file_stream_open(ff->stream, path, FSAM_READ_WRITE, FSOM_OPEN_EXISTING) ||
           file_stream_open(ff->stream, path, FSAM_READ, FSOM_OPEN_EXISTING);
}

bool flipper_format_file_open_new(FlipperFormat* ff, const char* path) {
    if(!ff) return false;
    return file_stream_open(ff->stream, path, FSAM_READ_WRITE, FSOM_CREATE_NEW);
}

bool flipper_format_file_open_always(FlipperFormat* ff, const char* path) {
    if(!ff) return false;
    return file_stream_open(ff->stream, path, FSAM_READ_WRITE, FSOM_CREATE_ALWAYS);
}

bool flipper_format_file_open_append(FlipperFormat* ff, const char* path) {
    if(!ff) return false;
    return file_stream_open(ff->stream, path, FSAM_READ_WRITE, FSOM_OPEN_APPEND);
}

bool flipper_format_file_close(FlipperFormat* ff) {
    if(!ff) return false;
    return file_stream_close(ff->stream);
}

Stream* flipper_format_get_raw_stream(FlipperFormat* ff) {
    return ff ? ff->stream : NULL;
}

bool flipper_format_rewind(FlipperFormat* ff) {
    if(!ff) return false;
    return stream_rewind(ff->stream);
}

/* Locates "key: <val>" line in [start_pos, end_pos). Sets out_val_start/end, line_start/after. */
static bool ff_find_key_in_range(
    const char* buf,
    size_t sz,
    size_t start_pos,
    size_t end_pos,
    const char* key,
    size_t* out_line_start,
    size_t* out_line_after,
    size_t* out_val_start,
    size_t* out_val_end) {
    size_t klen = strlen(key);
    size_t p = start_pos;
    while(p < end_pos && p < sz) {
        size_t lstart = p;
        size_t nl = p;
        while(nl < sz && buf[nl] != '\n') nl++;
        size_t lend = nl;
        while(lend > lstart && buf[lend - 1] == '\r') lend--;
        size_t lafter = (nl < sz && buf[nl] == '\n') ? (nl + 1) : nl;

        if(lend - lstart > klen && buf[lstart] != '#' &&
           strncmp(buf + lstart, key, klen) == 0 && buf[lstart + klen] == ':') {
            size_t vstart = lstart + klen + 1;
            while(vstart < lend && (buf[vstart] == ' ' || buf[vstart] == '\t')) vstart++;
            size_t vend = lend;
            while(vend > vstart && (buf[vend - 1] == ' ' || buf[vend - 1] == '\t')) vend--;
            if(out_line_start) *out_line_start = lstart;
            if(out_line_after) *out_line_after = lafter;
            if(out_val_start) *out_val_start = vstart;
            if(out_val_end) *out_val_end = vend;
            return true;
        }
        p = lafter;
    }
    return false;
}

static bool ff_seek_key(
    FlipperFormat* ff,
    const char* key,
    size_t* out_line_start,
    size_t* out_line_after,
    size_t* out_val_start,
    size_t* out_val_end,
    bool advance_cursor) {
    if(!ff || !ff->stream || !key) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    size_t cur = pp_stream_pos(ff->stream);
    if(cur > sz) cur = sz;

    size_t ls = 0, la = 0, vs = 0, ve = 0;
    bool found = ff_find_key_in_range(buf, sz, cur, sz, key, &ls, &la, &vs, &ve);
    if(!found && !ff->strict_mode && cur > 0) {
        /* Snap start back to beginning if mid-file didn't find it */
        found = ff_find_key_in_range(buf, sz, 0, cur, key, &ls, &la, &vs, &ve);
    }
    if(found) {
        if(advance_cursor) pp_stream_set_pos(ff->stream, la);
        if(out_line_start) *out_line_start = ls;
        if(out_line_after) *out_line_after = la;
        if(out_val_start) *out_val_start = vs;
        if(out_val_end) *out_val_end = ve;
    }
    return found;
}

bool flipper_format_read_header(FlipperFormat* ff, FuriString* filetype, uint32_t* version) {
    if(!ff || !filetype || !version) return false;
    flipper_format_rewind(ff);
    if(!flipper_format_read_string(ff, "Filetype", filetype)) return false;
    if(!flipper_format_read_uint32(ff, "Version", version, 1)) return false;
    return true;
}

bool flipper_format_write_header_cstr(
    FlipperFormat* ff,
    const char* filetype,
    const uint32_t version) {
    if(!ff || !filetype) return false;
    if(!flipper_format_write_string_cstr(ff, "Filetype", filetype)) return false;
    if(!flipper_format_write_uint32(ff, "Version", &version, 1)) return false;
    return true;
}

bool flipper_format_write_header(FlipperFormat* ff, FuriString* filetype, const uint32_t version) {
    return flipper_format_write_header_cstr(ff, furi_string_get_cstr(filetype), version);
}

bool flipper_format_key_exist(FlipperFormat* ff, const char* key) {
    return ff_seek_key(ff, key, NULL, NULL, NULL, NULL, false);
}

bool flipper_format_get_value_count(FlipperFormat* ff, const char* key, uint32_t* count) {
    if(!ff || !key || !count) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, false)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    uint32_t cnt = 0;
    size_t i = vs;
    while(i < ve) {
        while(i < ve && isspace((uint8_t)buf[i])) i++;
        if(i < ve) {
            cnt++;
            while(i < ve && !isspace((uint8_t)buf[i])) i++;
        }
    }
    *count = cnt;
    return true;
}

bool flipper_format_read_string(FlipperFormat* ff, const char* key, FuriString* data) {
    if(!ff || !key || !data) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, true)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    furi_string_set_strn(data, buf + vs, ve - vs);
    return true;
}

bool flipper_format_read_uint32(
    FlipperFormat* ff,
    const char* key,
    uint32_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, true)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    char* copy = strndup(buf + vs, ve - vs);
    if(!copy) return false;
    const char* p = copy;
    uint32_t parsed = 0;
    while(*p && parsed < data_size) {
        while(*p && isspace((uint8_t)*p)) p++;
        if(!*p) break;
        char* endp = NULL;
        unsigned long v = strtoul(p, &endp, 10);
        if(endp == p) break;
        data[parsed++] = (uint32_t)v;
        p = endp;
    }
    free(copy);
    return parsed == data_size;
}

bool flipper_format_read_int32(
    FlipperFormat* ff,
    const char* key,
    int32_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, true)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    char* copy = strndup(buf + vs, ve - vs);
    if(!copy) return false;
    const char* p = copy;
    uint32_t parsed = 0;
    while(*p && parsed < data_size) {
        while(*p && isspace((uint8_t)*p)) p++;
        if(!*p) break;
        char* endp = NULL;
        long v = strtol(p, &endp, 10);
        if(endp == p) break;
        data[parsed++] = (int32_t)v;
        p = endp;
    }
    free(copy);
    return parsed == data_size;
}

bool flipper_format_read_float(
    FlipperFormat* ff,
    const char* key,
    float* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, true)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    char* copy = strndup(buf + vs, ve - vs);
    if(!copy) return false;
    const char* p = copy;
    uint32_t parsed = 0;
    while(*p && parsed < data_size) {
        while(*p && isspace((uint8_t)*p)) p++;
        if(!*p) break;
        char* endp = NULL;
        float v = strtof(p, &endp);
        if(endp == p) break;
        data[parsed++] = v;
        p = endp;
    }
    free(copy);
    return parsed == data_size;
}

bool flipper_format_read_hex(
    FlipperFormat* ff,
    const char* key,
    uint8_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, true)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    size_t i = vs;
    uint32_t parsed = 0;
    while(i < ve && parsed < data_size) {
        while(i < ve && isspace((uint8_t)buf[i])) i++;
        if(i >= ve) break;
        if(!isxdigit((uint8_t)buf[i])) break;
        int hi = buf[i] <= '9' ? buf[i] - '0' : (tolower((uint8_t)buf[i]) - 'a' + 10);
        i++;
        int lo = 0;
        if(i < ve && isxdigit((uint8_t)buf[i])) {
            lo = buf[i] <= '9' ? buf[i] - '0' : (tolower((uint8_t)buf[i]) - 'a' + 10);
            i++;
            data[parsed++] = (uint8_t)((hi << 4) | lo);
        } else {
            data[parsed++] = (uint8_t)hi;
        }
    }
    return parsed == data_size;
}

bool flipper_format_read_bool(
    FlipperFormat* ff,
    const char* key,
    bool* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    size_t vs = 0, ve = 0;
    if(!ff_seek_key(ff, key, NULL, NULL, &vs, &ve, true)) return false;
    size_t sz = 0;
    const char* buf = pp_stream_get_buffer(ff->stream, &sz);
    size_t i = vs;
    uint32_t parsed = 0;
    while(i < ve && parsed < data_size) {
        while(i < ve && isspace((uint8_t)buf[i])) i++;
        if(i >= ve) break;
        if(strncmp(buf + i, "true", 4) == 0) {
            data[parsed++] = true;
            i += 4;
        } else if(strncmp(buf + i, "false", 5) == 0) {
            data[parsed++] = false;
            i += 5;
        } else {
            break;
        }
    }
    return parsed == data_size;
}

static bool ff_append_formatted_line(FlipperFormat* ff, const FuriString* line) {
    stream_seek(ff->stream, 0, StreamOffsetFromEnd);
    size_t sz = stream_size(ff->stream);
    if(sz > 0) {
        size_t bsz = 0;
        const char* buf = pp_stream_get_buffer(ff->stream, &bsz);
        if(bsz > 0 && buf[bsz - 1] != '\n') stream_write_char(ff->stream, '\n');
    }
    return stream_write_string(ff->stream, line);
}

static bool ff_update_or_insert_line(
    FlipperFormat* ff,
    const char* key,
    const FuriString* line,
    bool insert_if_missing) {
    if(!ff || !key || !line) return false;
    size_t ls = 0, la = 0;
    size_t saved = pp_stream_pos(ff->stream);
    pp_stream_set_pos(ff->stream, 0);
    bool found = ff_seek_key(ff, key, &ls, &la, NULL, NULL, false);
    if(found) {
        pp_stream_replace_range(
            ff->stream,
            ls,
            la - ls,
            (const uint8_t*)furi_string_get_cstr(line),
            furi_string_size(line));
        stream_flush_file(ff->stream);
        pp_stream_set_pos(ff->stream, ls + furi_string_size(line));
        return true;
    }
    pp_stream_set_pos(ff->stream, saved);
    if(!insert_if_missing) return false;
    bool ok = ff_append_formatted_line(ff, line);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_string_cstr(FlipperFormat* ff, const char* key, const char* data) {
    if(!ff || !key || !data) return false;
    bool ok = stream_write_format(ff->stream, "%s: %s\n", key, data);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_string(FlipperFormat* ff, const char* key, FuriString* data) {
    return flipper_format_write_string_cstr(ff, key, furi_string_get_cstr(data));
}

bool flipper_format_write_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %lu", (unsigned long)data[i]);
    furi_string_push_back(line, '\n');
    bool ok = stream_write_string(ff->stream, line);
    furi_string_free(line);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_int32(
    FlipperFormat* ff,
    const char* key,
    const int32_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %ld", (long)data[i]);
    furi_string_push_back(line, '\n');
    bool ok = stream_write_string(ff->stream, line);
    furi_string_free(line);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_float(
    FlipperFormat* ff,
    const char* key,
    const float* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %f", (double)data[i]);
    furi_string_push_back(line, '\n');
    bool ok = stream_write_string(ff->stream, line);
    furi_string_free(line);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %02X", data[i]);
    furi_string_push_back(line, '\n');
    bool ok = stream_write_string(ff->stream, line);
    furi_string_free(line);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_bool(
    FlipperFormat* ff,
    const char* key,
    const bool* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) {
        furi_string_cat_str(line, data[i] ? " true" : " false");
    }
    furi_string_push_back(line, '\n');
    bool ok = stream_write_string(ff->stream, line);
    furi_string_free(line);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_write_comment_cstr(FlipperFormat* ff, const char* data) {
    if(!ff || !data) return false;
    bool ok = stream_write_format(ff->stream, "# %s\n", data);
    stream_flush_file(ff->stream);
    return ok;
}

bool flipper_format_insert_or_update_string_cstr(
    FlipperFormat* ff,
    const char* key,
    const char* data) {
    if(!ff || !key || !data) return false;
    FuriString* line = furi_string_alloc_printf("%s: %s\n", key, data);
    bool ok = ff_update_or_insert_line(ff, key, line, true);
    furi_string_free(line);
    return ok;
}

bool flipper_format_insert_or_update_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %lu", (unsigned long)data[i]);
    furi_string_push_back(line, '\n');
    bool ok = ff_update_or_insert_line(ff, key, line, true);
    furi_string_free(line);
    return ok;
}

bool flipper_format_insert_or_update_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %02X", data[i]);
    furi_string_push_back(line, '\n');
    bool ok = ff_update_or_insert_line(ff, key, line, true);
    furi_string_free(line);
    return ok;
}

bool flipper_format_update_string_cstr(FlipperFormat* ff, const char* key, const char* data) {
    if(!ff || !key || !data) return false;
    FuriString* line = furi_string_alloc_printf("%s: %s\n", key, data);
    bool ok = ff_update_or_insert_line(ff, key, line, false);
    furi_string_free(line);
    return ok;
}

bool flipper_format_update_uint32(
    FlipperFormat* ff,
    const char* key,
    const uint32_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %lu", (unsigned long)data[i]);
    furi_string_push_back(line, '\n');
    bool ok = ff_update_or_insert_line(ff, key, line, false);
    furi_string_free(line);
    return ok;
}

bool flipper_format_update_hex(
    FlipperFormat* ff,
    const char* key,
    const uint8_t* data,
    const uint32_t data_size) {
    if(!ff || !key || !data || data_size == 0) return false;
    FuriString* line = furi_string_alloc_printf("%s:", key);
    for(uint32_t i = 0; i < data_size; i++) furi_string_cat_printf(line, " %02X", data[i]);
    furi_string_push_back(line, '\n');
    bool ok = ff_update_or_insert_line(ff, key, line, false);
    furi_string_free(line);
    return ok;
}

bool flipper_format_delete_key(FlipperFormat* ff, const char* key) {
    if(!ff || !key) return false;
    size_t ls = 0, la = 0;
    pp_stream_set_pos(ff->stream, 0);
    if(!ff_seek_key(ff, key, &ls, &la, NULL, NULL, false)) return false;
    pp_stream_replace_range(ff->stream, ls, la - ls, (const uint8_t*)"", 0);
    stream_flush_file(ff->stream);
    pp_stream_set_pos(ff->stream, ls);
    return true;
}
