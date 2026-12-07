// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

/*
 * Burstsort3 builds a burst trie like burstsort, and sorts the buckets with
 * msd_CE9:
 *
 *   - A trie node has 256 slots. A slot holds either a child node, tagged in
 *     the lowest two pointer bits (1 for a normal node, 3 for a path-
 *     compressed node that skips a shared prefix), or a bucket whose size and
 *     capacity are stored in the slot. Walking uncompressed nodes takes one
 *     load per level.
 *   - Buckets burst at 32768 strings. When all strings in a bucket share a
 *     prefix, burst() finds the full shared prefix in one pass and creates a
 *     single path-compressed node that partitions on the distinguishing byte.
 *     msd_CE9 sorts the resulting buckets from the first byte after the trie
 *     path.
 *   - The _keys variants also store 8 bytes of each string in the bucket,
 *     loaded while the string is in cache during insertion. Bursts and
 *     msd_CE9 use them instead of reading the strings again.
 *   - The _sampling variants first build the trie from every 65th string with
 *     a 65 times smaller burst threshold, then insert all strings into the
 *     emptied buckets, so that bursts move fewer strings.
 */

#include "routine.h"
#include "msd_ce9.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <type_traits>

namespace {

constexpr uint32_t BURST_THRESHOLD = 32768;
constexpr size_t SAMPLE_STRIDE = 65; // odd stride avoids power-of-2 aliasing
constexpr size_t SAMPLE_MAX_NODES = 4096; // ~16 MiB of nodes
constexpr uint32_t BURST_PREFETCH = 64;
constexpr size_t PREFIX_SIMD_MIN = 96;

// A bucket entry of the _keys variants.
struct KeyedString {
	uint64_t key;
	unsigned char* str;
};

// A trie slot: empty if p == 0, an uncompressed child node if (p & 3) == 1,
// a path-compressed child node if (p & 3) == 3, otherwise a bucket of `size`
// entries at p with room for 1 << cap_log.
// In KeyedString buckets at trie level `depth`, each key holds 8 bytes of its
// string, starting at `(depth & ~7) + 1` (i.e. `depth & 7` bytes before the
// first byte after the trie path).
struct Slot {
	uintptr_t p;
	uint32_t size;
	uint8_t cap_log;
};

struct Node {
	Slot slot[256];
};

struct PrefixNode {
	Node base;
	const unsigned char* prefix;
	size_t prefix_len;
};

inline bool is_node(const Slot& s) { return s.p & 1; }
inline bool is_compressed(const Slot& s) { return (s.p & 3) == 3; }
inline Node* node_of(const Slot& s) { return reinterpret_cast<Node*>(s.p & ~uintptr_t(3)); }
inline PrefixNode* prefix_node_of(const Slot& s)
{ return reinterpret_cast<PrefixNode*>(s.p & ~uintptr_t(3)); }

inline uint8_t
cap_log_for(uint32_t n)
{
	if (n <= 16) return 4;
	return uint8_t(32 - __builtin_clz(n - 1));
}

// Returns the length (up to `limit`) of the longest common prefix of a and b
// consisting only of non-zero bytes. Never reads past the terminating NUL of
// either string.
inline size_t
lcp_nonzero(const unsigned char* a, const unsigned char* b, size_t limit)
{
	size_t m = 0;
	while (m < limit && a[m] && a[m] == b[m])
		++m;
	return m;
}

// Skip complete matching windows. On a mismatch the caller finds the exact
// byte in the last window. Bound the probe since s may terminate early.
[[gnu::noinline]] size_t
skip_equal_windows(const unsigned char* s, const unsigned char* pfx, size_t skip)
{
	size_t m = 0;
	do {
		const size_t window = std::min<size_t>(skip - m, 256);
		const auto* nul = static_cast<const unsigned char*>(
			std::memchr(s + m, 0, window));
		const size_t n = nul ? size_t(nul - (s + m)) : window;
		if (std::memcmp(s + m, pfx + m, n)) break;
		m += n;
		if (nul) break;
	} while (skip - m >= PREFIX_SIMD_MIN);
	return m;
}

// Matches s against pfx[0..skip-1], where pfx[0..skip-1] contains no NUL bytes.
// Returns the first mismatching offset, or skip if all bytes match. Never reads
// past the terminating NUL of s.
inline size_t
match_prefix(const unsigned char* s, const unsigned char* pfx, size_t skip)
{
	size_t m = skip >= PREFIX_SIMD_MIN ? skip_equal_windows(s, pfx, skip) : 0;
	for (; m + 4 <= skip; m += 4) {
		if (s[m] != pfx[m]) return m;
		if (s[m + 1] != pfx[m + 1]) return m + 1;
		if (s[m + 2] != pfx[m + 2]) return m + 2;
		if (s[m + 3] != pfx[m + 3]) return m + 3;
	}
	while (m < skip && s[m] == pfx[m])
		++m;
	return m;
}

template <typename Entry>
class BurstTrie
{
public:
	static constexpr bool keyed = std::is_same<Entry, KeyedString>::value;

