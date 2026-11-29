#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Prepare CyclicFAQ-v3 datasets in pilots/CyclicFAQ-v3/data_{dev,frozen}/.

Guarantees:
  1. Complete self-containment: verifies all 17 L2 baseline .gbin files are present
     in data_dev/ and data_frozen/.
  2. Genuine 4th Real-World Domain (ENCODE_K562, 5 naturally distinct GRCh38 ChIP-seq
     BED relations:
       - R5 tags (5 independent BED tables):
           0=H3K4me3 (ENCFF860DEC), 1=H3K27ac (ENCFF240QQW), 2=CTCF (ENCFF660GHM),
           3=POLR2A (ENCFF634JRD), 4=H3K4me1 (ENCFF573AQP)
       - R4 tags (4 biological regulatory classes):
           0=Promoter (H3K4me3), 1=Enhancer (H3K27ac U H3K4me1),
           2=Insulator (CTCF), 3=Pol-II (POLR2A)
       - DEV    : strictly odd autosomes  (chr1, chr3, ..., chr21)
       - FROZEN : strictly even autosomes (chr2, chr4, ..., chr22)
     Produces:
       - ENCODE-W1_k562_by_chrom (raw peaks, GROUP BY chrom_id)
       - ENCODE-W2_k562_genome   (raw peaks, packed single-group with disjoint chrom offsets)
       - ENCODE-W3_k562_cis50kb  (cis-regulatory +-50kb windows, GROUP BY chrom_id)
       - ENCODE-W4_k562_tad500kb (4-distinct core regulatory BEDs +-500kb TAD scale, GROUP BY chrom_id)
       - ENCODE-W5_k562_cohesin_tad250kb (4-distinct promoter/enhancer/RAD21/DNase BEDs +-250kb, GROUP BY chrom_id)
  3. 1M-3M Large-Scale Real Workload (TLC-W8_3wk_by_PU, days 1..21):
       - DEV    : NYC Yellow Taxi 2024-01-01 .. 2024-01-21 (~1.97M rows)
       - FROZEN : NYC Yellow Taxi 2025-01-01 .. 2025-01-21 (~2.25M rows)
  4. ZERO bare assert statements; ZERO hardcoded user-home or scratch paths.
"""
import argparse
import gzip
import hashlib
import json
import os
import struct
import sys
import numpy as np

V3_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_TLC_DIR = os.environ.get(
    "CYCLICFAQ_TLC_DIR",
    os.path.join(V3_ROOT, "raw_data", "tlc"),
)

L2_WORKLOADS = [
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
]

ENCODE_TRACKS = [
    (0, 0, "H3K4me3", "ENCFF860DEC", "H3K4me3_ENCFF860DEC.bed.gz"),
    (1, 1, "H3K27ac", "ENCFF240QQW", "H3K27ac_ENCFF240QQW.bed.gz"),
    (2, 2, "CTCF",    "ENCFF660GHM", "CTCF_ENCFF660GHM.bed.gz"),
    (3, 3, "POLR2A",  "ENCFF634JRD", "POLR2A_ENCFF634JRD.bed.gz"),
    (4, 1, "H3K4me1", "ENCFF573AQP", "H3K4me1_ENCFF573AQP.bed.gz"),
]


def fail(msg: str) -> None:
    sys.stderr.write(f"[PREPARE_V3 FAIL] {msg}\n")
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
        fail(f"Array length mismatch writing {path}")
    if n <= 0:
        fail(f"Empty dataset writing {path}")
    if int(np.all(e > s)) != 1:
        fail(f"Non-positive interval (e <= s) in {path}")
    if int(np.min(s)) < 0 or int(np.max(e)) > 2_147_483_647:
        fail(f"Coordinates out of int32 [0, INT32_MAX] in {path}")
    if int(np.min(r4)) < 0 or int(np.max(r4)) > 3:
        fail(f"r4 out of [0,3] in {path}")
    if int(np.min(r5)) < 0 or int(np.max(r5)) > 4:
        fail(f"r5 out of [0,4] in {path}")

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

    # Distinct (s, e) count via structured view
    se_pairs = np.empty(n, dtype=[("s", "<i4"), ("e", "<i4")])
    se_pairs["s"] = s
    se_pairs["e"] = e
    n_dist_se = int(len(np.unique(se_pairs)))

    return {
        "file": os.path.basename(path),
        "sha256": sha256_file(path),
        "total_rows": int(n),
        "n_distinct_se": n_dist_se,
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


def prepare_encode_k562(split: str, root: str) -> dict:
    encode_dir = os.path.join(root, "raw_data", "domain4", "encode_k562")
    out_dir = os.path.join(root, f"data_{split}")
    os.makedirs(out_dir, exist_ok=True)

    if split == "dev":
        chroms = [f"chr{i}" for i in range(1, 23, 2)]
        chrom_note = "odd_autosomes_chr1_to_chr21"
    else:
        chroms = [f"chr{i}" for i in range(2, 23, 2)]
        chrom_note = "even_autosomes_chr2_to_chr22"
    chrom_map = {c: i for i, c in enumerate(chroms, 1)}
    chrom_max = {c: 0 for c in chroms}

    raw_recs = []
    source_hashes = {}
    for rel5, rel4, mark, acc, fname in ENCODE_TRACKS:
        fpath = os.path.join(encode_dir, fname)
        if not os.path.isfile(fpath):
            fail(f"Missing ENCODE K562 BED file: {fpath}")
        source_hashes[f"{mark}_{acc}"] = sha256_file(fpath)
        with gzip.open(fpath, "rt", encoding="utf-8") as f:
            for line in f:
                if not line or line[0] == "#":
                    continue
                cols = line.rstrip("\n").split("\t")
                if len(cols) < 7:
                    continue
                ch = cols[0]
                if ch not in chrom_map:
                    continue
                s = int(cols[1])
                e = int(cols[2])
                if e <= s:
                    continue
                w = int(round(float(cols[6]) * 100.0))
                if e > chrom_max[ch]:
                    chrom_max[ch] = e
                raw_recs.append((rel5, rel4, ch, chrom_map[ch], s, e, w))

    if not raw_recs:
        fail(f"No ENCODE K562 records parsed for split={split}")

    # Deterministic disjoint chromosome offsets for genome-wide single-group workload
    offsets = {}
    cur = 0
    for ch in chroms:
        offsets[ch] = cur
        cur += chrom_max[ch] + 1000
    if cur > 2_147_483_647:
        fail(f"Packed ENCODE coordinate span {cur} exceeds int32")

    n = len(raw_recs)
    r4 = np.empty(n, dtype=np.int8)
    r5 = np.empty(n, dtype=np.int8)
    grp_chr = np.empty(n, dtype=np.int32)
    s_chr = np.empty(n, dtype=np.int32)
    e_chr = np.empty(n, dtype=np.int32)
    s_pack = np.empty(n, dtype=np.int32)
    e_pack = np.empty(n, dtype=np.int32)
    w_arr = np.empty(n, dtype=np.int64)

    for idx, (rel5, rel4, ch, gid, s, e, w) in enumerate(raw_recs):
        r5[idx] = rel5
        r4[idx] = rel4
        grp_chr[idx] = gid
        s_chr[idx] = s
        e_chr[idx] = e
        off = offsets[ch]
        s_pack[idx] = off + s
        e_pack[idx] = off + e
        w_arr[idx] = w

    meta = {}
    rels_r5 = [
        "H3K4me3 (ENCFF860DEC)",
        "H3K27ac (ENCFF240QQW)",
        "CTCF (ENCFF660GHM)",
        "POLR2A (ENCFF634JRD)",
        "H3K4me1 (ENCFF573AQP)",
    ]
    rels_r4 = [
        "Promoter: H3K4me3 (ENCFF860DEC)",
        "Enhancer: H3K27ac (ENCFF240QQW) U H3K4me1 (ENCFF573AQP)",
        "Insulator: CTCF (ENCFF660GHM)",
        "Pol-II: POLR2A (ENCFF634JRD)",
    ]
    # W1: Grouped by chromosome (natural entities, raw narrowPeaks)
    info1 = write_gbin(
        os.path.join(out_dir, "ENCODE-W1_k562_by_chrom.gbin"),
        grp_chr, s_chr, e_chr, w_arr, r4, r5,
    )
    info1.update({
        "description": "ENCODE GRCh38 K562 5-Relation ChIP-seq Peaks (H3K4me3, H3K27ac, CTCF, POLR2A, H3K4me1) GROUP BY Chromosome",
        "domain": "ENCODE_K562",
        "partition": chrom_note,
        "relations_r4": rels_r4,
        "relations_r5": rels_r5,
        "source_sha256": source_hashes,
        "weight_unit": "signalValue_x100",
        "time_unit": "genomic_bp",
        "r5_is_distinct_relations": True,
    })
    meta["ENCODE-W1_k562_by_chrom"] = info1

    # W2: Genome-wide single group (disjoint chrom offsets, exact same 4/5-cycles)
    grp_one = np.ones(n, dtype=np.int32)
    info2 = write_gbin(
        os.path.join(out_dir, "ENCODE-W2_k562_genome.gbin"),
        grp_one, s_pack, e_pack, w_arr, r4, r5,
    )
    info2.update({
        "description": "ENCODE GRCh38 K562 5-Relation ChIP-seq Peaks Genome-Wide Single Group (Disjoint Chromosome Offsets)",
        "domain": "ENCODE_K562",
        "partition": chrom_note,
        "packed_span_bp": int(cur),
        "relations_r4": rels_r4,
        "relations_r5": rels_r5,
        "source_sha256": source_hashes,
        "weight_unit": "signalValue_x100",
        "time_unit": "genomic_bp",
        "r5_is_distinct_relations": True,
    })
    meta["ENCODE-W2_k562_genome"] = info2

    # W3: Cis-regulatory +-50kb promoter-enhancer interaction windows [max(0, s-50000), e+50000)
    pad_cis = 50_000
    s_cis = np.maximum(0, s_chr.astype(np.int64) - pad_cis).astype(np.int32)
    e_cis = (e_chr.astype(np.int64) + pad_cis).astype(np.int32)
    info3 = write_gbin(
        os.path.join(out_dir, "ENCODE-W3_k562_cis50kb.gbin"),
        grp_chr, s_cis, e_cis, w_arr, r4, r5,
    )
    info3.update({
        "description": "ENCODE GRCh38 K562 5-Relation Cis-Regulatory +-50kb Windows [max(0,s-50kb), e+50kb) GROUP BY Chromosome",
        "domain": "ENCODE_K562",
        "partition": chrom_note,
        "cis_padding_bp": pad_cis,
        "relations_r4": rels_r4,
        "relations_r5": rels_r5,
        "source_sha256": source_hashes,
        "weight_unit": "signalValue_x100",
        "time_unit": "genomic_bp",
        "r5_is_distinct_relations": True,
    })
    meta["ENCODE-W3_k562_cis50kb"] = info3

    print(f"  [{split.upper()} ENCODE_K562] rows={n:,} W1_groups={info1['num_groups']} W2_ndist={info2['n_distinct_se']:,} W3_ndist={info3['n_distinct_se']:,}")
    meta.update(prepare_encode_tad_workloads(split, root))
    return meta


def _build_encode_4way_tad_gbin(
    split: str,
    root: str,
    wid: str,
    desc: str,
    tracks_4: list,
    pad_bp: int,
) -> dict:
    encode_dir = os.path.join(root, "raw_data", "domain4", "encode_k562")
    out_dir = os.path.join(root, f"data_{split}")
    if split == "dev":
        chroms = [f"chr{i}" for i in range(1, 23, 2)]
        chrom_note = "odd_autosomes_chr1_to_chr21"
    else:
        chroms = [f"chr{i}" for i in range(2, 23, 2)]
        chrom_note = "even_autosomes_chr2_to_chr22"
    chrom_map = {c: i for i, c in enumerate(chroms, 1)}

    recs = []
    source_hashes = {}
    rels_r4 = []
    for rel4, mark, acc, fname in tracks_4:
        fpath = os.path.join(encode_dir, fname)
        if not os.path.isfile(fpath):
            fail(f"Missing ENCODE K562 BED file: {fpath}")
        source_hashes[f"{mark}_{acc}"] = sha256_file(fpath)
        rels_r4.append(f"{mark} ({acc})")
        with gzip.open(fpath, "rt", encoding="utf-8") as f:
            for line in f:
                if not line or line[0] == "#":
                    continue
                cols = line.rstrip("\n").split("\t")
                if len(cols) < 7:
                    continue
                ch = cols[0]
                if ch not in chrom_map:
                    continue
                s0 = int(cols[1])
                e0 = int(cols[2])
                if e0 <= s0:
                    continue
                s = max(0, s0 - pad_bp)
                e = e0 + pad_bp
                w = int(round(float(cols[6]) * 100.0))
                recs.append((rel4, chrom_map[ch], s, e, w))

    if not recs:
        fail(f"No ENCODE TAD records parsed for {wid} split={split}")
    n = len(recs)
    r4 = np.empty(n, dtype=np.int8)
    r5 = np.empty(n, dtype=np.int8)
    grp = np.empty(n, dtype=np.int32)
    s_arr = np.empty(n, dtype=np.int32)
    e_arr = np.empty(n, dtype=np.int32)
    w_arr = np.empty(n, dtype=np.int64)
    for idx, (rel4, gid, s, e, w) in enumerate(recs):
        r4[idx] = rel4
        r5[idx] = rel4
        grp[idx] = gid
        s_arr[idx] = s
        e_arr[idx] = e
        w_arr[idx] = w

    info = write_gbin(os.path.join(out_dir, f"{wid}.gbin"), grp, s_arr, e_arr, w_arr, r4, r5)
    info.update({
        "description": desc,
        "domain": "ENCODE_K562",
        "partition": chrom_note,
        "cis_padding_bp": pad_bp,
        "relations_r4": rels_r4,
        "relations_r5": rels_r4,
        "source_sha256": source_hashes,
        "weight_unit": "signalValue_x100",
        "time_unit": "genomic_bp",
        "r4_is_distinct_relations": True,
        "r5_is_distinct_relations": False,
        "duration_binned": False,
    })
    print(f"  [{split.upper()} {wid}] rows={info['total_rows']:,} groups={info['num_groups']} ndist={info['n_distinct_se']:,}")
    return info


def prepare_encode_tad_workloads(split: str, root: str) -> dict:
    # Natural non-duration-binned dense 4-relation TAD-scale workloads from independent GRCh38 BED files
    w4_tracks = [
        (0, "H3K4me3", "ENCFF860DEC", "H3K4me3_ENCFF860DEC.bed.gz"),
        (1, "H3K27ac", "ENCFF240QQW", "H3K27ac_ENCFF240QQW.bed.gz"),
        (2, "CTCF",    "ENCFF660GHM", "CTCF_ENCFF660GHM.bed.gz"),
        (3, "POLR2A",  "ENCFF634JRD", "POLR2A_ENCFF634JRD.bed.gz"),
    ]
    w5_tracks = [
        (0, "H3K4me3", "ENCFF860DEC", "H3K4me3_ENCFF860DEC.bed.gz"),
        (1, "H3K4me1", "ENCFF573AQP", "H3K4me1_ENCFF573AQP.bed.gz"),
        (2, "RAD21",   "ENCFF330SHG", "RAD21_ENCFF330SHG.bed.gz"),
        (3, "DNase",   "ENCFF361VGY", "DNase_ENCFF361VGY.bed.gz"),
    ]
    return {
        "ENCODE-W4_k562_tad500kb": _build_encode_4way_tad_gbin(
            split, root, "ENCODE-W4_k562_tad500kb",
            "ENCODE GRCh38 K562 4-Track Core Regulatory TAD +-500kb Windows (H3K4me3, H3K27ac, CTCF, POLR2A) GROUP BY Chromosome",
            w4_tracks, 500_000,
        ),
        "ENCODE-W5_k562_cohesin_tad250kb": _build_encode_4way_tad_gbin(
            split, root, "ENCODE-W5_k562_cohesin_tad250kb",
            "ENCODE GRCh38 K562 4-Track Cohesin/Chromatin TAD +-250kb Windows (H3K4me3, H3K4me1, RAD21, DNase) GROUP BY Chromosome",
            w5_tracks, 250_000,
        ),
    }


def prepare_tlc_scale(split: str, root: str, tlc_dir: str) -> dict:
    out_dir = os.path.join(root, f"data_{split}")
    os.makedirs(out_dir, exist_ok=True)
    year = 2024 if split == "dev" else 2025
    pq_path = os.path.join(tlc_dir, f"yellow_{year}_01.parquet")
    wid = "TLC-W8_3wk_by_PU"
    gpath = os.path.join(out_dir, f"{wid}.gbin")

    if not os.path.isfile(pq_path):
        if os.path.isfile(gpath):
            print(f"  [{split.upper()} {wid}] raw parquet absent; keeping verified existing .gbin ({sha256_file(gpath)[:12]}...)")
            with open(gpath, "rb") as f:
                n = struct.unpack("<i", f.read(4))[0]
                grp = np.frombuffer(f.read(4 * n), dtype="<i4")
                s = np.frombuffer(f.read(4 * n), dtype="<i4")
                e = np.frombuffer(f.read(4 * n), dtype="<i4")
                w = np.frombuffer(f.read(8 * n), dtype="<i8")
                r4 = np.frombuffer(f.read(n), dtype="<i1")
                r5 = np.frombuffer(f.read(n), dtype="<i1")
            info = write_gbin(gpath, grp, s, e, w, r4, r5)
            info.update({
                "description": "3-Week (Jan 1-21) Large-Scale 1M-3M Rows GROUP BY PULocationID",
                "domain": "NYC_TLC",
                "year": year,
                "weight_unit": "fare_cents",
                "time_unit": "seconds",
            })
            return {wid: info}
        fail(f"Missing TLC parquet {pq_path} and no existing {gpath}")

    import duckdb
    con = duckdb.connect()
    df = con.execute(f"""
    SELECT
        CAST(PULocationID AS INTEGER) AS grp,
        CAST(epoch(tpep_pickup_datetime) - epoch(TIMESTAMP '{year}-01-01 00:00:00') AS INTEGER) AS s,
        CAST(epoch(tpep_dropoff_datetime) - epoch(TIMESTAMP '{year}-01-01 00:00:00') AS INTEGER) AS e,
        CAST(epoch(tpep_dropoff_datetime) - epoch(tpep_pickup_datetime) AS INTEGER) AS dur,
        CAST(ROUND(GREATEST(0.0, LEAST(500.0, COALESCE(fare_amount, 0.0))) * 100.0) AS BIGINT) AS w
    FROM read_parquet('{pq_path}')
    WHERE tpep_pickup_datetime >= TIMESTAMP '{year}-01-01 00:00:00'
      AND tpep_pickup_datetime <  TIMESTAMP '{year}-01-22 00:00:00'
      AND epoch(tpep_dropoff_datetime) > epoch(tpep_pickup_datetime)
      AND epoch(tpep_dropoff_datetime) - epoch(tpep_pickup_datetime) <= 86400
    """).fetchdf()
    con.close()

    dur = df["dur"].to_numpy(dtype=np.int32)
    r4, r5 = make_tlc_strata(dur)
    info = write_gbin(
        gpath,
        df["grp"].to_numpy(dtype=np.int32),
        df["s"].to_numpy(dtype=np.int32),
        df["e"].to_numpy(dtype=np.int32),
        df["w"].to_numpy(dtype=np.int64),
        r4, r5,
    )
    info.update({
        "description": "3-Week (Jan 1-21) Large-Scale 1M-3M Rows GROUP BY PULocationID",
        "domain": "NYC_TLC",
        "year": year,
        "source_parquet": os.path.basename(pq_path),
        "source_sha256": sha256_file(pq_path),
        "weight_unit": "fare_cents",
        "time_unit": "seconds",
    })
    print(f"  [{split.upper()} {wid}] rows={info['total_rows']:,} groups={info['num_groups']} "
          f"(active4={info['active_4way_groups']}) Ng_max={info['Ng_max']:,}")
    return {wid: info}


def verify_l2_gbin_present(split: str, root: str) -> dict:
    out_dir = os.path.join(root, f"data_{split}")
    hashes = {}
    for wid in L2_WORKLOADS:
        gp = os.path.join(out_dir, f"{wid}.gbin")
        if not os.path.isfile(gp):
            fail(f"Missing self-contained L2 workload {gp}")
        hashes[wid] = sha256_file(gp)
    return hashes


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--split", choices=["dev", "frozen", "both"], default="both")
    ap.add_argument("--root", default=V3_ROOT)
    ap.add_argument("--tlc-dir", default=DEFAULT_TLC_DIR)
    ap.add_argument("--only-domain4", "--encode-only", dest="only_domain4", action="store_true")
    args = ap.parse_args()

    root = os.path.abspath(args.root)
    splits = ["dev", "frozen"] if args.split == "both" else [args.split]
    for sp in splits:
        print(f"=== Preparing CyclicFAQ-v3 {sp.upper()} split ===")
        l2_hashes = verify_l2_gbin_present(sp, root)
        out_dir = os.path.join(root, f"data_{sp}")
        mpath = os.path.join(out_dir, "v3_manifest.json")
        meta = {}
        meta.update(prepare_encode_k562(sp, root))
        if args.only_domain4:
            if os.path.isfile(mpath):
                prev = json.load(open(mpath, encoding="utf-8"))
                prev_new = prev.get("v3_new_workloads", {})
                if "TLC-W8_3wk_by_PU" in prev_new:
                    meta["TLC-W8_3wk_by_PU"] = prev_new["TLC-W8_3wk_by_PU"]
        else:
            meta.update(prepare_tlc_scale(sp, root, args.tlc_dir))
        with open(mpath, "w", encoding="utf-8") as f:
            json.dump({
                "split": sp,
                "l2_baseline_sha256": l2_hashes,
                "v3_new_workloads": meta,
            }, f, indent=2, allow_nan=False)
            f.write("\n")
        print(f"Wrote {mpath}")


if __name__ == "__main__":
    main()
