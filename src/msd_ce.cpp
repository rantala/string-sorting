// SPDX-License-Identifier: MIT
// Copyright 2007-2008,2011,2020 by Tommi Rantala <tt.rantala@gmail.com>

/*
 * These "CE" variants use the double sweep counting sort to implement MSD
 * radix sort. The variants also use an external array of size O(n) when
 * distributing the strings into correct order.
 *
 * msd_CE0: Bare bones implementation, useful for comparison purposes.
 *
 * msd_CE1: Otherwise the same as CE0, except:
 *   - uses O(n) oracle to reduce TLB and other cache misses
 *
 * msd_CE2: Otherwise the same as CE0, except:
 *   - uses O(n) oracle to reduce TLB and other cache misses
 *   - avoids memory stalls by building oracle first, then calculating the size
 *     of each bucket
 *
 * msd_CE3: Otherwise the same as CE0, except:
 *   - uses O(n) oracle to reduce TLB and other cache misses
 *   - avoids memory stalls by building oracle first, then calculating the size
 *     of each bucket
 *   - uses superalphabet when the size of the subinput is large, normal
 *     alphabet otherwise
 *
 * msd_CE4: Otherwise the same as CE0, except:
 *   - uses O(n) oracle to reduce TLB and other cache misses
 *   - avoids memory stalls by building oracle first, then calculating the size
 *     of each bucket
 *   - uses superalphabet when the size of the subinput is large, normal
 *     alphabet otherwise
 *   - uses 16-bit bucket counter type in msd_CE2 that is used for inputs
 *     smaller than 0x10000
 *
 * msd_CE5:
 *   - Allocates the `oracle' and `sorted' arrays just one time before sorting
 *     to reduce the amount of malloc() and free() calls.
 *
 * msd_CE6:
 *   - Manually unrolls the loop that populates the `oracle' array.
 *
 * msd_CE7:
 *   - Check for sorted (sub)inputs to avoid the distribution step when not
 *     required.
 *
 * msd_CE8:
 *   - Prefetch strings to reduce stalls.
 *
 * msd_CE9 (LLM generated):
 *   - Caches 8 bytes of each string next to its pointer, so the strings are
 *     read once per 8 characters instead of once per level.
 *   - Alternates input and scratch buffers between radix passes.
 *   - Skips shared prefixes, and rank sorts subinputs under 64 strings.
 *   - Uses 24 bytes of temporary memory per string (CE8: 10).
 */

#include "routine.h"
#include "msd_ce9.h"
#include "util/insertion_sort.h"
#include "util/get_char.h"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

void
msd_CE0(unsigned char** strings, size_t n, size_t depth)
{
	if (n < 32) {
		insertion_sort(strings, n, depth);
		return;
	}
	size_t bucketsize[256] = {0};
	for (size_t i=0; i < n; ++i)
		++bucketsize[strings[i][depth]];
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	static size_t bucketindex[256];
	bucketindex[0] = 0;
	for (size_t i=1; i < 256; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[strings[i][depth]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	free(sorted);
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 256; ++i) {
		if (bucketsize[i] == 0) continue;
		msd_CE0(strings+bsum, bucketsize[i], depth+1);
		bsum += bucketsize[i];
	}
}

void msd_CE0(unsigned char** strings, size_t n)
{ msd_CE0(strings, n, 0); }
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE0, "CE0: baseline")

void
msd_CE1(unsigned char** strings, size_t n, size_t depth)
{
	if (n < 32) {
		insertion_sort(strings, n, depth);
		return;
	}
	size_t bucketsize[256] = {0};
	unsigned char* restrict oracle =
		(unsigned char*) malloc(n);
	if (!oracle) abort();
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i] = strings[i][depth]];
	unsigned char** restrict sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	size_t bucketindex[256];
	bucketindex[0] = 0;
	for (size_t i=1; i < 256; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	free(sorted);
	free(oracle);
	size_t bsum = bucketsize[0];
	for (unsigned short i=1; i < 256; ++i) {
		if (bucketsize[i] == 0) continue;
		msd_CE1(strings+bsum, bucketsize[i], depth+1);
		bsum += bucketsize[i];
	}
}

void msd_CE1(unsigned char** strings, size_t n)
{ msd_CE1(strings, n, 0); }
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE1, "CE1: oracle")

