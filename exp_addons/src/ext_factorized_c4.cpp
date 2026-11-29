#include "../../src/engine_v3.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

using namespace cyclicfaq_v3;

namespace {

[[noreturn]] static inline void ext_die(const std::string& msg) {
    throw std::runtime_error(msg);
}

static inline std::string basename_noext(const std::string& path) {
    size_t sl = path.find_last_of('/');
    std::string fn = (sl == std::string::npos) ? path : path.substr(sl + 1);
    size_t dot = fn.find_last_of('.');
    return (dot == std::string::npos) ? fn : fn.substr(0, dot);
}

static inline std::string json_escape_str(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char ch : s) {
        if (ch == '\\') out += "\\\\";
        else if (ch == '"') out += "\\\"";
        else out.push_back(ch);
    }
    return out;
}

struct SemiPair {
    __int128 cnt = 0;
    TropVal128 mx{false, 0};
};

static inline SemiPair sp_add(const SemiPair& a, const SemiPair& b) {
    return {a.cnt + b.cnt, tv128_max(a.mx, b.mx)};
}

static inline SemiPair sp_mul(const SemiPair& a, const SemiPair& b) {
    if (a.cnt == 0 || b.cnt == 0) return {0, TropVal128{false, 0}};
    return {a.cnt * b.cnt, (a.mx.ok && b.mx.ok) ? TropVal128{true, a.mx.val + b.mx.val} : TropVal128{false, 0}};
}

// ============================================================================
// Duplicate-Free Dyadic Factorization + AYZ O(M^{3/2}) = O~(N^{3/2}) C4 Join
// ============================================================================
// Proof of exact bijection (0 duplicates):
//   For role r in {0,1,2,3}, shift coordinates as:
//     s'_r = 4 * int64_t(s_r) + r,   e'_r = 4 * int64_t(e_r).
//   Since all s'_r have distinct residues mod 4, no two distinct roles tie on s'.
//   Moreover s'_v < e'_u  <==>  4*s_v + v < 4*e_u  <==>  s_v < e_u.
//   Hence for every edge {u, v},
//     I_u ~ I_v  <==>  (s'_u < s'_v < e'_u)  XOR  (s'_v < s'_u < e'_v).
//   Partitioning each edge into canonical directions dir=0 (u<v's smaller start)
//   vs dir=1 (larger start) and decomposing compressed rank half-open intervals
//   [a, b) into canonical disjoint dyadic segment-tree nodes yields a unique
//   dyadic witness key z_{uv} for every overlapping interval pair.
//   Every tuple x in R_r maps to O(log^2 N) pairs (z_prev, z_next), forming 4
//   binary equi-join tables T_0, T_1, T_2, T_3 evaluated by exact AYZ heavy-light
//   4-cycle semiring join in O(M^{3/2}) time.
// ============================================================================

struct DyadicSideKeys {
    std::vector<uint32_t> off;
    std::vector<uint64_t> keys;
};

