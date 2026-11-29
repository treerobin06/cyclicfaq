#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""E-Add4 (Parts 1 & 2): DuckDB 2.0.1 EXPLAIN/EXPLAIN ANALYZE (IEJOIN vs HASH_JOIN)
& SQLite 3 Isolated Baseline Comparison across CyclicFAQ-v3 workloads.

Zero bare assert statements; zero hardcoded user-home paths; finite JSON only.
"""
from __future__ import annotations

import argparse
import json
import os
import platform
import queue
import shutil
import sqlite3
import struct
import subprocess
import sys
import threading
import time
from typing import Optional
import numpy as np

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ADDON_ROOT = os.path.dirname(SCRIPT_DIR)
V3_ROOT = os.path.dirname(ADDON_ROOT)
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)
from run_perf_stat_yao import capture_clean_hygiene, sample_cpu_hygiene_no_host, src_source_shas

DEFAULT_EXPLAIN_WORKLOADS = [
    "ENCODE-W1_k562_by_chrom",
    "ENCODE-W2_k562_genome",
    "BORG-W3_dyn_by_job",
    "BORG-W4_all_by_machine",
    "TLC-W3_1d_by_PU_DO",
    "TLC-W2_1d_peak_by_PU",
    "TLC-W4_1d_peak_citywide",
    "TLC-W7_1d_citywide",
    "BTS-W1_1d_by_carrier",
    "BTS-W6_1mo_delayed15_citywide",
    "BORG-W1_dyn_cellwide",
]

DEFAULT_SQLITE_WORKLOADS = [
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

DUCK_SQL_DIRECT_GRP = """
SELECT
    a.grp,
    CAST(COUNT(*) AS HUGEINT) AS c4,
    MAX(a.w + b.w + c.w + d.w) AS max_w
FROM r0 a
JOIN r1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
JOIN r2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
JOIN r3 d ON c.grp = d.grp AND c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
GROUP BY a.grp
"""

DUCK_SQL_DIRECT_NOGRP = """
SELECT
    1 AS grp,
    CAST(COUNT(*) AS HUGEINT) AS c4,
    MAX(a.w + b.w + c.w + d.w) AS max_w
FROM r0 a
JOIN r1 b ON a.s < b.e AND b.s < a.e
JOIN r2 c ON b.s < c.e AND c.s < b.e
JOIN r3 d ON c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
"""

DUCK_SQL_WEDGE_GRP = """
WITH w1 AS (
    SELECT a.grp, a.id AS aid, c.id AS cid,
           CAST(COUNT(*) AS HUGEINT) AS cnt_b,
           MAX(b.w) AS max_b
    FROM r0 a
    JOIN r1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
    JOIN r2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
    GROUP BY a.grp, a.id, c.id
),
w2 AS (
    SELECT a.grp, a.id AS aid, c.id AS cid,
           CAST(COUNT(*) AS HUGEINT) AS cnt_d,
           MAX(d.w) AS max_d
    FROM r0 a
    JOIN r3 d ON a.grp = d.grp AND a.s < d.e AND d.s < a.e
    JOIN r2 c ON d.grp = c.grp AND d.s < c.e AND c.s < d.e
    GROUP BY a.grp, a.id, c.id
)
SELECT
    w1.grp,
    SUM(w1.cnt_b * w2.cnt_d) AS c4,
    MAX(a.w + c.w + w1.max_b + w2.max_d) AS max_w
FROM w1
JOIN w2 ON w1.grp = w2.grp AND w1.aid = w2.aid AND w1.cid = w2.cid
JOIN r0 a ON a.id = w1.aid
JOIN r2 c ON c.id = w1.cid
GROUP BY w1.grp
"""

DUCK_SQL_WEDGE_NOGRP = """
WITH w1 AS (
    SELECT a.id AS aid, c.id AS cid,
           CAST(COUNT(*) AS HUGEINT) AS cnt_b,
           MAX(b.w) AS max_b
    FROM r0 a
    JOIN r1 b ON a.s < b.e AND b.s < a.e
    JOIN r2 c ON b.s < c.e AND c.s < b.e
    GROUP BY a.id, c.id
),
w2 AS (
    SELECT a.id AS aid, c.id AS cid,
           CAST(COUNT(*) AS HUGEINT) AS cnt_d,
           MAX(d.w) AS max_d
    FROM r0 a
    JOIN r3 d ON a.s < d.e AND d.s < a.e
    JOIN r2 c ON d.s < c.e AND c.s < d.e
    GROUP BY a.id, c.id
)
SELECT
    1 AS grp,
    SUM(w1.cnt_b * w2.cnt_d) AS c4,
    MAX(a.w + c.w + w1.max_b + w2.max_d) AS max_w
