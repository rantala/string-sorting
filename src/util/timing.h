// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef TIMING_H
#define TIMING_H

void timing_start(void);
void timing_stop(void);

double gettime_user(void);
double gettime_sys(void);
double gettime_user_sys(void);
double gettime_process_cputime(void);
double gettime_wall_clock(void);

#endif /* TIMING_H */