	BurstTrie() { root_ = new_node(); }
	~BurstTrie()
	{
		if (root_) destroy(root_);
		free(oracle_);
	}
	BurstTrie(const BurstTrie&) = delete;
	BurstTrie& operator=(const BurstTrie&) = delete;

	void set_limits(uint32_t threshold, size_t max_nodes)
	{
		threshold_ = threshold;
		max_nodes_ = max_nodes;
	}

	size_t nodes() const { return nodes_; }

	inline void
	insert(unsigned char* str)
	{
		// depth is the index of the byte that selects the slot.
		size_t depth = 0;
		Slot* s = &root_->slot[str[0]];
		if (__builtin_expect(!has_compressed_, 1)) {
			while (is_node(*s)) {
				++depth;
				s = &reinterpret_cast<Node*>(s->p - 1)->slot[str[depth]];
			}
		} else {
			while (is_node(*s)) {
				if (is_compressed(*s)) {
					PrefixNode* pnode = prefix_node_of(*s);
					const size_t skip = pnode->prefix_len;
					const size_t m = match_prefix(str + depth + 1,
						pnode->prefix, skip);
					if (__builtin_expect(m < skip, 0)) {
						split_edge(*s, pnode, m);
						depth += m + 1;
						s = &node_of(*s)->slot[str[depth]];
						break;
					}
					depth += skip + 1;
					s = &pnode->base.slot[str[depth]];
					continue;
				}
				++depth;
				s = &reinterpret_cast<Node*>(s->p - 1)->slot[str[depth]];
			}
		}
		if (__builtin_expect(str[depth] && s->size >= threshold_
				&& nodes_ < max_nodes_, 0)) {
			burst_and_descend(s, depth, str);
		}
		const bool ended = !str[depth];
		if constexpr (keyed) {
			const uint64_t key = ended ? 0
				: ce9_load_key(str + (depth & ~size_t(7)) + 1);
			push(*s, Entry{key, str});
		} else {
			push(*s, str);
		}
	}

	// Empties every bucket, keeping the nodes.
	void
	clear_buckets()
	{
		size_t sp = 0, cap = 64;
		Node** stack = static_cast<Node**>(malloc(cap * sizeof(Node*)));
		if (!stack) abort();
		stack[sp++] = root_;
		while (sp) {
			Node* node = stack[--sp];
			for (Slot& s : node->slot) {
				if (is_node(s)) {
					if (sp == cap) {
						if (cap > SIZE_MAX / (2 * sizeof(Node*))) abort();
						cap *= 2;
						Node** p = static_cast<Node**>(
							realloc(stack, cap * sizeof(Node*)));
						if (!p) abort();
						stack = p;
					}
					stack[sp++] = node_of(s);
				} else if (s.p) {
					free(entries(s));
					s.p = 0;
					s.size = 0;
					s.cap_log = 0;
				}
			}
		}
		free(stack);
	}

