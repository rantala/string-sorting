// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

/*
 * Burstsort3 builds a burst trie like burstsort, and sorts the buckets with
 * msd_CE9:
 *
 *   - A trie node has 256 slots. A slot holds either a child node, tagged in
 *     the lowest pointer bit, or a bucket whose size and capacity are stored
 *     in the slot. Walking the trie takes one load per level.
 *   - Buckets burst beyond 32768 strings. msd_CE9 sorts them from the first
 *     byte after the trie path.
 *   - The _keys variants also store 8 bytes of each string in the bucket,
 *     loaded while the string is in cache during insertion. Bursts and
 *     msd_CE9 use them instead of reading the strings again.
 *   - The _sampling variants first build the trie from every 64th string with
 *     a 64 times smaller burst threshold, then insert all strings into the
 *     emptied buckets, so that bursts move fewer strings.
 */

#include "routine.h"
#include "msd_ce9.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <type_traits>

namespace {

constexpr uint32_t BURST_THRESHOLD = 32768;
constexpr size_t SAMPLE_STEP = 64;
constexpr size_t SAMPLE_MAX_NODES = 4096; // 16 MiB of nodes

// A bucket entry of the _keys variants.
struct KeyedString {
	uint64_t key;
	unsigned char* str;
};

// A trie slot: empty if p == 0, a child node if the lowest bit of p is set,
// otherwise a bucket of `size` entries at p, with room for 1 << cap_log.
// In KeyedString buckets, each key holds 8 bytes of its string, starting
// `used` bytes before the first byte after the trie path.
struct Slot {
	uintptr_t p;
	uint32_t size;
	uint8_t cap_log;
	uint8_t used;
};

struct Node {
	Slot slot[256];
};

inline bool is_node(const Slot& s) { return s.p & 1; }
inline Node* node_of(const Slot& s) { return reinterpret_cast<Node*>(s.p - 1); }

template <typename Entry>
class BurstTrie
{
public:
	static constexpr bool keyed = std::is_same<Entry, KeyedString>::value;

	BurstTrie() : root_(new_node()) {}
	~BurstTrie() { if (root_) destroy(root_); }
	BurstTrie(const BurstTrie&) = delete;
	BurstTrie& operator=(const BurstTrie&) = delete;

	void set_limits(uint32_t threshold, size_t max_nodes)
	{
		threshold_ = threshold;
		max_nodes_ = max_nodes;
	}

	void
	insert(unsigned char* str)
	{
		// depth is the index of the byte that selects the slot.
		size_t depth = 0;
		Slot* s = &root_->slot[str[0]];
		while (is_node(*s)) {
			++depth;
			s = &node_of(*s)->slot[str[depth]];
		}
		const bool ended = !str[depth];
		if constexpr (keyed)
			push(*s, Entry{ended ? 0 : ce9_load_key(str+depth+1-s->used), str});
		else
			push(*s, str);
		if (!ended && s->size > threshold_ && nodes_ < max_nodes_)
			burst(*s, depth);
	}

	// Empties every bucket, keeping the nodes.
	void clear_buckets() { clear_buckets(root_); }

	// Writes the sorted strings to dst, and frees the trie.
	void
	output(unsigned char** dst)
	{
		output(root_, dst, 0);
		root_ = nullptr;
	}

private:
	Node*
	new_node()
	{
		Node* node = static_cast<Node*>(calloc(1, sizeof(Node)));
		if (!node) abort();
		++nodes_;
		return node;
	}

	static Entry* entries(const Slot& s) { return reinterpret_cast<Entry*>(s.p); }

	static void
	push(Slot& s, const Entry& e)
	{
		if (!s.p || s.size == (size_t(1) << s.cap_log)) {
			if (s.size == UINT32_MAX) abort();
			const uint8_t cap_log = s.p ? s.cap_log + 1 : 4;
			void* p = realloc(entries(s), sizeof(Entry) << cap_log);
			if (!p) abort();
			s.p = reinterpret_cast<uintptr_t>(p);
			s.cap_log = cap_log;
		}
		entries(s)[s.size++] = e;
	}

