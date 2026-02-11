#include <algorithm>
#include <cstring>
#include <numeric>
#include <vector>

#include <roaring/roaring64.h>
#include <roaring/roaring64_simple.h>

#include "test.h"

using namespace roaring::api;

namespace {

// ============================================================
// Helpers
// ============================================================

static std::vector<uint64_t> to_vec(const roaring64s_bitmap_t* r) {
    uint64_t card = roaring64s_bitmap_get_cardinality(r);
    std::vector<uint64_t> v(card);
    roaring64s_bitmap_to_uint64_array(r, v.data());
    return v;
}

// ============================================================
// Create / Destroy / Copy
// ============================================================

DEFINE_TEST(test_create_empty) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    assert_true(roaring64s_bitmap_is_empty(r));
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 0);
    assert_int_equal(roaring64s_bitmap_minimum(r), UINT64_MAX);
    assert_int_equal(roaring64s_bitmap_maximum(r), 0);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_create_with_capacity) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create_with_capacity(16);
    assert_true(roaring64s_bitmap_is_empty(r));
    roaring64s_bitmap_add(r, 42);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 1);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_copy) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 100);
    roaring64s_bitmap_add(r, (uint64_t)1 << 40 | 200);
    roaring64s_bitmap_add(r, (uint64_t)5 << 32 | 300);

    roaring64s_bitmap_t* copy = roaring64s_bitmap_copy(r);
    assert_true(roaring64s_bitmap_equals(r, copy));

    roaring64s_bitmap_add(copy, 999);
    assert_false(roaring64s_bitmap_equals(r, copy));

    roaring64s_bitmap_free(r);
    roaring64s_bitmap_free(copy);
}

DEFINE_TEST(test_of_ptr) {
    DESCRIBE_TEST;
    uint64_t vals[] = {10, 20, (uint64_t)3 << 32 | 30, (uint64_t)3 << 32 | 40};
    roaring64s_bitmap_t* r = roaring64s_bitmap_of_ptr(4, vals);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 4);
    assert_true(roaring64s_bitmap_contains(r, 10));
    assert_true(roaring64s_bitmap_contains(r, 20));
    assert_true(roaring64s_bitmap_contains(r, (uint64_t)3 << 32 | 30));
    assert_true(roaring64s_bitmap_contains(r, (uint64_t)3 << 32 | 40));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_from_range) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_from_range(10, 20, 1);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 10);
    for (uint64_t i = 10; i < 20; i++) {
        assert_true(roaring64s_bitmap_contains(r, i));
    }
    roaring64s_bitmap_free(r);

    // With step
    r = roaring64s_bitmap_from_range(0, 100, 10);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 10);
    assert_true(roaring64s_bitmap_contains(r, 0));
    assert_true(roaring64s_bitmap_contains(r, 90));
    assert_false(roaring64s_bitmap_contains(r, 100));
    roaring64s_bitmap_free(r);
}

// ============================================================
// Add Operations
// ============================================================

