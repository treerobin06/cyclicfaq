#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""E-Add1: Hardware Microarchitecture Attribution via Linux `perf stat` on yao NUMA-0.

Compares L2 Pure vs v3 Pure vs v3 Hybrid vs OppPair-Rank (+GS) vs Lean-Wedge
across TLC-W7, BTS-W6, BORG-W2, ENCODE-W2, plus 1T/8T/16T LLC contention probe on TLC-W7.
Zero bare assert statements; zero hardcoded user-home paths; finite JSON only.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import platform
import shutil
import subprocess
import sys
import time
from typing import Optional

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ADDON_ROOT = os.path.dirname(SCRIPT_DIR)
V3_ROOT = os.path.dirname(ADDON_ROOT)


def src_source_shas(v3_root: str = V3_ROOT) -> dict[str, str]:
    out: dict[str, str] = {}
    for key, fn in (("engine_v3_hpp_sha256", "engine_v3.hpp"), ("bench_v3_cpp_sha256", "bench_v3.cpp")):
        p = os.path.join(v3_root, "src", fn)
        if os.path.isfile(p):
            h = hashlib.sha256()
            with open(p, "rb") as f:
                while True:
                    chunk = f.read(1 << 16)
                    if not chunk:
                        break
                    h.update(chunk)
            out[key] = h.hexdigest()
    return out

PERF_EVENTS = (
    "cycles,instructions,"
    "L1-dcache-loads,L1-dcache-load-misses,"
    "l2_rqsts.miss,"
    "LLC-loads,LLC-load-misses,"
    "branch-instructions,branch-misses,"
    "page-faults,context-switches"
)

DEFAULT_WORKLOADS = [
    "TLC-W7_1d_citywide",
    "BTS-W6_1mo_delayed15_citywide",
    "BORG-W2_dyn_by_hw_tier",
    "ENCODE-W2_k562_genome",
]

DEFAULT_ENGINES = [
    ("l2_pure", 1),
    ("v3_pure", 1),
    ("v3_hybrid", 1),
    ("opp_rank", 1),
    ("opp_rank_gs", 1),
    ("fs_wedge", 1),
    ("fs_wedge_gs", 1),
    ("sweep_csr", 1),
    ("lean_wedge", 1),
]


def fail(msg: str) -> None:
    sys.stderr.write(f"[E-ADD1 FAIL] {msg}\n")
    sys.exit(1)


def parse_perf_csv(stderr_txt: str) -> dict:
    """Parse `/usr/bin/perf stat -x,` CSV output safely."""
    counters = {}
    raw_lines = []
    for raw in stderr_txt.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        raw_lines.append(line)
        parts = [p.strip() for p in line.split(",")]
        if len(parts) < 3:
            continue
        val_str = parts[0]
        event_name = parts[2]
        # Strip optional :u / :k / cpu_core/... modifiers
        clean_evt = event_name.split(":")[0]
        if "/" in clean_evt and clean_evt.endswith("/"):
            inner = clean_evt.split("/", 1)[1].rstrip("/")
            clean_evt = inner or clean_evt
        if val_str.startswith("<") or not val_str:
            counters[clean_evt] = None
            continue
        try:
            v = float(val_str)
            counters[clean_evt] = int(round(v)) if math.isfinite(v) else None
        except ValueError:
            counters[clean_evt] = None
    return {"counters": counters, "raw_lines": raw_lines}


