#pragma once

#include "../../src/engine_v3.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace cyclicfaq_addons {

using namespace cyclicfaq_v3;

// ============================================================================
// Exact Gap-Split Pure Baseline (unoptimized reference baseline without
// NRC, Radix sort, or ScratchArena reuse across groups/rotations)
// ============================================================================
struct L2ProdNode {
    __int128 cbd = 0;
    uint64_t c = 0, b = 0, d = 0, cb = 0, cd = 0;
    __int128 tc = 0, tb = 0, td = 0, tcb = 0, tcd = 0, tcbd = 0;
    uint8_t tm = 0;
};

struct L2ProdSeg {
    int sz = 1;
    std::vector<L2ProdNode> tr;
    explicit L2ProdSeg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, L2ProdNode{});
    }
    size_t mem_bytes() const { return vec_bytes(tr); }
    static inline void relax(uint8_t& pm, uint8_t bit, __int128& dst, __int128 cand) {
        if (!(pm & bit) || cand > dst) { dst = cand; pm |= bit; }
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        P.c = L.c + R.c; P.b = L.b + R.b; P.d = L.d + R.d;
        P.cb = L.cb + R.cb + L.c * R.b;
        P.cd = L.cd + R.cd + L.c * R.d;
        P.cbd = L.cbd + R.cbd
              + (__int128)L.cb * (__int128)R.d
              + (__int128)L.cd * (__int128)R.b
              + (__int128)L.c * (__int128)R.b * (__int128)R.d;

        uint8_t lm = L.tm, rm = R.tm, pm = 0;
        if (lm & TM_C) { P.tc = L.tc; pm |= TM_C; }
        if (rm & TM_C) relax(pm, TM_C, P.tc, R.tc);
        if (lm & TM_B) { P.tb = L.tb; pm |= TM_B; }
        if (rm & TM_B) relax(pm, TM_B, P.tb, R.tb);
        if (lm & TM_D) { P.td = L.td; pm |= TM_D; }
        if (rm & TM_D) relax(pm, TM_D, P.td, R.td);

        if (lm & TM_CB) { P.tcb = L.tcb; pm |= TM_CB; }
        if (rm & TM_CB) relax(pm, TM_CB, P.tcb, R.tcb);
        if ((lm & TM_C) && (rm & TM_B)) relax(pm, TM_CB, P.tcb, L.tc + R.tb);

        if (lm & TM_CD) { P.tcd = L.tcd; pm |= TM_CD; }
        if (rm & TM_CD) relax(pm, TM_CD, P.tcd, R.tcd);
        if ((lm & TM_C) && (rm & TM_D)) relax(pm, TM_CD, P.tcd, L.tc + R.td);

        if (lm & TM_CBD) { P.tcbd = L.tcbd; pm |= TM_CBD; }
        if (rm & TM_CBD) relax(pm, TM_CBD, P.tcbd, R.tcbd);
        if ((lm & TM_CB) && (rm & TM_D)) relax(pm, TM_CBD, P.tcbd, L.tcb + R.td);
        if ((lm & TM_CD) && (rm & TM_B)) relax(pm, TM_CBD, P.tcbd, L.tcd + R.tb);
        if ((lm & TM_C) && (rm & TM_B) && (rm & TM_D)) relax(pm, TM_CBD, P.tcbd, L.tc + R.tb + R.td);
        P.tm = pm;
    }
    inline void add_c(int pos, uint64_t mult, int64_t mw) {
        int u = pos + sz;
        tr[u].c += mult;
        relax(tr[u].tm, TM_C, tr[u].tc, (__int128)mw);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline void set_bd(int pos, int k, uint64_t mult, bool ok, int64_t mw) {
        int u = pos + sz;
        if (k == 1) {
            tr[u].b = mult;
            if (ok) { tr[u].tb = (__int128)mw; tr[u].tm |= TM_B; }
            else { tr[u].tm &= (uint8_t)~TM_B; }
        } else {
            tr[u].d = mult;
            if (ok) { tr[u].td = (__int128)mw; tr[u].tm |= TM_D; }
            else { tr[u].tm &= (uint8_t)~TM_D; }
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

static inline std::vector<IvClass> l2_consolidate_by_s(const std::vector<Iv>& in) {
    std::vector<IvClass> out;
    out.reserve(in.size());
    for (const auto& x : in) out.push_back(IvClass{x.s, x.e, 1, x.w});
    std::sort(out.begin(), out.end(), [](const IvClass& a, const IvClass& b) {
        return a.s != b.s ? a.s < b.s : a.e < b.e;
    });
    size_t k = 0;
    for (const auto& c : out) {
        if (k > 0 && out[k - 1].s == c.s && out[k - 1].e == c.e) {
            out[k - 1].mult += c.mult;
            if (c.max_w > out[k - 1].max_w) out[k - 1].max_w = c.max_w;
        } else {
            out[k++] = c;
        }
    }
    out.resize(k);
    return out;
}

static inline bool l2_is_full_slice(const IslandSlice& sl, const std::array<std::vector<IvClass>, 4>& cls) {
    for (int r = 0; r < 4; ++r) {
        if (sl.l[r] != 0 || sl.r[r] != cls[r].size()) return false;
    }
    return true;
}

static inline std::array<std::vector<IvClass>, 4> l2_materialize_slice(
        const IslandSlice& sl, const std::array<std::vector<IvClass>, 4>& cls) {
    std::array<std::vector<IvClass>, 4> sub;
    for (int r = 0; r < 4; ++r) {
        sub[r].assign(cls[r].begin() + (std::ptrdiff_t)sl.l[r], cls[r].begin() + (std::ptrdiff_t)sl.r[r]);
    }
    return sub;
}

struct WaterfallRunStats {
    double wall_ms = 0.0;
    size_t peak_aux_bytes = 0;
    size_t n_dist = 0;
    size_t n_post_nrc = 0;
    size_t total_leaves = 0;
    size_t total_events = 0;
    bool timed_out = false;
};

static inline ProductResult l2_c4_prod_role_cls_stats(
        const std::vector<IvClass>& A, const std::vector<IvClass>& B,
        const std::vector<IvClass>& C, const std::vector<IvClass>& D,
        int rA, int rB, int rC, int rD,
        size_t base_mem, size_t* peak_mem,
        size_t& out_leaves, size_t& out_events,
        std::chrono::steady_clock::time_point dl, bool& timed_out) {
    if (A.empty() || B.empty() || C.empty() || D.empty()) return {0, TropVal{false, 0}};
    if (std::chrono::steady_clock::now() > dl) { timed_out = true; return {0, TropVal{false, 0}}; }
    uint64_t sumC = 0, sumB = 0, sumD = 0;
    for (const auto& x : C) sumC += (uint64_t)x.mult;
    for (const auto& x : B) sumB += (uint64_t)x.mult;
    for (const auto& x : D) sumD += (uint64_t)x.mult;
    if (sumC > 3000000000ULL || sumB > 3000000000ULL || sumD > 3000000000ULL) {
        throw std::overflow_error("l2_c4_prod_role_cls_stats: cumulative multiplicity exceeds safety bound");
    }

    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(C.size() + B.size() + D.size());
    for (int i = 0; i < (int)B.size(); ++i) keys.push_back({B[i].e, 0, i});
    for (int i = 0; i < (int)D.size(); ++i) keys.push_back({D[i].e, 1, i});
    for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].s, 2, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 2) ? 1 : 0) < ((y.kind == 2) ? 1 : 0);
    });
    std::vector<int> posB(B.size()), posD(D.size()), posC(C.size());
    int n_leaves = 0;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].kind == 0) posB[keys[i].idx] = n_leaves++;
        else if (keys[i].kind == 1) posD[keys[i].idx] = n_leaves++;
        else {
            if (i > 0 && keys[i - 1].kind == 2 && keys[i - 1].val == keys[i].val) {
                posC[keys[i].idx] = n_leaves - 1;
            } else {
                posC[keys[i].idx] = n_leaves++;
            }
        }
    }
    struct Ev { int32_t t; int sub, kind, pos; int64_t mult, mw; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
    for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, rC > rA ? 8 : 2, 0, posC[i], C[i].mult, C[i].max_w});
    for (size_t i = 0; i < B.size(); ++i) {
        evs.push_back({B[i].e, rB > rA ? 8 : 2, 1, posB[i], B[i].mult, B[i].max_w});
        evs.push_back({B[i].s, 10, 2, posB[i], 0, 0});
    }
    for (size_t i = 0; i < D.size(); ++i) {
        evs.push_back({D[i].e, rD > rA ? 8 : 2, 3, posD[i], D[i].mult, D[i].max_w});
        evs.push_back({D[i].s, 10, 4, posD[i], 0, 0});
    }
    for (size_t i = 0; i < A.size(); ++i) evs.push_back({A[i].e, 5, 5, 0, A[i].mult, A[i].max_w});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });

    out_leaves += (size_t)n_leaves;
    out_events += evs.size();

    L2ProdSeg st(n_leaves);
    if (peak_mem) {
        size_t m = base_mem + vec_bytes(keys) + vec_bytes(posB) + vec_bytes(posD) + vec_bytes(posC) + vec_bytes(evs) + st.mem_bytes();
        if (m > *peak_mem) *peak_mem = m;
    }
    __int128 cnt = 0;
    TropVal best{false, 0};
    size_t idx = 0;
    for (const auto& ev : evs) {
        if ((++idx & 65535u) == 0u && std::chrono::steady_clock::now() > dl) {
            timed_out = true;
            return {0, TropVal{false, 0}};
        }
        if (ev.kind == 0) st.add_c(ev.pos, (uint64_t)ev.mult, ev.mw);
        else if (ev.kind == 1) st.set_bd(ev.pos, 1, (uint64_t)ev.mult, true, ev.mw);
        else if (ev.kind == 2) st.set_bd(ev.pos, 1, 0, false, 0);
        else if (ev.kind == 3) st.set_bd(ev.pos, 2, (uint64_t)ev.mult, true, ev.mw);
        else if (ev.kind == 4) st.set_bd(ev.pos, 2, 0, false, 0);
        else {
            cnt += (__int128)ev.mult * st.tr[1].cbd;
            if (st.tr[1].tm & TM_CBD) best = tv_max(best, tv_to_i64(TropVal128{true, (__int128)ev.mw + st.tr[1].tcbd}));
        }
    }
    return {cnt, best};
}

