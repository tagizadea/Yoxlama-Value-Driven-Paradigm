#include "yvpl_runtime.h"

// ==================== Tier 3: Owned Heap Array ====================

YvplArray yvpl_array_alloc(int64_t len, size_t elem_size) {
    YvplArray a;
    a.len = len > 0 ? len : 0;
    a.elem_size = elem_size;
    if (a.len > 0 && elem_size > 0) {
        a.ptr = calloc((size_t)a.len, elem_size);
        if (!a.ptr) {
            fprintf(stderr, "YVPL runtime panic: out of memory allocating array of %lld elements\n", (long long)len);
            exit(1);
        }
    } else {
        a.ptr = NULL;
    }
    return a;
}

YvplArray yvpl_array_copy(YvplArray src) {
    YvplArray dst = yvpl_array_alloc(src.len, src.elem_size);
    if (src.ptr && dst.ptr && src.len > 0) {
        memcpy(dst.ptr, src.ptr, (size_t)src.len * src.elem_size);
    }
    return dst;
}

YvplArray yvpl_array_take(YvplArray* src) {
    YvplArray dst = *src;
    src->ptr = NULL;
    src->len = 0;
    return dst;
}

void yvpl_array_free(YvplArray* arr) {
    if (arr && arr->ptr) {
        free(arr->ptr);
        arr->ptr = NULL;
        arr->len = 0;
    }
}

void yvpl_array_assign_copy(YvplArray* dst, YvplArray src) {
    if (dst->ptr == src.ptr && dst->ptr != NULL) return;
    yvpl_array_free(dst);
    *dst = yvpl_array_copy(src);
}

void yvpl_array_assign_move(YvplArray* dst, YvplArray src) {
    if (dst->ptr == src.ptr && dst->ptr != NULL) return;
    yvpl_array_free(dst);
    *dst = src;
}

// ==================== Tier 3: Interned Shape Transition Graph ====================

#define YVPL_SHAPE_ARENA_CAP 4096

static YvplShape g_shape_arena[YVPL_SHAPE_ARENA_CAP];
static int32_t g_shape_count = 0;
static YvplShape* g_root_shape = NULL;

static YvplShape* yvpl_alloc_shape(void) {
    if (g_shape_count >= YVPL_SHAPE_ARENA_CAP) {
        fprintf(stderr, "YVPL runtime panic: shape arena exhausted\n");
        exit(1);
    }
    YvplShape* s = &g_shape_arena[g_shape_count];
    memset(s, 0, sizeof(YvplShape));
    s->id = g_shape_count++;
    return s;
}

YvplShape* yvpl_shape_root(void) {
    if (!g_root_shape) {
        g_root_shape = yvpl_alloc_shape();
        g_root_shape->total_size = 0;
    }
    return g_root_shape;
}

static size_t align8(size_t n) {
    return (n + 7u) & ~7u;
}

bool yvpl_shape_lookup(const YvplShape* shape, const char* name, size_t* out_offset) {
    const YvplShape* cur = shape;
    while (cur && cur->field_name != NULL) {
        if (strcmp(cur->field_name, name) == 0) {
            if (cur->is_tombstone) return false;
            if (out_offset) *out_offset = cur->field_offset;
            return true;
        }
        cur = cur->parent;
    }
    return false;
}

YvplShape* yvpl_shape_add_field(YvplShape* parent, const char* name, size_t size) {
    if (!parent) parent = yvpl_shape_root();

    // If field already exists and is live, reuse same shape
    size_t existing_off = 0;
    if (yvpl_shape_lookup(parent, name, &existing_off)) {
        return parent;
    }

    // Check existing child transition edge (automatic interning / deduplication)
    for (YvplShape* ch = parent->first_child; ch != NULL; ch = ch->next_sibling) {
        if (!ch->is_tombstone && ch->field_name && strcmp(ch->field_name, name) == 0 && ch->field_size == size) {
            return ch;
        }
    }

    YvplShape* next = yvpl_alloc_shape();
    next->parent = parent;
    next->field_name = name;
    next->field_offset = align8(parent->total_size);
    next->field_size = size;
    next->is_tombstone = false;
    next->total_size = next->field_offset + size;
    next->next_sibling = parent->first_child;
    parent->first_child = next;
    return next;
}

YvplShape* yvpl_shape_remove_field(YvplShape* parent, const char* name) {
    if (!parent) return yvpl_shape_root();

    // Check existing tombstone transition edge
    for (YvplShape* ch = parent->first_child; ch != NULL; ch = ch->next_sibling) {
        if (ch->is_tombstone && ch->field_name && strcmp(ch->field_name, name) == 0) {
            return ch;
        }
    }

    YvplShape* tomb = yvpl_alloc_shape();
    tomb->parent = parent;
    tomb->field_name = name;
    tomb->field_offset = 0;
    tomb->field_size = 0;
    tomb->is_tombstone = true;
    tomb->total_size = parent->total_size; // prefix offsets remain completely intact!
    tomb->next_sibling = parent->first_child;
    parent->first_child = tomb;
    return tomb;
}

