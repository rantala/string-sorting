#!/usr/bin/env python3
"""Benchmark sortstring and emit timing, perf counter, and allocation JSON
files into OUTDIR.

The first timing iteration runs without perf. Subsequent iterations run
under perf stat. Allocation stats come from a separate run per (algorithm,
input) using libsortalloc.so, scoped to the sort region.

Defaults assume a Release build in ../build-release relative to this
script, which is (re)built once at the start unless --skip-build is given.
"""

import argparse
import datetime as _datetime
import json
import os
import re
import shlex
import subprocess
import sys
from contextlib import ExitStack
from pathlib import Path

BASIC_SET_COUNTERS = (
    "cycles,instructions,cache-references,cache-misses,"
    "branches,branch-misses,"
    "context-switches,cpu-migrations,page-faults"
)

TOPDOWN_ROLES: list[tuple[str, list[str]]] = [
    ("topdown-l1",       ["PipelineL1",            "TopdownL1"]),
    ("frontend",         ["frontend_bound_group",  "tma_frontend_bound_group"]),
    ("backend",          ["backend_bound_group",   "tma_backend_bound_group"]),
    ("bad-speculation",  ["bad_speculation_group", "tma_bad_speculation_group"]),
    ("retiring",         ["retiring_group",        "tma_retiring_group"]),
]
BASIC_SET_GROUP = ("basic-set", "event", BASIC_SET_COUNTERS)


def parse_args() -> argparse.Namespace:
    script_dir = Path(__file__).resolve().parent
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--build-dir", type=Path,
                   default=(script_dir.parent / "build-release"),
                   help="Release build directory (default: %(default)s)")
    p.add_argument("--bin", type=Path,
                   help="sortstring binary (default: <build-dir>/sortstring)")
    p.add_argument("--alloc-lib", type=Path,
                   help="libsortalloc.so (default: <build-dir>/libsortalloc.so)")
    p.add_argument("--no-alloc", action="store_true",
                   help="skip LD_PRELOAD allocation tracking")
    p.add_argument("--algs", nargs="+", metavar="ALG",
                   help="algorithms to benchmark (default: all from --alg-names)")
    p.add_argument("--inputs", nargs="+", metavar="PATH", required=True,
                   help="input files")
    p.add_argument("--raw", action="store_true",
                   help="pass --raw to sortstring for NUL-delimited inputs")
    for region, label in (("text", "input text"), ("ptrs", "string pointer array")):
        pages = p.add_mutually_exclusive_group()
        pages.add_argument(f"--thp-{region}", dest=f"{region}_pages",
                           action="store_const", const=f"--thp-{region}",
                           help=f"request transparent huge pages for the {label}")
        pages.add_argument(f"--hugetlb-{region}", dest=f"{region}_pages",
                           action="store_const", const=f"--hugetlb-{region}",
                           help=f"require HugeTLB pages for the {label}")
    p.add_argument("--outdir", type=Path, default=Path("data"),
                   help="output directory for JSON files (default: %(default)s)")
    p.add_argument("-o", "--report", type=Path, default=Path("report.html"),
                   help="HTML report generated after benchmark (default: %(default)s)")
    p.add_argument("--iters", type=int, default=7,
                   help="timing iterations per (alg, input) pair (default: %(default)s)")
    p.add_argument("--perf-groups", nargs="+", metavar="GROUP",
                   help="perf metric/event groups to rotate after iteration 1 "
                        "(default: auto top-down groups plus basic-set)")
    p.add_argument("--skip-build", action="store_true",
                   help="skip the initial `cmake --build`")
    return p.parse_args()


def resolve_paths(args: argparse.Namespace) -> tuple[Path, Path | None]:
    bin_path = args.bin or (args.build_dir / "sortstring")
    if not bin_path.is_file() or not os.access(bin_path, os.X_OK):
        sys.exit(f"ERROR: sortstring binary '{bin_path}' not executable")

    alloc_lib: Path | None = None
    if not args.no_alloc:
        alloc_lib = args.alloc_lib or (args.build_dir / "libsortalloc.so")
        if not alloc_lib.is_file():
            print(f"WARNING: alloc lib '{alloc_lib}' not found; "
                  "alloc tracking disabled", file=sys.stderr)
            alloc_lib = None
    return bin_path, alloc_lib


def discover_algs(bin_path: Path) -> list[str]:
    out = subprocess.check_output([str(bin_path), "--alg-names"], text=True)
    return out.split()


def shell_words(argv: list[str]) -> str:
    return " ".join(shlex.quote(s) for s in argv)


