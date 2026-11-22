A collection of string sorting algorithm implementations
========================================================

This collection features several string sorting algorithm implementations, that
have been tuned to take better advantage of modern hardware. Classic
implementations tend to optimize instruction counts, but when sorting large
collections of strings, we also need to focus on memory issues. All algorithms
are implemented using C and C++.

Technical details:
  * All of the implementations sort the strings by raw byte values. This
    means that they are mainly intended for research use.
  * Includes several variants of known and efficient (string) sorting
    algorithms, such as MSD radix sort, burstsort and multi-key-quicksort.
  * Emphasis on reducing cache misses and memory stalls.
  * Includes the tools to create a HTML report, that can be
    used to compare the provided implementations. The report includes details
    such as TLB, L1 and L2 cache misses, run times and memory peak usage.
  * Supports Linux huge pages. For more information, see below.


License
-------

MIT.

Exception: The directory `external` contains files, that are included for
reference purposes, that may or may not be compatible with the MIT license.


Copyright
---------

Copyright © 2007-2012 by Tommi Rantala <tt.rantala@gmail.com>

The directory `external` contains files, that are included for reference
purposes, and are copyright by their respective authors.


Requirements
------------

  * C++17
  * CMake >= 3.16
  * OpenMP
  * Ninja (optional; the default Make generator also works)


Compilation
-----------

Default compilation with GCC:

    $ git clone https://github.com/rantala/string-sorting.git
    $ cd string-sorting
    $ cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build-release
    $ ./build-release/sortstring

Use a separate debug build for easier debugging:

    $ cmake -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug && ninja -C build-debug


GCC static analyzer
-------------------

The build can be configured to run the GCC static analyzer (`-fanalyzer`) on
the project's own sources. Third-party code under `external/` is excluded.

    $ cmake -B build-gcc-analyzer -G Ninja -DENABLE_GCC_ANALYZER=ON && ninja -C build-gcc-analyzer

The option requires GCC >= 13 for both C and C++; configuration fails fast
with any other compiler or older version. Analyzer diagnostics are emitted as
build warnings; the build still succeeds. Expect significantly longer compile
times when the option is enabled.


Clang static analyzer
---------------------

The build can also be configured to run the Clang static analyzer via
`clang-tidy`, scoped to the `clang-analyzer-*` check group. Third-party code
under `external/` is excluded.

    $ cmake -B build-clang-analyzer -G Ninja -DENABLE_CLANG_ANALYZER=ON && ninja -C build-clang-analyzer

The option requires `clang-tidy` on `PATH` (Ubuntu: `apt install clang-tidy`);
configuration fails fast if it is not found. Diagnostics appear inline like
compiler warnings and the build still succeeds. The configured C/C++ compiler
does not need to be Clang. `ENABLE_GCC_ANALYZER` and `ENABLE_CLANG_ANALYZER`
can be combined when building with GCC >= 13.


Target architecture
-------------------

The compiler `-march=` value can be overridden via the `MARCH` cache
variable (default `native`):

    $ cmake -B build-v3 -G Ninja -DMARCH=x86-64-v3 && ninja -C build-v3

Useful for targeting a portable ISA level or restricting the instructions
emitted by the compiler.


Huge pages
----------

Larger pages can reduce translation lookaside buffer (TLB) misses when
sorting large inputs. Choose the page mode independently for the input text
and the string pointer array on Linux.

| Mode | Input text | Pointer array | Behavior |
|------|------------|---------------|----------|
| Transparent huge pages | `--thp-text` | `--thp-ptrs` | Require `MADV_HUGEPAGE` to succeed before writing to the mapping. The kernel can allocate huge pages on demand and may use base pages. |
| Explicit HugeTLB | `--hugetlb-text` | `--hugetlb-ptrs` | Use `MAP_HUGETLB`. The mapping requires enough HugeTLB pages and appropriate permissions. |

With `--raw`, the default text mapping is file-backed. Both text options copy
the file into an anonymous mapping. The pointer options leave the choice of
text mapping to the text options. These flags apply to the input buffers.

