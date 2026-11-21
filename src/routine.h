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
};

void routine_register(const struct routine *);

#define ROUTINE_REGISTER_WHEN(_func, _desc, _multicore, _supported) \
	static const struct routine _func##_routine = {             \
		_func,                                              \
		#_func,                                             \
		_desc,                                              \
		_multicore,                                         \
	};                                                          \
	static void _func##_register_hook(void)                     \
		__attribute__((constructor));                       \
	static void _func##_register_hook(void)                     \
	{                                                           \
		if (_supported)                                     \
			routine_register(&_func##_routine);          \
	}

#define ROUTINE_REGISTER(_func, _desc, _multicore) \
	ROUTINE_REGISTER_WHEN(_func, _desc, _multicore, 1)

#define ROUTINE_REGISTER_SINGLECORE(_func, _desc) \
	ROUTINE_REGISTER(_func, _desc, 0)

#define ROUTINE_REGISTER_MULTICORE(_func, _desc) \
	ROUTINE_REGISTER(_func, _desc, 1)

#ifdef __cplusplus
}
#endif

#endif /* ROUTINE_H */
