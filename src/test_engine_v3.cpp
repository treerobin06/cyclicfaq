#include "engine_v3.hpp"

#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace cyclicfaq_v3;

static inline bool ov(const Iv& a, const Iv& b) {
    return std::max(a.s, b.s) < std::min(a.e, b.e);
}

static ProductResult bf_c4(const std::array<std::vector<Iv>, 4>& R) {
    __int128 cnt = 0;
    TropVal best{false, 0};
    for (const auto& a : R[0]) if (a.e > a.s) {
        for (const auto& b : R[1]) if (b.e > b.s && ov(a, b)) {
            for (const auto& c : R[2]) if (c.e > c.s && ov(b, c)) {
                for (const auto& d : R[3]) if (d.e > d.s && ov(c, d) && ov(d, a)) {
                    cnt += 1;
                    __int128 sum = (__int128)a.w + (__int128)b.w + (__int128)c.w + (__int128)d.w;
                    best = tv_max(best, tv_of(clamp_i64(sum)));
                }
            }
        }
    }
    return {cnt, best};
}

static void check_eq(const ProductResult& got, const ProductResult& exp, const std::string& ctx) {
    if (got.count != exp.count || got.trop != exp.trop) {
        die(ctx + ": got=(" + to_str_i128(got.count) + ", ok=" + std::to_string(got.trop.ok) +
            " val=" + std::to_string(got.trop.val) + ") vs exp=(" + to_str_i128(exp.count) +
            ", ok=" + std::to_string(exp.trop.ok) + " val=" + std::to_string(exp.trop.val) + ")");
    }
}

static void run_shared_leaf_deletion_adversarial() {
    // Multiple B and D sharing identical compressed e=100, exiting at staggered s
    // where HUGE weights exit FIRST and smaller/negative weights remain!
    std::array<std::vector<Iv>, 4> R;
    R[0] = {{90, 110, 0, 10}, {70, 95, 1, 20}, {50, 75, 2, 30}, {30, 55, 3, 40}, {10, 35, 4, 50}, {80, 100, 5, 60}};
    R[1] = {{80, 100, 0, 50000}, {60, 100, 1, 1000}, {40, 100, 2, 100}, {20, 100, 3, -500}, {20, 100, 4, -700}};
    R[2] = {{15, 120, 0, 7}, {55, 100, 1, 9}, {75, 105, 2, 11}, {99, 105, 3, 13}};
    R[3] = {{85, 100, 0, 80000}, {65, 100, 1, 2000}, {35, 100, 2, -300}, {10, 100, 3, -900}};

    auto exp = bf_c4(R);
    GroupData g; g.grp_id = 1; g.total_n = 19; g.max_dur = 105; g.r4 = R;
    std::vector<GroupData> gs = {g};
    std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
    CostModelParams cmp;
    for (int ek = ENG_PURE_V3; ek <= ENG_SWEEP_CSR_GS; ++ek) {
        run_engine_1t(gs, ek, cmp, 60.0, oc, ot, to);
        if (to) die("Unexpected timeout in shared_leaf_adversarial");
        check_eq({oc[0], ot[0]}, exp, "SharedLeaf_eng_" + std::to_string(ek));
    }

    // Also test all 4 rotations explicitly with extreme negative weights (-2e17)
    for (int rot = 0; rot < 4; ++rot) {
        std::array<std::vector<Iv>, 4> RR;
        for (int k = 0; k < 4; ++k) {
            RR[k] = R[(k + rot) & 3];
            for (auto& x : RR[k]) x.w = (x.w > 0) ? (x.w - 200000000000000000LL) : (x.w - 250000000000000000LL);
        }
        auto exp_r = bf_c4(RR);
        GroupData gr; gr.grp_id = 1; gr.total_n = 19; gr.max_dur = 105; gr.r4 = RR;
        run_engine_1t({gr}, ENG_PURE_V3, cmp, 60.0, oc, ot, to);
        check_eq({oc[0], ot[0]}, exp_r, "SharedLeaf_ExtremeNeg_rot_" + std::to_string(rot));
    }
    std::cout << "[V3-T01] Shared-leaf prefix deletion + staggered weights + -2e17 ties: PASS\n";
}

static void run_sentinel_boundary_and_overflow_tests() {
    CostModelParams cmp;
    std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;

    // 1. Exact 5e7 (int32 fastpath), 1e15 (int64 fastpath) vs +1 fallbacks + negative sentinel edges
    std::vector<int64_t> bases = {
        50000000LL,            // +5e7 (int32 fastpath boundary)
        -50000000LL,           // -5e7 (int32 fastpath min boundary: sum = -1.5e8 > -2e8)
        50000001LL,            // +5e7+1 (int64 fastpath fallback)
        -50000001LL,           // -5e7-1 (int64 fastpath fallback)
        1000000000000000LL,    // +1e15 (fastpath boundary)
        -1000000000000000LL,   // -1e15 (fastpath min boundary: sum = -3e15)
        1000000000000001LL,    // +1e15+1 (bitmask fallback)
        -1000000000000001LL,   // -1e15-1 (bitmask fallback)
        -200000000000000000LL, // -2e17 (bitmask fallback)
        200000000000000000LL,  // +2e17 (bitmask fallback)
        std::numeric_limits<int64_t>::min() / 8,
        std::numeric_limits<int64_t>::max() / 8
    };
    for (size_t bi = 0; bi < bases.size(); ++bi) {
        GroupData g; g.grp_id = 7;
        for (int r = 0; r < 4; ++r) {
            g.r4[r].push_back({0, 10, r * 3, bases[bi]});
            g.r4[r].push_back({5, 15, r * 3 + 1, (r & 1) ? -bases[bi] : bases[bi]});
            g.r4[r].push_back({0, 2, r * 3 + 2, bases[bi]});
        }
        g.total_n = 12; g.max_dur = 15;
        auto exp = bf_c4(g.r4);
        for (int ek : {ENG_PURE_V3, ENG_HYBRID_V3, ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS}) {
            run_engine_1t({g}, ek, cmp, 60.0, oc, ot, to);
            check_eq({oc[0], ot[0]}, exp, "SentinelBoundary_" + std::to_string(bi) + "_ek_" + std::to_string(ek));
        }
    }

    // 2. Signed INT32_MIN..INT32_MAX coordinates in LSD Radix Sort
    {
        GroupData g; g.grp_id = 1;
        int32_t mn = std::numeric_limits<int32_t>::min() + 10;
        int32_t mx = std::numeric_limits<int32_t>::max() - 10;
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < 120; ++i) {
                int32_t s = (i % 3 == 0) ? mn + i : (i % 3 == 1 ? -50 + i : mx - 200 + i);
                int32_t e = s + 25;
                g.r4[r].push_back({s, e, i, (int64_t)(i - 60) * 1000LL});
            }
        }
        g.total_n = 480; g.max_dur = 25;
        auto exp = bf_c4(g.r4);
        for (int ek = ENG_PURE_V3; ek <= ENG_SWEEP_CSR_GS; ++ek) {
            run_engine_1t({g}, ek, cmp, 60.0, oc, ot, to);
            check_eq({oc[0], ot[0]}, exp, "SignedExtremeCoords_ek_" + std::to_string(ek));
        }
    }

    // 3. Large multiplicities triggering uint64 -> __int128 cbd path
    {
        std::array<std::vector<IvClass>, 4> R;
        for (int r = 0; r < 4; ++r) {
            R[r].push_back({0, 10, 2000000, 100});
            R[r].push_back({5, 15, 3000000, 200});
        }
        std::array<Span<const IvClass>, 4> sp = {R[0], R[1], R[2], R[3]};
        ScratchArena ar;
        auto res = c4_pure_island_v3(sp, ar);
        __int128 exp_c = (__int128)5000000 * 5000000 * 5000000 * 5000000;
        if (res.count != exp_c || !res.trop.ok || res.trop.val != 800) {
            die("Large multiplicity __int128 test failed");
        }
    }
    std::cout << "[V3-T02] Sentinel 1e15/1e15+1/-2e17, INT32_MIN..MAX radix, __int128 mult: PASS\n";
}

static void run_random_all_engines_vs_bf() {
    std::mt19937_64 rng(20261125ULL);
    CostModelParams cmp;
    cmp.n_min = 12; // exercise all hybrid arms on small tests too!

    for (int trial = 0; trial < 400; ++trial) {
        int ng = 1 + (int)(rng() % 4);
        std::vector<GroupData> gs(ng);
        std::vector<ProductResult> exps(ng);
        bool extreme_w = (trial % 5 == 0);
        bool identical_iv = (trial % 7 == 0);
        int dom_max = (trial % 3 == 0) ? 12 : 60;

        for (int gi = 0; gi < ng; ++gi) {
            gs[gi].grp_id = gi * 10 + 3;
            for (int r = 0; r < 4; ++r) {
                int nr = 1 + (int)(rng() % 8);
                for (int i = 0; i < nr; ++i) {
                    int32_t s = identical_iv ? 0 : (int32_t)(rng() % dom_max) - 10;
                    int32_t len = identical_iv ? 2 : (1 + (int32_t)(rng() % 15));
                    int64_t w = extreme_w
                        ? ((int64_t)(rng() % 11) - 5) * 200000000000000000LL
                        : ((int64_t)(rng() % 201) - 100);
                    gs[gi].r4[r].push_back({s, s + len, i, w});
                    gs[gi].total_n++;
                    if (len > gs[gi].max_dur) gs[gi].max_dur = len;
                }
            }
            exps[gi] = bf_c4(gs[gi].r4);
        }

        for (int ek = ENG_PURE_V3; ek <= ENG_SWEEP_CSR_GS; ++ek) {
            std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
            run_engine_1t(gs, ek, cmp, 60.0, oc, ot, to);
            for (int gi = 0; gi < ng; ++gi) {
                check_eq({oc[gi], ot[gi]}, exps[gi],
                         "RandBF_t" + std::to_string(trial) + "_ek" + std::to_string(ek));
            }
        }
        // Check MT 2T, 4T, 8T (Hybrid, Pure, and Parallel Baselines)
        for (int nt : {2, 4, 8}) {
            for (bool pm : {true, false}) {
                std::vector<__int128> oc; std::vector<TropVal> ot;
                run_mt_wall(gs, pm, cmp, nt, oc, ot);
                for (int gi = 0; gi < ng; ++gi) {
                    check_eq({oc[gi], ot[gi]}, exps[gi],
                             "RandMT_t" + std::to_string(trial) + "_nt" + std::to_string(nt));
                }
            }
            for (int ek : {ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_GS}) {
                std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
                run_baseline_mt_wall(gs, ek, nt, 60.0, oc, ot, to);
                if (to) die("RandBaseMT unexpected timeout");
                for (int gi = 0; gi < ng; ++gi) {
                    check_eq({oc[gi], ot[gi]}, exps[gi],
                             "RandBaseMT_t" + std::to_string(trial) + "_ek" + std::to_string(ek) + "_nt" + std::to_string(nt));
                }
            }
        }
    }
    std::cout << "[V3-T03] 400 random adversarial multi-group trials (all 12 engines + 1T/2T/4T/8T vs O(N^4) BF): PASS\n";
}

