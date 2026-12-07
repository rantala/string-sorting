static int cmp(int a, int b);

#include "../src/vector_brodnik.h"
#include "../src/vector_bagwell.h"
#include "../src/vector_block.h"
#include "../src/vector_realloc.h"
#include "../src/vector_malloc.h"
#include "../src/losertree.h"
#include "../src/routines.h"
#include "../src/util/check_result.h"
#include "../src/util/insertion_sort.h"
#include <algorithm>
#include <iostream>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
#include <utility>

#undef NDEBUG
#include <cassert>

template <typename Ch1, typename Ch2>
static int strcmp_u(Ch1 *a, Ch2 *b)
{
	return strcmp((const char*)a, (const char*)b);
}

template <typename Container>
void test_basics()
{
	static_assert(!std::is_copy_constructible_v<Container>);
	static_assert(!std::is_copy_assignable_v<Container>);
	static_assert(!std::is_move_constructible_v<Container>);
	static_assert(!std::is_move_assignable_v<Container>);
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;
	{
		Container v;
		assert(v.size()==0);
	}
	{
		Container v;
		v.push_back(1);
		assert(v.size()==1);
		assert(v[0]==1);
	}
	{
		Container v;
		const unsigned N=1000000;
		for (unsigned i=0; i < N; ++i) {
			assert(v.size()==i);
			v.push_back(i);
			assert(unsigned(v[i])==i);
		}
		assert(v.size()==N);
	}
	{
		Container v;
		const unsigned N=1000000;
		for (unsigned i=0; i < N; ++i) v.push_back(i);
		for (unsigned i=0; i < N; ++i) assert(unsigned(v[i])==i);
		v.clear();
		assert(v.size()==0);
		for (unsigned i=0; i < N; ++i) v.push_back(i);
		for (unsigned i=0; i < N; ++i) assert(unsigned(v[i])==i);
		v.clear();
		assert(v.size()==0);
		for (unsigned i=0; i < N; ++i) v.push_back(i);
		for (unsigned i=0; i < N; ++i) assert(unsigned(v[i])==i);
		v.clear();
		assert(v.size()==0);
	}
}

static int cmp(int a, int b)
{
	if (a < b) return -1;
	if (a > b) return 1;
	return 0;
}

static void
test_loser_tree()
{
	static_assert(!std::is_copy_constructible_v<loser_tree<int>>);
	static_assert(!std::is_copy_assignable_v<loser_tree<int>>);
	static_assert(!std::is_move_constructible_v<loser_tree<int>>);
	static_assert(!std::is_move_assignable_v<loser_tree<int>>);
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;
	{
		std::array<int, 5> seq1 = { 2, 4, 6, 8, 10 };
		std::array<int, 5> seq2 = { 3, 5, 7, 9, 11 };
		std::vector<std::pair<int*, size_t> > seqs;
		seqs.push_back(std::make_pair(seq1.data(), 5));
		seqs.push_back(std::make_pair(seq2.data(), 5));
		loser_tree<int> tree(seqs.begin(), seqs.end());
		assert(tree._nonempty_streams == 2);
		assert(tree.min() == 2);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 3);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 4);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 5);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 6);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 7);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 8);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 9);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 10); assert(tree._nonempty_streams == 1);
		assert(tree.min() == 11); assert(tree._nonempty_streams == 0);
	}
	{
		std::array<int, 3> seq1 = { 2, 5, 8  };
		std::array<int, 3> seq2 = { 3, 6, 9  };
		std::array<int, 3> seq3 = { 4, 7, 10 };
		std::vector<std::pair<int*, size_t> > seqs;
		seqs.push_back(std::make_pair(seq1.data(), 3));
		seqs.push_back(std::make_pair(seq2.data(), 3));
		seqs.push_back(std::make_pair(seq3.data(), 3));
		loser_tree<int> tree(seqs.begin(), seqs.end());
		assert(tree._nonempty_streams == 3);
		assert(tree.min() == 2);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 3);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 4);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 5);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 6);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 7);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 8);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 9);  assert(tree._nonempty_streams == 1);
		assert(tree.min() == 10); assert(tree._nonempty_streams == 0);
	}
	{
		std::array<int, 3> seq1 = { 2, 5, 8  };
		std::array<int, 3> seq2 = { 3, 6, 9  };
		std::array<int, 3> seq3 = { 4, 7, 10 };
		std::vector<std::pair<int*, size_t> > seqs;
		seqs.push_back(std::make_pair(seq3.data(), 3));
		seqs.push_back(std::make_pair(seq2.data(), 3));
		seqs.push_back(std::make_pair(seq1.data(), 3));
		loser_tree<int> tree(seqs.begin(), seqs.end());
		assert(tree._nonempty_streams == 3);
		assert(tree.min() == 2);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 3);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 4);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 5);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 6);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 7);  assert(tree._nonempty_streams == 3);
		assert(tree.min() == 8);  assert(tree._nonempty_streams == 2);
		assert(tree.min() == 9);  assert(tree._nonempty_streams == 1);
		assert(tree.min() == 10); assert(tree._nonempty_streams == 0);
	}
	{
		const unsigned items = 32;
		std::vector<std::vector<int> > data(25000);
		for (unsigned i=0; i < data.size(); ++i) {
			for (unsigned j=0; j < items; ++j) {
				data[i].push_back(j);
			}
		}
		std::vector<std::pair<int*, size_t> > seqs;
		for (unsigned i=0; i < data.size(); ++i) {
			seqs.push_back(std::make_pair(data[i].data(), items));
		}
		loser_tree<int> tree(seqs.begin(), seqs.end());
		assert(tree._nonempty_streams == data.size());
		for (unsigned i=0; i < items; ++i) {
			for (unsigned j=0; j < data.size(); ++j) {
				assert(tree.min() == int(i));
			}
		}
		assert(tree._nonempty_streams == 0);
	}
}

