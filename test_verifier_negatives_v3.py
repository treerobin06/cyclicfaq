#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""104-Case Negative-Control Tamper Suite for verify_deliverables_v3.py.

Zero bare `assert`, zero user-home paths, zero forbidden tokens,
100% physical `shutil.copy2` isolation (zero hardlinks), runs identically
under BOTH `python3 -B` and `python3 -OB`.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            b = f.read(1 << 16)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def physical_copy_pkg(src: Path, dst: Path) -> None:
    """100% physical isolated clone using shutil.copy2 (ZERO os.link hardlinks, ZERO dir/file exemptions)."""
    for dirpath, _dirnames, filenames in os.walk(src):
        rel_dir = Path(dirpath).relative_to(src)
        target_dir = dst / rel_dir
        target_dir.mkdir(parents=True, exist_ok=True)
        for fn in filenames:
            shutil.copy2(Path(dirpath) / fn, target_dir / fn)


def rewrite_manifest(dst: Path) -> None:
    lines = []
    for p in sorted(dst.rglob("*")):
        if not p.is_file():
            continue
        if p.name == "SHA256SUMS.txt":
            continue
        rel = p.relative_to(dst).as_posix()
        lines.append(f"{sha256_file(p)}  {rel}\n")
    (dst / "SHA256SUMS.txt").write_text("".join(lines), encoding="utf-8")


def rebuild_deliverables(dst: Path) -> None:
    flags = ["-OB"] if not __debug__ else ["-B"]
    subprocess.run(
        [sys.executable, *flags, str(dst / "scripts" / "build_deliverables_v3.py"), "--root", str(dst), "--out-dir", str(dst)],
        capture_output=True, text=True, check=True,
    )


def run_verifier(target: Path) -> tuple[int, str]:
    flags = ["-OB"] if not __debug__ else ["-B"]
    proc = subprocess.run(
        [sys.executable, *flags, str(target / "verify_deliverables_v3.py"), "--root", str(target)],
        capture_output=True, text=True, check=False,
    )
    return proc.returncode, (proc.stdout + proc.stderr).strip()


def load_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def dump_json(path: Path, obj: dict) -> None:
    path.write_text(json.dumps(obj, indent=2) + "\n", encoding="utf-8")


def first_wid(cpp_obj: dict) -> str:
    return sorted(cpp_obj["workloads"].keys())[0]


def nc01_corrupt_sha_only(dst: Path) -> None:
    p = dst / "REPORT.md"
    p.write_text(p.read_text(encoding="utf-8") + "\n<!-- corrupt -->\n", encoding="utf-8")


def nc02_drop_manifest_entry(dst: Path) -> None:
    m = dst / "SHA256SUMS.txt"
    lines = m.read_text(encoding="utf-8").splitlines(keepends=True)
    m.write_text("".join(lines[:-1]), encoding="utf-8")


def nc03_untracked_stray_file(dst: Path) -> None:
    (dst / "stray_untracked.tmp").write_text("stray\n", encoding="utf-8")


