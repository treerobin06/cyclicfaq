#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Head-to-head DuckDB 2.0.1 SQL + Native C++ Extension/Table Function Benchmark
& Exactness Cross-Checker for CyclicFAQ-v3 (21 Workloads across 4 Real Domains).

Features:
  1. Strict 3-phase SQL baseline timing (`READY -> SQL_DONE -> JSON`) over unbuffered
     pipes + dedicated reader threads + `queue.Queue`, explicitly recording
     `timeout_source` (`in_db_interrupt` vs `parent_watchdog_kill`) and never
     masking runtime errors as TIMEOUT.
  2. Symmetric 1T/8T/16T evaluation across 5 fair pure-SQL baselines (enforcing the
     exact same `e > s AND w IS NOT NULL` contract as the native extension):
       - `direct`       : Raw 4-way IEJoin SQL
       - `wedge`        : Factorized Wedge CTE SQL
       - `wedge_opt`    : Payload-carried Wedge CTE (eliminating back-joins to r0, r2)
       - `consolidated` : Multiplicity-compressed `GROUP BY grp, s, e` SQL
       - `timebin`      : Adaptive bucketed Equi-Join + canonical overlap filter SQL
  3. Native DuckDB C++ End-to-End Operators (powered by `engine_v3.hpp`):
       - `table_{1t,8t,16t}` (`cyclicfaq_duckdb_e2e`) live in-memory DuckDB tables
         via prepared streaming `duckdb_fetch_chunk`
       - `parquet_{1t,8t,16t}` (loadable `cyclicfaq_v3.duckdb_extension`)
       - `parquet_proj_c4_{1t,8t,16t}` (`SELECT grp, c4` projection pushdown)
     Decomposes exact `duckdb_scan_ms + datachunk_ingest_ms + cyclicfaq_core_ms + emit_ms`.
  4. `EXPLAIN (FORMAT JSON)` & `EXPLAIN (ANALYZE, FORMAT JSON)` physical plan &
     intermediate row capture (`IEJOIN` vs `HASH_JOIN` vs `BLOCKWISE_NL_JOIN`).
  5. Adversarial & vector-type self-tests (`FLAT`, `CONSTANT`, `DICTIONARY`,
     `NULL` weights, `e <= s`, `-2e17`, `INT32_MAX`, empty relations, pushdown).
  6. 100% bit-exact 64-bit FNV-1a verification; ZERO bare assert statements;
     ZERO hardcoded user-home paths; finite JSON (`allow_nan=False`).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import platform
import queue
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
from typing import Optional
import duckdb
import numpy as np
import pandas as pd
import pyarrow as pa
import pyarrow.parquet as pq

V3_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXT_DIR = os.environ.get("CYCLICFAQ_DUCKDB_EXT_DIR", os.path.join(V3_ROOT, "duckdb_ext"))
EXT_PATH = os.path.join(EXT_DIR, "cyclicfaq_v3.duckdb_extension")
E2E_BIN = os.path.join(EXT_DIR, "cyclicfaq_duckdb_e2e")
HYGIENE_SCRIPT = os.path.join(V3_ROOT, "scripts", "check_cpu_hygiene.py")

TARGET_WORKLOADS = [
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
    "ENCODE-W3_k562_cis50kb",
    "ENCODE-W4_k562_tad500kb",
    "ENCODE-W5_k562_cohesin_tad250kb",
    "TLC-W8_3wk_by_PU",
]

SQL_VARIANTS = ("direct", "wedge", "wedge_opt", "consolidated", "timebin")
THREAD_LIST = (1, 8, 16)

def _clamp_bigint_sql(expr: str) -> str:
    return (
        f"CAST(LEAST(GREATEST({expr}, CAST('-9223372036854775808' AS HUGEINT)), "
        f"CAST('9223372036854775807' AS HUGEINT)) AS BIGINT)"
    )


def build_direct_sql(single_grp_id: Optional[int] = None) -> str:
    max_w_expr = _clamp_bigint_sql(
        "MAX(CAST(a.w AS HUGEINT) + CAST(b.w AS HUGEINT) + CAST(c.w AS HUGEINT) + CAST(d.w AS HUGEINT))"
    )
    if single_grp_id is not None:
        return f"""
SELECT
    CAST({int(single_grp_id)} AS INTEGER) AS grp,
    CAST(COUNT(*) AS HUGEINT) AS c4,
    {max_w_expr} AS max_w
FROM r0 a
JOIN r1 b ON a.s < b.e AND b.s < a.e
JOIN r2 c ON b.s < c.e AND c.s < b.e
JOIN r3 d ON c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
HAVING COUNT(*) > 0
"""
    return f"""
SELECT
    a.grp,
    CAST(COUNT(*) AS HUGEINT) AS c4,
    {max_w_expr} AS max_w
FROM r0 a
JOIN r1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
JOIN r2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
JOIN r3 d ON c.grp = d.grp AND c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
GROUP BY a.grp
HAVING COUNT(*) > 0
"""


def build_wedge_sql(single_grp_id: Optional[int] = None) -> str:
    max_w_expr = _clamp_bigint_sql(
        "MAX(CAST(a.w AS HUGEINT) + CAST(c.w AS HUGEINT) + CAST(w1.max_b AS HUGEINT) + CAST(w2.max_d AS HUGEINT))"
    )
    sum_c4 = "COALESCE(SUM(w1.cnt_b * w2.cnt_d), CAST(0 AS HUGEINT))"
    if single_grp_id is not None:
        return f"""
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
    CAST({int(single_grp_id)} AS INTEGER) AS grp,
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM w1
JOIN w2 ON w1.aid = w2.aid AND w1.cid = w2.cid
JOIN r0 a ON a.id = w1.aid
JOIN r2 c ON c.id = w1.cid
HAVING {sum_c4} > 0
"""
    return f"""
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
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM w1
JOIN w2 ON w1.grp = w2.grp AND w1.aid = w2.aid AND w1.cid = w2.cid
JOIN r0 a ON a.id = w1.aid
JOIN r2 c ON c.id = w1.cid
GROUP BY w1.grp
HAVING {sum_c4} > 0
"""


def build_wedge_opt_sql(single_grp_id: Optional[int] = None) -> str:
    max_w_expr = _clamp_bigint_sql(
        "MAX(CAST(w1.aw AS HUGEINT) + CAST(w1.cw AS HUGEINT) + CAST(w1.max_b AS HUGEINT) + CAST(w2.max_d AS HUGEINT))"
    )
    sum_c4 = "COALESCE(SUM(w1.cnt_b * w2.cnt_d), CAST(0 AS HUGEINT))"
    if single_grp_id is not None:
        return f"""
WITH w1 AS (
    SELECT a.id AS aid, c.id AS cid,
           a.w AS aw, c.w AS cw,
           CAST(COUNT(*) AS HUGEINT) AS cnt_b,
           MAX(b.w) AS max_b
    FROM r0 a
    JOIN r1 b ON a.s < b.e AND b.s < a.e
    JOIN r2 c ON b.s < c.e AND c.s < b.e
    GROUP BY a.id, c.id, a.w, c.w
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
    CAST({int(single_grp_id)} AS INTEGER) AS grp,
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM w1
JOIN w2 ON w1.aid = w2.aid AND w1.cid = w2.cid
HAVING {sum_c4} > 0
"""
    return f"""
WITH w1 AS (
    SELECT a.grp, a.id AS aid, c.id AS cid,
           a.w AS aw, c.w AS cw,
           CAST(COUNT(*) AS HUGEINT) AS cnt_b,
           MAX(b.w) AS max_b
    FROM r0 a
    JOIN r1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
    JOIN r2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
    GROUP BY a.grp, a.id, c.id, a.w, c.w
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
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM w1
JOIN w2 ON w1.grp = w2.grp AND w1.aid = w2.aid AND w1.cid = w2.cid
GROUP BY w1.grp
HAVING {sum_c4} > 0
"""