def run_logged(cmd: list[str], log: Path, outputs: tuple[Path, ...], *,
               pass_fds: tuple[int, ...] = ()) -> bool:
    for path in outputs:
        path.unlink(missing_ok=True)
    with log.open("wb") as logf:
        logf.write(f"$ {shell_words(cmd)}\n".encode())
        logf.flush()
        rc = subprocess.call(cmd, stdout=logf, stderr=subprocess.STDOUT,
                             pass_fds=pass_fds)
    if rc != 0:
        print(f"    WARNING: failure (rc={rc}); see {log}", file=sys.stderr)
    else:
        missing = [p.name for p in outputs if not p.is_file() or p.stat().st_size == 0]
        if not missing:
            return True
        print(f"    WARNING: missing output ({', '.join(missing)}); see {log}",
              file=sys.stderr)
    for path in outputs:
        path.unlink(missing_ok=True)
    return False


def run_plain(bin_path: Path, alg: str, inp: Path, sort_options: list[str],
              iteration: int, outdir: Path) -> bool:
    bname = inp.name
    stats = outdir / f"run_{bname}_{alg}_{iteration}.json"
    log = outdir / f"run_{bname}_{alg}_{iteration}.log"

    cmd = [str(bin_path), f"--json-stats={stats}", *sort_options, alg, str(inp)]

    return run_logged(cmd, log, (stats,))


def run_alloc(bin_path: Path, alloc_lib: Path, alg: str, inp: Path, sort_options: list[str],
              outdir: Path) -> bool:
    allocout = outdir / f"alloc_{inp.name}_{alg}.json"
    log = allocout.with_suffix(".log")
    cmd = ["env", f"LD_PRELOAD={alloc_lib.resolve()}", str(bin_path),
           f"--alloc-stats={allocout}", *sort_options, alg, str(inp)]

    return run_logged(cmd, log, (allocout,))


def run_perf(bin_path: Path, alg: str, inp: Path, iteration: int,
             outdir: Path, perf_group: tuple[str, str, str], sort_options: list[str]) -> bool:
    bname = inp.name
    stats = outdir / f"run_{bname}_{alg}_{iteration}.json"
    perfout = outdir / f"perf_{bname}_{alg}_{iteration}.json"
    perfmeta = outdir / f"perfmeta_{bname}_{alg}_{iteration}.json"
    log = outdir / f"run_{bname}_{alg}_{iteration}.log"
    group_name, group_kind, group_spec = perf_group
    perfmeta.unlink(missing_ok=True)

    with ExitStack() as cleanup:
        control_read, control_write = os.pipe()
        cleanup.callback(os.close, control_read)
        cleanup.callback(os.close, control_write)
        ack_read, ack_write = os.pipe()
        cleanup.callback(os.close, ack_read)
        cleanup.callback(os.close, ack_write)

        cmd: list[str] = [
            "perf", "stat",
            "--delay=-1", f"--control=fd:{control_read},{ack_write}",
            "-j",
        ]
        if group_kind == "metric":
            cmd += ["-M", group_spec]
        else:
            cmd += ["-e", group_spec]
        cmd += [
            "-o", str(perfout),
            "--",
        ]
        cmd += [
            str(bin_path),
            f"--perf-ctrl-fd={control_write},{ack_read}",
            f"--json-stats={stats}",
            *sort_options, alg, str(inp),
        ]

        if not run_logged(cmd, log, (stats, perfout),
                          pass_fds=(control_read, control_write, ack_read, ack_write)):
            return False

    perfmeta.write_text(json.dumps({
        "group_name": group_name,
        "group_kind": group_kind,
        "group_spec": group_spec,
    }, indent=2) + "\n")
    return True


