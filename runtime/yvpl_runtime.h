#ifndef YVPL_RUNTIME_H
#define YVPL_RUNTIME_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

// ==================== `none` Unit Type & Stack Optionals (`Scalar?`) ====================

typedef struct YvplNone {
    char _none;
} YvplNone;

#define YVPL_NONE ((YvplNone){0})

typedef struct YvplOpt_i32  { bool has; int32_t val; } YvplOpt_i32;
typedef struct YvplOpt_i64  { bool has; int64_t val; } YvplOpt_i64;
typedef struct YvplOpt_f64  { bool has; double val; } YvplOpt_f64;
typedef struct YvplOpt_bool { bool has; bool val; } YvplOpt_bool;
typedef struct YvplOpt_char { bool has; char val; } YvplOpt_char;
typedef struct YvplOpt_cstr { bool has; const char* val; } YvplOpt_cstr;

static inline void* yvpl_unwrap_ptr(void* p, int line) {
    if (!p) {
        fprintf(stderr, "YVPL runtime panic: unwrapped 'none' value at line %d\n", line);
        exit(1);
    }
    return p;
}

static inline void yvpl_unwrap_check(bool has, int line) {
    if (!has) {
        fprintf(stderr, "YVPL runtime panic: unwrapped 'none' optional at line %d\n", line);
        exit(1);
    }
}

// ==================== Tier 3: Owned Heap Array ====================

typedef struct YvplArray {
    void* ptr;
    int64_t len;
    size_t elem_size;
} YvplArray;

YvplArray yvpl_array_alloc(int64_t len, size_t elem_size);
YvplArray yvpl_array_copy(YvplArray src);
YvplArray yvpl_array_take(YvplArray* src);
void yvpl_array_free(YvplArray* arr);
void yvpl_array_assign_copy(YvplArray* dst, YvplArray src);
void yvpl_array_assign_move(YvplArray* dst, YvplArray src);

// ==================== Tier 3: Interned Shape Transition Graph ====================

#define YVPL_SBO_SIZE 64

typedef struct YvplShape {
    int32_t id;
    struct YvplShape* parent;
    const char* field_name;
    size_t field_offset;
    size_t field_size;
    bool is_tombstone;
    size_t total_size;
    struct YvplShape* first_child;
    struct YvplShape* next_sibling;
} YvplShape;

typedef struct YvplDynObj {
    YvplShape* shape;
    uint8_t inline_buf[YVPL_SBO_SIZE];
    uint8_t* heap_buf;
    size_t heap_cap;
} YvplDynObj;

YvplShape* yvpl_shape_root(void);
YvplShape* yvpl_shape_add_field(YvplShape* parent, const char* name, size_t size);
YvplShape* yvpl_shape_remove_field(YvplShape* parent, const char* name);
bool yvpl_shape_lookup(const YvplShape* shape, const char* name, size_t* out_offset);

void yvpl_dyn_init(YvplDynObj* obj);
void yvpl_dyn_free(YvplDynObj* obj);
YvplDynObj yvpl_dyn_copy(const YvplDynObj* src);
YvplDynObj yvpl_dyn_take(YvplDynObj* src);
uint8_t* yvpl_dyn_data(YvplDynObj* obj);
const uint8_t* yvpl_dyn_cdata(const YvplDynObj* obj);
void yvpl_dyn_ensure_cap(YvplDynObj* obj, size_t needed);

void yvpl_dyn_set_i32(YvplDynObj* obj, const char* name, int32_t val);
int32_t yvpl_dyn_get_i32(const YvplDynObj* obj, const char* name);
void yvpl_dyn_set_f64(YvplDynObj* obj, const char* name, double val);
double yvpl_dyn_get_f64(const YvplDynObj* obj, const char* name);
void yvpl_dyn_remove(YvplDynObj* obj, const char* name);
bool yvpl_dyn_has_field(const YvplDynObj* obj, const char* name);

#ifdef __cplusplus
}
#endif

#endif // YVPL_RUNTIME_H
