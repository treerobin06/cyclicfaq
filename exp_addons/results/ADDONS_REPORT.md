# CyclicFAQ-v3 Addon Experiments Report (E-Add1 .. E-Add5)

- Primary Compute Platform (Platform B, `E-Add2` / `E-Add3` / `E-Add4` SQLite3, Quant, Zipf, Stress, Artifacts): `Dual AMD EPYC 9654 96-Core Processor (16 pinned CPU cores)`
- Isolated Platform A (`E-Add1` 1T probe & `E-Add4` DuckDB `2.0.1` EXPLAIN/ANALYZE): `Intel(R) Xeon(R) Platinum 8481C (16 pinned NUMA-0 physical cores)` (never mixed with Platform B speedups)
- ENCODE_K562 Role Scope: 4-role `r4` (`C4` & `Diamond`) uses `H3K4me3, H3K27ac+H3K4me1 (merged enhancer), CTCF, POLR2A`; 5-role `r5` (`W4, K23, K23+e, K5-P3`) separates all 5 genuine independent ENCODE GRCh38 K562 BED tracks (`H3K4me3, H3K27ac, CTCF, POLR2A, H3K4me1`); 6-role `r6` (`K33, Cluster6, Open1..Open5, BCT C4+K3`) partitions all intervals in the input `.gbin` file into full-file duration sextiles (`0..5`).

## E-Add1 (Platform B: `Dual AMD EPYC 9654 96-Core Processor (16 pinned CPU cores)`): Hardware PMU Probe Status
- Status: `perf_supported=false` (`perf binary not found at /usr/bin/perf`) — hardware PMU/LLC counters were unavailable on Platform B; no hardware LLC/IPC measurements are claimed.

## E-Add1 (Platform A: `Intel(R) Xeon(R) Platinum 8481C (16 pinned NUMA-0 physical cores)`): Single-Core Timing & RSS + `perf` Probe
- Status: `perf_supported=false`, `perf_event_paranoid=4`, `reason=perf_event_paranoid=4 blocks PMU/SW counters for unprivileged users`, pinned=`2`, pre_idle_min=`100.0%`, post_idle_min=`99.0%` (hardware PMU/LLC counters unavailable; single-core timing & VmHWM RSS only).
| Workload | Engine | Threads | Status | ms/iter | Peak Aux (MB) | Process VmHWM (MB) |
|---|---|---:|---|---:|---:|---:|
| TLC-W7_1d_citywide | l2_pure | 1 | OK | 561.10 | 53.793 | 67.531 |
| TLC-W7_1d_citywide | v3_pure | 1 | OK | 208.75 | 21.64 | 41.902 |
| TLC-W7_1d_citywide | v3_hybrid | 1 | OK | 150.80 | 21.644 | 41.93 |
| TLC-W7_1d_citywide | opp_rank | 1 | OK | 2948.30 | 11.867 | 26.359 |
| TLC-W7_1d_citywide | opp_rank_gs | 1 | OK | 2951.62 | 11.867 | 26.355 |
| TLC-W7_1d_citywide | fs_wedge | 1 | TIMEOUT | >3517.54 (TIMEOUT) | 7.452 (partial) | 19.797 (partial) |
| TLC-W7_1d_citywide | fs_wedge_gs | 1 | TIMEOUT | >3684.75 (TIMEOUT) | 7.452 (partial) | 19.973 (partial) |
| TLC-W7_1d_citywide | sweep_csr | 1 | EDGE_CAP_ABORT | 1241.56 (EDGE_CAP_ABORT) | 422.791 (partial) | 466.168 (partial) |
| TLC-W7_1d_citywide | lean_wedge | 1 | TIMEOUT | >3540.20 (TIMEOUT) | 8.649 (partial) | 20.973 (partial) |
| BTS-W6_1mo_delayed15_citywide | l2_pure | 1 | OK | 528.29 | 57.856 | 73.871 |
| BTS-W6_1mo_delayed15_citywide | v3_pure | 1 | OK | 193.25 | 21.616 | 45.77 |
| BTS-W6_1mo_delayed15_citywide | v3_hybrid | 1 | OK | 186.35 | 21.622 | 46.496 |
| BTS-W6_1mo_delayed15_citywide | opp_rank | 1 | OK | 2540.84 | 13.741 | 32.176 |
| BTS-W6_1mo_delayed15_citywide | opp_rank_gs | 1 | OK | 2554.02 | 13.741 | 32.223 |
| BTS-W6_1mo_delayed15_citywide | fs_wedge | 1 | TIMEOUT | >3521.80 (TIMEOUT) | 7.809 (partial) | 23.891 (partial) |
| BTS-W6_1mo_delayed15_citywide | fs_wedge_gs | 1 | TIMEOUT | >3519.43 (TIMEOUT) | 7.809 (partial) | 23.84 (partial) |
| BTS-W6_1mo_delayed15_citywide | sweep_csr | 1 | EDGE_CAP_ABORT | 1073.70 (EDGE_CAP_ABORT) | 311.059 (partial) | 327.32 (partial) |
| BTS-W6_1mo_delayed15_citywide | lean_wedge | 1 | TIMEOUT | >3524.70 (TIMEOUT) | 9.63 (partial) | 25.676 (partial) |
| BORG-W2_dyn_by_hw_tier | l2_pure | 1 | OK | 41.96 | 4.073 | 13.273 |
| BORG-W2_dyn_by_hw_tier | v3_pure | 1 | OK | 9.99 | 1.759 | 10.574 |
| BORG-W2_dyn_by_hw_tier | v3_hybrid | 1 | OK | 10.03 | 1.771 | 10.586 |
| BORG-W2_dyn_by_hw_tier | opp_rank | 1 | OK | 11.73 | 1.167 | 9.879 |
| BORG-W2_dyn_by_hw_tier | opp_rank_gs | 1 | OK | 11.85 | 1.167 | 9.773 |
| BORG-W2_dyn_by_hw_tier | fs_wedge | 1 | TIMEOUT | >3541.88 (TIMEOUT) | 0.849 (partial) | 9.824 (partial) |
| BORG-W2_dyn_by_hw_tier | fs_wedge_gs | 1 | TIMEOUT | >3554.02 (TIMEOUT) | 0.849 (partial) | 9.742 (partial) |
| BORG-W2_dyn_by_hw_tier | sweep_csr | 1 | TIMEOUT | >3643.35 (TIMEOUT) | 126.207 (partial) | 144.246 (partial) |
| BORG-W2_dyn_by_hw_tier | lean_wedge | 1 | TIMEOUT | >3540.19 (TIMEOUT) | 0.431 (partial) | 9.824 (partial) |
| ENCODE-W2_k562_genome | l2_pure | 1 | OK | 31.07 | 4.359 | 25.578 |
| ENCODE-W2_k562_genome | v3_pure | 1 | OK | 16.92 | 8.971 | 28.082 |
| ENCODE-W2_k562_genome | v3_hybrid | 1 | OK | 13.21 | 8.968 | 28.141 |
| ENCODE-W2_k562_genome | opp_rank | 1 | OK | 3001.54 | 17.549 | 38.207 |
| ENCODE-W2_k562_genome | opp_rank_gs | 1 | OK | 14.72 | 8.969 | 28.266 |
| ENCODE-W2_k562_genome | fs_wedge | 1 | OK | 16.34 | 12.251 | 31.133 |
| ENCODE-W2_k562_genome | fs_wedge_gs | 1 | OK | 13.25 | 8.968 | 27.977 |
| ENCODE-W2_k562_genome | sweep_csr | 1 | OK | 17.47 | 8.968 | 27.949 |
| ENCODE-W2_k562_genome | lean_wedge | 1 | OK | 19.03 | 14.167 | 32.23 |

