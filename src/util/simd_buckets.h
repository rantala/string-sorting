// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef SIMD_BUCKETS_H
#define SIMD_BUCKETS_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace simd_buckets {

enum class isa { sse2, avx2, avx512 };

template <isa Isa>
bool supported()
{
	// Routine registration runs in a constructor.
	__builtin_cpu_init();
	if constexpr (Isa == isa::avx2)
		return __builtin_cpu_supports("avx2");
	else if constexpr (Isa == isa::avx512)
		return __builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw");
	return true;
}

template <isa Isa, bool Prefetch = false, typename CharT, size_t Pivots>
void fill(unsigned char **strings, size_t n, uint8_t *oracle,
          const std::array<CharT, Pivots> &pivots, size_t depth);

} // namespace simd_buckets

#endif