static inline void build_edge_dyadic_keys(
    const std::array<Span<const IvClass>, 4>& isl,
    int u, int v,
    DyadicSideKeys& out_u,
    DyadicSideKeys& out_v) {
    const auto& Ru = isl[u];
    const auto& Rv = isl[v];
    const int nu = (int)Ru.size();
    const int nv = (int)Rv.size();
    out_u.off.assign((size_t)nu + 1, 0);
    out_v.off.assign((size_t)nv + 1, 0);
    out_u.keys.clear();
    out_v.keys.clear();

    // Compress all shifted starts s'_u and s'_v into [0, U)
    std::vector<int64_t> pts;
    pts.reserve((size_t)nu + (size_t)nv);
    for (int i = 0; i < nu; ++i) pts.push_back(4LL * (int64_t)Ru[i].s + (int64_t)u);
    for (int j = 0; j < nv; ++j) pts.push_back(4LL * (int64_t)Rv[j].s + (int64_t)v);
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

    const int U = std::max(1, (int)pts.size());
    int sz = 1;
    while (sz < U) sz <<= 1;

    auto pt_rank = [&](int64_t val) -> int {
        return (int)(std::lower_bound(pts.begin(), pts.end(), val) - pts.begin());
    };
    auto append_seg_nodes = [&](int l, int r, uint64_t dir_bit, std::vector<uint64_t>& dst) {
        if (l >= r) return;
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) dst.push_back((dir_bit << 32) | (uint64_t)(l++));
            if (r & 1) dst.push_back((dir_bit << 32) | (uint64_t)(--r));
        }
    };
    auto append_pt_nodes = [&](int p, uint64_t dir_bit, std::vector<uint64_t>& dst) {
        for (int node = p + sz; node >= 1; node >>= 1) {
            dst.push_back((dir_bit << 32) | (uint64_t)node);
        }
    };

    for (int i = 0; i < nu; ++i) {
        out_u.off[i] = (uint32_t)out_u.keys.size();
        int64_t sp = 4LL * (int64_t)Ru[i].s + (int64_t)u;
        int64_t ep = 4LL * (int64_t)Ru[i].e;
        int p = pt_rank(sp);
        int l = (int)(std::upper_bound(pts.begin(), pts.end(), sp) - pts.begin());
        int r = (int)(std::lower_bound(pts.begin(), pts.end(), ep) - pts.begin());
        // dir=0: s'_u < s'_v < e'_u  (u provides segment nodes, v provides point nodes)
        append_seg_nodes(l, r, 0ULL, out_u.keys);
        // dir=1: s'_v < s'_u < e'_v  (u provides point nodes, v provides segment nodes)
        append_pt_nodes(p, 1ULL, out_u.keys);
    }
    out_u.off[nu] = (uint32_t)out_u.keys.size();

    for (int j = 0; j < nv; ++j) {
        out_v.off[j] = (uint32_t)out_v.keys.size();
        int64_t sp = 4LL * (int64_t)Rv[j].s + (int64_t)v;
        int64_t ep = 4LL * (int64_t)Rv[j].e;
        int p = pt_rank(sp);
        int l = (int)(std::upper_bound(pts.begin(), pts.end(), sp) - pts.begin());
        int r = (int)(std::lower_bound(pts.begin(), pts.end(), ep) - pts.begin());
        append_pt_nodes(p, 0ULL, out_v.keys);
        append_seg_nodes(l, r, 1ULL, out_v.keys);
    }
    out_v.off[nv] = (uint32_t)out_v.keys.size();
}

struct FactEdge {
    int32_t u, v;
    SemiPair w;
};

