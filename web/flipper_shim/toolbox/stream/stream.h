#pragma once
#include <core/string.h>
#include <storage/storage.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Stream Stream;

typedef enum {
    StreamDirectionForward = 0,
    StreamDirectionBackward = 1,
} StreamDirection;

typedef enum {
    StreamOffsetFromCurrent = 0,
    StreamOffsetFromStart = 1,
    StreamOffsetFromEnd = 2,
} StreamOffset;

Stream* file_stream_alloc(Storage* storage);
bool file_stream_open(
    Stream* stream,
    const char* path,
    FS_AccessMode access_mode,
    FS_OpenMode open_mode);
bool file_stream_close(Stream* stream);

Stream* string_stream_alloc(void);
void stream_free(Stream* stream);

void stream_clean(Stream* stream);
bool stream_eof(Stream* stream);
bool stream_rewind(Stream* stream);
bool stream_seek(Stream* stream, int32_t offset, StreamOffset offset_type);
size_t stream_tell(Stream* stream);
size_t stream_size(Stream* stream);
size_t stream_write(Stream* stream, const uint8_t* data, size_t size);
size_t stream_read(Stream* stream, uint8_t* data, size_t count);
bool stream_write_char(Stream* stream, char c);
bool stream_write_string(Stream* stream, const FuriString* string);
bool stream_write_cstring(Stream* stream, const char* string);
bool stream_write_format(Stream* stream, const char* format, ...);
bool stream_read_line(Stream* stream, FuriString* str_result);

/* Internal buffer access for FlipperFormat & JS */
const char* pp_stream_get_buffer(Stream* stream, size_t* out_size);
void pp_stream_replace_range(
    Stream* stream,
    size_t start,
    size_t old_len,
    const uint8_t* replacement,
    size_t rep_len);
void pp_stream_set_pos(Stream* stream, size_t pos);
size_t pp_stream_pos(Stream* stream);
static inline size_t stream_pos(Stream* stream) {
    return stream_tell(stream);
}
