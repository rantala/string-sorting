#!/usr/bin/env python3
"""Generate report.html from JSON files in $DATADIR (default: data/).

Reads:
  - run_<...>_<iter>.json     : sortstring --json-stats output (one iteration)
  - perf_<...>_<iter>.json    : perf stat -j output paired with perf runs
  - perfmeta_<...>_<iter>.json: perf group metadata paired with perf runs
  - alloc_<input>_<alg>.json  : libsortalloc.so output from the allocation pass
  - meta.json                 : benchmark/build/platform metadata

Input and algorithm are read from the run JSON content (not the filename),
so algorithm names containing underscores parse correctly. Perf files are
paired with run files by swapping the `run_` filename prefix. Older data
uses this pairing for per-iteration allocation files as well.

Aggregates per-iteration timings as a trimmed mean (drop min/max), perf
counters and metrics as a median, and allocation stats as a median.
Emits sortable/filterable HTML tables covering all (input, algorithm) rows.
"""

import argparse
import html
import json
import math
import re
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import NamedTuple
from urllib.parse import quote

ITER_RE = re.compile(r"_(\d+)\.json$")
ROUTINE_MODE_RE = re.compile(r"Routine \((single core|multi core)\):")


def trimmed_mean(xs: list[float]) -> float | None:
    xs = [x for x in xs if x is not None]
    if not xs:
        return None
    if len(xs) < 3:
        return statistics.fmean(xs)
    return statistics.fmean(sorted(xs)[1:-1])


def median(xs: list[float]) -> float | None:
    xs = [x for x in xs if x is not None]
    if not xs:
        return None
    return statistics.median(xs)


class PerfMetric(NamedTuple):
    name: str
    unit: str
    event: str


# Older perf omits the percent sign from these built-in ratios in JSON.
LEGACY_PERCENT_UNITS = {
    "frontend cycles idle",
    "backend cycles idle",
    "of all branches",
    "of all cache refs",
    "of all L1-dcache accesses",
    "of all L1-icache accesses",
    "of all LL-cache accesses",
    "of all dTLB cache accesses",
    "of all iTLB cache accesses",
}


def parse_float(v) -> float | None:
    try:
        parsed = float(v)
    except (TypeError, ValueError):
        return None
    return parsed if math.isfinite(parsed) else None


def split_recorded_gcc_switches(value) -> dict[str, list[str]]:
    result = {"cxx": [], "c": []}
    if isinstance(value, dict):
        for key in ("cxx", "c"):
            items = value.get(key) or []
            if isinstance(items, list):
                result[key] = [str(item) for item in items if item is not None]
        return result
    if isinstance(value, list):
        c_re = re.compile(r"\bC[0-9]+\b")
        for item in value:
            text = str(item)
            if "C++" in text or "std=gnu++" in text:
                result["cxx"].append(text)
            elif c_re.search(text) or re.search(r"\bGNU C\b", text):
                result["c"].append(text)
            else:
                result["cxx"].append(text)
    return result


def parse_perf_file(path: Path) -> tuple[dict[str, float], dict[PerfMetric, float]]:
    counters: dict[str, float] = {}
    metrics: dict[PerfMetric, float] = {}
    try:
        text = path.read_text(errors="replace")
    except OSError as e:
        print(f"warning: {path.name}: {e}", file=sys.stderr)
        return counters, metrics
    metric_event = ""
    for line in text.splitlines():
        line = line.strip()
        if not line or not line.startswith("{"):
            continue
        try:
            obj = json.loads(line)
        except json.JSONDecodeError:
            continue
        # Additional metrics for an event can be emitted on separate lines.
        if "metricgroup" in obj:
            metric_event = ""
        event = obj.get("event") or obj.get("event-name")
        if event:
            metric_event = event
        value = obj.get("counter-value") or obj.get("counter")
        if event and value is not None:
            parsed = parse_float(value)
            if parsed is not None:
                counters[event] = parsed

        mvalue = parse_float(obj.get("metric-value"))
        munit = obj.get("metric-unit")
        if mvalue is not None and isinstance(munit, str):
            # Named metrics use two spaces between the unit and the metric name.
            unit, _, name = munit.strip().partition("  ")
            if unit.lower() not in {"", "(null)", "nan"}:
                metrics[PerfMetric(name.strip(), unit, metric_event)] = mvalue
    return counters, metrics


def infer_core_mode(run_obj: dict, log_path: Path) -> str:
    mode = run_obj.get("core_mode")
    if mode == "single core":
        return "single"
    if mode == "multi core":
        return "multi"
    if mode in {"single", "multi"}:
        return mode
    multicore = run_obj.get("multicore")
    if isinstance(multicore, bool):
        return "multi" if multicore else "single"
    try:
        for line in log_path.read_text(errors="replace").splitlines():
            m = ROUTINE_MODE_RE.search(line)
            if m:
                return "multi" if m.group(1) == "multi core" else "single"
    except OSError:
        pass
    alg = run_obj.get("algorithm") or ""
    if "_parallel" in alg or alg.startswith("parallel_"):
        return "multi"
    return "single"