DEFINE_TEST(test_add) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 0);
    roaring64s_bitmap_add(r, UINT32_MAX);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32);
    roaring64s_bitmap_add(r, UINT64_MAX);

    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 4);
    assert_true(roaring64s_bitmap_contains(r, 0));
    assert_true(roaring64s_bitmap_contains(r, UINT32_MAX));
    assert_true(roaring64s_bitmap_contains(r, (uint64_t)1 << 32));
    assert_true(roaring64s_bitmap_contains(r, UINT64_MAX));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_add_checked) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    assert_true(roaring64s_bitmap_add_checked(r, 100));
    assert_false(roaring64s_bitmap_add_checked(r, 100));
    assert_true(roaring64s_bitmap_add_checked(r, 200));
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 2);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_add_bulk) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bulk_context_t ctx = {0, -1};
    // Add sorted values for bulk optimization
    for (uint64_t i = 0; i < 1000; i++) {
        roaring64s_bitmap_add_bulk(r, &ctx, (uint64_t)5 << 32 | i);
    }
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 1000);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_add_many) {
    DESCRIBE_TEST;
    uint64_t vals[] = {1, 2, 3, (uint64_t)1 << 32 | 4, (uint64_t)1 << 32 | 5};
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_many(r, 5, vals);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 5);
    for (int i = 0; i < 5; i++) {
        assert_true(roaring64s_bitmap_contains(r, vals[i]));
    }
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_add_range) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    // Range within single bucket
    roaring64s_bitmap_add_range(r, 100, 200);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 100);

    // Range spanning multiple buckets
    uint64_t base = (uint64_t)1 << 32;
    roaring64s_bitmap_add_range(r, base - 5, base + 5);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 110);
    assert_true(roaring64s_bitmap_contains(r, base - 5));
    assert_true(roaring64s_bitmap_contains(r, base - 1));
    assert_true(roaring64s_bitmap_contains(r, base));
    assert_true(roaring64s_bitmap_contains(r, base + 4));
    assert_false(roaring64s_bitmap_contains(r, base + 5));

    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_add_range_closed) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range_closed(r, 10, 19);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 10);
    assert_true(roaring64s_bitmap_contains(r, 10));
    assert_true(roaring64s_bitmap_contains(r, 19));
    roaring64s_bitmap_free(r);
}

// ============================================================
// Remove Operations
// ============================================================

DEFINE_TEST(test_remove) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 100);
    roaring64s_bitmap_add(r, 200);
    roaring64s_bitmap_remove(r, 100);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 1);
    assert_false(roaring64s_bitmap_contains(r, 100));
    assert_true(roaring64s_bitmap_contains(r, 200));

    // Remove only element in a bucket should remove the bucket
    roaring64s_bitmap_remove(r, 200);
    assert_true(roaring64s_bitmap_is_empty(r));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_remove_checked) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 100);
    assert_true(roaring64s_bitmap_remove_checked(r, 100));
    assert_false(roaring64s_bitmap_remove_checked(r, 100));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_remove_many) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    for (uint64_t i = 0; i < 10; i++) roaring64s_bitmap_add(r, i);
    uint64_t to_remove[] = {2, 4, 6, 8};
    roaring64s_bitmap_remove_many(r, 4, to_remove);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 6);
    assert_false(roaring64s_bitmap_contains(r, 2));
    assert_true(roaring64s_bitmap_contains(r, 3));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_remove_range) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r, 0, 100);
    roaring64s_bitmap_remove_range(r, 20, 80);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 40);
    assert_true(roaring64s_bitmap_contains(r, 19));
    assert_false(roaring64s_bitmap_contains(r, 20));
    assert_false(roaring64s_bitmap_contains(r, 79));
    assert_true(roaring64s_bitmap_contains(r, 80));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_clear) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r, 0, 1000);
    roaring64s_bitmap_add(r, (uint64_t)5 << 32 | 42);
    assert_false(roaring64s_bitmap_is_empty(r));
    roaring64s_bitmap_clear(r);
    assert_true(roaring64s_bitmap_is_empty(r));
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 0);
    roaring64s_bitmap_free(r);
}

// ============================================================
// Query Operations
// ============================================================