static void run_snapshot_parallel_stress() {
    std::mt19937_64 rng(777888999ULL);
    // Test medium/large tie-heavy island directly across P = 1, 2, 4, 8, 16 chunks + full run_mt_wall
    std::array<std::vector<Iv>, 4> R;
    for (int r = 0; r < 4; ++r) {
        for (int i = 0; i < 600; ++i) {
            int32_t s = (int32_t)(rng() % 40) * 5;
            int32_t e = s + (1 + (int32_t)(rng() % 12)) * 5;
            int64_t w = (i % 9 == 0) ? -200000000000000000LL : (int64_t)(rng() % 10000) - 5000;
            R[r].push_back({s, e, i, w});
        }
    }
    std::array<std::vector<IvClass>, 4> cls;
    for (int r = 0; r < 4; ++r) cls[r] = consolidate_by_s(R[r]);
    std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
    ScratchArena ar;
    auto ref = c4_prod_cls_raw(sp, ar);

    // Direct snapshot chunk sweep check for P in {1, 2, 4, 8, 16}
    for (int P : {1, 2, 4, 8, 16}) {
        __int128 tot = 0;
        TropVal best{false, 0};
        for (int p = 0; p < 4; ++p) {
            int a = p, b = (p + 1) & 3, c = (p + 2) & 3, d = (p + 3) & 3;
            PreparedRotation rot;
            if (prepare_c4_rotation(sp[a], sp[b], sp[c], sp[d], a, b, c, d, ar,
                                    rot.n_leaves, rot.use_fast, rot.use_w32, rot.use_u32_sub, rot.use_u64_res, rot.evs)) {
                build_rotation_snapshots(rot, P);
                for (size_t ci = 0; ci + 1 < rot.chunk_starts.size(); ++ci) {
                    auto cr = execute_prepared_chunk(rot, ci, ar, 0, nullptr);
                    tot += cr.count;
                    best = tv_max(best, cr.trop);
                }
            }
        }
        check_eq({tot, best}, ref, "SnapshotSweep_P" + std::to_string(P));
    }

    // Also test full run_mt_wall on a 12,000-row single group to exercise single_large_dom snapshot path!
    GroupData big; big.grp_id = 1; big.max_dur = 200;
    for (int r = 0; r < 4; ++r) {
        for (int i = 0; i < 3000; ++i) {
            int32_t s = (int32_t)(rng() % 500);
            int32_t e = s + 1 + (int32_t)(rng() % 100);
            int64_t w = (int64_t)(rng() % 20000) - 10000;
            big.r4[r].push_back({s, e, i, w});
            big.total_n++;
        }
    }
    std::vector<GroupData> bgs = {big};
    std::vector<__int128> c1, cm; std::vector<TropVal> t1, tm; bool to = false;
    CostModelParams cmp;
    run_engine_1t(bgs, ENG_PURE_V3, cmp, 60.0, c1, t1, to);
    for (int nt : {2, 4, 8, 16}) {
        for (bool pm : {true, false}) {
            run_mt_wall(bgs, pm, cmp, nt, cm, tm);
            check_eq({cm[0], tm[0]}, {c1[0], t1[0]},
                     "BigSnapshotMT_nt" + std::to_string(nt) + "_pm" + std::to_string(pm));
        }
    }
    // Single-island (>4000 rows, deg~15) parallel baseline test across 2T/4T/8T/16T
    GroupData bbase; bbase.grp_id = 2; bbase.max_dur = 60;
    for (int r = 0; r < 4; ++r) {
        for (int i = 0; i < 1500; ++i) {
            int32_t s = (int32_t)(rng() % 5000);
            int32_t e = s + 1 + (int32_t)(rng() % 50);
            int64_t w = (int64_t)(rng() % 20000) - 10000;
            bbase.r4[r].push_back({s, e, i, w});
            bbase.total_n++;
        }
    }
    std::vector<GroupData> bbgs = {bbase};
    std::vector<__int128> bc1, bcm; std::vector<TropVal> bt1, btm;
    run_engine_1t(bbgs, ENG_PURE_V3, cmp, 60.0, bc1, bt1, to);
    for (int nt : {2, 4, 8, 16}) {
        for (int ek : {ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_GS}) {
            bool bto = false;
            run_baseline_mt_wall(bbgs, ek, nt, 60.0, bcm, btm, bto);
            if (bto) die("BigSnapshotBaseMT unexpected timeout");
            check_eq({bcm[0], btm[0]}, {bc1[0], bt1[0]},
                     "BigSnapshotBaseMT_ek" + std::to_string(ek) + "_nt" + std::to_string(nt));
        }
    }
    std::cout << "[V3-T04] Snapshot-Seeded Parallel Sweep (P=1,2,4,8,16 + 12k single-group 2T/4T/8T/16T + MT Baselines): PASS\n";
}

