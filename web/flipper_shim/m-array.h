#pragma once
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#define M_POD_OPLIST 1

#define M_EACH(var, cont, type_tag) \
    (__typeof__((cont)->data) var = ((cont)->data ? (cont)->data : NULL); \
     var != NULL && var < ((cont)->data + (cont)->size); \
     var++)

#define ARRAY_DEF(NAME, TYPE, ...)                                                         \
    typedef struct NAME##_s {                                                              \
        TYPE* data;                                                                        \
        size_t size;                                                                       \
        size_t cap;                                                                        \
    } NAME##_s;                                                                            \
    typedef NAME##_s NAME##_t[1];                                                          \
    typedef struct NAME##_it_s {                                                           \
        TYPE* ptr;                                                                         \
        TYPE* end;                                                                         \
    } NAME##_it_s;                                                                         \
    typedef NAME##_it_s NAME##_it_t[1];                                                    \
                                                                                           \
    static inline void NAME##_init(NAME##_t v) {                                           \
        v->data = NULL;                                                                    \
        v->size = 0;                                                                       \
        v->cap = 0;                                                                        \
    }                                                                                      \
    static inline void NAME##_reset(NAME##_t v) {                                          \
        v->size = 0;                                                                       \
    }                                                                                      \
    static inline void NAME##_clear(NAME##_t v) {                                          \
        free(v->data);                                                                     \
        v->data = NULL;                                                                    \
        v->size = 0;                                                                       \
        v->cap = 0;                                                                        \
    }                                                                                      \
    static inline size_t NAME##_size(const NAME##_t v) {                                   \
        return v->size;                                                                    \
    }                                                                                      \
    static inline TYPE* NAME##_get(const NAME##_t v, size_t idx) {                         \
        return &v->data[idx];                                                              \
    }                                                                                      \
    static inline const TYPE* NAME##_cget(const NAME##_t v, size_t idx) {                  \
        return &v->data[idx];                                                              \
    }                                                                                      \
    static inline void NAME##_reserve_internal(NAME##_t v, size_t needed) {                \
        if(needed <= v->cap) return;                                                       \
        size_t new_cap = v->cap ? v->cap * 2 : 8;                                          \
        while(new_cap < needed) new_cap *= 2;                                              \
        TYPE* nd = (TYPE*)realloc(v->data, new_cap * sizeof(TYPE));                        \
        if(nd) {                                                                           \
            v->data = nd;                                                                  \
            v->cap = new_cap;                                                              \
        }                                                                                  \
    }                                                                                      \
    static inline void NAME##_push_back(NAME##_t v, TYPE elem) {                           \
        NAME##_reserve_internal(v, v->size + 1);                                           \
        if(v->size < v->cap) {                                                             \
            v->data[v->size++] = elem;                                                     \
        }                                                                                  \
    }                                                                                      \
    static inline TYPE* NAME##_push_raw(NAME##_t v) {                                      \
        NAME##_reserve_internal(v, v->size + 1);                                           \
        if(v->size < v->cap) {                                                             \
            return &v->data[v->size++];                                                    \
        }                                                                                  \
        return NULL;                                                                       \
    }                                                                                      \
    static inline TYPE* NAME##_push_new(NAME##_t v) {                                      \
        TYPE* p = NAME##_push_raw(v);                                                      \
        if(p) memset(p, 0, sizeof(TYPE));                                                  \
        return p;                                                                          \
    }                                                                                      \
    static inline void NAME##_pop_back(TYPE* out, NAME##_t v) {                            \
        if(v->size > 0) {                                                                  \
            v->size--;                                                                     \
            if(out) *out = v->data[v->size];                                               \
        }                                                                                  \
    }                                                                                      \
    static inline void NAME##_pop_at(TYPE* out, NAME##_t v, size_t idx) {                  \
        if(idx < v->size) {                                                                \
            if(out) *out = v->data[idx];                                                   \
            if(idx + 1 < v->size) {                                                        \
                memmove(&v->data[idx], &v->data[idx + 1], (v->size - idx - 1) * sizeof(TYPE)); \
            }                                                                              \
            v->size--;                                                                     \
        }                                                                                  \
    }                                                                                      \
    static inline void NAME##_it(NAME##_it_t it, const NAME##_t v) {                       \
        it->ptr = v->data;                                                                 \
        it->end = v->data ? (v->data + v->size) : NULL;                                    \
    }                                                                                      \
    static inline void NAME##_it_end(NAME##_it_t it, const NAME##_t v) {                   \
        it->end = v->data ? (v->data + v->size) : NULL;                                    \
        it->ptr = it->end;                                                                 \
    }                                                                                      \
    static inline bool NAME##_end_p(const NAME##_it_t it) {                                \
        return it->ptr == NULL || it->ptr >= it->end;                                      \
    }                                                                                      \
    static inline void NAME##_next(NAME##_it_t it) {                                       \
        if(it->ptr) it->ptr++;                                                             \
    }                                                                                      \
    static inline TYPE* NAME##_ref(NAME##_it_t it) {                                       \
        return it->ptr;                                                                    \
    }                                                                                      \
    static inline const TYPE* NAME##_cref(const NAME##_it_t it) {                          \
        return it->ptr;                                                                    \
    }