DEFINE_TEST(test_contains) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 42);
    roaring64s_bitmap_add(r, (uint64_t)7 << 32 | 99);
    assert_true(roaring64s_bitmap_contains(r, 42));
    assert_true(roaring64s_bitmap_contains(r, (uint64_t)7 << 32 | 99));
    assert_false(roaring64s_bitmap_contains(r, 43));
    assert_false(roaring64s_bitmap_contains(r, (uint64_t)8 << 32));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_contains_range) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r, 100, 200);
    assert_true(roaring64s_bitmap_contains_range(r, 100, 200));
    assert_true(roaring64s_bitmap_contains_range(r, 150, 160));
    assert_false(roaring64s_bitmap_contains_range(r, 99, 200));
    assert_false(roaring64s_bitmap_contains_range(r, 100, 201));
    // Empty range always contained
    assert_true(roaring64s_bitmap_contains_range(r, 500, 500));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_contains_bulk) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    for (uint64_t i = 0; i < 100; i++) {
        roaring64s_bitmap_add(r, (uint64_t)3 << 32 | i);
    }
    roaring64s_bulk_context_t ctx = {0, -1};
    for (uint64_t i = 0; i < 100; i++) {
        assert_true(
            roaring64s_bitmap_contains_bulk(r, &ctx, (uint64_t)3 << 32 | i));
    }
    assert_false(
        roaring64s_bitmap_contains_bulk(r, &ctx, (uint64_t)3 << 32 | 100));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_select) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    uint64_t element;
    assert_true(roaring64s_bitmap_select(r, 0, &element));
    assert_int_equal(element, 10);
    assert_true(roaring64s_bitmap_select(r, 1, &element));
    assert_int_equal(element, 20);
    assert_true(roaring64s_bitmap_select(r, 2, &element));
    assert_int_equal(element, (uint64_t)1 << 32 | 30);
    assert_false(roaring64s_bitmap_select(r, 3, &element));

    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_rank) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    assert_int_equal(roaring64s_bitmap_rank(r, 5), 0);
    assert_int_equal(roaring64s_bitmap_rank(r, 10), 1);
    assert_int_equal(roaring64s_bitmap_rank(r, 15), 1);
    assert_int_equal(roaring64s_bitmap_rank(r, 20), 2);
    assert_int_equal(roaring64s_bitmap_rank(r, (uint64_t)1 << 32 | 30), 3);

    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_get_index) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    uint64_t idx;
    assert_true(roaring64s_bitmap_get_index(r, 10, &idx));
    assert_int_equal(idx, 0);
    assert_true(roaring64s_bitmap_get_index(r, 20, &idx));
    assert_int_equal(idx, 1);
    assert_true(roaring64s_bitmap_get_index(r, (uint64_t)1 << 32 | 30, &idx));
    assert_int_equal(idx, 2);
    assert_false(roaring64s_bitmap_get_index(r, 15, &idx));

    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_cardinality) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 0);
    roaring64s_bitmap_add_range(r, 0, 1000);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 1000);
    roaring64s_bitmap_add(r, (uint64_t)5 << 32 | 42);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 1001);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_range_cardinality) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r, 0, 100);
    assert_int_equal(roaring64s_bitmap_range_cardinality(r, 0, 100), 100);
    assert_int_equal(roaring64s_bitmap_range_cardinality(r, 50, 60), 10);
    assert_int_equal(roaring64s_bitmap_range_cardinality(r, 0, 50), 50);
    assert_int_equal(roaring64s_bitmap_range_cardinality(r, 90, 200), 10);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_minimum_maximum) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 42);
    roaring64s_bitmap_add(r, (uint64_t)10 << 32 | 999);
    assert_int_equal(roaring64s_bitmap_minimum(r), 42);
    assert_int_equal(roaring64s_bitmap_maximum(r), (uint64_t)10 << 32 | 999);
    roaring64s_bitmap_free(r);
}

// ============================================================
// Comparison
// ============================================================

DEFINE_TEST(test_equals) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    assert_true(roaring64s_bitmap_equals(r1, r2));

    roaring64s_bitmap_add(r1, 42);
    assert_false(roaring64s_bitmap_equals(r1, r2));

    roaring64s_bitmap_add(r2, 42);
    assert_true(roaring64s_bitmap_equals(r1, r2));

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_is_subset) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 10, 20);
    roaring64s_bitmap_add_range(r2, 0, 100);

    assert_true(roaring64s_bitmap_is_subset(r1, r2));
    assert_false(roaring64s_bitmap_is_subset(r2, r1));
    assert_true(roaring64s_bitmap_is_strict_subset(r1, r2));
    assert_false(roaring64s_bitmap_is_strict_subset(r1, r1));

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