void yvpl_dyn_init(YvplDynObj* obj) {
    obj->shape = yvpl_shape_root();
    memset(obj->inline_buf, 0, YVPL_SBO_SIZE);
    obj->heap_buf = NULL;
    obj->heap_cap = 0;
}

void yvpl_dyn_free(YvplDynObj* obj) {
    if (obj && obj->heap_buf) {
        free(obj->heap_buf);
        obj->heap_buf = NULL;
        obj->heap_cap = 0;
    }
}

uint8_t* yvpl_dyn_data(YvplDynObj* obj) {
    return obj->heap_buf ? obj->heap_buf : obj->inline_buf;
}

const uint8_t* yvpl_dyn_cdata(const YvplDynObj* obj) {
    return obj->heap_buf ? obj->heap_buf : obj->inline_buf;
}

void yvpl_dyn_ensure_cap(YvplDynObj* obj, size_t needed) {
    if (needed <= YVPL_SBO_SIZE && !obj->heap_buf) return;
    if (obj->heap_buf && needed <= obj->heap_cap) return;

    size_t new_cap = obj->heap_cap ? obj->heap_cap * 2 : 128;
    while (new_cap < needed) new_cap *= 2;
    uint8_t* buf = (uint8_t*)calloc(1, new_cap);
    if (!buf) {
        fprintf(stderr, "YVPL runtime panic: out of memory spilling dynamic object to heap\n");
        exit(1);
    }
    if (obj->heap_buf) {
        memcpy(buf, obj->heap_buf, obj->heap_cap);
        free(obj->heap_buf);
    } else {
        memcpy(buf, obj->inline_buf, YVPL_SBO_SIZE);
    }
    obj->heap_buf = buf;
    obj->heap_cap = new_cap;
}

YvplDynObj yvpl_dyn_copy(const YvplDynObj* src) {
    YvplDynObj dst;
    dst.shape = src->shape;
    dst.heap_buf = NULL;
    dst.heap_cap = 0;
    if (src->heap_buf) {
        dst.heap_cap = src->heap_cap;
        dst.heap_buf = (uint8_t*)malloc(dst.heap_cap);
        memcpy(dst.heap_buf, src->heap_buf, dst.heap_cap);
    } else {
        memcpy(dst.inline_buf, src->inline_buf, YVPL_SBO_SIZE);
    }
    return dst;
}

YvplDynObj yvpl_dyn_take(YvplDynObj* src) {
    YvplDynObj dst = *src;
    src->heap_buf = NULL;
    src->heap_cap = 0;
    src->shape = yvpl_shape_root();
    return dst;
}

void yvpl_dyn_set_i32(YvplDynObj* obj, const char* name, int32_t val) {
    size_t off = 0;
    if (!yvpl_shape_lookup(obj->shape, name, &off)) {
        obj->shape = yvpl_shape_add_field(obj->shape, name, sizeof(int32_t));
        yvpl_shape_lookup(obj->shape, name, &off);
    }
    yvpl_dyn_ensure_cap(obj, obj->shape->total_size);
    memcpy(yvpl_dyn_data(obj) + off, &val, sizeof(int32_t));
}

int32_t yvpl_dyn_get_i32(const YvplDynObj* obj, const char* name) {
    size_t off = 0;
    if (!yvpl_shape_lookup(obj->shape, name, &off)) {
        fprintf(stderr, "YVPL runtime panic: dynamic object has no live field '%s'\n", name);
        exit(1);
    }
    int32_t val = 0;
    memcpy(&val, yvpl_dyn_cdata(obj) + off, sizeof(int32_t));
    return val;
}

void yvpl_dyn_set_f64(YvplDynObj* obj, const char* name, double val) {
    size_t off = 0;
    if (!yvpl_shape_lookup(obj->shape, name, &off)) {
        obj->shape = yvpl_shape_add_field(obj->shape, name, sizeof(double));
        yvpl_shape_lookup(obj->shape, name, &off);
    }
    yvpl_dyn_ensure_cap(obj, obj->shape->total_size);
    memcpy(yvpl_dyn_data(obj) + off, &val, sizeof(double));
}

double yvpl_dyn_get_f64(const YvplDynObj* obj, const char* name) {
    size_t off = 0;
    if (!yvpl_shape_lookup(obj->shape, name, &off)) {
        fprintf(stderr, "YVPL runtime panic: dynamic object has no live field '%s'\n", name);
        exit(1);
    }
    double val = 0.0;
    memcpy(&val, yvpl_dyn_cdata(obj) + off, sizeof(double));
    return val;
}

void yvpl_dyn_remove(YvplDynObj* obj, const char* name) {
    obj->shape = yvpl_shape_remove_field(obj->shape, name);
}

bool yvpl_dyn_has_field(const YvplDynObj* obj, const char* name) {
    return yvpl_shape_lookup(obj->shape, name, NULL);
}

// ==================== Built-in I/O & Assertions ====================

int32_t yvpl_read_input(void) {
    int32_t val = 0;
    if (scanf("%d", &val) != 1) {
        return 0;
    }
    return val;
}

void yvpl_assert_fn(bool cond, const char* expr_str, int line) {
    if (!cond) {
        fprintf(stderr, "YVPL assertion failed at line %d: %s\n", line, expr_str ? expr_str : "");
        exit(1);
    }
}
