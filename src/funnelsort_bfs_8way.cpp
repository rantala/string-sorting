// SPDX-License-Identifier: MIT
// Copyright 2008 by Tommi Rantala <tt.rantala@gmail.com>

#include "funnelsort_impl.h"

template <> void funnelsort<4, buffer_layout_bfs>(unsigned char** strings,
	size_t n, unsigned char** tmp) { mergesort_4way(strings, n, tmp); }

template void funnelsort<8, buffer_layout_bfs>(
		unsigned char**, size_t, unsigned char**);

void funnelsort_8way_bfs(unsigned char** strings, size_t n)
{ funnelsort_Kway<8, buffer_layout_bfs>(strings, n); }

ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_8way_bfs,
		"funnelsort_8way_bfs")