def build_consolidated_sql(single_grp_id: Optional[int] = None) -> str:
    max_w_expr = _clamp_bigint_sql(
        "MAX(CAST(a.mw AS HUGEINT) + CAST(b.mw AS HUGEINT) + CAST(c.mw AS HUGEINT) + CAST(d.mw AS HUGEINT))"
    )
    sum_c4 = "COALESCE(SUM(a.m * b.m * c.m * d.m), CAST(0 AS HUGEINT))"
    if single_grp_id is not None:
        return f"""
WITH c0 AS (
    SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r0 GROUP BY s, e
),
c1 AS (
    SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r1 GROUP BY s, e
),
c2 AS (
    SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r2 GROUP BY s, e
),
c3 AS (
    SELECT s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r3 GROUP BY s, e
)
SELECT
    CAST({int(single_grp_id)} AS INTEGER) AS grp,
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM c0 a
JOIN c1 b ON a.s < b.e AND b.s < a.e
JOIN c2 c ON b.s < c.e AND c.s < b.e
JOIN c3 d ON c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
HAVING {sum_c4} > 0
"""
    return f"""
WITH c0 AS (
    SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r0 GROUP BY grp, s, e
),
c1 AS (
    SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r1 GROUP BY grp, s, e
),
c2 AS (
    SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r2 GROUP BY grp, s, e
),
c3 AS (
    SELECT grp, s, e, CAST(COUNT(*) AS HUGEINT) AS m, MAX(w) AS mw
    FROM r3 GROUP BY grp, s, e
)
SELECT
    a.grp,
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM c0 a
JOIN c1 b ON a.grp = b.grp AND a.s < b.e AND b.s < a.e
JOIN c2 c ON b.grp = c.grp AND b.s < c.e AND c.s < b.e
JOIN c3 d ON c.grp = d.grp AND c.s < d.e AND d.s < c.e
         AND d.s < a.e AND a.s < d.e
GROUP BY a.grp
HAVING {sum_c4} > 0
"""


def build_timebin_sql(bin_w: int, single_grp_id: Optional[int] = None) -> str:
    b = max(1, int(bin_w))
    max_w_expr = _clamp_bigint_sql(
        "MAX(CAST(w1.aw AS HUGEINT) + CAST(w1.cw AS HUGEINT) + CAST(w1.max_b AS HUGEINT) + CAST(w2.max_d AS HUGEINT))"
    )
    sum_c4 = "COALESCE(SUM(w1.cnt_b * w2.cnt_d), CAST(0 AS HUGEINT))"
    if single_grp_id is not None:
        return f"""
WITH
  b0 AS (SELECT id, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r0),
  b1 AS (SELECT id, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r1),
  b2 AS (SELECT id, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r2),
  b3 AS (SELECT id, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r3),
  e01 AS (SELECT a.id AS aid, b.id AS bid, a.w AS aw, b.w AS bw FROM b0 a JOIN b1 b ON a.bk = b.bk AND a.bk = (GREATEST(CAST(a.s AS BIGINT), CAST(b.s AS BIGINT)) // {b}) AND a.s < b.e AND b.s < a.e),
  e12 AS (SELECT b.id AS bid, c.id AS cid, c.w AS cw FROM b1 b JOIN b2 c ON b.bk = c.bk AND b.bk = (GREATEST(CAST(b.s AS BIGINT), CAST(c.s AS BIGINT)) // {b}) AND b.s < c.e AND c.s < b.e),
  e03 AS (SELECT a.id AS aid, d.id AS did, d.w AS dw FROM b0 a JOIN b3 d ON a.bk = d.bk AND a.bk = (GREATEST(CAST(a.s AS BIGINT), CAST(d.s AS BIGINT)) // {b}) AND a.s < d.e AND d.s < a.e),
  e32 AS (SELECT d.id AS did, c.id AS cid FROM b3 d JOIN b2 c ON d.bk = c.bk AND d.bk = (GREATEST(CAST(d.s AS BIGINT), CAST(c.s AS BIGINT)) // {b}) AND d.s < c.e AND c.s < d.e),
  w1 AS (
    SELECT e01.aid, e12.cid, e01.aw, e12.cw,
           CAST(COUNT(*) AS HUGEINT) AS cnt_b, MAX(e01.bw) AS max_b
    FROM e01 JOIN e12 ON e01.bid = e12.bid
    GROUP BY e01.aid, e12.cid, e01.aw, e12.cw
  ),
  w2 AS (
    SELECT e03.aid, e32.cid,
           CAST(COUNT(*) AS HUGEINT) AS cnt_d, MAX(e03.dw) AS max_d
    FROM e03 JOIN e32 ON e03.did = e32.did
    GROUP BY e03.aid, e32.cid
  )
SELECT
    CAST({int(single_grp_id)} AS INTEGER) AS grp,
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM w1
JOIN w2 ON w1.aid = w2.aid AND w1.cid = w2.cid
HAVING {sum_c4} > 0
"""
    return f"""
WITH
  b0 AS (SELECT id, grp, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r0),
  b1 AS (SELECT id, grp, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r1),
  b2 AS (SELECT id, grp, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r2),
  b3 AS (SELECT id, grp, s, e, w, UNNEST(RANGE(CAST(s AS BIGINT) // {b}, (CAST(e AS BIGINT) - 1) // {b} + 1)) AS bk FROM r3),
  e01 AS (SELECT a.grp, a.id AS aid, b.id AS bid, a.w AS aw, b.w AS bw FROM b0 a JOIN b1 b ON a.grp = b.grp AND a.bk = b.bk AND a.bk = (GREATEST(CAST(a.s AS BIGINT), CAST(b.s AS BIGINT)) // {b}) AND a.s < b.e AND b.s < a.e),
  e12 AS (SELECT b.grp, b.id AS bid, c.id AS cid, c.w AS cw FROM b1 b JOIN b2 c ON b.grp = c.grp AND b.bk = c.bk AND b.bk = (GREATEST(CAST(b.s AS BIGINT), CAST(c.s AS BIGINT)) // {b}) AND b.s < c.e AND c.s < b.e),
  e03 AS (SELECT a.grp, a.id AS aid, d.id AS did, d.w AS dw FROM b0 a JOIN b3 d ON a.grp = d.grp AND a.bk = d.bk AND a.bk = (GREATEST(CAST(a.s AS BIGINT), CAST(d.s AS BIGINT)) // {b}) AND a.s < d.e AND d.s < a.e),
  e32 AS (SELECT d.grp, d.id AS did, c.id AS cid FROM b3 d JOIN b2 c ON d.grp = c.grp AND d.bk = c.bk AND d.bk = (GREATEST(CAST(d.s AS BIGINT), CAST(c.s AS BIGINT)) // {b}) AND d.s < c.e AND c.s < d.e),
  w1 AS (
    SELECT e01.grp, e01.aid, e12.cid, e01.aw, e12.cw,
           CAST(COUNT(*) AS HUGEINT) AS cnt_b, MAX(e01.bw) AS max_b
    FROM e01 JOIN e12 ON e01.grp = e12.grp AND e01.bid = e12.bid
    GROUP BY e01.grp, e01.aid, e12.cid, e01.aw, e12.cw
  ),
  w2 AS (
    SELECT e03.grp, e03.aid, e32.cid,
           CAST(COUNT(*) AS HUGEINT) AS cnt_d, MAX(e03.dw) AS max_d
    FROM e03 JOIN e32 ON e03.grp = e32.grp AND e03.did = e32.did
    GROUP BY e03.grp, e03.aid, e32.cid
  )
SELECT
    w1.grp,
    {sum_c4} AS c4,
    {max_w_expr} AS max_w
FROM w1
JOIN w2 ON w1.grp = w2.grp AND w1.aid = w2.aid AND w1.cid = w2.cid
GROUP BY w1.grp
HAVING {sum_c4} > 0
"""


def fail(msg: str) -> None:
    sys.stderr.write(f"[DUCKDB V3 FAIL] {msg}\n")
    sys.exit(1)


