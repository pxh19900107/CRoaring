#include <assert.h>
#include <string.h>
#include <stdint.h>

#include <roaring/roaring64_simple.h>
#include <roaring/roaring.h>
#include <roaring/memory.h>
#include <roaring/portability.h>

#ifdef __cplusplus
using namespace ::roaring::api;
extern "C" {
namespace roaring {
namespace api {
#endif

// ============================================================
// Internal structure definitions
// ============================================================

typedef struct roaring64s_bitmap_s {
    uint32_t *high32s;          // sorted array of high 32-bit keys
    roaring_bitmap_t **bitmaps; // parallel array of 32-bit roaring bitmaps
    int32_t size;               // number of buckets in use
    int32_t capacity;           // allocated capacity
} roaring64s_bitmap_t;

typedef struct roaring64s_iterator_s {
    const roaring64s_bitmap_t *r;
    int32_t bucket_idx;
    roaring_uint32_iterator_t inner_it;
    uint64_t value;
    bool has_value;
    bool saturated_forward;
} roaring64s_iterator_t;

// ============================================================
// Helper functions
// ============================================================

static inline uint32_t r64s_hi32(uint64_t val) {
    return (uint32_t)(val >> 32);
}

static inline uint32_t r64s_lo32(uint64_t val) {
    return (uint32_t)val;
}

static inline uint64_t r64s_join(uint32_t hi, uint32_t lo) {
    return ((uint64_t)hi << 32) | lo;
}

// Binary search: returns index if found, or -(insertion_point + 1).
static int32_t r64s_bsearch(const uint32_t *arr, int32_t size, uint32_t key) {
    int32_t lo = 0, hi = size - 1;
    while (lo <= hi) {
        int32_t mid = lo + ((hi - lo) >> 1);
        if (arr[mid] == key) return mid;
        if (arr[mid] < key)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -(lo + 1);
}

static bool r64s_ensure_capacity(roaring64s_bitmap_t *r, int32_t needed) {
    if (needed <= r->capacity) return true;
    int32_t new_cap = r->capacity < 4 ? 4 : r->capacity;
    while (new_cap < needed) new_cap = new_cap + (new_cap >> 1);
    uint32_t *nk = (uint32_t *)roaring_realloc(
        r->high32s, (size_t)new_cap * sizeof(uint32_t));
    if (!nk) return false;
    r->high32s = nk;
    roaring_bitmap_t **nb = (roaring_bitmap_t **)roaring_realloc(
        r->bitmaps, (size_t)new_cap * sizeof(roaring_bitmap_t *));
    if (!nb) return false;
    r->bitmaps = nb;
    r->capacity = new_cap;
    return true;
}

// Get or create bucket for given high32.
static roaring_bitmap_t *r64s_get_or_create(roaring64s_bitmap_t *r,
                                            uint32_t high32) {
    int32_t idx = r64s_bsearch(r->high32s, r->size, high32);
    if (idx >= 0) return r->bitmaps[idx];
    int32_t pos = -(idx + 1);
    if (!r64s_ensure_capacity(r, r->size + 1)) return NULL;
    memmove(r->high32s + pos + 1, r->high32s + pos,
            (size_t)(r->size - pos) * sizeof(uint32_t));
    memmove(r->bitmaps + pos + 1, r->bitmaps + pos,
            (size_t)(r->size - pos) * sizeof(roaring_bitmap_t *));
    r->high32s[pos] = high32;
    r->bitmaps[pos] = roaring_bitmap_create();
    r->size++;
    return r->bitmaps[pos];
}

// Find bucket index. Returns index or -1.
static int32_t r64s_find(const roaring64s_bitmap_t *r, uint32_t high32) {
    int32_t idx = r64s_bsearch(r->high32s, r->size, high32);
    return idx >= 0 ? idx : -1;
}

// Remove bucket at index (frees the bitmap).
static void r64s_remove_bucket(roaring64s_bitmap_t *r, int32_t idx) {
    roaring_bitmap_free(r->bitmaps[idx]);
    memmove(r->high32s + idx, r->high32s + idx + 1,
            (size_t)(r->size - idx - 1) * sizeof(uint32_t));
    memmove(r->bitmaps + idx, r->bitmaps + idx + 1,
            (size_t)(r->size - idx - 1) * sizeof(roaring_bitmap_t *));
    r->size--;
}

static void r64s_remove_if_empty(roaring64s_bitmap_t *r, int32_t idx) {
    if (roaring_bitmap_is_empty(r->bitmaps[idx])) {
        r64s_remove_bucket(r, idx);
    }
}

// ============================================================
// Create / Destroy
// ============================================================

roaring64s_bitmap_t *roaring64s_bitmap_create(void) {
    return roaring64s_bitmap_create_with_capacity(0);
}

roaring64s_bitmap_t *roaring64s_bitmap_create_with_capacity(uint32_t cap) {
    roaring64s_bitmap_t *r =
        (roaring64s_bitmap_t *)roaring_malloc(sizeof(roaring64s_bitmap_t));
    if (!r) return NULL;
    r->size = 0;
    r->capacity = 0;
    r->high32s = NULL;
    r->bitmaps = NULL;
    if (cap > 0 && !r64s_ensure_capacity(r, (int32_t)cap)) {
        roaring_free(r);
        return NULL;
    }
    return r;
}

void roaring64s_bitmap_free(roaring64s_bitmap_t *r) {
    if (!r) return;
    for (int32_t i = 0; i < r->size; i++) {
        roaring_bitmap_free(r->bitmaps[i]);
    }
    roaring_free(r->high32s);
    roaring_free(r->bitmaps);
    roaring_free(r);
}

roaring64s_bitmap_t *roaring64s_bitmap_copy(const roaring64s_bitmap_t *r) {
    if (!r) return NULL;
    roaring64s_bitmap_t *copy =
        roaring64s_bitmap_create_with_capacity((uint32_t)r->size);
    if (!copy) return NULL;
    for (int32_t i = 0; i < r->size; i++) {
        copy->high32s[i] = r->high32s[i];
        copy->bitmaps[i] = roaring_bitmap_copy(r->bitmaps[i]);
        if (!copy->bitmaps[i]) {
            copy->size = i;
            roaring64s_bitmap_free(copy);
            return NULL;
        }
    }
    copy->size = r->size;
    return copy;
}

roaring64s_bitmap_t *roaring64s_bitmap_of_ptr(size_t n_args,
                                              const uint64_t *vals) {
    roaring64s_bitmap_t *r = roaring64s_bitmap_create();
    if (!r) return NULL;
    roaring64s_bulk_context_t ctx = {0, -1};
    for (size_t i = 0; i < n_args; i++) {
        roaring64s_bitmap_add_bulk(r, &ctx, vals[i]);
    }
    return r;
}

roaring64s_bitmap_t *roaring64s_bitmap_from_range(uint64_t min, uint64_t max,
                                                  uint64_t step) {
    if (step == 0 || min >= max) return roaring64s_bitmap_create();
    roaring64s_bitmap_t *r = roaring64s_bitmap_create();
    if (!r) return NULL;
    if (step == 1) {
        roaring64s_bitmap_add_range(r, min, max);
    } else {
        for (uint64_t v = min; v < max; v += step) {
            roaring64s_bitmap_add(r, v);
            if (v + step < v) break; // overflow
        }
    }
    return r;
}

// ============================================================
// Add Operations
// ============================================================

void roaring64s_bitmap_add(roaring64s_bitmap_t *r, uint64_t val) {
    roaring_bitmap_t *bm = r64s_get_or_create(r, r64s_hi32(val));
    if (bm) roaring_bitmap_add(bm, r64s_lo32(val));
}

bool roaring64s_bitmap_add_checked(roaring64s_bitmap_t *r, uint64_t val) {
    roaring_bitmap_t *bm = r64s_get_or_create(r, r64s_hi32(val));
    if (!bm) return false;
    return roaring_bitmap_add_checked(bm, r64s_lo32(val));
}

void roaring64s_bitmap_add_bulk(roaring64s_bitmap_t *r,
                                roaring64s_bulk_context_t *context,
                                uint64_t val) {
    uint32_t hi = r64s_hi32(val);
    roaring_bitmap_t *bm;
    if (context->bucket_idx >= 0 && context->bucket_idx < r->size &&
        context->high32 == hi) {
        bm = r->bitmaps[context->bucket_idx];
    } else {
        bm = r64s_get_or_create(r, hi);
        context->high32 = hi;
        context->bucket_idx = r64s_find(r, hi);
    }
    if (bm) roaring_bitmap_add(bm, r64s_lo32(val));
}

void roaring64s_bitmap_add_many(roaring64s_bitmap_t *r, size_t n_args,
                                const uint64_t *vals) {
    roaring64s_bulk_context_t ctx = {0, -1};
    for (size_t i = 0; i < n_args; i++) {
        roaring64s_bitmap_add_bulk(r, &ctx, vals[i]);
    }
}

void roaring64s_bitmap_add_range_closed(roaring64s_bitmap_t *r, uint64_t min,
                                        uint64_t max) {
    if (min > max) return;
    uint32_t hi_min = r64s_hi32(min), lo_min = r64s_lo32(min);
    uint32_t hi_max = r64s_hi32(max), lo_max = r64s_lo32(max);
    if (hi_min == hi_max) {
        roaring_bitmap_t *bm = r64s_get_or_create(r, hi_min);
        if (bm) roaring_bitmap_add_range_closed(bm, lo_min, lo_max);
        return;
    }
    // First bucket: [lo_min, UINT32_MAX]
    {
        roaring_bitmap_t *bm = r64s_get_or_create(r, hi_min);
        if (bm) roaring_bitmap_add_range_closed(bm, lo_min, UINT32_MAX);
    }
    // Middle buckets: full range
    for (uint64_t h = (uint64_t)hi_min + 1; h < (uint64_t)hi_max; h++) {
        roaring_bitmap_t *bm = r64s_get_or_create(r, (uint32_t)h);
        if (bm) roaring_bitmap_add_range_closed(bm, 0, UINT32_MAX);
    }
    // Last bucket: [0, lo_max]
    {
        roaring_bitmap_t *bm = r64s_get_or_create(r, hi_max);
        if (bm) roaring_bitmap_add_range_closed(bm, 0, lo_max);
    }
}

void roaring64s_bitmap_add_range(roaring64s_bitmap_t *r, uint64_t min,
                                 uint64_t max) {
    if (max <= min) return;
    roaring64s_bitmap_add_range_closed(r, min, max - 1);
}

// ============================================================
// Remove Operations
// ============================================================

void roaring64s_bitmap_remove(roaring64s_bitmap_t *r, uint64_t val) {
    int32_t idx = r64s_find(r, r64s_hi32(val));
    if (idx < 0) return;
    roaring_bitmap_remove(r->bitmaps[idx], r64s_lo32(val));
    r64s_remove_if_empty(r, idx);
}

bool roaring64s_bitmap_remove_checked(roaring64s_bitmap_t *r, uint64_t val) {
    int32_t idx = r64s_find(r, r64s_hi32(val));
    if (idx < 0) return false;
    bool removed =
        roaring_bitmap_remove_checked(r->bitmaps[idx], r64s_lo32(val));
    r64s_remove_if_empty(r, idx);
    return removed;
}

void roaring64s_bitmap_remove_many(roaring64s_bitmap_t *r, size_t n_args,
                                   const uint64_t *vals) {
    for (size_t i = 0; i < n_args; i++) {
        roaring64s_bitmap_remove(r, vals[i]);
    }
}

void roaring64s_bitmap_remove_range_closed(roaring64s_bitmap_t *r, uint64_t min,
                                           uint64_t max) {
    if (min > max) return;
    uint32_t hi_min = r64s_hi32(min), hi_max = r64s_hi32(max);
    uint32_t lo_min = r64s_lo32(min), lo_max = r64s_lo32(max);
    int32_t start = r64s_bsearch(r->high32s, r->size, hi_min);
    if (start < 0) start = -(start + 1);
    for (int32_t i = start; i < r->size && r->high32s[i] <= hi_max;) {
        uint32_t h = r->high32s[i];
        uint32_t rlo = (h == hi_min) ? lo_min : 0;
        uint32_t rhi = (h == hi_max) ? lo_max : UINT32_MAX;
        roaring_bitmap_remove_range_closed(r->bitmaps[i], rlo, rhi);
        if (roaring_bitmap_is_empty(r->bitmaps[i])) {
            r64s_remove_bucket(r, i);
        } else {
            i++;
        }
    }
}

void roaring64s_bitmap_remove_range(roaring64s_bitmap_t *r, uint64_t min,
                                    uint64_t max) {
    if (max <= min) return;
    roaring64s_bitmap_remove_range_closed(r, min, max - 1);
}

void roaring64s_bitmap_clear(roaring64s_bitmap_t *r) {
    for (int32_t i = 0; i < r->size; i++) {
        roaring_bitmap_free(r->bitmaps[i]);
    }
    r->size = 0;
}

// ============================================================
// Query Operations
// ============================================================

bool roaring64s_bitmap_contains(const roaring64s_bitmap_t *r, uint64_t val) {
    int32_t idx = r64s_find(r, r64s_hi32(val));
    if (idx < 0) return false;
    return roaring_bitmap_contains(r->bitmaps[idx], r64s_lo32(val));
}

bool roaring64s_bitmap_contains_range(const roaring64s_bitmap_t *r,
                                      uint64_t min, uint64_t max) {
    if (max <= min) return true;
    uint64_t cmax = max - 1;
    uint32_t hi_min = r64s_hi32(min), lo_min = r64s_lo32(min);
    uint32_t hi_max = r64s_hi32(cmax), lo_max = r64s_lo32(cmax);
    for (uint64_t h = hi_min; h <= (uint64_t)hi_max; h++) {
        int32_t idx = r64s_find(r, (uint32_t)h);
        if (idx < 0) return false;
        uint32_t rlo = ((uint32_t)h == hi_min) ? lo_min : 0;
        uint32_t rhi = ((uint32_t)h == hi_max) ? lo_max : UINT32_MAX;
        if (!roaring_bitmap_contains_range_closed(r->bitmaps[idx], rlo, rhi))
            return false;
    }
    return true;
}

bool roaring64s_bitmap_contains_bulk(const roaring64s_bitmap_t *r,
                                     roaring64s_bulk_context_t *context,
                                     uint64_t val) {
    uint32_t hi = r64s_hi32(val);
    int32_t idx;
    if (context->bucket_idx >= 0 && context->bucket_idx < r->size &&
        context->high32 == hi) {
        idx = context->bucket_idx;
    } else {
        idx = r64s_find(r, hi);
        context->high32 = hi;
        context->bucket_idx = idx;
    }
    if (idx < 0) return false;
    return roaring_bitmap_contains(r->bitmaps[idx], r64s_lo32(val));
}

bool roaring64s_bitmap_select(const roaring64s_bitmap_t *r, uint64_t rank,
                              uint64_t *element) {
    uint64_t remaining = rank;
    for (int32_t i = 0; i < r->size; i++) {
        uint64_t card = roaring_bitmap_get_cardinality(r->bitmaps[i]);
        if (remaining < card) {
            uint32_t lo;
            if (roaring_bitmap_select(r->bitmaps[i], (uint32_t)remaining,
                                      &lo)) {
                *element = r64s_join(r->high32s[i], lo);
                return true;
            }
            return false;
        }
        remaining -= card;
    }
    return false;
}

uint64_t roaring64s_bitmap_rank(const roaring64s_bitmap_t *r, uint64_t val) {
    uint32_t hi = r64s_hi32(val), lo = r64s_lo32(val);
    uint64_t rank = 0;
    for (int32_t i = 0; i < r->size; i++) {
        if (r->high32s[i] < hi) {
            rank += roaring_bitmap_get_cardinality(r->bitmaps[i]);
        } else if (r->high32s[i] == hi) {
            rank += roaring_bitmap_rank(r->bitmaps[i], lo);
            break;
        } else {
            break;
        }
    }
    return rank;
}

bool roaring64s_bitmap_get_index(const roaring64s_bitmap_t *r, uint64_t val,
                                 uint64_t *out_index) {
    uint32_t hi = r64s_hi32(val);
    int32_t idx = r64s_find(r, hi);
    if (idx < 0) return false;
    if (!roaring_bitmap_contains(r->bitmaps[idx], r64s_lo32(val))) return false;
    uint64_t index = 0;
    for (int32_t i = 0; i < idx; i++) {
        index += roaring_bitmap_get_cardinality(r->bitmaps[i]);
    }
    index += roaring_bitmap_rank(r->bitmaps[idx], r64s_lo32(val)) - 1;
    *out_index = index;
    return true;
}

uint64_t roaring64s_bitmap_get_cardinality(const roaring64s_bitmap_t *r) {
    uint64_t card = 0;
    for (int32_t i = 0; i < r->size; i++) {
        card += roaring_bitmap_get_cardinality(r->bitmaps[i]);
    }
    return card;
}

uint64_t roaring64s_bitmap_range_cardinality(const roaring64s_bitmap_t *r,
                                             uint64_t min, uint64_t max) {
    if (max <= min) return 0;
    uint64_t cmax = max - 1;
    uint32_t hi_min = r64s_hi32(min), lo_min = r64s_lo32(min);
    uint32_t hi_max = r64s_hi32(cmax), lo_max = r64s_lo32(cmax);
    uint64_t card = 0;
    for (int32_t i = 0; i < r->size; i++) {
        uint32_t h = r->high32s[i];
        if (h < hi_min || h > hi_max) continue;
        if (h == hi_min && h == hi_max) {
            card += roaring_bitmap_range_cardinality_closed(r->bitmaps[i],
                                                            lo_min, lo_max);
        } else if (h == hi_min) {
            card += roaring_bitmap_range_cardinality(
                r->bitmaps[i], lo_min, (uint64_t)UINT32_MAX + 1);
        } else if (h == hi_max) {
            card += roaring_bitmap_range_cardinality(r->bitmaps[i], 0,
                                                     (uint64_t)lo_max + 1);
        } else {
            card += roaring_bitmap_get_cardinality(r->bitmaps[i]);
        }
    }
    return card;
}

bool roaring64s_bitmap_is_empty(const roaring64s_bitmap_t *r) {
    return r->size == 0;
}

uint64_t roaring64s_bitmap_minimum(const roaring64s_bitmap_t *r) {
    if (r->size == 0) return UINT64_MAX;
    return r64s_join(r->high32s[0], roaring_bitmap_minimum(r->bitmaps[0]));
}

uint64_t roaring64s_bitmap_maximum(const roaring64s_bitmap_t *r) {
    if (r->size == 0) return 0;
    int32_t last = r->size - 1;
    return r64s_join(r->high32s[last],
                     roaring_bitmap_maximum(r->bitmaps[last]));
}

// ============================================================
// Optimization
// ============================================================

bool roaring64s_bitmap_run_optimize(roaring64s_bitmap_t *r) {
    bool has_run = false;
    for (int32_t i = 0; i < r->size; i++) {
        if (roaring_bitmap_run_optimize(r->bitmaps[i])) has_run = true;
    }
    return has_run;
}

size_t roaring64s_bitmap_shrink_to_fit(roaring64s_bitmap_t *r) {
    size_t saved = 0;
    for (int32_t i = 0; i < r->size; i++) {
        saved += roaring_bitmap_shrink_to_fit(r->bitmaps[i]);
    }
    if (r->capacity > r->size && r->size > 0) {
        uint32_t *nk = (uint32_t *)roaring_realloc(
            r->high32s, (size_t)r->size * sizeof(uint32_t));
        roaring_bitmap_t **nb = (roaring_bitmap_t **)roaring_realloc(
            r->bitmaps, (size_t)r->size * sizeof(roaring_bitmap_t *));
        if (nk) {
            saved += (size_t)(r->capacity - r->size) * sizeof(uint32_t);
            r->high32s = nk;
        }
        if (nb) {
            saved +=
                (size_t)(r->capacity - r->size) * sizeof(roaring_bitmap_t *);
            r->bitmaps = nb;
        }
        r->capacity = r->size;
    }
    return saved;
}

// ============================================================
// Statistics
// ============================================================

void roaring64s_bitmap_statistics(const roaring64s_bitmap_t *r,
                                  roaring64_statistics_t *stat) {
    memset(stat, 0, sizeof(*stat));
    for (int32_t i = 0; i < r->size; i++) {
        roaring_statistics_t s;
        roaring_bitmap_statistics(r->bitmaps[i], &s);
        stat->n_containers += s.n_containers;
        stat->n_array_containers += s.n_array_containers;
        stat->n_run_containers += s.n_run_containers;
        stat->n_bitset_containers += s.n_bitset_containers;
        stat->n_values_array_containers += s.n_values_array_containers;
        stat->n_values_run_containers += s.n_values_run_containers;
        stat->n_values_bitset_containers += s.n_values_bitset_containers;
        stat->n_bytes_array_containers += s.n_bytes_array_containers;
        stat->n_bytes_run_containers += s.n_bytes_run_containers;
        stat->n_bytes_bitset_containers += s.n_bytes_bitset_containers;
        stat->cardinality += s.cardinality;
    }
    if (r->size > 0) {
        stat->min_value = roaring64s_bitmap_minimum(r);
        stat->max_value = roaring64s_bitmap_maximum(r);
    }
}

// ============================================================
// Comparison
// ============================================================

bool roaring64s_bitmap_equals(const roaring64s_bitmap_t *r1,
                              const roaring64s_bitmap_t *r2) {
    if (r1->size != r2->size) return false;
    for (int32_t i = 0; i < r1->size; i++) {
        if (r1->high32s[i] != r2->high32s[i]) return false;
        if (!roaring_bitmap_equals(r1->bitmaps[i], r2->bitmaps[i]))
            return false;
    }
    return true;
}

bool roaring64s_bitmap_is_subset(const roaring64s_bitmap_t *r1,
                                 const roaring64s_bitmap_t *r2) {
    int32_t j = 0;
    for (int32_t i = 0; i < r1->size; i++) {
        while (j < r2->size && r2->high32s[j] < r1->high32s[i]) j++;
        if (j >= r2->size || r2->high32s[j] != r1->high32s[i]) return false;
        if (!roaring_bitmap_is_subset(r1->bitmaps[i], r2->bitmaps[j]))
            return false;
    }
    return true;
}

bool roaring64s_bitmap_is_strict_subset(const roaring64s_bitmap_t *r1,
                                        const roaring64s_bitmap_t *r2) {
    return roaring64s_bitmap_is_subset(r1, r2) &&
           roaring64s_bitmap_get_cardinality(r1) <
               roaring64s_bitmap_get_cardinality(r2);
}

// ============================================================
// Set Operations
// ============================================================

roaring64s_bitmap_t *roaring64s_bitmap_and(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2) {
    roaring64s_bitmap_t *result = roaring64s_bitmap_create();
    if (!result) return NULL;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            roaring_bitmap_t *inter =
                roaring_bitmap_and(r1->bitmaps[i], r2->bitmaps[j]);
            if (inter && !roaring_bitmap_is_empty(inter)) {
                r64s_ensure_capacity(result, result->size + 1);
                result->high32s[result->size] = r1->high32s[i];
                result->bitmaps[result->size] = inter;
                result->size++;
            } else {
                roaring_bitmap_free(inter);
            }
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            i++;
        } else {
            j++;
        }
    }
    return result;
}

uint64_t roaring64s_bitmap_and_cardinality(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2) {
    uint64_t card = 0;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            card += roaring_bitmap_and_cardinality(r1->bitmaps[i],
                                                   r2->bitmaps[j]);
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            i++;
        } else {
            j++;
        }
    }
    return card;
}

