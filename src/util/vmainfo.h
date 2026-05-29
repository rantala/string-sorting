// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef VMAINFO_H
#define VMAINFO_H

#include <string>

[[nodiscard]] std::string vma_info(const void *ptr);

#endif /* VMAINFO_H */