static inline bool ayz_4cycle_semiring(
    const std::array<std::vector<FactEdge>, 4>& T_raw,
    std::chrono::steady_clock::time_point dl,
    SemiPair& out_ans,
    size_t max_edges = 25000000ULL,
    bool* out_ecap = nullptr) {
    out_ans = {0, TropVal128{false, 0}};
    if (out_ecap) *out_ecap = false;
    if (std::chrono::steady_clock::now() > dl) return false;

    // Relabel vertex sets Z0, Z1, Z2, Z3 compactly and deduplicate (u, v) edges
    // Cycle: Z0 --T0--> Z1 --T1--> Z2 --T2--> Z3 --T3--> Z0
    std::array<std::vector<FactEdge>, 4> T;
    std::array<int, 4> nZ = {0, 0, 0, 0};
    std::array<std::vector<uint64_t>, 4> used_z;
    for (int r = 0; r < 4; ++r) {
        if (T_raw[r].empty()) return true;
        if (T_raw[r].size() > max_edges) { if (out_ecap) *out_ecap = true; return false; }
    }

    // Input T_raw already uses compact IDs in each Z_r (built per island), just dedup same (u, v)
    for (int r = 0; r < 4; ++r) {
        T[r] = T_raw[r];
        std::sort(T[r].begin(), T[r].end(), [](const FactEdge& a, const FactEdge& b) {
            return a.u != b.u ? a.u < b.u : a.v < b.v;
        });
        size_t wk = 0;
        for (size_t i = 0; i < T[r].size(); ++i) {
            if (wk > 0 && T[r][wk - 1].u == T[r][i].u && T[r][wk - 1].v == T[r][i].v) {
                T[r][wk - 1].w = sp_add(T[r][wk - 1].w, T[r][i].w);
            } else {
                T[r][wk++] = T[r][i];
            }
        }
        T[r].resize(wk);
        int rn = (r + 1) & 3;
        for (const auto& e : T[r]) {
            if (e.u + 1 > nZ[r]) nZ[r] = e.u + 1;
            if (e.v + 1 > nZ[rn]) nZ[rn] = e.v + 1;
        }
    }

    const size_t M = T[0].size() + T[1].size() + T[2].size() + T[3].size();
    const int delta = std::max(1, (int)std::sqrt((double)M));

    // Adjacency on Z0 (T3 incoming from Z3, T0 outgoing to Z1) and Z2 (T1 incoming from Z1, T2 outgoing to Z3)
    std::vector<std::vector<std::pair<int32_t, SemiPair>>> adj0_prev(nZ[0]), adj0_next(nZ[0]);
    std::vector<std::vector<std::pair<int32_t, SemiPair>>> adj2_prev(nZ[2]), adj2_next(nZ[2]);
    for (const auto& e : T[0]) adj0_next[e.u].push_back({e.v, e.w});
    for (const auto& e : T[3]) adj0_prev[e.v].push_back({e.u, e.w}); // Z3 -> Z0
    for (const auto& e : T[1]) adj2_prev[e.v].push_back({e.u, e.w}); // Z1 -> Z2
    for (const auto& e : T[2]) adj2_next[e.u].push_back({e.v, e.w}); // Z2 -> Z3

    std::vector<uint8_t> is_heavy2(nZ[2], 0), is_heavy0(nZ[0], 0);
    for (int z2 = 0; z2 < nZ[2]; ++z2) {
        if ((int)(adj2_prev[z2].size() + adj2_next[z2].size()) > delta) is_heavy2[z2] = 1;
    }
    for (int z0 = 0; z0 < nZ[0]; ++z0) {
        if ((int)(adj0_prev[z0].size() + adj0_next[z0].size()) > delta) is_heavy0[z0] = 1;
    }

    // Pass 1: all heavy Z2 vertices (covers all z0 x z1 x {heavy z2} x z3) in O(M^2 / delta)
    std::vector<SemiPair> mark1(nZ[1]), mark3(nZ[3]);
    std::vector<int32_t> touched1, touched3;
    for (int z2 = 0; z2 < nZ[2]; ++z2) {
        if (!is_heavy2[z2]) continue;
        if (std::chrono::steady_clock::now() > dl) return false;
        touched1.clear();
        touched3.clear();
        for (const auto& [z1, w1] : adj2_prev[z2]) {
            if (mark1[z1].cnt == 0) touched1.push_back(z1);
            mark1[z1] = sp_add(mark1[z1], w1);
        }
        for (const auto& [z3, w2] : adj2_next[z2]) {
            if (mark3[z3].cnt == 0) touched3.push_back(z3);
            mark3[z3] = sp_add(mark3[z3], w2);
        }
        for (int z0 = 0; z0 < nZ[0]; ++z0) {
            if (adj0_prev[z0].empty() || adj0_next[z0].empty()) continue;
            SemiPair sum_l{0, TropVal128{false, 0}}, sum_r{0, TropVal128{false, 0}};
            for (const auto& [z3, w3] : adj0_prev[z0]) {
                if (mark3[z3].cnt > 0) sum_l = sp_add(sum_l, sp_mul(w3, mark3[z3]));
            }
            if (sum_l.cnt == 0) continue;
            for (const auto& [z1, w0] : adj0_next[z0]) {
                if (mark1[z1].cnt > 0) sum_r = sp_add(sum_r, sp_mul(w0, mark1[z1]));
            }
            if (sum_r.cnt > 0) out_ans = sp_add(out_ans, sp_mul(sum_l, sum_r));
        }
        for (int32_t z1 : touched1) mark1[z1] = {0, TropVal128{false, 0}};
        for (int32_t z3 : touched3) mark3[z3] = {0, TropVal128{false, 0}};
    }

    // Pass 2: all heavy Z0 with LIGHT Z2 (restricts T1, T2 incident to light z2!) in O(M^2 / delta)
    for (int z0 = 0; z0 < nZ[0]; ++z0) {
        if (!is_heavy0[z0]) continue;
        if (std::chrono::steady_clock::now() > dl) return false;
        touched1.clear();
        touched3.clear();
        for (const auto& [z1, w0] : adj0_next[z0]) {
            if (mark1[z1].cnt == 0) touched1.push_back(z1);
            mark1[z1] = sp_add(mark1[z1], w0);
        }
        for (const auto& [z3, w3] : adj0_prev[z0]) {
            if (mark3[z3].cnt == 0) touched3.push_back(z3);
            mark3[z3] = sp_add(mark3[z3], w3);
        }
        for (int z2 = 0; z2 < nZ[2]; ++z2) {
            if (is_heavy2[z2] || adj2_prev[z2].empty() || adj2_next[z2].empty()) continue;
            SemiPair sum_l{0, TropVal128{false, 0}}, sum_r{0, TropVal128{false, 0}};
            for (const auto& [z1, w1] : adj2_prev[z2]) {
                if (mark1[z1].cnt > 0) sum_l = sp_add(sum_l, sp_mul(mark1[z1], w1));
            }
            if (sum_l.cnt == 0) continue;
            for (const auto& [z3, w2] : adj2_next[z2]) {
                if (mark3[z3].cnt > 0) sum_r = sp_add(sum_r, sp_mul(w2, mark3[z3]));
            }
            if (sum_r.cnt > 0) out_ans = sp_add(out_ans, sp_mul(sum_l, sum_r));
        }
        for (int32_t z1 : touched1) mark1[z1] = {0, TropVal128{false, 0}};
        for (int32_t z3 : touched3) mark3[z3] = {0, TropVal128{false, 0}};
    }

    // Pass 3: both Z0 light and Z2 light -> two sorted pair vectors over (z1, z3), O(delta * M)
    std::vector<std::pair<uint64_t, SemiPair>> L_pairs, R_pairs;
    auto pack_13 = [](int32_t z1, int32_t z3) -> uint64_t {
        return (((uint64_t)(uint32_t)z1) << 32) | (uint64_t)(uint32_t)z3;
    };
    uint64_t ticks = 0;
    for (int z0 = 0; z0 < nZ[0]; ++z0) {
        if (is_heavy0[z0]) continue;
        for (const auto& [z1, w0] : adj0_next[z0]) {
            for (const auto& [z3, w3] : adj0_prev[z0]) {
                if ((++ticks & 8191ULL) == 0ULL && std::chrono::steady_clock::now() > dl) return false;
                if (L_pairs.size() >= max_edges) { if (out_ecap) *out_ecap = true; return false; }
                L_pairs.push_back({pack_13(z1, z3), sp_mul(w0, w3)});
            }
        }
    }
    if (L_pairs.empty()) return true;
    for (int z2 = 0; z2 < nZ[2]; ++z2) {
        if (is_heavy2[z2]) continue;
        for (const auto& [z1, w1] : adj2_prev[z2]) {
            for (const auto& [z3, w2] : adj2_next[z2]) {
                if ((++ticks & 8191ULL) == 0ULL && std::chrono::steady_clock::now() > dl) return false;
                if (R_pairs.size() >= max_edges) { if (out_ecap) *out_ecap = true; return false; }
                R_pairs.push_back({pack_13(z1, z3), sp_mul(w1, w2)});
            }
        }
    }
    if (R_pairs.empty()) return true;

    auto merge_pairs = [](std::vector<std::pair<uint64_t, SemiPair>>& v) {
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        size_t wk = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            if (wk > 0 && v[wk - 1].first == v[i].first) {
                v[wk - 1].second = sp_add(v[wk - 1].second, v[i].second);
            } else {
                v[wk++] = v[i];
            }
        }
        v.resize(wk);
    };
    merge_pairs(L_pairs);
    merge_pairs(R_pairs);

    size_t li = 0, ri = 0;
    while (li < L_pairs.size() && ri < R_pairs.size()) {
        if (L_pairs[li].first == R_pairs[ri].first) {
            out_ans = sp_add(out_ans, sp_mul(L_pairs[li].second, R_pairs[ri].second));
            li++;
            ri++;
        } else if (L_pairs[li].first < R_pairs[ri].first) {
            li++;
        } else {
            ri++;
        }
    }
    return true;
}

