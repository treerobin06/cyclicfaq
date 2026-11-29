#include "addon_l2_and_semirings.hpp"
#include "addon_trop_patterns.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <sys/resource.h>
#include <tuple>
#include <vector>

using namespace cyclicfaq_v3;
using namespace cyclicfaq_addons;

[[noreturn]] static inline void addon_die(const std::string& msg) {
    throw std::runtime_error(msg);
}

static inline double process_max_rss_mb_addon() {
#ifdef __linux__
    std::ifstream sf("/proc/self/status");
    std::string line;
    while (std::getline(sf, line)) {
        if (line.rfind("VmHWM:", 0) == 0) {
            size_t i = 6;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            double kb = 0.0;
            try { kb = std::stod(line.substr(i)); } catch (...) { kb = 0.0; }
            if (kb > 0.0) return kb / 1024.0;
        }
    }
#endif
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
#ifdef __APPLE__
    return (double)ru.ru_maxrss / (1024.0 * 1024.0);
#else
    return (double)ru.ru_maxrss / 1024.0;
#endif
}

static inline double med_vec(std::vector<double>& v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

static inline std::pair<double, double> med_iqr_vec(std::vector<double> v) {
    if (v.empty()) return {0.0, 0.0};
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    double med = v[n / 2];
    double q25 = v[n / 4];
    double q75 = v[(3 * n) / 4];
    return {med, std::max(0.0, q75 - q25)};
}

static inline std::string basename_noext(const std::string& path) {
    size_t sl = path.find_last_of('/');
    std::string fn = (sl == std::string::npos) ? path : path.substr(sl + 1);
    size_t dot = fn.find_last_of('.');
    return (dot == std::string::npos) ? fn : fn.substr(0, dot);
}

static inline bool ov_iv(const Iv& a, const Iv& b) {
    return std::max(a.s, b.s) < std::min(a.e, b.e);
}

static inline bool ov_delta(const Iv& a, const Iv& b, int32_t d) {
    return (int64_t)a.s < (int64_t)b.e + (int64_t)d &&
           (int64_t)b.s < (int64_t)a.e + (int64_t)d;
}

static inline void compute_batch_hashes(const std::vector<GroupData>& groups,
                                        const std::vector<__int128>& c4,
                                        const std::vector<TropVal>& trop,
                                        int& out_active,
                                        __int128& out_tot,
                                        TropVal& out_glob_trop,
                                        uint64_t& out_c4_hash,
                                        uint64_t& out_trop_hash) {
    out_active = 0;
    out_tot = 0;
    out_glob_trop = TropVal{false, 0};
    out_c4_hash = 1469598103934665603ULL;
    out_trop_hash = 1469598103934665603ULL;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        out_tot += c4[gi];
        if (c4[gi] > 0) {
            out_active++;
            if (!trop[gi].ok) addon_die("compute_batch_hashes: c4 > 0 but trop not ok");
            out_glob_trop = tv_max(out_glob_trop, trop[gi]);
            uint64_t lo = (uint64_t)c4[gi], hi = (uint64_t)(c4[gi] >> 64);
            out_c4_hash ^= (uint64_t)groups[gi].grp_id; out_c4_hash *= 1099511628211ULL;
            out_c4_hash ^= lo; out_c4_hash *= 1099511628211ULL;
            out_c4_hash ^= hi; out_c4_hash *= 1099511628211ULL;
            out_trop_hash ^= (uint64_t)groups[gi].grp_id; out_trop_hash *= 1099511628211ULL;
            out_trop_hash ^= (uint64_t)trop[gi].val; out_trop_hash *= 1099511628211ULL;
        }
    }
}

static inline void verify_parity(const std::string& label, const std::string& wid,
                                 const std::vector<GroupData>& groups,
                                 const std::vector<__int128>& c4,
                                 const std::vector<TropVal>& trop,
                                 __int128 ref_tot, TropVal ref_gt,
                                 uint64_t ref_c4h, uint64_t ref_trh) {
    int act = 0;
    __int128 tot = 0;
    TropVal gt;
    uint64_t c4h = 0, trh = 0;
    compute_batch_hashes(groups, c4, trop, act, tot, gt, c4h, trh);
    if (tot != ref_tot || gt != ref_gt || c4h != ref_c4h || trh != ref_trh) {
        addon_die("Parity mismatch in " + label + " on " + wid +
            ": got tot=" + to_str_i128(tot) + " c4h=" + std::to_string(c4h) +
            " vs ref tot=" + to_str_i128(ref_tot) + " c4h=" + std::to_string(ref_c4h));
    }
}

// ============================================================================
// Timestamp Quantization & Synthetic Stress Generators (Zipf / RoleSkew / Pareto)
// ============================================================================
static inline std::vector<GroupData> quantize_groups(const std::vector<GroupData>& groups, int32_t q_sec) {
    if (q_sec <= 1) return groups;
    std::vector<GroupData> out(groups.size());
    const int64_t q = (int64_t)q_sec;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        out[gi].grp_id = groups[gi].grp_id;
        out[gi].total_n = groups[gi].total_n;
        int64_t md = 0;
        for (int r = 0; r < 4; ++r) {
            out[gi].r4[r].reserve(groups[gi].r4[r].size());
            for (const auto& x : groups[gi].r4[r]) {
                int64_t s64 = (int64_t)x.s;
                int64_t e64 = (int64_t)x.e;
                int64_t sq = (s64 >= 0) ? ((s64 / q) * q) : (((s64 - q + 1) / q) * q);
                int64_t eq = (e64 >= 0) ? (((e64 + q - 1) / q) * q) : ((e64 / q) * q);
                if (eq <= sq) eq = sq + q;
                if (eq > (int64_t)std::numeric_limits<int32_t>::max() - 4) {
                    addon_die("quantize_groups exceeded int32 range");
                }
                int64_t d = eq - sq;
                if (d > md) md = d;
                out[gi].r4[r].push_back(Iv{(int32_t)sq, (int32_t)eq, x.id, x.w});
            }
        }
        out[gi].max_dur = md;
    }
    return out;
}

static inline size_t count_distinct_se(const std::vector<GroupData>& groups) {
    size_t tot = 0;
    ScratchArena ar;
    std::vector<IvClass> tmp;
    for (const auto& g : groups) {
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), tmp, ar, false);
            tot += tmp.size();
        }
    }
    return tot;
}

static inline size_t count_after_nrc(const std::vector<GroupData>& groups) {
    size_t tot = 0;
    ScratchArena ar;
    std::array<std::vector<IvClass>, 4> cls;
    for (const auto& g : groups) {
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        for (int r = 0; r < 4; ++r) consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls[r], ar, false);
        std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
        auto slices = gapsplit_slices_cls(sp);
        for (const auto& sl : slices) {
            std::array<Span<const IvClass>, 4> comp;
            if (nrc_compress_c4(slice_view(sl, sp), comp, ar)) {
                for (int r = 0; r < 4; ++r) tot += comp[r].size();
            }
        }
    }
    return tot;
}

static inline std::pair<double, int64_t> measure_avg_deg01(const std::vector<GroupData>& groups) {
    int64_t tot_r0 = 0, tot_pairs = 0, tot_ndist = 0;
    ScratchArena ar;
    std::vector<IvClass> tmp;
    for (const auto& g : groups) {
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), tmp, ar, false);
            tot_ndist += (int64_t)tmp.size();
        }
        if (g.r4[0].empty() || g.r4[1].empty()) continue;
        tot_r0 += (int64_t)g.r4[0].size();
        struct Ev { int32_t t; int kind; };
        std::vector<Ev> evs;
        evs.reserve(2 * (g.r4[0].size() + g.r4[1].size()));
        for (const auto& x : g.r4[0]) { evs.push_back({x.s, 2}); evs.push_back({x.e, 0}); }
        for (const auto& x : g.r4[1]) { evs.push_back({x.s, 3}); evs.push_back({x.e, 1}); }
        std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
            return a.t != b.t ? a.t < b.t : a.kind < b.kind;
        });
        int64_t a0 = 0, a1 = 0;
        for (const auto& ev : evs) {
            if (ev.kind == 0) a0--;
            else if (ev.kind == 1) a1--;
            else if (ev.kind == 2) { tot_pairs += a1; a0++; }
            else { tot_pairs += a0; a1++; }
        }
    }
    return {tot_r0 > 0 ? (double)tot_pairs / (double)tot_r0 : 0.0, tot_ndist};
}

static inline std::vector<GroupData> make_zipf_groups(int total_N, int num_groups, double alpha,
                                                      int32_t dom, int32_t width, uint64_t seed) {
    std::vector<double> probs(num_groups, 0.0);
    double sum_p = 0.0;
    for (int g = 0; g < num_groups; ++g) {
        probs[g] = std::pow((double)(g + 1), -alpha);
        sum_p += probs[g];
    }
    std::vector<int> counts(num_groups, 4);
    int rem = total_N - 4 * num_groups;
    if (rem < 0) addon_die("make_zipf_groups: total_N < 4 * num_groups");
    int assigned = 0;
    for (int g = 0; g < num_groups; ++g) {
        int add = (int)std::floor((double)rem * probs[g] / sum_p);
        counts[g] += add;
        assigned += add;
    }
    int leftover = rem - assigned;
    for (int g = 0; g < leftover; ++g) counts[g % num_groups]++;

    std::mt19937_64 rng(seed);
    std::vector<GroupData> out(num_groups);
    int32_t row_id = 0;
    for (int g = 0; g < num_groups; ++g) {
        out[g].grp_id = g + 1;
        out[g].total_n = counts[g];
        int ng = counts[g];
        for (int i = 0; i < ng; ++i) {
            int r = i & 3;
            int32_t s = (int32_t)(rng() % (uint64_t)(dom - width));
            int32_t dur = (int32_t)(width / 2 + (int32_t)(rng() % (uint64_t)std::max<int32_t>(1, width)));
            int32_t e = s + dur;
            int64_t w = (int64_t)(rng() % 100000) - 20000;
            out[g].r4[r].push_back(Iv{s, e, row_id++, w});
            if (dur > out[g].max_dur) out[g].max_dur = dur;
        }
    }
    return out;
}

static inline std::vector<GroupData> make_role_skew_groups(const std::array<int, 4>& sizes,
                                                           int32_t dom, int32_t width, uint64_t seed) {
    std::mt19937_64 rng(seed);
    GroupData g;
    g.grp_id = 1;
    int32_t row_id = 0;
    for (int r = 0; r < 4; ++r) {
        g.r4[r].reserve(sizes[r]);
        for (int i = 0; i < sizes[r]; ++i) {
            int32_t s = (int32_t)(rng() % (uint64_t)(dom - width));
            int32_t dur = (int32_t)(width / 2 + (int32_t)(rng() % (uint64_t)std::max<int32_t>(1, width)));
            int32_t e = s + dur;
            int64_t w = (int64_t)(rng() % 100000) - 20000;
            g.r4[r].push_back(Iv{s, e, row_id++, w});
            g.total_n++;
            if (dur > g.max_dur) g.max_dur = dur;
        }
    }
    return {std::move(g)};
}

static inline std::vector<GroupData> make_pareto_groups(int n_total, double pareto_alpha,
                                                        int32_t dom, int32_t min_dur, int32_t max_dur_cap,
                                                        uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> u01(1e-9, 1.0 - 1e-9);
    GroupData g;
    g.grp_id = 1;
    int n_per = n_total / 4;
    int32_t row_id = 0;
    for (int r = 0; r < 4; ++r) {
        g.r4[r].reserve(n_per);
        for (int i = 0; i < n_per; ++i) {
            double u = u01(rng);
            double raw_d = (double)min_dur / std::pow(u, 1.0 / pareto_alpha);
            int32_t dur = (int32_t)std::min<double>((double)max_dur_cap, std::max<double>((double)min_dur, raw_d));
            int32_t s = (int32_t)(rng() % (uint64_t)std::max<int32_t>(1, dom - dur - 1));
            int32_t e = s + dur;
            int64_t w = (int64_t)(rng() % 100000) - 20000;
            g.r4[r].push_back(Iv{s, e, row_id++, w});
            g.total_n++;
            if (dur > g.max_dur) g.max_dur = dur;
        }
    }
    return {std::move(g)};
}

// ============================================================================
// Brute-force Oracles for Self-Test (zero bare assert!)
// ============================================================================
static inline ProductResult bf_c4_delta(const std::array<std::vector<Iv>, 4>& R, int32_t delta) {
    __int128 cnt = 0;
    TropVal best{false, 0};
    for (const auto& a : R[0]) {
        for (const auto& b : R[1]) if (ov_delta(a, b, delta)) {
            for (const auto& c : R[2]) if (ov_delta(b, c, delta)) {
                for (const auto& d : R[3]) if (ov_delta(c, d, delta) && ov_delta(d, a, delta)) {
                    cnt += 1;
                    best = tv_max(best, tv_to_i64(TropVal128{
                        true, (__int128)a.w + (__int128)b.w + (__int128)c.w + (__int128)d.w}));
                }
            }
        }
    }
    return {cnt, best};
}

static inline __int128 bf_bct_c4_k3(const std::array<std::vector<Iv>, 6>& R) {
    __int128 ans = 0;
    for (const auto& v0 : R[0]) {
        __int128 c_k3 = 0;
        for (const auto& v4 : R[4]) if (ov_iv(v0, v4)) {
            for (const auto& v5 : R[5]) if (ov_iv(v0, v5) && ov_iv(v4, v5)) {
                c_k3++;
            }
        }
        if (c_k3 == 0) continue;
        __int128 c_c4 = 0;
        for (const auto& v1 : R[1]) if (ov_iv(v0, v1)) {
            for (const auto& v2 : R[2]) if (ov_iv(v0, v2)) {
                for (const auto& v3 : R[3]) if (ov_iv(v1, v3) && ov_iv(v2, v3)) {
                    c_c4++;
                }
            }
        }
        ans += c_c4 * c_k3;
    }
    return ans;
}

template <typename SR, size_t K>
static inline typename SR::Val bf_pattern_sr(const std::array<std::vector<Iv>, K>& R,
                                             const std::vector<std::pair<int, int>>& edges) {
    using Val = typename SR::Val;
    std::vector<std::vector<int>> adj(K);
    for (auto [u, v] : edges) {
        if (u < v) adj[v].push_back(u);
        else adj[u].push_back(v);
    }
    std::array<const Iv*, K> cur{};
    Val total = SR::zero();
    std::function<void(size_t, Val)> dfs = [&](size_t d, Val acc) {
        if (d == K) {
            total = SR::add(total, acc);
            return;
        }
        for (const auto& iv : R[d]) {
            bool ok = true;
            for (int u : adj[d]) {
                if (!ov_iv(*cur[u], iv)) { ok = false; break; }
            }
            if (ok) {
                cur[d] = &iv;
                dfs(d + 1, SR::mul(acc, SR::from_w(iv.w)));
            }
        }
    };
    dfs(0, SR::one());
    return total;
}

