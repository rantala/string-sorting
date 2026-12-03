// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef VMAINFO_H
#define VMAINFO_H

#include <cstddef>
#include <optional>
#include <string>

struct huge_page_backing {
	std::size_t thp_pmd_bytes = 0;
	std::size_t hugetlb_bytes = 0;
};

struct vma_snapshot {
	std::string description;
	std::optional<huge_page_backing> backing;
};

[[nodiscard]] vma_snapshot vma_info(const void *ptr, std::size_t mapped_bytes);

#endif /* VMAINFO_H */