	// Writes the sorted strings to dst, and frees the trie.
	void
	output(unsigned char** dst)
	{
		if (!root_) return;
		free(oracle_);
		oracle_ = nullptr;
		oracle_cap_ = 0;

		struct Frame {
			Node* node;
			size_t depth;
			unsigned c;
		};
		size_t sp = 0, cap = 64;
		Frame* stack = static_cast<Frame*>(malloc(cap * sizeof(Frame)));
		if (!stack) abort();
		stack[sp++] = {root_, 0, 0};
		root_ = nullptr;

		while (sp) {
			Frame& f = stack[sp - 1];
			if (f.c == 256) {
				free(f.node);
				--sp;
				continue;
			}
			const unsigned c = f.c++;
			Slot& s = f.node->slot[c];
			if (is_node(s)) {
				Node* child = node_of(s);
				const size_t skip = is_compressed(s)
					? prefix_node_of(s)->prefix_len : 0;
				const size_t child_depth = f.depth + 1 + skip;
				if (sp == cap) {
					if (cap > SIZE_MAX / (2 * sizeof(Frame))) abort();
					cap *= 2;
					Frame* p = static_cast<Frame*>(
						realloc(stack, cap * sizeof(Frame)));
					if (!p) abort();
					stack = p;
				}
				stack[sp++] = {child, child_depth, 0};
				continue;
			}
			if (!s.p) continue;
			Entry* e = entries(s);
			const uint32_t n = s.size;
			const size_t depth = f.depth;
			const unsigned used = depth & 7;
			if constexpr (keyed) {
				if (c && n > 1) {
					uint64_t* keys = scratch_.keys(n);
					for (uint32_t i = 0; i < n; ++i) {
						dst[i] = e[i].str;
						keys[i] = e[i].key;
					}
					free(e);
					msd_CE9_sort_cached(dst, n, depth + 1, used,
							scratch_);
				} else {
					for (uint32_t i = 0; i < n; ++i)
						dst[i] = e[i].str;
					free(e);
				}
			} else {
				memcpy(dst, e, n * sizeof(*dst));
				free(e);
				if (c && n > 1)
					msd_CE9_sort_from(dst, n, depth + 1, scratch_);
			}
			dst += n;
		}
		free(stack);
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

	PrefixNode*
	new_prefix_node(const unsigned char* prefix, size_t prefix_len)
	{
		PrefixNode* node = static_cast<PrefixNode*>(calloc(1, sizeof(PrefixNode)));
		if (!node) abort();
		node->prefix = prefix;
		node->prefix_len = prefix_len;
		has_compressed_ = true;
		++nodes_;
		return node;
	}

	unsigned char*
	oracle_buf(uint32_t n)
	{
		if (n > oracle_cap_) {
			free(oracle_);
			oracle_ = static_cast<unsigned char*>(malloc(n));
			if (!oracle_) abort();
			oracle_cap_ = n;
		}
		return oracle_;
	}

	static const unsigned char* str_of(unsigned char* s) { return s; }
	static const unsigned char* str_of(const KeyedString& x) { return x.str; }

	// Returns the longest non-zero prefix shared by all n entries starting at
	// `start`, probing in bounded windows so a long match in e[0], e[1] cannot
	// scan megabytes before checking e[2..n-1].
	static size_t
	shared_prefix_from(const Entry* e, uint32_t n, size_t start)
	{
		size_t total = 0;
		size_t window = 64;
		for (;;) {
			const size_t pos = start + total;
			const unsigned char* ref = str_of(e[0]) + pos;
			size_t w = lcp_nonzero(ref, str_of(e[1]) + pos, window);
			if (!w)
				return total;
			uint32_t i = 2;
			for (; w && i + BURST_PREFETCH < n; ++i) {
				__builtin_prefetch(str_of(e[i + BURST_PREFETCH]) + pos);
				w = match_prefix(str_of(e[i]) + pos, ref, w);
			}
			for (; w && i < n; ++i)
				w = match_prefix(str_of(e[i]) + pos, ref, w);
			total += w;
			if (w < window)
				return total;
			if (window < 4096)
				window *= 2;
		}
	}

	static Entry* entries(const Slot& s) { return reinterpret_cast<Entry*>(s.p); }

	static size_t
	bucket_bytes(uint8_t cap_log)
	{
		if (cap_log >= sizeof(size_t) * 8 || sizeof(Entry) > (SIZE_MAX >> cap_log))
			abort();
		return sizeof(Entry) << cap_log;
	}

	static Entry*
	new_bucket(uint8_t cap_log)
	{
		void* p = malloc(bucket_bytes(cap_log));
		if (!p) abort();
		return static_cast<Entry*>(p);
	}

	static void
	push(Slot& s, const Entry& e)
	{
		if (s.size == UINT32_MAX) abort();
		if (!s.p || s.size == (size_t(1) << s.cap_log)) {
			const uint8_t cap_log = s.p ? s.cap_log + 1 : 4;
			void* p = realloc(entries(s), bucket_bytes(cap_log));
			if (!p) abort();
			s.p = reinterpret_cast<uintptr_t>(p);
			s.cap_log = cap_log;
		}
		entries(s)[s.size++] = e;
	}

	static void
	alloc_children(Node* node, const uint32_t* count, unsigned lo, unsigned hi)
	{
		for (unsigned c = lo; c <= hi; ++c) {
			if (!count[c]) continue;
			const uint8_t cap_log = cap_log_for(count[c]);
			node->slot[c].p = reinterpret_cast<uintptr_t>(new_bucket(cap_log));
			node->slot[c].cap_log = cap_log;
		}
	}

	static void
	move_to_nul_child(Slot& s, Node* node, uintptr_t tag)
	{
		Slot& child = node->slot[0];
		child.p = s.p;
		child.size = s.size;
		child.cap_log = s.cap_log;
		s.p = reinterpret_cast<uintptr_t>(node) | tag;
		s.size = 0;
		s.cap_log = 0;
	}

	// Splits a compressed edge into `node` at mismatch offset m < node->prefix_len.
	[[gnu::noinline]] void
	split_edge(Slot& s, PrefixNode* node, size_t m)
	{
		const unsigned old_c = node->prefix[m];
		const size_t rem = node->prefix_len - (m + 1);
		Node* mid = m ? &new_prefix_node(node->prefix, m)->base : new_node();
		if (rem) {
			node->prefix += m + 1;
			node->prefix_len = rem;
			mid->slot[old_c].p = reinterpret_cast<uintptr_t>(node) | 3;
		} else {
			node->prefix = nullptr;
			node->prefix_len = 0;
			mid->slot[old_c].p = reinterpret_cast<uintptr_t>(node) | 1;
		}
		s.p = reinterpret_cast<uintptr_t>(mid) | (m ? 3 : 1);
	}

	[[gnu::noinline]] void
	burst_and_descend(Slot*& s, size_t& depth, unsigned char* str)
	{
		burst(*s, depth);
		if (is_compressed(*s)) {
			PrefixNode* pnode = prefix_node_of(*s);
			const size_t skip = pnode->prefix_len;
			const size_t m = match_prefix(str + depth + 1, pnode->prefix, skip);
			if (m < skip) {
				split_edge(*s, pnode, m);
				depth += m + 1;
				s = &node_of(*s)->slot[str[depth]];
			} else {
				depth += skip + 1;
				s = &pnode->base.slot[str[depth]];
			}
		} else {
			++depth;
			s = &reinterpret_cast<Node*>(s->p - 1)->slot[str[depth]];
		}
	}

	// Replaces the bucket in s by a node (compressed if all entries share a
	// prefix beyond depth) that selects on the first distinguishing byte.
	[[gnu::noinline]] void
	burst(Slot& s, size_t depth)
	{
		Entry* e = entries(s);
		const uint32_t n = s.size;
		assert(n >= 2);
		if constexpr (keyed) {
			const unsigned used = depth & 7;
			const unsigned shift = 8 * used;
			uint32_t count[256] = {0};
			unsigned lo = 255, hi = 0;
			for (uint32_t i = 0; i < n; ++i) {
				const unsigned c = (e[i].key << shift) >> 56;
				++count[c];
				lo &= c;
				hi |= c;
			}
			if (lo != hi) {
				Node* node = new_node();
				alloc_children(node, count, lo, hi);
				if (used == 7) {
					uint32_t i = 0;
					for (; i + BURST_PREFETCH < n; ++i) {
						__builtin_prefetch(e[i + BURST_PREFETCH].str + depth + 2);
						KeyedString x = e[i];
						const unsigned c = x.key & 0xFF;
						if (c) x.key = ce9_load_key(x.str + depth + 2);
						Slot& dst = node->slot[c];
						entries(dst)[dst.size++] = x;
					}
					for (; i < n; ++i) {
						KeyedString x = e[i];
						const unsigned c = x.key & 0xFF;
						if (c) x.key = ce9_load_key(x.str + depth + 2);
						Slot& dst = node->slot[c];
						entries(dst)[dst.size++] = x;
					}
				} else {
					for (uint32_t i = 0; i < n; ++i) {
						const KeyedString x = e[i];
						const unsigned c = (x.key << shift) >> 56;
						Slot& dst = node->slot[c];
						entries(dst)[dst.size++] = x;
					}
				}
				free(e);
				s.p = reinterpret_cast<uintptr_t>(node) | 1;
				s.size = 0;
				s.cap_log = 0;
				return;
			}
			if (lo == 0) {
				move_to_nul_child(s, new_node(), 1);
				return;
			}
			// All n entries share non-zero byte lo at depth+1.
			// Find the full shared non-zero prefix starting at depth+1.
			const unsigned cached_rem = 8 - used;
			const uint64_t first_tail = e[0].key << shift;
			uint64_t diff = 0;
			for (uint32_t i = 1; i < n; ++i)
				diff |= (e[i].key << shift) ^ first_tail;
			size_t skip;
			if (diff) {
				skip = __builtin_clzll(diff) >> 3;
			} else if ((e[0].key & 0xFF) == 0) {
				skip = (8 - (__builtin_ctzll(e[0].key) >> 3)) - used;
			} else {
				skip = cached_rem
					+ shared_prefix_from(e, n, depth + 1 + cached_rem);
			}
			assert(skip >= 1);
			Node* node = &new_prefix_node(e[0].str + depth + 1, skip)->base;
			const size_t child_depth = depth + 1 + skip;
			const unsigned child_used = child_depth & 7;
			const size_t old_key_off = (depth & ~size_t(7)) + 1;
			const size_t new_key_off = (child_depth & ~size_t(7)) + 1;

			memset(count, 0, sizeof(count));
			lo = 255;
			hi = 0;
			if (new_key_off == old_key_off) {
				const unsigned cshift = 8 * (child_used - 1);
				for (uint32_t i = 0; i < n; ++i) {
					const unsigned c = (e[i].key << cshift) >> 56;
					++count[c];
					lo &= c;
					hi |= c;
				}
				if (lo == hi) {
					assert(lo == 0);
					move_to_nul_child(s, node, 3);
					return;
				}
				alloc_children(node, count, lo, hi);
				for (uint32_t i = 0; i < n; ++i) {
					const KeyedString x = e[i];
					const unsigned c = (x.key << cshift) >> 56;
					Slot& dst = node->slot[c];
					entries(dst)[dst.size++] = x;
				}
			} else if (child_used != 0) {
				const unsigned cshift = 8 * (child_used - 1);
				uint32_t i = 0;
				for (; i + BURST_PREFETCH < n; ++i) {
					__builtin_prefetch(e[i + BURST_PREFETCH].str + new_key_off);
					const uint64_t k = ce9_load_key(e[i].str + new_key_off);
					e[i].key = k;
					const unsigned c = (k << cshift) >> 56;
					++count[c];
					lo &= c;
					hi |= c;
				}
				for (; i < n; ++i) {
					const uint64_t k = ce9_load_key(e[i].str + new_key_off);
					e[i].key = k;
					const unsigned c = (k << cshift) >> 56;
					++count[c];
					lo &= c;
					hi |= c;
				}
				if (lo == hi) {
					assert(lo == 0);
					move_to_nul_child(s, node, 3);
					return;
				}
				alloc_children(node, count, lo, hi);
				for (uint32_t j = 0; j < n; ++j) {
					const KeyedString x = e[j];
					const unsigned c = (x.key << cshift) >> 56;
					Slot& dst = node->slot[c];
					entries(dst)[dst.size++] = x;
				}
			} else if (child_depth == old_key_off + 7) {
				// child_used == 0 and byte child_depth is still in e[i].key & 0xFF.
				for (uint32_t i = 0; i < n; ++i) {
					const unsigned c = e[i].key & 0xFF;
					++count[c];
					lo &= c;
					hi |= c;
				}
				if (lo == hi) {
					assert(lo == 0);
					move_to_nul_child(s, node, 3);
					return;
				}
				alloc_children(node, count, lo, hi);
				uint32_t i = 0;
				for (; i + BURST_PREFETCH < n; ++i) {
					__builtin_prefetch(e[i + BURST_PREFETCH].str + new_key_off);
					KeyedString x = e[i];
					const unsigned c = x.key & 0xFF;
					if (c) x.key = ce9_load_key(x.str + new_key_off);
					Slot& dst = node->slot[c];
					entries(dst)[dst.size++] = x;
				}
				for (; i < n; ++i) {
					KeyedString x = e[i];
					const unsigned c = x.key & 0xFF;
					if (c) x.key = ce9_load_key(x.str + new_key_off);
					Slot& dst = node->slot[c];
					entries(dst)[dst.size++] = x;
				}
			} else {
				// child_used == 0 and child_depth is past the cached key window.
				unsigned char* oracle = oracle_buf(n);
				uint32_t i = 0;
				for (; i + BURST_PREFETCH < n; ++i) {
					__builtin_prefetch(e[i + BURST_PREFETCH].str + child_depth);
					const unsigned c = e[i].str[child_depth];
					oracle[i] = c;
					if (c) e[i].key = ce9_load_key(e[i].str + new_key_off);
					++count[c];
					lo &= c;
					hi |= c;
				}
				for (; i < n; ++i) {
					const unsigned c = e[i].str[child_depth];
					oracle[i] = c;
					if (c) e[i].key = ce9_load_key(e[i].str + new_key_off);
					++count[c];
					lo &= c;
					hi |= c;
				}
				if (lo == hi) {
					assert(lo == 0);
					move_to_nul_child(s, node, 3);
					return;
				}
				alloc_children(node, count, lo, hi);
				for (uint32_t j = 0; j < n; ++j) {
					Slot& dst = node->slot[oracle[j]];
					entries(dst)[dst.size++] = e[j];
				}
			}
			free(e);
			s.p = reinterpret_cast<uintptr_t>(node) | 3;
			s.size = 0;
			s.cap_log = 0;
			return;
		} else {
			unsigned char* oracle = oracle_buf(n);
			uint32_t count[256] = {0};
			unsigned lo = 255, hi = 0;
			uint32_t i = 0;
			for (; i + BURST_PREFETCH < n; ++i) {
				__builtin_prefetch(e[i + BURST_PREFETCH] + depth + 1);
				const unsigned c = e[i][depth + 1];
				oracle[i] = c;
				++count[c];
				lo &= c;
				hi |= c;
			}
			for (; i < n; ++i) {
				const unsigned c = e[i][depth + 1];
				oracle[i] = c;
				++count[c];
				lo &= c;
				hi |= c;
			}
			if (lo != hi) {
				Node* node = new_node();
				alloc_children(node, count, lo, hi);
				for (uint32_t j = 0; j < n; ++j) {
					Slot& dst = node->slot[oracle[j]];
					entries(dst)[dst.size++] = e[j];
				}
				free(e);
				s.p = reinterpret_cast<uintptr_t>(node) | 1;
				s.size = 0;
				s.cap_log = 0;
				return;
			}
			if (lo == 0) {
				move_to_nul_child(s, new_node(), 1);
				return;
			}
			const size_t skip = 1 + shared_prefix_from(e, n, depth + 2);
			Node* node = &new_prefix_node(e[0] + depth + 1, skip)->base;
			const size_t child_depth = depth + 1 + skip;
			memset(count, 0, sizeof(count));
			lo = 255;
			hi = 0;
			i = 0;
			for (; i + BURST_PREFETCH < n; ++i) {
				__builtin_prefetch(e[i + BURST_PREFETCH] + child_depth);
				const unsigned c = e[i][child_depth];
				oracle[i] = c;
				++count[c];
				lo &= c;
				hi |= c;
			}
			for (; i < n; ++i) {
				const unsigned c = e[i][child_depth];
				oracle[i] = c;
				++count[c];
				lo &= c;
				hi |= c;
			}
			if (lo == hi) {
				assert(lo == 0);
				move_to_nul_child(s, node, 3);
				return;
			}
			alloc_children(node, count, lo, hi);
			for (uint32_t j = 0; j < n; ++j) {
				Slot& dst = node->slot[oracle[j]];
				entries(dst)[dst.size++] = e[j];
			}
			free(e);
			s.p = reinterpret_cast<uintptr_t>(node) | 3;
			s.size = 0;
			s.cap_log = 0;
		}
	}

	static void
	destroy(Node* root)
	{
		size_t sp = 0, cap = 64;
		Node** stack = static_cast<Node**>(malloc(cap * sizeof(Node*)));
		if (!stack) abort();
		stack[sp++] = root;
		while (sp) {
			Node* node = stack[--sp];
			for (Slot& s : node->slot) {
				if (is_node(s)) {
					if (sp == cap) {
						if (cap > SIZE_MAX / (2 * sizeof(Node*))) abort();
						cap *= 2;
						Node** p = static_cast<Node**>(
							realloc(stack, cap * sizeof(Node*)));
						if (!p) abort();
						stack = p;
					}
					stack[sp++] = node_of(s);
				} else {
					free(entries(s));
				}
			}
			free(node);
		}
		free(stack);
	}

	Node* root_ = nullptr;
	unsigned char* oracle_ = nullptr;
	size_t oracle_cap_ = 0;
	size_t nodes_ = 0;
	size_t max_nodes_ = SIZE_MAX;
	uint32_t threshold_ = BURST_THRESHOLD;
	bool has_compressed_ = false;
	msd_CE9_scratch scratch_;
};

template <typename Entry, bool Sampling>
void
burst_sort(unsigned char** strings, size_t n)
{
	if (n == 0) return;
	BurstTrie<Entry> trie;
	if constexpr (Sampling) {
		if (n > BURST_THRESHOLD) {
			// Burst a sampled bucket once it represents about as many
			// input strings as the main pass allows.
			trie.set_limits(BURST_THRESHOLD / SAMPLE_STRIDE, SAMPLE_MAX_NODES);
			for (size_t i = 0; i < n && trie.nodes() < SAMPLE_MAX_NODES;
					i += SAMPLE_STRIDE)
				trie.insert(strings[i]);
			trie.clear_buckets();
			trie.set_limits(BURST_THRESHOLD, SIZE_MAX);
		}
	}
	for (size_t i = 0; i < n; ++i)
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