// ============================================================
// Set Operations
// ============================================================

DEFINE_TEST(test_and) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add_range(r2, 50, 150);

    roaring64s_bitmap_t* result = roaring64s_bitmap_and(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(result), 50);
    assert_true(roaring64s_bitmap_contains(result, 50));
    assert_true(roaring64s_bitmap_contains(result, 99));
    assert_false(roaring64s_bitmap_contains(result, 49));
    assert_false(roaring64s_bitmap_contains(result, 100));

    assert_int_equal(roaring64s_bitmap_and_cardinality(r1, r2), 50);

    roaring64s_bitmap_free(result);
    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_and_inplace) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add(r1, (uint64_t)5 << 32 | 42);
    roaring64s_bitmap_add_range(r2, 50, 150);

    roaring64s_bitmap_and_inplace(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r1), 50);
    // Bucket 5 should have been removed
    assert_false(roaring64s_bitmap_contains(r1, (uint64_t)5 << 32 | 42));

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_intersect) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 10);
    roaring64s_bitmap_add_range(r2, 20, 30);
    assert_false(roaring64s_bitmap_intersect(r1, r2));
    roaring64s_bitmap_add(r2, 5);
    assert_true(roaring64s_bitmap_intersect(r1, r2));
    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_or) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 50);
    roaring64s_bitmap_add_range(r2, 30, 100);

    roaring64s_bitmap_t* result = roaring64s_bitmap_or(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(result), 100);
    assert_int_equal(roaring64s_bitmap_or_cardinality(r1, r2), 100);

    roaring64s_bitmap_free(result);
    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_or_inplace) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 50);
    roaring64s_bitmap_add(r2, (uint64_t)3 << 32 | 42);
    roaring64s_bitmap_add_range(r2, 30, 100);

    roaring64s_bitmap_or_inplace(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r1), 101);
    assert_true(roaring64s_bitmap_contains(r1, (uint64_t)3 << 32 | 42));

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_xor) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add_range(r2, 50, 150);

    roaring64s_bitmap_t* result = roaring64s_bitmap_xor(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(result), 100);
    assert_int_equal(roaring64s_bitmap_xor_cardinality(r1, r2), 100);
    assert_true(roaring64s_bitmap_contains(result, 0));
    assert_true(roaring64s_bitmap_contains(result, 49));
    assert_false(roaring64s_bitmap_contains(result, 50));
    assert_false(roaring64s_bitmap_contains(result, 99));
    assert_true(roaring64s_bitmap_contains(result, 100));
    assert_true(roaring64s_bitmap_contains(result, 149));

    roaring64s_bitmap_free(result);
    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_xor_inplace) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add_range(r2, 0, 100);

    roaring64s_bitmap_xor_inplace(r1, r2);
    assert_true(roaring64s_bitmap_is_empty(r1));

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_andnot) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add_range(r2, 50, 150);

    roaring64s_bitmap_t* result = roaring64s_bitmap_andnot(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(result), 50);
    assert_int_equal(roaring64s_bitmap_andnot_cardinality(r1, r2), 50);
    assert_true(roaring64s_bitmap_contains(result, 0));
    assert_true(roaring64s_bitmap_contains(result, 49));
    assert_false(roaring64s_bitmap_contains(result, 50));

    roaring64s_bitmap_free(result);
    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_andnot_inplace) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add(r1, (uint64_t)5 << 32 | 42);
    roaring64s_bitmap_add_range(r2, 0, 100);

    roaring64s_bitmap_andnot_inplace(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r1), 1);
    assert_true(roaring64s_bitmap_contains(r1, (uint64_t)5 << 32 | 42));

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