static void run_multipattern_quantile_witness_tests() {
    std::mt19937_64 rng(135792468ULL);
    for (int t = 0; t < 160; ++t) {
        std::array<std::vector<Iv>, 6> R;
        bool all_same = (t % 16 == 0);
        int dom = (t % 4 == 0) ? 4 : 30;
        for (int k = 0; k < 6; ++k) {
            int nk = 3 + (int)(rng() % 5);
            for (int i = 0; i < nk; ++i) {
                int32_t s = all_same ? 0 : (int32_t)(rng() % dom);
                int32_t e = all_same ? 2 : (s + 1 + (int32_t)(rng() % (dom == 4 ? 3 : 10)));
                int64_t w = (int64_t)(rng() % 100) - 30;
                R[k].push_back({s, e, i, w});
            }
        }
        std::array<std::vector<Iv>, 4> R4 = {R[0], R[1], R[2], R[3]};
        std::array<std::vector<Iv>, 5> R5 = {R[0], R[1], R[2], R[3], R[4]};

        // Diamond brute force: C4 + (1,3)
        __int128 bf_dia = 0;
        for (auto& a : R[0]) for (auto& b : R[1]) if (ov(a, b))
            for (auto& c : R[2]) if (ov(b, c))
                for (auto& d : R[3]) if (ov(c, d) && ov(d, a) && ov(b, d)) bf_dia++;
        if (diamond_count_exact(R4) != bf_dia) die("Diamond mismatch");

        // W4 brute force: C4(0,1,2,3) + Apex 4 connected to all 4
        __int128 bf_w4 = 0;
        for (auto& a : R[0]) for (auto& b : R[1]) if (ov(a, b))
            for (auto& c : R[2]) if (ov(b, c))
                for (auto& d : R[3]) if (ov(c, d) && ov(d, a))
                    for (auto& x : R[4]) if (ov(x, a) && ov(x, b) && ov(x, c) && ov(x, d)) bf_w4++;
        if (w4_count_exact(R5) != bf_w4) die("W4 mismatch");

        // K23 brute force: U={0,1}, V={2,3,4}
        __int128 bf_k23 = 0;
        for (auto& u0 : R[0]) for (auto& u1 : R[1]) {
            __int128 p = 1;
            for (int v = 2; v < 5; ++v) {
                int cnt = 0;
                for (auto& y : R[v]) if (ov(u0, y) && ov(u1, y)) cnt++;
                p *= cnt;
            }
            bf_k23 += p;
        }
        if (k23_count_exact(R5) != bf_k23) die("K23 mismatch");

        // K23+e & K5-P3 brute force
        __int128 bf_k23e = 0, bf_k5p3 = 0;
        for (auto& u0 : R[0]) for (auto& u1 : R[1]) {
            int c4 = 0; for (auto& z : R[4]) if (ov(u0, z) && ov(u1, z)) c4++;
            int c23 = 0;
            for (auto& x : R[2]) if (ov(u0, x) && ov(u1, x))
                for (auto& y : R[3]) if (ov(u0, y) && ov(u1, y) && ov(x, y)) c23++;
            bf_k23e += (__int128)c23 * c4;
            if (ov(u0, u1)) bf_k5p3 += (__int128)c23 * c4;
        }
        if (clique_cograph5_count_exact(R5, false) != bf_k23e) die("K23+e mismatch");
        if (clique_cograph5_count_exact(R5, true) != bf_k5p3) die("K5-P3 mismatch");

        // K33 & (K2+K2) vee K2 brute force (on trimmed sizes <= 4)
        std::array<std::vector<Iv>, 6> Rs;
        for (int k = 0; k < 6; ++k) {
            for (size_t i = 0; i < std::min<size_t>(R[k].size(), 4); ++i) Rs[k].push_back(R[k][i]);
        }
        __int128 bf_k33 = 0, bf_c6 = 0;
        for (auto& u0 : Rs[0]) for (auto& u1 : Rs[1]) {
            for (auto& u2 : Rs[2]) {
                __int128 p = 1;
                for (int v = 3; v < 6; ++v) {
                    int cnt = 0;
                    for (auto& y : Rs[v]) if (ov(u0, y) && ov(u1, y) && ov(u2, y)) cnt++;
                    p *= cnt;
                }
                bf_k33 += p;
            }
            if (ov(u0, u1)) {
                int p1 = 0, p2 = 0;
                for (auto& a : Rs[2]) if (ov(u0, a) && ov(u1, a))
                    for (auto& b : Rs[3]) if (ov(u0, b) && ov(u1, b) && ov(a, b)) p1++;
                for (auto& a : Rs[4]) if (ov(u0, a) && ov(u1, a))
                    for (auto& b : Rs[5]) if (ov(u0, b) && ov(u1, b) && ov(a, b)) p2++;
                bf_c6 += (__int128)p1 * p2;
            }
        }
        if (k33_count_exact(Rs) != bf_k33) die("K33 mismatch");
        if (cluster6_count_exact(Rs) != bf_c6) die("(K2+K2) vee K2 mismatch");

        // Open #1..#5 O(N log N) brute-force parity (including heavy duplicates & [0,2)!)
        // Open #4 (has_u1u2=false) & #5 (has_u1u2=true): (P3+K1) vee {bar(K2), K2}: 0=Z(K1), 1=U1, 2=U2, P3=(3=A, 5=C, 4=B)
        for (int hu = 0; hu <= 1; ++hu) {
            __int128 bf_pk = 0;
            for (const auto& z : Rs[0])
                for (const auto& u1 : Rs[1]) if (ov(z, u1))
                    for (const auto& u2 : Rs[2]) if (ov(z, u2) && (!hu || ov(u1, u2)))
                        for (const auto& c : Rs[5]) if (ov(u1, c) && ov(u2, c))
                            for (const auto& a : Rs[3]) if (ov(u1, a) && ov(u2, a) && ov(a, c))
                                for (const auto& b : Rs[4]) if (ov(u1, b) && ov(u2, b) && ov(b, c))
                                    bf_pk++;
            if (p3_k1_join_count_exact(Rs, hu != 0) != bf_pk) {
                die(std::string("Open #") + (hu ? "5" : "4") + " mismatch");
            }
        }
        // Open #1 (F,F), #2 (T,F), #3 (T,T): 0=U, 1=A1, 2=A2, 3=B1, 4=B2, 5=V
        for (int ci = 0; ci < 3; ++ci) {
            bool ca = (ci >= 1), cb = (ci == 2);
            __int128 bf_kme = 0;
            for (const auto& u : Rs[0])
                for (const auto& a1 : Rs[1]) if (ov(u, a1))
                    for (const auto& a2 : Rs[2]) if (ov(u, a2) && (!ca || ov(a1, a2)))
                        for (const auto& b1 : Rs[3]) if (ov(a1, b1) && ov(a2, b1))
                            for (const auto& b2 : Rs[4]) if (ov(a1, b2) && ov(a2, b2) && (!cb || ov(b1, b2)))
                                for (const auto& v : Rs[5]) if (ov(v, b1) && ov(v, b2))
                                    bf_kme++;
            if (k33_minus_e_family_count_exact(Rs, ca, cb) != bf_kme) {
                die("Open #" + std::to_string(ci + 1) + " mismatch");
            }
        }

        // Exact Quantiles + Witness parity vs BF + counting_ring alias parity
        if (diamond_counting_ring(R4) != bf_dia || w4_counting_ring(R5) != bf_w4 ||
            k23_counting_ring(R5) != bf_k23 ||
            clique_cograph5_counting_ring(R5, false) != bf_k23e ||
            clique_cograph5_counting_ring(R5, true) != bf_k5p3 ||
            k33_counting_ring(Rs) != bf_k33 || cluster6_counting_ring(Rs) != bf_c6 ||
            p3_k1_join_counting_ring(Rs, false) != p3_k1_join_count_exact(Rs, false) ||
            k33_minus_e_family_counting_ring(Rs, false, false) != k33_minus_e_family_count_exact(Rs, false, false)) {
            die("counting_ring vs count_exact mismatch");
        }
        auto b4 = bf_c4(R4);
        int64_t md = 0;
        for (int k = 0; k < 4; ++k) for (auto& x : R4[k]) md = std::max<int64_t>(md, (int64_t)x.e - (int64_t)x.s);
        if (b4.count > 0) {
            int64_t q_prev = 1;
            for (int qp : {50, 90, 99}) {
                int64_t qv3 = c4_bottleneck_quantile_exact(R4, qp, b4.count, md, true, q_prev);
                int64_t qv2 = c4_bottleneck_quantile_exact(R4, qp, b4.count, md, false, 1);
                if (qv3 != qv2) die("Quantile v3 vs v2 mismatch");
                q_prev = qv3;
            }
            auto w = extract_trop_witness(1, R4);
            if (w.val != b4.trop) die("Witness val mismatch vs BF");
            if (ov(w.x[0], w.x[1]) && ov(w.x[1], w.x[2]) && ov(w.x[2], w.x[3]) && ov(w.x[3], w.x[0])) {
                __int128 ws = (__int128)w.x[0].w + w.x[1].w + w.x[2].w + w.x[3].w;
                if (clamp_i64(ws) != w.val.val) die("Witness sum mismatch");
            } else {
                die("Witness intervals do not form valid C4");
            }
        }
    }
    std::cout << "[V3-T05] Multi-pattern (Diamond, W4, K23, K23+e, K5-P3, K33, (K2+K2)vK2, Open#1-#5) + Quantile + Witness vs BF: PASS\n";
}

