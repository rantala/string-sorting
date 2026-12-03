// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr uint64_t default_seed = 0x5eed1234ULL;

volatile std::sig_atomic_t interrupt_signal = 0;

void
handle_signal(int signal)
{
	interrupt_signal = signal;
}

void
install_signal_handlers()
{
	std::signal(SIGINT, handle_signal);
	std::signal(SIGTERM, handle_signal);
}

void
check_interrupted()
{
	if (interrupt_signal)
		throw std::runtime_error("interrupted");
}

struct size_spec {
	std::string label;
	uint64_t bytes = 0;
};

struct opts {
	std::string kind;
	size_spec size;
	std::vector<std::string> suite_kinds;
	std::vector<size_spec> suite_sizes = {
		{"10mb", 10ULL * 1024 * 1024},
		{"100mb", 100ULL * 1024 * 1024},
		{"1gb", 1024ULL * 1024 * 1024},
		{"2gb", 2ULL * 1024 * 1024 * 1024},
		{"4gb", 4ULL * 1024 * 1024 * 1024},
	};
	std::filesystem::path output;
	std::filesystem::path out_dir;
	uint64_t seed = default_seed;
	bool raw = false;
	bool force = false;
	bool skip_existing = false;
	bool help = false;
};

struct generated_file {
	std::filesystem::path path;
	std::string kind;
	uint64_t bytes = 0;
	uint64_t records = 0;
};

[[noreturn]] void
usage(int rc)
{
	std::ostream &out = rc == 0 ? std::cout : std::cerr;
	out <<
		"Usage:\n"
		"  test-data-generate --out-dir DIR [--kinds LIST] [--sizes LIST] [--raw] [--force|--skip-existing] [--seed N]\n"
		"  test-data-generate --kind KIND --size SIZE --output FILE [--raw] [--force|--skip-existing] [--seed N]\n"
		"\n"
		"Kinds:\n"
		"  urls              URLs from a simulated web crawl, with shared hosts and\n"
		"                    paths, and duplicates\n"
		"  kmer              Random DNA strings of 9 characters, 262144 distinct\n"
		"  dnP               Distinct 500-character strings whose distinguishing\n"
		"                    prefix is about P% of their length, P = 0-100\n"
		"\n"
		"Options:\n"
		"  --kind KIND       Dataset kind for single-file mode\n"
		"  --kinds LIST      Suite kinds, comma-separated, default:\n"
		"                    urls,kmer,dn0,dn25,dn50,dn75,dn100\n"
		"  --size SIZE       Single-file size, e.g. 10mb, 100mb, 1gb\n"
		"  --sizes LIST      Suite sizes, comma-separated, default: 10mb,100mb,1gb,2gb,4gb\n"
		"  --output FILE     Single-file output path\n"
		"  --out-dir DIR     Suite output directory\n"
		"  --raw             Use NUL-delimited records for sortstring --raw\n"
		"  --force           Overwrite existing files\n"
		"  --skip-existing   Skip existing output files of the requested size\n"
		"  --seed N          Fixed PRNG seed, default: " << default_seed << "\n"
		"                    Seeded output can differ between C++ standard library\n"
		"                    implementations or versions.\n"
		"  --help            Show this help\n";
	std::exit(rc);
}

std::string
lower(std::string_view s)
{
	std::string out(s);
	std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return out;
}

uint64_t
parse_u64(std::string_view s)
{
	if (s.empty())
		throw std::runtime_error("missing number");
	uint64_t value = 0;
	for (unsigned char c : s) {
		if (!std::isdigit(c))
			throw std::runtime_error("invalid number");
		const uint64_t digit = c - '0';
		if (value > (std::numeric_limits<uint64_t>::max() - digit) / 10)
			throw std::runtime_error("number too large");
		value = value * 10 + digit;
	}
	return value;
}

