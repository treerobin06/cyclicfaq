#pragma once

#include "../../src/engine_v3.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace cyclicfaq_addons {

using cyclicfaq_v3::Iv;
using cyclicfaq_v3::TropVal;
using cyclicfaq_v3::TropVal128;
using cyclicfaq_v3::tv128_add;
using cyclicfaq_v3::tv128_max;
using cyclicfaq_v3::tv_max;
using cyclicfaq_v3::tv_to_i64;

struct TRingSR {
    using Val = __int128;
    static inline Val zero() { return 0; }
    static inline Val one() { return 1; }
    static inline Val from_w(int64_t w) { return (__int128)w; }
    static inline Val add(Val a, Val b) { return a + b; }
    static inline Val mul(Val a, Val b) { return a * b; }
    static inline bool is_zero(Val a) { return a == 0; }
};

// Overflow-associative Tropical (max,+) semiring: accumulates strictly in __int128
// and clamps to int64_t only at the final pattern output boundary.
struct ATropSR {
    using Val = TropVal128;
    static inline Val zero() { return TropVal128{false, 0}; }
    static inline Val one() { return TropVal128{true, 0}; }
    static inline Val from_w(int64_t w) { return TropVal128{true, (__int128)w}; }
    static inline Val add(Val a, Val b) { return tv128_max(a, b); }
    static inline Val mul(Val a, Val b) { return tv128_add(a, b); }
    static inline bool is_zero(Val a) { return !a.ok; }
};

// Exact lossless consolidation for Tropical (max,+) over duplicate (s, e) in a role:
// two intervals with identical endpoints share identical adjacency, so max(w) dominates.
static inline std::vector<Iv> consolidate_trop_se(const std::vector<Iv>& raw) {
    if (raw.empty()) return {};
    std::vector<Iv> tmp = raw;
    std::sort(tmp.begin(), tmp.end(), [](const Iv& a, const Iv& b) {
        if (a.s != b.s) return a.s < b.s;
        if (a.e != b.e) return a.e < b.e;
        return a.w > b.w;
    });
    std::vector<Iv> out;
    out.reserve(tmp.size());
    for (const auto& iv : tmp) {
        if (!out.empty() && out.back().s == iv.s && out.back().e == iv.e) {
            continue;
        }
        out.push_back(iv);
    }
    return out;
}

template <typename SR>
static inline std::vector<typename SR::Val> traw_w_sr(const std::vector<Iv>& R) {
    std::vector<typename SR::Val> w(R.size());
    for (size_t i = 0; i < R.size(); ++i) w[i] = SR::from_w(R[i].w);
    return w;
}

// ============================================================================
// Zero-Subtraction Unique-Leaf & Monoid Segment Trees (Ported from verify_upper_v3.cpp)
// All negated coordinate keys use int64_t to prevent INT32_MIN negation UB.
// ============================================================================
template <typename SR>
struct TUniqueLeafTree {
    using Val = typename SR::Val;
    int sz;
    std::vector<Val> tr;
    explicit TUniqueLeafTree(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, SR::zero());
    }
    void set(int idx, Val v) {
        int u = idx + sz;
        tr[u] = v;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = SR::add(tr[u << 1], tr[u << 1 | 1]);
    }
    Val root() const { return tr[1]; }
};

template <typename SR>
struct TStaticRangeSeg {
    using Val = typename SR::Val;
    int sz;
    std::vector<Val> tr;
    explicit TStaticRangeSeg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, SR::zero());
    }
    void add_at(int pos, Val val) {
        if (SR::is_zero(val)) return;
        int u = pos + sz;
        tr[u] = SR::add(tr[u], val);
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = SR::add(tr[u << 1], tr[u << 1 | 1]);
    }
    Val query(int l, int r) const {
        if (l >= r) return SR::zero();
        Val res = SR::zero();
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) res = SR::add(res, tr[l++]);
            if (r & 1) res = SR::add(res, tr[--r]);
        }
        return res;
    }
};

template <typename SR>
static std::vector<typename SR::Val> tactive_at_points_w(const std::vector<int32_t>& pts,
                                                         const std::vector<Iv>& B,
                                                         const std::vector<typename SR::Val>& bw,
                                                         bool cmp_s_leq, bool cmp_e_geq) {
    using Val = typename SR::Val;
    std::vector<Val> out(pts.size(), SR::zero());
    if (pts.empty() || B.empty()) return out;
    struct Ev { int32_t t; int sub, idx; };
    std::vector<Ev> evs;
    evs.reserve(2 * B.size() + pts.size());
    int sub_ins = cmp_s_leq ? 2 : 8;
    int sub_era = cmp_e_geq ? 9 : 1;
    for (int i = 0; i < (int)B.size(); ++i) {
        if (SR::is_zero(bw[i])) continue;
        evs.push_back({B[i].s, sub_ins, i});
        evs.push_back({B[i].e, sub_era, ~i});
    }
    for (int i = 0; i < (int)pts.size(); ++i) evs.push_back({pts[i], 5, i});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t < b.t : a.sub < b.sub;
    });
    TUniqueLeafTree<SR> tree((int)B.size());
    for (const auto& ev : evs) {
        if (ev.sub == sub_ins) tree.set(ev.idx, bw[ev.idx]);
        else if (ev.sub == sub_era) tree.set(~ev.idx, SR::zero());
        else out[ev.idx] = tree.root();
    }
    return out;
}

template <typename SR>
static std::vector<typename SR::Val> tactive_at_points(const std::vector<int32_t>& pts,
                                                       const std::vector<Iv>& B,
                                                       bool cmp_s_leq, bool cmp_e_geq) {
    return tactive_at_points_w<SR>(pts, B, traw_w_sr<SR>(B), cmp_s_leq, cmp_e_geq);
}

template <typename SR>
static typename SR::Val thelly_pivot_w(const std::vector<Iv>& P,
                                       const std::vector<typename SR::Val>& pw, int rP,
                                       const std::vector<const std::vector<Iv>*>& Rs,
                                       const std::vector<int>& rRs) {
    using Val = typename SR::Val;
    if (P.empty()) return SR::zero();
    std::vector<int32_t> pts(P.size());
    for (size_t i = 0; i < P.size(); ++i) pts[i] = P[i].e;
    std::vector<Val> acc = pw;
    for (size_t j = 0; j < Rs.size(); ++j) {
        auto act = tactive_at_points<SR>(pts, *Rs[j], false, rRs[j] > rP);
        for (size_t i = 0; i < P.size(); ++i) acc[i] = SR::mul(acc[i], act[i]);
    }
    Val res = SR::zero();
    for (const auto& x : acc) res = SR::add(res, x);
    return res;
}

template <typename SR>
static typename SR::Val thelly_pivot(const std::vector<Iv>& P, int rP,
                                     const std::vector<const std::vector<Iv>*>& Rs,
                                     const std::vector<int>& rRs) {
    return thelly_pivot_w<SR>(P, traw_w_sr<SR>(P), rP, Rs, rRs);
}

template <typename SR>
struct TC4Node {
    using Val = typename SR::Val;
    Val c = SR::zero(), b = SR::zero(), d = SR::zero();
    Val cb = SR::zero(), cd = SR::zero(), cbd = SR::zero();
};