static void
test_insertion_sort()
{
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;
	{
		std::array<const char *, 0> input;
		insertion_sort((unsigned char **)input.data(), input.size(), 0);
	}
	{
		std::array<const unsigned char *, 1> input { (const unsigned char *)"" };
		insertion_sort((unsigned char **)input.data(), input.size(), 0);
	}
	{
		std::array<const unsigned char *, 5> input {
			(const unsigned char *)"c",
			(const unsigned char *)"",
			(const unsigned char *)"bbaaa",
			(const unsigned char *)"aaaaa",
			(const unsigned char *)"bbbbb",
		};
		insertion_sort((unsigned char **)input.data(), input.size(), 0);
		assert(strcmp_u(input[0], "") == 0);
		assert(strcmp_u(input[1], "aaaaa") == 0);
		assert(strcmp_u(input[2], "bbaaa") == 0);
		assert(strcmp_u(input[3], "bbbbb") == 0);
		assert(strcmp_u(input[4], "c") == 0);

		insertion_sort((unsigned char **)input.data(), input.size(), 0);
		assert(strcmp_u(input[0], "") == 0);
		assert(strcmp_u(input[1], "aaaaa") == 0);
		assert(strcmp_u(input[2], "bbaaa") == 0);
		assert(strcmp_u(input[3], "bbbbb") == 0);
		assert(strcmp_u(input[4], "c") == 0);
	}
	{
		std::array<const unsigned char *, 3> input {
			(const unsigned char *)"bbbb1",
			(const unsigned char *)"aaaa3",
			(const unsigned char *)"aaaa2",
		};
		insertion_sort((unsigned char **)input.data(), input.size(), 4);
		assert(strcmp_u(input[0], "bbbb1") == 0);
		assert(strcmp_u(input[1], "aaaa2") == 0);
		assert(strcmp_u(input[2], "aaaa3") == 0);
	}
	{
		unsigned char first[] = {'A', 'p', 'r', 'e', 'f', 0xff, 0};
		unsigned char second[] = {'B', 'p', 'r', 'e', 'f', 0xff, 0};
		unsigned char lower[] = {'C', 'p', 'r', 'e', 'f', 0x80, 0};
		unsigned char prefix[] = {'D', 'p', 'r', 'e', 'f', 0};
		std::array<unsigned char*, 4> input{first, lower, second, prefix};
		insertion_sort(input.data(), input.size(), 1);
		assert((input == std::array<unsigned char*, 4>{prefix, lower, first, second}));
	}
	{
		unsigned char short_prefix[] = "1234567";
		unsigned char prefix[] = "12345678";
		unsigned char first[] = "12345678\xff";
		unsigned char second[] = "12345678\xff";
		unsigned char lower[] = "12345678\x7f";
		std::array<unsigned char*, 5> input{first, prefix, second, lower, short_prefix};
		insertion_sort_strcmp(input.data(), input.size());
		assert((input == std::array<unsigned char*, 5>{short_prefix, prefix, lower, first, second}));
	}
}