def input_size(run_obj: dict) -> int | None:
    path = run_obj.get("input_path")
    if not path:
        return None
    try:
        return Path(path).stat().st_size
    except OSError:
        return None


def load_data(datadir: Path):
    runs: dict[tuple[str, str], list[dict]] = defaultdict(list)
    perfs: dict[tuple[str, str], dict[str, list[float]]] = defaultdict(
        lambda: defaultdict(list)
    )
    perf_metrics: dict[tuple[str, str], dict[PerfMetric, list[float]]] = defaultdict(
        lambda: defaultdict(list)
    )
    allocs: dict[tuple[str, str], list[dict]] = defaultdict(list)
    alloc_paths: dict[tuple[str, str], set[Path]] = defaultdict(set)
    perf_events: set[str] = set()
    metric_keys: set[PerfMetric] = set()
    perf_event_groups: dict[str, set[str]] = defaultdict(set)
    metric_groups: dict[PerfMetric, set[str]] = defaultdict(set)
    meta = {}
    meta_path = datadir / "meta.json"
    if meta_path.is_file():
        try:
            meta = json.loads(meta_path.read_text())
        except (OSError, json.JSONDecodeError) as e:
            print(f"warning: {meta_path.name}: {e}", file=sys.stderr)
    allocation_pass = (meta.get("options") or {}).get("allocation_pass")

    for entry in sorted(datadir.iterdir()):
        name = entry.name
        if not (name.startswith("run_") and name.endswith(".json")):
            continue
        try:
            obj = json.loads(entry.read_text())
        except (OSError, json.JSONDecodeError) as e:
            print(f"warning: {name}: {e}", file=sys.stderr)
            continue
        input_name = obj.get("input")
        alg = obj.get("algorithm")
        if not input_name or not alg:
            print(f"warning: {name}: missing input/algorithm", file=sys.stderr)
            continue
        key = (input_name, alg)
        obj["core_mode"] = infer_core_mode(obj, entry.with_suffix(".log"))
        obj["input_bytes"] = input_size(obj)
        runs[key].append(obj)

        suffix = name[len("run_") :]
        perf_path = entry.with_name("perf_" + suffix)
        if perf_path.is_file():
            group = "perf"
            perfmeta_path = entry.with_name("perfmeta_" + suffix)
            if perfmeta_path.is_file():
                try:
                    perfmeta = json.loads(perfmeta_path.read_text())
                    group = perfmeta.get("group_spec") or perfmeta.get("group_name") or group
                    if perfmeta.get("group_kind") == "event":
                        group = perfmeta.get("group_name") or group
                except (OSError, json.JSONDecodeError) as e:
                    print(f"warning: {perfmeta_path.name}: {e}", file=sys.stderr)
            counters, metrics = parse_perf_file(perf_path)
            for ev, val in counters.items():
                perfs[key][ev].append(val)
                perf_events.add(ev)
                perf_event_groups[ev].add(group)
            for metric, val in metrics.items():
                perf_metrics[key][metric].append(val)
                metric_keys.add(metric)
                metric_groups[metric].add(group)

        if allocation_pass:
            alloc_paths[key].add(entry.with_name("alloc_" + ITER_RE.sub(".json", suffix)))
        elif allocation_pass is None:
            alloc_paths[key].add(entry.with_name("alloc_" + suffix))

    for key, paths in alloc_paths.items():
        for alloc_path in sorted(paths):
            if not alloc_path.is_file():
                continue
            try:
                allocs[key].append(json.loads(alloc_path.read_text()))
            except (OSError, json.JSONDecodeError) as e:
                print(f"warning: {alloc_path.name}: {e}", file=sys.stderr)

    return (runs, perfs, perf_metrics, allocs, sorted(perf_events),
            sorted(metric_keys), meta, perf_event_groups, metric_groups)


def ratio(num, den, scale=1.0):
    if num is None or den in (None, 0):
        return None
    return scale * num / den