void roaring64s_bitmap_and_inplace(roaring64s_bitmap_t *r1,
                                   const roaring64s_bitmap_t *r2) {
    int32_t j = 0;
    for (int32_t i = 0; i < r1->size;) {
        while (j < r2->size && r2->high32s[j] < r1->high32s[i]) j++;
        if (j >= r2->size || r2->high32s[j] != r1->high32s[i]) {
            r64s_remove_bucket(r1, i);
        } else {
            roaring_bitmap_and_inplace(r1->bitmaps[i], r2->bitmaps[j]);
            if (roaring_bitmap_is_empty(r1->bitmaps[i])) {
                r64s_remove_bucket(r1, i);
            } else {
                i++;
            }
            j++;
        }
    }
}

bool roaring64s_bitmap_intersect(const roaring64s_bitmap_t *r1,
                                 const roaring64s_bitmap_t *r2) {
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            if (roaring_bitmap_intersect(r1->bitmaps[i], r2->bitmaps[j]))
                return true;
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            i++;
        } else {
            j++;
        }
    }
    return false;
}

double roaring64s_bitmap_jaccard_index(const roaring64s_bitmap_t *r1,
                                       const roaring64s_bitmap_t *r2) {
    uint64_t and_card = roaring64s_bitmap_and_cardinality(r1, r2);
    uint64_t or_card = roaring64s_bitmap_or_cardinality(r1, r2);
    if (or_card == 0) return 0.0;
    return (double)and_card / (double)or_card;
}

