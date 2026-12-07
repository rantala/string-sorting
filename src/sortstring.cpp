// SPDX-License-Identifier: MIT
// Copyright 2007-2008,2011,2020 by Tommi Rantala <tt.rantala@gmail.com>

#include "timing.h"
#include "vmainfo.h"
#include "routines.h"
#include "cpus_allowed.h"
#include "util/check_result.h"
#include "util/sdt.h"

#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <dlfcn.h>
#include <fcntl.h>
#include <getopt.h>
#include <libgen.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

enum class page_mode { system_default, thp, hugetlb };

const char *
page_mode_name(page_mode mode)
{
	switch (mode) {
	case page_mode::thp:     return "thp";
	case page_mode::hugetlb: return "hugetlb";
	default:                 return "default";
	}
}

bool
select_page_mode(page_mode &mode, page_mode requested, const char *region)
{
	if (mode != page_mode::system_default && mode != requested) {
		std::fprintf(stderr, "ERROR: --thp-%s and --hugetlb-%s are mutually exclusive.\n",
			region, region);
		return false;
	}
	mode = requested;
	return true;
}

struct {
	const routine *r          = nullptr;
	std::string write_filename;
	std::string json_stats_filename;
	std::string alloc_stats_filename;
	std::string input_filename;
	bool suffixsorting    = false;
	bool check_result     = false;
	bool write            = false;
	page_mode text_pages = page_mode::system_default;
	page_mode pointer_pages = page_mode::system_default;
	bool text_raw         = false;
	int perf_control_fd   = -1;
	int perf_ack_fd       = -1;
} opts;

FILE *log_file;

struct allocation_tracker {
	using toggle_function = void (*)();
	using dump_function = int (*)(const char *);

	toggle_function enable;
	toggle_function disable;
	dump_function dump;

	explicit operator bool() const { return enable && disable && dump; }
};

allocation_tracker
find_allocation_tracker()
{
	if (opts.alloc_stats_filename.empty())
		return {};
	return {
		reinterpret_cast<allocation_tracker::toggle_function>(dlsym(RTLD_DEFAULT, "sortalloc_enable")),
		reinterpret_cast<allocation_tracker::toggle_function>(dlsym(RTLD_DEFAULT, "sortalloc_disable")),
		reinterpret_cast<allocation_tracker::dump_function>(dlsym(RTLD_DEFAULT, "sortalloc_dump")),
	};
}

void
open_log_file(void)
{
	if (log_file)
		return;
	std::string log_fn = "sortstring_log";
	if (const char *host = std::getenv("HOSTNAME"); host && *host) {
		log_fn += '_';
		log_fn += host;
	}
	log_file = std::fopen(log_fn.c_str(), "a");
	if (log_file)
		setlinebuf(log_file);
}

bool
parse_perf_control_fds(const char *arg)
{
	const char *end = arg + std::strlen(arg);
	const auto control = std::from_chars(arg, end, opts.perf_control_fd);
	if (control.ec != std::errc{} || opts.perf_control_fd < 0)
		return false;

	opts.perf_ack_fd = -1;
	if (control.ptr == end)
		return true;
	if (*control.ptr != ',')
		return false;

	const auto ack = std::from_chars(control.ptr + 1, end, opts.perf_ack_fd);
	return ack.ec == std::errc{} && ack.ptr == end && opts.perf_ack_fd >= 0 &&
	       opts.perf_ack_fd != opts.perf_control_fd;
}

void
perf_control_write(int fd, const char *msg)
{
	ssize_t len = (ssize_t)std::strlen(msg);
	ssize_t ret;
	do {
		ret = write(fd, msg, len);
	} while (ret < 0 && errno == EINTR);
	if (ret != len) {
		int err = errno;
		std::fprintf(stderr,
			"ERROR: perf control fd write %s failed (ret=%zd, errno=%d): %s\n",
			msg, ret, err, std::strerror(err));
		if (log_file)
			std::fprintf(log_file,
				"FATAL: perf control fd write %s failed (ret=%zd, errno=%d): %s\n",
				msg, ret, err, std::strerror(err));
		std::exit(1);
	}
}