## E-Add2: Component-Level Engineering Ablation Waterfall
- Isolation Note: `W3` and `W4` execute the identical `consolidate_by_s_into` + `Gap-Split` + `PrefixStack` + `ProdSegMask` path with a single event sort; `W3 -> W4` isolates solely comparison `std::sort` vs in-place LSD radix sort (`sort_evs_inplace`).
| Workload | W0 Naive (ms) | W2 L2-Pure (ms / MB) | W3 +Prefix/Arena | W4 +Radix | W5 +Fastpath | W6 +NRC PureV3 (ms / MB) | W7 +Router 1T | Naive GrpMT 8T | Snap HybMT 8T | Snap HybMT 16T |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| TLC-W7_1d_citywide | 266.59 | 264.33 / 53.79 | 213.38 | 192.59 | 113.39 | 123.20 / 21.64 | 123.46 | 131.21 | 44.40 | 44.21 |
| BTS-W6_1mo_delayed15_citywide | 344.88 | 344.07 / 57.86 | 240.27 | 213.23 | 132.72 | 144.52 / 21.62 | 144.47 | 151.72 | 54.56 | 55.61 |
| BORG-W1_dyn_cellwide | 63.45 | 26.66 / 7.61 | 18.54 | 15.95 | 10.79 | 7.46 / 2.50 | 7.49 | 8.32 | 3.61 | 3.45 |
| BORG-W2_dyn_by_hw_tier | 58.81 | 31.63 / 4.07 | 23.94 | 20.79 | 13.95 | 7.98 / 1.55 | 8.00 | 4.86 | 2.80 | 3.01 |
| BORG-W3_dyn_by_job | 14.61 | 6.06 / 0.96 | 4.12 | 3.63 | 2.57 | 0.66 / 0.41 | 0.54 | 0.35 | 0.17 | 0.22 |
| BORG-W4_all_by_machine | 35.16 | 18.37 / 0.39 | 14.09 | 14.06 | 10.92 | 4.86 / 0.39 | 1.51 | 1.63 | 0.56 | 0.42 |
| TLC-W4_1d_peak_citywide | 52.99 | 52.44 / 13.24 | 41.70 | 36.09 | 20.98 | 22.68 / 4.14 | 22.64 | 25.72 | 8.44 | 7.74 |
| BTS-W1_1d_by_carrier | 27.53 | 27.59 / 1.73 | 23.56 | 20.37 | 11.46 | 12.35 / 0.78 | 9.59 | 3.12 | 2.85 | 2.92 |
| BTS-W2_7d_by_carrier | 205.98 | 198.27 / 7.19 | 168.11 | 147.48 | 86.22 | 91.53 / 4.13 | 79.68 | 21.94 | 18.32 | 16.14 |
| BTS-W5_1mo_delayed15_by_carrier | 274.63 | 254.27 / 13.05 | 231.49 | 207.23 | 120.03 | 122.84 / 6.37 | 109.70 | 41.22 | 33.15 | 30.74 |
| TLC-W2_1d_peak_by_PU | 34.34 | 33.87 / 0.81 | 32.83 | 29.61 | 16.45 | 16.96 / 0.39 | 6.55 | 1.84 | 0.88 | 0.55 |
| TLC-W6_7d_by_PU | 1279.24 | 1142.08 / 14.54 | 1103.45 | 996.15 | 600.64 | 616.16 / 10.56 | 581.21 | 91.44 | 74.56 | 56.35 |
| TLC-W1_1d_by_PU | 165.29 | 158.26 / 3.37 | 152.95 | 138.74 | 81.82 | 85.39 / 1.56 | 82.92 | 20.49 | 10.81 | 6.33 |
| BTS-W3_7d_by_origin | 148.99 | 127.42 / 3.20 | 117.16 | 105.74 | 60.40 | 56.30 / 1.40 | 33.34 | 6.57 | 4.37 | 4.36 |
| TLC-W5_1mo_airport_by_day | 343.23 | 327.52 / 6.45 | 314.45 | 278.57 | 175.22 | 183.63 / 2.69 | 181.17 | 34.56 | 34.63 | 49.08 |
| BTS-W4_7d_by_carrier_origin | 97.96 | 72.08 / 0.88 | 66.45 | 60.62 | 35.41 | 27.11 / 0.56 | 10.53 | 2.88 | 1.38 | 1.22 |
| TLC-W3_1d_by_PU_DO | 29.56 | 6.30 / 0.70 | 5.45 | 5.18 | 3.66 | 1.55 / 0.37 | 1.19 | 0.58 | 0.28 | 0.22 |
| ENCODE-W1_k562_by_chrom | 235.15 | 22.41 / 0.70 | 16.48 | 16.49 | 13.59 | 9.37 / 1.45 | 6.28 | 1.97 | 0.96 | 1.14 |
| ENCODE-W2_k562_genome | 296.54 | 23.32 / 4.36 | 16.14 | 16.14 | 13.41 | 9.26 / 8.97 | 6.30 | 7.94 | 4.30 | 4.26 |
| TLC-W8_3wk_by_PU | 3708.72 | 3117.28 / 54.57 | 3000.58 | 2719.39 | 1645.08 | 1678.77 / 25.75 | 1611.15 | 246.65 | 203.57 | 123.10 |
| ENCODE-W3_k562_cis50kb | 258.84 | 198.82 / 2.12 | 189.32 | 173.73 | 105.61 | 54.91 / 1.78 | 31.88 | 9.66 | 5.02 | 4.89 |
| ENCODE-W4_k562_tad500kb | 176.06 | 165.99 / 6.67 | 159.02 | 145.25 | 91.56 | 50.13 / 2.17 | 48.69 | 12.41 | 7.37 | 6.26 |
| ENCODE-W5_k562_cohesin_tad250kb | 291.33 | 273.84 / 7.45 | 266.40 | 243.19 | 153.46 | 85.42 / 3.45 | 83.95 | 16.18 | 16.36 | 11.17 |