def build_rows(runs, perfs, perf_metrics, allocs, perf_events, metric_keys):
    keys = sorted(set(runs))
    rows = []
    for input_name, alg in keys:
        rs = runs.get((input_name, alg), [])
        ps = perfs.get((input_name, alg), {})
        ms = perf_metrics.get((input_name, alg), {})
        als = allocs.get((input_name, alg), [])

        row = {
            "input": input_name,
            "algorithm": alg,
            "n": rs[0].get("n_strings") if rs else None,
            "input_bytes": rs[0].get("input_bytes") if rs else None,
            "core_mode": rs[0].get("core_mode") if rs else None,
            "wall_ms": trimmed_mean([r.get("wall_ms") for r in rs]),
            "cpu_ms": trimmed_mean([r.get("cputime_ms") for r in rs]),
            "iters": len(rs),
        }
        for ev in perf_events:
            row[f"perf:{ev}"] = median(ps.get(ev, []))
        for metric in metric_keys:
            row[metric] = median(ms.get(metric, []))

        cycles = row.get("perf:cycles")
        instructions = row.get("perf:instructions")
        branches = row.get("perf:branches")
        branch_misses = row.get("perf:branch-misses")
        cache_refs = row.get("perf:cache-references")
        cache_misses = row.get("perf:cache-misses")
        row["derived:IPC"] = ratio(instructions, cycles)
        row["derived:branch_miss_rate"] = ratio(branch_misses, branches, 100.0)
        row["derived:cache_miss_rate"] = ratio(cache_misses, cache_refs, 100.0)

        if als:
            row["bytes_peak"] = median([a.get("bytes_peak") for a in als])
            row["bytes_total"] = median([a.get("bytes_total") for a in als])
            row["alloc_calls"] = median(
                [
                    (a.get("calls_malloc") or 0)
                    + (a.get("calls_calloc") or 0)
                    + (a.get("calls_realloc") or 0)
                    + (a.get("calls_aligned") or 0)
                    for a in als
                ]
            )
        rows.append(row)
    return rows


def fmt(v, kind="num"):
    if v is None:
        return ""
    if kind == "ms":
        return f"{v:.2f}"
    if kind == "count":
        return f"{int(v)}"
    if kind == "bytes":
        if v < 1024:
            return f"{int(v)} B"
        if v < 1024 * 1024:
            return f"{v / 1024:.1f} kB"
        return f"{v / (1024 * 1024):.1f} MB"
    if kind == "big":
        if abs(v) >= 1e6:
            return f"{v / 1e6:.2f}M"
        if abs(v) >= 1e3:
            return f"{v / 1e3:.2f}k"
        return f"{v:.0f}"
    if kind == "pct":
        return f"{v:.2f}%"
    return f"{v:.2f}"


TOPDOWN_BUCKETS = ("frontend", "backend", "bad_speculation", "retiring")
TOPDOWN_GROUP_ORDER = (
    "PipelineL1",
    "TopdownL1",
    "PipelineL2",
    "TopdownL2",
    "frontend_bound_group",
    "tma_frontend_bound_group",
    "backend_bound_group",
    "tma_backend_bound_group",
    "bad_speculation_group",
    "tma_bad_speculation_group",
    "retiring_group",
    "tma_retiring_group",
)


def topdown_sort_key(name):
    base = name[len("tma_"):] if name.startswith("tma_") else name
    for i, bucket in enumerate(TOPDOWN_BUCKETS):
        if base == bucket or base.startswith(bucket + "_"):
            return (i, len(base), base)
    return (len(TOPDOWN_BUCKETS), 0, base)


def topdown_display_group(metric_groups, metric):
    groups = metric_groups.get(metric, ())
    name = metric.name or metric.unit
    base = name[len("tma_"):] if name.startswith("tma_") else name
    intel = name.startswith("tma_") or any(
        g.startswith("tma_") or g.startswith("Topdown") for g in groups
    )
    l1 = "TopdownL1" if intel else "PipelineL1"
    if l1 not in groups:
        if "PipelineL1" in groups:
            l1 = "PipelineL1"
        elif "TopdownL1" in groups:
            l1 = "TopdownL1"

    top_level = {
        "frontend": "frontend_bound",
        "backend": "backend_bound",
        "bad_speculation": "bad_speculation",
        "retiring": "retiring",
    }
    drilldown = {
        "frontend": "tma_frontend_bound_group" if intel else "frontend_bound_group",
        "backend": "tma_backend_bound_group" if intel else "backend_bound_group",
        "bad_speculation": (
            "tma_bad_speculation_group" if intel else "bad_speculation_group"
        ),
        "retiring": "tma_retiring_group" if intel else "retiring_group",
    }
    for bucket, group in drilldown.items():
        root = top_level[bucket]
        if base == bucket or base == root:
            return l1
        if base.startswith(root + "_"):
            return group
    return group_label(metric_groups, metric)


def topdown_group_sort_key(group):
    try:
        return (TOPDOWN_GROUP_ORDER.index(group), group)
    except ValueError:
        return (len(TOPDOWN_GROUP_ORDER), group)