void
perf_control_command(const char *msg)
{
	perf_control_write(opts.perf_control_fd, msg);
	if (opts.perf_ack_fd < 0)
		return;

	// Both perf and its workload inherit the pipe ends. Bound the wait
	// because a missing acknowledgement may never produce EOF.
	constexpr int ack_timeout_ms = 5000;
	pollfd ack_fd{opts.perf_ack_fd, POLLIN, 0};
	int ready;
	do {
		ready = poll(&ack_fd, 1, ack_timeout_ms);
	} while (ready < 0 && errno == EINTR);
	if (ready == 0) {
		std::fprintf(stderr, "ERROR: timed out waiting for perf acknowledgement\n");
		std::exit(1);
	}
	if (ready < 0 || !(ack_fd.revents & POLLIN)) {
		std::fprintf(stderr, "ERROR: unable to read perf acknowledgement fd\n");
		std::exit(1);
	}

	// perf sends the whole acknowledgement in one write and may include a NUL.
	constexpr char expected[] = "ack\n";
	char ack[sizeof expected]{};
	ssize_t n;
	do {
		n = read(opts.perf_ack_fd, ack, sizeof ack);
	} while (n < 0 && errno == EINTR);
	if (n < static_cast<ssize_t>(sizeof expected - 1) ||
	    std::memcmp(ack, expected, sizeof expected) != 0) {
		std::fprintf(stderr, "ERROR: invalid perf acknowledgement\n");
		std::exit(1);
	}
}

std::string
bazename(std::string_view fname)
{
	std::string copy(fname);
	return basename(copy.data());
}

struct mapping {
	void *data;
	size_t bytes;
};

size_t
hugetlb_page_size()
{
	FILE *info = std::fopen("/proc/meminfo", "r");
	if (info) {
		size_t kib = 0;
		for (char line[256]; std::fgets(line, sizeof line, info); )
			if (std::sscanf(line, "Hugepagesize: %zu kB", &kib) == 1)
				break;
		std::fclose(info);
		if (kib != 0 && kib <= std::numeric_limits<size_t>::max() / 1024)
			return kib * 1024;
	}
	std::fprintf(stderr, "ERROR: unable to determine the default HugeTLB page size from /proc/meminfo.\n");
	std::exit(1);
}

size_t
mapping_length(size_t bytes, page_mode mode)
{
	size_t page_size = getpagesize();
	if (mode == page_mode::hugetlb) {
		static const size_t huge_page_size = hugetlb_page_size();
		page_size = huge_page_size;
	}
	const size_t remainder = bytes % page_size;
	const size_t padding = remainder ? page_size - remainder : 0;
	if (bytes > std::numeric_limits<size_t>::max() - padding) {
		std::fprintf(stderr, "ERROR: mapping length overflow.\n");
		std::exit(1);
	}
	return bytes + padding;
}

[[nodiscard]] mapping
alloc_bytes(size_t bytes, page_mode mode, const char *name)
{
	int map_flags = MAP_ANONYMOUS | MAP_PRIVATE;
	if (mode == page_mode::hugetlb)
		map_flags |= MAP_HUGETLB;
	const size_t length = mapping_length(bytes, mode);
	void *p = mmap(nullptr, length, PROT_READ | PROT_WRITE, map_flags, -1, 0);
	if (p == MAP_FAILED) {
		const int error = errno;
		std::fprintf(stderr, "ERROR: unable to mmap %s (%zu bytes%s): %s.\n",
			name, length, mode == page_mode::hugetlb ? ", HugeTLB" : "",
			std::strerror(error));
		std::exit(1);
	}
#if defined(PR_SET_VMA) && defined(PR_SET_VMA_ANON_NAME)
	// Keep the anonymous input mappings separate in smaps.
	if (mode != page_mode::hugetlb)
		prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, p, length, name);
#endif
	if (mode == page_mode::thp && madvise(p, length, MADV_HUGEPAGE) != 0) {
		std::fprintf(stderr, "ERROR: MADV_HUGEPAGE failed for %s: %s.\n",
			name, std::strerror(errno));
		std::exit(1);
	}
	return {p, length};
}

[[nodiscard]] mapping
alloc_pointers(size_t num)
{
	if (num > std::numeric_limits<size_t>::max() / sizeof(unsigned char *)) {
		std::fprintf(stderr, "ERROR: string pointer array size overflow.\n");
		std::exit(1);
	}
	return alloc_bytes(num * sizeof(unsigned char *), opts.pointer_pages, "sortstring-ptrs");
}

