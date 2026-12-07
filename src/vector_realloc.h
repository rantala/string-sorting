// SPDX-License-Identifier: MIT
// Copyright 2008,2012 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef VECTOR_REALLOC
#define VECTOR_REALLOC

#include <cassert>
#include <cstddef>
#include <cstdlib>

template <typename T, unsigned InitialSize=16>
class vector_realloc
{
public:
	vector_realloc() : _data(0), _size(0), _capacity(0) {}
	~vector_realloc() { free(_data); }
	vector_realloc(const vector_realloc&) = delete;
	vector_realloc& operator=(const vector_realloc&) = delete;
	vector_realloc(vector_realloc&&) = delete;
	vector_realloc& operator=(vector_realloc&&) = delete;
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
		_capacity <<= 1;
		if (_capacity == 0) {
			_capacity = InitialSize;
		}
		T* data = static_cast<T*>(realloc(_data, _capacity*sizeof(T)));
		if (!data) abort();
		_data = data;
	}
	T* _data;
	size_t _size;
	size_t _capacity;
};

template <typename T, unsigned InitialSize=16>
class vector_realloc_counter_clear
{
public:
	vector_realloc_counter_clear() : _data(0), _size(0), _capacity(0) {}
	~vector_realloc_counter_clear() { free(_data); }
	vector_realloc_counter_clear(const vector_realloc_counter_clear&) = delete;
	vector_realloc_counter_clear& operator=(const vector_realloc_counter_clear&) = delete;
	vector_realloc_counter_clear(vector_realloc_counter_clear&&) = delete;
	vector_realloc_counter_clear& operator=(vector_realloc_counter_clear&&) = delete;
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
		_capacity <<= 1;
		if (_capacity == 0) {
			_capacity = InitialSize;
		}
		T* data = static_cast<T*>(realloc(_data, _capacity*sizeof(T)));
		if (!data) abort();
		_data = data;
	}
	T* _data;
	size_t _size;
	size_t _capacity;
};

template <typename T, unsigned InitialSize=16>
class vector_realloc_shrink_clear
{
public:
	vector_realloc_shrink_clear() : _data(0), _size(0), _capacity(0) {}
	~vector_realloc_shrink_clear() { free(_data); }
	vector_realloc_shrink_clear(const vector_realloc_shrink_clear&) = delete;
	vector_realloc_shrink_clear& operator=(const vector_realloc_shrink_clear&) = delete;
	vector_realloc_shrink_clear(vector_realloc_shrink_clear&&) = delete;
	vector_realloc_shrink_clear& operator=(vector_realloc_shrink_clear&&) = delete;
	void push_back(const T& t)
	{
		if (_size == _capacity) { grow(); }
		_data[_size] = t;
		++_size;
	}
	void clear()
	{
		_size = 0;
		shrink();
	}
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
		_capacity <<= 1;
		if (_capacity == 0) {
			_capacity = InitialSize;
		}
		T* data = static_cast<T*>(realloc(_data, _capacity*sizeof(T)));
		if (!data) abort();
		_data = data;
	}
	void shrink()
	{
		if (_capacity > 0x80000) {
			const size_t capacity = _capacity / 2;
			T* data = static_cast<T*>(
				realloc(_data, capacity*sizeof(T)));
			if (!data) abort();
			_data = data;
			_capacity = capacity;
		}
	}
	T* _data;
	size_t _size;
	size_t _capacity;
};

#endif //VECTOR_REALLOC
