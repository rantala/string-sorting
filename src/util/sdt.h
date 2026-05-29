// SPDX-License-Identifier: MIT
// Copyright 2020 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef UTIL_SDT_H
#define UTIL_SDT_H

#ifdef HAVE_SYS_SDT_H
#include <sys/sdt.h>
#else
#define STAP_PROBE(a,b)
#define STAP_PROBE1(a,b,arg1)
#define STAP_PROBE2(a,b,arg1,arg2)
#endif

#endif /* UTIL_SDT_H */
