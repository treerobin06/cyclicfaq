#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Prepare Google Borg 2011 Cluster Trace datasets for CyclicFAQ-v3.

Strict temporal DEV / FROZEN isolation (zero overlap, zero leakage):
  - DEV    : clusterdata-2011-2 task_usage/part-00000-of-00500.csv.gz (Day 1, t=600..5700s)
  - FROZEN : clusterdata-2011-2 task_usage/part-00100-of-00500.csv.gz (Day 6, t=501720..507000s)
  - Static hardware table: machine_events/part-00000-of-00001.csv.gz
"""
import argparse
import hashlib
import json
import os
import struct
import sys
import numpy as np
import pandas as pd

DEFAULT_V3_ROOT = os.environ.get(
    "CYCLICFAQ_V3_ROOT",
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
)


def fail(msg: str) -> None:
    sys.stderr.write(f"[BORG PREP FAIL] {msg}\n")
    sys.exit(1)


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 16)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def write_gbin(path: str, grp: np.ndarray, s: np.ndarray, e: np.ndarray,
               w: np.ndarray, r4: np.ndarray, r5: np.ndarray) -> dict:
    n = len(grp)
    if not (len(s) == n and len(e) == n and len(w) == n and len(r4) == n and len(r5) == n):
        fail(f"Length mismatch writing {path}")
    if int(np.all(e > s)) != 1:
        fail(f"Non-positive interval in {path}")
    tmp_path = path + ".tmp"
    with open(tmp_path, "wb") as f:
        f.write(struct.pack("<i", n))
        f.write(np.ascontiguousarray(grp, dtype="<i4").tobytes())
        f.write(np.ascontiguousarray(s, dtype="<i4").tobytes())
        f.write(np.ascontiguousarray(e, dtype="<i4").tobytes())
        f.write(np.ascontiguousarray(w, dtype="<i8").tobytes())
        f.write(np.ascontiguousarray(r4, dtype="<i1").tobytes())
        f.write(np.ascontiguousarray(r5, dtype="<i1").tobytes())
    os.replace(tmp_path, path)

    uniq, cnts = np.unique(grp, return_counts=True)
    order = np.argsort(grp, kind="mergesort")
    g_sorted = grp[order]
    r4_sorted = r4[order]
    splits = np.flatnonzero(np.diff(g_sorted)) + 1
    starts = np.concatenate(([0], splits))
    ends = np.concatenate((splits, [n]))
    active_4 = 0
    for a, b in zip(starts, ends):
        if len(np.unique(r4_sorted[a:b])) == 4:
            active_4 += 1

    return {
        "file": os.path.basename(path),
        "total_rows": int(n),
        "num_groups": int(len(uniq)),
        "active_4way_groups": int(active_4),
        "Ng_min": int(cnts.min()) if len(cnts) else 0,
        "Ng_p50": float(np.percentile(cnts, 50)) if len(cnts) else 0.0,
        "Ng_p90": float(np.percentile(cnts, 90)) if len(cnts) else 0.0,
        "Ng_p95": float(np.percentile(cnts, 95)) if len(cnts) else 0.0,
        "Ng_p99": float(np.percentile(cnts, 99)) if len(cnts) else 0.0,
        "Ng_max": int(cnts.max()) if len(cnts) else 0,
        "pct_rows_ge_200": round(100.0 * float(cnts[cnts >= 200].sum()) / max(n, 1), 2),
        "pct_rows_ge_1000": round(100.0 * float(cnts[cnts >= 1000].sum()) / max(n, 1), 2),
        "pct_rows_ge_5000": round(100.0 * float(cnts[cnts >= 5000].sum()) / max(n, 1), 2),
    }


def make_borg_strata(dur: np.ndarray, is_dyn: bool):
    if is_dyn:
        r4 = np.where(dur < 240, 0, np.where(dur < 600, 1, np.where(dur < 1800, 2, 3))).astype(np.int8)
        r5 = np.where(dur < 180, 0, np.where(dur < 360, 1, np.where(dur < 720, 2, np.where(dur < 1800, 3, 4)))).astype(np.int8)
    else:
        r4 = np.where(dur < 300, 0, np.where(dur < 1800, 1, np.where(dur < 4800, 2, 3))).astype(np.int8)
        r5 = np.where(dur < 300, 0, np.where(dur < 1200, 1, np.where(dur < 3000, 2, np.where(dur < 4800, 3, 4)))).astype(np.int8)
    return r4, r5


def prepare_split(split: str, root: str) -> None:
    borg_dir = os.path.join(root, "raw_data", "borg")
    upath = os.path.join(borg_dir, "usage_dev_00000.csv.gz" if split == "dev" else "usage_frozen_00100.csv.gz")
    mpath = os.path.join(borg_dir, "machine_events.csv.gz")
    if not os.path.isfile(upath) or not os.path.isfile(mpath):
        fail(f"Missing Borg raw data under {borg_dir}")
    out_dir = os.path.join(root, f"data_{split}")
    os.makedirs(out_dir, exist_ok=True)

    me = pd.read_csv(mpath, header=None, usecols=[1, 3, 4, 5], names=["machine_id", "platform", "cpu_cap", "mem_cap"])
    me = me.drop_duplicates("machine_id")
    me["hw_tier"] = (
        me["platform"].fillna("UNK").astype(str)
        + "_" + me["cpu_cap"].fillna(-1).round(2).astype(str)
        + "_" + me["mem_cap"].fillna(-1).round(2).astype(str)
    )
    tiers = sorted(me["hw_tier"].unique())
    tier_map = {t: i + 1 for i, t in enumerate(tiers)}
    me["hw_id"] = me["hw_tier"].map(tier_map).astype(np.int32)

    df = pd.read_csv(
        upath, header=None, usecols=[0, 1, 2, 3, 4, 5, 6],
        names=["s_us", "e_us", "job_id", "task_idx", "machine_id", "cpu", "mem"],
    )
    t0 = int(df["s_us"].min())
    t1 = int(df["e_us"].max())

    g = df.groupby(["job_id", "task_idx", "machine_id"], sort=False).agg(
        s_us=("s_us", "min"),
        e_us=("e_us", "max"),
        cpu_max=("cpu", "max"),
    ).reset_index()
    g["s"] = ((g["s_us"] - t0) // 1_000_000).astype(np.int32)
    g["e"] = ((g["e_us"] - t0) // 1_000_000).astype(np.int32)
    g["dur"] = (g["e"] - g["s"]).astype(np.int32)
    g = g[g["dur"] > 0].copy()
    g["w"] = np.clip(np.rint(g["cpu_max"].fillna(0.0).to_numpy(dtype=np.float64) * 10000.0), 0, 10000).astype(np.int64)
    g = g.merge(me[["machine_id", "hw_id"]], on="machine_id", how="left")
    g["hw_id"] = g["hw_id"].fillna(0).astype(np.int32)

    jobs = sorted(g["job_id"].unique())
    jmap = {j: i + 1 for i, j in enumerate(jobs)}
    machs = sorted(g["machine_id"].unique())
    mmap = {m: i + 1 for i, m in enumerate(machs)}
    g["jid"] = g["job_id"].map(jmap).astype(np.int32)
    g["mid"] = g["machine_id"].map(mmap).astype(np.int32)

    span_s = g["dur"].max()
    dyn = g[g["dur"] < span_s].copy()

    workloads = [
        ("BORG-W1_dyn_cellwide", "Borg dynamic tasks (dur < window), cell-wide", dyn, None, True),
        ("BORG-W2_dyn_by_hw_tier", "Borg dynamic tasks GROUP BY hardware platform tier", dyn, "hw_id", True),
        ("BORG-W3_dyn_by_job", "Borg dynamic tasks GROUP BY job_id", dyn, "jid", True),
        ("BORG-W4_all_by_machine", "Borg all tasks GROUP BY machine_id", g, "mid", False),
    ]

    meta = {}
    for wid, desc, sub, gcol, is_dyn in workloads:
        grp = np.ones(len(sub), dtype=np.int32) if gcol is None else sub[gcol].to_numpy(dtype=np.int32)
        dur = sub["dur"].to_numpy(dtype=np.int32)
        r4, r5 = make_borg_strata(dur, is_dyn)
        info = write_gbin(
            os.path.join(out_dir, f"{wid}.gbin"),
            grp,
            sub["s"].to_numpy(dtype=np.int32),
            sub["e"].to_numpy(dtype=np.int32),
            sub["w"].to_numpy(dtype=np.int64),
            r4, r5,
        )
        info.update({
            "description": desc,
            "domain": "GOOGLE_BORG_2011",
            "shard": "part-00000" if split == "dev" else "part-00100",
            "t_min_us": t0,
            "t_max_us": t1,
            "weight_unit": "peak_cpu_bps",
            "time_unit": "seconds",
        })
        meta[wid] = info
        print(f"  [{split.upper()} {wid}] rows={info['total_rows']:,} groups={info['num_groups']:,}")

    manifest_path = os.path.join(out_dir, "borg_manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump({
            "split": split,
            "source_usage_file": os.path.basename(upath),
            "source_usage_sha256": sha256_file(upath),
            "source_machine_events_sha256": sha256_file(mpath),
            "t_min_us": t0,
            "t_max_us": t1,
            "workloads": meta,
        }, f, indent=2)
        f.write("\n")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--split", choices=["dev", "frozen", "both"], default="both")
    ap.add_argument("--root", default=DEFAULT_V3_ROOT)
    args = ap.parse_args()
    root = os.path.abspath(args.root)
    if args.split in ("dev", "both"):
        prepare_split("dev", root)
    if args.split in ("frozen", "both"):
        prepare_split("frozen", root)


if __name__ == "__main__":
    main()