static int cmd_selftest(int argc, char** argv) {
    std::string sample_gbin = (argc >= 3) ? argv[2] : "";
    std::mt19937_64 rng(20261125ULL);
    CostModelParams cmp{256, 1.0, 0.15, 1.6};

    for (int t = 0; t < 150; ++t) {
        std::vector<GroupData> gs(1 + (t % 4));
        bool extreme = (t % 5 == 0);
        int max_c = (t < 15) ? 4 : 25;
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            gs[gi].grp_id = (int32_t)(gi + 1);
            int n_per = 4 + (int)(rng() % 5);
            for (int r = 0; r < 4; ++r) {
                for (int i = 0; i < n_per; ++i) {
                    int32_t s = (int32_t)(rng() % (uint64_t)max_c);
                    int32_t e = s + 1 + (int32_t)(rng() % (uint64_t)(max_c / 2 + 2));
                    int64_t w = extreme
                        ? ((rng() % 2 == 0) ? -200000000000000000LL + (int64_t)(rng() % 1000)
                                            : 200000000000000000LL - (int64_t)(rng() % 1000))
                        : ((int64_t)(rng() % 200) - 100);
                    gs[gi].r4[r].push_back(Iv{s, e, i, w});
                    gs[gi].total_n++;
                    if (e - s > gs[gi].max_dur) gs[gi].max_dur = e - s;
                }
            }
        }

        std::vector<__int128> exp_c(gs.size());
        std::vector<TropVal> exp_t(gs.size());
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            auto r = bf_c4_delta(gs[gi].r4, 0);
            exp_c[gi] = r.count;
            exp_t[gi] = r.trop;
        }
        int act_ref = 0; __int128 tot_ref = 0; TropVal gt_ref; uint64_t c4h_ref = 0, trh_ref = 0;
        compute_batch_hashes(gs, exp_c, exp_t, act_ref, tot_ref, gt_ref, c4h_ref, trh_ref);

        std::vector<__int128> c_out; std::vector<TropVal> t_out; bool to = false;
        run_l2_waterfall_1t(gs, false, false, false, 60.0, c_out, t_out);
        verify_parity("selftest_W0_Naive", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_l2_waterfall_1t(gs, true, false, false, 60.0, c_out, t_out);
        verify_parity("selftest_W1_Cons", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_l2_waterfall_1t(gs, true, true, false, 60.0, c_out, t_out);
        verify_parity("selftest_W2_L2Pure", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_v3_waterfall_1t(gs, false, false, false, c_out, t_out);
        verify_parity("selftest_W3_PrefixArena", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_v3_waterfall_1t(gs, true, false, false, c_out, t_out);
        verify_parity("selftest_W4_Radix", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_v3_waterfall_1t(gs, true, true, false, c_out, t_out);
        verify_parity("selftest_W5_Fastpath", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_v3_waterfall_1t(gs, true, true, true, c_out, t_out);
        verify_parity("selftest_W6_NRC_PureV3", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_sweep_csr_1t(gs, 60.0, c_out, t_out, to);
        if (to) addon_die("selftest_SweepCSR unexpected timeout");
        verify_parity("selftest_SweepCSR", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        run_naive_group_only_mt(gs, false, cmp, 4, c_out, t_out);
        verify_parity("selftest_NaiveMT", "rnd", gs, c_out, t_out, tot_ref, gt_ref, c4h_ref, trh_ref);

        std::vector<uint8_t> hb_early, hb_full;
        run_boolean_1t(gs, true, hb_early);
        run_boolean_1t(gs, false, hb_full);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            uint8_t exp_b = (exp_c[gi] > 0) ? 1 : 0;
            if (hb_early[gi] != exp_b || hb_full[gi] != exp_b) {
                addon_die("selftest Boolean parity mismatch at trial " + std::to_string(t));
            }
        }
        run_count_only_1t(gs, c_out);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            if (c_out[gi] != exp_c[gi]) addon_die("selftest COUNT-only mismatch");
        }
        run_max_only_1t(gs, t_out);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            if (t_out[gi] != exp_t[gi]) addon_die("selftest MAX-only mismatch");
        }

        for (size_t gi = 0; gi < gs.size(); ++gi) {
            if (exp_c[gi] > 0) {
                Witness w1 = extract_trop_witness(gs[gi].grp_id, gs[gi].r4);
                Witness w2 = extract_trop_witness_gs(gs[gi].grp_id, gs[gi].r4);
                if (w1.val != exp_t[gi] || w2.val != exp_t[gi]) addon_die("selftest Witness val mismatch");
                for (const Witness* wp : {&w1, &w2}) {
                    if (!ov_iv(wp->x[0], wp->x[1]) || !ov_iv(wp->x[1], wp->x[2]) ||
                        !ov_iv(wp->x[2], wp->x[3]) || !ov_iv(wp->x[3], wp->x[0])) {
                        addon_die("selftest Witness edges do not form valid C4");
                    }
                    if (wp->x[0].w + wp->x[1].w + wp->x[2].w + wp->x[3].w != exp_t[gi].val) {
                        addon_die("selftest Witness weight sum mismatch");
                    }
                }
            }
        }

        for (int32_t d : {0, 3, 6}) {
            auto padded = pad_groups_for_delta(gs, d);
            auto b_pad = solve_c4_batch(padded, true, 1, cmp);
            for (size_t gi = 0; gi < gs.size(); ++gi) {
                auto exp_d = bf_c4_delta(gs[gi].r4, d);
                if (b_pad.c4_counts[gi] != exp_d.count || b_pad.trop_max[gi] != exp_d.trop) {
                    addon_die("selftest delta-Tolerance C4 mismatch for d=" + std::to_string(d));
                }
            }
        }
    }
    std::cout << "[ADDON-T01] Waterfall (W0..W6) + Sweep+CSR + 5 Semirings + WitnessGS + delta-Tol vs BF (150 trials): PASS\n";

    for (int t = 0; t < 200; ++t) {
        std::array<std::vector<Iv>, 6> R6;
        int max_c = (t < 30) ? 4 : 18;
        for (int k = 0; k < 6; ++k) {
            int nk = 3 + (int)(rng() % 4);
            for (int i = 0; i < nk; ++i) {
                int32_t s = (int32_t)(rng() % (uint64_t)max_c);
                int32_t e = s + 1 + (int32_t)(rng() % (uint64_t)(max_c / 2 + 2));
                R6[k].push_back(Iv{s, e, i, 1});
            }
        }
        __int128 got = bct_c4_k3_count_exact(R6);
        __int128 exp = bf_bct_c4_k3(R6);
        if (got != exp) {
            addon_die("selftest BCT C4+K3 mismatch at t=" + std::to_string(t));
        }
    }
    std::cout << "[ADDON-T02] Block-Cut Tree C4+K3 O(N log N) vs O(N^6) BF (200 trials): PASS\n";

    {
        const std::vector<std::pair<int, int>> E_DIA = {{0,1},{1,2},{2,3},{3,0},{1,3}};
        const std::vector<std::pair<int, int>> E_K23 = {{0,2},{0,3},{0,4},{1,2},{1,3},{1,4}};
        const std::vector<std::pair<int, int>> E_O1  = {{0,1},{0,2},{1,3},{1,4},{2,3},{2,4},{3,5},{4,5}};
        const std::vector<std::pair<int, int>> E_O4  = {{1,0},{1,3},{1,4},{1,5},{2,0},{2,3},{2,4},{2,5},{3,5},{4,5}};
        const std::vector<std::pair<int, int>> E_BCT = {{0,1},{0,2},{1,3},{2,3},{0,4},{0,5},{4,5}};

        for (int t = 0; t < 100; ++t) {
            bool extreme = (t % 4 == 0);
            int max_c = (t < 25) ? 4 : 18;
            std::array<std::vector<Iv>, 6> R6;
            for (int k = 0; k < 6; ++k) {
                int nk = 2 + (int)(rng() % 3);
                for (int i = 0; i < nk; ++i) {
                    int32_t s = (int32_t)(rng() % (uint64_t)max_c);
                    int32_t e = s + 1 + (int32_t)(rng() % (uint64_t)(max_c / 2 + 2));
                    int64_t w = extreme
                        ? ((rng() % 2 == 0) ? -200000000000000000LL + (int64_t)(rng() % 1000)
                                            : 200000000000000000LL - (int64_t)(rng() % 1000))
                        : ((int64_t)(rng() % 200) - 100);
                    R6[k].push_back(Iv{s, e, i, w});
                }
                if (t < 25 && !R6[k].empty()) {
                    Iv dup = R6[k][0];
                    dup.w += (rng() % 2 == 0) ? 7 : -7;
                    R6[k].push_back(dup);
                }
            }
            std::array<std::vector<Iv>, 4> R4 = {R6[0], R6[1], R6[2], R6[3]};
            std::array<std::vector<Iv>, 5> R5 = {R6[0], R6[1], R6[2], R6[3], R6[4]};
            std::array<std::vector<Iv>, 4> U4;
            std::array<std::vector<Iv>, 5> U5;
            std::array<std::vector<Iv>, 6> U6;
            for (int k = 0; k < 4; ++k) { U4[k] = R4[k]; for (auto& x : U4[k]) x.w = 1; }
            for (int k = 0; k < 5; ++k) { U5[k] = R5[k]; for (auto& x : U5[k]) x.w = 1; }
            for (int k = 0; k < 6; ++k) { U6[k] = R6[k]; for (auto& x : U6[k]) x.w = 1; }

            if (diamond_sr_exact<TRingSR>(U4) != diamond_count_exact(U4)) addon_die("selftest Diamond Ring parity fail");
            if (k23_sr_exact<TRingSR>(U5) != k23_count_exact(U5)) addon_die("selftest K23 Ring parity fail");
            if (open1_k33e_sr_exact<TRingSR>(U6) != k33_minus_e_family_count_exact(U6, false, false)) addon_die("selftest Open1 Ring parity fail");
            if (open4_p3k1_ik2_sr_exact<TRingSR>(U6) != p3_k1_join_count_exact(U6, false)) addon_die("selftest Open4 Ring parity fail");
            if (bct_c4_k3_sr_exact<TRingSR>(U6) != bct_c4_k3_count_exact(U6)) addon_die("selftest BCT Ring parity fail");

            bool to = false;
            auto td = trop_diamond_exact(R4);
            if (td != tv_to_i64(bf_pattern_sr<ATropSR, 4>(R4, E_DIA)) || td != static_max_end_dfs_trop_pattern<4>(R4, E_DIA, 10.0, to)) {
                addon_die("selftest Diamond Trop mismatch at t=" + std::to_string(t));
            }
            auto tk = trop_k23_exact(R5);
            if (tk != tv_to_i64(bf_pattern_sr<ATropSR, 5>(R5, E_K23)) || tk != static_max_end_dfs_trop_pattern<5>(R5, E_K23, 10.0, to)) {
                addon_die("selftest K23 Trop mismatch at t=" + std::to_string(t));
            }
            auto to1 = trop_open1_exact(R6);
            if (to1 != tv_to_i64(bf_pattern_sr<ATropSR, 6>(R6, E_O1)) || to1 != static_max_end_dfs_trop_pattern<6>(R6, E_O1, 10.0, to)) {
                addon_die("selftest Open1 Trop mismatch at t=" + std::to_string(t));
            }
            auto to4 = trop_open4_exact(R6);
            if (to4 != tv_to_i64(bf_pattern_sr<ATropSR, 6>(R6, E_O4)) || to4 != static_max_end_dfs_trop_pattern<6>(R6, E_O4, 10.0, to)) {
                addon_die("selftest Open4 Trop mismatch at t=" + std::to_string(t));
            }
            auto tb = trop_bct_c4_k3_exact(R6);
            if (tb != tv_to_i64(bf_pattern_sr<ATropSR, 6>(R6, E_BCT)) || tb != static_max_end_dfs_trop_pattern<6>(R6, E_BCT, 10.0, to)) {
                addon_die("selftest BCT Trop mismatch at t=" + std::to_string(t));
            }
        }
        std::cout << "[ADDON-T05] Zero-Subtraction Tropical (max,+) Multi-Pattern Solvers (Dia, K23, O1, O4, BCT) + Ring + StaticMaxEndIndex+DFS vs BF (100 trials): PASS\n";

        // Regression test [ADDON-T06]: exact INT64_MAX cancellation associativity [-M, M, M, 0] (Bug #6)
        const int64_t M = std::numeric_limits<int64_t>::max();
        const std::vector<std::pair<std::array<int64_t, 6>, int64_t>> cases = {
            {{-M, M, M, 0, 0, 0}, M},
            {{M, M, -M, 0, 0, 0}, M},
            {{0, M, -M, M, 0, 0}, M},
            {{M, -M, M, -M, M, 0}, M},
            {{-M, -M, M, M, M, -M}, 0},
        };
        for (size_t ci = 0; ci < cases.size(); ++ci) {
            const auto& [ws, exp_6v] = cases[ci];
            std::array<std::vector<Iv>, 6> S6;
            for (int k = 0; k < 6; ++k) S6[k] = {Iv{0, 1, k, ws[k]}};
            std::array<std::vector<Iv>, 4> S4 = {S6[0], S6[1], S6[2], S6[3]};
            std::array<std::vector<Iv>, 5> S5 = {S6[0], S6[1], S6[2], S6[3], S6[4]};
            bool to = false;
            auto rd = trop_diamond_exact(S4);
            if (rd != tv_to_i64(bf_pattern_sr<ATropSR, 4>(S4, E_DIA)) || rd != static_max_end_dfs_trop_pattern<4>(S4, E_DIA, 10.0, to)) {
                addon_die("T06 Diamond associativity fail at case " + std::to_string(ci));
            }
            if (ci == 0 && rd != TropVal{true, M}) addon_die("T06 exact [-M,M,M,0] Diamond must equal M");
            auto rk = trop_k23_exact(S5);
            if (rk != tv_to_i64(bf_pattern_sr<ATropSR, 5>(S5, E_K23)) || rk != static_max_end_dfs_trop_pattern<5>(S5, E_K23, 10.0, to)) {
                addon_die("T06 K23 associativity fail at case " + std::to_string(ci));
            }
            auto r1 = trop_open1_exact(S6);
            if (r1 != tv_to_i64(bf_pattern_sr<ATropSR, 6>(S6, E_O1)) || r1 != static_max_end_dfs_trop_pattern<6>(S6, E_O1, 10.0, to)) {
                addon_die("T06 Open1 associativity fail at case " + std::to_string(ci));
            }
            auto r4 = trop_open4_exact(S6);
            if (r4 != tv_to_i64(bf_pattern_sr<ATropSR, 6>(S6, E_O4)) || r4 != static_max_end_dfs_trop_pattern<6>(S6, E_O4, 10.0, to)) {
                addon_die("T06 Open4 associativity fail at case " + std::to_string(ci));
            }
            auto rb = trop_bct_c4_k3_exact(S6);
            if (rb != tv_to_i64(bf_pattern_sr<ATropSR, 6>(S6, E_BCT)) || rb != static_max_end_dfs_trop_pattern<6>(S6, E_BCT, 10.0, to)) {
                addon_die("T06 BCT associativity fail at case " + std::to_string(ci));
            }
            if (rb != TropVal{true, exp_6v}) addon_die("T06 exact 6-vtx sum mismatch");
            GroupData gg;
            gg.grp_id = 1; gg.total_n = 4; gg.max_dur = 1; gg.r4 = S4;
            std::vector<GroupData> gvec = {gg};
            std::vector<__int128> cc; std::vector<TropVal> tc; bool c_to = false, c_cap = false;
            run_sweep_csr_1t(gvec, 5.0, cc, tc, c_to, &c_cap);
            if (c_to || c_cap || cc[0] != 1 || tc[0] != rd) addon_die("T06 C4 Sweep+CSR fail");
        }
        std::cout << "[ADDON-T06] INT64_MAX Associativity Regression [-M,M,M,0] (All 5 Tropical + StaticMaxEndIndex+DFS + C4 Sweep+CSR): PASS\n";

        // Regression test [ADDON-T06b]: Bug #6 W0..W5 + Engine + MAX-only + Sweep+CSR on split leaves
        // (INT64_MAX, INT64_MAX, 0, 0) & (0, INT64_MAX, INT64_MAX, -INT64_MAX)
        const std::vector<std::pair<std::array<int64_t, 4>, int64_t>> c4_cases = {
            {{M, M, 0, 0}, M},
            {{0, M, M, -M}, M},
            {{-M, M, M, 0}, M},
            {{M, M, -M, 0}, M},
        };
        for (size_t ci = 0; ci < c4_cases.size(); ++ci) {
            const auto& ws4 = c4_cases[ci].first;
            const int64_t exp_v = c4_cases[ci].second;
            for (int split_leaves = 0; split_leaves <= 1; ++split_leaves) {
                GroupData g4;
                g4.grp_id = 77; g4.total_n = 4; g4.max_dur = 10;
                for (int r = 0; r < 4; ++r) {
                    int32_t s = split_leaves ? r : 0;
                    g4.r4[r] = {Iv{s, 10, r, ws4[r]}};
                }
                std::vector<GroupData> gv = {g4};
                std::vector<__int128> cc; std::vector<TropVal> tc; bool to = false, cap = false;
                auto check_res = [&](const char* tag) {
                    if (cc.size() != 1 || tc.size() != 1 || cc[0] != 1 || !tc[0].ok || tc[0].val != exp_v) {
                        addon_die(std::string("T06b C4 overflow/associativity fail on ") + tag
                            + " case=" + std::to_string(ci) + " split=" + std::to_string(split_leaves)
                            + " got=" + (tc.empty() ? std::string("empty") : std::to_string(tc[0].val))
                            + " exp=" + std::to_string(exp_v));
                    }
                };
                run_l2_waterfall_1t(gv, false, false, false, 10.0, cc, tc); check_res("W0_L2Naive");
                run_l2_waterfall_1t(gv, true, false, false, 10.0, cc, tc);  check_res("W1_L2Cons");
                run_l2_waterfall_1t(gv, true, true, false, 10.0, cc, tc);   check_res("W2_L2Pure");
                run_v3_waterfall_1t(gv, false, false, false, cc, tc);       check_res("W3_v3Mask");
                run_v3_waterfall_1t(gv, true, true, false, cc, tc);         check_res("W5_v3Fast");
                run_engine_1t(gv, ENG_PURE_V3, cmp, 10.0, cc, tc, to);      check_res("ENG_PURE_V3");
                run_engine_1t(gv, ENG_HYBRID_V3, cmp, 10.0, cc, tc, to);    check_res("ENG_HYBRID_V3");
                run_sweep_csr_1t(gv, 10.0, cc, tc, to, &cap);
                if (to || cap) addon_die("T06b Sweep+CSR unexpected timeout/cap");
                check_res("SweepCSR");
                cc.assign(1, 1);
                run_max_only_1t(gv, tc); check_res("MAX_ONLY");
            }
        }
        std::cout << "[ADDON-T06b] C4 INT64_MAX L2ProdSeg + MaxOnlySegMask + Engine Regression (W0..W5/Pure/Hyb/SweepCSR/MaxOnly): PASS\n";
    }

    // Regression test [ADDON-T07]: Bug #4 int64_t quantile on [INT32_MIN, INT32_MAX) -> 4294967295LL
    {
        const int32_t s_min = std::numeric_limits<int32_t>::min();
        const int32_t e_max = std::numeric_limits<int32_t>::max();
        std::array<std::vector<Iv>, 4> R_wide;
        for (int r = 0; r < 4; ++r) R_wide[r] = {Iv{s_min, e_max, r, 1}};
        int64_t wide_md = (int64_t)e_max - (int64_t)s_min;
        for (int q : {50, 90, 99}) {
            int64_t qv_v3 = c4_bottleneck_quantile_exact(R_wide, q, 1, wide_md, true);
            int64_t qv_v2 = c4_bottleneck_quantile_exact(R_wide, q, 1, wide_md, false);
            if (qv_v3 != 4294967295LL || qv_v2 != 4294967295LL) {
                addon_die("T07 wide int64_t quantile mismatch: expected 4294967295");
            }
        }
        std::cout << "[ADDON-T07] Wide [INT32_MIN, INT32_MAX) Quantile Regression (4294967295LL): PASS\n";
    }

    {
        auto zgs = make_zipf_groups(12000, 100, 1.5, 10000000, 100000, 12345ULL);
        auto b_ref = solve_c4_batch(zgs, true, 1, cmp);
        std::vector<__int128> c_out; std::vector<TropVal> t_out;
        run_naive_group_only_mt(zgs, false, cmp, 4, c_out, t_out);
        verify_parity("selftest_Zipf_NaiveMT", "zipf", zgs, c_out, t_out,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        auto b_snap = solve_c4_batch(zgs, false, 4, cmp);
        verify_parity("selftest_Zipf_SnapMT", "zipf", zgs, b_snap.c4_counts, b_snap.trop_max,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);

        __int128 prev_c4 = -1;
        for (int32_t q : {1, 10, 60, 300}) {
            auto qgs = quantize_groups(zgs, q);
            auto bq = solve_c4_batch(qgs, true, 1, cmp);
            if (bq.total_c4 < prev_c4) addon_die("selftest quantizer monotonicity violated");
            prev_c4 = bq.total_c4;
        }
    }
    std::cout << "[ADDON-T03] Zipf Generator + Quantizer Monotonicity + MT Parity: PASS\n";

    // [ADDON-T08]: Single-variable W3 (std::sort) vs W4 (sort_evs_inplace) parity across E<96 & E>=96 tie-heavy groups
    {
        auto t8_gs = make_zipf_groups(2400, 16, 1.2, 120, 40, 7777ULL);
        auto b_ref = solve_c4_batch(t8_gs, true, 1, cmp);
        std::vector<__int128> c3, c4, c5, c6;
        std::vector<TropVal> t3, t4, t5, t6;
        run_v3_waterfall_1t(t8_gs, false, false, false, c3, t3);
        run_v3_waterfall_1t(t8_gs, true,  false, false, c4, t4);
        run_v3_waterfall_1t(t8_gs, true,  true,  false, c5, t5);
        run_v3_waterfall_1t(t8_gs, true,  true,  true,  c6, t6);
        verify_parity("T08_W3_stdsort", "t08_zipf", t8_gs, c3, t3,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        verify_parity("T08_W4_radix", "t08_zipf", t8_gs, c4, t4,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        verify_parity("T08_W5_fast", "t08_zipf", t8_gs, c5, t5,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        verify_parity("T08_W6_nrc", "t08_zipf", t8_gs, c6, t6,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        if (c3 != c4 || t3 != t4) addon_die("T08 W3 std::sort vs W4 sort_evs_inplace per-group mismatch");

        // Verify addon_prepare_c4_rotation(..., use_radix=true) matches prepare_c4_rotation()
        ScratchArena ar_a, ar_b;
        std::vector<IvClass> ca = l2_consolidate_by_s(t8_gs[0].r4[0]);
        std::vector<IvClass> cb = l2_consolidate_by_s(t8_gs[0].r4[1]);
        std::vector<IvClass> cc = l2_consolidate_by_s(t8_gs[0].r4[2]);
        std::vector<IvClass> cd = l2_consolidate_by_s(t8_gs[0].r4[3]);
        int nl1 = 0, nl2 = 0;
        bool f1 = false, f2 = false, w1 = false, w2 = false, u32_1 = false, u32_2 = false, u64_1 = false, u64_2 = false;
        std::vector<ProdEv> ev1, ev2;
        bool ok1 = prepare_c4_rotation(ca, cb, cc, cd, 0, 1, 2, 3, ar_a, nl1, f1, w1, u32_1, u64_1, ev1);
        bool ok2 = addon_prepare_c4_rotation(ca, cb, cc, cd, 0, 1, 2, 3, true, ar_b, nl2, f2, w2, u32_2, u64_2, ev2);
        if (ok1 != ok2 || nl1 != nl2 || ev1.size() != ev2.size()) addon_die("T08 addon_prepare_c4_rotation mismatch");
        std::cout << "[ADDON-T08] Single-Variable W3(std::sort) vs W4(sort_evs_inplace) Parity: PASS\n";
    }

    // [ADDON-T09]: Sweep-CSR peak auxiliary memory includes live ScratchArena + touched + pre-abort CSR buffers
    {
        std::vector<GroupData> t9_gs(1);
        t9_gs[0].grp_id = 0;
        for (int r = 0; r < 4; ++r) {
            t9_gs[0].r4[r].reserve(512);
            for (int i = 0; i < 512; ++i) {
                t9_gs[0].r4[r].push_back(Iv{i, 2000 + i, r * 1000 + i, (int64_t)(i + 1)});
            }
        }
        t9_gs[0].total_n = 2048;
        std::vector<__int128> cc; std::vector<TropVal> tt; bool to = false; bool cap = false;
        ScratchArena arena9;
        auto st_ok = run_sweep_csr_1t_with_arena(t9_gs, 10.0, cc, tt, to, arena9, &cap);
        size_t arena_bytes = arena9.current_bytes();
        size_t min_touched_bytes = 512 * sizeof(int32_t);
        if (to || cap || arena_bytes == 0 ||
            st_ok.peak_aux_bytes < vec_bytes(cc) + vec_bytes(tt) + arena_bytes + min_touched_bytes ||
            st_ok.peak_aux_bytes < 1024 * 1024) {
            addon_die("T09 sweep_csr normal run unexpected abort, zero arena, or undercounted peak_aux_bytes");
        }
        // Deterministically hit the in-loop timeout path inside build_bipartite_csr_sweep after >=65536 edges
        std::vector<IvClass> cA, cB;
        consolidate_by_s_into(Span<const Iv>(t9_gs[0].r4[0]), cA, arena9, false);
        consolidate_by_s_into(Span<const Iv>(t9_gs[0].r4[1]), cB, arena9, false);
        BipartiteCSR csr_abort;
        size_t base_abort = vec_bytes(cc) + vec_bytes(tt) + arena9.current_bytes();
        size_t running_e = 0, abort_peak = base_abort;
        bool abort_cap = false;
        auto dl_past = std::chrono::steady_clock::now() - std::chrono::milliseconds(1);
        bool ok_build = build_bipartite_csr_sweep(
            Span<const IvClass>(cA), Span<const IvClass>(cB), csr_abort,
            dl_past, running_e, abort_cap, base_abort, &abort_peak);
        if (ok_build || abort_cap ||
            abort_peak < base_abort + 65536 * sizeof(std::pair<int32_t, int32_t>)) {
            addon_die("T09 build_bipartite_csr_sweep abort path failed to record live arena + pre-abort peak_aux_bytes");
        }
        std::cout << "[ADDON-T09] Sweep-CSR Arena+Pre-Abort Peak Memory Tracking (ok="
                  << (st_ok.peak_aux_bytes / (1024 * 1024)) << "MB, arena="
                  << arena_bytes << "B, abort_peak=" << abort_peak << "B): PASS\n";
    }

    // [ADDON-T10]: Hybrid Sparse-DFS + Dense-Sweep Non-C4 (Diamond & K_{2,3}) Parity + Fallback Trigger
    {
        std::mt19937_64 rng10(4242ULL);
        for (int t = 0; t < 40; ++t) {
            std::array<std::vector<Iv>, 5> R5;
            for (int k = 0; k < 5; ++k) {
                int len = 3 + (int)(rng10() % 8);
                for (int i = 0; i < len; ++i) {
                    int s = (int)(rng10() % 30);
                    int e = s + 1 + (int)(rng10() % 12);
                    int64_t w = (int64_t)(rng10() % 200) - 80;
                    R5[k].push_back({s, e, i, w});
                }
            }
            std::array<std::vector<Iv>, 4> R4 = {R5[0], R5[1], R5[2], R5[3]};
            bool fb_d = false, fb_k = false;
            auto hd = trop_diamond_hybrid(R4, &fb_d);
            auto ed = trop_diamond_exact(R4);
            if (hd != ed) addon_die("T10 trop_diamond_hybrid mismatch");
            auto hk = trop_k23_hybrid(R5, &fb_k);
            auto ek = trop_k23_exact(R5);
            if (hk != ek) addon_die("T10 trop_k23_hybrid mismatch");
        }
        // Dense worst-case adversarial overlap triggers deterministic DFS budget fallback to exact sweep
        std::array<std::vector<Iv>, 4> D4;
        std::array<std::vector<Iv>, 5> D5;
        for (int k = 0; k < 5; ++k) {
            for (int i = 0; i < 40; ++i) {
                Iv x{i, 500 + i, i, (int64_t)(k * 10 + i)};
                D5[k].push_back(x);
                if (k < 4) D4[k].push_back(x);
            }
        }
        bool fb_dense_d = false, fb_dense_k = false;
        if (trop_diamond_hybrid(D4, &fb_dense_d) != trop_diamond_exact(D4) || !fb_dense_d) {
            addon_die("T10 dense Diamond did not trigger hybrid budget fallback");
        }
        if (trop_k23_hybrid(D5, &fb_dense_k) != trop_k23_exact(D5) || !fb_dense_k) {
            addon_die("T10 dense K23 did not trigger hybrid budget fallback");
        }
        std::cout << "[ADDON-T10] Hybrid Sparse-DFS + Dense-Sweep Diamond & K23 (40 random + dense fallback): PASS\n";
    }

    if (!sample_gbin.empty()) {
        int N = 0;
        auto gs = load_gbin(sample_gbin, N);
        auto b_ref = solve_c4_batch(gs, true, 1, cmp);
        std::vector<__int128> c_out, c_w4; std::vector<TropVal> t_out, t_w4; bool to = false;
        run_l2_waterfall_1t(gs, true, true, false, 60.0, c_out, t_out);
        verify_parity("gbin_W2_L2Pure", sample_gbin, gs, c_out, t_out,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        run_v3_waterfall_1t(gs, false, false, false, c_out, t_out);
        verify_parity("gbin_W3_Prefix", sample_gbin, gs, c_out, t_out,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        run_v3_waterfall_1t(gs, true, false, false, c_w4, t_w4);
        verify_parity("gbin_W4_Radix", sample_gbin, gs, c_w4, t_w4,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        if (c_out != c_w4 || t_out != t_w4) addon_die("gbin_W3 vs gbin_W4 per-group parity mismatch");
        run_v3_waterfall_1t(gs, true, true, false, c_out, t_out);
        verify_parity("gbin_W5_Fastpath", sample_gbin, gs, c_out, t_out,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        run_sweep_csr_1t(gs, 60.0, c_out, t_out, to);
        if (!to) {
            verify_parity("gbin_SweepCSR", sample_gbin, gs, c_out, t_out,
                          b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);
        }
        run_naive_group_only_mt(gs, false, cmp, 4, c_out, t_out);
        verify_parity("gbin_NaiveMT", sample_gbin, gs, c_out, t_out,
                      b_ref.total_c4, b_ref.global_trop, b_ref.c4_hash, b_ref.trop_hash);

        std::vector<uint8_t> hb;
        run_boolean_1t(gs, true, hb);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            if (hb[gi] != (b_ref.c4_counts[gi] > 0 ? 1 : 0)) addon_die("gbin Boolean mismatch");
        }
        run_count_only_1t(gs, c_out);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            if (c_out[gi] != b_ref.c4_counts[gi]) addon_die("gbin COUNT-only mismatch");
        }
        run_max_only_1t(gs, t_out);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            if (t_out[gi] != b_ref.trop_max[gi]) addon_die("gbin MAX-only mismatch");
        }
        std::cout << "[ADDON-T04] Real .gbin parity (" << basename_noext(sample_gbin)
                  << ", N=" << N << ", c4=" << to_str_i128(b_ref.total_c4) << "): PASS\n";
    }
    std::cout << "ALL ADDON SELF-TESTS PASSED (0 FAILURES)!\n";
    return 0;
}

static int cmd_perf_target(int argc, char** argv) {
    if (argc < 11) {
        addon_die("Usage: addon_bench perf_target <engine> <threads> <iters> <timeout_sec> <n_min> <c_w> <c_o> <c_p> <gbin>");
    }
    std::string eng = argv[2];
    int threads = std::stoi(argv[3]);
    int iters = std::stoi(argv[4]);
    double timeout_sec = std::stod(argv[5]);
    CostModelParams cmp{std::stoi(argv[6]), std::stod(argv[7]), std::stod(argv[8]), std::stod(argv[9])};
    std::string gpath = argv[10];

    int total_rows = 0;
    auto groups = load_gbin(gpath, total_rows);

    std::vector<__int128> c4;
    std::vector<TropVal> trop;
    bool timed_out = false;
    bool edge_cap_abort = false;
    size_t peak_aux = 0;
    int actual_iters = 0;
    double t0 = wall_ms();

    for (int it = 0; it < iters; ++it) {
        if (it > 0 && (wall_ms() - t0) > timeout_sec * 1000.0) break;
        actual_iters++;
        if (eng == "l2_pure") {
            auto st = run_l2_waterfall_1t(groups, true, true, false, 3600.0, c4, trop);
            if (st.peak_aux_bytes > peak_aux) peak_aux = st.peak_aux_bytes;
        } else if (eng == "v3_pure") {
            if (threads <= 1) {
                auto st = run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, c4, trop, timed_out);
                if (st.peak_aux_bytes > peak_aux) peak_aux = st.peak_aux_bytes;
            } else {
                run_mt_wall(groups, true, cmp, threads, c4, trop);
            }
        } else if (eng == "v3_hybrid") {
            if (threads <= 1) {
                auto st = run_engine_1t(groups, ENG_HYBRID_V3, cmp, 3600.0, c4, trop, timed_out);
                if (st.peak_aux_bytes > peak_aux) peak_aux = st.peak_aux_bytes;
            } else {
                run_mt_wall(groups, false, cmp, threads, c4, trop);
            }
        } else if (eng == "sweep_csr") {
            auto st = run_sweep_csr_1t(groups, timeout_sec, c4, trop, timed_out, &edge_cap_abort);
            if (st.peak_aux_bytes > peak_aux) peak_aux = st.peak_aux_bytes;
            if (timed_out || edge_cap_abort) break;
        } else if (eng == "opp_rank" || eng == "opp_rank_gs" || eng == "lean_wedge" ||
                   eng == "lean_wedge_gs" || eng == "fs_wedge" || eng == "fs_wedge_gs") {
            int ek = (eng == "opp_rank") ? ENG_OPP_RANK_RAW
                   : (eng == "opp_rank_gs") ? ENG_OPP_RANK_GS
                   : (eng == "lean_wedge") ? ENG_LEAN_WEDGE_RAW
                   : (eng == "lean_wedge_gs") ? ENG_LEAN_WEDGE_GS
                   : (eng == "fs_wedge") ? ENG_FS_WEDGE_RAW
                   : ENG_FS_WEDGE_GS;
            auto st = run_engine_1t(groups, ek, cmp, timeout_sec, c4, trop, timed_out);
            if (st.peak_aux_bytes > peak_aux) peak_aux = st.peak_aux_bytes;
            if (timed_out) break;
        } else {
            addon_die("Unknown perf_target engine: " + eng);
        }
    }
    double tot_ms = wall_ms() - t0;
    int act = 0; __int128 tot_c4 = 0; TropVal gt; uint64_t c4h = 0, trh = 0;
    if (!timed_out && !edge_cap_abort) compute_batch_hashes(groups, c4, trop, act, tot_c4, gt, c4h, trh);

    std::cout << "{\"engine\": \"" << eng << "\", \"threads\": " << threads
              << ", \"workload\": \"" << basename_noext(gpath) << "\""
              << ", \"total_rows\": " << total_rows
              << ", \"actual_iters\": " << actual_iters
              << ", \"timed_out\": " << (timed_out ? "true" : "false")
              << ", \"edge_cap_abort\": " << (edge_cap_abort ? "true" : "false")
              << ", \"wall_ms_total\": " << std::fixed << std::setprecision(3) << tot_ms
              << ", \"wall_ms_per_iter\": " << (tot_ms / std::max(1, actual_iters))
              << ", \"peak_aux_mb\": " << ((double)peak_aux / (1024.0 * 1024.0))
              << ", \"process_max_rss_mb\": " << process_max_rss_mb_addon()
              << ", \"total_c4\": \"" << to_str_i128(tot_c4) << "\""
              << ", \"global_trop\": " << (gt.ok ? gt.val : 0)
              << ", \"trop_ok\": " << (gt.ok ? "true" : "false")
              << ", \"c4_hash\": \"" << c4h << "\""
              << ", \"trop_hash\": \"" << trh << "\"}\n";
    return 0;
}

static int cmd_waterfall(int argc, char** argv) {
    if (argc < 8) addon_die("Usage: addon_bench waterfall <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> [gbin2 ...]");
    CostModelParams cmp{std::stoi(argv[2]), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5])};
    std::string out_json = argv[6];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    const double L2_BUDGET_SEC = 10.0;
    jf << "{\n  \"params\": {\"n_min\": " << cmp.n_min << ", \"c_wedge\": " << std::fixed << std::setprecision(4)
       << cmp.c_wedge << ", \"c_opp\": " << cmp.c_opp << ", \"c_pure\": " << cmp.c_pure
       << "},\n  \"workloads\": {\n";

    for (int ai = 7; ai < argc; ++ai) {
        std::string gpath = argv[ai];
        std::string wid = basename_noext(gpath);
        int N = 0;
        auto groups = load_gbin(gpath, N);

        struct StageOut {
            double med = 0.0, iqr = 0.0, mem_mb = 0.0;
            size_t n_dist = 0, n_post_nrc = 0, leaves = 0, events = 0;
            bool to = false;
        };
        auto bench_stage = [&](auto&& fn) -> StageOut {
            std::vector<double> ts;
            StageOut out;
            for (int r = 0; r < 5; ++r) {
                auto s = fn();
                ts.push_back(s.wall_ms);
                out.mem_mb = std::max(out.mem_mb, (double)s.peak_aux_bytes / (1024.0 * 1024.0));
                out.n_dist = s.n_dist;
                out.n_post_nrc = s.n_post_nrc;
                out.leaves = s.total_leaves;
                out.events = s.total_events;
                out.to = out.to || s.timed_out;
                if (s.timed_out || s.wall_ms > 1500.0) break;
                if (r >= 2 && s.wall_ms > 300.0) break;
            }
            auto [m, q] = med_iqr_vec(ts);
            out.med = out.to ? L2_BUDGET_SEC * 1000.0 : m;
            out.iqr = out.to ? 0.0 : q;
            return out;
        };

        std::vector<__int128> c_ref;
        std::vector<TropVal> t_ref;
        bool to = false;
        run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to);
        int act = 0; __int128 tot_c4 = 0; TropVal gt; uint64_t c4h = 0, trh = 0;
        compute_batch_hashes(groups, c_ref, t_ref, act, tot_c4, gt, c4h, trh);

        auto w0 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_l2_waterfall_1t(groups, false, false, false, L2_BUDGET_SEC, c, t);
            if (!st.timed_out) verify_parity("W0_Naive", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w1 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_l2_waterfall_1t(groups, true, false, false, L2_BUDGET_SEC, c, t);
            if (!st.timed_out) verify_parity("W1_Cons", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w2 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_l2_waterfall_1t(groups, true, true, false, 3600.0, c, t);
            verify_parity("W2_L2Pure", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w3 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_v3_waterfall_1t(groups, false, false, false, c, t);
            verify_parity("W3_PrefixArena", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w4 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_v3_waterfall_1t(groups, true, false, false, c, t);
            verify_parity("W4_Radix", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w5 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_v3_waterfall_1t(groups, true, true, false, c, t);
            verify_parity("W5_Fastpath", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w6 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t;
            auto st = run_v3_waterfall_1t(groups, true, true, true, c, t);
            verify_parity("W6_NRC_PureV3", wid, groups, c, t, tot_c4, gt, c4h, trh);
            return st;
        });
        auto w7 = bench_stage([&]() {
            std::vector<__int128> c; std::vector<TropVal> t; bool bto = false;
            auto st = run_engine_1t(groups, ENG_HYBRID_V3, cmp, 3600.0, c, t, bto);
            verify_parity("W7_Router_1T", wid, groups, c, t, tot_c4, gt, c4h, trh);
            WaterfallRunStats ws; ws.wall_ms = st.wall_ms; ws.peak_aux_bytes = st.peak_aux_bytes;
            return ws;
        });
        auto run_mt_stage = [&](bool snapshot, bool pure_mode, int th) -> std::pair<double, double> {
            std::vector<double> ts;
            for (int r = 0; r < 5; ++r) {
                std::vector<__int128> c; std::vector<TropVal> t;
                double ms = snapshot ? run_mt_wall(groups, pure_mode, cmp, th, c, t)
                                     : run_naive_group_only_mt(groups, pure_mode, cmp, th, c, t);
                verify_parity("W8_MT", wid, groups, c, t, tot_c4, gt, c4h, trh);
                ts.push_back(ms);
                if (ms > 1500.0) break;
                if (r >= 2 && ms > 300.0) break;
            }
            return med_iqr_vec(ts);
        };
        auto [w8a8_m, w8a8_q]   = run_mt_stage(false, false, 8);
        auto [w8a16_m, w8a16_q] = run_mt_stage(false, false, 16);
        auto [w8b8_m, w8b8_q]   = run_mt_stage(true, false, 8);
        auto [w8b16_m, w8b16_q] = run_mt_stage(true, false, 16);
        auto [w8p8_m, w8p8_q]   = run_mt_stage(true, true, 8);
        auto [w8p16_m, w8p16_q] = run_mt_stage(true, true, 16);

        std::cout << "[WATERFALL] " << wid << " (N=" << N << "): W0=" << (w0.to ? ">" : "")
                  << std::fixed << std::setprecision(2) << w0.med << "ms -> W2(L2)=" << w2.med
                  << "ms(" << w2.mem_mb << "MB) -> W3=" << w3.med << "ms -> W4=" << w4.med
                  << "ms -> W5=" << w5.med << "ms -> W6(PureV3)=" << w6.med << "ms(" << w6.mem_mb
                  << "MB) -> W7(Hyb1T)=" << w7.med << "ms -> Naive8T=" << w8a8_m
                  << "ms Snap8T=" << w8b8_m << "ms Snap16T=" << w8b16_m << "ms\n";

        if (ai > 7) jf << ",\n";
        jf << "    \"" << wid << "\": {"
           << "\"total_rows\": " << N << ", \"num_groups\": " << groups.size()
           << ", \"n_dist\": " << w2.n_dist << ", \"n_post_nrc\": " << w6.n_post_nrc
           << ", \"l2_leaves_total\": " << w2.leaves << ", \"v3_leaves_total\": " << w6.leaves
           << ", \"v3_events_total\": " << w6.events
           << ", \"w0_naive_nocons_ms\": " << std::setprecision(3) << w0.med << ", \"w0_to\": " << (w0.to ? "true" : "false")
           << ", \"w1_plus_cons_ms\": " << w1.med << ", \"w1_to\": " << (w1.to ? "true" : "false")
           << ", \"w2_l2_pure_ms\": " << w2.med << ", \"w2_l2_pure_iqr\": " << w2.iqr << ", \"w2_l2_pure_mb\": " << w2.mem_mb
           << ", \"w3_plus_prefix_arena_ms\": " << w3.med << ", \"w3_iqr\": " << w3.iqr << ", \"w3_mb\": " << w3.mem_mb
           << ", \"w4_plus_radix_ms\": " << w4.med << ", \"w4_iqr\": " << w4.iqr << ", \"w4_mb\": " << w4.mem_mb
           << ", \"w5_plus_branchless_ms\": " << w5.med << ", \"w5_iqr\": " << w5.iqr << ", \"w5_mb\": " << w5.mem_mb
           << ", \"w6_plus_nrc_pure_ms\": " << w6.med << ", \"w6_iqr\": " << w6.iqr << ", \"w6_mb\": " << w6.mem_mb
           << ", \"w7_plus_router_1t_ms\": " << w7.med << ", \"w7_iqr\": " << w7.iqr << ", \"w7_mb\": " << w7.mem_mb
           << ", \"w8a_naive_group_mt_8t_ms\": " << w8a8_m << ", \"w8a_8t_iqr\": " << w8a8_q
           << ", \"w8a_naive_group_mt_16t_ms\": " << w8a16_m << ", \"w8a_16t_iqr\": " << w8a16_q
           << ", \"w8b_snapshot_hyb_mt_8t_ms\": " << w8b8_m << ", \"w8b_8t_iqr\": " << w8b8_q
           << ", \"w8b_snapshot_hyb_mt_16t_ms\": " << w8b16_m << ", \"w8b_16t_iqr\": " << w8b16_q
           << ", \"w8c_snapshot_pure_mt_8t_ms\": " << w8p8_m << ", \"w8c_8t_iqr\": " << w8p8_q
           << ", \"w8c_snapshot_pure_mt_16t_ms\": " << w8p16_m << ", \"w8c_16t_iqr\": " << w8p16_q
           << "}";
    }
    jf << "\n  }\n}\n";
    jf.close();
    std::cout << "Wrote waterfall JSON to " << out_json << "\n";
    return 0;
}

static int cmd_semirings(int argc, char** argv) {
    if (argc < 8) addon_die("Usage: addon_bench semirings <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> [gbin2 ...]");
    CostModelParams cmp{std::stoi(argv[2]), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5])};
    std::string out_json = argv[6];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    const double CSR_TIMEOUT_SEC = 5.0;
    jf << "{\n  \"workloads\": {\n";
    for (int ai = 7; ai < argc; ++ai) {
        std::string gpath = argv[ai];
        std::string wid = basename_noext(gpath);
        int N = 0;
        auto groups = load_gbin(gpath, N);

        std::vector<__int128> c_ref; std::vector<TropVal> t_ref; bool to = false;
        std::vector<double> r_pure, r_hyb;
        HybridRunStats st_p, st_h;
        for (int r = 0; r < 5; ++r) {
            st_p = run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to);
            r_pure.push_back(st_p.wall_ms);
            if (st_p.wall_ms > 1500.0 || (r >= 2 && st_p.wall_ms > 300.0)) break;
        }
        for (int r = 0; r < 5; ++r) {
            std::vector<__int128> ch; std::vector<TropVal> th;
            st_h = run_engine_1t(groups, ENG_HYBRID_V3, cmp, 3600.0, ch, th, to);
            r_hyb.push_back(st_h.wall_ms);
            if (st_h.wall_ms > 1500.0 || (r >= 2 && st_h.wall_ms > 300.0)) break;
        }
        auto [prod_pure_ms, prod_pure_iqr] = med_iqr_vec(r_pure);
        auto [prod_hyb_ms, prod_hyb_iqr]   = med_iqr_vec(r_hyb);

        std::vector<double> r_be, r_bf, r_cnt, r_cnt31, r_max, r_csr;
        size_t mem_be = 0, mem_bf = 0, mem_cnt = 0, mem_cnt31 = 0, mem_max = 0, mem_csr = 0;
        for (int r = 0; r < 5; ++r) {
            std::vector<uint8_t> hbe;
            auto s = run_boolean_1t(groups, true, hbe);
            mem_be = std::max(mem_be, s.peak_aux_bytes);
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (hbe[gi] != (c_ref[gi] > 0 ? 1 : 0)) addon_die("Bool-Early mismatch on " + wid);
            }
            r_be.push_back(s.wall_ms);
            if (s.wall_ms > 1500.0 || (r >= 2 && s.wall_ms > 300.0)) break;
        }
        for (int r = 0; r < 5; ++r) {
            std::vector<uint8_t> hbf;
            auto s = run_boolean_1t(groups, false, hbf);
            mem_bf = std::max(mem_bf, s.peak_aux_bytes);
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (hbf[gi] != (c_ref[gi] > 0 ? 1 : 0)) addon_die("Bool-Full mismatch on " + wid);
            }
            r_bf.push_back(s.wall_ms);
            if (s.wall_ms > 1500.0 || (r >= 2 && s.wall_ms > 300.0)) break;
        }
        for (int r = 0; r < 5; ++r) {
            std::vector<__int128> oc;
            auto s = run_count_only_1t(groups, oc);
            mem_cnt = std::max(mem_cnt, s.peak_aux_bytes);
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (oc[gi] != c_ref[gi]) addon_die("COUNT-only mismatch on " + wid);
            }
            r_cnt.push_back(s.wall_ms);
            if (s.wall_ms > 1500.0 || (r >= 2 && s.wall_ms > 300.0)) break;
        }
        for (int r = 0; r < 5; ++r) {
            std::vector<__int128> oc; std::vector<TropVal> ot_unused; bool bto = false;
            auto s = run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, oc, ot_unused, bto, true);
            mem_cnt31 = std::max(mem_cnt31, s.peak_aux_bytes);
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (oc[gi] != c_ref[gi]) addon_die("v3.1 COUNT-only mismatch on " + wid);
            }
            r_cnt31.push_back(s.wall_ms);
            if (s.wall_ms > 1500.0 || (r >= 2 && s.wall_ms > 300.0)) break;
        }
        for (int r = 0; r < 5; ++r) {
            std::vector<TropVal> ot;
            auto s = run_max_only_1t(groups, ot);
            mem_max = std::max(mem_max, s.peak_aux_bytes);
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (ot[gi] != t_ref[gi]) addon_die("MAX-only mismatch on " + wid);
            }
            r_max.push_back(s.wall_ms);
            if (s.wall_ms > 1500.0 || (r >= 2 && s.wall_ms > 300.0)) break;
        }
        bool csr_to = false, csr_cap = false;
        for (int r = 0; r < 3; ++r) {
            std::vector<__int128> cc; std::vector<TropVal> tc;
            auto s = run_sweep_csr_1t(groups, CSR_TIMEOUT_SEC, cc, tc, csr_to, &csr_cap);
            mem_csr = std::max(mem_csr, s.peak_aux_bytes);
            if (!csr_to && !csr_cap) {
                for (size_t gi = 0; gi < groups.size(); ++gi) {
                    if (cc[gi] != c_ref[gi] || tc[gi] != t_ref[gi]) addon_die("Sweep+CSR mismatch on " + wid);
                }
            }
            r_csr.push_back(csr_to ? CSR_TIMEOUT_SEC * 1000.0 : s.wall_ms);
            if (csr_to || csr_cap || s.wall_ms > 1500.0) break;
        }

        double bool_early_ms = med_vec(r_be), bool_full_ms = med_vec(r_bf);
        double cnt_ms = med_vec(r_cnt), cnt31_ms = med_vec(r_cnt31), max_ms = med_vec(r_max);
        double csr_ms = csr_to ? CSR_TIMEOUT_SEC * 1000.0 : med_vec(r_csr);

        int best_gi = -1; TropVal gt;
        std::vector<int> active_gis;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (c_ref[gi] > 0) {
                active_gis.push_back((int)gi);
                if (!gt.ok || t_ref[gi].val > gt.val) { gt = t_ref[gi]; best_gi = (int)gi; }
            }
        }
        double wit_raw_global_ms = 0.0, wit_gs_global_ms = 0.0;
        double wit_raw_all_ms = 0.0, wit_gs_all_ms = 0.0;
        if (best_gi >= 0) {
            double wt0 = wall_ms();
            Witness w1 = extract_trop_witness(groups[best_gi].grp_id, groups[best_gi].r4);
            wit_raw_global_ms = wall_ms() - wt0;
            double wt1 = wall_ms();
            Witness w2 = extract_trop_witness_gs(groups[best_gi].grp_id, groups[best_gi].r4);
            wit_gs_global_ms = wall_ms() - wt1;
            if (w1.val != gt || w2.val != gt) addon_die("Witness global mismatch on " + wid);
        }
        {
            double wt0 = wall_ms();
            for (int gi : active_gis) {
                Witness w = extract_trop_witness(groups[gi].grp_id, groups[gi].r4);
                if (w.val != t_ref[gi]) addon_die("Witness raw group mismatch on " + wid);
            }
            wit_raw_all_ms = wall_ms() - wt0;
        }
        {
            double wt0 = wall_ms();
            for (int gi : active_gis) {
                Witness w = extract_trop_witness_gs(groups[gi].grp_id, groups[gi].r4);
                if (w.val != t_ref[gi]) addon_die("Witness gs group mismatch on " + wid);
            }
            wit_gs_all_ms = wall_ms() - wt0;
        }

        std::vector<int> ord = active_gis;
        std::sort(ord.begin(), ord.end(), [&](int a, int b) { return c_ref[a] > c_ref[b]; });
        if (ord.size() > 5) ord.resize(5);
        double quant_v3_ms = 0.0, quant_v2_ms = -1.0;
        std::vector<std::tuple<int64_t, int64_t, int64_t>> qvals;
        {
            double q0 = wall_ms();
            for (int gi : ord) {
                int64_t q50 = c4_bottleneck_quantile_exact(groups[gi].r4, 50, c_ref[gi], groups[gi].max_dur, true);
                int64_t q90 = c4_bottleneck_quantile_exact(groups[gi].r4, 90, c_ref[gi], groups[gi].max_dur, true);
                int64_t q99 = c4_bottleneck_quantile_exact(groups[gi].r4, 99, c_ref[gi], groups[gi].max_dur, true);
                qvals.push_back({q50, q90, q99});
            }
            quant_v3_ms = wall_ms() - q0;
        }
        if (N <= 300000) {
            double q0 = wall_ms();
            for (size_t k = 0; k < ord.size(); ++k) {
                int gi = ord[k];
                int64_t q50 = c4_bottleneck_quantile_exact(groups[gi].r4, 50, c_ref[gi], groups[gi].max_dur, false);
                int64_t q90 = c4_bottleneck_quantile_exact(groups[gi].r4, 90, c_ref[gi], groups[gi].max_dur, false);
                int64_t q99 = c4_bottleneck_quantile_exact(groups[gi].r4, 99, c_ref[gi], groups[gi].max_dur, false);
                if (std::make_tuple(q50, q90, q99) != qvals[k]) addon_die("Quantile mismatch on " + wid);
            }
            quant_v2_ms = wall_ms() - q0;
        }

        struct DRes { int32_t d; double ms; __int128 c4; double non_helly_pct; int64_t gtrop; };
        std::vector<DRes> dres;
        for (int32_t d : {0, 60, 300}) {
            auto pgs = (d == 0) ? groups : pad_groups_for_delta(groups, d);
            std::vector<__int128> cd; std::vector<TropVal> td; bool bto = false;
            auto st = run_engine_1t(pgs, ENG_PURE_V3, cmp, 3600.0, cd, td, bto);
            __int128 tot_c = 0, tot_k = 0; TropVal gtd;
            for (size_t gi = 0; gi < pgs.size(); ++gi) {
                tot_c += cd[gi];
                tot_k += k4_helly_exact(pgs[gi].r4);
                if (cd[gi] > 0) gtd = tv_max(gtd, td[gi]);
            }
            double nh = tot_c > 0 ? 100.0 * (double)(tot_c - tot_k) / (double)tot_c : 0.0;
            dres.push_back({d, st.wall_ms, tot_c, nh, gtd.ok ? gtd.val : 0});
        }

        std::cout << "[SEMIRINGS] " << wid << ": BoolE=" << std::fixed << std::setprecision(2) << bool_early_ms
                  << "ms BoolF=" << bool_full_ms << "ms CNT=" << cnt_ms << "ms MAX=" << max_ms
                  << "ms 1Pass=" << prod_pure_ms << "ms (2Pass=" << (cnt_ms + max_ms)
                  << "ms) CSR=" << (csr_to ? ">" : "") << csr_ms
                  << "ms WitRaw=" << wit_raw_all_ms << "ms WitGS=" << wit_gs_all_ms << "ms\n";

        if (ai > 7) jf << ",\n";
        jf << "    \"" << wid << "\": {"
           << "\"total_rows\": " << N
           << ", \"active_c4_groups\": " << active_gis.size()
           << ", \"boolean_early_ms\": " << std::setprecision(3) << bool_early_ms
           << ", \"boolean_early_mb\": " << ((double)mem_be / (1024.0 * 1024.0))
           << ", \"boolean_full_ms\": " << bool_full_ms
           << ", \"boolean_full_mb\": " << ((double)mem_bf / (1024.0 * 1024.0))
           << ", \"count_only_ms\": " << cnt_ms
           << ", \"count_only_mb\": " << ((double)mem_cnt / (1024.0 * 1024.0))
           << ", \"count_only_v31_ms\": " << cnt31_ms
           << ", \"count_only_v31_mb\": " << ((double)mem_cnt31 / (1024.0 * 1024.0))
           << ", \"max_only_ms\": " << max_ms
           << ", \"max_only_mb\": " << ((double)mem_max / (1024.0 * 1024.0))
           << ", \"two_pass_count_plus_max_ms\": " << (cnt_ms + max_ms)
           << ", \"product_1pass_pure_ms\": " << prod_pure_ms
           << ", \"product_1pass_pure_iqr\": " << prod_pure_iqr
           << ", \"product_1pass_pure_mb\": " << ((double)st_p.peak_aux_bytes / (1024.0 * 1024.0))
           << ", \"product_1pass_hybrid_ms\": " << prod_hyb_ms
           << ", \"product_1pass_hybrid_iqr\": " << prod_hyb_iqr
           << ", \"sweep_csr_1t_ms\": " << csr_ms
           << ", \"sweep_csr_1t_to\": " << (csr_to ? "true" : "false")
           << ", \"sweep_csr_1t_edge_cap_abort\": " << (csr_cap ? "true" : "false")
           << ", \"sweep_csr_1t_mb\": " << ((double)mem_csr / (1024.0 * 1024.0))
           << ", \"sweep_csr_1t_mb_is_abort_peak\": " << ((csr_cap || csr_to) ? "true" : "false")
           << ", \"witness_raw_global_ms\": " << wit_raw_global_ms
           << ", \"witness_gs_global_ms\": " << wit_gs_global_ms
           << ", \"witness_raw_all_groups_ms\": " << wit_raw_all_ms
           << ", \"witness_gs_all_groups_ms\": " << wit_gs_all_ms
           << ", \"quantiles_top5_v3_ms\": " << quant_v3_ms
           << ", \"quantiles_top5_v2_ms\": " << (quant_v2_ms >= 0 ? std::to_string(quant_v2_ms) : "null")
           << ", \"delta_tolerance\": [";
        for (size_t k = 0; k < dres.size(); ++k) {
            if (k > 0) jf << ", ";
            jf << "{\"delta\": " << dres[k].d << ", \"ms\": " << dres[k].ms
               << ", \"total_c4\": \"" << to_str_i128(dres[k].c4)
               << "\", \"non_helly_pct\": " << dres[k].non_helly_pct
               << ", \"global_trop\": " << dres[k].gtrop << "}";
        }
        jf << "]}";
    }
    jf << "\n  }\n}\n";
    jf.close();
    std::cout << "Wrote semirings JSON to " << out_json << "\n";
    return 0;
}

