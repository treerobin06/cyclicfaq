# CyclicFAQ-v3 Programmatic Verification & Benchmark Report

> **Provenance**: Generated 100% deterministically by `scripts/build_deliverables_v3.py` from machine-verified C++ logs, raw JSON payloads, and binary `.gbin` inputs (uniform frozen sources across Platform A & B: `src/engine_v3.hpp` `c85a3449b843...`, `src/bench_v3.cpp` `a88b5903a1e3...`).
> **Hardware Isolation**: Platform A (`Intel(R) Xeon(R) Platinum 8481C`, 16 isolated single-socket NUMA-0 cores) and Platform B (`Dual AMD EPYC 9654`, 0-GPU cpuset) tables and speedups are strictly separated.
> **Dataset Redistribution Scope**: Raw `ENCODE_K562` `.bed.gz` tracks ship in `raw_data/domain4/encode_k562/` (`prepare_v3_datasets.py` reproduces all 6 ENCODE `.gbin` inputs); large external public traces (`Google Borg 2011`, `NYC TLC 2024/2025`, `US DOT BTS 2022/2023`) ship as compact `.gbin` files paired with verified split-disjoint manifests (`borg_manifest.json`, `tlc_bts_manifest.json`, `citywide_manifest.json`, `v3_manifest.json`).

## 1. Theory Verification Summary

- **Upper-Bound Verifier (`verify_upper_v3`)**: `0 / 9265` failures across `9` tags.
- **Lower-Bound & 143/56 Atlas Verifier (`verify_lower_v3`)**: `0 / 4053` failures across `23` tags.

## 2. DEV-Calibrated Hybrid Cost Model Parameters (Platform A Xeon)

- Selected strictly on `data_dev/`: `n_min = 128`, `c_wedge = 1.2000`, `c_opp = 0.6400`, `c_pure = 1.8750`.
- Calibration grid configurations evaluated: `162`.

## 3. Platform A (Xeon) Aggregate C++ Speedup Summary (23 Workloads per Split, 4 Domains)

| Metric (Platform A: Intel(R) Xeon(R) Platinum 8481C, 16 NUMA-0 Cores) | FROZEN (23 Workloads) | DEV (23 Workloads) |
| :--- | :---: | :---: |
| Geomean `Hybrid-v3` vs Best Raw Baseline | **1.62x** | 1.63x |
| Geomean `Hybrid-v3` vs Best `+Gap-Split` Baseline | **1.39x** | 1.39x |
| Geomean `Hybrid-v3` vs Best of All 10 Baselines | **1.36x** (med 1.00x) | 1.36x (med 1.00x) |
| Geomean `Hybrid-v3` vs Strongest Fixed (`OppPair-Rank+GS`) | **1.58x** (16/23 wins, med 1.18x) | 1.64x (16/23 wins) |
| Geomean `Hybrid-v3` vs `FS-Wedge+GS` | **9.48x** (22/23 wins, min 0.98x) | 10.10x (22/23 wins) |
| Dense (13) vs Sparse (10) vs `Best-10` | **1.81x / 0.95x** | 1.84x / 0.92x |
| Excl. Citywide Outliers (`Best-10` / `OppPair-Rank+GS`) | **1.08x / 1.27x** | 1.09x / 1.33x |
| Worst-Case `Hybrid-v3` vs Best of All 10 | **0.69x** (`TLC-W1_1d_by_PU`) | 0.76x (`ENCODE-W3_k562_cis50kb`) |
| Workloads `Hybrid-v3 >= 0.95x` Best All-10 | **12/23** | 12/23 |
| Geomean `Pure-v3` 8T / 16T Parallel Speedup | **2.50x / 2.79x** | 2.55x / 2.81x |
| Geomean `Hybrid-v3` 8T / 16T Parallel Speedup | **2.21x / 2.29x** | 2.22x / 2.31x |

## 4. Platform A (Xeon) Synthetic Scaling Grid (`cpp_v3_synth.json`)

