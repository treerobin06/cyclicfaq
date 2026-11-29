#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Prepare NYC TLC and US BTS grouped interval .gbin datasets for CyclicFAQ-v3.

Strict DEV / FROZEN split isolation:
  --split dev    : reads ONLY NYC TLC 2024-01 and BTS 2022-07 -> data_dev/
  --split frozen : reads ONLY NYC TLC 2025-01 and BTS 2023-07 -> data_frozen/

Requires raw NYC TLC Parquet and BTS ZIP archives configured via --tlc-dir /
--bts-dir (or CYCLICFAQ_TLC_DIR / CYCLICFAQ_BTS_DIR environment variables).
"""
import argparse
import json
import os
import struct
import sys
import zipfile
import duckdb
import numpy as np
import pandas as pd

V3_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_TLC_DIR = os.environ.get("CYCLICFAQ_TLC_DIR", os.path.join(V3_ROOT, "raw_data", "tlc"))
DEFAULT_BTS_DIR = os.environ.get("CYCLICFAQ_BTS_DIR", os.path.join(V3_ROOT, "raw_data", "bts"))


def fail(msg: str) -> None:
    sys.stderr.write(f"[PREPARE_TLC_BTS FAIL] {msg}\n")
    sys.exit(1)


def write_gbin(path: str, grp: np.ndarray, s: np.ndarray, e: np.ndarray,
               w: np.ndarray, r4: np.ndarray, r5: np.ndarray) -> dict:
    n = len(grp)
    if not (len(s) == n and len(e) == n and len(w) == n and len(r4) == n and len(r5) == n):
        fail(f"Array length mismatch writing {path}")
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


def make_tlc_strata(dur: np.ndarray):
    r4 = np.where(dur < 480, 0, np.where(dur < 900, 1, np.where(dur < 1500, 2, 3))).astype(np.int8)
    r5 = np.where(dur < 360, 0, np.where(dur < 600, 1, np.where(dur < 900, 2, np.where(dur < 1350, 3, 4)))).astype(np.int8)
    return r4, r5


def make_bts_strata(dur: np.ndarray):
    r4 = np.where(dur < 90, 0, np.where(dur < 140, 1, np.where(dur < 210, 2, 3))).astype(np.int8)
    r5 = np.where(dur < 75, 0, np.where(dur < 110, 1, np.where(dur < 150, 2, np.where(dur < 210, 3, 4)))).astype(np.int8)
    return r4, r5


def prepare_tlc(year: int, out_dir: str, tlc_dir: str) -> dict:
    pq_path = os.path.join(tlc_dir, f"yellow_{year}_01.parquet")
    if not os.path.isfile(pq_path):
        fail(f"Missing TLC parquet: {pq_path}")
    con = duckdb.connect()
    con.execute(f"""
    CREATE TABLE tlc AS
    SELECT
        CAST(epoch(tpep_pickup_datetime) - epoch(TIMESTAMP '{year}-01-01 00:00:00') AS INTEGER) AS s,
        CAST(epoch(tpep_dropoff_datetime) - epoch(TIMESTAMP '{year}-01-01 00:00:00') AS INTEGER) AS e,
        CAST(epoch(tpep_dropoff_datetime) - epoch(tpep_pickup_datetime) AS INTEGER) AS dur,
        CAST(EXTRACT(DAY FROM tpep_pickup_datetime) AS INTEGER) AS dom,
        CAST(EXTRACT(HOUR FROM tpep_pickup_datetime) AS INTEGER) AS hr,
        CAST(PULocationID AS INTEGER) AS pu,
        CAST(DOLocationID AS INTEGER) AS do_loc,
        CAST(ROUND(GREATEST(0.0, LEAST(500.0, COALESCE(fare_amount, 0.0))) * 100.0) AS BIGINT) AS fare_cents
    FROM read_parquet('{pq_path}')
    WHERE tpep_pickup_datetime >= TIMESTAMP '{year}-01-01 00:00:00'
      AND tpep_pickup_datetime <  TIMESTAMP '{year}-02-01 00:00:00'
      AND epoch(tpep_dropoff_datetime) > epoch(tpep_pickup_datetime)
      AND epoch(tpep_dropoff_datetime) - epoch(tpep_pickup_datetime) <= 86400
    """)

    workloads = [
        ("TLC-W1_1d_by_PU", "1-Day (Jan 17) GROUP BY PULocationID",
         "SELECT pu AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE dom = 17"),
        ("TLC-W2_1d_peak_by_PU", "1-Day Peak 17-20h GROUP BY PULocationID",
         "SELECT pu AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE dom = 17 AND hr BETWEEN 17 AND 19"),
        ("TLC-W3_1d_by_PU_DO", "1-Day (Jan 17) GROUP BY (PULocationID, DOLocationID)",
         "SELECT (pu * 1000 + do_loc) AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE dom = 17"),
        ("TLC-W4_1d_peak_citywide", "1-Day Peak 17-20h Citywide (No Zone Group)",
         "SELECT 1 AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE dom = 17 AND hr BETWEEN 17 AND 19"),
        ("TLC-W5_1mo_airport_by_day", "1-Month Airport Filter (JFK/LGA/EWR) GROUP BY Date",
         "SELECT dom AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE pu IN (132, 138, 1)"),
        ("TLC-W6_7d_by_PU", "7-Day (Jan 15-21) GROUP BY PULocationID",
         "SELECT pu AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE dom BETWEEN 15 AND 21"),
        ("TLC-W7_1d_citywide", "1-Day (Jan 17) Citywide (No Group)",
         "SELECT 1 AS grp, s, e, dur, fare_cents AS w FROM tlc WHERE dom = 17"),
    ]

    meta = {}
    for wid, desc, sql in workloads:
        df = con.execute(sql).fetchdf()
        dur = df["dur"].to_numpy(dtype=np.int32)
        r4, r5 = make_tlc_strata(dur)
        info = write_gbin(
            os.path.join(out_dir, f"{wid}.gbin"),
            df["grp"].to_numpy(dtype=np.int32),
            df["s"].to_numpy(dtype=np.int32),
            df["e"].to_numpy(dtype=np.int32),
            df["w"].to_numpy(dtype=np.int64),
            r4, r5,
        )
        info.update({
            "description": desc,
            "domain": "NYC_TLC",
            "year": year,
            "weight_unit": "fare_cents",
            "time_unit": "seconds",
        })
        meta[wid] = info
        print(f"  [{wid}] rows={info['total_rows']:,} groups={info['num_groups']} (active4={info['active_4way_groups']})")
    con.close()
    return meta


def prepare_bts(year: int, out_dir: str, bts_dir: str) -> dict:
    zip_path = os.path.join(bts_dir, f"bts_{year}_07.zip")
    if not os.path.isfile(zip_path):
        fail(f"Missing BTS zip: {zip_path}")
    with zipfile.ZipFile(zip_path) as z:
        csv_name = [n for n in z.namelist() if n.endswith(".csv")][0]
        with z.open(csv_name) as f:
            df = pd.read_csv(
                f,
                usecols=[
                    "DayofMonth", "Reporting_Airline", "Origin",
                    "DepTime", "ArrTime", "DepDelayMinutes", "Cancelled", "Diverted"
                ],
                low_memory=False,
            )
    df = df[(df["Cancelled"] == 0) & (df["Diverted"] == 0)].dropna(subset=["DepTime", "ArrTime"]).copy()
    dep_v = df["DepTime"].astype(int).to_numpy()
    arr_v = df["ArrTime"].astype(int).to_numpy()
    dep_m = (dep_v // 100) * 60 + (dep_v % 100)
    arr_m = (arr_v // 100) * 60 + (arr_v % 100)
    dom = df["DayofMonth"].astype(int).to_numpy()
    s = (dom - 1) * 1440 + dep_m
    e = (dom - 1) * 1440 + arr_m
    e = np.where(e <= s, e + 1440, e)
    dur = e - s
    valid = (dur > 0) & (dur <= 1200)
    df = df.iloc[valid].copy()
    df["s"] = s[valid].astype(np.int32)
    df["e"] = e[valid].astype(np.int32)
    df["dur"] = dur[valid].astype(np.int32)
    df["dom"] = dom[valid].astype(np.int32)
    delay = df["DepDelayMinutes"].fillna(0.0).to_numpy(dtype=np.float64)
    df["w"] = np.clip(np.rint(delay), 0, 2000).astype(np.int64)

    carriers = sorted(df["Reporting_Airline"].astype(str).unique())
    origins = sorted(df["Origin"].astype(str).unique())
    c_map = {c: i + 1 for i, c in enumerate(carriers)}
    o_map = {o: i + 1 for i, o in enumerate(origins)}
    df["cid"] = df["Reporting_Airline"].astype(str).map(c_map).astype(np.int32)
    df["oid"] = df["Origin"].astype(str).map(o_map).astype(np.int32)

    workloads = [
        ("BTS-W1_1d_by_carrier", "1-Day (Jul 7) GROUP BY Reporting_Airline",
         df[df["dom"] == 7], "cid"),
        ("BTS-W2_7d_by_carrier", "7-Day (Jul 1-7) GROUP BY Reporting_Airline",
         df[df["dom"] <= 7], "cid"),
        ("BTS-W3_7d_by_origin", "7-Day (Jul 1-7) GROUP BY Origin",
         df[df["dom"] <= 7], "oid"),
        ("BTS-W4_7d_by_carrier_origin", "7-Day (Jul 1-7) GROUP BY (Reporting_Airline, Origin)",
         df[df["dom"] <= 7], "c_o"),
        ("BTS-W5_1mo_delayed15_by_carrier", "1-Month Delayed>=15m Filter GROUP BY Reporting_Airline",
         df[df["w"] >= 15], "cid"),
        ("BTS-W6_1mo_delayed15_citywide", "1-Month Delayed>=15m Filter Citywide (No Group)",
         df[df["w"] >= 15], "one"),
    ]

    meta = {}
    for wid, desc, sub, gcol in workloads:
        if gcol == "c_o":
            grp = sub["cid"].to_numpy(dtype=np.int32) * 10000 + sub["oid"].to_numpy(dtype=np.int32)
        elif gcol == "one":
            grp = np.ones(len(sub), dtype=np.int32)
        else:
            grp = sub[gcol].to_numpy(dtype=np.int32)
        dur_sub = sub["dur"].to_numpy(dtype=np.int32)
        r4, r5 = make_bts_strata(dur_sub)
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
            "domain": "US_BTS",
            "year": year,
            "weight_unit": "dep_delay_minutes",
            "time_unit": "minutes",
        })
        meta[wid] = info
        print(f"  [{wid}] rows={info['total_rows']:,} groups={info['num_groups']} (active4={info['active_4way_groups']})")
    return meta


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--split", choices=["dev", "frozen", "both"], default="both")
    ap.add_argument("--root", default=V3_ROOT)
    ap.add_argument("--tlc-dir", default=DEFAULT_TLC_DIR)
    ap.add_argument("--bts-dir", default=DEFAULT_BTS_DIR)
    args = ap.parse_args()

    splits = ["dev", "frozen"] if args.split == "both" else [args.split]
    for sp in splits:
        out_dir = os.path.join(os.path.abspath(args.root), f"data_{sp}")
        os.makedirs(out_dir, exist_ok=True)
        tlc_year = 2024 if sp == "dev" else 2025
        bts_year = 2022 if sp == "dev" else 2023
        print(f"=== Preparing {sp.upper()} TLC ({tlc_year}-01) + BTS ({bts_year}-07) ===")
        meta = {}
        meta.update(prepare_tlc(tlc_year, out_dir, args.tlc_dir))
        meta.update(prepare_bts(bts_year, out_dir, args.bts_dir))
        manifest_path = os.path.join(out_dir, "tlc_bts_manifest.json")
        with open(manifest_path, "w", encoding="utf-8") as f:
            json.dump({"split": sp, "tlc_year": tlc_year, "bts_year": bts_year, "workloads": meta}, f, indent=2)
            f.write("\n")


if __name__ == "__main__":
    main()