void
msd_CE2(unsigned char** strings, size_t n, size_t depth)
{
	if (n < 32) {
		insertion_sort(strings, n, depth);
		return;
	}
	size_t bucketsize[256] = {0};
	unsigned char* restrict oracle =
		(unsigned char*) malloc(n);
	if (!oracle) abort();
	for (size_t i=0; i < n; ++i)
		oracle[i] = strings[i][depth];
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	unsigned char** restrict sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	size_t bucketindex[256];
	bucketindex[0] = 0;
	for (size_t i=1; i < 256; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	free(sorted);
	free(oracle);
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 256; ++i) {
		if (bucketsize[i] == 0) continue;
		msd_CE2(strings+bsum, bucketsize[i], depth+1);
		bsum += bucketsize[i];
	}
}

void msd_CE2(unsigned char** strings, size_t n)
{ msd_CE2(strings, n, 0); }
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE2, "CE2: oracle+loop fission")

void
msd_CE2_16bit(unsigned char** strings, size_t n, size_t depth)
{
	if (n < 32) {
		insertion_sort(strings, n, depth);
		return;
	}
	uint16_t bucketsize[256] = {0};
	unsigned char* restrict oracle =
		(unsigned char*) malloc(n);
	if (!oracle) abort();
	for (size_t i=0; i < n; ++i)
		oracle[i] = strings[i][depth];
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	unsigned char** restrict sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	uint16_t bucketindex[256];
	bucketindex[0] = 0;
	for (size_t i=1; i < 256; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	free(sorted);
	free(oracle);
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 256; ++i) {
		if (bucketsize[i] == 0) continue;
		msd_CE2_16bit(strings+bsum, bucketsize[i], depth+1);
		bsum += bucketsize[i];
	}
}

void
msd_CE3(unsigned char** strings, size_t n, size_t depth)
{
	if (n < 0x10000) {
		msd_CE2(strings, n, depth);
		return;
	}
	uint16_t* restrict oracle =
		(uint16_t*) malloc(n*sizeof(uint16_t));
	if (!oracle) abort();
	for (size_t i=0; i < n; ++i)
		oracle[i] = get_char<uint16_t>(strings[i], depth);
	size_t* restrict bucketsize = (size_t*)
		calloc(0x10000, sizeof(size_t));
	if (!bucketsize) abort();
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	static size_t bucketindex[0x10000];
	bucketindex[0] = 0;
	for (size_t i=1; i < 0x10000; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	free(sorted);
	free(oracle);
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 0x10000; ++i) {
		if (bucketsize[i] == 0) continue;
		if (i & 0xFF) msd_CE3(strings+bsum,
				bucketsize[i], depth+2);
		bsum += bucketsize[i];
	}
	free(bucketsize);
}

void msd_CE3(unsigned char** strings, size_t n)
{ msd_CE3(strings, n, 0); }
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE3, "CE3: oracle+loop fission+adaptive")

static void
msd_CE4(unsigned char** strings, size_t n, size_t depth)
{
	if (n < 0x10000) {
		msd_CE2_16bit(strings, n, depth);
		return;
	}
	uint16_t* restrict oracle =
		(uint16_t*) malloc(n*sizeof(uint16_t));
	if (!oracle) abort();
	for (size_t i=0; i < n; ++i)
		oracle[i] = get_char<uint16_t>(strings[i], depth);
	size_t* restrict bucketsize = (size_t*)
		calloc(0x10000, sizeof(size_t));
	if (!bucketsize) abort();
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	static size_t bucketindex[0x10000];
	bucketindex[0] = 0;
	for (size_t i=1; i < 0x10000; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	free(sorted);
	free(oracle);
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 0x10000; ++i) {
		if (bucketsize[i] == 0) continue;
		if (i & 0xFF) msd_CE4(strings+bsum,
				bucketsize[i], depth+2);
		bsum += bucketsize[i];
	}
	free(bucketsize);
}

void msd_CE4(unsigned char** strings, size_t n)
{ msd_CE4(strings, n, 0); }
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE4, "CE4: oracle+loop fission+adaptive+16bit counter")

