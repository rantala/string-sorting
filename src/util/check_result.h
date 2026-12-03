// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#ifndef UTIL_CHECK_RESULT_H
#define UTIL_CHECK_RESULT_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

// Errors found in sorted output. Each first_* field is the position of the
// first error of its kind, or SIZE_MAX if there is none.
struct check_report {
	size_t outside = 0;    // pointers outside the input text
	size_t unexpected = 0; // duplicated pointers, or pointers to no input string
	size_t misordered = 0; // adjacent pairs in the wrong order
	size_t first_outside = SIZE_MAX;
	size_t first_unexpected = SIZE_MAX;
	size_t first_misordered = SIZE_MAX;

	bool ok() const { return !outside && !unexpected && !misordered; }
};

// Checks that sorted output is in order and is a permutation of the input.
// Construct before sorting: the constructor records which offsets of the text
// start an input string, using one bit per byte of text. The input strings
// must start at distinct offsets within the text.
class result_checker {
public:
	result_checker(const unsigned char *text, size_t text_len,
	               unsigned char *const *strings, size_t n);

	// Checks the sorted output. Can be called only once.
	check_report check(unsigned char *const *strings, size_t n);

private:
	bool in_text(const unsigned char *s) const;

	const unsigned char *text_;
	size_t text_len_;
	size_t n_;
	std::vector<uint64_t> unseen_; // input strings not yet found in the output
};

// Prints a warning for each kind of error in the report.
void print_check_report(FILE *fp, const check_report &report,
                        unsigned char *const *strings);

#endif // UTIL_CHECK_RESULT_H
