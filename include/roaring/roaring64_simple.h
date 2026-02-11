#ifndef ROARING64_SIMPLE_H
#define ROARING64_SIMPLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <roaring/memory.h>
#include <roaring/portability.h>
#include <roaring/roaring.h>
#include <roaring/roaring_types.h>

#ifdef __cplusplus
extern "C" {
namespace roaring {
namespace api {
#endif

/**
 * A simple 64-bit Roaring Bitmap implementation using sorted array indexing.
 *
 * Architecture: high 32 bits as sorted array key + low 32 bits in standard
 * 32-bit Roaring Bitmap. This is structurally identical to the portable
 * serialization format, making serialization/deserialization extremely fast.
 *
 * Compared to roaring64_bitmap_t (ART-based):
 * - Much faster portable serialization/deserialization (no ART rebuild)
 * - Simpler implementation, less memory overhead
 * - Similar performance for most operations
 * - Slightly slower lookup when there are many high32 buckets (O(log N) vs O(6))
 */
typedef struct roaring64s_bitmap_s roaring64s_bitmap_t;

/**
 * Iterator for roaring64s_bitmap_t.
 */
typedef struct roaring64s_iterator_s roaring64s_iterator_t;

/**
 * Bulk context for faster consecutive operations with similar keys.
 */
typedef struct roaring64s_bulk_context_s {
    uint32_t high32;
    int32_t bucket_idx;  // cached bucket index, -1 if invalid
} roaring64s_bulk_context_t;

// ==================== Create/Destroy ====================

/**
 * Creates a new empty bitmap.
 */
roaring64s_bitmap_t *roaring64s_bitmap_create(void);

/**
 * Creates a new bitmap with preallocated capacity for the given number
 * of high32 buckets.
 */
roaring64s_bitmap_t *roaring64s_bitmap_create_with_capacity(uint32_t cap);

/**
 * Frees the bitmap.
 */
void roaring64s_bitmap_free(roaring64s_bitmap_t *r);

/**
 * Returns a deep copy of the bitmap.
 */
roaring64s_bitmap_t *roaring64s_bitmap_copy(const roaring64s_bitmap_t *r);

/**
 * Creates a bitmap from N 64-bit integers.
 */
roaring64s_bitmap_t *roaring64s_bitmap_of_ptr(size_t n_args,
                                              const uint64_t *vals);

/**
 * Creates a bitmap containing all values in [min, max) with step.
 */
roaring64s_bitmap_t *roaring64s_bitmap_from_range(uint64_t min, uint64_t max,
                                                  uint64_t step);

// ==================== Add Operations ====================

/**
 * Adds a value to the bitmap.
 */
void roaring64s_bitmap_add(roaring64s_bitmap_t *r, uint64_t val);

/**
 * Adds a value, returns true if newly added.
 */
bool roaring64s_bitmap_add_checked(roaring64s_bitmap_t *r, uint64_t val);

/**
 * Adds a value using bulk context for faster consecutive inserts.
 */
void roaring64s_bitmap_add_bulk(roaring64s_bitmap_t *r,
                                roaring64s_bulk_context_t *context,
                                uint64_t val);

/**
 * Adds N values.
 */
void roaring64s_bitmap_add_many(roaring64s_bitmap_t *r, size_t n_args,
                                const uint64_t *vals);

/**
 * Adds all values in [min, max).
 */
void roaring64s_bitmap_add_range(roaring64s_bitmap_t *r, uint64_t min,
                                 uint64_t max);

/**
 * Adds all values in [min, max].
 */
void roaring64s_bitmap_add_range_closed(roaring64s_bitmap_t *r, uint64_t min,
                                        uint64_t max);

// ==================== Remove Operations ====================

/**
 * Removes a value.
 */
void roaring64s_bitmap_remove(roaring64s_bitmap_t *r, uint64_t val);

/**
 * Removes a value, returns true if it was present.
 */
bool roaring64s_bitmap_remove_checked(roaring64s_bitmap_t *r, uint64_t val);

/**
 * Removes N values.
 */
void roaring64s_bitmap_remove_many(roaring64s_bitmap_t *r, size_t n_args,
                                   const uint64_t *vals);

/**
 * Removes all values in [min, max).
 */
void roaring64s_bitmap_remove_range(roaring64s_bitmap_t *r, uint64_t min,
                                    uint64_t max);

/**
 * Removes all values in [min, max].
 */
void roaring64s_bitmap_remove_range_closed(roaring64s_bitmap_t *r, uint64_t min,
                                           uint64_t max);

/**
 * Empties the bitmap.
 */
void roaring64s_bitmap_clear(roaring64s_bitmap_t *r);

// ==================== Query Operations ====================

/**
 * Returns true if the value is present.
 */
bool roaring64s_bitmap_contains(const roaring64s_bitmap_t *r, uint64_t val);

/**
 * Returns true if all values in [min, max) are present.
 */
bool roaring64s_bitmap_contains_range(const roaring64s_bitmap_t *r,
                                      uint64_t min, uint64_t max);

/**
 * Contains with bulk context for faster consecutive lookups.
 */
bool roaring64s_bitmap_contains_bulk(const roaring64s_bitmap_t *r,
                                     roaring64s_bulk_context_t *context,
                                     uint64_t val);

/**
 * Selects the element at the given rank (0-indexed).
 */
bool roaring64s_bitmap_select(const roaring64s_bitmap_t *r, uint64_t rank,
                              uint64_t *element);

/**
 * Returns the number of values <= val.
 */
uint64_t roaring64s_bitmap_rank(const roaring64s_bitmap_t *r, uint64_t val);

/**
 * Returns the 0-based index of val, or sets out_index and returns false.
 */
bool roaring64s_bitmap_get_index(const roaring64s_bitmap_t *r, uint64_t val,
                                 uint64_t *out_index);

/**
 * Returns the number of values in the bitmap.
 */
uint64_t roaring64s_bitmap_get_cardinality(const roaring64s_bitmap_t *r);

/**
 * Returns the number of values in [min, max).
 */
uint64_t roaring64s_bitmap_range_cardinality(const roaring64s_bitmap_t *r,
                                             uint64_t min, uint64_t max);

/**
 * Returns true if the bitmap is empty.
 */
bool roaring64s_bitmap_is_empty(const roaring64s_bitmap_t *r);

/**
 * Returns the smallest value, or UINT64_MAX if empty.
 */
uint64_t roaring64s_bitmap_minimum(const roaring64s_bitmap_t *r);

/**
 * Returns the largest value, or 0 if empty.
 */
uint64_t roaring64s_bitmap_maximum(const roaring64s_bitmap_t *r);

// ==================== Optimization ====================

/**
 * Optimizes using run-length encoding where beneficial.
 */
bool roaring64s_bitmap_run_optimize(roaring64s_bitmap_t *r);

/**
 * Shrinks to fit, returns bytes freed.
 */
size_t roaring64s_bitmap_shrink_to_fit(roaring64s_bitmap_t *r);

// ==================== Statistics ====================

/**
 * Collect statistics about the bitmap.
 */
void roaring64s_bitmap_statistics(const roaring64s_bitmap_t *r,
                                  roaring64_statistics_t *stat);

// ==================== Comparison ====================

/**
 * Returns true if the two bitmaps are equal.
 */
bool roaring64s_bitmap_equals(const roaring64s_bitmap_t *r1,
                              const roaring64s_bitmap_t *r2);

/**
 * Returns true if r1 is a subset of r2.
 */
bool roaring64s_bitmap_is_subset(const roaring64s_bitmap_t *r1,
                                 const roaring64s_bitmap_t *r2);

/**
 * Returns true if r1 is a strict subset of r2.
 */
bool roaring64s_bitmap_is_strict_subset(const roaring64s_bitmap_t *r1,
                                        const roaring64s_bitmap_t *r2);

// ==================== Set Operations ====================

roaring64s_bitmap_t *roaring64s_bitmap_and(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2);

uint64_t roaring64s_bitmap_and_cardinality(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2);

void roaring64s_bitmap_and_inplace(roaring64s_bitmap_t *r1,
                                   const roaring64s_bitmap_t *r2);

bool roaring64s_bitmap_intersect(const roaring64s_bitmap_t *r1,
                                 const roaring64s_bitmap_t *r2);

double roaring64s_bitmap_jaccard_index(const roaring64s_bitmap_t *r1,
                                       const roaring64s_bitmap_t *r2);

roaring64s_bitmap_t *roaring64s_bitmap_or(const roaring64s_bitmap_t *r1,
                                          const roaring64s_bitmap_t *r2);

uint64_t roaring64s_bitmap_or_cardinality(const roaring64s_bitmap_t *r1,
                                          const roaring64s_bitmap_t *r2);

void roaring64s_bitmap_or_inplace(roaring64s_bitmap_t *r1,
                                  const roaring64s_bitmap_t *r2);

roaring64s_bitmap_t *roaring64s_bitmap_xor(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2);

uint64_t roaring64s_bitmap_xor_cardinality(const roaring64s_bitmap_t *r1,
                                           const roaring64s_bitmap_t *r2);

void roaring64s_bitmap_xor_inplace(roaring64s_bitmap_t *r1,
                                   const roaring64s_bitmap_t *r2);

roaring64s_bitmap_t *roaring64s_bitmap_andnot(const roaring64s_bitmap_t *r1,
                                              const roaring64s_bitmap_t *r2);

uint64_t roaring64s_bitmap_andnot_cardinality(const roaring64s_bitmap_t *r1,
                                              const roaring64s_bitmap_t *r2);

void roaring64s_bitmap_andnot_inplace(roaring64s_bitmap_t *r1,
                                      const roaring64s_bitmap_t *r2);

// ==================== Serialization ====================

/**
 * Returns the number of bytes needed for portable serialization.
 * This is compatible with the 64-bit RoaringFormatSpec.
 */
size_t roaring64s_bitmap_portable_size_in_bytes(const roaring64s_bitmap_t *r);

/**
 * Portable serialization. Extremely fast because the internal structure
 * is naturally isomorphic to the portable format.
 *
 * Format: [uint64: bucket_count] [for each bucket: uint32 high32 + 32-bit
 * roaring portable data]
 */
size_t roaring64s_bitmap_portable_serialize(const roaring64s_bitmap_t *r,
                                            char *buf);

/**
 * Portable deserialization. Extremely fast because buckets map directly
 * to internal structure without intermediate conversions.
 */
roaring64s_bitmap_t *roaring64s_bitmap_portable_deserialize_safe(
    const char *buf, size_t maxbytes);

/**
 * Check how many bytes would be read.
 */
size_t roaring64s_bitmap_portable_deserialize_size(const char *buf,
                                                   size_t maxbytes);

// ==================== Iteration ====================

/**
 * Iterate over all values. Returns true if iteration completed.
 */
bool roaring64s_bitmap_iterate(const roaring64s_bitmap_t *r,
                               roaring_iterator64 iterator, void *ptr);

/**
 * Convert to sorted uint64 array.
 */
void roaring64s_bitmap_to_uint64_array(const roaring64s_bitmap_t *r,
                                       uint64_t *out);

// ==================== Iterator API ====================

roaring64s_iterator_t *roaring64s_iterator_create(
    const roaring64s_bitmap_t *r);

roaring64s_iterator_t *roaring64s_iterator_create_last(
    const roaring64s_bitmap_t *r);

void roaring64s_iterator_reinit(const roaring64s_bitmap_t *r,
                                roaring64s_iterator_t *it);

void roaring64s_iterator_reinit_last(const roaring64s_bitmap_t *r,
                                     roaring64s_iterator_t *it);

roaring64s_iterator_t *roaring64s_iterator_copy(
    const roaring64s_iterator_t *it);

void roaring64s_iterator_free(roaring64s_iterator_t *it);

bool roaring64s_iterator_has_value(const roaring64s_iterator_t *it);

uint64_t roaring64s_iterator_value(const roaring64s_iterator_t *it);

bool roaring64s_iterator_advance(roaring64s_iterator_t *it);

bool roaring64s_iterator_previous(roaring64s_iterator_t *it);

bool roaring64s_iterator_move_equalorlarger(roaring64s_iterator_t *it,
                                            uint64_t val);

uint64_t roaring64s_iterator_read(roaring64s_iterator_t *it, uint64_t *buf,
                                  uint64_t count);

#ifdef __cplusplus
}  // extern "C"
}  // namespace api
}  // namespace roaring
#endif

#endif /* ROARING64_SIMPLE_H */
