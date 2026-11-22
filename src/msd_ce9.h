// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef MSD_CE9_H
#define MSD_CE9_H

/*
 * msd_CE9 for routines that sort many subinputs, such as the buckets of a
 * burst trie. The subinputs can start at any depth, and can come with their
 * cached keys.
 */

#include <cstddef>
#include <cstdint>
#include <cstring>

/* Returns the 8 bytes starting at p in big-endian order, so that integer
 * comparison matches byte order, with the bytes after the terminating NUL
 * cleared. Reads up to 7 bytes past the NUL, but never across a page
 * boundary, so the read cannot fault. */
static inline uint64_t
ce9_load_key(const unsigned char *p)
{
	uint64_t raw;
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	if (__builtin_expect(((uintptr_t)p & 4095) <= 4096 - 8, 1)) {
		memcpy(&raw, p, 8);
		const uint64_t zero = (raw - 0x0101010101010101ULL) & ~raw
			& 0x8080808080808080ULL;
		if (zero) {
			const unsigned len = __builtin_ctzll(zero) >> 3;
			raw &= len ? ~0ULL >> (64 - 8 * len) : 0;
		}
		return __builtin_bswap64(raw);
	}
#endif
	raw = 0;
	for (unsigned i = 0; i < 8 && p[i]; ++i)
		raw |= uint64_t(p[i]) << (56 - 8 * i);
	return raw;
}

/* Memory that msd_CE9 reuses across calls. */
class msd_CE9_scratch
{
public:
	msd_CE9_scratch() = default;
	~msd_CE9_scratch();
	msd_CE9_scratch(const msd_CE9_scratch&) = delete;
	msd_CE9_scratch& operator=(const msd_CE9_scratch&) = delete;

	/* Returns room for the keys of n strings, for msd_CE9_sort_cached().
	 * The previous contents are lost if the room has to grow. */
	uint64_t* keys(size_t n);

private:
	friend void msd_CE9_sort_from(unsigned char**, size_t, size_t,
			msd_CE9_scratch&);
	friend void msd_CE9_sort_cached(unsigned char**, size_t, size_t,
			unsigned, msd_CE9_scratch&);
	void reserve(size_t n);

	uint64_t* keys_ = nullptr;
	unsigned char** tmp_strings_ = nullptr;
	uint64_t* tmp_keys_ = nullptr;
	size_t capacity_ = 0;
};

/* Sorts n strings that share their first `depth` bytes. */
void msd_CE9_sort_from(unsigned char** strings, size_t n, size_t depth,
		msd_CE9_scratch& scratch);

/* Like msd_CE9_sort_from(), but scratch.keys(n)[i] already holds
 * ce9_load_key(strings[i] + depth - used): the first `used` bytes of each
 * key, 0 <= used < 8, are part of the shared prefix. */
void msd_CE9_sort_cached(unsigned char** strings, size_t n, size_t depth,
		unsigned used, msd_CE9_scratch& scratch);

#endif /* MSD_CE9_H */
