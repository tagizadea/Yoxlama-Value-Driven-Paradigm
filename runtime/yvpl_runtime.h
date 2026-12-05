#ifndef YVPL_RUNTIME_H
#define YVPL_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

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

// ==================== Built-in I/O & Assertions ====================

int32_t yvpl_read_input(void);
void yvpl_assert_fn(bool cond, const char* expr_str, int line);

static inline void yvpl_print_i32(int32_t v) { printf("%d", v); }
static inline void yvpl_print_i64(int64_t v) { printf("%lld", (long long)v); }
static inline void yvpl_print_f64(double v) { printf("%g", v); }
static inline void yvpl_print_bool(bool v) { printf("%s", v ? "true" : "false"); }
static inline void yvpl_print_char(char v) { printf("%c", v); }
static inline void yvpl_print_str(const char* v) { printf("%s", v ? v : ""); }
static inline void yvpl_println(void) { printf("\n"); fflush(stdout); }

#ifdef __cplusplus
}
#endif

#endif // YVPL_RUNTIME_H