static int cmd_patterns(int argc, char** argv) {
    if (argc < 4) addon_die("Usage: addon_bench patterns <out_json> <gbin1> [gbin2 ...]");
    std::string out_json = argv[2];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    const std::vector<std::pair<int, int>> E_DIA = {{0,1},{1,2},{2,3},{3,0},{1,3}};
    const std::vector<std::pair<int, int>> E_K23 = {{0,2},{0,3},{0,4},{1,2},{1,3},{1,4}};
    const std::vector<std::pair<int, int>> E_O1  = {{0,1},{0,2},{1,3},{1,4},{2,3},{2,4},{3,5},{4,5}};
    const std::vector<std::pair<int, int>> E_O4  = {{1,0},{1,3},{1,4},{1,5},{2,0},{2,3},{2,4},{2,5},{3,5},{4,5}};
    const std::vector<std::pair<int, int>> E_BCT = {{0,1},{0,2},{1,3},{2,3},{0,4},{0,5},{4,5}};
    const double CSR_PAT_TO_SEC = 2.0;

    struct TropPatEntry {
        std::string wid;
        int N = 0;
        struct Item { TropVal val; double ms = 0.0; double hybrid_ms = 0.0; int hybrid_fb = 0; double base_ms = 0.0; bool base_to = false; };
        Item dia, k23, o1, o4, bct;
    };
    std::vector<TropPatEntry> trop_entries;

    jf << "{\n  \"semiring\": \"Exact Counting-Ring Multi-Pattern Solvers (Z,+,*)\",\n  \"workloads\": {\n";
    for (int ai = 3; ai < argc; ++ai) {
        std::string gpath = argv[ai];
        std::string wid = basename_noext(gpath);
        int N = 0;
        auto groups = load_gbin(gpath, N);

        auto run_pat = [&](auto&& fn) -> std::pair<__int128, double> {
            double t0 = wall_ms();
            __int128 tot = 0;
            for (const auto& g : groups) tot += fn(g);
            return {tot, wall_ms() - t0};
        };

        auto [c_dia, m_dia]     = run_pat([](const GroupData& g) { return diamond_count_exact(g.r4); });
        auto [c_w4, m_w4]       = run_pat([](const GroupData& g) { return w4_count_exact(g.r5); });
        auto [c_k23, m_k23]     = run_pat([](const GroupData& g) { return k23_count_exact(g.r5); });
        auto [c_k23e, m_k23e]   = run_pat([](const GroupData& g) { return clique_cograph5_count_exact(g.r5, false); });
        auto [c_k5p3, m_k5p3]   = run_pat([](const GroupData& g) { return clique_cograph5_count_exact(g.r5, true); });
        auto [c_k33, m_k33]     = run_pat([](const GroupData& g) { return k33_count_exact(g.r6); });
        auto [c_clus6, m_clus6] = run_pat([](const GroupData& g) { return cluster6_count_exact(g.r6); });
        auto [c_o1, m_o1]       = run_pat([](const GroupData& g) { return k33_minus_e_family_count_exact(g.r6, false, false); });
        auto [c_o2, m_o2]       = run_pat([](const GroupData& g) { return k33_minus_e_family_count_exact(g.r6, true, false); });
        auto [c_o3, m_o3]       = run_pat([](const GroupData& g) { return k33_minus_e_family_count_exact(g.r6, true, true); });
        auto [c_o4, m_o4]       = run_pat([](const GroupData& g) { return p3_k1_join_count_exact(g.r6, false); });
        auto [c_o5, m_o5]       = run_pat([](const GroupData& g) { return p3_k1_join_count_exact(g.r6, true); });
        auto [c_bct, m_bct]     = run_pat([](const GroupData& g) { return bct_c4_k3_count_exact(g.r6); });

        auto run_trop_pat = [&](const char* pname, auto&& fn, auto&& base_fn) -> TropPatEntry::Item {
            double t0 = wall_ms();
            TropVal best{false, 0};
            for (const auto& g : groups) best = tv_max(best, fn(g));
            double ms = wall_ms() - t0;

            double ct0 = wall_ms();
            TropVal cbest{false, 0};
            bool any_to = false;
            for (const auto& g : groups) {
                double rem = CSR_PAT_TO_SEC - (wall_ms() - ct0) / 1000.0;
                if (rem <= 0.0) { any_to = true; break; }
                bool gto = false;
                TropVal gv = base_fn(g, rem, gto);
                if (gto) { any_to = true; break; }
                cbest = tv_max(cbest, gv);
            }
            double cms = any_to ? (CSR_PAT_TO_SEC * 1000.0) : (wall_ms() - ct0);
            if (!any_to && cbest != best) {
                addon_die(std::string("Tropical StaticMaxEndIndex+DFS mismatch on ") + wid + " pattern=" + pname);
            }
            return TropPatEntry::Item{best, ms, -1.0, 0, cms, any_to};
        };

        auto run_trop_pat_hyb = [&](const char* pname, auto&& fn, auto&& hyb_fn, auto&& base_fn) -> TropPatEntry::Item {
            auto it = run_trop_pat(pname, fn, base_fn);
            double ht0 = wall_ms();
            TropVal hbest{false, 0};
            int fb_cnt = 0;
            for (const auto& g : groups) {
                bool fb = false;
                TropVal hv = hyb_fn(g, &fb);
                if (fb) fb_cnt++;
                hbest = tv_max(hbest, hv);
            }
            double hms = wall_ms() - ht0;
            if (hbest != it.val) {
                addon_die(std::string("Tropical Hybrid mismatch on ") + wid + " pattern=" + pname);
            }
            it.hybrid_ms = std::max(1e-4, hms);
            it.hybrid_fb = fb_cnt;
            return it;
        };

        TropPatEntry tpe;
        tpe.wid = wid;
        tpe.N = N;
        tpe.dia = run_trop_pat_hyb("diamond",
            [](const GroupData& g) { return trop_diamond_exact(g.r4); },
            [](const GroupData& g, bool* fb) { return trop_diamond_hybrid(g.r4, fb); },
            [&](const GroupData& g, double rem, bool& gto) { return static_max_end_dfs_trop_pattern<4>(g.r4, E_DIA, rem, gto); });
        tpe.k23 = run_trop_pat_hyb("k23",
            [](const GroupData& g) { return trop_k23_exact(g.r5); },
            [](const GroupData& g, bool* fb) { return trop_k23_hybrid(g.r5, fb); },
            [&](const GroupData& g, double rem, bool& gto) { return static_max_end_dfs_trop_pattern<5>(g.r5, E_K23, rem, gto); });
        tpe.o1 = run_trop_pat("open1",
            [](const GroupData& g) { return trop_open1_exact(g.r6); },
            [&](const GroupData& g, double rem, bool& gto) { return static_max_end_dfs_trop_pattern<6>(g.r6, E_O1, rem, gto); });
        tpe.o4 = run_trop_pat("open4",
            [](const GroupData& g) { return trop_open4_exact(g.r6); },
            [&](const GroupData& g, double rem, bool& gto) { return static_max_end_dfs_trop_pattern<6>(g.r6, E_O4, rem, gto); });
        tpe.bct = run_trop_pat("bct_c4_k3",
            [](const GroupData& g) { return trop_bct_c4_k3_exact(g.r6); },
            [&](const GroupData& g, double rem, bool& gto) { return static_max_end_dfs_trop_pattern<6>(g.r6, E_BCT, rem, gto); });
        trop_entries.push_back(tpe);

        std::cout << "[PATTERNS] " << wid << " (N=" << N << "): Ring[Dia=" << std::fixed << std::setprecision(2) << m_dia
                  << "ms K33=" << m_k33 << "ms O1=" << m_o1 << "ms O4=" << m_o4 << "ms BCT=" << m_bct
                  << "ms] | Trop(max,+)[Dia=" << tpe.dia.ms << "ms/" << (tpe.dia.base_to ? ">" : "") << tpe.dia.base_ms
                  << "ms K23=" << tpe.k23.ms << "ms O1=" << tpe.o1.ms << "ms O4=" << tpe.o4.ms << "ms]\n";

        if (ai > 3) jf << ",\n";
        jf << "    \"" << wid << "\": {\"total_rows\": " << N
           << ", \"diamond\": {\"count\": \"" << to_str_i128(c_dia) << "\", \"ms\": " << std::setprecision(3) << m_dia << "}"
           << ", \"w4\": {\"count\": \"" << to_str_i128(c_w4) << "\", \"ms\": " << m_w4 << "}"
           << ", \"k23\": {\"count\": \"" << to_str_i128(c_k23) << "\", \"ms\": " << m_k23 << "}"
           << ", \"k23e\": {\"count\": \"" << to_str_i128(c_k23e) << "\", \"ms\": " << m_k23e << "}"
           << ", \"k5p3\": {\"count\": \"" << to_str_i128(c_k5p3) << "\", \"ms\": " << m_k5p3 << "}"
           << ", \"k33\": {\"count\": \"" << to_str_i128(c_k33) << "\", \"ms\": " << m_k33 << "}"
           << ", \"cluster6\": {\"count\": \"" << to_str_i128(c_clus6) << "\", \"ms\": " << m_clus6 << "}"
           << ", \"open1_k33e\": {\"count\": \"" << to_str_i128(c_o1) << "\", \"ms\": " << m_o1 << "}"
           << ", \"open2_m9\": {\"count\": \"" << to_str_i128(c_o2) << "\", \"ms\": " << m_o2 << "}"
           << ", \"open3_m10\": {\"count\": \"" << to_str_i128(c_o3) << "\", \"ms\": " << m_o3 << "}"
           << ", \"open4_p3k1_ik2\": {\"count\": \"" << to_str_i128(c_o4) << "\", \"ms\": " << m_o4 << "}"
           << ", \"open5_p3k1_k2\": {\"count\": \"" << to_str_i128(c_o5) << "\", \"ms\": " << m_o5 << "}"
           << ", \"bct_c4_k3\": {\"count\": \"" << to_str_i128(c_bct) << "\", \"ms\": " << m_bct << "}"
           << "}";
    }
    jf << "\n  },\n  \"tropical_workloads\": {\n";
    auto write_trop_item = [&](const char* k, const TropPatEntry::Item& it, bool comma) {
        if (comma) jf << ", ";
        jf << "\"" << k << "\": {\"ok\": " << (it.val.ok ? "true" : "false")
           << ", \"val\": " << (it.val.ok ? it.val.val : 0)
           << ", \"ms\": " << std::setprecision(3) << it.ms;
        if (it.hybrid_ms >= 0.0) {
            jf << ", \"hybrid_ms\": " << std::setprecision(3) << it.hybrid_ms
               << ", \"hybrid_fallbacks\": " << it.hybrid_fb;
        }
        jf << ", \"static_max_end_dfs_ms\": " << it.base_ms
           << ", \"static_max_end_dfs_to\": " << (it.base_to ? "true" : "false") << "}";
    };
    for (size_t ti = 0; ti < trop_entries.size(); ++ti) {
        const auto& e = trop_entries[ti];
        if (ti > 0) jf << ",\n";
        jf << "    \"" << e.wid << "\": {\"total_rows\": " << e.N << ", ";
        write_trop_item("diamond", e.dia, false);
        write_trop_item("k23", e.k23, true);
        write_trop_item("open1_k33e", e.o1, true);
        write_trop_item("open4_p3k1_ik2", e.o4, true);
        write_trop_item("bct_c4_k3", e.bct, true);
        jf << "}";
    }
    jf << "\n  }\n}\n";
    jf.close();
    std::cout << "Wrote full 13-Ring + 5-Tropical pattern JSON to " << out_json << "\n";
    return 0;
}