static void run_v31_adversarial_tests() {
    CostModelParams cmp;
    cmp.n_min = 4;

    // 1. Degenerate [x,x), e<s, full-span [INT32_MIN, INT32_MAX), [INT32_MAX, INT32_MAX), and +/-3e18 saturation
    {
        const int32_t MN = std::numeric_limits<int32_t>::min();
        const int32_t MX = std::numeric_limits<int32_t>::max();
        const int64_t E3 = 3000000000000000000LL; // 3e18 -> 4*3e18 > INT64_MAX (saturates cleanly)
        const int64_t HMAX = std::numeric_limits<int64_t>::max() / 2;
        const int64_t HMIN = std::numeric_limits<int64_t>::min() / 2;

        GroupData g;
        g.grp_id = 42;
        g.r4[0] = {{MN, MX, 0, E3}, {MX, MX, 1, HMAX}, {MN, MN, 2, HMIN}, {42, 42, 3, 999}, {10, 5, 4, 888}, {0, 100, 5, -E3}};
        g.r4[1] = {{MN, MX, 0, E3}, {5, 5, 1, HMAX}, {-10, 20, 2, 100}, {MX, MX, 3, -E3}, {50, 200, 4, HMIN}};
        g.r4[2] = {{MN, MX, 0, HMAX}, {MX, MX, 1, HMAX}, {10, 50, 2, -E3}, {MN + 5, MX - 5, 3, 55}, {-5, -5, 4, 777}};
        g.r4[3] = {{MN, MX, 0, -E3}, {MX, MX, 1, HMAX}, {0, 1, 2, E3}, {15, 30, 3, HMIN}, {25, 25, 4, 123}};
        g.total_n = 21;
        g.max_dur = MX;

        auto exp = bf_c4(g.r4);
        std::vector<GroupData> gs = {g};
        for (int ek = ENG_PURE_V3; ek <= ENG_SWEEP_CSR_GS; ++ek) {
            std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
            run_engine_1t(gs, ek, cmp, 60.0, oc, ot, to);
            if (to) die("V31 extreme coord timeout");
            check_eq({oc[0], ot[0]}, exp, "V31_ExtremeCoords_ek" + std::to_string(ek));
        }
        for (int nt : {2, 8}) {
            for (bool pm : {true, false}) {
                auto bm = solve_c4_batch(gs, pm, nt, cmp, false);
                auto bc = solve_c4_batch(gs, pm, nt, cmp, true);
                check_eq({bm.c4_counts[0], bm.trop_max[0]}, exp, "V31_Batch_nt" + std::to_string(nt));
                if (bc.c4_counts[0] != exp.count || bc.total_c4 != exp.count) die("V31 count_only mismatch");
            }
            for (int ek : {ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_GS}) {
                std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
                run_baseline_mt_wall(gs, ek, nt, 60.0, oc, ot, to);
                check_eq({oc[0], ot[0]}, exp, "V31_BaseMT_ek" + std::to_string(ek));
            }
        }
        auto wit = extract_trop_witness(g.grp_id, g.r4);
        if (wit.val != exp.trop) die("V31_ExtremeCoords witness val mismatch");
        if (!ov(wit.x[0], wit.x[1]) || !ov(wit.x[1], wit.x[2]) || !ov(wit.x[2], wit.x[3]) || !ov(wit.x[3], wit.x[0])) {
            die("V31_ExtremeCoords witness invalid C4");
        }
        __int128 ws = (__int128)wit.x[0].w + wit.x[1].w + wit.x[2].w + wit.x[3].w;
        if (clamp_i64(ws) != wit.val.val) die("V31_ExtremeCoords witness sum mismatch");

        // Also test DuckDBColumnarInput ingestion filters e<=s cleanly and handles [INT32_MIN, INT32_MAX)
        DuckDBColumnarInput dci;
        dci.reserve(4);
        for (int r = 0; r < 4; ++r) {
            for (const auto& x : g.r4[r]) dci.add_row(g.grp_id, x.s, x.e, x.w, (int8_t)r, x.id);
        }
        dci.finalize();
        auto bd = solve_c4_batch(dci.groups, false, 4, cmp, false);
        check_eq({bd.c4_counts[0], bd.trop_max[0]}, exp, "V31_DuckDBColumnarInput");

        // All-degenerate group must yield exactly 0
        GroupData g0; g0.grp_id = 9;
        for (int r = 0; r < 4; ++r) {
            g0.r4[r] = {{MX, MX, 0, 100}, {MN, MN, 1, 200}, {7, 7, 2, 300}, {20, 10, 3, 400}};
        }
        g0.total_n = 16; g0.max_dur = 0;
        for (int ek = ENG_PURE_V3; ek <= ENG_SWEEP_CSR_GS; ++ek) {
            std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
            run_engine_1t({g0}, ek, cmp, 60.0, oc, ot, to);
            if (oc[0] != 0 || ot[0].ok) die("V31 all-degenerate intervals produced nonzero C4");
        }
    }

    // 2. Exact upper quantile boundary check when 100 | q*N (N=100, N=200)
    for (int mult : {1, 2}) {
        std::array<std::vector<Iv>, 4> RQ;
        for (int d = 1; d <= 100; ++d) {
            for (int m = 0; m < mult; ++m) RQ[0].push_back({0, d, d * 10 + m, 1});
        }
        for (int r = 1; r < 4; ++r) RQ[r].push_back({0, 200, 0, 1});
        __int128 tot = (__int128)100 * mult;
        int64_t q50_v3 = c4_bottleneck_quantile_exact(RQ, 50, tot, 200, true, 1);
        int64_t q90_v3 = c4_bottleneck_quantile_exact(RQ, 90, tot, 200, true, q50_v3);
        int64_t q99_v3 = c4_bottleneck_quantile_exact(RQ, 99, tot, 200, true, q90_v3);
        int64_t q50_v2 = c4_bottleneck_quantile_exact(RQ, 50, tot, 200, false, 1);
        int64_t q90_v2 = c4_bottleneck_quantile_exact(RQ, 90, tot, 200, false, 1);
        int64_t q99_v2 = c4_bottleneck_quantile_exact(RQ, 99, tot, 200, false, 1);
        if (q50_v3 != 50 || q90_v3 != 90 || q99_v3 != 99 ||
            q50_v2 != 50 || q90_v2 != 90 || q99_v2 != 99) {
            die("Upper quantile 100|qN exact check failed: got (" + std::to_string(q50_v3) + "," +
                std::to_string(q90_v3) + "," + std::to_string(q99_v3) + ")");
        }
    }

    // 3. 4 Subtraction-Free Tropical (max,+) Multi-Pattern Solvers vs Exact O(N^4..N^6) BF
    std::mt19937_64 rng(20261126ULL);
    for (int t = 0; t < 120; ++t) {
        std::array<std::vector<Iv>, 6> R;
        bool extreme_w = (t % 4 == 0);
        bool deg_iv = (t % 6 == 0);
        bool all_neg = (t % 5 == 0);
        int dom = (t % 3 == 0) ? 4 : 24;
        for (int k = 0; k < 6; ++k) {
            int nk = (t == 0 && k == 2) ? 0 : (1 + (int)(rng() % 4));
            for (int i = 0; i < nk; ++i) {
                int32_t s = (deg_iv && i == 0) ? 5 : (int32_t)(rng() % dom) - 6;
                int32_t e = (deg_iv && i == 0) ? 5 : (s + 1 + (int32_t)(rng() % 8));
                int64_t w = extreme_w
                    ? ((int64_t)(rng() % 9) - 4) * 1500000000000000000LL
                    : (all_neg ? -((int64_t)(rng() % 500) + 1) : ((int64_t)(rng() % 401) - 200));
                R[k].push_back({s, e, i, w});
            }
        }
        auto valid = [](const Iv& x) { return x.e > x.s; };
        auto tv_sum4 = [&](const Iv& a, const Iv& b, const Iv& c, const Iv& d) {
            return tv_of(clamp_i64((__int128)a.w + b.w + c.w + d.w));
        };
        auto tv_sum5 = [&](const Iv& a, const Iv& b, const Iv& c, const Iv& d, const Iv& e) {
            return tv_of(clamp_i64((__int128)a.w + b.w + c.w + d.w + e.w));
        };
        auto tv_sum6 = [&](const Iv& a, const Iv& b, const Iv& c, const Iv& d, const Iv& e, const Iv& f) {
            return tv_of(clamp_i64((__int128)a.w + b.w + c.w + d.w + e.w + f.w));
        };

        std::array<std::vector<Iv>, 4> R4 = {R[0], R[1], R[2], R[3]};
        TropVal bf_dia;
        for (const auto& a : R4[0]) if (valid(a))
            for (const auto& b : R4[1]) if (valid(b) && ov(a, b))
                for (const auto& c : R4[2]) if (valid(c) && ov(b, c))
                    for (const auto& d : R4[3]) if (valid(d) && ov(c, d) && ov(d, a) && ov(b, d))
                        bf_dia = tv_max(bf_dia, tv_sum4(a, b, c, d));
        TropVal got_dia = diamond_trop_exact(R4);
        if (got_dia != bf_dia) die("diamond_trop_exact vs BF mismatch at t=" + std::to_string(t));

        std::array<std::vector<Iv>, 5> R5 = {R[0], R[1], R[2], R[3], R[4]};
        TropVal bf_k23;
        for (const auto& u0 : R5[0]) if (valid(u0))
            for (const auto& u1 : R5[1]) if (valid(u1))
                for (const auto& v2 : R5[2]) if (valid(v2) && ov(u0, v2) && ov(u1, v2))
                    for (const auto& v3 : R5[3]) if (valid(v3) && ov(u0, v3) && ov(u1, v3))
                        for (const auto& v4 : R5[4]) if (valid(v4) && ov(u0, v4) && ov(u1, v4))
                            bf_k23 = tv_max(bf_k23, tv_sum5(u0, u1, v2, v3, v4));
        TropVal got_k23 = k23_trop_exact(R5);
        if (got_k23 != bf_k23) die("k23_trop_exact vs BF mismatch at t=" + std::to_string(t));

        TropVal bf_o1;
        for (const auto& u : R[0]) if (valid(u))
            for (const auto& a1 : R[1]) if (valid(a1) && ov(u, a1))
                for (const auto& a2 : R[2]) if (valid(a2) && ov(u, a2))
                    for (const auto& b1 : R[3]) if (valid(b1) && ov(a1, b1) && ov(a2, b1))
                        for (const auto& b2 : R[4]) if (valid(b2) && ov(a1, b2) && ov(a2, b2))
                            for (const auto& v : R[5]) if (valid(v) && ov(v, b1) && ov(v, b2))
                                bf_o1 = tv_max(bf_o1, tv_sum6(u, a1, a2, b1, b2, v));
        TropVal got_o1 = open1_k33e_trop_exact(R);
        if (got_o1 != bf_o1) die("open1_k33e_trop_exact vs BF mismatch at t=" + std::to_string(t));

        TropVal bf_o4;
        for (const auto& z : R[0]) if (valid(z))
            for (const auto& u1 : R[1]) if (valid(u1) && ov(z, u1))
                for (const auto& u2 : R[2]) if (valid(u2) && ov(z, u2))
                    for (const auto& c : R[5]) if (valid(c) && ov(u1, c) && ov(u2, c))
                        for (const auto& a : R[3]) if (valid(a) && ov(u1, a) && ov(u2, a) && ov(a, c))
                            for (const auto& b : R[4]) if (valid(b) && ov(u1, b) && ov(u2, b) && ov(b, c))
                                bf_o4 = tv_max(bf_o4, tv_sum6(z, u1, u2, a, b, c));
        TropVal got_o4 = open4_p3k1_trop_exact(R);
        if (got_o4 != bf_o4) die("open4_p3k1_trop_exact vs BF mismatch at t=" + std::to_string(t));
    }
    std::cout << "[V3-T06] v3.1 Adversarial (INT32_MIN..MAX, [x,x), +/-3e18, 100|qN Quantiles, count_only, 4 Trop Multi-Patterns): PASS\n";
}

// ============================================================================
// [V3-T07] Concurrent Large-Group Multi-Query Thread-Safety Stress (TSan Gate)
// Exercises run_mt_wall Path A (route_island_v3, nrc_compress_c4, opposite_pair,
// execute_deferred_cyclic_islands), Path B, and parallel_for(1) concurrently!
// ============================================================================
static void run_concurrent_large_group_stress() {
    CostModelParams cmp;
    std::vector<std::vector<GroupData>> datasets(4);

    // Dataset 0: Single giant dense group (>= 8192 rows) -> Path A route == 3 (Cyclic + NRC)
    {
        GroupData g;
        g.grp_id = 101;
        std::mt19937_64 rng(7001ULL);
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < 2400; ++i) {
                int32_t s = (int32_t)(rng() % 5000);
                int32_t e = s + 400 + (int32_t)(rng() % 800);
                int64_t w = (int64_t)(rng() % 20001) - 10000;
                g.r4[r].push_back({s, e, i, w});
                g.total_n++;
                if (e - s > g.max_dur) g.max_dur = e - s;
            }
        }
        datasets[0].push_back(std::move(g));
    }

    // Dataset 1: Single giant sparse group (>= 8192 rows, 1 island via bridging) -> Path A route == 0 (FS-Wedge)
    {
        GroupData g;
        g.grp_id = 102;
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < 2200; ++i) {
                int32_t s = i * 10;
                int32_t e = s + 12; // single connected island with deg ~ 1
                int64_t w = (int64_t)((i * 37 + r * 13) % 1000) - 500;
                g.r4[r].push_back({s, e, i, w});
                g.total_n++;
                if (e - s > g.max_dur) g.max_dur = e - s;
            }
        }
        datasets[1].push_back(std::move(g));
    }

    // Dataset 2: Single giant skewed opposite-role group (>= 8192 rows) -> Path A route == 1 (OppPair-Raw)
    {
        GroupData g;
        g.grp_id = 103;
        std::mt19937_64 rng(7003ULL);
        const int counts[4] = {16, 4200, 16, 4200};
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < counts[r]; ++i) {
                int32_t s = (int32_t)(rng() % 200);
                int32_t e = s + 120 + (int32_t)(rng() % 200);
                int64_t w = (int64_t)(rng() % 4001) - 2000;
                g.r4[r].push_back({s, e, i, w});
                g.total_n++;
                if (e - s > g.max_dur) g.max_dur = e - s;
            }
        }
        datasets[2].push_back(std::move(g));
    }

    // Dataset 3: Multi-group workload (>= 8000 total rows) -> Path B & try_to_lock fallback
    {
        std::mt19937_64 rng(7004ULL);
        for (int gi = 0; gi < 4; ++gi) {
            GroupData g;
            g.grp_id = 200 + gi;
            for (int r = 0; r < 4; ++r) {
                for (int i = 0; i < 600; ++i) {
                    int32_t s = (int32_t)(rng() % 4000);
                    int32_t e = s + 100 + (int32_t)(rng() % 400);
                    int64_t w = (int64_t)(rng() % 10001) - 5000;
                    g.r4[r].push_back({s, e, i, w});
                    g.total_n++;
                    if (e - s > g.max_dur) g.max_dur = e - s;
                }
            }
            datasets[3].push_back(std::move(g));
        }
    }

    // Single-threaded exact reference
    std::vector<BatchSolveOutput> refs(datasets.size());
    for (size_t k = 0; k < datasets.size(); ++k) {
        refs[k] = solve_c4_batch(datasets[k], true, 1, cmp, false);
        if (refs[k].total_c4 <= 0) die("V3-T07 reference dataset has 0 c4 at k=" + std::to_string(k));
    }

    // Spawn 6 concurrent caller threads hitting 1T/2T/4T + parallel_for(1) simultaneously
    constexpr int NUM_CALLERS = 6;
    constexpr int ROUNDS = 8;
    std::atomic<int> failures{0};
    std::vector<std::thread> callers;
    callers.reserve(NUM_CALLERS);
    for (int cid = 0; cid < NUM_CALLERS; ++cid) {
        callers.emplace_back([&, cid]() {
            auto& pool = global_worker_pool();
            for (int r = 0; r < ROUNDS; ++r) {
                // Explicitly stress parallel_for(1) concurrently with multi-thread queries
                pool.parallel_for(1, [&](int tid, ScratchArena& ar) {
                    ar.i32_a.assign(64, cid * 100 + r + tid);
                    if (ar.i32_a.size() != 64 || ar.i32_a[0] != cid * 100 + r) failures.fetch_add(1);
                });
                size_t dk = (size_t)((cid + r) % (int)datasets.size());
                bool pure_mode = ((cid + r) & 1) != 0;
                int nt = (r % 3 == 0) ? 1 : ((r % 3 == 1) ? 2 : 4);
                bool count_only = (cid % 3 == 2);
                auto got = solve_c4_batch(datasets[dk], pure_mode, nt, cmp, count_only);
                if (got.total_c4 != refs[dk].total_c4 || got.c4_hash != refs[dk].c4_hash) {
                    failures.fetch_add(1);
                }
                if (!count_only && (got.global_trop != refs[dk].global_trop || got.trop_hash != refs[dk].trop_hash)) {
                    failures.fetch_add(1);
                }
            }
        });
    }
    for (auto& th : callers) th.join();
    if (failures.load() != 0) die("V3-T07 concurrent large-group stress detected parity failure");
    std::cout << "[V3-T07] Concurrent Large-Group Multi-Query Stress (6 Callers x 8 Rounds, PathA/B + parallel_for(1)): PASS\n";
}