template <typename SR>
struct TC4Seg {
    using Val = typename SR::Val;
    using Node = TC4Node<SR>;
    int sz;
    std::vector<Node> tr;
    explicit TC4Seg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        P.c = SR::add(L.c, R.c);
        P.b = SR::add(L.b, R.b);
        P.d = SR::add(L.d, R.d);
        P.cb = SR::add(SR::add(L.cb, R.cb), SR::mul(L.c, R.b));
        P.cd = SR::add(SR::add(L.cd, R.cd), SR::mul(L.c, R.d));
        P.cbd = SR::add(SR::add(L.cbd, R.cbd),
                        SR::add(SR::add(SR::mul(L.cb, R.d), SR::mul(L.cd, R.b)),
                                SR::mul(SR::mul(L.c, R.b), R.d)));
        return P;
    }
    inline void set_leaf(int pos, int k, Val val) {
        int u = pos + sz;
        if (k == 0) tr[u].c = val;
        else if (k == 1) tr[u].b = val;
        else tr[u].d = val;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = merge(tr[u << 1], tr[u << 1 | 1]);
    }
    inline Val total() const { return tr[1].cbd; }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) Lres = merge(Lres, tr[l++]);
            if (r & 1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

template <typename SR>
static std::vector<typename SR::Val> tc4_role_per_a(const std::vector<Iv>& A,
                                                    const std::vector<typename SR::Val>& aw,
                                                    const std::vector<Iv>& B, const std::vector<Iv>& D,
                                                    const std::vector<Iv>& C,
                                                    const std::vector<typename SR::Val>& cw,
                                                    int rA, int rB, int rD, int rC, bool c_at_start = false) {
    using Val = typename SR::Val;
    std::vector<Val> out(A.size(), SR::zero());
    if (A.empty() || B.empty() || D.empty() || C.empty()) return out;
    struct Key { int64_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(B.size() + D.size() + C.size());
    for (int i = 0; i < (int)B.size(); ++i) keys.push_back({B[i].e, 0, i});
    for (int i = 0; i < (int)D.size(); ++i) keys.push_back({D[i].e, 1, i});
    for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].s, 2, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 2) ? 1 : 0) < ((y.kind == 2) ? 1 : 0);
    });
    std::vector<int> posB(B.size()), posD(D.size()), posC(C.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posB[keys[p].idx] = p;
        else if (keys[p].kind == 1) posD[keys[p].idx] = p;
        else posC[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos, orig; Val w; };
    std::vector<Ev> evs;
    evs.reserve(C.size() + 2 * B.size() + 2 * D.size() + A.size());
    for (size_t i = 0; i < C.size(); ++i) {
        if (!SR::is_zero(cw[i])) {
            evs.push_back({c_at_start ? C[i].s : C[i].e, c_at_start ? 8 : (rC > rA ? 8 : 2), 0, posC[i], (int)i, cw[i]});
        }
    }
    for (size_t i = 0; i < B.size(); ++i) {
        evs.push_back({B[i].e, rB > rA ? 8 : 2, 1, posB[i], (int)i, SR::from_w(B[i].w)});
        evs.push_back({B[i].s, 10, 2, posB[i], -1, SR::zero()});
    }
    for (size_t i = 0; i < D.size(); ++i) {
        evs.push_back({D[i].e, rD > rA ? 8 : 2, 3, posD[i], (int)i, SR::from_w(D[i].w)});
        evs.push_back({D[i].s, 10, 4, posD[i], -1, SR::zero()});
    }
    for (size_t i = 0; i < A.size(); ++i) {
        if (!SR::is_zero(aw[i])) evs.push_back({A[i].e, 5, 5, 0, (int)i, aw[i]});
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    TC4Seg<SR> st((int)keys.size());
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.set_leaf(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.set_leaf(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.set_leaf(ev.pos, 1, SR::zero());
        else if (ev.kind == 3) st.set_leaf(ev.pos, 2, ev.w);
        else if (ev.kind == 4) st.set_leaf(ev.pos, 2, SR::zero());
        else out[ev.orig] = SR::add(out[ev.orig], SR::mul(ev.w, st.total()));
    }
    return out;
}

template <typename SR>
static typename SR::Val tc4_role(const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw,
                                 const std::vector<Iv>& B, const std::vector<Iv>& D,
                                 const std::vector<Iv>& C, const std::vector<typename SR::Val>& cw,
                                 int rA, int rB, int rD, int rC, bool c_at_start = false) {
    auto v = tc4_role_per_a<SR>(A, aw, B, D, C, cw, rA, rB, rD, rC, c_at_start);
    typename SR::Val res = SR::zero();
    for (const auto& x : v) res = SR::add(res, x);
    return res;
}

template <typename SR>
struct TK14Node {
    using Val = typename SR::Val;
    Val r[16], lr[16];
    TK14Node() {
        for (int i = 0; i < 16; ++i) { r[i] = SR::zero(); lr[i] = SR::zero(); }
        r[0] = SR::one();
    }
};

template <typename SR>
struct TK14Seg {
    using Val = typename SR::Val;
    using Node = TK14Node<SR>;
    int sz;
    std::vector<Node> tr;
    explicit TK14Seg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        P.r[0] = SR::one();
        P.r[1] = SR::add(L.r[1], R.r[1]);
        P.r[2] = SR::add(L.r[2], R.r[2]);
        P.r[4] = SR::add(L.r[4], R.r[4]);
        P.r[8] = SR::add(L.r[8], R.r[8]);
        for (int m = 1; m < 16; ++m) {
            int lb = m & -m;
            if (m != lb) P.r[m] = SR::mul(P.r[lb], P.r[m ^ lb]);
        }
        for (int m = 0; m < 16; ++m) {
            Val v = R.lr[m];
            for (int sub = m;; sub = (sub - 1) & m) {
                v = SR::add(v, SR::mul(L.lr[sub], R.r[m ^ sub]));
                if (sub == 0) break;
            }
            P.lr[m] = v;
        }
    }
    inline void set_leaf(int pos, int k, Val val) {
        int u = pos + sz;
        if (k == 0) tr[u].lr[0] = val;
        else {
            tr[u].r[1 << (k - 1)] = val;
            for (int m = 1; m < 16; ++m) {
                int lb = m & -m;
                if (m != lb) tr[u].r[m] = SR::mul(tr[u].r[lb], tr[u].r[m ^ lb]);
            }
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].lr[15]; }
};

template <typename SR>
static typename SR::Val tk14_role(const std::vector<Iv>& P, const std::vector<Iv>& L,
                                  const std::vector<const std::vector<Iv>*>& R,
                                  int rP, int rL, const std::vector<int>& rR) {
    using Val = typename SR::Val;
    if (P.empty() || L.empty() || R[0]->empty() || R[1]->empty() || R[2]->empty() || R[3]->empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < (int)R[j]->size(); ++i) keys.push_back({(*R[j])[i].e, (uint8_t)(j + 1), i});
    }
    for (int i = 0; i < (int)L.size(); ++i) keys.push_back({L[i].s, 0, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 0) ? 1 : 0) < ((y.kind == 0) ? 1 : 0);
    });
    std::vector<int> posL(L.size());
    std::vector<std::vector<int>> posR(4);
    for (int j = 0; j < 4; ++j) posR[j].resize(R[j]->size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posL[keys[p].idx] = p;
        else posR[keys[p].kind - 1][keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    for (size_t i = 0; i < L.size(); ++i) evs.push_back({L[i].e, rL > rP ? 8 : 2, 0, posL[i], SR::from_w(L[i].w)});
    for (int j = 0; j < 4; ++j) {
        for (size_t i = 0; i < R[j]->size(); ++i) {
            evs.push_back({(*R[j])[i].e, rR[j] > rP ? 8 : 2, j + 1, posR[j][i], SR::from_w((*R[j])[i].w)});
            evs.push_back({(*R[j])[i].s, 10, -(j + 1), posR[j][i], SR::zero()});
        }
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    TK14Seg<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
struct TAsym23Node {
    using Val = typename SR::Val;
    Val dp[4][8];
    TAsym23Node() {
        for (int a = 0; a < 4; ++a)
            for (int b = 0; b < 8; ++b) dp[a][b] = SR::zero();
        dp[0][0] = SR::one();
    }
};

template <typename SR>
struct TAsym23Seg {
    using Val = typename SR::Val;
    using Node = TAsym23Node<SR>;
    int sz;
    std::vector<Node> tr;
    explicit TAsym23Seg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        for (int a = 0; a < 4; ++a)
            for (int b = 0; b < 8; ++b) P.dp[a][b] = SR::zero();
        for (int aL = 0; aL < 4; ++aL) {
            int remA = 3 ^ aL;
            for (int aR = remA;; aR = (aR - 1) & remA) {
                int req = ((aR & 1) ? 7 : 0) | ((aR & 2) ? 6 : 0);
                for (int bL = 0; bL < 8; ++bL) {
                    if (bL & req) continue;
                    Val lv = L.dp[aL][bL];
                    if (SR::is_zero(lv)) continue;
                    int remB = 7 ^ bL;
                    for (int bR = remB;; bR = (bR - 1) & remB) {
                        P.dp[aL | aR][bL | bR] = SR::add(P.dp[aL | aR][bL | bR], SR::mul(lv, R.dp[aR][bR]));
                        if (bR == 0) break;
                    }
                }
                if (aR == 0) break;
            }
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, Val val) {
        int u = pos + sz;
        if (is_left) tr[u].dp[1 << bit_idx][0] = val;
        else tr[u].dp[0][1 << bit_idx] = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].dp[3][7]; }
};

template <typename SR>
static typename SR::Val tasym23_role_w(const std::vector<Iv>& P, const std::vector<typename SR::Val>& pw,
                                       const std::vector<Iv>& L0, const std::vector<typename SR::Val>& l0w,
                                       const std::vector<Iv>& L1,
                                       const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                       int rP, int rL0, int rL1, int rR0, int rR1, int rR2,
                                       bool l0_at_start = false) {
    using Val = typename SR::Val;
    if (P.empty() || L0.empty() || L1.empty() || R0.empty() || R1.empty() || R2.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    for (int i = 0; i < (int)R0.size(); ++i) keys.push_back({R0[i].e, 0, i});
    for (int i = 0; i < (int)R1.size(); ++i) keys.push_back({R1[i].e, 1, i});
    for (int i = 0; i < (int)R2.size(); ++i) keys.push_back({R2[i].e, 2, i});
    for (int i = 0; i < (int)L0.size(); ++i) keys.push_back({L0[i].s, 3, i});
    for (int i = 0; i < (int)L1.size(); ++i) keys.push_back({L1[i].s, 4, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind >= 3) ? 1 : 0) < ((y.kind >= 3) ? 1 : 0);
    });
    std::vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posL0(L0.size()), posL1(L1.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posR0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posR1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posR2[keys[p].idx] = p;
        else if (keys[p].kind == 3) posL0[keys[p].idx] = p;
        else posL1[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    for (size_t i = 0; i < L0.size(); ++i) {
        if (!SR::is_zero(l0w[i])) {
            evs.push_back({l0_at_start ? L0[i].s : L0[i].e, l0_at_start ? 8 : (rL0 > rP ? 8 : 2), 10, posL0[i], l0w[i]});
        }
    }
    for (size_t i = 0; i < L1.size(); ++i) {
        evs.push_back({L1[i].e, rL1 > rP ? 8 : 2, 11, posL1[i], SR::from_w(L1[i].w)});
    }
    const std::vector<Iv>* Rs[3] = {&R0, &R1, &R2};
    int rRs[3] = {rR0, rR1, rR2};
    const std::vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k = 0; k < 3; ++k) {
        for (size_t i = 0; i < Rs[k]->size(); ++i) {
            evs.push_back({(*Rs[k])[i].e, rRs[k] > rP ? 8 : 2, 1 + k, (*pRs[k])[i], SR::from_w((*Rs[k])[i].w)});
            evs.push_back({(*Rs[k])[i].s, 10, -(1 + k), (*pRs[k])[i], SR::zero()});
        }
    }
    for (size_t i = 0; i < P.size(); ++i) {
        if (!SR::is_zero(pw[i])) evs.push_back({P[i].e, 5, 99, 0, pw[i]});
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    TAsym23Seg<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind == 10) st.set_leaf(ev.pos, 1, 0, ev.w);
        else if (ev.kind == 11) st.set_leaf(ev.pos, 1, 1, ev.w);
        else if (ev.kind > 0) st.set_leaf(ev.pos, 0, ev.kind - 1, ev.w);
        else st.set_leaf(ev.pos, 0, (-ev.kind) - 1, SR::zero());
    }
    return ans;
}

template <typename SR>
static typename SR::Val tasym23_role(const std::vector<Iv>& P, const std::vector<Iv>& L0, const std::vector<Iv>& L1,
                                     const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                     int rP, int rL0, int rL1, int rR0, int rR1, int rR2) {
    return tasym23_role_w<SR>(P, traw_w_sr<SR>(P), L0, traw_w_sr<SR>(L0), L1, R0, R1, R2, rP, rL0, rL1, rR0, rR1, rR2, false);
}

template <typename SR>
struct TChain23Node {
    using Val = typename SR::Val;
    Val l0 = SR::zero(), l1 = SR::zero(), l01 = SR::zero();
    Val m[8], l1m[8], l01m[8];
    TChain23Node() {
        for (int i = 0; i < 8; ++i) { m[i] = SR::zero(); l1m[i] = SR::zero(); l01m[i] = SR::zero(); }
        m[0] = SR::one();
    }
};

template <typename SR>
struct TChain23Seg {
    using Val = typename SR::Val;
    using Node = TChain23Node<SR>;
    int sz;
    std::vector<Node> tr;
    explicit TChain23Seg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        P.l0 = SR::add(L.l0, R.l0);
        P.l1 = SR::add(L.l1, R.l1);
        P.l01 = SR::add(SR::add(L.l01, R.l01), SR::mul(L.l0, R.l1));
        P.m[0] = SR::one();
        P.m[1] = SR::add(L.m[1], R.m[1]);
        P.m[2] = SR::add(L.m[2], R.m[2]);
        P.m[4] = SR::add(L.m[4], R.m[4]);
        P.m[3] = SR::mul(P.m[1], P.m[2]);
        P.m[5] = SR::mul(P.m[1], P.m[4]);
        P.m[6] = SR::mul(P.m[2], P.m[4]);
        P.m[7] = SR::mul(P.m[3], P.m[4]);
        P.l1m[0] = P.l1;
        P.l01m[0] = P.l01;
        for (int mask = 1; mask < 8; ++mask) {
            Val v1 = R.l1m[mask];
            Val v01 = SR::add(R.l01m[mask], SR::mul(L.l0, R.l1m[mask]));
            for (int sub = mask;; sub = (sub - 1) & mask) {
                Val rm = R.m[mask ^ sub];
                v1 = SR::add(v1, SR::mul(sub == 0 ? L.l1 : L.l1m[sub], rm));
                v01 = SR::add(v01, SR::mul(sub == 0 ? L.l01 : L.l01m[sub], rm));
                if (sub == 0) break;
            }
            P.l1m[mask] = v1;
            P.l01m[mask] = v01;
        }
    }
    inline void set_leaf(int pos, int kind, Val val) {
        int u = pos + sz;
        if (kind == 0) tr[u].l0 = val;
        else if (kind == 1) { tr[u].l1 = val; tr[u].l1m[0] = val; }
        else {
            tr[u].m[1 << (kind - 2)] = val;
            tr[u].m[3] = SR::mul(tr[u].m[1], tr[u].m[2]);
            tr[u].m[5] = SR::mul(tr[u].m[1], tr[u].m[4]);
            tr[u].m[6] = SR::mul(tr[u].m[2], tr[u].m[4]);
            tr[u].m[7] = SR::mul(tr[u].m[3], tr[u].m[4]);
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].l01m[7]; }
};