- Grid points: `23` (`N` in `[10000, 50000, 100000, 500000, 1000000, 2000000]`, `d_target` in `[5, 50, 500, 5000]`), 1T baseline `+Gap-Split` clock timeouts: `62`, 1T 60M-edge CSR cap aborts: `8` (across all 1T/8T/16T baseline runs: `112` clock timeouts [`1T=62, 8T=26, 16T=24`], `24` CSR aborts [`8/8/8`]), peak `Hybrid-v3` 1T speedup vs best non-aborted `+Gap-Split` (excluding 60M-edge CSR aborts; zero forged timeout penalty): **24.00x**.

## 5. Platform A (Xeon) Per-Workload FROZEN C++ Results (Programmatic Table)

| Workload | Domain | Rows | Pure 1T (ms) | Hyb 1T (ms) | Hyb 8T (ms) | Hyb 16T (ms) | Best All-10 (ms) | Best-10 / Hyb |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `BORG-W1_dyn_cellwide` | Google_Borg_2011 | 45,693 | 14.73 | 14.51 | 9.12 | 11.04 | 17.79 | 1.23x |
| `BORG-W2_dyn_by_hw_tier` | Google_Borg_2011 | 45,693 | 10.11 | 10.19 | 9.06 | 11.68 | 11.81 | 1.16x |
| `BORG-W3_dyn_by_job` | Google_Borg_2011 | 45,693 | 0.99 | 0.85 | 0.37 | 0.56 | 0.71 | 0.84x |
| `BORG-W4_all_by_machine` | Google_Borg_2011 | 149,891 | 6.60 | 1.99 | 1.00 | 0.73 | 2.54 | 1.27x |
| `BTS-W1_1d_by_carrier` | US_DOT_BTS | 18,929 | 14.96 | 11.70 | 8.31 | 8.12 | 10.17 | 0.87x |
| `BTS-W2_7d_by_carrier` | US_DOT_BTS | 125,996 | 109.62 | 95.29 | 34.03 | 30.92 | 177.91 | 1.87x |
| `BTS-W3_7d_by_origin` | US_DOT_BTS | 125,996 | 70.64 | 42.22 | 13.18 | 11.64 | 36.19 | 0.86x |
| `BTS-W4_7d_by_carrier_origin` | US_DOT_BTS | 125,996 | 35.20 | 14.08 | 5.31 | 4.67 | 11.79 | 0.84x |
| `BTS-W5_1mo_delayed15_by_carrier` | US_DOT_BTS | 167,818 | 146.64 | 131.39 | 73.10 | 63.03 | 302.53 | 2.30x |
| `BTS-W6_1mo_delayed15_citywide` | US_DOT_BTS | 167,818 | 189.16 | 187.58 | 123.41 | 115.87 | 2455.41 | 13.09x |
| `ENCODE-W1_k562_by_chrom` | ENCODE_K562 | 177,556 | 13.14 | 9.02 | 3.80 | 5.61 | 9.26 | 1.03x |
| `ENCODE-W2_k562_genome` | ENCODE_K562 | 177,556 | 15.89 | 12.16 | 15.04 | 16.25 | 12.19 | 1.00x |
| `ENCODE-W3_k562_cis50kb` | ENCODE_K562 | 177,556 | 73.01 | 44.88 | 22.97 | 24.56 | 32.77 | 0.73x |
| `ENCODE-W4_k562_tad500kb` | ENCODE_K562 | 120,358 | 60.99 | 60.68 | 24.95 | 20.90 | 45.56 | 0.75x |
| `ENCODE-W5_k562_cohesin_tad250kb` | ENCODE_K562 | 194,016 | 106.11 | 105.64 | 40.48 | 37.27 | 92.51 | 0.88x |
| `TLC-W1_1d_by_PU` | NYC_TLC | 120,940 | 104.61 | 101.79 | 26.32 | 17.02 | 70.58 | 0.69x |
| `TLC-W2_1d_peak_by_PU` | NYC_TLC | 27,583 | 21.69 | 9.10 | 3.10 | 2.53 | 7.73 | 0.85x |
| `TLC-W3_1d_by_PU_DO` | NYC_TLC | 120,940 | 2.07 | 1.60 | 0.63 | 0.42 | 1.36 | 0.85x |
| `TLC-W4_1d_peak_citywide` | NYC_TLC | 27,583 | 27.12 | 27.00 | 27.71 | 24.68 | 130.75 | 4.84x |
| `TLC-W5_1mo_airport_by_day` | NYC_TLC | 236,107 | 222.63 | 230.41 | 78.70 | 121.12 | 173.16 | 0.75x |
| `TLC-W6_7d_by_PU` | NYC_TLC | 830,470 | 752.29 | 705.53 | 114.66 | 101.25 | 877.34 | 1.24x |
| `TLC-W7_1d_citywide` | NYC_TLC | 120,940 | 154.39 | 151.59 | 114.15 | 124.08 | 2940.24 | 19.40x |
| `TLC-W8_3wk_by_PU` | NYC_TLC | 2,245,738 | 2082.22 | 1960.17 | 291.50 | 216.77 | 2176.33 | 1.11x |

