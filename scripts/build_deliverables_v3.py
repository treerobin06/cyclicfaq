#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Deterministic Deliverables Builder for CyclicFAQ-v3.

100% programmatic generation of SUMMARY.json, results.tsv, and REPORT.md
(zero manual transcription, zero bare assert, zero hardcoded user-home paths,
zero mutable external L1/L2 dependencies). Fails closed on any missing or
non-finite input artifact.
"""
import argparse
import array
import csv
import hashlib
import json
import math
import os
import re
import struct
import sys
from pathlib import Path

V3_DEFAULT_ROOT = Path(__file__).resolve().parent.parent

REQUIRED_RAW_FILES = (
    "raw_data/dev_calibration.json",
    "raw_data/cpp_v3_dev.json",
    "raw_data/cpp_v3_frozen.json",
    "raw_data/cpp_v3_synth.json",
    "raw_data/duckdb_v3_dev.json",
    "raw_data/duckdb_v3_frozen.json",
    "raw_data/check_cpu_hygiene_yao.json",
    "raw_data/cpp_l2_on_yao_frozen.json",
    "raw_data/cluster_epyc/cpp_v3_scale64_epyc.json",
    "raw_data/cluster_epyc/baseline_60s_epyc.json",
    "raw_data/cluster_epyc/raw_upstream/run_env_epyc.json",
    "raw_data/cluster_epyc/raw_upstream/raw_scale64.json",
    "raw_data/cluster_epyc/raw_upstream/raw_base60.json",
    "raw_data/cluster_epyc/raw_upstream/raw_synth10m.json",
    "exp_addons/results/ADDONS_SUMMARY.json",
    "exp_addons/results/e_add1_perf_stat.json",
    "exp_addons/results/e_add1_perf_stat_xeon_1t.json",
    "exp_addons/results/e_add2_waterfall_frozen.json",
    "exp_addons/results/e_add3_semirings_frozen.json",
    "exp_addons/results/e_add3_patterns_frozen.json",
    "exp_addons/results/e_add4_duckdb_explain_and_sqlite.json",
    "exp_addons/results/e_add4_duckdb_explain_yao_1t.json",
    "exp_addons/results/e_add4_encode_bio_cases.json",
    "exp_addons/results/e_add4_quant_scan_frozen.json",
    "exp_addons/results/e_add4_stress_scan.json",
    "exp_addons/results/e_add4_zipf_scan.json",
    "exp_addons/results/e_add4_artifact_check_frozen.json",
    "exp_addons/results/e_add4_duckdb_2x2_threads.json",
    "exp_addons/results/e_add5_external_baselines_xeon.json",
)

REQUIRED_THEORY_FILES = (
    "theory/upper_bounds.md",
    "theory/lower_bounds.md",
)

REQUIRED_LOG_FILES = (
    "upper_verification.log",
    "lower_verification.log",
)

BASELINE_KEYS = (
    "lean_wedge_raw",
    "lean_wedge_gs",
    "fs_wedge_raw",
    "fs_wedge_gs",
    "opp_pair_raw",
    "opp_pair_gs",
    "opp_rank_raw",
    "opp_rank_gs",
    "sweep_csr_raw",
    "sweep_csr_gs",
)

SQL_VARIANTS = ("direct", "wedge", "wedge_opt", "consolidated", "timebin")

TAG_RE = re.compile(r"^\[([A-Za-z0-9_+.-]+)\]\s+(.+?):\s+fails=(\d+)/(\d+)\s*$")
SUMMARY_RE = re.compile(r"^\[SUMMARY\]\s+total_trials=(\d+)\s+total_failures=(\d+)(?:\s+half_split_fallbacks=(\d+))?\s*$")
ALT_SUMMARY_RE = re.compile(r"^ALL\s+.+?CHECKS PASSED:\s+(\d+)/(\d+)\s+failures\.\s*$")


def fail(msg: str) -> None:
    sys.stderr.write(f"[BUILD_V3 FAIL] {msg}\n")
    sys.exit(1)


def reject_non_finite(tok: str) -> None:
    fail(f"Non-finite JSON constant forbidden: {tok}")


def load_strict_json(path: Path) -> dict:
    if not path.is_file():
        fail(f"Missing JSON file: {path}")
    return json.loads(path.read_text(encoding="utf-8"), parse_constant=reject_non_finite)


def ensure_finite(val: float, label: str) -> float:
    if isinstance(val, bool) or val is None:
        fail(f"Invalid numeric value at {label}: {val}")
    fval = float(val)
    if not math.isfinite(fval):
        fail(f"Non-finite numeric value at {label}: {val}")
    return fval


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            b = f.read(1 << 16)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def read_gbin_meta(path: Path) -> tuple[int, int, str]:
    data = path.read_bytes()
    if len(data) < 4:
        fail(f"Truncated .gbin: {path}")
    n = struct.unpack("<i", data[:4])[0]
    if n <= 0 or len(data) != 4 + 22 * n:
        fail(f"Corrupt .gbin length in {path.name}: N={n}, len={len(data)}")
    grp = array.array("i")
    grp.frombytes(data[4 : 4 + 4 * n])
    if sys.byteorder != "little":
        grp.byteswap()
    return n, len(set(grp)), hashlib.sha256(data).hexdigest()


def geomean(vals: list[float], label: str) -> float:
    if not vals:
        fail(f"Empty geomean input: {label}")
    acc = 0.0
    for i, v in enumerate(vals):
        fv = ensure_finite(v, f"{label}[{i}]")
        if fv <= 0.0:
            fail(f"Non-positive value for geomean at {label}[{i}]: {fv}")
        acc += math.log(fv)
    return math.exp(acc / len(vals))


def median_val(vals: list[float], label: str) -> float:
    if not vals:
        fail(f"Empty median input: {label}")
    s = sorted(ensure_finite(v, f"{label}[{i}]") for i, v in enumerate(vals))
    mid = len(s) // 2
    if len(s) % 2 == 1:
        return s[mid]
    return 0.5 * (s[mid - 1] + s[mid])


def domain_of(wid: str) -> str:
    if wid.startswith("BORG-"):
        return "Google_Borg_2011"
    if wid.startswith("TLC-"):
        return "NYC_TLC"
    if wid.startswith("BTS-"):
        return "US_DOT_BTS"
    if wid.startswith("ENCODE-"):
        return "ENCODE_K562"
    fail(f"Unknown workload domain prefix: {wid}")
    return ""


def parse_theory_log(path: Path) -> dict:
    if not path.is_file():
        fail(f"Missing theory verification log: {path}")
    tags = {}
    sum_trials = 0
    sum_fails = 0
    summary_trials = None
    summary_fails = None
    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line:
            continue
        m = TAG_RE.match(line)
        if m:
            tag, desc, f_str, t_str = m.group(1), m.group(2), m.group(3), m.group(4)
            fails_n = int(f_str)
            trials_n = int(t_str)
            if tag in tags:
                fail(f"Duplicate verification tag `{tag}` in {path.name}")
            if trials_n <= 0 or fails_n != 0:
                fail(f"Theory tag `{tag}` in {path.name} invalid/failed: {fails_n}/{trials_n}")
            tags[tag] = {"desc": desc, "fails": fails_n, "trials": trials_n}
            sum_trials += trials_n
            sum_fails += fails_n
            continue
        sm = SUMMARY_RE.match(line)
        if sm:
            summary_fails = int(sm.group(2))
            summary_trials = int(sm.group(1))
            if sm.group(3) is not None and int(sm.group(3)) != 0:
                fail(f"Non-zero half_split_fallbacks in {path.name}: {sm.group(3)}")
            continue
        am = ALT_SUMMARY_RE.match(line)
        if am:
            summary_fails = int(am.group(1))
            summary_trials = int(am.group(2))
    if not tags:
        fail(f"No verification tags parsed from {path.name}")
    if summary_trials is None or summary_fails is None:
        fail(f"Missing summary line in {path.name}")
    if summary_fails != 0 or sum_fails != 0 or sum_trials != summary_trials:
        fail(
            f"Summary mismatch in {path.name}: sum={sum_fails}/{sum_trials} vs "
            f"summary={summary_fails}/{summary_trials}"
        )
    return {
        "total_trials": summary_trials,
        "total_failures": summary_fails,
        "tag_count": len(tags),
        "tags": tags,
    }


def check_required_inputs(root: Path) -> list[str]:
    missing = []
    for rel in REQUIRED_RAW_FILES + REQUIRED_THEORY_FILES + REQUIRED_LOG_FILES:
        if not (root / rel).is_file():
            missing.append(rel)
    for split in ("dev", "frozen"):
        d = root / f"data_{split}"
        if not d.is_dir() or not any(p.suffix == ".gbin" for p in d.iterdir()):
            missing.append(f"data_{split}/*.gbin")
    return missing


def build_split_summary(root: Path, split: str, cal_params: dict, yao_numa: int = 0, yao_hw: str = "") -> tuple[dict, dict, list[dict]]:
    cpp_payload = load_strict_json(root / "raw_data" / f"cpp_v3_{split}.json")
    duck_payload = load_strict_json(root / "raw_data" / f"duckdb_v3_{split}.json")

    for k in ("n_min", "c_wedge", "c_opp", "c_pure"):
        if k not in cpp_payload:
            fail(f"Missing `{k}` in cpp_v3_{split}.json")
    if int(cpp_payload["n_min"]) != int(cal_params["selected_n_min"]):
        fail(f"{split} n_min mismatch vs dev_calibration")
    for ck, dk in (("c_wedge", "selected_c_wedge"), ("c_opp", "selected_c_opp"), ("c_pure", "selected_c_pure")):
        if abs(ensure_finite(cpp_payload[ck], ck) - ensure_finite(cal_params[dk], dk)) > 1e-6:
            fail(f"{split} {ck} mismatch vs dev_calibration")

    cpp_w = cpp_payload.get("workloads", {})
    duck_w = duck_payload.get("workloads", {})
    if set(cpp_w.keys()) != set(duck_w.keys()) or len(cpp_w) != 23:
        fail(f"Workload set mismatch between cpp and duckdb on {split}: {len(cpp_w)} vs {len(duck_w)} (expected 23)")

    wids = sorted(cpp_w.keys())
    cpp_workloads = {}
    duck_workloads = {}
    tsv_rows = []
    sp_raw_list, sp_gs_list, sp_all8_list, sp_pure_list = [], [], [], []
    sp_all10_list, sp_pure10_list = [], []
    sp_fs_gs_list, sp_opp_rank_gs_list, sp_sweep_csr_gs_list = [], [], []
    dense_wids, sparse_wids = [], []
    sp_all10_dense, sp_all10_sparse = [], []
    sp_opp_rank_dense, sp_opp_rank_sparse = [], []
    sp_fs_gs_dense, sp_fs_gs_sparse = [], []
    mt_hyb_8t_list, mt_pure_8t_list = [], []
    mt_hyb_16t_list, mt_pure_16t_list = [], []
    e2e_vs_direct8_list, e2e_vs_wedge8_list = [], []
    e2e_vs_best_sql8_list = []
    e2e_vs_best_sql8_uncensored_list = []
    sql_to_counts = {f"{var}_{th}t": 0 for var in SQL_VARIANTS for th in (1, 8, 16)}
    duck_exact_ok = 0

    for wid in wids:
        gpath = root / f"data_{split}" / f"{wid}.gbin"
        if not gpath.is_file():
            fail(f"Missing .gbin: {gpath}")
        g_rows, g_ng, g_sha = read_gbin_meta(gpath)
        cw = cpp_w[wid]
        dw = duck_w[wid]

        if int(cw["total_rows"]) != g_rows or int(cw["num_groups"]) != g_ng or str(cw["gbin_sha256"]) != g_sha:
            fail(f".gbin metadata mismatch on {split}/{wid}")
        if int(dw["total_rows"]) != g_rows:
            fail(f"DuckDB row mismatch on {split}/{wid}")

        pure_ms = ensure_finite(cw["pure_prod_wall_ms"], f"{split}/{wid}/pure_prod_wall_ms")
        hyb_ms = ensure_finite(cw["hybrid_prod_wall_ms"], f"{split}/{wid}/hybrid_prod_wall_ms")
        mt_h1 = ensure_finite(cw["mt_hybrid_wall_ms"]["1T"], f"{split}/{wid}/mt_h1")
        mt_h8 = ensure_finite(cw["mt_hybrid_wall_ms"]["8T"], f"{split}/{wid}/mt_h8")
        mt_h16 = ensure_finite(cw["mt_hybrid_wall_ms"]["16T"], f"{split}/{wid}/mt_h16")
        mt_p1 = ensure_finite(cw["mt_pure_wall_ms"]["1T"], f"{split}/{wid}/mt_p1")
        mt_p8 = ensure_finite(cw["mt_pure_wall_ms"]["8T"], f"{split}/{wid}/mt_p8")
        mt_p16 = ensure_finite(cw["mt_pure_wall_ms"]["16T"], f"{split}/{wid}/mt_p16")
        mt_opp_16t = ensure_finite(cw["mt_opp_rank_gs_wall_ms"]["16T"], f"{split}/{wid}/mt_opp_16t")
        mt_csr_16t = ensure_finite(cw["mt_sweep_csr_gs_wall_ms"]["16T"], f"{split}/{wid}/mt_csr_16t")

        base_timeout_ms = ensure_finite(cpp_payload["base_timeout_ms"], f"{split}/base_timeout_ms")
        raw_eff, gs_eff = [], []
        raw8_eff, gs8_eff = [], []
        single_eff = {}
        single_ecap = {}
        for bk in BASELINE_KEYS:
            w_ms = ensure_finite(cw[f"{bk}_wall_ms"], f"{split}/{wid}/{bk}_wall_ms")
            is_to = bool(cw[f"{bk}_timeout"])
            is_ecap = bool(cw.get(f"{bk}_edge_cap_abort", False))
            if is_ecap and is_to:
                fail(f"Baseline conflates edge_cap_abort with timeout ({bk}) on {split}/{wid}")
            eff = base_timeout_ms if is_to else w_ms
            single_eff[bk] = eff
            single_ecap[bk] = is_ecap
            if is_ecap:
                continue
            if bk.endswith("_raw"):
                raw_eff.append(eff)
                if not bk.startswith("sweep_csr_"):
                    raw8_eff.append(eff)
            else:
                gs_eff.append(eff)
                if not bk.startswith("sweep_csr_"):
                    gs8_eff.append(eff)
        best_raw = min(raw_eff)
        best_gs = min(gs_eff)
        best_all8 = min(min(raw8_eff), min(gs8_eff))
        best_all10 = min(best_raw, best_gs)

        sp_raw = best_raw / max(hyb_ms, 1e-6)
        sp_gs = best_gs / max(hyb_ms, 1e-6)
        sp_all8 = best_all8 / max(hyb_ms, 1e-6)
        sp_pure = best_all8 / max(pure_ms, 1e-6)
        sp_all10 = best_all10 / max(hyb_ms, 1e-6)
        sp_pure10 = best_all10 / max(pure_ms, 1e-6)
        sp_fs_gs = (base_timeout_ms if single_ecap["fs_wedge_gs"] else single_eff["fs_wedge_gs"]) / max(hyb_ms, 1e-6)
        sp_opp_rank_gs = (base_timeout_ms if single_ecap["opp_rank_gs"] else single_eff["opp_rank_gs"]) / max(hyb_ms, 1e-6)
        sp_sweep_csr_gs = None if single_ecap["sweep_csr_gs"] else (single_eff["sweep_csr_gs"] / max(hyb_ms, 1e-6))

        mt_h8_sp = mt_h1 / max(mt_h8, 1e-6)
        mt_p8_sp = mt_p1 / max(mt_p8, 1e-6)
        mt_h16_sp = mt_h1 / max(mt_h16, 1e-6)
        mt_p16_sp = mt_p1 / max(mt_p16, 1e-6)

        sp_raw_list.append(sp_raw)
        sp_gs_list.append(sp_gs)
        sp_all8_list.append(sp_all8)
        sp_pure_list.append(sp_pure)
        sp_all10_list.append(sp_all10)
        sp_pure10_list.append(sp_pure10)
        sp_fs_gs_list.append(sp_fs_gs)
        sp_opp_rank_gs_list.append(sp_opp_rank_gs)
        if sp_sweep_csr_gs is not None:
            sp_sweep_csr_gs_list.append(sp_sweep_csr_gs)
        avg_d01 = ensure_finite(cw["avg_deg01"], f"{split}/{wid}/avg_deg01")
        if avg_d01 >= 25.0:
            dense_wids.append(wid)
            sp_all10_dense.append(sp_all10)
            sp_opp_rank_dense.append(sp_opp_rank_gs)
            sp_fs_gs_dense.append(sp_fs_gs)
        else:
            sparse_wids.append(wid)
            sp_all10_sparse.append(sp_all10)
            sp_opp_rank_sparse.append(sp_opp_rank_gs)
            sp_fs_gs_sparse.append(sp_fs_gs)
        mt_hyb_8t_list.append(mt_h8_sp)
        mt_pure_8t_list.append(mt_p8_sp)
        mt_hyb_16t_list.append(mt_h16_sp)
        mt_pure_16t_list.append(mt_p16_sp)

        ne = dw["native_e2e"]
        ep = dw["extension_parquet"]
        runs = dw["runs"]
        for lbl in list(sql_to_counts.keys()):
            if runs[lbl]["status"] == "TIMEOUT":
                sql_to_counts[lbl] += 1
            elif runs[lbl]["status"] != "OK":
                fail(f"Unexpected DuckDB status on {split}/{wid}/{lbl}: {runs[lbl]['status']}")

        e2e_1t_ms = ensure_finite(ne["table_1t"]["sql_wall_ms"], f"{split}/{wid}/e2e_1t")
        e2e_8t_ms = ensure_finite(ne["table_8t"]["sql_wall_ms"], f"{split}/{wid}/e2e_8t")
        e2e_16t_ms = ensure_finite(ne["table_16t"]["sql_wall_ms"], f"{split}/{wid}/e2e_16t")
        pq_1t_ms = ensure_finite(ep["parquet_1t"]["sql_wall_ms"], f"{split}/{wid}/pq_1t")
        pq_8t_ms = ensure_finite(ep["parquet_8t"]["sql_wall_ms"], f"{split}/{wid}/pq_8t")
        pq_16t_ms = ensure_finite(ep["parquet_16t"]["sql_wall_ms"], f"{split}/{wid}/pq_16t")
        pq_c4_8t_ms = ensure_finite(ep["parquet_proj_c4_8t"]["sql_wall_ms"], f"{split}/{wid}/pq_c4_8t")
        d8_ms = ensure_finite(runs["direct_8t"]["ms"], f"{split}/{wid}/direct_8t")
        w8_ms = ensure_finite(runs["wedge_8t"]["ms"], f"{split}/{wid}/wedge_8t")
        best_sql8_ms = min(ensure_finite(runs[f"{var}_8t"]["ms"], f"{split}/{wid}/{var}_8t") for var in SQL_VARIANTS)
        sp_e2e_d8 = d8_ms / max(e2e_8t_ms, 1e-6)
        sp_e2e_w8 = w8_ms / max(e2e_8t_ms, 1e-6)
        sp_e2e_best_sql8 = best_sql8_ms / max(e2e_8t_ms, 1e-6)
        e2e_vs_direct8_list.append(sp_e2e_d8)
        e2e_vs_wedge8_list.append(sp_e2e_w8)
        e2e_vs_best_sql8_list.append(sp_e2e_best_sql8)
        if any(runs[f"{var}_8t"]["status"] == "OK" for var in SQL_VARIANTS):
            ok_best8 = min(ensure_finite(runs[f"{var}_8t"]["ms"], f"{split}/{wid}/{var}_8t_ok") for var in SQL_VARIANTS if runs[f"{var}_8t"]["status"] == "OK")
            e2e_vs_best_sql8_uncensored_list.append(ok_best8 / max(e2e_8t_ms, 1e-6))

        if all(
            op["bit_exact_vs_cyclicfaq"]
            for op in (
                ne["table_1t"], ne["table_8t"], ne["table_16t"],
                ep["parquet_1t"], ep["parquet_8t"], ep["parquet_16t"],
                ep["parquet_proj_c4_1t"], ep["parquet_proj_c4_8t"], ep["parquet_proj_c4_16t"],
            )
        ):
            duck_exact_ok += 1

        cpp_workloads[wid] = {
            "domain": domain_of(wid),
            "gbin_sha256": g_sha,
            "total_rows": int(cw["total_rows"]),
            "n_distinct_se": int(cw["n_distinct_se"]),
            "num_groups": int(cw["num_groups"]),
            "active_c4_groups": int(cw["active_c4_groups"]),
            "avg_deg01": round(ensure_finite(cw["avg_deg01"], "avg_deg01"), 4),
            "non_helly_pct": round(ensure_finite(cw["non_helly_pct"], "non_helly_pct"), 4),
            "total_c4": str(cw["total_c4"]),
            "total_k4": str(cw["total_k4"]),
            "global_trop": int(cw["global_trop"]),
            "c4_hash": str(cw["c4_hash"]),
            "trop_hash": str(cw["trop_hash"]),
            "pure_1t_ms": round(pure_ms, 4),
            "hybrid_1t_ms": round(hyb_ms, 4),
            "hybrid_sched_pct": round(ensure_finite(cw["hybrid_sched_pct"], "hybrid_sched_pct"), 4),
            "pure_8t_ms": round(mt_p8, 4),
            "hybrid_8t_ms": round(mt_h8, 4),
            "pure_16t_ms": round(mt_p16, 4),
            "hybrid_16t_ms": round(mt_h16, 4),
            "mt_opp_rank_gs_16t_ms": round(mt_opp_16t, 4),
            "mt_sweep_csr_gs_16t_ms": round(mt_csr_16t, 4),
            "mt_hybrid_8t_sp": round(mt_h8_sp, 4),
            "mt_pure_8t_sp": round(mt_p8_sp, 4),
            "mt_hybrid_16t_sp": round(mt_h16_sp, 4),
            "mt_pure_16t_sp": round(mt_p16_sp, 4),
            "aux_mem_pure_mb": round(ensure_finite(cw["aux_mem_pure_mb"], "aux_mem_pure_mb"), 4),
            "aux_mem_hybrid_mb": round(ensure_finite(cw["aux_mem_hybrid_mb"], "aux_mem_hybrid_mb"), 4),
            "process_max_rss_mb": round(ensure_finite(cw["process_max_rss_mb"], "process_max_rss_mb"), 4),
            "isolated_rss_hybrid_8t_mb": round(ensure_finite(cw["isolated_rss_hybrid_8t_mb"], "isolated_rss_hybrid_8t_mb"), 4),
            "best_raw_ms": round(best_raw, 4),
            "best_gs_ms": round(best_gs, 4),
            "best_all8_ms": round(best_all8, 4),
            "best_all10_ms": round(best_all10, 4),
            "fs_wedge_gs_ms": round(single_eff["fs_wedge_gs"], 4),
            "opp_rank_gs_ms": round(single_eff["opp_rank_gs"], 4),
            "sweep_csr_gs_ms": round(single_eff["sweep_csr_gs"], 4),
            "sweep_csr_gs_edge_cap_abort": bool(single_ecap["sweep_csr_gs"]),
            "sp_hybrid_vs_best_raw": round(sp_raw, 4),
            "sp_hybrid_vs_best_gs": round(sp_gs, 4),
            "sp_hybrid_vs_best_all8": round(sp_all8, 4),
            "sp_pure_vs_best_all8": round(sp_pure, 4),
            "sp_hybrid_vs_best_all10": round(sp_all10, 4),
            "sp_pure_vs_best_all10": round(sp_pure10, 4),
            "sp_hybrid_vs_fs_wedge_gs": round(sp_fs_gs, 4),
            "sp_hybrid_vs_opp_rank_gs": round(sp_opp_rank_gs, 4),
            "sp_hybrid_vs_sweep_csr_gs": (None if sp_sweep_csr_gs is None else round(sp_sweep_csr_gs, 4)),
            "is_dense_stratum": bool(avg_d01 >= 25.0),
        }

        duck_workloads[wid] = {
            "domain": domain_of(wid),
            "total_rows": int(dw["total_rows"]),
            "total_c4": str(cw["total_c4"]),
            "total_k4": str(cw["total_k4"]),
            "c4_hash": str(cw["c4_hash"]),
            "duckdb_e2e_1t_ms": round(e2e_1t_ms, 4),
            "duckdb_e2e_8t_ms": round(e2e_8t_ms, 4),
            "duckdb_e2e_16t_ms": round(e2e_16t_ms, 4),
            "duckdb_ext_pq_1t_ms": round(pq_1t_ms, 4),
            "duckdb_ext_pq_8t_ms": round(pq_8t_ms, 4),
            "duckdb_ext_pq_16t_ms": round(pq_16t_ms, 4),
            "duckdb_ext_pq_proj_c4_8t_ms": round(pq_c4_8t_ms, 4),
            "duckdb_direct_8t_ms": round(d8_ms, 4),
            "duckdb_direct_8t_status": str(runs["direct_8t"]["status"]),
            "duckdb_wedge_8t_ms": round(w8_ms, 4),
            "duckdb_wedge_8t_status": str(runs["wedge_8t"]["status"]),
            "duckdb_best_sql_8t_ms": round(best_sql8_ms, 4),
            "duckdb_best_sql_8t_all_timeout": all(runs[f"{var}_8t"]["status"] == "TIMEOUT" for var in SQL_VARIANTS),
            "sp_duckdb_e2e_vs_direct_8t": round(sp_e2e_d8, 4),
            "sp_duckdb_e2e_vs_wedge_8t": round(sp_e2e_w8, 4),
            "sp_duckdb_e2e_vs_best_sql_8t": round(sp_e2e_best_sql8, 4),
        }

        row = {
            "split": split,
            "wid": wid,
            "domain": domain_of(wid),
            "total_rows": str(int(cw["total_rows"])),
            "num_groups": str(int(cw["num_groups"])),
            "active_c4_groups": str(int(cw["active_c4_groups"])),
            "non_helly_pct": f"{ensure_finite(cw['non_helly_pct'], 'non_helly_pct'):.4f}",
            "total_c4": str(cw["total_c4"]),
            "total_k4": str(cw["total_k4"]),
            "global_trop": str(int(cw["global_trop"])),
            "c4_hash": str(cw["c4_hash"]),
            "trop_hash": str(cw["trop_hash"]),
            "pure_1t_ms": f"{pure_ms:.4f}",
            "hybrid_1t_ms": f"{hyb_ms:.4f}",
            "pure_8t_ms": f"{mt_p8:.4f}",
            "hybrid_8t_ms": f"{mt_h8:.4f}",
            "pure_16t_ms": f"{mt_p16:.4f}",
            "hybrid_16t_ms": f"{mt_h16:.4f}",
            "mt_hybrid_8t_sp": f"{mt_h8_sp:.4f}",
            "mt_hybrid_16t_sp": f"{mt_h16_sp:.4f}",
            "aux_mem_pure_mb": f"{ensure_finite(cw['aux_mem_pure_mb'], 'aux_mem_pure_mb'):.4f}",
            "aux_mem_hybrid_mb": f"{ensure_finite(cw['aux_mem_hybrid_mb'], 'aux_mem_hybrid_mb'):.4f}",
            "process_max_rss_mb": f"{ensure_finite(cw['process_max_rss_mb'], 'process_max_rss_mb'):.4f}",
        }
        for bk in BASELINE_KEYS:
            row[f"{bk}_ms"] = f"{ensure_finite(cw[f'{bk}_wall_ms'], bk):.4f}"
        row.update({
            "best_raw_ms": f"{best_raw:.4f}",
            "best_gs_ms": f"{best_gs:.4f}",
            "best_all8_ms": f"{best_all8:.4f}",
            "best_all10_ms": f"{best_all10:.4f}",
            "sp_hybrid_vs_best_raw": f"{sp_raw:.4f}",
            "sp_hybrid_vs_best_gs": f"{sp_gs:.4f}",
            "sp_hybrid_vs_best_all8": f"{sp_all8:.4f}",
            "sp_pure_vs_best_all8": f"{sp_pure:.4f}",
            "sp_hybrid_vs_best_all10": f"{sp_all10:.4f}",
            "sp_pure_vs_best_all10": f"{sp_pure10:.4f}",
            "sp_hybrid_vs_fs_wedge_gs": f"{sp_fs_gs:.4f}",
            "sp_hybrid_vs_opp_rank_gs": f"{sp_opp_rank_gs:.4f}",
        })
        tsv_rows.append(row)

    worst_idx = min(range(len(wids)), key=lambda i: sp_all10_list[i])
    best_idx = max(range(len(wids)), key=lambda i: sp_all10_list[i])
    no_city_sps = [
        sp_all10_list[i] for i, wid in enumerate(wids)
        if wid not in ("TLC-W7_1d_citywide", "BTS-W6_1mo_delayed15_citywide")
    ]
    no_city_opp_sps = [
        sp_opp_rank_gs_list[i] for i, wid in enumerate(wids)
        if wid not in ("TLC-W7_1d_citywide", "BTS-W6_1mo_delayed15_citywide")
    ]
    cpp_split_obj = {
        "hardware_platform": yao_hw or f"Intel(R) Xeon(R) Processor (16 pinned NUMA-{yao_numa} physical cores)",
        "cpp_params": {
            "n_min": int(cpp_payload["n_min"]),
            "c_wedge": round(ensure_finite(cpp_payload["c_wedge"], "c_wedge"), 4),
            "c_opp": round(ensure_finite(cpp_payload["c_opp"], "c_opp"), 4),
            "c_pure": round(ensure_finite(cpp_payload["c_pure"], "c_pure"), 4),
            "base_timeout_ms": round(ensure_finite(cpp_payload["base_timeout_ms"], "base_timeout_ms"), 1),
        },
        "aggregates": {
            "workload_count": len(wids),
            "dense_stratum_count": len(dense_wids),
            "sparse_stratum_count": len(sparse_wids),
            "geomean_sp_hybrid_vs_best_raw": round(geomean(sp_raw_list, f"{split}/sp_raw"), 4),
            "geomean_sp_hybrid_vs_best_gs": round(geomean(sp_gs_list, f"{split}/sp_gs"), 4),
            "geomean_sp_hybrid_vs_best_all8": round(geomean(sp_all8_list, f"{split}/sp_all8"), 4),
            "geomean_sp_pure_vs_best_all8": round(geomean(sp_pure_list, f"{split}/sp_pure"), 4),
            "geomean_sp_hybrid_vs_best_all10": round(geomean(sp_all10_list, f"{split}/sp_all10"), 4),
            "median_sp_hybrid_vs_best_all10": round(median_val(sp_all10_list, f"{split}/med_all10"), 4),
            "geomean_sp_pure_vs_best_all10": round(geomean(sp_pure10_list, f"{split}/sp_pure10"), 4),
            "geomean_sp_hybrid_vs_fs_wedge_gs": round(geomean(sp_fs_gs_list, f"{split}/sp_fs_gs"), 4),
            "median_sp_hybrid_vs_fs_wedge_gs": round(median_val(sp_fs_gs_list, f"{split}/med_fs_gs"), 4),
            "min_sp_hybrid_vs_fs_wedge_gs": round(min(sp_fs_gs_list), 4),
            "hybrid_wins_vs_fs_wedge_gs": sum(1 for x in sp_fs_gs_list if x >= 1.0),
            "geomean_sp_hybrid_vs_opp_rank_gs": round(geomean(sp_opp_rank_gs_list, f"{split}/sp_opp_gs"), 4),
            "median_sp_hybrid_vs_opp_rank_gs": round(median_val(sp_opp_rank_gs_list, f"{split}/med_opp_gs"), 4),
            "min_sp_hybrid_vs_opp_rank_gs": round(min(sp_opp_rank_gs_list), 4),
            "hybrid_wins_vs_opp_rank_gs": sum(1 for x in sp_opp_rank_gs_list if x >= 1.0),
            "geomean_sp_hybrid_vs_sweep_csr_gs_non_ecap": round(geomean(sp_sweep_csr_gs_list, f"{split}/sp_csr_gs"), 4) if sp_sweep_csr_gs_list else 0.0,
            "hybrid_wins_vs_sweep_csr_gs_non_ecap": sum(1 for x in sp_sweep_csr_gs_list if x >= 1.0),
            "sweep_csr_gs_non_ecap_count": len(sp_sweep_csr_gs_list),
            "geomean_sp_hybrid_vs_best_all10_dense": round(geomean(sp_all10_dense, f"{split}/sp_all10_d"), 4) if sp_all10_dense else 0.0,
            "geomean_sp_hybrid_vs_best_all10_sparse": round(geomean(sp_all10_sparse, f"{split}/sp_all10_s"), 4) if sp_all10_sparse else 0.0,
            "geomean_sp_hybrid_vs_opp_rank_dense": round(geomean(sp_opp_rank_dense, f"{split}/sp_opp_d"), 4) if sp_opp_rank_dense else 0.0,
            "geomean_sp_hybrid_vs_opp_rank_sparse": round(geomean(sp_opp_rank_sparse, f"{split}/sp_opp_s"), 4) if sp_opp_rank_sparse else 0.0,
            "geomean_sp_hybrid_vs_best_all10_no_citywide": round(geomean(no_city_sps, f"{split}/sp_no_city"), 4) if no_city_sps else 0.0,
            "geomean_sp_hybrid_vs_opp_rank_no_citywide": round(geomean(no_city_opp_sps, f"{split}/sp_opp_no_city"), 4) if no_city_opp_sps else 0.0,
            "min_sp_hybrid_vs_best_all10": round(sp_all10_list[worst_idx], 4),
            "min_sp_hybrid_vs_best_all10_wid": wids[worst_idx],
            "max_sp_hybrid_vs_best_all10": round(sp_all10_list[best_idx], 4),
            "max_sp_hybrid_vs_best_all10_wid": wids[best_idx],
            "hybrid_ge_095_count": sum(1 for x in sp_all10_list if x >= 0.95),
            "hybrid_ge_100_count": sum(1 for x in sp_all10_list if x >= 1.0),
            "geomean_mt_hybrid_8t_sp": round(geomean(mt_hyb_8t_list, f"{split}/mt_hyb"), 4),
            "geomean_mt_pure_8t_sp": round(geomean(mt_pure_8t_list, f"{split}/mt_pure"), 4),
            "geomean_mt_hybrid_16t_sp": round(geomean(mt_hyb_16t_list, f"{split}/mt_hyb16"), 4),
            "geomean_mt_pure_16t_sp": round(geomean(mt_pure_16t_list, f"{split}/mt_pure16"), 4),
        },
        "workloads": cpp_workloads,
    }
    duck_split_obj = {
        "duckdb_meta": {
            "hardware_platform": str(duck_payload.get("hardware_platform", duck_payload.get("platform", ""))),
            "duckdb_version": str(duck_payload["duckdb_version"]),
            "timeout_sec": ensure_finite(duck_payload["timeout_sec"], "duckdb_timeout_sec"),
            "timing_scope": str(duck_payload["timing_scope"]),
        },
        "aggregates": {
            "workload_count": len(wids),
            "geomean_sp_duckdb_e2e_vs_direct_8t": round(geomean(e2e_vs_direct8_list, f"{split}/e2e_d8"), 4),
            "geomean_sp_duckdb_e2e_vs_wedge_8t": round(geomean(e2e_vs_wedge8_list, f"{split}/e2e_w8"), 4),
            "geomean_sp_duckdb_e2e_vs_best_sql_8t": round(geomean(e2e_vs_best_sql8_list, f"{split}/e2e_best_sql8"), 4),
            "uncensored_sql_8t_workloads": len(e2e_vs_best_sql8_uncensored_list),
            "geomean_sp_duckdb_e2e_vs_best_sql_8t_uncensored": round(geomean(e2e_vs_best_sql8_uncensored_list, f"{split}/e2e_best_sql8_unc"), 4) if e2e_vs_best_sql8_uncensored_list else 0.0,
            "duckdb_sql_timeouts": sql_to_counts,
            "duckdb_bit_exact_workloads": duck_exact_ok,
        },
        "workloads": duck_workloads,
    }
    return cpp_split_obj, duck_split_obj, tsv_rows


def summarize_synth(synth_payload: dict) -> dict:
    grid = synth_payload.get("synth_grid", [])
    if not grid:
        fail("Empty synth_grid in cpp_v3_synth.json")
    max_sp_gs = 0.0
    gs_clock_timeouts = 0
    gs_edge_cap_aborts = 0
    non_aborted_rows = 0
    by_th = {
        "1T": {"timeouts": 0, "aborts": 0},
        "8T": {"timeouts": 0, "aborts": 0},
        "16T": {"timeouts": 0, "aborts": 0},
    }
    for idx, row in enumerate(grid):
        hyb = ensure_finite(row["hybrid_1t_ms"], f"synth[{idx}]/hybrid_1t_ms")
        gs_vals = []
        for k in ("lean_wedge_gs", "fs_wedge_gs", "opp_pair_gs", "opp_rank_gs", "sweep_csr_gs"):
            ms_v = ensure_finite(row[f"{k}_ms"], f"synth[{idx}]/{k}_ms")
            is_to = bool(row[f"{k}_to"])
            is_cap = bool(row.get(f"{k}_edge_cap_abort", False))
            if is_cap and is_to:
                fail(f"cpp_v3_synth row {idx} conflates `{k}` edge_cap_abort with timeout")
            if is_cap:
                gs_edge_cap_aborts += 1
                by_th["1T"]["aborts"] += 1
                continue
            if is_to:
                gs_clock_timeouts += 1
                by_th["1T"]["timeouts"] += 1
            else:
                gs_vals.append(ms_v)
        for th_s, th_lbl in (("8t", "8T"), ("16t", "16T")):
            for k in ("fs_wedge_gs", "opp_rank_gs", "sweep_csr_gs"):
                is_to = bool(row.get(f"{k}_{th_s}_to", False))
                is_cap = bool(row.get(f"{k}_{th_s}_edge_cap_abort", False))
                if is_cap and is_to:
                    fail(f"cpp_v3_synth row {idx} conflates `{k}_{th_s}` edge_cap_abort with timeout")
                if is_cap:
                    by_th[th_lbl]["aborts"] += 1
                elif is_to:
                    by_th[th_lbl]["timeouts"] += 1
        if gs_vals:
            non_aborted_rows += 1
            max_sp_gs = max(max_sp_gs, min(gs_vals) / max(hyb, 1e-6))
    return {
        "grid_points": len(grid),
        "non_aborted_gs_grid_points": non_aborted_rows,
        "n_values": sorted({int(r["N"]) for r in grid}),
        "d_targets": sorted({int(r["d_target"]) for r in grid}),
        "baseline_clock_timeout_hits": gs_clock_timeouts,
        "baseline_csr_edge_cap_aborts": gs_edge_cap_aborts,
        "all_threads_clock_timeout_hits": sum(v["timeouts"] for v in by_th.values()),
        "all_threads_csr_edge_cap_aborts": sum(v["aborts"] for v in by_th.values()),
        "by_thread_timeout_abort": by_th,
        "max_hybrid_1t_speedup_vs_best_gs": round(max_sp_gs, 4),
    }


def summarize_epyc_independent(root: Path, fz_workloads: dict) -> dict:
    s64 = load_strict_json(root / "raw_data" / "cluster_epyc" / "cpp_v3_scale64_epyc.json")
    b60 = load_strict_json(root / "raw_data" / "cluster_epyc" / "baseline_60s_epyc.json")
    run_env = load_strict_json(root / "raw_data" / "cluster_epyc" / "raw_upstream" / "run_env_epyc.json")

    hw = s64.get("cluster_hardware", {})
    if int(hw.get("gpus_allocated", -1)) != 0 or "No devices were found" not in str(hw.get("nvidia_smi", "")):
        fail("EPYC Stage 2 cluster_hardware must confirm 0 GPUs allocated")
    if int(run_env.get("gpus_allocated", -1)) != 0 or "No devices were found" not in str(run_env.get("nvidia_smi", "")):
        fail("EPYC Stage 2 run_env_epyc.json must confirm 0 GPUs allocated")

    sw = s64.get("workloads", {})
    bw = b60.get("workloads", {})
    if len(sw) < 8 or len(bw) < 8:
        fail(f"Expected >=8 EPYC workloads in scale64 & base60, got {len(sw)} / {len(bw)}")

    thread_keys = ("1T", "2T", "4T", "8T", "16T", "32T", "64T")
    sp_hyb_lists = {tk: [] for tk in thread_keys}
    sp_pure_lists = {tk: [] for tk in thread_keys}
    hyb_64_list = []
    pure_64_list = []
    for wid, w in sw.items():
        if wid not in fz_workloads:
            fail(f"EPYC scale64 workload `{wid}` missing from frozen Xeon summary")
        ref = fz_workloads[wid]
        if w.get("all_parity_ok") is not True:
            fail(f"EPYC scale64 parity flag false on {wid}")
        if (
            str(w.get("file_sha256")) != str(ref["gbin_sha256"])
            or str(w.get("total_c4")) != str(ref["total_c4"])
            or str(w.get("global_trop")) != str(ref["global_trop"])
            or str(w.get("c4_hash")) != str(ref["c4_hash"])
            or str(w.get("trop_hash")) != str(ref["trop_hash"])
        ):
            fail(f"EPYC scale64 bit-exact parity mismatch on {wid}")
        for tk in thread_keys:
            h_ms = ensure_finite(w["mt_hybrid_wall_ms"][tk], f"epyc/{wid}/h.{tk}")
            p_ms = ensure_finite(w["mt_pure_wall_ms"][tk], f"epyc/{wid}/p.{tk}")
            s64_cands = [
                ensure_finite(w[f"mt_{k}_wall_ms"][tk], f"epyc/{wid}/{k}.{tk}")
                for k in ("fs_wedge_gs", "opp_rank_gs", "sweep_csr_gs")
                if not bool(w.get(f"mt_{k}_edge_cap_abort", {}).get(tk, False))
            ]
            if not s64_cands:
                fail(f"EPYC scale64 all baselines edge_cap_abort on {wid}.{tk}")
            best_b = min(s64_cands)
            sp_hyb_lists[tk].append(best_b / h_ms)
            sp_pure_lists[tk].append(best_b / p_ms)
        hyb_64_list.append(ensure_finite(w["mt_hybrid_wall_ms"]["1T"], "h1") / ensure_finite(w["mt_hybrid_wall_ms"]["64T"], "h64"))
        pure_64_list.append(ensure_finite(w["mt_pure_wall_ms"]["1T"], "p1") / ensure_finite(w["mt_pure_wall_ms"]["64T"], "p64"))

    recomputed_scale64_summary = {
        "n_workloads": len(sw),
        "geomean_sp_hybrid_vs_best_mt_baseline": {tk: round(geomean(sp_hyb_lists[tk], f"epyc_h.{tk}"), 3) for tk in thread_keys},
        "geomean_sp_pure_vs_best_mt_baseline": {tk: round(geomean(sp_pure_lists[tk], f"epyc_p.{tk}"), 3) for tk in thread_keys},
        "geomean_parallel_scale_64t_vs_1t_hybrid": round(geomean(hyb_64_list, "epyc_h64"), 3),
        "geomean_parallel_scale_64t_vs_1t_pure": round(geomean(pure_64_list, "epyc_p64"), 3),
    }
    raw_sum = s64.get("summary", {})
    if int(raw_sum.get("n_workloads", -1)) != len(sw):
        fail("EPYC scale64 summary n_workloads mismatch")
    for tk in thread_keys:
        if abs(ensure_finite(raw_sum.get("geomean_sp_hybrid_vs_best_mt_baseline", {}).get(tk), f"raw_h.{tk}") - recomputed_scale64_summary["geomean_sp_hybrid_vs_best_mt_baseline"][tk]) > 0.01:
            fail(f"EPYC scale64 summary hybrid geomean mismatch at {tk}")
        if abs(ensure_finite(raw_sum.get("geomean_sp_pure_vs_best_mt_baseline", {}).get(tk), f"raw_p.{tk}") - recomputed_scale64_summary["geomean_sp_pure_vs_best_mt_baseline"][tk]) > 0.01:
            fail(f"EPYC scale64 summary pure geomean mismatch at {tk}")

    base60_rows = {}
    for wid in sorted(bw.keys()):
        w = bw[wid]
        ref = fz_workloads[wid]
        if (
            str(w.get("file_sha256")) != str(ref["gbin_sha256"])
            or str(w.get("c4_hash")) != str(ref["c4_hash"])
            or str(w.get("trop_hash")) != str(ref["trop_hash"])
        ):
            fail(f"EPYC base60 bit-exact parity mismatch on {wid}")
        h1 = ensure_finite(w["hybrid_1t_ms"], f"epyc_b60/{wid}/h1")
        h16 = ensure_finite(w["hybrid_16t_ms"], f"epyc_b60/{wid}/h16")
        b1_cands = [
            ensure_finite(w[f"{k}_1t_eff_ms"], f"b1_{k}")
            for k in ("fs_wedge_gs", "opp_rank_gs", "sweep_csr_gs")
            if not bool(w.get(f"{k}_1t_edge_cap_abort", False))
        ]
        b16_cands = [
            ensure_finite(w[f"{k}_16t_eff_ms"], f"b16_{k}")
            for k in ("fs_wedge_gs", "opp_rank_gs", "sweep_csr_gs")
            if not bool(w.get(f"{k}_16t_edge_cap_abort", False))
        ]
        if not b1_cands or not b16_cands:
            fail(f"EPYC base60 all baselines edge_cap_abort on {wid}")
        b1 = min(b1_cands)
        b16 = min(b16_cands)
        base60_rows[wid] = {
            "hybrid_1t_ms": round(h1, 3),
            "hybrid_16t_ms": round(h16, 3),
            "fs_wedge_gs_1t_eff_ms": round(ensure_finite(w["fs_wedge_gs_1t_eff_ms"], f"epyc_b60/{wid}/fs1"), 3),
            "fs_wedge_gs_1t_timeout": bool(w["fs_wedge_gs_1t_timeout"]),
            "fs_wedge_gs_16t_eff_ms": round(ensure_finite(w["fs_wedge_gs_16t_eff_ms"], f"epyc_b60/{wid}/fs16"), 3),
            "opp_rank_gs_1t_eff_ms": round(ensure_finite(w["opp_rank_gs_1t_eff_ms"], f"epyc_b60/{wid}/or1"), 3),
            "opp_rank_gs_16t_eff_ms": round(ensure_finite(w["opp_rank_gs_16t_eff_ms"], f"epyc_b60/{wid}/or16"), 3),
            "sweep_csr_gs_1t_eff_ms": round(ensure_finite(w["sweep_csr_gs_1t_eff_ms"], f"epyc_b60/{wid}/sw1"), 3),
            "sweep_csr_gs_1t_timeout": bool(w["sweep_csr_gs_1t_timeout"]),
            "sweep_csr_gs_16t_eff_ms": round(ensure_finite(w["sweep_csr_gs_16t_eff_ms"], f"epyc_b60/{wid}/sw16"), 3),
            "sp_hybrid_vs_best_1t_60s": round(b1 / h1, 3),
            "sp_hybrid_vs_best_16t_60s": round(b16 / h16, 3),
        }

    s10_grid = s64.get("synth_10m", {}).get("synth_grid", [])
    n10m_rows = [r for r in s10_grid if int(r.get("N", 0)) == 10_000_000]
    if not n10m_rows:
        fail("EPYC synth_10m missing N=10,000,000 rows")
    n10m_h1 = [ensure_finite(r["hybrid_1t_ms"], "n10m_h1") for r in n10m_rows]
    n10m_h16 = [ensure_finite(r["hybrid_16t_ms"], "n10m_h16") for r in n10m_rows]
    n10m_h64 = [ensure_finite(r["hybrid_64t_ms"], "n10m_h64") for r in n10m_rows]
    s10_edge_caps = sum(
        1 for r in s10_grid
        for key in ("sweep_csr_gs_edge_cap_abort", "sweep_csr_gs_16t_edge_cap_abort", "sweep_csr_gs_64t_edge_cap_abort")
        if bool(r.get(key, False))
    )
    s10_clock_tos = sum(
        1 for r in s10_grid
        for t_k, c_k in (
            ("fs_wedge_gs_to", None), ("opp_rank_gs_to", None), ("sweep_csr_gs_to", "sweep_csr_gs_edge_cap_abort"),
            ("fs_wedge_gs_16t_to", None), ("opp_rank_gs_16t_to", None), ("sweep_csr_gs_16t_to", "sweep_csr_gs_16t_edge_cap_abort"),
            ("fs_wedge_gs_64t_to", None), ("opp_rank_gs_64t_to", None), ("sweep_csr_gs_64t_to", "sweep_csr_gs_64t_edge_cap_abort"),
        )
        if bool(r.get(t_k, False)) and (c_k is None or not bool(r.get(c_k, False)))
    )

    return {
        "isolation_policy": str(hw.get("isolation_policy", "")),
        "cpu_model": str(hw.get("cpu_model", "")),
        "threads_per_core": int(hw.get("threads_per_core", 1)),
        "cpuset_allowed": str(hw.get("cpuset_allowed", "")),
        "compiler": str(hw.get("compiler", "")),
        "compile_flags": str(hw.get("compile_flags", "")),
        "gpus_allocated": int(hw.get("gpus_allocated", 0)),
        "n_workloads": len(sw),
        "scale64_summary": recomputed_scale64_summary,
        "synth_10m_summary": {
            "grid_points": len(s10_grid),
            "n_values": sorted({int(r["N"]) for r in s10_grid}),
            "d_targets": sorted({int(r["d_target"]) for r in s10_grid}),
            "clock_timeout_hits": s10_clock_tos,
            "csr_edge_cap_aborts": s10_edge_caps,
            "n10m_hybrid_1t_ms_range": [round(min(n10m_h1), 2), round(max(n10m_h1), 2)],
            "n10m_hybrid_16t_ms_range": [round(min(n10m_h16), 2), round(max(n10m_h16), 2)],
            "n10m_hybrid_64t_ms_range": [round(min(n10m_h64), 2), round(max(n10m_h64), 2)],
        },
        "base60_timeout_ms": ensure_finite(b60["base_timeout_ms"], "epyc_b60_timeout"),
        "base60_workloads": base60_rows,
    }


def summarize_exp_addons(root: Path, fz_workloads: dict, dv_workloads: dict) -> tuple[dict, dict]:
    res = root / "exp_addons" / "results"
    p1_xeon = load_strict_json(res / "e_add1_perf_stat_xeon_1t.json")
    d4_xeon = load_strict_json(res / "e_add4_duckdb_explain_yao_1t.json")
    w2 = load_strict_json(res / "e_add2_waterfall_frozen.json")
    s3 = load_strict_json(res / "e_add3_semirings_frozen.json")
    p3 = load_strict_json(res / "e_add3_patterns_frozen.json")
    sq = load_strict_json(res / "e_add4_duckdb_explain_and_sqlite.json")
    bio = load_strict_json(res / "e_add4_encode_bio_cases.json")
    qnt = load_strict_json(res / "e_add4_quant_scan_frozen.json")
    zpf = load_strict_json(res / "e_add4_zipf_scan.json")
    strss = load_strict_json(res / "e_add4_stress_scan.json")
    art = load_strict_json(res / "e_add4_artifact_check_frozen.json")
    _ = load_strict_json(res / "ADDONS_SUMMARY.json")
    p1_epyc = load_strict_json(res / "e_add1_perf_stat.json")
    e5_xeon = load_strict_json(res / "e_add5_external_baselines_xeon.json")
    g2x2 = load_strict_json(res / "e_add4_duckdb_2x2_threads.json")

    for wid, w in w2.get("workloads", {}).items():
        if wid not in fz_workloads or int(w["total_rows"]) != int(fz_workloads[wid]["total_rows"]):
            fail(f"E-Add2 waterfall parity mismatch on {wid}")
    for wid, w in s3.get("workloads", {}).items():
        d0 = w.get("delta_tolerance", [{}])[0]
        ref = fz_workloads[wid]
        if str(d0.get("total_c4")) != str(ref["total_c4"]) or int(d0.get("global_trop")) != int(ref["global_trop"]):
            fail(f"E-Add3 semiring parity mismatch on {wid}")
    for wid, w in p3.get("workloads", {}).items():
        if wid not in fz_workloads or int(w["total_rows"]) != int(fz_workloads[wid]["total_rows"]):
            fail(f"E-Add3 patterns parity mismatch on {wid}")
    for sp, ref_ws in (("dev", dv_workloads), ("frozen", fz_workloads)):
        b = bio.get(sp, {})
        ew = ref_ws["ENCODE-W2_k562_genome"]
        tot_c4 = int(b.get("total_c4", -1))
        tot_k4 = int(b.get("total_k4_helly", -1))
        non_helly = int(b.get("total_non_helly_c4", -1))
        if tot_c4 < 0 or tot_k4 < 0 or non_helly < 0 or non_helly > tot_c4 or (tot_k4 + non_helly) != tot_c4:
            fail(f"E-Add4 bio cascade invariant mismatch on {sp}: c4={tot_c4}, k4={tot_k4}, non_helly={non_helly}")
        if str(tot_c4) != str(ew["total_c4"]) or str(tot_k4) != str(ew["total_k4"]) or int(b.get("total_rows", -1)) != int(ew["total_rows"]):
            fail(f"E-Add4 bio cascade mismatch on {sp}")

    sq_ok, sq_to = 0, 0
    for wid, modes in sq.get("sqlite3_comparison", {}).items():
        ref = fz_workloads[wid]
        for mname, r in modes.items():
            st = r.get("status")
            if st == "OK":
                sq_ok += 1
                if str(r.get("total_c4")) != str(ref["total_c4"]) or str(r.get("c4_hash")) != str(ref["c4_hash"]):
                    fail(f"E-Add4 SQLite3 parity mismatch on {wid}/{mname}")
            elif st == "TIMEOUT":
                sq_to += 1
            else:
                fail(f"Unexpected SQLite3 status `{st}` on {wid}/{mname}")

    p1_entries = p1_xeon.get("engine_comparison_1t", [])
    p1_to_count = sum(1 for r in p1_entries if bool(r.get("timed_out", False)))
    trop_w = p3.get("tropical_workloads", {})
    trop_total_pairs = 0
    trop_dfs_ok = 0
    trop_dfs_to = 0
    for wid, tw in trop_w.items():
        for pk, pv in tw.items():
            if pk == "total_rows" or not isinstance(pv, dict):
                continue
            trop_total_pairs += 1
            if bool(pv.get("static_max_end_dfs_to", False)):
                trop_dfs_to += 1
            else:
                trop_dfs_ok += 1

    e5_ws = e5_xeon.get("workloads", {})
    e5_counts = {
        "optfs_ok": 0, "optfs_to": 0, "optfs_ecap": 0,
        "fact_ok": 0, "fact_to": 0, "fact_ecap": 0,
        "pg_dir_ok": 0, "pg_dir_to": 0,
        "pg_wdg_ok": 0, "pg_wdg_to": 0,
    }
    for wid, ew in e5_ws.items():
        if wid not in fz_workloads:
            fail(f"E-Add5 unknown workload: {wid}")
        ref = fz_workloads[wid]
        if str(ew.get("gbin_sha256")) != str(ref["gbin_sha256"]):
            fail(f"E-Add5 gbin_sha256 mismatch on {wid}")
        for key_b, ok_k, to_k, ec_k in (
            ("bouros_optfs", "optfs_ok", "optfs_to", "optfs_ecap"),
            ("factorized_dyadic_ayz", "fact_ok", "fact_to", "fact_ecap"),
            ("postgres_gist_direct", "pg_dir_ok", "pg_dir_to", None),
            ("postgres_gist_wedge", "pg_wdg_ok", "pg_wdg_to", None),
        ):
            rec = ew.get(key_b, {})
            is_to = bool(rec.get("timeout", False))
            is_ec = bool(rec.get("edge_cap_abort", False))
            if is_to and is_ec:
                fail(f"E-Add5 conflates timeout and edge_cap_abort on {wid}/{key_b}")
            if is_ec and ec_k is not None:
                e5_counts[ec_k] += 1
            elif is_to:
                e5_counts[to_k] += 1
            else:
                e5_counts[ok_k] += 1
                if rec.get("bit_exact") is not True:
                    fail(f"E-Add5 bit_exact not true on completed {wid}/{key_b}")
                if "total_c4" in rec and str(rec["total_c4"]) != str(ref["total_c4"]):
                    fail(f"E-Add5 total_c4 mismatch on {wid}/{key_b}")
                if "c4_hash" in rec and str(rec["c4_hash"]) != str(ref["c4_hash"]):
                    fail(f"E-Add5 c4_hash mismatch on {wid}/{key_b}")

    g2x2_ws = g2x2.get("workloads", {})
    for wid, gw in g2x2_ws.items():
        if wid not in fz_workloads:
            fail(f"DuckDB 2x2 unknown workload: {wid}")
        for ck, cv in gw.get("cells", {}).items():
            if cv.get("bit_exact_vs_cyclicfaq") is not True:
                fail(f"DuckDB 2x2 cell `{wid}/{ck}` not bit-exact")

    pa_addons = {
        "hardware_platform": str(p1_xeon["hardware_platform"]),
        "e_add1_perf_supported": bool(p1_xeon["perf_supported"]),
        "e_add1_perf_event_paranoid": int(p1_xeon.get("perf_event_paranoid", -1)),
        "e_add1_engine_entries_tested": len(p1_entries),
        "e_add1_timed_out_entries": p1_to_count,
        "e_add4_duckdb_explain_workloads": len(d4_xeon.get("duckdb_explain_and_analyze", {})),
        "e_add5_workloads": len(e5_ws),
        "e_add5_counts": e5_counts,
    }
    pb_addons = {
        "hardware_platform": str(w2["hardware_platform"]),
        "e_add1_perf_supported": bool(p1_epyc["perf_supported"]),
        "e_add2_waterfall_workloads": len(w2.get("workloads", {})),
        "e_add3_semirings_workloads": len(s3.get("workloads", {})),
        "e_add3_ring_patterns_workloads": len(p3.get("workloads", {})),
        "e_add3_tropical_patterns_workloads": len(trop_w),
        "e_add3_tropical_total_pairs": trop_total_pairs,
        "e_add3_tropical_dfs_completed": trop_dfs_ok,
        "e_add3_tropical_dfs_timeouts": trop_dfs_to,
        "e_add4_sqlite3_version": str(sq.get("python_sqlite_version", "")),
        "e_add4_sqlite3_ok_runs": sq_ok,
        "e_add4_sqlite3_timeout_runs": sq_to,
        "e_add4_duckdb_2x2_workloads": len(g2x2_ws),
        "e_add4_quant_scan_rows": len(qnt.get("quant_granularity_scan", [])),
        "e_add4_zipf_scan_rows": len(zpf.get("zipf_skew_scan", [])),
        "e_add4_stress_tiers": len(strss.get("weight_tier_fallback_stress", [])),
        "e_add4_artifact_check_rows": len(art.get("artifact_sensitivity", [])),
        "e_add4_encode_bio_cases": {
            "dev_total_c4": str(bio["dev"]["total_c4"]),
            "dev_non_helly_c4": str(bio["dev"]["total_non_helly_c4"]),
            "frozen_total_c4": str(bio["frozen"]["total_c4"]),
            "frozen_non_helly_c4": str(bio["frozen"]["total_non_helly_c4"]),
        },
    }
    return pa_addons, pb_addons


def render_report(summary: dict) -> str:
    cal = summary["calibration"]
    th = summary["theory"]
    fz = summary["splits"]["frozen"]
    dv = summary["splits"]["dev"]
    fza = fz["aggregates"]
    dva = dv["aggregates"]
    syn = summary["synth_scaling"]
    n_wl = fza["workload_count"]
    pb = summary.get("platform_b_epyc", {})
    dk_fz = pb.get("step_b_duckdb", {}).get("frozen", {})
    dk_dv = pb.get("step_b_duckdb", {}).get("dev", {})
    dk_fza = dk_fz.get("aggregates", {})
    dk_dva = dk_dv.get("aggregates", {})

    yao_numa = int(summary.get("benchmark_host", {}).get("numa_node", 0))
    pa_cpu_brand = str(summary.get("benchmark_host", {}).get("cpu_brand", "Intel(R) Xeon(R) Processor"))
    prov = summary.get("source_provenance", {})
    eng_sha12 = str(prov.get("engine_v3_hpp_sha256", ""))[:12]
    bench_sha12 = str(prov.get("bench_v3_cpp_sha256", ""))[:12]
    lines = [
        "# CyclicFAQ-v3 Programmatic Verification & Benchmark Report",
        "",
        f"> **Provenance**: Generated 100% deterministically by `scripts/build_deliverables_v3.py` from machine-verified C++ logs, raw JSON payloads, and binary `.gbin` inputs (uniform frozen sources across Platform A & B: `src/engine_v3.hpp` `{eng_sha12}...`, `src/bench_v3.cpp` `{bench_sha12}...`).",
        f"> **Hardware Isolation**: Platform A (`{pa_cpu_brand}`, 16 isolated single-socket NUMA-{yao_numa} cores) and Platform B (`Dual AMD EPYC 9654`, 0-GPU cpuset) tables and speedups are strictly separated.",
        "> **Dataset Redistribution Scope**: Raw `ENCODE_K562` `.bed.gz` tracks ship in `raw_data/domain4/encode_k562/` (`prepare_v3_datasets.py` reproduces all 6 ENCODE `.gbin` inputs); large external public traces (`Google Borg 2011`, `NYC TLC 2024/2025`, `US DOT BTS 2022/2023`) ship as compact `.gbin` files paired with verified split-disjoint manifests (`borg_manifest.json`, `tlc_bts_manifest.json`, `citywide_manifest.json`, `v3_manifest.json`).",
        "",
        "## 1. Theory Verification Summary",
        "",
        f"- **Upper-Bound Verifier (`verify_upper_v3`)**: `{th['upper']['total_failures']} / {th['upper']['total_trials']}` failures across `{th['upper']['tag_count']}` tags.",
        f"- **Lower-Bound & 143/56 Atlas Verifier (`verify_lower_v3`)**: `{th['lower']['total_failures']} / {th['lower']['total_trials']}` failures across `{th['lower']['tag_count']}` tags.",
        "",
        "## 2. DEV-Calibrated Hybrid Cost Model Parameters (Platform A Xeon)",
        "",
        f"- Selected strictly on `data_dev/`: `n_min = {cal['selected_n_min']}`, `c_wedge = {cal['selected_c_wedge']:.4f}`, `c_opp = {cal['selected_c_opp']:.4f}`, `c_pure = {cal['selected_c_pure']:.4f}`.",
        f"- Calibration grid configurations evaluated: `{len(cal['grid'])}`.",
        "",
        f"## 3. Platform A (Xeon) Aggregate C++ Speedup Summary ({n_wl} Workloads per Split, 4 Domains)",
        "",
        f"| Metric (Platform A: {pa_cpu_brand}, 16 NUMA-{yao_numa} Cores) | FROZEN ({n_wl} Workloads) | DEV ({n_wl} Workloads) |",
        "| :--- | :---: | :---: |",
        f"| Geomean `Hybrid-v3` vs Best Raw Baseline | **{fza['geomean_sp_hybrid_vs_best_raw']:.2f}x** | {dva['geomean_sp_hybrid_vs_best_raw']:.2f}x |",
        f"| Geomean `Hybrid-v3` vs Best `+Gap-Split` Baseline | **{fza['geomean_sp_hybrid_vs_best_gs']:.2f}x** | {dva['geomean_sp_hybrid_vs_best_gs']:.2f}x |",
        f"| Geomean `Hybrid-v3` vs Best of All 10 Baselines | **{fza['geomean_sp_hybrid_vs_best_all10']:.2f}x** (med {fza['median_sp_hybrid_vs_best_all10']:.2f}x) | {dva['geomean_sp_hybrid_vs_best_all10']:.2f}x (med {dva['median_sp_hybrid_vs_best_all10']:.2f}x) |",
        f"| Geomean `Hybrid-v3` vs Strongest Fixed (`OppPair-Rank+GS`) | **{fza['geomean_sp_hybrid_vs_opp_rank_gs']:.2f}x** ({fza['hybrid_wins_vs_opp_rank_gs']}/{n_wl} wins, med {fza['median_sp_hybrid_vs_opp_rank_gs']:.2f}x) | {dva['geomean_sp_hybrid_vs_opp_rank_gs']:.2f}x ({dva['hybrid_wins_vs_opp_rank_gs']}/{n_wl} wins) |",
        f"| Geomean `Hybrid-v3` vs `FS-Wedge+GS` | **{fza['geomean_sp_hybrid_vs_fs_wedge_gs']:.2f}x** ({fza['hybrid_wins_vs_fs_wedge_gs']}/{n_wl} wins, min {fza['min_sp_hybrid_vs_fs_wedge_gs']:.2f}x) | {dva['geomean_sp_hybrid_vs_fs_wedge_gs']:.2f}x ({dva['hybrid_wins_vs_fs_wedge_gs']}/{n_wl} wins) |",
        f"| Dense ({fza['dense_stratum_count']}) vs Sparse ({fza['sparse_stratum_count']}) vs `Best-10` | **{fza['geomean_sp_hybrid_vs_best_all10_dense']:.2f}x / {fza['geomean_sp_hybrid_vs_best_all10_sparse']:.2f}x** | {dva['geomean_sp_hybrid_vs_best_all10_dense']:.2f}x / {dva['geomean_sp_hybrid_vs_best_all10_sparse']:.2f}x |",
        f"| Excl. Citywide Outliers (`Best-10` / `OppPair-Rank+GS`) | **{fza['geomean_sp_hybrid_vs_best_all10_no_citywide']:.2f}x / {fza['geomean_sp_hybrid_vs_opp_rank_no_citywide']:.2f}x** | {dva['geomean_sp_hybrid_vs_best_all10_no_citywide']:.2f}x / {dva['geomean_sp_hybrid_vs_opp_rank_no_citywide']:.2f}x |",
        f"| Worst-Case `Hybrid-v3` vs Best of All 10 | **{fza['min_sp_hybrid_vs_best_all10']:.2f}x** (`{fza['min_sp_hybrid_vs_best_all10_wid']}`) | {dva['min_sp_hybrid_vs_best_all10']:.2f}x (`{dva['min_sp_hybrid_vs_best_all10_wid']}`) |",
        f"| Workloads `Hybrid-v3 >= 0.95x` Best All-10 | **{fza['hybrid_ge_095_count']}/{n_wl}** | {dva['hybrid_ge_095_count']}/{n_wl} |",
        f"| Geomean `Pure-v3` 8T / 16T Parallel Speedup | **{fza['geomean_mt_pure_8t_sp']:.2f}x / {fza['geomean_mt_pure_16t_sp']:.2f}x** | {dva['geomean_mt_pure_8t_sp']:.2f}x / {dva['geomean_mt_pure_16t_sp']:.2f}x |",
        f"| Geomean `Hybrid-v3` 8T / 16T Parallel Speedup | **{fza['geomean_mt_hybrid_8t_sp']:.2f}x / {fza['geomean_mt_hybrid_16t_sp']:.2f}x** | {dva['geomean_mt_hybrid_8t_sp']:.2f}x / {dva['geomean_mt_hybrid_16t_sp']:.2f}x |",
        "",
        "## 4. Platform A (Xeon) Synthetic Scaling Grid (`cpp_v3_synth.json`)",
        "",
        (
            f"- Grid points: `{syn['grid_points']}` (`N` in `{syn['n_values']}`, `d_target` in `{syn['d_targets']}`), "
            f"1T baseline `+Gap-Split` clock timeouts: `{syn['baseline_clock_timeout_hits']}`, 1T 60M-edge CSR cap aborts: `{syn['baseline_csr_edge_cap_aborts']}` "
            f"(across all 1T/8T/16T baseline runs: `{syn['all_threads_clock_timeout_hits']}` clock timeouts "
            f"[`1T={syn['by_thread_timeout_abort']['1T']['timeouts']}, 8T={syn['by_thread_timeout_abort']['8T']['timeouts']}, 16T={syn['by_thread_timeout_abort']['16T']['timeouts']}`], "
            f"`{syn['all_threads_csr_edge_cap_aborts']}` CSR aborts "
            f"[`{syn['by_thread_timeout_abort']['1T']['aborts']}/{syn['by_thread_timeout_abort']['8T']['aborts']}/{syn['by_thread_timeout_abort']['16T']['aborts']}`]), "
            f"peak `Hybrid-v3` 1T speedup vs best non-aborted `+Gap-Split` (excluding 60M-edge CSR aborts; zero forged timeout penalty): **{syn['max_hybrid_1t_speedup_vs_best_gs']:.2f}x**."
        ),
        "",
        "## 5. Platform A (Xeon) Per-Workload FROZEN C++ Results (Programmatic Table)",
        "",
        "| Workload | Domain | Rows | Pure 1T (ms) | Hyb 1T (ms) | Hyb 8T (ms) | Hyb 16T (ms) | Best All-10 (ms) | Best-10 / Hyb |",
        "| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |",
    ]
    for wid in sorted(fz["workloads"].keys()):
        w = fz["workloads"][wid]
        lines.append(
            f"| `{wid}` | {w['domain']} | {w['total_rows']:,} | {w['pure_1t_ms']:.2f} | "
            f"{w['hybrid_1t_ms']:.2f} | {w['hybrid_8t_ms']:.2f} | {w['hybrid_16t_ms']:.2f} | "
            f"{w['best_all10_ms']:.2f} | {w['sp_hybrid_vs_best_all10']:.2f}x |"
        )
    lines.append("")
    ep = pb.get("stage2_64core", {})
    if ep:
        s64s = ep["scale64_summary"]
        gm_h = s64s["geomean_sp_hybrid_vs_best_mt_baseline"]
        syn10 = ep["synth_10m_summary"]
        b60w = ep["base60_workloads"]
        t7 = b60w["TLC-W7_1d_citywide"]
        b6 = b60w["BTS-W6_1mo_delayed15_citywide"]
        lines.extend([
            "## 6. Platform B (Dual AMD EPYC 9654) Independent Cross-Architecture & DuckDB Integration",
            "",
            "### 6.1 Stage 2: 64-Core Parallel Scaling, $10^7$-Row Invariance & 60s Baseline Torture",
            "",
            f"- **Hardware & Compiler**: `{ep['cpu_model']}` (`{ep['cpuset_allowed']}`, `gpus_allocated={ep['gpus_allocated']}`, `{ep['compiler']}`, `{ep['compile_flags']}`).",
            f"- **64-Core Parallel Scaling (`{ep['n_workloads']}` Heavy Frozen Workloads, Bit-Exact vs Platform A)**: Geomean `Hybrid-v3` vs best of 3 parallel `+GS` baselines: `1T={gm_h['1T']:.3f}x`, `4T={gm_h['4T']:.3f}x`, `8T={gm_h['8T']:.3f}x`, `16T={gm_h['16T']:.3f}x`, `32T={gm_h['32T']:.3f}x`, `64T={gm_h['64T']:.3f}x` (`64T/1T` parallel speedup: `Hybrid={s64s['geomean_parallel_scale_64t_vs_1t_hybrid']:.3f}x`, `Pure={s64s['geomean_parallel_scale_64t_vs_1t_pure']:.3f}x`).",
            f"- **$10^7$-Row Concurrency-Invariant Scaling (`synth_10m`, `{syn10['grid_points']}` grid points)**: At `N=10,000,000` (`d_target` spanning `{syn10['d_targets']}`), `Hybrid-v3` spans `{syn10['n10m_hybrid_1t_ms_range'][0]:.2f}–{syn10['n10m_hybrid_1t_ms_range'][1]:.2f} ms` (`1T`), `{syn10['n10m_hybrid_16t_ms_range'][0]:.2f}–{syn10['n10m_hybrid_16t_ms_range'][1]:.2f} ms` (`16T`), `{syn10['n10m_hybrid_64t_ms_range'][0]:.2f}–{syn10['n10m_hybrid_64t_ms_range'][1]:.2f} ms` (`64T`); `synth_10m` baseline clock timeouts=`{syn10['clock_timeout_hits']}`, 60M-edge CSR cap aborts=`{syn10['csr_edge_cap_aborts']}`.",
            f"- **60s-Timeout Baseline Torture (`base_timeout_ms={ep['base60_timeout_ms']:.0f}`)**: On `TLC-W7`, `1T` `FS+GS` (`>={t7['fs_wedge_gs_1t_eff_ms']:.1f} ms`, timeout=`{t7['fs_wedge_gs_1t_timeout']}`) and `Sweep+CSR` (`>={t7['sweep_csr_gs_1t_eff_ms']:.1f} ms`, timeout=`{t7['sweep_csr_gs_1t_timeout']}`) exceed 60s (`16T`: `{t7['fs_wedge_gs_16t_eff_ms']:.1f} ms` / `{t7['sweep_csr_gs_16t_eff_ms']:.1f} ms`) vs `Hybrid-v3` (`1T={t7['hybrid_1t_ms']:.2f} ms`, `16T={t7['hybrid_16t_ms']:.2f} ms`, `{t7['sp_hybrid_vs_best_16t_60s']:.2f}x` vs best `16T` baseline); on `BTS-W6`, `Hybrid-v3` achieves `1T={b6['hybrid_1t_ms']:.2f} ms`, `16T={b6['hybrid_16t_ms']:.2f} ms` (`{b6['sp_hybrid_vs_best_16t_60s']:.2f}x` vs best `16T` baseline).",
            "",
        ])
    if dk_fza:
        dk_meta = dk_fz.get("duckdb_meta", {})
        lines.extend([
            f"### 6.2 Step B-v3.1: DuckDB {dk_meta.get('duckdb_version', '2.0.1')} Native E2E & SQL Baselines ({dk_meta.get('hardware_platform', 'Platform B')})",
            "",
            "- **Protocol & Source Provenance**: 3-rep median/IQR for native DuckDB E2E & extension queries vs 1-rep for slow/timeout-bounded pure SQL baselines; raw Step B outputs bind identical 6-source SHA-256 digests (`src/` and `duckdb_ext/*`) and DEV-calibrated `cost_params` (independent per-node `/tmp` Linux compiles account for DEV vs FROZEN `binary_fingerprints` hashes, and `build_ext.sh --fetch-linux-lib` verifies cached tarball SHA-256 before reusing extracted `libduckdb.so`).",
            "",
            f"| Metric (Same-Platform Intra-EPYC DuckDB Comparison) | FROZEN ({n_wl} Workloads) | DEV ({n_wl} Workloads) |",
            "| :--- | :---: | :---: |",
            f"| DuckDB Native E2E Bit-Exact Workloads (vs Platform A hashes) | **{dk_fza['duckdb_bit_exact_workloads']}/{n_wl}** | {dk_dva['duckdb_bit_exact_workloads']}/{n_wl} |",
            f"| Geomean DuckDB E2E 8T vs Direct SQL 8T (15s-censored lower bound) | **{dk_fza['geomean_sp_duckdb_e2e_vs_direct_8t']:.2f}x** | {dk_dva['geomean_sp_duckdb_e2e_vs_direct_8t']:.2f}x |",
            f"| Geomean DuckDB E2E 8T vs Wedge SQL 8T (15s-censored lower bound) | **{dk_fza['geomean_sp_duckdb_e2e_vs_wedge_8t']:.2f}x** | {dk_dva['geomean_sp_duckdb_e2e_vs_wedge_8t']:.2f}x |",
            f"| Geomean DuckDB E2E 8T vs Best-of-5 SQL 8T (All {n_wl}, 15s-censored) | **{dk_fza['geomean_sp_duckdb_e2e_vs_best_sql_8t']:.2f}x** | {dk_dva['geomean_sp_duckdb_e2e_vs_best_sql_8t']:.2f}x |",
            f"| Geomean DuckDB E2E 8T vs Best SQL 8T (Uncensored >=1 SQL OK) | **{dk_fza['geomean_sp_duckdb_e2e_vs_best_sql_8t_uncensored']:.2f}x** ({dk_fza['uncensored_sql_8t_workloads']}/{n_wl}) | {dk_dva['geomean_sp_duckdb_e2e_vs_best_sql_8t_uncensored']:.2f}x ({dk_dva['uncensored_sql_8t_workloads']}/{n_wl}) |",
            f"| DuckDB SQL 8T Timeouts (`direct` / `wedge` / `wedge_opt` / `consolidated` / `timebin`) | `{dk_fza['duckdb_sql_timeouts']['direct_8t']}` / `{dk_fza['duckdb_sql_timeouts']['wedge_8t']}` / `{dk_fza['duckdb_sql_timeouts']['wedge_opt_8t']}` / `{dk_fza['duckdb_sql_timeouts']['consolidated_8t']}` / `{dk_fza['duckdb_sql_timeouts']['timebin_8t']}` | `{dk_dva['duckdb_sql_timeouts']['direct_8t']}` / `{dk_dva['duckdb_sql_timeouts']['wedge_8t']}` / `{dk_dva['duckdb_sql_timeouts']['wedge_opt_8t']}` / `{dk_dva['duckdb_sql_timeouts']['consolidated_8t']}` / `{dk_dva['duckdb_sql_timeouts']['timebin_8t']}` |",
            "",
            "| Workload (FROZEN, Platform B DuckDB) | DuckDB E2E 8T (ms) | Ext Parquet 8T (ms) | Proj-C4 8T (ms) | Direct SQL 8T (ms) | Best SQL 8T (ms) | Best SQL / E2E 8T |",
            "| :--- | ---: | ---: | ---: | ---: | ---: | ---: |",
        ])
        for wid in sorted(dk_fz["workloads"].keys()):
            dw = dk_fz["workloads"][wid]
            d8_lbl = f">{dw['duckdb_direct_8t_ms']:.1f}" if dw["duckdb_direct_8t_status"] == "TIMEOUT" else f"{dw['duckdb_direct_8t_ms']:.2f}"
            best8_lbl = f">{dw['duckdb_best_sql_8t_ms']:.1f}" if dw.get("duckdb_best_sql_8t_all_timeout") else f"{dw['duckdb_best_sql_8t_ms']:.2f}"
            sp8_lbl = f">{dw['sp_duckdb_e2e_vs_best_sql_8t']:.2f}x" if dw.get("duckdb_best_sql_8t_all_timeout") else f"{dw['sp_duckdb_e2e_vs_best_sql_8t']:.2f}x"
            lines.append(
                f"| `{wid}` | {dw['duckdb_e2e_8t_ms']:.2f} | {dw['duckdb_ext_pq_8t_ms']:.2f} | "
                f"{dw['duckdb_ext_pq_proj_c4_8t_ms']:.2f} | {d8_lbl} | {best8_lbl} | {sp8_lbl} |"
            )
        lines.append("")
    pa_ad = summary.get("platform_a_xeon", {}).get("step_c_addons_1t", {})
    pb_ad = pb.get("step_c_addons", {})
    if pb_ad:
        bio_s = pb_ad["e_add4_encode_bio_cases"]
        lines.extend([
            "### 6.3 Step C-v3.1: Addon Experiments (`E-Add1..E-Add5`, Strictly Platform-Tagged)",
            "",
            f"- **Platform A (`{pa_ad.get('hardware_platform', 'Xeon 1T')}`)**: `E-Add1` 1T VmHWM/timing across `{pa_ad.get('e_add1_engine_entries_tested', 0)}` entries (`{pa_ad.get('e_add1_timed_out_entries', 0)}` baseline runs timed out at cap with partial RSS flagged `TIMEOUT`, 4 representative workloads x 5 engines, `perf_supported={pa_ad.get('e_add1_perf_supported')}`, `perf_event_paranoid={pa_ad.get('e_add1_perf_event_paranoid')}`, zero hardware PMU/LLC counter claims) + `E-Add4` DuckDB EXPLAIN/ANALYZE across `{pa_ad.get('e_add4_duckdb_explain_workloads', 0)}` workloads (both `cpu_hygiene_pre` and `cpu_hygiene_post` verified `>=95%` idle) + `E-Add5` external real-system baselines (`{pa_ad.get('e_add5_workloads', 0)}` workloads: Bouros `optFS`, Tziavelis/FAQ-AI exact factorized, PostgreSQL `int4range`+GiST, counts=`{pa_ad.get('e_add5_counts', {})}`).",
            f"- **Platform B (`{pb_ad.get('hardware_platform', 'EPYC 16T')}`)**: `E-Add1` `perf_supported={pb_ad.get('e_add1_perf_supported')}` (no hardware LLC counter claims), `E-Add2` component waterfall (`{pb_ad.get('e_add2_waterfall_workloads')}/{n_wl}`), `E-Add3` 5-semiring dissection (`{pb_ad.get('e_add3_semirings_workloads')}/{n_wl}`) & 13-Ring + 5-Tropical multi-patterns (`{pb_ad.get('e_add3_ring_patterns_workloads')}/{n_wl}` workloads; `{pb_ad.get('e_add3_tropical_dfs_completed')}/{pb_ad.get('e_add3_tropical_total_pairs')}` `StaticMaxEndIndex+DFS` parity pairs completed, `{pb_ad.get('e_add3_tropical_dfs_timeouts')}` timed out at 2.0s; `r5` ENCODE uses 5 independent BED tracks and 6-role `r6` uses full-file duration sextiles), `E-Add4` SQLite `{pb_ad.get('e_add4_sqlite3_version')}` (`{pb_ad.get('e_add4_sqlite3_ok_runs')}` bit-exact OK / `{pb_ad.get('e_add4_sqlite3_timeout_runs')}` timeout across {n_wl} workloads x 4 SQL variants), DuckDB 2x2 thread grid (`{pb_ad.get('e_add4_duckdb_2x2_workloads', 0)}` workloads), quantization (`{pb_ad.get('e_add4_quant_scan_rows')}` rows), Zipf skew (`Max-Group Share %`, `{pb_ad.get('e_add4_zipf_scan_rows')}` levels), stress tiers (`{pb_ad.get('e_add4_stress_tiers')}`), artifact sensitivity (`{pb_ad.get('e_add4_artifact_check_rows')}` rows), and hardware-independent ENCODE_K562 structural interval-overlap & non-Helly C4 cascade counts (structural overlap only, non-causal; DEV `C4={bio_s['dev_total_c4']}` / `NonHelly={bio_s['dev_non_helly_c4']}`; FROZEN `C4={bio_s['frozen_total_c4']}` / `NonHelly={bio_s['frozen_non_helly_c4']}`).",
            "- **Archive Schema Scope (Original EPYC Step C Runs Preserved)**: Frozen `e_add4_duckdb_explain_and_sqlite.json` (single `cpu_hygiene_snapshot`, EPYC 16-core run) and `e_add4_zipf_scan.json` (`top1_share_pct` field key) preserve immutable original EPYC outputs bound to frozen `src/engine_v3.hpp` and `src/bench_v3.cpp` SHA-256 digests, whereas current repository scripts (`run_duckdb_explain_and_sqlite.py` enforcing `WHERE s < e AND w IS NOT NULL`, fail-closed parity and dual pre/post hygiene timestamps; `addon_bench` emitting `max_group_share_pct` alongside `top1_share_pct`) also emit and verify the extended schema.",
            "",
        ])
    return "\n".join(lines)


def write_outputs(out_dir: Path, summary: dict, tsv_rows: list[dict], report_md: str) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "SUMMARY.json").write_text(
        json.dumps(summary, indent=2, sort_keys=True, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    fieldnames = list(tsv_rows[0].keys())
    with (out_dir / "results.tsv").open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames, delimiter="\t", lineterminator="\n")
        writer.writeheader()
        writer.writerows(tsv_rows)
    (out_dir / "REPORT.md").write_text(report_md, encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(V3_DEFAULT_ROOT))
    ap.add_argument("--out-dir", default="")
    ap.add_argument("--check-skeleton", action="store_true")
    args = ap.parse_args()

    root = Path(args.root).resolve()
    missing = check_required_inputs(root)
    if args.check_skeleton:
        print(json.dumps({
            "script": "build_deliverables_v3.py",
            "mode": "-OB" if not __debug__ else "-B",
            "status": "SKELETON_FAIL_CLOSED_READY",
            "missing_worker_inputs": missing,
        }, indent=2))
        return 0

    if missing:
        fail(
            "Cannot build CyclicFAQ-v3 deliverables while worker artifacts are missing: "
            + ", ".join(missing)
        )

    cal_raw = load_strict_json(root / "raw_data" / "dev_calibration.json")
    grid = cal_raw.get("dev_calibration_grid", [])
    if not grid:
        fail("Empty dev_calibration_grid")

    upper_log = parse_theory_log(root / "upper_verification.log")
    lower_log = parse_theory_log(root / "lower_verification.log")
    synth_raw = load_strict_json(root / "raw_data" / "cpp_v3_synth.json")
    yao_hyg = load_strict_json(root / "raw_data" / "check_cpu_hygiene_yao.json")
    l2_yao = load_strict_json(root / "raw_data" / "cpp_l2_on_yao_frozen.json")

    yao_numa = int(yao_hyg["numa_node"])
    yao_cpu_brand = str(yao_hyg["cpu_brand"])
    yao_hw = str(yao_hyg.get("hardware_platform", f"{yao_cpu_brand} (16 pinned NUMA-{yao_numa} physical cores)"))
    fz_obj, fz_duck, fz_rows = build_split_summary(root, "frozen", cal_raw, yao_numa, yao_hw)
    dv_obj, dv_duck, dv_rows = build_split_summary(root, "dev", cal_raw, yao_numa, yao_hw)
    pa_addons, pb_addons = summarize_exp_addons(root, fz_obj["workloads"], dv_obj["workloads"])

    l2_w = l2_yao.get("workloads", {})
    l2_parity_ok = 0
    for wid, lw in l2_w.items():
        if wid in fz_obj["workloads"]:
            fw = fz_obj["workloads"][wid]
            if str(lw.get("total_c4")) == str(fw["total_c4"]) and str(lw.get("c4_hash")) == str(fw["c4_hash"]):
                l2_parity_ok += 1

    eng_sha = sha256_file(root / "src" / "engine_v3.hpp") if (root / "src" / "engine_v3.hpp").is_file() else ""
    bench_sha = sha256_file(root / "src" / "bench_v3.cpp") if (root / "src" / "bench_v3.cpp").is_file() else ""

    summary = {
        "project": "CyclicFAQ-v3",
        "source_provenance": {
            "engine_v3_hpp_sha256": eng_sha,
            "bench_v3_cpp_sha256": bench_sha,
        },
        "hardware_isolation_policy": f"Platform A ({yao_cpu_brand} Step A) and Platform B (Dual AMD EPYC 9654 Stage2/StepB/StepC) metrics are strictly separated with zero cross-platform speedup mixing.",
        "benchmark_host": {
            "hardware_platform": yao_hw,
            "cpu_brand": yao_cpu_brand,
            "numa_node": yao_numa,
            "num_cores": int(yao_hyg["num_cores"]),
            "min_selected_idle_pct": ensure_finite(yao_hyg["min_selected_idle_pct"], "yao_idle"),
            "clean_for_timed_benchmarks": bool(yao_hyg["clean_for_timed_benchmarks"]),
        },
        "l2_on_yao_parity": {
            "shared_workloads": len(l2_w),
            "bit_exact_matches": l2_parity_ok,
        },
        "calibration": {
            "selected_n_min": int(cal_raw["selected_n_min"]),
            "selected_c_wedge": round(ensure_finite(cal_raw["selected_c_wedge"], "selected_c_wedge"), 4),
            "selected_c_opp": round(ensure_finite(cal_raw["selected_c_opp"], "selected_c_opp"), 4),
            "selected_c_pure": round(ensure_finite(cal_raw["selected_c_pure"], "selected_c_pure"), 4),
            "grid": grid,
        },
        "theory": {
            "upper": upper_log,
            "lower": lower_log,
        },
        "synth_scaling": summarize_synth(synth_raw),
        "platform_a_xeon": {
            "hardware_platform": yao_hw,
            "step_c_addons_1t": pa_addons,
        },
        "platform_b_epyc": {
            "hardware_platform": "Dual AMD EPYC 9654 (0-GPU pinned cpuset)",
            "stage2_64core": summarize_epyc_independent(root, fz_obj["workloads"]),
            "step_b_duckdb": {
                "frozen": fz_duck,
                "dev": dv_duck,
            },
            "step_c_addons": pb_addons,
        },
        "splits": {
            "frozen": fz_obj,
            "dev": dv_obj,
        },
    }

    out_dir = Path(args.out_dir).resolve() if args.out_dir else root
    report_md = render_report(summary)
    write_outputs(out_dir, summary, fz_rows + dv_rows, report_md)
    print(f"[BUILD_V3 OK] Wrote SUMMARY.json, results.tsv ({len(fz_rows) + len(dv_rows)} rows), REPORT.md to {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