roaring64s_bitmap_t *roaring64s_bitmap_or(const roaring64s_bitmap_t *r1,
                                          const roaring64s_bitmap_t *r2) {
    roaring64s_bitmap_t *result = roaring64s_bitmap_create();
    if (!result) return NULL;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        r64s_ensure_capacity(result, result->size + 1);
        if (r1->high32s[i] == r2->high32s[j]) {
            result->high32s[result->size] = r1->high32s[i];
            result->bitmaps[result->size] =
                roaring_bitmap_or(r1->bitmaps[i], r2->bitmaps[j]);
            result->size++;
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            result->high32s[result->size] = r1->high32s[i];
            result->bitmaps[result->size] =
                roaring_bitmap_copy(r1->bitmaps[i]);
            result->size++;
            i++;
        } else {
            result->high32s[result->size] = r2->high32s[j];
            result->bitmaps[result->size] =
                roaring_bitmap_copy(r2->bitmaps[j]);
            result->size++;
            j++;
        }
    }
    while (i < r1->size) {
        r64s_ensure_capacity(result, result->size + 1);
        result->high32s[result->size] = r1->high32s[i];
        result->bitmaps[result->size] = roaring_bitmap_copy(r1->bitmaps[i]);
        result->size++;
        i++;
    }
    while (j < r2->size) {
        r64s_ensure_capacity(result, result->size + 1);
        result->high32s[result->size] = r2->high32s[j];
        result->bitmaps[result->size] = roaring_bitmap_copy(r2->bitmaps[j]);
        result->size++;
        j++;
    }
    return result;
}