static void
test_result_checker()
{
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;

	// The strings "b", "a", "a", "a" and "" packed into one text.
	static unsigned char text[] = "b\0a\0a\0a\0";
	unsigned char *b = text, *a1 = text+2, *a2 = text+4, *a3 = text+6,
	              *empty = text+8;
	std::vector<unsigned char *> input = {b, a1, a2, a3, empty};
	auto check = [&](std::vector<unsigned char *> output) {
		result_checker checker(text, sizeof(text), input.data(), input.size());
		return checker.check(output.data(), output.size());
	};

	// Equal strings may come in any order.
	assert(check({empty, a3, a1, a2, b}).ok());
	{
		// a3 is lost and a1 duplicated, away from the first a1.
		const auto r = check({empty, a1, a2, a1, b});
		assert(r.unexpected == 1 && r.first_unexpected == 3);
		assert(!r.outside && !r.misordered);
	}
	{
		static unsigned char other[] = "zzz";
		const auto r = check({empty, a1, a2, a3, other});
		assert(r.outside == 1 && r.first_outside == 4);
		assert(!r.unexpected && !r.misordered);
	}
	{
		// text+1 is inside the text, but starts no input string.
		const auto r = check({text+1, a1, a2, a3, b});
		assert(r.unexpected == 1 && r.first_unexpected == 0);
		assert(!r.outside && !r.misordered);
	}
	{
		const auto r = check({empty, a1, b, a2, a3});
		assert(r.misordered == 1 && r.first_misordered == 2);
		assert(!r.outside && !r.unexpected);
	}
	{
		result_checker checker(text, sizeof(text), nullptr, 0);
		assert(checker.check(nullptr, 0).ok());
	}
	{
		result_checker checker(text, sizeof(text), &b, 1);
		assert(checker.check(&b, 1).ok());
	}
}

// An input for test_routines(): NUL-terminated strings packed into one
// buffer, like sortstring's input, and the expected order of their contents.
struct routine_input {
	std::string name;
	// Name prefixes of the routines that sort this input, or empty for all.
	std::vector<std::string_view> routines;
	std::vector<unsigned char> text;
	std::vector<unsigned char *> strings;
	std::vector<unsigned char *> expected;
	std::pair<uint64_t, uint64_t> digest;
};

// Order-independent digest of a pointer array; a sort must preserve it.
static std::pair<uint64_t, uint64_t>
pointer_digest(const std::vector<unsigned char *> &strings)
{
	uint64_t sum = 0, mixed = 0;
	for (unsigned char *s : strings) {
		uint64_t x = (uintptr_t)s;
		sum += x;
		x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
		x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
		mixed += x ^ (x >> 31);
	}
	return {sum, mixed};
}

static void
add_routine_input(std::vector<routine_input> &inputs, std::string name,
                  const std::vector<std::string> &strings,
                  bool reverse_addresses = false)
{
	routine_input in;
	in.name = std::move(name);
	std::vector<size_t> offsets(strings.size());
	for (size_t idx = 0; idx < strings.size(); ++idx) {
		const size_t i = reverse_addresses ? strings.size() - 1 - idx : idx;
		const auto &s = strings[i];
		assert(s.find('\0') == s.npos);
		offsets[i] = in.text.size();
		in.text.insert(in.text.end(), s.begin(), s.end());
		in.text.push_back(0);
	}
	for (size_t offset : offsets)
		in.strings.push_back(in.text.data() + offset);
	in.expected = in.strings;
	std::stable_sort(in.expected.begin(), in.expected.end(),
	                 [](auto *a, auto *b) { return strcmp_u(a, b) < 0; });
	in.digest = pointer_digest(in.strings);
	inputs.push_back(std::move(in));
}

