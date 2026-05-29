// SPDX-License-Identifier: MIT
// Copyright 2008,2012 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef VECTOR_MALLOC
#define VECTOR_MALLOC

#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <cassert>

template <typename T, unsigned InitialSize=16>
class vector_malloc
{
public:
	vector_malloc() : _data(0), _size(0), _capacity(0) {}
	~vector_malloc() { free(_data); }
	void push_back(const T& t)
	{
		if (_size == _capacity) { grow(); }
		_data[_size] = t;
		++_size;
	}
	void clear()
	{
		free(_data);
		_data = 0;
		_size = 0;
		_capacity = 0;
	}
	T operator[](size_t index) const
	{
		assert(index < size());
		return _data[index];
	}
	const T* begin() const { return _data; }
	const T* end() const  { return _data+_size; }
	size_t capacity() const { return _capacity; }
	size_t size() const     { return _size;     }
private:
	void grow()
	{
		if (_capacity == 0) {
			_capacity = InitialSize;
			_data = static_cast<T*>(malloc(_capacity*sizeof(T)));
			if (!_data) abort();
		} else {
			_capacity <<= 1;
			T* t = static_cast<T*>(malloc(_capacity*sizeof(T)));
			if (!t) abort();
			(void) memcpy(t, _data, _size*sizeof(T));
			free(_data);
			_data = t;
		}
	}
	T* _data;
	size_t _size;
	size_t _capacity;
};

template <typename T, unsigned InitialSize=16>
class vector_malloc_counter_clear
{
public:
	vector_malloc_counter_clear() : _data(0), _size(0), _capacity(0) {}
	~vector_malloc_counter_clear() { free(_data); }
	void push_back(const T& t)
	{
		if (_size == _capacity) { grow(); }
		_data[_size] = t;
		++_size;
	}
	void clear() { _size=0; }
	T operator[](size_t index) const
	{
		assert(index < size());
		return _data[index];
	}
	const T* begin() const  { return _data;       }
	const T* end() const    { return _data+_size; }
	size_t capacity() const { return _capacity;   }
	size_t size() const     { return _size;       }
private:
	void grow()
	{
		if (_capacity == 0) {
			_capacity = InitialSize;
			_data = static_cast<T*>(malloc(_capacity*sizeof(T)));
			if (!_data) abort();
		} else {
			_capacity <<= 1;
			T* t = static_cast<T*>(malloc(_capacity*sizeof(T)));
			if (!t) abort();
			(void) memcpy(t, _data, _size*sizeof(T));
			free(_data);
			_data = t;
		}
	}
	T* _data;
	size_t _size;
	size_t _capacity;
};

#endif //VECTOR_MALLOC