def load_gbin(path: str):
    with open(path, "rb") as f:
        n = struct.unpack("<i", f.read(4))[0]
        grp = np.frombuffer(f.read(4 * n), dtype="<i4")
        s = np.frombuffer(f.read(4 * n), dtype="<i4")
        e = np.frombuffer(f.read(4 * n), dtype="<i4")
        w = np.frombuffer(f.read(8 * n), dtype="<i8")
        r4 = np.frombuffer(f.read(n), dtype="<i1")
    ids = np.arange(n, dtype=np.int32)
    valid = (e > s)
    durs = (e[valid].astype(np.int64) - s[valid].astype(np.int64)) if np.any(valid) else np.array([1], dtype=np.int64)
    span = int(e[valid].max()) - int(s[valid].min()) if np.any(valid) else 1
    bin_w = max(1, int(np.percentile(durs, 75)), span // 4096)
    uniq_grps = np.unique(grp[valid]) if np.any(valid) else np.array([], dtype=np.int32)
    single_grp_id = int(uniq_grps[0]) if len(uniq_grps) == 1 else None
    dfs = []
    for k in range(4):
        m = (r4 == k)
        dfs.append(pd.DataFrame({
            "id": ids[m],
            "grp": grp[m],
            "s": s[m],
            "e": e[m],
            "w": w[m],
        }))
    return n, bin_w, single_grp_id, dfs


def compute_hashes(rows):
    rows = sorted(rows, key=lambda x: int(x[0]))
    c4_hash = 1469598103934665603
    trop_hash = 1469598103934665603
    mask64 = (1 << 64) - 1
    tot_c4 = 0
    glob_trop = None
    active = 0
    for grp, c4, mx in rows:
        c4 = 0 if c4 is None else int(c4)
        if c4 <= 0:
            continue
        active += 1
        tot_c4 += c4
        mx = 0 if mx is None else int(mx)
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


def compute_hashes_c4_only(rows):
    rows = sorted(rows, key=lambda x: int(x[0]))
    c4_hash = 1469598103934665603
    mask64 = (1 << 64) - 1
    tot_c4 = 0
    active = 0
    for grp, c4 in rows:
        c4 = 0 if c4 is None else int(c4)
        if c4 <= 0:
            continue
        active += 1
        tot_c4 += c4
        lo = c4 & mask64
        hi = (c4 >> 64) & mask64
        g_u64 = int(grp) & mask64
        c4_hash = ((c4_hash ^ g_u64) * 1099511628211) & mask64
        c4_hash = ((c4_hash ^ lo) * 1099511628211) & mask64
        c4_hash = ((c4_hash ^ hi) * 1099511628211) & mask64
    return active, tot_c4, str(c4_hash)


def sql_for_variant(variant: str, bin_w: int, single_grp_id: Optional[int] = None) -> str:
    if variant == "direct":
        return build_direct_sql(single_grp_id)
    if variant == "wedge":
        return build_wedge_sql(single_grp_id)
    if variant == "wedge_opt":
        return build_wedge_opt_sql(single_grp_id)
    if variant == "consolidated":
        return build_consolidated_sql(single_grp_id)
    if variant == "timebin":
        return build_timebin_sql(bin_w, single_grp_id)
    fail(f"Unknown SQL variant: {variant}")
    return ""


def parse_explain_tree(raw_json: str) -> dict:
    parsed = json.loads(raw_json)
    roots = parsed if isinstance(parsed, list) else parsed.get("operator", [])
    join_ops = []
    all_ops = []
    max_interm = 0
    tot_interm = 0

    def walk(node: dict) -> None:
        nonlocal max_interm, tot_interm
        op = str(node.get("name") or node.get("type") or "")
        all_ops.append(op)
        if "JOIN" in op or "CROSS_PRODUCT" in op:
            join_ops.append(op)
        ir = node.get("intermediate_rows")
        if isinstance(ir, (int, float)) and math.isfinite(ir):
            ir_i = int(ir)
            tot_interm += ir_i
            if ir_i > max_interm:
                max_interm = ir_i
        for ch in node.get("children", []):
            walk(ch)

    for rt in roots:
        if isinstance(rt, dict):
            walk(rt)
    return {
        "join_operators": join_ops,
        "operator_count": len(all_ops),
        "iejoin_count": sum(1 for op in join_ops if ("IE_JOIN" in op or "IEJOIN" in op)),
        "hash_join_count": sum(1 for op in join_ops if "HASH_JOIN" in op),
        "nl_join_count": sum(1 for op in join_ops if "NL_JOIN" in op or "NESTED_LOOP" in op or "CROSS_PRODUCT" in op),
        "max_intermediate_rows": max_interm,
        "total_intermediate_rows": tot_interm,
    }


def median_iqr(vals: list[float]) -> tuple[float, float]:
    arr = np.asarray(vals, dtype=np.float64)
    med = float(np.median(arr))
    q75, q25 = np.percentile(arr, [75.0, 25.0])
    return round(med, 3), round(float(q75 - q25), 3)


def setup_sql_tables(con, dfs) -> None:
    for k in range(4):
        con.register(f"df_r{k}", dfs[k])
        con.execute(
            f"CREATE TABLE r{k} AS SELECT * FROM df_r{k} WHERE e > s AND w IS NOT NULL"
        )


def worker_sql(gpath: str, variant: str, threads: int, timeout_sec: float, explain_analyze: bool = False) -> None:
    _, bin_w, single_grp_id, dfs = load_gbin(gpath)
    con = duckdb.connect(":memory:")
    con.execute("SET memory_limit='12GB'")
    con.execute(f"SET threads={threads}")
    setup_sql_tables(con, dfs)
    sql = sql_for_variant(variant, bin_w, single_grp_id)
    if explain_analyze:
        sql = "EXPLAIN (ANALYZE, FORMAT JSON) " + sql

    print("READY", flush=True)

    interrupted = {"flag": False}

    def _do_interrupt():
        interrupted["flag"] = True
        try:
            con.interrupt()
        except Exception:
            pass

    tmr = threading.Timer(timeout_sec, _do_interrupt)
    tmr.daemon = True
    rows = None
    dt_ms = 0.0
    timed_out_clean = False
    err_msg = None
    t0 = time.perf_counter()
    tmr.start()
    try:
        rows = con.execute(sql).fetchall()
        dt_ms = (time.perf_counter() - t0) * 1000.0
    except duckdb.InterruptException:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        if interrupted["flag"]:
            timed_out_clean = True
        else:
            err_msg = "InterruptException without timeout timer"
    except Exception as exc:
        dt_ms = (time.perf_counter() - t0) * 1000.0
        err_msg = f"{type(exc).__name__}: {str(exc)[:180]}"
    finally:
        tmr.cancel()

    if not timed_out_clean and err_msg is None and dt_ms > timeout_sec * 1000.0:
        timed_out_clean = True

    print("SQL_DONE", flush=True)

    try:
        con.close()
    except Exception:
        pass

    if timed_out_clean:
        print(json.dumps({
            "status": "TIMEOUT",
            "timeout": True,
            "timeout_source": "in_db_interrupt",
            "error": "TIMEOUT",
            "ms": round(timeout_sec * 1000.0, 3),
        }, allow_nan=False), flush=True)
    elif err_msg is not None:
        print(json.dumps({
            "status": "ERROR",
            "timeout": False,
            "timeout_source": None,
            "error": err_msg,
            "ms": round(dt_ms, 3),
        }, allow_nan=False), flush=True)
    elif explain_analyze:
        summary = parse_explain_tree(rows[0][1])
        print(json.dumps({
            "status": "OK",
            "ms": round(dt_ms, 3),
            "explain_analyze": summary,
        }, allow_nan=False), flush=True)
    else:
        active, tot_c4, glob_trop, h_c4, h_trop = compute_hashes(rows)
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
        }, allow_nan=False), flush=True)