static std::vector<routine_input>
routine_inputs()
{
	std::vector<routine_input> inputs;
	// std::mt19937_64 output is fixed by the standard, so every standard
	// library generates the same inputs.
	std::mt19937_64 rng(20261121);
	auto below = [&](size_t n) { return size_t(rng() % n); };
	auto random_string = [&](std::string_view alphabet, size_t min, size_t max) {
		std::string s(min + below(max - min + 1), ' ');
		for (char &c : s)
			c = alphabet[below(alphabet.size())];
		return s;
	};
	auto random_strings = [&](size_t n, std::string_view alphabet, size_t min, size_t max) {
		std::vector<std::string> v;
		for (size_t i = 0; i < n; ++i)
			v.push_back(random_string(alphabet, min, max));
		return v;
	};
	auto shuffle = [&](std::vector<std::string> &v) {
		for (size_t i = v.size(); i > 1; --i)
			std::swap(v[i - 1], v[below(i)]);
	};
	std::string bytes;
	for (int c = 1; c < 256; ++c)
		bytes += char(c);
	const std::string_view text = "abcdefghijklmnopqrstuvwxyz0123456789./:-_?=&";

	// Identical strings, strings that are prefixes of each other, and a
	// few distinct values, at the sizes tested before.
	for (size_t k = 0; k < 2000; k += 200)
		add_routine_input(inputs, "aaa x" + std::to_string(k),
		                  std::vector<std::string>(k, "aaa"));
	for (size_t k = 0; k < 1000; k += 200) {
		std::vector<std::string> v;
		for (size_t i = 0; i < k; ++i)
			v.insert(v.end(), {"bb", "a", "bbb"});
		add_routine_input(inputs, "bb,a,bbb x" + std::to_string(k), v);
	}
	for (size_t k = 0; k < 10000; k += 2000) {
		std::vector<std::string> v;
		for (size_t i = 0; i < k; ++i)
			v.push_back(std::string(9, char('a' + i % 30)));
		add_routine_input(inputs, "30 letters x" + std::to_string(k), v);
	}

	// Random bytes, including empty strings and bytes >= 0x80, at sizes
	// around the small-input thresholds of the routines.
	for (size_t n : {1, 2, 3, 15, 16, 17, 19, 20, 21, 31, 32, 33, 63, 64, 65,
	                 127, 128, 129, 255, 256, 257, 1023, 1024, 1025,
	                 4095, 4096, 4097, 8191, 8192, 8193})
		add_routine_input(inputs, "bytes n=" + std::to_string(n),
		                  random_strings(n, bytes, 0, 24));
	add_routine_input(inputs, "bytes n=20000", random_strings(20000, bytes, 0, 40));

	// Large enough for the 16-bit passes, bursting, and parallel splitting.
	add_routine_input(inputs, "text n=100000", random_strings(100000, text, 0, 60));
	add_routine_input(inputs, "acgt n=50000", random_strings(50000, "acgt", 20, 60));
	{
		std::vector<std::string> v;
		for (size_t i = 0; i < 100000; ++i)
			v.push_back(std::string(below(4), 'a'));
		// Distinct equal strings must retain input order even when
		// their addresses decrease.
		add_routine_input(inputs, "four values in reverse address order n=100000",
		                  v, true);
	}

	// Already sorted and reverse sorted inputs.
	{
		auto v = random_strings(20000, text, 0, 30);
		std::sort(v.begin(), v.end());
		add_routine_input(inputs, "sorted text n=20000", v);
		std::reverse(v.begin(), v.end());
		add_routine_input(inputs, "reverse sorted text n=20000", v);
	}

	// A 300-byte common prefix, cut at lengths around 8, 16, 64 and 256
	// bytes, followed by short suffixes with many ties.
	{
		const std::string prefix = random_string(text, 300, 300);
		std::vector<std::string> v;
		for (size_t i = 0; i < 5000; ++i) {
			static const size_t cuts[] = {0, 1, 7, 8, 9, 15, 16, 17,
			                              63, 64, 65, 255, 256, 257, 300};
			v.push_back(prefix.substr(0, cuts[below(std::size(cuts))]) +
			            random_string("ab", 0, 12));
		}
		add_routine_input(inputs, "long common prefix n=5000", v);

		size_t begin = 0;
		for (size_t length : {513, 87, 257, 640, 29}) {
			const size_t end = begin + length;
			std::sort(v.begin() + begin, v.begin() + end);
			begin = end;
		}
		add_routine_input(inputs, "uneven runs with long common prefixes n=5000", v);
	}

	// The shortest prefix occurs inside an input run. Sorting suffix pointers
	// must still return the original, stably ordered pointers for all ties.
	// Leave 8193 full-length keys so burstsortA reaches its 8192-key burst
	// threshold and then inserts another key beyond the 255th byte offset.
	{
		const std::string prefix(256, 'x');
		std::vector<std::string> v;
		for (size_t i = 0; i < 8195; ++i)
			v.push_back(prefix + (i % 3 ? "\xff" : "\x7f"));
		v[v.size() / 4] = prefix.substr(0, 23) + "y";
		v[v.size() / 2] = prefix.substr(0, 17);
		add_routine_input(inputs, "short interior key and shared prefix", v, true);
	}

	// At 2048 keys even a 64-way CE9 funnel has 32 keys per run. Its
	// endpoint probe reaches the 4096-byte cap, but the interior keys
	// share only 16 bytes. Equal keys occur in different runs.
	{
		const std::string prefix(16, 'x');
		const std::string long_prefix(4097, 'x');
		std::vector<std::string> v(2048);
		for (size_t i = 0; i < v.size(); ++i)
			v[i] = prefix + (i % 2 ? "a" : "z");
		v.front() = long_prefix + "z";
		v.back() = long_prefix + "a";
		add_routine_input(inputs, "CE9 prefix probe capped at 4096 bytes", v, true);

		// Only the last interior key drops below the 16-byte skip
		// threshold. It must sort first despite its late input position.
		v[v.size() - 2] = prefix.substr(0, 15);
		add_routine_input(inputs, "CE9 last interior key ends at byte 15", v, true);
	}

	// Every string is a prefix of the longer ones.
	{
		std::vector<std::string> v;
		for (size_t len = 0; len <= 520; ++len) {
			v.push_back(std::string(len, 'x'));
			v.push_back(std::string(len, 'x'));
		}
		shuffle(v);
		add_routine_input(inputs, "prefix chain n=1042", v);
	}

	// Few distinct strings of bytes on both sides of the sign bit.
	{
		const auto distinct = random_strings(64, "\x01\x7f\x80\xfe\xff", 0, 24);
		std::vector<std::string> v;
		for (size_t i = 0; i < 20000; ++i)
			v.push_back(distinct[below(distinct.size())]);
		add_routine_input(inputs, "signed bytes n=20000", v);
	}

	// Every one-byte string, and empty strings, four times each.
	{
		std::vector<std::string> v;
		for (int copy = 0; copy < 4; ++copy) {
			v.push_back("");
			for (char c : bytes)
				v.push_back(std::string(1, c));
		}
		shuffle(v);
		add_routine_input(inputs, "single bytes n=1024", v);
	}

	// Three runs of 11 for a 3-way merge: the first two start with equal
	// strings, which are a prefix of the first string of the third run.
	{
		std::vector<std::string> v;
		for (const char *first : {"a", "a", "ab"}) {
			v.push_back(first);
			v.insert(v.end(), 10, "z");
		}
		add_routine_input(inputs, "equal pair, prefix of third run n=33", v);
	}

	// More than 32,768 strings, enough to burst in both the sampling and the
	// main pass, share an 80-byte prefix so burst tries probe past the
	// initial 64-byte window and create a compressed edge. Shorter and
	// mismatching strings then split it around 8-byte key and 64-byte
	// window boundaries.
	{
		const std::string prefix = random_string(text, 80, 80);
		std::vector<std::string> v;
		v.reserve(33800);
		for (size_t i = 0; i < 33500; ++i)
			v.push_back(prefix + random_string("ab", 0, 4));
		for (size_t cut : {0, 1, 2, 6, 7, 8, 9, 10, 14, 15, 16, 17,
		                   63, 64, 65, 79, 80}) {
			const std::string head = prefix.substr(0, cut);
			for (const char *suf : {"", "a", "b", "a"}) {
				v.push_back(head);
				v.push_back(head + '\x01' + suf);
				v.push_back(head + '\xff' + suf);
			}
		}
		add_routine_input(inputs,
		                  "burst compressed prefix split around 8-byte boundaries",
		                  v, true);
	}

	// More than 32,768 strings, enough to burst in both the sampling and the
	// main pass, share a 400-byte prefix so burstsort3 creates a multi-window
	// compressed edge. Descending cuts then exercise skip_equal_windows()
	// across the 256- and 96-byte thresholds, with both early NUL and non-NUL
	// mismatches.
	{
		const std::string prefix = random_string(text, 400, 400);
		std::vector<std::string> v;
		v.reserve(34000);
		for (size_t i = 0; i < 33500; ++i)
			v.push_back(prefix + random_string("ab", 0, 4));
		for (size_t cut : {400, 399, 360, 257, 256, 255, 97, 96, 95,
		                   65, 64, 63, 17, 16, 15, 14, 10, 9, 8, 7, 6,
		                   2, 1, 0}) {
			const std::string head = prefix.substr(0, cut);
			for (const char *suf : {"", "a", "b", "a"}) {
				if (cut & 1) {
					v.push_back(head);
					v.push_back(head + '\x01' + suf);
				} else {
					v.push_back(head + '\x01' + suf);
					v.push_back(head);
				}
				v.push_back(head + '\xff' + suf);
			}
		}
		add_routine_input(inputs, "400-byte compressed prefix split at window boundaries",
		                  v, true);
	}

#ifdef __SSE2__
	// Runs of one byte, 256 KiB long, that differ only in their last 31
	// bytes. Each pass puts every string in the equal bucket, so a sort that
	// recurses on that bucket once per character would need far more than
	// the usual 8 MiB stack. Only routines that loop on it sort this input.
	{
		std::vector<std::string> v;
		for (size_t i = 0; i < 32; ++i)
			v.push_back(std::string((1 << 18) - i, 'a'));
		add_routine_input(inputs, "32 runs of 256 KiB", v);
		inputs.back().routines = {"multikey_simd_b_", "multikey_simd_parallel"};
	}
#endif
	return inputs;
}

