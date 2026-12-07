// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#include "funnelsort_impl.h"

static void funnelsort_16way_bfs_batched(unsigned char** strings, size_t n)
{ funnelsort_Kway<16, buffer_layout_bfs, true>(strings, n); }
ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_16way_bfs_batched,
	"16-way BFS funnelsort with batched buffer merges (LLM generated)")

static void funnelsort_64way_dfs_batched(unsigned char** strings, size_t n)
{ funnelsort_Kway<64, buffer_layout_dfs, true>(strings, n); }
ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_64way_dfs_batched,
	"64-way DFS funnelsort with batched buffer merges (LLM generated)")