bool
unmap_input(mapping region, const char *name)
{
	if (munmap(region.data, region.bytes) == 0)
		return true;
	std::fprintf(stderr, "ERROR: unable to munmap %s (%zu bytes): %s.\n",
		name, region.bytes, std::strerror(errno));
	return false;
}

[[nodiscard]] off_t
file_size(int fd)
{
	off_t size = lseek(fd, 0, SEEK_END);
	if (size == -1) {
		std::fprintf(stderr,
			"ERROR: unable to lseek() input file: %s.\n",
			std::strerror(errno));
		std::exit(1);
	}
	if (lseek(fd, 0, SEEK_SET) == -1) {
		std::fprintf(stderr,
			"ERROR: unable to lseek() input file: %s.\n",
			std::strerror(errno));
		std::exit(1);
	}
	return size;
}

mapping
input_copy(const char *fname, size_t &text_len)
{
	int fd = open(fname, O_RDONLY);
	if (fd == -1) {
		std::fprintf(stderr,
			"ERROR: unable to open() input file '%s': %s.\n",
			fname, std::strerror(errno));
		std::exit(1);
	}
	off_t filesize = file_size(fd);
	if (filesize <= 0) {
		std::fprintf(stderr,
			"ERROR: input file '%s' empty.\n",
			fname);
		std::exit(1);
	}
	const auto region = alloc_bytes(filesize, opts.text_pages, "sortstring-text");
	auto *text = static_cast<unsigned char *>(region.data);
	const size_t block_size = 128*1024;
	for (size_t i=0; i < (size_t)filesize; ) {
		size_t r = (size_t)filesize - i;
		if (r > block_size)
			r = block_size;
		ssize_t ret = read(fd, &text[i], r);
		if (ret < 0) {
			if (errno == EINTR)
				continue;
			std::fprintf(stderr, "ERROR: failed read() "
				"from input file '%s': %s.\n",
				fname, std::strerror(errno));
			std::exit(1);
		} else if (ret == 0) {
			std::fprintf(stderr, "ERROR: EOF read() before reading "
				"whole input file '%s': %s.\n",
				fname, std::strerror(errno));
			std::exit(1);
		}
		i += ret;
	}
	if (close(fd) == -1) {
		std::fprintf(stderr,
			"ERROR: unable to close() input file '%s': %s.\n",
			fname, std::strerror(errno));
		std::exit(1);
	}
	text_len = filesize;
	return region;
}

/* mmap() input data that is in raw format (uses NULL bytes for delimiting
 * strings). */
mapping
input_mmap(const char *fname, size_t &text_len)
{
	int fd = open(fname, O_RDONLY);
	if (fd == -1) {
		std::fprintf(stderr,
			"ERROR: unable to open() input file '%s': %s.\n",
			fname, std::strerror(errno));
		std::exit(1);
	}
	off_t filesize = file_size(fd);
	if (filesize <= 0) {
		std::fprintf(stderr,
			"ERROR: input file '%s' empty.\n",
			fname);
		std::exit(1);
	}
	const size_t length = mapping_length(filesize, page_mode::system_default);
	void *raw = mmap(nullptr, length, PROT_READ, MAP_PRIVATE, fd, 0);
	if (raw == MAP_FAILED) {
		std::fprintf(stderr,
			"ERROR: unable to mmap input file '%s': %s.\n",
			fname, std::strerror(errno));
		std::exit(1);
	}
	if (close(fd) == -1) {
		std::fprintf(stderr,
			"ERROR: unable to close() input file '%s': %s.\n",
			fname, std::strerror(errno));
		std::exit(1);
	}
	text_len = filesize;
	return {raw, length};
}

mapping
readbytes(const char *fname, size_t &text_len)
{
	if (opts.text_raw && opts.text_pages == page_mode::system_default)
		return input_mmap(fname, text_len);
	return input_copy(fname, text_len);
}

