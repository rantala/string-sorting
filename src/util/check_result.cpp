// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#include "check_result.h"

#include <cassert>
#include <cstring>
#include <string>

result_checker::result_checker(const unsigned char *text, size_t text_len,
                               unsigned char *const *strings, size_t n)
	: text_(text), text_len_(text_len), n_(n),
	  unseen_((text_len + 63) / 64)
{
	for (size_t i = 0; i < n; ++i) {
		assert(in_text(strings[i]));
		const size_t offset = strings[i] - text;
		assert(!(unseen_[offset / 64] & (uint64_t(1) << (offset % 64))));
		unseen_[offset / 64] |= uint64_t(1) << (offset % 64);
	}
}

bool
result_checker::in_text(const unsigned char *s) const
{
	// Compare as integers: pointers into other objects are not ordered.
	return uintptr_t(s) - uintptr_t(text_) < text_len_;
}

check_report
result_checker::check(unsigned char *const *strings, size_t n)
{
	assert(n == n_);
	check_report report;
	for (size_t i = 0; i < n; ++i) {
		if (!in_text(strings[i])) {
			if (!report.outside++)
				report.first_outside = i;
			continue;
		}
		const size_t offset = strings[i] - text_;
		uint64_t &word = unseen_[offset / 64];
		const uint64_t bit = uint64_t(1) << (offset % 64);
		if (word & bit) {
			word &= ~bit;
		} else if (!report.unexpected++) {
			report.first_unexpected = i;
		}
	}
	for (size_t i = 1; i < n; ++i) {
		if (!in_text(strings[i - 1]) || !in_text(strings[i]))
			continue;
		if (std::strcmp(reinterpret_cast<const char *>(strings[i - 1]),
		                reinterpret_cast<const char *>(strings[i])) > 0
		    && !report.misordered++)
			report.first_misordered = i - 1;
	}
	return report;
}

// Returns the string as a quoted C string literal, truncated to max bytes.
static std::string
quoted(const unsigned char *s, size_t max = 60)
{
	std::string out = "\"";
	size_t i = 0;
	for (; s[i] && i < max; ++i) {
		const unsigned char c = s[i];
		if (c == '"' || c == '\\') {
			out += '\\';
			out += char(c);
		} else if (c >= 0x20 && c < 0x7f) {
			out += char(c);
		} else {
			char hex[5];
			std::snprintf(hex, sizeof(hex), "\\x%02x", c);
			out += hex;
		}
	}
	out += '"';
	if (s[i])
		out += "...";
	return out;
}

void
print_check_report(FILE *fp, const check_report &report,
                   unsigned char *const *strings)
{
	if (report.misordered) {
		const size_t i = report.first_misordered;
		std::fprintf(fp,
			"WARNING: found %zu incorrect orderings, first at position %zu:\n"
			"    [%zu] %s\n"
			"    [%zu] %s\n",
			report.misordered, i,
			i, quoted(strings[i]).c_str(),
			i + 1, quoted(strings[i + 1]).c_str());
	}
	if (report.outside)
		std::fprintf(fp,
			"WARNING: found %zu pointers outside the input, "
			"first at position %zu\n",
			report.outside, report.first_outside);
	if (report.unexpected)
		std::fprintf(fp,
			"WARNING: found %zu duplicated pointers or pointers to no "
			"input string, first at position %zu\n",
			report.unexpected, report.first_unexpected);
	if (report.outside || report.unexpected)
		std::fprintf(fp,
			"WARNING: %zu input strings are missing from the output\n",
			report.outside + report.unexpected);
}