static void
msd_CE2_16bit_5(unsigned char** strings, size_t n, size_t depth,
		unsigned char* oracle, unsigned char** sorted)
{
	if (n < 32) {
		insertion_sort(strings, n, depth);
		return;
	}
	uint16_t bucketsize[256] = {0};
	for (size_t i=0; i < n; ++i)
		oracle[i] = strings[i][depth];
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	uint16_t bucketindex[256];
	bucketindex[0] = 0;
	for (size_t i=1; i < 256; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 256; ++i) {
		if (bucketsize[i] == 0) continue;
		msd_CE2_16bit_5(strings+bsum, bucketsize[i], depth+1,
				oracle, sorted);
		bsum += bucketsize[i];
	}
}

static void
msd_CE5(unsigned char** strings, size_t n, size_t depth,
		uint16_t* oracle, unsigned char** sorted)
{
	if (n < 0x10000) {
		msd_CE2_16bit_5(strings, n, depth,
			(unsigned char*)oracle, sorted);
		return;
	}
	for (size_t i=0; i < n; ++i)
		oracle[i] = get_char<uint16_t>(strings[i], depth);
	size_t* restrict bucketsize = (size_t*)
		calloc(0x10000, sizeof(size_t));
	if (!bucketsize) abort();
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	static size_t bucketindex[0x10000];
	bucketindex[0] = 0;
	for (size_t i=1; i < 0x10000; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 0x10000; ++i) {
		if (bucketsize[i] == 0) continue;
		if (i & 0xFF) msd_CE5(strings+bsum, bucketsize[i],
				depth+2, oracle, sorted);
		bsum += bucketsize[i];
	}
	free(bucketsize);
}

void msd_CE5(unsigned char** strings, size_t n)
{
	if (n == 0) return;
	uint16_t* restrict oracle = (uint16_t*)
		malloc(n*sizeof(uint16_t));
	if (!oracle) abort();
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	msd_CE5(strings, n, 0, oracle, sorted);
	free(oracle);
	free(sorted);
}
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE5,
	"CE5: oracle+loop fission+adaptive+16bit counter+prealloc")

static void
msd_CE6(unsigned char** strings, size_t n, size_t depth,
		uint16_t* oracle, unsigned char** sorted)
{
	if (n < 0x10000) {
		msd_CE2_16bit_5(strings, n, depth, (unsigned char*)oracle, sorted);
		return;
	}
	{
		size_t i;
		for (i=0; i < n-n%2; i+=2) {
			unsigned char* str1 = strings[i];
			unsigned char* str2 = strings[i+1];
			uint16_t ch1 = get_char<uint16_t>(str1, depth);
			uint16_t ch2 = get_char<uint16_t>(str2, depth);
			oracle[i] = ch1;
			oracle[i+1] = ch2;
		}
		for (; i < n; ++i)
			oracle[i] = get_char<uint16_t>(strings[i], depth);
	}
	size_t* restrict bucketsize = (size_t*)
		calloc(0x10000, sizeof(size_t));
	if (!bucketsize) abort();
	for (size_t i=0; i < n; ++i)
		++bucketsize[oracle[i]];
	static size_t bucketindex[0x10000];
	bucketindex[0] = 0;
	for (size_t i=1; i < 0x10000; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 0x10000; ++i) {
		if (bucketsize[i] == 0) continue;
		if (i & 0xFF) msd_CE6(strings+bsum, bucketsize[i],
				depth+2, oracle, sorted);
		bsum += bucketsize[i];
	}
	free(bucketsize);
}
void msd_CE6(unsigned char** strings, size_t n)
{
	if (n == 0) return;
	uint16_t* restrict oracle = (uint16_t*)
		malloc(n*sizeof(uint16_t));
	if (!oracle) abort();
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	msd_CE6(strings, n, 0, oracle, sorted);
	free(oracle);
	free(sorted);
}
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE6,
	"CE6: oracle+loop fission+adaptive+16bit counter+prealloc+unroll")

