#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Local CPU & System Load Hygiene Auditor for CyclicFAQ-v3 Benchmarks.

Checks load averages, core count, and active CPU-heavy processes before timed
C++ / DuckDB benchmarking to prevent concurrent-process timing distortion.
Zero bare `assert`, zero hardcoded user-home paths.
"""
import argparse
import datetime as dt
import json
import os
import subprocess
import sys
from typing import Any, Dict, List


def fail(msg: str) -> None:
    sys.stderr.write(f"[CPU_HYGIENE FAIL] {msg}\n")
    sys.exit(1)


def get_sysctl_str(key: str) -> str:
    proc = subprocess.run(["sysctl", "-n", key], capture_output=True, text=True, check=False)
    return proc.stdout.strip() if proc.returncode == 0 else "unknown"


def sample_processes(cpu_thresh: float) -> List[Dict[str, Any]]:
    proc = subprocess.run(
        ["ps", "-axo", "pid=,pcpu=,pmem=,stat=,comm=,args="],
        capture_output=True, text=True, check=False,
    )
    if proc.returncode != 0:
        fail(f"ps command failed with rc={proc.returncode}: {proc.stderr}")
    heavy: List[Dict[str, Any]] = []
    for line in proc.stdout.splitlines():
        parts = line.strip().split(None, 5)
        if len(parts) < 5:
            continue
        try:
            pid = int(parts[0])
            pcpu = float(parts[1])
            pmem = float(parts[2])
        except ValueError:
            continue
        stat = parts[3]
        comm = parts[4]
        args = parts[5] if len(parts) > 5 else comm
        home_dir = os.path.expanduser("~")
        if home_dir and home_dir in args:
            args = args.replace(home_dir, "~")
        if home_dir and home_dir in comm:
            comm = comm.replace(home_dir, "~")
        if pid == os.getpid():
            continue
        if pcpu >= cpu_thresh:
            heavy.append({
                "pid": pid,
                "pcpu": pcpu,
                "pmem": pmem,
                "stat": stat,
                "comm": comm,
                "args_preview": args[:220],
            })
    heavy.sort(key=lambda r: r["pcpu"], reverse=True)
    return heavy


def is_research_competitor(proc_info: Dict[str, Any]) -> bool:
    txt = (proc_info["comm"] + " " + proc_info["args_preview"]).lower()
    keywords = (
        "python", "clang", "gcc", "g++", "duckdb", "postgres", "bench_", "verify_",
    )
    return any(kw in txt for kw in keywords)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--cpu-thresh", type=float, default=15.0)
    ap.add_argument("--max-load1", type=float, default=4.0)
    ap.add_argument("--out-json", default="")
    ap.add_argument("--strict", action="store_true")
    args = ap.parse_args()

    load1, load5, load15 = os.getloadavg()
    ncpu_str = get_sysctl_str("hw.ncpu")
    cpu_brand = get_sysctl_str("machdep.cpu.brand_string")
    heavy = sample_processes(args.cpu_thresh)
    competitors = [p for p in heavy if is_research_competitor(p)]

    clean = (load1 <= args.max_load1) and (len(competitors) == 0)
    report = {
        "timestamp_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "cpu_brand": cpu_brand,
        "hw_ncpu": int(ncpu_str) if ncpu_str.isdigit() else None,
        "loadavg": {"1m": round(load1, 2), "5m": round(load5, 2), "15m": round(load15, 2)},
        "max_load1_gate": args.max_load1,
        "cpu_thresh_pct": args.cpu_thresh,
        "heavy_processes": heavy,
        "competing_research_processes": competitors,
        "clean_for_timed_benchmarks": clean,
    }

    payload = json.dumps(report, indent=2, ensure_ascii=False) + "\n"
    if args.out_json:
        os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
        with open(args.out_json, "w", encoding="utf-8") as f:
            f.write(payload)
    print(payload, end="")

    if args.strict and not clean:
        sys.stderr.write(
            f"[CPU_HYGIENE WARN/FAIL] Local CPU NOT clean for final timed benchmarks: "
            f"load1={load1:.2f} (gate {args.max_load1}), competing={len(competitors)}\n"
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