// Returns an empty string if the output is correct, the problem otherwise.
static std::string
check_routine_output(const routine_input &in,
                     const std::vector<unsigned char *> &actual, bool stable)
{
	for (size_t i = 0; i < actual.size(); ++i)
		if (strcmp_u(actual[i], in.expected[i]) != 0)
			return "wrong string at position " + std::to_string(i) +
			       " of " + std::to_string(actual.size());
	if (pointer_digest(actual) != in.digest)
		return "output pointers are not a permutation of the input";
	if (stable && actual != in.expected)
		return "output changed the order of equal strings";
	return "";
}

// Tests every registered routine, or only the named ones if any.
static void
test_routines(const std::vector<std::string_view> &only = {})
{
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;

	const auto inputs = routine_inputs();
	auto [routines, routines_cnt] = routine_get_all();
	std::vector<std::string> failures;

	std::vector<unsigned> sorted_by(inputs.size());

	for (std::string_view name : only)
		assert(std::any_of(routines, routines + routines_cnt,
		                   [&](auto *r) { return name == r->name; }));
	for (unsigned i=0; i < routines_cnt; ++i) {
		const routine *r = routines[i];
		const std::string_view name = r->name;
		if (!only.empty() && std::find(only.begin(), only.end(),
		                               name) == only.end())
			continue;
		std::cerr << __PRETTY_FUNCTION__
			<< " [" << name << "] " << std::flush;
		const auto start = std::chrono::steady_clock::now();
		for (const auto &in : inputs) {
			if (!in.routines.empty() &&
			    std::none_of(in.routines.begin(), in.routines.end(),
			                 [&](std::string_view p) { return name.rfind(p, 0) == 0; }))
				continue;
			++sorted_by[&in - inputs.data()];
			auto actual = in.strings;
			r->f(actual.data(), actual.size());
			const std::string problem = check_routine_output(in, actual, r->stable);
			if (!problem.empty())
				failures.push_back(std::string(name) +
					" on '" + in.name + "': " + problem);
		}
		const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - start);
		std::cerr << elapsed.count() << " ms" << std::endl;
	}
	for (const auto &failure : failures)
		std::cerr << "FAIL: " << failure << std::endl;
	assert(failures.empty());
	if (only.empty())
		assert(std::count(sorted_by.begin(), sorted_by.end(), 0u) == 0);
}