static void
msd_CE7_(unsigned char** strings, size_t n, size_t depth,
		uint16_t* oracle, unsigned char** sorted)
{
	if (n < 0x10000) {
		msd_CE2_16bit_5(strings, n, depth, (unsigned char*)oracle, sorted);
		return;
	}
	{
		size_t i;
		for (i=0; i < n-n%2; i+=2) {
			unsigned char* str1 = strings[i];
			unsigned char* str2 = strings[i+1];
			uint16_t ch1 = get_char<uint16_t>(str1, depth);
			uint16_t ch2 = get_char<uint16_t>(str2, depth);
			oracle[i  ] = ch1;
			oracle[i+1] = ch2;
		}
		for (; i < n; ++i)
			oracle[i] = get_char<uint16_t>(strings[i], depth);
	}
	size_t* restrict bucketsize = (size_t*)
		calloc(0x10000, sizeof(size_t));
	if (!bucketsize) abort();
	int is_sorted = 1;
	{
		size_t i;
		uint16_t prev_ch = oracle[0];
		++bucketsize[prev_ch];
		for (i=1; i < n; ++i) {
			uint16_t ch = oracle[i];
			++bucketsize[ch];
			if (ch < prev_ch) {
				is_sorted = 0;
				++i;
				break;
			}
			prev_ch = ch;
		}
		for (; i < n; ++i)
			++bucketsize[oracle[i]];
	}
	if (is_sorted)
		goto in_order;
	static size_t bucketindex[0x10000];
	bucketindex[0] = 0;
	for (size_t i=1; i < 0x10000; ++i)
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	for (size_t i=0; i < n; ++i)
		sorted[bucketindex[oracle[i]]++] = strings[i];
	memcpy(strings, sorted, n*sizeof(unsigned char*));
in_order:
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 0x10000; ++i) {
		if (bucketsize[i] == 0) continue;
		if (i & 0xFF) msd_CE7_(strings+bsum, bucketsize[i],
				depth+2, oracle, sorted);
		bsum += bucketsize[i];
	}
	free(bucketsize);
}
void msd_CE7(unsigned char** strings, size_t n)
{
	if (n == 0) return;
	uint16_t* restrict oracle = (uint16_t*)
		malloc(n*sizeof(uint16_t));
	if (!oracle) abort();
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	msd_CE7_(strings, n, 0, oracle, sorted);
	free(oracle);
	free(sorted);
}
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE7,
	"CE7: oracle+loop fission+adaptive+16bit counter+prealloc+unroll+sortedness")

static void
msd_CE8_(unsigned char** strings, size_t n, size_t depth,
		uint16_t* restrict oracle, unsigned char** sorted)
{
	if (n < 0x10000) {
		msd_CE2_16bit_5(strings, n, depth, (unsigned char*)oracle, sorted);
		return;
	}
	{
		size_t i;
		for (i=0; i < n-n%2; i+=2) {
			__builtin_prefetch(&strings[i+2][depth]);
			unsigned char* str1 = strings[i];
			unsigned char* str2 = strings[i+1];
			uint16_t ch1 = get_char<uint16_t>(str1, depth);
			uint16_t ch2 = get_char<uint16_t>(str2, depth);
			oracle[i  ] = ch1;
			oracle[i+1] = ch2;
		}
		for (; i < n; ++i) {
			//__builtin_prefetch(&strings[i+1][depth]);
			oracle[i] = get_char<uint16_t>(strings[i], depth);
		}
	}
	size_t* restrict bucketsize = (size_t*)
		calloc(0x10000, sizeof(size_t));
	if (!bucketsize) abort();
	int is_sorted = 1;
	{
		size_t i;
		uint16_t prev_ch = oracle[0];
		++bucketsize[prev_ch];
		for (i=1; i < n; ++i) {
			__builtin_prefetch(&oracle[i+1]);
			uint16_t ch = oracle[i];
			++bucketsize[ch];
			if (ch < prev_ch) {
				is_sorted = 0;
				++i;
				break;
			}
			prev_ch = ch;
		}
		for (; i < n; ++i) {
			__builtin_prefetch(&oracle[i+1]);
			++bucketsize[oracle[i]];
		}
	}
	if (is_sorted)
		goto in_order;
	static size_t bucketindex[0x10000];
	bucketindex[0] = 0;
	__builtin_prefetch(&bucketsize[0]);
	for (size_t i=1; i < 0x10000; ++i) {
		__builtin_prefetch(&bucketsize[i]);
		bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
	}
	for (size_t i=0; i < n; ++i) {
		__builtin_prefetch(&oracle[i+1]);
		sorted[bucketindex[oracle[i]]++] = strings[i];
	}
	memcpy(strings, sorted, n*sizeof(unsigned char*));
in_order:
	size_t bsum = bucketsize[0];
	for (size_t i=1; i < 0x10000; ++i) {
		if (bucketsize[i] == 0) continue;
		if (i & 0xFF) msd_CE8_(strings+bsum, bucketsize[i],
				depth+2, oracle, sorted);
		bsum += bucketsize[i];
	}
	free(bucketsize);
}
void msd_CE8(unsigned char** strings, size_t n)
{
	if (n == 0) return;
	uint16_t* restrict oracle = (uint16_t*)
		malloc(n*sizeof(uint16_t));
	if (!oracle) abort();
	unsigned char** sorted = (unsigned char**)
		malloc(n*sizeof(unsigned char*));
	if (!sorted) abort();
	msd_CE8_(strings, n, 0, oracle, sorted);
	free(oracle);
	free(sorted);
}
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE8,
	"CE8: oracle+loop fission+adaptive+16bit counter+prealloc+unroll+sortedness+prefetch")