static int cmd_quant_scan(int argc, char** argv) {
    if (argc < 8) addon_die("Usage: addon_bench quant_scan <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> [gbin2 ...]");
    CostModelParams cmp{std::stoi(argv[2]), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5])};
    std::string out_json = argv[6];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    const double BASE_TIMEOUT_SEC = 5.0;
    jf << "{\n  \"quant_granularity_scan\": [\n";
    bool first = true;
    for (int ai = 7; ai < argc; ++ai) {
        std::string gpath = argv[ai];
        std::string wid = basename_noext(gpath);
        int N = 0;
        auto base_groups = load_gbin(gpath, N);

        for (int32_t q : {1, 5, 15, 60, 300, 900}) {
            auto qgs = quantize_groups(base_groups, q);
            size_t n_cons = count_distinct_se(qgs);
            size_t n_nrc = count_after_nrc(qgs);
            double nrc_ratio = (double)n_cons / (double)std::max<size_t>(1, n_nrc);

            std::vector<__int128> c_ref, c_tmp; std::vector<TropVal> t_ref, t_tmp; bool to = false;
            auto bench5 = [&](auto&& fn) -> std::pair<double, double> {
                std::vector<double> ts;
                for (int r = 0; r < 5; ++r) {
                    double ms = fn();
                    ts.push_back(ms);
                    if (ms > 1500.0 || (r >= 2 && ms > 300.0)) break;
                }
                return med_iqr_vec(ts);
            };
            auto [nonrc_ms, nonrc_iqr] = bench5([&]() { return run_pure_no_nrc_1t(qgs, c_tmp, t_tmp).wall_ms; });
            auto [pure_ms, pure_iqr]   = bench5([&]() { return run_engine_1t(qgs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to).wall_ms; });
            auto [hyb_ms, hyb_iqr]     = bench5([&]() { return run_engine_1t(qgs, ENG_HYBRID_V3, cmp, 3600.0, c_tmp, t_tmp, to).wall_ms; });

            __int128 tot_c4 = 0, tot_k4 = 0;
            for (size_t gi = 0; gi < qgs.size(); ++gi) {
                tot_c4 += c_ref[gi];
                tot_k4 += k4_helly_exact(qgs[gi].r4);
            }
            double nh_pct = tot_c4 > 0 ? 100.0 * (double)(tot_c4 - tot_k4) / (double)tot_c4 : 0.0;

            bool or_to = false, fs_to = false, csr_to = false, csr_cap = false;
            auto [or_ms, _oq] = bench5([&]() {
                auto s = run_engine_1t(qgs, ENG_OPP_RANK_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, or_to);
                return or_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
            });
            auto [fs_ms, _fq] = bench5([&]() {
                auto s = run_engine_1t(qgs, ENG_FS_WEDGE_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, fs_to);
                return fs_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
            });
            auto [csr_ms, _cq] = bench5([&]() {
                auto s = run_sweep_csr_1t(qgs, BASE_TIMEOUT_SEC, c_tmp, t_tmp, csr_to, &csr_cap);
                return (csr_to && !csr_cap) ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
            });
            (void)_oq; (void)_fq; (void)_cq;

            double or_eff = or_to ? BASE_TIMEOUT_SEC * 1000.0 : or_ms;
            double fs_eff = fs_to ? BASE_TIMEOUT_SEC * 1000.0 : fs_ms;
            double csr_eff = (csr_to && !csr_cap) ? BASE_TIMEOUT_SEC * 1000.0 : csr_ms;

            std::cout << "[QUANT] " << wid << " q=" << q << "s | cons=" << n_cons << " nrc=" << n_nrc
                      << " (" << std::fixed << std::setprecision(2) << nrc_ratio << "x) | PureNoNRC="
                      << nonrc_ms << "ms PureV3=" << pure_ms << "ms HybV3=" << hyb_ms
                      << "ms OppR+GS=" << (or_to ? ">" : "") << or_eff
                      << "ms FS+GS=" << (fs_to ? ">" : "") << fs_eff
                      << "ms CSR=" << (csr_cap ? "CAP:" : (csr_to ? ">" : "")) << csr_eff << "ms\n";

            if (!first) jf << ",\n";
            first = false;
            jf << "    {\"workload\": \"" << wid << "\", \"quant_sec\": " << q
               << ", \"total_rows\": " << N
               << ", \"n_distinct\": " << n_cons
               << ", \"n_post_nrc\": " << n_nrc
               << ", \"nrc_reduction_ratio\": " << std::setprecision(4) << nrc_ratio
               << ", \"total_c4\": \"" << to_str_i128(tot_c4) << "\""
               << ", \"non_helly_pct\": " << std::setprecision(3) << nh_pct
               << ", \"pure_no_nrc_1t_ms\": " << nonrc_ms << ", \"pure_no_nrc_iqr\": " << nonrc_iqr
               << ", \"pure_v3_1t_ms\": " << pure_ms << ", \"pure_v3_iqr\": " << pure_iqr
               << ", \"hybrid_v3_1t_ms\": " << hyb_ms << ", \"hybrid_v3_iqr\": " << hyb_iqr
               << ", \"opp_rank_gs_ms\": " << or_eff << ", \"opp_rank_gs_to\": " << (or_to ? "true" : "false")
               << ", \"fs_wedge_gs_ms\": " << fs_eff << ", \"fs_wedge_gs_to\": " << (fs_to ? "true" : "false")
               << ", \"sweep_csr_ms\": " << csr_eff << ", \"sweep_csr_to\": " << (csr_to ? "true" : "false")
               << ", \"sweep_csr_edge_cap_abort\": " << (csr_cap ? "true" : "false")
               << "}";
        }
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "Wrote quant scan JSON to " << out_json << "\n";
    return 0;
}