template <typename SR>
static typename SR::Val tchain23_role_w(const std::vector<Iv>& P,
                                        const std::vector<Iv>& B, const std::vector<typename SR::Val>& bw,
                                        const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw,
                                        const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                        int rP, int rB, int rA, int rR0, int rR1, int rR2) {
    using Val = typename SR::Val;
    (void)rA;
    if (P.empty() || B.empty() || A.empty() || R0.empty() || R1.empty() || R2.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    for (int i = 0; i < (int)R0.size(); ++i) keys.push_back({R0[i].e, 0, i});
    for (int i = 0; i < (int)R1.size(); ++i) keys.push_back({R1[i].e, 1, i});
    for (int i = 0; i < (int)R2.size(); ++i) keys.push_back({R2[i].e, 2, i});
    for (int i = 0; i < (int)B.size(); ++i) keys.push_back({B[i].e, 3, i});
    for (int i = 0; i < (int)A.size(); ++i) keys.push_back({A[i].s, 4, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        int rx = (x.kind < 3) ? 0 : (x.kind == 3 ? 1 : 2);
        int ry = (y.kind < 3) ? 0 : (y.kind == 3 ? 1 : 2);
        return rx < ry;
    });
    std::vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posB(B.size()), posA(A.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posR0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posR1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posR2[keys[p].idx] = p;
        else if (keys[p].kind == 3) posB[keys[p].idx] = p;
        else posA[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    for (size_t i = 0; i < B.size(); ++i) if (!SR::is_zero(bw[i])) evs.push_back({B[i].e, rB > rP ? 8 : 2, 0, posB[i], bw[i]});
    for (size_t i = 0; i < A.size(); ++i) if (!SR::is_zero(aw[i])) evs.push_back({A[i].s, 8, 1, posA[i], aw[i]});
    const std::vector<Iv>* Rs[3] = {&R0, &R1, &R2};
    int rRs[3] = {rR0, rR1, rR2};
    const std::vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k = 0; k < 3; ++k) {
        for (size_t i = 0; i < Rs[k]->size(); ++i) {
            evs.push_back({(*Rs[k])[i].e, rRs[k] > rP ? 8 : 2, 2 + k, (*pRs[k])[i], SR::from_w((*Rs[k])[i].w)});
            evs.push_back({(*Rs[k])[i].s, 10, -(2 + k), (*pRs[k])[i], SR::zero()});
        }
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    TChain23Seg<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
static typename SR::Val tchain23_role(const std::vector<Iv>& P, const std::vector<Iv>& B, const std::vector<Iv>& A,
                                      const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                      int rP, int rB, int rA, int rR0, int rR1, int rR2) {
    return tchain23_role_w<SR>(P, B, traw_w_sr<SR>(B), A, traw_w_sr<SR>(A), R0, R1, R2, rP, rB, rA, rR0, rR1, rR2);
}

template <typename SR>
struct TChain5Node {
    using Val = typename SR::Val;
    Val dp[5][5];
    TChain5Node() {
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) dp[i][j] = SR::zero();
    }
};

template <typename SR>
struct TChain5Seg {
    using Val = typename SR::Val;
    using Node = TChain5Node<SR>;
    int sz;
    std::vector<Node> tr;
    explicit TChain5Seg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        for (int i = 0; i < 5; ++i) {
            for (int j = i; j < 5; ++j) {
                Val v = SR::add(L.dp[i][j], R.dp[i][j]);
                for (int k = i; k < j; ++k) v = SR::add(v, SR::mul(L.dp[i][k], R.dp[k + 1][j]));
                P.dp[i][j] = v;
            }
        }
        return P;
    }
    inline void set_leaf(int pos, int k, Val val) {
        int u = pos + sz;
        tr[u].dp[k][k] = val;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = merge(tr[u << 1], tr[u << 1 | 1]);
    }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) Lres = merge(Lres, tr[l++]);
            if (r & 1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

template <typename SR>
static typename SR::Val tz3b2_w(const std::vector<Iv>& Z, const std::vector<Iv>& U1, const std::vector<Iv>& U2,
                                const std::vector<Iv>& C, const std::vector<Iv>& B,
                                const std::vector<typename SR::Val>& bw,
                                const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw) {
    using Val = typename SR::Val;
    if (Z.empty() || U1.empty() || U2.empty() || C.empty() || B.empty() || A.empty()) return SR::zero();
    Val ans = SR::zero();
    // 1. Role C
    {
        struct BAKey { int32_t val; uint8_t kind; int idx; };
        std::vector<BAKey> bak;
        for (int i = 0; i < (int)B.size(); ++i) if (!SR::is_zero(bw[i])) bak.push_back({B[i].e, 0, i});
        for (int i = 0; i < (int)A.size(); ++i) if (!SR::is_zero(aw[i])) bak.push_back({A[i].s, 1, i});
        std::sort(bak.begin(), bak.end(), [](const BAKey& x, const BAKey& y) {
            return x.val != y.val ? x.val < y.val : x.kind < y.kind;
        });
        TC4Seg<SR> baseg((int)bak.size());
        for (int p = 0; p < (int)bak.size(); ++p) {
            if (bak[p].kind == 0) baseg.set_leaf(p, 0, bw[bak[p].idx]);
            else baseg.set_leaf(p, 1, aw[bak[p].idx]);
        }
        std::vector<Val> wc(C.size(), SR::zero());
        for (size_t i = 0; i < C.size(); ++i) {
            int l = (int)(std::upper_bound(bak.begin(), bak.end(), C[i].s, [](int32_t v, const BAKey& k) { return v < k.val; }) - bak.begin());
            int r = (int)(std::lower_bound(bak.begin(), bak.end(), C[i].e, [](const BAKey& k, int32_t v) { return k.val < v; }) - bak.begin());
            if (l < r) wc[i] = SR::mul(SR::from_w(C[i].w), baseg.query(l, r).cb);
        }
        struct Key { int64_t val; uint8_t kind; int idx; };
        std::vector<Key> keys;
        for (int i = 0; i < (int)Z.size(); ++i) keys.push_back({-(int64_t)Z[i].e, 0, i});
        for (int i = 0; i < (int)U1.size(); ++i) keys.push_back({-(int64_t)U1[i].s, 1, i});
        for (int i = 0; i < (int)U2.size(); ++i) keys.push_back({-(int64_t)U2[i].s, 2, i});
        std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
            if (x.val != y.val) return x.val < y.val;
            return (x.kind == 0 ? 1 : 0) < (y.kind == 0 ? 1 : 0);
        });
        std::vector<int> posU1(U1.size()), posU2(U2.size());
        TC4Seg<SR> st2((int)keys.size());
        for (int p = 0; p < (int)keys.size(); ++p) {
            if (keys[p].kind == 0) st2.set_leaf(p, 0, SR::from_w(Z[keys[p].idx].w));
            else if (keys[p].kind == 1) posU1[keys[p].idx] = p;
            else posU2[keys[p].idx] = p;
        }
        struct Ev { int32_t t; int sub, kind, idx; };
        std::vector<Ev> evs;
        for (int i = 0; i < (int)U1.size(); ++i) evs.push_back({U1[i].e, 8, 0, i});
        for (int i = 0; i < (int)U2.size(); ++i) evs.push_back({U2[i].e, 8, 1, i});
        for (int i = 0; i < (int)C.size(); ++i) if (!SR::is_zero(wc[i])) evs.push_back({C[i].e, 5, 2, i});
        std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
            return x.t != y.t ? x.t > y.t : x.sub > y.sub;
        });
        for (const auto& ev : evs) {
            if (ev.kind == 0) st2.set_leaf(posU1[ev.idx], 1, SR::from_w(U1[ev.idx].w));
            else if (ev.kind == 1) st2.set_leaf(posU2[ev.idx], 2, SR::from_w(U2[ev.idx].w));
            else {
                int l = (int)(std::lower_bound(keys.begin(), keys.end(), -(int64_t)C[ev.idx].s, [](const Key& k, int64_t v) { return k.val < v; }) - keys.begin());
                if (l < (int)keys.size()) ans = SR::add(ans, SR::mul(wc[ev.idx], st2.query(l, (int)keys.size()).cbd));
            }
        }
    }
    // 2. Role U1 & U2
    auto run_u_role = [&](const std::vector<Iv>& Uq, const std::vector<Iv>& Uo, bool q_before_o_on_tie) {
        struct Key { int32_t val; uint8_t kind; int idx; };
        std::vector<Key> keys;
        for (int i = 0; i < (int)B.size(); ++i) if (!SR::is_zero(bw[i])) keys.push_back({B[i].e, 0, i});
        for (int i = 0; i < (int)Z.size(); ++i) keys.push_back({Z[i].e, 1, i});
        for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].s, 2, i});
        for (int i = 0; i < (int)A.size(); ++i) if (!SR::is_zero(aw[i])) keys.push_back({A[i].s, 3, i});
        for (int i = 0; i < (int)Uo.size(); ++i) keys.push_back({Uo[i].s, 4, i});
        std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
            return x.val != y.val ? x.val < y.val : x.kind < y.kind;
        });
        std::vector<int> posC(C.size()), posUo(Uo.size());
        TChain5Seg<SR> st((int)keys.size());
        for (int p = 0; p < (int)keys.size(); ++p) {
            if (keys[p].kind == 0) st.set_leaf(p, 3, bw[keys[p].idx]);
            else if (keys[p].kind == 1) st.set_leaf(p, 1, SR::from_w(Z[keys[p].idx].w));
            else if (keys[p].kind == 2) posC[keys[p].idx] = p;
            else if (keys[p].kind == 3) st.set_leaf(p, 4, aw[keys[p].idx]);
            else posUo[keys[p].idx] = p;
        }
        struct Ev { int32_t t; int sub, kind, idx; };
        std::vector<Ev> evs;
        if (q_before_o_on_tie) {
            for (int i = 0; i < (int)Uo.size(); ++i) evs.push_back({Uo[i].e, 8, 0, i});
            for (int i = 0; i < (int)Uq.size(); ++i) evs.push_back({Uq[i].e, 6, 2, i});
            for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].e, 2, 1, i});
        } else {
            for (int i = 0; i < (int)Uo.size(); ++i) evs.push_back({Uo[i].e, 6, 0, i});
            for (int i = 0; i < (int)Uq.size(); ++i) evs.push_back({Uq[i].e, 8, 2, i});
            for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].e, 2, 1, i});
        }
        std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
            return x.t != y.t ? x.t > y.t : x.sub > y.sub;
        });
        for (const auto& ev : evs) {
            if (ev.kind == 0) st.set_leaf(posUo[ev.idx], 0, SR::from_w(Uo[ev.idx].w));
            else if (ev.kind == 1) st.set_leaf(posC[ev.idx], 2, SR::from_w(C[ev.idx].w));
            else {
                int32_t s1 = Uq[ev.idx].s, e1 = Uq[ev.idx].e;
                int r_hi = (int)(std::lower_bound(keys.begin(), keys.end(), e1, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                int l_ge = (int)(std::lower_bound(keys.begin(), keys.end(), std::pair<int32_t, uint8_t>{s1, 4},
                    [](const Key& k, const std::pair<int32_t, uint8_t>& v) {
                        return k.val != v.first ? k.val < v.first : k.kind < v.second;
                    }) - keys.begin());
                Val sub = SR::zero();
                if (l_ge < r_hi) sub = SR::add(sub, st.query(l_ge, r_hi).dp[0][4]);
                int l_lt = (int)(std::lower_bound(keys.begin(), keys.end(), s1, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                int l_gt = (int)(std::upper_bound(keys.begin(), keys.end(), s1, [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                if (0 < l_lt && l_gt < r_hi) {
                    sub = SR::add(sub, SR::mul(st.query(0, l_lt).dp[0][0], st.query(l_gt, r_hi).dp[1][4]));
                }
                ans = SR::add(ans, SR::mul(SR::from_w(Uq[ev.idx].w), sub));
            }
        }
    };
    run_u_role(U1, U2, true);
    run_u_role(U2, U1, false);
    return ans;
}

template <typename SR>
static typename SR::Val tz3b2(const std::vector<Iv>& Z, const std::vector<Iv>& U1, const std::vector<Iv>& U2,
                              const std::vector<Iv>& C, const std::vector<Iv>& B, const std::vector<Iv>& A) {
    return tz3b2_w<SR>(Z, U1, U2, C, B, traw_w_sr<SR>(B), A, traw_w_sr<SR>(A));
}

template <typename SR>
static typename SR::Val tordered_pair_active(const std::vector<Iv>& P, const std::vector<typename SR::Val>& pw, int rP,
                                             const std::vector<Iv>& X, const std::vector<typename SR::Val>& xw, int rX,
                                             const std::vector<Iv>& Y, const std::vector<typename SR::Val>& yw, int rY) {
    using Val = typename SR::Val;
    if (P.empty() || X.empty() || Y.empty()) return SR::zero();
    struct Key { int32_t e; int r, kind, idx; };
    std::vector<Key> keys;
    for (int i = 0; i < (int)X.size(); ++i) keys.push_back({X[i].e, rX, 0, i});
    for (int i = 0; i < (int)Y.size(); ++i) keys.push_back({Y[i].e, rY, 1, i});
    std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        return a.e != b.e ? a.e < b.e : a.r < b.r;
    });
    std::vector<int> posX(X.size()), posY(Y.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posX[keys[p].idx] = p; else posY[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    for (size_t i = 0; i < X.size(); ++i) if (!SR::is_zero(xw[i])) {
        evs.push_back({X[i].e, rX > rP ? 8 : 2, 0, posX[i], xw[i]});
        evs.push_back({X[i].s, 10, 2, posX[i], SR::zero()});
    }
    for (size_t i = 0; i < Y.size(); ++i) if (!SR::is_zero(yw[i])) {
        evs.push_back({Y[i].e, rY > rP ? 8 : 2, 1, posY[i], yw[i]});
        evs.push_back({Y[i].s, 10, 3, posY[i], SR::zero()});
    }
    for (size_t i = 0; i < P.size(); ++i) if (!SR::is_zero(pw[i])) evs.push_back({P[i].e, 5, 4, 0, pw[i]});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t > b.t : a.sub > b.sub;
    });
    TC4Seg<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.set_leaf(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.set_leaf(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.set_leaf(ev.pos, 0, SR::zero());
        else if (ev.kind == 3) st.set_leaf(ev.pos, 1, SR::zero());
        else ans = SR::add(ans, SR::mul(ev.w, st.tr[1].cb));
    }
    return ans;
}

// ============================================================================
// 1. Diamond (K4 - e): edges (0,1),(1,2),(2,3),(3,0),(1,3)
// ============================================================================
template <typename SR>
static std::vector<typename SR::Val> tc4_or_k4e_deg2_marginal(const std::vector<Iv>& V, const std::vector<Iv>& A,
                                                              const std::vector<Iv>& B, const std::vector<Iv>& C,
                                                              bool has_ab_edge) {
    using Val = typename SR::Val;
    std::vector<Val> out(V.size(), SR::zero());
    if (V.empty() || A.empty() || B.empty() || C.empty()) return out;
    const int rV = 0, rA = 1, rB = 2, rC = 3;

    // 1. p = V
    {
        std::vector<Val> ones(V.size(), SR::one());
        auto pv = tc4_role_per_a<SR>(V, ones, A, B, C, traw_w_sr<SR>(C), rV, rA, rB, rC, false);
        for (size_t i = 0; i < V.size(); ++i) out[i] = SR::add(out[i], pv[i]);
    }
    // 2. p = C
    {
        auto run_case1 = [&](const std::vector<Iv>& X, const std::vector<Iv>& Y, bool eq_xy) {
            struct Key { int32_t val; uint8_t kind; int idx; };
            std::vector<Key> keys;
            for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].e, 0, i});
            for (int i = 0; i < (int)Y.size(); ++i) keys.push_back({Y[i].s, 1, i});
            std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                return x.val != y.val ? x.val < y.val : x.kind < y.kind;
            });
            std::vector<int> posY(Y.size());
            TC4Seg<SR> st((int)keys.size());
            for (int p = 0; p < (int)keys.size(); ++p) {
                if (keys[p].kind == 0) st.set_leaf(p, 1, SR::from_w(C[keys[p].idx].w));
                else posY[keys[p].idx] = p;
            }
            struct Ev { int32_t t; int sub, kind, idx; };
            std::vector<Ev> evs;
            for (int i = 0; i < (int)Y.size(); ++i) evs.push_back({Y[i].e, eq_xy ? 8 : 2, 0, i});
            for (int i = 0; i < (int)X.size(); ++i) evs.push_back({X[i].e, 5, 1, i});
            std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                return x.t != y.t ? x.t > y.t : x.sub > y.sub;
            });
            std::vector<Val> gx(X.size(), SR::zero());
            for (const auto& ev : evs) {
                if (ev.kind == 0) st.set_leaf(posY[ev.idx], 0, SR::from_w(Y[ev.idx].w));
                else {
                    int32_t sx = X[ev.idx].s, ex = X[ev.idx].e;
                    int l_gt = (int)(std::upper_bound(keys.begin(), keys.end(), sx, [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                    int r_lt = (int)(std::lower_bound(keys.begin(), keys.end(), ex, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                    Val sub = SR::zero();
                    if (l_gt < r_lt) {
                        sub = SR::add(sub, st.query(l_gt, r_lt).cb);
                        if (0 < l_gt) sub = SR::add(sub, SR::mul(st.query(0, l_gt).c, st.query(l_gt, r_lt).b));
                    }
                    gx[ev.idx] = SR::mul(SR::from_w(X[ev.idx].w), sub);
                }
            }
            std::vector<int32_t> coords;
            for (const auto& x : X) coords.push_back(x.e);
            std::sort(coords.begin(), coords.end());
            coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
            TStaticRangeSeg<SR> seg((int)coords.size());
            for (size_t i = 0; i < X.size(); ++i) {
                int p = (int)(std::lower_bound(coords.begin(), coords.end(), X[i].e) - coords.begin());
                seg.add_at(p, gx[i]);
            }
            for (size_t i = 0; i < V.size(); ++i) {
                int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
                int r = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
                out[i] = SR::add(out[i], seg.query(l, r));
            }
        };
        run_case1(A, B, true);
        run_case1(B, A, false);

        {
            struct Key { int64_t val; uint8_t kind; int idx; };
            std::vector<Key> keys;
            for (int i = 0; i < (int)C.size(); ++i) keys.push_back({-(int64_t)C[i].e, 0, i});
            for (int i = 0; i < (int)A.size(); ++i) keys.push_back({-(int64_t)A[i].s, 1, i});
            for (int i = 0; i < (int)B.size(); ++i) keys.push_back({-(int64_t)B[i].s, 2, i});
            std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                if (x.val != y.val) return x.val < y.val;
                return (x.kind == 0 ? 1 : 0) < (y.kind == 0 ? 1 : 0);
            });
            std::vector<int> posA(A.size()), posB(B.size());
            TC4Seg<SR> st((int)keys.size());
            for (int p = 0; p < (int)keys.size(); ++p) {
                if (keys[p].kind == 0) st.set_leaf(p, 0, SR::from_w(C[keys[p].idx].w));
                else if (keys[p].kind == 1) posA[keys[p].idx] = p;
                else posB[keys[p].idx] = p;
            }
            struct Ev { int32_t t; int sub, kind, idx; };
            std::vector<Ev> evs;
            for (int i = 0; i < (int)A.size(); ++i) evs.push_back({A[i].e, 2, 0, i});
            for (int i = 0; i < (int)B.size(); ++i) evs.push_back({B[i].e, 2, 1, i});
            for (int i = 0; i < (int)V.size(); ++i) evs.push_back({V[i].e, 5, 2, i});
            std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                return x.t != y.t ? x.t > y.t : x.sub > y.sub;
            });
            for (const auto& ev : evs) {
                if (ev.kind == 0) st.set_leaf(posA[ev.idx], 1, SR::from_w(A[ev.idx].w));
                else if (ev.kind == 1) st.set_leaf(posB[ev.idx], 2, SR::from_w(B[ev.idx].w));
                else {
                    int l = (int)(std::upper_bound(keys.begin(), keys.end(), -(int64_t)V[ev.idx].e, [](int64_t v, const Key& k) { return v < k.val; }) - keys.begin());
                    if (l < (int)keys.size()) out[ev.idx] = SR::add(out[ev.idx], st.query(l, (int)keys.size()).cbd);
                }
            }
        }
    }
    // 3. p = A and p = B
    auto run_side_pivot = [&](const std::vector<Iv>& P, int rP, const std::vector<Iv>& O, int rO) {
        {
            std::vector<int32_t> ep(P.size());
            for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
            auto aO = tactive_at_points<SR>(ep, O, false, rO > rP);
            auto aC = tactive_at_points<SR>(ep, C, false, rC > rP);
            std::vector<int32_t> coords = ep;
            std::sort(coords.begin(), coords.end());
            coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
            TStaticRangeSeg<SR> seg((int)coords.size());
            for (size_t i = 0; i < P.size(); ++i) {
                int pos = (int)(std::lower_bound(coords.begin(), coords.end(), P[i].e) - coords.begin());
                seg.add_at(pos, SR::mul(SR::from_w(P[i].w), SR::mul(aO[i], aC[i])));
            }
            for (size_t i = 0; i < V.size(); ++i) {
                int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
                int r = (int)(std::lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
                out[i] = SR::add(out[i], seg.query(l, r));
            }
        }
        if (!has_ab_edge) {
            struct POKey { int32_t val; uint8_t kind; int idx; };
            std::vector<POKey> pok;
            for (int i = 0; i < (int)P.size(); ++i) pok.push_back({P[i].e, 0, i});
            for (int i = 0; i < (int)O.size(); ++i) pok.push_back({O[i].s, 1, i});
            std::sort(pok.begin(), pok.end(), [](const POKey& x, const POKey& y) {
                return x.val != y.val ? x.val < y.val : x.kind < y.kind;
            });
            TC4Seg<SR> poseg((int)pok.size());
            for (int p = 0; p < (int)pok.size(); ++p) {
                if (pok[p].kind == 0) poseg.set_leaf(p, 0, SR::from_w(P[pok[p].idx].w));
                else poseg.set_leaf(p, 1, SR::from_w(O[pok[p].idx].w));
            }
            auto query_po = [&](int32_t Lval, int32_t Rval) -> Val {
                int l = (int)(std::upper_bound(pok.begin(), pok.end(), Lval, [](int32_t v, const POKey& k) { return v < k.val; }) - pok.begin());
                int r = (int)(std::lower_bound(pok.begin(), pok.end(), Rval, [](const POKey& k, int32_t v) { return k.val < v; }) - pok.begin());
                return (l < r) ? poseg.query(l, r).cb : SR::zero();
            };
            {
                std::vector<int32_t> coords;
                for (const auto& x : C) coords.push_back(x.s);
                std::sort(coords.begin(), coords.end());
                coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
                TStaticRangeSeg<SR> seg((int)coords.size());
                struct Ev { int32_t t; int sub, kind, idx; };
                std::vector<Ev> evs;
                for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].e, 8, 0, i});
                for (int i = 0; i < (int)V.size(); ++i) evs.push_back({V[i].e, 5, 1, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t < y.t : x.sub < y.sub; });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) {
                        Val g = SR::mul(SR::from_w(C[ev.idx].w), query_po(C[ev.idx].s, C[ev.idx].e));
                        int p = (int)(std::lower_bound(coords.begin(), coords.end(), C[ev.idx].s) - coords.begin());
                        seg.add_at(p, g);
                    } else {
                        int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[ev.idx].s) - coords.begin());
                        out[ev.idx] = SR::add(out[ev.idx], seg.query(l, (int)coords.size()));
                    }
                }
            }
            {
                std::vector<int32_t> coords;
                for (const auto& x : C) coords.push_back(x.e);
                std::sort(coords.begin(), coords.end());
                coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
                TStaticRangeSeg<SR> seg((int)coords.size());
                struct Ev { int32_t t; int sub, kind, idx; };
                std::vector<Ev> evs;
                for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].s, 2, 0, i});
                for (int i = 0; i < (int)V.size(); ++i) evs.push_back({V[i].s, 5, 1, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t < y.t : x.sub < y.sub; });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) {
                        int p = (int)(std::lower_bound(coords.begin(), coords.end(), C[ev.idx].e) - coords.begin());
                        seg.add_at(p, SR::from_w(C[ev.idx].w));
                    } else {
                        int l = (int)(std::lower_bound(coords.begin(), coords.end(), V[ev.idx].e) - coords.begin());
                        Val cov = seg.query(l, (int)coords.size());
                        out[ev.idx] = SR::add(out[ev.idx], SR::mul(cov, query_po(V[ev.idx].s, V[ev.idx].e)));
                    }
                }
            }
            {
                struct Key { int32_t val; uint8_t kind; int idx; };
                std::vector<Key> keys;
                for (int i = 0; i < (int)P.size(); ++i) keys.push_back({P[i].e, 0, i});
                for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].s, 1, i});
                for (int i = 0; i < (int)O.size(); ++i) keys.push_back({O[i].s, 2, i});
                std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                    return x.val != y.val ? x.val < y.val : x.kind < y.kind;
                });
                std::vector<int> posC(C.size());
                TChain5Seg<SR> st((int)keys.size());
                for (int p = 0; p < (int)keys.size(); ++p) {
                    if (keys[p].kind == 0) st.set_leaf(p, 1, SR::from_w(P[keys[p].idx].w));
                    else if (keys[p].kind == 1) posC[keys[p].idx] = p;
                    else st.set_leaf(p, 2, SR::from_w(O[keys[p].idx].w));
                }
                struct Ev { int32_t t; int sub, kind, idx; };
                std::vector<Ev> evs;
                for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].e, 8, 0, i});
                for (int i = 0; i < (int)V.size(); ++i) evs.push_back({V[i].e, 5, 1, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) st.set_leaf(posC[ev.idx], 0, SR::from_w(C[ev.idx].w));
                    else {
                        int l = (int)(std::upper_bound(keys.begin(), keys.end(), V[ev.idx].s, [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                        int r = (int)(std::lower_bound(keys.begin(), keys.end(), V[ev.idx].e, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                        if (l < r) out[ev.idx] = SR::add(out[ev.idx], st.query(l, r).dp[0][2]);
                    }
                }
            }
            {
                struct Key { int32_t val; uint8_t kind; int idx; };
                std::vector<Key> keys;
                for (int i = 0; i < (int)P.size(); ++i) keys.push_back({P[i].e, 0, i});
                for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].e, 1, i});
                for (int i = 0; i < (int)O.size(); ++i) keys.push_back({O[i].s, 2, i});
                std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                    return x.val != y.val ? x.val < y.val : x.kind < y.kind;
                });
                std::vector<int> posP(P.size()), posC(C.size());
                TChain5Seg<SR> st((int)keys.size());
                for (int p = 0; p < (int)keys.size(); ++p) {
                    if (keys[p].kind == 0) { posP[keys[p].idx] = p; st.set_leaf(p, 0, SR::from_w(P[keys[p].idx].w)); }
                    else if (keys[p].kind == 1) posC[keys[p].idx] = p;
                    else st.set_leaf(p, 1, SR::from_w(O[keys[p].idx].w));
                }
                struct Ev { int32_t t; int sub, kind, idx; };
                std::vector<Ev> evs;
                for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].s, 2, 0, i});
                for (int i = 0; i < (int)P.size(); ++i) evs.push_back({P[i].e, 3, 1, i});
                for (int i = 0; i < (int)V.size(); ++i) evs.push_back({V[i].s, 5, 2, i});
                std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t < y.t : x.sub < y.sub; });
                for (const auto& ev : evs) {
                    if (ev.kind == 0) st.set_leaf(posC[ev.idx], 2, SR::from_w(C[ev.idx].w));
                    else if (ev.kind == 1) st.set_leaf(posP[ev.idx], 0, SR::zero());
                    else {
                        int r = (int)(std::lower_bound(keys.begin(), keys.end(), V[ev.idx].e, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                        if (0 < r) out[ev.idx] = SR::add(out[ev.idx], st.query(0, r).dp[0][2]);
                    }
                }
            }
        }
    };
    run_side_pivot(A, rA, B, rB);
    run_side_pivot(B, rB, A, rA);
    return out;
}

