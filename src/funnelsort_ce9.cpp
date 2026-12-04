// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#include "funnelsort_impl.h"
#include "msd_ce9.h"
#include <cstring>
#include <memory>

namespace {

// A partial common prefix suffices. Bound the probe when the first and last
// strings happen to match much farther than the rest of the input.
size_t shared_prefix_to_skip(unsigned char** strings, size_t n)
{
	constexpr size_t min_skip = 16;
	constexpr size_t probe_limit = 4096;
	const unsigned char* first = strings[0];
	const unsigned char* last = strings[n - 1];
	size_t depth = 0;
	while (depth < probe_limit && first[depth] && first[depth] == last[depth])
		++depth;
	for (size_t j = 1; j + 1 < n; ++j) {
		if (depth < min_skip) return 0;
		const unsigned char* s = strings[j];
		depth = strnlen(reinterpret_cast<const char*>(s), depth);
		if (std::memcmp(first, s, depth)) {
			size_t i = 0;
			while (first[i] == s[i]) ++i;
			depth = i;
		}
	}
	return depth >= min_skip ? depth : 0;
}

// Sort contiguous runs so taking from the left on ties preserves input order.
// Release the radix scratch before allocating the full-size merge destination.
template <size_t K>
bool prepare_streams(unsigned char** strings, size_t n, size_t depth,
                     std::array<Stream, K>& streams)
{
	msd_CE9_scratch scratch;
	const size_t run = n / K;
	const size_t extra = n % K;
	size_t pos = 0;
	bool ordered = true;
	for (size_t i = 0; i < K; ++i) {
		const size_t len = run + (i < extra);
		streams[i] = {strings + pos, len};
		msd_CE9_sort_from(strings + pos, len, depth, scratch);
		if (pos && ordered)
			ordered = cmp(strings[pos - 1] + depth, strings[pos] + depth) <= 0;
		pos += len;
	}
	return ordered;
}

template <unsigned K, template <unsigned, unsigned> class Layout>
void sort_ce9_streams(unsigned char** strings, size_t n)
{
	if (n < 32) {
		insertion_sort_strcmp(strings, n);
		return;
	}
	if (n / K < 32) {
		msd_CE9_scratch scratch;
		msd_CE9_sort_from(strings, n, 0, scratch);
		return;
	}
	std::array<Stream, K> streams;
	const size_t depth = shared_prefix_to_skip(strings, n);
	if (prepare_streams(strings, n, depth, streams)) return;

	std::unique_ptr<unsigned char*[]> result(new unsigned char*[n]);
	if (depth) {
		for (size_t i = 0; i < n; ++i) strings[i] += depth;
	}

	std::array<unsigned char*, buffer_total_size<K>::value> buffers;
	std::array<size_t, K> counts{};
	fill_root<K, Layout>(streams, result.get(), buffers.data(), counts);
	if (depth) {
		for (size_t i = 0; i < n; ++i) strings[i] = result[i] - depth;
	} else {
		std::memcpy(strings, result.get(), n * sizeof(*strings));
	}
}

} // namespace

#define REGISTER_CE9_FUNNEL(K, layout) \
static void funnelsort_##K##way_##layout##_ce9(unsigned char** strings, size_t n) \
{ sort_ce9_streams<K, buffer_layout_##layout>(strings, n); } \
ROUTINE_REGISTER_SINGLECORE_STABLE(funnelsort_##K##way_##layout##_ce9, \
	#K "-way " #layout " funnel merger with CE9-sorted streams (LLM generated)")

REGISTER_CE9_FUNNEL(16, bfs)
REGISTER_CE9_FUNNEL(16, dfs)
REGISTER_CE9_FUNNEL(64, bfs)
REGISTER_CE9_FUNNEL(64, dfs)