## E-Add3a: Five-Semiring & Feature Dissection
| Workload | Bool Early (ms) | Bool Full (ms) | COUNT-only (ms) | MAX-only (ms) | 2-Pass Sum (ms) | 1-Pass Product (ms) | Sweep+CSR (ms) | Wit Raw/GS (ms) | QuantTop5 (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| TLC-W7_1d_citywide | 22.90 | 85.10 | 96.50 | 104.00 | 201.00 | 127.00 | 350.00 (EDGE_CAP / 423.0MB*) | 303.00/305.00 | 2190.00 |
| BTS-W6_1mo_delayed15_citywide | 26.60 | 93.90 | 109.00 | 118.00 | 227.00 | 143.00 | 337.00 (EDGE_CAP / 311.0MB*) | 389.00/391.00 | 2090.00 |
| BORG-W1_dyn_cellwide | 2.65 | 5.60 | 6.09 | 6.38 | 12.50 | 7.46 | >5000.00 (TIMEOUT / 258.0MB*) | 17.90/17.00 | 104.00 |
| BORG-W2_dyn_by_hw_tier | 3.02 | 6.28 | 6.58 | 6.86 | 13.40 | 7.96 | >5000.00 (TIMEOUT / 126.0MB*) | 17.40/16.90 | 105.00 |
| BORG-W3_dyn_by_job | 0.45 | 0.63 | 0.61 | 0.61 | 1.22 | 0.66 | 7.39 / 3.1MB | 0.86/0.78 | 4.41 |
| BORG-W4_all_by_machine | 3.15 | 4.67 | 4.53 | 4.55 | 9.08 | 4.93 | 7.04 / 0.4MB | 7.69/8.60 | 0.34 |
| TLC-W4_1d_peak_citywide | 4.58 | 15.80 | 17.40 | 18.70 | 36.10 | 22.80 | >5000.00 (TIMEOUT / 245.0MB*) | 58.30/58.40 | 418.00 |
| BTS-W1_1d_by_carrier | 3.37 | 9.69 | 9.81 | 10.40 | 20.20 | 12.30 | 621.00 / 6.3MB | 28.70/28.70 | 122.00 |
| BTS-W2_7d_by_carrier | 14.20 | 67.80 | 71.50 | 76.00 | 147.00 | 91.70 | 4290.00 / 20.9MB | 207.00/208.00 | 918.00 |
| BTS-W5_1mo_delayed15_by_carrier | 17.60 | 91.50 | 95.80 | 102.00 | 198.00 | 123.00 | 1210.00 / 11.6MB | 252.00/253.00 | 1340.00 |
| TLC-W2_1d_peak_by_PU | 5.10 | 14.10 | 13.60 | 14.30 | 27.90 | 17.00 | 43.70 / 0.9MB | 33.10/33.30 | 79.80 |
| TLC-W6_7d_by_PU | 48.60 | 471.00 | 485.00 | 516.00 | 1000.00 | 615.00 | 1130.00 / 17.1MB | 1110.00/1110.00 | 2530.00 |
| TLC-W1_1d_by_PU | 10.90 | 67.50 | 67.90 | 72.00 | 140.00 | 85.20 | 153.00 / 2.4MB | 153.00/155.00 | 350.00 |
| BTS-W3_7d_by_origin | 9.79 | 46.90 | 45.40 | 47.70 | 93.10 | 56.10 | 126.00 / 2.6MB | 109.00/109.00 | 232.00 |
| TLC-W5_1mo_airport_by_day | 34.30 | 138.00 | 143.00 | 152.00 | 295.00 | 184.00 | 799.00 / 13.5MB | 336.00/337.00 | 695.00 |
| BTS-W4_7d_by_carrier_origin | 4.87 | 24.50 | 22.60 | 23.50 | 46.10 | 27.10 | 27.30 / 0.7MB | 49.30/50.20 | 90.40 |
| TLC-W3_1d_by_PU_DO | 1.28 | 1.54 | 1.51 | 1.50 | 3.01 | 1.55 | 2.17 / 0.4MB | 1.02/1.07 | 3.17 |
| ENCODE-W1_k562_by_chrom | 5.78 | 9.09 | 8.99 | 9.01 | 18.00 | 9.47 | 9.51 / 1.4MB | 21.70/18.80 | 87.60 |
| ENCODE-W2_k562_genome | 5.70 | 8.85 | 8.85 | 8.86 | 17.70 | 9.35 | 9.39 / 9.0MB | 22.60/18.30 | 157.00 |
| TLC-W8_3wk_by_PU | 80.20 | 1290.00 | 1320.00 | 1410.00 | 2720.00 | 1680.00 | 2790.00 / 35.6MB | 3030.00/3050.00 | 7240.00 |
| ENCODE-W3_k562_cis50kb | 5.99 | 48.90 | 46.60 | 48.30 | 95.00 | 55.30 | 118.00 / 2.2MB | 95.60/95.90 | 1100.00 |
| ENCODE-W4_k562_tad500kb | 8.43 | 38.50 | 40.20 | 42.10 | 82.30 | 48.90 | 1500.00 / 9.2MB | 83.90/84.30 | 1210.00 |
| ENCODE-W5_k562_cohesin_tad250kb | 13.90 | 66.70 | 69.90 | 73.50 | 143.00 | 85.10 | 983.00 / 10.3MB | 142.00/146.00 | 2240.00 |

- Note (`*`): `sweep_csr_1t_mb_is_abort_peak=true` marks peak auxiliary memory recorded prior to `60M`-edge cap or 5.0s timeout abort.

## E-Add3b: Full 13-Pattern Real-Data Coverage (ms, Ring Count)
- Role Note: `Diamond` (`r4`) uses 4 roles (`H3K4me3, H3K27ac+H3K4me1 merged, CTCF, POLR2A`), 5-role ENCODE patterns (`W4, K23, K23+e, K5-P3`) use 5 independent BED tracks (`r5`), whereas 6-role patterns (`K33, Cluster6, Open1..Open5, BCT C4+K3`) construct `r6` via full-file duration sextiles (`0..5`).
| Workload | Dia | W4 | K23 | K23+e | K5-P3 | K33 | Clus6 | Open1 | Open2 | Open3 | Open4 | Open5 | C4+K3 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| TLC-W7_1d_citywide | 211.00 | 1080.00 | 1340.00 | 850.00 | 310.00 | 5040.00 | 508.00 | 9250.00 | 5190.00 | 944.00 | 6120.00 | 4630.00 | 775.00 |
| BTS-W6_1mo_delayed15_citywide | 238.00 | 1430.00 | 1780.00 | 1100.00 | 431.00 | 6610.00 | 682.00 | 12900.00 | 7130.00 | 1260.00 | 8460.00 | 6410.00 | 1090.00 |
| BORG-W1_dyn_cellwide | 17.70 | 96.80 | 126.00 | 76.80 | 30.40 | 395.00 | 55.00 | 765.00 | 428.00 | 95.10 | 498.00 | 376.00 | 92.00 |
| BORG-W2_dyn_by_hw_tier | 21.50 | 118.00 | 159.00 | 92.80 | 34.80 | 480.00 | 64.60 | 907.00 | 512.00 | 111.00 | 597.00 | 451.00 | 106.00 |
| BORG-W3_dyn_by_job | 4.66 | 6.06 | 7.53 | 4.37 | 1.64 | 36.40 | 5.27 | 70.10 | 39.40 | 6.79 | 50.30 | 35.30 | 3.40 |
| BORG-W4_all_by_machine | 13.80 | 20.90 | 30.10 | 19.00 | 11.50 | 3.01 | 2.05 | 1.89 | 1.82 | 1.82 | 1.83 | 1.84 | 1.89 |
| TLC-W4_1d_peak_citywide | 41.10 | 215.00 | 271.00 | 173.00 | 61.20 | 1020.00 | 110.00 | 1880.00 | 1050.00 | 199.00 | 1240.00 | 934.00 | 154.00 |
| BTS-W1_1d_by_carrier | 19.60 | 102.00 | 130.00 | 81.00 | 36.30 | 456.00 | 54.30 | 849.00 | 481.00 | 102.00 | 556.00 | 426.00 | 78.50 |
| BTS-W2_7d_by_carrier | 147.00 | 809.00 | 1060.00 | 636.00 | 281.00 | 3700.00 | 418.00 | 6810.00 | 3850.00 | 776.00 | 4460.00 | 3370.00 | 617.00 |
| BTS-W5_1mo_delayed15_by_carrier | 196.00 | 1100.00 | 1450.00 | 855.00 | 349.00 | 4980.00 | 549.00 | 9060.00 | 5110.00 | 1020.00 | 5960.00 | 4490.00 | 821.00 |
| TLC-W2_1d_peak_by_PU | 25.80 | 118.00 | 163.00 | 98.40 | 37.50 | 536.00 | 64.50 | 957.00 | 541.00 | 122.00 | 617.00 | 478.00 | 96.30 |
| TLC-W6_7d_by_PU | 960.00 | 4980.00 | 6860.00 | 3970.00 | 1540.00 | 23400.00 | 2500.00 | 40200.00 | 22600.00 | 4720.00 | 26100.00 | 19900.00 | 3870.00 |
| TLC-W1_1d_by_PU | 129.00 | 607.00 | 830.00 | 491.00 | 189.00 | 2730.00 | 318.00 | 4810.00 | 2720.00 | 597.00 | 3110.00 | 2360.00 | 473.00 |
| BTS-W3_7d_by_origin | 102.00 | 524.00 | 728.00 | 421.00 | 185.00 | 2270.00 | 274.00 | 4100.00 | 2350.00 | 534.00 | 2650.00 | 2030.00 | 425.00 |
| TLC-W5_1mo_airport_by_day | 327.00 | 1480.00 | 1580.00 | 1020.00 | 207.00 | 6840.00 | 732.00 | 11900.00 | 6790.00 | 1390.00 | 7810.00 | 5960.00 | 1070.00 |
| BTS-W4_7d_by_carrier_origin | 65.40 | 301.00 | 438.00 | 246.00 | 115.00 | 1240.00 | 162.00 | 2230.00 | 1280.00 | 304.00 | 1440.00 | 1100.00 | 251.00 |
| TLC-W3_1d_by_PU_DO | 20.20 | 75.30 | 132.00 | 69.10 | 39.10 | 304.00 | 57.60 | 532.00 | 308.00 | 89.00 | 331.00 | 264.00 | 97.10 |
| ENCODE-W1_k562_by_chrom | 197.00 | 809.00 | 1240.00 | 618.00 | 293.00 | 3470.00 | 436.00 | 5970.00 | 3410.00 | 815.00 | 3770.00 | 2900.00 | 737.00 |
| ENCODE-W2_k562_genome | 230.00 | 1030.00 | 1540.00 | 765.00 | 354.00 | 4450.00 | 512.00 | 7720.00 | 4340.00 | 958.00 | 4910.00 | 3760.00 | 946.00 |
| TLC-W8_3wk_by_PU | 2770.00 | 15100.00 | 20600.00 | 11800.00 | 4430.00 | 70000.00 | 7180.00 | 120000.00 | 67500.00 | 13600.00 | 78200.00 | 59300.00 | 11500.00 |
| ENCODE-W3_k562_cis50kb | 229.00 | 1180.00 | 1440.00 | 822.00 | 350.00 | 5080.00 | 526.00 | 8780.00 | 4870.00 | 994.00 | 5720.00 | 4260.00 | 840.00 |
| ENCODE-W4_k562_tad500kb | 137.00 | 2.91 | 2.81 | 2.80 | 2.79 | 3440.00 | 376.00 | 6060.00 | 3060.00 | 673.00 | 3720.00 | 2560.00 | 539.00 |
| ENCODE-W5_k562_cohesin_tad250kb | 296.00 | 4.62 | 4.47 | 4.48 | 4.47 | 6270.00 | 587.00 | 10800.00 | 6110.00 | 1190.00 | 7180.00 | 5420.00 | 987.00 |

## E-Add3c: Zero-Subtraction Tropical `(max,+)` Full-Workload Max Solvers vs `StaticMaxEndIndex+DFS` (ms)
- Scope & Parity: Evaluates full-workload `max` `TropVal` across `115` pattern-workload pairs (`23` workloads x `5` patterns; `110/115` feasible `ok=true`, `5/115` empty/infeasible `ok=false`); exact `StaticMaxEndIndex+DFS` parity verified on `23/115` completed pairs (`18` feasible + `5` empty `ok=false`; `92/115` timed out at 2.0s budget, so baseline completion is `23/115` rather than `23/23` across all `115` pairs). On ENCODE, `Diamond` uses merged-enhancer `r4`, `K23` uses independent 5-track `r5`, and 6-role columns use duration-sextile `r6`.
| Workload | Dia (Trop / StaticMaxEnd+DFS) | K23 (Trop / StaticMaxEnd+DFS) | Open1 K33-e (Trop / StaticMaxEnd+DFS) | Open4 (Trop / StaticMaxEnd+DFS) | BCT C4+K3 (Trop / StaticMaxEnd+DFS) |
|---|---:|---:|---:|---:|---:|
| TLC-W7_1d_citywide | 1190.00 / >2000.00 (TO) | 1670.00 / >2000.00 (TO) | 11900.00 / >2000.00 (TO) | 6550.00 / >2000.00 (TO) | 1630.00 / >2000.00 (TO) |
| BTS-W6_1mo_delayed15_citywide | 1570.00 / >2000.00 (TO) | 2440.00 / >2000.00 (TO) | 17200.00 / >2000.00 (TO) | 9500.00 / >2000.00 (TO) | 2320.00 / >2000.00 (TO) |
| BORG-W1_dyn_cellwide | 132.00 / >2000.00 (TO) | 168.00 / >2000.00 (TO) | 1220.00 / >2000.00 (TO) | 678.00 / >2000.00 (TO) | 206.00 / >2000.00 (TO) |
| BORG-W2_dyn_by_hw_tier | 160.00 / >2000.00 (TO) | 204.00 / >2000.00 (TO) | 1450.00 / >2000.00 (TO) | 824.00 / >2000.00 (TO) | 234.00 / >2000.00 (TO) |
| BORG-W3_dyn_by_job | 32.30 / 137.00 | 10.50 / 605.00 | 116.00 / >2000.00 (TO) | 73.00 / >2000.00 (TO) | 6.75 / >2000.00 (TO) |
| BORG-W4_all_by_machine | 58.50 / 4.90 | 42.60 / 4.11 | 2.11 (empty) / 1.91 | 1.15 (empty) / 1.88 | 0.97 (empty) / 1.86 |
| TLC-W4_1d_peak_citywide | 245.00 / >2000.00 (TO) | 341.00 / >2000.00 (TO) | 2420.00 / >2000.00 (TO) | 1350.00 / >2000.00 (TO) | 322.00 / >2000.00 (TO) |
| BTS-W1_1d_by_carrier | 110.00 / >2000.00 (TO) | 169.00 / >2000.00 (TO) | 1140.00 / >2000.00 (TO) | 631.00 / >2000.00 (TO) | 162.00 / >2000.00 (TO) |
| BTS-W2_7d_by_carrier | 874.00 / >2000.00 (TO) | 1370.00 / >2000.00 (TO) | 9440.00 / >2000.00 (TO) | 5270.00 / >2000.00 (TO) | 1290.00 / >2000.00 (TO) |
| BTS-W5_1mo_delayed15_by_carrier | 1220.00 / >2000.00 (TO) | 1940.00 / >2000.00 (TO) | 13300.00 / >2000.00 (TO) | 7430.00 / >2000.00 (TO) | 1770.00 / >2000.00 (TO) |
| TLC-W2_1d_peak_by_PU | 142.00 / >2000.00 (TO) | 203.00 / >2000.00 (TO) | 1370.00 / >2000.00 (TO) | 760.00 / >2000.00 (TO) | 195.00 / >2000.00 (TO) |
| TLC-W6_7d_by_PU | 5820.00 / >2000.00 (TO) | 8910.00 / >2000.00 (TO) | 61300.00 / >2000.00 (TO) | 34100.00 / >2000.00 (TO) | 8270.00 / >2000.00 (TO) |
| TLC-W1_1d_by_PU | 718.00 / >2000.00 (TO) | 1040.00 / >2000.00 (TO) | 7050.00 / >2000.00 (TO) | 3900.00 / >2000.00 (TO) | 981.00 / >2000.00 (TO) |
| BTS-W3_7d_by_origin | 616.00 / >2000.00 (TO) | 925.00 / >2000.00 (TO) | 6320.00 / >2000.00 (TO) | 3530.00 / >2000.00 (TO) | 891.00 / >2000.00 (TO) |
| TLC-W5_1mo_airport_by_day | 2100.00 / >2000.00 (TO) | 1820.00 / >2000.00 (TO) | 16200.00 / >2000.00 (TO) | 8940.00 / >2000.00 (TO) | 2230.00 / >2000.00 (TO) |
| BTS-W4_7d_by_carrier_origin | 387.00 / 452.00 | 566.00 / >2000.00 (TO) | 3580.00 / >2000.00 (TO) | 2010.00 / >2000.00 (TO) | 518.00 / >2000.00 (TO) |
| TLC-W3_1d_by_PU_DO | 100.00 / 4.60 | 162.00 / 19.60 | 965.00 / 4.42 | 549.00 / 4.42 | 194.00 / 4.33 |
| ENCODE-W1_k562_by_chrom | 1230.00 / 16.90 | 1610.00 / >2000.00 (TO) | 11000.00 / 12.10 | 6280.00 / 12.20 | 1570.00 / 12.10 |
| ENCODE-W2_k562_genome | 1550.00 / 19.20 | 2030.00 / >2000.00 (TO) | 14100.00 / 14.40 | 7950.00 / 14.60 | 2040.00 / 14.30 |
| TLC-W8_3wk_by_PU | 17200.00 / >2000.00 (TO) | 26600.00 / >2000.00 (TO) | 183000.00 / >2000.00 (TO) | 102000.00 / >2000.00 (TO) | 25100.00 / >2000.00 (TO) |
| ENCODE-W3_k562_cis50kb | 1440.00 / >2000.00 (TO) | 1880.00 / >2000.00 (TO) | 13200.00 / >2000.00 (TO) | 7400.00 / >2000.00 (TO) | 1790.00 / >2000.00 (TO) |
| ENCODE-W4_k562_tad500kb | 873.00 / >2000.00 (TO) | 5.44 (empty) / 6.67 | 8640.00 / >2000.00 (TO) | 4440.00 / >2000.00 (TO) | 1140.00 / >2000.00 (TO) |
| ENCODE-W5_k562_cohesin_tad250kb | 1750.00 / >2000.00 (TO) | 4.98 (empty) / 7.13 | 15600.00 / >2000.00 (TO) | 8740.00 / >2000.00 (TO) | 2160.00 / >2000.00 (TO) |

## E-Add4a-DuckDB (Platform A: `Intel(R) Xeon(R) Platinum 8481C (16 pinned NUMA-0 physical cores)`, DuckDB `2.0.1`, pinned=`2`, pre_idle_ge95=`True` (`100.0%`), post_idle_ge95=`True` (`99.0%`))
- DuckDB `ENCODE-W1_k562_by_chrom` `direct_grp`: status=OK ms=1417.093 IE_JOIN=0 HASH_JOIN=3 maxEst=117675143539606 actMax=102007
- DuckDB `ENCODE-W1_k562_by_chrom` `consolidated_grp`: status=OK ms=1397.368 IE_JOIN=0 HASH_JOIN=3 maxEst=117658592688424 actMax=102022
- DuckDB `ENCODE-W1_k562_by_chrom` `wedge_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=7 maxEst=1182816175818534 actMax=None
- DuckDB `ENCODE-W2_k562_genome` `direct_grp`: status=OK ms=9460.569 IE_JOIN=0 HASH_JOIN=3 maxEst=237233089375847136 actMax=102016
- DuckDB `ENCODE-W2_k562_genome` `consolidated_grp`: status=OK ms=9261.271 IE_JOIN=0 HASH_JOIN=3 maxEst=237184802761558496 actMax=102016
- DuckDB `ENCODE-W2_k562_genome` `wedge_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=7 maxEst=44763775591392 actMax=None
- DuckDB `ENCODE-W2_k562_genome` `direct_nogrp`: status=OK ms=51.174 IE_JOIN=3 HASH_JOIN=0 maxEst=44481204257971336 actMax=102016
- DuckDB `ENCODE-W2_k562_genome` `consolidated_nogrp`: status=OK ms=58.532 IE_JOIN=3 HASH_JOIN=0 maxEst=44472150517792216 actMax=102024
- DuckDB `ENCODE-W2_k562_genome` `wedge_nogrp`: status=OK ms=69.574 IE_JOIN=4 HASH_JOIN=3 maxEst=20926670197357 actMax=102023
- DuckDB `BORG-W3_dyn_by_job` `direct_grp`: status=OK ms=694.577 IE_JOIN=0 HASH_JOIN=3 maxEst=142016730 actMax=16199004
- DuckDB `BORG-W3_dyn_by_job` `consolidated_grp`: status=OK ms=457.86 IE_JOIN=0 HASH_JOIN=3 maxEst=141934666 actMax=7183502
- DuckDB `BORG-W3_dyn_by_job` `wedge_grp`: status=OK ms=14019.683 IE_JOIN=0 HASH_JOIN=7 maxEst=1236640228 actMax=361480324
- DuckDB `BORG-W4_all_by_machine` `direct_grp`: status=OK ms=8.356 IE_JOIN=0 HASH_JOIN=3 maxEst=104198 actMax=33674
- DuckDB `BORG-W4_all_by_machine` `consolidated_grp`: status=OK ms=15.682 IE_JOIN=0 HASH_JOIN=3 maxEst=104198 actMax=20363
- DuckDB `BORG-W4_all_by_machine` `wedge_grp`: status=OK ms=19.862 IE_JOIN=0 HASH_JOIN=7 maxEst=104198 actMax=133464
- DuckDB `TLC-W3_1d_by_PU_DO` `direct_grp`: status=OK ms=9.836 IE_JOIN=0 HASH_JOIN=3 maxEst=1287124 actMax=28662
- DuckDB `TLC-W3_1d_by_PU_DO` `consolidated_grp`: status=OK ms=16.688 IE_JOIN=0 HASH_JOIN=3 maxEst=1286933 actMax=32898
- DuckDB `TLC-W3_1d_by_PU_DO` `wedge_grp`: status=OK ms=28.863 IE_JOIN=0 HASH_JOIN=7 maxEst=945669 actMax=37466
- DuckDB `TLC-W2_1d_peak_by_PU` `direct_grp`: status=OK ms=6890.901 IE_JOIN=0 HASH_JOIN=3 maxEst=239704377 actMax=131677411
- DuckDB `TLC-W2_1d_peak_by_PU` `consolidated_grp`: status=OK ms=9623.848 IE_JOIN=0 HASH_JOIN=3 maxEst=239540635 actMax=125778476
- DuckDB `TLC-W2_1d_peak_by_PU` `wedge_grp`: status=OK ms=1016.323 IE_JOIN=0 HASH_JOIN=7 maxEst=7122572732 actMax=8237233
- DuckDB `TLC-W4_1d_peak_citywide` `direct_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=239704377778358 actMax=None
- DuckDB `TLC-W4_1d_peak_citywide` `consolidated_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=239472812411382 actMax=None
- DuckDB `TLC-W4_1d_peak_citywide` `wedge_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=7 maxEst=168619299010 actMax=None
- DuckDB `TLC-W4_1d_peak_citywide` `direct_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=52435332639015 actMax=None
- DuckDB `TLC-W4_1d_peak_citywide` `consolidated_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=52384677714990 actMax=None
- DuckDB `TLC-W4_1d_peak_citywide` `wedge_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=4 HASH_JOIN=3 maxEst=258651603257 actMax=None
- DuckDB `TLC-W7_1d_citywide` `direct_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=135088401012127664 actMax=None
- DuckDB `TLC-W7_1d_citywide` `consolidated_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=135068384186995888 actMax=None
- DuckDB `TLC-W7_1d_citywide` `wedge_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=7 maxEst=13372970718710 actMax=None
- DuckDB `TLC-W7_1d_citywide` `direct_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=28143416877526596 actMax=None
- DuckDB `TLC-W7_1d_citywide` `consolidated_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=28139246705624144 actMax=None
- DuckDB `TLC-W7_1d_citywide` `wedge_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=4 HASH_JOIN=3 maxEst=15507693216256 actMax=None
- DuckDB `BTS-W1_1d_by_carrier` `direct_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=14540953635 actMax=None
- DuckDB `BTS-W1_1d_by_carrier` `consolidated_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=14525395220 actMax=None
- DuckDB `BTS-W1_1d_by_carrier` `wedge_grp`: status=OK ms=9919.341 IE_JOIN=0 HASH_JOIN=7 maxEst=777103313452 actMax=164238256
- DuckDB `BTS-W6_1mo_delayed15_citywide` `direct_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=461151660367771968 actMax=None
- DuckDB `BTS-W6_1mo_delayed15_citywide` `consolidated_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=461058282498551360 actMax=None
- DuckDB `BTS-W6_1mo_delayed15_citywide` `wedge_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=7 maxEst=37353523789078 actMax=None
- DuckDB `BTS-W6_1mo_delayed15_citywide` `direct_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=69172749055165800 actMax=None
- DuckDB `BTS-W6_1mo_delayed15_citywide` `consolidated_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=69161912291712088 actMax=None
- DuckDB `BTS-W6_1mo_delayed15_citywide` `wedge_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=4 HASH_JOIN=3 maxEst=82777892108301 actMax=None
- DuckDB `BORG-W1_dyn_cellwide` `direct_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=2703169592683856 actMax=None
- DuckDB `BORG-W1_dyn_cellwide` `consolidated_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=3 maxEst=2573950035098112 actMax=None
- DuckDB `BORG-W1_dyn_cellwide` `wedge_grp`: status=TIMEOUT ms=15000.0 IE_JOIN=0 HASH_JOIN=7 maxEst=507122717587 actMax=None
- DuckDB `BORG-W1_dyn_cellwide` `direct_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=405475438902578 actMax=None
- DuckDB `BORG-W1_dyn_cellwide` `consolidated_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=3 HASH_JOIN=0 maxEst=386979851157495 actMax=None
- DuckDB `BORG-W1_dyn_cellwide` `wedge_nogrp`: status=TIMEOUT ms=15000.0 IE_JOIN=4 HASH_JOIN=3 maxEst=1123817660774 actMax=None

## E-Add4a-SQLite3 (Platform B: `Dual AMD EPYC 9654 96-Core Processor (16 pinned CPU cores)`, SQLite `3.53.2 2026-06-03 19:12:13 d6e03d8c777cfa2d35e3b60d8ec3e0187f3e9f99d8e2ee9cac695fd6fcdf1a24 (64-bit)`)
| Workload | direct_raw | direct_indexed | consolidated_indexed | wedge_indexed |
|---|---|---|---|---|
| TLC-W7_1d_citywide | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BTS-W6_1mo_delayed15_citywide | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BORG-W1_dyn_cellwide | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BORG-W2_dyn_by_hw_tier | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BORG-W3_dyn_by_job | TIMEOUT (15000.0ms) | OK (9479.2ms EXACT) | OK (7693.0ms EXACT) | TIMEOUT (15000.0ms) |
| BORG-W4_all_by_machine | OK (100.5ms EXACT) | OK (73.4ms EXACT) | OK (80.5ms EXACT) | OK (132.3ms EXACT) |
| TLC-W4_1d_peak_citywide | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BTS-W1_1d_by_carrier | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BTS-W2_7d_by_carrier | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BTS-W5_1mo_delayed15_by_carrier | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| TLC-W2_1d_peak_by_PU | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | OK (12952.1ms EXACT) |
| TLC-W6_7d_by_PU | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| TLC-W1_1d_by_PU | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BTS-W3_7d_by_origin | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| TLC-W5_1mo_airport_by_day | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| BTS-W4_7d_by_carrier_origin | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | OK (8194.3ms EXACT) |
| TLC-W3_1d_by_PU_DO | OK (197.1ms EXACT) | OK (19.7ms EXACT) | OK (173.8ms EXACT) | OK (121.3ms EXACT) |
| ENCODE-W1_k562_by_chrom | TIMEOUT (15000.0ms) | OK (11233.7ms EXACT) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| ENCODE-W2_k562_genome | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| TLC-W8_3wk_by_PU | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| ENCODE-W3_k562_cis50kb | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| ENCODE-W4_k562_tad500kb | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |
| ENCODE-W5_k562_cohesin_tad250kb | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) | TIMEOUT (15000.0ms) |