enum {
	CE9_LEAF         = 64,     /* subinputs smaller than this are rank sorted */
	CE9_WIDE         = 0x1000, /* use 16-bit digits from this size up */
	CE9_EARLY_REFILL = 0x2000, /* refill half used caches below this size */
	CE9_PREFETCH     = 64,     /* strings to prefetch ahead */
};

/* Stable sort of n < CE9_LEAF keys without data-dependent branches: key i
 * is preceded by earlier keys <= it and later keys < it. Both counting
 * loops vectorize. */
static inline void
ce9_rank_sort(const uint64_t* restrict key, unsigned char* const* restrict ptr,
		size_t n, uint64_t* restrict out_key, unsigned char** restrict out)
{
	for (size_t i=0; i < n; ++i) {
		const uint64_t k = key[i];
		uint32_t rank = 0;
		for (size_t j=0; j < i; ++j) rank += key[j] <= k;
		for (size_t j=i+1; j < n; ++j) rank += key[j] < k;
		out_key[rank] = k;
		out[rank] = ptr[i];
	}
}

static void ce9_leaf_fresh(unsigned char** strings, size_t n, size_t depth);

/* After a rank sort, sorts each run of strings with equal keys further,
 * starting at depth. Keys are equal in all bytes still valid; the run is
 * finished if the last valid byte is the terminating NUL. */
static void
ce9_refine_runs(unsigned char** strings, const uint64_t* sorted_key,
		size_t n, size_t depth, unsigned shift)
{
	for (size_t i=0; i < n;) {
		size_t j = i+1;
		while (j < n && sorted_key[j] == sorted_key[i]) ++j;
		if (j-i > 1 && ((sorted_key[i] >> shift) & 0xFF))
			ce9_leaf_fresh(strings+i, j-i, depth);
		i = j;
	}
}

/* Sorts n < CE9_LEAF strings that share their first `depth` bytes, with
 * keys loaded from the strings. */
static void
ce9_leaf_fresh(unsigned char** strings, size_t n, size_t depth)
{
	uint64_t key[CE9_LEAF], sorted_key[CE9_LEAF];
	unsigned char* ptr[CE9_LEAF];
	while (n > 1) {
		for (size_t i=0; i < n; ++i)
			key[i] = ce9_load_key(strings[i]+depth);
		memcpy(ptr, strings, n*sizeof(unsigned char*));
		ce9_rank_sort(key, ptr, n, sorted_key, strings);
		if (sorted_key[0] != sorted_key[n-1]) {
			ce9_refine_runs(strings, sorted_key, n, depth+8, 0);
			return;
		}
		if ((sorted_key[0] & 0xFF) == 0)
			return;
		depth += 8;
	}
}

/* Sorts 1 < n < CE9_LEAF strings with `used` bytes consumed from live keys. */
static void
ce9_leaf(unsigned char** strings, const uint64_t* keys, unsigned char** output,
		size_t n, size_t depth, unsigned used)
{
	const unsigned shift = 8*used;
	uint64_t key[CE9_LEAF], sorted_key[CE9_LEAF];
	unsigned char* ptr[CE9_LEAF];
	for (size_t i=0; i < n; ++i)
		key[i] = keys[i] << shift;
	if (strings == output) {
		memcpy(ptr, strings, n*sizeof(*strings));
		strings = ptr;
	}
	ce9_rank_sort(key, strings, n, sorted_key, output);
	ce9_refine_runs(output, sorted_key, n, depth+8-used, shift);
}

/* Loads the keys at depth, prefetching ahead. Returns the number of leading
 * bytes shared by all keys, 8 if the keys are equal. */