FROM w1
JOIN w2 ON w1.aid = w2.aid AND w1.cid = w2.cid
JOIN r0 a ON a.id = w1.aid
JOIN r2 c ON c.id = w1.cid
"""

DUCK_SQL_CONSOLIDATED_GRP = """
WITH c0 AS (SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r0 GROUP BY 1,2,3),
     c1 AS (SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r1 GROUP BY 1,2,3),
     c2 AS (SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r2 GROUP BY 1,2,3),
     c3 AS (SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r3 GROUP BY 1,2,3)
SELECT a.grp,
       SUM(a.mult * b.mult * c.mult * d.mult) AS c4,
       MAX(a.mw + b.mw + c.mw + d.mw) AS max_w
FROM c0 a
JOIN c1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
JOIN c2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
JOIN c3 d ON c.grp = d.grp AND c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
GROUP BY a.grp
"""

DUCK_SQL_CONSOLIDATED_NOGRP = """
WITH c0 AS (SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r0 GROUP BY 1,2),
     c1 AS (SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r1 GROUP BY 1,2),
     c2 AS (SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r2 GROUP BY 1,2),
     c3 AS (SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS mult, MAX(w) AS mw FROM r3 GROUP BY 1,2)
SELECT 1 AS grp,
       SUM(a.mult * b.mult * c.mult * d.mult) AS c4,
       MAX(a.mw + b.mw + c.mw + d.mw) AS max_w
FROM c0 a
JOIN c1 b ON a.s < b.e AND b.s < a.e
JOIN c2 c ON b.s < c.e AND c.s < b.e
JOIN c3 d ON c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
"""

SQLITE_SQL_DIRECT = """
SELECT
    a.grp,
    COUNT(*) AS c4,
    MAX(a.w + b.w + c.w + d.w) AS max_w
FROM r0 a
JOIN r1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
JOIN r2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
JOIN r3 d ON c.grp = d.grp AND c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
WHERE a.s < a.e AND a.w IS NOT NULL
  AND b.s < b.e AND b.w IS NOT NULL
  AND c.s < c.e AND c.w IS NOT NULL
  AND d.s < d.e AND d.w IS NOT NULL
GROUP BY a.grp
"""

SQLITE_SQL_WEDGE = """
WITH w1 AS (
    SELECT a.grp, a.id AS aid, c.id AS cid,
           COUNT(*) AS cnt_b,
           MAX(b.w) AS max_b
    FROM r0 a
    JOIN r1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
    JOIN r2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
    WHERE a.s < a.e AND a.w IS NOT NULL
      AND b.s < b.e AND b.w IS NOT NULL
      AND c.s < c.e AND c.w IS NOT NULL
    GROUP BY a.grp, a.id, c.id
),
w2 AS (
    SELECT a.grp, a.id AS aid, c.id AS cid,
           COUNT(*) AS cnt_d,
           MAX(d.w) AS max_d
    FROM r0 a
    JOIN r3 d ON a.grp = d.grp AND a.s < d.e AND d.s < a.e
    JOIN r2 c ON d.grp = c.grp AND d.s < c.e AND c.s < d.e
    WHERE a.s < a.e AND a.w IS NOT NULL
      AND d.s < d.e AND d.w IS NOT NULL
      AND c.s < c.e AND c.w IS NOT NULL
    GROUP BY a.grp, a.id, c.id
)
SELECT
    w1.grp,
    SUM(w1.cnt_b * w2.cnt_d) AS c4,
    MAX(a.w + c.w + w1.max_b + w2.max_d) AS max_w
FROM w1
JOIN w2 ON w1.grp = w2.grp AND w1.aid = w2.aid AND w1.cid = w2.cid
JOIN r0 a ON a.id = w1.aid
JOIN r2 c ON c.id = w1.cid
WHERE a.s < a.e AND a.w IS NOT NULL
  AND c.s < c.e AND c.w IS NOT NULL
GROUP BY w1.grp
"""


SQLITE_SQL_CONSOLIDATED = """
WITH c0 AS (SELECT grp, s, e, COUNT(*) AS mult, MAX(w) AS mw FROM r0 WHERE s < e AND w IS NOT NULL GROUP BY 1,2,3),
     c1 AS (SELECT grp, s, e, COUNT(*) AS mult, MAX(w) AS mw FROM r1 WHERE s < e AND w IS NOT NULL GROUP BY 1,2,3),
     c2 AS (SELECT grp, s, e, COUNT(*) AS mult, MAX(w) AS mw FROM r2 WHERE s < e AND w IS NOT NULL GROUP BY 1,2,3),
     c3 AS (SELECT grp, s, e, COUNT(*) AS mult, MAX(w) AS mw FROM r3 WHERE s < e AND w IS NOT NULL GROUP BY 1,2,3)