def run_sql_isolated(script_path: str, gpath: str, variant: str, threads: int,
                     timeout_sec: float, explain_analyze: bool = False) -> dict:
    cmd = [
        sys.executable, "-B", script_path, "--worker",
        "--gpath", gpath, "--variant", variant,
        "--threads", str(threads), "--timeout", str(timeout_sec),
    ]
    if explain_analyze:
        cmd.append("--worker-explain-analyze")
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
        err_msg = (err_txt or ready_line or f"Worker exited rc={proc.returncode} before READY")[:200]
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0, "error": err_msg}

    try:
        has_line, sql_done_line = out_q.get(timeout=timeout_sec + 2.0)
    except queue.Empty:
        _reap(force_kill=True)
        return {
            "status": "TIMEOUT",
            "timeout": True,
            "timeout_source": "parent_watchdog_kill",
            "ms": round(timeout_sec * 1000.0, 3),
            "error": "TIMEOUT",
        }

    if not has_line or sql_done_line != "SQL_DONE":
        err_txt = _reap(force_kill=False)
        err_msg = (err_txt or sql_done_line or f"Worker exited rc={proc.returncode} before SQL_DONE")[:200]
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0, "error": err_msg}

    lines: list[str] = []
    phase3_deadline = time.monotonic() + 30.0
    eof_seen = False
    while True:
        rem = phase3_deadline - time.monotonic()
        if rem <= 0:
            break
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
                "error": "Teardown/hash stall after SQL_DONE"}

    err_txt = _reap(force_kill=False)
    if proc.returncode != 0 or not lines:
        err_msg = (err_txt[:200] if err_txt else f"Non-zero exit rc={proc.returncode}")
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0, "error": err_msg}

    try:
        payload = json.loads(lines[-1])
        if payload.get("status") == "TIMEOUT" and not payload.get("timeout_source"):
            payload["timeout_source"] = "in_db_interrupt"
        return payload
    except json.JSONDecodeError as exc:
        return {"status": "ERROR", "timeout": False, "timeout_source": None, "ms": 0.0, "error": f"Bad JSON: {exc}"}


def collect_static_explains(gpath: str) -> dict:
    _, bin_w, single_grp_id, dfs = load_gbin(gpath)
    con = duckdb.connect(":memory:")
    con.execute("SET threads=8")
    setup_sql_tables(con, dfs)
    plans = {"iejoin_unblocked_single_group": (single_grp_id is not None)}
    for var in SQL_VARIANTS:
        sql = sql_for_variant(var, bin_w, single_grp_id)
        try:
            res = con.execute("EXPLAIN (FORMAT JSON) " + sql).fetchall()
            plans[var] = parse_explain_tree(res[0][1])
        except Exception as exc:
            plans[var] = {"error": f"{type(exc).__name__}: {str(exc)[:140]}"}
    con.close()
    return plans


def run_e2e_table_fn(gpath: str, threads: int, pure: bool = False,
                     cost_params: dict = None, reps: int = 1,
                     host_threads: Optional[int] = None) -> dict:
    if not os.path.isfile(E2E_BIN):
        fail(f"Missing E2E binary: {E2E_BIN}")
    cmd = [E2E_BIN, "--mode", "gbin_table", "--gpath", gpath, "--threads", str(threads)]
    if host_threads is not None:
        cmd.extend(["--host-threads", str(host_threads)])
    if pure:
        cmd.append("--pure")
    if cost_params:
        cmd.extend([
            "--n-min", str(cost_params["n_min"]),
            "--c-wedge", str(cost_params["c_wedge"]),
            "--c-opp", str(cost_params["c_opp"]),
            "--c-pure", str(cost_params["c_pure"]),
        ])
    samples = []
    n_runs = max(1, reps)
    for idx in range(n_runs):
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=180)
        if proc.returncode != 0 or not proc.stdout.strip():
            fail(f"cyclicfaq_duckdb_e2e failed (rc={proc.returncode}): {proc.stderr.strip()}")
        data = json.loads(proc.stdout.strip().splitlines()[-1])
        if data.get("status") != "OK":
            fail(f"cyclicfaq_duckdb_e2e non-OK status: {data}")
        samples.append(data)
        if idx == 0 and float(data["sql_wall_ms"]) > 1500.0:
            break
    ref = samples[0]
    for s in samples[1:]:
        check_exact_match(f"e2e_rep_{threads}t", gpath, s, ref)
    med_wall, iqr_wall = median_iqr([float(s["sql_wall_ms"]) for s in samples])
    med_scan, _ = median_iqr([float(s["duckdb_scan_ms"]) for s in samples])
    med_ing, _ = median_iqr([float(s["datachunk_ingest_ms"]) for s in samples])
    med_core, _ = median_iqr([float(s["cyclicfaq_core_ms"]) for s in samples])
    med_emit, _ = median_iqr([float(s["emit_ms"]) for s in samples])
    ref["sql_wall_ms"] = med_wall
    ref["sql_wall_iqr_ms"] = iqr_wall
    ref["duckdb_scan_ms"] = med_scan
    ref["datachunk_ingest_ms"] = med_ing
    ref["cyclicfaq_core_ms"] = med_core
    ref["emit_ms"] = med_emit
    ref["reps"] = len(samples)
    return ref


def run_extension_parquet(pq_paths: list[str], threads: int, pure: bool = False,
                          cost_params: dict = None, proj_c4_only: bool = False, reps: int = 1) -> dict:
    if not os.path.isfile(EXT_PATH):
        fail(f"Missing DuckDB C extension: {EXT_PATH}")
    con = duckdb.connect(config={"allow_unsigned_extensions": "true"})
    con.execute("SET memory_limit='12GB'")
    con.execute(f"SET threads={threads}")
    esc_ext = EXT_PATH.replace("'", "''")
    con.execute(f"LOAD '{esc_ext}'")
    esc_pq = [p.replace("'", "''") for p in pq_paths]
    pure_lit = "true" if pure else "false"
    param_clause = ""
    if cost_params:
        param_clause = (
            f", n_min := {int(cost_params['n_min'])}, c_wedge := {float(cost_params['c_wedge'])}, "
            f"c_opp := {float(cost_params['c_opp'])}, c_pure := {float(cost_params['c_pure'])}"
        )
    cols_sql = "grp, c4" if proj_c4_only else "grp, c4, max_w"
    sql = (
        f"SELECT {cols_sql} FROM cyclicfaq_c4("
        f"'{esc_pq[0]}', '{esc_pq[1]}', '{esc_pq[2]}', '{esc_pq[3]}', "
        f"threads := {threads}, pure := {pure_lit}{param_clause})"
    )

    wall_list, scan_list, ing_list, core_list, emit_list, int_list = [], [], [], [], [], []
    last_hashes = None
    n_runs = max(1, reps)
    for idx in range(n_runs):
        t0 = time.perf_counter()
        rows = con.execute(sql).fetchall()
        py_wall_ms = (time.perf_counter() - t0) * 1000.0
        prof = con.execute("SELECT * FROM cyclicfaq_last_profile()").fetchone()
        if proj_c4_only:
            active, tot_c4, h_c4 = compute_hashes_c4_only(rows)
            h_cur = (active, str(tot_c4), h_c4)
        else:
            active, tot_c4, glob_trop, h_c4, h_trop = compute_hashes(rows)
            h_cur = (active, str(tot_c4), glob_trop, h_c4, h_trop)
        if last_hashes is not None and h_cur != last_hashes:
            fail(f"Non-deterministic extension Parquet hash across reps ({h_cur} vs {last_hashes})")
        last_hashes = h_cur
        wall_list.append(py_wall_ms)
        scan_list.append(float(prof[6]))
        ing_list.append(float(prof[7]))
        core_list.append(float(prof[8]))
        emit_list.append(float(prof[9]))
        int_list.append(float(prof[10]))
        if idx == 0 and py_wall_ms > 1500.0:
            break
    con.close()

    med_wall, iqr_wall = median_iqr(wall_list)
    med_scan, _ = median_iqr(scan_list)
    med_ing, _ = median_iqr(ing_list)
    med_core, _ = median_iqr(core_list)
    med_emit, _ = median_iqr(emit_list)
    med_int, _ = median_iqr(int_list)

    out = {
        "status": "OK",
        "mode": "loadable_extension_parquet_proj_c4" if proj_c4_only else "loadable_extension_parquet",
        "projection_pushdown": proj_c4_only,
        "threads": threads,
        "pure": pure,
        "reps": len(wall_list),
        "active_c4_groups": last_hashes[0],
        "total_c4": last_hashes[1],
        "c4_hash": last_hashes[2] if proj_c4_only else last_hashes[3],
        "duckdb_scan_ms": med_scan,
        "datachunk_ingest_ms": med_ing,
        "cyclicfaq_core_ms": med_core,
        "emit_ms": med_emit,
        "internal_total_ms": med_int,
        "sql_wall_ms": med_wall,
        "sql_wall_iqr_ms": iqr_wall,
    }
    if not proj_c4_only:
        out["global_trop"] = last_hashes[2]
        out["trop_hash"] = last_hashes[4]
    return out