// Unified W0/W1/W2 L2-family Waterfall Runner:
//   W0: use_cons=false, use_gs=false, use_nrc=false (Naive unconsolidated L2ProdSeg)
//   W1: use_cons=true,  use_gs=false, use_nrc=false (+Consolidation)
//   W2: use_cons=true,  use_gs=true,  use_nrc=false (+Gap-Split = exact L2 Pure)
//   +S1: use_cons=true, use_gs=true,  use_nrc=true  (L2 Pure + NRC)
static inline WaterfallRunStats run_l2_waterfall_1t(const std::vector<GroupData>& groups,
                                                    bool use_cons, bool use_gs, bool use_nrc,
                                                    double timeout_sec,
                                                    std::vector<__int128>& out_c4,
                                                    std::vector<TropVal>& out_trop) {
    WaterfallRunStats st;
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    const size_t out_mem = vec_bytes(out_c4) + vec_bytes(out_trop);
    st.peak_aux_bytes = out_mem;
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds((int64_t)(timeout_sec * 1000.0));
    ScratchArena nrc_arena;

    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        if (std::chrono::steady_clock::now() > dl) { st.timed_out = true; break; }
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;

        std::array<std::vector<IvClass>, 4> cls;
        size_t bm_cls = out_mem;
        for (int r = 0; r < 4; ++r) {
            if (use_cons) {
                cls[r] = l2_consolidate_by_s(g.r4[r]);
            } else {
                cls[r].reserve(g.r4[r].size());
                for (const auto& x : g.r4[r]) cls[r].push_back(IvClass{x.s, x.e, 1, x.w});
                std::sort(cls[r].begin(), cls[r].end(), [](const IvClass& a, const IvClass& b) {
                    return a.s != b.s ? a.s < b.s : a.e < b.e;
                });
            }
            bm_cls += vec_bytes(cls[r]);
            st.n_dist += cls[r].size();
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls[0]), Span<const IvClass>(cls[1]),
            Span<const IvClass>(cls[2]), Span<const IvClass>(cls[3])
        };

        auto run_vec = [&](const std::array<std::vector<IvClass>, 4>& V, size_t bm) {
            if (V[0].empty() || V[1].empty() || V[2].empty() || V[3].empty()) return;
            for (int r = 0; r < 4; ++r) st.n_post_nrc += V[r].size();
            for (int rot = 0; rot < 4; ++rot) {
                int a = rot, b = (rot + 1) & 3, c = (rot + 2) & 3, d = (rot + 3) & 3;
                auto res = l2_c4_prod_role_cls_stats(V[a], V[b], V[c], V[d], a, b, c, d, bm, &st.peak_aux_bytes,
                                                     st.total_leaves, st.total_events, dl, st.timed_out);
                if (st.timed_out) return;
                out_c4[gi] += res.count;
                out_trop[gi] = tv_max(out_trop[gi], res.trop);
            }
        };

        if (!use_gs) {
            if (bm_cls > st.peak_aux_bytes) st.peak_aux_bytes = bm_cls;
            run_vec(cls, bm_cls);
            if (st.timed_out) break;
            continue;
        }

        auto slices = gapsplit_slices_cls(cls_spans);
        size_t bm_sl = bm_cls + vec_bytes(slices);
        if (bm_sl > st.peak_aux_bytes) st.peak_aux_bytes = bm_sl;

        for (const auto& sl : slices) {
            if (st.timed_out) break;
            if (!use_nrc) {
                if (l2_is_full_slice(sl, cls)) {
                    run_vec(cls, bm_sl);
                } else {
                    auto sub = l2_materialize_slice(sl, cls);
                    size_t bm = bm_sl;
                    for (int r = 0; r < 4; ++r) bm += vec_bytes(sub[r]);
                    run_vec(sub, bm);
                }
            } else {
                std::array<Span<const IvClass>, 4> comp;
                if (!nrc_compress_c4(slice_view(sl, cls_spans), comp, nrc_arena)) continue;
                std::array<std::vector<IvClass>, 4> comp_vec;
                size_t bm = bm_sl;
                for (int r = 0; r < 4; ++r) {
                    comp_vec[r].assign(comp[r].begin(), comp[r].end());
                    bm += vec_bytes(comp_vec[r]);
                }
                run_vec(comp_vec, bm);
            }
        }
        if (st.timed_out) break;
    }
    st.wall_ms = wall_ms() - w0;
    return st;
}