// ============================================================================
// [V3-T08] CSR 60M Edge-Cap Abort vs Clock Timeout Separation Regression
// ============================================================================
static void run_csr_edge_cap_vs_timeout_tests() {
    CostModelParams cmp;

    // 1. Dense overlapping 9,000 distinct intervals/role -> 81,000,000 > MAX_CSR_EDGES (60,000,000)
    //    Guaranteed to hit edge-cap abort in tens of ms under generous 30s clock timeout!
    {
        GroupData g;
        g.grp_id = 1;
        for (int r = 0; r < 4; ++r) {
            g.r4[r].reserve(9000);
            for (int i = 0; i < 9000; ++i) {
                int32_t s = i;
                int32_t e = 100000 + i;
                g.r4[r].push_back({s, e, i, (int64_t)(i - 4500)});
                g.total_n++;
                if (e - s > g.max_dur) g.max_dur = e - s;
            }
        }
        std::vector<GroupData> gs = {std::move(g)};

        // 1a. Direct build_bipartite_csr_sweep
        {
            std::vector<IvClass> u, v;
            ScratchArena ar;
            consolidate_by_s_into(Span<const Iv>(gs[0].r4[0]), u, ar, false);
            consolidate_by_s_into(Span<const Iv>(gs[0].r4[1]), v, ar, false);
            auto dl = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            bool ecap = false;
            bool ok = build_bipartite_csr_sweep(Span<const IvClass>(u), Span<const IvClass>(v), dl,
                                                ar.csr_off01, ar.csr_adj01, ar.i32_a, ar.i32_b, ar.i32_c, &ecap);
            if (ok || !ecap) die("V3-T08 direct build_bipartite_csr_sweep failed to report edge_cap_abort");
        }

        // 1b. run_engine_1t (Sweep+CSR+GS)
        {
            std::vector<__int128> oc; std::vector<TropVal> ot;
            bool to = false, ecap = false;
            auto st = run_engine_1t(gs, ENG_SWEEP_CSR_GS, cmp, 30.0, oc, ot, to, false, &ecap);
            if (!ecap || !st.edge_cap_abort || to || st.wall_ms >= 25000.0) {
                die("V3-T08 run_engine_1t conflated edge_cap_abort with clock timeout");
            }
        }

        // 1c. run_baseline_mt_wall (4T Sweep+CSR+GS)
        {
            std::vector<__int128> oc; std::vector<TropVal> ot;
            bool to = false, ecap = false;
            double wms = run_baseline_mt_wall(gs, ENG_SWEEP_CSR_GS, 4, 30.0, oc, ot, to, &ecap);
            if (!ecap || to || wms >= 25000.0) {
                die("V3-T08 run_baseline_mt_wall conflated edge_cap_abort with clock timeout");
            }
        }
    }

    // 2. Genuine clock timeout (< 60M edges, expired deadline) -> timed_out=true, edge_cap_abort=false
    {
        GroupData g;
        g.grp_id = 2;
        for (int r = 0; r < 4; ++r) {
            g.r4[r].reserve(1500);
            for (int i = 0; i < 1500; ++i) {
                int32_t s = i;
                int32_t e = 50000 + i;
                g.r4[r].push_back({s, e, i, (int64_t)(i - 750)});
                g.total_n++;
                if (e - s > g.max_dur) g.max_dur = e - s;
            }
        }
        std::vector<GroupData> gs = {std::move(g)};

        std::vector<__int128> oc; std::vector<TropVal> ot;
        bool to1 = false, ecap1 = false;
        auto st1 = run_engine_1t(gs, ENG_SWEEP_CSR_GS, cmp, -0.01, oc, ot, to1, false, &ecap1);
        if (!to1 || ecap1 || st1.edge_cap_abort) {
            die("V3-T08 run_engine_1t genuine clock timeout misclassified");
        }

        bool to4 = false, ecap4 = false;
        run_baseline_mt_wall(gs, ENG_SWEEP_CSR_GS, 4, -0.01, oc, ot, to4, &ecap4);
        if (!to4 || ecap4) {
            die("V3-T08 run_baseline_mt_wall genuine clock timeout misclassified");
        }
    }

    // 3. Small clean run -> timed_out=false, edge_cap_abort=false, exact parity vs Pure
    {
        GroupData g;
        g.grp_id = 3;
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < 40; ++i) {
                g.r4[r].push_back({i, i + 25, i, (int64_t)(i * 7 - 100)});
                g.total_n++;
                if (25 > g.max_dur) g.max_dur = 25;
            }
        }
        std::vector<GroupData> gs = {std::move(g)};
        std::vector<__int128> c_ref, c_csr; std::vector<TropVal> t_ref, t_csr;
        bool to = false, ecap = false;
        run_engine_1t(gs, ENG_PURE_V3, cmp, 30.0, c_ref, t_ref, to);
        auto st = run_engine_1t(gs, ENG_SWEEP_CSR_GS, cmp, 30.0, c_csr, t_csr, to, false, &ecap);
        if (to || ecap || st.edge_cap_abort || c_csr[0] != c_ref[0] || t_csr[0] != t_ref[0]) {
            die("V3-T08 clean Sweep+CSR+GS parity mismatch");
        }
    }
    std::cout << "[V3-T08] CSR 60M Edge-Cap Abort vs Clock Timeout Separation (1T & 4T): PASS\n";
}

static void run_dev_gbin_parity_check(const std::string& dir) {
    std::vector<std::string> wls = {
        "BORG-W1_dyn_cellwide.gbin",
        "BORG-W2_dyn_by_hw_tier.gbin",
        "BORG-W3_dyn_by_job.gbin",
        "BORG-W4_all_by_machine.gbin",
        "TLC-W4_1d_peak_citywide.gbin",
        "BTS-W1_1d_by_carrier.gbin",
        "ENCODE-W1_k562_by_chrom.gbin",
    };
    CostModelParams cmp;
    for (const auto& fn : wls) {
        std::string p = dir + "/" + fn;
        int nrows = 0;
        auto groups = load_gbin(p, nrows);
        auto b_pure = solve_c4_batch(groups, true, 1, cmp);
        auto b_pure_co = solve_c4_batch(groups, true, 1, cmp, true);
        auto b_hyb1 = solve_c4_batch(groups, false, 1, cmp);
        auto b_hyb8 = solve_c4_batch(groups, false, 8, cmp);
        auto b_hyb8_co = solve_c4_batch(groups, false, 8, cmp, true);
        auto b_pure8 = solve_c4_batch(groups, true, 8, cmp);
        if (b_hyb1.total_c4 != b_pure.total_c4 || b_hyb1.c4_hash != b_pure.c4_hash || b_hyb1.trop_hash != b_pure.trop_hash ||
            b_hyb8.total_c4 != b_pure.total_c4 || b_hyb8.c4_hash != b_pure.c4_hash || b_hyb8.trop_hash != b_pure.trop_hash ||
            b_pure8.total_c4 != b_pure.total_c4 || b_pure8.c4_hash != b_pure.c4_hash || b_pure8.trop_hash != b_pure.trop_hash ||
            b_pure_co.total_c4 != b_pure.total_c4 || b_pure_co.c4_hash != b_pure.c4_hash ||
            b_hyb8_co.total_c4 != b_pure.total_c4 || b_hyb8_co.c4_hash != b_pure.c4_hash) {
            die("DEV gbin parity mismatch on " + fn);
        }
        // Check all baseline engines match Pure on fast workloads (1.5s cap)
        for (int ek : {ENG_LEAN_WEDGE_GS, ENG_FS_WEDGE_RAW, ENG_FS_WEDGE_GS, ENG_OPP_PAIR_GS,
                       ENG_OPP_RANK_RAW, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_RAW, ENG_SWEEP_CSR_GS}) {
            if ((fn == "BORG-W1_dyn_cellwide.gbin" || fn == "BORG-W2_dyn_by_hw_tier.gbin" || fn == "TLC-W4_1d_peak_citywide.gbin") &&
                (ek == ENG_LEAN_WEDGE_GS || ek == ENG_FS_WEDGE_RAW || ek == ENG_FS_WEDGE_GS)) continue;
            std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
            run_engine_1t(groups, ek, cmp, 1.5, oc, ot, to);
            if (!to) {
                for (size_t gi = 0; gi < groups.size(); ++gi) {
                    if (oc[gi] != b_pure.c4_counts[gi] || ot[gi] != b_pure.trop_max[gi]) {
                        die("Baseline parity mismatch on " + fn + " ek=" + std::to_string(ek));
                    }
                }
            }
        }
        std::cout << "  [DEV PARITY] " << fn << " N=" << nrows
                  << " Pure1T=" << b_pure.core_wall_ms << "ms"
                  << " Pure8T=" << b_pure8.core_wall_ms << "ms"
                  << " Hyb1T=" << b_hyb1.core_wall_ms << "ms"
                  << " Hyb8T=" << b_hyb8.core_wall_ms << "ms"
                  << " c4=" << to_str_i128(b_pure.total_c4) << "\n";
    }
}