static inline bool factorized_c4_island(
    const std::array<Span<const IvClass>, 4>& isl,
    std::chrono::steady_clock::time_point dl,
    __int128& out_c4, TropVal& out_trop,
    bool* out_ecap = nullptr) {
    out_c4 = 0;
    out_trop = TropVal{false, 0};
    if (out_ecap) *out_ecap = false;
    if (std::chrono::steady_clock::now() > dl) return false;
    if (isl[0].empty() || isl[1].empty() || isl[2].empty() || isl[3].empty()) return true;

    // 4 cyclic edges: e0=(0,1), e1=(1,2), e2=(2,3), e3=(3,0)
    // Role r connects edge prev=(r+3)&3 and edge next=r.
    DyadicSideKeys sk_left[4], sk_right[4];
    for (int e = 0; e < 4; ++e) {
        build_edge_dyadic_keys(isl, e, (e + 1) & 3, sk_right[e], sk_left[(e + 1) & 3]);
    }

    // Map each edge's active dyadic key uint64_t to dense Z_e id [0..nZ_e)
    std::array<std::vector<uint64_t>, 4> z_dict;
    for (int e = 0; e < 4; ++e) {
        int u = e, v = (e + 1) & 3;
        auto& d = z_dict[e];
        d.insert(d.end(), sk_right[u].keys.begin(), sk_right[u].keys.end());
        d.insert(d.end(), sk_left[v].keys.begin(), sk_left[v].keys.end());
        std::sort(d.begin(), d.end());
        d.erase(std::unique(d.begin(), d.end()), d.end());
    }

    static constexpr size_t MAX_TABLE_ROWS = 20000000ULL;
    std::array<std::vector<FactEdge>, 4> T_raw;
    for (int r = 0; r < 4; ++r) {
        int prev_e = (r + 3) & 3;
        int next_e = r;
        const auto& Rr = isl[r];
        const auto& dp = z_dict[prev_e];
        const auto& dn = z_dict[next_e];
        std::vector<int32_t> id_p, id_n;
        for (size_t i = 0; i < Rr.size(); ++i) {
            if ((i & 255) == 0 && std::chrono::steady_clock::now() > dl) return false;
            id_p.clear();
            id_n.clear();
            for (uint32_t k = sk_left[r].off[i]; k < sk_left[r].off[i + 1]; ++k) {
                id_p.push_back((int32_t)(std::lower_bound(dp.begin(), dp.end(), sk_left[r].keys[k]) - dp.begin()));
            }
            for (uint32_t k = sk_right[r].off[i]; k < sk_right[r].off[i + 1]; ++k) {
                id_n.push_back((int32_t)(std::lower_bound(dn.begin(), dn.end(), sk_right[r].keys[k]) - dn.begin()));
            }
            if (T_raw[r].size() + id_p.size() * id_n.size() > MAX_TABLE_ROWS) {
                if (out_ecap) *out_ecap = true;
                return false;
            }
            SemiPair sp{(__int128)Rr[i].mult, TropVal128{true, (__int128)Rr[i].max_w}};
            for (int32_t zp : id_p) {
                for (int32_t zn : id_n) {
                    T_raw[r].push_back({zp, zn, sp});
                }
            }
        }
    }

    SemiPair ans;
    if (!ayz_4cycle_semiring(T_raw, dl, ans, MAX_TABLE_ROWS, out_ecap)) return false;
    out_c4 = ans.cnt;
    out_trop = tv_to_i64(ans.mx);
    return true;
}