uint64_t roaring64s_bitmap_or_cardinality(const roaring64s_bitmap_t *r1,
                                          const roaring64s_bitmap_t *r2) {
    uint64_t card = 0;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            card += roaring_bitmap_or_cardinality(r1->bitmaps[i],
                                                  r2->bitmaps[j]);
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            card += roaring_bitmap_get_cardinality(r1->bitmaps[i]);
            i++;
        } else {
            card += roaring_bitmap_get_cardinality(r2->bitmaps[j]);
            j++;
        }
    }
    while (i < r1->size) {
        card += roaring_bitmap_get_cardinality(r1->bitmaps[i++]);
    }
    while (j < r2->size) {
        card += roaring_bitmap_get_cardinality(r2->bitmaps[j++]);
    }
    return card;
}

void roaring64s_bitmap_or_inplace(roaring64s_bitmap_t *r1,
                                  const roaring64s_bitmap_t *r2) {
    if (r2->size == 0) return;
    int32_t max_sz = r1->size + r2->size;
    uint32_t *nk =
        (uint32_t *)roaring_malloc((size_t)max_sz * sizeof(uint32_t));
    roaring_bitmap_t **nb = (roaring_bitmap_t **)roaring_malloc(
        (size_t)max_sz * sizeof(roaring_bitmap_t *));
    if (!nk || !nb) {
        roaring_free(nk);
        roaring_free(nb);
        return;
    }
    int32_t new_sz = 0, i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            roaring_bitmap_or_inplace(r1->bitmaps[i], r2->bitmaps[j]);
            nk[new_sz] = r1->high32s[i];
            nb[new_sz] = r1->bitmaps[i];
            new_sz++;
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            nk[new_sz] = r1->high32s[i];
            nb[new_sz] = r1->bitmaps[i];
            new_sz++;
            i++;
        } else {
            nk[new_sz] = r2->high32s[j];
            nb[new_sz] = roaring_bitmap_copy(r2->bitmaps[j]);
            new_sz++;
            j++;
        }
    }
    while (i < r1->size) {
        nk[new_sz] = r1->high32s[i];
        nb[new_sz] = r1->bitmaps[i];
        new_sz++;
        i++;
    }
    while (j < r2->size) {
        nk[new_sz] = r2->high32s[j];
        nb[new_sz] = roaring_bitmap_copy(r2->bitmaps[j]);
        new_sz++;
        j++;
    }
    roaring_free(r1->high32s);
    roaring_free(r1->bitmaps);
    r1->high32s = nk;
    r1->bitmaps = nb;
    r1->size = new_sz;
    r1->capacity = max_sz;
}

