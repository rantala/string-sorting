// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef ROUTINE_H
#define ROUTINE_H

#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

struct routine {
	void (*f)(unsigned char **, size_t);
	const char *name;
	const char *desc;
	unsigned multicore : 1;
	unsigned stable : 1; /* Preserves input order for equal strings. */
};

void routine_register(const struct routine *);

#define ROUTINE_REGISTER_IMPL(_func, _desc, _multicore, _stable, _supported) \
	static const struct routine _func##_routine = {                      \
		_func,                                                       \
		#_func,                                                      \
		_desc,                                                       \
		_multicore,                                                  \
		_stable,                                                     \
	};                                                                   \
	static void _func##_register_hook(void)                              \
		__attribute__((constructor));                                \
	static void _func##_register_hook(void)                              \
	{                                                                    \
		if (_supported)                                              \
			routine_register(&_func##_routine);                  \
	}

#define ROUTINE_REGISTER_WHEN(_func, _desc, _multicore, _supported) \
	ROUTINE_REGISTER_IMPL(_func, _desc, _multicore, 0, _supported)

#define ROUTINE_REGISTER_STABLE_WHEN(_func, _desc, _multicore, _supported) \
	ROUTINE_REGISTER_IMPL(_func, _desc, _multicore, 1, _supported)

#define ROUTINE_REGISTER(_func, _desc, _multicore) \
	ROUTINE_REGISTER_WHEN(_func, _desc, _multicore, 1)

#define ROUTINE_REGISTER_SINGLECORE(_func, _desc) \
	ROUTINE_REGISTER(_func, _desc, 0)

#define ROUTINE_REGISTER_MULTICORE(_func, _desc) \
	ROUTINE_REGISTER(_func, _desc, 1)

#define ROUTINE_REGISTER_SINGLECORE_STABLE(_func, _desc) \
	ROUTINE_REGISTER_STABLE_WHEN(_func, _desc, 0, 1)

#define ROUTINE_REGISTER_MULTICORE_STABLE(_func, _desc) \
	ROUTINE_REGISTER_STABLE_WHEN(_func, _desc, 1, 1)

#ifdef __cplusplus
}
#endif

#endif /* ROUTINE_H */