DEFINE_TEST(test_jaccard) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add_range(r2, 0, 100);
    assert_true(roaring64s_bitmap_jaccard_index(r1, r2) == 1.0);

    roaring64s_bitmap_clear(r2);
    roaring64s_bitmap_add_range(r2, 100, 200);
    assert_true(roaring64s_bitmap_jaccard_index(r1, r2) == 0.0);

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

// ============================================================
// Set Operations with multi-bucket
// ============================================================

DEFINE_TEST(test_set_ops_multi_bucket) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r1 = roaring64s_bitmap_create();
    roaring64s_bitmap_t* r2 = roaring64s_bitmap_create();

    // r1: bucket 0 (vals 0-99), bucket 2 (vals 0-49)
    roaring64s_bitmap_add_range(r1, 0, 100);
    roaring64s_bitmap_add_range(r1, ((uint64_t)2 << 32), ((uint64_t)2 << 32) + 50);

    // r2: bucket 1 (vals 0-49), bucket 2 (vals 25-74)
    roaring64s_bitmap_add_range(r2, ((uint64_t)1 << 32), ((uint64_t)1 << 32) + 50);
    roaring64s_bitmap_add_range(r2, ((uint64_t)2 << 32) + 25,
                                ((uint64_t)2 << 32) + 75);

    // OR: bucket 0(100) + bucket 1(50) + bucket 2(75) = 225
    roaring64s_bitmap_t* or_r = roaring64s_bitmap_or(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(or_r), 225);
    roaring64s_bitmap_free(or_r);

    // AND: only bucket 2 overlap: 25 values [25..49]
    roaring64s_bitmap_t* and_r = roaring64s_bitmap_and(r1, r2);
    assert_int_equal(roaring64s_bitmap_get_cardinality(and_r), 25);
    roaring64s_bitmap_free(and_r);

    roaring64s_bitmap_free(r1);
    roaring64s_bitmap_free(r2);
}

// ============================================================
// Serialization
// ============================================================

DEFINE_TEST(test_portable_serialize) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 42);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 100);
    roaring64s_bitmap_add(r, (uint64_t)5 << 32 | 200);
    roaring64s_bitmap_add_range(r, ((uint64_t)10 << 32), ((uint64_t)10 << 32) + 1000);

    size_t size = roaring64s_bitmap_portable_size_in_bytes(r);
    assert_true(size > 0);

    char* buf = (char*)malloc(size);
    size_t written = roaring64s_bitmap_portable_serialize(r, buf);
    assert_int_equal(written, size);

    // Deserialize size check
    size_t ds = roaring64s_bitmap_portable_deserialize_size(buf, size);
    assert_int_equal(ds, size);

    // Deserialize and verify
    roaring64s_bitmap_t* r2 =
        roaring64s_bitmap_portable_deserialize_safe(buf, size);
    assert_non_null(r2);
    assert_true(roaring64s_bitmap_equals(r, r2));

    roaring64s_bitmap_free(r2);
    free(buf);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_portable_cross_compat_with_roaring64) {
    DESCRIBE_TEST;
    // Build the same data set with both roaring64 (ART) and roaring64s
    roaring64_bitmap_t* art = roaring64_bitmap_create();
    roaring64s_bitmap_t* simple = roaring64s_bitmap_create();

    uint64_t vals[] = {0, 1, 100, 1000, UINT32_MAX,
                       (uint64_t)1 << 32,
                       (uint64_t)1 << 32 | 42,
                       (uint64_t)5 << 32 | 9999,
                       (uint64_t)100 << 32 | 12345};
    for (auto v : vals) {
        roaring64_bitmap_add(art, v);
        roaring64s_bitmap_add(simple, v);
    }

    // Serialize from roaring64 (ART), deserialize into roaring64s
    {
        size_t size = roaring64_bitmap_portable_size_in_bytes(art);
        char* buf = (char*)malloc(size);
        roaring64_bitmap_portable_serialize(art, buf);

        roaring64s_bitmap_t* s =
            roaring64s_bitmap_portable_deserialize_safe(buf, size);
        assert_non_null(s);
        assert_true(roaring64s_bitmap_equals(s, simple));
        roaring64s_bitmap_free(s);
        free(buf);
    }

    // Serialize from roaring64s, deserialize into roaring64 (ART)
    {
        size_t size = roaring64s_bitmap_portable_size_in_bytes(simple);
        char* buf = (char*)malloc(size);
        roaring64s_bitmap_portable_serialize(simple, buf);

        roaring64_bitmap_t* a =
            roaring64_bitmap_portable_deserialize_safe(buf, size);
        assert_non_null(a);
        assert_int_equal(roaring64_bitmap_get_cardinality(a),
                         roaring64s_bitmap_get_cardinality(simple));
        for (auto v : vals) {
            assert_true(roaring64_bitmap_contains(a, v));
        }
        roaring64_bitmap_free(a);
        free(buf);
    }

    roaring64_bitmap_free(art);
    roaring64s_bitmap_free(simple);
}

