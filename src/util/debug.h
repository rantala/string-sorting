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
inline thread_local std::string __debug_indent_str;
#define debug_indent struct DI{std::string&i;DI(std::string&_i):i(_i){i+="    ";}~DI(){i=i.substr(0,i.size()-4);}}__d(__debug_indent_str);
#define debug() std::cerr << __debug_indent_str
#endif
#endif /* __cplusplus */

#endif //UTIL_DEBUG_H