## E-Add4b: Timestamp Quantization Phase Transition (`1s -> 900s`)
- Note: Timestamp quantization coarsens interval endpoints (`[s, e)` snapped to `q`), which increases raw `C4` join multiplicity (compare `Total C4` across `q`); `q=900s` vs `q=1s` runtime ratios reflect regime compression rather than invariant output counts.
| Workload | q (s) | Distinct | After NRC | NRC Ratio | Total C4 | Pure No-NRC (ms) | Pure-v3 +NRC (ms) | Hybrid-v3 (ms) | OppR+GS (ms) | FS+GS (ms) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| TLC-W7_1d_citywide | 1 | 118,760 | 117,693 | 1.01x | 14498310281157 | 116.00 | 125.00 | 126.00 | 1560.00 | >5000.00 |
| TLC-W7_1d_citywide | 5 | 117,170 | 115,978 | 1.01x | 14600949798677 | 84.90 | 93.40 | 93.80 | 780.00 | >5000.00 |
| TLC-W7_1d_citywide | 15 | 105,393 | 104,051 | 1.01x | 14859603984955 | 63.30 | 69.70 | 70.20 | 462.00 | >5000.00 |
| TLC-W7_1d_citywide | 60 | 42,543 | 41,874 | 1.02x | 16076770798559 | 22.40 | 24.50 | 25.00 | 74.60 | >5000.00 |
| TLC-W7_1d_citywide | 300 | 5,284 | 5,187 | 1.02x | 23857709807634 | 4.27 | 4.57 | 4.61 | 3.35 | 28.30 |
| TLC-W7_1d_citywide | 900 | 1,207 | 1,172 | 1.03x | 53235513997238 | 2.46 | 2.49 | 2.18 | 2.15 | 3.73 |
| TLC-W1_1d_by_PU | 1 | 118,891 | 96,477 | 1.23x | 339622137 | 81.50 | 85.40 | 82.70 | 49.50 | 150.00 |
| TLC-W1_1d_by_PU | 5 | 118,837 | 96,461 | 1.23x | 342034717 | 80.80 | 84.30 | 81.90 | 49.40 | 149.00 |
| TLC-W1_1d_by_PU | 15 | 118,406 | 96,305 | 1.23x | 347989627 | 77.80 | 82.20 | 81.70 | 48.80 | 148.00 |
| TLC-W1_1d_by_PU | 60 | 111,911 | 92,465 | 1.21x | 376377454 | 65.40 | 70.20 | 70.50 | 39.20 | 125.00 |
| TLC-W1_1d_by_PU | 300 | 63,990 | 54,670 | 1.17x | 557268410 | 30.90 | 33.10 | 33.80 | 15.30 | 32.50 |
| TLC-W1_1d_by_PU | 900 | 32,008 | 25,987 | 1.23x | 1235347563 | 14.70 | 15.50 | 8.68 | 6.89 | 9.05 |
| TLC-W4_1d_peak_citywide | 1 | 27,098 | 26,440 | 1.02x | 6239715821593 | 22.10 | 22.50 | 22.60 | 99.40 | >5000.00 |
| TLC-W4_1d_peak_citywide | 5 | 26,557 | 25,405 | 1.04x | 6283224653483 | 15.70 | 16.80 | 16.80 | 55.40 | >5000.00 |
| TLC-W4_1d_peak_citywide | 15 | 22,743 | 21,183 | 1.07x | 6393954405227 | 10.40 | 11.00 | 11.00 | 36.90 | >5000.00 |
| TLC-W4_1d_peak_citywide | 60 | 7,009 | 6,230 | 1.12x | 6918335578218 | 2.90 | 3.19 | 3.20 | 4.02 | 2010.00 |
| TLC-W4_1d_peak_citywide | 300 | 730 | 627 | 1.16x | 10261122790954 | 0.57 | 0.60 | 0.43 | 0.42 | 3.37 |
| TLC-W4_1d_peak_citywide | 900 | 155 | 129 | 1.20x | 22798548808277 | 0.39 | 0.40 | 0.35 | 0.36 | 0.42 |
| TLC-W2_1d_peak_by_PU | 1 | 27,148 | 22,469 | 1.21x | 131677411 | 16.40 | 17.00 | 6.62 | 6.62 | 40.70 |
| TLC-W2_1d_peak_by_PU | 5 | 27,133 | 22,450 | 1.21x | 132643206 | 16.00 | 17.00 | 6.52 | 6.55 | 40.80 |
| TLC-W2_1d_peak_by_PU | 15 | 26,978 | 22,370 | 1.21x | 134933299 | 15.10 | 16.00 | 6.34 | 6.41 | 40.30 |
| TLC-W2_1d_peak_by_PU | 60 | 25,027 | 21,054 | 1.19x | 146057856 | 12.10 | 13.20 | 4.91 | 5.08 | 32.60 |
| TLC-W2_1d_peak_by_PU | 300 | 12,192 | 10,432 | 1.17x | 216887827 | 5.11 | 5.42 | 1.84 | 2.00 | 5.79 |
| TLC-W2_1d_peak_by_PU | 900 | 5,290 | 4,325 | 1.22x | 482772755 | 2.30 | 2.34 | 1.38 | 1.01 | 1.31 |
| TLC-W5_1mo_airport_by_day | 1 | 225,228 | 200,419 | 1.12x | 1041135933 | 175.00 | 183.00 | 180.00 | 121.00 | 750.00 |
| TLC-W5_1mo_airport_by_day | 5 | 225,093 | 200,460 | 1.12x | 1049560311 | 168.00 | 177.00 | 176.00 | 122.00 | 757.00 |
| TLC-W5_1mo_airport_by_day | 15 | 223,923 | 199,589 | 1.12x | 1069179618 | 152.00 | 167.00 | 155.00 | 113.00 | 760.00 |
| TLC-W5_1mo_airport_by_day | 60 | 208,197 | 187,376 | 1.11x | 1162443782 | 116.00 | 130.00 | 100.00 | 69.70 | 636.00 |
| TLC-W5_1mo_airport_by_day | 300 | 82,419 | 78,208 | 1.05x | 1749546674 | 40.50 | 44.00 | 26.00 | 19.60 | 102.00 |
| TLC-W5_1mo_airport_by_day | 900 | 24,418 | 23,770 | 1.03x | 4014959988 | 14.00 | 15.40 | 8.64 | 8.05 | 14.90 |
| BTS-W1_1d_by_carrier | 1 | 18,807 | 16,865 | 1.11x | 11266915394 | 11.40 | 12.30 | 9.59 | 8.40 | 656.00 |
| BTS-W1_1d_by_carrier | 5 | 16,669 | 14,836 | 1.12x | 11759940198 | 7.78 | 8.42 | 6.13 | 5.02 | 462.00 |
| BTS-W1_1d_by_carrier | 15 | 10,142 | 8,994 | 1.13x | 13058296195 | 4.03 | 4.41 | 3.08 | 2.28 | 88.60 |
| BTS-W1_1d_by_carrier | 60 | 2,973 | 2,587 | 1.15x | 20136705996 | 1.24 | 1.38 | 0.60 | 0.65 | 2.70 |
| BTS-W1_1d_by_carrier | 300 | 597 | 502 | 1.19x | 92331771816 | 0.46 | 0.46 | 0.32 | 0.31 | 0.32 |
| BTS-W1_1d_by_carrier | 900 | 265 | 245 | 1.08x | 696002747390 | 0.35 | 0.35 | 0.30 | 0.30 | 0.30 |

