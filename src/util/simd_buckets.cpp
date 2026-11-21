// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#if defined(__x86_64__) || defined(__i386__)

#include "simd_buckets.h"
#include "get_char.h"

#include <algorithm>
#include <immintrin.h>

namespace simd_buckets {

template <bool Prefetch, typename CharT, size_t Width>
inline void load_keys(CharT (&keys)[Width], unsigned char **strings, size_t remaining, size_t depth)
{
	if constexpr (Prefetch) {
		if (remaining >= 2 * Width) {
			for (size_t i = 0; i < Width; ++i)
				__builtin_prefetch(strings[Width + i] + depth);
		}
	}
	// Strings are separate, NUL-terminated objects and may end at a page boundary.
	for (size_t i = 0; i < Width; ++i)
		keys[i] = get_char<CharT>(strings[i], depth);
}

template <typename CharT>
[[gnu::target("avx2")]] inline __m256i avx2_broadcast(CharT key)
{
	if constexpr (sizeof(CharT) == 1)
		return _mm256_set1_epi8(key);
	else if constexpr (sizeof(CharT) == 2)
		return _mm256_set1_epi16(key);
	else
		return _mm256_set1_epi32(key);
}

// Start in the middle bucket. Every pivot moves the bucket down for a
// smaller key, up for a larger key, and leaves it alone for an equal key.
template <typename CharT>
[[gnu::target("avx2")]] inline __m256i avx2_count(__m256i bucket, __m256i key, __m256i pivot)
{
	if constexpr (sizeof(CharT) == 1)
		return _mm256_sub_epi8(_mm256_add_epi8(bucket, _mm256_cmpgt_epi8(pivot, key)),
		                       _mm256_cmpgt_epi8(key, pivot));
	else if constexpr (sizeof(CharT) == 2)
		return _mm256_sub_epi16(_mm256_add_epi16(bucket, _mm256_cmpgt_epi16(pivot, key)),
		                        _mm256_cmpgt_epi16(key, pivot));
	else
		return _mm256_sub_epi32(_mm256_add_epi32(bucket, _mm256_cmpgt_epi32(pivot, key)),
		                        _mm256_cmpgt_epi32(key, pivot));
}

template <typename CharT>
[[gnu::target("avx2")]] inline void avx2_store(uint8_t *oracle, __m256i bucket)
{
	if constexpr (sizeof(CharT) == 1) {
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(oracle), bucket);
	} else {
		const auto low = _mm256_castsi256_si128(bucket);
		const auto high = _mm256_extracti128_si256(bucket, 1);
		if constexpr (sizeof(CharT) == 2) {
			_mm_storeu_si128(reinterpret_cast<__m128i *>(oracle), _mm_packus_epi16(low, high));
		} else {
			const auto words = _mm_packus_epi32(low, high);
			_mm_storel_epi64(reinterpret_cast<__m128i *>(oracle), _mm_packus_epi16(words, words));
		}
	}
}

template <bool Prefetch, typename CharT, size_t Pivots>
[[gnu::target("avx2")]] void fill_avx2(unsigned char **strings, size_t n, uint8_t *oracle,
                                       const std::array<CharT, Pivots> &pivots, size_t depth)
{
	constexpr size_t width = 32 / sizeof(CharT);
	constexpr CharT sign_bit = CharT{1} << (8 * sizeof(CharT) - 1);
	const auto sign = avx2_broadcast(sign_bit);
	const auto middle = avx2_broadcast(static_cast<CharT>(Pivots));
	__m256i pivot_vectors[Pivots];
	for (size_t i = 0; i < Pivots; ++i)
		pivot_vectors[i] = avx2_broadcast(static_cast<CharT>(pivots[i] ^ sign_bit));
	for (size_t i = 0; i < n; i += width) {
		alignas(32) CharT keys[width];
		load_keys<Prefetch>(keys, strings + i, n - i, depth);
		// Flip the high bit so signed compares preserve unsigned key order.
		const auto key = _mm256_xor_si256(_mm256_load_si256(reinterpret_cast<const __m256i *>(keys)), sign);
		auto bucket = middle;
		for (auto pivot : pivot_vectors)
			bucket = avx2_count<CharT>(bucket, key, pivot);
		avx2_store<CharT>(oracle + i, bucket);
	}
}

template <typename CharT>
[[gnu::target("avx512f,avx512bw")]] inline __m512i avx512_broadcast(CharT key)
{
	if constexpr (sizeof(CharT) == 1)
		return _mm512_set1_epi8(key);
	else if constexpr (sizeof(CharT) == 2)
		return _mm512_set1_epi16(key);
	else
		return _mm512_set1_epi32(key);
}