size_spec
parse_size(std::string_view input)
{
	std::string s;
	for (unsigned char c : input) {
		if (!std::isspace(c))
			s += static_cast<char>(std::tolower(c));
	}
	if (s.empty())
		throw std::runtime_error("empty size");

	size_t pos = 0;
	while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos])))
		++pos;
	if (pos == 0)
		throw std::runtime_error("size must start with a number");

	const uint64_t value = parse_u64(std::string_view(s).substr(0, pos));
	const std::string suffix = s.substr(pos);
	uint64_t multiplier = 1;
	if (suffix.empty() || suffix == "b")
		multiplier = 1;
	else if (suffix == "k" || suffix == "kb" || suffix == "kib")
		multiplier = 1024ULL;
	else if (suffix == "m" || suffix == "mb" || suffix == "mib")
		multiplier = 1024ULL * 1024;
	else if (suffix == "g" || suffix == "gb" || suffix == "gib")
		multiplier = 1024ULL * 1024 * 1024;
	else
		throw std::runtime_error("invalid size suffix: " + suffix);

	if (value == 0)
		throw std::runtime_error("size must be greater than zero");
	if (value > std::numeric_limits<uint64_t>::max() / multiplier)
		throw std::runtime_error("size too large");
	return {s, value * multiplier};
}

std::vector<std::string>
split_list(std::string_view input)
{
	std::vector<std::string> items;
	size_t start = 0;
	for (;;) {
		const size_t comma = std::min(input.find(',', start), input.size());
		items.emplace_back(input.substr(start, comma - start));
		if (comma == input.size())
			return items;
		start = comma + 1;
	}
}

std::vector<size_spec>
parse_sizes(std::string_view input)
{
	std::vector<size_spec> sizes;
	for (const std::string &item : split_list(input))
		sizes.push_back(parse_size(item));
	return sizes;
}

std::string
require_value(int &i, int argc, char **argv, std::string_view opt)
{
	if (i + 1 >= argc)
		throw std::runtime_error(std::string(opt) + " requires a value");
	return argv[++i];
}

opts
parse_args(int argc, char **argv)
{
	opts o;
	for (int i = 1; i < argc; ++i) {
		const std::string_view option = argv[i];
		const size_t equals = option.find('=');
		const auto arg = option.substr(0, equals);
		auto val = [&]() -> std::string {
			if (equals != std::string_view::npos)
				return std::string(option.substr(equals + 1));
			return require_value(i, argc, argv, arg);
		};
		auto flag = [&]() {
			if (equals != std::string_view::npos)
				throw std::runtime_error(std::string(arg) + " does not take a value");
			return true;
		};

		if (arg == "--help" || arg == "-h")
			o.help = flag();
		else if (arg == "--kind")
			o.kind = lower(val());
		else if (arg == "--kinds")
			o.suite_kinds = split_list(lower(val()));
		else if (arg == "--size")
			o.size = parse_size(val());
		else if (arg == "--sizes")
			o.suite_sizes = parse_sizes(val());
		else if (arg == "--output")
			o.output = val();
		else if (arg == "--out-dir")
			o.out_dir = val();
		else if (arg == "--seed")
			o.seed = parse_u64(val());
		else if (arg == "--raw")
			o.raw = flag();
		else if (arg == "--force")
			o.force = flag();
		else if (arg == "--skip-existing")
			o.skip_existing = flag();
		else
			throw std::runtime_error("unknown option: " + std::string(arg));
	}
	return o;
}

uint64_t
uniform_u64(std::mt19937_64 &rng, uint64_t min, uint64_t max)
{
	std::uniform_int_distribution<uint64_t> dist(min, max);
	return dist(rng);
}

// DNA 9-mers, like the Genome set of Sinha and Zobel, "Cache-conscious sorting
// of large sets of strings with dynamic tries" (ACM JEA 2004). There are only
// 4^9 = 262144 distinct 9-mers, so large files consist mostly of duplicates.
std::string
generate_kmer(std::mt19937_64 &rng)
{
	static constexpr char alphabet[] = {'a', 'c', 'g', 't'};
	std::string out(9, ' ');
	for (char &c : out)
		c = alphabet[uniform_u64(rng, 0, std::size(alphabet) - 1)];
	return out;
}

// The splitmix64 finalizer.
uint64_t
mix64(uint64_t x)
{
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	return x ^ (x >> 31);
}

uint64_t
mix64(uint64_t a, uint64_t b)
{
	return mix64(a ^ mix64(b));
}

// Maps random bits to [0, 1).
double
unit_interval(uint64_t bits)
{
	return static_cast<double>(bits >> 11) * 0x1.0p-53;
}