GROUP_DESCRIPTIONS = {
    "Run": "Benchmark identity and timing from sortstring JSON output.",
    "Derived": "Report-derived metrics computed from available raw perf counters.",
    "Allocation": "Allocation statistics from the scoped libsortalloc tracker.",
    "basic-set": "Generic perf stat hardware/software counters collected with -e.",
    "Basic set": "Generic perf stat hardware/software counters collected with -e.",
    "perf": "Perf counters or metrics from data without perfmeta group metadata.",
    "Perf": "Perf counters or metrics from data without perfmeta group metadata.",
    "Topdown events": "Perf events emitted while collecting top-down metric groups.",
    "PipelineL1": "AMD top-down level 1 pipeline breakdown.",
    "PipelineL2": "AMD top-down level 2 pipeline breakdown.",
    "frontend_bound_group": "AMD top-down frontend-bound drill-down metrics.",
    "backend_bound_group": "AMD top-down backend-bound drill-down metrics.",
    "bad_speculation_group": "AMD top-down bad-speculation drill-down metrics.",
    "retiring_group": "AMD top-down retiring drill-down metrics.",
    "TopdownL1": "Intel top-down level 1 microarchitecture breakdown.",
    "TopdownL2": "Intel top-down level 2 microarchitecture breakdown.",
    "tma_frontend_bound_group": "Intel TMA frontend-bound drill-down metrics.",
    "tma_backend_bound_group": "Intel TMA backend-bound drill-down metrics.",
    "tma_bad_speculation_group": "Intel TMA bad-speculation drill-down metrics.",
    "tma_retiring_group": "Intel TMA retiring drill-down metrics.",
}

SCRIPT_COLUMN_DESCRIPTIONS = {
    "Input": "Input file basename from sortstring JSON.",
    "Strings": "Number of strings sorted.",
    "Input size": "Input file size from the recorded input path.",
    "Algorithm": "Sorting routine name.",
    "Cores": "Whether the routine is registered as single-core or multi-core.",
    "Wall (ms)": "Wall-clock elapsed time for the sort region.",
    "CPU (ms)": "Process CPU time for the sort region.",
    "Iters": "Number of benchmark iterations included in this aggregate.",
    "IPC": "Instructions per cycle: instructions / cycles.",
    "Branch miss": "Branch miss rate: branch-misses / branches.",
    "Cache miss": "Cache miss rate: cache-misses / cache-references.",
    "Alloc peak": "Peak bytes in use through malloc/free-family APIs during the sort region.",
    "Alloc total": "Total bytes allocated through malloc/free-family APIs during the sort region.",
    "Alloc calls": "Total malloc/calloc/realloc/aligned allocation calls during the sort region.",
}

_PERF_DESCS: dict[str, dict[str, str]] = {}
_BASIC_SET_ORDER: list[str] = []
_ALG_DESCS: dict[str, dict] = {}


def set_perf_descriptions(d):
    _PERF_DESCS["events"] = d["events"]
    _PERF_DESCS["metrics"] = d["metrics"]
    _PERF_DESCS["groups"] = d["groups"]


def set_basic_set_order(meta):
    _BASIC_SET_ORDER.clear()
    for g in meta.get("perf_groups", []):
        if g.get("kind") == "event" and g.get("name") == "basic-set":
            _BASIC_SET_ORDER.extend(g.get("spec", "").split(","))
            break


def set_alg_descriptions(d):
    _ALG_DESCS.clear()
    _ALG_DESCS.update(d)


def ordered_metrics(metric_keys, metric_groups):
    ordered = []
    for m in metric_keys:
        group = topdown_display_group(metric_groups, m)
        key = (topdown_group_sort_key(group), topdown_sort_key(m.name or m.unit))
        ordered.append((key, m))
    ordered.sort()
    return [m for _, m in ordered]


HEAD_CSS = """
:root {
  --bg: #fff;
  --fg: #111;
  --muted: #666;
  --border: #bbb;
  --th-bg: #eee;
  --row-alt-bg: #f6f6f6;
  --link: #06c;
}
@media (prefers-color-scheme: dark) {
  :root {
    --bg: #1a1a1a;
    --fg: #e6e6e6;
    --muted: #999;
    --border: #444;
    --th-bg: #2a2a2a;
    --row-alt-bg: #222;
    --link: #6cf;
  }
}
html, body { background: var(--bg); color: var(--fg); }
body { font-family: sans-serif; margin: 1em; }
a { color: var(--link); }
table { border-collapse: collapse; margin-bottom: 1em; }
th, td { border: 1px solid var(--border); padding: 4px 8px; text-align: right; font-variant-numeric: tabular-nums; }
th { background: var(--th-bg); cursor: pointer; user-select: none; position: sticky; top: 0; }
td.sticky, th.sticky { position: sticky; left: 0; z-index: 2; background: var(--bg); }
thead th.sticky { z-index: 4; background: var(--th-bg); }
thead tr:first-child th { text-align: left; }
th:first-child, th:nth-child(2), td:first-child, td:nth-child(2) { text-align: left; }
tr:nth-child(even) td { background: var(--row-alt-bg); }
tr:nth-child(even) td.sticky { background: var(--row-alt-bg); }
th.sort-asc::after { content: " \\25B2"; }
th.sort-desc::after { content: " \\25BC"; }
.meta { color: var(--muted); font-size: smaller; }
.metadata { display: grid; grid-template-columns: repeat(auto-fit, minmax(24em, 1fr)); gap: 0.5em 2em; margin-bottom: 1em; }
.metadata dl { margin: 0; }
.metadata dt { color: var(--muted); float: left; clear: left; min-width: 9em; }
.metadata dd { margin: 0 0 0.25em 10em; }
.controls { display: flex; flex-wrap: wrap; gap: 0.75em 1em; align-items: end; margin: 1em 0; }
.controls label { display: grid; gap: 0.25em; color: var(--muted); font-size: smaller; }
.controls input, .controls select { font: inherit; color: var(--fg); background: var(--bg); border: 1px solid var(--border); padding: 0.35em 0.5em; min-width: 16em; }
.input-section[hidden], tr[hidden] { display: none; }
.input-section h2 { font-size: 1.1em; margin: 1.25em 0 0.5em; }
"""

