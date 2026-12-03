// SPDX-License-Identifier: MIT
// Copyright 2008 by Tommi Rantala <tt.rantala@gmail.com>

#include "funnelsort_impl.h"

template void funnelsort<128, buffer_layout_bfs>(
		unsigned char**, size_t, unsigned char**);

void funnelsort_128way_bfs(unsigned char** strings, size_t n)
{ funnelsort_Kway<128, buffer_layout_bfs>(strings, n); }

ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_128way_bfs,
		"funnelsort_128way_bfs")
