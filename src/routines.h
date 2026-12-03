// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef ROUTINES_H
#define ROUTINES_H

#include "routine.h"

#include <optional>
#include <string_view>
#include <utility>

[[nodiscard]] std::optional<const routine *> routine_from_name(std::string_view name);
[[nodiscard]] std::pair<const routine *const *, unsigned> routine_get_all();

#endif /* ROUTINES_H */
