// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>
#ifndef UTIL_PARALLEL_SORT_H
#define UTIL_PARALLEL_SORT_H

#include <algorithm>
#include <cstddef>
#include <omp.h>

// Inputs up to this many strings are sorted without opening a parallel
// region, and no task is cut smaller. Medians for mergesort_lcp_2way_parallel
// on prefixes of the urls input, minimum 1,024 against 4,096, on a Ryzen AI 7
// PRO 350 with 4 threads on the Zen 5 cores or 16 on all CPUs:
// - Starting a team costs about 2 ms at 4 threads and 10 ms at 16. As the
//   only sort in a process, 3,072 strings took 2.1 against 0.38 ms at 4
//   threads and 9.7 against 0.51 ms at 16.
// - With the team already running, the lower minimum was faster: 4,096
//   strings took 0.06 against 0.24 ms at 4 threads and 0.10 against 0.24 ms
//   at 16.
// - On the 100 MiB urls and kmer inputs, values from 1,024 to 16,384 made no
//   consistent difference: n / threads / 8 is 16,077 or more there.
// 4,096 is a compromise between the first two cases, not a measured optimum.
constexpr std::size_t sort_task_min = 4096;

// Called inside the team, so a runtime-limited team gets the same grain
// size as one explicitly requested with that many threads.
inline std::size_t sort_task_cutoff(std::size_t n)
{
	const int threads = omp_get_num_threads();
	// Round up so an uneven split does not create another level of tasks.
	return threads == 1 || n == 0 ? n : std::max(sort_task_min, 1 + (n - 1) / threads / 8);
}

#endif