template <typename SR>
static inline typename SR::Val diamond_sr_exact(const std::array<std::vector<Iv>, 4>& R) {
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty()) return SR::zero();
    auto marg = tc4_or_k4e_deg2_marginal<SR>(R[0], R[1], R[3], R[2], true);
    typename SR::Val ans = SR::zero();
    for (size_t i = 0; i < R[0].size(); ++i) {
        ans = SR::add(ans, SR::mul(SR::from_w(R[0][i].w), marg[i]));
    }
    return ans;
}

static inline TropVal trop_diamond_exact(const std::array<std::vector<Iv>, 4>& raw) {
    std::array<std::vector<Iv>, 4> R;
    for (int k = 0; k < 4; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
    }
    return tv_to_i64(diamond_sr_exact<ATropSR>(R));
}

// ============================================================================
// 2. K_{2,3} Zero-Subtraction Solver: U={0,1}, V={2,3,4}
// ============================================================================
template <typename SR>
struct TK23U1PivotSeg { // L={U_other} (1 bit), R={V0,V1,V2} (3 bits) => max(L) < min(R)
    using Val = typename SR::Val;
    struct Node {
        Val dp[2][8];
        Node() {
            for (int a = 0; a < 2; ++a)
                for (int b = 0; b < 8; ++b) dp[a][b] = SR::zero();
            dp[0][0] = SR::one();
        }
    };
    int sz;
    std::vector<Node> tr;
    explicit TK23U1PivotSeg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        for (int b = 0; b < 8; ++b) {
            Val v0 = SR::zero();
            for (int sub = b;; sub = (sub - 1) & b) {
                v0 = SR::add(v0, SR::mul(L.dp[0][sub], R.dp[0][b ^ sub]));
                if (sub == 0) break;
            }
            P.dp[0][b] = v0;

            Val v1 = R.dp[1][b]; // aL=0, aR=1 requires bL=0; L.dp[0][0] == one()
            for (int sub = b;; sub = (sub - 1) & b) {
                v1 = SR::add(v1, SR::mul(L.dp[1][sub], R.dp[0][b ^ sub]));
                if (sub == 0) break;
            }
            P.dp[1][b] = v1;
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, Val val) {
        int u = pos + sz;
        if (is_left) tr[u].dp[1][0] = val;
        else tr[u].dp[0][1 << bit_idx] = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].dp[1][7]; }
};

