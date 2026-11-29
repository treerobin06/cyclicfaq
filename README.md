# CyclicFAQ: An Interval-Aggregation Dichotomy up to Six Vertices and Pair-Materialization-Free C4 Sweeps (PVLDB Vol. 20)

- **Extended Proof Appendix & Technical Report (`6 pages`)**: [`appendix_proofs.pdf`](appendix_proofs.pdf) (complete inductive proofs of Lemma 1(b), Theorems 1-2, Proposition 3, and Theorem 4 73-state automaton, 101-graph `graph6` ledger, `k=7` 19-core census, differential verification ledger, and 23-workload specifications).
- **Complete Self-Contained Verification Bundle (`v3.1` Release, `104.28 MiB`, 148 files incl. `.gbin` workloads & `libduckdb.dylib`)**: download `S3_CyclicFAQ_public_artifact.zip` from [GitHub Releases (`v3.1`)](https://github.com/treerobin06/cyclicfaq/releases/tag/v3.1) and verify out of the box via `python3 verify_deliverables_v3.py --rerun-cpp` and `python3 test_verifier_negatives_v3.py` (`104/104` negative controls).
- **Note on Repository Size**: Binary `.gbin` workload files (`data_dev/*.gbin`, `data_frozen/*.gbin`) raw compressed BED files (`*.bed.gz`), and `duckdb_ext/vendor/libduckdb.dylib` are excluded from the git tree and packaged in the `v3.1` release ZIP above; dataset generators (`scripts/prepare_*.py`) and all frozen JSON benchmarks remain in git.

---

# CyclicFAQ-v3 Public Artifact Package

Self-contained, zero-escape source, dataset, theory-verification, and benchmark artifact for **CyclicFAQ-v3.1** (exact commutative-semiring interval-graph join algorithms, fine-grained lower bounds, external system baselines, and DuckDB integration).

## 1. Artifact Structure

- `src/`: Core C++17 header-only engine and standalone benchmark/verification suites:
  - `engine_v3.hpp`, `bench_v3.cpp`: Core $C_4$ engine (`Pure-v3` unconditional $O(N\log N)$ sweep and `Hybrid-v3` calibrated 4-arm router with deterministic $O(n\log(2+n))$ per-island work-budget fallback to `Pure-v3`) and benchmark driver (SHA-256 bound to raw JSON results).
  - `test_engine_v3.cpp`: Engine unit & differential test suite (`[V3-T01]`–`[V3-T14]`, including adversarial low-average-degree hub work-budget fallback verification `[V3-T12]`–`[V3-T14]`).
  - `verify_upper_v3.cpp`: Six-semiring upper-bound verifier (`9,265` trials across `9` tags, zero failures, compiled under `-Wall -Wextra -Werror` and ASan/UBSan).
  - `verify_lower_v3.cpp`: Lower-bound reduction & $|V(H)|\le 6$ dichotomy verifier (`4,053` trials across `23` tags, zero failures).
- `duckdb_ext/`: DuckDB v2.0.1 C++ extension (`cyclicfaq_ext.cpp`, `cyclicfaq_duckdb_e2e.cpp`, `cyclicfaq_duckdb_shared.hpp`, `build_ext.sh`) and `vendor/` headers + macOS arm64 `libduckdb.dylib` (in the full archive).
- `data_dev/` & `data_frozen/`: Disjoint DEV and FROZEN `.gbin` workloads across 23 workloads (`4` domains: Google Borg 2011, NYC TLC, US DOT BTS, ENCODE K562 including `ENCODE-W4_k562_tad500kb` and `ENCODE-W5_k562_cohesin_tad250kb`) and split manifests (`borg_manifest.json`, `tlc_bts_manifest.json`, `citywide_manifest.json`, `v3_manifest.json`).
- `raw_data/`: Frozen benchmark JSON payloads (`cpp_v3_dev.json`, `cpp_v3_frozen.json`, `cpp_v3_synth.json`, `patterns_probe_frozen.json`, `duckdb_v3_*.json`, `dev_calibration.json`, `cluster_epyc/*`), raw `ENCODE_K562` `.bed.gz` tracks (`raw_data/domain4/encode_k562/`), and CPU hygiene logs.
- `exp_addons/`: Addon benchmark sources (`addon_bench.cpp`, `ext_bouros_optfs_c4.cpp`, `ext_factorized_c4.cpp`), orchestration scripts (`run_step_c_all.py`, `run_e_add5_external_baselines.py`), and frozen result JSONs (`E-Add1`–`E-Add5` plus `e_add4_duckdb_2x2_threads.json`).
- `theory/`: Formal upper/lower bound proofs (`upper_bounds.md`, `lower_bounds.md`) and $k=7$ structural frontier census (`k7_frontier_summary.md`, `k7_frontier_atlas.json`).
- `scripts/`: Deterministic deliverable builder (`build_deliverables_v3.py`), dataset preparation scripts (`prepare_v3_datasets.py`, `prepare_borg_datasets.py`, `prepare_tlc_bts_datasets.py`), EPYC Stage 2 builder (`build_epyc_stage2_jsons.py`), DuckDB runner (`bench_duckdb_v3.py`), CPU hygiene checker (`check_cpu_hygiene.py`), and graph enumeration scripts (`enumerate_k7_frontier.py`, `search_gadgets.py`).
- Top-level deliverables & verification: `SUMMARY.json`, `results.tsv`, `REPORT.md`, `THEOREMS_AND_PROOFS_V3.md`, `LITERATURE_GATE_V3.md`, `upper_verification.log`, `lower_verification.log`, `verify_deliverables_v3.py`, `test_verifier_negatives_v3.py`, and `SHA256SUMS.txt`.

## 2. Frozen Data Provenance, Regeneration, & Isolation

- **DEV vs. FROZEN Disjointness**: Cost-model parameters (`n_min=128`, `c_wedge=1.20`, `c_opp=0.64`, `c_pure=1.875`) were calibrated strictly on `data_dev/` (`raw_data/dev_calibration.json`). Every `.gbin` pair across DEV and FROZEN is SHA-256 disjoint and separated by time/year/chromosome partitions:
  - `ENCODE_K562` (`ENCODE-W1..W5`): disjoint odd vs. even chromosome splits across ENCODE GRCh38 BED tracks (`raw_data/domain4/encode_k562/*.bed.gz`, plus extended TAD/cohesin tracks). Byte-for-byte regenerable from packaged BED files via `python3 -B scripts/prepare_v3_datasets.py`.
  - `NYC_TLC` (`TLC-W1..W8`) & `US_DOT_BTS` (`BTS-W1..W6`): distinct calendar years (`2024-01` / `2022-07` DEV vs. `2025-01` / `2023-07` FROZEN). Source-to-`.gbin` transformation is fully supplied in `scripts/prepare_tlc_bts_datasets.py` (reads public NYC TLC Parquet and US DOT BTS CSV/ZIP files supplied via `--tlc-dir` / `--bts-dir`); binary `.gbin` files ship pre-generated alongside manifests.
  - `Google_Borg_2011` (`BORG-W1..W4`): disjoint timestamp windows (`t_min_us > t_max_us`: Day 1 vs. Day 6 of `clusterdata-2011-2`). Source-to-`.gbin` transformation is supplied in `scripts/prepare_borg_datasets.py` (reads public Borg `task_usage` / `machine_events` CSV.gz files); compact `.gbin` files ship pre-generated alongside manifests.
- **Platform Separation**: Platform A (16-core Intel Xeon Platinum 8481C NUMA-0 pinned) and Platform B (Dual AMD EPYC 9654 0-GPU cpuset) metrics are stored and summarized independently without cross-platform ratio mixing.
- **Immutable Source Binding**: Frozen JSON payloads bind exact SHA-256 digests of `src/engine_v3.hpp` and `src/bench_v3.cpp` (and `duckdb_ext/*` for DuckDB outputs).

## 3. Route from Frozen Inputs to Headline Timed Runs

1. **Dependencies & Environment**:
   - C++20/C++17 compiler (`clang++` 16+/21+ or `g++` 11+ with `-O3 -march=native -pthread`), Python 3.9.6+, NumPy, DuckDB v2.0.1 C-API (`duckdb_ext/vendor/`).
   - Optional `E-Add5` external systems: PostgreSQL 14.24 (`psql`/`initdb` with `int4range` + GiST), `bgFS` (`ext_bouros_optfs_c4.cpp`), and FAQ-AI/Tziavelis exact factorized baseline (`ext_factorized_c4.cpp`).
   - Resource pinning: 16 clean physical NUMA-0 cores (`taskset -c <clean_cores>` / `numactl` when kernel-permitted) on `>=95%` idle cores for Platform A; 0-GPU cpuset (`SLURM` `--cpus-per-task=64`) on Platform B.
2. **Headline Timing Commands** (run from artifact root after compiling `bench_v3` and `duckdb_ext/build_ext.sh`):
   ```bash
   # Platform A: calibration strictly on DEV, then frozen + synthetic evaluation
   ./bench_v3 calibrate data_dev raw_data/dev_calibration.json --stage2 --reps 3
   ./bench_v3 run data_dev raw_data/cpp_v3_dev.json 128 1.2 0.64 1.875 --reps 3 --base-timeout 10
   ./bench_v3 run data_frozen raw_data/cpp_v3_frozen.json 128 1.2 0.64 1.875 --reps 3 --base-timeout 10
   ./bench_v3 synth raw_data/cpp_v3_synth.json 128 1.2 0.64 1.875 --base-timeout 5 --threads 1,8,16
   python3 -B exp_addons/scripts/run_e_add5_external_baselines.py --root . --out-json exp_addons/results/e_add5_external_baselines_xeon.json

   # Platform B: DuckDB 2.0.1 native E2E, SQL 3-rep + 2x2 thread grid, addons & 64T scale
   python3 -B scripts/bench_duckdb_v3.py --split frozen --threads 1,8,16 --reps-fast 3 --sql-reps 3 --timeout-sec 15 --n-min 128 --c-wedge 1.2 --c-opp 0.64 --c-pure 1.875 --thread-grid-2x2 --out-json raw_data/duckdb_v3_frozen.json
   python3 -B exp_addons/scripts/run_step_c_all.py --root . --data-dir data_frozen --res-dir exp_addons/results
   ```

## 4. Verification & Rebuild Commands

All Python scripts are compatible with Python 3.9.6+ (`-B` and `-OB` modes, zero bare `assert`, zero PEP 604 `X | Y` type unions). Run from the artifact root directory:

```bash
# 1. Full end-to-end audit + cleanroom C++ recompile & rerun (bench_v3, test_engine_v3,
#    verify_upper_v3, verify_lower_v3, addon_bench, duckdb_ext/build_ext.sh, and cleanroom rebuild)
python3 -B verify_deliverables_v3.py --root . --rerun-cpp

# 2. Audit in optimized bytecode mode (-OB, verifying zero assert-reliance)
python3 -OB verify_deliverables_v3.py --root .

# 3. Negative-control tamper suite
python3 -B test_verifier_negatives_v3.py

# 4. Programmatically rebuild SUMMARY.json, results.tsv, and REPORT.md from frozen inputs
python3 -B scripts/build_deliverables_v3.py --root . --out-dir .
```

## 5. Full Archive vs. Web Lightweight Archive (`libduckdb.dylib`)

- **`S3_CyclicFAQ_public_artifact.zip` (Full Archive)**: Includes the vendored macOS arm64 shared library `duckdb_ext/vendor/libduckdb.dylib` (~62 MB uncompressed) so `duckdb_ext/build_ext.sh` and `verify_deliverables_v3.py --rerun-cpp` run offline out-of-the-box on macOS arm64.
- **`S3_CyclicFAQ_public_artifact_web.zip` (Web Lightweight Archive, < 100 MB)**: Identical source, datasets, logs, scripts, and manifests, omitting only `duckdb_ext/vendor/libduckdb.dylib` to satisfy web upload limits.
- **Linux / Lightweight Build Instructions**: On Linux (`x86_64` or `aarch64`), fetch/verify the pinned DuckDB v2.0.1 shared library outside the source tree or pass a local directory:
  ```bash
  bash duckdb_ext/build_ext.sh --fetch-linux-lib
  # or: bash duckdb_ext/build_ext.sh --libduckdb-dir /path/to/duckdb_v2_0_1
  ```