SORT_JS = r"""
document.querySelectorAll('table.sortable').forEach(table => {
  const headers = table.tHead.rows[table.tHead.rows.length - 1].cells;
  for (let col = 0; col < headers.length; col++) {
    headers[col].addEventListener('click', () => sortBy(table, col, headers[col]));
  }
});
function sortBy(table, col, th) {
  const tbody = table.tBodies[0];
  const rows = Array.from(tbody.rows);
  const asc = !th.classList.contains('sort-asc');
  Array.from(th.parentNode.cells).forEach(h => h.classList.remove('sort-asc','sort-desc'));
  th.classList.toggle('sort-asc', asc);
  th.classList.toggle('sort-desc', !asc);
  const key = r => {
    const t = r.cells[col].dataset.sort ?? r.cells[col].textContent;
    const n = parseFloat(t);
    return isNaN(n) ? t : n;
  };
  rows.sort((a, b) => {
    const ka = key(a), kb = key(b);
    if (ka < kb) return asc ? -1 : 1;
    if (ka > kb) return asc ? 1 : -1;
    return 0;
  });
  rows.forEach(r => tbody.appendChild(r));
}
const inputFilter = document.getElementById('input-filter');
const algFilter = document.getElementById('algorithm-filter');
const coreFilter = document.getElementById('core-filter');
const perfFilter = document.getElementById('perf-filter');
const tableMode = document.getElementById('table-mode');
function applyFilters() {
  const inputNeedle = (inputFilter?.value ?? '').toLowerCase();
  const algNeedle = (algFilter?.value ?? '').toLowerCase();
  const coreMode = coreFilter?.value ?? 'both';
  const perfMode = perfFilter?.value ?? 'both';
  const perInput = tableMode?.value === 'per-input';
  document.getElementById('all-table').hidden = perInput;
  document.getElementById('per-input-tables').hidden = !perInput;
  document.querySelectorAll('[data-perf-kind]').forEach(el => {
    const kinds = (el.dataset.perfKind ?? '').split(/\s+/).filter(Boolean);
    el.hidden = !(perfMode === 'both' || kinds.includes(perfMode));
  });
  document.querySelectorAll('table.sortable tbody tr').forEach(row => {
    const input = row.dataset.input ?? '';
    const alg = row.dataset.algorithm ?? '';
    const core = row.dataset.core ?? '';
    const coreOk = coreMode === 'both' || core === coreMode;
    row.hidden = !input.includes(inputNeedle) || !alg.includes(algNeedle) || !coreOk;
  });
  document.querySelectorAll('.input-section').forEach(section => {
    const anyVisible = Array.from(section.querySelectorAll('tbody tr')).some(row => !row.hidden);
    section.hidden = !anyVisible;
  });
}
[inputFilter, algFilter, coreFilter, perfFilter, tableMode].forEach(el => {
  el?.addEventListener('input', applyFilters);
  el?.addEventListener('change', applyFilters);
});
applyFilters();
"""