mapping
create_strings_delim(unsigned char *text, size_t text_len, int delim,
		size_t &strings_cnt)
{
	const unsigned char d = static_cast<unsigned char>(delim);
	size_t strs_cnt = 0;
	size_t idx = 0;
	for (; idx + 255 <= text_len; idx += 255) {
		unsigned char blk = 0;
		for (unsigned k = 0; k < 255; ++k)
			blk += (text[idx + k] == d);
		strs_cnt += blk;
	}
	for (; idx < text_len; ++idx)
		strs_cnt += (text[idx] == d);
	if (strs_cnt == 0) {
		std::fprintf(stderr,
			"ERROR: unable to read any lines from the input "
			"file.\n");
		std::exit(1);
	}
	const auto region = alloc_pointers(strs_cnt);
	auto **strs = static_cast<unsigned char **>(region.data);
	unsigned char *line_start = text;
	if (text_len / strs_cnt >= 16) {
		unsigned char *const end = text + text_len;
		size_t j = 0;
		for (unsigned char *p = text; p < end; p = line_start) {
			p = static_cast<unsigned char *>(std::memchr(p, d, end - p));
			if (!p)
				break;
			strs[j++] = line_start;
			line_start = p + 1;
			if (d != '\0')
				*p = '\0';
		}
	} else {
		for (size_t j = 0, i = 0; i < text_len; ++i) {
			if (text[i] == d) {
				strs[j++] = line_start;
				line_start = text + i + 1;
				if (d != '\0')
					text[i] = '\0';
			}
		}
	}
	strings_cnt = strs_cnt;
	return region;
}

mapping
create_strings(unsigned char *text, size_t text_len,
		size_t &strings_cnt)
{
	return create_strings_delim(text, text_len, opts.text_raw ? '\0' : '\n', strings_cnt);
}

mapping
create_suffixes(unsigned char *text, size_t text_len,
		size_t &strings_cnt)
{
	const auto region = alloc_pointers(text_len);
	auto **strs = static_cast<unsigned char **>(region.data);
	for (size_t i=0; i < text_len; ++i)
		strs[i] = text+i;
	strings_cnt = text_len;
	return region;
}

void
write_result(unsigned char **strings, size_t n)
{
	if (opts.write_filename.empty()) {
		const char *username = std::getenv("USERNAME");
		if (!username)
			username = "";
		opts.write_filename = "/tmp/";
		opts.write_filename += username;
		opts.write_filename += "/alg.out";
	}
	FILE *fp = std::fopen(opts.write_filename.c_str(), "w");
	if (!fp) {
		std::fprintf(stderr,
			"WARNING: --write failed: "
			"unable to open file for writing!\n");
		return;
	}
	for (size_t i=0; i < n; ++i) {
		std::fputs(reinterpret_cast<const char *>(strings[i]), fp);
		std::fputc('\n', fp);
	}
	std::fclose(fp);
	std::fprintf(stderr, "Wrote sorted output to '%s'.\n",
			opts.write_filename.c_str());
}

void
print_timing_results()
{
	std::printf("%10.2f ms : wall-clock\n", gettime_wall_clock());
	std::printf("%10.2f ms : user\n", gettime_user());
	std::printf("%10.2f ms : sys\n", gettime_sys());
	std::printf("%10.2f ms : user+sys\n", gettime_user_sys());
	std::printf("%10.2f ms : PROCESS_CPUTIME\n", gettime_process_cputime());
}

std::string
json_escape(std::string_view s)
{
	std::string out;
	out.reserve(s.size() + 2);
	for (unsigned char c : s) {
		switch (c) {
		case '"':  out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\b': out += "\\b";  break;
		case '\f': out += "\\f";  break;
		case '\n': out += "\\n";  break;
		case '\r': out += "\\r";  break;
		case '\t': out += "\\t";  break;
		default:
			if (c < 0x20) {
				char buf[8];
				std::snprintf(buf, sizeof buf, "\\u%04x", c);
				out += buf;
			} else {
				out += static_cast<char>(c);
			}
		}
	}
	return out;
}

struct input_vmas {
	vma_snapshot text;
	vma_snapshot pointers;
};

std::string
page_stats_json(page_mode mode, const vma_snapshot &vma)
{
	const auto &backing = vma.backing;
	return std::string("{\"requested\": \"") + page_mode_name(mode) +
		"\", \"thp_pmd_bytes\": " + (backing ? std::to_string(backing->thp_pmd_bytes) : "null") +
		", \"hugetlb_bytes\": " + (backing ? std::to_string(backing->hugetlb_bytes) : "null") +
		"}";
}