// Helper for W3/W4/W5/W6 v3-architecture stages:
//   W3: PrefixStack + Arena + Span + std::sort events + ProdSegMask (use_radix=false, use_fast=false, use_nrc=false)
//   W4: + LSD Radix Sort / bitset permute (single-variable vs W3)  (use_radix=true,  use_fast=false, use_nrc=false)
//   W5: + Branchless ProdSegFast<int32/int64>                      (use_radix=true,  use_fast=true,  use_nrc=false)
//   W6: + NRC (= exact ENG_PURE_V3 1T)                             (use_radix=true,  use_fast=true,  use_nrc=true)
static inline bool addon_prepare_c4_rotation(Span<const IvClass> A, Span<const IvClass> B,
                                             Span<const IvClass> C, Span<const IvClass> D,
                                             int rA, int rB, int rC, int rD,
                                             bool use_radix, ScratchArena& arena,
                                             int& out_n_leaves, bool& out_use_fast, bool& out_use_w32,
                                             bool& out_use_u32_sub, bool& out_use_u64_res,
                                             std::vector<ProdEv>& out_evs) {
    out_evs.clear();
    out_n_leaves = 0;
    if (A.empty() || B.empty() || C.empty() || D.empty()) return false;

    uint64_t sumC = 0, sumB = 0, sumD = 0, max_abs_w = 0;
    int32_t min_C_s = std::numeric_limits<int32_t>::max();
    for (const auto& x : C) {
        sumC += (uint64_t)x.mult;
        if (x.s < min_C_s) min_C_s = x.s;
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    for (const auto& x : B) {
        sumB += (uint64_t)x.mult;
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    for (const auto& x : D) {
        sumD += (uint64_t)x.mult;
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    for (const auto& x : A) {
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    if (sumC > 3000000000ULL || sumB > 3000000000ULL || sumD > 3000000000ULL) {
        throw std::overflow_error("Cumulative multiplicity exceeds uint64 cb/cd safety bound");
    }

    auto& u_bd = arena.i32_a;
    u_bd.clear();
    u_bd.reserve(B.size() + D.size());
    for (const auto& x : B) if (x.e > min_C_s) u_bd.push_back(x.e);
    for (const auto& x : D) if (x.e > min_C_s) u_bd.push_back(x.e);
    if (u_bd.empty()) return false;

    radix_sort_i32(u_bd, arena.i32_b);
    u_bd.erase(std::unique(u_bd.begin(), u_bd.end()), u_bd.end());
    const int m_bd = (int)u_bd.size();
    if (m_bd >= (1 << 24)) throw std::runtime_error("Unique leaf count exceeds 24-bit ProdEv meta bound");
    const int32_t max_bd_e = u_bd[m_bd - 1];

    out_evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
    const uint32_t subC = (rC > rA) ? 8u : 2u;
    const uint32_t subB = (rB > rA) ? 8u : 2u;
    const uint32_t subD = (rD > rA) ? 8u : 2u;

    for (size_t i = 0; i < C.size(); ++i) {
        if (C[i].s >= max_bd_e) continue;
        uint32_t posC = (uint32_t)(std::upper_bound(u_bd.begin(), u_bd.end(), C[i].s) - u_bd.begin());
        if (posC < (uint32_t)m_bd) {
            out_evs.push_back(ProdEv{C[i].e, pack_ev_meta(posC, subC, 0u), C[i].mult, C[i].max_w});
        }
    }
    emit_bd_prefix_events(B, min_C_s, u_bd, subB, 1u, 2u, arena, out_evs);
    emit_bd_prefix_events(D, min_C_s, u_bd, subD, 3u, 4u, arena, out_evs);
    for (size_t i = 0; i < A.size(); ++i) {
        out_evs.push_back(ProdEv{A[i].e, pack_ev_meta(0u, 5u, 5u), A[i].mult, A[i].max_w});
    }

    if (use_radix) {
        sort_evs_inplace(out_evs, arena);
    } else {
        std::sort(out_evs.begin(), out_evs.end(), [](const ProdEv& x, const ProdEv& y) {
            uint32_t sx = (x.meta >> 4) & 0xFu;
            uint32_t sy = (y.meta >> 4) & 0xFu;
            return x.t != y.t ? x.t > y.t : sx > sy;
        });
    }

    out_n_leaves = m_bd;
    out_use_fast = (max_abs_w <= (uint64_t)V3_SAFE_WEIGHT_BOUND);
    out_use_w32 = (max_abs_w <= (uint64_t)V3_SAFE32_WEIGHT_BOUND);
    out_use_u32_sub = (sumC <= 65535ULL && sumB <= 65535ULL && sumD <= 65535ULL);
    unsigned __int128 prod3 = (unsigned __int128)sumC * (unsigned __int128)sumB * (unsigned __int128)sumD;
    out_use_u64_res = (prod3 <= (unsigned __int128)std::numeric_limits<uint64_t>::max());
    return !out_evs.empty();
}

static inline WaterfallRunStats run_v3_waterfall_1t(const std::vector<GroupData>& groups,
                                                    bool use_radix, bool use_fastpath, bool use_nrc,
                                                    std::vector<__int128>& out_c4,
                                                    std::vector<TropVal>& out_trop) {
    WaterfallRunStats st;
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    const size_t out_mem = vec_bytes(out_c4) + vec_bytes(out_trop);
    st.peak_aux_bytes = out_mem;
    ScratchArena arena;
    std::array<std::vector<IvClass>, 4> cls_storage;

    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;

        size_t bm_cls = out_mem;
        int32_t n_dist_grp = 0;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            bm_cls += vec_bytes(cls_storage[r]);
            n_dist_grp += (int32_t)cls_storage[r].size();
            st.n_dist += cls_storage[r].size();
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        auto slices = gapsplit_slices_cls(cls_spans);
        size_t bm_sl = bm_cls + vec_bytes(slices);
        arena.update_peak(bm_sl, &st.peak_aux_bytes);

        auto run_isl = [&](const std::array<Span<const IvClass>, 4>& R_isl, size_t bm) {
            if (R_isl[0].empty() || R_isl[1].empty() || R_isl[2].empty() || R_isl[3].empty()) return;
            for (int r = 0; r < 4; ++r) st.n_post_nrc += R_isl[r].size();
            for (int rot = 0; rot < 4; ++rot) {
                int a = rot, b = (rot + 1) & 3, c = (rot + 2) & 3, d = (rot + 3) & 3;
                int n_leaves = 0;
                bool uf = false, uw32 = false, uu32 = false, uu64 = false;
                if (!addon_prepare_c4_rotation(R_isl[a], R_isl[b], R_isl[c], R_isl[d], a, b, c, d,
                                               use_radix, arena, n_leaves, uf, uw32, uu32, uu64, arena.evs)) {
                    continue;
                }
                st.total_leaves += (size_t)n_leaves;
                st.total_events += arena.evs.size();
                auto res = dispatch_prod_seg(n_leaves, use_fastpath ? uf : false, uw32, uu32, uu64,
                                             arena.evs.data(), 0, arena.evs.size(),
                                             nullptr, arena, bm, &st.peak_aux_bytes);
                out_c4[gi] += res.count;
                out_trop[gi] = tv_max(out_trop[gi], res.trop);
            }
        };

        if (slices.size() == 1 && n_dist_grp >= 4096 && use_nrc) {
            std::array<Span<const IvClass>, 4> comp;
            if (nrc_compress_c4(slice_view(slices[0], cls_spans), comp, arena)) {
                arena.update_peak(bm_sl, &st.peak_aux_bytes);
                for (int r = 0; r < 4; ++r) std::vector<IvClass>().swap(cls_storage[r]);
                run_isl(comp, out_mem + vec_bytes(slices));
            }
        } else {
            for (const auto& sl : slices) {
                auto isl = slice_view(sl, cls_spans);
                if (use_nrc) {
                    std::array<Span<const IvClass>, 4> comp;
                    if (nrc_compress_c4(isl, comp, arena)) run_isl(comp, bm_sl);
                } else {
                    run_isl(isl, bm_sl);
                }
            }
        }
    }
    st.wall_ms = wall_ms() - w0;
    return st;
}

// ============================================================================
// Two-Phase Plane-Sweep + CSR Wedge Baseline (Chiba-Nishizeki style)
// Phase 1: Plane-sweep bipartite overlaps into flat CSR adjacency lists.
// Phase 2: 2-hop wedge scatter-gather per pivot interval.
// ============================================================================
struct BipartiteCSR {
    std::vector<uint32_t> off;
    std::vector<int32_t> nbr;
    size_t mem_bytes() const { return vec_bytes(off) + vec_bytes(nbr); }
};

static inline bool build_bipartite_csr_sweep(Span<const IvClass> A, Span<const IvClass> B,
                                           BipartiteCSR& out,
                                           std::chrono::steady_clock::time_point dl,
                                           size_t& running_edges,
                                           bool& out_edge_cap_abort,
                                           size_t base_mem = 0,
                                           size_t* peak_mem = nullptr) {
    static constexpr size_t MAX_CSR_EDGES = 60000000ULL;
    out.off.assign(A.size() + 1, 0);
    out.nbr.clear();
    if (A.empty() || B.empty()) return true;

    struct Ev { int32_t t; int kind; int32_t idx; };
    std::vector<Ev> evs;
    evs.reserve(2 * (A.size() + B.size()));
    for (int32_t i = 0; i < (int32_t)A.size(); ++i) {
        evs.push_back({A[i].s, 2, i});
        evs.push_back({A[i].e, 0, i});
    }
    for (int32_t i = 0; i < (int32_t)B.size(); ++i) {
        evs.push_back({B[i].s, 3, i});
        evs.push_back({B[i].e, 1, i});
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t < y.t : x.kind < y.kind;
    });

    std::vector<int32_t> actA, actB;
    std::vector<int32_t> posA(A.size(), -1), posB(B.size(), -1);
    std::vector<std::pair<int32_t, int32_t>> edges;
    auto record_peak = [&](size_t extra_bytes = 0) {
        if (!peak_mem) return;
        size_t local = out.mem_bytes() + vec_bytes(evs) + vec_bytes(actA) + vec_bytes(actB)
                     + vec_bytes(posA) + vec_bytes(posB) + vec_bytes(edges) + extra_bytes;
        size_t tot = base_mem + local;
        if (tot > *peak_mem) *peak_mem = tot;
    };
    record_peak();

    size_t step = 0;
    for (const auto& ev : evs) {
        if ((++step & 32767u) == 0u && std::chrono::steady_clock::now() > dl) {
            record_peak();
            return false;
        }
        if (ev.kind == 0) {
            int32_t p = posA[ev.idx];
            if (p >= 0) {
                int32_t last = actA.back();
                actA[p] = last;
                posA[last] = p;
                actA.pop_back();
                posA[ev.idx] = -1;
            }
        } else if (ev.kind == 1) {
            int32_t p = posB[ev.idx];
            if (p >= 0) {
                int32_t last = actB.back();
                actB[p] = last;
                posB[last] = p;
                actB.pop_back();
                posB[ev.idx] = -1;
            }
        } else if (ev.kind == 2) {
            for (int32_t b : actB) {
                edges.push_back({ev.idx, b});
                if (running_edges + edges.size() > MAX_CSR_EDGES) {
                    record_peak();
                    out_edge_cap_abort = true;
                    return false;
                }
                if ((edges.size() & 65535u) == 0u && std::chrono::steady_clock::now() > dl) {
                    record_peak();
                    return false;
                }
            }
            posA[ev.idx] = (int32_t)actA.size();
            actA.push_back(ev.idx);
        } else {
            for (int32_t a : actA) {
                edges.push_back({a, ev.idx});
                if (running_edges + edges.size() > MAX_CSR_EDGES) {
                    record_peak();
                    out_edge_cap_abort = true;
                    return false;
                }
                if ((edges.size() & 65535u) == 0u && std::chrono::steady_clock::now() > dl) {
                    record_peak();
                    return false;
                }
            }
            posB[ev.idx] = (int32_t)actB.size();
            actB.push_back(ev.idx);
        }
    }
    running_edges += edges.size();
    for (const auto& ed : edges) out.off[ed.first + 1]++;
    for (size_t i = 0; i < A.size(); ++i) out.off[i + 1] += out.off[i];
    out.nbr.resize(edges.size());
    std::vector<uint32_t> cur = out.off;
    record_peak(vec_bytes(cur));
    for (const auto& ed : edges) out.nbr[cur[ed.first]++] = ed.second;
    return true;
}

static inline HybridRunStats run_sweep_csr_1t_with_arena(const std::vector<GroupData>& groups,
                                                         double timeout_sec,
                                                         std::vector<__int128>& out_c4,
                                                         std::vector<TropVal>& out_trop,
                                                         bool& timed_out,
                                                         ScratchArena& arena,
                                                         bool* out_edge_cap_abort = nullptr) {
    HybridRunStats st;
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    const size_t out_mem = vec_bytes(out_c4) + vec_bytes(out_trop);
    st.peak_aux_bytes = out_mem + arena.current_bytes();
    timed_out = false;
    bool local_edge_cap = false;
    if (out_edge_cap_abort) *out_edge_cap_abort = false;
    const auto dl = std::chrono::steady_clock::now() + std::chrono::milliseconds((int64_t)(timeout_sec * 1000.0));
    std::array<std::vector<IvClass>, 4> cls_storage;
    std::vector<__int128> wedge_cnt;
    std::vector<TropVal> wedge_max;
    std::vector<int32_t> touched;

    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        if (std::chrono::steady_clock::now() > dl) { timed_out = true; break; }
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;

        size_t bm = out_mem;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            bm += vec_bytes(cls_storage[r]);
        }
        std::array<Span<const IvClass>, 4> sp = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        auto slices = gapsplit_slices_cls(sp);
        bm += vec_bytes(slices);
        const size_t arena_mem = arena.current_bytes();
        size_t ws_mem = vec_bytes(wedge_cnt) + vec_bytes(wedge_max) + vec_bytes(touched);
        if (bm + arena_mem + ws_mem > st.peak_aux_bytes) st.peak_aux_bytes = bm + arena_mem + ws_mem;

        for (const auto& sl : slices) {
            auto isl = slice_view(sl, sp);
            int rot = 0;
            for (int r = 1; r < 4; ++r) if (isl[r].size() < isl[rot].size()) rot = r;
            const auto R0 = isl[rot], R1 = isl[(rot + 1) & 3], R2 = isl[(rot + 2) & 3], R3 = isl[(rot + 3) & 3];

            BipartiteCSR csr01, csr12, csr03, csr32;
            size_t slice_edges = 0;
            ws_mem = vec_bytes(wedge_cnt) + vec_bytes(wedge_max) + vec_bytes(touched);
            size_t b0 = bm + arena_mem + ws_mem;
            if (!build_bipartite_csr_sweep(R0, R1, csr01, dl, slice_edges, local_edge_cap, b0, &st.peak_aux_bytes) ||
                !build_bipartite_csr_sweep(R1, R2, csr12, dl, slice_edges, local_edge_cap, b0 + csr01.mem_bytes(), &st.peak_aux_bytes) ||
                !build_bipartite_csr_sweep(R0, R3, csr03, dl, slice_edges, local_edge_cap, b0 + csr01.mem_bytes() + csr12.mem_bytes(), &st.peak_aux_bytes) ||
                !build_bipartite_csr_sweep(R3, R2, csr32, dl, slice_edges, local_edge_cap, b0 + csr01.mem_bytes() + csr12.mem_bytes() + csr03.mem_bytes(), &st.peak_aux_bytes)) {
                if (!local_edge_cap) timed_out = true;
                break;
            }
            size_t csr_total = csr01.mem_bytes() + csr12.mem_bytes() + csr03.mem_bytes() + csr32.mem_bytes();
            if (wedge_cnt.size() < R2.size()) {
                wedge_cnt.assign(R2.size(), 0);
                wedge_max.assign(R2.size(), TropVal{false, 0});
            }
            size_t base_loop = bm + arena_mem + csr_total + vec_bytes(wedge_cnt) + vec_bytes(wedge_max);
            size_t last_touched_bytes = vec_bytes(touched);
            if (base_loop + last_touched_bytes > st.peak_aux_bytes) {
                st.peak_aux_bytes = base_loop + last_touched_bytes;
            }

            __int128 gcnt = 0;
            TropVal128 gtrop128{false, 0};
            for (size_t ia = 0; ia < R0.size(); ++ia) {
                if ((ia & 255u) == 0u && std::chrono::steady_clock::now() > dl) { timed_out = true; break; }
                const auto& a = R0[ia];
                uint32_t b_lo = csr01.off[ia], b_hi = csr01.off[ia + 1];
                uint32_t d_lo = csr03.off[ia], d_hi = csr03.off[ia + 1];
                if (b_lo == b_hi || d_lo == d_hi) continue;
                touched.clear();
                for (uint32_t bp = b_lo; bp < b_hi; ++bp) {
                    int32_t ib = csr01.nbr[bp];
                    const auto& b = R1[ib];
                    for (uint32_t cp = csr12.off[ib]; cp < csr12.off[ib + 1]; ++cp) {
                        int32_t ic = csr12.nbr[cp];
                        if (wedge_cnt[ic] == 0) touched.push_back(ic);
                        wedge_cnt[ic] += (__int128)b.mult;
                        if (!wedge_max[ic].ok || b.max_w > wedge_max[ic].val) {
                            wedge_max[ic] = TropVal{true, b.max_w};
                        }
                    }
                }
                size_t tb = vec_bytes(touched);
                if (tb > last_touched_bytes) {
                    last_touched_bytes = tb;
                    if (base_loop + tb > st.peak_aux_bytes) st.peak_aux_bytes = base_loop + tb;
                }
                if (!touched.empty()) {
                    for (uint32_t dp = d_lo; dp < d_hi; ++dp) {
                        int32_t id = csr03.nbr[dp];
                        const auto& d = R3[id];
                        for (uint32_t cp = csr32.off[id]; cp < csr32.off[id + 1]; ++cp) {
                            int32_t ic = csr32.nbr[cp];
                            if (wedge_cnt[ic] == 0) continue;
                            const auto& c = R2[ic];
                            gcnt += (__int128)a.mult * (__int128)c.mult * (__int128)d.mult * wedge_cnt[ic];
                            __int128 wsum = (__int128)a.max_w + (__int128)c.max_w + (__int128)d.max_w + (__int128)wedge_max[ic].val;
                            gtrop128 = tv128_max(gtrop128, TropVal128{true, wsum});
                        }
                    }
                    for (int32_t ic : touched) {
                        wedge_cnt[ic] = 0;
                        wedge_max[ic] = TropVal{false, 0};
                    }
                }
            }
            if (timed_out || local_edge_cap) break;
            out_c4[gi] += gcnt;
            out_trop[gi] = tv_max(out_trop[gi], tv_to_i64(gtrop128));
        }
        if (timed_out || local_edge_cap) break;
    }
    if (out_edge_cap_abort) *out_edge_cap_abort = local_edge_cap;
    st.edge_cap_abort = local_edge_cap;
    st.wall_ms = wall_ms() - w0;
    return st;
}

