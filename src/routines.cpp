// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#include "routines.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {

constexpr unsigned ROUTINES_MAX = 256;

const routine *routines[ROUTINES_MAX];
unsigned routine_cnt;

} // namespace

extern "C" void
routine_register(const routine *r)
{
	if (!r)
		std::abort();
	if (!r->name)
		std::abort();
	if (!r->desc)
		std::abort();
	if (routine_cnt >= ROUTINES_MAX)
		std::abort();
	routines[routine_cnt++] = r;
}

std::optional<const routine *>
routine_from_name(std::string_view name)
{
	for (unsigned i = 0; i < routine_cnt; ++i)
		if (name == routines[i]->name)
			return routines[i];
	return std::nullopt;
}

std::pair<const routine *const *, unsigned>
routine_get_all()
{
	std::sort(routines, routines + routine_cnt,
		[](const routine *a, const routine *b) {
			if (a->multicore != b->multicore)
				return a->multicore < b->multicore;
			return std::strcmp(a->name, b->name) < 0;
		});
	return {routines, routine_cnt};
}