// ============================================================================
// [V3-T09] Exception Safety in PersistentWorkerPool, No-Exit Library Guards,
//          and OppRank Failure Fallback Regression (R3 #3)
// ============================================================================
static void run_r3_exception_safety_and_no_exit_tests() {
    auto& pool = global_worker_pool();

    // 1. Worker thread throws inside persistent pool: must propagate cleanly, never terminate/deadlock
    {
        std::atomic<int> seen{0};
        bool caught = false;
        try {
            pool.parallel_for(4, [&](int tid, ScratchArena& ar) {
                ar.i32_a.assign(16, tid);
                seen.fetch_add(1, std::memory_order_relaxed);
                if (tid == 2) throw std::runtime_error("synthetic_worker_throw");
            });
        } catch (const std::runtime_error& ex) {
            caught = (std::string(ex.what()) == "synthetic_worker_throw");
        }
        if (!caught || seen.load() != 4) die("V3-T09 worker throw propagation/barrier failed");

        // Pool must remain healthy immediately afterwards
        std::atomic<int> sum{0};
        pool.parallel_for(4, [&](int tid, ScratchArena&) { sum.fetch_add(tid + 1, std::memory_order_relaxed); });
        if (sum.load() != 10) die("V3-T09 pool corrupted after worker throw");
    }

    // 2. Main thread (tid == 0) throws while workers are still active: WaitDoneGuard must wait for all workers!
    {
        std::atomic<int> workers_finished{0};
        bool caught = false;
        try {
            pool.parallel_for(4, [&](int tid, ScratchArena&) {
                if (tid == 0) {
                    throw std::runtime_error("synthetic_main_throw");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                workers_finished.fetch_add(1, std::memory_order_release);
            });
        } catch (const std::runtime_error& ex) {
            caught = (std::string(ex.what()) == "synthetic_main_throw");
        }
        if (!caught || workers_finished.load(std::memory_order_acquire) != 3) {
            die("V3-T09 main-thread throw skipped worker barrier");
        }
    }

    // 3. Re-entrant / concurrent fallback (tmp_th) exception safety: throws from worker AND main join cleanly!
    {
        std::atomic<bool> holder_in{false};
        std::atomic<bool> release_holder{false};
        std::thread holder([&]() {
            pool.parallel_for(2, [&](int tid, ScratchArena&) {
                if (tid == 0) {
                    holder_in.store(true, std::memory_order_release);
                    while (!release_holder.load(std::memory_order_acquire)) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                }
            });
        });
        while (!holder_in.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        std::atomic<int> tmp_workers_done{0};
        bool caught_fb = false;
        try {
            pool.parallel_for(4, [&](int tid, ScratchArena&) {
                if (tid == 2) throw std::runtime_error("synthetic_tmp_worker_throw");
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                tmp_workers_done.fetch_add(1, std::memory_order_release);
            });
        } catch (const std::runtime_error& ex) {
            caught_fb = (std::string(ex.what()) == "synthetic_tmp_worker_throw");
        }
        release_holder.store(true, std::memory_order_release);
        holder.join();
        if (!caught_fb || tmp_workers_done.load(std::memory_order_acquire) != 3) {
            die("V3-T09 tmp_th fallback exception safety failed");
        }
    }

    // 4. Library guards throw std::exception (never call std::exit!)
    {
        bool caught_die = false;
        try {
            int n = 0;
            (void)load_gbin("nonexistent_r3_sentinel_path_should_throw.gbin", n);
        } catch (const std::runtime_error&) {
            caught_die = true;
        }
        if (!caught_die) die("V3-T09 die() did not throw std::runtime_error");

        // prepare_c4_rotation cum-mult > 3e9 throws std::overflow_error (no std::exit)
        std::vector<IvClass> A = {{0, 10, 1, 1}};
        std::vector<IvClass> B = {{0, 10, 1, 1}};
        std::vector<IvClass> C = {{0, 10, 3000000001LL, 1}};
        std::vector<IvClass> D = {{0, 10, 1, 1}};
        ScratchArena ar;
        int nl = 0; bool uf = false, uw = false, uu32 = false, uu64 = false;
        std::vector<ProdEv> evs;
        bool caught_ovf = false;
        try {
            (void)prepare_c4_rotation(A, B, C, D, 0, 1, 2, 3, ar, nl, uf, uw, uu32, uu64, evs);
        } catch (const std::overflow_error&) {
            caught_ovf = true;
        }
        if (!caught_ovf) die("V3-T09 prepare_c4_rotation cum-mult overflow did not throw");
    }

    // 5. opp_rank_prod_cls failure under expired deadline returns false cleanly & fallback is exact
    {
        std::array<std::vector<IvClass>, 4> R;
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < 64; ++i) R[r].push_back({i, i + 40, 1, i - 20});
        }
        std::array<Span<const IvClass>, 4> sp = {R[0], R[1], R[2], R[3]};
        ScratchArena ar;
        __int128 c = 0; TropVal t;
        auto past_dl = std::chrono::steady_clock::now() - std::chrono::seconds(1);
        bool ok = opp_rank_prod_cls(sp, past_dl, c, t, ar);
        if (ok) die("V3-T09 opp_rank_prod_cls unexpectedly succeeded past expired deadline");
        auto exact = c4_pure_island_v3(sp, ar);
        if (exact.count <= 0 || !exact.trop.ok) die("V3-T09 exact fallback failed");
    }
    std::cout << "[V3-T09] PersistentWorkerPool Exception Safety, No-Exit Guards & OppRank Fallback: PASS\n";
}

// ============================================================================
// [V3-T10] Full 64-Bit Exact Bottleneck Quantiles on [INT32_MIN, INT32_MAX) (R3 #4)
// ============================================================================
static void run_r3_64bit_quantile_tests() {
    const int32_t MN = std::numeric_limits<int32_t>::min();
    const int32_t MX = std::numeric_limits<int32_t>::max();
    const int64_t FULL_SPAN = (int64_t)MX - (int64_t)MN; // 4,294,967,295LL

    // 1. Exact single-interval full-span counterexample: must return 4,294,967,295 (NOT 2,147,483,647!)
    {
        DuckDBColumnarInput dci;
        for (int r = 0; r < 4; ++r) dci.add_row(1, MN, MX, 100 + r, (int8_t)r, r);
        dci.finalize();
        if (dci.groups.size() != 1 || dci.groups[0].max_dur != FULL_SPAN) {
            die("V3-T10 DuckDBColumnarInput truncated max_dur: got=" + std::to_string(dci.groups[0].max_dur));
        }
        for (int qp : {50, 90, 99}) {
            int64_t qv3 = c4_bottleneck_quantile_exact(dci.groups[0].r4, qp, 1, dci.groups[0].max_dur, true, 1);
            int64_t qv2 = c4_bottleneck_quantile_exact(dci.groups[0].r4, qp, 1, dci.groups[0].max_dur, false, 1);
            if (qv3 != FULL_SPAN || qv2 != FULL_SPAN) {
                die("V3-T10 full-span quantile truncated at q=" + std::to_string(qp) +
                    ": v3=" + std::to_string(qv3) + " v2=" + std::to_string(qv2));
            }
        }
    }

    // 2. Mixed durations straddling INT32_MAX: {1000, 3000000000, 4294967295}
    {
        std::array<std::vector<Iv>, 4> R;
        const int64_t D_MID = 3000000000LL;
        R[0] = {{0, 1000, 0, 1}, {MN, (int32_t)(MN + D_MID), 1, 1}, {MN, MX, 2, 1}};
        for (int r = 1; r < 4; ++r) R[r] = {{MN, MX, 0, 1}};
        // 3 C4 tuples with bottleneck durations 1000, 3000000000, 4294967295:
        // p50 -> index ceil(1.5)=2 -> 3000000000; p90/p99 -> index 3 -> 4294967295
        int64_t q50_v3 = c4_bottleneck_quantile_exact(R, 50, 3, FULL_SPAN, true, 1);
        int64_t q90_v3 = c4_bottleneck_quantile_exact(R, 90, 3, FULL_SPAN, true, q50_v3);
        int64_t q99_v3 = c4_bottleneck_quantile_exact(R, 99, 3, FULL_SPAN, true, q90_v3);
        int64_t q50_v2 = c4_bottleneck_quantile_exact(R, 50, 3, FULL_SPAN, false, 1);
        int64_t q90_v2 = c4_bottleneck_quantile_exact(R, 90, 3, FULL_SPAN, false, 1);
        int64_t q99_v2 = c4_bottleneck_quantile_exact(R, 99, 3, FULL_SPAN, false, 1);
        if (q50_v3 != D_MID || q90_v3 != FULL_SPAN || q99_v3 != FULL_SPAN ||
            q50_v2 != D_MID || q90_v2 != FULL_SPAN || q99_v2 != FULL_SPAN) {
            die("V3-T10 mixed >INT32_MAX quantile mismatch");
        }
    }
    std::cout << "[V3-T10] Full 64-Bit Bottleneck Quantiles ([INT32_MIN, INT32_MAX) == 4294967295): PASS\n";
}