template <typename CharT>
[[gnu::target("avx512f,avx512bw")]] inline __m512i avx512_count(
		__m512i bucket, __m512i key, __m512i pivot, __m512i one)
{
	if constexpr (sizeof(CharT) == 1) {
		bucket = _mm512_mask_sub_epi8(bucket, _mm512_cmplt_epu8_mask(key, pivot), bucket, one);
		return _mm512_mask_add_epi8(bucket, _mm512_cmpgt_epu8_mask(key, pivot), bucket, one);
	} else if constexpr (sizeof(CharT) == 2) {
		bucket = _mm512_mask_sub_epi16(bucket, _mm512_cmplt_epu16_mask(key, pivot), bucket, one);
		return _mm512_mask_add_epi16(bucket, _mm512_cmpgt_epu16_mask(key, pivot), bucket, one);
	} else {
		bucket = _mm512_mask_sub_epi32(bucket, _mm512_cmplt_epu32_mask(key, pivot), bucket, one);
		return _mm512_mask_add_epi32(bucket, _mm512_cmpgt_epu32_mask(key, pivot), bucket, one);
	}
}

template <typename CharT>
[[gnu::target("avx512f,avx512bw")]] inline void avx512_store(uint8_t *oracle, __m512i bucket)
{
	if constexpr (sizeof(CharT) == 1)
		_mm512_storeu_si512(oracle, bucket);
	else if constexpr (sizeof(CharT) == 2)
		_mm512_mask_cvtepi16_storeu_epi8(oracle, UINT32_MAX, bucket);
	else
		_mm512_mask_cvtepi32_storeu_epi8(oracle, UINT16_MAX, bucket);
}

template <bool Prefetch, typename CharT, size_t Pivots>
[[gnu::target("avx512f,avx512bw")]] void fill_avx512(unsigned char **strings, size_t n, uint8_t *oracle,
                                                  const std::array<CharT, Pivots> &pivots, size_t depth)
{
	constexpr size_t width = 64 / sizeof(CharT);
	const auto middle = avx512_broadcast(static_cast<CharT>(Pivots));
	const auto one = avx512_broadcast(CharT{1});
	__m512i pivot_vectors[Pivots];
	for (size_t i = 0; i < Pivots; ++i)
		pivot_vectors[i] = avx512_broadcast(pivots[i]);
	for (size_t i = 0; i < n; i += width) {
		alignas(64) CharT keys[width];
		load_keys<Prefetch>(keys, strings + i, n - i, depth);
		const auto key = _mm512_load_si512(keys);
		auto bucket = middle;
		for (auto pivot : pivot_vectors)
			bucket = avx512_count<CharT>(bucket, key, pivot, one);
		avx512_store<CharT>(oracle + i, bucket);
	}
}

template <isa Isa, bool Prefetch, typename CharT, size_t Pivots>
void fill(unsigned char **strings, size_t n, uint8_t *oracle,
          const std::array<CharT, Pivots> &pivots, size_t depth)
{
	static_assert(Pivots > 0 && 2 * Pivots <= UINT8_MAX);
	static_assert(Isa == isa::avx2 || Isa == isa::avx512);
	constexpr size_t width = (Isa == isa::avx2 ? 32 : 64) / sizeof(CharT);
	const size_t vector_size = n - n % width;
	if (vector_size) {
		if constexpr (Isa == isa::avx2)
			fill_avx2<Prefetch>(strings, vector_size, oracle, pivots, depth);
		else
			fill_avx512<Prefetch>(strings, vector_size, oracle, pivots, depth);
	}
	for (size_t i = vector_size; i < n; ++i) {
		const CharT key = get_char<CharT>(strings[i], depth);
		const auto pivot = std::lower_bound(pivots.begin(), pivots.end(), key);
		oracle[i] = 2 * (pivot - pivots.begin()) + (pivot != pivots.end() && *pivot == key);
	}
}

#define INSTANTIATE_FILL(Isa, Prefetch, CharT, Pivots)                           \
	template void fill<isa::Isa, Prefetch>(unsigned char **, size_t, uint8_t *, \
	                                        const std::array<CharT, Pivots> &, size_t)

#define INSTANTIATE_ALPHABET(Isa, CharT, Pivots) \
	INSTANTIATE_FILL(Isa, false, CharT, 1); \
	INSTANTIATE_FILL(Isa, true, CharT, 1);  \
	INSTANTIATE_FILL(Isa, false, CharT, Pivots)

INSTANTIATE_ALPHABET(avx2, unsigned char, 16);
INSTANTIATE_ALPHABET(avx2, uint16_t, 32);
INSTANTIATE_ALPHABET(avx2, uint32_t, 32);
INSTANTIATE_ALPHABET(avx512, unsigned char, 16);
INSTANTIATE_ALPHABET(avx512, uint16_t, 32);
INSTANTIATE_ALPHABET(avx512, uint32_t, 32);

#undef INSTANTIATE_ALPHABET
#undef INSTANTIATE_FILL

} // namespace simd_buckets

#endif