def check_exact_match(label: str, wid: str, res: dict, ref: dict, c4_only: bool = False) -> None:
    ok = (
        str(res["total_c4"]) == str(ref["total_c4"])
        and str(res["c4_hash"]) == str(ref["c4_hash"])
    )
    if not c4_only:
        ok = ok and (
            int(res["global_trop"]) == int(ref["global_trop"])
            and str(res["trop_hash"]) == str(ref["trop_hash"])
        )
    if not ok:
        fail(
            f"BIT MISMATCH on {wid}/{label}: got={res} vs ref={ref}"
        )


def run_adversarial_suite() -> dict:
    if not os.path.isfile(EXT_PATH):
        fail(f"Missing DuckDB C extension: {EXT_PATH}")
    if not os.path.isfile(E2E_BIN):
        fail(f"Missing E2E binary: {E2E_BIN}")
    tmp = tempfile.mkdtemp(prefix="cfq_adv_")
    results = {}
    try:
        rows_r0 = [(1, 0, 10, 100), (1, 5, 5, 9999999), (1, 8, 6, 9999999), (1, 0, 10, None), (7, 2147483640, 2147483647, -200000000000000000)]
        rows_r1 = [(1, 2, 12, 200), (1, 5, 5, 9999999), (7, 2147483641, 2147483647, -200000000000000000)]
        rows_r2 = [(1, 4, 14, 300), (7, 2147483642, 2147483647, -200000000000000000)]
        rows_r3 = [(1, 6, 16, 400), (7, 2147483643, 2147483647, -200000000000000000)]
        for _ in range(10):
            rows_r0.append((1, 100, 110, 50))
            rows_r1.append((1, 102, 112, 60))
            rows_r2.append((1, 104, 114, 70))
            rows_r3.append((1, 106, 116, 80))

        pqs = []
        empty_pqs = []
        db_file = os.path.join(tmp, "adv.duckdb")
        dbc = duckdb.connect(db_file)
        for k, rs in enumerate([rows_r0, rows_r1, rows_r2, rows_r3]):
            tbl = pa.table({
                "grp": pa.array([r[0] for r in rs], type=pa.int32()),
                "s":   pa.array([r[1] for r in rs], type=pa.int32()),
                "e":   pa.array([r[2] for r in rs], type=pa.int32()),
                "w":   pa.array([r[3] for r in rs], type=pa.int64()),
            })
            p = os.path.join(tmp, f"r{k}.parquet")
            pq.write_table(tbl, p, use_dictionary=True)
            pqs.append(p)
            ep = os.path.join(tmp, f"empty{k}.parquet")
            pq.write_table(tbl.slice(0, 0), ep)
            empty_pqs.append(ep)
            dbc.execute(f"CREATE TABLE t{k} (grp INTEGER, s INTEGER, e INTEGER, w BIGINT)")
            dbc.executemany(f"INSERT INTO t{k} VALUES (?, ?, ?, ?)", rs)
        for k in range(4):
            dbc.execute(f"CREATE TABLE c{k} AS SELECT 1 AS grp, s, e, w FROM t{k} WHERE grp = 1")
        dbc.close()

        con = duckdb.connect(config={"allow_unsigned_extensions": "true"})
        con.execute(f"LOAD {repr(EXT_PATH)}")
        p_str = ",".join(repr(p) for p in pqs)
        full = sorted(con.execute(f"SELECT grp, c4, max_w FROM cyclicfaq_c4({p_str})").fetchall(), key=lambda x: x[0])
        p_gc = sorted(con.execute(f"SELECT grp, c4 FROM cyclicfaq_c4({p_str})").fetchall(), key=lambda x: x[0])
        p_wg = sorted(con.execute(f"SELECT max_w, grp FROM cyclicfaq_c4({p_str})").fetchall(), key=lambda x: x[1])
        p_mw = sorted(con.execute(f"SELECT max_w FROM cyclicfaq_c4({p_str})").fetchall())
        p_cnt = con.execute(f"SELECT COUNT(*) FROM cyclicfaq_c4({p_str})").fetchone()[0]
        p_empty = con.execute(
            f"SELECT grp, c4, max_w FROM cyclicfaq_c4({','.join(repr(p) for p in empty_pqs)})"
        ).fetchall()
        p_db = sorted(con.execute(f"SELECT grp, c4, max_w FROM cyclicfaq_c4_db({repr(db_file)}, 't0', 't1', 't2', 't3')").fetchall(), key=lambda x: x[0])
        p_const = sorted(con.execute(f"SELECT grp, c4, max_w FROM cyclicfaq_c4_db({repr(db_file)}, 'c0', 'c1', 'c2', 'c3')").fetchall(), key=lambda x: x[0])

        con.execute(f"ATTACH {repr(db_file)} AS adv (READ_ONLY)")
        sql_ref = sorted(con.execute("""
            SELECT a.grp, CAST(COUNT(*) AS HUGEINT), MAX(a.w + b.w + c.w + d.w)
            FROM (SELECT * FROM adv.t0 WHERE e > s AND w IS NOT NULL) a
            JOIN (SELECT * FROM adv.t1 WHERE e > s AND w IS NOT NULL) b ON a.grp=b.grp AND a.s<b.e AND b.s<a.e
            JOIN (SELECT * FROM adv.t2 WHERE e > s AND w IS NOT NULL) c ON b.grp=c.grp AND b.s<c.e AND c.s<b.e
            JOIN (SELECT * FROM adv.t3 WHERE e > s AND w IS NOT NULL) d ON c.grp=d.grp AND c.s<d.e AND d.s<c.e AND d.s<a.e AND a.s<d.e
            GROUP BY a.grp ORDER BY a.grp
        """).fetchall(), key=lambda x: x[0])
        con.close()

        proc = subprocess.run(
            [E2E_BIN, "--mode", "parquet", "--p0", pqs[0], "--p1", pqs[1], "--p2", pqs[2], "--p3", pqs[3]],
            capture_output=True, text=True, check=False, timeout=60,
        )
        e2e_ok = False
        if proc.returncode == 0 and proc.stdout.strip():
            ej = json.loads(proc.stdout.strip().splitlines()[-1])
            e2e_ok = (str(ej.get("total_c4")) == str(sum(r[1] for r in sql_ref)))

        # Regression #2: Mid-stream cast failure at row 50,001 must raise loudly, never return partial/empty success
        n_bad = 50001
        bad_p = os.path.join(tmp, "bad_stream_r0.parquet")
        pq.write_table(pa.table({
            "grp": pa.array([1] * n_bad, type=pa.int32()),
            "s": pa.array(["1"] * (n_bad - 1) + ["not_an_int"], type=pa.string()),
            "e": pa.array([10] * n_bad, type=pa.int32()),
            "w": pa.array([1] * n_bad, type=pa.int64()),
        }), bad_p)
        ok_p = os.path.join(tmp, "ok_stream.parquet")
        pq.write_table(pa.table({
            "grp": pa.array([1], type=pa.int32()),
            "s": pa.array([1], type=pa.int32()),
            "e": pa.array([10], type=pa.int32()),
            "w": pa.array([1], type=pa.int64()),
        }), ok_p)
        ext_stream_err_ok = False
        host_survives_err_ok = False
        con_err = duckdb.connect(config={"allow_unsigned_extensions": "true"})
        con_err.execute(f"LOAD {repr(EXT_PATH)}")
        try:
            con_err.execute(
                f"SELECT grp, c4, max_w FROM cyclicfaq_c4({repr(bad_p)}, {repr(ok_p)}, {repr(ok_p)}, {repr(ok_p)})"
            ).fetchall()
        except duckdb.Error:
            ext_stream_err_ok = True
        try:
            con_err.execute("SELECT grp, c4, max_w FROM cyclicfaq_c4_gbin('/nonexistent_cfq_r3.gbin')").fetchall()
        except duckdb.Error:
            try:
                host_survives_err_ok = (con_err.execute("SELECT 42").fetchone() == (42,))
            except Exception:
                host_survives_err_ok = False
        finally:
            con_err.close()
        e2e_stream_err = subprocess.run(
            [E2E_BIN, "--mode", "parquet", "--p0", bad_p, "--p1", ok_p, "--p2", ok_p, "--p3", ok_p],
            capture_output=True, text=True, check=False, timeout=60,
        )
        stream_cast_err_caught = ext_stream_err_ok and (e2e_stream_err.returncode != 0)

        # Regression #4 & #5 helpers across extension + all 5 SQL variants (both single-group and multi-group)
        def _run_5sql_and_ext_case(role_rows, expected_rows, bin_w_case: int, sgrp: Optional[int]):
            con_c = duckdb.connect(config={"allow_unsigned_extensions": "true"})
            con_c.execute(f"LOAD {repr(EXT_PATH)}")
            c_pqs = []
            c_dfs = []
            for k, rs in enumerate(role_rows):
                df_k = pd.DataFrame({
                    "id": np.arange(len(rs), dtype=np.int32),
                    "grp": np.array([r[0] for r in rs], dtype=np.int32),
                    "s": np.array([r[1] for r in rs], dtype=np.int32),
                    "e": np.array([r[2] for r in rs], dtype=np.int32),
                    "w": np.array([r[3] for r in rs], dtype=np.int64),
                })
                c_dfs.append(df_k)
                pq_k = os.path.join(tmp, f"case_{sgrp}_{k}_{len(rs)}.parquet")
                df_k[["grp", "s", "e", "w"]].to_parquet(pq_k, index=False)
                c_pqs.append(pq_k)
            ext_rows = sorted(con_c.execute(
                f"SELECT grp, c4, max_w FROM cyclicfaq_c4({','.join(repr(p) for p in c_pqs)})"
            ).fetchall(), key=lambda x: x[0])
            ext_hashes = compute_hashes(ext_rows)
            if ext_rows != expected_rows:
                con_c.close()
                return False
            con_sql = duckdb.connect(":memory:")
            con_sql.execute("SET threads=1")
            setup_sql_tables(con_sql, c_dfs)
            for var in SQL_VARIANTS:
                s_rows = sorted(con_sql.execute(sql_for_variant(var, bin_w_case, sgrp)).fetchall(), key=lambda x: x[0])
                if s_rows != expected_rows or compute_hashes(s_rows) != ext_hashes:
                    con_sql.close()
                    con_c.close()
                    return False
            con_sql.close()
            con_c.close()
            return True

        i32_min, i32_max = -(1 << 31), (1 << 31) - 1
        i64_max = (1 << 63) - 1
        span_bw = (i32_max - i32_min) // 4096
        int32_span_ok = (
            _run_5sql_and_ext_case([[(1, i32_min, i32_max, 5)]] * 4, [(1, 1, 20)], span_bw, 1)
            and _run_5sql_and_ext_case([[(1, i32_min, i32_max, 5)]] * 4, [(1, 1, 20)], span_bw, None)
        )
        huge_w_rows = [[(9, 0, 1, i64_max)], [(9, 0, 1, 1)], [(9, 0, 1, 0)], [(9, 0, 1, 0)]]
        alt_w_rows = [[(9, 0, 1, -i64_max)], [(9, 0, 1, i64_max)], [(9, 0, 1, i64_max)], [(9, 0, 1, 0)]]
        hugeint_w_ok = (
            _run_5sql_and_ext_case(huge_w_rows, [(9, 1, i64_max)], 1, 9)
            and _run_5sql_and_ext_case(huge_w_rows, [(9, 1, i64_max)], 1, None)
            and _run_5sql_and_ext_case(alt_w_rows, [(9, 1, i64_max)], 1, 9)
        )
        empty_c4_rows = [[(1, 0, 10, 5)], [(1, 10, 20, 5)], [(1, 0, 10, 5)], [(1, 10, 20, 5)]]
        empty_c4_ok = (
            _run_5sql_and_ext_case(empty_c4_rows, [], 10, 1)
            and _run_5sql_and_ext_case(empty_c4_rows, [], 10, None)
            and compute_hashes([]) == (0, 0, 0, "1469598103934665603", "1469598103934665603")
            and compute_hashes([(1, None, None)]) == (0, 0, 0, "1469598103934665603", "1469598103934665603")
        )

        checks = {
            "dictionary_parquet_vs_sql": (full == sql_ref),
            "db_table_vs_sql": (p_db == sql_ref),
            "constant_grp_vector_vs_sql": (p_const == [r for r in sql_ref if r[0] == 1]),
            "proj_grp_c4": (p_gc == [(g, c) for g, c, _ in full]),
            "proj_max_w_grp": (p_wg == [(w, g) for g, _, w in full]),
            "proj_max_w_only": (p_mw == sorted([(w,) for _, _, w in full])),
            "proj_count_star": (p_cnt == len(full)),
            "empty_relations": (p_empty == []),
            "negative_2e17_int32max_exact": (sql_ref[1] == (7, 1, -800000000000000000)),
            "e2e_parquet_liveextra_ok": e2e_ok,
            "stream_cast_error_row_50001_caught": stream_cast_err_caught,
            "engine_host_survives_error": host_survives_err_ok,
            "int32_min_max_span_exact": int32_span_ok,
            "hugeint_weight_overflow_parity_5sql": hugeint_w_ok,
            "single_group_empty_c4_parity_5sql": empty_c4_ok,
        }
        failed = [k for k, v in checks.items() if not v]
        if failed:
            fail(f"Adversarial suite failed checks: {failed} (full={full} sql_ref={sql_ref})")
        results = {"status": "PASS", "checks": checks}
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return results