// ============================================================
// Iteration
// ============================================================

DEFINE_TEST(test_iterate) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    std::vector<uint64_t> collected;
    roaring64s_bitmap_iterate(
        r,
        [](uint64_t val, void* param) -> bool {
            ((std::vector<uint64_t>*)param)->push_back(val);
            return true;
        },
        &collected);

    std::vector<uint64_t> expected = {10, 20, (uint64_t)1 << 32 | 30};
    assert_int_equal(collected.size(), expected.size());
    for (size_t i = 0; i < expected.size(); i++) {
        assert_int_equal(collected[i], expected[i]);
    }
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_to_uint64_array) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 20);
    roaring64s_bitmap_add(r, (uint64_t)2 << 32 | 30);

    auto v = to_vec(r);
    assert_int_equal(v.size(), 3);
    assert_int_equal(v[0], 10);
    assert_int_equal(v[1], (uint64_t)1 << 32 | 20);
    assert_int_equal(v[2], (uint64_t)2 << 32 | 30);
    roaring64s_bitmap_free(r);
}

// ============================================================
// Iterator API
// ============================================================

DEFINE_TEST(test_iterator_create) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    roaring64s_iterator_t* it = roaring64s_iterator_create(r);
    assert_true(roaring64s_iterator_has_value(it));
    assert_int_equal(roaring64s_iterator_value(it), 10);

    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_create_last) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    roaring64s_iterator_t* it = roaring64s_iterator_create_last(r);
    assert_true(roaring64s_iterator_has_value(it));
    assert_int_equal(roaring64s_iterator_value(it), (uint64_t)1 << 32 | 30);

    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_advance) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    roaring64s_iterator_t* it = roaring64s_iterator_create(r);
    std::vector<uint64_t> vals;
    while (roaring64s_iterator_has_value(it)) {
        vals.push_back(roaring64s_iterator_value(it));
        roaring64s_iterator_advance(it);
    }
    std::vector<uint64_t> expected = {10, 20, (uint64_t)1 << 32 | 30};
    assert_int_equal(vals.size(), expected.size());
    for (size_t i = 0; i < expected.size(); i++) {
        assert_int_equal(vals[i], expected[i]);
    }
    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_previous) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    roaring64s_iterator_t* it = roaring64s_iterator_create_last(r);
    std::vector<uint64_t> vals;
    while (roaring64s_iterator_has_value(it)) {
        vals.push_back(roaring64s_iterator_value(it));
        roaring64s_iterator_previous(it);
    }
    std::vector<uint64_t> expected = {(uint64_t)1 << 32 | 30, 20, 10};
    assert_int_equal(vals.size(), expected.size());
    for (size_t i = 0; i < expected.size(); i++) {
        assert_int_equal(vals[i], expected[i]);
    }
    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_move_equalorlarger) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);
    roaring64s_bitmap_add(r, (uint64_t)1 << 32 | 30);

    roaring64s_iterator_t* it = roaring64s_iterator_create(r);

    // Move to exact value
    assert_true(roaring64s_iterator_move_equalorlarger(it, 20));
    assert_int_equal(roaring64s_iterator_value(it), 20);

    // Move to non-existent value, should find next
    assert_true(roaring64s_iterator_move_equalorlarger(it, 25));
    assert_int_equal(roaring64s_iterator_value(it), (uint64_t)1 << 32 | 30);

    // Move past end
    assert_false(
        roaring64s_iterator_move_equalorlarger(it, (uint64_t)2 << 32));

    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_read) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    for (uint64_t i = 0; i < 50; i++) roaring64s_bitmap_add(r, i);
    for (uint64_t i = 0; i < 50; i++)
        roaring64s_bitmap_add(r, (uint64_t)1 << 32 | i);

    roaring64s_iterator_t* it = roaring64s_iterator_create(r);
    uint64_t buf[200];
    uint64_t n = roaring64s_iterator_read(it, buf, 200);
    assert_int_equal(n, 100);

    // Verify sorted order
    for (uint64_t i = 0; i < 50; i++) {
        assert_int_equal(buf[i], i);
    }
    for (uint64_t i = 0; i < 50; i++) {
        assert_int_equal(buf[50 + i], (uint64_t)1 << 32 | i);
    }

    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_copy) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add(r, 10);
    roaring64s_bitmap_add(r, 20);

    roaring64s_iterator_t* it = roaring64s_iterator_create(r);
    roaring64s_iterator_advance(it); // now at 20
    roaring64s_iterator_t* copy = roaring64s_iterator_copy(it);
    assert_int_equal(roaring64s_iterator_value(copy), 20);

    roaring64s_iterator_free(copy);
    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_iterator_empty) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_iterator_t* it = roaring64s_iterator_create(r);
    assert_false(roaring64s_iterator_has_value(it));
    roaring64s_iterator_free(it);
    roaring64s_bitmap_free(r);
}

