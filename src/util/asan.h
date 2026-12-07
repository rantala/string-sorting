// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef UTIL_ASAN_H
#define UTIL_ASAN_H

#if defined(__SANITIZE_ADDRESS__)
#define HAVE_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HAVE_ASAN 1
#endif
#endif

#ifdef HAVE_ASAN
#include <sanitizer/asan_interface.h>
#else
#define ASAN_POISON_MEMORY_REGION(addr, size)   ((void)(addr), (void)(size))
#define ASAN_UNPOISON_MEMORY_REGION(addr, size) ((void)(addr), (void)(size))
#endif

#ifdef __cplusplus
#include <cstddef>

// Poison or unpoison a typed object when it covers whole 8-byte ASan shadow
// granules. Compiles to nothing when AddressSanitizer is disabled.
template <typename T>
inline void asan_poison_object([[maybe_unused]] const T *ptr)
{
#ifdef HAVE_ASAN
	if constexpr (sizeof(T) % 8 == 0 && alignof(T) >= 8)
		ASAN_POISON_MEMORY_REGION(ptr, sizeof(T));
#endif
}

template <typename T>
inline void asan_unpoison_object([[maybe_unused]] const T *ptr)
{
#ifdef HAVE_ASAN
	if constexpr (sizeof(T) % 8 == 0 && alignof(T) >= 8)
		ASAN_UNPOISON_MEMORY_REGION(ptr, sizeof(T));
#endif
}

#endif /* __cplusplus */

#endif /* UTIL_ASAN_H */
