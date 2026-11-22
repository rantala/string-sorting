// SPDX-License-Identifier: MIT
// Copyright 2008 by Tommi Rantala <tt.rantala@gmail.com>

#include "funnelsort_impl.h"

template void funnelsort<64, buffer_layout_dfs>(
		unsigned char**, size_t, unsigned char**);

void funnelsort_64way_dfs(unsigned char** strings, size_t n)
{ funnelsort_Kway<64, buffer_layout_dfs>(strings, n); }

ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_64way_dfs,
		"funnelsort_64way_dfs")