def compute_derived(counters: dict, iters: int) -> dict:
    n_it = max(1, int(iters))
    cyc = counters.get("cycles")
    ins = counters.get("instructions")
    l1_l = counters.get("L1-dcache-loads")
    l1_m = counters.get("L1-dcache-load-misses")
    llc_l = counters.get("LLC-loads")
    llc_m = counters.get("LLC-load-misses")
    br_i = counters.get("branch-instructions")
    br_m = counters.get("branch-misses")

    def ratio_pct(num, den):
        if num is None or den is None or den <= 0:
            return None
        v = 100.0 * float(num) / float(den)
        return round(v, 4) if math.isfinite(v) else None

    def per_it(val):
        if val is None:
            return None
        v = float(val) / float(n_it)
        return round(v, 2) if math.isfinite(v) else None

    ipc = None
    if cyc is not None and ins is not None and cyc > 0:
        v = float(ins) / float(cyc)
        if math.isfinite(v):
            ipc = round(v, 4)

    return {
        "ipc": ipc,
        "l1_dcache_miss_pct": ratio_pct(l1_m, l1_l),
        "llc_miss_pct": ratio_pct(llc_m, llc_l),
        "branch_miss_pct": ratio_pct(br_m, br_i),
        "cycles_per_iter": per_it(cyc),
        "instructions_per_iter": per_it(ins),
        "l1_misses_per_iter": per_it(l1_m),
        "llc_loads_per_iter": per_it(llc_l),
        "llc_misses_per_iter": per_it(llc_m),
        "branch_misses_per_iter": per_it(br_m),
    }


def wrap_pin_prefix(cores: str, use_numactl: bool) -> list[str]:
    prefix = []
    if use_numactl and shutil.which("numactl"):
        if cores:
            prefix.extend(["numactl", "--membind=0"])
        else:
            prefix.extend(["numactl", "--cpunodebind=0", "--membind=0"])
    if cores and shutil.which("taskset"):
        prefix.extend(["taskset", "-c", cores])
    return prefix


def choose_iters(addon_bin: str, eng: str, threads: int, gpath: str,
                 params: tuple[int, float, float, float], pin_prefix: list[str],
                 target_ms: float, max_timeout_sec: float) -> tuple[int, float]:
    probe_cmd = pin_prefix + [
        addon_bin, "perf_target", eng, str(threads), "1", str(min(2.5, max_timeout_sec)),
        str(params[0]), str(params[1]), str(params[2]), str(params[3]), gpath,
    ]
    proc = subprocess.run(probe_cmd, capture_output=True, text=True, check=False, timeout=60)
    if proc.returncode != 0 or not proc.stdout.strip():
        fail(f"Probe failed for {eng} on {gpath}: {proc.stderr.strip()}")
    info = json.loads(proc.stdout.strip().splitlines()[-1])
    if info.get("timed_out"):
        return 1, min(3.5, max_timeout_sec)
    one_ms = float(info.get("wall_ms_per_iter", 10.0))
    if one_ms >= 800.0:
        return 1, max_timeout_sec
    iters = max(2, min(80, int(round(target_ms / max(one_ms, 2.0)))))
    return iters, max_timeout_sec


def probe_supported_events(perf_bin: str, pin_prefix: list[str], candidate_events: str) -> str:
    """Keep only hardware/software events accepted by perf stat syntax on this host."""
    evts = [e.strip() for e in candidate_events.split(",") if e.strip()]
    # First fast check if full event list succeeds
    full_cmd = pin_prefix + [perf_bin, "stat", "-x,", "-e", ",".join(evts), "--", "true"]
    p_full = subprocess.run(full_cmd, capture_output=True, text=True, check=False, timeout=20)
    if p_full.returncode == 0:
        return ",".join(evts)
    kept = []
    for e in evts:
        cmd = pin_prefix + [perf_bin, "stat", "-x,", "-e", e, "--", "true"]
        p = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=10)
        if p.returncode == 0:
            kept.append(e)
    if not kept:
        fail(f"No supported perf stat events on host from: {candidate_events}")
    return ",".join(kept)