// ============================================================================
// [V3-T11] Checked __int128 Overflow Protection Across 4/5/6-Role Counters (R3 #5)
// ============================================================================
static void run_r3_int128_overflow_tests() {
    auto expect_ovf = [](const char* label, auto&& fn) {
        bool caught = false;
        try {
            (void)fn();
        } catch (const std::overflow_error&) {
            caught = true;
        }
        if (!caught) die(std::string("V3-T11 failed to throw std::overflow_error in ") + label);
    };

    // 1. Primitive checked_add/sub/mul boundary checks
    expect_ovf("checked_add_i128(+)", []() { return checked_add_i128(i128_max_val(), 1); });
    expect_ovf("checked_add_i128(-)", []() { return checked_add_i128(i128_min_val(), -1); });
    expect_ovf("checked_sub_i128", []() { return checked_sub_i128(i128_min_val(), 1); });
    expect_ovf("checked_mul_i128", []() { return checked_mul_i128(i128_max_val(), 2); });

    // 2. Adversarial exact K_{3,3} 6-role overflow example: 3,000,000 overlapping intervals/role -> (3e6)^6 = 7.29e38 > INT128_MAX
    std::vector<IvClass> big6 = {{0, 10, 3000000LL, 1}};
    expect_ovf("k33_role_cls(3e6^6)", [&]() {
        return k33_role_cls(big6, big6, big6, big6, big6, big6, 0, 1, 2, 3, 4, 5);
    });
    expect_ovf("helly_pivot_cls_sum(3e6^6)", [&]() {
        return helly_pivot_cls_sum(big6, 0, {&big6, &big6, &big6, &big6, &big6}, {1, 2, 3, 4, 5});
    });
    expect_ovf("k14_role_cls_sum(3e6^6)", [&]() {
        return k14_role_cls_sum(big6, big6, {&big6, &big6, &big6, &big6}, 0, 1, {2, 3, 4, 5});
    });
    expect_ovf("asym23_role_cls_sum(3e6^6)", [&]() {
        return asym23_role_cls_sum(big6, big6, big6, big6, big6, big6, 0, 1, 2, 3, 4, 5);
    });
    expect_ovf("chain23_role_cls_sum(3e6^6)", [&]() {
        std::vector<IvClass> p = {{0, 10, 3000000LL, 1}};
        std::vector<IvClass> b = {{0, 12, 3000000LL, 1}};
        std::vector<IvClass> a = {{15, 25, 3000000LL, 1}};
        std::vector<IvClass> r = {{0, 30, 3000000LL, 1}};
        return chain23_role_cls_sum(p, b, a, r, r, r, 0, 1, 2, 3, 4, 5);
    });
    expect_ovf("z3b2_cls_sum(3e6^6)", [&]() {
        std::vector<IvClass> z = {{0, 18, 3000000LL, 1}};
        std::vector<IvClass> u1 = {{5, 90, 3000000LL, 1}};
        std::vector<IvClass> u2 = {{6, 95, 3000000LL, 1}};
        std::vector<IvClass> c = {{20, 80, 3000000LL, 1}};
        std::vector<IvClass> b = {{25, 40, 3000000LL, 1}};
        std::vector<IvClass> a = {{50, 70, 3000000LL, 1}};
        return z3b2_cls_sum(z, u1, u2, c, b, a);
    });

    // 3. 5-role (1e8^5 = 1e40 > INT128_MAX) and 4-role weighted (1e10^4 = 1e40 > INT128_MAX)
    std::vector<IvClass> big5 = {{0, 10, 100000000LL, 1}};
    expect_ovf("k13_role_cls_sum(1e8^5)", [&]() {
        return k13_role_cls_sum(big5, big5, big5, big5, big5, 0, 1, 2, 3, 4);
    });
    expect_ovf("k23_br_cls_sum(1e8^5)", [&]() {
        return k23_br_cls_sum(big5, big5, big5, big5, big5, 0, 1, 2, 3, 4);
    });
    std::vector<IvClass> big4 = {{0, 10, 10000000000LL, 1}};
    std::vector<__int128> w4 = {(__int128)10000000000LL};
    expect_ovf("c4_weighted_role_cls_sum(1e10^4)", [&]() {
        return c4_weighted_role_cls_sum(big4, w4, big4, big4, big4, w4, 0, 1, 3, 2);
    });
    std::cout << "[V3-T11] Checked __int128 Overflow Guards (K33 3e6^6 + K13/Br/K14/Asym23/Chain23/Z3B2/Helly/C4): PASS\n";
}

// ============================================================================
// [V3-T12] Low-Average-Degree Hub Routing Degradation Boundary (Pure-v3 vs Hybrid-v3.1)
// Demonstrates that fast_island_deg_probe (mean deg=0.75) routes a 1024/role
// hub island to FS-Wedge (1024^2=1,048,576 touches > 12*N*log2(N)=589,824),
// triggering Hybrid-v3.1's deterministic work-budget fallback to Pure-v3.
// ============================================================================
static void run_r3_low_avg_deg_hub_routing_test() {
    const int M = 1024;
    const CostModelParams cmp_def;
    const CostModelParams cmp_cal{256, 6.60, 0.12, 1.80};

    auto build_hub_group = [&](int32_t r3_hub_end, int gid) {
        GroupData g;
        g.grp_id = gid;
        for (int i = 0; i < M; ++i) {
            g.r4[0].push_back({100 + 2 * i, 100 + 2 * i + 1, i, (int64_t)((i % 17) - 8)});
            g.r4[2].push_back({4000 + 2 * i, 4000 + 2 * i + 1, i, (int64_t)((i % 19) - 9)});
        }
        g.r4[1].push_back({0, 300000, 0, 100});
        g.r4[3].push_back({0, r3_hub_end, 0, 50});
        for (int i = 0; i < M - 1; ++i) {
            g.r4[1].push_back({50000 + 2 * i, 50000 + 2 * i + 1, i + 1, (int64_t)((i % 13) - 6)});
            g.r4[3].push_back({100000 + 2 * i, 100000 + 2 * i + 1, i + 1, (int64_t)((i % 11) - 5)});
        }
        g.total_n = 4 * M;
        g.max_dur = 300000;
        return g;
    };

    // Case 1: Zero-match hub with exact avg cyclic degree = 3072 / 4096 = 0.75
    {
        GroupData g0 = build_hub_group(3000, 1);
        ScratchArena ar;
        std::array<std::vector<IvClass>, 4> cls;
        for (int r = 0; r < 4; ++r) consolidate_by_s_into(Span<const Iv>(g0.r4[r]), cls[r], ar, true);
        std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
        auto slices = gapsplit_slices_cls(sp);
        if (slices.size() != 1 || slices[0].n_distinct != 4 * M) {
            die("V3-T12 expected single connected island of 4*M distinct intervals");
        }
        auto isl = slice_view(slices[0], sp);
        double exact_deg = exact_island_deg_all4_cls(isl, slices[0].n_distinct, ar);
        double probe_deg = fast_island_deg_probe(isl, slices[0].n_distinct, 10.0, ar);
        if (std::abs(exact_deg - 0.75) > 1e-9 || std::abs(probe_deg - 0.75) > 1e-9) {
            die("V3-T12 expected avg cyclic degree 0.75, got exact=" + std::to_string(exact_deg) +
                " probe=" + std::to_string(probe_deg));
        }
        if (route_island_v3(isl, slices[0].n_distinct, cmp_def, ar) != 0 ||
            route_island_v3(isl, slices[0].n_distinct, cmp_cal, ar) != 0) {
            die("V3-T12 expected Hybrid router to choose FS-Wedge (arm 0) at deg=0.75");
        }

        std::vector<__int128> c_pure, c_hyb;
        std::vector<TropVal> t_pure, t_hyb;
        bool to_pure = false, to_hyb = false;
        auto st_pure = run_engine_1t({g0}, ENG_PURE_V3, cmp_cal, 30.0, c_pure, t_pure, to_pure);
        auto st_hyb = run_engine_1t({g0}, ENG_HYBRID_V3, cmp_cal, 30.0, c_hyb, t_hyb, to_hyb);
        if (to_pure || to_hyb) die("V3-T12 unexpected timeout");
        if (st_pure.n_islands != 1 || st_pure.n_cyclic != 1 || st_pure.n_wedge != 0) {
            die("V3-T12 Pure-v3 did not route to cyclic CDQ");
        }
        if (st_hyb.n_islands != 1 || st_hyb.n_wedge != 1 || st_hyb.n_fallback_pure != 1 || st_hyb.n_cyclic != 0) {
            die("V3-T12 expected Hybrid-v3.1 to route to FS-Wedge and trigger deterministic work-budget fallback to Pure-v3");
        }
        if (c_pure[0] != 0 || c_hyb[0] != 0 || t_pure[0].ok || t_hyb[0].ok) {
            die("V3-T12 zero-match hub parity mismatch");
        }
        HybridRunStats mt_st;
        std::vector<__int128> mc; std::vector<TropVal> mt;
        (void)run_mt_wall({g0}, false, cmp_cal, 4, mc, mt, false, &mt_st);
        if (mc[0] != 0 || mt[0].ok || mt_st.n_fallback_pure < 1) {
            die("V3-T12 MT PathA fallback parity mismatch");
        }
    }

    // Case 2: Positive-match hub (R3[0]=[0,4005) hits 3 R2 items -> avg deg=3075/4096, c4=3072)
    {
        GroupData g1 = build_hub_group(4005, 2);
        ScratchArena ar;
        std::array<std::vector<IvClass>, 4> cls;
        for (int r = 0; r < 4; ++r) consolidate_by_s_into(Span<const Iv>(g1.r4[r]), cls[r], ar, true);
        std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
        auto slices = gapsplit_slices_cls(sp);
        if (slices.size() != 1 || slices[0].n_distinct != 4 * M) {
            die("V3-T12 positive hub expected single connected island");
        }
        auto isl = slice_view(slices[0], sp);
        double exact_deg = exact_island_deg_all4_cls(isl, slices[0].n_distinct, ar);
        if (std::abs(exact_deg - ((double)(M * 3 + 3) / (double)(4 * M))) > 1e-9) {
            die("V3-T12 positive hub deg mismatch");
        }
        if (route_island_v3(isl, slices[0].n_distinct, cmp_cal, ar) != 0) {
            die("V3-T12 positive hub expected FS-Wedge routing");
        }

        std::vector<__int128> c_pure, c_hyb;
        std::vector<TropVal> t_pure, t_hyb;
        bool to_pure = false, to_hyb = false;
        auto st_pure = run_engine_1t({g1}, ENG_PURE_V3, cmp_cal, 30.0, c_pure, t_pure, to_pure);
        auto st_hyb = run_engine_1t({g1}, ENG_HYBRID_V3, cmp_cal, 30.0, c_hyb, t_hyb, to_hyb);
        if (to_pure || to_hyb) die("V3-T12 positive hub timeout");
        if (st_pure.n_cyclic != 1 || st_hyb.n_wedge != 1 || st_hyb.n_fallback_pure != 1) {
            die("V3-T12 positive hub fallback route mismatch");
        }
        if (c_pure[0] != (__int128)(M * 3) || c_hyb[0] != c_pure[0] || t_pure[0] != t_hyb[0] || !t_pure[0].ok) {
            die("V3-T12 positive hub count/tropical parity mismatch");
        }
    }

    std::cout << "[V3-T12] Low-avg-deg (deg=0.75) Hub Routing & Work-Budget Fallback (Pure-v3 vs Hybrid-v3.1 O(N log N)): PASS\n";
}

