#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Independent Zero-Escape Fail-Closed Audit Verifier for CyclicFAQ-v3 (R3 Pure-Source Freeze).

100% self-contained (zero user-home paths, zero bare `assert` statements,
zero prebuilt binaries allowed in package except vendored libduckdb,
runs identically under BOTH `python3 -B` and `python3 -OB`).
"""
import argparse
import array
import ast
import csv
import hashlib
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

DEFAULT_ROOT = Path(__file__).resolve().parent

L2_WORKLOAD_IDS = {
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
}

V3_NEW_WORKLOAD_IDS = {
    "ENCODE-W1_k562_by_chrom",
    "ENCODE-W2_k562_genome",
    "ENCODE-W3_k562_cis50kb",
    "ENCODE-W4_k562_tad500kb",
    "ENCODE-W5_k562_cohesin_tad250kb",
    "TLC-W8_3wk_by_PU",
}

ALL_V3_WORKLOAD_IDS = L2_WORKLOAD_IDS | V3_NEW_WORKLOAD_IDS
BORG_WORKLOAD_IDS = {w for w in ALL_V3_WORKLOAD_IDS if w.startswith("BORG-")}
CITYWIDE_WORKLOAD_IDS = {"TLC-W7_1d_citywide", "BTS-W6_1mo_delayed15_citywide"}
TLC_6_IDS = {f"TLC-W{i}_{suf}" for i, suf in (
    (1, "1d_by_PU"),
    (2, "1d_peak_by_PU"),
    (3, "1d_by_PU_DO"),
    (4, "1d_peak_citywide"),
    (5, "1mo_airport_by_day"),
    (6, "7d_by_PU"),
)}
BTS_5_IDS = {f"BTS-W{i}_{suf}" for i, suf in (
    (1, "1d_by_carrier"),
    (2, "7d_by_carrier"),
    (3, "7d_by_origin"),
    (4, "7d_by_carrier_origin"),
    (5, "1mo_delayed15_by_carrier"),
)}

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
EXPECTED_SYNTH10M_NS = [100000, 300000, 1000000, 3000000, 10000000]
EXPECTED_SYNTH10M_DS = [5, 50, 500, 5000]

ALLOWED_VENDOR_BINARIES = {"duckdb_ext/vendor/libduckdb.dylib"}
BINARY_DATA_SUFFIXES = (".gbin", ".gz")
BINARY_BUILD_SUFFIXES = (".pyc", ".pyo", ".o", ".a", ".so", ".dylib", ".duckdb_extension", ".out", ".exe", ".dll")

REQUIRED_LOWER_TAGS = {
    "V3-ATLAS-143": 143,
    "V3-ATLAS-24-32": 56,
    "V3-HEREDITARY-42-CNT": 630,
    "V3-HEREDITARY-42-TROP": 1050,
    "V3-C5-CNT": 60,
    "V3-C5-TROP": 60,
    "V3-C6-CNT": 60,
    "V3-C6-TROP": 60,
    "V3-C7-CNT": 40,
    "V3-C7-TROP": 40,
    "V3-C8-CNT": 40,
    "V3-C8-TROP": 40,
    "V3-C9-CNT": 40,
    "V3-C9-TROP": 40,
    "V3-C4TO6-CNT": 205,
    "V3-C4-UNCOLORED": 69,
    "V3-OPP-C4-CNT": 250,
    "V3-OPP-C4-TROP": 250,
    "V3-CIRC-C4-1324a": 250,
    "V3-CIRC-C4-1324b": 250,
    "V3-CIRC-C4-TROP": 250,
    "V3-V7-HHDG-FRONTIER": 140,
    "V3-LOWER-GUARDS": 30,
}

REQUIRED_UPPER_TAGS = {
    "UNIT-TIE-NEG": 340,
    "UNIT-ADVERSARIAL": 53,
    "V3-OPEN1..5": 2590,
    "V3-MARG1..4": 1660,
    "V3-BCT1..4": 900,
    "V3-BCT-MULTIHOP-CIRCUIT": 484,
    "V3-COGR1..4": 1240,
    "V3-GEN-COGR": 1960,
    "V3-CDQ-K24-REPRO": 4,
}

TAG_RE = re.compile(r"^\[([A-Za-z0-9_+.-]+)\]\s+(.+?):\s+fails=(\d+)/(\d+)\s*$")
SUMMARY_RE = re.compile(r"^\[SUMMARY\]\s+total_trials=(\d+)\s+total_failures=(\d+)(?:\s+half_split_fallbacks=(\d+))?\s*$")
ALT_SUMMARY_RE = re.compile(r"^ALL\s+.+?CHECKS PASSED:\s+(\d+)/(\d+)\s+failures\.\s*$")


def fail(msg: str) -> None:
    sys.stderr.write(f"[VERIFY_V3 FAIL] {msg}\n")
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
        fail(f"Non-finite value at {label}: {val}")
    return fval


def approx_eq(a: float, b: float, rel: float = 1e-3, abs_tol: float = 1e-4) -> bool:
    return abs(a - b) <= max(abs_tol, rel * max(abs(a), abs(b)))


def geomean_strict(vals: list[float], label: str) -> float:
    if not vals:
        fail(f"Empty list for geomean at {label}")
    acc = 0.0
    for v in vals:
        fv = ensure_finite(v, label)
        if fv <= 0.0:
            fail(f"Non-positive value {fv} for geomean at {label}")
        acc += math.log(fv)
    return math.exp(acc / float(len(vals)))


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            b = f.read(1 << 16)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def is_compiled_binary_bytes(path: Path) -> bool:
    try:
        hdr = path.read_bytes()[:64]
    except OSError:
        return False
    if len(hdr) >= 2 and hdr[:2] == b"MZ" and (b"\x00" in hdr or path.name.endswith((".gz", ".gbin", ".exe", ".dll"))):
        return True
    if len(hdr) < 4:
        return False
    mag4 = hdr[:4]
    return mag4 in (
        b"\x7fELF",
        b"\xcf\xfa\xed\xfe",
        b"\xfe\xed\xfa\xcf",
        b"\xce\xfa\xed\xfe",
        b"\xfe\xed\xfa\xce",
        b"\xca\xfe\xba\xbe",
        b"\xbe\xba\xfe\xca",
        b"\xca\xfe\xba\xbf",
        b"\xbf\xba\xfe\xca",
        b"\x00asm",
    ) or hdr[:8] == b"!<arch>\n"


def read_gbin_meta(path: Path) -> tuple[int, int, str]:
    """Read binary .gbin header + grp[N] directly from disk, verifying exact byte length."""
    data = path.read_bytes()
    if len(data) < 4:
        fail(f"Truncated .gbin file: {path}")
    n = struct.unpack("<i", data[:4])[0]
    expected_bytes = 4 + 22 * n
    if n <= 0 or len(data) != expected_bytes:
        fail(f"Corrupt .gbin size for {path.name}: N={n}, len={len(data)}, expected={expected_bytes}")
    grp = array.array("i")
    grp.frombytes(data[4 : 4 + 4 * n])
    if sys.byteorder != "little":
        grp.byteswap()
    num_groups = len(set(grp))
    digest = hashlib.sha256(data).hexdigest()
    return n, num_groups, digest


def build_nonbinary_leak_regex() -> re.Pattern:
    users_pat = "/" + "Users" + "/"
    home_pat = "/" + "home" + "/"
    excl_branch_tok = "str" + "etch_"
    host_quoted = chr(34) + "ho" + "st" + chr(34)
    node_pat = r"(?<![a-zA-Z0-9])" + chr(99) + r"02(?:[nN]\d+|(?![a-fA-F0-9]{6,}))"
    user_pat = "yu" + "lin"
    org_pat = r"(?<![a-zA-Z])" + "comp" + "any"
    job_pat = "slurm_" + "job_id"
    id_pat = "193" + "141"
    yao_node_pat = "ya" + "o-gpu" + r"\d*"
    parts = (
        f"(?P<users>{re.escape(users_pat)})"
        f"|(?P<home>{re.escape(home_pat)})"
        f"|(?P<stretch>{re.escape(excl_branch_tok)})"
        f"|(?P<hostq>{re.escape(host_quoted)})"
        f"|(?P<node>{node_pat})"
        f"|(?P<user>{user_pat})"
        f"|(?P<org>{org_pat})"
        f"|(?P<job>{job_pat})"
        f"|(?P<id>{id_pat})"
        f"|(?P<yaonode>{yao_node_pat})"
    )
    return re.compile(parts, re.IGNORECASE)


def check_nonbinary_text(rel: str, txt: str, leak_re: re.Pattern) -> None:
    m = leak_re.search(txt)
    if not m:
        return
    grp = m.lastgroup
    tok = m.group(0)
    if grp in ("users", "home"):
        fail(f"Hardcoded absolute path forbidden ({tok}) in {rel}")
    if grp == "stretch":
        fail(f"Rejected excluded branch reference ({tok}) leaked into {rel}")
    if grp == "hostq":
        fail(f"Internal hostname key literal leaked ({tok}) into {rel}")
    fail(f"Internal cluster identifier `{tok}` leaked into {rel}")


def check_py_hygiene(root: Path) -> int:
    forbid_l1 = "CyclicFAQ-" + "L1/"
    forbid_l2 = "CyclicFAQ-" + "L2/"
    leak_re = build_nonbinary_leak_regex()
    checked = 0
    for p in sorted(root.rglob("*.py")):
        rel_parts = p.relative_to(root).parts
        if "__pycache__" in rel_parts or ".venv" in rel_parts:
            fail(f"Forbidden virtual-env or bytecode cache artifact `{p.relative_to(root)}` inside pure-source package")
        txt = p.read_text(encoding="utf-8")
        try:
            tree = ast.parse(txt, filename=str(p))
        except SyntaxError as exc:
            fail(f"SyntaxError in {p}: {exc}")
        for node in ast.walk(tree):
            if isinstance(node, ast.Assert):
                fail(f"Bare `assert` forbidden (found in {p.relative_to(root)}:{node.lineno})")
            if (
                isinstance(node, ast.Call)
                and isinstance(node.func, ast.Name)
                and node.func.id in ("isinstance", "issubclass")
                and len(node.args) >= 2
            ):
                if any(isinstance(sub, ast.BinOp) and isinstance(sub.op, ast.BitOr) for sub in ast.walk(node.args[1])):
                    fail(f"Python 3.10+ runtime union in {node.func.id}() forbidden ({p.relative_to(root)}:{node.lineno})")
            if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
                anns = [a.annotation for a in (node.args.posonlyargs + node.args.args + node.args.kwonlyargs) if a.annotation]
                if node.args.vararg and node.args.vararg.annotation:
                    anns.append(node.args.vararg.annotation)
                if node.args.kwarg and node.args.kwarg.annotation:
                    anns.append(node.args.kwarg.annotation)
                if node.returns:
                    anns.append(node.returns)
                for ann in anns:
                    if any(isinstance(sub, ast.BinOp) and isinstance(sub.op, ast.BitOr) for sub in ast.walk(ann)):
                        fail(f"PEP 604 union annotation forbidden for Python 3.9.6 compatibility ({p.relative_to(root)}:{node.lineno})")
            if isinstance(node, ast.AnnAssign):
                if any(isinstance(sub, ast.BinOp) and isinstance(sub.op, ast.BitOr) for sub in ast.walk(node.annotation)):
                    fail(f"PEP 604 union annotation forbidden for Python 3.9.6 compatibility ({p.relative_to(root)}:{node.lineno})")
        rel = p.relative_to(root).as_posix()
        check_nonbinary_text(rel, txt, leak_re)
        if forbid_l1 in txt or forbid_l2 in txt:
            fail(f"External L1/L2 hardcoded dependency forbidden in {rel}")
        checked += 1
    return checked


def check_sha256_manifest(root: Path) -> int:
    manifest = root / "SHA256SUMS.txt"
    if not manifest.is_file():
        fail(f"Missing manifest: {manifest}")
    entries = {}
    for line in manifest.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        m = re.match(r"^([0-9a-f]{64})  (.+)$", line)
        if not m:
            fail(f"Malformed SHA256SUMS line: {line}")
        digest, rel = m.group(1), m.group(2)
        if rel in entries:
            fail(f"Duplicate SHA256SUMS entry: {rel}")
        entries[rel] = digest

    forbid_excl_dir = "str" + "etch"
    forbid_lit_raw = "lit_v3_" + "raw"
    forbid_pre_g2 = "pre_" + "g2_"
    leak_re = build_nonbinary_leak_regex()

    actual_files = {}
    for p in sorted(root.rglob("*")):
        rel_parts = p.relative_to(root).parts
        rel = p.relative_to(root).as_posix()
        if p.is_symlink():
            fail(f"Forbidden symlink `{rel}` inside pure-source package")
        if any(part.startswith(".venv") or part == "__pycache__" or part == ".DS_Store" for part in rel_parts):
            fail(f"Forbidden virtual-env or hidden/cache artifact `{rel}` inside pure-source package")
        if any(part == "bin" for part in rel_parts):
            fail(f"Forbidden compiled binary directory artifact `{rel}` inside pure-source package")
        if any(part.endswith(".dSYM") for part in rel_parts):
            fail(f"Forbidden DWARF debug bundle `{rel}` inside pure-source package")
        if forbid_excl_dir in rel or forbid_lit_raw in rel or forbid_pre_g2 in rel:
            fail(f"Forbidden draft/excluded path `{rel}` inside frozen package")
        if p.is_dir():
            if not any(p.iterdir()):
                fail(f"Empty directory `{rel}` forbidden inside pure-source package")
            continue
        if not p.is_file():
            fail(f"Non-regular path `{rel}` forbidden inside pure-source package")
        if p == manifest:
            continue
        if rel not in ALLOWED_VENDOR_BINARIES:
            if p.name.endswith(BINARY_BUILD_SUFFIXES) or is_compiled_binary_bytes(p):
                fail(f"Forbidden compiled binary/library artifact `{rel}` inside pure-source package")
            if p.name.endswith(".gz"):
                if rel_parts[:3] != ("raw_data", "domain4", "encode_k562"):
                    fail(f"Unexpected .gz binary path `{rel}` outside raw_data/domain4/encode_k562/")
                if p.read_bytes()[:2] != b"\x1f\x8b":
                    fail(f"Corrupt or disguised .gz file `{rel}` missing gzip magic")
            if p.name.endswith(".gbin"):
                if rel_parts[0] not in ("data_dev", "data_frozen"):
                    fail(f"Unexpected .gbin file `{rel}` outside data_dev/data_frozen/")
                read_gbin_meta(p)
        actual_files[rel] = p

    missing_from_manifest = sorted(set(actual_files.keys()) - set(entries.keys()))
    if missing_from_manifest:
        fail(f"Untracked file(s) not in SHA256SUMS.txt: {missing_from_manifest[:5]}")

    missing_on_disk = sorted(set(entries.keys()) - set(actual_files.keys()))
    if missing_on_disk:
        fail(f"Manifest entry missing on disk: {missing_on_disk[:5]}")

    for rel, expected_sha in entries.items():
        p = actual_files[rel]
        got = sha256_file(p)
        if got != expected_sha:
            fail(f"SHA-256 mismatch for {rel}: expected {expected_sha}, got {got}")
        if rel not in ALLOWED_VENDOR_BINARIES and not p.name.endswith(BINARY_DATA_SUFFIXES):
            txt = p.read_text(encoding="utf-8", errors="replace")
            check_nonbinary_text(rel, txt, leak_re)

    return len(entries)


def check_gbin_binding_and_disjointness(root: Path) -> dict:
    meta = {"dev": {}, "frozen": {}}
    dev_shas = {}
    for split in ("dev", "frozen"):
        gbins = sorted((root / f"data_{split}").glob("*.gbin"))
        if len(gbins) != len(ALL_V3_WORKLOAD_IDS):
            fail(f"Expected {len(ALL_V3_WORKLOAD_IDS)} .gbin files in data_{split}, got {len(gbins)}")
        found_ids = {p.stem for p in gbins}
        if found_ids != ALL_V3_WORKLOAD_IDS:
            fail(f"data_{split} workload mismatch: missing={sorted(ALL_V3_WORKLOAD_IDS - found_ids)}, extra={sorted(found_ids - ALL_V3_WORKLOAD_IDS)}")
        for p in gbins:
            wid = p.stem
            n, ng, digest = read_gbin_meta(p)
            meta[split][wid] = {"total_rows": n, "num_groups": ng, "sha256": digest}
            if split == "dev":
                dev_shas[digest] = p.name
            elif digest in dev_shas:
                fail(f"DEV/FROZEN content-level .gbin leakage! frozen/{p.name} == dev/{dev_shas[digest]} (sha256={digest})")

    bm_dev = load_strict_json(root / "data_dev" / "borg_manifest.json")
    bm_fz = load_strict_json(root / "data_frozen" / "borg_manifest.json")
    if not (int(bm_fz["t_min_us"]) > int(bm_dev["t_max_us"])):
        fail(f"Borg DEV/FROZEN timestamp overlap! dev_max={bm_dev['t_max_us']} frozen_min={bm_fz['t_min_us']}")
    for split_name, bm in (("dev", bm_dev), ("frozen", bm_fz)):
        bw_m = bm.get("workloads", {})
        if set(bw_m.keys()) != BORG_WORKLOAD_IDS:
            fail(f"{split_name}/borg_manifest.json workload set mismatch")
        for wid in sorted(BORG_WORKLOAD_IDS):
            w_m = bw_m[wid]
            gm = meta[split_name][wid]
            if int(w_m.get("total_rows", -1)) != gm["total_rows"] or int(w_m.get("num_groups", -1)) != gm["num_groups"]:
                fail(f"{split_name}/borg_manifest.json {wid} row/group mismatch vs .gbin")

    tb_dev = load_strict_json(root / "data_dev" / "tlc_bts_manifest.json")
    tb_fz = load_strict_json(root / "data_frozen" / "tlc_bts_manifest.json")
    if int(tb_dev.get("tlc_year", 0)) == int(tb_fz.get("tlc_year", 0)):
        fail(f"TLC DEV/FROZEN year leakage in tlc_bts_manifest.json: dev={tb_dev.get('tlc_year')} frozen={tb_fz.get('tlc_year')}")
    if int(tb_dev.get("bts_year", 0)) == int(tb_fz.get("bts_year", 0)):
        fail(f"BTS DEV/FROZEN year leakage in tlc_bts_manifest.json: dev={tb_dev.get('bts_year')} frozen={tb_fz.get('bts_year')}")
    for split_name, tb in (("dev", tb_dev), ("frozen", tb_fz)):
        tb_w = tb.get("workloads", {})
        if set(tb_w.keys()) != (TLC_6_IDS | BTS_5_IDS):
            fail(f"{split_name}/tlc_bts_manifest.json workload set mismatch")
        for wid in sorted(TLC_6_IDS | BTS_5_IDS):
            wm = tb_w[wid]
            gm = meta[split_name][wid]
            exp_year = int(tb["tlc_year"]) if wid.startswith("TLC-") else int(tb["bts_year"])
            if int(wm.get("year", -1)) != exp_year:
                fail(f"{split_name}/tlc_bts_manifest.json {wid} year mismatch: got={wm.get('year')} expected={exp_year}")
            if int(wm.get("total_rows", -1)) != gm["total_rows"] or int(wm.get("num_groups", -1)) != gm["num_groups"]:
                fail(f"{split_name}/tlc_bts_manifest.json {wid} row/group mismatch vs .gbin")

    cw_dev = load_strict_json(root / "data_dev" / "citywide_manifest.json")
    cw_fz = load_strict_json(root / "data_frozen" / "citywide_manifest.json")
    for split_name, cwm in (("dev", cw_dev), ("frozen", cw_fz)):
        cw_w = cwm.get("workloads", {})
        if set(cw_w.keys()) != CITYWIDE_WORKLOAD_IDS:
            fail(f"{split_name}/citywide_manifest.json workload set mismatch")
        for wid in sorted(CITYWIDE_WORKLOAD_IDS):
            wm = cw_w[wid]
            gm = meta[split_name][wid]
            if int(wm.get("total_rows", -1)) != gm["total_rows"] or int(wm.get("num_groups", -1)) != gm["num_groups"]:
                fail(f"{split_name}/citywide_manifest.json {wid} row/group mismatch vs .gbin")

    bed_dir = root / "raw_data" / "domain4" / "encode_k562"
    bed_shas = {}
    for p in sorted(bed_dir.glob("*.bed.gz")):
        bed_shas[p.stem.replace(".bed", "")] = sha256_file(p)

    v3_dev = load_strict_json(root / "data_dev" / "v3_manifest.json")
    v3_fz = load_strict_json(root / "data_frozen" / "v3_manifest.json")
    for w_enc in ("ENCODE-W1_k562_by_chrom", "ENCODE-W2_k562_genome", "ENCODE-W3_k562_cis50kb"):
        ed = v3_dev.get("v3_new_workloads", {}).get(w_enc, {})
        ef = v3_fz.get("v3_new_workloads", {}).get(w_enc, {})
        if ed.get("r5_is_distinct_relations") is not True or ef.get("r5_is_distinct_relations") is not True:
            fail(f"{w_enc} must verify 5 independent relations (r5_is_distinct_relations=True)")
        if len(ed.get("relations_r4", [])) != 4 or len(ef.get("relations_r4", [])) != 4:
            fail(f"{w_enc} must list all 4 distinct r4 roles")
        if len(ed.get("relations_r5", [])) != 5 or len(ef.get("relations_r5", [])) != 5:
            fail(f"{w_enc} must list all 5 independent ENCODE relations")
        if ed.get("partition") == ef.get("partition") or not ed.get("partition") or not ef.get("partition"):
            fail(f"{w_enc} DEV/FROZEN chromosome partition leakage: dev={ed.get('partition')} frozen={ef.get('partition')}")
        if int(ed.get("total_rows", 0)) != meta["dev"][w_enc]["total_rows"] or int(ef.get("total_rows", 0)) != meta["frozen"][w_enc]["total_rows"]:
            fail(f"{w_enc} manifest row count mismatch vs .gbin")
        if str(ed.get("sha256", "")) != meta["dev"][w_enc]["sha256"] or str(ef.get("sha256", "")) != meta["frozen"][w_enc]["sha256"]:
            fail(f"{w_enc} manifest sha256 mismatch vs .gbin")
        for split_name, ev in (("dev", ed), ("frozen", ef)):
            srcs = ev.get("source_sha256", {})
            if len(srcs) != 5:
                fail(f"{split_name}/{w_enc} source_sha256 must bind 5 raw BED tracks")
            for tk, tsha in srcs.items():
                if tk not in bed_shas or str(tsha) != bed_shas[tk]:
                    fail(f"{split_name}/{w_enc} source_sha256 mismatch vs raw BED `{tk}`")

    for w_tad in ("ENCODE-W4_k562_tad500kb", "ENCODE-W5_k562_cohesin_tad250kb"):
        ed = v3_dev.get("v3_new_workloads", {}).get(w_tad, {})
        ef = v3_fz.get("v3_new_workloads", {}).get(w_tad, {})
        if ed.get("r4_is_distinct_relations") is not True or ef.get("r4_is_distinct_relations") is not True:
            fail(f"{w_tad} must verify 4 independent BED relations (r4_is_distinct_relations=True)")
        if ed.get("duration_binned") is not False or ef.get("duration_binned") is not False:
            fail(f"{w_tad} must confirm duration_binned=False")
        if ed.get("partition") == ef.get("partition") or not ed.get("partition") or not ef.get("partition"):
            fail(f"{w_tad} DEV/FROZEN chromosome partition leakage")
        if int(ed.get("total_rows", 0)) != meta["dev"][w_tad]["total_rows"] or int(ef.get("total_rows", 0)) != meta["frozen"][w_tad]["total_rows"]:
            fail(f"{w_tad} manifest row count mismatch vs .gbin")
        if str(ed.get("sha256", "")) != meta["dev"][w_tad]["sha256"] or str(ef.get("sha256", "")) != meta["frozen"][w_tad]["sha256"]:
            fail(f"{w_tad} manifest sha256 mismatch vs .gbin")
        for split_name, ev in (("dev", ed), ("frozen", ef)):
            srcs = ev.get("source_sha256", {})
            if len(srcs) != 4:
                fail(f"{split_name}/{w_tad} source_sha256 must bind 4 raw BED tracks")
            for tk, tsha in srcs.items():
                if tk not in bed_shas or str(tsha) != bed_shas[tk]:
                    fail(f"{split_name}/{w_tad} source_sha256 mismatch vs raw BED `{tk}`")

    for split_name, vm in (("dev", v3_dev), ("frozen", v3_fz)):
        tlc8 = vm.get("v3_new_workloads", {}).get("TLC-W8_3wk_by_PU", {})
        n8 = int(tlc8.get("total_rows", 0))
        if n8 < 1_000_000 or n8 > 3_500_000 or n8 != meta[split_name]["TLC-W8_3wk_by_PU"]["total_rows"]:
            fail(f"{split_name}/TLC-W8_3wk_by_PU 1M-3M row count invalid or mismatched: manifest={n8}, gbin={meta[split_name]['TLC-W8_3wk_by_PU']['total_rows']}")
    if int(v3_dev["v3_new_workloads"]["TLC-W8_3wk_by_PU"].get("year", 0)) == int(v3_fz["v3_new_workloads"]["TLC-W8_3wk_by_PU"].get("year", 0)):
        fail("TLC-W8_3wk_by_PU DEV/FROZEN year leakage")

    return meta


def check_matching_source_shas(obj: dict, label: str, eng_sha: str, bench_sha: str, require_both: bool) -> None:
    for key, exp in (("engine_v3_hpp_sha256", eng_sha), ("bench_v3_cpp_sha256", bench_sha)):
        if key not in obj:
            if require_both:
                fail(f"Missing uniform source provenance `{key}` in {label}")
            continue
        got = str(obj.get(key, ""))
        if got != exp:
            fail(f"Uniform source SHA mismatch `{key}` in {label}: got={got}, expected={exp}")


def parse_and_verify_theory_log(path: Path, required_tags: dict[str, int], label: str) -> dict:
    if not path.is_file():
        fail(f"Missing {label} theory verification log: {path}")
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
            fails_n, trials_n = int(f_str), int(t_str)
            if tag in tags:
                fail(f"Duplicate Theory tag `{tag}` in {path.name}")
            if trials_n <= 0 or fails_n != 0:
                fail(f"Theory verification failure in {path.name} `{tag}`: {fails_n}/{trials_n}")
            tags[tag] = {"desc": desc, "fails": fails_n, "trials": trials_n}
            sum_trials += trials_n
            sum_fails += fails_n
            continue
        sm = SUMMARY_RE.match(line)
        if sm:
            summary_trials, summary_fails = int(sm.group(1)), int(sm.group(2))
            if sm.group(3) is not None and int(sm.group(3)) != 0:
                fail(f"Non-zero half_split_fallbacks in {path.name}: {sm.group(3)}")
            continue
        am = ALT_SUMMARY_RE.match(line)
        if am:
            summary_fails, summary_trials = int(am.group(1)), int(am.group(2))

    if not tags:
        fail(f"Theory log {path.name} has zero parsed tags")
    if summary_trials is None or summary_fails is None:
        fail(f"Theory log {path.name} missing summary line")
    if summary_fails != 0 or sum_fails != 0 or sum_trials != summary_trials:
        fail(
            f"Theory per-tag sum mismatch in {path.name}: sum={sum_fails}/{sum_trials} "
            f"vs summary={summary_fails}/{summary_trials}"
        )
    for req_tag, min_trials in required_tags.items():
        if req_tag not in tags:
            fail(f"Missing required Theory tag `{req_tag}` in {path.name}")
        if tags[req_tag]["trials"] < min_trials:
            fail(f"Theory tag `{req_tag}` trials {tags[req_tag]['trials']} < {min_trials}")

    return {"total_trials": summary_trials, "total_failures": summary_fails, "tags": tags}


def check_theory_and_summary(root: Path, summary: dict) -> None:
    up = parse_and_verify_theory_log(root / "upper_verification.log", REQUIRED_UPPER_TAGS, "upper")
    lo = parse_and_verify_theory_log(root / "lower_verification.log", REQUIRED_LOWER_TAGS, "lower")
    th = summary.get("theory", {})
    for key, parsed in (("upper", up), ("lower", lo)):
        got = th.get(key, {})
        if int(got.get("total_trials", -1)) != parsed["total_trials"] or int(got.get("total_failures", -1)) != 0:
            fail(f"SUMMARY.json theory.{key} totals mismatch vs verification log")
        if got.get("tags") != parsed["tags"]:
            fail(f"SUMMARY.json theory.{key}.tags mismatch vs verification log")


def check_calibration(root: Path, summary: dict, gbin_meta: dict, eng_sha: str, bench_sha: str) -> dict:
    cal = load_strict_json(root / "raw_data" / "dev_calibration.json")
    if str(cal.get("split", "")) != "dev":
        fail(f"DEV-only calibration split invalid: got={cal.get('split')}")
    check_matching_source_shas(cal, "raw_data/dev_calibration.json", eng_sha, bench_sha, require_both=True)

    argv = cal.get("command_argv")
    if isinstance(argv, list):
        argv_txt = " ".join(str(x) for x in argv)
    elif isinstance(argv, str):
        argv_txt = argv
    else:
        argv_txt = ""
    if not argv_txt or "calibrate" not in argv_txt:
        fail("dev_calibration.json missing valid `command_argv` referencing `calibrate`")
    if "data_frozen" in argv_txt or "frozen" in argv_txt.lower():
        fail(f"DEV calibration command_argv must never touch frozen data: {argv_txt}")

    wm_raw = cal.get("workloads_meta")
    if isinstance(wm_raw, list):
        wm_map = {str(item.get("wid", "")): item for item in wm_raw if isinstance(item, dict)}
    elif isinstance(wm_raw, dict):
        wm_map = wm_raw
    else:
        wm_map = {}
    if set(wm_map.keys()) != ALL_V3_WORKLOAD_IDS:
        fail(f"dev_calibration.json workloads_meta must cover exact {len(ALL_V3_WORKLOAD_IDS)} DEV workloads, got {len(wm_map)}")
    for wid in sorted(ALL_V3_WORKLOAD_IDS):
        entry = wm_map[wid]
        gm = gbin_meta["dev"][wid]
        if (
            str(entry.get("gbin_sha256", "")) != gm["sha256"]
            or int(entry.get("total_rows", -1)) != gm["total_rows"]
            or int(entry.get("num_groups", -1)) != gm["num_groups"]
        ):
            fail(f"dev_calibration.json workloads_meta `{wid}` does not bind DEV .gbin metadata")

    grid = cal.get("dev_calibration_grid", [])
    if not grid:
        fail("Empty dev_calibration_grid in dev_calibration.json")
    seen_stage_triples = set()
    best_row = None
    best_score = -1e18
    for idx, row in enumerate(grid):
        st = int(row.get("stage", 2))
        nm = int(row["n_min"])
        cw = ensure_finite(row["c_wedge"], f"cal[{idx}].c_wedge")
        co = ensure_finite(row["c_opp"], f"cal[{idx}].c_opp")
        cp = ensure_finite(row["c_pure"], f"cal[{idx}].c_pure")
        triple = (nm, round(cw, 6), round(co, 6), round(cp, 6))
        if (st, triple) in seen_stage_triples:
            fail(f"Duplicate calibration grid triple (per stage) found: {(st, triple)}")
        seen_stage_triples.add((st, triple))
        mr = ensure_finite(row["min_speedup_ratio"], f"cal[{idx}].min_speedup_ratio")
        mref = ensure_finite(row.get("min_ref_ratio", mr), f"cal[{idx}].min_ref_ratio")
        gm_v = ensure_finite(row["geomean_speedup_lb"], f"cal[{idx}].geomean_speedup_lb")
        sc = ensure_finite(row["score"], f"cal[{idx}].score")
        expected_sc = (
            (100.0 if mr >= 0.95 else 0.0)
            + (50.0 if ("min_ref_ratio" in row and mref >= 0.90) else 0.0)
            + mref * 20.0
            + gm_v * 5.0
        )
        if abs(sc - expected_sc) > 0.02:
            fail(f"Calibration score formula mismatch at {(st, triple)}: got={sc}, expected={expected_sc}")
        if st == 2 and sc > best_score:
            best_score = sc
            best_row = triple

    sel = (
        int(cal["selected_n_min"]),
        round(ensure_finite(cal["selected_c_wedge"], "selected_c_wedge"), 6),
        round(ensure_finite(cal["selected_c_opp"], "selected_c_opp"), 6),
        round(ensure_finite(cal["selected_c_pure"], "selected_c_pure"), 6),
    )
    if sel != best_row:
        fail(f"Calibration selected argmax mismatch: selected={sel} vs true argmax={best_row}")
    sc_sum = summary.get("calibration", {})
    if int(sc_sum.get("selected_n_min", -1)) != sel[0]:
        fail("SUMMARY.json calibration.selected_n_min mismatch")
    return cal


def check_cpp_split(root: Path, split: str, gbin_meta: dict, cal: dict, summary: dict, eng_sha: str, bench_sha: str) -> dict:
    payload = load_strict_json(root / "raw_data" / f"cpp_v3_{split}.json")
    check_matching_source_shas(payload, f"cpp_v3_{split}.json", eng_sha, bench_sha, require_both=False)
    for k, dk in (
        ("n_min", "selected_n_min"),
        ("c_wedge", "selected_c_wedge"),
        ("c_opp", "selected_c_opp"),
        ("c_pure", "selected_c_pure"),
    ):
        if k not in payload:
            fail(f"Missing calibrated param `{k}` in cpp_v3_{split}.json")
        if abs(ensure_finite(payload[k], f"{split}.{k}") - ensure_finite(cal[dk], dk)) > 1e-6:
            fail(f"DEV/FROZEN calibration parameter match failed on {split}.{k}")

    base_to = ensure_finite(payload["base_timeout_ms"], f"{split}.base_timeout_ms")
    if not approx_eq(base_to, 10000.0, rel=1e-6, abs_tol=1e-3):
        fail(f"Unexpected base_timeout_ms on {split}: {base_to}")

    workloads = payload.get("workloads", {})
    if set(workloads.keys()) != ALL_V3_WORKLOAD_IDS:
        fail(f"cpp_v3_{split}.json workload set mismatch")

    sum_w = summary.get("splits", {}).get(split, {}).get("workloads", {})
    for wid in sorted(ALL_V3_WORKLOAD_IDS):
        w = workloads[wid]
        gm = gbin_meta[split][wid]
        if str(w["gbin_sha256"]) != gm["sha256"]:
            fail(f".gbin sha256 binding mismatch on {split}/{wid}")
        if int(w["total_rows"]) != gm["total_rows"] or int(w["num_groups"]) != gm["num_groups"]:
            fail(f".gbin row/group binding mismatch on {split}/{wid}")
        if int(w["active_c4_groups"]) > gm["num_groups"]:
            fail(f"active_c4_groups > num_groups on {split}/{wid}")

        pure_ms = ensure_finite(w["pure_prod_wall_ms"], f"{split}/{wid}/pure_prod_wall_ms")
        hyb_ms = ensure_finite(w["hybrid_prod_wall_ms"], f"{split}/{wid}/hybrid_prod_wall_ms")
        if pure_ms <= 0.0 or hyb_ms <= 0.0:
            fail(f"Non-positive wall_ms on {split}/{wid}")

        for mode_k in ("mt_hybrid_wall_ms", "mt_pure_wall_ms", "mt_fs_wedge_gs_wall_ms", "mt_opp_rank_gs_wall_ms", "mt_sweep_csr_gs_wall_ms"):
            mt = w.get(mode_k, {})
            for tk in ("1T", "2T", "4T", "8T", "16T"):
                if tk not in mt:
                    fail(f"Invalid MT runtime on {split}/{wid}/{mode_k}.{tk}")
                mv = ensure_finite(mt.get(tk), f"{split}/{wid}/{mode_k}.{tk}")
                if mv <= 0.0:
                    fail(f"Invalid MT runtime on {split}/{wid}/{mode_k}.{tk}")

        mt_p1 = ensure_finite(w["mt_pure_wall_ms"]["1T"], f"{split}/{wid}/mt_pure_1T")
        mt_h1 = ensure_finite(w["mt_hybrid_wall_ms"]["1T"], f"{split}/{wid}/mt_hybrid_1T")
        if not approx_eq(pure_ms, mt_p1, rel=1e-6, abs_tol=1e-4):
            fail(f"Self-consistency mismatch: pure_prod_wall_ms ({pure_ms}) != mt_pure_wall_ms['1T'] ({mt_p1}) on {split}/{wid}")
        if not approx_eq(hyb_ms, mt_h1, rel=1e-6, abs_tol=1e-4):
            fail(f"Self-consistency mismatch: hybrid_prod_wall_ms ({hyb_ms}) != mt_hybrid_wall_ms['1T'] ({mt_h1}) on {split}/{wid}")

        for rk in ("isolated_load_rss_mb", "isolated_rss_pure_1t_mb", "isolated_rss_pure_8t_mb", "isolated_rss_hybrid_1t_mb", "isolated_rss_hybrid_8t_mb"):
            rv = ensure_finite(w.get(rk), f"{split}/{wid}/{rk}")
            if rv <= 0.0:
                fail(f"Invalid isolated RSS on {split}/{wid}/{rk}: {rv}")

        raw_eff, gs_eff = [], []
        raw8_eff, gs8_eff = [], []
        for bk in BASELINE_KEYS:
            b_wall = ensure_finite(w[f"{bk}_wall_ms"], f"{split}/{wid}/{bk}_wall_ms")
            b_to = bool(w[f"{bk}_timeout"])
            b_ecap = bool(w.get(f"{bk}_edge_cap_abort", False))
            if b_ecap and b_to:
                fail(f"Baseline conflates edge_cap_abort with timeout ({bk}) on {split}/{wid}")
            eff = base_to if b_to else (max(base_to, b_wall) if b_ecap else b_wall)
            exp_sp_hyb = eff / max(hyb_ms, 1e-6)
            got_sp_hyb = ensure_finite(w[f"sp_hybrid_vs_{bk}"], f"{split}/{wid}/sp_hybrid_vs_{bk}")
            if not approx_eq(got_sp_hyb, exp_sp_hyb, rel=2e-3, abs_tol=1e-2):
                fail(f"Baseline speedup mismatch ({bk}) on {split}/{wid}: got={got_sp_hyb}, expected={exp_sp_hyb}")
            exp_sp_pure = eff / max(pure_ms, 1e-6)
            got_sp_pure = ensure_finite(w[f"sp_pure_vs_{bk}"], f"{split}/{wid}/sp_pure_vs_{bk}")
            if not approx_eq(got_sp_pure, exp_sp_pure, rel=2e-3, abs_tol=1e-2):
                fail(f"Pure speedup mismatch ({bk}) on {split}/{wid}: got={got_sp_pure}, expected={exp_sp_pure}")
            if b_ecap:
                continue
            if bk.endswith("_raw"):
                raw_eff.append(eff)
                if not bk.startswith("sweep_csr_"):
                    raw8_eff.append(eff)
            else:
                gs_eff.append(eff)
                if not bk.startswith("sweep_csr_"):
                    gs8_eff.append(eff)

        if not raw_eff or not gs_eff or not raw8_eff or not gs8_eff:
            fail(f"No completed/timed-out non-aborted baselines left on {split}/{wid}")
        best_raw = min(raw_eff)
        best_gs = min(gs_eff)
        best_all8 = min(min(raw8_eff), min(gs8_eff))
        best_all10 = min(best_raw, best_gs)
        for lbl, exp_val in (
            ("sp_hybrid_vs_best_raw", best_raw / max(hyb_ms, 1e-6)),
            ("sp_hybrid_vs_best_gs", best_gs / max(hyb_ms, 1e-6)),
            ("sp_hybrid_vs_best_all8", best_all8 / max(hyb_ms, 1e-6)),
            ("sp_pure_vs_best_all8", best_all8 / max(pure_ms, 1e-6)),
            ("sp_hybrid_vs_best_all10", best_all10 / max(hyb_ms, 1e-6)),
            ("sp_pure_vs_best_all10", best_all10 / max(pure_ms, 1e-6)),
        ):
            got_v = ensure_finite(w[lbl], f"{split}/{wid}/{lbl}")
            if not approx_eq(got_v, exp_val, rel=2e-3, abs_tol=1e-2):
                fail(f"Aggregate baseline/Gap-Split speedup mismatch `{lbl}` on {split}/{wid}: got={got_v}, expected={exp_val}")

        sw = sum_w.get(wid, {})
        if str(sw.get("total_c4")) != str(w["total_c4"]) or str(sw.get("c4_hash")) != str(w["c4_hash"]):
            fail(f"Cross-engine / SUMMARY total_c4 or hash parity mismatch on {split}/{wid}")
        if not approx_eq(ensure_finite(sw.get("hybrid_1t_ms"), "sw.h1"), hyb_ms, rel=2e-3, abs_tol=1e-2):
            fail(f"SUMMARY hybrid_1t_ms mismatch vs cpp_v3_{split} on {wid}")
        exp_mt_sp = mt_h1 / max(ensure_finite(w["mt_hybrid_wall_ms"]["8T"], "mt8"), 1e-6)
        if not approx_eq(ensure_finite(sw.get("mt_hybrid_8t_sp"), "sw.mt"), exp_mt_sp, rel=2e-3, abs_tol=1e-2):
            fail(f"MT 8T speedup parity mismatch in SUMMARY on {split}/{wid}")
        exp_mt16_sp = mt_h1 / max(ensure_finite(w["mt_hybrid_wall_ms"]["16T"], "mt16"), 1e-6)
        if not approx_eq(ensure_finite(sw.get("mt_hybrid_16t_sp"), "sw.mt16"), exp_mt16_sp, rel=2e-3, abs_tol=1e-2):
            fail(f"MT 16T speedup parity mismatch in SUMMARY on {split}/{wid}")

    return payload


def check_synth_scaling(root: Path, summary: dict, eng_sha: str, bench_sha: str) -> None:
    synth = load_strict_json(root / "raw_data" / "cpp_v3_synth.json")
    check_matching_source_shas(synth, "raw_data/cpp_v3_synth.json", eng_sha, bench_sha, require_both=False)
    syn_clock_to = 0
    syn_edge_cap = 0
    max_sp_gs = 0.0
    for idx, row in enumerate(synth.get("synth_grid", [])):
        hyb = ensure_finite(row.get("hybrid_1t_ms"), f"synth[{idx}].hybrid_1t_ms")
        gs_vals = []
        for k in ("lean_wedge_gs", "fs_wedge_gs", "opp_pair_gs", "opp_rank_gs", "sweep_csr_gs"):
            ms_v = ensure_finite(row.get(f"{k}_ms"), f"synth[{idx}].{k}_ms")
            is_to = bool(row.get(f"{k}_to", False))
            is_cap = bool(row.get(f"{k}_edge_cap_abort", False))
            if is_cap and is_to:
                fail(f"cpp_v3_synth row {idx} conflates {k} edge_cap_abort with timeout")
            if is_cap:
                syn_edge_cap += 1
                continue
            if is_to:
                syn_clock_to += 1
            else:
                gs_vals.append(ms_v)
        if gs_vals:
            max_sp_gs = max(max_sp_gs, min(gs_vals) / max(hyb, 1e-6))
        for k in ("fs_wedge_gs_8t", "opp_rank_gs_8t", "sweep_csr_gs_8t", "fs_wedge_gs_16t", "opp_rank_gs_16t", "sweep_csr_gs_16t"):
            if bool(row.get(f"{k}_edge_cap_abort", False)) and bool(row.get(f"{k}_to", False)):
                fail(f"cpp_v3_synth row {idx} conflates {k} edge_cap_abort with timeout")
    syn_sum = summary.get("synth_scaling", {})
    if int(syn_sum.get("baseline_clock_timeout_hits", -1)) != syn_clock_to or int(syn_sum.get("baseline_csr_edge_cap_aborts", -1)) != syn_edge_cap:
        fail(f"SUMMARY synth_scaling timeout/edge_cap counts mismatch: got=({syn_sum.get('baseline_clock_timeout_hits')},{syn_sum.get('baseline_csr_edge_cap_aborts')}) expected=({syn_clock_to},{syn_edge_cap})")
    if not approx_eq(ensure_finite(syn_sum.get("max_hybrid_1t_speedup_vs_best_gs"), "syn_max_sp"), max_sp_gs, rel=2e-3, abs_tol=1e-2):
        fail(f"SUMMARY synth_scaling max_hybrid_1t_speedup_vs_best_gs mismatch: got={syn_sum.get('max_hybrid_1t_speedup_vs_best_gs')} expected={max_sp_gs}")


def check_duckdb_split(root: Path, split: str, gbin_meta: dict, cpp_payload: dict, eng_sha: str, bench_sha: str, cal: dict) -> None:
    d_payload = load_strict_json(root / "raw_data" / f"duckdb_v3_{split}.json")
    check_matching_source_shas(d_payload, f"duckdb_v3_{split}.json", eng_sha, bench_sha, require_both=True)
    d_ext = root / "duckdb_ext"
    for sha_k, rel_p in (
        ("build_ext_sh_sha256", d_ext / "build_ext.sh"),
        ("cyclicfaq_ext_cpp_sha256", d_ext / "cyclicfaq_ext.cpp"),
        ("cyclicfaq_duckdb_shared_hpp_sha256", d_ext / "cyclicfaq_duckdb_shared.hpp"),
        ("cyclicfaq_duckdb_e2e_cpp_sha256", d_ext / "cyclicfaq_duckdb_e2e.cpp"),
    ):
        if not rel_p.is_file():
            fail(f"Missing DuckDB source file: {rel_p}")
        got_s = str(d_payload.get(sha_k, ""))
        exp_s = sha256_file(rel_p)
        if got_s != exp_s:
            fail(f"DuckDB source SHA mismatch `{sha_k}` in duckdb_v3_{split}.json: got={got_s}, expected={exp_s}")
    cp = d_payload.get("cost_params")
    if not isinstance(cp, dict):
        fail(f"Missing calibrated `cost_params` provenance in duckdb_v3_{split}.json")
    for k, dk in (
        ("n_min", "selected_n_min"),
        ("c_wedge", "selected_c_wedge"),
        ("c_opp", "selected_c_opp"),
        ("c_pure", "selected_c_pure"),
    ):
        if k not in cp or abs(ensure_finite(cp[k], f"duckdb_{split}.cost_params.{k}") - ensure_finite(cal[dk], dk)) > 1e-6:
            fail(f"DuckDB `cost_params.{k}` mismatch vs DEV calibration in duckdb_v3_{split}.json")
    hp = str(d_payload.get("hardware_platform", ""))
    if "EPYC" not in hp or "Xeon" in hp:
        fail(f"DuckDB hardware_platform invalid on {split}: `{hp}`")
    if str(d_payload.get("duckdb_version", "")) != "2.0.1":
        fail(f"DuckDB version != 2.0.1 on {split}: `{d_payload.get('duckdb_version')}`")
    reps_fast = d_payload.get("reps_fast")
    if not isinstance(reps_fast, int) or isinstance(reps_fast, bool) or reps_fast != 3:
        fail(f"DuckDB reps_fast != 3 on {split}: got={reps_fast!r}")
    to_sec_raw = d_payload.get("timeout_sec")
    if isinstance(to_sec_raw, bool):
        fail(f"DuckDB timeout_sec != 15.0 on {split}: got={to_sec_raw!r}")
    to_sec = ensure_finite(to_sec_raw, f"duckdb_{split}.timeout_sec")
    if abs(to_sec - 15.0) > 1e-12:
        fail(f"DuckDB timeout_sec != 15.0 on {split}: got={to_sec}")
    if list(d_payload.get("sql_variants", [])) != list(SQL_VARIANTS):
        fail(f"DuckDB sql_variants mismatch on {split}: {d_payload.get('sql_variants')}")
    if list(d_payload.get("sql_threads", [])) != [1, 8, 16]:
        fail(f"DuckDB sql_threads mismatch on {split}: {d_payload.get('sql_threads')}")
    dw = d_payload.get("workloads", {})
    cw = cpp_payload["workloads"]
    if set(dw.keys()) != ALL_V3_WORKLOAD_IDS:
        fail(f"duckdb_v3_{split}.json workload set mismatch")

    for wid in sorted(ALL_V3_WORKLOAD_IDS):
        entry = dw[wid]
        ref = cw[wid]
        if int(entry["total_rows"]) != gbin_meta[split][wid]["total_rows"]:
            fail(f"DuckDB row mismatch on {split}/{wid}")

        for grp_name, keys in (
            ("native_e2e", ("table_1t", "table_8t", "table_16t")),
            ("extension_parquet", ("parquet_1t", "parquet_8t", "parquet_16t", "parquet_proj_c4_1t", "parquet_proj_c4_8t", "parquet_proj_c4_16t")),
        ):
            grp_obj = entry.get(grp_name, {})
            for k in keys:
                op = grp_obj.get(k)
                if not op or op.get("status") != "OK" or op.get("bit_exact_vs_cyclicfaq") is not True:
                    fail(f"DuckDB {grp_name}.{k} invalid on {split}/{wid}")
                op_reps = op.get("reps")
                op_wall = ensure_finite(op.get("sql_wall_ms"), f"duckdb.{grp_name}.{k}.wall")
                allowed_reps = (1, 3) if op_wall > 1500.0 else (3,)
                if not isinstance(op_reps, int) or isinstance(op_reps, bool) or op_reps not in allowed_reps:
                    fail(f"DuckDB {grp_name}.{k} reps != 3 on {split}/{wid}: got={op_reps!r}")
                hash_keys = ("total_c4", "c4_hash", "active_c4_groups") if "proj_c4" in k else ("total_c4", "global_trop", "c4_hash", "trop_hash", "active_c4_groups")
                for hk in hash_keys:
                    if str(op.get(hk)) != str(ref[hk]):
                        fail(f"DuckDB hash/count parity mismatch ({grp_name}.{k}.{hk}) on {split}/{wid}")
                scan_ms = ensure_finite(op["duckdb_scan_ms"], "scan")
                ing_ms = ensure_finite(op["datachunk_ingest_ms"], "ingest")
                core_ms = ensure_finite(op["cyclicfaq_core_ms"], "core")
                emit_ms = ensure_finite(op["emit_ms"], "emit")
                if min(scan_ms, ing_ms, core_ms, emit_ms) < 0.0:
                    fail(f"Negative DuckDB timing breakdown on {split}/{wid}/{k}")
                comp_sum = scan_ms + ing_ms + core_ms + emit_ms
                sql_w = ensure_finite(op["sql_wall_ms"], "sql_wall_ms")
                if sql_w <= 0.0:
                    fail(f"Non-positive sql_wall_ms on {split}/{wid}/{k}")
                if grp_name == "extension_parquet":
                    int_tot = ensure_finite(op["internal_total_ms"], "internal_total_ms")
                    if int_tot > sql_w + 5.0:
                        fail(f"DuckDB extension internal_total_ms > sql_wall_ms on {split}/{wid}/{k}: {int_tot} > {sql_w}")
                    if abs(comp_sum - int_tot) > max(10.0, 0.40 * max(int_tot, 1.0)):
                        fail(f"DuckDB timing breakdown sum mismatch on {split}/{wid}/{k}: sum={comp_sum} vs int={int_tot}")
                else:
                    if abs(comp_sum - sql_w) > max(10.0, 0.35 * max(sql_w, 1.0)):
                        fail(f"DuckDB timing breakdown sum mismatch on {split}/{wid}/{k}: sum={comp_sum} vs wall={sql_w}")

        expl = entry.get("explain", {})
        for var in SQL_VARIANTS:
            if var not in expl or not isinstance(expl[var], dict) or "join_operators" not in expl[var]:
                fail(f"Missing DuckDB EXPLAIN plan `{var}` on {split}/{wid}")

        runs = entry.get("runs", {})
        for var in SQL_VARIANTS:
            for th in (1, 8, 16):
                rname = f"{var}_{th}t"
                run = runs.get(rname)
                if not run:
                    fail(f"Missing DuckDB SQL run `{rname}` on {split}/{wid}")
                status = run.get("status")
                is_to = run.get("timeout")
                tsrc = run.get("timeout_source")
                err = run.get("error")
                bex = run.get("bit_exact_vs_cyclicfaq")
                run_ms = ensure_finite(run.get("ms"), f"{split}/{wid}/{rname}.ms")
                if status == "OK":
                    if is_to is not False or tsrc is not None or err is not None or bex is not True:
                        fail(f"Contradictory DuckDB OK/TIMEOUT fields on {split}/{wid}/{rname}")
                    if run_ms <= 0.0 or run_ms > 15000.0:
                        fail(f"DuckDB OK runtime exceeds timeout budget on {split}/{wid}/{rname}: ms={run_ms} > 15000.0")
                    for hk in ("total_c4", "global_trop", "c4_hash", "trop_hash", "active_c4_groups"):
                        if str(run.get(hk)) != str(ref[hk]):
                            fail(f"DuckDB SQL hash/count mismatch on {split}/{wid}/{rname}.{hk}")
                elif status == "TIMEOUT":
                    if is_to is not True or err != "TIMEOUT" or bex is not False:
                        fail(f"Contradictory DuckDB TIMEOUT fields on {split}/{wid}/{rname}")
                    if tsrc not in ("in_db_interrupt", "parent_watchdog_kill"):
                        fail(f"Invalid DuckDB timeout_source `{tsrc}` on {split}/{wid}/{rname}")
                    if abs(run_ms - 15000.0) > 1e-3:
                        fail(f"DuckDB TIMEOUT row censored ms mismatch on {split}/{wid}/{rname}: got={run_ms}, expected=15000.0")
                else:
                    fail(f"Disallowed DuckDB SQL status `{status}` (possible masked error) on {split}/{wid}/{rname}")


def compile_cpp_binary(cxx: str, opt: str, src_path: Path, out_bin: Path, include_dirs: list[Path], extra_flags: list[str]) -> None:
    cmd = [cxx, opt, "-std=c++17", "-pthread"]
    cmd.extend(extra_flags)
    for inc in include_dirs:
        cmd.extend(["-I", str(inc)])
    cmd.extend([str(src_path), "-o", str(out_bin)])
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        fail(f"Failed compiling `{src_path.name}` in temporary build dir (rc={proc.returncode}): {proc.stderr or proc.stdout}")


def check_live_cpp_spotchecks(root: Path, cpp_dev: dict, cpp_fz: dict, rerun_cpp: bool, cal: dict) -> None:
    src_dir = root / "src"
    bench_src = src_dir / "bench_v3.cpp"
    if not bench_src.is_file():
        fail(f"Missing bench_v3 source: {bench_src}")
    cxx = os.environ.get("CXX", "clang++")
    opt = "-O3" if rerun_cpp else "-O1"

    with tempfile.TemporaryDirectory(prefix="cyclicfaq_v3_live_") as td:
        tmp_dir = Path(td)
        bench_bin = tmp_dir / "bench_v3"
        wflags = ["-Wall", "-Wextra", "-Werror"]
        compile_cpp_binary(cxx, opt, bench_src, bench_bin, [src_dir], wflags if rerun_cpp else [])

        spot_targets = [
            ("dev", cpp_dev, "BORG-W1_dyn_cellwide"),
            ("frozen", cpp_fz, "ENCODE-W1_k562_by_chrom"),
            ("frozen", cpp_fz, "BORG-W3_dyn_by_job"),
            ("frozen", cpp_fz, "BTS-W1_1d_by_carrier"),
            ("frozen", cpp_fz, "TLC-W4_1d_peak_citywide"),
        ]
        if rerun_cpp:
            spot_targets.extend([
                ("dev", cpp_dev, "TLC-W8_3wk_by_PU"),
                ("frozen", cpp_fz, "TLC-W8_3wk_by_PU"),
            ])
        for split, payload, wid in spot_targets:
            gpath = root / f"data_{split}" / f"{wid}.gbin"
            proc = subprocess.run([str(bench_bin), "check", str(gpath)], capture_output=True, text=True, check=False)
            if proc.returncode != 0 or not proc.stdout.strip():
                fail(f"Live bench_v3 check spot-check failed on {split}/{wid}: {proc.stderr or proc.stdout}")
            live = json.loads(proc.stdout.strip().splitlines()[-1], parse_constant=reject_non_finite)
            ref = payload["workloads"][wid]
            for k in ("total_rows", "num_groups", "active_c4_groups", "total_c4", "global_trop", "c4_hash", "trop_hash", "gbin_sha256"):
                if str(live.get(k)) != str(ref.get(k)):
                    fail(f"Live C++ spot-check mismatch on {split}/{wid}.{k}: live={live.get(k)} vs json={ref.get(k)}")

        if rerun_cpp:
            test_bin = tmp_dir / "test_engine_v3"
            up_bin = tmp_dir / "verify_upper_v3"
            lo_bin = tmp_dir / "verify_lower_v3"
            addon_bin = tmp_dir / "addon_bench"
            compile_cpp_binary(cxx, "-O3", src_dir / "test_engine_v3.cpp", test_bin, [src_dir], wflags)
            compile_cpp_binary(cxx, "-O3", src_dir / "verify_upper_v3.cpp", up_bin, [src_dir], wflags)
            compile_cpp_binary(cxx, "-O3", src_dir / "verify_lower_v3.cpp", lo_bin, [src_dir], wflags)
            compile_cpp_binary(cxx, "-O3", root / "exp_addons" / "src" / "addon_bench.cpp", addon_bin, [src_dir, root / "exp_addons" / "src"], wflags)

            for cmd in (
                [str(test_bin), str(root / "data_dev")],
                [str(up_bin)],
                [str(lo_bin)],
                [str(addon_bin), "selftest", str(root / "data_dev" / "BORG-W3_dyn_by_job.gbin")],
            ):
                proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
                if proc.returncode != 0:
                    fail(f"Live C++ rerun failed for {Path(cmd[0]).name}: {proc.stderr or proc.stdout}")
                if Path(cmd[0]).name == "addon_bench" and any(tag not in proc.stdout for tag in ("[ADDON-T06]", "[ADDON-T08]", "[ADDON-T09]")):
                    fail("Live addon_bench selftest output missing required `[ADDON-T06]/[ADDON-T08]/[ADDON-T09]` regression gates")

            duck_out = tmp_dir / "duck_ext"
            duck_out.mkdir(parents=True, exist_ok=True)
            build_ext = root / "duckdb_ext" / "build_ext.sh"
            if not build_ext.is_file():
                fail("Missing duckdb_ext/build_ext.sh")
            build_ext_txt = build_ext.read_text(encoding="utf-8")
            if "-Wall" not in build_ext_txt or "-Wextra" not in build_ext_txt or "-Werror" not in build_ext_txt:
                fail("duckdb_ext/build_ext.sh must enable -Wall -Wextra -Werror")
            d_env = dict(os.environ)
            d_env["OUT_DIR"] = str(duck_out)
            d_proc = subprocess.run(["bash", str(build_ext)], capture_output=True, text=True, env=d_env, check=False)
            if d_proc.returncode != 0:
                fail(f"DuckDB extension cleanroom source compile failed: {d_proc.stderr or d_proc.stdout}")
            e2e_bin = duck_out / "cyclicfaq_duckdb_e2e"
            ext_bin = duck_out / "cyclicfaq_v3.duckdb_extension"
            if not e2e_bin.is_file() or not ext_bin.is_file():
                fail("duckdb_ext/build_ext.sh did not produce cyclicfaq_duckdb_e2e and cyclicfaq_v3.duckdb_extension")
            d_wid = "BORG-W3_dyn_by_job"
            d_gpath = root / "data_dev" / f"{d_wid}.gbin"
            e2e_proc = subprocess.run(
                [
                    str(e2e_bin), "--mode", "gbin_table", "--gpath", str(d_gpath),
                    "--threads", "1",
                    "--n-min", str(int(cal["selected_n_min"])),
                    "--c-wedge", str(cal["selected_c_wedge"]),
                    "--c-opp", str(cal["selected_c_opp"]),
                    "--c-pure", str(cal["selected_c_pure"]),
                ],
                capture_output=True, text=True, check=False,
            )
            if e2e_proc.returncode != 0 or not e2e_proc.stdout.strip():
                fail(f"Live cyclicfaq_duckdb_e2e execution failed: {e2e_proc.stderr or e2e_proc.stdout}")
            e2e_res = json.loads(e2e_proc.stdout.strip().splitlines()[-1], parse_constant=reject_non_finite)
            if e2e_res.get("status") != "OK":
                fail(f"Live cyclicfaq_duckdb_e2e returned non-OK status: {e2e_res}")
            e2e_ref = cpp_dev["workloads"][d_wid]
            for hk in ("active_c4_groups", "total_c4", "global_trop", "c4_hash", "trop_hash"):
                if str(e2e_res.get(hk)) != str(e2e_ref.get(hk)):
                    fail(f"Live DuckDB E2E parity mismatch on dev/{d_wid}.{hk}: got={e2e_res.get(hk)} vs expected={e2e_ref.get(hk)}")


def check_yao_hygiene_and_l2_parity(root: Path, cpp_fz: dict, summary: dict, cal: dict) -> None:
    hyg = load_strict_json(root / "raw_data" / "check_cpu_hygiene_yao.json")
    if hyg.get("clean_for_timed_benchmarks") is not True:
        fail("yao CPU hygiene check reports clean_for_timed_benchmarks != true")
    if ("ho" + "st") in hyg:
        fail("Internal hostname key leaked in check_cpu_hygiene_yao.json")
    numa_node = int(hyg.get("numa_node", -1))
    if numa_node not in (0, 1) or int(hyg.get("num_cores", 0)) < 16:
        fail(f"yao NUMA-0/1 16-core pinning invalid: {hyg}")
    if ensure_finite(hyg.get("min_selected_idle_pct", 0.0), "min_selected_idle_pct") < 95.0:
        fail("yao min_selected_idle_pct < 95.0%")
    core_idle = hyg.get("core_idle_pct", {})
    if not isinstance(core_idle, dict) or len(core_idle) < 16:
        fail("yao core_idle_pct missing or < 16 cores")
    for cid, ipct in core_idle.items():
        if ensure_finite(ipct, f"core_idle_pct[{cid}]") < 95.0:
            fail(f"yao core {cid} idle {ipct}% < 95.0%")
    sel_raw = str(hyg.get("selected_cores", "")).strip()
    sel_cores = {int(tok) for tok in sel_raw.split(",") if tok.strip()}
    if len(sel_cores) != int(hyg["num_cores"]) or set(int(c) for c in core_idle.keys()) != sel_cores:
        fail(f"yao selected_cores `{sel_raw}` inconsistent with core_idle_pct/num_cores")
    pin_cmd = str(hyg.get("pin_command", ""))
    has_numactl_bind = f"--cpunodebind={numa_node}" in pin_cmd and f"--membind={numa_node}" in pin_cmd
    has_container_bind = (
        str(hyg.get("numa_memory_policy", "")) == "container_first_touch_local"
        and f"taskset -c {sel_raw}" in pin_cmd
    )
    if not (has_numactl_bind or has_container_bind):
        fail(f"yao hygiene pin_command `{pin_cmd}` does not bind numa_node={numa_node}")

    step_a_log = root / "raw_data" / "step_a_yao.log"
    if not step_a_log.is_file():
        fail("Missing raw_data/step_a_yao.log")
    step_a_txt = step_a_log.read_text(encoding="utf-8", errors="replace")
    numa_matches = re.findall(r"--cpunodebind=(\d+)\s+--membind=(\d+)", step_a_txt)
    for cpun, memn in numa_matches:
        if int(cpun) != numa_node or int(memn) != numa_node:
            fail(f"step_a_yao.log NUMA node ({cpun},{memn}) != hygiene numa_node={numa_node}")
    pin_matches = re.findall(r"taskset\s+-c\s+([0-9,]+)", step_a_txt)
    if not pin_matches:
        fail("step_a_yao.log missing taskset -c core pinning evidence")
    for pm in pin_matches:
        pinned = {int(tok) for tok in pm.split(",") if tok.strip()}
        if not pinned.issubset(sel_cores):
            fail(f"yao pinned core(s) {sorted(pinned - sel_cores)} not verified in check_cpu_hygiene_yao.json selected_cores={sorted(sel_cores)}")

    cal_lines = [ln for ln in step_a_txt.splitlines() if "calibrate" in ln and "bench_v3" in ln]
    if not cal_lines:
        fail("step_a_yao.log missing DEV calibrate invocation record")
    if any("data_frozen" in ln for ln in cal_lines):
        fail("step_a_yao.log calibrate invocation touched data_frozen")
    if not any("data_dev" in ln for ln in cal_lines):
        fail("step_a_yao.log calibrate invocation missing data_dev")

    splits_txt = json.dumps(summary.get("splits", {}))
    if "EPYC" in splits_txt or "epyc" in splits_txt:
        fail("Hardware isolation violation: EPYC cluster metadata mixed into yao splits")
    bh = summary.get("benchmark_host", {})
    if ("ho" + "st") in bh:
        fail("Internal hostname key leaked in SUMMARY benchmark_host")
    if "EPYC" in str(bh.get("cpu_brand", "")) or "Xeon" not in str(bh.get("cpu_brand", "")):
        fail("Hardware isolation violation: SUMMARY benchmark_host cpu_brand invalid")
    if str(bh.get("cpu_brand", "")) != str(hyg.get("cpu_brand", "")):
        fail("Hardware isolation violation: SUMMARY benchmark_host mismatch vs yao hygiene")

    l2 = load_strict_json(root / "raw_data" / "cpp_l2_on_yao_frozen.json")
    l2_w = l2.get("workloads", {})
    if len(l2_w) < 17:
        fail(f"Expected >=17 L2-on-yao workloads, got {len(l2_w)}")
    cw = cpp_fz["workloads"]
    for wid, lw in l2_w.items():
        if wid not in cw:
            fail(f"L2-on-yao workload `{wid}` missing from cpp_v3_frozen.json")
        ref = cw[wid]
        for hk in ("gbin_sha256", "total_rows", "total_c4", "global_trop", "c4_hash", "trop_hash"):
            if str(lw.get(hk)) != str(ref.get(hk)):
                fail(f"L2-on-yao parity mismatch on {wid}.{hk}: l2={lw.get(hk)} vs v3={ref.get(hk)}")


def check_cluster_epyc_isolation(root: Path, cpp_fz: dict, summary: dict, eng_sha: str, bench_sha: str) -> None:
    up_dir = root / "raw_data" / "cluster_epyc" / "raw_upstream"
    run_env = load_strict_json(up_dir / "run_env_epyc.json")
    check_matching_source_shas(run_env, "raw_upstream/run_env_epyc.json", eng_sha, bench_sha, require_both=True)
    if int(run_env.get("gpus_allocated", -1)) != 0 or "No devices were found" not in str(run_env.get("nvidia_smi", "")):
        fail("EPYC run_env_epyc.json must confirm 0 GPUs allocated")
    for req_k in ("cpu_model", "cpuset_allowed", "compiler", "compile_flags", "req_tres", "cmdlines"):
        if not run_env.get(req_k):
            fail(f"EPYC run_env_epyc.json missing required live field `{req_k}`")

    for raw_fn in ("raw_scale64.json", "raw_base60.json", "raw_synth10m.json"):
        raw_obj = load_strict_json(up_dir / raw_fn)
        check_matching_source_shas(raw_obj, f"raw_upstream/{raw_fn}", eng_sha, bench_sha, require_both=False)

    s64 = load_strict_json(root / "raw_data" / "cluster_epyc" / "cpp_v3_scale64_epyc.json")
    b60 = load_strict_json(root / "raw_data" / "cluster_epyc" / "baseline_60s_epyc.json")
    check_matching_source_shas(s64, "cpp_v3_scale64_epyc.json", eng_sha, bench_sha, require_both=False)
    check_matching_source_shas(b60, "baseline_60s_epyc.json", eng_sha, bench_sha, require_both=False)
    hw = s64.get("cluster_hardware", {})
    if int(hw.get("gpus_allocated", -1)) != 0 or "No devices were found" not in str(hw.get("nvidia_smi", "")):
        fail("EPYC cluster_hardware must confirm 0 GPUs allocated")
    if str(hw.get("isolation_policy", "")) != "strictly_separated_from_yao_xeon":
        fail("EPYC cluster_hardware isolation_policy mismatch")
    for hk in ("cpu_model", "cpuset_allowed", "compiler", "compile_flags", "req_tres"):
        if str(hw.get(hk, "")) != str(run_env.get(hk, "")):
            fail(f"EPYC cluster_hardware `{hk}` does not match run_env_epyc.json")

    cw = cpp_fz["workloads"]
    sw = s64.get("workloads", {})
    bw = b60.get("workloads", {})
    if len(sw) < 8 or len(bw) < 8:
        fail(f"Expected >=8 EPYC scale64 & base60 workloads, got {len(sw)} / {len(bw)}")
    thread_keys = ("1T", "2T", "4T", "8T", "16T", "32T", "64T")
    sp_hyb_lists = {tk: [] for tk in thread_keys}
    sp_pure_lists = {tk: [] for tk in thread_keys}
    hyb_64_list = []
    pure_64_list = []
    for wid, w in sw.items():
        if wid not in cw or w.get("all_parity_ok") is not True:
            fail(f"EPYC scale64 missing or parity failed on {wid}")
        ref = cw[wid]
        for hk_e, hk_r in (("file_sha256", "gbin_sha256"), ("total_rows", "total_rows"), ("total_c4", "total_c4"), ("global_trop", "global_trop"), ("c4_hash", "c4_hash"), ("trop_hash", "trop_hash")):
            if str(w.get(hk_e)) != str(ref.get(hk_r)):
                fail(f"EPYC scale64 parity mismatch on {wid}.{hk_e}")
        for th in thread_keys:
            h_ms = ensure_finite(w.get("mt_hybrid_wall_ms", {}).get(th), f"epyc/{wid}/h.{th}")
            p_ms = ensure_finite(w.get("mt_pure_wall_ms", {}).get(th), f"epyc/{wid}/p.{th}")
            if h_ms <= 0.0 or p_ms <= 0.0:
                fail(f"Non-positive EPYC wall_ms on {wid}.{th}")
            fs_to = bool(w.get("mt_fs_wedge_gs_timeout", {}).get(th, False))
            or_to = bool(w.get("mt_opp_rank_gs_timeout", {}).get(th, False))
            sc_to = bool(w.get("mt_sweep_csr_gs_timeout", {}).get(th, False))
            sc_cap = bool(w.get("mt_sweep_csr_gs_edge_cap_abort", {}).get(th, False))
            if sc_cap and sc_to:
                fail(f"EPYC scale64 conflates CSR edge-cap abort with timeout on {wid}.{th}")
            fs_ms = ensure_finite(w.get("mt_fs_wedge_gs_wall_ms", {}).get(th), f"epyc/{wid}/fs.{th}")
            or_ms = ensure_finite(w.get("mt_opp_rank_gs_wall_ms", {}).get(th), f"epyc/{wid}/or.{th}")
            sc_ms = ensure_finite(w.get("mt_sweep_csr_gs_wall_ms", {}).get(th), f"epyc/{wid}/sc.{th}")
            s64_cands = []
            for lbl_k, val_ms, cap_b in (
                ("fs_wedge_gs", fs_ms, bool(w.get("mt_fs_wedge_gs_edge_cap_abort", {}).get(th, False))),
                ("opp_rank_gs", or_ms, bool(w.get("mt_opp_rank_gs_edge_cap_abort", {}).get(th, False))),
                ("sweep_csr_gs", sc_ms, sc_cap),
            ):
                if not cap_b:
                    s64_cands.append(val_ms)
            if not s64_cands:
                fail(f"EPYC scale64 all baselines edge_cap_abort on {wid}.{th}")
            best_b = min(s64_cands)
            exp_bb = ensure_finite(w.get("best_mt_baseline_wall_ms", {}).get(th), f"epyc/{wid}/bb.{th}")
            if not approx_eq(exp_bb, best_b, rel=5e-3, abs_tol=1e-2):
                fail(f"EPYC scale64 derived best_mt_baseline mismatch on {wid}.{th}: got={exp_bb} vs {best_b}")
            sh = best_b / h_ms
            sp = best_b / p_ms
            got_sh = ensure_finite(w.get("sp_hybrid_vs_best_mt_baseline", {}).get(th), f"epyc/{wid}/sph.{th}")
            got_sp = ensure_finite(w.get("sp_pure_vs_best_mt_baseline", {}).get(th), f"epyc/{wid}/spp.{th}")
            if not approx_eq(got_sh, sh, rel=5e-3, abs_tol=1e-2) or not approx_eq(got_sp, sp, rel=5e-3, abs_tol=1e-2):
                fail(f"EPYC scale64 derived speedup mismatch on {wid}.{th}")
            sp_hyb_lists[th].append(sh)
            sp_pure_lists[th].append(sp)
        h64_sp = ensure_finite(w["mt_hybrid_wall_ms"]["1T"], "h1") / ensure_finite(w["mt_hybrid_wall_ms"]["64T"], "h64")
        p64_sp = ensure_finite(w["mt_pure_wall_ms"]["1T"], "p1") / ensure_finite(w["mt_pure_wall_ms"]["64T"], "p64")
        if not approx_eq(ensure_finite(w.get("parallel_scale_64t_vs_1t_hybrid"), "h64sp"), h64_sp, rel=5e-3, abs_tol=1e-2):
            fail(f"EPYC scale64 derived 64T/1T hybrid scaling mismatch on {wid}")
        if not approx_eq(ensure_finite(w.get("parallel_scale_64t_vs_1t_pure"), "p64sp"), p64_sp, rel=5e-3, abs_tol=1e-2):
            fail(f"EPYC scale64 derived 64T/1T pure scaling mismatch on {wid}")
        hyb_64_list.append(h64_sp)
        pure_64_list.append(p64_sp)

    s64_sum = s64.get("summary", {})
    if int(s64_sum.get("n_workloads", -1)) != len(sw):
        fail("EPYC scale64 summary n_workloads mismatch")
    for th in thread_keys:
        gm_h = geomean_strict(sp_hyb_lists[th], f"epyc_gm_h.{th}")
        gm_p = geomean_strict(sp_pure_lists[th], f"epyc_gm_p.{th}")
        if not approx_eq(ensure_finite(s64_sum.get("geomean_sp_hybrid_vs_best_mt_baseline", {}).get(th), f"gm_h.{th}"), gm_h, rel=5e-3, abs_tol=1e-2):
            fail(f"EPYC scale64 derived summary geomean_sp_hybrid mismatch at {th}")
        if not approx_eq(ensure_finite(s64_sum.get("geomean_sp_pure_vs_best_mt_baseline", {}).get(th), f"gm_p.{th}"), gm_p, rel=5e-3, abs_tol=1e-2):
            fail(f"EPYC scale64 derived summary geomean_sp_pure mismatch at {th}")
    if not approx_eq(ensure_finite(s64_sum.get("geomean_parallel_scale_64t_vs_1t_hybrid"), "gm_h64"), geomean_strict(hyb_64_list, "gm_h64"), rel=5e-3, abs_tol=1e-2):
        fail("EPYC scale64 derived summary 64t_vs_1t_hybrid geomean mismatch")
    if not approx_eq(ensure_finite(s64_sum.get("geomean_parallel_scale_64t_vs_1t_pure"), "gm_p64"), geomean_strict(pure_64_list, "gm_p64"), rel=5e-3, abs_tol=1e-2):
        fail("EPYC scale64 derived summary 64t_vs_1t_pure geomean mismatch")

    for wid, w in bw.items():
        if wid not in cw:
            fail(f"EPYC base60 missing frozen workload {wid}")
        ref = cw[wid]
        for hk_e, hk_r in (("file_sha256", "gbin_sha256"), ("total_rows", "total_rows"), ("c4_hash", "c4_hash"), ("trop_hash", "trop_hash")):
            if str(w.get(hk_e)) != str(ref.get(hk_r)):
                fail(f"EPYC base60 parity mismatch on {wid}.{hk_e}")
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
        b1_min = min(b1_cands)
        b16_min = min(b16_cands)
        if not approx_eq(ensure_finite(w["sp_hybrid_vs_best_1t_60s"], "b60sp1"), b1_min / ensure_finite(w["hybrid_1t_ms"], "b60h1"), rel=5e-3, abs_tol=1e-2):
            fail(f"EPYC base60 derived 1T speedup mismatch on {wid}")
        if not approx_eq(ensure_finite(w["sp_hybrid_vs_best_16t_60s"], "b60sp16"), b16_min / ensure_finite(w["hybrid_16t_ms"], "b60h16"), rel=5e-3, abs_tol=1e-2):
            fail(f"EPYC base60 derived 16T speedup mismatch on {wid}")
    if not approx_eq(ensure_finite(b60.get("base_timeout_ms"), "epyc_b60_to"), 60000.0, rel=1e-6, abs_tol=1e-3):
        fail("EPYC base60 timeout != 60000.0 ms")

    s10 = s64.get("synth_10m", {}).get("synth_grid", [])
    seen_pts = set()
    for idx, r in enumerate(s10):
        pt = (int(r.get("N", -1)), int(r.get("d_target", -1)))
        if pt in seen_pts:
            fail(f"EPYC synth_10m duplicate grid point {pt}")
        seen_pts.add(pt)
        ensure_finite(r.get("hybrid_1t_ms"), f"epyc_s10[{idx}].h1")
        ensure_finite(r.get("hybrid_16t_ms"), f"epyc_s10[{idx}].h16")
        ensure_finite(r.get("hybrid_64t_ms"), f"epyc_s10[{idx}].h64")
        if bool(r.get("sweep_csr_gs_edge_cap_abort", False)) and bool(r.get("sweep_csr_gs_to", False)):
            fail(f"EPYC synth_10m row {idx} conflates sweep_csr 1T edge_cap_abort with timeout")
        if bool(r.get("sweep_csr_gs_16t_edge_cap_abort", False)) and bool(r.get("sweep_csr_gs_16t_to", False)):
            fail(f"EPYC synth_10m row {idx} conflates sweep_csr 16T edge_cap_abort with timeout")
        if bool(r.get("sweep_csr_gs_64t_edge_cap_abort", False)) and bool(r.get("sweep_csr_gs_64t_to", False)):
            fail(f"EPYC synth_10m row {idx} conflates sweep_csr 64T edge_cap_abort with timeout")

    n10m_ds = {d for (n, d) in seen_pts if n == 10_000_000}
    if n10m_ds != set(EXPECTED_SYNTH10M_DS):
        fail(f"EPYC synth_10m N=10,000,000 missing one or more d_target in {EXPECTED_SYNTH10M_DS}: got={sorted(n10m_ds)}")
    exp_all_pts = {(n, d) for n in EXPECTED_SYNTH10M_NS for d in EXPECTED_SYNTH10M_DS}
    if seen_pts != exp_all_pts:
        fail(f"EPYC synth_10m grid incomplete: missing={sorted(exp_all_pts - seen_pts)}")

    ep_sum = summary.get("platform_b_epyc", {}).get("stage2_64core", {})
    if ep_sum.get("scale64_summary") != s64.get("summary"):
        fail("SUMMARY.json platform_b_epyc.stage2_64core.scale64_summary mismatch vs raw scale64 JSON")
    n_wl = len(ALL_V3_WORKLOAD_IDS)
    dk_b = summary.get("platform_b_epyc", {}).get("step_b_duckdb", {})
    if len(dk_b.get("frozen", {}).get("workloads", {})) != n_wl or len(dk_b.get("dev", {}).get("workloads", {})) != n_wl:
        fail(f"SUMMARY.json platform_b_epyc.step_b_duckdb missing {n_wl} frozen/dev workloads")


def check_positive_addon_metrics(obj: object, label: str) -> None:
    if isinstance(obj, dict):
        for k, val in obj.items():
            sub_lbl = f"{label}.{k}"
            if isinstance(val, (int, float)) and not isinstance(val, bool):
                if k == "iqr_ms" or k.endswith("_iqr") or k.endswith("_iqr_ms"):
                    fv = ensure_finite(val, sub_lbl)
                    if fv < 0.0:
                        fail(f"Negative addon IQR `{sub_lbl}`={fv} forbidden")
                elif k == "ms" or k.endswith("_ms") or k.endswith("_mb"):
                    fv = ensure_finite(val, sub_lbl)
                    if fv <= 0.0:
                        fail(f"Non-positive addon metric `{sub_lbl}`={fv} forbidden")
            else:
                check_positive_addon_metrics(val, sub_lbl)
    elif isinstance(obj, list):
        for idx, val in enumerate(obj):
            check_positive_addon_metrics(val, f"{label}[{idx}]")


def _parse_core_set(raw: object, label: str) -> set:
    if isinstance(raw, int) and not isinstance(raw, bool):
        return {raw}
    if isinstance(raw, str):
        out = set()
        for tok in raw.split(","):
            t = tok.strip()
            if not t:
                continue
            if not t.lstrip("+-").isdigit():
                fail(f"Invalid core token `{t}` in {label}")
            out.add(int(t))
        return out
    if isinstance(raw, list):
        out = set()
        for x in raw:
            if not isinstance(x, int) or isinstance(x, bool):
                fail(f"Invalid non-int core `{x!r}` in {label}")
            out.add(x)
        return out
    return set()


def check_dual_hygiene_and_timestamps(obj: dict, fn: str) -> None:
    host_tok = "ho" + "st"
    pinned_set = _parse_core_set(obj.get("pinned_cores"), f"{fn}.pinned_cores")
    if not pinned_set:
        fail(f"{fn} missing valid `pinned_cores`: {obj.get('pinned_cores')!r}")
    for snap_key in ("cpu_hygiene_snapshot", "cpu_hygiene_pre", "cpu_hygiene_post"):
        snap = obj.get(snap_key)
        if not isinstance(snap, dict):
            fail(f"{fn} missing `{snap_key}` dict")
        if host_tok in snap:
            fail(f"Internal hostname key leaked in {fn}.{snap_key}")
        if snap.get("clean_for_timed_benchmarks") is not True or snap.get("all_selected_ge_95_idle") is not True:
            fail(f"{fn}.{snap_key} did not confirm >=95% clean idle cores")
        if ensure_finite(snap.get("min_selected_idle_pct", 0.0), f"{fn}.{snap_key}.idle") < 95.0:
            fail(f"{fn}.{snap_key} min_selected_idle_pct < 95.0%")
        sel_set = _parse_core_set(snap.get("selected_cores"), f"{fn}.{snap_key}.selected_cores")
        if not pinned_set.issubset(sel_set):
            fail(f"{fn}.{snap_key} selected_cores {sorted(sel_set)} missing pinned_cores {sorted(pinned_set)}")
    ts = obj.get("timestamps")
    if not isinstance(ts, dict):
        fail(f"{fn} missing monotonic `timestamps` dict")
    pre_ts = ensure_finite(ts.get("pre_ts"), f"{fn}.timestamps.pre_ts")
    r_start = ensure_finite(ts.get("run_start_ts"), f"{fn}.timestamps.run_start_ts")
    r_end = ensure_finite(ts.get("run_end_ts"), f"{fn}.timestamps.run_end_ts")
    post_ts = ensure_finite(ts.get("post_ts"), f"{fn}.timestamps.post_ts")
    if not (0.0 < pre_ts <= r_start <= r_end <= post_ts):
        fail(f"{fn} timestamps violate pre_ts <= run_start_ts <= run_end_ts <= post_ts: {ts}")
    for snap_key, t_val in (("cpu_hygiene_pre", pre_ts), ("cpu_hygiene_post", post_ts)):
        snap_ts = obj[snap_key].get("ts_epoch_s")
        if snap_ts is None or not approx_eq(ensure_finite(snap_ts, f"{fn}.{snap_key}.ts"), t_val, rel=1e-9, abs_tol=1e-3):
            fail(f"{fn}.{snap_key}.ts_epoch_s does not match timestamps: {snap_ts} vs {t_val}")


def check_exp_addons_and_isolation(root: Path, cpp_dev: dict, cpp_fz: dict, summary: dict, eng_sha: str, bench_sha: str) -> None:
    res = root / "exp_addons" / "results"
    pa_files = ("e_add1_perf_stat_xeon_1t.json", "e_add4_duckdb_explain_yao_1t.json")
    pb_files = (
        "ADDONS_SUMMARY.json",
        "e_add1_perf_stat.json",
        "e_add2_waterfall_frozen.json",
        "e_add3_semirings_frozen.json",
        "e_add3_patterns_frozen.json",
        "e_add4_duckdb_explain_and_sqlite.json",
        "e_add4_quant_scan_frozen.json",
        "e_add4_stress_scan.json",
        "e_add4_zipf_scan.json",
        "e_add4_artifact_check_frozen.json",
        "e_add4_duckdb_2x2_threads.json",
    )
    loaded = {}
    for fn in pa_files:
        obj = load_strict_json(res / fn)
        check_matching_source_shas(obj, fn, eng_sha, bench_sha, require_both=False)
        hp = str(obj.get("hardware_platform", ""))
        if "Xeon" not in hp or "EPYC" in hp:
            fail(f"Step C Platform A isolation tag invalid in {fn}: `{hp}`")
        check_positive_addon_metrics(obj, fn)
        check_dual_hygiene_and_timestamps(obj, fn)
        loaded[fn] = obj
    for fn in pb_files:
        obj = load_strict_json(res / fn)
        check_matching_source_shas(obj, fn, eng_sha, bench_sha, require_both=False)
        hp = str(obj.get("hardware_platform", ""))
        if "EPYC" not in hp or "Xeon" in hp:
            fail(f"Step C Platform B isolation tag invalid in {fn}: `{hp}`")
        check_positive_addon_metrics(obj, fn)
        loaded[fn] = obj

    fz_w = cpp_fz["workloads"]
    dv_w = cpp_dev["workloads"]

    n_wl = len(ALL_V3_WORKLOAD_IDS)
    w2 = loaded["e_add2_waterfall_frozen.json"].get("workloads", {})
    if len(w2) != n_wl:
        fail(f"Expected {n_wl} E-Add2 waterfall workloads, got {len(w2)}")
    for wid, w in w2.items():
        if int(w["total_rows"]) != int(fz_w[wid]["total_rows"]):
            fail(f"E-Add2 row mismatch on {wid}")
        for cnt_k in ("total_rows", "num_groups", "n_dist", "n_post_nrc", "l2_leaves_total", "v3_leaves_total", "v3_events_total"):
            if int(w.get(cnt_k, -1)) <= 0:
                fail(f"Invalid E-Add2 non-positive counter {wid}.{cnt_k}")

    s3 = loaded["e_add3_semirings_frozen.json"].get("workloads", {})
    if len(s3) != n_wl:
        fail(f"Expected {n_wl} E-Add3 semiring workloads, got {len(s3)}")
    for wid, w in s3.items():
        d0 = w.get("delta_tolerance", [{}])[0]
        if str(d0.get("total_c4")) != str(fz_w[wid]["total_c4"]) or int(d0.get("global_trop")) != int(fz_w[wid]["global_trop"]):
            fail(f"E-Add3 semiring delta=0 parity mismatch on {wid}")
        is_cap = w.get("sweep_csr_1t_edge_cap_abort")
        is_to = w.get("sweep_csr_1t_to")
        is_ab_pk = w.get("sweep_csr_1t_mb_is_abort_peak")
        if not isinstance(is_ab_pk, bool):
            fail(f"E-Add3 missing boolean `sweep_csr_1t_mb_is_abort_peak` on {wid}")
        if is_ab_pk is not bool(bool(is_cap) or bool(is_to)):
            fail(f"E-Add3 `sweep_csr_1t_mb_is_abort_peak` inconsistent on {wid}")
        csr_mb = ensure_finite(w.get("sweep_csr_1t_mb"), f"e_add3.{wid}.sweep_csr_1t_mb")
        if is_cap is True:
            if is_to is True:
                fail(f"E-Add3 conflates sweep_csr_1t edge_cap_abort with timeout on {wid}")
            if csr_mb <= 1.0:
                fail(f"E-Add3 sweep_csr_1t edge_cap_abort peak MB implausibly small ({csr_mb} <= 1.0) on {wid}")

    p3 = loaded["e_add3_patterns_frozen.json"]
    if len(p3.get("workloads", {})) != n_wl or len(p3.get("tropical_workloads", {})) != n_wl:
        fail(f"Expected {n_wl} Ring & {n_wl} Tropical workloads in e_add3_patterns_frozen.json")
    for wid, w in p3["workloads"].items():
        if int(w["total_rows"]) != int(fz_w[wid]["total_rows"]):
            fail(f"E-Add3 patterns row mismatch on {wid}")

    sqlite_modes = ("consolidated_indexed", "direct_indexed", "direct_raw", "wedge_indexed")
    sq = loaded["e_add4_duckdb_explain_and_sqlite.json"].get("sqlite3_comparison", {})
    if len(sq) != n_wl:
        fail(f"Expected {n_wl} SQLite3 workloads, got {len(sq)}")
    for wid, modes in sq.items():
        ref = fz_w[wid]
        if not isinstance(modes, dict) or set(modes.keys()) != set(sqlite_modes):
            fail(f"SQLite3 modes mismatch on {wid}: got={sorted(modes.keys()) if isinstance(modes, dict) else type(modes).__name__}")
        for mname in sqlite_modes:
            r = modes[mname]
            st = r.get("status")
            if st == "OK":
                if r.get("bit_exact_vs_cyclicfaq") is not True:
                    fail(f"SQLite3 OK row missing bit_exact_vs_cyclicfaq=true on {wid}/{mname}")
                if (
                    str(r.get("total_c4")) != str(ref["total_c4"])
                    or str(r.get("global_trop")) != str(ref["global_trop"])
                    or str(r.get("c4_hash")) != str(ref["c4_hash"])
                    or str(r.get("trop_hash")) != str(ref["trop_hash"])
                ):
                    fail(f"SQLite3 bit-exact mismatch on {wid}/{mname}")
            elif st != "TIMEOUT":
                fail(f"Disallowed SQLite3 status `{st}` on {wid}/{mname}")

    e5 = load_strict_json(res / "e_add5_external_baselines_xeon.json")
    check_matching_source_shas(e5, "e_add5_external_baselines_xeon.json", eng_sha, bench_sha, require_both=False)
    e5_hp = str(e5.get("hardware_platform", ""))
    if "Xeon" not in e5_hp or "EPYC" in e5_hp:
        fail(f"Step C Platform A isolation tag invalid in e_add5_external_baselines_xeon.json: `{e5_hp}`")
    check_positive_addon_metrics(e5, "e_add5_external_baselines_xeon.json")
    for wid, ew in e5.get("workloads", {}).items():
        if wid not in fz_w:
            fail(f"E-Add5 unknown workload `{wid}`")
        ref = fz_w[wid]
        if str(ew.get("gbin_sha256")) != str(ref["gbin_sha256"]):
            fail(f"E-Add5 gbin_sha256 mismatch on `{wid}`")
        for bk in ("bouros_optfs", "factorized_dyadic_ayz", "postgres_gist_direct", "postgres_gist_wedge"):
            rec = ew.get(bk, {})
            is_to = bool(rec.get("timeout", False))
            is_ec = bool(rec.get("edge_cap_abort", False))
            if is_to and is_ec:
                fail(f"E-Add5 conflates timeout and edge_cap_abort on {wid}/{bk}")
            if not is_to and not is_ec:
                if rec.get("bit_exact") is not True:
                    fail(f"E-Add5 bit_exact not true on {wid}/{bk}")
                if "total_c4" in rec and str(rec["total_c4"]) != str(ref["total_c4"]):
                    fail(f"E-Add5 total_c4 parity mismatch on {wid}/{bk}")
                if "c4_hash" in rec and str(rec["c4_hash"]) != str(ref["c4_hash"]):
                    fail(f"E-Add5 c4_hash parity mismatch on {wid}/{bk}")

    g2x2 = loaded["e_add4_duckdb_2x2_threads.json"]
    if str(g2x2.get("mode", "")) != "duckdb_thread_grid_2x2" or not g2x2.get("workloads"):
        fail("e_add4_duckdb_2x2_threads.json invalid mode or empty workloads")
    for wid, gw in g2x2["workloads"].items():
        if wid not in fz_w:
            fail(f"DuckDB 2x2 unknown workload `{wid}`")
        for ck, cv in gw.get("cells", {}).items():
            if cv.get("bit_exact_vs_cyclicfaq") is not True:
                fail(f"DuckDB 2x2 cell `{wid}/{ck}` not bit-exact")

    bio = load_strict_json(res / "e_add4_encode_bio_cases.json")
    for sp, ref_ws in (("dev", dv_w), ("frozen", fz_w)):
        b = bio.get(sp, {})
        ew = ref_ws["ENCODE-W2_k562_genome"]
        tot_c4 = int(b.get("total_c4", -1))
        tot_k4 = int(b.get("total_k4_helly", -1))
        non_helly = int(b.get("total_non_helly_c4", -1))
        if tot_c4 < 0 or tot_k4 < 0 or non_helly < 0 or non_helly > tot_c4 or (tot_k4 + non_helly) != tot_c4:
            fail(f"ENCODE bio witness invariant broken on {sp}: c4={tot_c4}, k4={tot_k4}, non_helly={non_helly}")
        if str(tot_c4) != str(ew["total_c4"]) or str(tot_k4) != str(ew["total_k4"]) or int(b.get("total_rows", -1)) != int(ew["total_rows"]):
            fail(f"ENCODE bio witness mismatch on {sp}: got=({tot_c4},{tot_k4}) expected=({ew['total_c4']},{ew['total_k4']})")

    pb_ad = summary.get("platform_b_epyc", {}).get("step_c_addons", {})
    bio_sum = pb_ad.get("e_add4_encode_bio_cases", {})
    for sp in ("dev", "frozen"):
        if str(bio_sum.get(f"{sp}_total_c4")) != str(bio[sp]["total_c4"]) or str(bio_sum.get(f"{sp}_non_helly_c4")) != str(bio[sp]["total_non_helly_c4"]):
            fail(f"SUMMARY.json step_c_addons bio {sp} mismatch")

    p1_xeon = loaded["e_add1_perf_stat_xeon_1t.json"]
    if ("ho" + "st") in p1_xeon:
        fail("Internal hostname key leaked in e_add1_perf_stat_xeon_1t.json")
    addons_md_p = res / "ADDONS_REPORT.md"
    if not addons_md_p.is_file():
        fail("Missing exp_addons/results/ADDONS_REPORT.md")
    addons_txt = addons_md_p.read_text(encoding="utf-8")
    if "StaticMaxEndIndex+DFS" not in addons_txt:
        fail("ADDONS_REPORT.md E-Add3c missing accurate `StaticMaxEndIndex+DFS` baseline label")
    if "vs `Sweep+CSR`" in addons_txt or "Sweep+CSR` parity verified" in addons_txt:
        fail("ADDONS_REPORT.md E-Add3c still mislabels StaticMaxEndIndex+DFS as Sweep+CSR")
    if "Top1%" in addons_txt or "Max-Group Share" not in addons_txt:
        fail("ADDONS_REPORT.md Zipf table must label `Max-Group Share %` (not `Top1%`)")
    addons_lines = addons_txt.splitlines()
    for row in p1_xeon.get("engine_comparison_1t", []):
        if row.get("timed_out") is True:
            wid_r, eng_r = str(row["workload"]), str(row["engine"])
            matched = [ln for ln in addons_lines if f"| {wid_r} |" in ln and f"| {eng_r} |" in ln]
            if not matched or not all("TIMEOUT" in ln for ln in matched):
                fail(f"E-Add1 timed_out row `{wid_r}/{eng_r}` printed without TIMEOUT marker in ADDONS_REPORT.md")


def check_docs_and_literature(root: Path, summary: dict) -> None:
    req_docs = (
        "REPORT.md",
        "THEOREMS_AND_PROOFS_V3.md",
        "LITERATURE_GATE_V3.md",
        "theory/upper_bounds.md",
        "theory/lower_bounds.md",
    )
    forbid_placeholders = (
        "PLACE" + "HOLDER",
        "TB" + "D",
        "TO" + "DO",
        "<place" + "holder>",
        "not yet " + "verified",
    )
    doc_texts = {}
    for rel in req_docs:
        p = root / rel
        if not p.is_file():
            fail(f"Missing required documentation file: {rel}")
        txt = p.read_text(encoding="utf-8")
        if len(txt.strip()) < 200:
            fail(f"Documentation file unexpectedly short: {rel}")
        for tok in forbid_placeholders:
            if tok in txt:
                fail(f"Unresolved template placeholder `{tok}` in {rel}")
        doc_texts[rel] = txt

    th_txt = doc_texts["THEOREMS_AND_PROOFS_V3.md"]
    lit_txt = doc_texts["LITERATURE_GATE_V3.md"]
    rep_txt = doc_texts["REPORT.md"]
    for req_tok in ("101", "42", "24", "32", "56", "143", "Open #1", "Open #5"):
        if req_tok not in th_txt:
            fail(f"THEOREMS_AND_PROOFS_V3.md missing required classification marker `{req_tok}`")
    if "arXiv:2610.06783" not in lit_txt or "STOC 2022" not in lit_txt:
        fail("LITERATURE_GATE_V3.md missing required complexity anchor citations (arXiv:2610.06783 / STOC 2022)")
    if "Zhi-Yuan Ma" in lit_txt or "Yuan-Cheng Yu" in lit_txt or "Zhiyuan Ma" not in lit_txt or "Yuancheng Yu" not in lit_txt:
        fail("LITERATURE_GATE_V3.md author precision check failed for arXiv:2610.42012 (Zhiyuan Ma, Yuancheng Yu)")
    if "bin/verify_upper_v3" in th_txt or "bin/verify_lower_v3" in th_txt:
        fail("THEOREMS_AND_PROOFS_V3.md references removed prebuilt bin/ executable path")
    if r"\alpha \in (1,2)" in th_txt or r"\alpha \in (1, 2)" in th_txt:
        fail("THEOREMS_AND_PROOFS_V3.md still carries stale open interval (1,2) for ABKZ exponent")
    stale_contradictions = (
        "Open #1-#3 remain open",
        "Open #1–#3 remain open",
        "Open #1-#5 remain unresolved",
        "3SUM-hard unconditional",
    )
    for bad in stale_contradictions:
        if bad in lit_txt or bad in th_txt:
            fail(f"Stale/contradictory claim `{bad}` in LITERATURE_GATE_V3.md or THEOREMS_AND_PROOFS_V3.md")
    excluded_tok_a = "str" + "etch_cotree_hhdg"
    excluded_tok_b = "str" + "etch_wip_excluded"
    for excluded_tok in (excluded_tok_a, excluded_tok_b):
        for rel, txt in doc_texts.items():
            if excluded_tok in txt:
                fail(f"Rejected excluded branch reference ({excluded_tok}) leaked into {rel}")

    readme_p = root / "README.md"
    addons_p = root / "exp_addons" / "results" / "ADDONS_REPORT.md"
    for rel_extra, p_extra in (("README.md", readme_p), ("exp_addons/results/ADDONS_REPORT.md", addons_p)):
        if p_extra.is_file():
            etxt = p_extra.read_text(encoding="utf-8")
            for bad_enc in ("BED tracks (`r5/r6`", "BED relations (`r5/r6`", "6 independent BED", "6 real BED"):
                if bad_enc in etxt:
                    fail(f"Inaccurate ENCODE r6 BED provenance `{bad_enc}` in {rel_extra}")
    if "duration sextiles" not in rep_txt:
        fail("REPORT.md missing explicit ENCODE 6-role r6 duration-sextile provenance note")
    if "Best SQL / E2E 8T" not in rep_txt or "| E2E / Best SQL 8T |" in rep_txt:
        fail("REPORT.md DuckDB table header direction must be `Best SQL / E2E 8T`")
    if "Best-10 / Hyb" not in rep_txt or "Hyb/Best-10" in rep_txt:
        fail("REPORT.md Platform A table header direction must be `Best-10 / Hyb` (not `Hyb/Best-10`)")
    if "Max-Group Share %" not in rep_txt or "zero hardware PMU/LLC counter claims" not in rep_txt:
        fail("REPORT.md Step C section missing `Max-Group Share %` or explicit zero hardware PMU/LLC note")
    if "Archive Schema Scope" not in rep_txt:
        fail("REPORT.md missing explicit Step C archive-vs-current-script schema scope note")
    if "64-core" in th_txt or "64-core" in doc_texts["theory/lower_bounds.md"]:
        fail("THEOREMS_AND_PROOFS_V3.md or theory/lower_bounds.md still carries stale `64-core` census phrasing")
    if "Theorem 1.1" in lit_txt or "Theorem 1.1" in th_txt or "Theorem 1.1" in doc_texts["theory/lower_bounds.md"]:
        fail("Theory/literature docs still carry stale `Theorem 1.1` (should be Theorem 1)")
    if "Google_Borg_2019" in rep_txt:
        fail("REPORT.md carries inaccurate `Google_Borg_2019` label (data is Google_Borg_2011)")
    if "excluding 60M-edge CSR aborts" not in rep_txt:
        fail("REPORT.md missing explicit exclusion of 60M-edge CSR aborts from synth speedup denominator")

    k7_atlas = load_strict_json(root / "theory" / "k7_frontier_atlas.json")
    k7_sum = k7_atlas.get("summary", {})
    if int(k7_sum.get("total_connected_k7", 0)) != 853 or int(k7_sum.get("hhdg_free_total", 0)) != 308:
        fail("k7_frontier_atlas.json census mismatch (expected 853 connected / 308 HHDG-free)")
    if int(k7_sum.get("hhdg_needs_extension_total", -1)) == 123:
        fail("k7_frontier_atlas.json still carries stale L2 label hhdg_needs_extension_total=123")
    if int(k7_sum.get("hhdg_unconditional_upper_total", -1)) != 275 or int(k7_sum.get("hhdg_conditional_thm4a_total", -1)) != 14 or int(k7_sum.get("hhdg_open_undecided_total", -1)) != 19:
        fail("k7_frontier_atlas.json split mismatch (expected 275 unconditional / 14 Thm 4A conditional / 19 open)")
    if "free_sep_cograph_only_thm4a" in k7_sum or int(k7_sum.get("free_sep_cograph_thm3a_larger_block", -1)) != 19:
        fail("k7_frontier_atlas.json still carries stale `free_sep_cograph_only_thm4a` or invalid `free_sep_cograph_thm3a_larger_block`")
    workers_val = k7_sum.get("workers")
    if not isinstance(workers_val, int) or isinstance(workers_val, bool) or workers_val != 8 or k7_sum.get("verify_all_masks") is not True:
        fail(f"k7_frontier_atlas.json census provenance mismatch: expected workers=8 and verify_all_masks=true, got workers={workers_val!r}, verify_all_masks={k7_sum.get('verify_all_masks')}")
    for w_key, exp_len in (
        ("cograph_2c_samples", 47),
        ("sep_larger_block_samples", 15),
        ("open_2c_p4_graphs", 20),
    ):
        w_list = k7_atlas.get(w_key)
        if not isinstance(w_list, list) or len(w_list) != exp_len:
            fail(f"k7_frontier_atlas.json witness list `{w_key}` length mismatch: expected {exp_len}, got {len(w_list) if isinstance(w_list, list) else type(w_list).__name__}")
        seen_g6 = set()
        for idx, item in enumerate(w_list):
            if not isinstance(item, dict) or not str(item.get("g6", "")).strip():
                fail(f"k7_frontier_atlas.json `{w_key}[{idx}]` invalid or missing g6")
            g6_s = str(item.get("g6", "")).strip()
            if g6_s in seen_g6:
                fail(f"k7_frontier_atlas.json `{w_key}` contains duplicate witness g6 `{g6_s}`")
            seen_g6.add(g6_s)
            if w_key == "sep_larger_block_samples":
                if not isinstance(item.get("blocks"), list) or not item.get("blocks"):
                    fail(f"k7_frontier_atlas.json `{w_key}[{idx}]` missing non-empty `blocks`")
            elif int(item.get("m", 0)) <= 0:
                fail(f"k7_frontier_atlas.json `{w_key}[{idx}]` invalid or missing m")
    k7_ctrls = k7_atlas.get("controls")
    if not isinstance(k7_ctrls, dict) or len(k7_ctrls) != 8 or any(not isinstance(v, dict) or not v for v in k7_ctrls.values()):
        fail("k7_frontier_atlas.json `controls` missing or incomplete (expected 8 non-empty control entries)")

    tsv_path = root / "results.tsv"
    if not tsv_path.is_file():
        fail("Missing results.tsv")
    with tsv_path.open(encoding="utf-8") as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    if len(rows) != 2 * len(ALL_V3_WORKLOAD_IDS):
        fail(f"Expected {2 * len(ALL_V3_WORKLOAD_IDS)} rows in results.tsv ({len(ALL_V3_WORKLOAD_IDS)} frozen + {len(ALL_V3_WORKLOAD_IDS)} dev), got {len(rows)}")
    for r in rows:
        sw = summary["splits"][r["split"]]["workloads"][r["wid"]]
        if str(r["c4_hash"]) != str(sw["c4_hash"]) or str(r["total_c4"]) != str(sw["total_c4"]):
            fail(f"results.tsv vs SUMMARY.json parity mismatch on {r['split']}/{r['wid']}")


def check_clean_room_offline_rebuild(root: Path) -> None:
    """Verify byte-exact deterministic rebuild in an isolated empty output directory with offline env."""
    builder = root / "scripts" / "build_deliverables_v3.py"
    if not builder.is_file():
        fail(f"Missing builder script: {builder}")
    with tempfile.TemporaryDirectory(prefix="cyclicfaq_v3_cleanroom_") as td:
        clean_root = Path(td) / "clean_pkg"
        out_dir = Path(td) / "empty_out"
        out_dir.mkdir(parents=True, exist_ok=True)
        for sub in ("src", "scripts", "raw_data", "data_dev", "data_frozen", "theory", "exp_addons", "duckdb_ext"):
            src_sub = root / sub
            if src_sub.is_dir():
                shutil.copytree(src_sub, clean_root / sub)
        for lf in ("upper_verification.log", "lower_verification.log"):
            if (root / lf).is_file():
                shutil.copy2(root / lf, clean_root / lf)

        env = {k: os.environ[k] for k in ("PATH", "LANG", "LC_ALL", "TMPDIR") if k in os.environ}
        env["CYCLICFAQ_OFFLINE"] = "1"
        env["HTTP_PROXY"] = ""
        env["HTTPS_PROXY"] = ""
        env["ALL_PROXY"] = ""
        flags = ["-OB"] if not __debug__ else ["-B"]
        proc = subprocess.run(
            [sys.executable, *flags, str(clean_root / "scripts" / "build_deliverables_v3.py"),
             "--root", str(clean_root), "--out-dir", str(out_dir)],
            capture_output=True, text=True, env=env, check=False,
        )
        if proc.returncode != 0:
            fail(f"Clean-room offline rebuild failed (rc={proc.returncode}): {proc.stderr or proc.stdout}")
        for fname in ("SUMMARY.json", "results.tsv", "REPORT.md"):
            orig_p = root / fname
            reb_p = out_dir / fname
            if not orig_p.is_file() or not reb_p.is_file():
                fail(f"Missing deliverable during clean-room rebuild check: {fname}")
            if sha256_file(orig_p) != sha256_file(reb_p):
                fail(f"Byte-level clean-room rebuild mismatch on {fname}!")

        epyc_builder = clean_root / "scripts" / "build_epyc_stage2_jsons.py"
        epyc_up = clean_root / "raw_data" / "cluster_epyc" / "raw_upstream"
        if not epyc_builder.is_file() or not epyc_up.is_dir():
            fail("Missing EPYC Stage 2 clean-room builder or raw_upstream directory")
        epyc_out = Path(td) / "epyc_out"
        epyc_out.mkdir(parents=True, exist_ok=True)
        eproc = subprocess.run(
            [sys.executable, *flags, str(epyc_builder), "--out-dir", str(epyc_out)],
            capture_output=True, text=True, env=env, check=False,
        )
        if eproc.returncode != 0:
            fail(f"EPYC Stage 2 offline rebuild failed (rc={eproc.returncode}): {eproc.stderr or eproc.stdout}")
        for ef in ("cpp_v3_scale64_epyc.json", "baseline_60s_epyc.json"):
            orig_ep = root / "raw_data" / "cluster_epyc" / ef
            reb_ep = epyc_out / ef
            if not orig_ep.is_file() or not reb_ep.is_file() or sha256_file(orig_ep) != sha256_file(reb_ep):
                fail(f"Byte-level EPYC Stage 2 offline rebuild mismatch on {ef}!")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(DEFAULT_ROOT))
    ap.add_argument("--rerun-cpp", action="store_true")
    ap.add_argument("--check-skeleton", action="store_true")
    ap.add_argument("--check-data", action="store_true")
    args = ap.parse_args()

    root = Path(args.root).resolve()
    n_py = check_py_hygiene(root)

    if args.check_skeleton:
        print(json.dumps({
            "script": "verify_deliverables_v3.py",
            "mode": "-OB" if not __debug__ else "-B",
            "ast_py_clean": n_py,
            "status": "SKELETON_HYGIENE_OK_PENDING_DELIVERABLES",
        }, indent=2))
        return 0

    if args.check_data:
        gbin_meta = check_gbin_binding_and_disjointness(root)
        print(json.dumps({
            "script": "verify_deliverables_v3.py",
            "mode": "-OB" if not __debug__ else "-B",
            "ast_py_clean": n_py,
            "dev_workloads": len(gbin_meta["dev"]),
            "frozen_workloads": len(gbin_meta["frozen"]),
            "encode_dev_rows": gbin_meta["dev"]["ENCODE-W1_k562_by_chrom"]["total_rows"],
            "encode_frozen_rows": gbin_meta["frozen"]["ENCODE-W1_k562_by_chrom"]["total_rows"],
            "tlc8_dev_rows": gbin_meta["dev"]["TLC-W8_3wk_by_PU"]["total_rows"],
            "tlc8_frozen_rows": gbin_meta["frozen"]["TLC-W8_3wk_by_PU"]["total_rows"],
            "status": "DATA_INTEGRITY_AND_DISJOINTNESS_OK",
        }, indent=2))
        return 0

    n_manifest = check_sha256_manifest(root)
    eng_sha = sha256_file(root / "src" / "engine_v3.hpp")
    bench_sha = sha256_file(root / "src" / "bench_v3.cpp")
    gbin_meta = check_gbin_binding_and_disjointness(root)
    summary = load_strict_json(root / "SUMMARY.json")
    sp_prov = summary.get("source_provenance", {})
    if str(sp_prov.get("engine_v3_hpp_sha256", "")) != eng_sha or str(sp_prov.get("bench_v3_cpp_sha256", "")) != bench_sha:
        fail("SUMMARY.json source_provenance SHA-256 mismatch vs src/")
    check_theory_and_summary(root, summary)
    cal = check_calibration(root, summary, gbin_meta, eng_sha, bench_sha)
    cpp_dev = check_cpp_split(root, "dev", gbin_meta, cal, summary, eng_sha, bench_sha)
    cpp_fz = check_cpp_split(root, "frozen", gbin_meta, cal, summary, eng_sha, bench_sha)
    check_synth_scaling(root, summary, eng_sha, bench_sha)
    check_yao_hygiene_and_l2_parity(root, cpp_fz, summary, cal)
    check_cluster_epyc_isolation(root, cpp_fz, summary, eng_sha, bench_sha)
    check_exp_addons_and_isolation(root, cpp_dev, cpp_fz, summary, eng_sha, bench_sha)
    check_duckdb_split(root, "dev", gbin_meta, cpp_dev, eng_sha, bench_sha, cal)
    check_duckdb_split(root, "frozen", gbin_meta, cpp_fz, eng_sha, bench_sha, cal)
    check_live_cpp_spotchecks(root, cpp_dev, cpp_fz, args.rerun_cpp, cal)
    check_docs_and_literature(root, summary)
    check_clean_room_offline_rebuild(root)

    print(json.dumps({
        "script": "verify_deliverables_v3.py",
        "mode": "-OB" if not __debug__ else "-B",
        "ast_py_clean": n_py,
        "manifest_files_verified": n_manifest,
        "dev_workloads": len(gbin_meta["dev"]),
        "frozen_workloads": len(gbin_meta["frozen"]),
        "rerun_cpp": args.rerun_cpp,
        "status": "ALL_V3_CHECKS_PASSED",
    }, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
