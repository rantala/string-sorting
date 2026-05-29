// SPDX-License-Identifier: MIT
// Copyright 2007-2008,2011 by Tommi Rantala <tt.rantala@gmail.com>

#include "timing.h"

#include <ctime>
#include <sys/resource.h>
#include <sys/time.h>

namespace {

timespec process_cputime_start;
timespec process_cputime_stop;
timespec monotonic_start;
timespec monotonic_stop;
rusage   startclock;
rusage   stopclock;

double
ms_between(const timespec &a, const timespec &b)
{
	return (b.tv_nsec / 1000000.0 + 1000.0 * b.tv_sec)
	     - (a.tv_nsec / 1000000.0 + 1000.0 * a.tv_sec);
}

double
ms_between(const timeval &a, const timeval &b)
{
	timeval d;
	timersub(&b, &a, &d);
	return d.tv_sec * 1000.0 + d.tv_usec / 1000.0;
}

} // namespace

void
timing_start(void)
{
	getrusage(RUSAGE_SELF, &startclock);
	clock_gettime(CLOCK_MONOTONIC,            &monotonic_start);
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID,   &process_cputime_start);
}

void
timing_stop(void)
{
	getrusage(RUSAGE_SELF, &stopclock);
	clock_gettime(CLOCK_MONOTONIC,            &monotonic_stop);
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID,   &process_cputime_stop);
}

double
gettime_wall_clock(void)
{
	return ms_between(monotonic_start, monotonic_stop);
}

double
gettime_user(void)
{
	return ms_between(startclock.ru_utime, stopclock.ru_utime);
}

double
gettime_sys(void)
{
	return ms_between(startclock.ru_stime, stopclock.ru_stime);
}

double
gettime_user_sys(void)
{
	return gettime_user() + gettime_sys();
}

double
gettime_process_cputime(void)
{
	return ms_between(process_cputime_start, process_cputime_stop);
}