// ============================================================
// Optimization & Statistics
// ============================================================

DEFINE_TEST(test_run_optimize) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r, 0, 10000);
    bool has_run = roaring64s_bitmap_run_optimize(r);
    assert_true(has_run);
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 10000);
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_shrink_to_fit) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create_with_capacity(1024);
    roaring64s_bitmap_add(r, 42);
    size_t saved = roaring64s_bitmap_shrink_to_fit(r);
    assert_true(saved > 0);
    assert_true(roaring64s_bitmap_contains(r, 42));
    roaring64s_bitmap_free(r);
}

DEFINE_TEST(test_statistics) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();
    roaring64s_bitmap_add_range(r, 0, 100);
    roaring64s_bitmap_add(r, (uint64_t)5 << 32 | 42);

    roaring64_statistics_t stat;
    roaring64s_bitmap_statistics(r, &stat);
    assert_int_equal(stat.cardinality, 101);
    assert_int_equal(stat.min_value, 0);
    assert_int_equal(stat.max_value, (uint64_t)5 << 32 | 42);
    assert_true(stat.n_containers > 0);

    roaring64s_bitmap_free(r);
}

// ============================================================
// Stress: large multi-bucket
// ============================================================

DEFINE_TEST(test_large_multi_bucket) {
    DESCRIBE_TEST;
    roaring64s_bitmap_t* r = roaring64s_bitmap_create();

    // Add 100 values in each of 100 different high32 buckets
    for (uint32_t h = 0; h < 100; h++) {
        for (uint32_t l = 0; l < 100; l++) {
            roaring64s_bitmap_add(r, ((uint64_t)h << 32) | l);
        }
    }
    assert_int_equal(roaring64s_bitmap_get_cardinality(r), 10000);
    assert_int_equal(roaring64s_bitmap_minimum(r), 0);
    assert_int_equal(roaring64s_bitmap_maximum(r), ((uint64_t)99 << 32) | 99);

    // Serialize round-trip
    size_t size = roaring64s_bitmap_portable_size_in_bytes(r);
    char* buf = (char*)malloc(size);
    roaring64s_bitmap_portable_serialize(r, buf);
    roaring64s_bitmap_t* r2 =
        roaring64s_bitmap_portable_deserialize_safe(buf, size);
    assert_non_null(r2);
    assert_true(roaring64s_bitmap_equals(r, r2));

    // Verify cross-compat: deserialize with ART-based roaring64
    roaring64_bitmap_t* art =
        roaring64_bitmap_portable_deserialize_safe(buf, size);
    assert_non_null(art);
    assert_int_equal(roaring64_bitmap_get_cardinality(art), 10000);
    roaring64_bitmap_free(art);

    free(buf);
    roaring64s_bitmap_free(r2);
    roaring64s_bitmap_free(r);
}

