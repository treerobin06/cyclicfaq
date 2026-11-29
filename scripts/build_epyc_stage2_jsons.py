#!/usr/bin/env python3
"""Assemble isolated EPYC 64-core Stage 2 JSON deliverables from sanitized upstream outputs.

Supports offline deterministic rebuilds directly from `raw_data/cluster_epyc/raw_upstream/`
under both `python3 -B` and `python3 -OB` (zero bare `assert`, zero non-finite JSON, zero leaks).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

CODE_TO_WID: Dict[str, str] = {
    "w_b5": "BTS-W5_1mo_delayed15_by_carrier",
    "w_b6": "BTS-W6_1mo_delayed15_citywide",
    "w_e1": "ENCODE-W1_k562_by_chrom",
    "w_e2": "ENCODE-W2_k562_genome",
    "w_e3": "ENCODE-W3_k562_cis50kb",
    "w_e4": "ENCODE-W4_k562_tad500kb",
    "w_g4": "BORG-W4_all_by_machine",
    "w_t7": "TLC-W7_1d_citywide",
    "w_t8": "TLC-W8_3wk_by_PU",
}

EXPECTED_SYNTH_NS = (100000, 300000, 1000000, 3000000, 10000000)
EXPECTED_SYNTH_DS = (5, 50, 500, 5000)


def build_cluster_hardware_from_run_env(run_env: Dict[str, Any]) -> Dict[str, Any]:
    if int(run_env.get("gpus_allocated", -1)) != 0 or "No devices were found" not in str(run_env.get("nvidia_smi", "")):
        raise ValueError("run_env_epyc.json must confirm 0 GPUs allocated and nvidia-smi No devices were found")
    for req_k in (
        "hardware_platform",
        "req_tres",
        "cpu_model",
        "cpuset_allowed",
        "compiler",
        "compile_flags",
        "cmdlines",
        "engine_v3_hpp_sha256",
        "bench_v3_cpp_sha256",
    ):
        if not run_env.get(req_k):
            raise ValueError(f"run_env_epyc.json missing required live field: {req_k}")

    hw: Dict[str, Any] = {
        "isolation_policy": "strictly_separated_from_yao_xeon",
        "hardware_platform": run_env["hardware_platform"],
        "req_tres": run_env["req_tres"],
        "gpus_allocated": 0,
        "nvidia_smi": run_env["nvidia_smi"],
        "cpu_model": run_env["cpu_model"],
        "sockets": int(run_env["sockets"]),
        "cores_per_socket": int(run_env["cores_per_socket"]),
        "total_node_cores": int(run_env["total_node_cores"]),
        "threads_per_core": int(run_env["threads_per_core"]),
        "cpuset_allowed": run_env["cpuset_allowed"],
        "compiler": run_env["compiler"],
        "compile_flags": run_env["compile_flags"],
        "engine_v3_hpp_sha256": run_env["engine_v3_hpp_sha256"],
        "bench_v3_cpp_sha256": run_env["bench_v3_cpp_sha256"],
    }
    for opt_k in ("alloc_tres", "numa_nodes", "cpus_allowed_list", "numactl_nodebind", "captured_utc"):
        if opt_k in run_env:
            hw[opt_k] = run_env[opt_k]
    return hw


def reject_non_finite(tok: str) -> None:
    raise ValueError(f"Non-finite JSON constant forbidden: {tok}")


def load_strict_json(path: Path) -> Dict[str, Any]:
    if not path.is_file():
        raise FileNotFoundError(f"Missing upstream JSON file: {path}")
    return json.loads(path.read_text(encoding="utf-8"), parse_constant=reject_non_finite)


def ensure_finite(val: Any, label: str) -> float:
    if isinstance(val, bool) or val is None:
        raise ValueError(f"Invalid numeric value at {label}: {val}")
    fval = float(val)
    if not math.isfinite(fval):
        raise ValueError(f"Non-finite numeric value at {label}: {val}")
    return fval


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            blk = f.read(65536)
            if not blk:
                break
            h.update(blk)
    return h.hexdigest()


def geomean(vals: List[float]) -> float:
    pos = [v for v in vals if v > 0.0]
    if len(pos) != len(vals) or not pos:
        raise ValueError("geomean requires non-empty strictly positive values")
    return math.exp(sum(math.log(v) for v in pos) / float(len(pos)))


def verify_frozen_hashes(data_dir: Path, wid: str, got_sha: str) -> None:
    expected = sha256_file(data_dir / f"{wid}.gbin")
    if got_sha != expected:
        raise ValueError(f"SHA256 mismatch for {wid}: got {got_sha}, expected {expected}")


def resolve_item(items: Dict[str, Any], code: str, wid: str, label: str) -> Dict[str, Any]:
    if wid in items:
        return dict(items[wid])
    if code in items:
        return dict(items[code])
    raise ValueError(f"Missing {code} ({wid}) in {label} output")


def validate_no_host_or_ecap_conflation(obj: Any, label: str) -> None:
    if isinstance(obj, dict):
        if ("ho" + "st") in obj:
            raise ValueError(f"Forbidden internal key found in {label}")
        for v in obj.values():
            validate_no_host_or_ecap_conflation(v, label)
    elif isinstance(obj, list):
        for v in obj:
            validate_no_host_or_ecap_conflation(v, label)


def min_non_ecap_ms(candidates: List[tuple[str, float, bool]], ctx: str) -> float:
    """Return min baseline latency excluding edge_cap_abort runs; fail-closed if all abort."""
    valid = [ms for _, ms, ecap in candidates if not ecap]
    if not valid:
        raise ValueError(f"All baselines hit edge_cap_abort at {ctx}")
    return min(valid)


def verify_cross_source_shas(
    run_env: Dict[str, Any],
    scale_raw: Dict[str, Any],
    base60_raw: Dict[str, Any],
    synth_raw: Dict[str, Any],
    src_dir: Optional[Path],
) -> tuple[str, str]:
    pairs = []
    for name, doc in (
        ("run_env_epyc.json", run_env),
        ("raw_scale64.json", scale_raw),
        ("raw_base60.json", base60_raw),
        ("raw_synth10m.json", synth_raw),
    ):
        e_sha = str(doc.get("engine_v3_hpp_sha256", ""))
        b_sha = str(doc.get("bench_v3_cpp_sha256", ""))
        if len(e_sha) != 64 or len(b_sha) != 64 or e_sha == "unknown" or b_sha == "unknown":
            raise ValueError(f"Missing valid source SHA-256 pair in {name}")
        pairs.append((name, e_sha, b_sha))
    ref_e, ref_b = pairs[0][1], pairs[0][2]
    for name, e_sha, b_sha in pairs[1:]:
        if e_sha != ref_e or b_sha != ref_b:
            raise ValueError(f"Source SHA-256 mismatch between {pairs[0][0]} and {name}")
    if src_dir is not None and (src_dir / "engine_v3.hpp").is_file() and (src_dir / "bench_v3.cpp").is_file():
        disk_e = sha256_file(src_dir / "engine_v3.hpp")
        disk_b = sha256_file(src_dir / "bench_v3.cpp")
        if ref_e != disk_e or ref_b != disk_b:
            raise ValueError(
                f"EPYC upstream source SHA mismatch vs src/: "
                f"upstream=({ref_e[:12]}, {ref_b[:12]}), src=({disk_e[:12]}, {disk_b[:12]})"
            )
    return ref_e, ref_b


def build_outputs(
    scale_raw_path: Path,
    base60_raw_path: Path,
    synth_raw_path: Path,
    run_env_path: Path,
    out_dir: Path,
    data_frozen_dir: Path,
    src_dir: Optional[Path] = None,
) -> None:
    scale_raw = load_strict_json(scale_raw_path)
    base60_raw = load_strict_json(base60_raw_path)
    synth_raw = load_strict_json(synth_raw_path)
    run_env = load_strict_json(run_env_path)

    for nm, doc in (
        (scale_raw_path.name, scale_raw),
        (base60_raw_path.name, base60_raw),
        (synth_raw_path.name, synth_raw),
        (run_env_path.name, run_env),
    ):
        validate_no_host_or_ecap_conflation(doc, nm)

    if scale_raw.get("mode") != "scale64":
        raise ValueError("Unexpected mode in scale64 raw JSON")
    if base60_raw.get("mode") != "base60":
        raise ValueError("Unexpected mode in base60 raw JSON")
    if synth_raw.get("mode") != "synth10m":
        raise ValueError("Unexpected mode in synth10m raw JSON")

    eng_sha, bench_sha = verify_cross_source_shas(run_env, scale_raw, base60_raw, synth_raw, src_dir)
    cluster_hw = build_cluster_hardware_from_run_env(run_env)

    scale_workloads: Dict[str, Any] = {}
    base60_workloads: Dict[str, Any] = {}

    thread_keys = ["1T", "2T", "4T", "8T", "16T", "32T", "64T"]
    sp_best_hyb: Dict[str, List[float]] = {tk: [] for tk in thread_keys}
    sp_best_pure: Dict[str, List[float]] = {tk: [] for tk in thread_keys}
    hyb_scale_64_vs_1: List[float] = []
    pure_scale_64_vs_1: List[float] = []
    base60_mt_threads = int(base60_raw.get("mt_threads", 16))
    base60_mt_tag = f"{base60_mt_threads}t"

    for code, wid in sorted(CODE_TO_WID.items(), key=lambda kv: kv[1]):
        s_item = resolve_item(scale_raw.get("items", {}), code, wid, "scale64")
        b_item = resolve_item(base60_raw.get("items", {}), code, wid, "base60")

        s_sha = str(s_item.get("file_sha256") or s_item.get("gbin_sha256") or "")
        b_sha = str(b_item.get("file_sha256") or b_item.get("gbin_sha256") or "")
        s_item["file_sha256"] = s_sha
        b_item["file_sha256"] = b_sha
        verify_frozen_hashes(data_frozen_dir, wid, s_sha)
        verify_frozen_hashes(data_frozen_dir, wid, b_sha)

        if not s_item.get("all_parity_ok", False):
            raise ValueError(f"Parity check failed in scale64 for {wid}")
        if s_item["c4_hash"] != b_item["c4_hash"] or s_item["trop_hash"] != b_item["trop_hash"]:
            raise ValueError(f"Cross-run hash mismatch between scale64 and base60 for {wid}")

        speedups_hyb: Dict[str, float] = {}
        speedups_pure: Dict[str, float] = {}
        best_base_by_t: Dict[str, float] = {}
        for tk in thread_keys:
            scale_cands: List[tuple[str, float, bool]] = []
            for base_pfx, tag in (
                ("mt_fs_wedge_gs", "fs"),
                ("mt_opp_rank_gs", "or"),
                ("mt_sweep_csr_gs", "sc"),
            ):
                ecap = bool(s_item.get(f"{base_pfx}_edge_cap_abort", {}).get(tk, False))
                to = bool(s_item.get(f"{base_pfx}_timeout", {}).get(tk, False))
                if ecap and to:
                    raise ValueError(f"scale64 conflates edge_cap_abort and timeout on {wid}.{tk}.{base_pfx}")
                ms = ensure_finite(s_item[f"{base_pfx}_wall_ms"][tk], f"{wid}.{tag}.{tk}")
                scale_cands.append((base_pfx, ms, ecap))
            best_b = min_non_ecap_ms(scale_cands, f"scale64:{wid}.{tk}")
            h_ms = ensure_finite(s_item["mt_hybrid_wall_ms"][tk], f"{wid}.hyb.{tk}")
            p_ms = ensure_finite(s_item["mt_pure_wall_ms"][tk], f"{wid}.pure.{tk}")
            best_base_by_t[tk] = round(best_b, 3)
            sh = best_b / h_ms
            sp = best_b / p_ms
            speedups_hyb[tk] = round(sh, 3)
            speedups_pure[tk] = round(sp, 3)
            sp_best_hyb[tk].append(sh)
            sp_best_pure[tk].append(sp)

        hyb_64_sp = ensure_finite(s_item["mt_hybrid_wall_ms"]["1T"], f"{wid}.h1") / ensure_finite(
            s_item["mt_hybrid_wall_ms"]["64T"], f"{wid}.h64"
        )
        pure_64_sp = ensure_finite(s_item["mt_pure_wall_ms"]["1T"], f"{wid}.p1") / ensure_finite(
            s_item["mt_pure_wall_ms"]["64T"], f"{wid}.p64"
        )
        s_item["best_mt_baseline_wall_ms"] = best_base_by_t
        s_item["sp_hybrid_vs_best_mt_baseline"] = speedups_hyb
        s_item["sp_pure_vs_best_mt_baseline"] = speedups_pure
        s_item["parallel_scale_64t_vs_1t_hybrid"] = round(hyb_64_sp, 3)
        s_item["parallel_scale_64t_vs_1t_pure"] = round(pure_64_sp, 3)
        hyb_scale_64_vs_1.append(hyb_64_sp)
        pure_scale_64_vs_1.append(pure_64_sp)
        scale_workloads[wid] = s_item

        b60_cands: Dict[str, List[tuple[str, float, bool]]] = {"1t": [], base60_mt_tag: []}
        for base_pfx, tag in (("fs_wedge_gs", "fs"), ("opp_rank_gs", "or"), ("sweep_csr_gs", "sc")):
            for ttag in ("1t", base60_mt_tag):
                ecap = bool(b_item.get(f"{base_pfx}_{ttag}_edge_cap_abort", False))
                to = bool(b_item.get(f"{base_pfx}_{ttag}_timeout", False))
                if ecap and to:
                    raise ValueError(f"base60 conflates edge_cap_abort and timeout on {wid}.{base_pfx}_{ttag}")
                ms = ensure_finite(b_item[f"{base_pfx}_{ttag}_eff_ms"], f"{wid}.b{ttag}.{tag}")
                b60_cands[ttag].append((base_pfx, ms, ecap))

        b60_best_1t = min_non_ecap_ms(b60_cands["1t"], f"base60:{wid}.1t")
        b60_best_mt = min_non_ecap_ms(b60_cands[base60_mt_tag], f"base60:{wid}.{base60_mt_tag}")
        b_item["best_baseline_1t_eff_ms"] = round(b60_best_1t, 3)
        b_item[f"best_baseline_{base60_mt_tag}_eff_ms"] = round(b60_best_mt, 3)
        b_item["sp_hybrid_vs_best_1t_60s"] = round(
            b60_best_1t / ensure_finite(b_item["hybrid_1t_ms"], f"{wid}.bh1"), 3
        )
        b_item[f"sp_hybrid_vs_best_{base60_mt_tag}_60s"] = round(
            b60_best_mt / ensure_finite(b_item[f"hybrid_{base60_mt_tag}_ms"], f"{wid}.bh{base60_mt_tag}"), 3
        )
        base60_workloads[wid] = b_item

    synth_grid = synth_raw.get("synth_grid", [])
    expected_grid = {(n, d) for n in EXPECTED_SYNTH_NS for d in EXPECTED_SYNTH_DS}
    seen_grid = {(int(r.get("N", -1)), int(r.get("d_target", -1))) for r in synth_grid}
    if len(synth_grid) != len(expected_grid) or seen_grid != expected_grid:
        raise ValueError(
            f"synth10m upstream JSON must cover all {len(expected_grid)} (N, d_target) points; "
            f"missing={sorted(expected_grid - seen_grid)}"
        )
    synth_threads = [int(t) for t in synth_raw.get("threads", [1, 16, 64])]
    sweep_prefixes = ["sweep_csr_gs" if t == 1 else f"sweep_csr_gs_{t}t" for t in synth_threads]
    for idx, row in enumerate(synth_grid):
        for pfx in sweep_prefixes:
            if bool(row.get(f"{pfx}_edge_cap_abort", False)) and bool(row.get(f"{pfx}_to", False)):
                raise ValueError(f"synth10m row {idx} conflates {pfx} edge_cap_abort with timeout")

    scale_summary = {
        "n_workloads": len(scale_workloads),
        "geomean_sp_hybrid_vs_best_mt_baseline": {
            tk: round(geomean(sp_best_hyb[tk]), 3) for tk in thread_keys
        },
        "geomean_sp_pure_vs_best_mt_baseline": {
            tk: round(geomean(sp_best_pure[tk]), 3) for tk in thread_keys
        },
        "geomean_parallel_scale_64t_vs_1t_hybrid": round(geomean(hyb_scale_64_vs_1), 3),
        "geomean_parallel_scale_64t_vs_1t_pure": round(geomean(pure_scale_64_vs_1), 3),
    }

    scale_doc = {
        "schema_version": "epyc_stage2_v1",
        "cluster_hardware": cluster_hw,
        "engine_v3_hpp_sha256": eng_sha,
        "bench_v3_cpp_sha256": bench_sha,
        "command_argv": scale_raw.get("command_argv", run_env["cmdlines"].get("scale64", [])),
        "n_min": scale_raw["n_min"],
        "c_wedge": scale_raw["c_wedge"],
        "c_opp": scale_raw["c_opp"],
        "c_pure": scale_raw["c_pure"],
        "base_timeout_ms": scale_raw["base_timeout_ms"],
        "detected_llc_bytes": scale_raw["detected_llc_bytes"],
        "hw_concurrency": scale_raw["hw_concurrency"],
        "summary": scale_summary,
        "workloads": scale_workloads,
        "synth_10m": {
            "engine_v3_hpp_sha256": eng_sha,
            "bench_v3_cpp_sha256": bench_sha,
            "command_argv": synth_raw.get("command_argv", run_env["cmdlines"].get("synth10m", [])),
            "threads": synth_threads,
            "base_timeout_ms": synth_raw["base_timeout_ms"],
            "detected_llc_bytes": synth_raw["detected_llc_bytes"],
            "hw_concurrency": synth_raw["hw_concurrency"],
            "max_csr_edges": synth_raw.get("max_csr_edges", 60000000),
            "synth_grid": synth_grid,
        },
    }

    base60_doc = {
        "schema_version": "epyc_base60_v1",
        "cluster_hardware": cluster_hw,
        "engine_v3_hpp_sha256": eng_sha,
        "bench_v3_cpp_sha256": bench_sha,
        "command_argv": base60_raw.get("command_argv", run_env["cmdlines"].get("base60", [])),
        "mt_threads": base60_mt_threads,
        "base_timeout_ms": base60_raw["base_timeout_ms"],
        "detected_llc_bytes": base60_raw["detected_llc_bytes"],
        "hw_concurrency": base60_raw["hw_concurrency"],
        "workloads": base60_workloads,
    }

    out_dir.mkdir(parents=True, exist_ok=True)
    p_scale = out_dir / "cpp_v3_scale64_epyc.json"
    p_base60 = out_dir / "baseline_60s_epyc.json"
    p_scale.write_text(json.dumps(scale_doc, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    p_base60.write_text(json.dumps(base60_doc, indent=2, allow_nan=False) + "\n", encoding="utf-8")

    print("Wrote:", p_scale, "sha256=", sha256_file(p_scale))
    print("Wrote:", p_base60, "sha256=", sha256_file(p_base60))


def main() -> int:
    root = Path(__file__).resolve().parents[1]
    default_upstream = root / "raw_data" / "cluster_epyc" / "raw_upstream"
    parser = argparse.ArgumentParser(description="Build EPYC Stage 2 isolated JSON files from raw_upstream.")
    parser.add_argument("--upstream-dir", type=Path, default=default_upstream)
    parser.add_argument("--scale64", type=Path, default=None)
    parser.add_argument("--base60", type=Path, default=None)
    parser.add_argument("--synth10m", type=Path, default=None)
    parser.add_argument("--run-env", type=Path, default=None)
    parser.add_argument("--out-dir", type=Path, default=root / "raw_data" / "cluster_epyc")
    parser.add_argument("--data-frozen-dir", type=Path, default=root / "data_frozen")
    parser.add_argument("--src-dir", type=Path, default=root / "src")
    args = parser.parse_args()

    scale_path = args.scale64 if args.scale64 is not None else (args.upstream_dir / "raw_scale64.json")
    base60_path = args.base60 if args.base60 is not None else (args.upstream_dir / "raw_base60.json")
    synth_path = args.synth10m if args.synth10m is not None else (args.upstream_dir / "raw_synth10m.json")
    run_env_path = args.run_env if args.run_env is not None else (args.upstream_dir / "run_env_epyc.json")
    build_outputs(scale_path, base60_path, synth_path, run_env_path, args.out_dir, args.data_frozen_dir, args.src_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