roaring64s_bitmap_t *roaring64s_bitmap_xor(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2) {
    roaring64s_bitmap_t *result = roaring64s_bitmap_create();
    if (!result) return NULL;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            roaring_bitmap_t *x =
                roaring_bitmap_xor(r1->bitmaps[i], r2->bitmaps[j]);
            if (x && !roaring_bitmap_is_empty(x)) {
                r64s_ensure_capacity(result, result->size + 1);
                result->high32s[result->size] = r1->high32s[i];
                result->bitmaps[result->size] = x;
                result->size++;
            } else {
                roaring_bitmap_free(x);
            }
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            r64s_ensure_capacity(result, result->size + 1);
            result->high32s[result->size] = r1->high32s[i];
            result->bitmaps[result->size] =
                roaring_bitmap_copy(r1->bitmaps[i]);
            result->size++;
            i++;
        } else {
            r64s_ensure_capacity(result, result->size + 1);
            result->high32s[result->size] = r2->high32s[j];
            result->bitmaps[result->size] =
                roaring_bitmap_copy(r2->bitmaps[j]);
            result->size++;
            j++;
        }
    }
    while (i < r1->size) {
        r64s_ensure_capacity(result, result->size + 1);
        result->high32s[result->size] = r1->high32s[i];
        result->bitmaps[result->size] = roaring_bitmap_copy(r1->bitmaps[i]);
        result->size++;
        i++;
    }
    while (j < r2->size) {
        r64s_ensure_capacity(result, result->size + 1);
        result->high32s[result->size] = r2->high32s[j];
        result->bitmaps[result->size] = roaring_bitmap_copy(r2->bitmaps[j]);
        result->size++;
        j++;
    }
    return result;
}

