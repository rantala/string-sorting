// SPDX-License-Identifier: MIT
// Copyright 2007-2008 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef INSERTION_SORT_H
#define INSERTION_SORT_H

#include <cstddef>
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

#endif //INSERTION_SORT_H