def capture_cpu_hygiene(hygiene_json: str = "") -> dict:
    if hygiene_json and os.path.isfile(hygiene_json):
        try:
            with open(hygiene_json, encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            pass
    if platform.system() == "Darwin" and os.path.isfile(HYGIENE_SCRIPT):
        proc = subprocess.run([sys.executable, "-B", HYGIENE_SCRIPT], capture_output=True, text=True, check=False)
        try:
            return json.loads(proc.stdout)
        except Exception:
            return {"clean_for_timed_benchmarks": None, "raw_stderr": proc.stderr[:200]}
    affinity = sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None
    l1, l5, l15 = os.getloadavg() if hasattr(os, "getloadavg") else (None, None, None)
    cpu_model = platform.processor() or platform.machine()
    if platform.system() == "Linux" and os.path.isfile("/proc/cpuinfo"):
        with open("/proc/cpuinfo", encoding="utf-8", errors="ignore") as f:
            for ln in f:
                if ln.startswith("model name"):
                    cpu_model = ln.split(":", 1)[1].strip()
                    break
    return {
        "system": platform.system(),
        "machine": platform.machine(),
        "cpu_brand": cpu_model,
        "hw_ncpu": os.cpu_count(),
        "sched_getaffinity": affinity,
        "loadavg": {"1m": l1, "5m": l5, "15m": l15},
    }


def sha256_file(path: str) -> str:
    if not os.path.isfile(path):
        fail(f"Missing required provenance file: {path}")
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1 << 16)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def collect_source_provenance() -> dict[str, str]:
    src_map = {
        "engine_v3_hpp_sha256": os.path.join(V3_ROOT, "src", "engine_v3.hpp"),
        "bench_v3_cpp_sha256": os.path.join(V3_ROOT, "src", "bench_v3.cpp"),
        "build_ext_sh_sha256": os.path.join(V3_ROOT, "duckdb_ext", "build_ext.sh"),
        "cyclicfaq_ext_cpp_sha256": os.path.join(V3_ROOT, "duckdb_ext", "cyclicfaq_ext.cpp"),
        "cyclicfaq_duckdb_shared_hpp_sha256": os.path.join(V3_ROOT, "duckdb_ext", "cyclicfaq_duckdb_shared.hpp"),
        "cyclicfaq_duckdb_e2e_cpp_sha256": os.path.join(V3_ROOT, "duckdb_ext", "cyclicfaq_duckdb_e2e.cpp"),
    }
    return {k: sha256_file(p) for k, p in src_map.items()}


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--worker", action="store_true")
    ap.add_argument("--worker-explain-analyze", action="store_true")
    ap.add_argument("--gpath", default="")
    ap.add_argument("--variant", default="")
    ap.add_argument("--threads", type=int, default=1)
    ap.add_argument("--data-dir", required=False, default="")
    ap.add_argument("--cpp-json", default="")
    ap.add_argument("--out-json", default="")
    ap.add_argument("--timeout", type=float, default=15.0)
    ap.add_argument("--reps", type=int, default=3, help="Warm repetitions for fast native/extension timings")
    ap.add_argument("--sql-reps", type=int, default=3, help="Repetitions for completed SQL baseline timings (median+IQR)")
    ap.add_argument("--thread-grid-2x2", action="store_true", help="Run host_threads x sweep_threads ablation on target workloads")
    ap.add_argument("--workloads", default="", help="Optional comma-separated subset of workloads")
    ap.add_argument("--variants", default=",".join(SQL_VARIANTS), help="Comma-separated SQL baseline variants")
    ap.add_argument("--sql-threads", default="1,8,16", help="Comma-separated thread counts for SQL baselines")
    ap.add_argument("--hygiene-json", default="", help="Optional pre-captured CPU hygiene JSON path")
    ap.add_argument("--hardware-platform", default="", help="Optional hardware platform descriptor")
    ap.add_argument("--skip-sql-baselines", action="store_true", help="Run only native DuckDB E2E/Extension")
    ap.add_argument("--skip-parquet-ext", action="store_true", help="Skip loadable .duckdb_extension Parquet test")
    ap.add_argument("--ext-dir", default="", help="Optional directory holding compiled extension/e2e binaries")
    ap.add_argument("--adversarial-only", action="store_true", help="Run adversarial DuckDB extension checks only")
    ap.add_argument("--skip-adversarial", action="store_true", help="Skip adversarial preflight checks")
    args = ap.parse_args()

    global EXT_DIR, EXT_PATH, E2E_BIN
    if args.ext_dir:
        EXT_DIR = args.ext_dir
        EXT_PATH = os.path.join(EXT_DIR, "cyclicfaq_v3.duckdb_extension")
        E2E_BIN = os.path.join(EXT_DIR, "cyclicfaq_duckdb_e2e")

    if args.worker:
        worker_sql(args.gpath, args.variant, args.threads, args.timeout, args.worker_explain_analyze)
        return

    if args.adversarial_only:
        adv = run_adversarial_suite()
        print(json.dumps(adv, indent=2, allow_nan=False))
        return

    if not args.data_dir or not args.out_json:
        fail("--data-dir and --out-json are required outside --worker/--adversarial-only mode")

    adv_res = None if args.skip_adversarial else run_adversarial_suite()
    if adv_res is not None:
        print(f"[adversarial_suite] PASS ({len(adv_res['checks'])} checks)", flush=True)

    source_prov = collect_source_provenance()
    binary_fp = {
        "e2e_bin_sha256": sha256_file(E2E_BIN),
        "extension_sha256": None if args.skip_parquet_ext else sha256_file(EXT_PATH),
    }

    cpp_res = None
    cost_params = None
    if args.cpp_json:
        if not os.path.isfile(args.cpp_json):
            fail(f"Missing cpp-json: {args.cpp_json}")
        cpp_payload = json.load(open(args.cpp_json, encoding="utf-8"))
        cpp_res = cpp_payload["workloads"]
        for req_k in ("n_min", "c_wedge", "c_opp", "c_pure"):
            if req_k not in cpp_payload:
                fail(f"cpp-json {args.cpp_json} missing required router param `{req_k}`")
        for sha_k in ("engine_v3_hpp_sha256", "bench_v3_cpp_sha256"):
            if sha_k in cpp_payload and str(cpp_payload[sha_k]) != source_prov[sha_k]:
                fail(f"cpp-json {sha_k} mismatch vs source tree: {cpp_payload[sha_k]} != {source_prov[sha_k]}")
        cost_params = {
            "n_min": int(cpp_payload["n_min"]),
            "c_wedge": float(cpp_payload["c_wedge"]),
            "c_opp": float(cpp_payload["c_opp"]),
            "c_pure": float(cpp_payload["c_pure"]),
        }

    print(
        "[provenance] "
        + " ".join(f"{k}={v[:12]}" for k, v in source_prov.items())
        + f" cost_params={cost_params}"
        + " "
        + " ".join(f"{k}={(v[:12] if v else None)}" for k, v in binary_fp.items()),
        flush=True,
    )

    wids = list(TARGET_WORKLOADS)
    if args.workloads:
        wanted = [x.strip() for x in args.workloads.split(",") if x.strip()]
        unknown = [x for x in wanted if x not in TARGET_WORKLOADS]
        if unknown:
            fail(f"Unknown workload(s): {unknown}")
        wids = wanted

    sql_variants = [v.strip() for v in args.variants.split(",") if v.strip()]
    bad_vars = [v for v in sql_variants if v not in SQL_VARIANTS]
    if bad_vars:
        fail(f"Unknown SQL variant(s): {bad_vars}")
    sql_threads = [int(t.strip()) for t in args.sql_threads.split(",") if t.strip()]

    hygiene = capture_cpu_hygiene(args.hygiene_json)
    hw_plat = args.hardware_platform.strip() or (hygiene.get("cpu_brand") if isinstance(hygiene, dict) else "") or platform.processor() or platform.machine()
    out = {
        "duckdb_version": duckdb.__version__,
        "platform": duckdb.sql("PRAGMA platform").limit(1).fetchall()[0][0],
        "hardware_platform": hw_plat,
        "timeout_sec": args.timeout,
        "reps_fast": args.reps,
        "timing_scope": "pure_sql_execute_fetchall_after_READY",
        "sql_variants": sql_variants,
        "sql_threads": sql_threads,
        **source_prov,
        "cost_params": cost_params,
        "binary_fingerprints": binary_fp,
        "cpu_hygiene_pre": hygiene,
        "adversarial_suite": adv_res,
        "workloads": {},
    }
    script_path = os.path.abspath(__file__)

    if args.thread_grid_2x2:
        grid_workloads = {}
        for wid in wids:
            gpath = os.path.join(args.data_dir, f"{wid}.gbin")
            if not os.path.isfile(gpath):
                fail(f"Missing gbin: {gpath}")
            ref = cpp_res.get(wid) if cpp_res is not None else None
            cells = {}
            print(f"\n=== DuckDB 2x2 Host x Sweep Thread Grid on {wid} ===", flush=True)
            for h_th in THREAD_LIST:
                for s_th in THREAD_LIST:
                    cell_key = f"host{h_th}t_sweep{s_th}t"
                    e2e_r = run_e2e_table_fn(
                        gpath, threads=s_th, pure=False,
                        cost_params=cost_params, reps=args.reps, host_threads=h_th,
                    )
                    if ref is None:
                        ref = e2e_r
                    check_exact_match(f"grid2x2_{cell_key}", wid, e2e_r, ref)
                    e2e_r["host_threads"] = h_th
                    e2e_r["sweep_threads"] = s_th
                    e2e_r["bit_exact_vs_cyclicfaq"] = True
                    cells[cell_key] = e2e_r
                    print(
                        f"  [{cell_key:16s}] wall={e2e_r['sql_wall_ms']:7.2f} ms "
                        f"(scan={e2e_r['duckdb_scan_ms']:.2f}, ingest={e2e_r['datachunk_ingest_ms']:.2f}, "
                        f"core={e2e_r['cyclicfaq_core_ms']:.2f}, emit={e2e_r['emit_ms']:.3f})",
                        flush=True,
                    )
            grid_workloads[wid] = {"cells": cells}
        grid_out = {
            "mode": "duckdb_thread_grid_2x2",
            "duckdb_version": duckdb.__version__,
            "hardware_platform": hw_plat,
            "reps": args.reps,
            "host_threads_grid": list(THREAD_LIST),
            "sweep_threads_grid": list(THREAD_LIST),
            **source_prov,
            "cost_params": cost_params,
            "binary_fingerprints": binary_fp,
            "cpu_hygiene_pre": hygiene,
            "workloads": grid_workloads,
        }
        os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
        tmp_out = args.out_json + ".tmp"
        with open(tmp_out, "w", encoding="utf-8") as f:
            json.dump(grid_out, f, indent=2, allow_nan=False)
            f.write("\n")
        os.replace(tmp_out, args.out_json)
        print(f"\nWrote DuckDB 2x2 thread grid results to {args.out_json}", flush=True)
        return

    for wid in wids:
        gpath = os.path.join(args.data_dir, f"{wid}.gbin")
        if not os.path.isfile(gpath):
            fail(f"Missing gbin: {gpath}")
        with open(gpath, "rb") as f:
            n = struct.unpack("<i", f.read(4))[0]

        print(f"\n=== DuckDB {duckdb.__version__} on {wid} (N={n:,}) ===", flush=True)
        w_entry = {
            "total_rows": n,
            "runs": {},
            "native_e2e": {},
            "extension_parquet": {},
            "explain": {},
            "explain_analyze": {},
        }

        # 1. Native Embedded DuckDB Table Function (1T, 8T, 16T)
        ref = cpp_res.get(wid) if cpp_res is not None else None
        for th in THREAD_LIST:
            e2e_r = run_e2e_table_fn(gpath, th, pure=False, cost_params=cost_params, reps=args.reps)
            if ref is None:
                ref = e2e_r
            check_exact_match(f"e2e_table_{th}t", wid, e2e_r, ref)
            e2e_r["bit_exact_vs_cyclicfaq"] = True
            w_entry["native_e2e"][f"table_{th}t"] = e2e_r
            print(
                f"  [e2e_tbl_{th:2d}t] {e2e_r['sql_wall_ms']:8.2f} ms (iqr={e2e_r['sql_wall_iqr_ms']:.2f}, "
                f"scan={e2e_r['duckdb_scan_ms']:.2f}, ingest={e2e_r['datachunk_ingest_ms']:.2f}, "
                f"core={e2e_r['cyclicfaq_core_ms']:.2f}, emit={e2e_r['emit_ms']:.3f}) BIT-EXACT",
                flush=True,
            )

        # 2. Loadable .duckdb_extension Parquet E2E + Projection Pushdown (1T, 8T, 16T)
        if not args.skip_parquet_ext:
            _, _, _, dfs = load_gbin(gpath)
            tmp_pq_dir = tempfile.mkdtemp(prefix="cfq_pq_")
            try:
                pq_paths = []
                for k in range(4):
                    p = os.path.join(tmp_pq_dir, f"r{k}.parquet")
                    dfs[k][["grp", "s", "e", "w"]].to_parquet(p, index=False)
                    pq_paths.append(p)
                for th in THREAD_LIST:
                    ext_r = run_extension_parquet(pq_paths, th, pure=False, cost_params=cost_params,
                                                  proj_c4_only=False, reps=args.reps)
                    check_exact_match(f"ext_parquet_{th}t", wid, ext_r, ref)
                    ext_r["bit_exact_vs_cyclicfaq"] = True
                    w_entry["extension_parquet"][f"parquet_{th}t"] = ext_r

                    proj_r = run_extension_parquet(pq_paths, th, pure=False, cost_params=cost_params,
                                                   proj_c4_only=True, reps=args.reps)
                    check_exact_match(f"ext_parquet_proj_c4_{th}t", wid, proj_r, ref, c4_only=True)
                    proj_r["bit_exact_vs_cyclicfaq"] = True
                    w_entry["extension_parquet"][f"parquet_proj_c4_{th}t"] = proj_r

                    print(
                        f"  [ext_pq_{th:2d}t ] full={ext_r['sql_wall_ms']:7.2f} ms | "
                        f"proj_c4={proj_r['sql_wall_ms']:7.2f} ms (core={ext_r['cyclicfaq_core_ms']:.2f}) BIT-EXACT",
                        flush=True,
                    )
            finally:
                shutil.rmtree(tmp_pq_dir, ignore_errors=True)

        # 3. Static EXPLAIN Plans + Fair Pure SQL Baselines (1T, 8T, 16T; 3-rep median + IQR on completed runs)
        if not args.skip_sql_baselines:
            w_entry["explain"] = collect_static_explains(gpath)
            n_sql_reps = max(1, args.sql_reps)
            for var in sql_variants:
                for th in sql_threads:
                    label = f"{var}_{th}t"
                    sql_samples = []
                    last_res = None
                    for rep_i in range(n_sql_reps):
                        r_i = run_sql_isolated(script_path, gpath, var, th, args.timeout, explain_analyze=False)
                        last_res = r_i
                        if r_i.get("status") != "OK":
                            break
                        check_exact_match(f"{label}_rep{rep_i}", wid, r_i, ref)
                        sql_samples.append(r_i)
                    if len(sql_samples) == n_sql_reps and last_res.get("status") == "OK":
                        ms_vals = [float(x["ms"]) for x in sql_samples]
                        med_ms, iqr_ms = median_iqr(ms_vals)
                        res = sql_samples[0]
                        entry = {
                            "variant": var,
                            "threads": th,
                            "status": "OK",
                            "timeout": False,
                            "timeout_source": None,
                            "reps": len(sql_samples),
                            "ms": round(med_ms, 3),
                            "iqr_ms": round(iqr_ms, 3),
                            "rep_ms": [round(x, 3) for x in ms_vals],
                            "error": None,
                            "active_c4_groups": res["active_c4_groups"],
                            "total_c4": res["total_c4"],
                            "global_trop": res["global_trop"],
                            "c4_hash": res["c4_hash"],
                            "trop_hash": res["trop_hash"],
                            "bit_exact_vs_cyclicfaq": True,
                        }
                        print(
                            f"  [{label:16s}] {med_ms:8.2f} ms (iqr={iqr_ms:.2f}, reps={len(sql_samples)}) BIT-EXACT "
                            f"(total_c4={int(res['total_c4']):,}, max_w={res['global_trop']})",
                            flush=True,
                        )
                        if th == 8 and med_ms <= 3000.0:
                            ea = run_sql_isolated(script_path, gpath, var, th, args.timeout, explain_analyze=True)
                            if ea.get("status") == "OK":
                                w_entry["explain_analyze"][var] = ea.get("explain_analyze")
                    elif last_res.get("status") == "TIMEOUT":
                        tsrc = last_res.get("timeout_source") or "in_db_interrupt"
                        entry = {
                            "variant": var,
                            "threads": th,
                            "status": "TIMEOUT",
                            "timeout": True,
                            "timeout_source": tsrc,
                            "reps": len(sql_samples) + 1,
                            "ms": round(args.timeout * 1000.0, 3),
                            "error": "TIMEOUT",
                            "bit_exact_vs_cyclicfaq": False,
                        }
                        print(
                            f"  [{label:16s}] TIMEOUT (>{args.timeout * 1000:.0f} ms pure SQL, source={tsrc})",
                            flush=True,
                        )
                    else:
                        entry = {
                            "variant": var,
                            "threads": th,
                            "status": "ERROR",
                            "timeout": False,
                            "timeout_source": None,
                            "reps": len(sql_samples) + 1,
                            "ms": last_res.get("ms", 0.0),
                            "error": last_res.get("error", "UNKNOWN_ERROR"),
                            "bit_exact_vs_cyclicfaq": False,
                        }
                        print(f"  [{label:16s}] ERROR ({entry['error']})", flush=True)
                    w_entry["runs"][label] = entry

        out["workloads"][wid] = w_entry

    os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
    tmp_out = args.out_json + ".tmp"
    with open(tmp_out, "w", encoding="utf-8") as f:
        json.dump(out, f, indent=2, allow_nan=False)
        f.write("\n")
    os.replace(tmp_out, args.out_json)
    print(f"\nWrote v3 DuckDB results to {args.out_json}", flush=True)


if __name__ == "__main__":
    main()