def run_single_perf(perf_bin: str, pin_prefix: list[str], addon_bin: str,
                    eng: str, threads: int, iters: int, timeout_sec: float,
                    params: tuple[int, float, float, float], gpath: str,
                    events_str: str = PERF_EVENTS) -> dict:
    cmd = pin_prefix + [
        perf_bin, "stat", "-x,", "-e", events_str,
        addon_bin, "perf_target", eng, str(threads), str(iters), str(timeout_sec),
        str(params[0]), str(params[1]), str(params[2]), str(params[3]), gpath,
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=180)
    if proc.returncode != 0 or not proc.stdout.strip():
        fail(f"perf stat run failed for {eng}/{threads}T on {gpath} (rc={proc.returncode}): {proc.stderr.strip()}")
    run_info = json.loads(proc.stdout.strip().splitlines()[-1])
    parsed = parse_perf_csv(proc.stderr)
    derived = compute_derived(parsed["counters"], run_info.get("actual_iters", iters))
    return {
        "workload": run_info["workload"],
        "engine": eng,
        "threads": threads,
        "total_rows": run_info["total_rows"],
        "actual_iters": run_info["actual_iters"],
        "timed_out": run_info["timed_out"],
        "edge_cap_abort": bool(run_info.get("edge_cap_abort", False)),
        "wall_ms_per_iter": run_info["wall_ms_per_iter"],
        "peak_aux_mb": run_info["peak_aux_mb"],
        "process_max_rss_mb": run_info.get("process_max_rss_mb"),
        "total_c4": run_info.get("total_c4"),
        "global_trop": run_info.get("global_trop"),
        "trop_ok": run_info.get("trop_ok"),
        "c4_hash": run_info.get("c4_hash"),
        "trop_hash": run_info.get("trop_hash"),
        "counters_total": parsed["counters"],
        "derived_per_iter": derived,
    }


def run_dry_selftest() -> None:
    sample_csv = "\n".join([
        "123456789,,cycles:u,1000000,100.00,,",
        "234567890,,instructions:u,1000000,100.00,1.90,insn per cycle",
        "45000000,,L1-dcache-loads:u,1000000,100.00,,",
        "900000,,L1-dcache-load-misses:u,1000000,100.00,2.00,of all L1-dcache accesses",
        "500000,,LLC-loads:u,1000000,100.00,,",
        "50000,,LLC-load-misses:u,1000000,100.00,10.00,of all LL-cache accesses",
        "20000000,,branch-instructions:u,1000000,100.00,,",
        "100000,,branch-misses:u,1000000,100.00,0.50,of all branches",
        "<not supported>,,fake-evt,0,100.00,,",
    ])
    parsed = parse_perf_csv(sample_csv)
    c = parsed["counters"]
    if c.get("cycles") != 123456789 or c.get("instructions") != 234567890:
        fail(f"Dry-run parser failed on cycles/instructions: {c}")
    if c.get("fake-evt") is not None:
        fail("Dry-run parser did not map <not supported> to None")
    d = compute_derived(c, 10)
    if d["ipc"] is None or abs(d["ipc"] - 1.9) > 1e-3:
        fail(f"Dry-run derived IPC mismatch: {d}")
    if d["llc_miss_pct"] is None or abs(d["llc_miss_pct"] - 10.0) > 1e-3:
        fail(f"Dry-run derived LLC miss pct mismatch: {d}")
    print("[E-ADD1 DRY-RUN] perf stat CSV parser & derived metrics verified OK.")


def _sample_proc_stat_idle(cores: list[int]) -> dict[int, float]:
    """Fallback per-core %idle sampling on Linux via /proc/stat when mpstat is absent."""
    if not os.path.isfile("/proc/stat"):
        return {}

    def _read() -> dict[int, tuple[int, int]]:
        res: dict[int, tuple[int, int]] = {}
        with open("/proc/stat", encoding="utf-8") as f:
            for ln in f:
                if ln.startswith("cpu") and len(ln) > 3 and ln[3].isdigit():
                    parts = ln.split()
                    cid = int(parts[0][3:])
                    vals = [int(x) for x in parts[1:]]
                    idle = vals[3] + (vals[4] if len(vals) > 4 else 0)
                    res[cid] = (idle, sum(vals))
        return res

    s1 = _read()
    time.sleep(0.5)
    s2 = _read()
    out: dict[int, float] = {}
    for c in cores:
        if c in s1 and c in s2:
            i1, t1 = s1[c]
            i2, t2 = s2[c]
            dt = max(1, t2 - t1)
            out[c] = round(100.0 * (i2 - i1) / dt, 2)
    return out