// Maps u in [0, 1) to a rank in [0, n), rank r with weight 1/(r+1)^s.
class zipf_distribution {
public:
	zipf_distribution(size_t n, double s)
		: cdf_(n)
	{
		double sum = 0;
		for (size_t i = 0; i < n; ++i)
			cdf_[i] = sum += std::pow(static_cast<double>(i + 1), -s);
		for (double &c : cdf_)
			c /= sum;
	}

	size_t
	operator()(double u) const
	{
		const auto it = std::upper_bound(cdf_.begin(), cdf_.end(), u);
		return std::min(static_cast<size_t>(it - cdf_.begin()), cdf_.size() - 1);
	}

private:
	std::vector<double> cdf_;
};

// URLs in the order a web crawler finds them, with the long common prefixes
// and many duplicates of crawled URL sets: D/N is 0.94-0.98 in the sets of
// Sinha and Zobel (ACM JEA 2004) and of Bingmann, Eberle and Sanders,
// "Engineering Parallel String Sorting" (Algorithmica 2017).
//
// The generator visits pages and emits the links of each page: links to the
// navigation pages that every page of the host links to, to pages in the same
// directory, and to pages elsewhere on the same or other hosts. Hosts have
// Zipf distributed popularity. Each host has a directory tree whose node names
// are hashes of their paths, so the tree needs no memory. Paths pick Zipf
// distributed children, and the pages of a directory share a naming style,
// such as numbered pages or one script with the same query keys.
//
// The URLs average 50 characters. D/N is 0.90 for 10 MB, 0.92 for 100 MB and
// 0.94 for 1 GB, with an average LCP of 43-46; D/N grows with size, as more
// URLs repeat.
class url_generator {
public:
	explicit url_generator(std::mt19937_64 &rng)
		: rng_(rng),
		  salt_(rng()),
		  word_rank_(word_count, 1.0),
		  host_rank_(host_count, 1.2),
		  child_rank_(child_count, 1.2),
		  page_rank_(page_count, 1.2)
	{
		static constexpr const char *common_words[] = {
			"en", "news", "about", "images", "blog", "search", "products",
			"wiki", "user", "files", "docs", "category", "tag", "media",
			"static", "api", "help", "contact", "events", "people", "research",
			"archive", "download", "forum", "article", "shop", "content",
		};
		for (const char *w : common_words)
			words_.emplace_back(w);
		while (words_.size() < word_count)
			words_.push_back(pseudo_word(1, 4));

		static constexpr const char *subdomains[] = {
			"www.", "www.", "www.", "www.", "", "", "en.", "blog.",
			"news.", "shop.", "docs.", "m.", "cs.", "static.", "api.", "wiki.",
		};
		static constexpr const char *tlds[] = {
			"com", "com", "com", "com", "org", "org", "net", "edu",
			"de", "fi", "io", "co.uk", "gov", "info", "fr", "jp",
		};
		for (size_t i = 0; i < host_count; ++i) {
			std::string host = rng_() % 5 == 0 ? "http://" : "https://";
			host += subdomains[rng_() % std::size(subdomains)];
			host += pseudo_word(2, 4);
			if (rng_() % 5 == 0)
				host += '-' + pseudo_word(1, 3);
			host += '.';
			host += tlds[rng_() % std::size(tlds)];
			hosts_.push_back(std::move(host));
		}
	}

	std::string
	operator()()
	{
		if (links_left_ == 0)
			visit_page();
		--links_left_;

		const uint64_t kind = rng_() % 100;
		if (kind < nav_percent)
			return nav_link();
		if (kind < nav_percent + sibling_percent) {
			std::string out = page_dir_;
			append_page(out, page_dir_node_, page_rank_(uniform()));
			return out;
		}
		return random_link(kind % 2 ? page_host_ : host_rank_(uniform()));
	}

private:
	static constexpr size_t word_count = 20000;
	static constexpr size_t host_count = 4096;
	static constexpr size_t child_count = 64;
	static constexpr size_t page_count = 256;
	static constexpr uint64_t nav_percent = 50;
	static constexpr uint64_t sibling_percent = 35;
	// Hash keys of a node, after the child numbers 0-63.
	static constexpr uint64_t page_key = child_count;
	static constexpr uint64_t style_key = page_key + page_count;
	static constexpr uint64_t nav_key = style_key + 1;

	double
	uniform()
	{
		return unit_interval(rng_());
	}