	// Replaces the bucket in s by a node that selects on the byte at depth+1.
	void
	burst(Slot& s, size_t depth)
	{
		Node* node = new_node();
		Entry* e = entries(s);
		const uint32_t n = s.size;
		if constexpr (keyed) {
			const unsigned shift = 8*s.used;
			const bool reload = s.used == 7;
			for (Slot& child : node->slot)
				child.used = reload ? 0 : s.used+1;
			for (uint32_t i=0; i < n; ++i) {
				KeyedString x = e[i];
				const unsigned c = (x.key << shift) >> 56;
				if (reload && c)
					x.key = ce9_load_key(x.str+depth+2);
				push(node->slot[c], x);
			}
		} else {
			// Read the bytes in batches to overlap the cache misses.
			uint32_t i = 0;
			for (; i+64 <= n; i += 64) {
				unsigned char c[64];
				for (unsigned j=0; j < 64; ++j)
					c[j] = e[i+j][depth+1];
				for (unsigned j=0; j < 64; ++j)
					push(node->slot[c[j]], e[i+j]);
			}
			for (; i < n; ++i)
				push(node->slot[e[i][depth+1]], e[i]);
		}
		free(e);
		s.p = reinterpret_cast<uintptr_t>(node) | 1;
		s.size = 0;
		s.cap_log = 0;
	}

	static void
	clear_buckets(Node* node)
	{
		for (Slot& s : node->slot) {
			if (is_node(s)) {
				clear_buckets(node_of(s));
			} else if (s.p) {
				free(entries(s));
				s.p = 0;
				s.size = 0;
				s.cap_log = 0;
			}
		}
	}

	// The strings below node share their first `depth` bytes.
	unsigned char**
	output(Node* node, unsigned char** dst, size_t depth)
	{
		for (unsigned c=0; c < 256; ++c) {
			Slot& s = node->slot[c];
			if (is_node(s)) {
				dst = output(node_of(s), dst, depth+1);
				continue;
			}
			if (!s.p) continue;
			const Entry* e = entries(s);
			const uint32_t n = s.size;
			if constexpr (keyed) {
				if (c) {
					uint64_t* keys = scratch_.keys(n);
					for (uint32_t i=0; i < n; ++i) {
						dst[i] = e[i].str;
						keys[i] = e[i].key;
					}
					msd_CE9_sort_cached(dst, n, depth+1, s.used,
							scratch_);
				} else {
					for (uint32_t i=0; i < n; ++i)
						dst[i] = e[i].str;
				}
			} else {
				memcpy(dst, e, n*sizeof(*dst));
				if (c) msd_CE9_sort_from(dst, n, depth+1, scratch_);
			}
			dst += n;
			free(entries(s));
		}
		free(node);
		return dst;
	}

	static void
	destroy(Node* node)
	{
		for (Slot& s : node->slot) {
			if (is_node(s)) destroy(node_of(s));
			else free(entries(s));
		}
		free(node);
	}

	Node* root_;
	size_t nodes_ = 0;
	size_t max_nodes_ = SIZE_MAX;
	uint32_t threshold_ = BURST_THRESHOLD;
	msd_CE9_scratch scratch_;
};

template <typename Entry, bool Sampling>
void
burst_sort(unsigned char** strings, size_t n)
{
	if (n == 0) return;
	BurstTrie<Entry> trie;
	if (Sampling) {
		trie.set_limits(BURST_THRESHOLD/SAMPLE_STEP, SAMPLE_MAX_NODES);
		for (size_t i=0; i < n; i += SAMPLE_STEP)
			trie.insert(strings[i]);
		trie.clear_buckets();
		trie.set_limits(BURST_THRESHOLD, SIZE_MAX);
	}
	for (size_t i=0; i < n; ++i)
		trie.insert(strings[i]);
	trie.output(strings);
}

} // namespace

void burstsort3(unsigned char** strings, size_t n)
{ burst_sort<unsigned char*, false>(strings, n); }
void burstsort3_keys(unsigned char** strings, size_t n)
{ burst_sort<KeyedString, false>(strings, n); }
void burstsort3_sampling(unsigned char** strings, size_t n)
{ burst_sort<unsigned char*, true>(strings, n); }
void burstsort3_keys_sampling(unsigned char** strings, size_t n)
{ burst_sort<KeyedString, true>(strings, n); }

ROUTINE_REGISTER_SINGLECORE_STABLE(burstsort3,
	"burstsort3: tagged-slot burst trie, buckets sorted with msd_CE9 (LLM generated)")
ROUTINE_REGISTER_SINGLECORE_STABLE(burstsort3_keys,
	"burstsort3 with 8 cached string bytes per bucket entry (LLM generated)")
ROUTINE_REGISTER_SINGLECORE_STABLE(burstsort3_sampling,
	"burstsort3 with the trie built from a sample first (LLM generated)")
ROUTINE_REGISTER_SINGLECORE_STABLE(burstsort3_keys_sampling,
	"burstsort3 with cached string bytes and sampling (LLM generated)")