uint64_t roaring64s_bitmap_xor_cardinality(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2) {
    uint64_t card = 0;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            card += roaring_bitmap_xor_cardinality(r1->bitmaps[i],
                                                   r2->bitmaps[j]);
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            card += roaring_bitmap_get_cardinality(r1->bitmaps[i]);
            i++;
        } else {
            card += roaring_bitmap_get_cardinality(r2->bitmaps[j]);
            j++;
        }
    }
    while (i < r1->size) {
        card += roaring_bitmap_get_cardinality(r1->bitmaps[i++]);
    }
    while (j < r2->size) {
        card += roaring_bitmap_get_cardinality(r2->bitmaps[j++]);
    }
    return card;
}

void roaring64s_bitmap_xor_inplace(roaring64s_bitmap_t *r1,
                                   const roaring64s_bitmap_t *r2) {
    int32_t max_sz = r1->size + r2->size;
    uint32_t *nk =
        (uint32_t *)roaring_malloc((size_t)max_sz * sizeof(uint32_t));
    roaring_bitmap_t **nb = (roaring_bitmap_t **)roaring_malloc(
        (size_t)max_sz * sizeof(roaring_bitmap_t *));
    if (!nk || !nb) {
        roaring_free(nk);
        roaring_free(nb);
        return;
    }
    int32_t new_sz = 0, i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            roaring_bitmap_xor_inplace(r1->bitmaps[i], r2->bitmaps[j]);
            if (!roaring_bitmap_is_empty(r1->bitmaps[i])) {
                nk[new_sz] = r1->high32s[i];
                nb[new_sz] = r1->bitmaps[i];
                new_sz++;
            } else {
                roaring_bitmap_free(r1->bitmaps[i]);
            }
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            nk[new_sz] = r1->high32s[i];
            nb[new_sz] = r1->bitmaps[i];
            new_sz++;
            i++;
        } else {
            nk[new_sz] = r2->high32s[j];
            nb[new_sz] = roaring_bitmap_copy(r2->bitmaps[j]);
            new_sz++;
            j++;
        }
    }
    while (i < r1->size) {
        nk[new_sz] = r1->high32s[i];
        nb[new_sz] = r1->bitmaps[i];
        new_sz++;
        i++;
    }
    while (j < r2->size) {
        nk[new_sz] = r2->high32s[j];
        nb[new_sz] = roaring_bitmap_copy(r2->bitmaps[j]);
        new_sz++;
        j++;
    }
    roaring_free(r1->high32s);
    roaring_free(r1->bitmaps);
    r1->high32s = nk;
    r1->bitmaps = nb;
    r1->size = new_sz;
    r1->capacity = max_sz;
}

roaring64s_bitmap_t *roaring64s_bitmap_andnot(const roaring64s_bitmap_t *r1,
                                              const roaring64s_bitmap_t *r2) {
    roaring64s_bitmap_t *result = roaring64s_bitmap_create();
    if (!result) return NULL;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            roaring_bitmap_t *an =
                roaring_bitmap_andnot(r1->bitmaps[i], r2->bitmaps[j]);
            if (an && !roaring_bitmap_is_empty(an)) {
                r64s_ensure_capacity(result, result->size + 1);
                result->high32s[result->size] = r1->high32s[i];
                result->bitmaps[result->size] = an;
                result->size++;
            } else {
                roaring_bitmap_free(an);
            }
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            r64s_ensure_capacity(result, result->size + 1);
            result->high32s[result->size] = r1->high32s[i];
            result->bitmaps[result->size] =
                roaring_bitmap_copy(r1->bitmaps[i]);
            result->size++;
            i++;
        } else {
            j++;
        }
    }
    while (i < r1->size) {
        r64s_ensure_capacity(result, result->size + 1);
        result->high32s[result->size] = r1->high32s[i];
        result->bitmaps[result->size] = roaring_bitmap_copy(r1->bitmaps[i]);
        result->size++;
        i++;
    }
    return result;
}

uint64_t roaring64s_bitmap_andnot_cardinality(const roaring64s_bitmap_t *r1,
                                              const roaring64s_bitmap_t *r2) {
    uint64_t card = 0;
    int32_t i = 0, j = 0;
    while (i < r1->size && j < r2->size) {
        if (r1->high32s[i] == r2->high32s[j]) {
            card += roaring_bitmap_andnot_cardinality(r1->bitmaps[i],
                                                      r2->bitmaps[j]);
            i++;
            j++;
        } else if (r1->high32s[i] < r2->high32s[j]) {
            card += roaring_bitmap_get_cardinality(r1->bitmaps[i]);
            i++;
        } else {
            j++;
        }
    }
    while (i < r1->size) {
        card += roaring_bitmap_get_cardinality(r1->bitmaps[i++]);
    }
    return card;
}

void roaring64s_bitmap_andnot_inplace(roaring64s_bitmap_t *r1,
                                      const roaring64s_bitmap_t *r2) {
    int32_t j = 0;
    for (int32_t i = 0; i < r1->size;) {
        while (j < r2->size && r2->high32s[j] < r1->high32s[i]) j++;
        if (j < r2->size && r2->high32s[j] == r1->high32s[i]) {
            roaring_bitmap_andnot_inplace(r1->bitmaps[i], r2->bitmaps[j]);
            if (roaring_bitmap_is_empty(r1->bitmaps[i])) {
                r64s_remove_bucket(r1, i);
            } else {
                i++;
            }
            j++;
        } else {
            i++;
        }
    }
}