	std::string
	pseudo_word(size_t min_syllables, size_t max_syllables)
	{
		static constexpr char consonants[] = "bcdfghjklmnprstvwz";
		static constexpr char vowels[] = "aeiou";
		const size_t syllables =
			min_syllables + rng_() % (max_syllables - min_syllables + 1);
		std::string out;
		for (size_t i = 0; i < syllables; ++i) {
			out += consonants[rng_() % (std::size(consonants) - 1)];
			out += vowels[rng_() % (std::size(vowels) - 1)];
		}
		if (rng_() % 3 == 0)
			out += consonants[rng_() % (std::size(consonants) - 1)];
		return out;
	}

	uint64_t
	host_node(size_t host) const
	{
		return mix64(salt_, host);
	}

	size_t
	random_depth()
	{
		static constexpr double cdf[] = {0.04, 0.18, 0.42, 0.66, 0.82, 0.91, 0.97, 1.0};
		return static_cast<size_t>(
			std::upper_bound(std::begin(cdf), std::end(cdf), uniform()) - std::begin(cdf));
	}

	void
	visit_page()
	{
		page_host_ = host_rank_(uniform());
		page_dir_ = hosts_[page_host_];
		page_dir_node_ = append_dirs(page_dir_, host_node(page_host_), random_depth(),
		                             [this] { return uniform(); });
		links_left_ = 5 + rng_() % 60;
	}

	// A link to one of the 8-23 navigation pages of the host.
	std::string
	nav_link()
	{
		const uint64_t root = host_node(page_host_);
		uint64_t h = mix64(mix64(root, nav_key), rng_() % (8 + root % 16));
		const size_t page = page_rank_(unit_interval(mix64(h, 0)));
		std::string out = hosts_[page_host_];
		const uint64_t dir = append_dirs(out, root, h % 3, [&h] {
			h = mix64(h);
			return unit_interval(h);
		});
		append_page(out, dir, page);
		return out;
	}

	std::string
	random_link(size_t host)
	{
		std::string out = hosts_[host];
		const uint64_t dir = append_dirs(out, host_node(host), random_depth(),
		                                 [this] { return uniform(); });
		append_page(out, dir, page_rank_(uniform()));
		return out;
	}

	const std::string &
	word(uint64_t h) const
	{
		return words_[word_rank_(unit_interval(mix64(h)))];
	}

	void
	append_words(std::string &out, uint64_t h, size_t count, char sep) const
	{
		for (size_t i = 0; i < count; ++i) {
			if (i)
				out += sep;
			out += word(mix64(h, i));
		}
	}

	// Appends depth directories below node, picking each child with
	// next_uniform(), and returns the node of the last directory.
	template <typename Uniform>
	uint64_t
	append_dirs(std::string &out, uint64_t node, size_t depth, Uniform next_uniform) const
	{
		for (size_t d = 0; d < depth; ++d) {
			node = mix64(node, child_rank_(next_uniform()));
			out += '/';
			append_segment(out, node);
		}
		return node;
	}