static inline bool run_factorized_1t(const std::vector<GroupData>& groups, double timeout_sec,
                                     std::vector<__int128>& out_c4, std::vector<TropVal>& out_trop,
                                     double& out_wall_ms, bool& out_to, bool& out_ecap) {
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    out_to = false;
    out_ecap = false;
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds((int64_t)(timeout_sec * 1000.0));
    ScratchArena arena;
    std::array<std::vector<IvClass>, 4> cls_storage;
    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        if (std::chrono::steady_clock::now() > dl) { out_to = true; break; }
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        bool grp_empty = false;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            if (cls_storage[r].empty()) grp_empty = true;
        }
        if (grp_empty) continue;
        std::array<Span<const IvClass>, 4> cls_sp = {cls_storage[0], cls_storage[1], cls_storage[2], cls_storage[3]};
        gapsplit_slices_cls_into(cls_sp, arena.slices);
        for (const auto& sl : arena.slices) {
            __int128 c = 0;
            TropVal t;
            bool ec = false;
            if (!factorized_c4_island(slice_view(sl, cls_sp), dl, c, t, &ec)) {
                if (ec) out_ecap = true;
                else out_to = true;
                out_wall_ms = wall_ms() - w0;
                return false;
            }
            out_c4[gi] += c;
            out_trop[gi] = tv_max(out_trop[gi], t);
        }
    }
    out_wall_ms = wall_ms() - w0;
    return !out_to && !out_ecap;
}