static int cmd_zipf_scan(int argc, char** argv) {
    if (argc < 7) addon_die("Usage: addon_bench zipf_scan <n_min> <c_w> <c_o> <c_p> <out_json>");
    CostModelParams cmp{std::stoi(argv[2]), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5])};
    std::string out_json = argv[6];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    const int TOTAL_N = 200000;
    const int NUM_GROUPS = 256;
    const int32_t DOM = 1000000000;
    const int32_t WIDTH = 5000000;
    const double BASE_TIMEOUT_SEC = 5.0;

    jf << "{\n  \"zipf_skew_scan\": [\n";
    bool first = true;
    const std::vector<double> alphas = {0.0, 0.5, 1.0, 1.5, 2.0, 2.5};
    for (size_t ai = 0; ai < alphas.size(); ++ai) {
        double alpha = alphas[ai];
        auto gs = make_zipf_groups(TOTAL_N, NUM_GROUPS, alpha, DOM, WIDTH, 9001ULL + ai);
        int32_t max_ng = 0;
        for (const auto& g : gs) if (g.total_n > max_ng) max_ng = g.total_n;
        auto [avg_deg, ndist] = measure_avg_deg01(gs);

        std::vector<__int128> c_ref, c_tmp; std::vector<TropVal> t_ref, t_tmp; bool to = false;
        auto bench5 = [&](auto&& fn) -> std::pair<double, double> {
            std::vector<double> ts;
            for (int r = 0; r < 5; ++r) {
                double ms = fn();
                ts.push_back(ms);
                if (ms > 1500.0 || (r >= 2 && ms > 300.0)) break;
            }
            return med_iqr_vec(ts);
        };
        auto [p1_ms, _p1q]   = bench5([&]() { return run_engine_1t(gs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to).wall_ms; });
        auto [h1_ms, _h1q]   = bench5([&]() { return run_engine_1t(gs, ENG_HYBRID_V3, cmp, 3600.0, c_tmp, t_tmp, to).wall_ms; });
        auto [ng8, _ng8q]    = bench5([&]() { return run_naive_group_only_mt(gs, false, cmp, 8, c_tmp, t_tmp); });
        auto [ng16, _ng16q]  = bench5([&]() { return run_naive_group_only_mt(gs, false, cmp, 16, c_tmp, t_tmp); });
        auto [sh8, _sh8q]    = bench5([&]() { return run_mt_wall(gs, false, cmp, 8, c_tmp, t_tmp); });
        auto [sh16, sh16_iqr] = bench5([&]() { return run_mt_wall(gs, false, cmp, 16, c_tmp, t_tmp); });
        auto [sp8, _sp8q]    = bench5([&]() { return run_mt_wall(gs, true, cmp, 8, c_tmp, t_tmp); });
        auto [sp16, _sp16q]  = bench5([&]() { return run_mt_wall(gs, true, cmp, 16, c_tmp, t_tmp); });
        (void)_p1q; (void)_h1q; (void)_ng8q; (void)_ng16q; (void)_sh8q; (void)_sp8q; (void)_sp16q;

        bool lw_to = false, fs_to = false, or_to = false, csr_to = false, csr_cap = false;
        auto s_lw = run_engine_1t(gs, ENG_LEAN_WEDGE_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, lw_to);
        auto s_fs = run_engine_1t(gs, ENG_FS_WEDGE_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, fs_to);
        auto s_or = run_engine_1t(gs, ENG_OPP_RANK_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, or_to);
        auto s_cs = run_sweep_csr_1t(gs, BASE_TIMEOUT_SEC, c_tmp, t_tmp, csr_to, &csr_cap);

        __int128 tot_c4 = 0;
        for (const auto& v : c_ref) tot_c4 += v;

        std::cout << "[ZIPF] alpha=" << std::fixed << std::setprecision(1) << alpha
                  << " maxNg=" << max_ng << " deg01=" << std::setprecision(2) << avg_deg
                  << " | Hyb1T=" << h1_ms << "ms Naive8T=" << ng8 << "ms Snap8T=" << sh8
                  << "ms Snap16T=" << sh16 << "ms | OppR+GS=" << (or_to ? ">" : "")
                  << (or_to ? BASE_TIMEOUT_SEC * 1000.0 : s_or.wall_ms) << "ms\n";

        if (!first) jf << ",\n";
        first = false;
        jf << "    {\"alpha\": " << std::setprecision(2) << alpha
           << ", \"total_rows\": " << TOTAL_N << ", \"num_groups\": " << NUM_GROUPS
           << ", \"max_ng\": " << max_ng
           << ", \"max_group_share_pct\": " << std::setprecision(2) << (100.0 * (double)max_ng / (double)TOTAL_N)
           << ", \"top1_share_pct\": " << std::setprecision(2) << (100.0 * (double)max_ng / (double)TOTAL_N)
           << ", \"avg_deg01\": " << avg_deg
           << ", \"n_distinct\": " << ndist
           << ", \"total_c4\": \"" << to_str_i128(tot_c4) << "\""
           << ", \"pure_1t_ms\": " << std::setprecision(3) << p1_ms
           << ", \"hybrid_1t_ms\": " << h1_ms
           << ", \"naive_group_mt_8t_ms\": " << ng8
           << ", \"naive_group_mt_16t_ms\": " << ng16
           << ", \"snapshot_hyb_mt_8t_ms\": " << sh8
           << ", \"snapshot_hyb_mt_16t_ms\": " << sh16
           << ", \"snapshot_hyb_mt_16t_iqr\": " << sh16_iqr
           << ", \"snapshot_pure_mt_8t_ms\": " << sp8
           << ", \"snapshot_pure_mt_16t_ms\": " << sp16
           << ", \"lean_wedge_gs_ms\": " << (lw_to ? BASE_TIMEOUT_SEC * 1000.0 : s_lw.wall_ms)
           << ", \"lean_wedge_gs_to\": " << (lw_to ? "true" : "false")
           << ", \"fs_wedge_gs_ms\": " << (fs_to ? BASE_TIMEOUT_SEC * 1000.0 : s_fs.wall_ms)
           << ", \"fs_wedge_gs_to\": " << (fs_to ? "true" : "false")
           << ", \"opp_rank_gs_ms\": " << (or_to ? BASE_TIMEOUT_SEC * 1000.0 : s_or.wall_ms)
           << ", \"opp_rank_gs_to\": " << (or_to ? "true" : "false")
           << ", \"sweep_csr_ms\": " << ((csr_to && !csr_cap) ? BASE_TIMEOUT_SEC * 1000.0 : s_cs.wall_ms)
           << ", \"sweep_csr_to\": " << (csr_to ? "true" : "false")
           << ", \"sweep_csr_edge_cap_abort\": " << (csr_cap ? "true" : "false")
           << "}";
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "Wrote zipf scan JSON to " << out_json << "\n";
    return 0;
}