static void
test_simd_routines()
{
	constexpr size_t large = (1u << 20) + 1;
	// Equal keys at distinct addresses span parallel scatter chunks. Short
	// strings break the shared prefix, including at SIMD lane boundaries.
	std::vector<std::array<unsigned char, 23>> data(large);
	for (size_t i = 0; i < data.size(); ++i) {
		constexpr unsigned char prefix[] = {0xff, 0x80, 0x7f, 0x01};
		// The small SIMD-width cases below sample the mixed-length tail.
		const bool shared_prefix = i < large - 387 && i % 101 != 0;
		const size_t length = shared_prefix ? 16 + i % 7 : i % 16;
		for (size_t j = 0; j < length; ++j)
			data[i][j] = shared_prefix && j < 16 ? prefix[j % sizeof(prefix)]
			             : 1 + (i * 83 + i / 7 + j * 127) % 255;
	}

	const auto [routines, count] = routine_get_all();
	constexpr size_t sizes[] = {31, 32, 33, 63, 64, 65, 16387, large};
	for (size_t n : sizes) {
		std::vector<unsigned char *> input;
		input.reserve(n);
		for (size_t i = data.size(); i-- > data.size() - n;)
			input.push_back(data[i].data());
		auto expected = input;
		std::stable_sort(expected.begin(), expected.end(),
		                 [](auto *a, auto *b) { return strcmp_u(a, b) < 0; });

		for (unsigned i = 0; i < count; ++i) {
			const auto *r = routines[i];
			const std::string_view name = r->name;
			if (n == large) {
				if (name.rfind("multikey_simd_parallel", 0) != 0) continue;
				assert(r->stable);
			} else if (name.find("_avx2_") == name.npos && name.find("_avx512_") == name.npos) {
				continue;
			}
			auto actual = input;
			r->f(actual.data(), n);
			if (r->stable)
				assert(actual == expected);
			else
				assert(std::equal(actual.begin(), actual.end(), expected.begin(),
				                  [](auto *a, auto *b) { return strcmp_u(a, b) == 0; }));
		}
	}
}