// ============================================================
// Main
// ============================================================

}  // namespace

int main() {
    const struct CMUnitTest tests[] = {
        // Create / Destroy / Copy
        cmocka_unit_test(test_create_empty),
        cmocka_unit_test(test_create_with_capacity),
        cmocka_unit_test(test_copy),
        cmocka_unit_test(test_of_ptr),
        cmocka_unit_test(test_from_range),
        // Add
        cmocka_unit_test(test_add),
        cmocka_unit_test(test_add_checked),
        cmocka_unit_test(test_add_bulk),
        cmocka_unit_test(test_add_many),
        cmocka_unit_test(test_add_range),
        cmocka_unit_test(test_add_range_closed),
        // Remove
        cmocka_unit_test(test_remove),
        cmocka_unit_test(test_remove_checked),
        cmocka_unit_test(test_remove_many),
        cmocka_unit_test(test_remove_range),
        cmocka_unit_test(test_clear),
        // Query
        cmocka_unit_test(test_contains),
        cmocka_unit_test(test_contains_range),
        cmocka_unit_test(test_contains_bulk),
        cmocka_unit_test(test_select),
        cmocka_unit_test(test_rank),
        cmocka_unit_test(test_get_index),
        cmocka_unit_test(test_cardinality),
        cmocka_unit_test(test_range_cardinality),
        cmocka_unit_test(test_minimum_maximum),
        // Comparison
        cmocka_unit_test(test_equals),
        cmocka_unit_test(test_is_subset),
        // Set Operations
        cmocka_unit_test(test_and),
        cmocka_unit_test(test_and_inplace),
        cmocka_unit_test(test_intersect),
        cmocka_unit_test(test_or),
        cmocka_unit_test(test_or_inplace),
        cmocka_unit_test(test_xor),
        cmocka_unit_test(test_xor_inplace),
        cmocka_unit_test(test_andnot),
        cmocka_unit_test(test_andnot_inplace),
        cmocka_unit_test(test_jaccard),
        cmocka_unit_test(test_set_ops_multi_bucket),
        // Serialization
        cmocka_unit_test(test_portable_serialize),
        cmocka_unit_test(test_portable_cross_compat_with_roaring64),
        // Iteration
        cmocka_unit_test(test_iterate),
        cmocka_unit_test(test_to_uint64_array),
        // Iterator API
        cmocka_unit_test(test_iterator_create),
        cmocka_unit_test(test_iterator_create_last),
        cmocka_unit_test(test_iterator_advance),
        cmocka_unit_test(test_iterator_previous),
        cmocka_unit_test(test_iterator_move_equalorlarger),
        cmocka_unit_test(test_iterator_read),
        cmocka_unit_test(test_iterator_copy),
        cmocka_unit_test(test_iterator_empty),
        // Optimization & Statistics
        cmocka_unit_test(test_run_optimize),
        cmocka_unit_test(test_shrink_to_fit),
        cmocka_unit_test(test_statistics),
        // Stress
        cmocka_unit_test(test_large_multi_bucket),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
