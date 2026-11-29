#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""E-Add4 (Part 5): Extract Real ENCODE_K562 Non-Helly 4-Marker Regulatory Cascade Witnesses.

Joins exact CyclicFAQ-v3 non-Helly C4 witnesses (H3K4me3 - [H3K27ac|H3K4me1] - CTCF - POLR2A)
from ENCODE-W1_k562_by_chrom.gbin back to raw GRCh38 narrowPeak .bed.gz coordinates,
signalValue, pValue, qValue, summit offsets, pairwise cycle edge overlaps, and Helly gap.

Zero bare assert statements; zero hardcoded user-home paths; finite JSON only.
"""
import argparse
import gzip
import json
import os
import subprocess
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
ADDON_ROOT = os.path.dirname(SCRIPT_DIR)
V3_ROOT = os.path.dirname(ADDON_ROOT)

ENCODE_TRACKS = [
    (0, 0, "H3K4me3", "ENCFF860DEC", "H3K4me3_ENCFF860DEC.bed.gz"),
    (1, 1, "H3K27ac", "ENCFF240QQW", "H3K27ac_ENCFF240QQW.bed.gz"),
    (2, 2, "CTCF",    "ENCFF660GHM", "CTCF_ENCFF660GHM.bed.gz"),
    (3, 3, "POLR2A",  "ENCFF634JRD", "POLR2A_ENCFF634JRD.bed.gz"),
    (4, 1, "H3K4me1", "ENCFF573AQP", "H3K4me1_ENCFF573AQP.bed.gz"),
]


def fail(msg: str) -> None:
    sys.stderr.write(f"[ENCODE BIO FAIL] {msg}\n")
    sys.exit(1)


def load_encode_bed_index(split: str, v3_root: str) -> tuple[dict, list]:
    encode_dir = os.path.join(v3_root, "raw_data", "domain4", "encode_k562")
    if split == "dev":
        chroms = [f"chr{i}" for i in range(1, 23, 2)]
    elif split == "frozen":
        chroms = [f"chr{i}" for i in range(2, 23, 2)]
    else:
        fail(f"Unknown split: {split}")
    chrom_map = {c: i for i, c in enumerate(chroms, 1)}
    id_to_chrom = {i: c for c, i in chrom_map.items()}

    recs = []
    for rel5, rel4, mark, acc, fname in ENCODE_TRACKS:
        fpath = os.path.join(encode_dir, fname)
        if not os.path.isfile(fpath):
            fail(f"Missing ENCODE BED file: {fpath}")
        with gzip.open(fpath, "rt", encoding="utf-8") as f:
            for line_no, line in enumerate(f, 1):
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
                sig = float(cols[6])
                w = int(round(sig * 100.0))
                recs.append({
                    "rel5": rel5,
                    "rel4": rel4,
                    "mark": mark,
                    "accession": acc,
                    "chrom": ch,
                    "grp_id": chrom_map[ch],
                    "start_bp": s,
                    "end_bp": e,
                    "length_bp": e - s,
                    "peak_name": cols[3] if len(cols) > 3 else ".",
                    "score": int(cols[4]) if len(cols) > 4 else 0,
                    "strand": cols[5] if len(cols) > 5 else ".",
                    "signal_value": sig,
                    "w_int": w,
                    "neg_log10_pval": float(cols[7]) if len(cols) > 7 else -1.0,
                    "neg_log10_qval": float(cols[8]) if len(cols) > 8 else -1.0,
                    "summit_offset_bp": int(cols[9]) if len(cols) > 9 else -1,
                    "bed_line": line_no,
                })
    return id_to_chrom, recs


def extract_split(split: str, addon_bin: str, v3_root: str) -> dict:
    gpath = os.path.join(v3_root, f"data_{split}", "ENCODE-W1_k562_by_chrom.gbin")
    if not os.path.isfile(gpath):
        fail(f"Missing ENCODE gbin: {gpath}")
    tmp_json = os.path.join(ADDON_ROOT, "results", f".tmp_enc_{split}.json")
    os.makedirs(os.path.dirname(tmp_json), exist_ok=True)
    proc = subprocess.run([addon_bin, "encode_witness", gpath, tmp_json], capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        fail(f"addon_bench encode_witness failed on {split}: {proc.stderr.strip()}")
    raw = json.load(open(tmp_json, encoding="utf-8"))
    os.remove(tmp_json)

    id_to_chrom, recs = load_encode_bed_index(split, v3_root)
    enriched = []
    for wit in raw["top_non_helly_witnesses"]:
        gid = int(wit["grp_id"])
        chrom = id_to_chrom.get(gid)
        if chrom is None:
            fail(f"Unknown grp_id {gid} in ENCODE-{split}")
        nodes = []
        for role_idx, iv in enumerate(wit["intervals"]):
            s, e, w, rid = int(iv[0]), int(iv[1]), int(iv[2]), int(iv[3])
            if rid < 0 or rid >= len(recs):
                fail(f"Invalid row_id {rid} in ENCODE-{split}")
            rec = recs[rid]
            if (rec["rel4"] != role_idx or rec["grp_id"] != gid or
                    rec["start_bp"] != s or rec["end_bp"] != e or rec["w_int"] != w):
                fail(f"BED record mismatch for row_id={rid} in ENCODE-{split}: {rec} vs {iv}")
            nodes.append({
                "role_id": role_idx,
                "rel5_id": rec["rel5"],
                "mark": rec["mark"],
                "accession": rec["accession"],
                "chrom": rec["chrom"],
                "start_bp": rec["start_bp"],
                "end_bp": rec["end_bp"],
                "length_bp": rec["length_bp"],
                "summit_abs_bp": (rec["start_bp"] + rec["summit_offset_bp"]) if rec["summit_offset_bp"] >= 0 else None,
                "peak_name": rec["peak_name"],
                "signal_value": rec["signal_value"],
                "w_scaled_x100": rec["w_int"],
                "neg_log10_pval": rec["neg_log10_pval"],
                "neg_log10_qval": rec["neg_log10_qval"],
            })

        edges = []
        for u, v in ((0, 1), (1, 2), (2, 3), (3, 0)):
            ov_s = max(nodes[u]["start_bp"], nodes[v]["start_bp"])
            ov_e = min(nodes[u]["end_bp"], nodes[v]["end_bp"])
            ov_len = ov_e - ov_s
            if ov_len <= 0:
                fail(f"Edge ({u},{v}) does not overlap in witness rank={wit['rank']}")
            edges.append({
                "edge": f"{nodes[u]['mark']}--{nodes[v]['mark']}",
                "overlap_start_bp": ov_s,
                "overlap_end_bp": ov_e,
                "overlap_bp": ov_len,
            })

        mxs = max(n["start_bp"] for n in nodes)
        mne = min(n["end_bp"] for n in nodes)
        if mxs < mne:
            fail(f"Witness rank={wit['rank']} is Helly! mxs={mxs} < mne={mne}")

        enriched.append({
            "rank": wit["rank"],
            "chrom": chrom,
            "total_signal_x100": wit["total_w"],
            "total_signal_sum": round(sum(n["signal_value"] for n in nodes), 5),
            "common_intersection_empty": True,
            "max_start_bp": mxs,
            "min_end_bp": mne,
            "helly_disjoint_gap_bp": mxs - mne,
            "locus_span_bp": max(n["end_bp"] for n in nodes) - min(n["start_bp"] for n in nodes),
            "nodes": nodes,
            "cycle_edges": edges,
        })

    return {
        "split": split,
        "assembly": "GRCh38",
        "cell_line": "K562",
        "total_rows": raw["total_rows"],
        "total_c4": raw["total_c4"],
        "total_k4_helly": raw["total_k4_helly"],
        "total_non_helly_c4": raw["total_non_helly_c4"],
        "non_helly_pct": raw["non_helly_pct"],
        "top_non_helly_witnesses": enriched,
    }


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--addon-bin", default=os.path.join(ADDON_ROOT, "bin", "addon_bench"))
    ap.add_argument("--v3-root", default=V3_ROOT)
    ap.add_argument("--out-json", default=os.path.join(ADDON_ROOT, "results", "e_add4_encode_bio_cases.json"))
    args = ap.parse_args()

    if not os.path.isfile(args.addon_bin):
        fail(f"Missing addon_bench: {args.addon_bin}")

    dev_res = extract_split("dev", args.addon_bin, args.v3_root)
    fz_res = extract_split("frozen", args.addon_bin, args.v3_root)

    for tag, res in (("DEV", dev_res), ("FROZEN", fz_res)):
        top = res["top_non_helly_witnesses"][0]
        print(
            f"[ENCODE {tag:6s}] C4={res['total_c4']} K4_Helly={res['total_k4_helly']} "
            f"NonHelly={res['total_non_helly_c4']} ({res['non_helly_pct']:.2f}%) | "
            f"Top1={top['chrom']}:{min(n['start_bp'] for n in top['nodes'])}-{max(n['end_bp'] for n in top['nodes'])} "
            f"sum_sig={top['total_signal_sum']} gap={top['helly_disjoint_gap_bp']}bp"
        )

    payload = {
        "r5_independent_bed_tracks": [
            {"role": r5, "r4_map": r4, "mark": m, "accession": acc}
            for r5, r4, m, acc, _ in ENCODE_TRACKS
        ],
        "r6_scope_note": (
            "Input .gbin stores 5 genuine independent ENCODE K562 BED tracks in r5 "
            "(H3K4me3, H3K27ac, CTCF, POLR2A, H3K4me1). Any 6-role E-Add3 pattern (r6) "
            "partitions all intervals in the file into full-file duration sextiles (0..5)."
        ),
        "dev": dev_res,
        "frozen": fz_res,
    }
    os.makedirs(os.path.dirname(os.path.abspath(args.out_json)), exist_ok=True)
    tmp_out = args.out_json + ".tmp"
    with open(tmp_out, "w", encoding="utf-8") as f:
        json.dump(payload, f, indent=2, allow_nan=False)
        f.write("\n")
    os.replace(tmp_out, args.out_json)
    print(f"Wrote ENCODE biological witness JSON to {args.out_json}")


if __name__ == "__main__":
    main()