template <typename SR>
struct TK23VPivotSeg { // L={V_a,V_b} (2 bits), R={U0,U1} (2 bits) => max(L) < min(R)
    using Val = typename SR::Val;
    struct Node {
        Val dp[4][4];
        Node() {
            for (int a = 0; a < 4; ++a)
                for (int b = 0; b < 4; ++b) dp[a][b] = SR::zero();
            dp[0][0] = SR::one();
        }
    };
    int sz;
    std::vector<Node> tr;
    explicit TK23VPivotSeg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, Node{});
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        for (int a = 0; a < 4; ++a)
            for (int b = 0; b < 4; ++b) P.dp[a][b] = SR::zero();
        for (int aL = 0; aL < 4; ++aL) {
            int remA = 3 ^ aL;
            for (int aR = remA;; aR = (aR - 1) & remA) {
                for (int bL = 0; bL < 4; ++bL) {
                    if (bL != 0 && aR != 0) continue; // all L must precede all R
                    Val lv = L.dp[aL][bL];
                    if (SR::is_zero(lv)) continue;
                    int remB = 3 ^ bL;
                    for (int bR = remB;; bR = (bR - 1) & remB) {
                        P.dp[aL | aR][bL | bR] = SR::add(P.dp[aL | aR][bL | bR], SR::mul(lv, R.dp[aR][bR]));
                        if (bR == 0) break;
                    }
                }
                if (aR == 0) break;
            }
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, Val val) {
        int u = pos + sz;
        if (is_left) tr[u].dp[1 << bit_idx][0] = val;
        else tr[u].dp[0][1 << bit_idx] = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].dp[3][3]; }
};