static void
test_msd_ce_large_inputs()
{
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;

	// Large enough for the 16-bit passes of the msd_CE variants. Descending
	// input used to pass the sortedness check of msd_CE7 and msd_CE8.
	constexpr size_t N = 70000;
	std::vector<std::array<char, 24>> data(N);
	for (size_t i = 0; i < N; ++i)
		snprintf(data[i].data(), data[i].size(), "%06zu", N - i);

	std::vector<unsigned char *> descending;
	for (auto &s : data)
		descending.push_back((unsigned char *)s.data());
	std::vector<unsigned char *> ascending(descending.rbegin(), descending.rend());

	const auto [routines, count] = routine_get_all();
	for (const auto *input : {&descending, &ascending}) {
		for (unsigned i = 0; i < count; ++i) {
			if (std::string_view(routines[i]->name).rfind("msd_CE", 0) != 0)
				continue;
			std::cerr << __PRETTY_FUNCTION__
				<< " [" << routines[i]->name << ']' << std::endl;
			auto actual = *input;
			routines[i]->f(actual.data(), actual.size());
			assert(std::equal(actual.begin(), actual.end(), ascending.begin(),
			                  [](auto *a, auto *b) { return strcmp_u(a, b) == 0; }));
		}
	}
}

struct OK { ~OK() { std::cerr << "*** All OK ***\n"; } };

int main(int argc, char **argv)
{
	OK ok;

	// "unit-test NAME..." tests only the named sort routines.
	if (argc > 1) {
		test_routines(std::vector<std::string_view>(argv + 1, argv + argc));
		return 0;
	}

	test_loser_tree();

	test_basics<vector_brodnik<int> >();
	test_basics<vector_bagwell<int> >();
	test_basics<vector_block<int> >();
	test_basics<vector_malloc<int> >();
	test_basics<vector_malloc_counter_clear<int> >();
	test_basics<vector_realloc<int> >();
	test_basics<vector_realloc_counter_clear<int> >();
	test_basics<vector_realloc_shrink_clear<int> >();

	test_basics<vector_brodnik<uint64_t> >();
	test_basics<vector_bagwell<uint64_t> >();
	test_basics<vector_block<uint64_t> >();
	test_basics<vector_malloc<uint64_t> >();
	test_basics<vector_malloc_counter_clear<uint64_t> >();
	test_basics<vector_realloc<uint64_t> >();
	test_basics<vector_realloc_counter_clear<uint64_t> >();
	test_basics<vector_realloc_shrink_clear<uint64_t> >();

	test_insertion_sort();
	test_result_checker();

	test_routines();
	test_simd_routines();
	test_msd_ce_large_inputs();
}