def perf_metricgroups() -> set[str]:
    """Names from `perf list metricgroup` (first column, post-header)."""
    try:
        out = subprocess.check_output(["perf", "list", "metricgroup"],
                                      text=True, stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        return set()
    names: set[str] = set()
    for line in out.splitlines():
        s = line.strip()
        if not s or s.endswith(":"):
            continue
        names.add(s.split()[0])
    return names


def alg_descriptions(bin_path: Path) -> dict[str, dict]:
    """Return {alg_name: {description, multicore}} from `sortstring --algs-json`."""
    try:
        raw = subprocess.check_output([str(bin_path), "--algs-json"], text=True,
                                      stderr=subprocess.DEVNULL)
        return json.loads(raw)
    except (OSError, subprocess.CalledProcessError, ValueError):
        return {}


def perf_descriptions() -> dict[str, dict[str, str]]:
    """Pull BriefDescription strings from `perf list --json` (events, metrics)
    and `perf list metricgroup` (groups). Returns
    {"events": {...}, "metrics": {...}, "groups": {...}}."""
    out: dict[str, dict[str, str]] = {"events": {}, "metrics": {}, "groups": {}}
    try:
        raw = subprocess.check_output(["perf", "list", "--json"], text=True,
                                      stderr=subprocess.DEVNULL)
        for entry in json.loads(raw):
            desc = entry.get("BriefDescription", "").strip()
            if not desc:
                continue
            if "MetricName" in entry:
                out["metrics"][entry["MetricName"]] = desc
            elif "EventName" in entry:
                out["events"][entry["EventName"]] = desc
    except (OSError, subprocess.CalledProcessError, ValueError):
        pass
    try:
        raw = subprocess.check_output(["perf", "list", "metricgroup"],
                                      text=True, stderr=subprocess.DEVNULL)
        for line in raw.splitlines():
            s = line.strip()
            if not s or s.endswith(":"):
                continue
            m = re.match(r"^(\S+)\s+\[(.+)\]\s*$", s)
            if m:
                out["groups"][m.group(1)] = m.group(2)
    except (OSError, subprocess.CalledProcessError):
        pass
    return out


def discover_perf_groups(requested: list[str] | None) -> list[tuple[str, str, str]]:
    if requested:
        groups: list[tuple[str, str, str]] = []
        for item in requested:
            if item == "basic-set":
                groups.append(BASIC_SET_GROUP)
            elif "," in item:
                groups.append((item, "event", item))
            else:
                groups.append((item, "metric", item))
        return groups

    available = perf_metricgroups()
    groups = []
    for label, candidates in TOPDOWN_ROLES:
        for name in candidates:
            if name in available:
                groups.append((label, "metric", name))
                break
    groups.append(BASIC_SET_GROUP)
    return groups


def read_cmake_cache(build_dir: Path) -> dict[str, str]:
    cache = build_dir / "CMakeCache.txt"
    out: dict[str, str] = {}
    if not cache.is_file():
        return out
    want = re.compile(
        r"^(CMAKE_BUILD_TYPE|CMAKE_[A-Z_]*FLAGS(?:_[A-Z]+)?|"
        r"CMAKE_C_COMPILER|CMAKE_CXX_COMPILER|MARCH|ENABLE_[A-Z_]+):[^=]*=(.*)$"
    )
    for line in cache.read_text(errors="replace").splitlines():
        m = want.match(line)
        if m:
            out[m.group(1)] = m.group(2)
    return out


def command_output(argv: list[str]) -> str | None:
    try:
        return subprocess.check_output(argv, text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        return None


def compiler_version(compiler: str | None) -> str | None:
    if not compiler:
        return None
    out = command_output([compiler, "--version"])
    if not out:
        return None
    return out.splitlines()[0]


def git_meta() -> dict[str, object]:
    sha = command_output(["git", "rev-parse", "--short=12", "HEAD"])
    dirty = subprocess.call(["git", "diff", "--quiet"],
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL) != 0
    return {"sha": sha, "dirty": dirty}


def parse_meminfo() -> dict[str, int]:
    out: dict[str, int] = {}
    try:
        text = Path("/proc/meminfo").read_text()
    except OSError:
        return out
    for line in text.splitlines():
        key, _, rest = line.partition(":")
        if key in {"MemTotal", "MemAvailable", "SwapTotal", "SwapFree"}:
            parts = rest.split()
            if parts:
                out[key] = int(parts[0]) * 1024
    return out


def read_recorded_switches(bin_path: Path) -> dict[str, list[str]]:
    out = command_output(["readelf", "-p", ".GCC.command.line", str(bin_path)])
    result = {"cxx": [], "c": []}
    if not out:
        return result
    c_re = re.compile(r"\bC[0-9]+\b")
    for line in out.splitlines():
        if "]" not in line:
            continue
        text = line.split("]", 1)[1].strip()
        if not text:
            continue
        if "C++" in text or "std=gnu++" in text:
            result["cxx"].append(text)
        elif c_re.search(text) or re.search(r"\bGNU C\b", text):
            result["c"].append(text)
        else:
            result["cxx"].append(text)
    return result


def write_meta(args: argparse.Namespace, groups: list[tuple[str, str, str]],
               bin_path: Path, sort_options: list[str], allocation_pass: bool) -> None:
    cmake_cache = read_cmake_cache(args.build_dir)
    meta = {
        "timestamp_utc": _datetime.datetime.now(_datetime.UTC).isoformat(),
        "command": sys.argv,
        "git": git_meta(),
        "build": {
            "dir": str(args.build_dir),
            "cmake_cache": cmake_cache,
            "recorded_gcc_switches": read_recorded_switches(bin_path),
        },
        "platform": {
            "hostname": command_output(["hostname"]),
            "uname": command_output(["uname", "-a"]),
            "lscpu": command_output(["lscpu"]),
            "meminfo": parse_meminfo(),
        },
        "tools": {
            "perf": command_output(["perf", "--version"]),
            "cc": compiler_version(cmake_cache.get("CMAKE_C_COMPILER")),
            "cxx": compiler_version(cmake_cache.get("CMAKE_CXX_COMPILER")),
        },
        "perf_groups": [
            {"name": name, "kind": kind, "spec": spec}
            for name, kind, spec in groups
        ],
        "perf_descriptions": perf_descriptions(),
        "alg_descriptions": alg_descriptions(bin_path),
        "options": {
            "inputs": [str(p) for p in args.inputs],
            "algs": args.algs,
            "iters": args.iters,
            "no_alloc": args.no_alloc,
            "allocation_pass": allocation_pass,
            "skip_build": args.skip_build,
            "sortstring_options": sort_options,
        },
    }
    (args.outdir / "meta.json").write_text(json.dumps(meta, indent=2) + "\n")


def main() -> int:
    args = parse_args()
    if args.iters < 2:
        sys.exit("ERROR: --iters must be at least 2; iteration 1 is the non-perf baseline")

    if not args.skip_build:
        if not args.build_dir.is_dir():
            sys.exit(
                f"ERROR: --build-dir '{args.build_dir}' does not exist; "
                f"configure it first with:\n"
                f"  cmake -B {args.build_dir} -G Ninja -DCMAKE_BUILD_TYPE=Release"
            )
        print(f"Building sortstring and libsortalloc in {args.build_dir} ...")
        subprocess.check_call(
            ["cmake", "--build", str(args.build_dir),
             "--target", "sortstring", "sortalloc"],
            stdout=subprocess.DEVNULL,
        )

    bin_path, alloc_lib = resolve_paths(args)

    inputs = [Path(p) for p in args.inputs]
    for inp in inputs:
        if not inp.is_file() or not os.access(inp, os.R_OK):
            sys.exit(f"ERROR: input '{inp}' not readable")

    if subprocess.call(["which", "perf"], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL) != 0:
        sys.exit("ERROR: perf not found on PATH")

    algs = args.algs or discover_algs(bin_path)
    sort_options = ["--raw"] if args.raw else []
    sort_options.extend(flag for flag in (args.text_pages, args.ptrs_pages) if flag is not None)
    args.outdir.mkdir(parents=True, exist_ok=True)
    perf_groups = discover_perf_groups(args.perf_groups)
    write_meta(args, perf_groups, bin_path, sort_options, allocation_pass=alloc_lib is not None)

    print(f"algs    = {' '.join(algs)}")
    print(f"inputs  = {' '.join(str(i) for i in inputs)}")
    print(f"outdir  = {args.outdir}")
    print(f"iters   = {args.iters}")
    print(f"raw     = {'on' if args.raw else 'off'}")
    print("perf    = " + ", ".join(f"{n}:{s}" for n, _, s in perf_groups))
    print(f"alloc   = {alloc_lib or '(disabled)'}")

    completed_iterations = 0
    failed_runs = 0
    for inp in inputs:
        for alg in algs:
            for it in range(1, args.iters + 1):
                if it == 1:
                    print(f"  {inp.name} {alg} iter={it} [perf=off] ...")
                    success = run_plain(bin_path, alg, inp, sort_options, it, args.outdir)
                else:
                    group = perf_groups[(it - 2) % len(perf_groups)]
                    print(f"  {inp.name} {alg} iter={it} [perf={group[0]}:{group[2]}] ...")
                    success = run_perf(bin_path, alg, inp, it, args.outdir, group, sort_options)
                completed_iterations += success
                failed_runs += not success

    if alloc_lib is not None:
        for inp in inputs:
            for alg in algs:
                print(f"  {inp.name} {alg} [allocation pass] ...")
                failed_runs += not run_alloc(bin_path, alloc_lib, alg, inp, sort_options, args.outdir)

    if failed_runs:
        print(f"ERROR: {failed_runs} benchmark run(s) failed; see logs in {args.outdir}/",
              file=sys.stderr)
    if completed_iterations == 0:
        return 1

    print(f"Writing report from {args.outdir}/", flush=True)
    report_script = Path(__file__).resolve().with_name("generate-report.py")
    report_status = subprocess.call([
        sys.executable,
        str(report_script),
        "-d", str(args.outdir),
        "-o", str(args.report),
    ])
    return 1 if failed_runs else report_status


if __name__ == "__main__":
    sys.exit(main())
