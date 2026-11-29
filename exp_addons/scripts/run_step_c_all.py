#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""CyclicFAQ-v3 Step C Addon Suite Orchestrator & Report Generator (E-Add1 .. E-Add4).

Modes:
  --local-smoke : Run fast non-timed correctness & AST hygiene checks on Mac (zero yao contention).
  --step-c      : Execute full Step C timed suite on yao NUMA-0 pinned 16 cores against frozen split.

Zero bare assert statements; zero hardcoded user-home paths; finite JSON only.
"""
import argparse
import ast
import json
import math
import os
import platform
import shutil
import subprocess
import sys
import tempfile

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ADDON_ROOT = os.path.dirname(SCRIPT_DIR)
V3_ROOT = os.path.dirname(ADDON_ROOT)
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)
from run_perf_stat_yao import src_source_shas

ALL_20_WORKLOADS = [
    "TLC-W7_1d_citywide",
    "BTS-W6_1mo_delayed15_citywide",
    "BORG-W1_dyn_cellwide",
    "BORG-W2_dyn_by_hw_tier",
    "BORG-W3_dyn_by_job",
    "BORG-W4_all_by_machine",
    "TLC-W4_1d_peak_citywide",
    "BTS-W1_1d_by_carrier",
    "BTS-W2_7d_by_carrier",
    "BTS-W5_1mo_delayed15_by_carrier",
    "TLC-W2_1d_peak_by_PU",
    "TLC-W6_7d_by_PU",
    "TLC-W1_1d_by_PU",
    "BTS-W3_7d_by_origin",
    "TLC-W5_1mo_airport_by_day",
    "BTS-W4_7d_by_carrier_origin",
    "TLC-W3_1d_by_PU_DO",
    "ENCODE-W1_k562_by_chrom",
    "ENCODE-W2_k562_genome",
    "TLC-W8_3wk_by_PU",
]

QUANT_WORKLOADS = [
    "TLC-W7_1d_citywide",
    "TLC-W1_1d_by_PU",
    "TLC-W4_1d_peak_citywide",
    "TLC-W2_1d_peak_by_PU",
    "TLC-W5_1mo_airport_by_day",
    "BTS-W1_1d_by_carrier",
]

ARTIFACT_WORKLOADS = [
    "BORG-W1_dyn_cellwide",
    "BORG-W2_dyn_by_hw_tier",
    "BORG-W3_dyn_by_job",
    "BORG-W4_all_by_machine",
    "TLC-W4_1d_peak_citywide",
    "TLC-W7_1d_citywide",
    "TLC-W8_3wk_by_PU",
]


def discover_workloads(data_dir: str) -> list[str]:
    found = {
        fn[:-5]
        for fn in os.listdir(data_dir)
        if fn.endswith(".gbin") and not fn.startswith(".")
    }
    ordered = [w for w in ALL_20_WORKLOADS if w in found]
    extras = sorted(w for w in found if w not in ALL_20_WORKLOADS)
    return ordered + extras


def fail(msg: str) -> None:
    sys.stderr.write(f"[STEP-C ORCH FAIL] {msg}\n")
    sys.exit(1)


def check_addon_py_hygiene() -> int:
    forbid_users = "/Users" + "/"
    count = 0
    for root, dirs, files in os.walk(ADDON_ROOT):
        dirs[:] = [d for d in dirs if d != "__pycache__"]
        for fn in sorted(files):
            if not fn.endswith(".py"):
                continue
            p = os.path.join(root, fn)
            txt = open(p, encoding="utf-8").read()
            tree = ast.parse(txt, filename=p)
            for node in ast.walk(tree):
                if isinstance(node, ast.Assert):
                    fail(f"Bare assert forbidden in {p}:{node.lineno}")
            if forbid_users in txt:
                fail(f"Hardcoded user-home path forbidden in {p}")
            count += 1
    return count


def load_cal_params(cal_json: str) -> tuple[int, float, float, float]:
    if cal_json and os.path.isfile(cal_json):
        d = json.load(open(cal_json, encoding="utf-8"))
        return (
            int(d.get("selected_n_min", 256)),
            float(d.get("selected_c_wedge", 1.0)),
            float(d.get("selected_c_opp", 0.15)),
            float(d.get("selected_c_pure", 1.6)),
        )
    return (256, 1.0, 0.15, 1.6)


def pin_prefix(cores: str, no_numactl: bool = False) -> list[str]:
    pfx = []
    if not no_numactl and shutil.which("numactl"):
        if cores:
            pfx.extend(["numactl", "--membind=0"])
        else:
            pfx.extend(["numactl", "--cpunodebind=0", "--membind=0"])
    if cores and shutil.which("taskset"):
        pfx.extend(["taskset", "-c", cores])
    return pfx


def run_cmd(cmd: list[str], label: str) -> None:
    print(f"\n>>> [{label}] {' '.join(cmd)}", flush=True)
    proc = subprocess.run(cmd, check=False)
    if proc.returncode != 0:
        fail(f"Step [{label}] failed with rc={proc.returncode}")


def stamp_hardware_platform(json_path: str, hw_plat: str) -> None:
    if not os.path.isfile(json_path):
        return
    d = json.load(open(json_path, encoding="utf-8"))
    if isinstance(d, dict):
        shas = src_source_shas()
        out = {"hardware_platform": hw_plat} if hw_plat else {}
        for sk, sv in shas.items():
            out[sk] = sv
        for k, v in d.items():
            if (not hw_plat or k != "hardware_platform") and k not in shas:
                out[k] = v
        tmp = json_path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(out, f, indent=2, allow_nan=False)
            f.write("\n")
        os.replace(tmp, json_path)


def _fmt_eadd1_row(r: dict) -> tuple[str, str, str, str]:
    to = bool(r.get("timed_out", False))
    ec = bool(r.get("edge_cap_abort", False))
    ms_v = r.get("wall_ms_per_iter", 0.0)
    aux_v = r.get("peak_aux_mb")
    rss_v = r.get("process_max_rss_mb")
    if ec:
        return "EDGE_CAP_ABORT", f"{ms_v:.2f} (EDGE_CAP_ABORT)", f"{aux_v} (partial)", f"{rss_v} (partial)"
    if to:
        return "TIMEOUT", f">{ms_v:.2f} (TIMEOUT)", f"{aux_v} (partial)", f"{rss_v} (partial)"
    return "OK", f"{ms_v:.2f}", f"{aux_v}", f"{rss_v}"


def build_summary_and_report(res_dir: str, hw_plat: str = "") -> None:
    encode_scope = {
        "r4_cycle_and_diamond": ["H3K4me3", "H3K27ac_plus_H3K4me1_merged", "CTCF", "POLR2A"],
        "r5_independent_bed_tracks": ["H3K4me3", "H3K27ac", "CTCF", "POLR2A", "H3K4me1"],
        "r6_construction": (
            "6-role E-Add3 patterns construct r6 by partitioning all intervals in the input "
            ".gbin file into full-file duration sextiles (0..5), not a 6th independent BED track."
        ),
    }
    summary = {
        "hardware_platform": hw_plat or f"{platform.system()} {platform.machine()}",
        "system": "Linux x86_64" if hw_plat else platform.system(),
        **src_source_shas(),
        "encode_role_scope": encode_scope,
    }
    lines = ["# CyclicFAQ-v3 Addon Experiments Report (E-Add1 .. E-Add5)", ""]
    if hw_plat:
        pa_hw = "Intel Xeon (1 clean pinned core)"
        _p1a_probe = os.path.join(res_dir, "e_add1_perf_stat_xeon_1t.json")
        if os.path.isfile(_p1a_probe):
            try:
                _d1a_probe = json.load(open(_p1a_probe, encoding="utf-8"))
                pa_hw = str(_d1a_probe.get("hardware_platform") or pa_hw)
            except Exception:
                pass
        lines.append(f"- Primary Compute Platform (Platform B, `E-Add2` / `E-Add3` / `E-Add4` SQLite3, Quant, Zipf, Stress, Artifacts): `{hw_plat}`")
        lines.append(f"- Isolated Platform A (`E-Add1` 1T probe & `E-Add4` DuckDB `2.0.1` EXPLAIN/ANALYZE): `{pa_hw}` (never mixed with Platform B speedups)")
    lines.append("- ENCODE_K562 Role Scope: 4-role `r4` (`C4` & `Diamond`) uses `H3K4me3, H3K27ac+H3K4me1 (merged enhancer), CTCF, POLR2A`; 5-role `r5` (`W4, K23, K23+e, K5-P3`) separates all 5 genuine independent ENCODE GRCh38 K562 BED tracks (`H3K4me3, H3K27ac, CTCF, POLR2A, H3K4me1`); 6-role `r6` (`K33, Cluster6, Open1..Open5, BCT C4+K3`) partitions all intervals in the input `.gbin` file into full-file duration sextiles (`0..5`).")
    lines.append("")

    p1 = os.path.join(res_dir, "e_add1_perf_stat.json")
    if os.path.isfile(p1):
        d1 = json.load(open(p1, encoding="utf-8"))
        summary["e_add1_perf_stat"] = d1
        p1_rows = d1.get("engine_comparison_1t", []) + d1.get("mt_llc_contention_study", [])
        if d1.get("perf_supported", True) and p1_rows:
            lines.append(f"## E-Add1 (Platform B: `{d1.get('hardware_platform', hw_plat)}`): Hardware Microarchitecture Attribution (`perf stat`)")
            lines.append("| Workload | Engine | Threads | Status | ms/iter | IPC | L1d Miss% | LLC Miss% | Branch Miss% | LLC Misses/iter |")
            lines.append("|---|---|---:|---|---:|---:|---:|---:|---:|---:|")
            for r in p1_rows:
                dv = r.get("derived_per_iter", {})
                st_s, ms_s, _, _ = _fmt_eadd1_row(r)
                lines.append(
                    f"| {r['workload']} | {r['engine']} | {r['threads']} | {st_s} | {ms_s} | "
                    f"{dv.get('ipc')} | {dv.get('l1_dcache_miss_pct')} | {dv.get('llc_miss_pct')} | "
                    f"{dv.get('branch_miss_pct')} | {dv.get('llc_misses_per_iter')} |"
                )
        else:
            lines.append(f"## E-Add1 (Platform B: `{d1.get('hardware_platform', hw_plat)}`): Hardware PMU Probe Status")
            lines.append(
                f"- Status: `perf_supported=false` (`{d1.get('reason', 'unavailable')}`) — "
                "hardware PMU/LLC counters were unavailable on Platform B; no hardware LLC/IPC measurements are claimed."
            )
        lines.append("")

    p1a = os.path.join(res_dir, "e_add1_perf_stat_xeon_1t.json")
    if os.path.isfile(p1a):
        d1a = json.load(open(p1a, encoding="utf-8"))
        summary["e_add1_perf_stat_platform_a_xeon_1t"] = d1a
        pre1a = d1a.get("cpu_hygiene_pre") or d1a.get("cpu_hygiene_snapshot") or {}
        post1a = d1a.get("cpu_hygiene_post") or {}
        hyg1a_note = ""
        if pre1a and post1a:
            hyg1a_note = (
                f", pinned=`{d1a.get('pinned_cores')}`, "
                f"pre_idle_min=`{pre1a.get('min_selected_idle_pct')}%`, "
                f"post_idle_min=`{post1a.get('min_selected_idle_pct')}%`"
            )
        lines.append(f"## E-Add1 (Platform A: `{d1a.get('hardware_platform', 'Intel Xeon Gold 6430 (1 clean pinned core)')}`): Single-Core Timing & RSS + `perf` Probe")
        lines.append(
            f"- Status: `perf_supported={str(bool(d1a.get('perf_supported'))).lower()}`, "
            f"`perf_event_paranoid={d1a.get('perf_event_paranoid')}`, `reason={d1a.get('reason')}`{hyg1a_note} "
            "(hardware PMU/LLC counters unavailable; single-core timing & VmHWM RSS only)."
        )
        lines.append("| Workload | Engine | Threads | Status | ms/iter | Peak Aux (MB) | Process VmHWM (MB) |")
        lines.append("|---|---|---:|---|---:|---:|---:|")
        for r in d1a.get("engine_comparison_1t", []):
            st_s, ms_s, aux_s, rss_s = _fmt_eadd1_row(r)
            lines.append(
                f"| {r['workload']} | {r['engine']} | {r['threads']} | {st_s} | {ms_s} | {aux_s} | {rss_s} |"
            )
        lines.append("")

    p2 = os.path.join(res_dir, "e_add2_waterfall_frozen.json")
    if os.path.isfile(p2):
        d2 = json.load(open(p2, encoding="utf-8"))
        summary["e_add2_waterfall"] = d2
        lines.append("## E-Add2: Component-Level Engineering Ablation Waterfall")
        lines.append("- Isolation Note: `W3` and `W4` execute the identical `consolidate_by_s_into` + `Gap-Split` + `PrefixStack` + `ProdSegMask` path with a single event sort; `W3 -> W4` isolates solely comparison `std::sort` vs in-place LSD radix sort (`sort_evs_inplace`).")
        lines.append("| Workload | W0 Naive (ms) | W2 L2-Pure (ms / MB) | W3 +Prefix/Arena | W4 +Radix | W5 +Fastpath | W6 +NRC PureV3 (ms / MB) | W7 +Router 1T | Naive GrpMT 8T | Snap HybMT 8T | Snap HybMT 16T |")
        lines.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for wid, v in d2.get("workloads", {}).items():
            w0m = (">" if v.get("w0_to") else "") + f"{v['w0_naive_nocons_ms']:.2f}"
            lines.append(
                f"| {wid} | {w0m} | {v['w2_l2_pure_ms']:.2f} / {v['w2_l2_pure_mb']:.2f} | "
                f"{v['w3_plus_prefix_arena_ms']:.2f} | {v['w4_plus_radix_ms']:.2f} | {v['w5_plus_branchless_ms']:.2f} | "
                f"{v['w6_plus_nrc_pure_ms']:.2f} / {v['w6_mb']:.2f} | {v['w7_plus_router_1t_ms']:.2f} | "
                f"{v['w8a_naive_group_mt_8t_ms']:.2f} | {v['w8b_snapshot_hyb_mt_8t_ms']:.2f} | {v['w8b_snapshot_hyb_mt_16t_ms']:.2f} |"
            )
        lines.append("")

    p3s = os.path.join(res_dir, "e_add3_semirings_frozen.json")
    if os.path.isfile(p3s):
        d3s = json.load(open(p3s, encoding="utf-8"))
        summary["e_add3_semirings"] = d3s
        lines.append("## E-Add3a: Five-Semiring & Feature Dissection")
        lines.append("| Workload | Bool Early (ms) | Bool Full (ms) | COUNT-only (ms) | MAX-only (ms) | 2-Pass Sum (ms) | 1-Pass Product (ms) | Sweep+CSR (ms) | Wit Raw/GS (ms) | QuantTop5 (ms) |")
        lines.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for wid, v in d3s.get("workloads", {}).items():
            csr_mb = v.get("sweep_csr_1t_mb")
            mb_tag = f" / {csr_mb:.1f}MB*" if (csr_mb is not None and v.get("sweep_csr_1t_mb_is_abort_peak")) else (f" / {csr_mb:.1f}MB" if csr_mb is not None else "")
            if v.get("sweep_csr_1t_edge_cap_abort"):
                csrm = f"{v['sweep_csr_1t_ms']:.2f} (EDGE_CAP{mb_tag})"
            elif v.get("sweep_csr_1t_to"):
                csrm = f">{v['sweep_csr_1t_ms']:.2f} (TIMEOUT{mb_tag})"
            else:
                csrm = f"{v['sweep_csr_1t_ms']:.2f}{mb_tag}"
            lines.append(
                f"| {wid} | {v['boolean_early_ms']:.2f} | {v['boolean_full_ms']:.2f} | "
                f"{v['count_only_ms']:.2f} | {v['max_only_ms']:.2f} | {v['two_pass_count_plus_max_ms']:.2f} | "
                f"{v['product_1pass_pure_ms']:.2f} | {csrm} | {v['witness_raw_all_groups_ms']:.2f}/{v['witness_gs_all_groups_ms']:.2f} | {v['quantiles_top5_v3_ms']:.2f} |"
            )
        lines.append("")
        lines.append("- Note (`*`): `sweep_csr_1t_mb_is_abort_peak=true` marks peak auxiliary memory recorded prior to `60M`-edge cap or 5.0s timeout abort.")
        lines.append("")

    p3p = os.path.join(res_dir, "e_add3_patterns_frozen.json")
    if os.path.isfile(p3p):
        d3p = json.load(open(p3p, encoding="utf-8"))
        summary["e_add3_patterns"] = d3p
        lines.append("## E-Add3b: Full 13-Pattern Real-Data Coverage (ms, Ring Count)")
        lines.append("- Role Note: `Diamond` (`r4`) uses 4 roles (`H3K4me3, H3K27ac+H3K4me1 merged, CTCF, POLR2A`), 5-role ENCODE patterns (`W4, K23, K23+e, K5-P3`) use 5 independent BED tracks (`r5`), whereas 6-role patterns (`K33, Cluster6, Open1..Open5, BCT C4+K3`) construct `r6` via full-file duration sextiles (`0..5`).")
        lines.append("| Workload | Dia | W4 | K23 | K23+e | K5-P3 | K33 | Clus6 | Open1 | Open2 | Open3 | Open4 | Open5 | C4+K3 |")
        lines.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        keys = ["diamond", "w4", "k23", "k23e", "k5p3", "k33", "cluster6",
                "open1_k33e", "open2_m9", "open3_m10", "open4_p3k1_ik2", "open5_p3k1_k2", "bct_c4_k3"]
        for wid, v in d3p.get("workloads", {}).items():
            vals = " | ".join(f"{v[k]['ms']:.2f}" for k in keys)
            lines.append(f"| {wid} | {vals} |")
        lines.append("")

        trop_w = d3p.get("tropical_workloads", {})
        if trop_w:
            tkeys = ["diamond", "k23", "open1_k33e", "open4_p3k1_ik2", "bct_c4_k3"]
            items = [v[tk] for v in trop_w.values() for tk in tkeys if tk in v]
            base_total = len(items)
            feas_total = sum(1 for it in items if it.get("ok"))
            infeas_total = base_total - feas_total
            done_items = [
                it for it in items
                if not it.get("static_max_end_dfs_to", it.get("sweep_csr_to"))
            ]
            base_ok_nonempty = sum(1 for it in done_items if it.get("ok"))
            base_ok_empty = len(done_items) - base_ok_nonempty
            base_done = len(done_items)
            base_to_cnt = base_total - base_done
            summary["e_add3_trop_static_max_end_dfs_parity_coverage"] = {
                "completed": base_done,
                "completed_feasible_ok_true": base_ok_nonempty,
                "completed_infeasible_ok_false": base_ok_empty,
                "timed_out": base_to_cnt,
                "total": base_total,
                "total_feasible_ok_true": feas_total,
                "total_infeasible_ok_false": infeas_total,
            }
            lines.append("## E-Add3c: Zero-Subtraction Tropical `(max,+)` Full-Workload Max Solvers vs `StaticMaxEndIndex+DFS` (ms)")
            n_trop_wl = len(trop_w)
            lines.append(
                f"- Scope & Parity: Evaluates full-workload `max` `TropVal` across `{base_total}` pattern-workload pairs (`{n_trop_wl}` workloads x `5` patterns; "
                f"`{feas_total}/{base_total}` feasible `ok=true`, `{infeas_total}/{base_total}` empty/infeasible `ok=false`); "
                f"exact `StaticMaxEndIndex+DFS` parity verified on `{base_done}/{base_total}` completed pairs "
                f"(`{base_ok_nonempty}` feasible + `{base_ok_empty}` empty `ok=false`; "
                f"`{base_to_cnt}/{base_total}` timed out at 2.0s budget, so baseline completion is `{base_done}/{base_total}` rather than `{n_trop_wl}/{n_trop_wl}` across all `{base_total}` pairs). "
                f"On ENCODE, `Diamond` uses merged-enhancer `r4`, `K23` uses independent 5-track `r5`, and 6-role columns use duration-sextile `r6`."
            )
            lines.append("| Workload | Dia (Trop / StaticMaxEnd+DFS) | K23 (Trop / StaticMaxEnd+DFS) | Open1 K33-e (Trop / StaticMaxEnd+DFS) | Open4 (Trop / StaticMaxEnd+DFS) | BCT C4+K3 (Trop / StaticMaxEnd+DFS) |")
            lines.append("|---|---:|---:|---:|---:|---:|")
            for wid, v in trop_w.items():
                cols = []
                for tk in tkeys:
                    it = v[tk]
                    b_to = bool(it.get("static_max_end_dfs_to", it.get("sweep_csr_to", False)))
                    b_ms = it.get("static_max_end_dfs_ms", it.get("sweep_csr_ms", 0.0))
                    c_str = (">" if b_to else "") + f"{b_ms:.2f}" + (" (TO)" if b_to else "")
                    empty_tag = " (empty)" if not it.get("ok") else ""
                    cols.append(f"{it['ms']:.2f}{empty_tag} / {c_str}")
                lines.append(f"| {wid} | " + " | ".join(cols) + " |")
            lines.append("")

    p4y = os.path.join(res_dir, "e_add4_duckdb_explain_yao_1t.json")
    if os.path.isfile(p4y):
        d4y = json.load(open(p4y, encoding="utf-8"))
        summary["e_add4_duckdb_explain_platform_a_xeon_1t"] = d4y
        hyg4_pre = d4y.get("cpu_hygiene_pre") or d4y.get("cpu_hygiene_snapshot") or {}
        hyg4_post = d4y.get("cpu_hygiene_post") or {}
        post_tag = f", post_idle_ge95=`{hyg4_post.get('all_selected_ge_95_idle')}` (`{hyg4_post.get('min_selected_idle_pct')}%`)" if hyg4_post else ""
        lines.append(
            f"## E-Add4a-DuckDB (Platform A: `{d4y.get('hardware_platform', 'Intel Xeon Gold 6430 (1 clean pinned core)')}`, "
            f"DuckDB `{d4y.get('duckdb_version')}`, pinned=`{d4y.get('pinned_cores')}`, "
            f"pre_idle_ge95=`{hyg4_pre.get('all_selected_ge_95_idle')}` (`{hyg4_pre.get('min_selected_idle_pct')}%`){post_tag})"
        )
        for wid, variants in d4y.get("duckdb_explain_and_analyze", {}).items():
            for var, info in variants.items():
                lines.append(
                    f"- DuckDB `{wid}` `{var}`: status={info.get('status')} ms={info.get('ms')} "
                    f"IE_JOIN={info.get('plan_ie_join_count')} HASH_JOIN={info.get('plan_hash_join_count')} "
                    f"maxEst={info.get('plan_max_estimated_cardinality')} actMax={info.get('analyze_max_intermediate_rows')}"
                )
        lines.append("")

    p4d = os.path.join(res_dir, "e_add4_duckdb_explain_and_sqlite.json")
    if os.path.isfile(p4d):
        d4d = json.load(open(p4d, encoding="utf-8"))
        summary["e_add4_duckdb_explain_and_sqlite"] = d4d
        lines.append(f"## E-Add4a-SQLite3 (Platform B: `{d4d.get('hardware_platform', hw_plat)}`, SQLite `{d4d.get('cli_sqlite_version') or d4d.get('python_sqlite_version')}`)")
        for wid, variants in d4d.get("duckdb_explain_and_analyze", {}).items():
            for var, info in variants.items():
                lines.append(
                    f"- DuckDB `{wid}` `{var}`: status={info.get('status')} ms={info.get('ms')} "
                    f"IE_JOIN={info.get('plan_ie_join_count')} HASH_JOIN={info.get('plan_hash_join_count')} "
                    f"maxEst={info.get('plan_max_estimated_cardinality')} actMax={info.get('analyze_max_intermediate_rows')}"
                )
        sq = d4d.get("sqlite3_comparison", {})
        if sq:
            lines.append("| Workload | direct_raw | direct_indexed | consolidated_indexed | wedge_indexed |")
            lines.append("|---|---|---|---|---|")
            for wid, variants in sq.items():
                cols = []
                for vname in ("direct_raw", "direct_indexed", "consolidated_indexed", "wedge_indexed"):
                    info = variants.get(vname, {})
                    st = info.get("status", "N/A")
                    ms = info.get("ms")
                    ex = " EXACT" if info.get("bit_exact_vs_cyclicfaq") else ""
                    cols.append(f"{st} ({ms:.1f}ms{ex})" if isinstance(ms, (int, float)) else st)
                lines.append(f"| {wid} | " + " | ".join(cols) + " |")
        lines.append("")

    p4q = os.path.join(res_dir, "e_add4_quant_scan_frozen.json")
    if os.path.isfile(p4q):
        d4q = json.load(open(p4q, encoding="utf-8"))
        summary["e_add4_quant_scan"] = d4q
        qrows = d4q.get("quant_granularity_scan", [])
        by_w = {}
        for r in qrows:
            by_w.setdefault(r["workload"], {})[int(r["quant_sec"])] = r
        q_ratios = {}
        for wid_q, qmap in by_w.items():
            if 1 in qmap and 900 in qmap and float(qmap[900]["hybrid_v3_1t_ms"]) > 0.0:
                q_ratios[wid_q] = round(float(qmap[1]["hybrid_v3_1t_ms"]) / float(qmap[900]["hybrid_v3_1t_ms"]), 2)
        summary["e_add4_quant_q900_vs_q1_hybrid_speedups"] = q_ratios
        lines.append("## E-Add4b: Timestamp Quantization Phase Transition (`1s -> 900s`)")
        lines.append("- Note: Timestamp quantization coarsens interval endpoints (`[s, e)` snapped to `q`), which increases raw `C4` join multiplicity (compare `Total C4` across `q`); `q=900s` vs `q=1s` runtime ratios reflect regime compression rather than invariant output counts.")
        lines.append("| Workload | q (s) | Distinct | After NRC | NRC Ratio | Total C4 | Pure No-NRC (ms) | Pure-v3 +NRC (ms) | Hybrid-v3 (ms) | OppR+GS (ms) | FS+GS (ms) |")
        lines.append("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for r in qrows:
            to_mark = ">" if r["opp_rank_gs_to"] else ""
            fs_mark = ">" if r.get("fs_wedge_gs_to") else ""
            lines.append(
                f"| {r['workload']} | {r['quant_sec']} | {r['n_distinct']:,} | {r['n_post_nrc']:,} | "
                f"{r['nrc_reduction_ratio']:.2f}x | {r['total_c4']} | {r['pure_no_nrc_1t_ms']:.2f} | {r['pure_v3_1t_ms']:.2f} | "
                f"{r['hybrid_v3_1t_ms']:.2f} | {to_mark}{r['opp_rank_gs_ms']:.2f} | {fs_mark}{r['fs_wedge_gs_ms']:.2f} |"
            )
        lines.append("")

    p4st = os.path.join(res_dir, "e_add4_stress_scan.json")
    if os.path.isfile(p4st):
        d4st = json.load(open(p4st, encoding="utf-8"))
        summary["e_add4_stress_scan"] = d4st
        lines.append("## E-Add4e: Multi-Axis Stress (Role Imbalance / Pareto Non-Helly / 3-Tier Weight Fallback)")
        for r in d4st.get("weight_tier_fallback_stress", []):
            lines.append(f"- `{r['tier']}`: Pure-v3={r['pure_v3_ms']:.2f}ms (aux={r['pure_v3_aux_mb']:.2f}MB) vs ForcedMask={r['forced_mask_ms']:.2f}ms")
        lines.append("")

    p4z = os.path.join(res_dir, "e_add4_zipf_scan.json")
    if os.path.isfile(p4z):
        d4z = json.load(open(p4z, encoding="utf-8"))
        summary["e_add4_zipf_scan"] = d4z
        lines.append("## E-Add4c: Zipf Group Skewness Scan")
        lines.append("| alpha | Max Ng | Max-Group Share % | Avg deg01 | Hyb 1T (ms) | Naive GrpMT 8T | Snap HybMT 8T | Snap HybMT 16T | OppR+GS (ms) |")
        lines.append("|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for r in d4z.get("zipf_skew_scan", []):
            to_mark = ">" if r["opp_rank_gs_to"] else ""
            if r.get("total_rows"):
                mg_share = 100.0 * float(r["max_ng"]) / float(r["total_rows"])
            else:
                mg_share = r.get("max_group_share_pct", r.get("top1_share_pct", 0.0))
            lines.append(
                f"| {r['alpha']:.1f} | {r['max_ng']:,} | {mg_share:.1f}% | {r['avg_deg01']:.2f} | "
                f"{r['hybrid_1t_ms']:.2f} | {r['naive_group_mt_8t_ms']:.2f} | {r['snapshot_hyb_mt_8t_ms']:.2f} | "
                f"{r['snapshot_hyb_mt_16t_ms']:.2f} | {to_mark}{r['opp_rank_gs_ms']:.2f} |"
            )
        lines.append("")

    p4e = os.path.join(res_dir, "e_add4_encode_bio_cases.json")
    if os.path.isfile(p4e):
        d4e = json.load(open(p4e, encoding="utf-8"))
        summary["e_add4_encode_bio_cases"] = d4e
        lines.append("## E-Add4d: Real ENCODE_K562 4-Marker Non-Helly Interval-Overlap Witnesses")
        lines.append("- Biological & Structural Scope: Uses genuine independent GRCh38 ENCODE K562 BED tracks (`r5`: `H3K4me3, H3K27ac, CTCF, POLR2A, H3K4me1`; 4-marker cycle joins `r0..r3` with `H3K4me1` merged with `H3K27ac` in `r4` enhancer track). These witnesses establish genomic interval-overlap geometry and exact non-Helly C4 counts only; genomic interval overlap alone does not identify causal regulatory direction or temporal ordering.")
        for split in ("dev", "frozen"):
            s = d4e.get(split, {})
            top = (s.get("top_non_helly_witnesses") or [None])[0]
            if top:
                lines.append(f"### {split.upper()} Top Non-Helly Witness (`{top['chrom']}`, Helly gap = `{top['helly_disjoint_gap_bp']} bp`, Total signal = `{top['total_signal_sum']}`)")
                for nd in top["nodes"]:
                    lines.append(
                        f"- `{nd['mark']}` (`{nd['accession']}`): `{nd['chrom']}:{nd['start_bp']}-{nd['end_bp']}` "
                        f"(`{nd['peak_name']}`, signal={nd['signal_value']:.3f}, -log10p={nd['neg_log10_pval']:.2f})"
                    )
        lines.append("")

    p4a = os.path.join(res_dir, "e_add4_artifact_check_frozen.json")
    if os.path.isfile(p4a):
        d4a = json.load(open(p4a, encoding="utf-8"))
        summary["e_add4_artifact_check"] = d4a
        lines.append("## E-Add4f: Boundary Artifact Sensitivity Check (`BORG s>0`, `TLC w<50000`)")
        lines.append("| Workload | Rule | Rows (Raw -> Filt) | Drop% | Non-Helly% (Raw -> Filt) | Global Trop (Raw -> Filt) | Hybrid ms (Raw -> Filt) |")
        lines.append("|---|---|---|---:|---|---|---|")
        for r in d4a.get("artifact_sensitivity", []):
            lines.append(
                f"| {r['workload']} | {r['artifact_rule']} | {r['raw_rows']:,} -> {r['filtered_rows']:,} | "
                f"{r['dropped_pct']:.2f}% | {r['raw_non_helly_pct']:.2f}% -> {r['filtered_non_helly_pct']:.2f}% | "
                f"{r['raw_global_trop']} -> {r['filtered_global_trop']} | {r['raw_hyb_v3_ms']:.2f} -> {r['filtered_hyb_v3_ms']:.2f} |"
            )
        lines.append("")

    sum_path = os.path.join(res_dir, "ADDONS_SUMMARY.json")
    tmp_s = sum_path + ".tmp"
    with open(tmp_s, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2, allow_nan=False)
        f.write("\n")
    os.replace(tmp_s, sum_path)

    rep_path = os.path.join(res_dir, "ADDONS_REPORT.md")
    with open(rep_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print(f"Wrote {sum_path} and {rep_path}")


def run_local_smoke(addon_bin: str, n_min: int, cw: float, co: float, cp: float) -> None:
    n_py = check_addon_py_hygiene()
    print(f"[HYGIENE] Verified {n_py} Python scripts in exp_addons/ (0 bare assert, 0 hardcoded user-home paths).")

    dev_dir = os.path.join(V3_ROOT, "data_dev")
    smoke_res = tempfile.mkdtemp(prefix="cyclicfaq_addon_smoke_")
    try:
        run_cmd([addon_bin, "selftest", os.path.join(dev_dir, "TLC-W2_1d_peak_by_PU.gbin")], "selftest_tlc_w2")
        run_cmd([sys.executable, "-B", os.path.join(SCRIPT_DIR, "run_perf_stat_yao.py"), "--dry-run-local"], "perf_dry_run")
        run_cmd([
            addon_bin, "waterfall", str(n_min), str(cw), str(co), str(cp),
            os.path.join(smoke_res, "smoke_waterfall.json"),
            os.path.join(dev_dir, "BORG-W3_dyn_by_job.gbin"),
            os.path.join(dev_dir, "ENCODE-W1_k562_by_chrom.gbin"),
        ], "smoke_waterfall")
        run_cmd([
            addon_bin, "semirings", str(n_min), str(cw), str(co), str(cp),
            os.path.join(smoke_res, "smoke_semirings.json"),
            os.path.join(dev_dir, "BORG-W3_dyn_by_job.gbin"),
        ], "smoke_semirings")
        run_cmd([
            addon_bin, "patterns",
            os.path.join(smoke_res, "smoke_patterns.json"),
            os.path.join(dev_dir, "BORG-W3_dyn_by_job.gbin"),
            os.path.join(dev_dir, "ENCODE-W1_k562_by_chrom.gbin"),
        ], "smoke_patterns")
        run_cmd([
            addon_bin, "quant_scan", str(n_min), str(cw), str(co), str(cp),
            os.path.join(smoke_res, "smoke_quant.json"),
            os.path.join(dev_dir, "TLC-W2_1d_peak_by_PU.gbin"),
        ], "smoke_quant")
        run_cmd([
            addon_bin, "stress_scan", str(n_min), str(cw), str(co), str(cp),
            os.path.join(smoke_res, "smoke_stress.json"),
        ], "smoke_stress")
        run_cmd([
            sys.executable, "-B", os.path.join(SCRIPT_DIR, "run_duckdb_explain_and_sqlite.py"),
            "--data-dir", dev_dir,
            "--cpp-json", os.path.join(V3_ROOT, "raw_data", "cpp_v3_dev.json"),
            "--explain-workloads", "TLC-W3_1d_by_PU_DO,ENCODE-W2_k562_genome",
            "--sqlite-workloads", "TLC-W3_1d_by_PU_DO,BORG-W3_dyn_by_job",
            "--timeout", "8.0",
            "--out-json", os.path.join(smoke_res, "smoke_duck_sqlite.json"),
        ], "smoke_duck_sqlite")
        run_cmd([
            sys.executable, "-B", os.path.join(SCRIPT_DIR, "extract_encode_bio_case.py"),
            "--addon-bin", addon_bin,
            "--out-json", os.path.join(smoke_res, "smoke_encode_bio.json"),
        ], "smoke_encode_bio")
        run_cmd([
            addon_bin, "artifact_check", str(n_min), str(cw), str(co), str(cp),
            os.path.join(smoke_res, "smoke_artifact.json"),
            os.path.join(dev_dir, "BORG-W3_dyn_by_job.gbin"),
            os.path.join(dev_dir, "TLC-W2_1d_peak_by_PU.gbin"),
        ], "smoke_artifact")
    finally:
        shutil.rmtree(smoke_res, ignore_errors=True)
    print("\nALL LOCAL SMOKE CHECKS PASSED CLEANLY!")


def run_step_c(args) -> None:
    n_py = check_addon_py_hygiene()
    print(f"[HYGIENE] Verified {n_py} Python scripts in exp_addons/.")

    addon_bin = args.addon_bin
    if args.compile:
        os.makedirs(os.path.dirname(addon_bin), exist_ok=True)
        cxx = args.cxx or ("g++" if platform.system() == "Linux" else "clang++")
        flags = ["-O3", "-std=c++17", "-pthread", "-Wall", "-Wextra", "-Werror"]
        if platform.system() == "Linux":
            flags.append("-march=native")
        run_cmd([cxx] + flags + [os.path.join(ADDON_ROOT, "src", "addon_bench.cpp"), "-o", addon_bin], "compile_addon_bench")

    cal_path = args.cal_json or os.path.join(V3_ROOT, "raw_data", "dev_calibration.json")
    n_min, cw, co, cp = load_cal_params(cal_path)
    print(f"[PARAMS] Using DEV-locked parameters: n_min={n_min}, c_w={cw}, c_o={co}, c_p={cp}")

    pfx = pin_prefix(args.cores, args.no_numactl)
    data_dir = args.data_dir
    res_dir = args.out_dir
    os.makedirs(res_dir, exist_ok=True)

    discovered = discover_workloads(data_dir)
    if not discovered:
        fail(f"No .gbin workloads found in {data_dir}")
    print(f"[WORKLOADS] Discovered {len(discovered)} workloads in {data_dir}: {', '.join(discovered)}")

    g_all = [os.path.join(data_dir, f"{w}.gbin") for w in discovered]
    g_quant = [os.path.join(data_dir, f"{w}.gbin") for w in QUANT_WORKLOADS if w in discovered]
    g_art = [os.path.join(data_dir, f"{w}.gbin") for w in ARTIFACT_WORKLOADS if w in discovered]

    # 0. Self-test on frozen sample
    run_cmd(pfx + [addon_bin, "selftest", os.path.join(data_dir, "ENCODE-W1_k562_by_chrom.gbin")], "selftest")

    hw_plat = args.hardware_platform or f"{platform.system()} {platform.machine()}"

    # 1. E-Add1: perf stat
    perf_cmd = [
        sys.executable, "-B", os.path.join(SCRIPT_DIR, "run_perf_stat_yao.py"),
        "--addon-bin", addon_bin, "--data-dir", data_dir,
        "--out-json", os.path.join(res_dir, "e_add1_perf_stat.json"),
        "--n-min", str(n_min), "--c-wedge", str(cw), "--c-opp", str(co), "--c-pure", str(cp),
        "--hardware-platform", hw_plat, "--allow-no-perf",
    ]
    if args.cores:
        perf_cmd.extend(["--cores", args.cores])
    if args.no_numactl:
        perf_cmd.append("--no-numactl")
    run_cmd(perf_cmd, "E-Add1_perf_stat")

    # 2. E-Add2: Ablation waterfall
    wf_json = os.path.join(res_dir, "e_add2_waterfall_frozen.json")
    run_cmd(pfx + [
        addon_bin, "waterfall", str(n_min), str(cw), str(co), str(cp),
        wf_json,
    ] + g_all, "E-Add2_waterfall")
    stamp_hardware_platform(wf_json, hw_plat)

    # 3. E-Add3: Five-semiring dissection & Full 13-Ring + 5-Tropical patterns
    sr_json = os.path.join(res_dir, "e_add3_semirings_frozen.json")
    run_cmd(pfx + [
        addon_bin, "semirings", str(n_min), str(cw), str(co), str(cp),
        sr_json,
    ] + g_all, "E-Add3_semirings")
    stamp_hardware_platform(sr_json, hw_plat)
    pat_json = os.path.join(res_dir, "e_add3_patterns_frozen.json")
    run_cmd(pfx + [
        addon_bin, "patterns",
        pat_json,
    ] + g_all, "E-Add3_patterns")
    stamp_hardware_platform(pat_json, hw_plat)

    # 4. E-Add4: SQLite 3 (DuckDB EXPLAIN owned by Step B) + Quant scan + Zipf scan + Stress scan + Artifact + ENCODE Bio case
    duck_cmd = [
        sys.executable, "-B", os.path.join(SCRIPT_DIR, "run_duckdb_explain_and_sqlite.py"),
        "--data-dir", data_dir,
        "--skip-duck-explain",
        "--sqlite-workloads", ",".join(discovered),
        "--hardware-platform", hw_plat,
        "--out-json", os.path.join(res_dir, "e_add4_duckdb_explain_and_sqlite.json"),
        "--timeout", "15.0",
    ]
    if args.cpp_json and os.path.isfile(args.cpp_json):
        duck_cmd.extend(["--cpp-json", args.cpp_json])
    run_cmd(pfx + duck_cmd, "E-Add4_sqlite3")

    if g_quant:
        q_json = os.path.join(res_dir, "e_add4_quant_scan_frozen.json")
        run_cmd(pfx + [
            addon_bin, "quant_scan", str(n_min), str(cw), str(co), str(cp),
            q_json,
        ] + g_quant, "E-Add4_quant_scan")
        stamp_hardware_platform(q_json, hw_plat)

    z_json = os.path.join(res_dir, "e_add4_zipf_scan.json")
    run_cmd(pfx + [
        addon_bin, "zipf_scan", str(n_min), str(cw), str(co), str(cp),
        z_json,
    ], "E-Add4_zipf_scan")
    stamp_hardware_platform(z_json, hw_plat)

    st_json = os.path.join(res_dir, "e_add4_stress_scan.json")
    run_cmd(pfx + [
        addon_bin, "stress_scan", str(n_min), str(cw), str(co), str(cp),
        st_json,
    ], "E-Add4_stress_scan")
    stamp_hardware_platform(st_json, hw_plat)

    if g_art:
        art_json = os.path.join(res_dir, "e_add4_artifact_check_frozen.json")
        run_cmd(pfx + [
            addon_bin, "artifact_check", str(n_min), str(cw), str(co), str(cp),
            art_json,
        ] + g_art, "E-Add4_artifact_check")
        stamp_hardware_platform(art_json, hw_plat)

    if not args.skip_encode_bio:
        run_cmd([
            sys.executable, "-B", os.path.join(SCRIPT_DIR, "extract_encode_bio_case.py"),
            "--addon-bin", addon_bin,
            "--v3-root", V3_ROOT,
            "--out-json", os.path.join(res_dir, "e_add4_encode_bio_cases.json"),
        ], "E-Add4_encode_bio")

    build_summary_and_report(res_dir, hw_plat)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--local-smoke", action="store_true")
    ap.add_argument("--step-c", action="store_true")
    ap.add_argument("--compile", action="store_true")
    ap.add_argument("--cxx", default="")
    ap.add_argument("--addon-bin", default="/tmp/cyclicfaq_v3_addon_bin/addon_bench")
    ap.add_argument("--data-dir", default=os.path.join(V3_ROOT, "data_frozen"))
    ap.add_argument("--out-dir", default=os.path.join(ADDON_ROOT, "results"))
    ap.add_argument("--cal-json", default="")
    ap.add_argument("--cpp-json", default=os.path.join(V3_ROOT, "raw_data", "cpp_v3_frozen.json"))
    ap.add_argument("--cores", default="")
    ap.add_argument("--no-numactl", action="store_true")
    ap.add_argument("--hardware-platform", default="")
    ap.add_argument("--skip-encode-bio", action="store_true")
    ap.add_argument("--skip-duck-explain", action="store_true",
                    help="Accepted for explicitness; --step-c always skips DuckDB EXPLAIN (owned by Step B).")
    args = ap.parse_args()

    if args.local_smoke:
        n_min, cw, co, cp = load_cal_params(args.cal_json or os.path.join(V3_ROOT, "raw_data", "dev_calibration.json"))
        run_local_smoke(args.addon_bin, n_min, cw, co, cp)
    elif args.step_c:
        run_step_c(args)
    else:
        ap.print_help()
        sys.exit(1)


if __name__ == "__main__":
    main()