static inline void run_addon_t11_selftest() {
    std::mt19937_64 rng(20261128ULL);
    for (int t = 0; t < 100; ++t) {
        GroupData g;
        g.grp_id = t + 1;
        for (int r = 0; r < 4; ++r) {
            int n = 2 + (int)(rng() % 10);
            for (int i = 0; i < n; ++i) {
                int32_t s = (int32_t)(rng() % 12) - 4;
                int32_t e = s + 1 + (int32_t)(rng() % 8);
                int64_t w = (int64_t)(rng() % 200) - 90;
                g.r4[r].push_back({s, e, i, w});
                g.total_n++;
            }
        }
        std::vector<__int128> cf, cp;
        std::vector<TropVal> tf, tp;
        double ms = 0.0;
        bool to_f = false, ec_f = false, to_p = false;
        CostModelParams cmp;
        run_engine_1t({g}, ENG_PURE_V3, cmp, 10.0, cp, tp, to_p);
        if (!run_factorized_1t({g}, 10.0, cf, tf, ms, to_f, ec_f) || to_f || ec_f) {
            ext_die("ADDON-T11 unexpected timeout/cap");
        }
        if (cf[0] != cp[0] || tf[0] != tp[0]) {
            ext_die("ADDON-T11 random parity mismatch at t=" + std::to_string(t));
        }
    }
    // Same-endpoint tie stress test
    {
        GroupData g;
        g.grp_id = 999;
        for (int r = 0; r < 4; ++r) {
            for (int i = 0; i < 4; ++i) g.r4[r].push_back({0, 2, i, (int64_t)(r * 10 - i)});
            g.total_n += 4;
        }
        std::vector<__int128> cf, cp;
        std::vector<TropVal> tf, tp;
        double ms = 0.0; bool to_f = false, ec_f = false, to_p = false;
        CostModelParams cmp;
        run_engine_1t({g}, ENG_PURE_V3, cmp, 10.0, cp, tp, to_p);
        if (!run_factorized_1t({g}, 10.0, cf, tf, ms, to_f, ec_f) || cf[0] != cp[0] || tf[0] != tp[0]) {
            ext_die("ADDON-T11 identical-interval tie mismatch");
        }
    }
    std::cout << "[ADDON-T11] Duplicate-Free Dyadic Factorization + AYZ O~(N^{3/2}) vs Pure-v3 (100 random + ties): PASS\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 2 && std::string(argv[1]) == "--selftest") {
            run_addon_t11_selftest();
            return 0;
        }
        if (argc < 5) {
            std::cerr << "Usage: ext_factorized_c4 --selftest | <timeout_sec> <reps> <out_json> <gbin1> [gbin2 ...]\n";
            return 1;
        }
        run_addon_t11_selftest();
        double timeout_sec = std::stod(argv[1]);
        int reps = std::max(1, std::stoi(argv[2]));
        std::string out_json = argv[3];

        std::ofstream jf(out_json);
        if (!jf) ext_die("Cannot write " + out_json);
        jf << "{\n  \"baseline\": \"Factorized-FAQ-AI-AYZ-N32\",\n  \"timeout_sec\": " << timeout_sec << ",\n  \"workloads\": {\n";
        CostModelParams cmp;
        for (int ai = 4; ai < argc; ++ai) {
            std::string gpath = argv[ai];
            std::string wid = basename_noext(gpath);
            int total_rows = 0;
            auto groups = load_gbin(gpath, total_rows);
            std::vector<__int128> cp; std::vector<TropVal> tp; bool top = false;
            run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, cp, tp, top);

            std::vector<double> samples;
            bool final_to = false, final_ec = false;
            for (int r = 0; r < reps; ++r) {
                std::vector<__int128> cf; std::vector<TropVal> tf;
                double wms = 0.0; bool to = false, ec = false;
                bool ok = run_factorized_1t(groups, timeout_sec, cf, tf, wms, to, ec);
                if (ec) { final_ec = true; samples.push_back(wms); break; }
                if (to) { final_to = true; samples.push_back(timeout_sec * 1000.0); break; }
                if (!ok) ext_die("Factorized run failed unexpectedly on " + wid);
                if (cf != cp || tf != tp) {
                    ext_die("BIT MISMATCH in Factorized C4 on " + wid);
                }
                samples.push_back(wms);
            }
            std::sort(samples.begin(), samples.end());
            double med = samples[samples.size() / 2];
            double q25 = samples[samples.size() / 4];
            double q75 = samples[(3 * samples.size()) / 4];
            double iqr = std::max(0.0, q75 - q25);
            std::string st = final_ec ? "ECAP" : (final_to ? "TIMEOUT" : "OK");
            std::cout << "[EXT-FACT] " << wid << " (N=" << total_rows << ") status=" << st
                      << " ms=" << std::fixed << std::setprecision(3) << med << " (iqr=" << iqr << ")\n";
            if (ai > 4) jf << ",\n";
            jf << "    \"" << json_escape_str(wid) << "\": {"
               << "\"total_rows\": " << total_rows
               << ", \"status\": \"" << st << "\""
               << ", \"timeout\": " << (final_to ? "true" : "false")
               << ", \"edge_cap_abort\": " << (final_ec ? "true" : "false")
               << ", \"ms\": " << std::fixed << std::setprecision(3) << med
               << ", \"iqr_ms\": " << iqr
               << ", \"reps\": " << samples.size()
               << ", \"bit_exact\": " << ((!final_to && !final_ec) ? "true" : "false")
               << "}";
        }
        jf << "\n  }\n}\n";
        jf.close();
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
}
