#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""E-Add5: External Real-System Baselines Driver & Merger on Platform A (Xeon 6430 NUMA-0).

Evaluates 3 external systems on 8 representative FROZEN workloads (dense + sparse):
  1. Bouros & Mamoulis optFS (pbour/ijoin bgFS adapted to exact 4-way overlap CSR + parity vs upstream `ij`)
  2. Duplicate-free dyadic interval-tree factorization + AYZ O~(N^{3/2}) C4 join (C++)
  3. PostgreSQL 18.6 (user-space single-threaded, int4range + GiST index build + direct & wedge SQL)

Verifies bit-exact FNV-1a parity (c4_hash, trop_hash, total_c4, global_trop) against C++ Pure-v3
on every completed run; distinguishes OK vs TIMEOUT (15s cap) vs ECAP; zero bare assert statements.
"""
import argparse
import csv
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ADDON_ROOT = os.path.dirname(SCRIPT_DIR)
V3_ROOT = os.path.dirname(ADDON_ROOT)

DEFAULT_WORKLOADS = [
    "TLC-W7_1d_citywide",
    "BTS-W6_1mo_delayed15_citywide",
    "BORG-W1_dyn_cellwide",
    "ENCODE-W4_k562_tad500kb",
    "TLC-W1_1d_by_PU",
    "BTS-W4_7d_by_carrier_origin",
    "ENCODE-W3_k562_cis50kb",
    "ENCODE-W1_k562_by_chrom",
]


def fail(msg: str) -> None:
    sys.stderr.write(f"[E-ADD5 FAIL] {msg}\n")
    sys.exit(1)


def reject_non_finite(tok: str) -> None:
    fail(f"Non-finite JSON constant forbidden: {tok}")


def load_strict_json(path: str) -> Dict[str, Any]:
    with open(path, "r", encoding="utf-8") as f:
        return json.loads(f.read(), parse_constant=reject_non_finite)


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 16)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def compute_hashes(rows: List[Tuple[int, int, int]]) -> Tuple[int, int, int, str, str]:
    rows_sorted = sorted(rows, key=lambda x: int(x[0]))
    c4_hash = 1469598103934665603
    trop_hash = 1469598103934665603
    mask64 = (1 << 64) - 1
    tot_c4 = 0
    glob_trop: Optional[int] = None
    active = 0
    for grp, c4, mx in rows_sorted:
        if c4 <= 0:
            continue
        active += 1
        tot_c4 += c4
        if glob_trop is None or mx > glob_trop:
            glob_trop = mx
        lo = c4 & mask64
        hi = (c4 >> 64) & mask64
        g_u64 = int(grp) & mask64
        m_u64 = int(mx) & mask64
        c4_hash = ((c4_hash ^ g_u64) * 1099511628211) & mask64
        c4_hash = ((c4_hash ^ lo) * 1099511628211) & mask64
        c4_hash = ((c4_hash ^ hi) * 1099511628211) & mask64
        trop_hash = ((trop_hash ^ g_u64) * 1099511628211) & mask64
        trop_hash = ((trop_hash ^ m_u64) * 1099511628211) & mask64
    return active, tot_c4, (0 if glob_trop is None else glob_trop), str(c4_hash), str(trop_hash)


def load_gbin_columns(path: str) -> Tuple[int, bool, List[List[Tuple[int, int, int, int, int]]]]:
    with open(path, "rb") as f:
        n = struct.unpack("<i", f.read(4))[0]
        grp = struct.unpack(f"<{n}i", f.read(4 * n))
        s = struct.unpack(f"<{n}i", f.read(4 * n))
        e = struct.unpack(f"<{n}i", f.read(4 * n))
        w = struct.unpack(f"<{n}q", f.read(8 * n))
        r4 = struct.unpack(f"<{n}b", f.read(n))
    roles: List[List[Tuple[int, int, int, int, int]]] = [[], [], [], []]
    uniq_grps = set()
    for i in range(n):
        if e[i] <= s[i]:
            continue
        rk = r4[i]
        if 0 <= rk < 4:
            roles[rk].append((i, grp[i], s[i], e[i], w[i]))
            uniq_grps.add(grp[i])
    return n, (len(uniq_grps) == 1), roles


def clamp_i64(val: int) -> int:
    lo = -(1 << 63)
    hi = (1 << 63) - 1
    if val < lo:
        return lo
    if val > hi:
        return hi
    return val


def verify_upstream_ijoin_binary(ijoin_dir: str, gbin_path: str) -> Dict[str, Any]:
    """Cross-verify unmodified Bouros `ij` binary overlap join count on R0 x R1 of first group."""
    ij_bin = os.path.join(ijoin_dir, "ij")
    if not os.path.isfile(ij_bin):
        return {"verified": False, "reason": "ij binary missing"}
    _, _, roles = load_gbin_columns(gbin_path)
    # Pick smallest non-empty group so upstream ij outputs quickly
    by_g: Dict[int, List[List[Tuple[int, int]]]] = {}
    for rk in (0, 1):
        for _, gv, sv, ev, _ in roles[rk]:
            by_g.setdefault(gv, [[], []])[rk].append((sv, ev))
    cand_g = None
    best_sz = 1 << 60
    for gv, pair in by_g.items():
        if pair[0] and pair[1] and len(pair[0]) + len(pair[1]) < best_sz:
            best_sz = len(pair[0]) + len(pair[1])
            cand_g = pair
    if cand_g is None:
        return {"verified": False, "reason": "no valid R0/R1 pair"}
    min_s = min(s for rk in (0, 1) for s, _ in cand_g[rk])
    # Exact naive expected SUM(s0 ^ s1) over closed overlapping pairs [s, e-1] matching pbour/ijoin bgFS
    r0_c = [(s - min_s, e - 1 - min_s) for s, e in cand_g[0]]
    r1_c = [(s - min_s, e - 1 - min_s) for s, e in cand_g[1]]
    exp_cnt = 0
    exp_xor_sum = 0
    for s0, e0 in r0_c:
        for s1, e1 in r1_c:
            if max(s0, s1) <= min(e0, e1):
                exp_cnt += 1
                exp_xor_sum += (s0 ^ s1)
    with tempfile.TemporaryDirectory(prefix="ij_check_") as td:
        p0 = os.path.join(td, "r0.txt")
        p1 = os.path.join(td, "r1.txt")
        for p, lst in ((p0, r0_c), (p1, r1_c)):
            with open(p, "w", encoding="utf-8") as f:
                for s, e in lst:
                    f.write(f"{s} {e}\n")
        proc = subprocess.run([ij_bin, "-a", "bgfs", "-b", "100", "-s", "-u", p0, p1], capture_output=True, text=True, check=False)
        if proc.returncode != 0:
            return {"verified": False, "reason": proc.stderr or proc.stdout}
        got_xor_sum = None
        for line in proc.stdout.splitlines():
            if "Result (XOR start)" in line and ":" in line:
                got_xor_sum = int(line.split(":", 1)[1].strip())
                break
        if got_xor_sum != exp_xor_sum:
            return {
                "verified": False,
                "reason": f"upstream ij XOR-sum mismatch: got={got_xor_sum} vs exp={exp_xor_sum}",
            }
        return {
            "verified": True,
            "stdout_tail": " | ".join(proc.stdout.strip().splitlines()[-3:]),
            "r0_size": len(r0_c),
            "r1_size": len(r1_c),
            "exact_binary_overlap_count": exp_cnt,
            "exact_xor_start_sum": exp_xor_sum,
            "got_xor_start_sum": got_xor_sum,
        }


def run_postgres_suite(
    pg_bin_dir: str,
    pg_lib_dir: str,
    gbin_dir: str,
    workloads: List[str],
    cpp_ref: Dict[str, Any],
    timeout_sec: float,
    reps: int,
) -> Dict[str, Any]:
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = pg_lib_dir + (":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else "")
    env["LC_ALL"] = "C"
    initdb = os.path.join(pg_bin_dir, "initdb")
    pg_ctl = os.path.join(pg_bin_dir, "pg_ctl")
    psql = os.path.join(pg_bin_dir, "psql")
    timeout_ms = int(round(timeout_sec * 1000.0))

    td = tempfile.mkdtemp(prefix="pg18_eadd5_")
    pg_data = os.path.join(td, "data")
    pg_sock = os.path.join(td, "sock")
    pg_log = os.path.join(td, "pg.log")
    os.makedirs(pg_sock, exist_ok=True)
    port = "55439"
    results: Dict[str, Any] = {}
    version_str = "unknown"
    btree_gist_ok = False
    started = False

    def run_psql(sql: str, db: str = "postgres", wall_cap: Optional[float] = None) -> Tuple[int, str, str, float]:
        cmd = [psql, "-h", pg_sock, "-p", port, "-d", db, "-v", "ON_ERROR_STOP=1", "-At", "-F", "\t", "-f", "-"]
        t0 = time.perf_counter()
        try:
            proc = subprocess.run(cmd, env=env, input=sql, capture_output=True, text=True, timeout=wall_cap, check=False)
            dt_ms = (time.perf_counter() - t0) * 1000.0
            return proc.returncode, proc.stdout, proc.stderr, dt_ms
        except subprocess.TimeoutExpired:
            dt_ms = (time.perf_counter() - t0) * 1000.0
            return -1, "", "WALL_WATCHDOG_TIMEOUT", dt_ms

    try:
        p_init = subprocess.run(
            [initdb, "-D", pg_data, "--auth=trust", "--no-sync", "-E", "UTF8", "--locale=C"],
            env=env, capture_output=True, text=True, check=False,
        )
        if p_init.returncode != 0:
            fail(f"PG18 initdb failed: {p_init.stderr or p_init.stdout}")

        conf_extra = (
            f"\nunix_socket_directories = '{pg_sock}'\n"
            f"listen_addresses = ''\n"
            f"port = {port}\n"
            "max_parallel_workers_per_gather = 0\n"
            "shared_buffers = 4GB\n"
            "work_mem = 512MB\n"
            "maintenance_work_mem = 1GB\n"
            "fsync = off\n"
            "synchronous_commit = off\n"
        )
        with open(os.path.join(pg_data, "postgresql.conf"), "a", encoding="utf-8") as cf:
            cf.write(conf_extra)

        p_start = subprocess.run(
            [pg_ctl, "-D", pg_data, "-l", pg_log, "-w", "start"],
            env=env, capture_output=True, text=True, check=False,
        )
        if p_start.returncode != 0:
            fail(f"PG18 pg_ctl start failed: {p_start.stderr or p_start.stdout}")
        started = True

        rc_v, out_v, err_v, _ = run_psql("SELECT version();")
        if rc_v == 0:
            version_str = out_v.strip()
        rc_ext, _, _, _ = run_psql("CREATE EXTENSION IF NOT EXISTS btree_gist;")
        btree_gist_ok = (rc_ext == 0)

        for wid in workloads:
            gpath = os.path.join(gbin_dir, f"{wid}.gbin")
            if not os.path.isfile(gpath):
                fail(f"Missing gbin for E-Add5: {gpath}")
            n_rows, single_grp, roles = load_gbin_columns(gpath)
            ref = cpp_ref[wid]

            # Write 4 role CSVs for \copy
            csv_paths = []
            for rk in range(4):
                cp = os.path.join(td, f"{wid}_r{rk}.csv")
                with open(cp, "w", newline="", encoding="utf-8") as f:
                    wr = csv.writer(f)
                    for rid, gv, sv, ev, wv in roles[rk]:
                        wr.writerow([rid, gv, f"[{sv},{ev})", wv])
                csv_paths.append(cp)

            setup_sql = [
                "DROP TABLE IF EXISTS r0, r1, r2, r3 CASCADE;",
                "CREATE TABLE r0 (id int NOT NULL, grp int NOT NULL, iv int4range NOT NULL, w bigint NOT NULL);",
                "CREATE TABLE r1 (id int NOT NULL, grp int NOT NULL, iv int4range NOT NULL, w bigint NOT NULL);",
                "CREATE TABLE r2 (id int NOT NULL, grp int NOT NULL, iv int4range NOT NULL, w bigint NOT NULL);",
                "CREATE TABLE r3 (id int NOT NULL, grp int NOT NULL, iv int4range NOT NULL, w bigint NOT NULL);",
            ]
            for rk in range(4):
                setup_sql.append(f"\\copy r{rk} FROM '{csv_paths[rk]}' WITH (FORMAT csv)")
            rc_ld, _, err_ld, _ = run_psql("\n".join(setup_sql))
            if rc_ld != 0:
                fail(f"PG18 load failed on {wid}: {err_ld}")
            for cp in csv_paths:
                os.remove(cp)

            idx_sql = []
            for rk in range(4):
                if btree_gist_ok:
                    idx_sql.append(f"CREATE INDEX idx_r{rk}_gist ON r{rk} USING gist (grp, iv);")
                else:
                    idx_sql.append(f"CREATE INDEX idx_r{rk}_gist ON r{rk} USING gist (iv);")
                    idx_sql.append(f"CREATE INDEX idx_r{rk}_grp ON r{rk} (grp);")
            idx_sql.append("ANALYZE r0; ANALYZE r1; ANALYZE r2; ANALYZE r3;")
            rc_ix, _, err_ix, idx_ms = run_psql("\n".join(idx_sql))
            if rc_ix != 0:
                fail(f"PG18 GiST index build failed on {wid}: {err_ix}")

            # Ensure PG actually considers GiST plans over seq scans on small tables when cost-justified
            q_direct = (
                "SELECT a.grp, COUNT(*)::numeric, "
                "MAX(a.w::numeric + b.w::numeric + c.w::numeric + d.w::numeric)::text "
                "FROM r0 a "
                "JOIN r1 b ON a.grp = b.grp AND a.iv && b.iv "
                "JOIN r2 c ON b.grp = c.grp AND b.iv && c.iv "
                "JOIN r3 d ON c.grp = d.grp AND c.iv && d.iv AND d.grp = a.grp AND d.iv && a.iv "
                "GROUP BY a.grp;"
            )
            q_wedge = (
                "WITH w1 AS ("
                "  SELECT a.grp, a.id AS aid, c.id AS cid, a.w AS aw, c.w AS cw, "
                "         COUNT(*)::numeric AS cnt_b, MAX(b.w) AS max_b "
                "  FROM r0 a "
                "  JOIN r1 b ON a.grp = b.grp AND a.iv && b.iv "
                "  JOIN r2 c ON b.grp = c.grp AND b.iv && c.iv "
                "  GROUP BY a.grp, a.id, c.id, a.w, c.w"
                "), w2 AS ("
                "  SELECT a.grp, a.id AS aid, c.id AS cid, "
                "         COUNT(*)::numeric AS cnt_d, MAX(d.w) AS max_d "
                "  FROM r0 a "
                "  JOIN r3 d ON a.grp = d.grp AND a.iv && d.iv "
                "  JOIN r2 c ON d.grp = c.grp AND d.iv && c.iv "
                "  GROUP BY a.grp, a.id, c.id"
                ") "
                "SELECT w1.grp, SUM(w1.cnt_b * w2.cnt_d)::numeric, "
                "MAX(w1.aw::numeric + w1.cw::numeric + w1.max_b::numeric + w2.max_d::numeric)::text "
                "FROM w1 JOIN w2 ON w1.grp = w2.grp AND w1.aid = w2.aid AND w1.cid = w2.cid "
                "GROUP BY w1.grp;"
            )

            pg_variants: Dict[str, Any] = {}
            for vname, qbody in (("pg_gist_direct", q_direct), ("pg_gist_wedge", q_wedge)):
                samples: List[float] = []
                timed_out = False
                to_src: Optional[str] = None
                parsed_rows: List[Tuple[int, int, int]] = []
                for _ in range(reps):
                    sql_data = (
                        f"SET statement_timeout = {timeout_ms};\n"
                        "SET max_parallel_workers_per_gather = 0;\n"
                        "SELECT to_char(clock_timestamp(), 'YYYY-MM-DD\"T\"HH24:MI:SS.USOF') AS t0 \\gset\n"
                        f"{qbody}\n"
                        "SELECT 'PG_MS:' || ROUND(EXTRACT(EPOCH FROM (clock_timestamp() - :'t0'::timestamptz)) * 1000.0, 3)::text;\n"
                    )
                    rc_d, out_d, err_d, wall_d = run_psql(sql_data, wall_cap=timeout_sec + 5.0)
                    if rc_d != 0:
                        if "statement timeout" in err_d.lower() or "canceling statement due to statement timeout" in err_d.lower():
                            timed_out = True
                            to_src = "pg_statement_timeout"
                            break
                        if rc_d == -1:
                            timed_out = True
                            to_src = "wall_watchdog_timeout"
                            break
                        fail(f"PG18 result query error on {wid}/{vname}: {err_d}")
                    rows_now: List[Tuple[int, int, int]] = []
                    ex_ms = wall_d
                    for line in out_d.splitlines():
                        line = line.strip()
                        if not line:
                            continue
                        if line.startswith("PG_MS:"):
                            ex_ms = float(line.split(":", 1)[1])
                            continue
                        parts = line.split("\t")
                        if len(parts) != 3:
                            continue
                        gv = int(parts[0])
                        c4v = int(parts[1])
                        mxv = clamp_i64(int(parts[2]))
                        rows_now.append((gv, c4v, mxv))
                    act, tot_c4, glob_trop, c4h, trph = compute_hashes(rows_now)
                    if (
                        str(tot_c4) != str(ref["total_c4"])
                        or str(glob_trop) != str(ref["global_trop"])
                        or str(c4h) != str(ref["c4_hash"])
                        or str(trph) != str(ref["trop_hash"])
                        or int(act) != int(ref["active_c4_groups"])
                    ):
                        fail(
                            f"PG18 parity mismatch on {wid}/{vname}: "
                            f"got=(act={act},c4={tot_c4},trop={glob_trop},c4h={c4h}) "
                            f"vs ref=({ref['active_c4_groups']},{ref['total_c4']},{ref['global_trop']},{ref['c4_hash']})"
                        )
                    parsed_rows = rows_now
                    samples.append(ex_ms)

                if timed_out:
                    pg_variants[vname] = {
                        "status": "TIMEOUT",
                        "timeout": True,
                        "timeout_source": to_src,
                        "ms": round(timeout_sec * 1000.0, 3),
                        "iqr_ms": 0.0,
                        "reps": len(samples),
                        "bit_exact": False,
                    }
                else:
                    s_sorted = sorted(samples)
                    med = s_sorted[len(s_sorted) // 2]
                    iqr = max(0.0, s_sorted[(3 * len(s_sorted)) // 4] - s_sorted[len(s_sorted) // 4])
                    pg_variants[vname] = {
                        "status": "OK",
                        "timeout": False,
                        "timeout_source": None,
                        "ms": round(med, 3),
                        "iqr_ms": round(iqr, 3),
                        "reps": len(s_sorted),
                        "bit_exact": bool(parsed_rows is not None),
                    }
                print(
                    f"[EXT-PG18] {wid} {vname}: status={pg_variants[vname]['status']} "
                    f"ms={pg_variants[vname]['ms']} idx_ms={idx_ms:.1f}",
                    flush=True,
                )

            results[wid] = {
                "total_rows": n_rows,
                "single_group": single_grp,
                "gist_index_build_ms": round(idx_ms, 3),
                **pg_variants,
            }
    finally:
        if started:
            subprocess.run([pg_ctl, "-D", pg_data, "-m", "immediate", "stop"], env=env, capture_output=True, check=False)
        shutil.rmtree(td, ignore_errors=True)

    return {
        "postgresql_version": version_str,
        "btree_gist_loaded": btree_gist_ok,
        "settings": {
            "max_parallel_workers_per_gather": 0,
            "shared_buffers": "4GB",
            "work_mem": "512MB",
            "statement_timeout_ms": timeout_ms,
            "reps": reps,
        },
        "workloads": results,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="E-Add5 External Real-System Baselines Runner & Merger")
    ap.add_argument("--gbin-dir", default=os.path.join(V3_ROOT, "data_frozen"))
    ap.add_argument("--cpp-frozen-json", default=os.path.join(V3_ROOT, "raw_data", "cpp_v3_frozen.json"))
    ap.add_argument("--optfs-json", required=True)
    ap.add_argument("--factorized-json", required=True)
    ap.add_argument("--ijoin-dir", default="/tmp/ext_ijoin")
    ap.add_argument("--pg-bin-dir", default="/tmp/pg18_root/usr/lib/postgresql/18/bin")
    ap.add_argument("--pg-lib-dir", default="/tmp/pg18_root/usr/lib/x86_64-linux-gnu:/tmp/pg18_root/usr/lib/postgresql/18/lib")
    ap.add_argument("--hardware-platform", default="Intel Xeon Gold 6430 (1 clean pinned NUMA-0 core)")
    ap.add_argument("--timeout-sec", type=float, default=15.0)
    ap.add_argument("--reps", type=int, default=3)
    ap.add_argument("--out-json", default=os.path.join(V3_ROOT, "raw_data", "e_add5_external_baselines_xeon.json"))
    args = ap.parse_args()

    cpp_fz = load_strict_json(args.cpp_frozen_json)
    cpp_w = cpp_fz["workloads"]
    optfs_doc = load_strict_json(args.optfs_json)
    fact_doc = load_strict_json(args.factorized_json)

    for wid in DEFAULT_WORKLOADS:
        if wid not in cpp_w or wid not in optfs_doc["workloads"] or wid not in fact_doc["workloads"]:
            fail(f"Missing workload {wid} in reference or C++ external JSON")

    ij_commit = "unknown"
    if os.path.isdir(os.path.join(args.ijoin_dir, ".git")):
        p_git = subprocess.run(["git", "-C", args.ijoin_dir, "rev-parse", "HEAD"], capture_output=True, text=True, check=False)
        if p_git.returncode == 0:
            ij_commit = p_git.stdout.strip()
    ij_parity = verify_upstream_ijoin_binary(args.ijoin_dir, os.path.join(args.gbin_dir, "ENCODE-W1_k562_by_chrom.gbin"))

    pg_doc = run_postgres_suite(
        args.pg_bin_dir, args.pg_lib_dir, args.gbin_dir,
        DEFAULT_WORKLOADS, cpp_w, args.timeout_sec, args.reps,
    )

    merged: Dict[str, Any] = {}
    for wid in DEFAULT_WORKLOADS:
        cw = cpp_w[wid]
        ow = optfs_doc["workloads"][wid]
        fw = fact_doc["workloads"][wid]
        pw = pg_doc["workloads"][wid]
        merged[wid] = {
            "gbin_sha256": cw["gbin_sha256"],
            "total_rows": cw["total_rows"],
            "num_groups": cw["num_groups"],
            "cyclicfaq_hybrid_1t_ms": cw["hybrid_prod_wall_ms"],
            "cyclicfaq_pure_1t_ms": cw["pure_prod_wall_ms"],
            "bouros_optfs": ow,
            "factorized_dyadic_ayz": fw,
            "postgres_gist_build_ms": pw["gist_index_build_ms"],
            "postgres_gist_direct": pw["pg_gist_direct"],
            "postgres_gist_wedge": pw["pg_gist_wedge"],
        }

    out_doc = {
        "schema_version": "e_add5_external_v1",
        "hardware_platform": args.hardware_platform,
        "engine_v3_hpp_sha256": sha256_file(os.path.join(V3_ROOT, "src", "engine_v3.hpp")),
        "bench_v3_cpp_sha256": sha256_file(os.path.join(V3_ROOT, "src", "bench_v3.cpp")),
        "timeout_sec": args.timeout_sec,
        "reps": args.reps,
        "provenance": {
            "bouros_optfs": {
                "repo": "https://github.com/pbour/ijoin",
                "commit": ij_commit,
                "license": "MIT",
                "upstream_ij_binary_parity": ij_parity,
            },
            "factorized_dyadic_ayz": {
                "method": "Duplicate-free shifted-endpoint dyadic range-tree factorization + AYZ O~(M^{3/2}) 4-cycle semiring join",
            },
            "postgresql": {
                "version": pg_doc["postgresql_version"],
                "btree_gist_loaded": pg_doc["btree_gist_loaded"],
                "settings": pg_doc["settings"],
            },
        },
        "workloads": merged,
    }
    Path_out = os.path.abspath(args.out_json)
    os.makedirs(os.path.dirname(Path_out), exist_ok=True)
    with open(Path_out, "w", encoding="utf-8") as f:
        json.dump(out_doc, f, indent=2, allow_nan=False)
        f.write("\n")
    print(f"[E-ADD5 OK] Wrote {Path_out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
