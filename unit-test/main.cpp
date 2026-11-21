static int cmp(int a, int b);

#include "../src/vector_brodnik.h"
#include "../src/vector_bagwell.h"
#include "../src/vector_block.h"
#include "../src/vector_realloc.h"
#include "../src/vector_malloc.h"
#include "../src/losertree.h"
#include "../src/routines.h"
#include "../src/util/insertion_sort.h"
#include <algorithm>
#include <iostream>
#include <array>
#include <string_view>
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
}

static void
test_routines()
{
	std::cerr<<__PRETTY_FUNCTION__<<std::endl;

	auto [routines, routines_cnt] = routine_get_all();

	for (unsigned i=0; i < routines_cnt; ++i) {
		std::cerr << __PRETTY_FUNCTION__
			<< " [" << routines[i]->name << ']' << std::endl;

		for (size_t k=0; k < 2000; k += 200) {
			std::vector<char *> input;
			for (size_t i=0; i < k; ++i)
				input.push_back(strdup("aaa"));

			const size_t n = input.size();
			routines[i]->f((unsigned char **)input.data(), n);

			for (size_t i=0; i < n; ++i)
				assert(strcmp(input[i], "aaa") == 0);
			assert(check_result((unsigned char**)input.data(), n) == 0);
			for (size_t i=0; i < n; ++i)
				free(input[i]);
		}
		for (size_t k=0; k < 1000; k += 200) {
			std::vector<char *> input;
			for (size_t i=0; i < k; ++i) {
				input.push_back(strdup("bb"));
				input.push_back(strdup("a"));
				input.push_back(strdup("bbb"));
			}

			const size_t n = input.size();
			routines[i]->f((unsigned char **)input.data(), n);

			for (size_t i=0*(n/3); i < 1*(n/3); ++i)
				assert(strcmp(input[i], "a") == 0);
			for (size_t i=1*(n/3); i < 2*(n/3); ++i)
				assert(strcmp(input[i], "bb") == 0);
			for (size_t i=2*(n/3); i < 3*(n/3); ++i)
				assert(strcmp(input[i], "bbb") == 0);
			assert(check_result((unsigned char**)input.data(), n) == 0);
			for (size_t i=0; i < n; ++i)
				free(input[i]);
		}
		for (size_t k=0; k < 10000; k += 2000) {
			std::vector<char *> input;
			for (size_t i=0; i < k; ++i) {
				char buf[10];
				memset(buf, 'a'+(i%30), sizeof(buf)-1);
				buf[sizeof(buf)-1] = 0;
				input.push_back(strdup(buf));
			}

			const size_t n = input.size();
			routines[i]->f((unsigned char **)input.data(), n);
			// for (size_t i=0; i < n; ++i) std::cerr<<input[i]<<'\n';
			assert(check_result((unsigned char**)input.data(), n) == 0);
			for (size_t i=0; i < n; ++i)
				free(input[i]);
		}
	}
}

static void
test_wide_simd_routines()
{
	// A group large enough to enter the multipivot classifier, including
	// unequal prefixes, terminators, and keys on either side of the sign bit.
	std::vector<std::array<unsigned char, 12>> data(16387);
	for (size_t i = 0; i < data.size(); ++i) {
		constexpr unsigned char prefix[] = {0xff, 0x80, 0x7f, 0x01};
		const bool shared_prefix = i < 16000;
		const size_t length = shared_prefix ? 4 + i % 7 : i % 11;
		for (size_t j = 0; j < length; ++j)
			data[i][j] = shared_prefix && j < sizeof(prefix)
			             ? prefix[j] : 1 + (i * 83 + i / 7 + j * 127) % 255;
	}

	const auto [routines, count] = routine_get_all();
	for (size_t n : {size_t{31}, size_t{32}, size_t{33}, size_t{63}, size_t{64}, size_t{65}, data.size()}) {
		std::vector<unsigned char *> input;
		for (size_t i = data.size() - n; i < data.size(); ++i)
			input.push_back(data[i].data());
		auto expected = input;
		std::sort(expected.begin(), expected.end(), [](auto *a, auto *b) { return strcmp_u(a, b) < 0; });

		for (unsigned i = 0; i < count; ++i) {
			const std::string_view name = routines[i]->name;
			if (name.find("_avx2_") == name.npos && name.find("_avx512_") == name.npos)
				continue;
			auto actual = input;
			routines[i]->f(actual.data(), n);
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

int main()
{
	OK ok;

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

	test_routines();
	test_wide_simd_routines();
	test_msd_ce_large_inputs();
}
