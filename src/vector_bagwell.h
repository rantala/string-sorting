// SPDX-License-Identifier: MIT
// Copyright 2008-2009 by Tommi Rantala <tt.rantala@gmail.com>

/*
 * vector_bagwell implements the vector Abstract Data Type (ADT) using a series
 * of geometrically expanding memory blocks. Only a very limited set of
 * operations have been implemented.
 *
 * Might be faster than the typical geometrically expanding array in some
 * cases, because it does not need to copy elements from the smaller array to
 * the expanded larger array.
 *
 * Based on: Phil Bagwell: "Fast Functional Lists, Hash-Lists, Deques and
 * Variable Length Arrays"
 *
 * push_back: O(1) amortized time
 * indexing: O(1) time
 * size(): O(1) time
 *
 * wasted space: O(n)
 */

#ifndef VECTOR_BAGWELL
#define VECTOR_BAGWELL

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <vector>

// Initial: Size of the initial memory allocation. Has to be a power of two.
template <typename T, unsigned Initial = 16>
struct vector_bagwell
{
	typedef T value_type;
	typedef std::vector<T*> index_block_type;
	static unsigned msb_index(size_t x)
	{
		assert(x != 0);
		if constexpr (sizeof(size_t) == sizeof(unsigned int))
			return sizeof(unsigned int) * 8 - 1 - __builtin_clz(x);
		else if constexpr (sizeof(size_t) == sizeof(unsigned long))
			return sizeof(unsigned long) * 8 - 1 - __builtin_clzl(x);
		else {
			static_assert(sizeof(size_t) == sizeof(unsigned long long));
			return sizeof(unsigned long long) * 8 - 1 - __builtin_clzll(x);
		}
	}
	void push_back(const T& t)
	{
		if (__builtin_expect(current_block_full(), false)) {
			_left_in_block = size_t(Initial) << _index_block.size();
			_insertpos = static_cast<T*>(
					malloc(_left_in_block*sizeof(T)));
			if (!_insertpos) abort();
			_index_block.push_back(_insertpos);
		}
		*_insertpos++ = t;
		--_left_in_block;
	}
	bool current_block_full() const { return _left_in_block == 0; }
	T operator[](size_t index) const
	{
		assert(index < size());
		static_assert(Initial==16, "this code assumes Initial==16");
		const size_t fixed = index + Initial;
		const unsigned msb = msb_index(fixed);
		const size_t msb_diff = msb - 4;
		const size_t msbit = size_t(1) << msb;
		const size_t fixed2 = fixed & ~msbit;
		return _index_block[msb_diff][fixed2];
	}
	void clear()
	{
		for (size_t i=0; i < _index_block.size(); ++i) {
			free(_index_block[i]);
		}
		_index_block.clear();
		_insertpos = 0;
		_left_in_block = 0;
	}
	size_t size() const
	{
		static_assert(Initial==16, "this code assumes Initial==16");
		if (empty()) return 0;
		return ((size_t(1) << (3 + _index_block.size())) - 16)
			+ static_cast<size_t>(_insertpos - _index_block.back());
	}
	bool empty() const { return _insertpos==0; }
	~vector_bagwell()
	{
		for (size_t i=0; i < _index_block.size(); ++i)
			free(_index_block[i]);
	}
	vector_bagwell() : _index_block(), _insertpos(0), _left_in_block(0) {}
	vector_bagwell(const vector_bagwell&) = delete;
	vector_bagwell& operator=(const vector_bagwell&) = delete;
	vector_bagwell(vector_bagwell&&) = delete;
	vector_bagwell& operator=(vector_bagwell&&) = delete;
	index_block_type _index_block;
	T* _insertpos;
	size_t _left_in_block;
};

template <typename T, unsigned InitialSize, typename OutputIterator>
static inline void
copy(const vector_bagwell<T, InitialSize>& v, OutputIterator dst)
{
	size_t bufsize = InitialSize;
	for (size_t i=1; i < v._index_block.size(); ++i) {
		std::copy(v._index_block[i-1],
		          v._index_block[i-1]+bufsize,
		          dst);
		dst += bufsize;
		bufsize *= 2;
	}
	std::copy(v._index_block.back(), v._insertpos, dst);
}

#endif //VECTOR_BAGWELL