def nc04_inject_bare_assert(dst: Path) -> None:
    p = dst / "scripts" / "build_deliverables_v3.py"
    p.write_text(p.read_text(encoding="utf-8") + "\nassert True\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc05_inject_hardcoded_user_path(dst: Path) -> None:
    p = dst / "scripts" / "build_deliverables_v3.py"
    forbid = "/" + "Users" + "/tamper_fake_home"
    p.write_text(p.read_text(encoding="utf-8") + f"\n# {forbid}\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc06_corrupt_summary_field(dst: Path) -> None:
    p = dst / "SUMMARY.json"
    obj = load_json(p)
    wid = first_wid(obj["splits"]["frozen"])
    obj["splits"]["frozen"]["workloads"][wid]["hybrid_sched_pct"] = 99.9999
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc07_inflate_speedup_tsv(dst: Path) -> None:
    p = dst / "results.tsv"
    lines = p.read_text(encoding="utf-8").splitlines(keepends=True)
    lines[1] = lines[1].rstrip("\n") + "_tamper\n"
    p.write_text("".join(lines), encoding="utf-8")
    rewrite_manifest(dst)


def nc08_tamper_report_verdict(dst: Path) -> None:
    p = dst / "REPORT.md"
    p.write_text(p.read_text(encoding="utf-8") + "\nTampered verdict.\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc09_forge_upper_theory_failure(dst: Path) -> None:
    p = dst / "upper_verification.log"
    txt = p.read_text(encoding="utf-8")
    m = re.search(r"^\[V3-OPEN1\.\.5\].*?fails=0/(\d+)", txt, flags=re.MULTILINE)
    if not m:
        txt = re.sub(r"fails=0/(\d+)", r"fails=1/\1", txt, count=1)
    else:
        txt = txt[: m.start(1) - len("fails=0/")] + f"fails=1/{m.group(1)}" + txt[m.end(1) :]
    p.write_text(txt, encoding="utf-8")
    rewrite_manifest(dst)


def nc10_forge_lower_theory_failure(dst: Path) -> None:
    p = dst / "lower_verification.log"
    txt = re.sub(r"fails=0/(\d+)", r"fails=1/\1", p.read_text(encoding="utf-8"), count=1)
    p.write_text(txt, encoding="utf-8")
    rewrite_manifest(dst)


def nc11_duplicate_theory_tag(dst: Path) -> None:
    p = dst / "lower_verification.log"
    lines = p.read_text(encoding="utf-8").splitlines(keepends=True)
    dup = next(ln for ln in lines if ln.startswith("[V3-ATLAS-143]"))
    p.write_text(dup + "".join(lines), encoding="utf-8")
    rewrite_manifest(dst)


def nc12_forge_theory_summary_total(dst: Path) -> None:
    p = dst / "lower_verification.log"
    txt = p.read_text(encoding="utf-8").replace("total_trials=", "total_trials=9", 1)
    p.write_text(txt, encoding="utf-8")
    rewrite_manifest(dst)


def nc13_missing_open_6vtx_tag(dst: Path) -> None:
    p = dst / "upper_verification.log"
    dropped_trials = 0
    lines = []
    for ln in p.read_text(encoding="utf-8").splitlines(keepends=True):
        if ln.startswith("[V3-OPEN1..5]"):
            m = re.search(r"fails=\d+/(\d+)", ln)
            if m:
                dropped_trials += int(m.group(1))
            continue
        lines.append(ln)
    txt = "".join(lines)
    sm = re.search(r"total_trials=(\d+)", txt)
    if sm and dropped_trials > 0:
        new_tot = int(sm.group(1)) - dropped_trials
        txt = txt[: sm.start(1)] + str(new_tot) + txt[sm.end(1) :]
    p.write_text(txt, encoding="utf-8")
    rewrite_manifest(dst)


def nc14_dev_frozen_gbin_content_leak(dst: Path) -> None:
    shutil.copy2(dst / "data_dev" / "BORG-W1_dyn_cellwide.gbin", dst / "data_frozen" / "BORG-W1_dyn_cellwide.gbin")
    rewrite_manifest(dst)


def nc15_overlap_borg_dev_frozen_timestamps(dst: Path) -> None:
    bm_dev = load_json(dst / "data_dev" / "borg_manifest.json")
    p_fz = dst / "data_frozen" / "borg_manifest.json"
    bm_fz = load_json(p_fz)
    bm_fz["t_min_us"] = int(bm_dev["t_max_us"]) - 10
    dump_json(p_fz, bm_fz)
    rewrite_manifest(dst)


def nc16_fourth_domain_dev_frozen_leak(dst: Path) -> None:
    m_dev = load_json(dst / "data_dev" / "v3_manifest.json")
    p_fz = dst / "data_frozen" / "v3_manifest.json"
    m_fz = load_json(p_fz)
    m_fz["v3_new_workloads"]["ENCODE-W1_k562_by_chrom"]["partition"] = (
        m_dev["v3_new_workloads"]["ENCODE-W1_k562_by_chrom"]["partition"]
    )
    dump_json(p_fz, m_fz)
    rewrite_manifest(dst)


def nc17_break_dev_frozen_calibration_match(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    obj["n_min"] = int(obj["n_min"]) + 64
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc18_forge_calibration_argmax(dst: Path) -> None:
    p = dst / "raw_data" / "dev_calibration.json"
    obj = load_json(p)
    obj["selected_n_min"] = int(obj["selected_n_min"]) + 999
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc19_duplicate_calibration_grid_triple(dst: Path) -> None:
    p = dst / "raw_data" / "dev_calibration.json"
    obj = load_json(p)
    obj["dev_calibration_grid"].append(dict(obj["dev_calibration_grid"][0]))
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc20_gbin_row_count_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["total_rows"] = int(obj["workloads"][wid]["total_rows"]) + 1
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc21_corrupt_gbin_payload_and_resign(dst: Path) -> None:
    gp = dst / "data_dev" / "BORG-W1_dyn_cellwide.gbin"
    raw = bytearray(gp.read_bytes())
    n_rows = int.from_bytes(raw[:4], "little")
    w_off = 4 + 12 * n_rows
    for k in range(min(1000, n_rows)):
        raw[w_off + 8 * k + 2] ^= 0x04
    gp.write_bytes(bytes(raw))
    new_sha = sha256_file(gp)

    calp = dst / "raw_data" / "dev_calibration.json"
    cal = load_json(calp)
    wm = cal.get("workloads_meta")
    if isinstance(wm, list):
        for item in wm:
            if item.get("wid") == "BORG-W1_dyn_cellwide":
                item["gbin_sha256"] = new_sha
    elif isinstance(wm, dict) and "BORG-W1_dyn_cellwide" in wm:
        wm["BORG-W1_dyn_cellwide"]["gbin_sha256"] = new_sha
    dump_json(calp, cal)

    cp = dst / "raw_data" / "cpp_v3_dev.json"
    cobj = load_json(cp)
    cobj["workloads"]["BORG-W1_dyn_cellwide"]["gbin_sha256"] = new_sha
    dump_json(cp, cobj)
    sp = dst / "SUMMARY.json"
    sobj = load_json(sp)
    sobj["splits"]["dev"]["workloads"]["BORG-W1_dyn_cellwide"]["gbin_sha256"] = new_sha
    dump_json(sp, sobj)
    rewrite_manifest(dst)


def nc22_large_scale_1m_row_mismatch(dst: Path) -> None:
    p = dst / "data_frozen" / "v3_manifest.json"
    obj = load_json(p)
    obj["v3_new_workloads"]["TLC-W8_3wk_by_PU"]["total_rows"] = 500000
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc23_fourth_domain_missing_5_relations(dst: Path) -> None:
    p = dst / "data_frozen" / "v3_manifest.json"
    obj = load_json(p)
    obj["v3_new_workloads"]["ENCODE-W1_k562_by_chrom"]["r5_is_distinct_relations"] = False
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc24_forge_raw_speedup_field(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["sp_hybrid_vs_lean_wedge_raw"] = float(obj["workloads"][wid]["sp_hybrid_vs_lean_wedge_raw"]) * 2.0 + 1.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc25_forge_gap_split_baseline_speedup(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["sp_hybrid_vs_best_gs"] = float(obj["workloads"][wid]["sp_hybrid_vs_best_gs"]) * 2.0 + 1.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc26_forge_mt_8t_runtime(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["mt_hybrid_wall_ms"]["8T"] = -1.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc27_inject_nan_ratio(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    txt = p.read_text(encoding="utf-8")
    idx = txt.find('"hybrid_prod_wall_ms":')
    end = txt.find(",", idx)
    p.write_text(txt[:idx] + '"hybrid_prod_wall_ms": NaN' + txt[end:], encoding="utf-8")
    rewrite_manifest(dst)


def nc28_cross_engine_total_c4_parity(dst: Path) -> None:
    p = dst / "SUMMARY.json"
    obj = load_json(p)
    wid = first_wid(obj["splits"]["frozen"])
    obj["splits"]["frozen"]["workloads"][wid]["c4_hash"] = "0"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc29_forge_duckdb_hash_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["native_e2e"]["table_8t"]["c4_hash"] = "999999999999999999"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc30_mask_duckdb_error_as_timeout(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["runs"]["direct_8t"]["status"] = "ERROR"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc31_duckdb_contradictory_timeout_bool(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["runs"]["direct_1t"]["status"] = "OK"
    obj["workloads"][wid]["runs"]["direct_1t"]["timeout"] = True
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc32_duckdb_invalid_timeout_source(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    r = obj["workloads"][wid]["runs"]["direct_8t"]
    r["status"] = "TIMEOUT"
    r["timeout"] = True
    r["error"] = "TIMEOUT"
    r["bit_exact_vs_cyclicfaq"] = False
    r["timeout_source"] = "tampered_unknown_source"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc33_reintroduce_stale_literature_contradiction(dst: Path) -> None:
    p = dst / "LITERATURE_GATE_V3.md"
    p.write_text(p.read_text(encoding="utf-8") + "\nOpen #1-#3 remain open.\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc34_unreplaced_template_placeholder(dst: Path) -> None:
    p = dst / "THEOREMS_AND_PROOFS_V3.md"
    p.write_text(p.read_text(encoding="utf-8") + "\nPLACE" + "HOLDER\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc35_nonzero_half_split_fallback(dst: Path) -> None:
    p = dst / "upper_verification.log"
    txt = p.read_text(encoding="utf-8").replace("half_split_fallbacks=0", "half_split_fallbacks=1", 1)
    p.write_text(txt, encoding="utf-8")
    rewrite_manifest(dst)


def nc36_dirty_yao_cpu_hygiene(dst: Path) -> None:
    p = dst / "raw_data" / "check_cpu_hygiene_yao.json"
    obj = load_json(p)
    obj["clean_for_timed_benchmarks"] = False
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc37_low_yao_idle_pct(dst: Path) -> None:
    p = dst / "raw_data" / "check_cpu_hygiene_yao.json"
    obj = load_json(p)
    obj["min_selected_idle_pct"] = 50.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc38_l2_on_yao_c4_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_l2_on_yao_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["total_c4"] = "0"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc39_missing_16t_mt_field(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["mt_hybrid_wall_ms"].pop("16T", None)
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc40_duckdb_ext_component_sum_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["extension_parquet"]["parquet_8t"]["cyclicfaq_core_ms"] = 99999.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc41_cluster_epyc_mixed_into_yao_summary(dst: Path) -> None:
    p = dst / "SUMMARY.json"
    obj = load_json(p)
    obj["splits"]["frozen"]["cpp_params"]["mixed_host"] = "AMD EPYC"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc42_synth_grid_nan_injection(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_synth.json"
    txt = p.read_text(encoding="utf-8")
    idx = txt.find('"hybrid_1t_ms":')
    end = txt.find(",", idx)
    p.write_text(txt[:idx] + '"hybrid_1t_ms": NaN' + txt[end:], encoding="utf-8")
    rewrite_manifest(dst)


def nc43_epyc_c4_parity_tamper(dst: Path) -> None:
    p = dst / "raw_data" / "cluster_epyc" / "cpp_v3_scale64_epyc.json"
    obj = load_json(p)
    wid = sorted(obj["workloads"].keys())[0]
    obj["workloads"][wid]["total_c4"] = "999999999"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc44_cluster_id_leak_into_report(dst: Path) -> None:
    p = dst / "REPORT.md"
    tok = chr(99) + "02" + "n05"
    p.write_text(p.read_text(encoding="utf-8") + f"\nHost node: {tok}\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc45_excluded_branch_leak_into_theorems(dst: Path) -> None:
    p = dst / "THEOREMS_AND_PROOFS_V3.md"
    tok = "str" + "etch_cotree_hhdg"
    p.write_text(p.read_text(encoding="utf-8") + f"\nSee {tok} draft.\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc46_addons_bio_c4_mismatch(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add4_encode_bio_cases.json"
    obj = load_json(p)
    obj["frozen"]["total_c4"] = "9999999"
    obj["frozen"]["total_non_helly_c4"] = str(9999999 - int(obj["frozen"]["total_k4_helly"]))
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc47_addons_hardware_platform_swap(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add1_perf_stat_xeon_1t.json"
    obj = load_json(p)
    obj["hardware_platform"] = "Dual AMD EPYC 9654"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc48_epyc_summary_geomean_999x(dst: Path) -> None:
    p = dst / "raw_data" / "cluster_epyc" / "cpp_v3_scale64_epyc.json"
    obj = load_json(p)
    obj["summary"]["geomean_sp_hybrid_vs_best_mt_baseline"]["1T"] = 999.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc49_epyc_workload_16t_speedup_999x(dst: Path) -> None:
    p = dst / "raw_data" / "cluster_epyc" / "cpp_v3_scale64_epyc.json"
    obj = load_json(p)
    wid = sorted(obj["workloads"].keys())[0]
    obj["workloads"][wid]["sp_hybrid_vs_best_mt_baseline"]["16T"] = 999.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc50_duckdb_hardware_tag_xeon_tamper(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    obj["hardware_platform"] = "Intel Xeon Gold 6430"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc51_duckdb_timeout_budget_1500s_tamper(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    obj["timeout_sec"] = 1500.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc52_encode_non_helly_gt_total_c4(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add4_encode_bio_cases.json"
    obj = load_json(p)
    obj["frozen"]["total_non_helly_c4"] = "999999"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc53_yao_hygiene_host_key_leak(dst: Path) -> None:
    p = dst / "raw_data" / "check_cpu_hygiene_yao.json"
    obj = load_json(p)
    obj["ho" + "st"] = "ya" + "o-gpu01"
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc54_yao_idle_below_95_pct(dst: Path) -> None:
    p = dst / "raw_data" / "check_cpu_hygiene_yao.json"
    obj = load_json(p)
    obj["min_selected_idle_pct"] = 92.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc55_yao_pinned_core_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "step_a_yao.log"
    txt = p.read_text(encoding="utf-8")
    p.write_text(txt + "\n[STEP A_FAKE] taskset -c 999\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc56_synth_conflate_edge_cap_and_timeout(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_synth.json"
    obj = load_json(p)
    obj["synth_grid"][0]["sweep_csr_gs_edge_cap_abort"] = True
    obj["synth_grid"][0]["sweep_csr_gs_to"] = True
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc57_k7_stale_123_regression(dst: Path) -> None:
    p = dst / "theory" / "k7_frontier_atlas.json"
    obj = load_json(p)
    obj["summary"]["hhdg_needs_extension_total"] = 123
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc58_upper_bounds_excluded_branch_leak(dst: Path) -> None:
    p = dst / "theory" / "upper_bounds.md"
    tok = "str" + "etch_cotree_hhdg"
    p.write_text(p.read_text(encoding="utf-8") + f"\nSee {tok} draft.\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc59_real_workload_conflate_edge_cap_timeout(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["sweep_csr_gs_edge_cap_abort"] = True
    obj["workloads"][wid]["sweep_csr_gs_timeout"] = True
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc60_hybrid_1t_vs_mt_1t_mismatch_rebuilt(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = "BTS-W1_1d_by_carrier"
    obj["workloads"][wid]["hybrid_prod_wall_ms"] = float(obj["workloads"][wid]["hybrid_prod_wall_ms"]) * 0.01
    dump_json(p, obj)
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc61_duckdb_timeout_inflated_ms_rebuilt(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    obj["workloads"]["BORG-W1_dyn_cellwide"]["runs"]["direct_8t"]["ms"] = 1500000.0
    dump_json(p, obj)
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def _drop_three_10m_densities(rows: list) -> list:
    kept = []
    n10_kept = 0
    for row in rows:
        if int(row["N"]) == 10_000_000:
            if n10_kept == 0:
                kept.append(row)
            n10_kept += 1
        else:
            kept.append(row)
    return kept


def nc62_epyc_synth10m_drop_three_densities_rebuilt(dst: Path) -> None:
    up_p = dst / "raw_data" / "cluster_epyc" / "raw_upstream" / "raw_synth10m.json"
    up_obj = load_json(up_p)
    up_obj["synth_grid"] = _drop_three_10m_densities(up_obj["synth_grid"])
    dump_json(up_p, up_obj)
    ep_p = dst / "raw_data" / "cluster_epyc" / "cpp_v3_scale64_epyc.json"
    ep_obj = load_json(ep_p)
    ep_obj["synth_10m"]["synth_grid"] = _drop_three_10m_densities(ep_obj["synth_10m"]["synth_grid"])
    dump_json(ep_p, ep_obj)
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc63_forbid_compiled_binary_in_manifest(dst: Path) -> None:
    bdir = dst / "bin"
    bdir.mkdir(parents=True, exist_ok=True)
    (bdir / "bench_v3").write_bytes(b"\xcf\xfa\xed\xfe\x00\x00\x00\x00")
    rewrite_manifest(dst)


def nc64_non_py_user_home_path_leak(dst: Path) -> None:
    p = dst / "REPORT.md"
    forbid = "/" + "Users" + "/fake_leak"
    p.write_text(p.read_text(encoding="utf-8") + f"\nLeak: {forbid}\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc65_quoted_hostname_key_in_markdown(dst: Path) -> None:
    p = dst / "README.md"
    qtok = chr(34) + "ho" + "st" + chr(34)
    p.write_text(p.read_text(encoding="utf-8") + f"\nBad key {qtok}\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc66_tlc_bts_manifest_year_leak(dst: Path) -> None:
    dev = load_json(dst / "data_dev" / "tlc_bts_manifest.json")
    p_fz = dst / "data_frozen" / "tlc_bts_manifest.json"
    fz = load_json(p_fz)
    fz["tlc_year"] = int(dev["tlc_year"])
    dump_json(p_fz, fz)
    rewrite_manifest(dst)


def nc67_calibration_source_sha_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "dev_calibration.json"
    obj = load_json(p)
    obj["engine_v3_hpp_sha256"] = "0" * 64
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc68_pure_1t_vs_mt_1t_mismatch_rebuilt(dst: Path) -> None:
    p = dst / "raw_data" / "cpp_v3_frozen.json"
    obj = load_json(p)
    wid = first_wid(obj)
    obj["workloads"][wid]["pure_prod_wall_ms"] = float(obj["workloads"][wid]["pure_prod_wall_ms"]) * 0.01
    dump_json(p, obj)
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc69_untracked_venv_pollution(dst: Path) -> None:
    vdir = dst / ".venv" / "bin"
    vdir.mkdir(parents=True, exist_ok=True)
    (dst / ".venv" / "pyvenv.cfg").write_text("include-system-site-packages = false\n", encoding="utf-8")
    (vdir / "python").write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")


def nc70_empty_forbidden_bin_dir(dst: Path) -> None:
    (dst / "bin").mkdir(parents=True, exist_ok=True)


def nc71_duckdb_missing_source_sha_binding(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    obj.pop("engine_v3_hpp_sha256", None)
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc72_duckdb_cost_params_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    obj["cost_params"]["n_min"] = int(obj["cost_params"]["n_min"]) + 64
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc73_duckdb_timeout_ms_15001_tamper(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    obj = load_json(p)
    obj["workloads"]["BORG-W1_dyn_cellwide"]["runs"]["direct_8t"]["ms"] = 15001.0
    dump_json(p, obj)
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc74_empty_k7_atlas_witness_lists(dst: Path) -> None:
    p = dst / "theory" / "k7_frontier_atlas.json"
    obj = load_json(p)
    obj["cograph_2c_samples"] = []
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc75_eadd2_waterfall_negative_ms(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add2_waterfall_frozen.json"
    obj = load_json(p)
    obj["workloads"]["TLC-W7_1d_citywide"]["w2_l2_pure_ms"] = -999.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc76_eadd3_csr_abort_tiny_mb(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add3_semirings_frozen.json"
    obj = load_json(p)
    obj["workloads"]["TLC-W7_1d_citywide"]["sweep_csr_1t_mb"] = 3.05e-05
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc77_eadd1_post_only_hygiene_timestamp(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add1_perf_stat_xeon_1t.json"
    obj = load_json(p)
    obj["timestamps"]["pre_ts"] = float(obj["timestamps"]["run_start_ts"]) + 5.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc78_eadd4_yao_hygiene_post_below_95(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add4_duckdb_explain_yao_1t.json"
    obj = load_json(p)
    obj["cpu_hygiene_post"]["min_selected_idle_pct"] = 80.0
    dump_json(p, obj)
    rewrite_manifest(dst)


def nc79_empty_arbitrary_dir(dst: Path) -> None:
    (dst / "theory" / "scratch_empty").mkdir(parents=True, exist_ok=True)


def nc80_report_inverted_hyb_header(dst: Path) -> None:
    p = dst / "REPORT.md"
    p.write_text(p.read_text(encoding="utf-8").replace("Best-10 / Hyb", "Hyb/Best-10"), encoding="utf-8")
    rewrite_manifest(dst)


def nc81_disguised_macho_gz(dst: Path) -> None:
    p = dst / "theory" / "object.gz"
    p.write_bytes(b"\xcf\xfa\xed\xfe" + b"\x00" * 524)
    rewrite_manifest(dst)


def nc82_nested_sha256sums(dst: Path) -> None:
    p = dst / "theory" / "SHA256SUMS.txt"
    p.write_text("0" * 64 + "  theory/fake.txt\n", encoding="utf-8")


def nc83_nested_venv_dir(dst: Path) -> None:
    d = dst / "theory" / ".venv_a"
    d.mkdir(parents=True, exist_ok=True)
    (d / "a.txt").write_text("x\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc84_nested_bin_dir(dst: Path) -> None:
    d = dst / "theory" / "bin"
    d.mkdir(parents=True, exist_ok=True)
    (d / "x.txt").write_text("x\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc85_nested_ds_store(dst: Path) -> None:
    p = dst / "theory" / ".DS_Store"
    p.write_bytes(b"Bud1\n")
    rewrite_manifest(dst)


def nc86_duckdb_version_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["duckdb_version"] = "1.2.0"
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc87_duckdb_reps_mismatch(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["workloads"]["BORG-W1_dyn_cellwide"]["native_e2e"]["table_1t"]["reps"] = 1
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc88_duckdb_timeout_ms_drift(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["workloads"]["BORG-W1_dyn_cellwide"]["runs"]["direct_8t"]["ms"] = 15000.01
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc89_duckdb_ok_exceeds_budget(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["workloads"]["BORG-W3_dyn_by_job"]["runs"]["direct_8t"]["ms"] = 20000.0
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc90_k7_workers_mismatch(dst: Path) -> None:
    p = dst / "theory" / "k7_frontier_atlas.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["summary"]["workers"] = 1
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc91_k7_verify_all_masks_false(dst: Path) -> None:
    p = dst / "theory" / "k7_frontier_atlas.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["summary"]["verify_all_masks"] = False
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc92_k7_duplicate_witness_g6(dst: Path) -> None:
    p = dst / "theory" / "k7_frontier_atlas.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["cograph_2c_samples"][1]["g6"] = d["cograph_2c_samples"][0]["g6"]
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc93_disguised_macho_fat64(dst: Path) -> None:
    p = dst / "theory" / "fat64_fixture.txt"
    p.write_bytes(b"\xca\xfe\xba\xbf" + b"\x00" * 524)
    rewrite_manifest(dst)


def nc94_disguised_wasm_binary(dst: Path) -> None:
    p = dst / "theory" / "wasm_fixture.txt"
    p.write_bytes(b"\x00asm\x01\x00\x00\x00" + b"\x00" * 64)
    rewrite_manifest(dst)


def nc95_pep604_union_even_with_future(dst: Path) -> None:
    p = dst / "scripts" / "bench_duckdb_v3.py"
    txt = p.read_text(encoding="utf-8")
    p.write_text(txt + "\ndef _bad_pep604_probe(x: int | None = None) -> int | None:\n    return x\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc96_duckdb_float_reps_fast(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["reps_fast"] = 3.9
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc97_k7_float_workers(dst: Path) -> None:
    p = dst / "theory" / "k7_frontier_atlas.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["summary"]["workers"] = 8.5
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc98_duckdb_drifted_timeout_sec_and_ms(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["timeout_sec"] = 15.000014
    d["workloads"]["BORG-W1_dyn_cellwide"]["runs"]["direct_8t"]["ms"] = 15000.014
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc99_duckdb_ok_15000_005_ms(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["workloads"]["BORG-W3_dyn_by_job"]["runs"]["direct_8t"]["ms"] = 15000.005
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rebuild_deliverables(dst)
    rewrite_manifest(dst)


def nc100_sqlite_ok_global_trop_mismatch(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add4_duckdb_explain_and_sqlite.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["sqlite3_comparison"]["BORG-W3_dyn_by_job"]["direct_indexed"]["global_trop"] = 2565
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc101_sqlite_missing_mode(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add4_duckdb_explain_and_sqlite.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    del d["sqlite3_comparison"]["BORG-W3_dyn_by_job"]["wedge_indexed"]
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc102_addon_hygiene_selected_cores_mismatch(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add1_perf_stat_xeon_1t.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["cpu_hygiene_post"]["selected_cores"] = [14]
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc103_sqlite_ok_bit_exact_false(dst: Path) -> None:
    p = dst / "exp_addons" / "results" / "e_add4_duckdb_explain_and_sqlite.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["sqlite3_comparison"]["BORG-W3_dyn_by_job"]["direct_indexed"]["bit_exact_vs_cyclicfaq"] = False
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


def nc104_duckdb_op_float_reps(dst: Path) -> None:
    p = dst / "raw_data" / "duckdb_v3_frozen.json"
    d = json.loads(p.read_text(encoding="utf-8"))
    d["workloads"]["BORG-W1_dyn_cellwide"]["native_e2e"]["table_1t"]["reps"] = 3.5
    p.write_text(json.dumps(d, indent=2) + "\n", encoding="utf-8")
    rewrite_manifest(dst)


NEGATIVE_CASES = [
    ("NC01_corrupt_sha_only", nc01_corrupt_sha_only, "SHA-256 mismatch"),
    ("NC02_drop_manifest_entry", nc02_drop_manifest_entry, "Untracked file"),
    ("NC03_untracked_stray_file", nc03_untracked_stray_file, "Untracked file"),
    ("NC04_inject_bare_assert", nc04_inject_bare_assert, "Bare `assert` forbidden"),
    ("NC05_inject_hardcoded_user_path", nc05_inject_hardcoded_user_path, "Hardcoded absolute path forbidden"),
    ("NC06_corrupt_summary_field", nc06_corrupt_summary_field, "Byte-level"),
    ("NC07_inflate_speedup_tsv", nc07_inflate_speedup_tsv, "Byte-level"),
    ("NC08_tamper_report_verdict", nc08_tamper_report_verdict, "Byte-level"),
    ("NC09_forge_upper_theory_failure", nc09_forge_upper_theory_failure, "Theory verification failure"),
    ("NC10_forge_lower_theory_failure", nc10_forge_lower_theory_failure, "Theory verification failure"),
    ("NC11_duplicate_theory_tag", nc11_duplicate_theory_tag, "Duplicate Theory tag"),
    ("NC12_forge_theory_summary_total", nc12_forge_theory_summary_total, "Theory per-tag sum mismatch"),
    ("NC13_missing_open_6vtx_tag", nc13_missing_open_6vtx_tag, "Missing required Theory tag"),
    ("NC14_dev_frozen_gbin_content_leak", nc14_dev_frozen_gbin_content_leak, "leakage"),
    ("NC15_overlap_borg_dev_frozen_timestamps", nc15_overlap_borg_dev_frozen_timestamps, "overlap"),
    ("NC16_fourth_domain_dev_frozen_leak", nc16_fourth_domain_dev_frozen_leak, "leakage"),
    ("NC17_break_dev_frozen_calibration_match", nc17_break_dev_frozen_calibration_match, "calibration parameter match"),
    ("NC18_forge_calibration_argmax", nc18_forge_calibration_argmax, "argmax"),
    ("NC19_duplicate_calibration_grid_triple", nc19_duplicate_calibration_grid_triple, "Duplicate calibration grid triple"),
    ("NC20_gbin_row_count_mismatch", nc20_gbin_row_count_mismatch, "binding mismatch"),
    ("NC21_corrupt_gbin_payload_and_resign", nc21_corrupt_gbin_payload_and_resign, "Live C++ spot-check mismatch"),
    ("NC22_large_scale_1m_row_mismatch", nc22_large_scale_1m_row_mismatch, "1M-3M"),
    ("NC23_fourth_domain_missing_5_relations", nc23_fourth_domain_missing_5_relations, "5 independent relations"),
    ("NC24_forge_raw_speedup_field", nc24_forge_raw_speedup_field, "Baseline speedup mismatch"),
    ("NC25_forge_gap_split_baseline_speedup", nc25_forge_gap_split_baseline_speedup, "Gap-Split speedup mismatch"),
    ("NC26_forge_mt_8t_runtime", nc26_forge_mt_8t_runtime, "Invalid MT runtime"),
    ("NC27_inject_nan_ratio", nc27_inject_nan_ratio, "Non-finite JSON constant"),
    ("NC28_cross_engine_total_c4_parity", nc28_cross_engine_total_c4_parity, "parity mismatch"),
    ("NC29_forge_duckdb_hash_mismatch", nc29_forge_duckdb_hash_mismatch, "hash/count parity mismatch"),
    ("NC30_mask_duckdb_error_as_timeout", nc30_mask_duckdb_error_as_timeout, "Disallowed DuckDB SQL status"),
    ("NC31_duckdb_contradictory_timeout_bool", nc31_duckdb_contradictory_timeout_bool, "Contradictory DuckDB"),
    ("NC32_duckdb_invalid_timeout_source", nc32_duckdb_invalid_timeout_source, "Invalid DuckDB timeout_source"),
    ("NC33_reintroduce_stale_literature_contradiction", nc33_reintroduce_stale_literature_contradiction, "Stale/contradictory claim"),
    ("NC34_unreplaced_template_placeholder", nc34_unreplaced_template_placeholder, "placeholder"),
    ("NC35_nonzero_half_split_fallback", nc35_nonzero_half_split_fallback, "half_split_fallbacks"),
    ("NC36_dirty_yao_cpu_hygiene", nc36_dirty_yao_cpu_hygiene, "clean_for_timed_benchmarks"),
    ("NC37_low_yao_idle_pct", nc37_low_yao_idle_pct, "min_selected_idle_pct"),
    ("NC38_l2_on_yao_c4_mismatch", nc38_l2_on_yao_c4_mismatch, "L2-on-yao parity mismatch"),
    ("NC39_missing_16t_mt_field", nc39_missing_16t_mt_field, "Invalid MT runtime"),
    ("NC40_duckdb_ext_component_sum_mismatch", nc40_duckdb_ext_component_sum_mismatch, "timing breakdown sum mismatch"),
    ("NC41_cluster_epyc_mixed_into_yao_summary", nc41_cluster_epyc_mixed_into_yao_summary, "Hardware isolation violation"),
    ("NC42_synth_grid_nan_injection", nc42_synth_grid_nan_injection, "Non-finite JSON constant"),
    ("NC43_epyc_c4_parity_tamper", nc43_epyc_c4_parity_tamper, "EPYC scale64 parity mismatch"),
    ("NC44_cluster_id_leak_into_report", nc44_cluster_id_leak_into_report, "Internal cluster identifier"),
    ("NC45_excluded_branch_leak_into_theorems", nc45_excluded_branch_leak_into_theorems, "Rejected excluded branch reference"),
    ("NC46_addons_bio_c4_mismatch", nc46_addons_bio_c4_mismatch, "ENCODE bio witness mismatch"),
    ("NC47_addons_hardware_platform_swap", nc47_addons_hardware_platform_swap, "Step C Platform A isolation tag invalid"),
    ("NC48_epyc_summary_geomean_999x", nc48_epyc_summary_geomean_999x, "EPYC scale64 derived summary geomean_sp_hybrid mismatch"),
    ("NC49_epyc_workload_16t_speedup_999x", nc49_epyc_workload_16t_speedup_999x, "EPYC scale64 derived speedup mismatch"),
    ("NC50_duckdb_hardware_tag_xeon_tamper", nc50_duckdb_hardware_tag_xeon_tamper, "DuckDB hardware_platform invalid"),
    ("NC51_duckdb_timeout_budget_1500s_tamper", nc51_duckdb_timeout_budget_1500s_tamper, "DuckDB timeout_sec != 15.0"),
    ("NC52_encode_non_helly_gt_total_c4", nc52_encode_non_helly_gt_total_c4, "ENCODE bio witness invariant broken"),
    ("NC53_yao_hygiene_host_key_leak", nc53_yao_hygiene_host_key_leak, "Internal hostname key"),
    ("NC54_yao_idle_below_95_pct", nc54_yao_idle_below_95_pct, "min_selected_idle_pct < 95.0%"),
    ("NC55_yao_pinned_core_mismatch", nc55_yao_pinned_core_mismatch, "not verified in check_cpu_hygiene_yao.json"),
    ("NC56_synth_conflate_edge_cap_and_timeout", nc56_synth_conflate_edge_cap_and_timeout, "conflates sweep_csr_gs edge_cap_abort with timeout"),
    ("NC57_k7_stale_123_regression", nc57_k7_stale_123_regression, "stale L2 label hhdg_needs_extension_total=123"),
    ("NC58_upper_bounds_excluded_branch_leak", nc58_upper_bounds_excluded_branch_leak, "Rejected excluded branch reference"),
    ("NC59_real_workload_conflate_edge_cap_timeout", nc59_real_workload_conflate_edge_cap_timeout, "conflates edge_cap_abort with timeout"),
    ("NC60_hybrid_1t_vs_mt_1t_mismatch_rebuilt", nc60_hybrid_1t_vs_mt_1t_mismatch_rebuilt, "hybrid_prod_wall_ms"),
    ("NC61_duckdb_timeout_inflated_ms_rebuilt", nc61_duckdb_timeout_inflated_ms_rebuilt, "DuckDB TIMEOUT row censored ms mismatch"),
    ("NC62_epyc_synth10m_drop_three_densities_rebuilt", nc62_epyc_synth10m_drop_three_densities_rebuilt, "EPYC synth_10m N=10,000,000 missing"),
    ("NC63_forbid_compiled_binary_in_manifest", nc63_forbid_compiled_binary_in_manifest, "Forbidden compiled binary"),
    ("NC64_non_py_user_home_path_leak", nc64_non_py_user_home_path_leak, "Hardcoded absolute path forbidden"),
    ("NC65_quoted_hostname_key_in_markdown", nc65_quoted_hostname_key_in_markdown, "Internal hostname key"),
    ("NC66_tlc_bts_manifest_year_leak", nc66_tlc_bts_manifest_year_leak, "year leakage in tlc_bts_manifest.json"),
    ("NC67_calibration_source_sha_mismatch", nc67_calibration_source_sha_mismatch, "Uniform source SHA mismatch"),
    ("NC68_pure_1t_vs_mt_1t_mismatch_rebuilt", nc68_pure_1t_vs_mt_1t_mismatch_rebuilt, "pure_prod_wall_ms"),
    ("NC69_untracked_venv_pollution", nc69_untracked_venv_pollution, "Forbidden virtual-env"),
    ("NC70_empty_forbidden_bin_dir", nc70_empty_forbidden_bin_dir, "Forbidden compiled binary directory"),
    ("NC71_duckdb_missing_source_sha_binding", nc71_duckdb_missing_source_sha_binding, "Missing uniform source provenance"),
    ("NC72_duckdb_cost_params_mismatch", nc72_duckdb_cost_params_mismatch, "cost_params.n_min"),
    ("NC73_duckdb_timeout_ms_15001_tamper", nc73_duckdb_timeout_ms_15001_tamper, "DuckDB TIMEOUT row censored ms mismatch"),
    ("NC74_empty_k7_atlas_witness_lists", nc74_empty_k7_atlas_witness_lists, "witness list"),
    ("NC75_eadd2_waterfall_negative_ms", nc75_eadd2_waterfall_negative_ms, "Non-positive addon metric"),
    ("NC76_eadd3_csr_abort_tiny_mb", nc76_eadd3_csr_abort_tiny_mb, "implausibly small"),
    ("NC77_eadd1_post_only_hygiene_timestamp", nc77_eadd1_post_only_hygiene_timestamp, "timestamps violate"),
    ("NC78_eadd4_yao_hygiene_post_below_95", nc78_eadd4_yao_hygiene_post_below_95, "min_selected_idle_pct < 95.0%"),
    ("NC79_empty_arbitrary_dir", nc79_empty_arbitrary_dir, "Empty directory"),
    ("NC80_report_inverted_hyb_header", nc80_report_inverted_hyb_header, "Platform A table header"),
    ("NC81_disguised_macho_gz", nc81_disguised_macho_gz, "Forbidden compiled binary/library artifact"),
    ("NC82_nested_sha256sums", nc82_nested_sha256sums, "Untracked file(s) not in SHA256SUMS.txt"),
    ("NC83_nested_venv_dir", nc83_nested_venv_dir, "Forbidden virtual-env or hidden/cache artifact"),
    ("NC84_nested_bin_dir", nc84_nested_bin_dir, "Forbidden compiled binary directory artifact"),
    ("NC85_nested_ds_store", nc85_nested_ds_store, "Forbidden virtual-env or hidden/cache artifact"),
    ("NC86_duckdb_version_mismatch", nc86_duckdb_version_mismatch, "DuckDB version != 2.0.1"),
    ("NC87_duckdb_reps_mismatch", nc87_duckdb_reps_mismatch, "reps != 3"),
    ("NC88_duckdb_timeout_ms_drift", nc88_duckdb_timeout_ms_drift, "DuckDB TIMEOUT row censored ms mismatch"),
    ("NC89_duckdb_ok_exceeds_budget", nc89_duckdb_ok_exceeds_budget, "DuckDB OK runtime exceeds timeout budget"),
    ("NC90_k7_workers_mismatch", nc90_k7_workers_mismatch, "census provenance mismatch"),
    ("NC91_k7_verify_all_masks_false", nc91_k7_verify_all_masks_false, "census provenance mismatch"),
    ("NC92_k7_duplicate_witness_g6", nc92_k7_duplicate_witness_g6, "duplicate witness g6"),
    ("NC93_disguised_macho_fat64", nc93_disguised_macho_fat64, "Forbidden compiled binary/library artifact"),
    ("NC94_disguised_wasm_binary", nc94_disguised_wasm_binary, "Forbidden compiled binary/library artifact"),
    ("NC95_pep604_union_even_with_future", nc95_pep604_union_even_with_future, "PEP 604 union annotation"),
    ("NC96_duckdb_float_reps_fast", nc96_duckdb_float_reps_fast, "DuckDB reps_fast != 3"),
    ("NC97_k7_float_workers", nc97_k7_float_workers, "census provenance mismatch"),
    ("NC98_duckdb_drifted_timeout_sec_and_ms", nc98_duckdb_drifted_timeout_sec_and_ms, "DuckDB timeout_sec != 15.0"),
    ("NC99_duckdb_ok_15000_005_ms", nc99_duckdb_ok_15000_005_ms, "DuckDB OK runtime exceeds timeout budget"),
    ("NC100_sqlite_ok_global_trop_mismatch", nc100_sqlite_ok_global_trop_mismatch, "SQLite3 bit-exact mismatch"),
    ("NC101_sqlite_missing_mode", nc101_sqlite_missing_mode, "SQLite3 modes mismatch"),
    ("NC102_addon_hygiene_selected_cores_mismatch", nc102_addon_hygiene_selected_cores_mismatch, "missing pinned_cores"),
    ("NC103_sqlite_ok_bit_exact_false", nc103_sqlite_ok_bit_exact_false, "SQLite3 OK row missing bit_exact_vs_cyclicfaq=true"),
    ("NC104_duckdb_op_float_reps", nc104_duckdb_op_float_reps, "reps != 3"),
]


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--check-skeleton", action="store_true")
    args = ap.parse_args()

    if len(NEGATIVE_CASES) < 100:
        sys.stderr.write(f"[NEGATIVES_V3 FAIL] Expected >=100 negative cases, got {len(NEGATIVE_CASES)}\n")
        return 1

    if args.check_skeleton:
        with tempfile.TemporaryDirectory(prefix="cfaq_v3_skel_neg_") as td:
            dst = Path(td) / "pkg"
            physical_copy_pkg(ROOT, dst)
            rc, out = run_verifier(dst)
            if rc == 0:
                sys.stderr.write("[NEGATIVES_V3 FAIL] Verifier must fail closed on incomplete package!\n")
                return 1
            print(json.dumps({
                "script": "test_verifier_negatives_v3.py",
                "mode": "-OB" if not __debug__ else "-B",
                "planned_negative_cases": len(NEGATIVE_CASES),
                "verifier_fails_closed_on_incomplete": True,
                "verifier_output": out,
            }, indent=2))
        return 0

    base_rc, base_out = run_verifier(ROOT)
    if base_rc != 0:
        sys.stderr.write(f"[NEGATIVES_V3 FAIL] Clean baseline verification failed before running tamper suite:\n{base_out}\n")
        return 1

    failures = []
    mode_lbl = "-OB" if not __debug__ else "-B"
    print(f"[NEGATIVES_V3] Running {len(NEGATIVE_CASES)} physical-copy negative controls under {mode_lbl}...", flush=True)
    for idx, (name, mutator, expected) in enumerate(NEGATIVE_CASES, start=1):
        with tempfile.TemporaryDirectory(prefix=f"cfaq_v3_{name}_") as td:
            dst = Path(td) / "pkg"
            physical_copy_pkg(ROOT, dst)
            mutator(dst)
            rc, out = run_verifier(dst)
            if rc == 0 or expected not in out:
                failures.append((name, rc, expected, out))
                print(f"  [FAIL {idx:02d}/{len(NEGATIVE_CASES)}] {name}: rc={rc}, expected='{expected}', got='{out}'", flush=True)
            else:
                print(f"  [PASS {idx:02d}/{len(NEGATIVE_CASES)}] {name}: blocked ({expected})", flush=True)

    if failures:
        sys.stderr.write(f"[NEGATIVES_V3 FAIL] {len(failures)}/{len(NEGATIVE_CASES)} negative controls escaped!\n")
        return 1

    print(f"[NEGATIVES_V3 PASS] {len(NEGATIVE_CASES)}/{len(NEGATIVE_CASES)} negative controls caught cleanly under {mode_lbl}!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