def render_metadata(meta):
    if not meta:
        return ""
    git = meta.get("git") or {}
    build = meta.get("build") or {}
    cache = build.get("cmake_cache") or {}
    switches = split_recorded_gcc_switches(build.get("recorded_gcc_switches"))
    c_switches = switches["c"]
    cxx_switches = switches["cxx"]
    platform = meta.get("platform") or {}
    tools = meta.get("tools") or {}
    meminfo = platform.get("meminfo") or {}
    perf_groups = meta.get("perf_groups") or []
    group_names = ", ".join(g.get("spec", "") for g in perf_groups if g.get("spec"))
    dirty = " dirty" if git.get("dirty") else ""
    items = [
        ("Generated", meta.get("timestamp_utc")),
        ("Git", f"{git.get('sha') or ''}{dirty}"),
        ("Build dir", build.get("dir")),
        ("Build type", cache.get("CMAKE_BUILD_TYPE")),
        ("C compiler", cache.get("CMAKE_C_COMPILER")),
        ("C++ compiler", cache.get("CMAKE_CXX_COMPILER")),
        ("C version", tools.get("cc")),
        ("C++ version", tools.get("cxx")),
        ("C++ switches", " | ".join(cxx_switches[:8])),
        ("C switches", " | ".join(c_switches[:8])),
        ("MARCH", cache.get("MARCH")),
        ("Host", platform.get("hostname")),
        ("Kernel", platform.get("uname")),
        ("perf", tools.get("perf")),
        ("Mem total", fmt(meminfo.get("MemTotal"), "bytes") if meminfo.get("MemTotal") else None),
        ("Swap total", fmt(meminfo.get("SwapTotal"), "bytes") if meminfo.get("SwapTotal") else None),
        ("Perf groups", group_names),
    ]
    out = ['<section class="metadata"><dl>']
    for label, value in items:
        if value:
            out.append(f"<dt>{html.escape(label)}</dt><dd>{html.escape(str(value))}</dd>")
    out.append("</dl></section>")
    return "\n".join(out)


def group_label(groups, name):
    labels = ["Basic set" if label == "basic-set" else label
              for label in sorted(groups.get(name, []))]
    return ", ".join(labels) if labels else "Perf"


def event_display_group(perf_event_groups, ev):
    group = group_label(perf_event_groups, ev)
    if group == "Basic set":
        return group
    if group == "Perf":
        return group
    return "Topdown events"


def perf_event_sort_key(perf_event_groups, ev):
    group = event_display_group(perf_event_groups, ev)
    group_priority = 0 if group == "Basic set" else 1
    try:
        spec_pos = _BASIC_SET_ORDER.index(ev)
    except ValueError:
        spec_pos = len(_BASIC_SET_ORDER)
    return (group_priority, group, spec_pos, ev)


def perf_kind_for(groups):
    """Classify a column by the collection modes it appeared under.
    Returns a space-separated token list ('basic-set', 'topdown', or both)
    for the data-perf-kind attribute consumed by the report filter JS."""
    kinds = {"basic-set" if group == "basic-set" else "topdown" for group in groups}
    return " ".join(sorted(kinds)) if kinds else "basic-set"


def group_description(group):
    parts = []
    for part in group.split(", "):
        d = GROUP_DESCRIPTIONS.get(part) or _PERF_DESCS["groups"].get(part)
        if d:
            parts.append(d)
    return " ".join(parts)


def normalized_perf_event(label):
    if label.startswith("cpu/") and label.endswith("/"):
        body = label[len("cpu/"):-1]
        return body.split(",", 1)[0] or label
    return label


def column_description(label, key=None):
    if isinstance(key, PerfMetric):
        name = key.name or key.unit
        desc = _PERF_DESCS["metrics"].get(name) or f"Perf metric {name}."
        if key.event:
            desc += f" Perf event {key.event}."
        return desc
    d = SCRIPT_COLUMN_DESCRIPTIONS.get(label)
    if d:
        return d
    d = _PERF_DESCS["metrics"].get(label) or _PERF_DESCS["events"].get(label)
    if d:
        return d
    if isinstance(key, str) and key.startswith("perf:"):
        event = key[len("perf:"):]
        normalized = normalized_perf_event(event)
        if normalized != event:
            return f"Perf event {normalized} ({event})."
        return f"Perf event {event}."
    return ""


def th(label, *, colspan=None, title=None, sticky=False, sticky_left=None,
       perf_kind=None):
    attrs = []
    if colspan is not None:
        attrs.append(f'colspan="{colspan}"')
    if title:
        attrs.append(f'title="{html.escape(title)}"')
    if perf_kind:
        attrs.append(f'data-perf-kind="{html.escape(perf_kind)}"')
    if sticky:
        attrs.append('class="sticky"')
        if sticky_left is not None:
            attrs.append(f'style="--sticky-left: {sticky_left}"')
    attr_text = "" if not attrs else " " + " ".join(attrs)
    return f"<th{attr_text}>{html.escape(label)}</th>"


def common_value(rows, key):
    vals = {row.get(key) for row in rows if row.get(key) is not None}
    return next(iter(vals)) if len(vals) == 1 else None


def metric_columns(metric_keys, metric_groups):
    labels = {}
    for metric in metric_keys:
        label = metric.name or metric.event
        labels[metric] = f"{label} ({metric.unit})" if label else metric.unit
    label_counts = Counter(labels.values())
    for metric in ordered_metrics(metric_keys, metric_groups):
        label = labels[metric]
        if label_counts[label] > 1 and metric.event:
            label = f"{label} [{metric.event}]"
        is_percent = metric.unit.startswith("%") or metric.unit in LEGACY_PERCENT_UNITS
        group = topdown_display_group(metric_groups, metric)
        yield (group, label, metric, "pct" if is_percent else "num",
               perf_kind_for(metric_groups.get(metric, ())))