// ============================================================================
// [V3-T13] OppPair Adversarial Suffix/Pairing Work-Budget Fallback (1T & MT)
// ============================================================================
static void run_v31_opppair_budget_fallback_test() {
    const int M = 1500;
    GroupData g;
    g.grp_id = 1;
    for (int i = 0; i < M; ++i) {
        g.r4[0].push_back({10 + i, 5000 + i, i, (int64_t)(i + 1)});
        g.r4[1].push_back({5 + i,  4995 + i, i, (int64_t)(i + 2)});
        g.r4[2].push_back({15 + i, 5005 + i, i, (int64_t)(i + 3)});
        g.r4[3].push_back({8 + i,  4998 + i, i, (int64_t)(i + 4)});
    }
    g.total_n = 4 * M;
    g.max_dur = 5000;

    // Force OppPair routing with tiny c_opp, high c_wedge/c_pure
    const CostModelParams cmp_force_opp{64, 50.0, 0.0001, 50.0};
    std::vector<__int128> c_pure, c_hyb, c_mt;
    std::vector<TropVal> t_pure, t_hyb, t_mt;
    bool to_p = false, to_h = false;
    auto st_p = run_engine_1t({g}, ENG_PURE_V3, cmp_force_opp, 30.0, c_pure, t_pure, to_p);
    auto st_h = run_engine_1t({g}, ENG_HYBRID_V3, cmp_force_opp, 30.0, c_hyb, t_hyb, to_h);
    if (to_p || to_h || st_p.n_cyclic != 1 || st_h.n_opp != 1 || st_h.n_fallback_pure != 1) {
        die("V3-T13 expected OppPair arm to hit deterministic work-budget fallback");
    }
    if (c_hyb[0] != c_pure[0] || t_hyb[0] != t_pure[0]) {
        die("V3-T13 1T OppPair fallback parity mismatch");
    }
    HybridRunStats mt_st;
    (void)run_mt_wall({g}, false, cmp_force_opp, 4, c_mt, t_mt, false, &mt_st);
    if (c_mt[0] != c_pure[0] || t_mt[0] != t_pure[0] || mt_st.n_fallback_pure < 1) {
        die("V3-T13 MT OppPair fallback parity mismatch");
    }
    std::cout << "[V3-T13] Adversarial OppPair Work-Budget Circuit Breaker (1T & 4T Parity): PASS\n";
}

// ============================================================================
// [V3-T14] FS-Wedge Empty-Probe & Lower-Bound Work-Budget Circuit Breaker
// Verifies that empty R2 probes (hi == 0) and binary searches in scan_r2 are
// accounted in work_ops so adversarial sparse-hub islands trigger deterministic
// fallback to Pure-v3 under both 1T and MT Hybrid-v3.1.
// ============================================================================
static void run_v31_fs_empty_probe_budget_test() {
    const CostModelParams cmp_fz{128, 1.2, 0.64, 1.875};

    // Family A: m nested R0 bridging M each in R1, R2, R3 into one connected island
    // with R1, R3 strictly preceding R2 (hi == 0 in scan_r2)
    {
        const int m = 160;
        const int M = 300000;
        GroupData g;
        g.grp_id = 1;
        for (int i = 1; i <= m; ++i) {
            g.r4[0].push_back({-i, 4 * M + 100, i - 1, 0});
        }
        for (int j = 1; j <= M; ++j) {
            g.r4[1].push_back({1, 1 + j, j - 1, 0});
            g.r4[3].push_back({M + 10, M + 10 + j, j - 1, 0});
            g.r4[2].push_back({2 * M + 20, 2 * M + 20 + j, j - 1, 0});
        }
        g.total_n = m + 3 * M;
        g.max_dur = 4 * M + 260;

        std::vector<__int128> c_pure, c_hyb, c_mt;
        std::vector<TropVal> t_pure, t_hyb, t_mt;
        bool to_p = false, to_h = false;
        auto st_p = run_engine_1t({g}, ENG_PURE_V3, cmp_fz, 30.0, c_pure, t_pure, to_p);
        auto st_h = run_engine_1t({g}, ENG_HYBRID_V3, cmp_fz, 30.0, c_hyb, t_hyb, to_h);
        if (to_p || to_h || st_p.n_cyclic != 1 || st_h.n_wedge != 1 || st_h.n_fallback_pure != 1) {
            die("V3-T14 Family A expected FS-Wedge routing + 1T Pure fallback (got islands=" +
                std::to_string(st_h.n_islands) + " wedge=" + std::to_string(st_h.n_wedge) +
                " opp=" + std::to_string(st_h.n_opp) + " cyc=" + std::to_string(st_h.n_cyclic) +
                " fb=" + std::to_string(st_h.n_fallback_pure) + ")");
        }
        if (c_hyb[0] != 0 || c_pure[0] != 0 || t_hyb[0] != t_pure[0] || t_hyb[0].ok) {
            die("V3-T14 Family A 1T parity mismatch");
        }
        HybridRunStats mt_st;
        (void)run_mt_wall({g}, false, cmp_fz, 8, c_mt, t_mt, false, &mt_st);
        if (c_mt[0] != 0 || t_mt[0] != t_pure[0] || mt_st.n_fallback_pure < 1) {
            die("V3-T14 Family A 8T MT fallback parity mismatch");
        }
    }

    // Family B: a=96, q=a^3 asymmetric disjoint R2 empty-probe loop
    {
        const int a = 96;
        const int q = a * a * a;
        GroupData g;
        g.grp_id = 2;
        for (int i = 0; i < a; ++i) {
            g.r4[0].push_back({0, q + i + 1, i, 0});
        }
        for (int i = 0; i < q; ++i) {
            g.r4[1].push_back({1, 2 + i, i, 0});
            g.r4[2].push_back({3 * q, 3 * q + i + 1, i, 0});
        }
        g.r4[3].push_back({1, 4 * q + 1, 0, 0});
        for (int i = 0; i < a - 1; ++i) {
            g.r4[3].push_back({2 * q, 2 * q + i + 1, i + 1, 0});
        }
        g.total_n = 2 * a + 2 * q;
        g.max_dur = 4 * q + 1;

        std::vector<__int128> c_hyb, c_mt;
        std::vector<TropVal> t_hyb, t_mt;
        bool to_h = false;
        auto st_h = run_engine_1t({g}, ENG_HYBRID_V3, cmp_fz, 30.0, c_hyb, t_hyb, to_h);
        if (to_h || st_h.n_wedge != 1 || st_h.n_fallback_pure != 1 || c_hyb[0] != 0 || t_hyb[0].ok) {
            die("V3-T14 Family B expected FS-Wedge routing + 1T Pure fallback with zero output");
        }
        HybridRunStats mt_st;
        (void)run_mt_wall({g}, false, cmp_fz, 8, c_mt, t_mt, false, &mt_st);
        if (c_mt[0] != 0 || t_mt[0].ok || mt_st.n_fallback_pure < 1) {
            die("V3-T14 Family B 8T MT fallback parity mismatch");
        }
    }

    std::cout << "[V3-T14] FS-Wedge Empty-Probe & Binary-Search Budget Breaker (1T & 8T Parity): PASS\n";
}

int main(int argc, char** argv) {
    try {
        run_shared_leaf_deletion_adversarial();
        run_sentinel_boundary_and_overflow_tests();
        run_random_all_engines_vs_bf();
        run_snapshot_parallel_stress();
        run_multipattern_quantile_witness_tests();
        run_v31_adversarial_tests();
        run_concurrent_large_group_stress();
        run_csr_edge_cap_vs_timeout_tests();
        run_r3_exception_safety_and_no_exit_tests();
        run_r3_64bit_quantile_tests();
        run_r3_int128_overflow_tests();
        run_r3_low_avg_deg_hub_routing_test();
        run_v31_opppair_budget_fallback_test();
        run_v31_fs_empty_probe_budget_test();
        if (argc >= 2) {
            run_dev_gbin_parity_check(argv[1]);
        }
        std::cout << "ALL CYCLICFAQ-V3 ENGINE UNIT & DIFFERENTIAL TESTS PASSED (0 FAILURES)!\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
}
