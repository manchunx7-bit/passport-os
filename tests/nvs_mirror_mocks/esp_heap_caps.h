#pragma once
#include <cstddef>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
extern size_t mock_largest;
inline size_t heap_caps_get_largest_free_block(unsigned) { return mock_largest; }