template <typename SR>
static typename SR::Val tk23_u_pivot(const std::vector<Iv>& Up, const std::vector<Iv>& Uo,
                                     const std::vector<Iv>& V0, const std::vector<Iv>& V1, const std::vector<Iv>& V2,
                                     int rUp, int rUo, int rV0, int rV1, int rV2) {
    using Val = typename SR::Val;
    if (Up.empty() || Uo.empty() || V0.empty() || V1.empty() || V2.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; }; // 0..2=V.e, 3=Uo.s (on tie V.e before Uo.s => Uo.s < V.e strictly!)
    std::vector<Key> keys;
    keys.reserve(V0.size() + V1.size() + V2.size() + Uo.size());
    for (int i = 0; i < (int)V0.size(); ++i) keys.push_back({V0[i].e, 0, i});
    for (int i = 0; i < (int)V1.size(); ++i) keys.push_back({V1[i].e, 1, i});
    for (int i = 0; i < (int)V2.size(); ++i) keys.push_back({V2[i].e, 2, i});
    for (int i = 0; i < (int)Uo.size(); ++i) keys.push_back({Uo[i].s, 3, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 3) ? 1 : 0) < ((y.kind == 3) ? 1 : 0);
    });
    std::vector<int> posV0(V0.size()), posV1(V1.size()), posV2(V2.size()), posUo(Uo.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posV0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posV1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posV2[keys[p].idx] = p;
        else posUo[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(Up.size() + Uo.size() + 2 * (V0.size() + V1.size() + V2.size()));
    for (size_t i = 0; i < Uo.size(); ++i) {
        evs.push_back({Uo[i].e, rUo > rUp ? 8 : 2, 10, posUo[i], SR::from_w(Uo[i].w)});
    }
    const std::vector<Iv>* Vs[3] = {&V0, &V1, &V2};
    int rVs[3] = {rV0, rV1, rV2};
    const std::vector<int>* pVs[3] = {&posV0, &posV1, &posV2};
    for (int k = 0; k < 3; ++k) {
        for (size_t i = 0; i < Vs[k]->size(); ++i) {
            evs.push_back({(*Vs[k])[i].e, rVs[k] > rUp ? 8 : 2, 1 + k, (*pVs[k])[i], SR::from_w((*Vs[k])[i].w)});
            evs.push_back({(*Vs[k])[i].s, 10, -(1 + k), (*pVs[k])[i], SR::zero()});
        }
    }
    for (const auto& x : Up) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    TK23U1PivotSeg<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind == 10) st.set_leaf(ev.pos, 1, 0, ev.w);
        else if (ev.kind > 0) st.set_leaf(ev.pos, 0, ev.kind - 1, ev.w);
        else st.set_leaf(ev.pos, 0, (-ev.kind) - 1, SR::zero());
    }
    return ans;
}

template <typename SR>
static typename SR::Val tk23_v_pivot(const std::vector<Iv>& Vp, const std::vector<Iv>& Vo0, const std::vector<Iv>& Vo1,
                                     const std::vector<Iv>& U0, const std::vector<Iv>& U1,
                                     int rVp, int rVo0, int rVo1, int rU0, int rU1) {
    using Val = typename SR::Val;
    if (Vp.empty() || Vo0.empty() || Vo1.empty() || U0.empty() || U1.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; }; // 0,1=U.e, 2,3=Vo.s (tie U.e before Vo.s)
    std::vector<Key> keys;
    keys.reserve(U0.size() + U1.size() + Vo0.size() + Vo1.size());
    for (int i = 0; i < (int)U0.size(); ++i) keys.push_back({U0[i].e, 0, i});
    for (int i = 0; i < (int)U1.size(); ++i) keys.push_back({U1[i].e, 1, i});
    for (int i = 0; i < (int)Vo0.size(); ++i) keys.push_back({Vo0[i].s, 2, i});
    for (int i = 0; i < (int)Vo1.size(); ++i) keys.push_back({Vo1[i].s, 3, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind >= 2) ? 1 : 0) < ((y.kind >= 2) ? 1 : 0);
    });
    std::vector<int> posU0(U0.size()), posU1(U1.size()), posL0(Vo0.size()), posL1(Vo1.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posU0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posU1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posL0[keys[p].idx] = p;
        else posL1[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(Vp.size() + Vo0.size() + Vo1.size() + 2 * (U0.size() + U1.size()));
    for (size_t i = 0; i < Vo0.size(); ++i) evs.push_back({Vo0[i].e, rVo0 > rVp ? 8 : 2, 10, posL0[i], SR::from_w(Vo0[i].w)});
    for (size_t i = 0; i < Vo1.size(); ++i) evs.push_back({Vo1[i].e, rVo1 > rVp ? 8 : 2, 11, posL1[i], SR::from_w(Vo1[i].w)});
    const std::vector<Iv>* Us[2] = {&U0, &U1};
    int rUs[2] = {rU0, rU1};
    const std::vector<int>* pUs[2] = {&posU0, &posU1};
    for (int k = 0; k < 2; ++k) {
        for (size_t i = 0; i < Us[k]->size(); ++i) {
            evs.push_back({(*Us[k])[i].e, rUs[k] > rVp ? 8 : 2, 1 + k, (*pUs[k])[i], SR::from_w((*Us[k])[i].w)});
            evs.push_back({(*Us[k])[i].s, 10, -(1 + k), (*pUs[k])[i], SR::zero()});
        }
    }
    for (const auto& x : Vp) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    TK23VPivotSeg<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind == 10) st.set_leaf(ev.pos, 1, 0, ev.w);
        else if (ev.kind == 11) st.set_leaf(ev.pos, 1, 1, ev.w);
        else if (ev.kind > 0) st.set_leaf(ev.pos, 0, ev.kind - 1, ev.w);
        else st.set_leaf(ev.pos, 0, (-ev.kind) - 1, SR::zero());
    }
    return ans;
}

template <typename SR>
static inline typename SR::Val k23_sr_exact(const std::array<std::vector<Iv>, 5>& R) {
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty() || R[4].empty()) return SR::zero();
    typename SR::Val ans = SR::zero();
    ans = SR::add(ans, tk23_u_pivot<SR>(R[0], R[1], R[2], R[3], R[4], 0, 1, 2, 3, 4));
    ans = SR::add(ans, tk23_u_pivot<SR>(R[1], R[0], R[2], R[3], R[4], 1, 0, 2, 3, 4));
    ans = SR::add(ans, tk23_v_pivot<SR>(R[2], R[3], R[4], R[0], R[1], 2, 3, 4, 0, 1));
    ans = SR::add(ans, tk23_v_pivot<SR>(R[3], R[2], R[4], R[0], R[1], 3, 2, 4, 0, 1));
    ans = SR::add(ans, tk23_v_pivot<SR>(R[4], R[2], R[3], R[0], R[1], 4, 2, 3, 0, 1));
    return ans;
}

static inline TropVal trop_k23_exact(const std::array<std::vector<Iv>, 5>& raw) {
    std::array<std::vector<Iv>, 5> R;
    for (int k = 0; k < 5; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
    }
    return tv_to_i64(k23_sr_exact<ATropSR>(R));
}