bool
write_json_stats(size_t n, const input_vmas &vmas)
{
	FILE *fp = std::fopen(opts.json_stats_filename.c_str(), "w");
	if (!fp) {
		std::fprintf(stderr,
			"ERROR: --json-stats failed: unable to open '%s' "
			"for writing: %s\n",
			opts.json_stats_filename.c_str(), std::strerror(errno));
		return false;
	}
	const int written = std::fprintf(fp,
		"{\n"
		"  \"algorithm\": \"%s\",\n"
		"  \"multicore\": %s,\n"
		"  \"core_mode\": \"%s\",\n"
		"  \"input\": \"%s\",\n"
		"  \"input_path\": \"%s\",\n"
		"  \"n_strings\": %zu,\n"
		"  \"memory_pages\": {\n"
		"    \"text\": %s,\n"
		"    \"pointers\": %s\n"
		"  },\n"
		"  \"wall_ms\": %.6f,\n"
		"  \"user_ms\": %.6f,\n"
		"  \"sys_ms\": %.6f,\n"
		"  \"user_sys_ms\": %.6f,\n"
		"  \"cputime_ms\": %.6f\n"
		"}\n",
		json_escape(opts.r->name).c_str(),
		opts.r->multicore ? "true" : "false",
		opts.r->multicore ? "multi" : "single",
		json_escape(bazename(opts.input_filename)).c_str(),
		json_escape(opts.input_filename).c_str(),
		n,
		page_stats_json(opts.text_pages, vmas.text).c_str(),
		page_stats_json(opts.pointer_pages, vmas.pointers).c_str(),
		gettime_wall_clock(),
		gettime_user(),
		gettime_sys(),
		gettime_user_sys(),
		gettime_process_cputime());
	const int write_errno = errno;
	const int closed = std::fclose(fp);
	if (written < 0 || closed == EOF) {
		std::fprintf(stderr, "ERROR: unable to write timing stats '%s': %s\n",
			opts.json_stats_filename.c_str(), std::strerror(written < 0 ? write_errno : errno));
		return false;
	}
	return true;
}

int
run(const routine *r, const unsigned char *text, size_t text_len,
    unsigned char **strings, size_t n, const input_vmas &vmas)
{
	int ret = 0;
	// Record the input for --check before anything is measured.
	std::optional<result_checker> checker;
	if (opts.check_result)
		checker.emplace(text, text_len, strings, n);
	const auto tracker = find_allocation_tracker();
	std::puts("Timing ...");
	if (opts.perf_control_fd >= 0)
		perf_control_command("enable\n");
	if (tracker)
		tracker.enable();
	STAP_PROBE2(sortstring, routine_start, r->name, n);
	timing_start();
	r->f(strings, n);
	timing_stop();
	STAP_PROBE2(sortstring, routine_done, r->name, n);
	if (tracker)
		tracker.disable();
	if (opts.perf_control_fd >= 0)
		perf_control_command("disable\n");
	print_timing_results();
	if (!opts.json_stats_filename.empty() && !write_json_stats(n, vmas))
		ret = 1;
	if (tracker && tracker.dump(opts.alloc_stats_filename.c_str()) != 0)
		ret = 1;
	if (checker) {
		const check_report report = checker->check(strings, n);
		if (report.ok()) {
			std::fprintf(stderr, "Check: GOOD\n");
		} else {
			print_check_report(stderr, report, strings);
			ret = 1;
		}
	}
	if (opts.write)
		write_result(strings, n);
	return ret;
}