def sample_cpu_hygiene_no_host(cores_str: str) -> Optional[dict]:
    """Sample per-core %idle via mpstat (or /proc/stat fallback) on Linux without recording any hostnames."""
    if not cores_str:
        return None
    cores = []
    for tok in cores_str.split(","):
        tok = tok.strip()
        if "-" in tok:
            a, b = tok.split("-", 1)
            if a.isdigit() and b.isdigit():
                cores.extend(range(int(a), int(b) + 1))
        elif tok.isdigit():
            cores.append(int(tok))
    if not cores:
        return None
    idle_map: dict[int, float] = {}
    if shutil.which("mpstat"):
        p = subprocess.run(["mpstat", "-P", "ALL", "1", "1"], capture_output=True, text=True, check=False, timeout=10)
        if p.returncode == 0:
            for ln in p.stdout.splitlines():
                if "Average:" not in ln:
                    continue
                parts = ln.split()
                if len(parts) >= 4 and parts[1].isdigit():
                    try:
                        idle_map[int(parts[1])] = round(float(parts[-1]), 2)
                    except ValueError:
                        pass
    if not idle_map:
        idle_map = _sample_proc_stat_idle(cores)
    if not idle_map:
        return None
    core_map = {str(c): idle_map[c] for c in cores if c in idle_map}
    vals = [idle_map.get(c, 0.0) for c in cores]
    min_idle = round(min(vals), 2) if vals else 0.0
    all_ge_95 = bool(core_map) and len(core_map) == len(cores) and all(v >= 95.0 for v in vals)
    return {
        "selected_cores": cores,
        "core_idle_pct": core_map,
        "min_selected_idle_pct": min_idle,
        "all_selected_ge_95_idle": all_ge_95,
        "clean_for_timed_benchmarks": all_ge_95,
        "ts_epoch_s": time.time(),
    }