static inline HybridRunStats run_sweep_csr_1t(const std::vector<GroupData>& groups,
                                              double timeout_sec,
                                              std::vector<__int128>& out_c4,
                                              std::vector<TropVal>& out_trop,
                                              bool& timed_out,
                                              bool* out_edge_cap_abort = nullptr) {
    ScratchArena arena;
    return run_sweep_csr_1t_with_arena(groups, timeout_sec, out_c4, out_trop, timed_out, arena, out_edge_cap_abort);
}

// ============================================================================
// Gap-Split + Consolidation Accelerated Exact Argmax Witness Traceback
// Consolidated classes preserve exact (s, e) so (s, e, max_w) maps 1:1 to raw Iv!
// ============================================================================
static inline Witness extract_trop_witness_gs(int grp_id, const std::array<std::vector<Iv>, 4>& Rs) {
    Witness best;
    if (Rs[0].empty() || Rs[1].empty() || Rs[2].empty() || Rs[3].empty()) return best;
    ScratchArena arena;
    std::array<std::vector<IvClass>, 4> cls;
    for (int r = 0; r < 4; ++r) consolidate_by_s_into(Span<const Iv>(Rs[r]), cls[r], arena, false);
    std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
    auto slices = gapsplit_slices_cls(sp);

    TropVal best_tv{false, 0};
    std::array<IvClass, 4> best_cls;
    for (const auto& sl : slices) {
        auto isl = slice_view(sl, sp);
        std::array<std::vector<Iv>, 4> rep_ivs;
        for (int r = 0; r < 4; ++r) {
            rep_ivs[r].reserve(isl[r].size());
            for (size_t i = 0; i < isl[r].size(); ++i) {
                rep_ivs[r].push_back(Iv{isl[r][i].s, isl[r][i].e, (int32_t)i, isl[r][i].max_w});
            }
        }
        Witness w = extract_trop_witness(grp_id, rep_ivs);
        if (w.val.ok && (!best_tv.ok || w.val.val > best_tv.val)) {
            best_tv = w.val;
            for (int r = 0; r < 4; ++r) {
                best_cls[r] = isl[r][w.x[r].id];
            }
        }
    }
    if (!best_tv.ok) return best;

    best.grp = grp_id;
    best.val = best_tv;
    for (int r = 0; r < 4; ++r) {
        bool found = false;
        for (const auto& x : Rs[r]) {
            if (x.s == best_cls[r].s && x.e == best_cls[r].e && x.w == best_cls[r].max_w) {
                best.x[r] = x;
                found = true;
                break;
            }
        }
        if (!found) throw std::runtime_error("extract_trop_witness_gs failed to map consolidated class back to raw Iv");
    }
    int32_t mxs = std::max({best.x[0].s, best.x[1].s, best.x[2].s, best.x[3].s});
    int32_t mne = std::min({best.x[0].e, best.x[1].e, best.x[2].e, best.x[3].e});
    best.is_non_helly = !(mxs < mne);
    return best;
}