`--json-stats` records the requested mode, PMD-sized THP bytes, and explicit
HugeTLB bytes for each input buffer under `memory_pages`. The backing counts
come from `/proc/self/smaps` before sorting. A count is `null` if the backing
cannot be attributed to the buffer.


HTML report creation
--------------------

Scripts under `report/` produce a comparison HTML report. The pipeline
collects timings, top-down perf metrics/counters via `perf stat`, and per-sort
allocation peak/total/calls. The first iteration runs without perf, and later
iterations rotate perf metric groups to reduce multiplexing. A separate pass
uses `libsortalloc.so` to measure allocations. The generated HTML includes
git/build/platform metadata from the benchmark run.

Requirements:
  * Linux `perf` tool. No root needed for the default event set, but may
    require adjusting `/proc/sys/kernel/perf_event_paranoid`.
  * Glibc (the allocation tracker uses `malloc_usable_size`).
  * Python 3.10+ for the report generator (standard library only).

Pipeline:

  1. **Configure** a Release build once (see Compilation above):

         cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release

     `report/benchmark.py` runs `cmake --build` against this directory on
     every invocation, so source edits are picked up automatically.

  2. **Run** `./benchmark.py` from inside `report/`. Pass input files explicitly
     with `--inputs` and use valid UTF-8 paths for JSON reporting. The scripts
     produce these JSON files under `data/`:

       - `run_<input>_<alg>_<iter>.json` — sortstring's timing and input page
         backing.
       - `perf_<input>_<alg>_<iter>.json` — `perf stat -j` counters and
         metrics for perf iterations.
       - `perfmeta_<input>_<alg>_<iter>.json` — perf group used for that
         iteration.
       - `alloc_<input>_<alg>.json` — per-sort allocation stats from
         `libsortalloc.so`.
       - `meta.json` — git, build, platform, memory, and perf group
         metadata.

     With `--perf-ctrl-fd=FD,ACK_FD`, sortstring waits for perf to acknowledge
     the enable and disable commands that bracket the sort. After all timing
     and perf iterations, the benchmark runs each input and algorithm once
     with `libsortalloc.so` preloaded and perf disabled. That extra run
     contributes only allocation statistics, scoped to the sort. `--no-alloc`
     skips the extra run.

     The `--thp-text`, `--thp-ptrs`, `--hugetlb-text`, and `--hugetlb-ptrs`
     options are forwarded to all benchmark passes.

     The benchmark exits with a nonzero status if a run fails. It generates
     a report when at least one timing iteration succeeds, and keeps the
     per-run logs for diagnosing failures.

  3. **Generate HTML** with `./generate-report.py` to produce `report.html`.
     `benchmark.py` runs this step automatically at the end; run
     `generate-report.py` manually when re-rendering existing data.

`benchmark.py` flags (run `--help` for the full list):

  | Flag            | Default                                                   |
  |-----------------|-----------------------------------------------------------|
  | `--build-dir`   | `../build-release` (relative to script); rebuilt at start |
  | `--bin`         | `<build-dir>/sortstring`                                  |
  | `--alloc-lib`   | `<build-dir>/libsortalloc.so`                             |
  | `--no-alloc`    | disable LD_PRELOAD allocation tracking                    |
  | `--algs ...`    | algorithm names (default: all from `--alg-names`)         |
  | `--inputs ...`  | required input file paths                                 |
  | `--outdir`      | `data`                                                    |
  | `-o/--report`   | `report.html` generated after the benchmark               |
  | `--iters`       | `7`                                                       |
  | `--perf-groups` | auto-discovered top-down groups plus `basic-set`          |
  | `--skip-build`  | skip the initial `cmake --build`                          |

By default `benchmark.py` prefers AMD top-down groups when `perf list`
exposes `PipelineL1`, otherwise Intel `TopdownL1`/`tma_*` groups, and falls
back to a raw counter group. Pass `--perf-groups` to override the rotation;
values with commas are passed as `perf stat -e`, other values as `perf stat
-M`.

`generate-report.py` flags:

  | Flag           | Default       |
  |----------------|---------------|
  | `-d/--datadir` | `data`        |
  | `-o/--output`  | `report.html` |

Quick iteration:

    cd report/
    ./benchmark.py --algs quicksort msd_A --inputs /path/to/input.txt --iters 3