def capture_clean_hygiene(cores_str: str, phase: str) -> Optional[dict]:
    """Capture CPU hygiene and fail-fast if pinned cores stay below 95.0% idle."""
    if not cores_str:
        return None
    hyg = None
    for attempt in range(4):
        hyg = sample_cpu_hygiene_no_host(cores_str)
        if isinstance(hyg, dict) and hyg.get("clean_for_timed_benchmarks") is True and float(hyg.get("min_selected_idle_pct", 0.0)) >= 95.0:
            return hyg
        if attempt < 3:
            time.sleep(2.0)
    if not isinstance(hyg, dict):
        fail(f"{phase} CPU hygiene sampling unavailable (mpstat and /proc/stat failed) for cores={cores_str}")
    fail(f"{phase} CPU hygiene failed (<95.0% idle) on cores={cores_str}: {hyg}")
    return hyg


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--addon-bin", default=os.path.join(ADDON_ROOT, "bin", "addon_bench"))
    ap.add_argument("--data-dir", default=os.path.join(V3_ROOT, "data_frozen"))
    ap.add_argument("--out-json", default=os.path.join(ADDON_ROOT, "results", "e_add1_perf_stat.json"))
    ap.add_argument("--cores", default="")
    ap.add_argument("--no-numactl", action="store_true")
    ap.add_argument("--n-min", type=int, default=256)
    ap.add_argument("--c-wedge", type=float, default=1.0)
    ap.add_argument("--c-opp", type=float, default=0.15)
    ap.add_argument("--c-pure", type=float, default=1.6)
    ap.add_argument("--target-ms", type=float, default=1000.0)
    ap.add_argument("--timeout", type=float, default=4.0)
    ap.add_argument("--hardware-platform", default="")
    ap.add_argument("--allow-no-perf", action="store_true")
    ap.add_argument("--fallback-run-targets", action="store_true")
    ap.add_argument("--skip-mt", action="store_true")
    ap.add_argument("--engines", default="")
    ap.add_argument("--dry-run-local", action="store_true")
    args = ap.parse_args()

    if args.dry_run_local:
        run_dry_selftest()
        return

    hw_plat = args.hardware_platform or f"{platform.system()} {platform.machine()}"
    paranoid_val = None
    paranoid_path = "/proc/sys/kernel/perf_event_paranoid"
    if os.path.isfile(paranoid_path):
        try:
            paranoid_val = int(open(paranoid_path, encoding="utf-8").read().strip())
        except Exception:
            paranoid_val = None

    perf_bin = shutil.which("perf") or "/usr/bin/perf"
    pin_prefix = wrap_pin_prefix(args.cores, not args.no_numactl)
    params = (args.n_min, args.c_wedge, args.c_opp, args.c_pure)
    if not os.path.isfile(args.addon_bin):
        fail(f"addon_bench binary not found: {args.addon_bin}")

    if not os.path.isfile(perf_bin):
        if args.allow_no_perf and not args.fallback_run_targets:
            payload = {
                "hardware_platform": hw_plat,
                "system": platform.system(),
                "machine": platform.machine(),
                **src_source_shas(),
                "perf_supported": False,
                "perf_event_paranoid": paranoid_val,
                "reason": f"perf binary not found at {perf_bin}",
                "events": [],
                "engine_comparison_1t": [],
                "mt_llc_contention_study": [],
            }
            os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
            with open(args.out_json, "w", encoding="utf-8") as f:
                json.dump(payload, f, indent=2, allow_nan=False)
            print(f"[E-ADD1 WARN] perf missing; wrote fallback JSON to {args.out_json}")
            return
        if not (args.allow_no_perf and args.fallback_run_targets):
            fail(f"perf binary not found at {perf_bin} (run on Linux/yao or use --dry-run-local)")
        hw_ok = False
        hw_probe_stderr = f"perf binary not found at {perf_bin}"
    else:
        # Check if hardware PMU cycles are accessible
        hw_probe = subprocess.run(
            pin_prefix + [perf_bin, "stat", "-x,", "-e", "cycles", "--", "true"],
            capture_output=True, text=True, check=False, timeout=15,
        )
        hw_ok = (hw_probe.returncode == 0 and "<not supported>" not in hw_probe.stderr and "<not counted>" not in hw_probe.stderr)
        hw_probe_stderr = hw_probe.stderr.strip()[:300]
    sched_aff = sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None
    hyg_cores = args.cores.strip()
    if not hyg_cores and sched_aff and len(sched_aff) <= 32:
        hyg_cores = ",".join(str(c) for c in sched_aff)

    if not hw_ok and args.allow_no_perf:
        sel_engines = DEFAULT_ENGINES
        if args.engines:
            wanted = [x.strip() for x in args.engines.split(",") if x.strip()]
            sel_engines = [(e, 1) for e in wanted]
        engine_rows = []
        pre_hyg = capture_clean_hygiene(hyg_cores, "Pre-run") if (args.fallback_run_targets and hyg_cores) else None
        pre_ts = pre_hyg["ts_epoch_s"] if pre_hyg else time.time()
        run_start_ts = time.time()
        if args.fallback_run_targets:
            for wid in DEFAULT_WORKLOADS:
                gpath = os.path.join(args.data_dir, f"{wid}.gbin")
                if not os.path.isfile(gpath):
                    fail(f"Missing gbin: {gpath}")
                for eng, th in sel_engines:
                    iters, tout = choose_iters(args.addon_bin, eng, th, gpath, params, pin_prefix, args.target_ms, args.timeout)
                    cmd = pin_prefix + [
                        args.addon_bin, "perf_target", eng, str(th), str(iters), str(tout),
                        str(params[0]), str(params[1]), str(params[2]), str(params[3]), gpath,
                    ]
                    proc = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=180)
                    if proc.returncode != 0 or not proc.stdout.strip():
                        fail(f"Fallback perf_target failed for {eng}/{th}T on {gpath}: {proc.stderr.strip()}")
                    run_info = json.loads(proc.stdout.strip().splitlines()[-1])
                    engine_rows.append({
                        "workload": run_info["workload"],
                        "engine": eng,
                        "threads": th,
                        "total_rows": run_info["total_rows"],
                        "actual_iters": run_info["actual_iters"],
                        "timed_out": run_info["timed_out"],
                        "edge_cap_abort": bool(run_info.get("edge_cap_abort", False)),
                        "wall_ms_per_iter": run_info["wall_ms_per_iter"],
                        "peak_aux_mb": run_info["peak_aux_mb"],
                        "process_max_rss_mb": run_info.get("process_max_rss_mb"),
                        "total_c4": run_info.get("total_c4"),
                        "global_trop": run_info.get("global_trop"),
                        "trop_ok": run_info.get("trop_ok"),
                        "c4_hash": run_info.get("c4_hash"),
                        "trop_hash": run_info.get("trop_hash"),
                        "counters_total": {},
                        "derived_per_iter": {},
                    })
                    print(
                        f"[PERF-FALLBACK 1T] {wid:30s} {eng:12s} iters={iters:2d} "
                        f"to={run_info['timed_out']} cap={run_info.get('edge_cap_abort', False)} "
                        f"ms={run_info['wall_ms_per_iter']:8.2f} aux={run_info['peak_aux_mb']}MB "
                        f"rss={run_info.get('process_max_rss_mb')}MB",
                        flush=True,
                    )
        run_end_ts = time.time()
        post_hyg = capture_clean_hygiene(hyg_cores, "Post-run") if (args.fallback_run_targets and hyg_cores) else None
        post_ts = post_hyg["ts_epoch_s"] if post_hyg else time.time()
        if not (pre_ts <= run_start_ts <= run_end_ts <= post_ts):
            fail(f"Non-monotonic timestamps: pre={pre_ts}, start={run_start_ts}, end={run_end_ts}, post={post_ts}")
        payload = {
            "hardware_platform": hw_plat,
            "system": platform.system(),
            "machine": platform.machine(),
            **src_source_shas(),
            "perf_bin": perf_bin,
            "perf_supported": False,
            "perf_event_paranoid": paranoid_val,
            "pinned_cores": args.cores or "unpinned",
            "sched_affinity": sched_aff,
            "cpu_hygiene_snapshot": pre_hyg,
            "cpu_hygiene_pre": pre_hyg,
            "cpu_hygiene_post": post_hyg,
            "timestamps": {
                "pre_ts": pre_ts,
                "run_start_ts": run_start_ts,
                "run_end_ts": run_end_ts,
                "post_ts": post_ts,
            },
            "reason": f"perf_event_paranoid={paranoid_val} blocks PMU/SW counters for unprivileged users" if paranoid_val is not None else "perf_event_paranoid_or_unsupported_hw_pmu",
            "probe_stderr": hw_probe_stderr,
            "params": {"n_min": args.n_min, "c_wedge": args.c_wedge, "c_opp": args.c_opp, "c_pure": args.c_pure},
            "events": [],
            "engine_comparison_1t": engine_rows,
            "mt_llc_contention_study": [],
        }
        os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
        with open(args.out_json, "w", encoding="utf-8") as f:
            json.dump(payload, f, indent=2, allow_nan=False)
        print(f"[E-ADD1 WARN] hardware perf events inaccessible (paranoid={paranoid_val}); wrote fallback JSON to {args.out_json}")
        return

    active_events = probe_supported_events(perf_bin, pin_prefix, PERF_EVENTS)
    print(f"[E-ADD1 EVENTS] Active perf events: {active_events}", flush=True)

    sel_engines = DEFAULT_ENGINES
    if args.engines:
        wanted = [x.strip() for x in args.engines.split(",") if x.strip()]
        sel_engines = [(e, 1) for e in wanted]

    pre_hyg = capture_clean_hygiene(hyg_cores, "Pre-run") if hyg_cores else None
    pre_ts = pre_hyg["ts_epoch_s"] if pre_hyg else time.time()
    run_start_ts = time.time()
    engine_rows = []
    for wid in DEFAULT_WORKLOADS:
        gpath = os.path.join(args.data_dir, f"{wid}.gbin")
        if not os.path.isfile(gpath):
            fail(f"Missing gbin: {gpath}")
        for eng, th in sel_engines:
            iters, tout = choose_iters(args.addon_bin, eng, th, gpath, params, pin_prefix, args.target_ms, args.timeout)
            row = run_single_perf(perf_bin, pin_prefix, args.addon_bin, eng, th, iters, tout, params, gpath, active_events)
            engine_rows.append(row)
            d = row["derived_per_iter"]
            print(
                f"[PERF 1T] {wid:30s} {eng:12s} iters={iters:2d} "
                f"ms={row['wall_ms_per_iter']:8.2f} IPC={d['ipc']} "
                f"L1m={d['l1_dcache_miss_pct']}% LLCm={d['llc_miss_pct']}% Brm={d['branch_miss_pct']}%",
                flush=True,
            )

    mt_llc_rows = []
    if not args.skip_mt:
        for wid in ("TLC-W7_1d_citywide", "BTS-W6_1mo_delayed15_citywide", "TLC-W8_3wk_by_PU", "BORG-W4_all_by_machine"):
            gpath = os.path.join(args.data_dir, f"{wid}.gbin")
            if not os.path.isfile(gpath):
                continue
            for eng in ("v3_pure", "v3_hybrid"):
                for th in (1, 2, 4, 8, 16):
                    iters, tout = choose_iters(args.addon_bin, eng, th, gpath, params, pin_prefix, 1200.0, 10.0)
                    row = run_single_perf(perf_bin, pin_prefix, args.addon_bin, eng, th, iters, tout, params, gpath, active_events)
                    mt_llc_rows.append(row)
                    d = row["derived_per_iter"]
                    print(
                        f"[PERF MT] {wid:30s} {eng:10s} {th:2d}T iters={iters:2d} "
                        f"ms={row['wall_ms_per_iter']:8.2f} rss={row.get('process_max_rss_mb')}MB IPC={d['ipc']} "
                        f"LLCmiss/it={d['llc_misses_per_iter']} LLCm={d['llc_miss_pct']}% pf={row['counters_total'].get('page-faults')}",
                        flush=True,
                    )

    run_end_ts = time.time()
    post_hyg = capture_clean_hygiene(hyg_cores, "Post-run") if hyg_cores else None
    post_ts = post_hyg["ts_epoch_s"] if post_hyg else time.time()
    if not (pre_ts <= run_start_ts <= run_end_ts <= post_ts):
        fail(f"Non-monotonic timestamps: pre={pre_ts}, start={run_start_ts}, end={run_end_ts}, post={post_ts}")
    payload = {
        "hardware_platform": hw_plat,
        "system": platform.system(),
        "machine": platform.machine(),
        **src_source_shas(),
        "perf_bin": perf_bin,
        "perf_supported": True,
        "pinned_cores": args.cores or "unpinned",
        "sched_affinity": sched_aff,
        "cpu_hygiene_snapshot": pre_hyg,
        "cpu_hygiene_pre": pre_hyg,
        "cpu_hygiene_post": post_hyg,
        "timestamps": {
            "pre_ts": pre_ts,
            "run_start_ts": run_start_ts,
            "run_end_ts": run_end_ts,
            "post_ts": post_ts,
        },
        "events": active_events.split(","),
        "params": {"n_min": args.n_min, "c_wedge": args.c_wedge, "c_opp": args.c_opp, "c_pure": args.c_pure},
        "engine_comparison_1t": engine_rows,
        "mt_llc_contention_study": mt_llc_rows,
    }
    os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
    tmp_out = args.out_json + ".tmp"
    with open(tmp_out, "w", encoding="utf-8") as f:
        json.dump(payload, f, indent=2, allow_nan=False)
        f.write("\n")
    os.replace(tmp_out, args.out_json)
    print(f"Wrote E-Add1 perf stat JSON to {args.out_json}")


if __name__ == "__main__":
    main()