static unsigned
ce9_refill(unsigned char** strings, uint64_t* keys, size_t n, size_t depth)
{
	const uint64_t first = ce9_load_key(strings[0]+depth);
	uint64_t diff = 0;
	keys[0] = first;
	size_t i = 1;
	for (; i+CE9_PREFETCH < n; ++i) {
		__builtin_prefetch(strings[i+CE9_PREFETCH]+depth);
		const uint64_t k = ce9_load_key(strings[i]+depth);
		keys[i] = k;
		diff |= k ^ first;
	}
	for (; i < n; ++i) {
		const uint64_t k = ce9_load_key(strings[i]+depth);
		keys[i] = k;
		diff |= k ^ first;
	}
	return diff ? __builtin_clzll(diff) >> 3 : 8;
}

/* Refill across all buckets after a pass consumed the last cached byte.
 * A zero in that byte means the string has already ended. */
static void
ce9_refill_next(unsigned char** strings, uint64_t* keys, size_t n, size_t depth)
{
	size_t i = 0;
	for (; i+CE9_PREFETCH < n; ++i) {
		__builtin_prefetch(strings[i+CE9_PREFETCH]+depth);
		if (keys[i] & 0xFF)
			keys[i] = ce9_load_key(strings[i]+depth);
	}
	for (; i < n; ++i) {
		if (keys[i] & 0xFF)
			keys[i] = ce9_load_key(strings[i]+depth);
	}
}

/* The strings share their first `depth` bytes. keys[i] caches the 8 bytes
 * of strings[i] starting at depth-used, so `used` bytes of it have already
 * been consumed; used == 8 means the cache is empty. Passes alternate
 * between the two buffers, with finished strings returned to the original
 * array. */
static void
msd_CE9_(unsigned char** strings, uint64_t* keys, size_t n, size_t depth,
		unsigned used, unsigned char** next_strings, uint64_t* next_keys,
		bool in_scratch)
{
	unsigned char** output = in_scratch ? next_strings : strings;
	for (;;) {
		if (n < CE9_LEAF) {
			if (n == 1) {
				if (in_scratch) *output = *strings;
			} else {
				ce9_leaf(strings, keys, output, n, depth, used);
			}
			return;
		}
		const unsigned width = n >= CE9_WIDE ? 2 : 1;
		/* Keep using cached bytes in large buckets to defer random
		 * reads until further partitioning has improved locality. */
		if (8-used < width || (used >= 4 && n < CE9_EARLY_REFILL)) {
			const unsigned common = ce9_refill(strings, keys, n, depth);
			if (common == 8 && (keys[0] & 0xFF) == 0) {
				if (in_scratch) memcpy(output, strings, n*sizeof(*strings));
				return; /* all strings are equal */
			}
			depth += common;
			used = common;
			if (8-used < width)
				continue;
		}
		const unsigned shift = 8*used;
		if (width == 1) {
			uint16_t bucketsize[256] = {0};
			unsigned lo = 0xFF, hi = 0;
			for (size_t i=0; i < n; ++i) {
				const unsigned digit = (keys[i] << shift) >> 56;
				++bucketsize[digit];
				lo &= digit;
				hi |= digit;
			}
			if (lo == hi) {
				if (lo == 0) {
					if (in_scratch) memcpy(output, strings, n*sizeof(*strings));
					return;
				}
				depth += 1;
				used += 1;
				continue;
			}
			uint16_t bucketindex[256];
			bucketindex[lo] = 0;
			for (unsigned i=lo+1; i <= hi; ++i)
				bucketindex[i] = bucketindex[i-1]+bucketsize[i-1];
			for (size_t i=0; i < n; ++i) {
				const uint16_t pos =
					bucketindex[(keys[i] << shift) >> 56]++;
				next_strings[pos] = strings[i];
				next_keys[pos] = keys[i];
			}
			unsigned child_used = used+1;
			if (child_used == 8) {
				ce9_refill_next(next_strings, next_keys, n, depth+1);
				child_used = 0;
			}
			size_t bsum = bucketsize[0];
			if (!in_scratch && bsum) memcpy(output, next_strings, bsum*sizeof(*strings));
			for (unsigned i=lo ? lo : 1; i <= hi; ++i) {
				if (bucketsize[i] == 0) continue;
				msd_CE9_(next_strings+bsum, next_keys+bsum, bucketsize[i],
					depth+1, child_used, strings+bsum, keys+bsum, !in_scratch);
				bsum += bucketsize[i];
			}
			return;
		}
		/* Bitwise AND and OR bound the digit range without comparisons.
		 * Scan and clear the table only within those bounds. */
		static size_t bucketsize[0x10000];
		unsigned lo = 0xFFFF, hi = 0;
		for (size_t i=0; i < n; ++i) {
			const unsigned digit = (keys[i] << shift) >> 48;
			++bucketsize[digit];
			lo &= digit;
			hi |= digit;
		}
		if (lo == hi) {
			bucketsize[lo] = 0;
			if ((lo & 0xFF) == 0) {
				if (in_scratch) memcpy(output, strings, n*sizeof(*strings));
				return;
			}
			depth += 2;
			used += 2;
			continue;
		}
		struct bucket { unsigned digit; size_t size; };
		const size_t range = hi-lo+1;
		bucket* buckets = (bucket*) malloc((n < range ? n : range)*sizeof(bucket));
		if (!buckets) abort();
		size_t nbuckets = 0, bsum = 0;
		for (unsigned digit=lo; digit <= hi; ++digit) {
			const size_t size = bucketsize[digit];
			if (size == 0) continue;
			buckets[nbuckets++] = {digit, size};
			bucketsize[digit] = bsum;
			bsum += size;
		}
		for (size_t i=0; i < n; ++i) {
			const size_t pos = bucketsize[(keys[i] << shift) >> 48]++;
			next_strings[pos] = strings[i];
			next_keys[pos] = keys[i];
		}
		memset(&bucketsize[lo], 0, (hi-lo+1)*sizeof(size_t));
		unsigned child_used = used+2;
		if (child_used == 8) {
			ce9_refill_next(next_strings, next_keys, n, depth+2);
			child_used = 0;
		}
		bsum = 0;
		for (size_t b=0; b < nbuckets; ++b) {
			const bucket& B = buckets[b];
			if (B.digit & 0xFF)
				msd_CE9_(next_strings+bsum, next_keys+bsum, B.size,
					depth+2, child_used, strings+bsum, keys+bsum, !in_scratch);
			else if (!in_scratch)
				memcpy(output+bsum, next_strings+bsum, B.size*sizeof(*strings));
			bsum += B.size;
		}
		free(buckets);
		return;
	}
}
msd_CE9_scratch::~msd_CE9_scratch()
{
	free(keys_);
	free(tmp_strings_);
	free(tmp_keys_);
}