SELECT a.grp,
       SUM(a.mult * b.mult * c.mult * d.mult) AS c4,
       MAX(a.mw + b.mw + c.mw + d.mw) AS max_w
FROM c0 a
JOIN c1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
JOIN c2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
JOIN c3 d ON c.grp = d.grp AND c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
GROUP BY a.grp
"""

def fail(msg: str) -> None:
    sys.stderr.write(f"[E-ADD4 DUCK/SQLITE FAIL] {msg}\n")
    sys.exit(1)


def load_gbin_arrays(gpath: str):
    with open(gpath, "rb") as f:
        n = struct.unpack("<i", f.read(4))[0]
        grp = np.frombuffer(f.read(4 * n), dtype="<i4")
        s = np.frombuffer(f.read(4 * n), dtype="<i4")
        e = np.frombuffer(f.read(4 * n), dtype="<i4")
        w = np.frombuffer(f.read(8 * n), dtype="<i8")
        r4 = np.frombuffer(f.read(n), dtype="<i1")
    ids = np.arange(n, dtype=np.int32)
    num_groups = int(len(np.unique(grp)))
    return n, num_groups, ids, grp, s, e, w, r4


def compute_hashes(rows):
    rows = sorted(rows, key=lambda x: int(x[0]))
    c4_hash = 1469598103934665603
    trop_hash = 1469598103934665603
    mask64 = (1 << 64) - 1
    tot_c4 = 0
    glob_trop = None
    active = 0
    for grp, c4, mx in rows:
        c4 = int(c4)
        if c4 <= 0:
            continue
        active += 1
        tot_c4 += c4
        mx = int(mx)
        if glob_trop is None or mx > glob_trop:
            glob_trop = mx
        lo = c4 & mask64
        hi = (c4 >> 64) & mask64
        g_u64 = int(grp) & mask64
        m_u64 = mx & mask64
        c4_hash = ((c4_hash ^ g_u64) * 1099511628211) & mask64
        c4_hash = ((c4_hash ^ lo) * 1099511628211) & mask64
        c4_hash = ((c4_hash ^ hi) * 1099511628211) & mask64
        trop_hash = ((trop_hash ^ g_u64) * 1099511628211) & mask64
        trop_hash = ((trop_hash ^ m_u64) * 1099511628211) & mask64
    return active, tot_c4, (0 if glob_trop is None else glob_trop), str(c4_hash), str(trop_hash)


def summarize_duckdb_plan(node, out_ops: list) -> None:
    if isinstance(node, list):
        for ch in node:
            summarize_duckdb_plan(ch, out_ops)
        return
    if not isinstance(node, dict):
        return
    ei = node.get("extra_info", {}) or {}
    entry = {
        "name": node.get("name", node.get("type", "")),
        "estimated_cardinality": ei.get("Estimated Cardinality"),
        "conditions": ei.get("Conditions"),
    }
    if "intermediate_rows" in node:
        entry["actual_rows"] = int(node["intermediate_rows"])
    if "timing" in node:
        entry["timing_sec"] = round(float(node["timing"]), 6)
    out_ops.append(entry)
    for ch in node.get("children", []) or []:
        summarize_duckdb_plan(ch, out_ops)


def worker_duck_explain(gpath: str, variant: str, threads: int, timeout_sec: float) -> None:
    import duckdb
    import pandas as pd
    n, num_groups, ids, grp, s, e, w, r4 = load_gbin_arrays(gpath)
    con = duckdb.connect(":memory:")
    con.execute("SET memory_limit='12GB'")
    con.execute(f"SET threads={threads}")
    for k in range(4):
        m = (r4 == k)
        df = pd.DataFrame({
            "id": ids[m],
            "grp": grp[m],
            "s": s[m],
            "e": e[m],
            "w": w[m],
        })
        con.register(f"df_r{k}", df)
        con.execute(f"CREATE TABLE r{k} AS SELECT * FROM df_r{k} WHERE e > s AND w IS NOT NULL")

    sql_map = {
        "direct_grp": DUCK_SQL_DIRECT_GRP,
        "direct_nogrp": DUCK_SQL_DIRECT_NOGRP,
        "wedge_grp": DUCK_SQL_WEDGE_GRP,
        "wedge_nogrp": DUCK_SQL_WEDGE_NOGRP,
        "consolidated_grp": DUCK_SQL_CONSOLIDATED_GRP,
        "consolidated_nogrp": DUCK_SQL_CONSOLIDATED_NOGRP,
    }
    sql = sql_map[variant]
    plan_txt = con.execute("EXPLAIN (FORMAT JSON) " + sql).fetchall()[0][1]
    plan_json = json.loads(plan_txt)
    plan_ops = []
    summarize_duckdb_plan(plan_json, plan_ops)
    ie_count = sum(1 for o in plan_ops if "IE_JOIN" in str(o["name"]))
    hj_count = sum(1 for o in plan_ops if "HASH_JOIN" in str(o["name"]))
    max_est_card = 0
    for o in plan_ops:
        ec = o.get("estimated_cardinality")
        if ec is not None:
            try:
                max_est_card = max(max_est_card, int(ec))
            except ValueError:
                pass

    print("READY", flush=True)
    print("PLAN_JSON:" + json.dumps({
        "total_rows": n,
        "num_groups": num_groups,
        "plan_ie_join_count": ie_count,
        "plan_hash_join_count": hj_count,
        "plan_max_estimated_cardinality": max_est_card,
        "plan_operators": plan_ops,
    }), flush=True)

    interrupted = {"flag": False}

    def _do_interrupt():
        interrupted["flag"] = True
        try:
            con.interrupt()
        except Exception:
            pass

    tmr = threading.Timer(timeout_sec, _do_interrupt)
    tmr.daemon = True
    analyze_ops = []
    dt_ms = 0.0
    timed_out = False
    err_msg = None
    t0 = time.perf_counter()
    tmr.start()
    try:
        ana_txt = con.execute("EXPLAIN ANALYZE (FORMAT JSON) " + sql).fetchall()[0][1]
        dt_ms = (time.perf_counter() - t0) * 1000.0
        ana_json = json.loads(ana_txt)
        for op in ana_json.get("operator", []) or []:
            summarize_duckdb_plan(op, analyze_ops)
    except duckdb.InterruptException:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        if interrupted["flag"]:
            timed_out = True
        else:
            err_msg = "InterruptException without timer"
    except Exception as exc:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        err_msg = f"{type(exc).__name__}: {str(exc)[:180]}"
    finally:
        tmr.cancel()

    print("SQL_DONE", flush=True)
    try:
        con.close()
    except Exception:
        pass

    max_act_rows = max((int(o.get("actual_rows", 0)) for o in analyze_ops), default=0)
    ie_actual_rows = sum(int(o.get("actual_rows", 0)) for o in analyze_ops if "IE_JOIN" in str(o["name"]))
    hj_actual_rows = sum(int(o.get("actual_rows", 0)) for o in analyze_ops if "HASH_JOIN" in str(o["name"]))

    out = {
        "status": "TIMEOUT" if timed_out else ("ERROR" if err_msg else "OK"),
        "timeout": timed_out,
        "timeout_source": "in_db_interrupt" if timed_out else None,
        "error": "TIMEOUT" if timed_out else err_msg,
        "ms": round(timeout_sec * 1000.0 if timed_out else dt_ms, 3),
        "total_rows": n,
        "num_groups": num_groups,
        "plan_ie_join_count": ie_count,
        "plan_hash_join_count": hj_count,
        "plan_max_estimated_cardinality": max_est_card,
        "plan_operators": plan_ops,
        "analyze_max_intermediate_rows": max_act_rows if analyze_ops else None,
        "analyze_ie_join_actual_rows": ie_actual_rows if analyze_ops else None,
        "analyze_hash_join_actual_rows": hj_actual_rows if analyze_ops else None,
        "analyze_operators": analyze_ops if analyze_ops else None,
    }
    print(json.dumps(out), flush=True)


def populate_sqlite_tables(cur: sqlite3.Cursor, ids, grp, s, e, w, r4, indexed: bool) -> None:
    for k in range(4):
        cur.execute(f"CREATE TABLE r{k} (id INTEGER, grp INTEGER, s INTEGER, e INTEGER, w INTEGER)")
        m = (r4 == k) & (e > s)
        rows = list(zip(
            ids[m].tolist(),
            grp[m].tolist(),
            s[m].tolist(),
            e[m].tolist(),
            w[m].tolist(),
        ))
        cur.executemany(f"INSERT INTO r{k} VALUES (?,?,?,?,?)", rows)
    if indexed:
        for k in range(4):
            cur.execute(f"CREATE INDEX idx_r{k}_gse ON r{k}(grp, s, e)")


def worker_sqlite(gpath: str, variant: str, timeout_sec: float, progress_steps: int = 25000) -> None:
    n, num_groups, ids, grp, s, e, w, r4 = load_gbin_arrays(gpath)
    con = sqlite3.connect(":memory:")
    cur = con.cursor()
    indexed = variant in ("direct_indexed", "wedge_indexed", "consolidated_indexed")
    populate_sqlite_tables(cur, ids, grp, s, e, w, r4, indexed=indexed)
    if variant == "wedge_indexed":
        cur.execute("CREATE INDEX idx_r0_id ON r0(id)")
        cur.execute("CREATE INDEX idx_r2_id ON r2(id)")
    con.commit()

    if variant.startswith("wedge"):
        sql = SQLITE_SQL_WEDGE
    elif variant.startswith("consolidated"):
        sql = SQLITE_SQL_CONSOLIDATED
    else:
        sql = SQLITE_SQL_DIRECT
    eqp = [list(r) for r in cur.execute("EXPLAIN QUERY PLAN " + sql).fetchall()]

    print("READY", flush=True)

    t0 = time.perf_counter()
    deadline = t0 + timeout_sec
    timed_out_flag = {"hit": False}

    def _progress():
        if time.perf_counter() > deadline:
            timed_out_flag["hit"] = True
            return 1
        return 0

    con.set_progress_handler(_progress, max(1, int(progress_steps)))

    res_rows = None
    err_msg = None
    dt_ms = 0.0
    try:
        res_rows = cur.execute(sql).fetchall()
        dt_ms = (time.perf_counter() - t0) * 1000.0
    except sqlite3.OperationalError as exc:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        if timed_out_flag["hit"] or "interrupted" in str(exc).lower():
            timed_out_flag["hit"] = True
        else:
            err_msg = f"OperationalError: {str(exc)[:180]}"
    except Exception as exc:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        err_msg = f"{type(exc).__name__}: {str(exc)[:180]}"
    finally:
        con.set_progress_handler(None, 0)

    print("SQL_DONE", flush=True)
    try:
        con.close()
    except Exception:
        pass

    if timed_out_flag["hit"]:
        print(json.dumps({
            "status": "TIMEOUT",
            "timeout": True,
            "timeout_source": "in_db_progress_interrupt",
            "error": "TIMEOUT",
            "ms": round(timeout_sec * 1000.0, 3),
            "query_plan": eqp,
        }), flush=True)
    elif err_msg is not None:
        print(json.dumps({
            "status": "ERROR",
            "timeout": False,
            "timeout_source": None,
            "error": err_msg,
            "ms": round(dt_ms, 3),
            "query_plan": eqp,
        }), flush=True)
    else:
        active, tot_c4, glob_trop, h_c4, h_trop = compute_hashes(res_rows)
        print(json.dumps({
            "status": "OK",
            "timeout": False,
            "timeout_source": None,
            "error": None,
            "ms": round(dt_ms, 3),
            "active_c4_groups": active,
            "total_c4": str(tot_c4),
            "global_trop": glob_trop,
            "c4_hash": h_c4,
            "trop_hash": h_trop,
            "query_plan": eqp,
        }), flush=True)


def run_isolated(cmd: list[str], timeout_sec: float) -> dict:
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)
    out_q: "queue.Queue[tuple[bool, str]]" = queue.Queue()
    stderr_chunks: list[bytes] = []

    def _stdout_reader() -> None:
        if proc.stdout is None:
            out_q.put((False, ""))
            return
        try:
            for raw_line in iter(proc.stdout.readline, b""):
                out_q.put((True, raw_line.decode("utf-8", errors="replace").strip()))
        finally:
            out_q.put((False, ""))

    def _stderr_reader() -> None:
        if proc.stderr is None:
            return
        while True:
            chunk = proc.stderr.read(4096)
            if not chunk:
                break
            stderr_chunks.append(chunk)

    t_out = threading.Thread(target=_stdout_reader, daemon=True)
    t_err = threading.Thread(target=_stderr_reader, daemon=True)
    t_out.start()
    t_err.start()

    def _reap(force_kill: bool = False) -> str:
        if force_kill:
            try:
                proc.kill()
            except Exception:
                pass
        try:
            proc.wait(timeout=5.0)
        except subprocess.TimeoutExpired:
            try:
                proc.kill()
                proc.wait(timeout=5.0)
            except Exception:
                pass
        t_err.join(timeout=2.0)
        t_out.join(timeout=2.0)
        return b"".join(stderr_chunks).decode("utf-8", errors="replace").strip()

    try:
        has_line, ready_line = out_q.get(timeout=180.0)
    except queue.Empty:
        err_txt = _reap(force_kill=True)
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0,
                "error": (err_txt or "Worker stalled before READY")[:200]}

    if not has_line or ready_line != "READY":
        err_txt = _reap(force_kill=False)
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0,
                "error": (err_txt or ready_line or f"rc={proc.returncode} before READY")[:200]}

    cached_plan = {}
    sql_done_line = ""
    has_sql_done = False
    hit_eof = False
    timed_out_wd = False
    phase2_dl = time.monotonic() + timeout_sec + 2.0
    while True:
        rem = phase2_dl - time.monotonic()
        if rem <= 0.0:
            timed_out_wd = True
            break
        try:
            has_line, ln = out_q.get(timeout=rem)
        except queue.Empty:
            timed_out_wd = True
            break
        if not has_line:
            hit_eof = True
            break
        if ln.startswith("PLAN_JSON:"):
            try:
                cached_plan = json.loads(ln[len("PLAN_JSON:"):])
            except json.JSONDecodeError:
                pass
            continue
        if ln == "SQL_DONE":
            sql_done_line = ln
            has_sql_done = True
            break
        sql_done_line = ln
        has_sql_done = True
        break

    if not has_sql_done:
        if timed_out_wd and not hit_eof:
            _reap(force_kill=True)
            out_to = {"status": "TIMEOUT", "timeout": True, "timeout_source": "parent_watchdog_kill",
                      "ms": round(timeout_sec * 1000.0, 3), "error": "TIMEOUT"}
            out_to.update(cached_plan)
            return out_to
        err_txt = _reap(force_kill=False)
        out_err = {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0,
                   "error": (err_txt or f"Worker exited prematurely (rc={proc.returncode}) before SQL_DONE")[:200]}
        out_err.update(cached_plan)
        return out_err

    if sql_done_line != "SQL_DONE":
        err_txt = _reap(force_kill=False)
        out_err = {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0,
                   "error": (err_txt or sql_done_line or f"rc={proc.returncode} before SQL_DONE")[:200]}
        out_err.update(cached_plan)
        return out_err

    lines = []
    dl = time.monotonic() + 30.0
    eof_seen = False
    while time.monotonic() < dl:
        rem = max(0.05, dl - time.monotonic())
        try:
            has_line, ln = out_q.get(timeout=rem)
        except queue.Empty:
            break
        if not has_line:
            eof_seen = True
            break
        if ln:
            lines.append(ln)

    if not eof_seen:
        _reap(force_kill=True)
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0,
                "error": "Teardown stall after SQL_DONE"}

    err_txt = _reap(force_kill=False)
    if proc.returncode != 0 or not lines:
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0,
                "error": (err_txt[:200] if err_txt else f"Non-zero rc={proc.returncode}")}
    try:
        return json.loads(lines[-1])
    except json.JSONDecodeError as exc:
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0, "error": str(exc)}


def check_parity_if_cpp(wid: str, res: dict, cpp_res: Optional[dict]) -> bool:
    if res.get("status") != "OK":
        return False
    if cpp_res is None or wid not in cpp_res:
        fail(f"Missing C++ reference for SQLite parity check on {wid} (fail-closed)")
    ref = cpp_res[wid]
    ok = (
        str(res["total_c4"]) == str(ref["total_c4"])
        and int(res["global_trop"]) == int(ref["global_trop"])
        and str(res["c4_hash"]) == str(ref["c4_hash"])
        and str(res["trop_hash"]) == str(ref["trop_hash"])
    )
    if not ok:
        fail(f"Bit-exact parity mismatch on {wid}: got {res} vs ref {ref}")
    return True


def run_dry_selftest() -> None:
    # 1. Degenerate interval R0=[1,1) vs [0,2) with w=3 must return [] across all 3 SQL variants
    con = sqlite3.connect(":memory:")
    cur = con.cursor()
    for k in range(4):
        cur.execute(f"CREATE TABLE r{k} (id INTEGER, grp INTEGER, s INTEGER, e INTEGER, w INTEGER)")
    cur.execute("INSERT INTO r0 VALUES (0, 1, 1, 1, 3)")
    for k in (1, 2, 3):
        cur.execute(f"INSERT INTO r{k} VALUES ({k}, 1, 0, 2, 3)")
    con.commit()
    for name, sql in (("direct", SQLITE_SQL_DIRECT), ("wedge", SQLITE_SQL_WEDGE), ("consolidated", SQLITE_SQL_CONSOLIDATED)):
        got = cur.execute(sql).fetchall()
        if got:
            fail(f"Dry-run SQLite {name} failed degenerate e<=s filter: {got}")
    con.close()

    # 2. Filtered populate_sqlite_tables with valid + invalid + NULL weights
    con2 = sqlite3.connect(":memory:")
    cur2 = con2.cursor()
    ids = np.array([0, 1, 2, 3, 4], dtype=np.int32)
    grp = np.array([1, 1, 1, 1, 1], dtype=np.int32)
    s = np.array([1, 0, 0, 0, 0], dtype=np.int32)
    e = np.array([1, 2, 2, 2, 2], dtype=np.int32)
    w = np.array([3, 3, 3, 3, 3], dtype=np.int64)
    r4 = np.array([0, 0, 1, 2, 3], dtype=np.int8)
    populate_sqlite_tables(cur2, ids, grp, s, e, w, r4, indexed=True)
    for k in range(4):
        cur2.execute(f"INSERT INTO r{k} VALUES (99, 1, 0, 2, NULL)")
    con2.commit()
    for name, sql in (("direct", SQLITE_SQL_DIRECT), ("wedge", SQLITE_SQL_WEDGE), ("consolidated", SQLITE_SQL_CONSOLIDATED)):
        got = cur2.execute(sql).fetchall()
        if got != [(1, 1, 12)]:
            fail(f"Dry-run SQLite {name} valid+NULL parity mismatch: {got}")
    con2.close()

    # 3. check_parity_if_cpp must fail-closed when cpp_res is missing
    failed_closed = False
    try:
        check_parity_if_cpp("TLC-W7_1d_citywide", {"status": "OK"}, None)
    except SystemExit:
        failed_closed = True
    if not failed_closed:
        fail("check_parity_if_cpp failed to fail-closed when cpp_res is None")
    print("[E-ADD4 DRY-RUN] SQLite e>s / w IS NOT NULL & fail-closed parity verified OK.")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--worker-kind", choices=["duck_explain", "sqlite"], default="")
    ap.add_argument("--gpath", default="")
    ap.add_argument("--variant", default="")
    ap.add_argument("--threads", type=int, default=1)
    ap.add_argument("--timeout", type=float, default=15.0)
    ap.add_argument("--sqlite-progress-steps", type=int, default=25000)
    ap.add_argument("--data-dir", default=os.path.join(V3_ROOT, "data_frozen"))
    ap.add_argument("--cpp-json", default="")
    ap.add_argument("--out-json", default=os.path.join(ADDON_ROOT, "results", "e_add4_duckdb_explain_and_sqlite.json"))
    ap.add_argument("--explain-workloads", default="")
    ap.add_argument("--sqlite-workloads", default="")
    ap.add_argument("--skip-duck-explain", action="store_true")
    ap.add_argument("--skip-sqlite", action="store_true")
    ap.add_argument("--cores", default="")
    ap.add_argument("--hardware-platform", default="")
    ap.add_argument("--dry-run-local", action="store_true")
    args = ap.parse_args()

    if args.dry_run_local:
        run_dry_selftest()
        return
    if args.worker_kind == "duck_explain":
        worker_duck_explain(args.gpath, args.variant, args.threads, args.timeout)
        return
    if args.worker_kind == "sqlite":
        worker_sqlite(args.gpath, args.variant, args.timeout, args.sqlite_progress_steps)
        return

    cpp_res = None
    if args.cpp_json:
        if not os.path.isfile(args.cpp_json):
            fail(f"Missing cpp-json: {args.cpp_json}")
        cpp_res = json.load(open(args.cpp_json, encoding="utf-8"))["workloads"]
    elif not args.skip_sqlite:
        fail("--cpp-json is required when running SQLite comparison (fail-closed)")

    sched_aff = sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None
    hyg_cores = args.cores.strip()
    if not hyg_cores and sched_aff and len(sched_aff) <= 32:
        hyg_cores = ",".join(str(c) for c in sched_aff)

    pre_hyg = capture_clean_hygiene(hyg_cores, "Pre-run") if hyg_cores else None
    pre_ts = pre_hyg["ts_epoch_s"] if pre_hyg else time.time()
    run_start_ts = time.time()

    script_path = os.path.abspath(__file__)
    exp_wids = [x.strip() for x in args.explain_workloads.split(",") if x.strip()] if args.explain_workloads else DEFAULT_EXPLAIN_WORKLOADS
    sql_wids = [x.strip() for x in args.sqlite_workloads.split(",") if x.strip()] if args.sqlite_workloads else DEFAULT_SQLITE_WORKLOADS

    duck_explain_res = {}
    if not args.skip_duck_explain:
        for wid in exp_wids:
            gpath = os.path.join(args.data_dir, f"{wid}.gbin")
            if not os.path.isfile(gpath):
                fail(f"Missing gbin: {gpath}")
            _, ng, _, _, _, _, _, _ = load_gbin_arrays(gpath)
            variants = ["direct_grp", "consolidated_grp", "wedge_grp"]
            if ng == 1:
                variants.extend(["direct_nogrp", "consolidated_nogrp", "wedge_nogrp"])
            duck_explain_res[wid] = {}
            for var in variants:
                cmd = [
                    sys.executable, "-B", script_path,
                    "--worker-kind", "duck_explain",
                    "--gpath", gpath, "--variant", var,
                    "--threads", "1", "--timeout", str(args.timeout),
                ]
                res = run_isolated(cmd, args.timeout)
                duck_explain_res[wid][var] = res
                print(
                    f"[DUCK EXPLAIN] {wid:30s} {var:13s} status={res['status']:7s} "
                    f"ms={res.get('ms', 0):8.2f} IE={res.get('plan_ie_join_count')} "
                    f"HJ={res.get('plan_hash_join_count')} maxEst={res.get('plan_max_estimated_cardinality')} "
                    f"actMax={res.get('analyze_max_intermediate_rows')}",
                    flush=True,
                )

    sqlite_cli_ver = None
    sq_bin = shutil.which("sqlite3") or "/usr/bin/sqlite3"
    if os.path.isfile(sq_bin):
        p = subprocess.run([sq_bin, "--version"], capture_output=True, text=True, check=False)
        if p.returncode == 0:
            sqlite_cli_ver = p.stdout.strip()

    sqlite_res = {}
    if not args.skip_sqlite:
        for wid in sql_wids:
            gpath = os.path.join(args.data_dir, f"{wid}.gbin")
            if not os.path.isfile(gpath):
                fail(f"Missing gbin: {gpath}")
            sqlite_res[wid] = {}
            for var in ("direct_raw", "direct_indexed", "consolidated_indexed", "wedge_indexed"):
                cmd = [
                    sys.executable, "-B", script_path,
                    "--worker-kind", "sqlite",
                    "--gpath", gpath, "--variant", var,
                    "--timeout", str(args.timeout),
                    "--sqlite-progress-steps", str(args.sqlite_progress_steps),
                ]
                res = run_isolated(cmd, args.timeout)
                if res.get("status") == "OK":
                    res["bit_exact_vs_cyclicfaq"] = check_parity_if_cpp(wid, res, cpp_res)
                else:
                    res["bit_exact_vs_cyclicfaq"] = False
                sqlite_res[wid][var] = res
                print(
                    f"[SQLITE3]      {wid:30s} {var:15s} status={res['status']:7s} "
                    f"ms={res.get('ms', 0):8.2f} src={res.get('timeout_source')} "
                    f"exact={res.get('bit_exact_vs_cyclicfaq')}",
                    flush=True,
                )

    duckdb_ver = None
    if not args.skip_duck_explain:
        try:
            import duckdb
            duckdb_ver = duckdb.__version__
        except Exception:
            duckdb_ver = None

    run_end_ts = time.time()
    post_hyg = capture_clean_hygiene(hyg_cores, "Post-run") if hyg_cores else None
    post_ts = post_hyg["ts_epoch_s"] if post_hyg else time.time()
    if not (pre_ts <= run_start_ts <= run_end_ts <= post_ts):
        fail(f"Non-monotonic timestamps: pre={pre_ts}, start={run_start_ts}, end={run_end_ts}, post={post_ts}")

    payload = {
        "hardware_platform": args.hardware_platform or f"{platform.system()} {platform.machine()}",
        "system": platform.system(),
        "machine": platform.machine(),
        **src_source_shas(),
        "pinned_cores": args.cores or (hyg_cores if hyg_cores else "unpinned"),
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
        "duckdb_version": duckdb_ver,
        "python_sqlite_version": None if args.skip_sqlite else sqlite3.sqlite_version,
        "cli_sqlite_bin": None if args.skip_sqlite else (os.path.basename(sq_bin) if os.path.isfile(sq_bin) else None),
        "cli_sqlite_version": None if args.skip_sqlite else sqlite_cli_ver,
        "timeout_sec": args.timeout,
        "sqlite_progress_steps": None if args.skip_sqlite else args.sqlite_progress_steps,
        "duckdb_explain_skipped": bool(args.skip_duck_explain),
        "sqlite3_comparison_skipped": bool(args.skip_sqlite),
    }
    if not args.skip_duck_explain:
        payload["duckdb_explain_and_analyze"] = duck_explain_res
    else:
        payload["duckdb_explain_note"] = "Skipped on this run (--skip-duck-explain); Platform A DuckDB EXPLAIN/ANALYZE lives in e_add4_duckdb_explain_yao_1t.json."
    if not args.skip_sqlite:
        payload["sqlite3_comparison"] = sqlite_res
    else:
        payload["sqlite3_comparison_note"] = "Skipped on Platform A (--skip-sqlite); full 21-workload SQLite3 parity lives in e_add4_duckdb_explain_and_sqlite.json."
    os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
    tmp_out = args.out_json + ".tmp"
    with open(tmp_out, "w", encoding="utf-8") as f:
        json.dump(payload, f, indent=2, allow_nan=False)
        f.write("\n")
    os.replace(tmp_out, args.out_json)
    print(f"Wrote E-Add4 DuckDB EXPLAIN + SQLite3 JSON to {args.out_json}")


if __name__ == "__main__":
    main()
