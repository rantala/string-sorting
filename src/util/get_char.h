// SPDX-License-Identifier: MIT
// Copyright 2007-2008,2011 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef GET_CHAR_H
#define GET_CHAR_H

#include <cstddef>
#include <cstring>
#include <inttypes.h>
#include <cassert>

template <typename CharT>
inline CharT
get_char(unsigned char* ptr, size_t depth);

template <>
inline unsigned char
get_char<unsigned char>(unsigned char* ptr, size_t depth)
{
	assert(ptr);
	return ptr[depth];
}

template <>
inline uint16_t
get_char<uint16_t>(unsigned char* ptr, size_t depth)
{
	assert(ptr);
	uint16_t ch = ptr[depth];
	if (ch) ch = (ch << 8) | ptr[depth+1];
	return ch;
}

template <>
inline uint32_t
get_char<uint32_t>(unsigned char* ptr, size_t depth)
{
	assert(ptr);
	uint32_t c = 0;
	ptr += depth;
	if (*ptr == 0) return c;
	c  = (uint32_t(*ptr++) << 24);
	if (*ptr == 0) return c;
	c |= (uint32_t(*ptr++) << 16);
	if (*ptr == 0) return c;
	c |= (uint32_t(*ptr++) << 8 );
	return c | *ptr;
}

template <>
inline uint64_t
get_char<uint64_t>(unsigned char* ptr, size_t depth)
{
	assert(ptr);
	ptr += depth;
	// The eighth byte is readable once the first seven are non-NUL.
	uint64_t key = 0;
	for (size_t i = 0; i < 7; ++i) {
		if (ptr[i]) continue;
		std::memcpy(&key, ptr, i);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
		return __builtin_bswap64(key);
#else
		return key;
#endif
	}

	std::memcpy(&key, ptr, sizeof(key));
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	return __builtin_bswap64(key);
#else
	return key;
#endif
}

template <typename CharT, int depth>
static inline CharT
get_char(unsigned char* ptr)
{
	if constexpr (sizeof(CharT) == 1)
		return get_char<unsigned char>(ptr, depth);
	else if constexpr (sizeof(CharT) == 2)
		return get_char<uint16_t>(ptr, depth);
	else if constexpr (sizeof(CharT) == 4)
		return get_char<uint32_t>(ptr, depth);
	else {
		static_assert(sizeof(CharT) == 8);
		return get_char<uint64_t>(ptr, depth);
	}
}

template <typename CharT>
inline bool is_end(CharT c);

template <> inline bool is_end(unsigned char c)
{
	return c==0;
}

template <> inline bool is_end(uint16_t c)
{
	return (c&0xFF)==0;
}

template <> inline bool is_end(uint32_t c)
{
	return (c&0xFF)==0;
}

template <> inline bool is_end(uint64_t c)
{
	return (c&0xFF)==0;
}

#endif //GET_CHAR_H