	void
	append_segment(std::string &out, uint64_t node) const
	{
		const uint64_t h = mix64(node);
		switch (h % 20) {
		case 0:
		case 1:
			out += std::to_string(1995 + (h >> 8) % 32);
			break;
		case 2:
		case 3:
			out += std::to_string((h >> 8) % 100000);
			break;
		case 4:
		case 5:
			append_words(out, h, 2, (h >> 8) % 2 ? '-' : '_');
			break;
		case 6: {
			const size_t begin = out.size();
			append_words(out, h, 2, '_');
			out[begin] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[begin])));
			break;
		}
		case 7:
			out += '~';
			out += word(h);
			break;
		default:
			out += word(h);
			break;
		}
	}

	// Appends page number k of directory dir.
	void
	append_page(std::string &out, uint64_t dir, size_t k)
	{
		static constexpr const char *extensions[] = {
			"html", "html", "html", "html", "php", "php", "php", "htm",
			"htm", "aspx", "jsp", "pdf", "pdf", "jpg", "png", "asp",
		};
		static constexpr const char *query_keys[] = {
			"id", "page", "q", "lang", "sort", "ref", "p", "cat",
		};
		out += '/';
		if (k == 0)
			return; // The directory itself.
		const uint64_t style = mix64(dir, style_key);
		const uint64_t h = mix64(dir, page_key + k);
		const char *ext = extensions[(style >> 8) % std::size(extensions)];
		if (k == 1) {
			out += "index.";
			out += ext;
			return;
		}
		switch (style % 20) {
		case 0:
		case 1:
			out += word(h);
			out += '/';
			break;
		case 2: case 3: case 4: case 5: case 6: case 7:
			out += word(h);
			out += '.';
			out += ext;
			break;
		case 8: case 9: case 10: case 11: case 12: {
			const std::string &stem = word(style);
			const std::string number = std::to_string((style >> 16) % 100000 + k);
			switch ((style >> 12) % 3) {
			case 0:
				out += stem + ".php?id=" + number;
				break;
			case 1:
				out += stem + '-' + number + '.' + ext;
				break;
			default:
				out += stem + '/' + number + '/';
				break;
			}
			break;
		}
		case 13: case 14: case 15: case 16:
			append_words(out, h, 2 + (h >> 12) % 5, '-');
			if ((style >> 16) % 2)
				out += ".html";
			break;
		default: {
			// One script per directory, with the same query keys.
			out += word(style);
			out += '.';
			out += ext;
			const size_t params = 1 + (style >> 12) % 3;
			for (size_t i = 0; i < params; ++i) {
				const uint64_t key = mix64(style, i);
				const uint64_t value = mix64(h, i);
				out += i ? '&' : '?';
				out += query_keys[key % std::size(query_keys)];
				out += '=';
				if ((key >> 8) % 2)
					out += std::to_string(value % 10000);
				else
					out += word(value);
			}
			// Session ids make some URLs unique.
			if (rng_() % 4 == 0) {
				static constexpr char hex[] = "0123456789abcdef";
				out += "&sid=";
				for (int i = 0; i < 16; ++i)
					out += hex[rng_() % 16];
			}
			break;
		}
		}
	}

	std::mt19937_64 &rng_;
	uint64_t salt_;
	std::vector<std::string> words_;
	std::vector<std::string> hosts_;
	zipf_distribution word_rank_;
	zipf_distribution host_rank_;
	zipf_distribution child_rank_;
	zipf_distribution page_rank_;
	size_t page_host_ = 0;
	std::string page_dir_;
	uint64_t page_dir_node_ = 0;
	size_t links_left_ = 0;
};

// Strings with a chosen ratio of distinguishing prefix length to string
// length (D/N), after the generator of Bingmann, Sanders and Schimek,
// "Communication-Efficient String Sorting" (IPDPS 2020). String i holds i in
// base 26, right-aligned in a field of 'A's that spans the first P% of the
// string, followed by one repeated random letter. The field is never narrower
// than the digits of the largest i, so dn0 still has a distinguishing prefix
// of about log26(n) characters. Unlike the original, which emits the strings
// in sorted order, this emits them in random order.
class dn_generator {
public:
	static constexpr size_t length = 500;

	dn_generator(unsigned percent, uint64_t bytes, std::mt19937_64 &rng)
	{
		// Enough strings to fill the file; the last one may be cut short.
		const uint64_t n = bytes / (length + 1) + (bytes % (length + 1) != 0);
		size_t digits = 1;
		for (uint64_t i = n - 1; i >= 26; i /= 26)
			++digits;
		field_ = std::max<size_t>((length * percent + 50) / 100, digits);
		pad_ = static_cast<char>('A' + uniform_u64(rng, 0, 25));
		ids_.resize(n);
		std::iota(ids_.begin(), ids_.end(), 0);
		for (uint64_t i = n; i > 1; --i)
			std::swap(ids_[i - 1], ids_[uniform_u64(rng, 0, i - 1)]);
	}

	std::string
	operator()()
	{
		if (next_ == ids_.size())
			throw std::logic_error("dn generator exhausted");
		std::string out(length, pad_);
		std::fill_n(out.begin(), field_, 'A');
		size_t pos = field_;
		for (uint64_t id = ids_[next_++]; id; id /= 26)
			out[--pos] = static_cast<char>('A' + id % 26);
		return out;
	}

private:
	std::vector<uint64_t> ids_;
	size_t next_ = 0;
	size_t field_ = 0;
	char pad_ = 'A';
};