static int cmd_stress_scan(int argc, char** argv) {
    if (argc < 7) addon_die("Usage: addon_bench stress_scan <n_min> <c_w> <c_o> <c_p> <out_json>");
    CostModelParams cmp{std::stoi(argv[2]), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5])};
    std::string out_json = argv[6];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    const double BASE_TIMEOUT_SEC = 5.0;
    auto bench5 = [&](auto&& fn) -> std::pair<double, double> {
        std::vector<double> ts;
        for (int r = 0; r < 5; ++r) {
            double ms = fn();
            ts.push_back(ms);
            if (ms > 1500.0 || (r >= 2 && ms > 300.0)) break;
        }
        return med_iqr_vec(ts);
    };

    jf << "{\n  \"role_imbalance_scan\": [\n";
    const std::vector<std::pair<std::string, std::array<int, 4>>> role_cases = {
        {"balanced_1_1_1_1", {10550, 10550, 10550, 10550}},
        {"mod_skew_1_4_16_16", {1140, 4560, 18250, 18250}},
        {"extreme_1_10_100_100", {200, 2000, 20000, 20000}},
        {"extreme_100_1_100_10", {20000, 200, 20000, 2000}},
    };
    for (size_t ci = 0; ci < role_cases.size(); ++ci) {
        const auto& [label, sz] = role_cases[ci];
        auto gs = make_role_skew_groups(sz, 100000000, 1200000, 7701ULL + ci);
        std::vector<__int128> c_ref, c_tmp; std::vector<TropVal> t_ref, t_tmp; bool to = false;
        auto [p_ms, p_iqr] = bench5([&]() { return run_engine_1t(gs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to).wall_ms; });
        auto [h_ms, h_iqr] = bench5([&]() { return run_engine_1t(gs, ENG_HYBRID_V3, cmp, 3600.0, c_tmp, t_tmp, to).wall_ms; });
        bool fs_to = false, or_to = false, csr_to = false;
        auto [fs_ms, _fq] = bench5([&]() {
            auto s = run_engine_1t(gs, ENG_FS_WEDGE_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, fs_to);
            return fs_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
        });
        auto [or_ms, _oq] = bench5([&]() {
            auto s = run_engine_1t(gs, ENG_OPP_RANK_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, or_to);
            return or_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
        });
        auto [cs_ms, _cq] = bench5([&]() {
            auto s = run_sweep_csr_1t(gs, BASE_TIMEOUT_SEC, c_tmp, t_tmp, csr_to);
            return csr_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
        });
        (void)_fq; (void)_oq; (void)_cq;
        if (ci > 0) jf << ",\n";
        jf << "    {\"case\": \"" << label << "\", \"sizes\": [" << sz[0] << "," << sz[1] << "," << sz[2] << "," << sz[3]
           << "], \"total_c4\": \"" << to_str_i128(c_ref[0]) << "\", \"pure_v3_ms\": " << std::fixed << std::setprecision(3) << p_ms
           << ", \"pure_v3_iqr\": " << p_iqr << ", \"hybrid_v3_ms\": " << h_ms << ", \"hybrid_v3_iqr\": " << h_iqr
           << ", \"fs_wedge_gs_ms\": " << fs_ms << ", \"fs_to\": " << (fs_to ? "true" : "false")
           << ", \"opp_rank_gs_ms\": " << or_ms << ", \"opp_to\": " << (or_to ? "true" : "false")
           << ", \"sweep_csr_ms\": " << cs_ms << ", \"csr_to\": " << (csr_to ? "true" : "false") << "}";
    }

    jf << "\n  ],\n  \"pareto_non_helly_scan\": [\n";
    const std::vector<double> p_alphas = {3.0, 2.0, 1.4, 1.0};
    for (size_t pi = 0; pi < p_alphas.size(); ++pi) {
        double pa = p_alphas[pi];
        auto gs = make_pareto_groups(40000, pa, 100000000, 80000, 12000000, 8801ULL + pi);
        std::vector<__int128> c_ref, c_tmp; std::vector<TropVal> t_ref, t_tmp; bool to = false;
        auto [p_ms, p_iqr] = bench5([&]() { return run_engine_1t(gs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to).wall_ms; });
        auto [h_ms, h_iqr] = bench5([&]() { return run_engine_1t(gs, ENG_HYBRID_V3, cmp, 3600.0, c_tmp, t_tmp, to).wall_ms; });
        __int128 k4 = k4_helly_exact(gs[0].r4);
        double nh = c_ref[0] > 0 ? 100.0 * (double)(c_ref[0] - k4) / (double)c_ref[0] : 0.0;
        bool or_to = false, fs_to = false;
        auto [or_ms, _oq] = bench5([&]() {
            auto s = run_engine_1t(gs, ENG_OPP_RANK_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, or_to);
            return or_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
        });
        auto [fs_ms, _fq] = bench5([&]() {
            auto s = run_engine_1t(gs, ENG_FS_WEDGE_GS, cmp, BASE_TIMEOUT_SEC, c_tmp, t_tmp, fs_to);
            return fs_to ? BASE_TIMEOUT_SEC * 1000.0 : s.wall_ms;
        });
        (void)_oq; (void)_fq;
        if (pi > 0) jf << ",\n";
        jf << "    {\"pareto_alpha\": " << std::setprecision(2) << pa
           << ", \"total_rows\": 40000, \"total_c4\": \"" << to_str_i128(c_ref[0])
           << "\", \"non_helly_pct\": " << std::setprecision(3) << nh
           << ", \"pure_v3_ms\": " << p_ms << ", \"pure_v3_iqr\": " << p_iqr
           << ", \"hybrid_v3_ms\": " << h_ms << ", \"hybrid_v3_iqr\": " << h_iqr
           << ", \"opp_rank_gs_ms\": " << or_ms << ", \"opp_to\": " << (or_to ? "true" : "false")
           << ", \"fs_wedge_gs_ms\": " << fs_ms << ", \"fs_to\": " << (fs_to ? "true" : "false") << "}";
    }

    jf << "\n  ],\n  \"weight_tier_fallback_stress\": [\n";
    auto base_wgs = make_zipf_groups(40000, 1, 0.0, 100000000, 1500000, 9901ULL);
    struct WeightTier { std::string name; int64_t scale; int64_t bias; };
    const std::vector<WeightTier> tiers = {
        {"tier1_int32_fastpath", 1LL, 0LL},
        {"tier2_int64_fastpath", 1000000000LL, 0LL},
        {"tier3_bitmask_fallback_2e17", 1000000000LL, -200000000000000000LL},
    };
    for (size_t wi = 0; wi < tiers.size(); ++wi) {
        auto wgs = base_wgs;
        for (int r = 0; r < 4; ++r) {
            for (auto& x : wgs[0].r4[r]) x.w = x.w * tiers[wi].scale + tiers[wi].bias;
        }
        std::vector<__int128> c_out; std::vector<TropVal> t_out; bool to = false;
        size_t pk_mem = 0;
        auto [p_ms, p_iqr] = bench5([&]() {
            auto s = run_engine_1t(wgs, ENG_PURE_V3, cmp, 3600.0, c_out, t_out, to);
            pk_mem = std::max(pk_mem, s.peak_aux_bytes);
            return s.wall_ms;
        });
        std::vector<__int128> c_chk; std::vector<TropVal> t_chk;
        auto st_mask = run_v3_waterfall_1t(wgs, true, false, true, c_chk, t_chk);
        if (c_out[0] != c_chk[0] || t_out[0] != t_chk[0]) addon_die("weight_tier parity mismatch on " + tiers[wi].name);
        if (wi > 0) jf << ",\n";
        jf << "    {\"tier\": \"" << tiers[wi].name << "\", \"total_rows\": 40000"
           << ", \"total_c4\": \"" << to_str_i128(c_out[0]) << "\""
           << ", \"global_trop\": " << (t_out[0].ok ? t_out[0].val : 0)
           << ", \"pure_v3_ms\": " << p_ms << ", \"pure_v3_iqr\": " << p_iqr
           << ", \"pure_v3_aux_mb\": " << ((double)pk_mem / (1024.0 * 1024.0))
           << ", \"forced_mask_ms\": " << st_mask.wall_ms << "}";
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "Wrote stress scan JSON to " << out_json << "\n";
    return 0;
}