// Naive Group-Only Multi-Thread Sweep (NO snapshot splitting of giant single islands)
// Isolates the marginal multi-core speedup contributed by Snapshot-Seeded Parallel Sweep!
static inline double run_naive_group_only_mt(const std::vector<GroupData>& groups, bool pure_mode,
                                             const CostModelParams& params, int n_threads,
                                             std::vector<__int128>& out_c4,
                                             std::vector<TropVal>& out_trop) {
    if (n_threads <= 1) {
        bool to = false;
        auto st = run_engine_1t(groups, pure_mode ? ENG_PURE_V3 : ENG_HYBRID_V3, params, 3600.0, out_c4, out_trop, to);
        return st.wall_ms;
    }
    double w0 = wall_ms();
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});

    std::vector<int> active_gis;
    active_gis.reserve(groups.size());
    size_t total_active_rows = 0;
    int32_t max_grp_rows = 0;
    for (int gi = 0; gi < (int)groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        active_gis.push_back(gi);
        total_active_rows += (size_t)g.total_n;
        if (g.total_n > max_grp_rows) max_grp_rows = g.total_n;
    }
    if (active_gis.empty()) return wall_ms() - w0;
    if (total_active_rows < 6000 || (active_gis.size() > 64 && max_grp_rows < 128 && total_active_rows < 200000)) {
        bool to = false;
        run_engine_1t(groups, pure_mode ? ENG_PURE_V3 : ENG_HYBRID_V3, params, 3600.0, out_c4, out_trop, to);
        return wall_ms() - w0;
    }
    std::sort(active_gis.begin(), active_gis.end(), [&](int a, int b) {
        return groups[a].total_n > groups[b].total_n;
    });

    std::atomic<size_t> nxt{0};
    const auto far_dl = std::chrono::steady_clock::now() + std::chrono::hours(1);
    int actual_threads = std::min<int>(n_threads, (int)active_gis.size());
    std::mutex exc_mtx;
    std::exception_ptr first_exc = nullptr;

    auto worker = [&]() {
        try {
            ScratchArena arena;
            std::array<std::vector<IvClass>, 4> cls_storage;
            while (true) {
                size_t idx = nxt.fetch_add(1, std::memory_order_relaxed);
                if (idx >= active_gis.size()) break;
                int gi = active_gis[idx];
                const auto& g = groups[gi];
                int32_t n_dist_grp = 0;
                for (int r = 0; r < 4; ++r) {
                    consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
                    n_dist_grp += (int32_t)cls_storage[r].size();
                }
                std::array<Span<const IvClass>, 4> cls_spans = {
                    Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
                    Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
                };
                if (!pure_mode && n_dist_grp < params.n_min) {
                    __int128 c = 0; TropVal t;
                    if (!fs_wedge_prod_cls(cls_spans, far_dl, c, t, arena)) {
                        throw std::runtime_error("Naive MT fs_wedge failed");
                    }
                    out_c4[gi] = c;
                    out_trop[gi] = t;
                    continue;
                }
                auto slices = gapsplit_slices_cls(cls_spans);
                __int128 grp_c = 0;
                TropVal grp_t;
                for (const auto& sl : slices) {
                    auto isl = slice_view(sl, cls_spans);
                    int route = 3;
                    if (!pure_mode) {
                        route = route_island_v3(isl, sl.n_distinct, params, arena);
                    }
                    if (route == 0) {
                        __int128 c = 0; TropVal t;
                        if (!fs_wedge_prod_cls(isl, far_dl, c, t, arena)) {
                            throw std::runtime_error("Naive MT fs_wedge failed");
                        }
                        grp_c += c; grp_t = tv_max(grp_t, t);
                    } else if (route == 1) {
                        __int128 c = 0; TropVal t;
                        if (!opposite_pair_prod_cls(isl, far_dl, c, t, arena)) {
                            throw std::runtime_error("Naive MT opp_raw failed");
                        }
                        grp_c += c; grp_t = tv_max(grp_t, t);
                    } else if (route == 2) {
                        __int128 c = 0; TropVal t;
                        if (opp_rank_prod_cls(isl, far_dl, c, t, arena)) {
                            grp_c += c; grp_t = tv_max(grp_t, t);
                        } else {
                            auto res = c4_pure_island_v3(isl, arena);
                            grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                        }
                    } else {
                        auto res = c4_pure_island_v3(isl, arena);
                        grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                    }
                }
                out_c4[gi] = grp_c;
                out_trop[gi] = grp_t;
            }
        } catch (...) {
            std::lock_guard<std::mutex> lk(exc_mtx);
            if (!first_exc) first_exc = std::current_exception();
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(actual_threads);
    for (int t = 0; t < actual_threads; ++t) pool.emplace_back(worker);
    for (auto& th : pool) th.join();
    if (first_exc) std::rethrow_exception(first_exc);
    return wall_ms() - w0;
}

// ============================================================================
// Five-Semiring Specializations Sharing Identical Consolidate+GapSplit+NRC+Dedup Sweep
//   1. Boolean Existence (1-byte bitmask state; FullSweep & EarlyExit)
//   2. COUNT-only (CountOnlySeg without Tropical weight fields)
//   3. MAX-only Tropical (MaxOnlySegFast int32/int64 + MaxOnlySegMask fallback)
//   4. Single-Pass Product (COUNT, MAX) (ENG_PURE_V3)
//   5. delta-Tolerance C4 via Potential-Balanced O(N) Interval Padding
// ============================================================================
enum : uint8_t { BM_C = 1, BM_B = 2, BM_D = 4, BM_CB = 8, BM_CD = 16, BM_CBD = 32 };

template <typename NodeT>
static inline NodeT* typed_seg_init(int n, int& sz, std::vector<NodeT>& buf) {
    sz = 1;
    while (sz < std::max(1, n)) sz <<= 1;
    buf.assign((size_t)(2 * sz), NodeT{});
    return buf.data();
}

struct BoolSeg {
    using Node = uint8_t;
    int sz = 1;
    uint8_t* tr = nullptr;

    void init(int n, std::vector<uint8_t>& buf) {
        tr = typed_seg_init<uint8_t>(n, sz, buf);
    }

    inline void update_leaf(int u) {
        uint8_t b = tr[u] & (BM_C | BM_B | BM_D);
        if ((b & (BM_C | BM_B)) == (BM_C | BM_B)) b |= BM_CB;
        if ((b & (BM_C | BM_D)) == (BM_C | BM_D)) b |= BM_CD;
        if ((b & (BM_C | BM_B | BM_D)) == (BM_C | BM_B | BM_D)) b |= BM_CBD;
        tr[u] = b;
    }

    inline void pull(int u) {
        uint8_t l = tr[u << 1], r = tr[u << 1 | 1];
        uint8_t p = (l | r) & (BM_C | BM_B | BM_D);
        if ((l & BM_CB) || (r & BM_CB) || ((l & BM_C) && (r & BM_B))) p |= BM_CB;
        if ((l & BM_CD) || (r & BM_CD) || ((l & BM_C) && (r & BM_D))) p |= BM_CD;
        if ((l & BM_CBD) || (r & BM_CBD) || ((l & BM_CB) && (r & BM_D))
            || ((l & BM_CD) && (r & BM_B)) || ((l & BM_C) && (r & BM_B) && (r & BM_D))) {
            p |= BM_CBD;
        }
        tr[u] = p;
    }

    inline void add_c(int pos) {
        int u = pos + sz;
        tr[u] |= BM_C;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, bool ok) {
        int u = pos + sz;
        if (ok) tr[u] |= BM_B; else tr[u] &= (uint8_t)~BM_B;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, bool ok) {
        int u = pos + sz;
        if (ok) tr[u] |= BM_D; else tr[u] &= (uint8_t)~BM_D;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

template <typename CountSubT, typename CountResT>
struct alignas(alignof(CountResT)) CountOnlyNode {
    CountResT cbd = 0;
    CountSubT c = 0, b = 0, d = 0, cb = 0, cd = 0;
};

template <typename CountSubT, typename CountResT>
struct CountOnlySeg {
    using Node = CountOnlyNode<CountSubT, CountResT>;
    int sz = 1;
    Node* tr = nullptr;

    void init(int n, std::vector<Node>& buf) {
        tr = typed_seg_init<Node>(n, sz, buf);
    }

    inline void update_leaf(int u) {
        Node& nd = tr[u];
        nd.cb = (CountSubT)nd.c * (CountSubT)nd.b;
        nd.cd = (CountSubT)nd.c * (CountSubT)nd.d;
        nd.cbd = (CountResT)nd.cb * (CountResT)nd.d;
    }

    inline void pull(int u) {
        const Node& L = tr[u << 1];
        const Node& R = tr[u << 1 | 1];
        Node& P = tr[u];
        P.c = (CountSubT)(L.c + R.c);
        P.b = (CountSubT)(L.b + R.b);
        P.d = (CountSubT)(L.d + R.d);
        P.cb = (CountSubT)(L.cb + R.cb + (CountSubT)(L.c * R.b));
        P.cd = (CountSubT)(L.cd + R.cd + (CountSubT)(L.c * R.d));
        P.cbd = (CountResT)(L.cbd + R.cbd
              + (CountResT)L.cb * (CountResT)R.d
              + (CountResT)L.cd * (CountResT)R.b
              + (CountResT)L.c * (CountResT)R.b * (CountResT)R.d);
    }

    inline void add_c(int pos, uint64_t mult) {
        int u = pos + sz;
        tr[u].c = (CountSubT)(tr[u].c + (CountSubT)mult);
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, uint64_t mult) {
        int u = pos + sz;
        tr[u].b = (CountSubT)mult;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, uint64_t mult) {
        int u = pos + sz;
        tr[u].d = (CountSubT)mult;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

template <typename WeightT>
struct MaxOnlyNodeFast {
    using Traits = SafeWeightTraits<WeightT>;
    WeightT tc = Traits::NEG_INF, tb = Traits::NEG_INF, td = Traits::NEG_INF;
    WeightT tcb = Traits::NEG_INF, tcd = Traits::NEG_INF, tcbd = Traits::NEG_INF;
};

template <typename WeightT>
struct MaxOnlySegFast {
    using Traits = SafeWeightTraits<WeightT>;
    using Node = MaxOnlyNodeFast<WeightT>;
    static constexpr WeightT NEG_INF   = Traits::NEG_INF;
    static constexpr WeightT VALID_CBD = Traits::VALID_CBD;
    int sz = 1;
    Node* tr = nullptr;

    void init(int n, std::vector<Node>& buf) {
        tr = typed_seg_init<Node>(n, sz, buf);
    }

    inline void update_leaf(int u) {
        Node& nd = tr[u];
        nd.tcb = (WeightT)(nd.tc + nd.tb);
        nd.tcd = (WeightT)(nd.tc + nd.td);
        nd.tcbd = (WeightT)(nd.tc + nd.tb + nd.td);
    }

    inline void pull(int u) {
        const Node& L = tr[u << 1];
        const Node& R = tr[u << 1 | 1];
        Node& P = tr[u];
        P.tc = (L.tc >= R.tc) ? L.tc : R.tc;
        P.tb = (L.tb >= R.tb) ? L.tb : R.tb;
        P.td = (L.td >= R.td) ? L.td : R.td;
        WeightT cb1 = (L.tcb >= R.tcb) ? L.tcb : R.tcb;
        WeightT cb2 = (WeightT)(L.tc + R.tb);
        P.tcb = (cb1 >= cb2) ? cb1 : cb2;
        WeightT cd1 = (L.tcd >= R.tcd) ? L.tcd : R.tcd;
        WeightT cd2 = (WeightT)(L.tc + R.td);
        P.tcd = (cd1 >= cd2) ? cd1 : cd2;
        WeightT s0 = (L.tcbd >= R.tcbd) ? L.tcbd : R.tcbd;
        WeightT s1 = (WeightT)(L.tcb + R.td);
        WeightT s2 = (WeightT)(L.tcd + R.tb);
        WeightT s3 = (WeightT)(L.tc + R.tb + R.td);
        WeightT m01 = (s0 >= s1) ? s0 : s1;
        WeightT m23 = (s2 >= s3) ? s2 : s3;
        P.tcbd = (m01 >= m23) ? m01 : m23;
    }

    inline void add_c(int pos, int64_t mw) {
        int u = pos + sz;
        WeightT w = (WeightT)mw;
        if (w > tr[u].tc) tr[u].tc = w;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, bool ok, int64_t mw) {
        int u = pos + sz;
        tr[u].tb = ok ? (WeightT)mw : NEG_INF;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, bool ok, int64_t mw) {
        int u = pos + sz;
        tr[u].td = ok ? (WeightT)mw : NEG_INF;
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

struct alignas(16) MaxOnlyNodeMask {
    __int128 tc = 0, tb = 0, td = 0, tcb = 0, tcd = 0, tcbd = 0;
    uint8_t tm = 0;
};

struct MaxOnlySegMask {
    using Node = MaxOnlyNodeMask;
    int sz = 1;
    MaxOnlyNodeMask* tr = nullptr;

    void init(int n, std::vector<MaxOnlyNodeMask>& buf) {
        tr = typed_seg_init<MaxOnlyNodeMask>(n, sz, buf);
    }

    static inline void relax(uint8_t& pm, uint8_t bit, __int128& dst, __int128 cand) {
        if (!(pm & bit) || cand > dst) { dst = cand; pm |= bit; }
    }

    inline void update_leaf(int u) {
        auto& nd = tr[u];
        nd.tm &= (uint8_t)(TM_C | TM_B | TM_D);
        if ((nd.tm & (TM_C | TM_B)) == (TM_C | TM_B)) { nd.tcb = nd.tc + nd.tb; nd.tm |= TM_CB; }
        if ((nd.tm & (TM_C | TM_D)) == (TM_C | TM_D)) { nd.tcd = nd.tc + nd.td; nd.tm |= TM_CD; }
        if ((nd.tm & (TM_C | TM_B | TM_D)) == (TM_C | TM_B | TM_D)) { nd.tcbd = nd.tc + nd.tb + nd.td; nd.tm |= TM_CBD; }
    }

    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        uint8_t lm = L.tm, rm = R.tm, pm = 0;
        if (lm & TM_C) { P.tc = L.tc; pm |= TM_C; }
        if (rm & TM_C) relax(pm, TM_C, P.tc, R.tc);
        if (lm & TM_B) { P.tb = L.tb; pm |= TM_B; }
        if (rm & TM_B) relax(pm, TM_B, P.tb, R.tb);
        if (lm & TM_D) { P.td = L.td; pm |= TM_D; }
        if (rm & TM_D) relax(pm, TM_D, P.td, R.td);
        if (lm & TM_CB) { P.tcb = L.tcb; pm |= TM_CB; }
        if (rm & TM_CB) relax(pm, TM_CB, P.tcb, R.tcb);
        if ((lm & TM_C) && (rm & TM_B)) relax(pm, TM_CB, P.tcb, L.tc + R.tb);
        if (lm & TM_CD) { P.tcd = L.tcd; pm |= TM_CD; }
        if (rm & TM_CD) relax(pm, TM_CD, P.tcd, R.tcd);
        if ((lm & TM_C) && (rm & TM_D)) relax(pm, TM_CD, P.tcd, L.tc + R.td);
        if (lm & TM_CBD) { P.tcbd = L.tcbd; pm |= TM_CBD; }
        if (rm & TM_CBD) relax(pm, TM_CBD, P.tcbd, R.tcbd);
        if ((lm & TM_CB) && (rm & TM_D)) relax(pm, TM_CBD, P.tcbd, L.tcb + R.td);
        if ((lm & TM_CD) && (rm & TM_B)) relax(pm, TM_CBD, P.tcbd, L.tcd + R.tb);
        if ((lm & TM_C) && (rm & TM_B) && (rm & TM_D)) relax(pm, TM_CBD, P.tcbd, L.tc + R.tb + R.td);
        P.tm = pm;
    }

    inline void add_c(int pos, int64_t mw) {
        int u = pos + sz;
        relax(tr[u].tm, TM_C, tr[u].tc, (__int128)mw);
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, bool ok, int64_t mw) {
        int u = pos + sz;
        if (ok) { tr[u].tb = (__int128)mw; tr[u].tm |= TM_B; }
        else { tr[u].tm &= (uint8_t)~TM_B; }
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, bool ok, int64_t mw) {
        int u = pos + sz;
        if (ok) { tr[u].td = (__int128)mw; tr[u].tm |= TM_D; }
        else { tr[u].tm &= (uint8_t)~TM_D; }
        update_leaf(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

struct AddonSegArena {
    std::vector<uint8_t> bool_buf;
    std::vector<CountOnlyNode<uint32_t, uint64_t>> cnt32_64;
    std::vector<CountOnlyNode<uint64_t, uint64_t>> cnt64_64;
    std::vector<CountOnlyNode<uint64_t, __int128>> cnt64_128;
    std::vector<MaxOnlyNodeFast<int32_t>> max_f32;
    std::vector<MaxOnlyNodeFast<int64_t>> max_f64;
    std::vector<MaxOnlyNodeMask> max_mask;

    template <typename T>
    inline std::vector<T>& vec_for() {
        if constexpr (std::is_same_v<T, uint8_t>) return bool_buf;
        else if constexpr (std::is_same_v<T, CountOnlyNode<uint32_t, uint64_t>>) return cnt32_64;
        else if constexpr (std::is_same_v<T, CountOnlyNode<uint64_t, uint64_t>>) return cnt64_64;
        else if constexpr (std::is_same_v<T, CountOnlyNode<uint64_t, __int128>>) return cnt64_128;
        else if constexpr (std::is_same_v<T, MaxOnlyNodeFast<int32_t>>) return max_f32;
        else if constexpr (std::is_same_v<T, MaxOnlyNodeFast<int64_t>>) return max_f64;
        else {
            static_assert(std::is_same_v<T, MaxOnlyNodeMask>, "Unsupported segment node type");
            return max_mask;
        }
    }

    size_t cap_bytes() const {
        auto vb = [](const auto& v) -> size_t {
            using Elem = typename std::decay_t<decltype(v)>::value_type;
            return v.capacity() * sizeof(Elem);
        };
        return vb(bool_buf) + vb(cnt32_64) + vb(cnt64_64) + vb(cnt64_128)
             + vb(max_f32) + vb(max_f64) + vb(max_mask);
    }
};

static inline bool run_bool_rotation(const std::vector<ProdEv>& evs, int n_leaves,
                                     bool early_exit, AddonSegArena& seg_arena) {
    BoolSeg st;
    st.init(n_leaves, seg_arena.vec_for<BoolSeg::Node>());
    bool hit = false;
    for (const auto& ev : evs) {
        uint32_t kind = ev.meta & 0xFu;
        uint32_t pos = ev.meta >> 8;
        if (kind == 0u) st.add_c((int)pos);
        else if (kind == 1u) st.set_b((int)pos, true);
        else if (kind == 2u) st.set_b((int)pos, false);
        else if (kind == 3u) st.set_d((int)pos, true);
        else if (kind == 4u) st.set_d((int)pos, false);
        else if (ev.mult > 0 && (st.tr[1] & BM_CBD)) {
            hit = true;
            if (early_exit) return true;
        }
    }
    return hit;
}

template <typename SegT>
static inline __int128 run_count_only_sweep(int n_leaves, const std::vector<ProdEv>& evs, AddonSegArena& seg_arena) {
    SegT st;
    st.init(n_leaves, seg_arena.vec_for<typename SegT::Node>());
    __int128 cnt = 0;
    for (const auto& ev : evs) {
        uint32_t kind = ev.meta & 0xFu;
        uint32_t pos = ev.meta >> 8;
        if (kind == 0u) st.add_c((int)pos, (uint64_t)ev.mult);
        else if (kind == 1u) st.set_b((int)pos, (uint64_t)ev.mult);
        else if (kind == 2u) st.set_b((int)pos, 0);
        else if (kind == 3u) st.set_d((int)pos, (uint64_t)ev.mult);
        else if (kind == 4u) st.set_d((int)pos, 0);
        else cnt += (__int128)ev.mult * (__int128)st.tr[1].cbd;
    }
    return cnt;
}

template <typename SegT>
static inline TropVal run_max_only_sweep(int n_leaves, const std::vector<ProdEv>& evs, AddonSegArena& seg_arena) {
    SegT st;
    st.init(n_leaves, seg_arena.vec_for<typename SegT::Node>());
    TropVal best{false, 0};
    for (const auto& ev : evs) {
        uint32_t kind = ev.meta & 0xFu;
        uint32_t pos = ev.meta >> 8;
        if (kind == 0u) st.add_c((int)pos, ev.mw);
        else if (kind == 1u) st.set_b((int)pos, true, ev.mw);
        else if (kind == 2u) st.set_b((int)pos, false, 0);
        else if (kind == 3u) st.set_d((int)pos, true, ev.mw);
        else if (kind == 4u) st.set_d((int)pos, false, 0);
        else {
            if constexpr (!std::is_same_v<SegT, MaxOnlySegMask>) {
                if (st.tr[1].tcbd >= SegT::VALID_CBD) {
                    int64_t cand = clamp_i64((__int128)ev.mw + (__int128)st.tr[1].tcbd);
                    if (!best.ok || cand > best.val) { best.ok = true; best.val = cand; }
                }
            } else {
                if (st.tr[1].tm & TM_CBD) {
                    int64_t cand = clamp_i64((__int128)ev.mw + st.tr[1].tcbd);
                    if (!best.ok || cand > best.val) { best.ok = true; best.val = cand; }
                }
            }
        }
    }
    return best;
}

struct SemiringRunStats {
    double wall_ms = 0.0;
    size_t peak_aux_bytes = 0;
};

static inline SemiringRunStats run_pure_no_nrc_1t(const std::vector<GroupData>& groups,
                                                  std::vector<__int128>& out_c4,
                                                  std::vector<TropVal>& out_trop) {
    SemiringRunStats st;
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    const size_t out_mem = vec_bytes(out_c4) + vec_bytes(out_trop);
    st.peak_aux_bytes = out_mem;
    ScratchArena arena;
    std::array<std::vector<IvClass>, 4> cls_storage;

    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        size_t bm_cls = out_mem;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            bm_cls += vec_bytes(cls_storage[r]);
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        auto slices = gapsplit_slices_cls(cls_spans);
        size_t bm_sl = bm_cls + vec_bytes(slices);
        arena.update_peak(bm_sl, &st.peak_aux_bytes);
        for (const auto& sl : slices) {
            auto res = c4_prod_cls_raw(slice_view(sl, cls_spans), arena, bm_sl, &st.peak_aux_bytes);
            out_c4[gi] += res.count;
            out_trop[gi] = tv_max(out_trop[gi], res.trop);
        }
    }
    st.wall_ms = wall_ms() - w0;
    return st;
}

static inline SemiringRunStats run_boolean_1t(const std::vector<GroupData>& groups, bool early_exit,
                                              std::vector<uint8_t>& out_has) {
    SemiringRunStats st;
    out_has.assign(groups.size(), 0);
    const size_t out_mem = vec_bytes(out_has);
    st.peak_aux_bytes = out_mem;
    ScratchArena arena;
    AddonSegArena seg_arena;
    std::array<std::vector<IvClass>, 4> cls_storage;
    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        size_t bm_cls = out_mem;
        int32_t n_dist_grp = 0;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            bm_cls += vec_bytes(cls_storage[r]);
            n_dist_grp += (int32_t)cls_storage[r].size();
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        auto slices = gapsplit_slices_cls(cls_spans);
        size_t bm_sl = bm_cls + vec_bytes(slices);
        arena.update_peak(bm_sl + seg_arena.cap_bytes(), &st.peak_aux_bytes);

        auto eval_isl = [&](const std::array<Span<const IvClass>, 4>& comp, size_t bm) -> bool {
            for (int rot = 0; rot < 4; ++rot) {
                int a = rot, b = (rot + 1) & 3, c = (rot + 2) & 3, d = (rot + 3) & 3;
                int nl = 0; bool uf = false, uw32 = false, uu32 = false, uu64 = false;
                if (!prepare_c4_rotation(comp[a], comp[b], comp[c], comp[d], a, b, c, d,
                                         arena, nl, uf, uw32, uu32, uu64, arena.evs)) {
                    continue;
                }
                bool hit = run_bool_rotation(arena.evs, nl, early_exit, seg_arena);
                arena.update_peak(bm + seg_arena.cap_bytes(), &st.peak_aux_bytes);
                if (hit) {
                    if (early_exit) return true;
                    out_has[gi] = 1;
                }
            }
            return out_has[gi] != 0;
        };

        bool grp_hit = false;
        if (slices.size() == 1 && n_dist_grp >= 4096) {
            std::array<Span<const IvClass>, 4> comp;
            if (nrc_compress_c4(slice_view(slices[0], cls_spans), comp, arena)) {
                arena.update_peak(bm_sl + seg_arena.cap_bytes(), &st.peak_aux_bytes);
                for (int r = 0; r < 4; ++r) std::vector<IvClass>().swap(cls_storage[r]);
                grp_hit = eval_isl(comp, out_mem + vec_bytes(slices));
            }
        } else {
            for (const auto& sl : slices) {
                std::array<Span<const IvClass>, 4> comp;
                if (!nrc_compress_c4(slice_view(sl, cls_spans), comp, arena)) continue;
                if (eval_isl(comp, bm_sl)) {
                    grp_hit = true;
                    if (early_exit) break;
                }
            }
        }
        out_has[gi] = grp_hit ? 1 : 0;
    }
    st.wall_ms = wall_ms() - w0;
    return st;
}

static inline SemiringRunStats run_count_only_1t(const std::vector<GroupData>& groups, std::vector<__int128>& out_cnt) {
    SemiringRunStats st;
    out_cnt.assign(groups.size(), 0);
    const size_t out_mem = vec_bytes(out_cnt);
    st.peak_aux_bytes = out_mem;
    ScratchArena arena;
    AddonSegArena seg_arena;
    std::array<std::vector<IvClass>, 4> cls_storage;
    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        size_t bm_cls = out_mem;
        int32_t n_dist_grp = 0;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            bm_cls += vec_bytes(cls_storage[r]);
            n_dist_grp += (int32_t)cls_storage[r].size();
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        auto slices = gapsplit_slices_cls(cls_spans);
        size_t bm_sl = bm_cls + vec_bytes(slices);
        arena.update_peak(bm_sl + seg_arena.cap_bytes(), &st.peak_aux_bytes);

        auto eval_isl = [&](const std::array<Span<const IvClass>, 4>& comp, size_t bm) {
            for (int rot = 0; rot < 4; ++rot) {
                int a = rot, b = (rot + 1) & 3, c = (rot + 2) & 3, d = (rot + 3) & 3;
                int nl = 0; bool uf = false, uw32 = false, uu32 = false, uu64 = false;
                if (!prepare_c4_rotation(comp[a], comp[b], comp[c], comp[d], a, b, c, d,
                                         arena, nl, uf, uw32, uu32, uu64, arena.evs)) {
                    continue;
                }
                if (uu32 && uu64) out_cnt[gi] += run_count_only_sweep<CountOnlySeg<uint32_t, uint64_t>>(nl, arena.evs, seg_arena);
                else if (uu64) out_cnt[gi] += run_count_only_sweep<CountOnlySeg<uint64_t, uint64_t>>(nl, arena.evs, seg_arena);
                else out_cnt[gi] += run_count_only_sweep<CountOnlySeg<uint64_t, __int128>>(nl, arena.evs, seg_arena);
                arena.update_peak(bm + seg_arena.cap_bytes(), &st.peak_aux_bytes);
            }
        };

        if (slices.size() == 1 && n_dist_grp >= 4096) {
            std::array<Span<const IvClass>, 4> comp;
            if (nrc_compress_c4(slice_view(slices[0], cls_spans), comp, arena)) {
                arena.update_peak(bm_sl + seg_arena.cap_bytes(), &st.peak_aux_bytes);
                for (int r = 0; r < 4; ++r) std::vector<IvClass>().swap(cls_storage[r]);
                eval_isl(comp, out_mem + vec_bytes(slices));
            }
        } else {
            for (const auto& sl : slices) {
                std::array<Span<const IvClass>, 4> comp;
                if (!nrc_compress_c4(slice_view(sl, cls_spans), comp, arena)) continue;
                eval_isl(comp, bm_sl);
            }
        }
    }
    st.wall_ms = wall_ms() - w0;
    return st;
}

static inline SemiringRunStats run_max_only_1t(const std::vector<GroupData>& groups, std::vector<TropVal>& out_trop) {
    SemiringRunStats st;
    out_trop.assign(groups.size(), TropVal{false, 0});
    const size_t out_mem = vec_bytes(out_trop);
    st.peak_aux_bytes = out_mem;
    ScratchArena arena;
    AddonSegArena seg_arena;
    std::array<std::vector<IvClass>, 4> cls_storage;
    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        size_t bm_cls = out_mem;
        int32_t n_dist_grp = 0;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            bm_cls += vec_bytes(cls_storage[r]);
            n_dist_grp += (int32_t)cls_storage[r].size();
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        auto slices = gapsplit_slices_cls(cls_spans);
        size_t bm_sl = bm_cls + vec_bytes(slices);
        arena.update_peak(bm_sl + seg_arena.cap_bytes(), &st.peak_aux_bytes);

        auto eval_isl = [&](const std::array<Span<const IvClass>, 4>& comp, size_t bm) {
            for (int rot = 0; rot < 4; ++rot) {
                int a = rot, b = (rot + 1) & 3, c = (rot + 2) & 3, d = (rot + 3) & 3;
                int nl = 0; bool uf = false, uw32 = false, uu32 = false, uu64 = false;
                if (!prepare_c4_rotation(comp[a], comp[b], comp[c], comp[d], a, b, c, d,
                                         arena, nl, uf, uw32, uu32, uu64, arena.evs)) {
                    continue;
                }
                TropVal tv;
                if (!uf) tv = run_max_only_sweep<MaxOnlySegMask>(nl, arena.evs, seg_arena);
                else if (uw32) tv = run_max_only_sweep<MaxOnlySegFast<int32_t>>(nl, arena.evs, seg_arena);
                else tv = run_max_only_sweep<MaxOnlySegFast<int64_t>>(nl, arena.evs, seg_arena);
                arena.update_peak(bm + seg_arena.cap_bytes(), &st.peak_aux_bytes);
                out_trop[gi] = tv_max(out_trop[gi], tv);
            }
        };

        if (slices.size() == 1 && n_dist_grp >= 4096) {
            std::array<Span<const IvClass>, 4> comp;
            if (nrc_compress_c4(slice_view(slices[0], cls_spans), comp, arena)) {
                arena.update_peak(bm_sl + seg_arena.cap_bytes(), &st.peak_aux_bytes);
                for (int r = 0; r < 4; ++r) std::vector<IvClass>().swap(cls_storage[r]);
                eval_isl(comp, out_mem + vec_bytes(slices));
            }
        } else {
            for (const auto& sl : slices) {
                std::array<Span<const IvClass>, 4> comp;
                if (!nrc_compress_c4(slice_view(sl, cls_spans), comp, arena)) continue;
                eval_isl(comp, bm_sl);
            }
        }
    }
    st.wall_ms = wall_ms() - w0;
    return st;
}

// ============================================================================
// Potential-Balanced delta-Tolerance C4 (O(N) Padding Reduction, Exact Semiring)
// Symmetric delta >= 0 (if odd, pads via 2x scaled coordinates to keep exact integers!)
// ============================================================================
static inline std::vector<GroupData> pad_groups_for_delta(const std::vector<GroupData>& groups, int32_t delta) {
    if (delta <= 0) return groups;
    const int64_t scale = (delta & 1) ? 2LL : 1LL;
    const int64_t alpha = ((int64_t)delta * scale) / 2LL;
    std::vector<GroupData> out(groups.size());
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        out[gi].grp_id = groups[gi].grp_id;
        out[gi].total_n = groups[gi].total_n;
        int64_t md = 0;
        for (int r = 0; r < 4; ++r) {
            out[gi].r4[r].reserve(groups[gi].r4[r].size());
            for (const auto& x : groups[gi].r4[r]) {
                int64_t ns = (int64_t)x.s * scale - alpha;
                int64_t ne = (int64_t)x.e * scale + alpha;
                if (ns < (int64_t)std::numeric_limits<int32_t>::min() + 4 ||
                    ne > (int64_t)std::numeric_limits<int32_t>::max() - 4) {
                    throw std::overflow_error("pad_groups_for_delta overflowed int32 coordinate range");
                }
                int64_t d = ne - ns;
                if (d > md) md = d;
                out[gi].r4[r].push_back(Iv{(int32_t)ns, (int32_t)ne, x.id, x.w});
            }
        }
        out[gi].max_dur = md;
    }
    return out;
}

// ============================================================================
// Block-Cut Tree C4+K3 O(N log N) Exact Counter
// Edges: C4 = {(0,1),(0,2),(1,3),(2,3)} + K3 = {(0,4),(0,5),(4,5)}
// Cut vertex = role 0; marginalized in O(N log N) using consolidated IvClass!
// ============================================================================
static inline std::vector<__int128> k3_marginal_cls_sum(const std::vector<IvClass>& V,
                                                        const std::vector<IvClass>& A,
                                                        const std::vector<IvClass>& B) {
    std::vector<__int128> out(V.size(), 0);
    if (V.empty() || A.empty() || B.empty()) return out;
    std::vector<int32_t> ev_pts(V.size());
    for (size_t i = 0; i < V.size(); ++i) ev_pts[i] = V[i].e;
    auto actA = active_at_points_cls_sum(ev_pts, A, false, true);
    auto actB = active_at_points_cls_sum(ev_pts, B, false, true);
    for (size_t i = 0; i < V.size(); ++i) out[i] += actA[i] * actB[i];

    auto add_side = [&](const std::vector<IvClass>& P, const std::vector<IvClass>& O, bool strict_end) {
        std::vector<int32_t> ep(P.size());
        for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
        auto actO = active_at_points_cls_sum(ep, O, false, strict_end);
        std::vector<int32_t> coords = ep;
        std::sort(coords.begin(), coords.end());
        coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
        StaticRangeSumSeg seg((int)coords.size());
        for (size_t i = 0; i < P.size(); ++i) {
            int pos = (int)(std::lower_bound(coords.begin(), coords.end(), P[i].e) - coords.begin());
            seg.add(pos, (__int128)P[i].mult * actO[i]);
        }
        for (size_t i = 0; i < V.size(); ++i) {
            int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
            int r = (int)(std::lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
            out[i] += seg.query(l, r);
        }
    };
    add_side(A, B, true);
    add_side(B, A, false);
    return out;
}

static inline std::vector<__int128> c4_deg2_marginal_cls_sum(const std::vector<IvClass>& V,
                                                             const std::vector<IvClass>& A,
                                                             const std::vector<IvClass>& B,
                                                             const std::vector<IvClass>& C) {
    std::vector<__int128> out(V.size(), 0);
    if (V.empty() || A.empty() || B.empty() || C.empty()) return out;
    const int rV = 0, rA = 1, rB = 2, rC = 3;

    // 1. p = V (unit per-tuple weight on V classes; caller multiplies by V[i].mult)
    {
        std::vector<__int128> ones(V.size(), 1);
        auto mC = cls_mults(C);
        auto pv = c4_weighted_role_per_a_cls_sum(V, ones, A, B, C, mC, rV, rA, rB, rC, false);
        for (size_t i = 0; i < V.size(); ++i) out[i] += pv[i];
    }

    // 2. p = C (e_C < e_V)
    {
        auto run_case1 = [&](const std::vector<IvClass>& X, const std::vector<IvClass>& Y, bool eq_xy) {
            struct Key { int32_t val; uint8_t kind; size_t idx; };
            std::vector<Key> keys;
            keys.reserve(C.size() + Y.size());
            for (size_t i = 0; i < C.size(); ++i) keys.push_back({C[i].e, 0, i});
            for (size_t i = 0; i < Y.size(); ++i) keys.push_back({Y[i].s, 1, i});
            std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                return x.val != y.val ? x.val < y.val : x.kind < y.kind;
            });
            std::vector<int> posY(Y.size());
            C4CntSeg st((int)keys.size());
            for (int p = 0; p < (int)keys.size(); ++p) {
                if (keys[p].kind == 0) st.add(p, 1, C[keys[p].idx].mult);
                else posY[keys[p].idx] = p;
            }
            struct Ev { int32_t t; int sub, kind; size_t idx; };
            std::vector<Ev> evs;
            evs.reserve(Y.size() + X.size());
            for (size_t i = 0; i < Y.size(); ++i) evs.push_back({Y[i].e, eq_xy ? 8 : 2, 0, i});
            for (size_t i = 0; i < X.size(); ++i) evs.push_back({X[i].e, 5, 1, i});
            std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                return x.t != y.t ? x.t > y.t : x.sub > y.sub;
            });
            std::vector<__int128> gx(X.size(), 0);
            for (const auto& ev : evs) {
                if (ev.kind == 0) st.add(posY[ev.idx], 0, Y[ev.idx].mult);
                else {
                    int32_t sx = X[ev.idx].s, ex = X[ev.idx].e;
                    int l_gt = (int)(std::upper_bound(keys.begin(), keys.end(), sx,
                                                       [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                    int r_lt = (int)(std::lower_bound(keys.begin(), keys.end(), ex,
                                                       [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                    __int128 sub = 0;
                    if (l_gt < r_lt) {
                        sub += st.query(l_gt, r_lt).cb;
                        if (0 < l_gt) sub += st.query(0, l_gt).c * st.query(l_gt, r_lt).b;
                    }
                    gx[ev.idx] = (__int128)X[ev.idx].mult * sub;
                }
            }
            std::vector<int32_t> coords;
            coords.reserve(X.size());
            for (const auto& x : X) coords.push_back(x.e);
            std::sort(coords.begin(), coords.end());
            coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
            StaticRangeSumSeg seg((int)coords.size());
            for (size_t i = 0; i < X.size(); ++i) {
                int p = (int)(std::lower_bound(coords.begin(), coords.end(), X[i].e) - coords.begin());
                seg.add(p, gx[i]);
            }
            for (size_t i = 0; i < V.size(); ++i) {
                int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
                int r = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
                out[i] += seg.query(l, r);
            }
        };
        run_case1(A, B, true);
        run_case1(B, A, false);

        // Case II: e_V < min(e_A, e_B)
        {
            struct NegKey { int64_t val; uint8_t kind; size_t idx; };
            std::vector<NegKey> keys;
            keys.reserve(C.size() + A.size() + B.size());
            for (size_t i = 0; i < C.size(); ++i) keys.push_back({-(int64_t)C[i].e, 0, i});
            for (size_t i = 0; i < A.size(); ++i) keys.push_back({-(int64_t)A[i].s, 1, i});
            for (size_t i = 0; i < B.size(); ++i) keys.push_back({-(int64_t)B[i].s, 2, i});
            std::sort(keys.begin(), keys.end(), [](const NegKey& x, const NegKey& y) {
                if (x.val != y.val) return x.val < y.val;
                return (x.kind == 0 ? 1 : 0) < (y.kind == 0 ? 1 : 0);
            });
            std::vector<int> posA(A.size()), posB(B.size());
            C4CntSeg st((int)keys.size());
            for (int p = 0; p < (int)keys.size(); ++p) {
                if (keys[p].kind == 0) st.add(p, 0, C[keys[p].idx].mult);
                else if (keys[p].kind == 1) posA[keys[p].idx] = p;
                else posB[keys[p].idx] = p;
            }
            struct Ev { int32_t t; int sub, kind; size_t idx; };
            std::vector<Ev> evs;
            evs.reserve(A.size() + B.size() + V.size());
            for (size_t i = 0; i < A.size(); ++i) evs.push_back({A[i].e, 2, 0, i});
            for (size_t i = 0; i < B.size(); ++i) evs.push_back({B[i].e, 2, 1, i});
            for (size_t i = 0; i < V.size(); ++i) evs.push_back({V[i].e, 5, 2, i});
            std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                return x.t != y.t ? x.t > y.t : x.sub > y.sub;
            });
            for (const auto& ev : evs) {
                if (ev.kind == 0) st.add(posA[ev.idx], 1, A[ev.idx].mult);
                else if (ev.kind == 1) st.add(posB[ev.idx], 2, B[ev.idx].mult);
                else {
                    int l = (int)(std::upper_bound(keys.begin(), keys.end(), -(int64_t)V[ev.idx].e,
                                                    [](int64_t v, const NegKey& k) { return v < k.val; }) - keys.begin());
                    if (l < (int)keys.size()) out[ev.idx] += st.query(l, (int)keys.size()).cbd;
                }
            }
        }
    }

    // 3. p = A and p = B
    auto run_side_pivot = [&](const std::vector<IvClass>& P, int rP,
                              const std::vector<IvClass>& O, int rO) {
        // Subcase 1: s_O < e_P
        {
            std::vector<int32_t> ep(P.size());
            for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
            auto aO = active_at_points_cls_sum(ep, O, false, rO > rP);
            auto aC = active_at_points_cls_sum(ep, C, false, rC > rP);
            std::vector<int32_t> coords = ep;
            std::sort(coords.begin(), coords.end());
            coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
            StaticRangeSumSeg seg((int)coords.size());
            for (size_t i = 0; i < P.size(); ++i) {
                int pos = (int)(std::lower_bound(coords.begin(), coords.end(), P[i].e) - coords.begin());
                seg.add(pos, (__int128)P[i].mult * aO[i] * aC[i]);
            }
            for (size_t i = 0; i < V.size(); ++i) {
                int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
                int r = (int)(std::lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
                out[i] += seg.query(l, r);
            }
        }
        // Subcase 2: s_O >= e_P
        {
            struct POKey { int32_t val; uint8_t kind; size_t idx; };
            std::vector<POKey> pok;
            pok.reserve(P.size() + O.size());
            for (size_t i = 0; i < P.size(); ++i) pok.push_back({P[i].e, 0, i});
            for (size_t i = 0; i < O.size(); ++i) pok.push_back({O[i].s, 1, i});
            std::sort(pok.begin(), pok.end(), [](const POKey& x, const POKey& y) {
                return x.val != y.val ? x.val < y.val : x.kind < y.kind;
            });
            C4CntSeg poseg((int)pok.size());
            for (int p = 0; p < (int)pok.size(); ++p) {
                if (pok[p].kind == 0) poseg.add(p, 0, P[pok[p].idx].mult);
                else poseg.add(p, 1, O[pok[p].idx].mult);
            }
            auto query_po = [&](int32_t Lval, int32_t Rval) -> __int128 {
                int l = (int)(std::upper_bound(pok.begin(), pok.end(), Lval,
                                                [](int32_t v, const POKey& k) { return v < k.val; }) - pok.begin());
                int r = (int)(std::lower_bound(pok.begin(), pok.end(), Rval,
                                                [](const POKey& k, int32_t v) { return k.val < v; }) - pok.begin());
                return (l < r) ? poseg.query(l, r).cb : 0;
            };
            // A2-1: s_V < s_C and e_C < e_V
            {
                std::vector<int32_t> coords;
                coords.reserve(C.size());
                for (const auto& x : C) coords.push_back(x.s);
                std::sort(coords.begin(), coords.end());
                coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
                StaticRangeSumSeg seg((int)coords.size());
                struct Ev { int32_t t; int sub, kind; size_t idx; };
                std::vector<Ev> evs;
                evs.reserve(C.size() + V.size());
                for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, 8, 0, i});
                for (size_t i = 0; i < V.size(); ++i) evs.push_back({V[i].e, 5, 1, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                    return x.t != y.t ? x.t < y.t : x.sub < y.sub;
                });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) {
                        __int128 g = (__int128)C[ev.idx].mult * query_po(C[ev.idx].s, C[ev.idx].e);
                        int p = (int)(std::lower_bound(coords.begin(), coords.end(), C[ev.idx].s) - coords.begin());
                        seg.add(p, g);
                    } else {
                        int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[ev.idx].s) - coords.begin());
                        out[ev.idx] += seg.query(l, (int)coords.size());
                    }
                }
            }
            // A2-2: s_C <= s_V and e_V <= e_C
            {
                std::vector<int32_t> coords;
                coords.reserve(C.size());
                for (const auto& x : C) coords.push_back(x.e);
                std::sort(coords.begin(), coords.end());
                coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
                StaticRangeSumSeg seg((int)coords.size());
                struct Ev { int32_t t; int sub, kind; size_t idx; };
                std::vector<Ev> evs;
                evs.reserve(C.size() + V.size());
                for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].s, 2, 0, i});
                for (size_t i = 0; i < V.size(); ++i) evs.push_back({V[i].s, 5, 1, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                    return x.t != y.t ? x.t < y.t : x.sub < y.sub;
                });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) {
                        int p = (int)(std::lower_bound(coords.begin(), coords.end(), C[ev.idx].e) - coords.begin());
                        seg.add(p, C[ev.idx].mult);
                    } else {
                        int l = (int)(std::lower_bound(coords.begin(), coords.end(), V[ev.idx].e) - coords.begin());
                        __int128 cov = seg.query(l, (int)coords.size());
                        out[ev.idx] += cov * query_po(V[ev.idx].s, V[ev.idx].e);
                    }
                }
            }
            // A2-3: s_V < s_C and e_V <= e_C
            {
                struct Key { int32_t val; uint8_t kind; size_t idx; };
                std::vector<Key> keys;
                keys.reserve(P.size() + C.size() + O.size());
                for (size_t i = 0; i < P.size(); ++i) keys.push_back({P[i].e, 0, i});
                for (size_t i = 0; i < C.size(); ++i) keys.push_back({C[i].s, 1, i});
                for (size_t i = 0; i < O.size(); ++i) keys.push_back({O[i].s, 2, i});
                std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                    return x.val != y.val ? x.val < y.val : x.kind < y.kind;
                });
                std::vector<int> posC(C.size());
                Chain5SumSeg st((int)keys.size());
                for (int p = 0; p < (int)keys.size(); ++p) {
                    if (keys[p].kind == 0) st.set_leaf(p, 1, P[keys[p].idx].mult);
                    else if (keys[p].kind == 1) posC[keys[p].idx] = p;
                    else st.set_leaf(p, 2, O[keys[p].idx].mult);
                }
                struct Ev { int32_t t; int sub, kind; size_t idx; };
                std::vector<Ev> evs;
                evs.reserve(C.size() + V.size());
                for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, 8, 0, i});
                for (size_t i = 0; i < V.size(); ++i) evs.push_back({V[i].e, 5, 1, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                    return x.t != y.t ? x.t > y.t : x.sub > y.sub;
                });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) st.set_leaf(posC[ev.idx], 0, C[ev.idx].mult);
                    else {
                        int l = (int)(std::upper_bound(keys.begin(), keys.end(), V[ev.idx].s,
                                                        [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                        int r = (int)(std::lower_bound(keys.begin(), keys.end(), V[ev.idx].e,
                                                        [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                        if (l < r) out[ev.idx] += st.query(l, r).dp[0][2];
                    }
                }
            }
            // A2-4: s_C <= s_V and e_C < e_V
            {
                struct Key { int32_t val; uint8_t kind; size_t idx; };
                std::vector<Key> keys;
                keys.reserve(P.size() + C.size() + O.size());
                for (size_t i = 0; i < P.size(); ++i) keys.push_back({P[i].e, 0, i});
                for (size_t i = 0; i < C.size(); ++i) keys.push_back({C[i].e, 1, i});
                for (size_t i = 0; i < O.size(); ++i) keys.push_back({O[i].s, 2, i});
                std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                    return x.val != y.val ? x.val < y.val : x.kind < y.kind;
                });
                std::vector<int> posP(P.size()), posC(C.size());
                Chain5SumSeg st((int)keys.size());
                for (int p = 0; p < (int)keys.size(); ++p) {
                    if (keys[p].kind == 0) { posP[keys[p].idx] = p; st.set_leaf(p, 0, P[keys[p].idx].mult); }
                    else if (keys[p].kind == 1) posC[keys[p].idx] = p;
                    else st.set_leaf(p, 1, O[keys[p].idx].mult);
                }
                struct Ev { int32_t t; int sub, kind; size_t idx; };
                std::vector<Ev> evs;
                evs.reserve(C.size() + P.size() + V.size());
                for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].s, 2, 0, i});
                for (size_t i = 0; i < P.size(); ++i) evs.push_back({P[i].e, 3, 1, i});
                for (size_t i = 0; i < V.size(); ++i) evs.push_back({V[i].s, 5, 2, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                    return x.t != y.t ? x.t < y.t : x.sub < y.sub;
                });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) st.set_leaf(posC[ev.idx], 2, C[ev.idx].mult);
                    else if (ev.kind == 1) st.set_leaf(posP[ev.idx], 0, 0);
                    else {
                        int r = (int)(std::lower_bound(keys.begin(), keys.end(), V[ev.idx].e,
                                                        [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                        if (0 < r) out[ev.idx] += st.query(0, r).dp[0][2];
                    }
                }
            }
        }
    };

    run_side_pivot(A, rA, B, rB);
    run_side_pivot(B, rB, A, rA);
    return out;
}

static inline __int128 bct_c4_k3_count_exact(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<IvClass>, 6> R;
    for (int k = 0; k < 6; ++k) {
        if (raw[k].empty()) return 0;
        R[k] = consolidate_by_s(raw[k]);
    }
    auto m_c4 = c4_deg2_marginal_cls_sum(R[0], R[1], R[2], R[3]);
    auto m_k3 = k3_marginal_cls_sum(R[0], R[4], R[5]);
    __int128 ans = 0;
    for (size_t i = 0; i < R[0].size(); ++i) {
        ans += (__int128)R[0][i].mult * m_c4[i] * m_k3[i];
    }
    return ans;
}

} // namespace cyclicfaq_addons