// Returns P for kind "dnP", with P = 0-100 written without leading zeros.
std::optional<unsigned>
dn_percent(std::string_view kind)
{
	if (kind.size() < 3 || kind.size() > 5 || kind.substr(0, 2) != "dn")
		return std::nullopt;
	if (kind.size() > 3 && kind[2] == '0')
		return std::nullopt;
	unsigned percent = 0;
	for (unsigned char c : kind.substr(2)) {
		if (!std::isdigit(c))
			return std::nullopt;
		percent = percent * 10 + (c - '0');
	}
	if (percent > 100)
		return std::nullopt;
	return percent;
}

std::function<std::string()>
make_generator(std::string_view kind, uint64_t bytes, std::mt19937_64 &rng)
{
	if (kind == "urls")
		return url_generator(rng);
	if (kind == "kmer")
		return [&rng] { return generate_kmer(rng); };
	if (const auto percent = dn_percent(kind))
		return dn_generator(*percent, bytes, rng);
	throw std::runtime_error("invalid kind: " + std::string(kind));
}

void
ensure_parent_dir(const std::filesystem::path &path)
{
	const auto parent = path.parent_path();
	if (!parent.empty())
		std::filesystem::create_directories(parent);
}

struct temporary_output {
	std::string path;
	int fd;

	explicit temporary_output(const std::filesystem::path &destination)
		: path((destination.parent_path() / ".test-data-generate.XXXXXX").string()),
		  fd(mkstemp(path.data()))
	{
		if (fd < 0)
			throw std::system_error(errno, std::generic_category(),
			                        "unable to create temporary file for " + destination.string());
	}

	~temporary_output()
	{
		if (fd >= 0)
			close(fd);
		if (!path.empty())
			unlink(path.c_str());
	}

	temporary_output(const temporary_output &) = delete;
	temporary_output &operator=(const temporary_output &) = delete;
};

generated_file
write_file(const std::filesystem::path &path, std::string_view kind,
           uint64_t bytes, uint64_t seed, bool raw, bool force)
{
	check_interrupted();
	if (!force && std::filesystem::exists(std::filesystem::symlink_status(path)))
		throw std::runtime_error("output file exists, pass --force to overwrite: " +
		                         path.string());
	ensure_parent_dir(path);

	temporary_output temporary(path);
	const auto close_file = [](std::FILE *file) { std::fclose(file); };
	std::unique_ptr<std::FILE, decltype(close_file)> out(fdopen(temporary.fd, "wb"), close_file);
	if (!out)
		throw std::system_error(errno, std::generic_category(), "unable to open temporary file");
	temporary.fd = -1;

	std::mt19937_64 rng(seed);
	const auto generate_record = make_generator(kind, bytes, rng);
	const char delim = raw ? '\0' : '\n';
	uint64_t written = 0;
	uint64_t records = 0;

	while (written < bytes) {
		check_interrupted();
		const uint64_t remaining = bytes - written;
		std::string record;
		if (remaining > 1) {
			record = generate_record();
			const uint64_t max_record = remaining - 1;
			if (record.size() > max_record)
				record.resize(static_cast<size_t>(max_record));
			if (std::fwrite(record.data(), 1, record.size(), out.get()) != record.size())
				throw std::system_error(errno, std::generic_category(), "write failed for " + path.string());
			written += record.size();
		}
		if (std::fputc(delim, out.get()) == EOF)
			throw std::system_error(errno, std::generic_category(), "write failed for " + path.string());
		++written;
		++records;
	}

	const mode_t mask = umask(0);
	umask(mask);
	if (fchmod(fileno(out.get()), 0666 & ~mask) < 0)
		throw std::system_error(errno, std::generic_category(), "chmod failed for " + path.string());
	if (std::fclose(out.release()) == EOF)
		throw std::system_error(errno, std::generic_category(), "close failed for " + path.string());
	check_interrupted();
	// A hard link publishes the completed file only if the destination is absent.
	const int published = force ? std::rename(temporary.path.c_str(), path.c_str())
	                            : link(temporary.path.c_str(), path.c_str());
	if (published < 0)
		throw std::system_error(errno, std::generic_category(), "unable to publish " + path.string());
	if (force)
		temporary.path.clear();

	return {path, std::string(kind), written, records};
}

void
print_generating(const std::filesystem::path &path, std::string_view kind,
                 uint64_t bytes, bool raw, uint64_t seed)
{
	std::cout << "generating " << path
	          << ": kind=" << kind
	          << " mode=" << (raw ? "raw" : "plain")
	          << " seed=" << seed
	          << " bytes=" << bytes << '\n';
}

