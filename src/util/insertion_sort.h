// SPDX-License-Identifier: MIT
// Copyright 2007-2008 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef INSERTION_SORT_H
#define INSERTION_SORT_H

#include <cstddef>
#include <cstring>
#include "get_char.h"

static inline void
insertion_sort(unsigned char** strings, int n, size_t depth)
{
	if (n <= 1) return;
	for (unsigned char** i = strings + 1; --n > 0; ++i) {
		unsigned char** j = i;
		unsigned char* tmp = *i;
		while (j > strings) {
			unsigned char* s = *(j-1)+depth;
			unsigned char* t = tmp+depth;
			while (*s == *t and not is_end(*s)) {
				++s;
				++t;
			}
			if (*s <= *t) break;
			*j = *(j-1);
			--j;
		}
		*j = tmp;
	}
}

// An early mismatch is cheap to resolve inline. Calling strcmp for every
// comparison would also pay for the call, return and page-boundary checks.
// Merge and funnel sort leaves start at depth zero, so they can also encounter
// long common prefixes. After eight equal non-NUL bytes, libc can amortize
// that overhead by testing a vector at a time for a mismatch or NUL. For
// example, x86-64 glibc selects an SSE2, AVX2 or EVEX implementation at
// runtime to match the CPU. Radix and multikey leaves have already skipped
// known prefix bytes and use the scalar insertion_sort above.
static inline bool
insertion_sort_greater(const unsigned char* s, const unsigned char* t)
{
	for (unsigned k = 0; k < 8; ++k) {
		if (s[k] != t[k]) return s[k] > t[k];
		if (!t[k]) return false;
	}
	return std::strcmp(reinterpret_cast<const char*>(s + 8),
	                   reinterpret_cast<const char*>(t + 8)) > 0;
}

static inline void
insertion_sort_strcmp(unsigned char** strings, int n)
{
	if (n <= 1) return;
	for (unsigned char** i = strings + 1; --n > 0; ++i) {
		unsigned char* tmp = *i;
		unsigned char** j = i;
		while (j > strings && insertion_sort_greater(*(j - 1), tmp)) {
			*j = *(j - 1);
			--j;
		}
		*j = tmp;
	}
}

#endif //INSERTION_SORT_H
