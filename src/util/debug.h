// SPDX-License-Identifier: MIT
// Copyright 2007-2008 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef UTIL_DEBUG_H
#define UTIL_DEBUG_H

#include <string.h>
#include <stdio.h>

#ifdef __cplusplus
#include <iostream>
#if defined(NDEBUG) || defined(UNIT_TEST)
#define debug_indent
#define debug() if (1) {} else std::cerr
#else
static std::string __debug_indent_str;
#define debug_indent struct DI{std::string&i;DI(std::string&_i):i(_i){i+="    ";}~DI(){i=i.substr(0,i.size()-4);}}__d(__debug_indent_str);
#define debug() std::cerr << __debug_indent_str
#endif
#endif /* __cplusplus */

[[nodiscard]] static inline int
check_result(unsigned char **strings, size_t n)
{
	if (n < 2) return 0;
	size_t wrong = 0;
	size_t identical = 0;
	size_t invalid = 0;
	for (size_t i=0; i < n-1; ++i) {
		if (strings[i] == strings[i+1])
			++identical;
		if (strings[i]==NULL || strings[i+1]==NULL)
			++invalid;
		else if (strcmp((char*)strings[i], (char*)strings[i+1]) > 0)
			++wrong;
	}
	if (identical)
		fprintf(stderr,
			"WARNING: found %zu identical pointers!\n",
			identical);
	if (wrong)
		fprintf(stderr,
			"WARNING: found %zu incorrect orderings!\n",
			wrong);
	if (invalid)
		fprintf(stderr,
			"WARNING: found %zu invalid pointers!\n",
			invalid);
	if (identical || wrong || invalid)
		return 1;
	return 0;
}

#endif //UTIL_DEBUG_H