// ============================================================================
// 3. Open #1 (K_{3,3} - e): 0=U, 1=A1, 2=A2, 3=B1, 4=B2, 5=V
// ============================================================================
template <typename SR>
static inline typename SR::Val open1_k33e_sr_exact(const std::array<std::vector<Iv>, 6>& R) {
    using Val = typename SR::Val;
    const auto &U = R[0], &A1 = R[1], &A2 = R[2], &B1 = R[3], &B2 = R[4], &V = R[5];
    if (U.empty() || A1.empty() || A2.empty() || B1.empty() || B2.empty() || V.empty()) return SR::zero();
    const int rU = 0, rA1 = 1, rA2 = 2, rB1 = 3, rB2 = 4, rV = 5;
    Val ans = SR::zero();

    ans = SR::add(ans, tasym23_role<SR>(A1, A2, V, U, B1, B2, rA1, rA2, rV, rU, rB1, rB2));
    ans = SR::add(ans, tasym23_role<SR>(A2, A1, V, U, B1, B2, rA2, rA1, rV, rU, rB1, rB2));
    ans = SR::add(ans, tasym23_role<SR>(B1, B2, U, V, A1, A2, rB1, rB2, rU, rV, rA1, rA2));
    ans = SR::add(ans, tasym23_role<SR>(B2, B1, U, V, A1, A2, rB2, rB1, rU, rV, rA1, rA2));

    auto end_pivot = [&](const std::vector<Iv>& End, int rEnd,
                         const std::vector<Iv>& X1, int rX1, const std::vector<Iv>& X2, int rX2,
                         const std::vector<Iv>& Y1, int rY1, const std::vector<Iv>& Y2, int rY2,
                         const std::vector<Iv>& Far, int rFar) -> Val {
        Val sub = thelly_pivot<SR>(End, rEnd, {&X1, &X2, &Y1, &Y2, &Far}, {rX1, rX2, rY1, rY2, rFar});
        {
            std::vector<int32_t> sy1(Y1.size());
            for (size_t i = 0; i < Y1.size(); ++i) sy1[i] = Y1[i].s;
            auto aY2 = tactive_at_points<SR>(sy1, Y2, rY2 < rY1, false);
            auto aF = tactive_at_points<SR>(sy1, Far, rFar < rY1, false);
            std::vector<Val> wy1(Y1.size());
            for (size_t i = 0; i < Y1.size(); ++i) wy1[i] = SR::mul(SR::from_w(Y1[i].w), SR::mul(aY2[i], aF[i]));
            sub = SR::add(sub, tc4_role<SR>(End, traw_w_sr<SR>(End), X1, X2, Y1, wy1, rEnd, rX1, rX2, rY1, true));
        }
        {
            std::vector<int32_t> sy2(Y2.size());
            for (size_t i = 0; i < Y2.size(); ++i) sy2[i] = Y2[i].s;
            auto aY1 = tactive_at_points<SR>(sy2, Y1, rY1 < rY2, false);
            auto aF = tactive_at_points<SR>(sy2, Far, rFar < rY2, false);
            std::vector<Val> wy2(Y2.size());
            for (size_t i = 0; i < Y2.size(); ++i) wy2[i] = SR::mul(SR::from_w(Y2[i].w), SR::mul(aY1[i], aF[i]));
            sub = SR::add(sub, tc4_role<SR>(End, traw_w_sr<SR>(End), X1, X2, Y2, wy2, rEnd, rX1, rX2, rY2, true));
        }
        sub = SR::add(sub, tchain23_role<SR>(End, Y1, Y2, Far, X1, X2, rEnd, rY1, rY2, rFar, rX1, rX2));
        sub = SR::add(sub, tchain23_role<SR>(End, Y2, Y1, Far, X1, X2, rEnd, rY2, rY1, rFar, rX1, rX2));
        sub = SR::add(sub, tz3b2<SR>(End, X1, X2, Far, Y1, Y2));
        sub = SR::add(sub, tz3b2<SR>(End, X1, X2, Far, Y2, Y1));
        {
            std::vector<int32_t> sf(Far.size());
            for (size_t i = 0; i < Far.size(); ++i) sf[i] = Far[i].s;
            auto aY1 = tactive_at_points<SR>(sf, Y1, rY1 < rFar, false);
            auto aY2 = tactive_at_points<SR>(sf, Y2, rY2 < rFar, false);
            std::vector<Val> wf(Far.size());
            for (size_t i = 0; i < Far.size(); ++i) wf[i] = SR::mul(SR::from_w(Far[i].w), SR::mul(aY1[i], aY2[i]));
            sub = SR::add(sub, tc4_role<SR>(End, traw_w_sr<SR>(End), X1, X2, Far, wf, rEnd, rX1, rX2, rFar, true));
        }
        {
            auto wX1 = tc4_role_per_a<SR>(X1, traw_w_sr<SR>(X1), Y1, Y2, Far, traw_w_sr<SR>(Far), rX1, rY1, rY2, rFar, true);
            sub = SR::add(sub, tordered_pair_active<SR>(End, traw_w_sr<SR>(End), rEnd, X1, wX1, rX1, X2, traw_w_sr<SR>(X2), rX2));
            auto wX2 = tc4_role_per_a<SR>(X2, traw_w_sr<SR>(X2), Y1, Y2, Far, traw_w_sr<SR>(Far), rX2, rY1, rY2, rFar, true);
            sub = SR::add(sub, tordered_pair_active<SR>(End, traw_w_sr<SR>(End), rEnd, X2, wX2, rX2, X1, traw_w_sr<SR>(X1), rX1));
        }
        return sub;
    };

    ans = SR::add(ans, end_pivot(U, rU, A1, rA1, A2, rA2, B1, rB1, B2, rB2, V, rV));
    ans = SR::add(ans, end_pivot(V, rV, B1, rB1, B2, rB2, A1, rA1, A2, rA2, U, rU));
    return ans;
}

static inline TropVal trop_open1_exact(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<Iv>, 6> R;
    for (int k = 0; k < 6; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
    }
    return tv_to_i64(open1_k33e_sr_exact<ATropSR>(R));
}

// ============================================================================
// 4. Open #4 ((P3 + K1) vee bar(K2)): 0=Z, 1=U1, 2=U2, 3=A, 4=B, 5=C (P3=(A,C,B))
// ============================================================================
template <typename SR>
static inline typename SR::Val open4_p3k1_ik2_sr_exact(const std::array<std::vector<Iv>, 6>& R) {
    using Val = typename SR::Val;
    const auto &Z = R[0], &U1 = R[1], &U2 = R[2], &A = R[3], &B = R[4], &C = R[5];
    if (Z.empty() || U1.empty() || U2.empty() || A.empty() || B.empty() || C.empty()) return SR::zero();
    const int rZ = 0, rU1 = 1, rU2 = 2, rC = 3, rA = 4, rB = 5;
    Val ans = SR::zero();

    ans = SR::add(ans, tk14_role<SR>(U1, U2, {&Z, &A, &B, &C}, rU1, rU2, {rZ, rA, rB, rC}));
    ans = SR::add(ans, tk14_role<SR>(U2, U1, {&Z, &A, &B, &C}, rU2, rU1, {rZ, rA, rB, rC}));
    {
        std::vector<int32_t> ec(C.size());
        for (size_t i = 0; i < C.size(); ++i) ec[i] = C[i].e;
        auto aA = tactive_at_points<SR>(ec, A, false, rA > rC);
        auto aB = tactive_at_points<SR>(ec, B, false, rB > rC);
        std::vector<Val> cw(C.size());
        for (size_t i = 0; i < C.size(); ++i) cw[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aA[i], aB[i]));
        ans = SR::add(ans, tc4_role<SR>(C, cw, U1, U2, Z, traw_w_sr<SR>(Z), rC, rU1, rU2, rZ, false));
    }
    ans = SR::add(ans, tasym23_role<SR>(A, B, Z, C, U1, U2, rA, rB, rZ, rC, rU1, rU2));
    ans = SR::add(ans, tasym23_role<SR>(B, A, Z, C, U1, U2, rB, rA, rZ, rC, rU1, rU2));
    ans = SR::add(ans, thelly_pivot<SR>(Z, rZ, {&U1, &U2, &A, &B, &C}, {rU1, rU2, rA, rB, rC}));
    {
        std::vector<int32_t> sc(C.size());
        for (size_t i = 0; i < C.size(); ++i) sc[i] = C[i].s;
        auto aA = tactive_at_points<SR>(sc, A, false, false);
        auto aB = tactive_at_points<SR>(sc, B, false, false);
        std::vector<Val> wc(C.size());
        for (size_t i = 0; i < C.size(); ++i) wc[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aA[i], aB[i]));
        ans = SR::add(ans, tc4_role<SR>(Z, traw_w_sr<SR>(Z), U1, U2, C, wc, rZ, rU1, rU2, rC, true));
    }
    {
        std::vector<int32_t> sa(A.size());
        for (size_t i = 0; i < A.size(); ++i) sa[i] = A[i].s;
        auto aC = tactive_at_points<SR>(sa, C, true, false);
        auto aB = tactive_at_points<SR>(sa, B, false, false);
        std::vector<Val> wa(A.size());
        for (size_t i = 0; i < A.size(); ++i) wa[i] = SR::mul(SR::from_w(A[i].w), SR::mul(aC[i], aB[i]));
        ans = SR::add(ans, tc4_role<SR>(Z, traw_w_sr<SR>(Z), U1, U2, A, wa, rZ, rU1, rU2, rA, true));
    }
    {
        std::vector<int32_t> sb(B.size());
        for (size_t i = 0; i < B.size(); ++i) sb[i] = B[i].s;
        auto aC = tactive_at_points<SR>(sb, C, true, false);
        auto aA = tactive_at_points<SR>(sb, A, true, false);
        std::vector<Val> wb(B.size());
        for (size_t i = 0; i < B.size(); ++i) wb[i] = SR::mul(SR::from_w(B[i].w), SR::mul(aC[i], aA[i]));
        ans = SR::add(ans, tc4_role<SR>(Z, traw_w_sr<SR>(Z), U1, U2, B, wb, rZ, rU1, rU2, rB, true));
    }
    ans = SR::add(ans, tchain23_role<SR>(Z, B, A, C, U1, U2, rZ, rB, rA, rC, rU1, rU2));
    ans = SR::add(ans, tchain23_role<SR>(Z, A, B, C, U1, U2, rZ, rA, rB, rC, rU1, rU2));
    ans = SR::add(ans, tz3b2<SR>(Z, U1, U2, C, B, A));
    ans = SR::add(ans, tz3b2<SR>(Z, U1, U2, C, A, B));
    return ans;
}

static inline TropVal trop_open4_exact(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<Iv>, 6> R;
    for (int k = 0; k < 6; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
    }
    return tv_to_i64(open4_p3k1_ik2_sr_exact<ATropSR>(R));
}