void
print_alg_names_and_descs(void)
{
	auto [routines, routines_cnt] = routine_get_all();
	unsigned i = 0;
	if (routines[0]->multicore == 0) {
		std::puts(":: SINGLE CORE ROUTINES ::::::::::::::::::::::::::::::::::::::::::::::::::::::::");
		std::puts(":: NAME :::::::::::::::::::::: DESCRIPTION :::::::::::::::::::::::::::::::::::::");
		for (i=0; i < routines_cnt && routines[i]->multicore == 0; ++i)
			if (std::strlen(routines[i]->name) > 30) {
				std::printf("%s\n", routines[i]->name);
				std::printf("%30s %s\n", "", routines[i]->desc);
			} else
				std::printf("%-30s %s\n", routines[i]->name, routines[i]->desc);
	}
	if (i < routines_cnt && routines[i]->multicore) {
		if (i)
			std::puts("");
		std::puts(":: MULTI CORE ROUTINES :::::::::::::::::::::::::::::::::::::::::::::::::::::::::");
		std::puts(":: NAME :::::::::::::::::::::: DESCRIPTION :::::::::::::::::::::::::::::::::::::");
		for (; i < routines_cnt; ++i)
			if (std::strlen(routines[i]->name) > 30) {
				std::printf("%s\n", routines[i]->name);
				std::printf("%30s %s\n", "", routines[i]->desc);
			} else
				std::printf("%-30s %s\n", routines[i]->name, routines[i]->desc);
	}
}

void
print_alg_names_json()
{
	auto [routines, routines_cnt] = routine_get_all();
	std::printf("{\n");
	for (unsigned i = 0; i < routines_cnt; ++i) {
		std::printf("  \"%s\": {\"description\": \"%s\", \"multicore\": %s}%s\n",
		            json_escape(routines[i]->name).c_str(),
		            json_escape(routines[i]->desc).c_str(),
		            routines[i]->multicore ? "true" : "false",
		            i + 1 == routines_cnt ? "" : ",");
	}
	std::printf("}\n");
}

void
print_alg_names(void)
{
	auto [routines, routines_cnt] = routine_get_all();
	for (unsigned i=0; i < routines_cnt; ++i)
		std::puts(routines[i]->name);
}

void
routine_information(const routine *r)
{
	std::printf("Routine (%s): %s\n",
			r->multicore ? "multi core" : "single core",
			r->name);
	std::printf("    \"%s\"\n", r->desc);
	std::printf("\n");
}

void
input_information(size_t text_len, size_t strings_len, const input_vmas &vmas)
{
	size_t input_mb = text_len / (1024*1024);
	size_t input_kb = text_len / 1024;
	if (input_mb)
		std::printf("    size: %zu MB (%zu kB, %zu bytes)\n",
				input_mb, input_kb, text_len);
	else if (input_kb)
		std::printf("    size: %zu kB (%zu bytes)\n",
				input_kb, text_len);
	else
		std::printf("    size: %zu bytes\n", text_len);
	std::printf("    strings: %zu\n", strings_len);
	std::puts("");
	const auto &vma_info_text = vmas.text.description;
	const auto &vma_info_strings = vmas.pointers.description;
	if (vma_info_text == vma_info_strings) {
		std::puts("VMA information for text and string pointer arrays:");
		std::puts(vma_info_text.c_str());
	} else {
		std::puts("VMA information for text array:");
		std::puts(vma_info_text.c_str());
		std::puts("VMA information for string pointer array:");
		std::puts(vma_info_strings.c_str());
	}
}

void
cpu_information(void)
{
	std::string cpus_al = cpus_allowed_list();
	auto [cpus, cpus_setsize, maxcpu] = cpus_allowed();
	if (cpus_al.empty() && !cpus)
		return;
	std::printf("CPU information:\n");
	if (!cpus_al.empty())
		std::printf("    CPUs allowed: %s\n", cpus_al.c_str());
	if (auto boost = cpu_boost_enabled())
		std::printf("    Turbo/boost: %s\n", *boost ? "on" : "off");
	for (int i=0; i < maxcpu; ++i) {
		if (!CPU_ISSET_S(i, cpus_setsize, cpus))
			continue;
		const cpu_info info = cpu_info_for(i);
		std::printf("    CPU%d", i);
		switch (info.klass) {
		case cpu_info::core_class::performance: std::printf(" (P-core)"); break;
		case cpu_info::core_class::efficiency:  std::printf(" (E-core)"); break;
		case cpu_info::core_class::unknown: break;
		}
		if (info.scaling_min_khz && info.scaling_max_khz)
			std::printf(", scaling [%dMHz .. %dMHz]",
					*info.scaling_min_khz/1000,
					*info.scaling_max_khz/1000);
		if (info.hw_max_khz && info.scaling_max_khz &&
		    *info.hw_max_khz > *info.scaling_max_khz)
			std::printf(", hw peak %dMHz", *info.hw_max_khz/1000);
		std::puts("");
	}
	std::putchar('\n');
	if (cpus)
		CPU_FREE(cpus);
}