void
print_generated(const generated_file &file)
{
	std::cout << "generated  " << file.path
	          << ": bytes=" << file.bytes
	          << " records=" << file.records << '\n';
}

bool
print_skipped_existing(const std::filesystem::path &path, std::string_view kind,
                       uint64_t bytes, bool raw, uint64_t seed)
{
	if (!std::filesystem::exists(path))
		return false;
	const auto existing_bytes = std::filesystem::file_size(path);
	if (existing_bytes != bytes)
		throw std::runtime_error("output file has " + std::to_string(existing_bytes) +
		                         " bytes, expected " + std::to_string(bytes) +
		                         "; pass --force to replace " + path.string());
	std::cout << "skipping   " << path
	          << ": kind=" << kind
	          << " mode=" << (raw ? "raw" : "plain")
	          << " seed=" << seed
	          << " bytes=" << bytes
	          << " reason=exists\n";
	return true;
}

std::vector<std::string>
all_kinds()
{
	return {"urls", "kmer", "dn0", "dn25", "dn50", "dn75", "dn100"};
}

void
validate_kind(std::string_view kind)
{
	if (kind != "urls" && kind != "kmer" && !dn_percent(kind))
		throw std::runtime_error("invalid kind: " + std::string(kind));
}

bool
single_file_mode(const opts &o)
{
	return !o.kind.empty() || o.size.bytes != 0 || !o.output.empty();
}

opts
parse_options(int argc, char **argv)
try {
	opts o = parse_args(argc, argv);
	if (o.help)
		usage(0);
	if (o.force && o.skip_existing)
		throw std::runtime_error("--force cannot be combined with --skip-existing");
	if (single_file_mode(o)) {
		if (!o.out_dir.empty())
			throw std::runtime_error("--out-dir cannot be combined with single-file mode");
		if (!o.suite_kinds.empty())
			throw std::runtime_error("--kinds cannot be combined with single-file mode");
		if (o.kind.empty() || o.size.bytes == 0 || o.output.empty())
			throw std::runtime_error("--kind, --size and --output are required in single-file mode");
		validate_kind(o.kind);
	} else if (o.out_dir.empty()) {
		throw std::runtime_error("--out-dir is required in suite mode");
	} else {
		for (const std::string &kind : o.suite_kinds)
			validate_kind(kind);
	}
	return o;
} catch (const std::exception &e) {
	std::cerr << "ERROR: " << e.what() << "\n\n";
	usage(1);
}

std::vector<generated_file>
run_single(const opts &o)
{
	if (o.skip_existing &&
	    print_skipped_existing(o.output, o.kind, o.size.bytes, o.raw, o.seed))
		return {};
	print_generating(o.output, o.kind, o.size.bytes, o.raw, o.seed);
	generated_file file =
		write_file(o.output, o.kind, o.size.bytes, o.seed, o.raw, o.force);
	print_generated(file);
	return {file};
}

std::vector<generated_file>
run_suite(const opts &o)
{
	std::filesystem::create_directories(o.out_dir);

	std::vector<generated_file> files;
	const std::string ext = o.raw ? ".raw" : ".txt";
	const auto kinds = o.suite_kinds.empty() ? all_kinds() : o.suite_kinds;
	for (const std::string &kind : kinds) {
		for (const size_spec &size : o.suite_sizes) {
			const std::filesystem::path path =
				o.out_dir / (kind + "-" + size.label + ext);
			if (o.skip_existing &&
			    print_skipped_existing(path, kind, size.bytes, o.raw, o.seed))
				continue;
			print_generating(path, kind, size.bytes, o.raw, o.seed);
			files.push_back(write_file(path, kind, size.bytes, o.seed,
			                           o.raw, o.force));
			print_generated(files.back());
		}
	}
	return files;
}

} // namespace

int
main(int argc, char **argv)
try {
	install_signal_handlers();
	const opts o = parse_options(argc, argv);
	check_interrupted();
	(void)(single_file_mode(o) ? run_single(o) : run_suite(o));
	check_interrupted();
	return 0;
} catch (const std::exception &e) {
	if (const int signal = interrupt_signal) {
		std::cerr << "Interrupted.\n";
		return 128 + signal;
	}
	std::cerr << "ERROR: " << e.what() << '\n';
	return 1;
}