## E-Add4e: Multi-Axis Stress (Role Imbalance / Pareto Non-Helly / 3-Tier Weight Fallback)
- `tier1_int32_fastpath`: Pure-v3=41.79ms (aux=7.83MB) vs ForcedMask=70.43ms
- `tier2_int64_fastpath`: Pure-v3=41.12ms (aux=9.33MB) vs ForcedMask=70.37ms
- `tier3_bitmask_fallback_2e17`: Pure-v3=70.02ms (aux=15.33MB) vs ForcedMask=70.10ms

## E-Add4c: Zipf Group Skewness Scan
| alpha | Max Ng | Max-Group Share % | Avg deg01 | Hyb 1T (ms) | Naive GrpMT 8T | Snap HybMT 8T | Snap HybMT 16T | OppR+GS (ms) |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.0 | 782 | 0.4% | 2.00 | 20.20 | 5.04 | 2.84 | 1.44 | 33.30 |
| 0.5 | 6,513 | 3.3% | 3.30 | 43.20 | 9.99 | 5.65 | 5.66 | 48.80 |
| 1.0 | 32,494 | 16.2% | 22.00 | 106.00 | 36.00 | 18.00 | 16.20 | 238.00 |
| 1.5 | 79,995 | 40.0% | 96.00 | 167.00 | 97.30 | 41.30 | 42.10 | 955.00 |
| 2.0 | 121,255 | 60.6% | 200.00 | 197.00 | 145.00 | 59.40 | 57.00 | 1990.00 |
| 2.5 | 148,347 | 74.2% | 290.00 | 217.00 | 188.00 | 69.60 | 71.60 | 2880.00 |