void
usage(void)
{
	std::puts(
	     "String sorting\n"
	     "--------------\n"
	     "\n"
	     "Usage: ./sortstring [options] <algorithm> <filename>\n"
	     "\n"
	     "Options:\n"
	     "   --check          : Check that the output is sorted and is a permutation\n"
	     "                      of the input. Prints a warning for each kind of error\n"
	     "                      and exits with status 1 if errors are found. Uses one\n"
	     "                      bit of memory per input byte.\n"
	     "   --perf-ctrl-fd=FD[,ACK_FD]\n"
	     "                      Enable perf before sorting and disable it after sorting.\n"
	     "                      Wait for acknowledgements if ACK_FD is supplied.\n"
	     "                      See perf --control option.\n"
	     "   -A,--algs        : Prints algorithm names and descriptions.\n"
	     "   --algs-json      : Prints algorithm names and descriptions as JSON.\n"
	     "   -L,--alg-names   : Prints algorithm names, useful for scripts.\n"
	     "                      Example:\n"
	     "                         for N in `./sortstring -L` ; do\n"
	     "                                   ./sortstring $N input ; done\n"
	     "   --suffix-sorting : Treat input as text, and sort each suffix of the text.\n"
	     "                      Can be _very_ slow.\n"
	     "   --write          : Writes sorted output to `/tmp/$USERNAME/alg.out'\n"
	     "   --write=outfile  : Writes sorted output to `outfile'\n"
	     "   --json-stats=FILE: Write timing and input page backing to FILE as JSON.\n"
	     "                      The input filename must be valid UTF-8.\n"
	     "   --alloc-stats=FILE Write per-sort allocation stats (peak, total, call\n"
	     "                      counts) to FILE. Requires LD_PRELOAD of\n"
	     "                      libsortalloc.so; otherwise the option is a no-op.\n"
	     "   --thp-text       : Copy input text into memory advised for THP.\n"
	     "   --thp-ptrs       : Advise THP for the string pointer array.\n"
	     "                      The advice must succeed. The kernel may use base pages.\n"
	     "   --hugetlb-text   : Require HugeTLB for the input text.\n"
	     "   --hugetlb-ptrs   : Require HugeTLB for the string pointer array.\n"
	     "   --raw            : The input file is in raw format: strings are delimited\n"
	     "                      with NULL bytes instead of newlines.\n"
	     "\n"
	     "Examples:\n"
	     "   # Get list of what is available:\n"
	     "   ./sortstring -A\n"
	     "\n"
	     "   # Sort input file with quicksort:\n"
	     "   ./sortstring quicksort ~/testdata/testfile1\n"
	     "\n"
	     "   # Sort all suffixes of of the given text file with quicksort:\n"
	     "   ./sortstring --check --suffix-sorting quicksort ~/testdata/text\n"
	     "\n"
	     "   # Perf tool and control file descriptor:\n"
	     "   mkfifo ctrl ack && exec 9<>ctrl 8<>ack && rm ctrl ack\n"
	     "   perf stat --delay=-1 --control=fd:9,8"
	     " -- ./sortstring --perf-ctrl-fd=9,8 quicksort testfile"
	     "\n");
}

void
print_cmdline(int argc, char **argv, FILE *fp)
{
	if (!fp)
		return;
	std::fprintf(fp, "Command line:");
	for (int i=0; i < argc; ++i)
		std::fprintf(fp, " %s", argv[i]);
	std::fprintf(fp, "\n");
}

} // namespace