def table_columns(perf_events, metric_keys, perf_event_groups, metric_groups,
                  per_input=False, common_iters=None):
    cols = []
    if not per_input:
        cols.extend([
            ("Run", "Input", "input", "str", None),
            ("Run", "Strings", "n", "big", None),
            ("Run", "Input size", "input_bytes", "bytes", None),
        ])
    cols.extend([
        ("Run", "Algorithm", "algorithm", "str", None),
        ("Run", "Cores", "core_mode", "str", None),
        ("Run", "Wall (ms)", "wall_ms", "ms", None),
        ("Run", "CPU (ms)", "cpu_ms", "ms", None),
    ])
    if common_iters is None:
        cols.append(("Run", "Iters", "iters", "count", None))
    sorted_events = sorted(perf_events,
                           key=lambda ev: perf_event_sort_key(perf_event_groups, ev))
    basic_evs = [ev for ev in sorted_events
                 if group_label(perf_event_groups, ev) == "Basic set"]
    other_evs = [ev for ev in sorted_events if ev not in basic_evs]
    derived_after = {
        "instructions":  ("IPC", "derived:IPC", "num"),
        "branch-misses": ("Branch miss", "derived:branch_miss_rate", "pct"),
        "cache-misses":  ("Cache miss", "derived:cache_miss_rate", "pct"),
    }
    placed_derived: set[str] = set()
    for ev in basic_evs:
        kind = perf_kind_for(perf_event_groups.get(ev, ()))
        cols.append(("Basic set", ev, f"perf:{ev}", "big", kind))
        if ev in derived_after:
            label, key, fmt_kind = derived_after[ev]
            cols.append(("Basic set", label, key, fmt_kind, "basic-set"))
            placed_derived.add(ev)
    for ev, (label, key, fmt_kind) in derived_after.items():
        if ev not in placed_derived:
            cols.append(("Basic set", label, key, fmt_kind, "basic-set"))
    perf_metric_cols = list(metric_columns(metric_keys, metric_groups))
    cols.extend(col for col in perf_metric_cols if col[0] == "Basic set")
    for ev in other_evs:
        kind = perf_kind_for(perf_event_groups.get(ev, ()))
        cols.append((event_display_group(perf_event_groups, ev), ev,
                     f"perf:{ev}", "big", kind))
    cols.extend(col for col in perf_metric_cols if col[0] != "Basic set")
    cols.extend(
        [
            ("Allocation", "Alloc peak", "bytes_peak", "bytes", "allocation"),
            ("Allocation", "Alloc total", "bytes_total", "bytes", "allocation"),
            ("Allocation", "Alloc calls", "alloc_calls", "count", "allocation"),
        ]
    )
    return cols


def render_one_table(rows, cols, common_iters=None):
    out = ['<table class="sortable"><thead><tr>']
    i = 0
    while i < len(cols):
        group = cols[i][0]
        group_text = group
        if group == "Run" and common_iters is not None:
            group_text = f"Run (iters={int(common_iters)})"
        span = 1
        while i + span < len(cols) and cols[i + span][0] == group:
            span += 1
        kinds: set[str] = set()
        for c in cols[i:i + span]:
            if c[4]:
                kinds.update(c[4].split())
        kind = " ".join(sorted(kinds)) if kinds else None
        sticky_title = group_description(group)
        out.append(th(group_text, colspan=span, title=sticky_title, perf_kind=kind))
        i += span
    out.append("</tr><tr>")
    for _, label, key, _, kind in cols:
        sticky = key == "algorithm"
        out.append(th(label, title=column_description(label, key),
                      sticky=sticky, perf_kind=kind))
    out.append("</tr></thead><tbody>")
    for row in rows:
        row_input = html.escape(str(row.get("input") or "").lower())
        row_alg = html.escape(str(row.get("algorithm") or "").lower())
        row_core = html.escape(str(row.get("core_mode") or "").lower())
        out.append(
            f'<tr data-input="{row_input}" data-algorithm="{row_alg}" '
            f'data-core="{row_core}">'
        )
        for _, _, key, kind, perf_kind in cols:
            raw = row.get(key)
            sort_val = "" if raw is None else str(raw)
            if kind == "str":
                text = html.escape(raw) if raw else ""
            else:
                text = html.escape(fmt(raw, kind))
            if key == "algorithm":
                desc = (_ALG_DESCS.get(raw) or {}).get("description") if raw else None
                title_attr = f' title="{html.escape(desc)}"' if desc and desc != raw else ""
                if perf_kind:
                    out.append(
                        f'<td class="sticky"{title_attr} data-sort="{html.escape(sort_val)}" '
                        f'data-perf-kind="{html.escape(perf_kind)}">{text}</td>'
                    )
                else:
                    out.append(
                        f'<td class="sticky"{title_attr} data-sort="{html.escape(sort_val)}">{text}</td>'
                    )
            else:
                if perf_kind:
                    out.append(
                        f'<td data-sort="{html.escape(sort_val)}" '
                        f'data-perf-kind="{html.escape(perf_kind)}">{text}</td>'
                    )
                else:
                    out.append(f'<td data-sort="{html.escape(sort_val)}">{text}</td>')
        out.append("</tr>")
    out.append("</tbody></table>")
    return "\n".join(out)