void
msd_CE9_scratch::reserve(size_t n)
{
	if (n <= capacity_) return;
	free(keys_);
	free(tmp_strings_);
	free(tmp_keys_);
	keys_ = (uint64_t*) malloc(n*sizeof(uint64_t));
	if (!keys_) abort();
	tmp_strings_ = (unsigned char**) malloc(n*sizeof(unsigned char*));
	if (!tmp_strings_) abort();
	tmp_keys_ = (uint64_t*) malloc(n*sizeof(uint64_t));
	if (!tmp_keys_) abort();
	capacity_ = n;
}

uint64_t*
msd_CE9_scratch::keys(size_t n)
{
	reserve(n);
	return keys_;
}

void
msd_CE9_sort_from(unsigned char** strings, size_t n, size_t depth,
		msd_CE9_scratch& scratch)
{
	if (n < CE9_LEAF) {
		ce9_leaf_fresh(strings, n, depth);
		return;
	}
	scratch.reserve(n);
	msd_CE9_(strings, scratch.keys_, n, depth, 8, scratch.tmp_strings_,
			scratch.tmp_keys_, false);
}

void
msd_CE9_sort_cached(unsigned char** strings, size_t n, size_t depth,
		unsigned used, msd_CE9_scratch& scratch)
{
	assert(used < 8);
	if (n < 2) return;
	scratch.reserve(n);
	msd_CE9_(strings, scratch.keys_, n, depth, used, scratch.tmp_strings_,
			scratch.tmp_keys_, false);
}

void msd_CE9(unsigned char** strings, size_t n)
{
	msd_CE9_scratch scratch;
	msd_CE9_sort_from(strings, n, 0, scratch);
}
ROUTINE_REGISTER_SINGLECORE_STABLE(msd_CE9,
	"CE9: cached 8-byte keys+prefix skipping+prefetch+rank sort leaves (LLM generated)")