int main(int argc, char **argv)
{
	int ret = 0;
	if (argc < 2) {
		usage();
		return 1;
	}
	static const struct option long_options[] = {
		{"help",           0, 0, 1000},
		{"algs",           0, 0, 'A' },
		{"alg-names",      0, 0, 'L' },
		{"check",          0, 0, 1003},
		{"suffix-sorting", 0, 0, 1004},
		{"write",          2, 0, 1005},
		{"json-stats",     1, 0, 1008},
		{"hugetlb-text",   0, 0, 1009},
		{"hugetlb-ptrs",   0, 0, 1010},
		{"raw",            0, 0, 1011},
		{"perf-ctrl-fd",   1, 0, 1012},
		{"alloc-stats",    1, 0, 1013},
		{"algs-json",      0, 0, 1014},
		{"thp-text",       0, 0, 1015},
		{"thp-ptrs",       0, 0, 1016},
		{0,                0, 0, 0}
	};
	while (1) {
		int c = getopt_long(argc, argv, "hAL", long_options, 0);
		if (c == -1) break;
		switch (c) {
		case 'h':
		case 1000:
			usage();
			return 0;
		case 'A':
			print_alg_names_and_descs();
			return 0;
		case 'L':
			print_alg_names();
			return 0;
		case 1003:
			opts.check_result = true;
			break;
		case 1004:
			opts.suffixsorting = true;
			break;
		case 1005:
			opts.write = true;
			if (optarg)
				opts.write_filename = optarg;
			break;
		case 1008:
			opts.json_stats_filename = optarg;
			break;
		case 1009:
		case 1015:
			if (!select_page_mode(opts.text_pages,
					c == 1009 ? page_mode::hugetlb : page_mode::thp, "text"))
				return 1;
			break;
		case 1010:
		case 1016:
			if (!select_page_mode(opts.pointer_pages,
					c == 1010 ? page_mode::hugetlb : page_mode::thp, "ptrs"))
				return 1;
			break;
		case 1011:
			opts.text_raw = true;
			break;
		case 1012:
			if (!parse_perf_control_fds(optarg)) {
				std::fprintf(stderr,
					"ERROR: expected --perf-ctrl-fd=FD[,ACK_FD] with distinct descriptors\n");
				return 1;
			}
			break;
		case 1013:
			opts.alloc_stats_filename = optarg;
			break;
		case 1014:
			print_alg_names_json();
			return 0;
		case '?':
		default:
			break;
		}
	}
	if (argc - 2 != optind) {
		std::fprintf(stderr,
			"ERROR: wrong number of arguments.\n");
		return 1;
	}
	const char *algorithm = argv[optind];
	if (!algorithm || std::strlen(algorithm) == 0) {
		std::fprintf(stderr,
			"ERROR: please specify algorithm name.\n");
		return 1;
	}
	if (auto r = routine_from_name(algorithm); r) {
		opts.r = *r;
	} else {
		std::fprintf(stderr,
			"ERROR: no match found for algorithm '%s'!\n",
			algorithm);
		return 1;
	}
	const char *filename = argv[optind+1];
	if (!filename || std::strlen(filename) == 0) {
		std::fprintf(stderr,
			"ERROR: please specify input filename.\n");
		return 1;
	}
	opts.input_filename = filename;
	open_log_file();
	if (log_file)
		std::fprintf(log_file, "===START===\n");
	print_cmdline(argc, argv, log_file);
	routine_information(opts.r);
	cpu_information();
	unsigned long seed = getpid() * std::time(nullptr);
	//seed = 0xdeadbeef;
	srand48(seed);
	if (log_file)
		std::fprintf(log_file, "Random seed: %lu.\n", seed);
	std::printf("Input (%s): %s ...\n",
			opts.text_raw ? "RAW" : "plain",
			bazename(filename).c_str());
	size_t text_len, strings_len;
	const auto text_mapping = readbytes(filename, text_len);
	auto *text = static_cast<unsigned char *>(text_mapping.data);
	if (opts.suffixsorting && log_file)
		std::fprintf(log_file, "Suffix sorting mode!\n");
	const auto pointer_mapping = opts.suffixsorting
		? create_suffixes(text, text_len, strings_len)
		: create_strings(text, text_len, strings_len);
	auto **strings = static_cast<unsigned char **>(pointer_mapping.data);
	const input_vmas vmas{
		vma_info(text, text_mapping.bytes),
		vma_info(strings, pointer_mapping.bytes),
	};
	input_information(text_len, strings_len, vmas);
	ret = run(opts.r, text, text_len, strings, strings_len, vmas);
	if (!unmap_input(text_mapping, "input text"))
		ret = 1;
	if (!unmap_input(pointer_mapping, "string pointer array"))
		ret = 1;
	if (log_file) {
		std::fprintf(log_file, "===DONE===\n");
		std::fclose(log_file);
	}
	return ret;
}