def render_table(rows, perf_events, metric_keys, perf_event_groups, metric_groups):
    all_common_iters = common_value(rows, "iters")
    cols = table_columns(perf_events, metric_keys, perf_event_groups, metric_groups,
                         common_iters=all_common_iters)
    by_input: dict[str, list[dict]] = defaultdict(list)
    for row in rows:
        by_input[row.get("input") or ""].append(row)

    out = [
        '<div class="controls">',
        '<label>Input filter<input id="input-filter" type="search" autocomplete="off"></label>',
        '<label>Algorithm filter<input id="algorithm-filter" type="search" autocomplete="off"></label>',
        '<label>Core mode<select id="core-filter">'
        '<option value="both" selected>single + multi</option>'
        '<option value="single">single</option>'
        '<option value="multi">multi</option>'
        '</select></label>',
        '<label>Perf view<select id="perf-filter">'
        '<option value="both" selected>topdown + basic set + allocation</option>'
        '<option value="topdown">topdown</option>'
        '<option value="basic-set">basic set</option>'
        '<option value="allocation">allocation</option>'
        '</select></label>',
        '<label>Table view<select id="table-mode">'
        '<option value="per-input" selected>Table per input</option>'
        '<option value="all">Single table</option>'
        '</select></label>',
        '</div>',
        '<section id="all-table" hidden>',
        render_one_table(rows, cols, all_common_iters),
        '</section>',
        '<section id="per-input-tables">',
    ]
    for input_name, input_rows in sorted(by_input.items()):
        input_common_iters = common_value(input_rows, "iters")
        per_input_cols = table_columns(perf_events, metric_keys, perf_event_groups,
                                       metric_groups, per_input=True,
                                       common_iters=input_common_iters)
        n_values = sorted({r.get("n") for r in input_rows if r.get("n") is not None})
        n_text = ", ".join(fmt(n, "big") for n in n_values)
        size_values = sorted({
            r.get("input_bytes") for r in input_rows
            if r.get("input_bytes") is not None
        })
        size_text = ", ".join(fmt(sz, "bytes") for sz in size_values)
        details = ", ".join(x for x in [f"{n_text} strings" if n_text else "",
                                        size_text] if x)
        title = input_name if not details else f"{input_name} ({details})"
        out.append('<section class="input-section">')
        out.append(f"<h2>{html.escape(title)}</h2>")
        out.append(render_one_table(input_rows, per_input_cols, input_common_iters))
        out.append("</section>")
    out.append("</section>")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("-d", "--datadir", default="data", type=Path)
    ap.add_argument("-o", "--output", default="report.html", type=Path)
    args = ap.parse_args()

    if not args.datadir.is_dir():
        print(f"ERROR: datadir '{args.datadir}' is not a directory", file=sys.stderr)
        return 1

    (runs, perfs, perf_metrics, allocs, perf_events, metric_keys, meta,
     perf_event_groups, metric_groups) = load_data(args.datadir)
    if not runs:
        print(f"ERROR: no run_*.json files found under {args.datadir}", file=sys.stderr)
        return 1

    set_perf_descriptions(meta["perf_descriptions"])
    set_basic_set_order(meta)
    set_alg_descriptions(meta["alg_descriptions"])

    rows = build_rows(runs, perfs, perf_metrics, allocs, perf_events, metric_keys)

    html_out = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="color-scheme" content="light dark">
<title>string-sorting report</title>
<style>{HEAD_CSS}</style>
</head>
<body>
<h1>String sorting benchmark report</h1>
<p class="meta">Click a column header to sort. Generated from JSON files under
<code>{html.escape(str(args.datadir))}</code>.</p>
{render_metadata(meta)}
{render_table(rows, perf_events, metric_keys, perf_event_groups, metric_groups)}
<script>{SORT_JS}</script>
</body>
</html>
"""
    args.output.write_text(html_out)
    output_abs = args.output.resolve()
    output_url = "file://" + quote(str(output_abs))
    print(f"wrote {args.output} ({len(rows)} rows, {len(perf_events)} perf events, {len(metric_keys)} metrics)")
    print(output_url)
    return 0


if __name__ == "__main__":
    sys.exit(main())