## E-Add4d: Real ENCODE_K562 4-Marker Non-Helly Interval-Overlap Witnesses
- Biological & Structural Scope: Uses genuine independent GRCh38 ENCODE K562 BED tracks (`r5`: `H3K4me3, H3K27ac, CTCF, POLR2A, H3K4me1`; 4-marker cycle joins `r0..r3` with `H3K4me1` merged with `H3K27ac` in `r4` enhancer track). These witnesses establish genomic interval-overlap geometry and exact non-Helly C4 counts only; genomic interval overlap alone does not identify causal regulatory direction or temporal ordering.
### DEV Top Non-Helly Witness (`chr17`, Helly gap = `3 bp`, Total signal = `934.34223`)
- `H3K4me3` (`ENCFF860DEC`): `chr17:43483931-43485719` (`Peak_524`, signal=29.802, -log10p=75.73)
- `H3K27ac` (`ENCFF240QQW`): `chr17:43483857-43484692` (`Peak_5823`, signal=25.675, -log10p=67.78)
- `CTCF` (`ENCFF660GHM`): `chr17:43483620-43483928` (`.`, signal=542.297, -log10p=-1.00)
- `POLR2A` (`ENCFF634JRD`): `chr17:43483829-43484240` (`.`, signal=336.568, -log10p=-1.00)
### FROZEN Top Non-Helly Witness (`chr6`, Helly gap = `6 bp`, Total signal = `865.90812`)
- `H3K4me3` (`ENCFF860DEC`): `chr6:35468393-35471484` (`Peak_1517`, signal=15.195, -log10p=61.10)
- `H3K27ac` (`ENCFF240QQW`): `chr6:35468335-35470407` (`Peak_5866`, signal=16.888, -log10p=67.40)
- `CTCF` (`ENCFF660GHM`): `chr6:35468177-35468387` (`.`, signal=375.319, -log10p=-1.00)
- `POLR2A` (`ENCFF634JRD`): `chr6:35468001-35469139` (`.`, signal=458.506, -log10p=-1.00)