// ============================================================================
// 5. Block-Cut Tree (C4 + K3) Zero-Subtraction Solver:
//    Cut vertex 0 joins C4=(0,1,3,2) [edges (0,1),(0,2),(1,3),(2,3)] and K3=(0,4,5)
// ============================================================================
template <typename SR>
static std::vector<typename SR::Val> tk3_marginal(const std::vector<Iv>& V,
                                                  const std::vector<Iv>& A,
                                                  const std::vector<Iv>& B) {
    using Val = typename SR::Val;
    std::vector<Val> out(V.size(), SR::zero());
    if (V.empty() || A.empty() || B.empty()) return out;
    std::vector<int32_t> ev_pts(V.size());
    for (size_t i = 0; i < V.size(); ++i) ev_pts[i] = V[i].e;
    auto actA = tactive_at_points<SR>(ev_pts, A, false, true);
    auto actB = tactive_at_points<SR>(ev_pts, B, false, true);
    for (size_t i = 0; i < V.size(); ++i) out[i] = SR::add(out[i], SR::mul(actA[i], actB[i]));
    {
        std::vector<int32_t> ea_pts(A.size());
        for (size_t i = 0; i < A.size(); ++i) ea_pts[i] = A[i].e;
        auto b_at_a = tactive_at_points<SR>(ea_pts, B, false, true);
        std::vector<int32_t> coords = ea_pts;
        std::sort(coords.begin(), coords.end());
        coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
        TStaticRangeSeg<SR> seg((int)coords.size());
        for (size_t i = 0; i < A.size(); ++i) {
            int pos = (int)(std::lower_bound(coords.begin(), coords.end(), A[i].e) - coords.begin());
            seg.add_at(pos, SR::mul(SR::from_w(A[i].w), b_at_a[i]));
        }
        for (size_t i = 0; i < V.size(); ++i) {
            int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
            int r = (int)(std::lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
            out[i] = SR::add(out[i], seg.query(l, r));
        }
    }
    {
        std::vector<int32_t> eb_pts(B.size());
        for (size_t i = 0; i < B.size(); ++i) eb_pts[i] = B[i].e;
        auto a_at_b = tactive_at_points<SR>(eb_pts, A, false, false);
        std::vector<int32_t> coords = eb_pts;
        std::sort(coords.begin(), coords.end());
        coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
        TStaticRangeSeg<SR> seg((int)coords.size());
        for (size_t i = 0; i < B.size(); ++i) {
            int pos = (int)(std::lower_bound(coords.begin(), coords.end(), B[i].e) - coords.begin());
            seg.add_at(pos, SR::mul(SR::from_w(B[i].w), a_at_b[i]));
        }
        for (size_t i = 0; i < V.size(); ++i) {
            int l = (int)(std::upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
            int r = (int)(std::lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
            out[i] = SR::add(out[i], seg.query(l, r));
        }
    }
    return out;
}

template <typename SR>
static inline typename SR::Val bct_c4_k3_sr_exact(const std::array<std::vector<Iv>, 6>& R) {
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty() || R[4].empty() || R[5].empty()) {
        return SR::zero();
    }
    auto m_c4 = tc4_or_k4e_deg2_marginal<SR>(R[0], R[1], R[2], R[3], false);
    auto m_k3 = tk3_marginal<SR>(R[0], R[4], R[5]);
    typename SR::Val ans = SR::zero();
    for (size_t i = 0; i < R[0].size(); ++i) {
        ans = SR::add(ans, SR::mul(SR::from_w(R[0][i].w), SR::mul(m_c4[i], m_k3[i])));
    }
    return ans;
}

static inline TropVal trop_bct_c4_k3_exact(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<Iv>, 6> R;
    for (int k = 0; k < 6; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
    }
    return tv_to_i64(bct_c4_k3_sr_exact<ATropSR>(R));
}

// ============================================================================
// StaticMaxEndIndex+DFS Baseline for Arbitrary Tropical Patterns (with timeout)
// Note: consolidates identical (s,e) per role keeping max weight, builds
// StaticMaxEndIndex interval overlap index per role, and runs DFS over vertex
// order 0..K-1 with exact ATropSR accumulation.
// ============================================================================
template <size_t K>
static inline TropVal static_max_end_dfs_trop_pattern(const std::array<std::vector<Iv>, K>& raw,
                                                       const std::vector<std::pair<int, int>>& edges,
                                                       double timeout_sec,
                                                       bool& out_timed_out) {
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    out_timed_out = false;
    std::array<std::vector<Iv>, K> R;
    for (size_t k = 0; k < K; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
        std::sort(R[k].begin(), R[k].end(), [](const Iv& a, const Iv& b) {
            return a.s != b.s ? a.s < b.s : a.e < b.e;
        });
    }
    std::vector<std::vector<int>> prev_nbr(K);
    for (auto [u, v] : edges) {
        if (u < v) prev_nbr[v].push_back(u);
        else if (v < u) prev_nbr[u].push_back(v);
    }
    std::array<cyclicfaq_v3::StaticMaxEndIndex, K> idx;
    std::array<std::vector<cyclicfaq_v3::IvClass>, K> RC;
    for (size_t k = 0; k < K; ++k) {
        RC[k].resize(R[k].size());
        for (size_t i = 0; i < R[k].size(); ++i) {
            RC[k][i] = cyclicfaq_v3::IvClass{R[k][i].s, R[k][i].e, 1, R[k][i].w};
        }
        idx[k].build(cyclicfaq_v3::Span<const cyclicfaq_v3::IvClass>(RC[k]));
    }
    std::array<int, K> chosen{};
    uint64_t ticks = 0;
    TropVal128 best{false, 0};
    auto ov_local = [](const Iv& a, const Iv& b) -> bool {
        return std::max(a.s, b.s) < std::min(a.e, b.e);
    };
    auto deadline_check = [&]() -> bool {
        if ((++ticks & 1023ULL) == 0ULL) {
            double sec = std::chrono::duration<double>(clock::now() - t0).count();
            if (sec >= timeout_sec) {
                out_timed_out = true;
                return true;
            }
        }
        return false;
    };
    std::function<void(size_t, TropVal128)> dfs = [&](size_t d, TropVal128 acc) {
        if (out_timed_out) return;
        if (d == K) {
            best = tv128_max(best, acc);
            return;
        }
        if (prev_nbr[d].empty()) {
            for (int i = 0; i < (int)R[d].size(); ++i) {
                if (deadline_check()) return;
                chosen[d] = i;
                dfs(d + 1, ATropSR::mul(acc, ATropSR::from_w(R[d][i].w)));
                if (out_timed_out) return;
            }
        } else {
            int p = prev_nbr[d][0];
            const Iv& anchor = R[p][chosen[p]];
            idx[d].for_each_overlap(anchor.s, anchor.e, [&](int i) {
                if (out_timed_out) return;
                if (deadline_check()) return;
                for (size_t q = 1; q < prev_nbr[d].size(); ++q) {
                    int u = prev_nbr[d][q];
                    if (!ov_local(R[u][chosen[u]], R[d][i])) return;
                }
                chosen[d] = i;
                dfs(d + 1, ATropSR::mul(acc, ATropSR::from_w(R[d][i].w)));
            });
        }
    };
    dfs(0, ATropSR::one());
    return tv_to_i64(best);
}

// Hybrid sparse-DFS + dense exact semiring sweep with deterministic O(N log N) work budget
template <size_t K>
static inline TropVal static_max_end_dfs_trop_budgeted(const std::array<std::vector<Iv>, K>& raw,
                                                       const std::vector<std::pair<int, int>>& edges,
                                                       uint64_t work_budget,
                                                       bool& out_budget_abort) {
    out_budget_abort = false;
    std::array<std::vector<Iv>, K> R;
    for (size_t k = 0; k < K; ++k) {
        if (raw[k].empty()) return TropVal{false, 0};
        R[k] = consolidate_trop_se(raw[k]);
        std::sort(R[k].begin(), R[k].end(), [](const Iv& a, const Iv& b) {
            return a.s != b.s ? a.s < b.s : a.e < b.e;
        });
    }

    // Connected greedy vertex ordering starting from smallest consolidated relation
    bool adj[K][K] = {};
    for (auto [u, v] : edges) {
        adj[u][v] = true;
        adj[v][u] = true;
    }
    std::array<int, K> order{};
    bool used[K] = {};
    int first_v = 0;
    for (size_t k = 1; k < K; ++k) {
        if (R[k].size() < R[first_v].size()) first_v = (int)k;
    }
    order[0] = first_v;
    used[first_v] = true;
    for (size_t d = 1; d < K; ++d) {
        int best_v = -1, best_deg = -1;
        for (int v = 0; v < (int)K; ++v) {
            if (used[v]) continue;
            int deg_prev = 0;
            for (size_t q = 0; q < d; ++q) if (adj[v][order[q]]) deg_prev++;
            if (deg_prev > 0 && (deg_prev > best_deg || (deg_prev == best_deg && R[v].size() < R[best_v].size()))) {
                best_deg = deg_prev;
                best_v = v;
            }
        }
        if (best_v < 0) {
            for (int v = 0; v < (int)K; ++v) {
                if (!used[v] && (best_v < 0 || R[v].size() < R[best_v].size())) best_v = v;
            }
        }
        order[d] = best_v;
        used[best_v] = true;
    }

    std::vector<std::vector<int>> prev_nbr(K);
    for (size_t d = 1; d < K; ++d) {
        int vd = order[d];
        for (size_t q = 0; q < d; ++q) {
            if (adj[vd][order[q]]) prev_nbr[d].push_back((int)q);
        }
    }

    std::array<cyclicfaq_v3::StaticMaxEndIndex, K> idx;
    std::array<std::vector<cyclicfaq_v3::IvClass>, K> RC;
    for (size_t k = 0; k < K; ++k) {
        RC[k].resize(R[k].size());
        for (size_t i = 0; i < R[k].size(); ++i) {
            RC[k][i] = cyclicfaq_v3::IvClass{R[k][i].s, R[k][i].e, 1, R[k][i].w};
        }
        idx[k].build(cyclicfaq_v3::Span<const cyclicfaq_v3::IvClass>(RC[k]));
    }

    std::array<int, K> chosen{};
    uint64_t work_ops = 0;
    TropVal128 best{false, 0};
    auto ov_local = [](const Iv& a, const Iv& b) -> bool {
        return std::max(a.s, b.s) < std::min(a.e, b.e);
    };
    std::function<void(size_t, TropVal128)> dfs = [&](size_t d, TropVal128 acc) {
        if (out_budget_abort) return;
        if (d == K) {
            best = tv128_max(best, acc);
            return;
        }
        const int vd = order[d];
        if (prev_nbr[d].empty()) {
            for (int i = 0; i < (int)R[vd].size(); ++i) {
                if (++work_ops > work_budget) { out_budget_abort = true; return; }
                chosen[d] = i;
                dfs(d + 1, ATropSR::mul(acc, ATropSR::from_w(R[vd][i].w)));
                if (out_budget_abort) return;
            }
        } else {
            int p_pos = prev_nbr[d][0];
            int p_v = order[p_pos];
            const Iv& anchor = R[p_v][chosen[p_pos]];
            idx[vd].for_each_overlap(anchor.s, anchor.e, [&](int i) {
                if (out_budget_abort) return;
                if (++work_ops > work_budget) { out_budget_abort = true; return; }
                for (size_t q = 1; q < prev_nbr[d].size(); ++q) {
                    int upos = prev_nbr[d][q];
                    if (!ov_local(R[order[upos]][chosen[upos]], R[vd][i])) return;
                }
                chosen[d] = i;
                dfs(d + 1, ATropSR::mul(acc, ATropSR::from_w(R[vd][i].w)));
            });
        }
    };
    dfs(0, ATropSR::one());
    return out_budget_abort ? TropVal{false, 0} : tv_to_i64(best);
}

static inline TropVal trop_diamond_hybrid(const std::array<std::vector<Iv>, 4>& raw,
                                          bool* out_fell_back = nullptr) {
    static const std::vector<std::pair<int, int>> E_DIA = {{0,1},{1,2},{2,3},{3,0},{1,3}};
    size_t n_tot = raw[0].size() + raw[1].size() + raw[2].size() + raw[3].size();
    uint64_t budget = std::max<uint64_t>(4096ULL, (uint64_t)(10.0 * (double)n_tot * std::log2(std::max(2.0, (double)n_tot))));
    bool ab = false;
    TropVal ans = static_max_end_dfs_trop_budgeted<4>(raw, E_DIA, budget, ab);
    if (out_fell_back) *out_fell_back = ab;
    return ab ? trop_diamond_exact(raw) : ans;
}

static inline TropVal trop_k23_hybrid(const std::array<std::vector<Iv>, 5>& raw,
                                      bool* out_fell_back = nullptr) {
    static const std::vector<std::pair<int, int>> E_K23 = {{0,2},{0,3},{0,4},{1,2},{1,3},{1,4}};
    size_t n_tot = raw[0].size() + raw[1].size() + raw[2].size() + raw[3].size() + raw[4].size();
    uint64_t budget = std::max<uint64_t>(4096ULL, (uint64_t)(10.0 * (double)n_tot * std::log2(std::max(2.0, (double)n_tot))));
    bool ab = false;
    TropVal ans = static_max_end_dfs_trop_budgeted<5>(raw, E_K23, budget, ab);
    if (out_fell_back) *out_fell_back = ab;
    return ab ? trop_k23_exact(raw) : ans;
}

} // namespace cyclicfaq_addons
