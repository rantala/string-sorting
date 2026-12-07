// SPDX-License-Identifier: MIT
// Copyright 2008 by Tommi Rantala <tt.rantala@gmail.com>

/*
 * @inproceedings{673194,
 *     author = {Andrej Brodnik and Svante Carlsson and Erik D. Demaine and J.
 *               Ian Munro and Robert Sedgewick},
 *     title = {Resizable Arrays in Optimal Time and Space},
 *     booktitle = {WADS '99: Proceedings of the 6th International Workshop on
 *                  Algorithms and Data Structures},
 *     year = {1999},
 *     isbn = {3-540-66279-0},
 *     pages = {37--48},
 *     publisher = {Springer-Verlag},
 *     address = {London, UK},
 * }
 */

/*
 * Example with superblocks, blocks and indices marked.
 *
 *  SB=0 : [0]
 *  SB=1 : [1,2]
 *  SB=2 : [3,4] [5,6]
 *  SB=3 : [7,8,9,10] [11,12,13,14]
 *  SB=4 : [15,16,17,18] [19,20,21,22] [23,24,25,26] [27,28,29,30]
 */

#ifndef VECTOR_BRODNIK
#define VECTOR_BRODNIK

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

template <typename T>
struct vector_brodnik
{
	// Skip some of the smallest blocks for better performance.
	enum {
		InitialSuperBlock = 6,
		InitialBlocksize  = 8,
		InitialSuperBlocksize = 1 << (InitialSuperBlock/2),
		SkippedElements       = (1 << InitialSuperBlock) - 1,
		SkippedDatablocks     = 14
	};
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
		if (is_full()) { grow(); }
		*_insertpos++ = t;
		--_left_in_block;
	}
	bool is_full() const { return _left_in_block == 0; }
	size_t size() const
	{
		// The sum of elements in superblocks 0,...,k-1 is 2^k-1.
		return ((size_t(1) << (_superblock + 1)) - 1)
			- _left_in_block
			- (_block_size * _left_in_superblock)
			- SkippedElements;
	}
	void grow()
	{
		assert(_left_in_block == 0);
		if (_left_in_superblock == 0) {
			if (_superblock&1) { _superblock_size *= 2; }
			else               { _block_size *= 2;      }
			++_superblock;
			_left_in_superblock = _superblock_size;
		}
		_insertpos = static_cast<T*>(malloc(_block_size*sizeof(T)));
		if (!_insertpos) abort();
		_index_block.push_back(_insertpos);
		_left_in_block = _block_size;
		--_left_in_superblock;
	}
	T operator[](size_t index) const
	{
		// See the paper for details.
		assert(index < size());
		const size_t r = index + 1 + SkippedElements;
		const unsigned k = msb_index(r);
		const size_t msbit = size_t(1) << k;
		const unsigned shift = k - k / 2;
		const size_t b = (r & ~msbit) >> shift;
		const size_t e = r & ((size_t(1) << shift) - 1);
		const size_t p = (k & 1)
			? (3 * (size_t(1) << (k >> 1)) - 2)
			: ((size_t(1) << ((k >> 1) + 1)) - 2);
		/*
		std::cerr<<__func__<<"\n"
			<<"\tindex="<<index<<"\n"
			<<"\tr    ="<<r<<"\n"
			<<"\tk    ="<<k<<"\n"
			<<"\tmsbit="<<msbit<<"\n"
			<<"\tb    ="<<b<<"\n"
			<<"\te    ="<<e<<"\n"
			<<"\tp    ="<<p<<"\n\n";
		*/
		assert((p+b-SkippedDatablocks) < _index_block.size());
		return _index_block[p+b-SkippedDatablocks][e];
	}
	void clear()
	{
		for (size_t i=0; i < _index_block.size(); ++i) {
			free(_index_block[i]);
		}
		_index_block.clear();
		_insertpos = 0;
		_left_in_block = 0;
		_left_in_superblock = InitialSuperBlocksize;
		_block_size = InitialBlocksize;
		_superblock_size = InitialSuperBlocksize;
		_superblock = InitialSuperBlock;
	}
	~vector_brodnik()
	{
		for (size_t i=0; i < _index_block.size(); ++i) {
			free(_index_block[i]);
		}
	}
	vector_brodnik() { clear(); }
	vector_brodnik(const vector_brodnik&) = delete;
	vector_brodnik& operator=(const vector_brodnik&) = delete;
	vector_brodnik(vector_brodnik&&) = delete;
	vector_brodnik& operator=(vector_brodnik&&) = delete;
	index_block_type _index_block;
	T* _insertpos;
	size_t _left_in_block;
	size_t _block_size;
	uint32_t _left_in_superblock;
	uint32_t _superblock_size;
	uint8_t _superblock;
};

template <typename T, typename OutputIterator>
static inline void
copy(const vector_brodnik<T>& bucket, OutputIterator dst)
{
	bool superblock_odd=(vector_brodnik<T>::InitialSuperBlock % 2 == 1);
	size_t superblocksize=vector_brodnik<T>::InitialSuperBlocksize;
	size_t blocksize=vector_brodnik<T>::InitialBlocksize;
	for (size_t i=0; i < bucket._index_block.size(); ) {
		for (size_t j=0; j < superblocksize; ++j) {
			if (i+j == (bucket._index_block.size()-1)) goto done;
			std::copy(bucket._index_block[i+j],
			          bucket._index_block[i+j]+blocksize,
			          dst);
			dst += blocksize;
		}
		i += superblocksize;
		superblocksize <<= superblock_odd;
		blocksize     <<= !superblock_odd;
		superblock_odd = !superblock_odd;
	}
done:
	std::copy(bucket._index_block.back(),
	          bucket._insertpos,
	          dst);
}

#endif //VECTOR_BRODNIK