## E-Add4f: Boundary Artifact Sensitivity Check (`BORG s>0`, `TLC w<50000`)
| Workload | Rule | Rows (Raw -> Filt) | Drop% | Non-Helly% (Raw -> Filt) | Global Trop (Raw -> Filt) | Hybrid ms (Raw -> Filt) |
|---|---|---|---:|---|---|---|
| BORG-W1_dyn_cellwide | exclude_s_eq_0 (s > 0) | 45,693 -> 45,678 | 0.03% | 13.30% -> 13.30% | 9329 -> 9329 | 8.18 -> 7.46 |
| BORG-W2_dyn_by_hw_tier | exclude_s_eq_0 (s > 0) | 45,693 -> 45,678 | 0.03% | 13.10% -> 13.10% | 8804 -> 8804 | 7.97 -> 7.96 |
| BORG-W3_dyn_by_job | exclude_s_eq_0 (s > 0) | 45,693 -> 45,678 | 0.03% | 7.38% -> 7.38% | 2564 -> 2564 | 0.56 -> 0.55 |
| BORG-W4_all_by_machine | exclude_s_eq_0 (s > 0) | 149,891 -> 149,864 | 0.02% | 43.20% -> 43.20% | 6542 -> 6542 | 1.62 -> 1.58 |
| TLC-W4_1d_peak_citywide | exclude_w_ge_50000 ($500 cap, w < 50000) | 27,583 -> 27,583 | 0.00% | 24.20% -> 24.20% | 53840 -> 53840 | 22.70 -> 22.70 |
| TLC-W7_1d_citywide | exclude_w_ge_50000 ($500 cap, w < 50000) | 120,940 -> 120,937 | 0.00% | 24.50% -> 24.50% | 75020 -> 64870 | 123.00 -> 123.00 |
| TLC-W8_3wk_by_PU | exclude_w_ge_50000 ($500 cap, w < 50000) | 2,245,738 -> 2,245,698 | 0.00% | 24.00% -> 24.00% | 91430 -> 76120 | 1610.00 -> 1620.00 |