## 6. Platform B (Dual AMD EPYC 9654) Independent Cross-Architecture & DuckDB Integration

### 6.1 Stage 2: 64-Core Parallel Scaling, $10^7$-Row Invariance & 60s Baseline Torture

- **Hardware & Compiler**: `AMD EPYC 9654 96-Core Processor` (`1-64`, `gpus_allocated=0`, `AMD clang version 16.0.3 (CLANG: AOCC_4.1.0-Build#270 2023_07_10)`, `-O3 -std=c++20 -march=native -DNDEBUG -pthread`).
- **64-Core Parallel Scaling (`9` Heavy Frozen Workloads, Bit-Exact vs Platform A)**: Geomean `Hybrid-v3` vs best of 3 parallel `+GS` baselines: `1T=2.201x`, `4T=2.641x`, `8T=3.579x`, `16T=3.383x`, `32T=3.219x`, `64T=3.663x` (`64T/1T` parallel speedup: `Hybrid=4.070x`, `Pure=4.694x`).
- **$10^7$-Row Concurrency-Invariant Scaling (`synth_10m`, `20` grid points)**: At `N=10,000,000` (`d_target` spanning `[5, 50, 500, 5000]`), `Hybrid-v3` spans `7396.96–20001.07 ms` (`1T`), `1064.24–6553.33 ms` (`16T`), `844.50–6518.99 ms` (`64T`); `synth_10m` baseline clock timeouts=`76`, 60M-edge CSR cap aborts=`33`.
- **60s-Timeout Baseline Torture (`base_timeout_ms=60000`)**: On `TLC-W7`, `1T` `FS+GS` (`>=60000.0 ms`, timeout=`True`) and `Sweep+CSR` (`>=60000.0 ms`, timeout=`True`) exceed 60s (`16T`: `20993.4 ms` / `21378.5 ms`) vs `Hybrid-v3` (`1T=105.92 ms`, `16T=42.00 ms`, `30.67x` vs best `16T` baseline); on `BTS-W6`, `Hybrid-v3` achieves `1T=124.94 ms`, `16T=49.06 ms` (`24.02x` vs best `16T` baseline).

### 6.2 Step B-v3.1: DuckDB 2.0.1 Native E2E & SQL Baselines (Dual AMD EPYC 9654 96-Core Processor (16 pinned CPU cores))

- **Protocol & Source Provenance**: 3-rep median/IQR for native DuckDB E2E & extension queries vs 1-rep for slow/timeout-bounded pure SQL baselines; raw Step B outputs bind identical 6-source SHA-256 digests (`src/` and `duckdb_ext/*`) and DEV-calibrated `cost_params` (independent per-node `/tmp` Linux compiles account for DEV vs FROZEN `binary_fingerprints` hashes, and `build_ext.sh --fetch-linux-lib` verifies cached tarball SHA-256 before reusing extracted `libduckdb.so`).