// ============================================================
// Serialization
// ============================================================

size_t roaring64s_bitmap_portable_size_in_bytes(const roaring64s_bitmap_t *r) {
    size_t size = sizeof(uint64_t); // bucket count
    for (int32_t i = 0; i < r->size; i++) {
        size += sizeof(uint32_t); // high32
        size += roaring_bitmap_portable_size_in_bytes(r->bitmaps[i]);
    }
    return size;
}

size_t roaring64s_bitmap_portable_serialize(const roaring64s_bitmap_t *r,
                                            char *buf) {
    if (!buf) return 0;
    const char *initial = buf;
    uint64_t count = (uint64_t)r->size;
    memcpy(buf, &count, sizeof(count));
    buf += sizeof(count);
    for (int32_t i = 0; i < r->size; i++) {
        memcpy(buf, &r->high32s[i], sizeof(uint32_t));
        buf += sizeof(uint32_t);
        buf += roaring_bitmap_portable_serialize(r->bitmaps[i], buf);
    }
    return (size_t)(buf - initial);
}

roaring64s_bitmap_t *roaring64s_bitmap_portable_deserialize_safe(
    const char *buf, size_t maxbytes) {
    if (!buf) return NULL;
    size_t read_bytes = 0;
    uint64_t buckets;
    if (read_bytes + sizeof(buckets) > maxbytes) return NULL;
    memcpy(&buckets, buf, sizeof(buckets));
    buf += sizeof(buckets);
    read_bytes += sizeof(buckets);
    if (buckets > UINT32_MAX) return NULL;

    roaring64s_bitmap_t *r =
        roaring64s_bitmap_create_with_capacity((uint32_t)buckets);
    if (!r) return NULL;

    int64_t prev_high32 = -1;
    for (uint64_t b = 0; b < buckets; b++) {
        uint32_t high32;
        if (read_bytes + sizeof(high32) > maxbytes) {
            roaring64s_bitmap_free(r);
            return NULL;
        }
        memcpy(&high32, buf, sizeof(high32));
        buf += sizeof(high32);
        read_bytes += sizeof(high32);
        if ((int64_t)high32 <= prev_high32) {
            roaring64s_bitmap_free(r);
            return NULL;
        }
        prev_high32 = high32;

        size_t bm32_size = roaring_bitmap_portable_deserialize_size(
            buf, maxbytes - read_bytes);
        if (bm32_size == 0) {
            roaring64s_bitmap_free(r);
            return NULL;
        }
        roaring_bitmap_t *bm32 = roaring_bitmap_portable_deserialize_safe(
            buf, maxbytes - read_bytes);
        if (!bm32) {
            roaring64s_bitmap_free(r);
            return NULL;
        }
        buf += bm32_size;
        read_bytes += bm32_size;

        r->high32s[r->size] = high32;
        r->bitmaps[r->size] = bm32;
        r->size++;
    }
    return r;
}

size_t roaring64s_bitmap_portable_deserialize_size(const char *buf,
                                                   size_t maxbytes) {
    if (!buf) return 0;
    size_t read_bytes = 0;
    uint64_t buckets;
    if (read_bytes + sizeof(buckets) > maxbytes) return 0;
    memcpy(&buckets, buf, sizeof(buckets));
    buf += sizeof(buckets);
    read_bytes += sizeof(buckets);
    if (buckets > UINT32_MAX) return 0;
    for (uint64_t b = 0; b < buckets; b++) {
        if (read_bytes + sizeof(uint32_t) > maxbytes) return 0;
        buf += sizeof(uint32_t);
        read_bytes += sizeof(uint32_t);
        size_t bm32_size = roaring_bitmap_portable_deserialize_size(
            buf, maxbytes - read_bytes);
        if (bm32_size == 0) return 0;
        buf += bm32_size;
        read_bytes += bm32_size;
    }
    return read_bytes;
}

// ============================================================
// Iteration
// ============================================================

bool roaring64s_bitmap_iterate(const roaring64s_bitmap_t *r,
                               roaring_iterator64 iterator, void *ptr) {
    for (int32_t i = 0; i < r->size; i++) {
        uint64_t high_bits = (uint64_t)r->high32s[i] << 32;
        if (!roaring_iterate64(r->bitmaps[i], iterator, high_bits, ptr))
            return false;
    }
    return true;
}

void roaring64s_bitmap_to_uint64_array(const roaring64s_bitmap_t *r,
                                       uint64_t *out) {
    size_t offset = 0;
    for (int32_t i = 0; i < r->size; i++) {
        uint64_t card = roaring_bitmap_get_cardinality(r->bitmaps[i]);
        uint32_t *tmp = (uint32_t *)roaring_malloc((size_t)card * sizeof(uint32_t));
        if (!tmp) return;
        roaring_bitmap_to_uint32_array(r->bitmaps[i], tmp);
        uint64_t high_bits = (uint64_t)r->high32s[i] << 32;
        for (uint64_t j = 0; j < card; j++) {
            out[offset + j] = high_bits | tmp[j];
        }
        roaring_free(tmp);
        offset += (size_t)card;
    }
}

// ============================================================
// Iterator API
// ============================================================

roaring64s_iterator_t *roaring64s_iterator_create(
    const roaring64s_bitmap_t *r) {
    roaring64s_iterator_t *it = (roaring64s_iterator_t *)roaring_malloc(
        sizeof(roaring64s_iterator_t));
    if (!it) return NULL;
    roaring64s_iterator_reinit(r, it);
    return it;
}

roaring64s_iterator_t *roaring64s_iterator_create_last(
    const roaring64s_bitmap_t *r) {
    roaring64s_iterator_t *it = (roaring64s_iterator_t *)roaring_malloc(
        sizeof(roaring64s_iterator_t));
    if (!it) return NULL;
    roaring64s_iterator_reinit_last(r, it);
    return it;
}

