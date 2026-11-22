// SPDX-License-Identifier: MIT
// Copyright 2011 by Tommi Rantala <tt.rantala@gmail.com>

#include "vmainfo.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/* Format the /proc/pid/smaps key-value pairs into two columns:
 *
 * Size:                136 kB
 * Rss:                   8 kB
 * Pss:                   8 kB
 * Shared_Clean:          0 kB
 * Shared_Dirty:          0 kB
 * Private_Clean:         0 kB
 * Private_Dirty:         8 kB
 * Referenced:            8 kB
 * Anonymous:             8 kB
 * AnonHugePages:         0 kB
 * Swap:                  0 kB
 * KernelPageSize:        4 kB
 * MMUPageSize:           4 kB
 * Locked:                0 kB
 *
 * =>
 *
 * Size:             390636 kB  |  Referenced:       390636 kB
 * Rss:              390636 kB  |  Anonymous:        390636 kB
 * Pss:              390636 kB  |  AnonHugePages:         0 kB
 * Shared_Clean:          0 kB  |  Swap:                  0 kB
 * Shared_Dirty:          0 kB  |  KernelPageSize:        4 kB
 * Private_Clean:         0 kB  |  MMUPageSize:           4 kB
 * Private_Dirty:    390636 kB  |  Locked:                0 kB
 */

namespace {

struct Entry {
	std::string header;
	std::vector<std::string> pairs;
	unsigned long start = 0;
	unsigned long end = 0;
	huge_page_backing backing;
};

void
add_backing(huge_page_backing &backing, const std::string &line)
{
	char field[32];
	std::size_t kib;
	if (std::sscanf(line.c_str(), "%31[^:]: %zu kB", field, &kib) != 2)
		return;
	const std::string_view name(field);
	if (name == "AnonHugePages" || name == "ShmemPmdMapped" || name == "FilePmdMapped")
		backing.thp_pmd_bytes += kib * 1024;
	if (name == "Shared_Hugetlb" || name == "Private_Hugetlb")
		backing.hugetlb_bytes += kib * 1024;
}

Entry
find_entry(unsigned long target)
{
	Entry e;
	std::ifstream f("/proc/self/smaps");
	if (!f) return e;
	for (std::string line; std::getline(f, line); ) {
		unsigned long a, b;
		if (std::sscanf(line.c_str(), "%lx-%lx", &a, &b) != 2)
			continue;
		if (!(a <= target && target < b))
			continue;
		e.start = a;
		e.end = b;
		e.header = std::move(line);
		while (std::getline(f, line)) {
			if (line.empty()) break;
			if (line[0] < 'A' || line[0] > 'Z') break;
			if (line.find(':') == std::string::npos) break;
			add_backing(e.backing, line);
			e.pairs.push_back(std::move(line));
		}
		break;
	}
	return e;
}

std::string
format(const Entry &e)
{
	if (e.header.empty()) return std::string();
	std::ostringstream out;
	out << "    " << e.header << '\n';
	const size_t n = e.pairs.size();
	const size_t half = n / 2;
	for (size_t i = 0, j = half; i < half; ++i, ++j)
		out << "    " << e.pairs[i] << "  |  " << e.pairs[j] << '\n';
	if (half * 2 < n)
		out << "    " << e.pairs.back() << '\n';
	return out.str();
}

} // namespace

vma_snapshot
vma_info(const void *ptr, std::size_t mapped_bytes)
{
	const auto target = reinterpret_cast<unsigned long>(ptr);
	const auto entry = find_entry(target);
	vma_snapshot snapshot{format(entry), std::nullopt};
	if (entry.pairs.empty() || mapped_bytes > entry.end - target)
		return snapshot;

	// An enclosing VMA can include other allocations. Its nonzero totals
	// only describe this allocation when the bounds match.
	if ((entry.start == target && mapped_bytes == entry.end - target) ||
	    (entry.backing.thp_pmd_bytes == 0 && entry.backing.hugetlb_bytes == 0))
		snapshot.backing = entry.backing;
	return snapshot;
}
