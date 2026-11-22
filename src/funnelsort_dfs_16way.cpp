// SPDX-License-Identifier: MIT
// Copyright 2008 by Tommi Rantala <tt.rantala@gmail.com>

#include "funnelsort_impl.h"

template void funnelsort<16, buffer_layout_dfs>(
		unsigned char**, size_t, unsigned char**);

void funnelsort_16way_dfs(unsigned char** strings, size_t n)
{ funnelsort_Kway<16, buffer_layout_dfs>(strings, n); }

ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_16way_dfs,
		"funnelsort_16way_dfs")