void roaring64s_iterator_reinit(const roaring64s_bitmap_t *r,
                                roaring64s_iterator_t *it) {
    it->r = r;
    it->saturated_forward = true;
    if (r->size == 0) {
        it->has_value = false;
        it->bucket_idx = 0;
        return;
    }
    it->bucket_idx = 0;
    roaring_iterator_init(r->bitmaps[0], &it->inner_it);
    if (it->inner_it.has_value) {
        it->has_value = true;
        it->value = r64s_join(r->high32s[0], it->inner_it.current_value);
    } else {
        it->has_value = false;
    }
}

void roaring64s_iterator_reinit_last(const roaring64s_bitmap_t *r,
                                     roaring64s_iterator_t *it) {
    it->r = r;
    it->saturated_forward = false;
    if (r->size == 0) {
        it->has_value = false;
        it->bucket_idx = -1;
        return;
    }
    int32_t last = r->size - 1;
    it->bucket_idx = last;
    roaring_iterator_init_last(r->bitmaps[last], &it->inner_it);
    if (it->inner_it.has_value) {
        it->has_value = true;
        it->value =
            r64s_join(r->high32s[last], it->inner_it.current_value);
    } else {
        it->has_value = false;
    }
}

roaring64s_iterator_t *roaring64s_iterator_copy(
    const roaring64s_iterator_t *it) {
    roaring64s_iterator_t *copy = (roaring64s_iterator_t *)roaring_malloc(
        sizeof(roaring64s_iterator_t));
    if (!copy) return NULL;
    memcpy(copy, it, sizeof(roaring64s_iterator_t));
    return copy;
}

void roaring64s_iterator_free(roaring64s_iterator_t *it) { roaring_free(it); }

bool roaring64s_iterator_has_value(const roaring64s_iterator_t *it) {
    return it->has_value;
}

uint64_t roaring64s_iterator_value(const roaring64s_iterator_t *it) {
    return it->value;
}

bool roaring64s_iterator_advance(roaring64s_iterator_t *it) {
    if (!it->has_value) return false;
    if (roaring_uint32_iterator_advance(&it->inner_it)) {
        it->value = r64s_join(it->r->high32s[it->bucket_idx],
                              it->inner_it.current_value);
        return true;
    }
    it->bucket_idx++;
    while (it->bucket_idx < it->r->size) {
        roaring_iterator_init(it->r->bitmaps[it->bucket_idx],
                              &it->inner_it);
        if (it->inner_it.has_value) {
            it->value = r64s_join(it->r->high32s[it->bucket_idx],
                                  it->inner_it.current_value);
            return true;
        }
        it->bucket_idx++;
    }
    it->has_value = false;
    it->saturated_forward = true;
    return false;
}

bool roaring64s_iterator_previous(roaring64s_iterator_t *it) {
    if (!it->has_value) return false;
    if (roaring_uint32_iterator_previous(&it->inner_it)) {
        it->value = r64s_join(it->r->high32s[it->bucket_idx],
                              it->inner_it.current_value);
        return true;
    }
    it->bucket_idx--;
    while (it->bucket_idx >= 0) {
        roaring_iterator_init_last(it->r->bitmaps[it->bucket_idx],
                                   &it->inner_it);
        if (it->inner_it.has_value) {
            it->value = r64s_join(it->r->high32s[it->bucket_idx],
                                  it->inner_it.current_value);
            return true;
        }
        it->bucket_idx--;
    }
    it->has_value = false;
    it->saturated_forward = false;
    return false;
}

bool roaring64s_iterator_move_equalorlarger(roaring64s_iterator_t *it,
                                            uint64_t val) {
    uint32_t hi = r64s_hi32(val), lo = r64s_lo32(val);
    int32_t idx = r64s_bsearch(it->r->high32s, it->r->size, hi);
    if (idx < 0) idx = -(idx + 1);
    // If exact match, try positioning within that bucket
    if (idx < it->r->size && it->r->high32s[idx] == hi) {
        it->bucket_idx = idx;
        roaring_iterator_init(it->r->bitmaps[idx], &it->inner_it);
        if (roaring_uint32_iterator_move_equalorlarger(&it->inner_it, lo)) {
            it->has_value = true;
            it->value = r64s_join(hi, it->inner_it.current_value);
            return true;
        }
        idx++;
    }
    // Try subsequent buckets
    while (idx < it->r->size) {
        it->bucket_idx = idx;
        roaring_iterator_init(it->r->bitmaps[idx], &it->inner_it);
        if (it->inner_it.has_value) {
            it->has_value = true;
            it->value = r64s_join(it->r->high32s[idx],
                                  it->inner_it.current_value);
            return true;
        }
        idx++;
    }
    it->has_value = false;
    it->saturated_forward = true;
    return false;
}

uint64_t roaring64s_iterator_read(roaring64s_iterator_t *it, uint64_t *buf,
                                  uint64_t count) {
    uint64_t total_read = 0;
    while (it->has_value && total_read < count) {
        uint32_t want = (count - total_read) < UINT32_MAX
                            ? (uint32_t)(count - total_read)
                            : UINT32_MAX;
        uint32_t *tmp =
            (uint32_t *)roaring_malloc((size_t)want * sizeof(uint32_t));
        if (!tmp) return total_read;
        uint32_t n = roaring_uint32_iterator_read(&it->inner_it, tmp, want);
        uint64_t high_bits =
            (uint64_t)it->r->high32s[it->bucket_idx] << 32;
        for (uint32_t i = 0; i < n; i++) {
            buf[total_read + i] = high_bits | tmp[i];
        }
        roaring_free(tmp);
        total_read += n;
        if (!it->inner_it.has_value) {
            it->bucket_idx++;
            if (it->bucket_idx < it->r->size) {
                roaring_iterator_init(it->r->bitmaps[it->bucket_idx],
                                      &it->inner_it);
                if (it->inner_it.has_value) {
                    it->value =
                        r64s_join(it->r->high32s[it->bucket_idx],
                                  it->inner_it.current_value);
                } else {
                    it->has_value = false;
                    it->saturated_forward = true;
                }
            } else {
                it->has_value = false;
                it->saturated_forward = true;
            }
        } else {
            it->value = r64s_join(it->r->high32s[it->bucket_idx],
                                  it->inner_it.current_value);
        }
    }
    return total_read;
}

#ifdef __cplusplus
}  // extern "C"
}  // namespace api
}  // namespace roaring
#endif