| Metric (Same-Platform Intra-EPYC DuckDB Comparison) | FROZEN (23 Workloads) | DEV (23 Workloads) |
| :--- | :---: | :---: |
| DuckDB Native E2E Bit-Exact Workloads (vs Platform A hashes) | **23/23** | 23/23 |
| Geomean DuckDB E2E 8T vs Direct SQL 8T (15s-censored lower bound) | **166.50x** | 197.87x |
| Geomean DuckDB E2E 8T vs Wedge SQL 8T (15s-censored lower bound) | **157.73x** | 139.08x |
| Geomean DuckDB E2E 8T vs Best-of-5 SQL 8T (All 23, 15s-censored) | **32.61x** | 36.53x |
| Geomean DuckDB E2E 8T vs Best SQL 8T (Uncensored >=1 SQL OK) | **13.52x** (17/23) | 15.69x (17/23) |
| DuckDB SQL 8T Timeouts (`direct` / `wedge` / `wedge_opt` / `consolidated` / `timebin`) | `16` / `13` / `13` / `13` / `6` | `17` / `13` / `13` / `14` / `6` |

| Workload (FROZEN, Platform B DuckDB) | DuckDB E2E 8T (ms) | Ext Parquet 8T (ms) | Proj-C4 8T (ms) | Direct SQL 8T (ms) | Best SQL 8T (ms) | Best SQL / E2E 8T |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `BORG-W1_dyn_cellwide` | 11.65 | 28.49 | 28.86 | >15000.0 | >15000.0 | >1287.66x |
| `BORG-W2_dyn_by_hw_tier` | 10.78 | 29.93 | 25.46 | >15000.0 | >15000.0 | >1391.98x |
| `BORG-W3_dyn_by_job` | 7.97 | 24.24 | 25.94 | 587.13 | 77.61 | 9.73x |
| `BORG-W4_all_by_machine` | 20.43 | 43.40 | 40.35 | 11.03 | 11.03 | 0.54x |
| `BTS-W1_1d_by_carrier` | 9.34 | 25.59 | 25.64 | >15000.0 | 2154.09 | 230.73x |
| `BTS-W2_7d_by_carrier` | 34.21 | 53.74 | 45.75 | >15000.0 | 10594.20 | 309.72x |
| `BTS-W3_7d_by_origin` | 16.00 | 36.45 | 36.20 | >15000.0 | 264.82 | 16.55x |
| `BTS-W4_7d_by_carrier_origin` | 13.46 | 33.10 | 32.95 | 2438.58 | 64.08 | 4.76x |
| `BTS-W5_1mo_delayed15_by_carrier` | 47.78 | 67.72 | 64.47 | >15000.0 | 2493.76 | 52.20x |
| `BTS-W6_1mo_delayed15_citywide` | 71.55 | 91.93 | 81.37 | >15000.0 | >15000.0 | >209.63x |
| `ENCODE-W1_k562_by_chrom` | 15.35 | 35.20 | 38.17 | 1115.67 | 31.01 | 2.02x |
| `ENCODE-W2_k562_genome` | 20.20 | 42.02 | 41.98 | 25.32 | 25.32 | 1.25x |
| `ENCODE-W3_k562_cis50kb` | 21.22 | 40.64 | 40.81 | >15000.0 | 185.26 | 8.73x |
| `ENCODE-W4_k562_tad500kb` | 24.02 | 43.11 | 39.90 | >15000.0 | 2783.60 | 115.88x |
| `ENCODE-W5_k562_cohesin_tad250kb` | 35.44 | 54.78 | 50.00 | >15000.0 | 675.48 | 19.06x |
| `TLC-W1_1d_by_PU` | 22.39 | 44.24 | 41.87 | >15000.0 | 513.06 | 22.91x |
| `TLC-W2_1d_peak_by_PU` | 7.42 | 25.25 | 25.03 | 5746.36 | 115.72 | 15.61x |
| `TLC-W3_1d_by_PU_DO` | 15.82 | 36.30 | 36.25 | 10.08 | 10.08 | 0.64x |
| `TLC-W4_1d_peak_citywide` | 16.37 | 34.31 | 33.02 | >15000.0 | >15000.0 | >916.14x |
| `TLC-W5_1mo_airport_by_day` | 50.07 | 75.43 | 72.33 | >15000.0 | 1270.49 | 25.37x |
| `TLC-W6_7d_by_PU` | 116.64 | 167.81 | 143.32 | >15000.0 | 4497.47 | 38.56x |
| `TLC-W7_1d_citywide` | 62.67 | 85.97 | 72.79 | >15000.0 | >15000.0 | >239.33x |
| `TLC-W8_3wk_by_PU` | 323.72 | 376.35 | 342.57 | >15000.0 | >15000.0 | >46.34x |