static int cmd_encode_witness(int argc, char** argv) {
    if (argc != 4) addon_die("Usage: addon_bench encode_witness <encode_w1_gbin> <out_json>");
    std::string gpath = argv[2];
    std::string out_json = argv[3];
    int N = 0;
    auto groups = load_gbin(gpath, N);

    struct EncWit {
        int32_t grp_id = 0;
        int64_t total_w = 0;
        int32_t max_s = 0, min_e = 0, helly_gap = 0;
        Iv x[4];
    };
    std::vector<EncWit> all_non_helly;
    __int128 enum_c4 = 0, enum_k4 = 0;

    for (const auto& g : groups) {
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        std::array<std::vector<Iv>, 4> R = g.r4;
        std::array<std::vector<IvClass>, 4> RC;
        std::array<StaticMaxEndIndex, 4> idx;
        for (int r = 0; r < 4; ++r) {
            std::sort(R[r].begin(), R[r].end(), [](const Iv& a, const Iv& b) {
                return a.s != b.s ? a.s < b.s : a.e < b.e;
            });
            RC[r].resize(R[r].size());
            for (size_t i = 0; i < R[r].size(); ++i) {
                RC[r][i] = IvClass{R[r][i].s, R[r][i].e, 1, R[r][i].w};
            }
            idx[r].build(Span<const IvClass>(RC[r]));
        }
        for (const auto& a : R[0]) {
            idx[1].for_each_overlap(a.s, a.e, [&](int ib) {
                const auto& b = R[1][ib];
                idx[2].for_each_overlap(b.s, b.e, [&](int ic) {
                    const auto& c = R[2][ic];
                    idx[3].for_each_overlap(c.s, c.e, [&](int id_i) {
                        const auto& d = R[3][id_i];
                        if (ov_iv(d, a)) {
                            enum_c4 += 1;
                            int32_t mxs = std::max({a.s, b.s, c.s, d.s});
                            int32_t mne = std::min({a.e, b.e, c.e, d.e});
                            if (mxs < mne) {
                                enum_k4 += 1;
                            } else {
                                EncWit ew;
                                ew.grp_id = g.grp_id;
                                ew.total_w = a.w + b.w + c.w + d.w;
                                ew.max_s = mxs;
                                ew.min_e = mne;
                                ew.helly_gap = mxs - mne;
                                ew.x[0] = a; ew.x[1] = b; ew.x[2] = c; ew.x[3] = d;
                                all_non_helly.push_back(ew);
                            }
                        }
                    });
                });
            });
        }
    }

    auto b_ref = solve_c4_batch(groups, true, 1, CostModelParams{});
    __int128 exact_k4 = 0;
    for (const auto& g : groups) exact_k4 += k4_helly_exact(g.r4);
    if (enum_c4 != b_ref.total_c4 || enum_k4 != exact_k4) {
        addon_die("encode_witness count mismatch vs CyclicFAQ-v3");
    }

    std::sort(all_non_helly.begin(), all_non_helly.end(), [](const EncWit& a, const EncWit& b) {
        if (a.total_w != b.total_w) return a.total_w > b.total_w;
        return a.helly_gap > b.helly_gap;
    });

    size_t keep = std::min<size_t>(25, all_non_helly.size());
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);
    jf << "{\n"
       << "  \"total_rows\": " << N << ",\n"
       << "  \"total_c4\": \"" << to_str_i128(enum_c4) << "\",\n"
       << "  \"total_k4_helly\": \"" << to_str_i128(enum_k4) << "\",\n"
       << "  \"total_non_helly_c4\": \"" << to_str_i128(enum_c4 - enum_k4) << "\",\n"
       << "  \"non_helly_pct\": " << std::fixed << std::setprecision(4)
       << (enum_c4 > 0 ? 100.0 * (double)(enum_c4 - enum_k4) / (double)enum_c4 : 0.0) << ",\n"
       << "  \"top_non_helly_witnesses\": [\n";
    for (size_t i = 0; i < keep; ++i) {
        const auto& ew = all_non_helly[i];
        if (i > 0) jf << ",\n";
        jf << "    {\"rank\": " << (i + 1)
           << ", \"grp_id\": " << ew.grp_id
           << ", \"total_w\": " << ew.total_w
           << ", \"max_s\": " << ew.max_s
           << ", \"min_e\": " << ew.min_e
           << ", \"helly_gap_bp\": " << ew.helly_gap
           << ", \"intervals\": ["
           << "[" << ew.x[0].s << "," << ew.x[0].e << "," << ew.x[0].w << "," << ew.x[0].id << "],"
           << "[" << ew.x[1].s << "," << ew.x[1].e << "," << ew.x[1].w << "," << ew.x[1].id << "],"
           << "[" << ew.x[2].s << "," << ew.x[2].e << "," << ew.x[2].w << "," << ew.x[2].id << "],"
           << "[" << ew.x[3].s << "," << ew.x[3].e << "," << ew.x[3].w << "," << ew.x[3].id << "]"
           << "]}";
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "[ENCODE-WITNESS] total_c4=" << to_str_i128(enum_c4)
              << " non_helly=" << to_str_i128(enum_c4 - enum_k4)
              << " top_w=" << (keep > 0 ? all_non_helly[0].total_w : 0) << "\n";
    return 0;
}