### 6.3 Step C-v3.1: Addon Experiments (`E-Add1..E-Add5`, Strictly Platform-Tagged)

- **Platform A (`Intel(R) Xeon(R) Platinum 8481C (16 pinned NUMA-0 physical cores)`)**: `E-Add1` 1T VmHWM/timing across `36` entries (`10` baseline runs timed out at cap with partial RSS flagged `TIMEOUT`, 4 representative workloads x 5 engines, `perf_supported=False`, `perf_event_paranoid=4`, zero hardware PMU/LLC counter claims) + `E-Add4` DuckDB EXPLAIN/ANALYZE across `11` workloads (both `cpu_hygiene_pre` and `cpu_hygiene_post` verified `>=95%` idle) + `E-Add5` external real-system baselines (`8` workloads: Bouros `optFS`, Tziavelis/FAQ-AI exact factorized, PostgreSQL `int4range`+GiST, counts=`{'optfs_ok': 5, 'optfs_to': 1, 'optfs_ecap': 2, 'fact_ok': 4, 'fact_to': 2, 'fact_ecap': 2, 'pg_dir_ok': 1, 'pg_dir_to': 7, 'pg_wdg_ok': 2, 'pg_wdg_to': 6}`).
- **Platform B (`Dual AMD EPYC 9654 96-Core Processor (16 pinned CPU cores)`)**: `E-Add1` `perf_supported=False` (no hardware LLC counter claims), `E-Add2` component waterfall (`23/23`), `E-Add3` 5-semiring dissection (`23/23`) & 13-Ring + 5-Tropical multi-patterns (`23/23` workloads; `23/115` `StaticMaxEndIndex+DFS` parity pairs completed, `92` timed out at 2.0s; `r5` ENCODE uses 5 independent BED tracks and 6-role `r6` uses full-file duration sextiles), `E-Add4` SQLite `3.53.4` (`13` bit-exact OK / `79` timeout across 23 workloads x 4 SQL variants), DuckDB 2x2 thread grid (`2` workloads), quantization (`36` rows), Zipf skew (`Max-Group Share %`, `6` levels), stress tiers (`3`), artifact sensitivity (`7` rows), and hardware-independent ENCODE_K562 structural interval-overlap & non-Helly C4 cascade counts (structural overlap only, non-causal; DEV `C4=6447` / `NonHelly=1138`; FROZEN `C4=4509` / `NonHelly=774`).
- **Archive Schema Scope (Original EPYC Step C Runs Preserved)**: Frozen `e_add4_duckdb_explain_and_sqlite.json` (single `cpu_hygiene_snapshot`, EPYC 16-core run) and `e_add4_zipf_scan.json` (`top1_share_pct` field key) preserve immutable original EPYC outputs bound to frozen `src/engine_v3.hpp` and `src/bench_v3.cpp` SHA-256 digests, whereas current repository scripts (`run_duckdb_explain_and_sqlite.py` enforcing `WHERE s < e AND w IS NOT NULL`, fail-closed parity and dual pre/post hygiene timestamps; `addon_bench` emitting `max_group_share_pct` alongside `top1_share_pct`) also emit and verify the extended schema.