static int cmd_artifact_check(int argc, char** argv) {
    if (argc < 8) addon_die("Usage: addon_bench artifact_check <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> [gbin2 ...]");
    CostModelParams cmp{std::stoi(argv[2]), std::stod(argv[3]), std::stod(argv[4]), std::stod(argv[5])};
    std::string out_json = argv[6];
    std::ofstream jf(out_json);
    if (!jf) addon_die("Cannot write " + out_json);

    auto measure_summary = [&](const std::vector<GroupData>& gs) {
        struct Sum {
            int total_rows = 0;
            __int128 total_c4 = 0, total_k4 = 0;
            double non_helly_pct = 0.0;
            TropVal glob_trop;
            double pure_ms = 0.0, hyb_ms = 0.0;
            Witness top_wit;
            int best_gi = -1;
            int32_t best_grp_id = 0;
        } res;
        for (const auto& g : gs) res.total_rows += g.total_n;
        std::vector<__int128> c_ref, c_tmp;
        std::vector<TropVal> t_ref, t_tmp;
        bool to = false;
        std::vector<double> tp, th;
        for (int r = 0; r < 5; ++r) {
            auto sp = run_engine_1t(gs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, to);
            auto sh = run_engine_1t(gs, ENG_HYBRID_V3, cmp, 3600.0, c_tmp, t_tmp, to);
            tp.push_back(sp.wall_ms);
            th.push_back(sh.wall_ms);
            if (sp.wall_ms > 1000.0 && r >= 1) break;
        }
        res.pure_ms = med_vec(tp);
        res.hyb_ms = med_vec(th);
        for (size_t gi = 0; gi < gs.size(); ++gi) {
            res.total_c4 += c_ref[gi];
            res.total_k4 += k4_helly_exact(gs[gi].r4);
            if (c_ref[gi] > 0) {
                if (!res.glob_trop.ok || t_ref[gi].val > res.glob_trop.val) {
                    res.glob_trop = t_ref[gi];
                    res.best_gi = (int)gi;
                    res.best_grp_id = gs[gi].grp_id;
                }
            }
        }
        res.non_helly_pct = res.total_c4 > 0 ? 100.0 * (double)(res.total_c4 - res.total_k4) / (double)res.total_c4 : 0.0;
        if (res.best_gi >= 0) {
            res.top_wit = extract_trop_witness_gs(gs[res.best_gi].grp_id, gs[res.best_gi].r4);
        }
        return res;
    };

    jf << "{\n  \"artifact_sensitivity\": [\n";
    for (int ai = 7; ai < argc; ++ai) {
        std::string gpath = argv[ai];
        std::string wid = basename_noext(gpath);
        int N = 0;
        auto raw_gs = load_gbin(gpath, N);

        bool is_borg = (wid.find("BORG") != std::string::npos);
        bool is_tlc = (wid.find("TLC") != std::string::npos);
        std::string rule = is_borg ? "exclude_s_eq_0 (s > 0)"
                         : (is_tlc ? "exclude_w_ge_50000 ($500 cap, w < 50000)" : "exclude_zero_dur");

        std::vector<GroupData> filt_gs;
        filt_gs.reserve(raw_gs.size());
        for (const auto& g : raw_gs) {
            GroupData ng;
            ng.grp_id = g.grp_id;
            auto keep_iv = [&](const Iv& x) -> bool {
                if (is_borg) return x.s > 0;
                if (is_tlc) return x.w < 50000;
                return x.e > x.s;
            };
            for (int r = 0; r < 4; ++r) {
                for (const auto& x : g.r4[r]) {
                    if (keep_iv(x)) {
                        ng.r4[r].push_back(x);
                        ng.total_n++;
                        int64_t d64 = (int64_t)x.e - (int64_t)x.s;
                        if (d64 > ng.max_dur) ng.max_dur = d64;
                    }
                }
            }
            for (int r = 0; r < 5; ++r) {
                for (const auto& x : g.r5[r]) if (keep_iv(x)) ng.r5[r].push_back(x);
            }
            for (int r = 0; r < 6; ++r) {
                for (const auto& x : g.r6[r]) if (keep_iv(x)) ng.r6[r].push_back(x);
            }
            filt_gs.push_back(std::move(ng));
        }

        auto s_raw = measure_summary(raw_gs);
        auto s_flt = measure_summary(filt_gs);
        double dropped_pct = s_raw.total_rows > 0
            ? 100.0 * (double)(s_raw.total_rows - s_flt.total_rows) / (double)s_raw.total_rows : 0.0;

        std::cout << "[ARTIFACT] " << wid << " (" << rule << "): rows " << s_raw.total_rows << "->" << s_flt.total_rows
                  << " (drop=" << std::fixed << std::setprecision(2) << dropped_pct << "%) | nonHelly "
                  << s_raw.non_helly_pct << "%->" << s_flt.non_helly_pct << "% | globTrop "
                  << (s_raw.glob_trop.ok ? s_raw.glob_trop.val : 0) << "->"
                  << (s_flt.glob_trop.ok ? s_flt.glob_trop.val : 0) << " | Hyb " << s_raw.hyb_ms << "->" << s_flt.hyb_ms << "ms\n";

        if (ai > 7) jf << ",\n";
        jf << "    {\"workload\": \"" << wid << "\", \"artifact_rule\": \"" << rule << "\""
           << ", \"raw_rows\": " << s_raw.total_rows << ", \"filtered_rows\": " << s_flt.total_rows
           << ", \"dropped_pct\": " << std::setprecision(3) << dropped_pct
           << ", \"raw_c4\": \"" << to_str_i128(s_raw.total_c4) << "\", \"filtered_c4\": \"" << to_str_i128(s_flt.total_c4) << "\""
           << ", \"raw_non_helly_pct\": " << s_raw.non_helly_pct << ", \"filtered_non_helly_pct\": " << s_flt.non_helly_pct
           << ", \"raw_global_trop\": " << (s_raw.glob_trop.ok ? s_raw.glob_trop.val : 0)
           << ", \"filtered_global_trop\": " << (s_flt.glob_trop.ok ? s_flt.glob_trop.val : 0)
           << ", \"raw_pure_v3_ms\": " << s_raw.pure_ms << ", \"filtered_pure_v3_ms\": " << s_flt.pure_ms
           << ", \"raw_hyb_v3_ms\": " << s_raw.hyb_ms << ", \"filtered_hyb_v3_ms\": " << s_flt.hyb_ms
           << ", \"raw_witness_grp\": " << s_raw.best_grp_id << ", \"filtered_witness_grp\": " << s_flt.best_grp_id
           << "}";
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "Wrote artifact check JSON to " << out_json << "\n";
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage:\n"
                  << "  addon_bench selftest [sample_gbin]\n"
                  << "  addon_bench perf_target <engine> <threads> <iters> <timeout_sec> <n_min> <c_w> <c_o> <c_p> <gbin>\n"
                  << "  addon_bench waterfall <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> ...\n"
                  << "  addon_bench semirings <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> ...\n"
                  << "  addon_bench patterns <out_json> <gbin1> ...\n"
                  << "  addon_bench quant_scan <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> ...\n"
                  << "  addon_bench zipf_scan <n_min> <c_w> <c_o> <c_p> <out_json>\n"
                  << "  addon_bench stress_scan <n_min> <c_w> <c_o> <c_p> <out_json>\n"
                  << "  addon_bench encode_witness <encode_w1_gbin> <out_json>\n"
                  << "  addon_bench artifact_check <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> ...\n";
        return 1;
    }
    std::string cmd = argv[1];
    try {
        if (cmd == "selftest") return cmd_selftest(argc, argv);
        if (cmd == "perf_target") return cmd_perf_target(argc, argv);
        if (cmd == "waterfall") return cmd_waterfall(argc, argv);
        if (cmd == "semirings") return cmd_semirings(argc, argv);
        if (cmd == "patterns") return cmd_patterns(argc, argv);
        if (cmd == "quant_scan") return cmd_quant_scan(argc, argv);
        if (cmd == "zipf_scan") return cmd_zipf_scan(argc, argv);
        if (cmd == "stress_scan") return cmd_stress_scan(argc, argv);
        if (cmd == "encode_witness") return cmd_encode_witness(argc, argv);
        if (cmd == "artifact_check") return cmd_artifact_check(argc, argv);
        addon_die("Unknown addon_bench command: " + cmd);
    } catch (const std::exception& ex) {
        std::cerr << "[ADDON_ERROR] " << ex.what() << "\n";
        return 1;
    }
}
