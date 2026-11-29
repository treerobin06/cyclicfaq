#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace std;

// ============================================================================
// CyclicFAQ-v3 Complete Upper-Bound Verifier
// Semirings: BigIntSR (arbitrary-precision (Z,+,*), zero overflow on -2e17),
//            RingSR (checked __int128 arithmetic with overflow traps, bounded tests),
//            TropSR ((max,+), zero NEG_INF sentinel bugs, overflow-checked),
//            NatBigSR ((N,+,*), zero additive inverses, non-idempotent),
//            ProdCountMaxSR (Viterbi (BigUInt count, TropVal max), non-idempotent),
//            CircuitSR (Theorem 3A Baur-Strassen subtraction-free circuit tape).
// ============================================================================
// Zero bare assert() — explicit fail-closed die() on any mismatch.
// Zero subtraction in semiring paths — Unique-Leaf segment trees & monotone DP.
//
// Directly verifies BIT-EXACT against brute force:
//   [V3-OPEN1..5] Open #1..#5 in O(N log N)
//   [V3-MARG1..4] Cut-Vertex Marginalization in O(N log N): K3, K4, K5, C4, K4-e(deg2/deg3)
//   [V3-BCT1..4]  Block-Cut Trees (incl. 10-vertex 4-block tree)
//   [V3-BCT-MULTIHOP-CIRCUIT] Multi-hop depth-3 path BCT & Theorem 3A CircuitSR
//                 reverse-mode adjoint marginalizers on K_{2,3}+K_2 and W_4+K_2
//   [V3-COGR1..4] Canonical cotree edge-depth 5/5/4/4 O(N log N) cographs:
//                 H8_depth4 (edge-depth 5), H7_depth4 (edge-depth 5), (C4+K1)vK2 (4), (P3+P3)vK1 (4)
//   [V3-CDQ-COGR] Conditional / Fallback-Monitored Cograph CDQ Solver (k <= 19)
//                 + Adversarial K_{2,4} fallback reproduction + boundary corner tests
// ============================================================================

static void die(const string& msg) {
    cerr << "[UPPER VERIFY FAIL] " << msg << "\n";
    exit(1);
}

struct TropVal {
    bool ok = false;
    int64_t val = 0;
    bool operator==(const TropVal& o) const {
        return ok == o.ok && (!ok || val == o.val);
    }
    bool operator!=(const TropVal& o) const { return !(*this == o); }
};

static inline TropVal tv_max(TropVal a, TropVal b) {
    if (!a.ok) return b;
    if (!b.ok) return a;
    return (a.val >= b.val) ? a : b;
}
static inline TropVal tv_add(TropVal a, TropVal b) {
    if (!a.ok || !b.ok) return TropVal{false, 0};
    __int128 s = (__int128)a.val + (__int128)b.val;
    if (s < (__int128)INT64_MIN || s > (__int128)INT64_MAX) die("TropVal int64 addition overflow");
    return TropVal{true, (int64_t)s};
}

struct BigUInt {
    static constexpr uint32_t BASE = 1000000000U;
    vector<uint32_t> d; // little-endian base 10^9 limbs; empty == 0
    void trim() {
        while (!d.empty() && d.back() == 0) d.pop_back();
    }
    bool is_zero() const { return d.empty(); }
    static BigUInt from_u64(uint64_t x) {
        BigUInt r;
        while (x > 0) {
            r.d.push_back((uint32_t)(x % BASE));
            x /= BASE;
        }
        return r;
    }
    static int cmp(const BigUInt& a, const BigUInt& b) {
        if (a.d.size() != b.d.size()) return (a.d.size() < b.d.size()) ? -1 : 1;
        for (int i = (int)a.d.size() - 1; i >= 0; --i) {
            if (a.d[i] != b.d[i]) return (a.d[i] < b.d[i]) ? -1 : 1;
        }
        return 0;
    }
    static BigUInt add(const BigUInt& a, const BigUInt& b) {
        BigUInt r;
        size_t n = max(a.d.size(), b.d.size());
        r.d.resize(n);
        uint64_t carry = 0;
        for (size_t i = 0; i < n; ++i) {
            uint64_t s = carry + (i < a.d.size() ? a.d[i] : 0ULL) + (i < b.d.size() ? b.d[i] : 0ULL);
            r.d[i] = (uint32_t)(s % BASE);
            carry = s / BASE;
        }
        if (carry > 0) r.d.push_back((uint32_t)carry);
        return r;
    }
    static BigUInt sub(const BigUInt& a, const BigUInt& b) {
        if (cmp(a, b) < 0) die("BigUInt sub underflow");
        BigUInt r;
        r.d.resize(a.d.size());
        int64_t borrow = 0;
        for (size_t i = 0; i < a.d.size(); ++i) {
            int64_t cur = (int64_t)a.d[i] - borrow - (i < b.d.size() ? (int64_t)b.d[i] : 0LL);
            if (cur < 0) { cur += BASE; borrow = 1; }
            else borrow = 0;
            r.d[i] = (uint32_t)cur;
        }
        r.trim();
        return r;
    }
    static BigUInt mul(const BigUInt& a, const BigUInt& b) {
        if (a.is_zero() || b.is_zero()) return BigUInt{};
        BigUInt r;
        r.d.assign(a.d.size() + b.d.size(), 0U);
        for (size_t i = 0; i < a.d.size(); ++i) {
            uint64_t carry = 0;
            uint64_t ai = a.d[i];
            for (size_t j = 0; j < b.d.size(); ++j) {
                uint64_t cur = r.d[i + j] + ai * b.d[j] + carry;
                r.d[i + j] = (uint32_t)(cur % BASE);
                carry = cur / BASE;
            }
            if (carry > 0) r.d[i + b.d.size()] += (uint32_t)carry;
        }
        r.trim();
        return r;
    }
    bool operator==(const BigUInt& o) const { return d == o.d; }
    bool operator!=(const BigUInt& o) const { return d != o.d; }
    string to_string() const {
        if (d.empty()) return "0";
        string s = std::to_string(d.back());
        for (int i = (int)d.size() - 2; i >= 0; --i) {
            string chunk = std::to_string(d[i]);
            s.append(9 - chunk.size(), '0');
            s += chunk;
        }
        return s;
    }
};

struct BigInt {
    bool neg = false;
    BigUInt mag;
    bool operator==(const BigInt& o) const { return neg == o.neg && mag == o.mag; }
    bool operator!=(const BigInt& o) const { return !(*this == o); }
};

struct BigIntSR {
    using Val = BigInt;
    static inline Val zero() { return Val{false, BigUInt{}}; }
    static inline Val one() { return Val{false, BigUInt::from_u64(1ULL)}; }
    static inline Val from_w(int64_t w) {
        if (w == 0) return zero();
        if (w < 0) return Val{true, BigUInt::from_u64(0ULL - (uint64_t)w)};
        return Val{false, BigUInt::from_u64((uint64_t)w)};
    }
    static inline Val add(const Val& a, const Val& b) {
        if (a.mag.is_zero()) return b;
        if (b.mag.is_zero()) return a;
        if (a.neg == b.neg) return Val{a.neg, BigUInt::add(a.mag, b.mag)};
        int c = BigUInt::cmp(a.mag, b.mag);
        if (c == 0) return zero();
        if (c > 0) return Val{a.neg, BigUInt::sub(a.mag, b.mag)};
        return Val{b.neg, BigUInt::sub(b.mag, a.mag)};
    }
    static inline Val mul(const Val& a, const Val& b) {
        if (a.mag.is_zero() || b.mag.is_zero()) return zero();
        return Val{a.neg != b.neg, BigUInt::mul(a.mag, b.mag)};
    }
    static inline bool is_zero(const Val& a) { return a.mag.is_zero(); }
};

// Non-negative arbitrary-precision semiring (N, +, *) — zero additive inverses, non-idempotent
struct NatBigSR {
    using Val = BigUInt;
    static inline Val zero() { return BigUInt{}; }
    static inline Val one() { return BigUInt::from_u64(1ULL); }
    static inline Val from_w(int64_t w) {
        uint64_t u = (w >= 0) ? (uint64_t)w : (0ULL - (uint64_t)w);
        return BigUInt::from_u64(u);
    }
    static inline Val add(const Val& a, const Val& b) { return BigUInt::add(a, b); }
    static inline Val mul(const Val& a, const Val& b) { return BigUInt::mul(a, b); }
    static inline bool is_zero(const Val& a) { return a.is_zero(); }
};

struct ProdCountMaxVal {
    BigUInt cnt; // 0 iff !mx.ok
    TropVal mx;
    bool operator==(const ProdCountMaxVal& o) const { return mx == o.mx && cnt == o.cnt; }
    bool operator!=(const ProdCountMaxVal& o) const { return !(*this == o); }
};

// Viterbi max-weight + optimal-witness-count semiring: zero additive inverses, non-idempotent on ties
struct ProdCountMaxSR {
    using Val = ProdCountMaxVal;
    static inline Val zero() { return Val{BigUInt{}, TropVal{false, 0}}; }
    static inline Val one() { return Val{BigUInt::from_u64(1ULL), TropVal{true, 0}}; }
    static inline Val from_w(int64_t w) { return Val{BigUInt::from_u64(1ULL), TropVal{true, w}}; }
    static inline Val add(const Val& a, const Val& b) {
        if (!a.mx.ok) return b;
        if (!b.mx.ok) return a;
        if (a.mx.val > b.mx.val) return a;
        if (b.mx.val > a.mx.val) return b;
        return Val{BigUInt::add(a.cnt, b.cnt), a.mx};
    }
    static inline Val mul(const Val& a, const Val& b) {
        if (!a.mx.ok || !b.mx.ok) return zero();
        return Val{BigUInt::mul(a.cnt, b.cnt), tv_add(a.mx, b.mx)};
    }
    static inline bool is_zero(const Val& a) { return !a.mx.ok; }
};

// RingSR (__int128) is a fast bounded-weight benchmark ring with fail-closed checked arithmetic.
// Unbounded exact (Z,+,*) verification ALWAYS uses BigIntSR.
struct RingSR {
    using Val = __int128;
    static inline Val zero() { return 0; }
    static inline Val one() { return 1; }
    static inline Val from_w(int64_t w) { return (__int128)w; }
    static inline Val add(Val a, Val b) {
        const Val mn = (__int128)((unsigned __int128)1 << 127);
        const Val mx = (__int128)(~((unsigned __int128)0) >> 1);
        if ((b > 0 && a > mx - b) || (b < 0 && a < mn - b)) die("RingSR __int128 add overflow");
        return a + b;
    }
    static inline Val mul(Val a, Val b) {
        if (a == 0 || b == 0) return 0;
        bool neg = (a < 0) != (b < 0);
        unsigned __int128 ua = (a < 0) ? (0 - (unsigned __int128)a) : (unsigned __int128)a;
        unsigned __int128 ub = (b < 0) ? (0 - (unsigned __int128)b) : (unsigned __int128)b;
        unsigned __int128 max_mag = neg ? ((unsigned __int128)1 << 127) : (((unsigned __int128)1 << 127) - 1);
        if (ua > max_mag / ub) die("RingSR __int128 mul overflow");
        unsigned __int128 prod = ua * ub;
        if (!neg) return (__int128)prod;
        return (prod == ((unsigned __int128)1 << 127)) ? (__int128)prod : -(__int128)prod;
    }
    static inline bool is_zero(Val a) { return a == 0; }
};

struct TropSR {
    using Val = TropVal;
    static inline Val zero() { return TropVal{false, 0}; }
    static inline Val one() { return TropVal{true, 0}; }
    static inline Val from_w(int64_t w) { return TropVal{true, w}; }
    static inline Val add(Val a, Val b) { return tv_max(a, b); }
    static inline Val mul(Val a, Val b) { return tv_add(a, b); }
    static inline bool is_zero(Val a) { return !a.ok; }
};

// Theorem 3A executable subtraction-free arithmetic circuit & Baur-Strassen reverse-mode adjoint
struct CircuitVal {
    int32_t id = -1; // -1: structural ZERO, -2: structural ONE, >=0: tape gate index
    bool operator==(const CircuitVal& o) const { return id == o.id; }
    bool operator!=(const CircuitVal& o) const { return id != o.id; }
};

struct CircuitTape {
    enum Op : uint8_t { LEAF = 0, ADD = 1, MUL = 2 };
    struct Gate {
        Op op;
        int32_t a, b;
    };
    vector<Gate> gates;
    vector<int32_t> leaf_gate_id;

    void reset(int64_t num_leaves) {
        if (num_leaves < 0 || num_leaves >= (int64_t)(INT32_MAX / 2)) die("CircuitTape num_leaves exceeds safe int32 bound");
        gates.clear();
        leaf_gate_id.assign((size_t)num_leaves, -1);
        for (int64_t i = 0; i < num_leaves; ++i) {
            leaf_gate_id[(size_t)i] = (int32_t)gates.size();
            gates.push_back(Gate{LEAF, (int32_t)i, -1});
        }
    }
    int32_t get_leaf(int64_t leaf_idx) const {
        if (leaf_idx < 0 || leaf_idx >= (int64_t)leaf_gate_id.size()) die("CircuitTape leaf index OOB");
        return leaf_gate_id[(size_t)leaf_idx];
    }
    int32_t emit_add(int32_t a, int32_t b) {
        if (a == -1) return b;
        if (b == -1) return a;
        if (gates.size() >= (size_t)(INT32_MAX - 1)) die("CircuitTape gate count overflow");
        int32_t id = (int32_t)gates.size();
        gates.push_back(Gate{ADD, a, b});
        return id;
    }
    int32_t emit_mul(int32_t a, int32_t b) {
        if (a == -1 || b == -1) return -1;
        if (a == -2) return b;
        if (b == -2) return a;
        if (gates.size() >= (size_t)(INT32_MAX - 1)) die("CircuitTape gate count overflow");
        int32_t id = (int32_t)gates.size();
        gates.push_back(Gate{MUL, a, b});
        return id;
    }
};

static CircuitTape* g_circuit_tape = nullptr;
struct CircuitScope {
    CircuitTape* prev;
    explicit CircuitScope(CircuitTape* cur) : prev(g_circuit_tape) { g_circuit_tape = cur; }
    ~CircuitScope() { g_circuit_tape = prev; }
};

struct CircuitSR {
    using Val = CircuitVal;
    static inline Val zero() { return CircuitVal{-1}; }
    static inline Val one() { return CircuitVal{-2}; }
    static inline Val from_w(int64_t leaf_idx) {
        if (!g_circuit_tape) die("CircuitSR::from_w outside CircuitScope");
        return CircuitVal{g_circuit_tape->get_leaf(leaf_idx)};
    }
    static inline Val add(Val a, Val b) {
        if (a.id == -1) return b;
        if (b.id == -1) return a;
        if (!g_circuit_tape) die("CircuitSR::add outside CircuitScope");
        return CircuitVal{g_circuit_tape->emit_add(a.id, b.id)};
    }
    static inline Val mul(Val a, Val b) {
        if (a.id == -1 || b.id == -1) return CircuitVal{-1};
        if (a.id == -2) return b;
        if (b.id == -2) return a;
        if (!g_circuit_tape) die("CircuitSR::mul outside CircuitScope");
        return CircuitVal{g_circuit_tape->emit_mul(a.id, b.id)};
    }
    // Black-box topology check: ONLY skips structural empty gate (-1), NEVER inspects data values!
    static inline bool is_zero(Val a) { return a.id == -1; }
};

template <typename BaseSR>
struct CircuitEvalResult {
    typename BaseSR::Val total;
    vector<typename BaseSR::Val> leaf_marginals;
};

template <typename BaseSR>
static CircuitEvalResult<BaseSR> eval_circuit_adjoint(
    const CircuitTape& tape,
    CircuitVal out_gate,
    const vector<typename BaseSR::Val>& leaf_vals) {
    using BVal = typename BaseSR::Val;
    CircuitEvalResult<BaseSR> res;
    int M = (int)tape.leaf_gate_id.size();
    if ((int)leaf_vals.size() != M) die("eval_circuit_adjoint leaf count mismatch");
    res.leaf_marginals.assign(M, BaseSR::zero());
    if (out_gate.id == -1) {
        res.total = BaseSR::zero();
        return res;
    }
    if (out_gate.id == -2) {
        res.total = BaseSR::one();
        return res;
    }
    int G = (int)tape.gates.size();
    vector<BVal> fval(G, BaseSR::zero());
    auto get_f = [&](int32_t gid) -> BVal {
        if (gid == -1) return BaseSR::zero();
        if (gid == -2) return BaseSR::one();
        return fval[gid];
    };
    for (int g = 0; g < G; ++g) {
        const auto& gt = tape.gates[g];
        if (gt.op == CircuitTape::LEAF) {
            fval[g] = leaf_vals[gt.a];
        } else if (gt.op == CircuitTape::ADD) {
            fval[g] = BaseSR::add(get_f(gt.a), get_f(gt.b));
        } else {
            fval[g] = BaseSR::mul(get_f(gt.a), get_f(gt.b));
        }
    }
    res.total = fval[out_gate.id];
    vector<BVal> adj(G, BaseSR::zero());
    adj[out_gate.id] = BaseSR::one();
    for (int g = out_gate.id; g >= 0; --g) {
        BVal ag = adj[g];
        if (BaseSR::is_zero(ag)) continue;
        const auto& gt = tape.gates[g];
        if (gt.op == CircuitTape::LEAF) {
            res.leaf_marginals[gt.a] = BaseSR::add(res.leaf_marginals[gt.a], ag);
        } else if (gt.op == CircuitTape::ADD) {
            if (gt.a >= 0) adj[gt.a] = BaseSR::add(adj[gt.a], ag);
            if (gt.b >= 0) adj[gt.b] = BaseSR::add(adj[gt.b], ag);
        } else {
            if (gt.a >= 0) adj[gt.a] = BaseSR::add(adj[gt.a], BaseSR::mul(ag, get_f(gt.b)));
            if (gt.b >= 0) adj[gt.b] = BaseSR::add(adj[gt.b], BaseSR::mul(ag, get_f(gt.a)));
        }
    }
    return res;
}

struct Iv {
    int s, e, id;
    int64_t w;
};

static inline bool ov(const Iv& a, const Iv& b) {
    return max(a.s, b.s) < min(a.e, b.e);
}

template <typename BaseSR, typename CircuitBuilder>
static vector<typename BaseSR::Val> marginal_via_circuit_w(
    const vector<vector<Iv>>& R,
    int v_cut,
    const vector<vector<typename BaseSR::Val>>& w_by_v,
    CircuitBuilder&& build_fn,
    size_t* out_gate_count = nullptr) {
    using BVal = typename BaseSR::Val;
    int k = (int)R.size();
    vector<int64_t> off(k + 1, 0);
    for (int v = 0; v < k; ++v) off[v + 1] = off[v] + (int64_t)R[v].size();
    int64_t total_leaves = off[k];
    if (total_leaves >= (int64_t)(INT32_MAX / 2)) die("marginal_via_circuit_w total_leaves exceeds int32 bound");
    vector<vector<Iv>> R_circ = R;
    vector<BVal> leaf_vals((size_t)total_leaves, BaseSR::zero());
    for (int v = 0; v < k; ++v) {
        for (size_t i = 0; i < R[v].size(); ++i) {
            int64_t lid = off[v] + (int64_t)i;
            R_circ[v][i].w = lid;
            leaf_vals[(size_t)lid] = (v == v_cut) ? BaseSR::one() : w_by_v[v][i];
        }
    }
    CircuitTape tape;
    tape.reset(total_leaves);
    CircuitVal out_gate;
    {
        CircuitScope scope(&tape);
        out_gate = build_fn(R_circ);
    }
    if (out_gate_count) *out_gate_count = tape.gates.size();
    auto ev = eval_circuit_adjoint<BaseSR>(tape, out_gate, leaf_vals);
    vector<BVal> marg(R[v_cut].size(), BaseSR::zero());
    for (size_t i = 0; i < R[v_cut].size(); ++i) {
        marg[i] = ev.leaf_marginals[(size_t)(off[v_cut] + (int64_t)i)];
    }
    return marg;
}

template <typename SR>
inline string val_to_str(typename SR::Val v);
template <>
[[maybe_unused]] inline string val_to_str<RingSR>(__int128 v) {
    if (v == 0) return "0";
    bool neg = v < 0;
    unsigned __int128 x = neg ? (0 - (unsigned __int128)v) : (unsigned __int128)v;
    string s;
    while (x > 0) { s.push_back('0' + (int)(x % 10)); x /= 10; }
    if (neg) s.push_back('-');
    std::reverse(s.begin(), s.end());
    return s;
}
template <>
[[maybe_unused]] inline string val_to_str<TropSR>(TropVal v) {
    if (!v.ok) return "INF_ZERO";
    return to_string(v.val);
}
template <>
[[maybe_unused]] inline string val_to_str<BigIntSR>(BigInt v) {
    if (v.mag.is_zero()) return "0";
    return (v.neg ? "-" : "") + v.mag.to_string();
}
template <>
[[maybe_unused]] inline string val_to_str<NatBigSR>(BigUInt v) {
    return v.to_string();
}
template <>
[[maybe_unused]] inline string val_to_str<ProdCountMaxSR>(ProdCountMaxVal v) {
    if (!v.mx.ok) return "(0,INF_ZERO)";
    return "(" + v.cnt.to_string() + "," + to_string(v.mx.val) + ")";
}

template <typename SR>
static vector<typename SR::Val> raw_w_sr(const vector<Iv>& R) {
    vector<typename SR::Val> w(R.size());
    for (size_t i = 0; i < R.size(); ++i) w[i] = SR::from_w(R[i].w);
    return w;
}

// ============================================================================
// Safe Segment-Tree Size Guard & Generic Unique-Leaf / Static Range Trees
// ============================================================================
static inline int safe_segtree_sz(int64_t n, const char* where) {
    if (n < 0) die(string(where) + ": negative size");
    int64_t target = max<int64_t>(1, n);
    if (target > (1LL << 29)) die(string(where) + ": size exceeds safe 2*sz int32 bound (n > 2^29)");
    int sz = 1;
    while (sz < target) sz <<= 1;
    return sz;
}

template <typename SR>
struct UniqueLeafTree {
    using Val = typename SR::Val;
    int sz;
    vector<Val> tr;
    explicit UniqueLeafTree(int64_t n) {
        sz = safe_segtree_sz(n, "UniqueLeafTree");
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
struct StaticRangeSeg {
    using Val = typename SR::Val;
    int sz;
    vector<Val> tr;
    explicit StaticRangeSeg(int64_t n) {
        sz = safe_segtree_sz(n, "StaticRangeSeg");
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
static vector<typename SR::Val> active_at_points_w(const vector<int>& pts, const vector<Iv>& B,
                                                   const vector<typename SR::Val>& bw,
                                                   bool cmp_s_leq, bool cmp_e_geq) {
    using Val = typename SR::Val;
    vector<Val> out(pts.size(), SR::zero());
    if (pts.empty() || B.empty()) return out;
    struct Ev { int t, sub, idx; };
    vector<Ev> evs;
    evs.reserve(2 * B.size() + pts.size());
    int sub_ins = cmp_s_leq ? 2 : 8;
    int sub_era = cmp_e_geq ? 9 : 1;
    for (int i = 0; i < (int)B.size(); ++i) {
        if (SR::is_zero(bw[i])) continue;
        evs.push_back({B[i].s, sub_ins, i});
        evs.push_back({B[i].e, sub_era, ~i});
    }
    for (int i = 0; i < (int)pts.size(); ++i) evs.push_back({pts[i], 5, i});
    sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t < b.t : a.sub < b.sub;
    });
    UniqueLeafTree<SR> tree((int)B.size());
    for (auto& ev : evs) {
        if (ev.sub == sub_ins) tree.set(ev.idx, bw[ev.idx]);
        else if (ev.sub == sub_era) tree.set(~ev.idx, SR::zero());
        else out[ev.idx] = tree.root();
    }
    return out;
}

template <typename SR>
static vector<typename SR::Val> active_at_points(const vector<int>& pts, const vector<Iv>& B,
                                                 bool cmp_s_leq, bool cmp_e_geq) {
    return active_at_points_w<SR>(pts, B, raw_w_sr<SR>(B), cmp_s_leq, cmp_e_geq);
}

template <typename SR>
static vector<typename SR::Val> leaf_marginal(const vector<Iv>& par, const vector<typename SR::Val>& leaf_w,
                                              const vector<Iv>& leaf) {
    using Val = typename SR::Val;
    vector<Val> out(par.size(), SR::zero());
    if (par.empty() || leaf.empty()) return out;
    struct Ev { int t, sub, idx; };
    vector<Ev> evA;
    for (int i = 0; i < (int)leaf.size(); ++i) {
        if (SR::is_zero(leaf_w[i])) continue;
        evA.push_back({leaf[i].e, 8, i});
        evA.push_back({leaf[i].s, 10, ~i});
    }
    for (int i = 0; i < (int)par.size(); ++i) evA.push_back({par[i].e, 5, i});
    sort(evA.begin(), evA.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t > b.t : a.sub > b.sub;
    });
    UniqueLeafTree<SR> tree((int)leaf.size());
    for (auto& ev : evA) {
        if (ev.sub == 8) tree.set(ev.idx, leaf_w[ev.idx]);
        else if (ev.sub == 10) tree.set(~ev.idx, SR::zero());
        else out[ev.idx] = SR::add(out[ev.idx], tree.root());
    }
    vector<int> coords;
    for (auto& y : leaf) coords.push_back(y.e);
    sort(coords.begin(), coords.end());
    coords.erase(unique(coords.begin(), coords.end()), coords.end());
    StaticRangeSeg<SR> seg((int)coords.size());
    for (int i = 0; i < (int)leaf.size(); ++i) {
        if (SR::is_zero(leaf_w[i])) continue;
        int pos = (int)(lower_bound(coords.begin(), coords.end(), leaf[i].e) - coords.begin());
        seg.add_at(pos, leaf_w[i]);
    }
    for (int i = 0; i < (int)par.size(); ++i) {
        int l = (int)(upper_bound(coords.begin(), coords.end(), par[i].s) - coords.begin());
        int r = (int)(lower_bound(coords.begin(), coords.end(), par[i].e) - coords.begin());
        out[i] = SR::add(out[i], seg.query(l, r));
    }
    return out;
}

template <typename SR>
static typename SR::Val helly_pivot_w(const vector<Iv>& P, const vector<typename SR::Val>& pw, int rP,
                                      const vector<const vector<Iv>*>& Rs, const vector<int>& rRs) {
    using Val = typename SR::Val;
    if (P.empty()) return SR::zero();
    vector<int> pts(P.size()); for (size_t i=0;i<P.size();++i) pts[i]=P[i].e;
    vector<Val> acc = pw;
    for (size_t j=0;j<Rs.size();++j) {
        auto act = active_at_points<SR>(pts, *Rs[j], false, rRs[j]>rP);
        for (size_t i=0;i<P.size();++i) acc[i] = SR::mul(acc[i], act[i]);
    }
    Val res = SR::zero();
    for (const auto& x : acc) res = SR::add(res, x);
    return res;
}

template <typename SR>
static typename SR::Val helly_pivot(const vector<Iv>& P, int rP,
                                    const vector<const vector<Iv>*>& Rs, const vector<int>& rRs) {
    return helly_pivot_w<SR>(P, raw_w_sr<SR>(P), rP, Rs, rRs);
}

// ============================================================================
// Templated Monoid Segment Trees (C4, K14, Asym23, Chain23, Chain5, Chain3)
// ============================================================================
template <typename SR>
struct C4Node {
    using Val = typename SR::Val;
    Val c = SR::zero(), b = SR::zero(), d = SR::zero();
    Val cb = SR::zero(), cd = SR::zero(), cbd = SR::zero();
};
template <typename SR>
struct C4Seg {
    using Val = typename SR::Val;
    using Node = C4Node<SR>;
    int sz; vector<Node> tr;
    explicit C4Seg(int64_t n) { sz = safe_segtree_sz(n, "C4Seg"); tr.assign(2*sz, Node{}); }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        P.c = SR::add(L.c, R.c); P.b = SR::add(L.b, R.b); P.d = SR::add(L.d, R.d);
        P.cb = SR::add(SR::add(L.cb, R.cb), SR::mul(L.c, R.b));
        P.cd = SR::add(SR::add(L.cd, R.cd), SR::mul(L.c, R.d));
        P.cbd = SR::add(SR::add(L.cbd, R.cbd),
                        SR::add(SR::add(SR::mul(L.cb, R.d), SR::mul(L.cd, R.b)),
                                SR::mul(SR::mul(L.c, R.b), R.d)));
        return P;
    }
    inline void set_leaf(int pos, int k, Val val) {
        int u=pos+sz;
        if (k==0) tr[u].c=val; else if (k==1) tr[u].b=val; else tr[u].d=val;
        for (u>>=1; u>=1; u>>=1) tr[u]=merge(tr[u<<1], tr[u<<1|1]);
    }
    inline Val total() const { return tr[1].cbd; }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l+=sz, r+=sz; l<r; l>>=1, r>>=1) {
            if (l&1) Lres = merge(Lres, tr[l++]);
            if (r&1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

template <typename SR>
static vector<typename SR::Val> c4_role_per_a_w(const vector<Iv>& A, const vector<typename SR::Val>& aw,
                                                const vector<Iv>& B, const vector<typename SR::Val>& bw,
                                                const vector<Iv>& D, const vector<typename SR::Val>& dw,
                                                const vector<Iv>& C, const vector<typename SR::Val>& cw,
                                                int rA, int rB, int rD, int rC, bool c_at_start = false) {
    using Val = typename SR::Val;
    vector<Val> out(A.size(), SR::zero());
    if (A.empty()||B.empty()||D.empty()||C.empty()) return out;
    struct Key { int val; uint8_t kind; int idx; };
    vector<Key> keys;
    for (int i=0;i<(int)B.size();++i) keys.push_back({B[i].e, 0, i});
    for (int i=0;i<(int)D.size();++i) keys.push_back({D[i].e, 1, i});
    for (int i=0;i<(int)C.size();++i) keys.push_back({C[i].s, 2, i});
    sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val!=y.val) return x.val<y.val;
        return ((x.kind==2)?1:0) < ((y.kind==2)?1:0);
    });
    vector<int> posB(B.size()), posD(D.size()), posC(C.size());
    for (int p=0;p<(int)keys.size();++p) {
        if (keys[p].kind==0) posB[keys[p].idx]=p; else if (keys[p].kind==1) posD[keys[p].idx]=p; else posC[keys[p].idx]=p;
    }
    struct Ev { int t, sub, kind, pos, orig; Val w; };
    vector<Ev> evs;
    for (size_t i=0;i<C.size();++i) if (!SR::is_zero(cw[i])) evs.push_back({c_at_start?C[i].s:C[i].e, c_at_start?8:(rC>rA?8:2), 0, posC[i], (int)i, cw[i]});
    for (size_t i=0;i<B.size();++i) {
        if (!SR::is_zero(bw[i])) {
            evs.push_back({B[i].e, rB>rA?8:2, 1, posB[i], (int)i, bw[i]});
            evs.push_back({B[i].s, 10, 2, posB[i], -1, SR::zero()});
        }
    }
    for (size_t i=0;i<D.size();++i) {
        if (!SR::is_zero(dw[i])) {
            evs.push_back({D[i].e, rD>rA?8:2, 3, posD[i], (int)i, dw[i]});
            evs.push_back({D[i].s, 10, 4, posD[i], -1, SR::zero()});
        }
    }
    for (size_t i=0;i<A.size();++i) if (!SR::is_zero(aw[i])) evs.push_back({A[i].e, 5, 5, 0, (int)i, aw[i]});
    sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
    C4Seg<SR> st((int)keys.size());
    for (auto& ev : evs) {
        if (ev.kind==0) st.set_leaf(ev.pos, 0, ev.w);
        else if (ev.kind==1) st.set_leaf(ev.pos, 1, ev.w);
        else if (ev.kind==2) st.set_leaf(ev.pos, 1, SR::zero());
        else if (ev.kind==3) st.set_leaf(ev.pos, 2, ev.w);
        else if (ev.kind==4) st.set_leaf(ev.pos, 2, SR::zero());
        else out[ev.orig] = SR::add(out[ev.orig], SR::mul(ev.w, st.total()));
    }
    return out;
}

template <typename SR>
static vector<typename SR::Val> c4_role_per_a(const vector<Iv>& A, const vector<typename SR::Val>& aw,
                                              const vector<Iv>& B, const vector<Iv>& D,
                                              const vector<Iv>& C, const vector<typename SR::Val>& cw,
                                              int rA, int rB, int rD, int rC, bool c_at_start = false) {
    return c4_role_per_a_w<SR>(A, aw, B, raw_w_sr<SR>(B), D, raw_w_sr<SR>(D), C, cw, rA, rB, rD, rC, c_at_start);
}

template <typename SR>
static typename SR::Val c4_role(const vector<Iv>& A, const vector<typename SR::Val>& aw,
                                const vector<Iv>& B, const vector<Iv>& D,
                                const vector<Iv>& C, const vector<typename SR::Val>& cw,
                                int rA, int rB, int rD, int rC, bool c_at_start = false) {
    auto v = c4_role_per_a<SR>(A, aw, B, D, C, cw, rA, rB, rD, rC, c_at_start);
    typename SR::Val res = SR::zero();
    for (const auto& x : v) res = SR::add(res, x);
    return res;
}

template <typename SR>
struct K14Node {
    using Val = typename SR::Val;
    Val r[16], lr[16];
    K14Node() { for (int i=0;i<16;++i) { r[i]=SR::zero(); lr[i]=SR::zero(); } r[0]=SR::one(); }
};
template <typename SR>
struct K14Seg {
    using Val = typename SR::Val;
    using Node = K14Node<SR>;
    int sz; vector<Node> tr;
    explicit K14Seg(int64_t n) { sz = safe_segtree_sz(n, "K14Seg"); tr.assign(2*sz, Node{}); }
    inline void pull(int u) {
        const auto& L=tr[u<<1]; const auto& R=tr[u<<1|1]; auto& P=tr[u];
        P.r[0]=SR::one(); P.r[1]=SR::add(L.r[1],R.r[1]); P.r[2]=SR::add(L.r[2],R.r[2]);
        P.r[4]=SR::add(L.r[4],R.r[4]); P.r[8]=SR::add(L.r[8],R.r[8]);
        for (int m=1;m<16;++m) { int lb=m&-m; if (m!=lb) P.r[m]=SR::mul(P.r[lb],P.r[m^lb]); }
        for (int m=0;m<16;++m) {
            Val v = R.lr[m];
            for (int sub=m;;sub=(sub-1)&m) { v = SR::add(v, SR::mul(L.lr[sub], R.r[m^sub])); if (sub==0) break; }
            P.lr[m] = v;
        }
    }
    inline void set_leaf(int pos, int k, Val val) {
        int u=pos+sz;
        if (k==0) tr[u].lr[0]=val;
        else {
            tr[u].r[1<<(k-1)]=val;
            for (int m=1;m<16;++m) { int lb=m&-m; if (m!=lb) tr[u].r[m]=SR::mul(tr[u].r[lb],tr[u].r[m^lb]); }
        }
        for (u>>=1; u>=1; u>>=1) pull(u);
    }
    inline Val total() const { return tr[1].lr[15]; }
};

template <typename SR>
static typename SR::Val k14_role(const vector<Iv>& P, const vector<Iv>& L, const vector<const vector<Iv>*>& R,
                                 int rP, int rL, const vector<int>& rR) {
    using Val = typename SR::Val;
    if (P.empty()||L.empty()||R[0]->empty()||R[1]->empty()||R[2]->empty()||R[3]->empty()) return SR::zero();
    struct Key { int val; uint8_t kind; int idx; };
    vector<Key> keys;
    for (int j=0;j<4;++j) for (int i=0;i<(int)R[j]->size();++i) keys.push_back({(*R[j])[i].e, (uint8_t)(j+1), i});
    for (int i=0;i<(int)L.size();++i) keys.push_back({L[i].s, 0, i});
    sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val!=y.val) return x.val<y.val;
        return ((x.kind==0)?1:0) < ((y.kind==0)?1:0);
    });
    vector<int> posL(L.size()); vector<vector<int>> posR(4);
    for (int j=0;j<4;++j) posR[j].resize(R[j]->size());
    for (int p=0;p<(int)keys.size();++p) {
        if (keys[p].kind==0) posL[keys[p].idx]=p; else posR[keys[p].kind-1][keys[p].idx]=p;
    }
    struct Ev { int t, sub, kind, pos; Val w; };
    vector<Ev> evs;
    for (size_t i=0;i<L.size();++i) evs.push_back({L[i].e, rL>rP?8:2, 0, posL[i], SR::from_w(L[i].w)});
    for (int j=0;j<4;++j) for (size_t i=0;i<R[j]->size();++i) {
        evs.push_back({(*R[j])[i].e, rR[j]>rP?8:2, j+1, posR[j][i], SR::from_w((*R[j])[i].w)});
        evs.push_back({(*R[j])[i].s, 10, -(j+1), posR[j][i], SR::zero()});
    }
    for (auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
    K14Seg<SR> st((int)keys.size()); Val ans=SR::zero();
    for (auto& ev : evs) {
        if (ev.kind==99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind>=0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
struct Asym23Node {
    using Val = typename SR::Val;
    Val dp[4][8];
    Asym23Node() { for (int a=0;a<4;++a) for (int b=0;b<8;++b) dp[a][b]=SR::zero(); dp[0][0]=SR::one(); }
};
template <typename SR>
struct Asym23Seg {
    using Val = typename SR::Val;
    using Node = Asym23Node<SR>;
    int sz; vector<Node> tr;
    explicit Asym23Seg(int64_t n) { sz = safe_segtree_sz(n, "Asym23Seg"); tr.assign(2*sz, Node{}); }
    inline void pull(int u) {
        const auto& L=tr[u<<1]; const auto& R=tr[u<<1|1]; auto& P=tr[u];
        for (int a=0;a<4;++a) for (int b=0;b<8;++b) P.dp[a][b]=SR::zero();
        for (int aL=0;aL<4;++aL) {
            int remA = 3^aL;
            for (int aR=remA;;aR=(aR-1)&remA) {
                int req = ((aR&1)?7:0) | ((aR&2)?6:0);
                for (int bL=0;bL<8;++bL) {
                    if (bL & req) continue;
                    Val lv = L.dp[aL][bL];
                    if (SR::is_zero(lv)) continue;
                    int remB = 7^bL;
                    for (int bR=remB;;bR=(bR-1)&remB) {
                        P.dp[aL|aR][bL|bR] = SR::add(P.dp[aL|aR][bL|bR], SR::mul(lv, R.dp[aR][bR]));
                        if (bR==0) break;
                    }
                }
                if (aR==0) break;
            }
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, Val val) {
        int u=pos+sz;
        if (is_left) tr[u].dp[1<<bit_idx][0]=val;
        else tr[u].dp[0][1<<bit_idx]=val;
        for (u>>=1; u>=1; u>>=1) pull(u);
    }
    inline Val total() const { return tr[1].dp[3][7]; }
};

template <typename SR>
static typename SR::Val asym23_role_w(const vector<Iv>& P, const vector<typename SR::Val>& pw,
                                      const vector<Iv>& L0, const vector<typename SR::Val>& l0w,
                                      const vector<Iv>& L1,
                                      const vector<Iv>& R0, const vector<Iv>& R1, const vector<Iv>& R2,
                                      int rP, int rL0, int rL1, int rR0, int rR1, int rR2,
                                      bool l0_at_start = false) {
    using Val = typename SR::Val;
    if (P.empty()||L0.empty()||L1.empty()||R0.empty()||R1.empty()||R2.empty()) return SR::zero();
    struct Key { int val; uint8_t kind; int idx; };
    vector<Key> keys;
    for (int i=0;i<(int)R0.size();++i) keys.push_back({R0[i].e, 0, i});
    for (int i=0;i<(int)R1.size();++i) keys.push_back({R1[i].e, 1, i});
    for (int i=0;i<(int)R2.size();++i) keys.push_back({R2[i].e, 2, i});
    for (int i=0;i<(int)L0.size();++i) keys.push_back({L0[i].s, 3, i});
    for (int i=0;i<(int)L1.size();++i) keys.push_back({L1[i].s, 4, i});
    sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val!=y.val) return x.val<y.val;
        return ((x.kind>=3)?1:0) < ((y.kind>=3)?1:0);
    });
    vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posL0(L0.size()), posL1(L1.size());
    for (int p=0;p<(int)keys.size();++p) {
        if (keys[p].kind==0) posR0[keys[p].idx]=p;
        else if (keys[p].kind==1) posR1[keys[p].idx]=p;
        else if (keys[p].kind==2) posR2[keys[p].idx]=p;
        else if (keys[p].kind==3) posL0[keys[p].idx]=p;
        else posL1[keys[p].idx]=p;
    }
    struct Ev { int t, sub, kind, pos; Val w; };
    vector<Ev> evs;
    for (size_t i=0;i<L0.size();++i) if (!SR::is_zero(l0w[i])) evs.push_back({l0_at_start?L0[i].s:L0[i].e, l0_at_start?8:(rL0>rP?8:2), 10, posL0[i], l0w[i]});
    for (size_t i=0;i<L1.size();++i) evs.push_back({L1[i].e, rL1>rP?8:2, 11, posL1[i], SR::from_w(L1[i].w)});
    const vector<Iv>* Rs[3] = {&R0, &R1, &R2}; int rRs[3] = {rR0, rR1, rR2};
    const vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k=0;k<3;++k) for (size_t i=0;i<Rs[k]->size();++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k]>rP?8:2, 1+k, (*pRs[k])[i], SR::from_w((*Rs[k])[i].w)});
        evs.push_back({(*Rs[k])[i].s, 10, -(1+k), (*pRs[k])[i], SR::zero()});
    }
    for (size_t i=0;i<P.size();++i) if (!SR::is_zero(pw[i])) evs.push_back({P[i].e, 5, 99, 0, pw[i]});
    sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
    Asym23Seg<SR> st((int)keys.size()); Val ans=SR::zero();
    for (auto& ev : evs) {
        if (ev.kind==99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind==10) st.set_leaf(ev.pos, 1, 0, ev.w);
        else if (ev.kind==11) st.set_leaf(ev.pos, 1, 1, ev.w);
        else if (ev.kind>0) st.set_leaf(ev.pos, 0, ev.kind-1, ev.w);
        else st.set_leaf(ev.pos, 0, (-ev.kind)-1, SR::zero());
    }
    return ans;
}

template <typename SR>
static typename SR::Val asym23_role(const vector<Iv>& P, const vector<Iv>& L0, const vector<Iv>& L1,
                                    const vector<Iv>& R0, const vector<Iv>& R1, const vector<Iv>& R2,
                                    int rP, int rL0, int rL1, int rR0, int rR1, int rR2) {
    return asym23_role_w<SR>(P, raw_w_sr<SR>(P), L0, raw_w_sr<SR>(L0), L1, R0, R1, R2, rP, rL0, rL1, rR0, rR1, rR2, false);
}

// Asymmetric 2-left < 4-right Monoid (L0 < {R0,R1,R2,R3}, L1 < {R2,R3}) for (C4+K1) vee K2
template <typename SR>
struct Asym24Node {
    using Val = typename SR::Val;
    Val dp[4][16];
    Asym24Node() { for (int a=0;a<4;++a) for (int b=0;b<16;++b) dp[a][b]=SR::zero(); dp[0][0]=SR::one(); }
};
template <typename SR>
struct Asym24Seg {
    using Val = typename SR::Val;
    using Node = Asym24Node<SR>;
    int sz; vector<Node> tr;
    explicit Asym24Seg(int64_t n) { sz = safe_segtree_sz(n, "Asym24Seg"); tr.assign(2*sz, Node{}); }
    inline void pull(int u) {
        const auto& L=tr[u<<1]; const auto& R=tr[u<<1|1]; auto& P=tr[u];
        for (int a=0;a<4;++a) for (int b=0;b<16;++b) P.dp[a][b]=SR::zero();
        for (int aL=0;aL<4;++aL) {
            int remA = 3^aL;
            for (int aR=remA;;aR=(aR-1)&remA) {
                int req = ((aR&1)?15:0) | ((aR&2)?12:0);
                for (int bL=0;bL<16;++bL) {
                    if (bL & req) continue;
                    Val lv = L.dp[aL][bL];
                    if (SR::is_zero(lv)) continue;
                    int remB = 15^bL;
                    for (int bR=remB;;bR=(bR-1)&remB) {
                        P.dp[aL|aR][bL|bR] = SR::add(P.dp[aL|aR][bL|bR], SR::mul(lv, R.dp[aR][bR]));
                        if (bR==0) break;
                    }
                }
                if (aR==0) break;
            }
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, Val val) {
        int u=pos+sz;
        if (is_left) tr[u].dp[1<<bit_idx][0]=val;
        else tr[u].dp[0][1<<bit_idx]=val;
        for (u>>=1; u>=1; u>>=1) pull(u);
    }
    inline Val total() const { return tr[1].dp[3][15]; }
};

template <typename SR>
static typename SR::Val asym24_role(const vector<Iv>& P, const vector<Iv>& L0, const vector<Iv>& L1,
                                    const vector<Iv>& R0, const vector<Iv>& R1, const vector<Iv>& R2, const vector<Iv>& R3,
                                    int rP, int rL0, int rL1, int rR0, int rR1, int rR2, int rR3) {
    using Val = typename SR::Val;
    if (P.empty()||L0.empty()||L1.empty()||R0.empty()||R1.empty()||R2.empty()||R3.empty()) return SR::zero();
    struct Key { int val; uint8_t kind; int idx; };
    vector<Key> keys;
    const vector<Iv>* Rs[4] = {&R0, &R1, &R2, &R3}; int rRs[4] = {rR0, rR1, rR2, rR3};
    for (int k=0;k<4;++k) for (int i=0;i<(int)Rs[k]->size();++i) keys.push_back({(*Rs[k])[i].e, (uint8_t)k, i});
    for (int i=0;i<(int)L0.size();++i) keys.push_back({L0[i].s, 4, i});
    for (int i=0;i<(int)L1.size();++i) keys.push_back({L1[i].s, 5, i});
    sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val!=y.val) return x.val<y.val;
        return ((x.kind>=4)?1:0) < ((y.kind>=4)?1:0);
    });
    vector<int> posR[4], posL0(L0.size()), posL1(L1.size());
    for (int k=0;k<4;++k) posR[k].resize(Rs[k]->size());
    for (int p=0;p<(int)keys.size();++p) {
        if (keys[p].kind<4) posR[keys[p].kind][keys[p].idx]=p;
        else if (keys[p].kind==4) posL0[keys[p].idx]=p;
        else posL1[keys[p].idx]=p;
    }
    struct Ev { int t, sub, kind, pos; Val w; };
    vector<Ev> evs;
    for (size_t i=0;i<L0.size();++i) evs.push_back({L0[i].e, rL0>rP?8:2, 10, posL0[i], SR::from_w(L0[i].w)});
    for (size_t i=0;i<L1.size();++i) evs.push_back({L1[i].e, rL1>rP?8:2, 11, posL1[i], SR::from_w(L1[i].w)});
    for (int k=0;k<4;++k) for (size_t i=0;i<Rs[k]->size();++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k]>rP?8:2, 1+k, posR[k][i], SR::from_w((*Rs[k])[i].w)});
        evs.push_back({(*Rs[k])[i].s, 10, -(1+k), posR[k][i], SR::zero()});
    }
    for (auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
    Asym24Seg<SR> st((int)keys.size()); Val ans=SR::zero();
    for (auto& ev : evs) {
        if (ev.kind==99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind==10) st.set_leaf(ev.pos, 1, 0, ev.w);
        else if (ev.kind==11) st.set_leaf(ev.pos, 1, 1, ev.w);
        else if (ev.kind>0) st.set_leaf(ev.pos, 0, ev.kind-1, ev.w);
        else st.set_leaf(ev.pos, 0, (-ev.kind)-1, SR::zero());
    }
    return ans;
}

template <typename SR>
struct Chain23Node {
    using Val = typename SR::Val;
    Val l0=SR::zero(), l1=SR::zero(), l01=SR::zero();
    Val m[8], l1m[8], l01m[8];
    Chain23Node() { for (int i=0;i<8;++i) { m[i]=SR::zero(); l1m[i]=SR::zero(); l01m[i]=SR::zero(); } m[0]=SR::one(); }
};
template <typename SR>
struct Chain23Seg {
    using Val = typename SR::Val;
    using Node = Chain23Node<SR>;
    int sz; vector<Node> tr;
    explicit Chain23Seg(int64_t n) { sz = safe_segtree_sz(n, "Chain23Seg"); tr.assign(2*sz, Node{}); }
    inline void pull(int u) {
        const auto& L=tr[u<<1]; const auto& R=tr[u<<1|1]; auto& P=tr[u];
        P.l0 = SR::add(L.l0, R.l0); P.l1 = SR::add(L.l1, R.l1);
        P.l01 = SR::add(SR::add(L.l01, R.l01), SR::mul(L.l0, R.l1));
        P.m[0]=SR::one(); P.m[1]=SR::add(L.m[1],R.m[1]); P.m[2]=SR::add(L.m[2],R.m[2]); P.m[4]=SR::add(L.m[4],R.m[4]);
        P.m[3]=SR::mul(P.m[1],P.m[2]); P.m[5]=SR::mul(P.m[1],P.m[4]);
        P.m[6]=SR::mul(P.m[2],P.m[4]); P.m[7]=SR::mul(P.m[3],P.m[4]);
        P.l1m[0]=P.l1; P.l01m[0]=P.l01;
        for (int mask=1; mask<8; ++mask) {
            Val v1 = R.l1m[mask];
            Val v01 = SR::add(R.l01m[mask], SR::mul(L.l0, R.l1m[mask]));
            for (int sub=mask;; sub=(sub-1)&mask) {
                Val rm = R.m[mask^sub];
                v1 = SR::add(v1, SR::mul(sub==0?L.l1:L.l1m[sub], rm));
                v01 = SR::add(v01, SR::mul(sub==0?L.l01:L.l01m[sub], rm));
                if (sub==0) break;
            }
            P.l1m[mask]=v1; P.l01m[mask]=v01;
        }
    }
    inline void set_leaf(int pos, int kind, Val val) {
        int u=pos+sz;
        if (kind==0) tr[u].l0=val;
        else if (kind==1) { tr[u].l1=val; tr[u].l1m[0]=val; }
        else {
            tr[u].m[1<<(kind-2)]=val;
            tr[u].m[3]=SR::mul(tr[u].m[1],tr[u].m[2]); tr[u].m[5]=SR::mul(tr[u].m[1],tr[u].m[4]);
            tr[u].m[6]=SR::mul(tr[u].m[2],tr[u].m[4]); tr[u].m[7]=SR::mul(tr[u].m[3],tr[u].m[4]);
        }
        for (u>>=1; u>=1; u>>=1) pull(u);
    }
    inline Val total() const { return tr[1].l01m[7]; }
};

template <typename SR>
static typename SR::Val chain23_role_w(const vector<Iv>& P, const vector<Iv>& B, const vector<typename SR::Val>& bw,
                                       const vector<Iv>& A, const vector<typename SR::Val>& aw,
                                       const vector<Iv>& R0, const vector<Iv>& R1, const vector<Iv>& R2,
                                       int rP, int rB, int rA, int rR0, int rR1, int rR2) {
    using Val = typename SR::Val;
    (void)rA;
    if (P.empty()||B.empty()||A.empty()||R0.empty()||R1.empty()||R2.empty()) return SR::zero();
    struct Key { int val; uint8_t kind; int idx; };
    vector<Key> keys;
    for (int i=0;i<(int)R0.size();++i) keys.push_back({R0[i].e, 0, i});
    for (int i=0;i<(int)R1.size();++i) keys.push_back({R1[i].e, 1, i});
    for (int i=0;i<(int)R2.size();++i) keys.push_back({R2[i].e, 2, i});
    for (int i=0;i<(int)B.size();++i) keys.push_back({B[i].e, 3, i});
    for (int i=0;i<(int)A.size();++i) keys.push_back({A[i].s, 4, i});
    sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val!=y.val) return x.val<y.val;
        int rx = (x.kind<3)?0:(x.kind==3?1:2);
        int ry = (y.kind<3)?0:(y.kind==3?1:2);
        return rx < ry;
    });
    vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posB(B.size()), posA(A.size());
    for (int p=0;p<(int)keys.size();++p) {
        if (keys[p].kind==0) posR0[keys[p].idx]=p;
        else if (keys[p].kind==1) posR1[keys[p].idx]=p;
        else if (keys[p].kind==2) posR2[keys[p].idx]=p;
        else if (keys[p].kind==3) posB[keys[p].idx]=p;
        else posA[keys[p].idx]=p;
    }
    struct Ev { int t, sub, kind, pos; Val w; };
    vector<Ev> evs;
    for (size_t i=0;i<B.size();++i) if (!SR::is_zero(bw[i])) evs.push_back({B[i].e, rB>rP?8:2, 0, posB[i], bw[i]});
    for (size_t i=0;i<A.size();++i) if (!SR::is_zero(aw[i])) evs.push_back({A[i].s, 8, 1, posA[i], aw[i]});
    const vector<Iv>* Rs[3] = {&R0, &R1, &R2}; int rRs[3] = {rR0, rR1, rR2};
    const vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k=0;k<3;++k) for (size_t i=0;i<Rs[k]->size();++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k]>rP?8:2, 2+k, (*pRs[k])[i], SR::from_w((*Rs[k])[i].w)});
        evs.push_back({(*Rs[k])[i].s, 10, -(2+k), (*pRs[k])[i], SR::zero()});
    }
    for (auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
    Chain23Seg<SR> st((int)keys.size()); Val ans=SR::zero();
    for (auto& ev : evs) {
        if (ev.kind==99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind>=0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
static typename SR::Val chain23_role(const vector<Iv>& P, const vector<Iv>& B, const vector<Iv>& A,
                                     const vector<Iv>& R0, const vector<Iv>& R1, const vector<Iv>& R2,
                                     int rP, int rB, int rA, int rR0, int rR1, int rR2) {
    return chain23_role_w<SR>(P, B, raw_w_sr<SR>(B), A, raw_w_sr<SR>(A), R0, R1, R2, rP, rB, rA, rR0, rR1, rR2);
}

template <typename SR>
struct Chain5Node {
    using Val = typename SR::Val;
    Val dp[5][5];
    Chain5Node() { for (int i=0;i<5;++i) for (int j=0;j<5;++j) dp[i][j]=SR::zero(); }
};
template <typename SR>
struct Chain5Seg {
    using Val = typename SR::Val;
    using Node = Chain5Node<SR>;
    int sz; vector<Node> tr;
    explicit Chain5Seg(int64_t n) { sz = safe_segtree_sz(n, "Chain5Seg"); tr.assign(2*sz, Node{}); }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        for (int i=0;i<5;++i) for (int j=i;j<5;++j) {
            Val v = SR::add(L.dp[i][j], R.dp[i][j]);
            for (int k=i;k<j;++k) v = SR::add(v, SR::mul(L.dp[i][k], R.dp[k+1][j]));
            P.dp[i][j] = v;
        }
        return P;
    }
    inline void set_leaf(int pos, int k, Val val) {
        int u=pos+sz;
        tr[u].dp[k][k]=val;
        for (u>>=1; u>=1; u>>=1) tr[u]=merge(tr[u<<1], tr[u<<1|1]);
    }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l+=sz, r+=sz; l<r; l>>=1, r>>=1) {
            if (l&1) Lres = merge(Lres, tr[l++]);
            if (r&1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

template <typename SR>
static typename SR::Val z3b2_w(const vector<Iv>& Z, const vector<Iv>& U1, const vector<Iv>& U2,
                               const vector<Iv>& C, const vector<Iv>& B, const vector<typename SR::Val>& bw,
                               const vector<Iv>& A, const vector<typename SR::Val>& aw) {
    using Val = typename SR::Val;
    if (Z.empty()||U1.empty()||U2.empty()||C.empty()||B.empty()||A.empty()) return SR::zero();
    Val ans = SR::zero();
    // 1. Role C
    {
        struct BAKey { int val; uint8_t kind; int idx; };
        vector<BAKey> bak;
        for (int i=0;i<(int)B.size();++i) if (!SR::is_zero(bw[i])) bak.push_back({B[i].e, 0, i});
        for (int i=0;i<(int)A.size();++i) if (!SR::is_zero(aw[i])) bak.push_back({A[i].s, 1, i});
        sort(bak.begin(), bak.end(), [](const BAKey& x, const BAKey& y) {
            return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
        });
        C4Seg<SR> baseg((int)bak.size());
        for (int p=0;p<(int)bak.size();++p) {
            if (bak[p].kind==0) baseg.set_leaf(p, 0, bw[bak[p].idx]);
            else baseg.set_leaf(p, 1, aw[bak[p].idx]);
        }
        vector<Val> wc(C.size(), SR::zero());
        for (size_t i=0;i<C.size();++i) {
            int l = (int)(upper_bound(bak.begin(), bak.end(), C[i].s, [](int v, const BAKey& k){ return v < k.val; }) - bak.begin());
            int r = (int)(lower_bound(bak.begin(), bak.end(), C[i].e, [](const BAKey& k, int v){ return k.val < v; }) - bak.begin());
            if (l < r) wc[i] = SR::mul(SR::from_w(C[i].w), baseg.query(l, r).cb);
        }
        struct Key { int64_t val; uint8_t kind; int idx; };
        vector<Key> keys;
        for (int i=0;i<(int)Z.size();++i) keys.push_back({-(int64_t)Z[i].e, 0, i});
        for (int i=0;i<(int)U1.size();++i) keys.push_back({-(int64_t)U1[i].s, 1, i});
        for (int i=0;i<(int)U2.size();++i) keys.push_back({-(int64_t)U2[i].s, 2, i});
        sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
            if (x.val!=y.val) return x.val<y.val;
            return (x.kind==0?1:0) < (y.kind==0?1:0);
        });
        vector<int> posU1(U1.size()), posU2(U2.size());
        C4Seg<SR> st2((int)keys.size());
        for (int p=0;p<(int)keys.size();++p) {
            if (keys[p].kind==0) st2.set_leaf(p, 0, SR::from_w(Z[keys[p].idx].w));
            else if (keys[p].kind==1) posU1[keys[p].idx]=p;
            else posU2[keys[p].idx]=p;
        }
        struct Ev { int t, sub, kind, idx; };
        vector<Ev> evs;
        for (int i=0;i<(int)U1.size();++i) evs.push_back({U1[i].e, 8, 0, i});
        for (int i=0;i<(int)U2.size();++i) evs.push_back({U2[i].e, 8, 1, i});
        for (int i=0;i<(int)C.size();++i) if (!SR::is_zero(wc[i])) evs.push_back({C[i].e, 5, 2, i});
        sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
        for (auto& ev : evs) {
            if (ev.kind==0) st2.set_leaf(posU1[ev.idx], 1, SR::from_w(U1[ev.idx].w));
            else if (ev.kind==1) st2.set_leaf(posU2[ev.idx], 2, SR::from_w(U2[ev.idx].w));
            else {
                int l = (int)(lower_bound(keys.begin(), keys.end(), -(int64_t)C[ev.idx].s, [](const Key& k, int64_t v){ return k.val < v; }) - keys.begin());
                if (l < (int)keys.size()) ans = SR::add(ans, SR::mul(wc[ev.idx], st2.query(l, (int)keys.size()).cbd));
            }
        }
    }
    // 2. Role U1 & U2
    auto run_u_role = [&](const vector<Iv>& Uq, const vector<Iv>& Uo, bool q_before_o_on_tie) {
        struct Key { int val; uint8_t kind; int idx; };
        vector<Key> keys;
        for (int i=0;i<(int)B.size();++i) if (!SR::is_zero(bw[i])) keys.push_back({B[i].e, 0, i});
        for (int i=0;i<(int)Z.size();++i) keys.push_back({Z[i].e, 1, i});
        for (int i=0;i<(int)C.size();++i) keys.push_back({C[i].s, 2, i});
        for (int i=0;i<(int)A.size();++i) if (!SR::is_zero(aw[i])) keys.push_back({A[i].s, 3, i});
        for (int i=0;i<(int)Uo.size();++i) keys.push_back({Uo[i].s, 4, i});
        sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
            return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
        });
        vector<int> posC(C.size()), posUo(Uo.size());
        Chain5Seg<SR> st((int)keys.size());
        for (int p=0;p<(int)keys.size();++p) {
            if (keys[p].kind==0) st.set_leaf(p, 3, bw[keys[p].idx]);
            else if (keys[p].kind==1) st.set_leaf(p, 1, SR::from_w(Z[keys[p].idx].w));
            else if (keys[p].kind==2) posC[keys[p].idx]=p;
            else if (keys[p].kind==3) st.set_leaf(p, 4, aw[keys[p].idx]);
            else posUo[keys[p].idx]=p;
        }
        struct Ev { int t, sub, kind, idx; };
        vector<Ev> evs;
        if (q_before_o_on_tie) {
            for (int i=0;i<(int)Uo.size();++i) evs.push_back({Uo[i].e, 8, 0, i});
            for (int i=0;i<(int)Uq.size();++i) evs.push_back({Uq[i].e, 6, 2, i});
            for (int i=0;i<(int)C.size();++i) evs.push_back({C[i].e, 2, 1, i});
        } else {
            for (int i=0;i<(int)Uo.size();++i) evs.push_back({Uo[i].e, 6, 0, i});
            for (int i=0;i<(int)Uq.size();++i) evs.push_back({Uq[i].e, 8, 2, i});
            for (int i=0;i<(int)C.size();++i) evs.push_back({C[i].e, 2, 1, i});
        }
        sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
        for (auto& ev : evs) {
            if (ev.kind==0) st.set_leaf(posUo[ev.idx], 0, SR::from_w(Uo[ev.idx].w));
            else if (ev.kind==1) st.set_leaf(posC[ev.idx], 2, SR::from_w(C[ev.idx].w));
            else {
                int s1 = Uq[ev.idx].s, e1 = Uq[ev.idx].e;
                int r_hi = (int)(lower_bound(keys.begin(), keys.end(), e1, [](const Key& k, int v){ return k.val < v; }) - keys.begin());
                int l_ge = (int)(lower_bound(keys.begin(), keys.end(), pair<int,uint8_t>{s1, 4}, [](const Key& k, const pair<int,uint8_t>& v){
                    return k.val != v.first ? k.val < v.first : k.kind < v.second;
                }) - keys.begin());
                Val sub = SR::zero();
                if (l_ge < r_hi) sub = SR::add(sub, st.query(l_ge, r_hi).dp[0][4]);
                int l_lt = (int)(lower_bound(keys.begin(), keys.end(), s1, [](const Key& k, int v){ return k.val < v; }) - keys.begin());
                int l_gt = (int)(upper_bound(keys.begin(), keys.end(), s1, [](int v, const Key& k){ return v < k.val; }) - keys.begin());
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
static typename SR::Val z3b2(const vector<Iv>& Z, const vector<Iv>& U1, const vector<Iv>& U2,
                             const vector<Iv>& C, const vector<Iv>& B, const vector<Iv>& A) {
    return z3b2_w<SR>(Z, U1, U2, C, B, raw_w_sr<SR>(B), A, raw_w_sr<SR>(A));
}

template <typename SR>
static typename SR::Val ordered_pair_active(const vector<Iv>& P, const vector<typename SR::Val>& pw, int rP,
                                            const vector<Iv>& X, const vector<typename SR::Val>& xw, int rX,
                                            const vector<Iv>& Y, const vector<typename SR::Val>& yw, int rY) {
    using Val = typename SR::Val;
    if (P.empty()||X.empty()||Y.empty()) return SR::zero();
    struct Key { int e, r, kind, idx; };
    vector<Key> keys;
    for (int i=0;i<(int)X.size();++i) keys.push_back({X[i].e, rX, 0, i});
    for (int i=0;i<(int)Y.size();++i) keys.push_back({Y[i].e, rY, 1, i});
    sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        return a.e != b.e ? a.e < b.e : a.r < b.r;
    });
    vector<int> posX(X.size()), posY(Y.size());
    for (int p=0;p<(int)keys.size();++p) {
        if (keys[p].kind==0) posX[keys[p].idx]=p; else posY[keys[p].idx]=p;
    }
    struct Ev { int t, sub, kind, pos; Val w; };
    vector<Ev> evs;
    for (size_t i=0;i<X.size();++i) if (!SR::is_zero(xw[i])) {
        evs.push_back({X[i].e, rX>rP?8:2, 0, posX[i], xw[i]});
        evs.push_back({X[i].s, 10, 2, posX[i], SR::zero()});
    }
    for (size_t i=0;i<Y.size();++i) if (!SR::is_zero(yw[i])) {
        evs.push_back({Y[i].e, rY>rP?8:2, 1, posY[i], yw[i]});
        evs.push_back({Y[i].s, 10, 3, posY[i], SR::zero()});
    }
    for (size_t i=0;i<P.size();++i) if (!SR::is_zero(pw[i])) evs.push_back({P[i].e, 5, 4, 0, pw[i]});
    sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.t!=b.t ? a.t>b.t : a.sub>b.sub; });
    C4Seg<SR> st((int)keys.size()); Val ans=SR::zero();
    for (auto& ev : evs) {
        if (ev.kind==0) st.set_leaf(ev.pos, 0, ev.w);
        else if (ev.kind==1) st.set_leaf(ev.pos, 1, ev.w);
        else if (ev.kind==2) st.set_leaf(ev.pos, 0, SR::zero());
        else if (ev.kind==3) st.set_leaf(ev.pos, 1, SR::zero());
        else ans = SR::add(ans, SR::mul(ev.w, st.tr[1].cb));
    }
    return ans;
}

// ============================================================================
// OPEN #4 & OPEN #5: (P3+K1) vee bar(K2) & (P3+K1) vee K2 (O(N log N))
// ============================================================================
template <typename SR>
static typename SR::Val solve_p3_k1_join(const vector<Iv>& Z, const vector<Iv>& U1, const vector<Iv>& U2,
                                         const vector<Iv>& A, const vector<Iv>& B, const vector<Iv>& C,
                                         bool has_u1u2) {
    using Val = typename SR::Val;
    if (Z.empty()||U1.empty()||U2.empty()||A.empty()||B.empty()||C.empty()) return SR::zero();
    const int rZ=0, rU1=1, rU2=2, rC=3, rA=4, rB=5;
    Val ans = SR::zero();
    if (has_u1u2) {
        ans = SR::add(ans, helly_pivot<SR>(U1, rU1, {&Z,&U2,&A,&B,&C}, {rZ,rU2,rA,rB,rC}));
        ans = SR::add(ans, helly_pivot<SR>(U2, rU2, {&Z,&U1,&A,&B,&C}, {rZ,rU1,rA,rB,rC}));
    } else {
        ans = SR::add(ans, k14_role<SR>(U1, U2, {&Z,&A,&B,&C}, rU1, rU2, {rZ,rA,rB,rC}));
        ans = SR::add(ans, k14_role<SR>(U2, U1, {&Z,&A,&B,&C}, rU2, rU1, {rZ,rA,rB,rC}));
    }
    {
        vector<int> ec(C.size()); for (size_t i=0;i<C.size();++i) ec[i]=C[i].e;
        auto aA = active_at_points<SR>(ec, A, false, rA>rC);
        auto aB = active_at_points<SR>(ec, B, false, rB>rC);
        vector<Val> cw(C.size());
        for (size_t i=0;i<C.size();++i) cw[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aA[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(C, cw, U1, U2, Z, raw_w_sr<SR>(Z), rC, rU1, rU2, rZ, false));
    }
    ans = SR::add(ans, asym23_role<SR>(A, B, Z, C, U1, U2, rA, rB, rZ, rC, rU1, rU2));
    ans = SR::add(ans, asym23_role<SR>(B, A, Z, C, U1, U2, rB, rA, rZ, rC, rU1, rU2));
    ans = SR::add(ans, helly_pivot<SR>(Z, rZ, {&U1,&U2,&A,&B,&C}, {rU1,rU2,rA,rB,rC}));
    {
        vector<int> sc(C.size()); for (size_t i=0;i<C.size();++i) sc[i]=C[i].s;
        auto aA = active_at_points<SR>(sc, A, false, false);
        auto aB = active_at_points<SR>(sc, B, false, false);
        vector<Val> wc(C.size());
        for (size_t i=0;i<C.size();++i) wc[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aA[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, C, wc, rZ, rU1, rU2, rC, true));
    }
    {
        vector<int> sa(A.size()); for (size_t i=0;i<A.size();++i) sa[i]=A[i].s;
        auto aC = active_at_points<SR>(sa, C, true, false);
        auto aB = active_at_points<SR>(sa, B, false, false);
        vector<Val> wa(A.size());
        for (size_t i=0;i<A.size();++i) wa[i] = SR::mul(SR::from_w(A[i].w), SR::mul(aC[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, A, wa, rZ, rU1, rU2, rA, true));
    }
    {
        vector<int> sb(B.size()); for (size_t i=0;i<B.size();++i) sb[i]=B[i].s;
        auto aC = active_at_points<SR>(sb, C, true, false);
        auto aA = active_at_points<SR>(sb, A, true, false);
        vector<Val> wb(B.size());
        for (size_t i=0;i<B.size();++i) wb[i] = SR::mul(SR::from_w(B[i].w), SR::mul(aC[i], aA[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, B, wb, rZ, rU1, rU2, rB, true));
    }
    ans = SR::add(ans, chain23_role<SR>(Z, B, A, C, U1, U2, rZ, rB, rA, rC, rU1, rU2));
    ans = SR::add(ans, chain23_role<SR>(Z, A, B, C, U1, U2, rZ, rA, rB, rC, rU1, rU2));
    ans = SR::add(ans, z3b2<SR>(Z, U1, U2, C, B, A));
    ans = SR::add(ans, z3b2<SR>(Z, U1, U2, C, A, B));
    return ans;
}

// ============================================================================
// OPEN #1 (K_{3,3}-e), OPEN #2 (m=9), OPEN #3 (m=10) (O(N log N))
// ============================================================================
template <typename SR>
static typename SR::Val solve_k33_minus_e_family(const vector<Iv>& U, const vector<Iv>& A1, const vector<Iv>& A2,
                                                 const vector<Iv>& B1, const vector<Iv>& B2, const vector<Iv>& V,
                                                 bool chord_a, bool chord_b) {
    using Val = typename SR::Val;
    if (U.empty()||A1.empty()||A2.empty()||B1.empty()||B2.empty()||V.empty()) return SR::zero();
    const int rU=0, rA1=1, rA2=2, rB1=3, rB2=4, rV=5;
    Val ans = SR::zero();

    auto mid_pivot = [&](const vector<Iv>& P, int rP, const vector<Iv>& P2, int rP2,
                         const vector<Iv>& End, int rEnd,
                         const vector<Iv>& Q1, int rQ1, const vector<Iv>& Q2, int rQ2,
                         const vector<Iv>& Far, int rFar, bool has_chord) -> Val {
        if (has_chord) {
            vector<int> ep(P.size()); for (size_t i=0;i<P.size();++i) ep[i]=P[i].e;
            auto aEnd = active_at_points<SR>(ep, End, false, rEnd>rP);
            auto aP2  = active_at_points<SR>(ep, P2, false, rP2>rP);
            vector<Val> pw(P.size());
            for (size_t i=0;i<P.size();++i) pw[i] = SR::mul(SR::from_w(P[i].w), SR::mul(aEnd[i], aP2[i]));
            return c4_role<SR>(P, pw, Q1, Q2, Far, raw_w_sr<SR>(Far), rP, rQ1, rQ2, rFar, false);
        } else {
            return asym23_role<SR>(P, P2, Far, End, Q1, Q2, rP, rP2, rFar, rEnd, rQ1, rQ2);
        }
    };
    ans = SR::add(ans, mid_pivot(A1, rA1, A2, rA2, U, rU, B1, rB1, B2, rB2, V, rV, chord_a));
    ans = SR::add(ans, mid_pivot(A2, rA2, A1, rA1, U, rU, B1, rB1, B2, rB2, V, rV, chord_a));
    ans = SR::add(ans, mid_pivot(B1, rB1, B2, rB2, V, rV, A1, rA1, A2, rA2, U, rU, chord_b));
    ans = SR::add(ans, mid_pivot(B2, rB2, B1, rB1, V, rV, A1, rA1, A2, rA2, U, rU, chord_b));

    auto end_pivot = [&](const vector<Iv>& End, int rEnd,
                         const vector<Iv>& X1, int rX1, const vector<Iv>& X2, int rX2,
                         const vector<Iv>& Y1, int rY1, const vector<Iv>& Y2, int rY2,
                         const vector<Iv>& Far, int rFar, bool chord_y) -> Val {
        Val sub = helly_pivot<SR>(End, rEnd, {&X1,&X2,&Y1,&Y2,&Far}, {rX1,rX2,rY1,rY2,rFar});
        {
            vector<int> sy1(Y1.size()); for (size_t i=0;i<Y1.size();++i) sy1[i]=Y1[i].s;
            auto aY2 = active_at_points<SR>(sy1, Y2, rY2<rY1, false);
            auto aF  = active_at_points<SR>(sy1, Far, rFar<rY1, false);
            vector<Val> wy1(Y1.size());
            for (size_t i=0;i<Y1.size();++i) wy1[i] = SR::mul(SR::from_w(Y1[i].w), SR::mul(aY2[i], aF[i]));
            sub = SR::add(sub, c4_role<SR>(End, raw_w_sr<SR>(End), X1, X2, Y1, wy1, rEnd, rX1, rX2, rY1, true));
        }
        {
            vector<int> sy2(Y2.size()); for (size_t i=0;i<Y2.size();++i) sy2[i]=Y2[i].s;
            auto aY1 = active_at_points<SR>(sy2, Y1, rY1<rY2, false);
            auto aF  = active_at_points<SR>(sy2, Far, rFar<rY2, false);
            vector<Val> wy2(Y2.size());
            for (size_t i=0;i<Y2.size();++i) wy2[i] = SR::mul(SR::from_w(Y2[i].w), SR::mul(aY1[i], aF[i]));
            sub = SR::add(sub, c4_role<SR>(End, raw_w_sr<SR>(End), X1, X2, Y2, wy2, rEnd, rX1, rX2, rY2, true));
        }
        if (!chord_y) {
            sub = SR::add(sub, chain23_role<SR>(End, Y1, Y2, Far, X1, X2, rEnd, rY1, rY2, rFar, rX1, rX2));
            sub = SR::add(sub, chain23_role<SR>(End, Y2, Y1, Far, X1, X2, rEnd, rY2, rY1, rFar, rX1, rX2));
            sub = SR::add(sub, z3b2<SR>(End, X1, X2, Far, Y1, Y2));
            sub = SR::add(sub, z3b2<SR>(End, X1, X2, Far, Y2, Y1));
        }
        {
            vector<int> sf(Far.size()); for (size_t i=0;i<Far.size();++i) sf[i]=Far[i].s;
            auto aY1 = active_at_points<SR>(sf, Y1, rY1<rFar, false);
            auto aY2 = active_at_points<SR>(sf, Y2, rY2<rFar, false);
            vector<Val> wf(Far.size());
            for (size_t i=0;i<Far.size();++i) wf[i] = SR::mul(SR::from_w(Far[i].w), SR::mul(aY1[i], aY2[i]));
            sub = SR::add(sub, c4_role<SR>(End, raw_w_sr<SR>(End), X1, X2, Far, wf, rEnd, rX1, rX2, rFar, true));
        }
        {
            auto wX1 = c4_role_per_a<SR>(X1, raw_w_sr<SR>(X1), Y1, Y2, Far, raw_w_sr<SR>(Far), rX1, rY1, rY2, rFar, true);
            sub = SR::add(sub, ordered_pair_active<SR>(End, raw_w_sr<SR>(End), rEnd, X1, wX1, rX1, X2, raw_w_sr<SR>(X2), rX2));
            auto wX2 = c4_role_per_a<SR>(X2, raw_w_sr<SR>(X2), Y1, Y2, Far, raw_w_sr<SR>(Far), rX2, rY1, rY2, rFar, true);
            sub = SR::add(sub, ordered_pair_active<SR>(End, raw_w_sr<SR>(End), rEnd, X2, wX2, rX2, X1, raw_w_sr<SR>(X1), rX1));
        }
        return sub;
    };

    ans = SR::add(ans, end_pivot(U, rU, A1, rA1, A2, rA2, B1, rB1, B2, rB2, V, rV, chord_b));
    ans = SR::add(ans, end_pivot(V, rV, B1, rB1, B2, rB2, A1, rA1, A2, rA2, U, rU, chord_a));
    return ans;
}

// ============================================================================
// BLOCK-CUT TREE MARGINALIZERS (K_r (K2..K5+), C4, K4-e deg2 & deg3) IN O(N log N)
// Weighted *_w variants propagate lossless vector<Val> across arbitrary BCT depth;
// non-_w wrappers take raw weights. All return aligned with V[0..|V|-1] (without wV).
// ============================================================================
template <typename SR>
static vector<typename SR::Val> kr_marginal_w(const vector<Iv>& V,
                                              const vector<const vector<Iv>*>& Us,
                                              const vector<vector<typename SR::Val>>& wUs) {
    using Val = typename SR::Val;
    vector<Val> out(V.size(), SR::zero());
    if (V.empty()) return out;
    int m = (int)Us.size();
    if (m == 0) {
        fill(out.begin(), out.end(), SR::one());
        return out;
    }
    if ((int)wUs.size() != m) die("kr_marginal_w size mismatch");
    for (int j = 0; j < m; ++j) if (Us[j]->empty()) return out;

    // rank(V)=0 < rank(Us[0])=1 < ... < rank(Us[m-1])=m
    vector<int> ev_pts(V.size());
    for (size_t i = 0; i < V.size(); ++i) ev_pts[i] = V[i].e;
    vector<Val> accV(V.size(), SR::one());
    for (int j = 0; j < m; ++j) {
        auto act = active_at_points_w<SR>(ev_pts, *Us[j], wUs[j], false, true);
        for (size_t i = 0; i < V.size(); ++i) accV[i] = SR::mul(accV[i], act[i]);
    }
    for (size_t i = 0; i < V.size(); ++i) out[i] = SR::add(out[i], accV[i]);

    for (int pi = 0; pi < m; ++pi) {
        const auto& P = *Us[pi];
        vector<int> ep(P.size());
        for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
        vector<Val> acc = wUs[pi];
        for (int oj = 0; oj < m; ++oj) if (oj != pi) {
            auto act = active_at_points_w<SR>(ep, *Us[oj], wUs[oj], false, oj > pi);
            for (size_t i = 0; i < P.size(); ++i) acc[i] = SR::mul(acc[i], act[i]);
        }
        vector<int> coords = ep;
        sort(coords.begin(), coords.end());
        coords.erase(unique(coords.begin(), coords.end()), coords.end());
        StaticRangeSeg<SR> seg((int)coords.size());
        for (size_t i = 0; i < P.size(); ++i) {
            int pos = (int)(lower_bound(coords.begin(), coords.end(), P[i].e) - coords.begin());
            seg.add_at(pos, acc[i]);
        }
        for (size_t i = 0; i < V.size(); ++i) {
            int l = (int)(upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
            int r = (int)(lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
            out[i] = SR::add(out[i], seg.query(l, r));
        }
    }
    return out;
}

template <typename SR>
static vector<typename SR::Val> k2_marginal_w(const vector<Iv>& V, const vector<Iv>& U,
                                              const vector<typename SR::Val>& wU) {
    // (e_u > s_v && s_u < e_v): Case 1 (p=V): active at e_v; Case 2 (p=U): s_v < e_u < e_v.
    return kr_marginal_w<SR>(V, {&U}, {wU});
}
template <typename SR>
static vector<typename SR::Val> k2_marginal(const vector<Iv>& V, const vector<Iv>& U) {
    return k2_marginal_w<SR>(V, U, raw_w_sr<SR>(U));
}

template <typename SR>
static vector<typename SR::Val> k3_marginal_w(const vector<Iv>& V, const vector<Iv>& A,
                                              const vector<typename SR::Val>& wA,
                                              const vector<Iv>& B, const vector<typename SR::Val>& wB) {
    return kr_marginal_w<SR>(V, {&A, &B}, {wA, wB});
}
template <typename SR>
static vector<typename SR::Val> k3_marginal(const vector<Iv>& V, const vector<Iv>& A, const vector<Iv>& B) {
    return k3_marginal_w<SR>(V, A, raw_w_sr<SR>(A), B, raw_w_sr<SR>(B));
}

template <typename SR>
static vector<typename SR::Val> k4_marginal_w(const vector<Iv>& V, const vector<Iv>& A,
                                              const vector<typename SR::Val>& wA,
                                              const vector<Iv>& B, const vector<typename SR::Val>& wB,
                                              const vector<Iv>& C, const vector<typename SR::Val>& wC) {
    return kr_marginal_w<SR>(V, {&A, &B, &C}, {wA, wB, wC});
}
template <typename SR>
static vector<typename SR::Val> k4_marginal(const vector<Iv>& V, const vector<Iv>& A,
                                            const vector<Iv>& B, const vector<Iv>& C) {
    return k4_marginal_w<SR>(V, A, raw_w_sr<SR>(A), B, raw_w_sr<SR>(B), C, raw_w_sr<SR>(C));
}

template <typename SR>
static void c4_side_pivots_into_w(const vector<Iv>& V,
                                  const vector<Iv>& A, const vector<typename SR::Val>& wA,
                                  const vector<Iv>& B, const vector<typename SR::Val>& wB,
                                  const vector<Iv>& C, const vector<typename SR::Val>& wC,
                                  bool has_ab_edge, vector<typename SR::Val>& out) {
    using Val = typename SR::Val;
    const int rC = 3;
    auto run_side_pivot = [&](const vector<Iv>& P, const vector<Val>& wP, int rP,
                              const vector<Iv>& O, const vector<Val>& wO, int rO) {
        // Subcase 1: s_O < e_P (always holds if has_ab_edge)
        {
            vector<int> ep(P.size()); for (size_t i=0;i<P.size();++i) ep[i]=P[i].e;
            auto aO = active_at_points_w<SR>(ep, O, wO, false, rO > rP);
            auto aC = active_at_points_w<SR>(ep, C, wC, false, rC > rP);
            vector<int> coords = ep;
            sort(coords.begin(), coords.end()); coords.erase(unique(coords.begin(), coords.end()), coords.end());
            StaticRangeSeg<SR> seg((int)coords.size());
            for (size_t i=0;i<P.size();++i) {
                int pos = (int)(lower_bound(coords.begin(), coords.end(), P[i].e) - coords.begin());
                seg.add_at(pos, SR::mul(wP[i], SR::mul(aO[i], aC[i])));
            }
            for (size_t i=0;i<V.size();++i) {
                int l = (int)(upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
                int r = (int)(lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
                out[i] = SR::add(out[i], seg.query(l, r));
            }
        }
        // Subcase 2: s_O >= e_P (only when !has_ab_edge)
        if (!has_ab_edge) {
            // Precompute G_PO(L, R) = sum_{L < e_P <= s_O < R} w_P * w_O via C4Seg
            struct POKey { int val; uint8_t kind; int idx; };
            vector<POKey> pok;
            for (int i=0;i<(int)P.size();++i) pok.push_back({P[i].e, 0, i});
            for (int i=0;i<(int)O.size();++i) pok.push_back({O[i].s, 1, i});
            sort(pok.begin(), pok.end(), [](const POKey& x, const POKey& y) {
                return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
            });
            C4Seg<SR> poseg((int)pok.size());
            for (int p=0;p<(int)pok.size();++p) {
                if (pok[p].kind==0) poseg.set_leaf(p, 0, wP[pok[p].idx]);
                else poseg.set_leaf(p, 1, wO[pok[p].idx]);
            }
            auto query_po = [&](int Lval, int Rval) -> Val {
                int l = (int)(upper_bound(pok.begin(), pok.end(), Lval, [](int v, const POKey& k){ return v < k.val; }) - pok.begin());
                int r = (int)(lower_bound(pok.begin(), pok.end(), Rval, [](const POKey& k, int v){ return k.val < v; }) - pok.begin());
                return (l < r) ? poseg.query(l, r).cb : SR::zero();
            };
            // A2-1: s_V < s_C and e_C < e_V
            {
                vector<int> coords; for (auto& x : C) coords.push_back(x.s);
                sort(coords.begin(), coords.end()); coords.erase(unique(coords.begin(), coords.end()), coords.end());
                StaticRangeSeg<SR> seg((int)coords.size());
                struct Ev { int t, sub, kind, idx; };
                vector<Ev> evs;
                for (int i=0;i<(int)C.size();++i) evs.push_back({C[i].e, 8, 0, i});
                for (int i=0;i<(int)V.size();++i) evs.push_back({V[i].e, 5, 1, i});
                sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t<y.t : x.sub<y.sub; });
                for (auto& ev : evs) {
                    if (ev.kind==0) {
                        Val g = SR::mul(wC[ev.idx], query_po(C[ev.idx].s, C[ev.idx].e));
                        int p = (int)(lower_bound(coords.begin(), coords.end(), C[ev.idx].s) - coords.begin());
                        seg.add_at(p, g);
                    } else {
                        int l = (int)(upper_bound(coords.begin(), coords.end(), V[ev.idx].s) - coords.begin());
                        out[ev.idx] = SR::add(out[ev.idx], seg.query(l, (int)coords.size()));
                    }
                }
            }
            // A2-2: s_C <= s_V and e_V <= e_C
            {
                vector<int> coords; for (auto& x : C) coords.push_back(x.e);
                sort(coords.begin(), coords.end()); coords.erase(unique(coords.begin(), coords.end()), coords.end());
                StaticRangeSeg<SR> seg((int)coords.size());
                struct Ev { int t, sub, kind, idx; };
                vector<Ev> evs;
                for (int i=0;i<(int)C.size();++i) evs.push_back({C[i].s, 2, 0, i});
                for (int i=0;i<(int)V.size();++i) evs.push_back({V[i].s, 5, 1, i});
                sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t<y.t : x.sub<y.sub; });
                for (auto& ev : evs) {
                    if (ev.kind==0) {
                        int p = (int)(lower_bound(coords.begin(), coords.end(), C[ev.idx].e) - coords.begin());
                        seg.add_at(p, wC[ev.idx]);
                    } else {
                        int l = (int)(lower_bound(coords.begin(), coords.end(), V[ev.idx].e) - coords.begin());
                        Val cov = seg.query(l, (int)coords.size());
                        out[ev.idx] = SR::add(out[ev.idx], SR::mul(cov, query_po(V[ev.idx].s, V[ev.idx].e)));
                    }
                }
            }
            // A2-3: s_V < s_C and e_V <= e_C (sweep right-to-left: t desc)
            {
                struct Key { int val; uint8_t kind; int idx; };
                vector<Key> keys;
                for (int i=0;i<(int)P.size();++i) keys.push_back({P[i].e, 0, i});
                for (int i=0;i<(int)C.size();++i) keys.push_back({C[i].s, 1, i});
                for (int i=0;i<(int)O.size();++i) keys.push_back({O[i].s, 2, i});
                sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                    return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
                });
                vector<int> posC(C.size());
                Chain5Seg<SR> st((int)keys.size());
                for (int p=0;p<(int)keys.size();++p) {
                    if (keys[p].kind==0) st.set_leaf(p, 1, wP[keys[p].idx]);
                    else if (keys[p].kind==1) posC[keys[p].idx]=p;
                    else st.set_leaf(p, 2, wO[keys[p].idx]);
                }
                struct Ev { int t, sub, kind, idx; };
                vector<Ev> evs;
                for (int i=0;i<(int)C.size();++i) evs.push_back({C[i].e, 8, 0, i});
                for (int i=0;i<(int)V.size();++i) evs.push_back({V[i].e, 5, 1, i});
                sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
                for (auto& ev : evs) {
                    if (ev.kind==0) st.set_leaf(posC[ev.idx], 0, wC[ev.idx]);
                    else {
                        int l = (int)(upper_bound(keys.begin(), keys.end(), V[ev.idx].s, [](int v, const Key& k){ return v < k.val; }) - keys.begin());
                        int r = (int)(lower_bound(keys.begin(), keys.end(), V[ev.idx].e, [](const Key& k, int v){ return k.val < v; }) - keys.begin());
                        if (l < r) out[ev.idx] = SR::add(out[ev.idx], st.query(l, r).dp[0][2]);
                    }
                }
            }
            // A2-4: s_C <= s_V and e_C < e_V (sweep left-to-right: t asc)
            {
                struct Key { int val; uint8_t kind; int idx; };
                vector<Key> keys;
                for (int i=0;i<(int)P.size();++i) keys.push_back({P[i].e, 0, i});
                for (int i=0;i<(int)C.size();++i) keys.push_back({C[i].e, 1, i});
                for (int i=0;i<(int)O.size();++i) keys.push_back({O[i].s, 2, i});
                sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                    return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
                });
                vector<int> posP(P.size()), posC(C.size());
                Chain5Seg<SR> st((int)keys.size());
                for (int p=0;p<(int)keys.size();++p) {
                    if (keys[p].kind==0) { posP[keys[p].idx]=p; st.set_leaf(p, 0, wP[keys[p].idx]); }
                    else if (keys[p].kind==1) posC[keys[p].idx]=p;
                    else st.set_leaf(p, 1, wO[keys[p].idx]);
                }
                struct Ev { int t, sub, kind, idx; };
                vector<Ev> evs;
                for (int i=0;i<(int)C.size();++i) evs.push_back({C[i].s, 2, 0, i});
                for (int i=0;i<(int)P.size();++i) evs.push_back({P[i].e, 3, 1, i});
                for (int i=0;i<(int)V.size();++i) evs.push_back({V[i].s, 5, 2, i});
                sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t<y.t : x.sub<y.sub; });
                for (auto& ev : evs) {
                    if (ev.kind==0) st.set_leaf(posC[ev.idx], 2, wC[ev.idx]);
                    else if (ev.kind==1) st.set_leaf(posP[ev.idx], 0, SR::zero());
                    else {
                        int r = (int)(lower_bound(keys.begin(), keys.end(), V[ev.idx].e, [](const Key& k, int v){ return k.val < v; }) - keys.begin());
                        if (0 < r) out[ev.idx] = SR::add(out[ev.idx], st.query(0, r).dp[0][2]);
                    }
                }
            }
        }
    };
    run_side_pivot(A, wA, 1, B, wB, 2);
    run_side_pivot(B, wB, 2, A, wA, 1);
}

template <typename SR>
static vector<typename SR::Val> c4_or_k4e_deg2_marginal_w(const vector<Iv>& V,
                                                          const vector<Iv>& A, const vector<typename SR::Val>& wA,
                                                          const vector<Iv>& B, const vector<typename SR::Val>& wB,
                                                          const vector<Iv>& C, const vector<typename SR::Val>& wC,
                                                          bool has_ab_edge) {
    using Val = typename SR::Val;
    vector<Val> out(V.size(), SR::zero());
    if (V.empty()||A.empty()||B.empty()||C.empty()) return out;
    const int rV=0, rA=1, rB=2, rC=3;

    // 1. p = V: c4_role_per_a_w with unit weights on V and weighted A, B, C
    {
        vector<Val> ones(V.size(), SR::one());
        auto pv = c4_role_per_a_w<SR>(V, ones, A, wA, B, wB, C, wC, rV, rA, rB, rC, false);
        for (size_t i=0;i<V.size();++i) out[i] = SR::add(out[i], pv[i]);
    }

    // 2. p = C (e_C < e_V strictly, rC=3 > rV=0, rA=1 < 3, rB=2 < 3)
    {
        // Case I: e_V >= min(e_A, e_B)
        auto run_case1 = [&](const vector<Iv>& X, const vector<Val>& wX,
                             const vector<Iv>& Y, const vector<Val>& wY, bool eq_xy) {
            struct Key { int val; uint8_t kind; int idx; }; // 0=C(e_C), 1=Y(s_Y)
            vector<Key> keys;
            for (int i=0;i<(int)C.size();++i) keys.push_back({C[i].e, 0, i});
            for (int i=0;i<(int)Y.size();++i) keys.push_back({Y[i].s, 1, i});
            sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
            });
            vector<int> posY(Y.size());
            C4Seg<SR> st((int)keys.size());
            for (int p=0;p<(int)keys.size();++p) {
                if (keys[p].kind==0) st.set_leaf(p, 1, wC[keys[p].idx]);
                else posY[keys[p].idx]=p;
            }
            struct Ev { int t, sub, kind, idx; }; // 0=Y ins, 1=X qry
            vector<Ev> evs;
            for (int i=0;i<(int)Y.size();++i) evs.push_back({Y[i].e, eq_xy ? 8 : 2, 0, i});
            for (int i=0;i<(int)X.size();++i) evs.push_back({X[i].e, 5, 1, i});
            sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
            vector<Val> gx(X.size(), SR::zero());
            for (auto& ev : evs) {
                if (ev.kind==0) st.set_leaf(posY[ev.idx], 0, wY[ev.idx]);
                else {
                    int sx = X[ev.idx].s, ex = X[ev.idx].e;
                    int l_gt = (int)(upper_bound(keys.begin(), keys.end(), sx, [](int v, const Key& k){ return v < k.val; }) - keys.begin());
                    int r_lt = (int)(lower_bound(keys.begin(), keys.end(), ex, [](const Key& k, int v){ return k.val < v; }) - keys.begin());
                    Val sub = SR::zero();
                    if (l_gt < r_lt) {
                        sub = SR::add(sub, st.query(l_gt, r_lt).cb);
                        if (0 < l_gt) {
                            sub = SR::add(sub, SR::mul(st.query(0, l_gt).c, st.query(l_gt, r_lt).b));
                        }
                    }
                    gx[ev.idx] = SR::mul(wX[ev.idx], sub);
                }
            }
            vector<int> coords; for (auto& x : X) coords.push_back(x.e);
            sort(coords.begin(), coords.end()); coords.erase(unique(coords.begin(), coords.end()), coords.end());
            StaticRangeSeg<SR> seg((int)coords.size());
            for (size_t i=0;i<X.size();++i) {
                int p = (int)(lower_bound(coords.begin(), coords.end(), X[i].e) - coords.begin());
                seg.add_at(p, gx[i]);
            }
            for (size_t i=0;i<V.size();++i) {
                int l = (int)(upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
                int r = (int)(upper_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
                out[i] = SR::add(out[i], seg.query(l, r));
            }
        };
        run_case1(A, wA, B, wB, true);
        run_case1(B, wB, A, wA, false);

        // Case II: e_V < min(e_A, e_B) => s_A < e_C < e_V < e_A and s_B < e_C < e_V < e_B
        {
            struct Key { int64_t val; uint8_t kind; int idx; }; // 0=C(-e_C), 1=A(-s_A), 2=B(-s_B)
            vector<Key> keys;
            for (int i=0;i<(int)C.size();++i) keys.push_back({-(int64_t)C[i].e, 0, i});
            for (int i=0;i<(int)A.size();++i) keys.push_back({-(int64_t)A[i].s, 1, i});
            for (int i=0;i<(int)B.size();++i) keys.push_back({-(int64_t)B[i].s, 2, i});
            sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                if (x.val!=y.val) return x.val<y.val;
                return (x.kind==0?1:0) < (y.kind==0?1:0);
            });
            vector<int> posA(A.size()), posB(B.size());
            C4Seg<SR> st((int)keys.size());
            for (int p=0;p<(int)keys.size();++p) {
                if (keys[p].kind==0) st.set_leaf(p, 0, wC[keys[p].idx]);
                else if (keys[p].kind==1) posA[keys[p].idx]=p;
                else posB[keys[p].idx]=p;
            }
            struct Ev { int t, sub, kind, idx; };
            vector<Ev> evs;
            for (int i=0;i<(int)A.size();++i) evs.push_back({A[i].e, 2, 0, i});
            for (int i=0;i<(int)B.size();++i) evs.push_back({B[i].e, 2, 1, i});
            for (int i=0;i<(int)V.size();++i) evs.push_back({V[i].e, 5, 2, i});
            sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t!=y.t ? x.t>y.t : x.sub>y.sub; });
            for (auto& ev : evs) {
                if (ev.kind==0) st.set_leaf(posA[ev.idx], 1, wA[ev.idx]);
                else if (ev.kind==1) st.set_leaf(posB[ev.idx], 2, wB[ev.idx]);
                else {
                    int l = (int)(upper_bound(keys.begin(), keys.end(), -(int64_t)V[ev.idx].e, [](int64_t v, const Key& k){ return v < k.val; }) - keys.begin());
                    if (l < (int)keys.size()) out[ev.idx] = SR::add(out[ev.idx], st.query(l, (int)keys.size()).cbd);
                }
            }
        }
    }

    // 3. p = A (rA=1) and p = B (rB=2) via shared helper
    c4_side_pivots_into_w<SR>(V, A, wA, B, wB, C, wC, has_ab_edge, out);
    return out;
}

template <typename SR>
static vector<typename SR::Val> c4_or_k4e_deg2_marginal(const vector<Iv>& V, const vector<Iv>& A,
                                                        const vector<Iv>& B, const vector<Iv>& C,
                                                        bool has_ab_edge) {
    return c4_or_k4e_deg2_marginal_w<SR>(V, A, raw_w_sr<SR>(A), B, raw_w_sr<SR>(B), C, raw_w_sr<SR>(C), has_ab_edge);
}

template <typename SR>
static vector<typename SR::Val> k4e_deg3_marginal_w(const vector<Iv>& V,
                                                    const vector<Iv>& A, const vector<typename SR::Val>& wA,
                                                    const vector<Iv>& B, const vector<typename SR::Val>& wB,
                                                    const vector<Iv>& C, const vector<typename SR::Val>& wC) {
    using Val = typename SR::Val;
    vector<Val> out(V.size(), SR::zero());
    if (V.empty()||A.empty()||B.empty()||C.empty()) return out;
    // p = V
    {
        vector<int> pts(V.size()); for (size_t i=0;i<V.size();++i) pts[i]=V[i].e;
        auto aA = active_at_points_w<SR>(pts, A, wA, false, true);
        auto aB = active_at_points_w<SR>(pts, B, wB, false, true);
        auto aC = active_at_points_w<SR>(pts, C, wC, false, true);
        for (size_t i=0;i<V.size();++i) out[i] = SR::add(out[i], SR::mul(aA[i], SR::mul(aB[i], aC[i])));
    }
    // p = C (e_C < e_V strictly, e_A > e_C, e_B > e_C)
    {
        vector<int> ec(C.size()); for (size_t i=0;i<C.size();++i) ec[i]=C[i].e;
        auto aA = active_at_points_w<SR>(ec, A, wA, false, false);
        auto aB = active_at_points_w<SR>(ec, B, wB, false, false);
        vector<int> coords = ec;
        sort(coords.begin(), coords.end()); coords.erase(unique(coords.begin(), coords.end()), coords.end());
        StaticRangeSeg<SR> seg((int)coords.size());
        for (size_t i=0;i<C.size();++i) {
            int pos = (int)(lower_bound(coords.begin(), coords.end(), C[i].e) - coords.begin());
            seg.add_at(pos, SR::mul(wC[i], SR::mul(aA[i], aB[i])));
        }
        for (size_t i=0;i<V.size();++i) {
            int l = (int)(upper_bound(coords.begin(), coords.end(), V[i].s) - coords.begin());
            int r = (int)(lower_bound(coords.begin(), coords.end(), V[i].e) - coords.begin());
            out[i] = SR::add(out[i], seg.query(l, r));
        }
    }
    // p = A and p = B (identical to C4 side pivots!)
    c4_side_pivots_into_w<SR>(V, A, wA, B, wB, C, wC, false, out);
    return out;
}

template <typename SR>
static vector<typename SR::Val> k4e_deg3_marginal_exact(const vector<Iv>& V, const vector<Iv>& A,
                                                         const vector<Iv>& B, const vector<Iv>& C) {
    return k4e_deg3_marginal_w<SR>(V, A, raw_w_sr<SR>(A), B, raw_w_sr<SR>(B), C, raw_w_sr<SR>(C));
}

// ============================================================================
// CANONICAL COTREE EDGE-DEPTH 5/5/4/4 O(N log N) COGRAPH SOLVERS (legacy d4 shorthand):
//   1. H8_depth4  = ((K2 + K2) vee K1 + K1) vee K2 (8 vertices, root-to-K1 edge depth 5)
//   2. H7_depth4  = ((K2 + K1) vee K1 + K1) vee K2 (7 vertices, root-to-K1 edge depth 5)
//   3. H7_C4K1_K2 = (C4 + K1) vee K2               (7 vertices, root-to-K1 edge depth 4)
//   4. H7_P3P3_K1 = (P3 + P3) vee K1               (7 vertices, root-to-K1 edge depth 4)
// ============================================================================
template <typename SR>
static typename SR::Val solve_h8_depth4(const vector<Iv>& Z, const vector<Iv>& U1, const vector<Iv>& U2,
                                        const vector<Iv>& C, const vector<Iv>& A1, const vector<Iv>& A2,
                                        const vector<Iv>& B1, const vector<Iv>& B2) {
    // Ranks: rZ=0, rU1=1, rU2=2, rC=3, rA1=4, rA2=5, rB1=6, rB2=7
    using Val = typename SR::Val;
    if (Z.empty()||U1.empty()||U2.empty()||C.empty()||A1.empty()||A2.empty()||B1.empty()||B2.empty()) return SR::zero();
    const int rZ=0, rU1=1, rU2=2, rC=3, rA1=4, rA2=5, rB1=6, rB2=7;
    Val ans = SR::zero();

    // p = U1, p = U2 (Helly) & p = C (N(C)={U1,U2,A1,A2,B1,B2}, W_C={Z})
    ans = SR::add(ans, helly_pivot<SR>(U1, rU1, {&Z,&U2,&C,&A1,&A2,&B1,&B2}, {rZ,rU2,rC,rA1,rA2,rB1,rB2}));
    ans = SR::add(ans, helly_pivot<SR>(U2, rU2, {&Z,&U1,&C,&A1,&A2,&B1,&B2}, {rZ,rU1,rC,rA1,rA2,rB1,rB2}));
    {
        vector<int> ec(C.size()); for (size_t i=0;i<C.size();++i) ec[i]=C[i].e;
        auto aA1 = active_at_points<SR>(ec, A1, false, rA1>rC);
        auto aA2 = active_at_points<SR>(ec, A2, false, rA2>rC);
        auto aB1 = active_at_points<SR>(ec, B1, false, rB1>rC);
        auto aB2 = active_at_points<SR>(ec, B2, false, rB2>rC);
        vector<Val> cw(C.size());
        for (size_t i=0;i<C.size();++i) cw[i] = SR::mul(SR::from_w(C[i].w), SR::mul(SR::mul(aA1[i], aA2[i]), SR::mul(aB1[i], aB2[i])));
        ans = SR::add(ans, c4_role<SR>(C, cw, U1, U2, Z, raw_w_sr<SR>(Z), rC, rU1, rU2, rZ, false));
    }

    auto run_leaf_piv = [&](const vector<Iv>& P, int rP, const vector<Iv>& Q, int rQ,
                              const vector<Iv>& X1, int rX1, const vector<Iv>& X2, int rX2) {
        vector<int> ep(P.size()); for (size_t i=0;i<P.size();++i) ep[i]=P[i].e;
        auto aQ = active_at_points<SR>(ep, Q, false, rQ>rP);
        vector<Val> pw(P.size());
        for (size_t i=0;i<P.size();++i) pw[i] = SR::mul(SR::from_w(P[i].w), aQ[i]);
        // Subcase A: max(s_X1, s_X2) < e_P
        {
            auto aC  = active_at_points<SR>(ep, C,  false, rC>rP);
            auto aX1 = active_at_points<SR>(ep, X1, false, rX1>rP);
            auto aX2 = active_at_points<SR>(ep, X2, false, rX2>rP);
            vector<Val> pwA(P.size());
            for (size_t i=0;i<P.size();++i) pwA[i] = SR::mul(pw[i], SR::mul(aC[i], SR::mul(aX1[i], aX2[i])));
            ans = SR::add(ans, c4_role<SR>(P, pwA, U1, U2, Z, raw_w_sr<SR>(Z), rP, rU1, rU2, rZ, false));
        }
        // Subcase B: max_lex(X1, X2) >= e_P -> collapse X={X1,X2} to X_star at s_{X*}
        {
            vector<int> sx1(X1.size()); for (size_t i=0;i<X1.size();++i) sx1[i]=X1[i].s;
            auto aX2 = active_at_points<SR>(sx1, X2, rX2<rX1, false);
            vector<Val> wx1(X1.size());
            for (size_t i=0;i<X1.size();++i) wx1[i] = SR::mul(SR::from_w(X1[i].w), aX2[i]);
            ans = SR::add(ans, asym23_role_w<SR>(P, pw, X1, wx1, Z, C, U1, U2, rP, rX1, rZ, rC, rU1, rU2, true));

            vector<int> sx2(X2.size()); for (size_t i=0;i<X2.size();++i) sx2[i]=X2[i].s;
            auto aX1 = active_at_points<SR>(sx2, X1, rX1<rX2, false);
            vector<Val> wx2(X2.size());
            for (size_t i=0;i<X2.size();++i) wx2[i] = SR::mul(SR::from_w(X2[i].w), aX1[i]);
            ans = SR::add(ans, asym23_role_w<SR>(P, pw, X2, wx2, Z, C, U1, U2, rP, rX2, rZ, rC, rU1, rU2, true));
        }
    };
    run_leaf_piv(A1, rA1, A2, rA2, B1, rB1, B2, rB2);
    run_leaf_piv(A2, rA2, A1, rA1, B1, rB1, B2, rB2);
    run_leaf_piv(B1, rB1, B2, rB2, A1, rA1, A2, rA2);
    run_leaf_piv(B2, rB2, B1, rB1, A1, rA1, A2, rA2);

    // p = Z: N(Z)={U1,U2}, W_Z=(A+B) vee C
    // Z1: M < e_Z
    ans = SR::add(ans, helly_pivot<SR>(Z, rZ, {&U1,&U2,&C,&A1,&A2,&B1,&B2}, {rU1,rU2,rC,rA1,rA2,rB1,rB2}));
    // Z2: M >= e_Z, w* = C
    {
        vector<int> sc(C.size()); for (size_t i=0;i<C.size();++i) sc[i]=C[i].s;
        auto aA1 = active_at_points<SR>(sc, A1, false, false);
        auto aA2 = active_at_points<SR>(sc, A2, false, false);
        auto aB1 = active_at_points<SR>(sc, B1, false, false);
        auto aB2 = active_at_points<SR>(sc, B2, false, false);
        vector<Val> wc(C.size());
        for (size_t i=0;i<C.size();++i) wc[i] = SR::mul(SR::from_w(C[i].w), SR::mul(SR::mul(aA1[i], aA2[i]), SR::mul(aB1[i], aB2[i])));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, C, wc, rZ, rU1, rU2, rC, true));
    }
    // Z3 (w* in A) and Z4 (w* in B)
    auto z_side_max = [&](const vector<Iv>& X1, int rX1, const vector<Iv>& X2, int rX2,
                          const vector<Iv>& Y1, int rY1, const vector<Iv>& Y2, int rY2) {
        // Collapse X={X1,X2} by w_X* in {X1, X2} (strictly >= e_Z, s_{X*} is max start of W_Z)
        auto collapse_x_max = [&](const vector<Iv>& P, int rP, const vector<Iv>& O, int rO) {
            vector<int> sp(P.size()); for (size_t i=0;i<P.size();++i) sp[i]=P[i].s;
            auto aO = active_at_points<SR>(sp, O, rO<rP, false);
            vector<Val> wp(P.size());
            for (size_t i=0;i<P.size();++i) wp[i] = SR::mul(SR::from_w(P[i].w), aO[i]);
            // Case A: min(e_Y1, e_Y2) > s_P (Helly collapse all 5 into s_P)
            {
                auto aC  = active_at_points<SR>(sp, C,  rC<rP, false);
                auto aY1 = active_at_points<SR>(sp, Y1, rY1<rP, false);
                auto aY2 = active_at_points<SR>(sp, Y2, rY2<rP, false);
                vector<Val> wpA(P.size());
                for (size_t i=0;i<P.size();++i) wpA[i] = SR::mul(wp[i], SR::mul(aC[i], SR::mul(aY1[i], aY2[i])));
                ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, P, wpA, rZ, rU1, rU2, rP, true));
            }
            // Case B: min(e_Y1, e_Y2) <= s_P -> collapse Y={Y1,Y2} at y_min in {Y1, Y2}
            auto collapse_y_min = [&](const vector<Iv>& Q, int rQ, const vector<Iv>& QO, int rQO) {
                vector<int> eq(Q.size()); for (size_t i=0;i<Q.size();++i) eq[i]=Q[i].e;
                auto aQO = active_at_points<SR>(eq, QO, false, rQO > rQ);
                vector<Val> wq(Q.size());
                for (size_t i=0;i<Q.size();++i) wq[i] = SR::mul(SR::from_w(Q[i].w), aQO[i]);
                // s_C < e_Z (chain23_role_w) + s_C >= e_Z (z3b2_w)
                ans = SR::add(ans, chain23_role_w<SR>(Z, Q, wq, P, wp, C, U1, U2, rZ, rQ, rP, rC, rU1, rU2));
                ans = SR::add(ans, z3b2_w<SR>(Z, U1, U2, C, Q, wq, P, wp));
            };
            collapse_y_min(Y1, rY1, Y2, rY2);
            collapse_y_min(Y2, rY2, Y1, rY1);
        };
        collapse_x_max(X1, rX1, X2, rX2);
        collapse_x_max(X2, rX2, X1, rX1);
    };
    z_side_max(A1, rA1, A2, rA2, B1, rB1, B2, rB2);
    z_side_max(B1, rB1, B2, rB2, A1, rA1, A2, rA2);
    return ans;
}

template <typename SR>
static typename SR::Val solve_h7_depth4(const vector<Iv>& Z, const vector<Iv>& U1, const vector<Iv>& U2,
                                        const vector<Iv>& C, const vector<Iv>& A1, const vector<Iv>& A2,
                                        const vector<Iv>& B1) {
    // ((K2 + K1) vee K1 + K1) vee K2 (7 vertices, depth 4): exact specialization of H8_depth4 with B2 = universal!
    // Even cleaner: write directly (or pass dummy single wide B2? No! Wide dummy B2 fails if e_{B2} wasn't largest).
    // Let's write directly with B1 only (saves 1/2 the calls)!
    using Val = typename SR::Val;
    if (Z.empty()||U1.empty()||U2.empty()||C.empty()||A1.empty()||A2.empty()||B1.empty()) return SR::zero();
    const int rZ=0, rU1=1, rU2=2, rC=3, rA1=4, rA2=5, rB1=6;
    Val ans = SR::zero();
    ans = SR::add(ans, helly_pivot<SR>(U1, rU1, {&Z,&U2,&C,&A1,&A2,&B1}, {rZ,rU2,rC,rA1,rA2,rB1}));
    ans = SR::add(ans, helly_pivot<SR>(U2, rU2, {&Z,&U1,&C,&A1,&A2,&B1}, {rZ,rU1,rC,rA1,rA2,rB1}));
    {
        vector<int> ec(C.size()); for (size_t i=0;i<C.size();++i) ec[i]=C[i].e;
        auto aA1 = active_at_points<SR>(ec, A1, false, rA1>rC);
        auto aA2 = active_at_points<SR>(ec, A2, false, rA2>rC);
        auto aB1 = active_at_points<SR>(ec, B1, false, rB1>rC);
        vector<Val> cw(C.size());
        for (size_t i=0;i<C.size();++i) cw[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aB1[i], SR::mul(aA1[i], aA2[i])));
        ans = SR::add(ans, c4_role<SR>(C, cw, U1, U2, Z, raw_w_sr<SR>(Z), rC, rU1, rU2, rZ, false));
    }
    // p = B1: W = {Z} + {A1, A2}
    {
        vector<int> eb(B1.size()); for (size_t i=0;i<B1.size();++i) eb[i]=B1[i].e;
        auto aC  = active_at_points<SR>(eb, C, false, rC>rB1);
        auto aA1 = active_at_points<SR>(eb, A1, false, rA1>rB1);
        auto aA2 = active_at_points<SR>(eb, A2, false, rA2>rB1);
        vector<Val> bwA(B1.size());
        for (size_t i=0;i<B1.size();++i) bwA[i] = SR::mul(SR::from_w(B1[i].w), SR::mul(aC[i], SR::mul(aA1[i], aA2[i])));
        ans = SR::add(ans, c4_role<SR>(B1, bwA, U1, U2, Z, raw_w_sr<SR>(Z), rB1, rU1, rU2, rZ, false));
        auto bw = raw_w_sr<SR>(B1);
        vector<int> sa1(A1.size()); for (size_t i=0;i<A1.size();++i) sa1[i]=A1[i].s;
        auto xA2 = active_at_points<SR>(sa1, A2, rA2<rA1, false);
        vector<Val> wa1(A1.size()); for (size_t i=0;i<A1.size();++i) wa1[i]=SR::mul(SR::from_w(A1[i].w), xA2[i]);
        ans = SR::add(ans, asym23_role_w<SR>(B1, bw, A1, wa1, Z, C, U1, U2, rB1, rA1, rZ, rC, rU1, rU2, true));
        vector<int> sa2(A2.size()); for (size_t i=0;i<A2.size();++i) sa2[i]=A2[i].s;
        auto xA1 = active_at_points<SR>(sa2, A1, rA1<rA2, false);
        vector<Val> wa2(A2.size()); for (size_t i=0;i<A2.size();++i) wa2[i]=SR::mul(SR::from_w(A2[i].w), xA1[i]);
        ans = SR::add(ans, asym23_role_w<SR>(B1, bw, A2, wa2, Z, C, U1, U2, rB1, rA2, rZ, rC, rU1, rU2, true));
    }
    // p in {A1, A2}: W = {Z} + {B1}
    auto piv_a = [&](const vector<Iv>& P, int rP, const vector<Iv>& O, int rO) {
        vector<int> ep(P.size()); for (size_t i=0;i<P.size();++i) ep[i]=P[i].e;
        auto aO = active_at_points<SR>(ep, O, false, rO>rP);
        vector<Val> pw(P.size());
        for (size_t i=0;i<P.size();++i) pw[i] = SR::mul(SR::from_w(P[i].w), aO[i]);
        ans = SR::add(ans, asym23_role_w<SR>(P, pw, B1, raw_w_sr<SR>(B1), Z, C, U1, U2, rP, rB1, rZ, rC, rU1, rU2, false));
    };
    piv_a(A1, rA1, A2, rA2);
    piv_a(A2, rA2, A1, rA1);
    // p = Z
    ans = SR::add(ans, helly_pivot<SR>(Z, rZ, {&U1,&U2,&C,&A1,&A2,&B1}, {rU1,rU2,rC,rA1,rA2,rB1}));
    {
        vector<int> sc(C.size()); for (size_t i=0;i<C.size();++i) sc[i]=C[i].s;
        auto aA1 = active_at_points<SR>(sc, A1, false, false);
        auto aA2 = active_at_points<SR>(sc, A2, false, false);
        auto aB1 = active_at_points<SR>(sc, B1, false, false);
        vector<Val> wc(C.size());
        for (size_t i=0;i<C.size();++i) wc[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aB1[i], SR::mul(aA1[i], aA2[i])));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, C, wc, rZ, rU1, rU2, rC, true));
    }
    auto z_a = [&](const vector<Iv>& P, int rP, const vector<Iv>& O, int rO) {
        vector<int> sp(P.size()); for (size_t i=0;i<P.size();++i) sp[i]=P[i].s;
        auto aO = active_at_points<SR>(sp, O, rO<rP, false);
        vector<Val> wp(P.size());
        for (size_t i=0;i<P.size();++i) wp[i] = SR::mul(SR::from_w(P[i].w), aO[i]);
        auto aC = active_at_points<SR>(sp, C, rC<rP, false);
        auto aB = active_at_points<SR>(sp, B1, rB1<rP, false);
        vector<Val> wpA(P.size());
        for (size_t i=0;i<P.size();++i) wpA[i] = SR::mul(wp[i], SR::mul(aC[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, P, wpA, rZ, rU1, rU2, rP, true));
        ans = SR::add(ans, chain23_role_w<SR>(Z, B1, raw_w_sr<SR>(B1), P, wp, C, U1, U2, rZ, rB1, rP, rC, rU1, rU2));
        ans = SR::add(ans, z3b2_w<SR>(Z, U1, U2, C, B1, raw_w_sr<SR>(B1), P, wp));
    };
    z_a(A1, rA1, A2, rA2);
    z_a(A2, rA2, A1, rA1);
    { // w* = B1
        vector<int> sb(B1.size()); for (size_t i=0;i<B1.size();++i) sb[i]=B1[i].s;
        auto aC  = active_at_points<SR>(sb, C, true, false);
        auto aA1 = active_at_points<SR>(sb, A1, true, false);
        auto aA2 = active_at_points<SR>(sb, A2, true, false);
        vector<Val> wbA(B1.size());
        for (size_t i=0;i<B1.size();++i) wbA[i] = SR::mul(SR::from_w(B1[i].w), SR::mul(aC[i], SR::mul(aA1[i], aA2[i])));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, B1, wbA, rZ, rU1, rU2, rB1, true));
        auto z_b_a = [&](const vector<Iv>& P, int rP, const vector<Iv>& O, int rO) {
            vector<int> ep(P.size()); for (size_t i=0;i<P.size();++i) ep[i]=P[i].e;
            auto aO = active_at_points<SR>(ep, O, false, rO > rP);
            vector<Val> wp(P.size());
            for (size_t i=0;i<P.size();++i) wp[i] = SR::mul(SR::from_w(P[i].w), aO[i]);
            ans = SR::add(ans, chain23_role_w<SR>(Z, P, wp, B1, raw_w_sr<SR>(B1), C, U1, U2, rZ, rP, rB1, rC, rU1, rU2));
            ans = SR::add(ans, z3b2_w<SR>(Z, U1, U2, C, P, wp, B1, raw_w_sr<SR>(B1)));
        };
        z_b_a(A1, rA1, A2, rA2);
        z_b_a(A2, rA2, A1, rA1);
    }
    return ans;
}

// ============================================================================
// 73-State Automaton (C4K1CleanSeg) for (C4 + K1) vee K2 Subcase Z2:
// pre[4][4] (16) + z[4][4] (16) + o[4] (4) + p (1) + zo[4][4] (16) + op[4] (4) + zop[4][4] (16) = 73 states
// Constraints: U1, U2 < Z <= O <= P, and Y1, Y2 < O
// ============================================================================

template <typename SR>
struct C4K1CleanNode {
    using Val = typename SR::Val;
    Val pre[4][4];
    Val z[4][4];
    Val o[4];
    Val p = SR::zero();
    Val zo[4][4];
    Val op[4];
    Val zop[4][4];
    C4K1CleanNode() {
        for (int u = 0; u < 4; ++u) {
            o[u] = SR::zero();
            op[u] = SR::zero();
            for (int y = 0; y < 4; ++y) {
                pre[u][y] = SR::zero();
                z[u][y] = SR::zero();
                zo[u][y] = SR::zero();
                zop[u][y] = SR::zero();
            }
        }
        pre[0][0] = SR::one();
    }
};

template <typename SR>
struct C4K1CleanSeg {
    using Val = typename SR::Val;
    using Node = C4K1CleanNode<SR>;
    int sz; vector<Node> tr;
    explicit C4K1CleanSeg(int64_t n) { sz = safe_segtree_sz(n, "C4K1CleanSeg"); tr.assign(2*sz, Node{}); }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        for (int u = 0; u < 4; ++u) {
            P.o[u] = SR::zero();
            P.op[u] = SR::zero();
            for (int y = 0; y < 4; ++y) {
                P.pre[u][y] = SR::zero();
                P.z[u][y] = SR::zero();
                P.zo[u][y] = SR::zero();
                P.zop[u][y] = SR::zero();
            }
        }
        P.p = SR::zero();
        // L = --- (`pre`)
        for (int u1 = 0; u1 < 4; ++u1) for (int y1 = 0; y1 < 4; ++y1) {
            Val lv = L.pre[u1][y1]; if (SR::is_zero(lv)) continue;
            int ru = 3 ^ u1, ry = 3 ^ y1;
            for (int u2 = ru;; u2 = (u2 - 1) & ru) {
                for (int y2 = ry;; y2 = (y2 - 1) & ry) {
                    P.pre[u1 | u2][y1 | y2] = SR::add(P.pre[u1 | u2][y1 | y2], SR::mul(lv, R.pre[u2][y2]));
                    P.z[u1 | u2][y1 | y2]   = SR::add(P.z[u1 | u2][y1 | y2],   SR::mul(lv, R.z[u2][y2]));
                    P.zo[u1 | u2][y1 | y2]  = SR::add(P.zo[u1 | u2][y1 | y2],  SR::mul(lv, R.zo[u2][y2]));
                    P.zop[u1 | u2][y1 | y2] = SR::add(P.zop[u1 | u2][y1 | y2], SR::mul(lv, R.zop[u2][y2]));
                    if (y2 == 0) break;
                }
                if (u2 == 0) break;
            }
            if (u1 == 0) {
                for (int y2 = ry;; y2 = (y2 - 1) & ry) {
                    P.o[y1 | y2]  = SR::add(P.o[y1 | y2],  SR::mul(lv, R.o[y2]));
                    P.op[y1 | y2] = SR::add(P.op[y1 | y2], SR::mul(lv, R.op[y2]));
                    if (y2 == 0) break;
                }
                if (y1 == 0) P.p = SR::add(P.p, SR::mul(lv, R.p));
            }
        }
        // L = Z-- (`z`)
        for (int u1 = 0; u1 < 4; ++u1) for (int y1 = 0; y1 < 4; ++y1) {
            Val lv = L.z[u1][y1]; if (SR::is_zero(lv)) continue;
            int ry = 3 ^ y1;
            for (int y2 = ry;; y2 = (y2 - 1) & ry) {
                P.z[u1][y1 | y2]   = SR::add(P.z[u1][y1 | y2],   SR::mul(lv, R.pre[0][y2]));
                P.zo[u1][y1 | y2]  = SR::add(P.zo[u1][y1 | y2],  SR::mul(lv, R.o[y2]));
                P.zop[u1][y1 | y2] = SR::add(P.zop[u1][y1 | y2], SR::mul(lv, R.op[y2]));
                if (y2 == 0) break;
            }
        }
        // L = -O- (`o`) and -OP (`op`) and --P (`p`)
        for (int y1 = 0; y1 < 4; ++y1) {
            if (!SR::is_zero(L.o[y1])) {
                P.o[y1]  = SR::add(P.o[y1],  SR::mul(L.o[y1], R.pre[0][0]));
                P.op[y1] = SR::add(P.op[y1], SR::mul(L.o[y1], R.p));
            }
            if (!SR::is_zero(L.op[y1])) {
                P.op[y1] = SR::add(P.op[y1], SR::mul(L.op[y1], R.pre[0][0]));
            }
        }
        P.p = SR::add(P.p, SR::mul(L.p, R.pre[0][0]));
        // L = ZO- (`zo`) and ZOP (`zop`)
        for (int u1 = 0; u1 < 4; ++u1) for (int y1 = 0; y1 < 4; ++y1) {
            if (!SR::is_zero(L.zo[u1][y1])) {
                P.zo[u1][y1]  = SR::add(P.zo[u1][y1],  SR::mul(L.zo[u1][y1], R.pre[0][0]));
                P.zop[u1][y1] = SR::add(P.zop[u1][y1], SR::mul(L.zo[u1][y1], R.p));
            }
            if (!SR::is_zero(L.zop[u1][y1])) {
                P.zop[u1][y1] = SR::add(P.zop[u1][y1], SR::mul(L.zop[u1][y1], R.pre[0][0]));
            }
        }
        return P;
    }
    inline void set_leaf(int pos, int kind, Val val) {
        // kind: 0=U1, 1=U2, 2=Y1, 3=Y2, 4=Z, 5=O, 6=P
        int u=pos+sz;
        if (kind==0) tr[u].pre[1][0]=val;
        else if (kind==1) tr[u].pre[2][0]=val;
        else if (kind==2) tr[u].pre[0][1]=val;
        else if (kind==3) tr[u].pre[0][2]=val;
        else if (kind==4) tr[u].z[0][0]=val;
        else if (kind==5) tr[u].o[0]=val;
        else if (kind==6) tr[u].p=val;
        for (u>>=1; u>=1; u>>=1) tr[u]=merge(tr[u<<1], tr[u<<1|1]);
    }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l+=sz, r+=sz; l<r; l>>=1, r>>=1) {
            if (l&1) Lres = merge(Lres, tr[l++]);
            if (r&1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

// Complete O(N log N) solver for (C4 + K1) vee K2 (7 vertices, depth 3)
template <typename SR>
static typename SR::Val solve_c4_k1_k2_exact(const vector<Iv>& Z, const vector<Iv>& U1, const vector<Iv>& U2,
                                             const vector<Iv>& A1, const vector<Iv>& A2,
                                             const vector<Iv>& B1, const vector<Iv>& B2) {
    using Val = typename SR::Val;
    if (Z.empty()||U1.empty()||U2.empty()||A1.empty()||A2.empty()||B1.empty()||B2.empty()) return SR::zero();
    const int rZ=0, rU1=1, rU2=2, rA1=3, rA2=4, rB1=5, rB2=6;
    Val ans = SR::zero();
    ans = SR::add(ans, helly_pivot<SR>(U1, rU1, {&Z,&U2,&A1,&A2,&B1,&B2}, {rZ,rU2,rA1,rA2,rB1,rB2}));
    ans = SR::add(ans, helly_pivot<SR>(U2, rU2, {&Z,&U1,&A1,&A2,&B1,&B2}, {rZ,rU1,rA1,rA2,rB1,rB2}));
    ans = SR::add(ans, asym24_role<SR>(A1, A2, Z, B1, B2, U1, U2, rA1, rA2, rZ, rB1, rB2, rU1, rU2));
    ans = SR::add(ans, asym24_role<SR>(A2, A1, Z, B1, B2, U1, U2, rA2, rA1, rZ, rB1, rB2, rU1, rU2));
    ans = SR::add(ans, asym24_role<SR>(B1, B2, Z, A1, A2, U1, U2, rB1, rB2, rZ, rA1, rA2, rU1, rU2));
    ans = SR::add(ans, asym24_role<SR>(B2, B1, Z, A1, A2, U1, U2, rB2, rB1, rZ, rA1, rA2, rU1, rU2));

    // p = Z
    ans = SR::add(ans, helly_pivot<SR>(Z, rZ, {&U1,&U2,&A1,&A2,&B1,&B2}, {rU1,rU2,rA1,rA2,rB1,rB2}));
    auto z_c4_side = [&](const vector<Iv>& X1, int rX1, const vector<Iv>& X2, int rX2,
                         const vector<Iv>& Y1, int rY1, const vector<Iv>& Y2, int rY2) {
        auto run_x = [&](const vector<Iv>& P, int rP, const vector<Iv>& O, int rO) {
            vector<int> sp(P.size()); for (size_t i=0;i<P.size();++i) sp[i]=P[i].s;
            // Subcase A: e_O > s_P
            {
                auto aO  = active_at_points<SR>(sp, O,  rO<rP,  false);
                auto aY1 = active_at_points<SR>(sp, Y1, rY1<rP, false);
                auto aY2 = active_at_points<SR>(sp, Y2, rY2<rP, false);
                vector<Val> wp(P.size());
                for (size_t i=0;i<P.size();++i) wp[i] = SR::mul(SR::from_w(P[i].w), SR::mul(aO[i], SR::mul(aY1[i], aY2[i])));
                ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, P, wp, rZ, rU1, rU2, rP, true));
            }
            // Subcase B: e_O <= s_P (O is at e_O, P is at s_P)
            // Conditions: s_U1, s_U2 < e_Z <= e_O <= s_P < min(e_Y1, e_Y2, e_U1, e_U2) and s_Y1, s_Y2 < e_O
            // Sweep min_lex{(e_Y1,0), (e_Y2,1), (e_U1,2), (e_U2,3)} downward!
            // Equal-coord order in C4K1CleanSeg:
            //   U1, U2 < Z (so Z before U1, U2)
            //   Z <= O (so Z before O)
            //   Y1, Y2 < O (so O before Y1, Y2)
            //   O <= P (so O before P)
            // Wait: we need Z before O, O before P, O before Y1, Y2, Z before U1, U2!
            // Order at equal coord: 0:Z, 1:U1, 2:U2, 3:O, 4:Y1, 5:Y2, 6:P!
            // Check ALL 4 inequalities for (0:Z, 1:U1, 2:U2, 3:O, 4:Y1, 5:Y2, 6:P):
            //   - pos(U) < pos(Z): U(1,2) > Z(0) => FALSE on tie => s_U < e_Z strict!
            //   - pos(Z) < pos(O): Z(0) < O(3) => TRUE on tie => e_Z <= e_O!
            //   - pos(Y) < pos(O): Y(4,5) > O(3) => FALSE on tie => s_Y < e_O strict!
            //   - pos(O) < pos(P): O(3) < P(6) => TRUE on tie => e_O <= s_P!
            // ALL FOUR ARE 100% EXACT!
            struct Key { int val; uint8_t kind; int idx; }; // 0=Z(e_Z), 1=U1(s), 2=U2(s), 3=O(e_O), 4=Y1(s), 5=Y2(s), 6=P(s_P)
            vector<Key> keys;
            for (int i=0;i<(int)Z.size();++i)  keys.push_back({Z[i].e,  0, i});
            for (int i=0;i<(int)U1.size();++i) keys.push_back({U1[i].s, 1, i});
            for (int i=0;i<(int)U2.size();++i) keys.push_back({U2[i].s, 2, i});
            for (int i=0;i<(int)O.size();++i)  keys.push_back({O[i].e,  3, i});
            for (int i=0;i<(int)Y1.size();++i) keys.push_back({Y1[i].s, 4, i});
            for (int i=0;i<(int)Y2.size();++i) keys.push_back({Y2[i].s, 5, i});
            for (int i=0;i<(int)P.size();++i)  keys.push_back({P[i].s,  6, i});
            sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                return x.val!=y.val ? x.val<y.val : x.kind<y.kind;
            });
            vector<int> pos4[4]; // 0=Y1, 1=Y2, 2=U1, 3=U2
            pos4[0].resize(Y1.size()); pos4[1].resize(Y2.size()); pos4[2].resize(U1.size()); pos4[3].resize(U2.size());
            // Map key kind -> seg leaf kind:
            // seg kinds: 0=U1, 1=U2, 2=Y1, 3=Y2, 4=Z, 5=O, 6=P
            C4K1CleanSeg<SR> st((int)keys.size());
            for (int p=0;p<(int)keys.size();++p) {
                int kk = keys[p].kind;
                if (kk==0) st.set_leaf(p, 4, SR::from_w(Z[keys[p].idx].w));
                else if (kk==3) st.set_leaf(p, 5, SR::from_w(O[keys[p].idx].w));
                else if (kk==6) st.set_leaf(p, 6, SR::from_w(P[keys[p].idx].w));
                else if (kk==1) pos4[2][keys[p].idx]=p;
                else if (kk==2) pos4[3][keys[p].idx]=p;
                else if (kk==4) pos4[0][keys[p].idx]=p;
                else if (kk==5) pos4[1][keys[p].idx]=p;
            }
            const vector<Iv>* items[4] = {&Y1, &Y2, &U1, &U2};
            int seg_k[4] = {2, 3, 0, 1}; // Y1->2, Y2->3, U1->0, U2->1
            // Separate 4 sweep-trees or 1 event loop? Note each J in {0..3} has its own strictly-larger vs >=-or-equal!
            // Let's run a single downward sweep over {e_Y1, e_Y2, e_U1, e_U2} by running 4 tiny identical loops (or 1 loop with 4 queries?):
            // Wait: in 1 loop, at equal `t`:
            //   Query J=3 (e_U2 < all others) at sub=14
            //   Insert J=3 at sub=13
            //   Query J=2 (e_U1 <= e_U2, < Y1,Y2) at sub=12
            //   Insert J=2 at sub=11
            //   Query J=1 (e_Y2 <= U1,U2, < Y1) at sub=10
            //   Insert J=1 at sub=9
            //   Query J=0 (e_Y1 <= all others) at sub=8
            //   Insert J=0 at sub=7!
            //WAIT!! Look how clean that is: ONE single tree `st`, ONE single sweep!
            // When `J` queries, it is NOT inserted in `st` yet (its `u`/`y` bit is missing from `st`, we combine with `J`!).
            struct Ev { int t, sub, j, idx; }; // sub even = qry, odd = ins
            vector<Ev> evs;
            for (int j=0;j<4;++j) {
                int sub_q = 14 - 2*(3-j); // j=3=>14, j=2=>12, j=1=>10, j=0=>8
                int sub_i = sub_q - 1;
                for (int i=0;i<(int)items[j]->size();++i) {
                    evs.push_back({(*items[j])[i].e, sub_q, j, i});
                    evs.push_back({(*items[j])[i].e, sub_i, j, i});
                }
            }
            sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.t!=b.t ? a.t>b.t : a.sub>b.sub; });
            for (auto& ev : evs) {
                if (ev.sub & 1) {
                    st.set_leaf(pos4[ev.j][ev.idx], seg_k[ev.j], SR::from_w((*items[ev.j])[ev.idx].w));
                } else {
                    int sj = (*items[ev.j])[ev.idx].s;
                    int ej = (*items[ev.j])[ev.idx].e;
                    Val wj = SR::from_w((*items[ev.j])[ev.idx].w);
                    int r_hi = (int)(lower_bound(keys.begin(), keys.end(), ej, [](const Key& k, int v){ return k.val < v; }) - keys.begin());
                    int l_gt = (int)(upper_bound(keys.begin(), keys.end(), sj, [](int v, const Key& k){ return v < k.val; }) - keys.begin());
                    if (l_gt >= r_hi) continue;
                    auto node_L = (0 < l_gt) ? st.query(0, l_gt) : C4K1CleanNode<SR>{};
                    auto node_R = st.query(l_gt, r_hi);
                    Val contrib = SR::zero();
                    if (ev.j >= 2) {
                        int ub = (ev.j == 2) ? 1 : 2;
                        int uo = 3 ^ ub;
                        C4K1CleanNode<SR> L_inj;
                        L_inj.pre[0][0] = SR::zero();
                        for (int y1 = 0; y1 < 4; ++y1) {
                            L_inj.pre[ub][y1] = node_L.pre[0][y1];
                            L_inj.pre[3][y1]  = node_L.pre[uo][y1];
                        }
                        contrib = C4K1CleanSeg<SR>::merge(L_inj, node_R).zop[3][3];
                    } else {
                        int yb = (ev.j == 0) ? 1 : 2;
                        int yo = 3 ^ yb;
                        C4K1CleanNode<SR> L_inj;
                        L_inj.pre[0][0] = SR::zero();
                        for (int u1 = 0; u1 < 4; ++u1) {
                            L_inj.pre[u1][yb] = node_L.pre[u1][0];
                            L_inj.pre[u1][3]  = node_L.pre[u1][yo];
                            L_inj.z[u1][yb]   = node_L.z[u1][0];
                            L_inj.z[u1][3]    = node_L.z[u1][yo];
                        }
                        contrib = C4K1CleanSeg<SR>::merge(L_inj, node_R).zop[3][3];
                    }
                    ans = SR::add(ans, SR::mul(wj, contrib));
                }
            }
        };
        run_x(X1, rX1, X2, rX2);
        run_x(X2, rX2, X1, rX1);
    };
    z_c4_side(A1, rA1, A2, rA2, B1, rB1, B2, rB2);
    z_c4_side(B1, rB1, B2, rB2, A1, rA1, A2, rA2);
    return ans;
}

template <typename SR>
static typename SR::Val solve_p3_p3_k1_exact(const vector<Iv>& V,
                                             const vector<Iv>& A1, const vector<Iv>& C1, const vector<Iv>& B1,
                                             const vector<Iv>& A2, const vector<Iv>& C2, const vector<Iv>& B2) {
    // (P3 + P3) vee K1 (7 vertices, depth 3): two Diamond(deg3) blocks sharing cut-vertex V!
    using Val = typename SR::Val;
    if (V.empty()||A1.empty()||C1.empty()||B1.empty()||A2.empty()||C2.empty()||B2.empty()) return SR::zero();
    auto m1 = k4e_deg3_marginal_exact<SR>(V, A1, B1, C1);
    auto m2 = k4e_deg3_marginal_exact<SR>(V, A2, B2, C2);
    Val ans = SR::zero();
    for (size_t i=0;i<V.size();++i) ans = SR::add(ans, SR::mul(SR::from_w(V[i].w), SR::mul(m1[i], m2[i])));
    return ans;
}

// ============================================================================
// CONDITIONAL / FALLBACK-MONITORED COGRAPH CDQ SOLVER (k <= 19; no unconditional
// worst-case N polylog N claim — tracks `g_half_split_fallback_calls`)
// ============================================================================
struct CotreeNode {
    bool is_leaf = false;
    bool is_join = false; // if !is_leaf: true=Join(vee), false=Union(+)
    int var = -1;
    vector<int> ch; // indices in Cotree
};

struct CotreeGraph {
    int k = 0;
    int root = 0;
    vector<CotreeNode> nodes;
    vector<vector<bool>> adj;

    void finalize() {
        adj.assign(k, vector<bool>(k, false));
        vector<vector<int>> verts(nodes.size());
        function<void(int)> dfs = [&](int u) {
            if (nodes[u].is_leaf) {
                verts[u] = {nodes[u].var};
                return;
            }
            for (int c : nodes[u].ch) {
                dfs(c);
                for (int x : verts[c]) verts[u].push_back(x);
            }
            if (nodes[u].is_join) {
                for (size_t i = 0; i < nodes[u].ch.size(); ++i)
                    for (size_t j = i + 1; j < nodes[u].ch.size(); ++j)
                        for (int x : verts[nodes[u].ch[i]])
                            for (int y : verts[nodes[u].ch[j]])
                                adj[x][y] = adj[y][x] = true;
            }
        };
        if (!nodes.empty()) dfs(root);
    }

    static CotreeGraph from_edges(int k_in, const vector<pair<int,int>>& edges) {
        CotreeGraph g;
        g.k = k_in;
        g.adj.assign(k_in, vector<bool>(k_in, false));
        for (auto [u, v] : edges) {
            g.adj[u][v] = g.adj[v][u] = true;
        }
        return g;
    }
};

static constexpr int INF_COORD = 500000000;

template <typename SR>
struct SItem {
    int s, e;
    typename SR::Val w;
};

template <typename SR>
static vector<pair<int, typename SR::Val>> merge_pair_arr(const vector<pair<int, typename SR::Val>>& cur,
                                                          const vector<pair<int, typename SR::Val>>& nxt,
                                                          int out_mode) {
    // cur and nxt must be sorted ascending by coordinate `first` (out_mode=1: MIN, out_mode=2: MAX).
    using Val = typename SR::Val;
    vector<pair<int, Val>> merged;
    if (cur.empty() || nxt.empty()) return merged;
    if (out_mode == 1) {
        vector<Val> suf_c(cur.size() + 1, SR::zero()), suf_n(nxt.size() + 1, SR::zero());
        for (int i = (int)cur.size() - 1; i >= 0; --i) suf_c[i] = SR::add(suf_c[i + 1], cur[i].second);
        for (int i = (int)nxt.size() - 1; i >= 0; --i) suf_n[i] = SR::add(suf_n[i + 1], nxt[i].second);
        size_t i = 0, j = 0;
        while (i < cur.size() || j < nxt.size()) {
            int t = (j == nxt.size() || (i < cur.size() && cur[i].first <= nxt[j].first)) ? cur[i].first : nxt[j].first;
            Val val = SR::zero();
            if (i < cur.size() && cur[i].first == t) {
                val = SR::add(val, SR::mul(cur[i].second, suf_n[j])); // nxt >= t
                ++i;
            }
            if (j < nxt.size() && nxt[j].first == t) {
                val = SR::add(val, SR::mul(nxt[j].second, suf_c[i])); // cur > t
                ++j;
            }
            if (!SR::is_zero(val)) merged.push_back({t, val});
        }
    } else {
        vector<Val> pre_c(cur.size() + 1, SR::zero()), pre_n(nxt.size() + 1, SR::zero());
        for (size_t i = 0; i < cur.size(); ++i) pre_c[i + 1] = SR::add(pre_c[i], cur[i].second);
        for (size_t i = 0; i < nxt.size(); ++i) pre_n[i + 1] = SR::add(pre_n[i], nxt[i].second);
        size_t i = 0, j = 0;
        while (i < cur.size() || j < nxt.size()) {
            int t = (j == nxt.size() || (i < cur.size() && cur[i].first <= nxt[j].first)) ? cur[i].first : nxt[j].first;
            Val val = SR::zero();
            if (i < cur.size() && cur[i].first == t) {
                size_t j_le = (j < nxt.size() && nxt[j].first == t) ? j + 1 : j;
                val = SR::add(val, SR::mul(cur[i].second, pre_n[j_le])); // nxt <= t
                ++i;
            }
            if (j < nxt.size() && nxt[j].first == t) {
                size_t i_lt = (i > 0 && cur[i - 1].first == t) ? i - 1 : i;
                val = SR::add(val, SR::mul(nxt[j].second, pre_c[i_lt])); // cur < t
                ++j;
            }
            if (!SR::is_zero(val)) merged.push_back({t, val});
        }
    }
    return merged;
}

template <typename SR>
struct GenItem {
    int s, e, r;
    int role;
    typename SR::Val w;
};

template <typename SR>
struct ForestResult {
    using Val = typename SR::Val;
    Val scalar = SR::zero();
    vector<pair<pair<int, int>, Val>> arr; // sorted & deduplicated by (coord, rank)
};

// Solve an arbitrary pair of DAGs (s_succ, e_succ) over active_mask on `c` vertices (`c <= 10`):
// `(s_succ[u] >> v) & 1` requires (u.s, u.r) < (v.s, v.r);
// `(e_succ[u] >> v) & 1` requires (u.e, u.r) < (v.e, v.r).
// out_mode: 0=scalar, 1=project (e, r) of out_root, 2=project (s, r) of out_root.
static uint64_t g_half_split_fallback_calls = 0;

template <typename SR>
static ForestResult<SR> solve_forest_cdq(int active_mask, const vector<int>& s_succ, const vector<int>& e_succ,
                                         const vector<vector<GenItem<SR>>>& items_by_v,
                                         int out_mode, int out_root) {
    using Val = typename SR::Val;
    ForestResult<SR> res;
    int c = (int)s_succ.size();
    vector<int> verts;
    for (int v = 0; v < c; ++v) if ((active_mask >> v) & 1) verts.push_back(v);
    if (verts.empty()) { if (out_mode == 0) res.scalar = SR::one(); return res; }
    for (int v : verts) if (items_by_v[v].empty()) return res;

    // Single vertex base case
    if (verts.size() == 1) {
        int v = verts[0];
        if (out_mode == 0) {
            Val s = SR::zero();
            for (const auto& it : items_by_v[v]) s = SR::add(s, it.w);
            res.scalar = s;
        } else {
            res.arr.reserve(items_by_v[v].size());
            for (const auto& it : items_by_v[v]) {
                int coord = (out_mode == 1) ? it.e : it.s;
                res.arr.push_back({{coord, it.r}, it.w});
            }
            sort(res.arr.begin(), res.arr.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            vector<pair<pair<int, int>, Val>> dedup;
            for (const auto& kv : res.arr) {
                if (dedup.empty() || dedup.back().first != kv.first) dedup.push_back(kv);
                else dedup.back().second = SR::add(dedup.back().second, kv.second);
            }
            res.arr = std::move(dedup);
        }
        return res;
    }

    // All active vertices down to <= 1 item base case
    bool all_single = true;
    for (int v : verts) if (items_by_v[v].size() > 1) { all_single = false; break; }
    if (all_single) {
        for (int u : verts) {
            const auto& iu = items_by_v[u][0];
            for (int v : verts) {
                const auto& iv = items_by_v[v][0];
                if (((s_succ[u] >> v) & 1) && !(make_pair(iu.s, iu.r) < make_pair(iv.s, iv.r))) return res;
                if (((e_succ[u] >> v) & 1) && !(make_pair(iu.e, iu.r) < make_pair(iv.e, iv.r))) return res;
            }
        }
        Val prod = SR::one();
        for (int v : verts) prod = SR::mul(prod, items_by_v[v][0].w);
        if (out_mode == 0) res.scalar = prod;
        else {
            const auto& io = items_by_v[out_root][0];
            res.arr.push_back({{(out_mode == 1) ? io.e : io.s, io.r}, prod});
        }
        return res;
    }

    auto get_comps = [&](bool use_s, bool use_e) {
        vector<int> vis(c, 0), comps;
        for (int st : verts) {
            if (vis[st]) continue;
            int cmask = 0;
            vector<int> q = {st}; vis[st] = 1;
            while (!q.empty()) {
                int u = q.back(); q.pop_back();
                cmask |= (1 << u);
                for (int v : verts) if (!vis[v]) {
                    bool edge = false;
                    if (use_s && (((s_succ[u] >> v) & 1) || ((s_succ[v] >> u) & 1))) edge = true;
                    if (use_e && (((e_succ[u] >> v) & 1) || ((e_succ[v] >> u) & 1))) edge = true;
                    if (edge) { vis[v] = 1; q.push_back(v); }
                }
            }
            comps.push_back(cmask);
        }
        return comps;
    };

    // Rule 1: disconnected undirected (F_s U F_e)
    auto u_comps = get_comps(true, true);
    if (u_comps.size() > 1) {
        Val prod = SR::one();
        vector<pair<pair<int, int>, Val>> target_arr;
        for (int cm : u_comps) {
            bool has_root = (out_mode != 0) && (((cm >> out_root) & 1) != 0);
            auto sub = solve_forest_cdq<SR>(cm, s_succ, e_succ, items_by_v, has_root ? out_mode : 0, has_root ? out_root : -1);
            if (has_root) target_arr = std::move(sub.arr);
            else prod = SR::mul(prod, sub.scalar);
        }
        if (out_mode == 0) res.scalar = prod;
        else {
            for (auto& kv : target_arr) {
                kv.second = SR::mul(kv.second, prod);
                if (!SR::is_zero(kv.second)) res.arr.push_back(kv);
            }
        }
        return res;
    }

    // Rule 2: F_s disconnected while F_e connects a leaf component `cm` via exactly 1 edge `(u -> v)`
    auto s_comps = get_comps(true, false);
    if (s_comps.size() > 1) {
        for (int cm : s_comps) {
            if (out_mode != 0 && ((cm >> out_root) & 1)) continue;
            vector<pair<int, int>> cross_e;
            for (int u : verts) {
                for (int v : verts) if ((e_succ[u] >> v) & 1) {
                    bool u_in = ((cm >> u) & 1) != 0;
                    bool v_in = ((cm >> v) & 1) != 0;
                    if (u_in != v_in) cross_e.push_back({u, v});
                }
            }
            if (cross_e.size() == 1) {
                auto [u, v] = cross_e[0]; // (e_u, r_u) < (e_v, r_v)
                if ((cm >> v) & 1) {
                    auto sub = solve_forest_cdq<SR>(cm, s_succ, e_succ, items_by_v, 1, v);
                    vector<Val> suf(sub.arr.size() + 1, SR::zero());
                    for (int i = (int)sub.arr.size() - 1; i >= 0; --i) suf[i] = SR::add(suf[i + 1], sub.arr[i].second);
                    auto new_items = items_by_v;
                    vector<GenItem<SR>> filt;
                    for (auto it : new_items[u]) {
                        pair<int, int> key = {it.e, it.r};
                        int idx = (int)(upper_bound(sub.arr.begin(), sub.arr.end(), key, [](const pair<int, int>& k, const auto& a) { return k < a.first; }) - sub.arr.begin());
                        Val m = suf[idx];
                        if (!SR::is_zero(m)) { it.w = SR::mul(it.w, m); filt.push_back(it); }
                    }
                    new_items[u] = std::move(filt);
                    return solve_forest_cdq<SR>(active_mask ^ cm, s_succ, e_succ, new_items, out_mode, out_root);
                } else {
                    auto sub = solve_forest_cdq<SR>(cm, s_succ, e_succ, items_by_v, 1, u);
                    vector<Val> pre(sub.arr.size() + 1, SR::zero());
                    for (size_t i = 0; i < sub.arr.size(); ++i) pre[i + 1] = SR::add(pre[i], sub.arr[i].second);
                    auto new_items = items_by_v;
                    vector<GenItem<SR>> filt;
                    for (auto it : new_items[v]) {
                        pair<int, int> key = {it.e, it.r};
                        int idx = (int)(lower_bound(sub.arr.begin(), sub.arr.end(), key, [](const auto& a, const pair<int, int>& k) { return a.first < k; }) - sub.arr.begin());
                        Val m = pre[idx];
                        if (!SR::is_zero(m)) { it.w = SR::mul(it.w, m); filt.push_back(it); }
                    }
                    new_items[v] = std::move(filt);
                    return solve_forest_cdq<SR>(active_mask ^ cm, s_succ, e_succ, new_items, out_mode, out_root);
                }
            }
        }
    }

    // Rule 3: F_e disconnected while F_s connects a component `cm` via exactly 1 edge `(u -> v)`
    auto e_comps = get_comps(false, true);
    if (e_comps.size() > 1) {
        for (int cm : e_comps) {
            if (out_mode != 0 && ((cm >> out_root) & 1)) continue;
            vector<pair<int, int>> cross_s;
            for (int u : verts) {
                for (int v : verts) if ((s_succ[u] >> v) & 1) {
                    bool u_in = ((cm >> u) & 1) != 0;
                    bool v_in = ((cm >> v) & 1) != 0;
                    if (u_in != v_in) cross_s.push_back({u, v});
                }
            }
            if (cross_s.size() == 1) {
                auto [u, v] = cross_s[0]; // (s_u, r_u) < (s_v, r_v)
                if ((cm >> v) & 1) {
                    auto sub = solve_forest_cdq<SR>(cm, s_succ, e_succ, items_by_v, 2, v);
                    vector<Val> suf(sub.arr.size() + 1, SR::zero());
                    for (int i = (int)sub.arr.size() - 1; i >= 0; --i) suf[i] = SR::add(suf[i + 1], sub.arr[i].second);
                    auto new_items = items_by_v;
                    vector<GenItem<SR>> filt;
                    for (auto it : new_items[u]) {
                        pair<int, int> key = {it.s, it.r};
                        int idx = (int)(upper_bound(sub.arr.begin(), sub.arr.end(), key, [](const pair<int, int>& k, const auto& a) { return k < a.first; }) - sub.arr.begin());
                        Val m = suf[idx];
                        if (!SR::is_zero(m)) { it.w = SR::mul(it.w, m); filt.push_back(it); }
                    }
                    new_items[u] = std::move(filt);
                    return solve_forest_cdq<SR>(active_mask ^ cm, s_succ, e_succ, new_items, out_mode, out_root);
                } else {
                    auto sub = solve_forest_cdq<SR>(cm, s_succ, e_succ, items_by_v, 2, u);
                    vector<Val> pre(sub.arr.size() + 1, SR::zero());
                    for (size_t i = 0; i < sub.arr.size(); ++i) pre[i + 1] = SR::add(pre[i], sub.arr[i].second);
                    auto new_items = items_by_v;
                    vector<GenItem<SR>> filt;
                    for (auto it : new_items[v]) {
                        pair<int, int> key = {it.s, it.r};
                        int idx = (int)(lower_bound(sub.arr.begin(), sub.arr.end(), key, [](const auto& a, const pair<int, int>& k) { return a.first < k; }) - sub.arr.begin());
                        Val m = pre[idx];
                        if (!SR::is_zero(m)) { it.w = SR::mul(it.w, m); filt.push_back(it); }
                    }
                    new_items[v] = std::move(filt);
                    return solve_forest_cdq<SR>(active_mask ^ cm, s_succ, e_succ, new_items, out_mode, out_root);
                }
            }
        }
    }

    auto accum = [&](ForestResult<SR>& dst, ForestResult<SR>&& src) {
        if (out_mode == 0) dst.scalar = SR::add(dst.scalar, src.scalar);
        else dst.arr.insert(dst.arr.end(), src.arr.begin(), src.arr.end());
    };

    auto dedup_res = [&]() {
        if (out_mode != 0 && !res.arr.empty()) {
            sort(res.arr.begin(), res.arr.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            vector<pair<pair<int, int>, Val>> dedup;
            for (const auto& kv : res.arr) {
                if (dedup.empty() || dedup.back().first != kv.first) dedup.push_back(kv);
                else dedup.back().second = SR::add(dedup.back().second, kv.second);
            }
            res.arr = std::move(dedup);
        }
    };

    auto half_split_fallback = [&]() -> ForestResult<SR> {
        ++g_half_split_fallback_calls;
        ForestResult<SR> out_f;
        int v_big = -1;
        for (int v : verts) if (items_by_v[v].size() >= 2 && (v_big == -1 || items_by_v[v].size() > items_by_v[v_big].size())) v_big = v;
        size_t mid_i = items_by_v[v_big].size() / 2;
        auto items1 = items_by_v, items2 = items_by_v;
        items1[v_big].assign(items_by_v[v_big].begin(), items_by_v[v_big].begin() + mid_i);
        items2[v_big].assign(items_by_v[v_big].begin() + mid_i, items_by_v[v_big].end());
        accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, e_succ, items1, out_mode, out_root));
        accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, e_succ, items2, out_mode, out_root));
        return out_f;
    };

    auto split_by_e = [&](bool allow_item_fallback) -> ForestResult<SR> {
        ForestResult<SR> out_f;
        vector<pair<int, int>> all_er;
        for (int v : verts) for (const auto& it : items_by_v[v]) all_er.push_back({it.e, it.r});
        sort(all_er.begin(), all_er.end());
        all_er.erase(unique(all_er.begin(), all_er.end()), all_er.end());
        if (all_er.size() <= 1) return half_split_fallback();
        pair<int, int> mid_er = all_er[all_er.size() / 2];

        vector<vector<GenItem<SR>>> L_items(c), R_items(c);
        for (int v : verts) {
            for (const auto& it : items_by_v[v]) {
                if (make_pair(it.e, it.r) < mid_er) L_items[v].push_back(it);
                else R_items[v].push_back(it);
            }
        }
        accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, e_succ, L_items, out_mode, out_root));
        accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, e_succ, R_items, out_mode, out_root));

        int nv = (int)verts.size();
        for (int sub = 1; sub < (1 << nv) - 1; ++sub) {
            int L_mask = 0;
            for (int i = 0; i < nv; ++i) if ((sub >> i) & 1) L_mask |= (1 << verts[i]);
            bool valid = true;
            vector<int> new_e_succ = e_succ;
            for (int u : verts) {
                for (int v : verts) if ((e_succ[u] >> v) & 1) {
                    bool u_in_L = ((L_mask >> u) & 1) != 0;
                    bool v_in_L = ((L_mask >> v) & 1) != 0;
                    if (!u_in_L && v_in_L) { valid = false; break; } // (u.e, u.r) >= mid_er > (v.e, v.r) violates u < v!
                    if (u_in_L && !v_in_L) new_e_succ[u] &= ~(1 << v);
                }
                if (!valid) break;
            }
            if (!valid) continue;
            vector<vector<GenItem<SR>>> C_items(c);
            bool non_empty = true, same_cnt = true;
            for (int v : verts) {
                C_items[v] = ((L_mask >> v) & 1) ? L_items[v] : R_items[v];
                if (C_items[v].empty()) { non_empty = false; break; }
                if (C_items[v].size() != items_by_v[v].size()) same_cnt = false;
            }
            if (!non_empty) continue;
            if (same_cnt && new_e_succ == e_succ) {
                if (allow_item_fallback) accum(out_f, half_split_fallback());
                else die("Zero progress in e-CDQ despite connected F_e!");
            } else {
                accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, new_e_succ, C_items, out_mode, out_root));
            }
        }
        return out_f;
    };

    auto split_by_s = [&](bool allow_e_fallback) -> ForestResult<SR> {
        ForestResult<SR> out_f;
        vector<pair<int, int>> all_sr;
        for (int v : verts) for (const auto& it : items_by_v[v]) all_sr.push_back({it.s, it.r});
        sort(all_sr.begin(), all_sr.end());
        all_sr.erase(unique(all_sr.begin(), all_sr.end()), all_sr.end());
        if (all_sr.size() <= 1) return split_by_e(true);
        pair<int, int> mid_sr = all_sr[all_sr.size() / 2];

        vector<vector<GenItem<SR>>> L_items(c), R_items(c);
        for (int v : verts) {
            for (const auto& it : items_by_v[v]) {
                if (make_pair(it.s, it.r) < mid_sr) L_items[v].push_back(it);
                else R_items[v].push_back(it);
            }
        }
        accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, e_succ, L_items, out_mode, out_root));
        accum(out_f, solve_forest_cdq<SR>(active_mask, s_succ, e_succ, R_items, out_mode, out_root));

        int nv = (int)verts.size();
        for (int sub = 1; sub < (1 << nv) - 1; ++sub) {
            int L_mask = 0;
            for (int i = 0; i < nv; ++i) if ((sub >> i) & 1) L_mask |= (1 << verts[i]);
            bool valid = true;
            vector<int> new_s_succ = s_succ;
            for (int u : verts) {
                for (int v : verts) if ((s_succ[u] >> v) & 1) {
                    bool u_in_L = ((L_mask >> u) & 1) != 0;
                    bool v_in_L = ((L_mask >> v) & 1) != 0;
                    if (!u_in_L && v_in_L) { valid = false; break; }
                    if (u_in_L && !v_in_L) new_s_succ[u] &= ~(1 << v);
                }
                if (!valid) break;
            }
            if (!valid) continue;
            vector<vector<GenItem<SR>>> C_items(c);
            bool non_empty = true, same_cnt = true;
            for (int v : verts) {
                C_items[v] = ((L_mask >> v) & 1) ? L_items[v] : R_items[v];
                if (C_items[v].empty()) { non_empty = false; break; }
                if (C_items[v].size() != items_by_v[v].size()) same_cnt = false;
            }
            if (!non_empty) continue;
            if (same_cnt && new_s_succ == s_succ) {
                if (allow_e_fallback) accum(out_f, split_by_e(true));
                else die("Zero progress in s-CDQ despite connected F_s!");
            } else {
                accum(out_f, solve_forest_cdq<SR>(active_mask, new_s_succ, e_succ, C_items, out_mode, out_root));
            }
        }
        return out_f;
    };

    if (s_comps.size() == 1) res = split_by_s(false);
    else if (e_comps.size() == 1) res = split_by_e(false);
    else res = split_by_s(true);

    dedup_res();
    return res;
}

// ============================================================================
// Recursive Coordinate-Space Cograph Engine (Uses Lemma B + Laminar Tree!)
// ============================================================================
template <typename SR>
struct CographBoxResult {
    using Val = typename SR::Val;
    Val scalar = SR::zero();
    vector<pair<int, Val>> arr; // sorted & deduplicated ascending by coordinate
};

// Enumerate all valid laminar forest assignments for C_{LR} with given laminar constraint sets!
template <typename SR>
static CographBoxResult<SR> solve_clr_laminar(const vector<int>& clr_verts,
                                              const vector<vector<SItem<SR>>>& clr_ivs,
                                              const vector<pair<int, vector<pair<int, typename SR::Val>>>>& left_sets,
                                              const vector<pair<int, vector<pair<int, typename SR::Val>>>>& right_sets,
                                              int out_mode) {
    using Val = typename SR::Val;
    CographBoxResult<SR> total;
    int c = (int)clr_verts.size();
    if (c == 0) {
        if (out_mode == 0) {
            Val ans = SR::one();
            for (const auto& ls : left_sets) {
                Val s = SR::zero(); for (const auto& p : ls.second) s = SR::add(s, p.second);
                ans = SR::mul(ans, s);
            }
            for (const auto& rs : right_sets) {
                Val s = SR::zero(); for (const auto& p : rs.second) s = SR::add(s, p.second);
                ans = SR::mul(ans, s);
            }
            total.scalar = ans;
        } else if (out_mode == 1) {
            Val r_prod = SR::one();
            for (const auto& rs : right_sets) {
                Val s = SR::zero(); for (const auto& p : rs.second) s = SR::add(s, p.second);
                r_prod = SR::mul(r_prod, s);
            }
            if (SR::is_zero(r_prod) || left_sets.empty()) return total;
            auto cur = left_sets[0].second;
            for (size_t i = 1; i < left_sets.size(); ++i) cur = merge_pair_arr<SR>(cur, left_sets[i].second, 1);
            for (auto& kv : cur) {
                Val w = SR::mul(kv.second, r_prod);
                if (!SR::is_zero(w)) total.arr.push_back({kv.first, w});
            }
        } else {
            Val l_prod = SR::one();
            for (const auto& ls : left_sets) {
                Val s = SR::zero(); for (const auto& p : ls.second) s = SR::add(s, p.second);
                l_prod = SR::mul(l_prod, s);
            }
            if (SR::is_zero(l_prod) || right_sets.empty()) return total;
            auto cur = right_sets[0].second;
            for (size_t i = 1; i < right_sets.size(); ++i) cur = merge_pair_arr<SR>(cur, right_sets[i].second, 2);
            for (auto& kv : cur) {
                Val w = SR::mul(kv.second, l_prod);
                if (!SR::is_zero(w)) total.arr.push_back({kv.first, w});
            }
        }
        return total;
    }

    // Build laminar family from distinct non-empty subsets in left_sets U right_sets, singletons, and full mask
    vector<int> lam_masks;
    lam_masks.push_back((1 << c) - 1);
    for (int i = 0; i < c; ++i) lam_masks.push_back(1 << i);
    for (const auto& ls : left_sets) if (ls.first) lam_masks.push_back(ls.first);
    for (const auto& rs : right_sets) if (rs.first) lam_masks.push_back(rs.first);
    sort(lam_masks.begin(), lam_masks.end());
    lam_masks.erase(unique(lam_masks.begin(), lam_masks.end()), lam_masks.end());
    sort(lam_masks.begin(), lam_masks.end(), [](int a, int b) {
        int pa = __builtin_popcount(a), pb = __builtin_popcount(b);
        return pa != pb ? pa > pb : a < b;
    });
    int m = (int)lam_masks.size();

    struct SufPre {
        vector<pair<int, Val>> arr;
        vector<Val> suf;
        vector<Val> pre;
        void init(const vector<pair<int, Val>>& in_arr) {
            arr = in_arr;
            suf.assign(arr.size() + 1, SR::zero());
            for (int i = (int)arr.size() - 1; i >= 0; --i) suf[i] = SR::add(suf[i + 1], arr[i].second);
            pre.assign(arr.size() + 1, SR::zero());
            for (size_t i = 0; i < arr.size(); ++i) pre[i + 1] = SR::add(pre[i], arr[i].second);
        }
        Val query_suf(int v) const {
            int idx = (int)(upper_bound(arr.begin(), arr.end(), v, [](int x, const pair<int, Val>& p) { return x < p.first; }) - arr.begin());
            return suf[idx];
        }
        Val query_suf_ge(int v) const {
            int idx = (int)(lower_bound(arr.begin(), arr.end(), v, [](const pair<int, Val>& p, int x) { return p.first < x; }) - arr.begin());
            return suf[idx];
        }
        Val query_pre(int v) const {
            int idx = (int)(lower_bound(arr.begin(), arr.end(), v, [](const pair<int, Val>& p, int x) { return p.first < x; }) - arr.begin());
            return pre[idx];
        }
        Val query_pre_le(int v) const {
            int idx = (int)(upper_bound(arr.begin(), arr.end(), v, [](int x, const pair<int, Val>& p) { return x < p.first; }) - arr.begin());
            return pre[idx];
        }
    };

    auto find_node = [&](int mask) {
        for (int i = 0; i < m; ++i) if (lam_masks[i] == mask) return i;
        return -1;
    };

    int p_cnt = (int)left_sets.size(), q_cnt = (int)right_sets.size();
    vector<SufPre> left_sp(p_cnt), right_sp(q_cnt);
    vector<int> node_of_L(p_cnt, -1), node_of_R(q_cnt, -1);
    vector<bool> is_need_L(m, false), is_need_R(m, false);
    for (int k = 0; k < p_cnt; ++k) {
        left_sp[k].init(left_sets[k].second);
        if (left_sets[k].first) {
            int ni = find_node(left_sets[k].first);
            node_of_L[k] = ni;
            is_need_L[ni] = true;
        }
    }
    for (int k = 0; k < q_cnt; ++k) {
        right_sp[k].init(right_sets[k].second);
        if (right_sets[k].first) {
            int ni = find_node(right_sets[k].first);
            node_of_R[k] = ni;
            is_need_R[ni] = true;
        }
    }
    vector<int> need_L, need_R;
    for (int i = 0; i < m; ++i) {
        if (is_need_L[i]) need_L.push_back(i);
        if (is_need_R[i]) need_R.push_back(i);
    }

    auto is_acyclic = [&](const vector<int>& succ) {
        vector<int> vis(c, 0);
        for (int st = 0; st < c; ++st) {
            int rmask = succ[st];
            while (rmask) {
                int add = 0;
                for (int v = 0; v < c; ++v) if ((rmask >> v) & 1) add |= succ[v];
                if ((rmask | add) == rmask) break;
                rmask |= add;
            }
            if ((rmask >> st) & 1) return false;
            vis[st] = 1;
        }
        (void)vis;
        return true;
    };

    vector<int> l_of(m, -1), r_of(m, -1);
    auto run_eval = [&]() {
        vector<int> s_succ_base(c, 0), e_succ_base(c, 0);
        for (int ni : need_L) {
            int l = l_of[ni];
            for (int u = 0; u < c; ++u) if (((lam_masks[ni] >> u) & 1) && u != l) s_succ_base[u] |= (1 << l);
        }
        if (!is_acyclic(s_succ_base)) return;
        for (int ni : need_R) {
            int r = r_of[ni];
            for (int u = 0; u < c; ++u) if (((lam_masks[ni] >> u) & 1) && u != r) e_succ_base[r] |= (1 << u);
        }
        if (!is_acyclic(e_succ_base)) return;

        if (out_mode == 0) {
            vector<vector<GenItem<SR>>> items_by_v(c);
            for (int u = 0; u < c; ++u) {
                items_by_v[u].reserve(clr_ivs[u].size());
                for (const auto& iv : clr_ivs[u]) {
                    Val w = iv.w;
                    for (int k = 0; k < p_cnt; ++k) if (node_of_L[k] != -1 && l_of[node_of_L[k]] == u) {
                        w = SR::mul(w, left_sp[k].query_suf(iv.s));
                    }
                    for (int k = 0; k < q_cnt; ++k) if (node_of_R[k] != -1 && r_of[node_of_R[k]] == u) {
                        w = SR::mul(w, right_sp[k].query_pre(iv.e));
                    }
                    if (!SR::is_zero(w)) items_by_v[u].push_back(GenItem<SR>{iv.s, iv.e, clr_verts[u], u, w});
                }
                if (items_by_v[u].empty()) return;
            }
            auto fres = solve_forest_cdq<SR>((1 << c) - 1, s_succ_base, e_succ_base, items_by_v, 0, -1);
            total.scalar = SR::add(total.scalar, fres.scalar);
        } else if (out_mode == 1) {
            // MIN_END across left_sets via virtual vertex T_OUT (index c, rank -1, s = 2*t)
            vector<vector<bool>> reach(c, vector<bool>(c, false));
            for (int i = 0; i < c; ++i) {
                reach[i][i] = true;
                for (int j = 0; j < c; ++j) if ((s_succ_base[i] >> j) & 1) reach[i][j] = true;
            }
            for (int k = 0; k < c; ++k)
                for (int i = 0; i < c; ++i) if (reach[i][k])
                    for (int j = 0; j < c; ++j) if (reach[k][j]) reach[i][j] = true;

            for (int j_star = 0; j_star < p_cnt; ++j_star) {
                vector<int> other_k;
                for (int k = 0; k < p_cnt; ++k) if (k != j_star && node_of_L[k] != -1) other_k.push_back(k);
                int osz = (int)other_k.size();
                for (int ge_mask = 0; ge_mask < (1 << osz); ++ge_mask) {
                    vector<bool> is_ge(p_cnt, false);
                    for (int idx = 0; idx < osz; ++idx) if ((ge_mask >> idx) & 1) is_ge[other_k[idx]] = true;

                    int below_m = 0, above_m = 0;
                    if (node_of_L[j_star] != -1) below_m |= (1 << l_of[node_of_L[j_star]]);
                    for (int k : other_k) {
                        int lk = l_of[node_of_L[k]];
                        if (is_ge[k]) above_m |= (1 << lk);
                        else below_m |= (1 << lk);
                    }
                    bool bad = false;
                    for (int w = 0; w < c && !bad; ++w) if ((above_m >> w) & 1)
                        for (int u = 0; u < c; ++u) if (((below_m >> u) & 1) && reach[w][u]) { bad = true; break; }
                    if (bad) continue;

                    vector<int> s_succ_ext(c + 1, 0), e_succ_ext(c + 1, 0);
                    for (int u = 0; u < c; ++u) {
                        s_succ_ext[u] = s_succ_base[u];
                        e_succ_ext[u] = e_succ_base[u];
                        if ((below_m >> u) & 1) s_succ_ext[u] |= (1 << c);
                    }
                    s_succ_ext[c] = above_m;

                    vector<vector<GenItem<SR>>> items_ext(c + 1);
                    bool empty_v = false;
                    for (int u = 0; u < c; ++u) {
                        items_ext[u].reserve(clr_ivs[u].size());
                        for (const auto& iv : clr_ivs[u]) {
                            Val w = iv.w;
                            for (int k : other_k) if (is_ge[k] && l_of[node_of_L[k]] == u) {
                                w = SR::mul(w, left_sp[k].query_suf(iv.s));
                            }
                            for (int k = 0; k < q_cnt; ++k) if (node_of_R[k] != -1 && r_of[node_of_R[k]] == u) {
                                w = SR::mul(w, right_sp[k].query_pre(iv.e));
                            }
                            if (!SR::is_zero(w)) items_ext[u].push_back(GenItem<SR>{2 * iv.s, 2 * iv.e, clr_verts[u], u, w});
                        }
                        if (items_ext[u].empty()) { empty_v = true; break; }
                    }
                    if (empty_v) continue;

                    for (const auto& kv : left_sp[j_star].arr) {
                        int t = kv.first;
                        Val w = kv.second;
                        for (int k = 0; k < p_cnt; ++k) if (k != j_star && (node_of_L[k] == -1 || !is_ge[k])) {
                            Val mult = (k < j_star) ? left_sp[k].query_suf(t) : left_sp[k].query_suf_ge(t);
                            w = SR::mul(w, mult);
                        }
                        if (!SR::is_zero(w)) items_ext[c].push_back(GenItem<SR>{2 * t, INF_COORD, -1, c, w});
                    }
                    if (items_ext[c].empty()) continue;

                    auto fres = solve_forest_cdq<SR>((1 << (c + 1)) - 1, s_succ_ext, e_succ_ext, items_ext, 2, c);
                    for (const auto& kv : fres.arr) total.arr.push_back({kv.first.first / 2, kv.second});
                }
            }
        } else {
            // out_mode == 2: MAX_START across right_sets via virtual vertex T_OUT (index c, rank -1, e = 2*t + 1)
            vector<vector<bool>> reach(c, vector<bool>(c, false));
            for (int i = 0; i < c; ++i) {
                reach[i][i] = true;
                for (int j = 0; j < c; ++j) if ((e_succ_base[i] >> j) & 1) reach[i][j] = true;
            }
            for (int k = 0; k < c; ++k)
                for (int i = 0; i < c; ++i) if (reach[i][k])
                    for (int j = 0; j < c; ++j) if (reach[k][j]) reach[i][j] = true;

            for (int j_star = 0; j_star < q_cnt; ++j_star) {
                vector<int> other_k;
                for (int k = 0; k < q_cnt; ++k) if (k != j_star && node_of_R[k] != -1) other_k.push_back(k);
                int osz = (int)other_k.size();
                for (int le_mask = 0; le_mask < (1 << osz); ++le_mask) {
                    vector<bool> is_le(q_cnt, false);
                    for (int idx = 0; idx < osz; ++idx) if ((le_mask >> idx) & 1) is_le[other_k[idx]] = true;

                    int above_m = 0, below_m = 0;
                    if (node_of_R[j_star] != -1) above_m |= (1 << r_of[node_of_R[j_star]]);
                    for (int k : other_k) {
                        int rk = r_of[node_of_R[k]];
                        if (is_le[k]) below_m |= (1 << rk);
                        else above_m |= (1 << rk);
                    }
                    bool bad = false;
                    for (int w = 0; w < c && !bad; ++w) if ((above_m >> w) & 1)
                        for (int u = 0; u < c; ++u) if (((below_m >> u) & 1) && reach[w][u]) { bad = true; break; }
                    if (bad) continue;

                    vector<int> s_succ_ext(c + 1, 0), e_succ_ext(c + 1, 0);
                    for (int u = 0; u < c; ++u) {
                        s_succ_ext[u] = s_succ_base[u];
                        e_succ_ext[u] = e_succ_base[u];
                        if ((below_m >> u) & 1) e_succ_ext[u] |= (1 << c);
                    }
                    e_succ_ext[c] = above_m;

                    vector<vector<GenItem<SR>>> items_ext(c + 1);
                    bool empty_v = false;
                    for (int u = 0; u < c; ++u) {
                        items_ext[u].reserve(clr_ivs[u].size());
                        for (const auto& iv : clr_ivs[u]) {
                            Val w = iv.w;
                            for (int k = 0; k < p_cnt; ++k) if (node_of_L[k] != -1 && l_of[node_of_L[k]] == u) {
                                w = SR::mul(w, left_sp[k].query_suf(iv.s));
                            }
                            for (int k : other_k) if (is_le[k] && r_of[node_of_R[k]] == u) {
                                w = SR::mul(w, right_sp[k].query_pre(iv.e));
                            }
                            if (!SR::is_zero(w)) items_ext[u].push_back(GenItem<SR>{2 * iv.s, 2 * iv.e, clr_verts[u], u, w});
                        }
                        if (items_ext[u].empty()) { empty_v = true; break; }
                    }
                    if (empty_v) continue;

                    for (const auto& kv : right_sp[j_star].arr) {
                        int t = kv.first;
                        Val w = kv.second;
                        for (int k = 0; k < q_cnt; ++k) if (k != j_star && (node_of_R[k] == -1 || !is_le[k])) {
                            Val mult = (k < j_star) ? right_sp[k].query_pre(t) : right_sp[k].query_pre_le(t);
                            w = SR::mul(w, mult);
                        }
                        if (!SR::is_zero(w)) items_ext[c].push_back(GenItem<SR>{0, 2 * t + 1, -1, c, w});
                    }
                    if (items_ext[c].empty()) continue;

                    auto fres = solve_forest_cdq<SR>((1 << (c + 1)) - 1, s_succ_ext, e_succ_ext, items_ext, 1, c);
                    for (const auto& kv : fres.arr) total.arr.push_back({(kv.first.first - 1) >> 1, kv.second});
                }
            }
        }
    };

    function<void(size_t)> dfs_R = [&](size_t ri) {
        if (ri == need_R.size()) { run_eval(); return; }
        int ni = need_R[ri];
        int forced = -1;
        for (size_t pj = 0; pj < ri; ++pj) {
            int pni = need_R[pj];
            if ((lam_masks[pni] & lam_masks[ni]) == lam_masks[ni]) {
                if ((lam_masks[ni] >> r_of[pni]) & 1) { forced = r_of[pni]; break; }
            }
        }
        if (forced != -1) {
            r_of[ni] = forced;
            dfs_R(ri + 1);
            r_of[ni] = -1;
        } else {
            for (int u = 0; u < c; ++u) if ((lam_masks[ni] >> u) & 1) {
                r_of[ni] = u;
                dfs_R(ri + 1);
            }
            r_of[ni] = -1;
        }
    };

    function<void(size_t)> dfs_L = [&](size_t li) {
        if (li == need_L.size()) { dfs_R(0); return; }
        int ni = need_L[li];
        int forced = -1;
        for (size_t pj = 0; pj < li; ++pj) {
            int pni = need_L[pj];
            if ((lam_masks[pni] & lam_masks[ni]) == lam_masks[ni]) {
                if ((lam_masks[ni] >> l_of[pni]) & 1) { forced = l_of[pni]; break; }
            }
        }
        if (forced != -1) {
            l_of[ni] = forced;
            dfs_L(li + 1);
            l_of[ni] = -1;
        } else {
            for (int u = 0; u < c; ++u) if ((lam_masks[ni] >> u) & 1) {
                l_of[ni] = u;
                dfs_L(li + 1);
            }
            l_of[ni] = -1;
        }
    };

    dfs_L(0);
    if (out_mode != 0 && !total.arr.empty()) {
        sort(total.arr.begin(), total.arr.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        vector<pair<int, Val>> dedup;
        for (const auto& kv : total.arr) {
            if (dedup.empty() || dedup.back().first != kv.first) dedup.push_back(kv);
            else dedup.back().second = SR::add(dedup.back().second, kv.second);
        }
        total.arr = std::move(dedup);
    }
    return total;
}

template <typename SR>
static CographBoxResult<SR> eval_cograph_box(const CotreeGraph& G, int active_mask, int l, int r,
                                             const vector<vector<SItem<SR>>>& ivs_by_v,
                                             int out_mode, bool allow_span = true) {
    // out_mode: 0=NONE (scalar), 1=MIN_END (arr indexed by min e), 2=MAX_START (arr indexed by max s)
    using Val = typename SR::Val;
    CographBoxResult<SR> res;
    vector<int> verts;
    for (int v = 0; v < G.k; ++v) if ((active_mask >> v) & 1) verts.push_back(v);
    if (verts.empty()) {
        if (out_mode == 0) res.scalar = SR::one();
        return res;
    }
    for (int v : verts) if (ivs_by_v[v].empty()) return res;

    // Disconnected components of G[active_mask]
    {
        vector<int> vis(G.k, 0), comps;
        for (int st : verts) {
            if (vis[st]) continue;
            int cm = 0; vector<int> q = {st}; vis[st] = 1;
            while (!q.empty()) {
                int u = q.back(); q.pop_back(); cm |= (1 << u);
                for (int v : verts) if (!vis[v] && G.adj[u][v]) { vis[v] = 1; q.push_back(v); }
            }
            comps.push_back(cm);
        }
        if (comps.size() > 1) {
            if (out_mode == 0) {
                Val prod = SR::one();
                for (int cm : comps) {
                    auto sub = eval_cograph_box<SR>(G, cm, l, r, ivs_by_v, 0, allow_span);
                    prod = SR::mul(prod, sub.scalar);
                }
                res.scalar = prod;
                return res;
            } else {
                vector<vector<pair<int, Val>>> carrs;
                for (int cm : comps) {
                    auto sub = eval_cograph_box<SR>(G, cm, l, r, ivs_by_v, out_mode, allow_span);
                    if (sub.arr.empty()) return res;
                    carrs.push_back(std::move(sub.arr));
                }
                auto cur = std::move(carrs[0]);
                for (size_t ci = 1; ci < carrs.size(); ++ci) cur = merge_pair_arr<SR>(cur, carrs[ci], out_mode);
                res.arr = std::move(cur);
                return res;
            }
        }
    }

    auto build_v_arr = [&](const vector<SItem<SR>>& items) {
        map<int, Val> mp;
        for (const auto& iv : items) {
            int c = (out_mode == 1) ? iv.e : iv.s;
            auto it = mp.find(c);
            if (it == mp.end()) mp[c] = iv.w;
            else it->second = SR::add(it->second, iv.w);
        }
        return vector<pair<int, Val>>(mp.begin(), mp.end());
    };

    // Single vertex base case
    if (verts.size() == 1) {
        int v = verts[0];
        if (out_mode == 0) {
            Val s = SR::zero();
            for (const auto& iv : ivs_by_v[v]) s = SR::add(s, iv.w);
            res.scalar = s;
        } else {
            res.arr = build_v_arr(ivs_by_v[v]);
        }
        return res;
    }

    // Elementary coordinate box base case: r - l <= 1 (all remaining intervals overlap [l, r))
    if (r - l <= 1) {
        if (out_mode == 0) {
            Val prod = SR::one();
            for (int v : verts) {
                Val s = SR::zero();
                for (const auto& iv : ivs_by_v[v]) s = SR::add(s, iv.w);
                prod = SR::mul(prod, s);
            }
            res.scalar = prod;
        } else {
            auto cur = build_v_arr(ivs_by_v[verts[0]]);
            for (size_t vi = 1; vi < verts.size(); ++vi) cur = merge_pair_arr<SR>(cur, build_v_arr(ivs_by_v[verts[vi]]), out_mode);
            res.arr = std::move(cur);
        }
        return res;
    }

    auto accum_res = [&](CographBoxResult<SR>& dst, CographBoxResult<SR>&& src) {
        if (out_mode == 0) dst.scalar = SR::add(dst.scalar, src.scalar);
        else dst.arr.insert(dst.arr.end(), src.arr.begin(), src.arr.end());
    };

    // Separate intervals spanning ALL of [l, r) (`s <= l && e >= r`)
    const vector<vector<SItem<SR>>>* ivs_ptr = &ivs_by_v;
    vector<vector<SItem<SR>>> non_span(G.k);
    if (out_mode == 0) {
        bool all_only_span = true;
        for (int v : verts) {
            Val sp_sum = SR::zero();
            bool has_sp = false;
            for (const auto& iv : ivs_by_v[v]) {
                if (iv.s <= l && iv.e >= r) { sp_sum = SR::add(sp_sum, iv.w); has_sp = true; }
                else { non_span[v].push_back(iv); all_only_span = false; }
            }
            if (has_sp && !SR::is_zero(sp_sum)) non_span[v].push_back(SItem<SR>{-1, INF_COORD, sp_sum});
            if (non_span[v].empty()) return res;
        }
        if (all_only_span) {
            Val prod = SR::one();
            for (int v : verts) prod = SR::mul(prod, non_span[v][0].w);
            res.scalar = prod;
            return res;
        }
        ivs_ptr = &non_span;
    } else if (allow_span) {
        vector<vector<SItem<SR>>> span_ivs(G.k);
        vector<int> span_verts;
        for (int v : verts) {
            for (const auto& iv : ivs_by_v[v]) {
                if (iv.s <= l && iv.e >= r) span_ivs[v].push_back(iv);
                else non_span[v].push_back(iv);
            }
            if (!span_ivs[v].empty()) span_verts.push_back(v);
        }
        if (!span_verts.empty()) {
            int ns = (int)span_verts.size();
            for (int sm = 1; sm < (1 << ns); ++sm) {
                int S_mask = 0;
                vector<int> svs;
                for (int i = 0; i < ns; ++i) if ((sm >> i) & 1) {
                    S_mask |= (1 << span_verts[i]);
                    svs.push_back(span_verts[i]);
                }
                int R_rest = active_mask ^ S_mask;
                bool rest_ok = true;
                for (int v : verts) if (((R_rest >> v) & 1) && non_span[v].empty()) { rest_ok = false; break; }
                if (!rest_ok) continue;
                auto span_arr = build_v_arr(span_ivs[svs[0]]);
                for (size_t i = 1; i < svs.size(); ++i) span_arr = merge_pair_arr<SR>(span_arr, build_v_arr(span_ivs[svs[i]]), out_mode);
                if (R_rest == 0) {
                    res.arr.insert(res.arr.end(), span_arr.begin(), span_arr.end());
                } else {
                    auto rest_res = eval_cograph_box<SR>(G, R_rest, l, r, non_span, out_mode, false);
                    auto merged = merge_pair_arr<SR>(span_arr, rest_res.arr, out_mode);
                    res.arr.insert(res.arr.end(), merged.begin(), merged.end());
                }
            }
            for (int v : verts) if (non_span[v].empty()) {
                if (!res.arr.empty()) {
                    sort(res.arr.begin(), res.arr.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                    vector<pair<int, Val>> dedup;
                    for (const auto& kv : res.arr) {
                        if (dedup.empty() || dedup.back().first != kv.first) dedup.push_back(kv);
                        else dedup.back().second = SR::add(dedup.back().second, kv.second);
                    }
                    res.arr = std::move(dedup);
                }
                return res;
            }
            ivs_ptr = &non_span;
        }
    }

    int m = (l + r) / 2;
    vector<vector<SItem<SR>>> L_ivs(G.k), C_ivs(G.k), R_ivs(G.k);
    for (int v : verts) {
        for (const auto& iv : (*ivs_ptr)[v]) {
            if (iv.e <= m) L_ivs[v].push_back(iv);
            else if (iv.s >= m) R_ivs[v].push_back(iv);
            else C_ivs[v].push_back(iv);
        }
    }

    int nv = (int)verts.size();
    int64_t p3 = 1; for (int i = 0; i < nv; ++i) p3 *= 3;

    for (int64_t code = 0; code < p3; ++code) {
        int64_t tmp = code;
        int L_mask = 0, C_mask = 0, R_mask = 0;
        bool ok = true;
        for (int i = 0; i < nv; ++i) {
            int st = tmp % 3; tmp /= 3;
            int v = verts[i];
            if (st == 0) { if (L_ivs[v].empty()) { ok = false; break; } L_mask |= (1 << v); }
            else if (st == 1) { if (C_ivs[v].empty()) { ok = false; break; } C_mask |= (1 << v); }
            else { if (R_ivs[v].empty()) { ok = false; break; } R_mask |= (1 << v); }
        }
        if (!ok) continue;
        for (int u : verts) if ((L_mask >> u) & 1) {
            for (int v : verts) if (((R_mask >> v) & 1) && G.adj[u][v]) { ok = false; break; }
            if (!ok) break;
        }
        if (!ok) continue;

        // All in C -> Helly overlap at m
        if (L_mask == 0 && R_mask == 0) {
            if (out_mode == 0) {
                Val prod = SR::one();
                for (int v : verts) {
                    Val s = SR::zero();
                    for (const auto& iv : C_ivs[v]) s = SR::add(s, iv.w);
                    prod = SR::mul(prod, s);
                }
                res.scalar = SR::add(res.scalar, prod);
            } else {
                auto cur = build_v_arr(C_ivs[verts[0]]);
                for (size_t i = 1; i < verts.size(); ++i) cur = merge_pair_arr<SR>(cur, build_v_arr(C_ivs[verts[i]]), out_mode);
                res.arr.insert(res.arr.end(), cur.begin(), cur.end());
            }
            continue;
        }
        // Pure L
        if (C_mask == 0 && R_mask == 0) {
            accum_res(res, eval_cograph_box<SR>(G, L_mask, l, m, L_ivs, out_mode, true));
            continue;
        }
        // Pure R
        if (C_mask == 0 && L_mask == 0) {
            accum_res(res, eval_cograph_box<SR>(G, R_mask, m, r, R_ivs, out_mode, true));
            continue;
        }
        // Only L and C (pin C_e -> INF_COORD, recurse [l, m))
        if (R_mask == 0) {
            vector<vector<SItem<SR>>> next_ivs(G.k);
            for (int v : verts) {
                if ((L_mask >> v) & 1) next_ivs[v] = L_ivs[v];
                else if ((C_mask >> v) & 1) {
                    for (auto iv : C_ivs[v]) { iv.e = INF_COORD; next_ivs[v].push_back(iv); }
                }
            }
            accum_res(res, eval_cograph_box<SR>(G, L_mask | C_mask, l, m, next_ivs, out_mode, true));
            continue;
        }
        // Only R and C (pin C_s -> -1, recurse [m, r))
        if (L_mask == 0) {
            vector<vector<SItem<SR>>> next_ivs(G.k);
            for (int v : verts) {
                if ((R_mask >> v) & 1) next_ivs[v] = R_ivs[v];
                else if ((C_mask >> v) & 1) {
                    for (auto iv : C_ivs[v]) { iv.s = -1; next_ivs[v].push_back(iv); }
                }
            }
            accum_res(res, eval_cograph_box<SR>(G, R_mask | C_mask, m, r, next_ivs, out_mode, true));
            continue;
        }

        // General case: L_mask != 0 && R_mask != 0 && C_mask != 0
        int C_LR = 0, C_L = 0, C_R = 0, C_iso = 0;
        for (int v : verts) if ((C_mask >> v) & 1) {
            bool tl = false, tr = false;
            for (int u : verts) if (G.adj[v][u]) {
                if ((L_mask >> u) & 1) tl = true;
                if ((R_mask >> u) & 1) tr = true;
            }
            if (tl && tr) C_LR |= (1 << v);
            else if (tl) C_L |= (1 << v);
            else if (tr) C_R |= (1 << v);
            else C_iso |= (1 << v);
        }

        Val iso_w = SR::one();
        for (int v : verts) if ((C_iso >> v) & 1) {
            Val s = SR::zero();
            for (const auto& iv : C_ivs[v]) s = SR::add(s, iv.w);
            iso_w = SR::mul(iso_w, s);
        }
        if (SR::is_zero(iso_w)) continue;

        auto get_side_comps = [&](int side_mask, int c_only_mask) {
            int combined = side_mask | c_only_mask;
            vector<int> vis(G.k, 0), cmasks;
            for (int st = 0; st < G.k; ++st) if (((combined >> st) & 1) && !vis[st]) {
                int cm = 0; vector<int> q = {st}; vis[st] = 1;
                while (!q.empty()) {
                    int u = q.back(); q.pop_back(); cm |= (1 << u);
                    for (int v = 0; v < G.k; ++v) if (((combined >> v) & 1) && !vis[v] && G.adj[u][v]) {
                        vis[v] = 1; q.push_back(v);
                    }
                }
                cmasks.push_back(cm);
            }
            return cmasks;
        };

        auto L_comps = get_side_comps(L_mask, C_L);
        auto R_comps = get_side_comps(R_mask, C_R);

        vector<int> clr_list;
        for (int v : verts) if ((C_LR >> v) & 1) clr_list.push_back(v);
        int c_sz = (int)clr_list.size();

        vector<vector<SItem<SR>>> clr_ivs_local(c_sz);
        for (int i = 0; i < c_sz; ++i) clr_ivs_local[i] = C_ivs[clr_list[i]];

        vector<vector<SItem<SR>>> L_full_ivs(G.k), R_full_ivs(G.k);
        for (int v : verts) {
            if ((L_mask >> v) & 1) L_full_ivs[v] = L_ivs[v];
            else if ((C_L >> v) & 1) {
                for (auto iv : C_ivs[v]) { iv.e = INF_COORD; L_full_ivs[v].push_back(iv); }
            }
            if ((R_mask >> v) & 1) R_full_ivs[v] = R_ivs[v];
            else if ((C_R >> v) & 1) {
                for (auto iv : C_ivs[v]) { iv.s = -1; R_full_ivs[v].push_back(iv); }
            }
        }

        vector<pair<int, vector<pair<int, Val>>>> left_sets, right_sets;
        Val comp_scalar = iso_w;
        bool dead = false;
        for (int cm : L_comps) {
            int clr_nbr_mask = 0;
            for (int u = 0; u < G.k; ++u) if ((cm >> u) & 1) {
                for (int ci = 0; ci < c_sz; ++ci) if (G.adj[u][clr_list[ci]]) clr_nbr_mask |= (1 << ci);
            }
            if (clr_nbr_mask == 0 && out_mode != 1) {
                auto sub = eval_cograph_box<SR>(G, cm, l, m, L_full_ivs, 0, true);
                comp_scalar = SR::mul(comp_scalar, sub.scalar);
                if (SR::is_zero(comp_scalar)) { dead = true; break; }
            } else {
                auto sub = eval_cograph_box<SR>(G, cm, l, m, L_full_ivs, 1, true);
                if (sub.arr.empty()) { dead = true; break; }
                left_sets.push_back({clr_nbr_mask, std::move(sub.arr)});
            }
        }
        if (dead) continue;

        for (int cm : R_comps) {
            int clr_nbr_mask = 0;
            for (int u = 0; u < G.k; ++u) if ((cm >> u) & 1) {
                for (int ci = 0; ci < c_sz; ++ci) if (G.adj[u][clr_list[ci]]) clr_nbr_mask |= (1 << ci);
            }
            if (clr_nbr_mask == 0 && out_mode != 2) {
                auto sub = eval_cograph_box<SR>(G, cm, m, r, R_full_ivs, 0, true);
                comp_scalar = SR::mul(comp_scalar, sub.scalar);
                if (SR::is_zero(comp_scalar)) { dead = true; break; }
            } else {
                auto sub = eval_cograph_box<SR>(G, cm, m, r, R_full_ivs, 2, true);
                if (sub.arr.empty()) { dead = true; break; }
                right_sets.push_back({clr_nbr_mask, std::move(sub.arr)});
            }
        }
        if (dead) continue;

        auto cross_res = solve_clr_laminar<SR>(clr_list, clr_ivs_local, left_sets, right_sets, out_mode);
        if (out_mode == 0) {
            res.scalar = SR::add(res.scalar, SR::mul(comp_scalar, cross_res.scalar));
        } else {
            for (const auto& kv : cross_res.arr) {
                Val w = SR::mul(comp_scalar, kv.second);
                if (!SR::is_zero(w)) res.arr.push_back({kv.first, w});
            }
        }
    }

    if (out_mode != 0 && !res.arr.empty()) {
        sort(res.arr.begin(), res.arr.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        vector<pair<int, Val>> dedup;
        for (const auto& kv : res.arr) {
            if (dedup.empty() || dedup.back().first != kv.first) dedup.push_back(kv);
            else dedup.back().second = SR::add(dedup.back().second, kv.second);
        }
        res.arr = std::move(dedup);
    }
    return res;
}

template <typename SR>
static typename SR::Val solve_cograph_cdq(const CotreeGraph& G, const vector<vector<Iv>>& R) {
    if (G.k <= 0 || G.k > 19) die("solve_cograph_cdq requires 1 <= k <= 19 (bitmask safety)");
    if ((int)R.size() != G.k) die("CotreeGraph vertex count mismatch");
    vector<int> coords;
    for (int v = 0; v < G.k; ++v) {
        if (R[v].empty()) return SR::zero();
        for (const auto& iv : R[v]) {
            coords.push_back(iv.s);
            coords.push_back(iv.e);
        }
    }
    sort(coords.begin(), coords.end());
    coords.erase(unique(coords.begin(), coords.end()), coords.end());
    int U = (int)coords.size();
    if (U >= 200000000) die("solve_cograph_cdq coordinate domain exceeds 2*U < INF_COORD safety bound");
    vector<vector<SItem<SR>>> s_ivs(G.k);
    for (int v = 0; v < G.k; ++v) {
        s_ivs[v].reserve(R[v].size());
        for (const auto& iv : R[v]) {
            int cs = (int)(lower_bound(coords.begin(), coords.end(), iv.s) - coords.begin());
            int ce = (int)(lower_bound(coords.begin(), coords.end(), iv.e) - coords.begin());
            s_ivs[v].push_back(SItem<SR>{cs, ce, SR::from_w(iv.w)});
        }
    }
    if (U <= 1) return SR::zero();
    return eval_cograph_box<SR>(G, (1 << G.k) - 1, 0, U - 1, s_ivs, 0, true).scalar;
}

// ============================================================================
// Brute-Force Oracles & Block-Cut Tree Composition Verifier
// ============================================================================
template <typename SR>
static typename SR::Val brute_graph_sr(int k, const vector<pair<int, int>>& edges, const vector<vector<Iv>>& R) {
    using Val = typename SR::Val;
    vector<vector<int>> adj(k);
    for (auto [u, v] : edges) {
        if (u < v) adj[v].push_back(u);
        else adj[u].push_back(v);
    }
    vector<const Iv*> cur(k, nullptr);
    Val ans = SR::zero();
    function<void(int, Val)> dfs = [&](int d, Val prod) {
        if (d == k) { ans = SR::add(ans, prod); return; }
        for (const auto& iv : R[d]) {
            bool ok = true;
            for (int u : adj[d]) {
                if (!ov(*cur[u], iv)) { ok = false; break; }
            }
            if (ok) {
                cur[d] = &iv;
                dfs(d + 1, SR::mul(prod, SR::from_w(iv.w)));
            }
        }
    };
    dfs(0, SR::one());
    return ans;
}

template <typename SR>
static vector<typename SR::Val> brute_marginal_v0_sr(int k, const vector<pair<int, int>>& edges, const vector<vector<Iv>>& R) {
    using Val = typename SR::Val;
    vector<vector<int>> adj(k);
    for (auto [u, v] : edges) {
        if (u < v) adj[v].push_back(u);
        else adj[u].push_back(v);
    }
    vector<const Iv*> cur(k, nullptr);
    vector<Val> out(R[0].size(), SR::zero());
    function<void(int, Val, size_t)> dfs = [&](int d, Val prod, size_t i0) {
        if (d == k) { out[i0] = SR::add(out[i0], prod); return; }
        for (const auto& iv : R[d]) {
            bool ok = true;
            for (int u : adj[d]) {
                if (!ov(*cur[u], iv)) { ok = false; break; }
            }
            if (ok) {
                cur[d] = &iv;
                dfs(d + 1, SR::mul(prod, SR::from_w(iv.w)), i0);
            }
        }
    };
    for (size_t i = 0; i < R[0].size(); ++i) {
        cur[0] = &R[0][i];
        dfs(1, SR::one(), i);
    }
    return out;
}

template <typename SR>
static typename SR::Val solve_bct_two_blocks_exact(const vector<Iv>& V,
                                                   const vector<typename SR::Val>& m_block1,
                                                   const vector<typename SR::Val>& m_block2) {
    using Val = typename SR::Val;
    Val ans = SR::zero();
    for (size_t i = 0; i < V.size(); ++i) {
        ans = SR::add(ans, SR::mul(SR::from_w(V[i].w), SR::mul(m_block1[i], m_block2[i])));
    }
    return ans;
}

template <typename SR>
static typename SR::Val solve_10vtx_4block_tree(const vector<vector<Iv>>& R) {
    // 10-vertex 4-block star tree rooted at cut-vertex 0:
    //   C4(0,1,2,3) + K4-e_deg3(0,4,5,6) + K3(0,7,8) + K2(0,9)
    using Val = typename SR::Val;
    auto m_c4 = c4_or_k4e_deg2_marginal<SR>(R[0], R[1], R[2], R[3], false);
    auto m_dia = k4e_deg3_marginal_exact<SR>(R[0], R[4], R[5], R[6]);
    auto m_k3 = k3_marginal<SR>(R[0], R[7], R[8]);
    auto m_k2 = k2_marginal<SR>(R[0], R[9]);
    Val ans = SR::zero();
    for (size_t i = 0; i < R[0].size(); ++i) {
        Val t = SR::mul(SR::from_w(R[0][i].w), SR::mul(m_c4[i], m_dia[i]));
        ans = SR::add(ans, SR::mul(t, SR::mul(m_k3[i], m_k2[i])));
    }
    return ans;
}

template <typename SR>
static typename SR::Val solve_multihop_bct_4depth(const vector<vector<Iv>>& R) {
    // 9-vertex depth-3 non-star Block-Cut Tree:
    //   Chain: R[8] --(K2)-- R[7] --(K2)-- R[2] --(C4(0,1,2,3))-- R[0] --(K4-e deg3(0,4,5,6))
    // Propagates exact lossless vector<Val> weights bottom-up across cut vertices 7 -> 2 -> 0.
    using Val = typename SR::Val;
    if (R.size() != 9) die("solve_multihop_bct_4depth expects 9 vertices");
    auto mul_w = [&](const vector<Iv>& V, const vector<Val>& m) {
        vector<Val> out(V.size());
        for (size_t i = 0; i < V.size(); ++i) out[i] = SR::mul(SR::from_w(V[i].w), m[i]);
        return out;
    };
    auto m7 = k2_marginal<SR>(R[7], R[8]);
    auto m2 = k2_marginal_w<SR>(R[2], R[7], mul_w(R[7], m7));
    auto m0_c4 = c4_or_k4e_deg2_marginal_w<SR>(
        R[0], R[1], raw_w_sr<SR>(R[1]), R[3], raw_w_sr<SR>(R[3]), R[2], mul_w(R[2], m2), false);
    auto m0_dia = k4e_deg3_marginal_exact<SR>(R[0], R[4], R[5], R[6]);
    Val ans = SR::zero();
    for (size_t i = 0; i < R[0].size(); ++i) {
        ans = SR::add(ans, SR::mul(SR::from_w(R[0][i].w), SR::mul(m0_c4[i], m0_dia[i])));
    }
    return ans;
}

template <typename BaseSR>
static typename BaseSR::Val solve_circuit_bct_block_plus_k2(const CotreeGraph& block_g,
                                                            const vector<vector<Iv>>& R_full,
                                                            size_t* out_gates = nullptr) {
    // Solves a 6-vertex 2-block BCT: `block_g` on vertices 0..4 (cut vertex 0) + K2(0, 5)
    // using Theorem 3A reverse-mode Baur-Strassen adjoint on `block_g` (e.g. K_{2,3} or W_4).
    using BVal = typename BaseSR::Val;
    if (block_g.k != 5 || R_full.size() != 6) die("solve_circuit_bct_block_plus_k2 size mismatch");
    vector<vector<Iv>> R_b(R_full.begin(), R_full.begin() + 5);
    vector<vector<BVal>> w_b(5);
    for (int v = 0; v < 5; ++v) w_b[v] = raw_w_sr<BaseSR>(R_b[v]);
    auto m_block = marginal_via_circuit_w<BaseSR>(
        R_b, 0, w_b,
        [&](const vector<vector<Iv>>& R_circ) { return solve_cograph_cdq<CircuitSR>(block_g, R_circ); },
        out_gates);
    auto m_k2 = k2_marginal<BaseSR>(R_full[0], R_full[5]);
    return solve_bct_two_blocks_exact<BaseSR>(R_full[0], m_block, m_k2);
}

// `k5_marginal_w` via unified `kr_marginal_w`:
template <typename SR>
static vector<typename SR::Val> k5_marginal(const vector<Iv>& V, const vector<Iv>& U1,
                                              const vector<Iv>& U2, const vector<Iv>& U3, const vector<Iv>& U4) {
    return kr_marginal_w<SR>(V, {&U1, &U2, &U3, &U4},
                             {raw_w_sr<SR>(U1), raw_w_sr<SR>(U2), raw_w_sr<SR>(U3), raw_w_sr<SR>(U4)});
}

static vector<vector<Iv>> gen_random_intervals(int k, int n, int max_coord, bool extreme_neg, bool all_same_02, mt19937_64& rng) {
    vector<vector<Iv>> R(k);
    uniform_int_distribution<int> coord_dist(0, max_coord);
    uniform_int_distribution<int64_t> w_small(-50, 50);
    uniform_int_distribution<int64_t> w_ext(-200000000000000000LL, 200000000000000000LL);
    for (int v = 0; v < k; ++v) {
        R[v].resize(n);
        for (int i = 0; i < n; ++i) {
            int s = 0, e = 2;
            if (!all_same_02) {
                int a = coord_dist(rng), b = coord_dist(rng);
                if (a == b) b = a + 1;
                if (a > b) swap(a, b);
                s = a; e = b;
            }
            int64_t w;
            if (extreme_neg && (rng() % 3 == 0)) w = -200000000000000000LL;
            else if (extreme_neg) w = w_ext(rng);
            else w = w_small(rng);
            R[v][i] = Iv{s, e, i, w};
        }
    }
    return R;
}

static CotreeGraph make_cograph_open4() {
    // (P3(3-5-4) + K1(0)) vee K2_bar(1,2)
    return CotreeGraph::from_edges(6, {{0,1},{0,2},{1,3},{1,4},{1,5},{2,3},{2,4},{2,5},{3,5},{4,5}});
}
static CotreeGraph make_cograph_open5() {
    // (P3(0-3-5) + K1(4)) vee K2(1,2)
    return CotreeGraph::from_edges(6, {{0,1},{0,2},{0,3},{1,2},{1,3},{1,4},{1,5},{2,3},{2,4},{2,5},{3,5}});
}
static CotreeGraph make_cograph_p3_p3_k1() {
    return CotreeGraph::from_edges(7, {{0,1},{0,2},{0,3},{1,2},{2,3},{0,4},{0,5},{0,6},{4,5},{5,6}});
}
static CotreeGraph make_cograph_c4_k1_k2() {
    return CotreeGraph::from_edges(7, {{0,1},{0,2},{1,2},{1,3},{1,4},{1,5},{1,6},{2,3},{2,4},{2,5},{2,6},{3,5},{3,6},{4,5},{4,6}});
}
static CotreeGraph make_cograph_h7_depth4() {
    // ((K2(4,5)+K1(6)) vee K1(3) + K1(0)) vee K2(1,2)
    return CotreeGraph::from_edges(7, {
        {1,2},{1,0},{1,3},{1,4},{1,5},{1,6},
        {2,0},{2,3},{2,4},{2,5},{2,6},
        {3,4},{3,5},{3,6},{4,5}
    });
}
static CotreeGraph make_cograph_h8_depth4() {
    // ((K2(4,5)+K2(6,7)) vee K1(3) + K1(0)) vee K2(1,2)
    return CotreeGraph::from_edges(8, {
        {1,2},{1,0},{1,3},{1,4},{1,5},{1,6},{1,7},
        {2,0},{2,3},{2,4},{2,5},{2,6},{2,7},
        {3,4},{3,5},{3,6},{3,7},{4,5},{6,7}
    });
}
static CotreeGraph make_cograph_p3_p3_k2() {
    // (P3(2-3-4) + P3(5-6-7)) vee K2(0,1) — 8 vertices, depth 3, nontrivial C_LR on both L and R!
    return CotreeGraph::from_edges(8, {
        {0,1},{0,2},{0,3},{0,4},{0,5},{0,6},{0,7},
        {1,2},{1,3},{1,4},{1,5},{1,6},{1,7},
        {2,3},{3,4},{5,6},{6,7}
    });
}
static CotreeGraph make_cograph_p3_p3_k2bar() {
    // (P3(2-3-4) + P3(5-6-7)) vee K2_bar(0,1) — 8 vertices, depth 3, multi-universal crossing!
    return CotreeGraph::from_edges(8, {
        {0,2},{0,3},{0,4},{0,5},{0,6},{0,7},
        {1,2},{1,3},{1,4},{1,5},{1,6},{1,7},
        {2,3},{3,4},{5,6},{6,7}
    });
}
static CotreeGraph make_cograph_h8_depth5() {
    // (((K2(5,6)+K1(7)) vee K1(4) + K1(3)) vee K1(2) + K1(1)) vee K1(0) — 8 vertices, depth 5!
    vector<pair<int,int>> e = {{5,6},{4,5},{4,6},{4,7}};
    for (int v : {3,4,5,6,7}) e.push_back({2, v});
    for (int v : {1,2,3,4,5,6,7}) e.push_back({0, v});
    return CotreeGraph::from_edges(8, e);
}
static CotreeGraph make_cograph_h7_depth7() {
    // Maximal depth 7 on 7 vertices: (((((K1(6)+K1(5)) v K1(4))+K1(3)) v K1(2))+K1(1)) v K1(0)
    vector<pair<int,int>> e;
    for (int v : {5,6}) e.push_back({4, v});
    for (int v : {3,4,5,6}) e.push_back({2, v});
    for (int v : {1,2,3,4,5,6}) e.push_back({0, v});
    return CotreeGraph::from_edges(7, e);
}

static vector<pair<int, int>> graph_edges_from_adj(const CotreeGraph& g) {
    vector<pair<int, int>> e;
    for (int i = 0; i < g.k; ++i)
        for (int j = i + 1; j < g.k; ++j)
            if (g.adj[i][j]) e.push_back({i, j});
    return e;
}

int main() {
    mt19937_64 rng(20270128ULL);
    int total_checks = 0, failures = 0;

    auto check_eq = [&](const string& tag, const auto& got, const auto& expected) {
        ++total_checks;
        if (got != expected) {
            ++failures;
            die("Mismatch at " + tag);
        }
    };

    // ------------------------------------------------------------------------
    // [UNIT-TIE-NEG] Identical [0,2) intervals + -2e17 extreme negative weights
    // Uses zero-overflow BigIntSR (NEVER __int128 RingSR!) + TropSR + NatBigSR
    // + ProdCountMaxSR on -2e17 extreme weights; RingSR on bounded weights only.
    // ------------------------------------------------------------------------
    {
        auto g_open4 = make_cograph_open4();
        auto g_open5 = make_cograph_open5();
        auto g_h8 = make_cograph_h8_depth4();
        auto g_h7 = make_cograph_h7_depth4();
        auto g_c4k1 = make_cograph_c4_k1_k2();
        auto g_p3p3 = make_cograph_p3_p3_k1();

        for (int rep = 0; rep < 20; ++rep) {
            bool all02 = (rep < 10);
            {
                auto R = gen_random_intervals(6, 5, 4, true, all02, rng);
                auto e4 = graph_edges_from_adj(g_open4);
                check_eq("[UNIT] Open4-BigInt", solve_p3_k1_join<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<BigIntSR>(6, e4, R));
                check_eq("[UNIT] Open4-Trop", solve_p3_k1_join<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<TropSR>(6, e4, R));
                check_eq("[UNIT] Open4-GenTrop", solve_cograph_cdq<TropSR>(g_open4, R), brute_graph_sr<TropSR>(6, e4, R));

                auto e5 = graph_edges_from_adj(g_open5);
                check_eq("[UNIT] Open5-BigInt", solve_p3_k1_join<BigIntSR>(R[4],R[1],R[2],R[0],R[5],R[3],true), brute_graph_sr<BigIntSR>(6, e5, R));
                check_eq("[UNIT] Open5-Trop", solve_p3_k1_join<TropSR>(R[4],R[1],R[2],R[0],R[5],R[3],true), brute_graph_sr<TropSR>(6, e5, R));
                check_eq("[UNIT] Open5-GenTrop", solve_cograph_cdq<TropSR>(g_open5, R), brute_graph_sr<TropSR>(6, e5, R));

                vector<pair<int,int>> e1={{0,1},{0,2},{1,3},{1,4},{2,3},{2,4},{3,5},{4,5}};
                check_eq("[UNIT] Open1-Trop", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<TropSR>(6, e1, R));
                e1.push_back({1,2});
                check_eq("[UNIT] Open2-Trop", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],true,false), brute_graph_sr<TropSR>(6, e1, R));
                e1.push_back({3,4});
                check_eq("[UNIT] Open3-Trop", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],true,true), brute_graph_sr<TropSR>(6, e1, R));

                // Bounded-weight RingSR sanity check on same [0,2) tie topology
                auto R_bnd = gen_random_intervals(6, 5, 4, false, all02, rng);
                check_eq("[UNIT] Open4-RingBnd", solve_p3_k1_join<RingSR>(R_bnd[0],R_bnd[1],R_bnd[2],R_bnd[3],R_bnd[4],R_bnd[5],false), brute_graph_sr<RingSR>(6, e4, R_bnd));
                check_eq("[UNIT] Open5-Nat", solve_p3_k1_join<NatBigSR>(R[4],R[1],R[2],R[0],R[5],R[3],true), brute_graph_sr<NatBigSR>(6, e5, R));
                check_eq("[UNIT] Open4-PCM", solve_p3_k1_join<ProdCountMaxSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<ProdCountMaxSR>(6, e4, R));
            }
            {
                auto R7 = gen_random_intervals(7, 4, 4, true, all02, rng);
                check_eq("[UNIT] H7d4-Trop", solve_h7_depth4<TropSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<TropSR>(7, graph_edges_from_adj(g_h7), R7));
                check_eq("[UNIT] H7d4-BigInt", solve_h7_depth4<BigIntSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<BigIntSR>(7, graph_edges_from_adj(g_h7), R7));
                check_eq("[UNIT] C4K1K2-Trop", solve_c4_k1_k2_exact<TropSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<TropSR>(7, graph_edges_from_adj(g_c4k1), R7));
                check_eq("[UNIT] P3P3K1-Trop", solve_p3_p3_k1_exact<TropSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<TropSR>(7, graph_edges_from_adj(g_p3p3), R7));
                auto R8 = gen_random_intervals(8, 3, 4, true, all02, rng);
                check_eq("[UNIT] H8d4-Trop", solve_h8_depth4<TropSR>(R8[0],R8[1],R8[2],R8[3],R8[4],R8[5],R8[6],R8[7]), brute_graph_sr<TropSR>(8, graph_edges_from_adj(g_h8), R8));
            }
        }
        cout << "[UNIT-TIE-NEG] Identical [0,2) + -2e17 BigInt/Trop/Nat/PCM: fails=0/" << total_checks << "\n";
    }

    // ------------------------------------------------------------------------
    // [UNIT-ADVERSARIAL] Adversarial counterexamples, empty/skewed/INT32_MIN coords
    // ------------------------------------------------------------------------
    {
        int before = total_checks;
        // 1. Subcase 2B tie on Open #1: V=[0,2), B=[0,3), A=[1,5), U=[3,4), A2=[0,6), B2=[0,6)
        {
            vector<pair<int,int>> e1 = {{0,1},{0,2},{1,3},{1,4},{2,3},{2,4},{3,5},{4,5}};
            vector<vector<Iv>> R = {
                {Iv{3,4,0,-200000000000000000LL}, Iv{3,4,1,7}}, // U(0)
                {Iv{1,5,0,3}, Iv{1,5,1,-5}},                      // A1(1)
                {Iv{0,6,0,11}},                                   // A2(2)
                {Iv{0,3,0,13}, Iv{0,3,1,-2}},                     // B1(3)
                {Iv{0,6,0,17}},                                   // B2(4)
                {Iv{0,2,0,19}, Iv{0,2,1,23}}                      // V(5)
            };
            check_eq("Adv-2B-Big", solve_k33_minus_e_family<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<BigIntSR>(6, e1, R));
            check_eq("Adv-2B-Trop", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<TropSR>(6, e1, R));
            check_eq("Adv-2B-Nat", solve_k33_minus_e_family<NatBigSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<NatBigSR>(6, e1, R));
            check_eq("Adv-2B-PCM", solve_k33_minus_e_family<ProdCountMaxSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<ProdCountMaxSR>(6, e1, R));
        }
        // 2. Open #4 disjoint & overlapping U1, U2 (incl. [R2-A1]: U1=[0,2), U2=[1,3) & U1=U2=[0,2))
        {
            auto e4 = graph_edges_from_adj(make_cograph_open4());
            vector<vector<Iv>> R = {
                {Iv{0,5,0,3}, Iv{0,5,1,-4}}, // Z(0)
                {Iv{0,2,0,5}, Iv{0,2,1,2}},  // U1(1)
                {Iv{2,3,0,7}, Iv{2,3,1,-3}}, // U2(2)
                {Iv{0,5,0,11}},              // A(3)
                {Iv{0,5,0,13}},              // B(4)
                {Iv{0,5,0,17}}               // C(5)
            };
            check_eq("Adv-O4-Big", solve_p3_k1_join<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<BigIntSR>(6, e4, R));
            check_eq("Adv-O4-Trop", solve_p3_k1_join<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<TropSR>(6, e4, R));
            check_eq("Adv-O4-PCM", solve_p3_k1_join<ProdCountMaxSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<ProdCountMaxSR>(6, e4, R));

            vector<vector<Iv>> R_ov = {
                {Iv{0,4,0,1}}, {Iv{0,2,0,1}}, {Iv{1,3,0,1}}, {Iv{0,4,0,1}}, {Iv{0,4,0,1}}, {Iv{0,4,0,1}}
            };
            check_eq("Adv-R2-A1-Ov1", solve_p3_k1_join<BigIntSR>(R_ov[0],R_ov[1],R_ov[2],R_ov[3],R_ov[4],R_ov[5],false), BigIntSR::from_w(1));
            check_eq("Adv-R2-A1-Ov1B", brute_graph_sr<BigIntSR>(6, e4, R_ov), BigIntSR::from_w(1));
            R_ov[2] = {Iv{0,2,0,1}};
            check_eq("Adv-R2-A1-Tie1", solve_p3_k1_join<BigIntSR>(R_ov[0],R_ov[1],R_ov[2],R_ov[3],R_ov[4],R_ov[5],false), BigIntSR::from_w(1));
            check_eq("Adv-R2-A1-Tie1PCM", solve_p3_k1_join<ProdCountMaxSR>(R_ov[0],R_ov[1],R_ov[2],R_ov[3],R_ov[4],R_ov[5],false), brute_graph_sr<ProdCountMaxSR>(6, e4, R_ov));
        }
        // 2b. Adversarial [R2-A2] (s_{B1} == s_V in Case 2A) & Open #3 full tie count=64 & [R2-A3] (C4+K1)vK2 Z2
        {
            vector<pair<int,int>> e1 = {{0,1},{0,2},{1,3},{1,4},{2,3},{2,4},{3,5},{4,5}};
            vector<vector<Iv>> R2a = {
                {Iv{0,2,0,1}}, {Iv{0,5,0,1}}, {Iv{0,5,0,1}}, {Iv{2,4,0,1}}, {Iv{1,4,0,1}}, {Iv{2,5,0,1}}
            };
            check_eq("Adv-R2-A2-Big", solve_k33_minus_e_family<BigIntSR>(R2a[0],R2a[1],R2a[2],R2a[3],R2a[4],R2a[5],false,false), brute_graph_sr<BigIntSR>(6, e1, R2a));
            check_eq("Adv-R2-A2-Trop", solve_k33_minus_e_family<TropSR>(R2a[0],R2a[1],R2a[2],R2a[3],R2a[4],R2a[5],false,false), brute_graph_sr<TropSR>(6, e1, R2a));
            check_eq("Adv-R2-A2-PCM", solve_k33_minus_e_family<ProdCountMaxSR>(R2a[0],R2a[1],R2a[2],R2a[3],R2a[4],R2a[5],false,false), brute_graph_sr<ProdCountMaxSR>(6, e1, R2a));

            auto e3 = e1; e3.push_back({1,2}); e3.push_back({3,4});
            vector<vector<Iv>> Ro3 = {
                {Iv{0,2,0,1}, Iv{0,2,1,1}}, {Iv{0,2,0,1}, Iv{0,2,1,1}}, {Iv{0,2,0,1}, Iv{0,2,1,1}},
                {Iv{1,4,0,1}, Iv{1,4,1,1}}, {Iv{1,4,0,1}, Iv{1,4,1,1}}, {Iv{2,3,0,1}, Iv{2,3,1,1}}
            };
            check_eq("Adv-R2-O3-64", solve_k33_minus_e_family<BigIntSR>(Ro3[0],Ro3[1],Ro3[2],Ro3[3],Ro3[4],Ro3[5],true,true), BigIntSR::from_w(64));
            check_eq("Adv-R2-O3-64B", brute_graph_sr<BigIntSR>(6, e3, Ro3), BigIntSR::from_w(64));
            check_eq("Adv-R2-O3-PCM", solve_k33_minus_e_family<ProdCountMaxSR>(Ro3[0],Ro3[1],Ro3[2],Ro3[3],Ro3[4],Ro3[5],true,true), brute_graph_sr<ProdCountMaxSR>(6, e3, Ro3));

            auto e_c4k1 = graph_edges_from_adj(make_cograph_c4_k1_k2());
            vector<vector<Iv>> Rz2 = {
                {Iv{0,1,0,1}}, {Iv{0,8,0,1}}, {Iv{0,8,0,1}},
                {Iv{3,4,0,1}}, {Iv{5,6,0,1}}, {Iv{2,7,0,1}}, {Iv{2,7,0,1}}
            };
            check_eq("Adv-R2-A3-Z2", solve_c4_k1_k2_exact<BigIntSR>(Rz2[0],Rz2[1],Rz2[2],Rz2[3],Rz2[4],Rz2[5],Rz2[6]), BigIntSR::from_w(1));
            check_eq("Adv-R2-A3-Z2B", brute_graph_sr<BigIntSR>(7, e_c4k1, Rz2), BigIntSR::from_w(1));
            check_eq("Adv-R2-A3-Z2PCM", solve_c4_k1_k2_exact<ProdCountMaxSR>(Rz2[0],Rz2[1],Rz2[2],Rz2[3],Rz2[4],Rz2[5],Rz2[6]), brute_graph_sr<ProdCountMaxSR>(7, e_c4k1, Rz2));
        }
        // 3 & 4. C4 (p=C): true Case I V=[4,6), C=[0,2), A=[1,6), B=[1,7) AND Case II V=[4,6), C=[0,2), A=B=[1,7) & V=[0,4), C=[1,2), A=B=[3,5)
        {
            vector<pair<int,int>> ec4 = {{0,1},{0,2},{1,3},{2,3}};
            vector<pair<int,int>> ek4ed2 = {{0,1},{0,2},{1,2},{1,3},{2,3}};
            vector<vector<Iv>> R1_c1 = {
                {Iv{4,6,0,5}, Iv{0,2,1,9}}, {Iv{1,6,0,3}}, {Iv{1,7,0,7}}, {Iv{0,2,0,11}}
            };
            vector<vector<Iv>> R1_c2 = {
                {Iv{4,6,0,5}, Iv{0,2,1,9}}, {Iv{1,7,0,3}}, {Iv{1,7,0,7}}, {Iv{0,2,0,11}}
            };
            vector<vector<Iv>> R2 = {
                {Iv{0,4,0,5}, Iv{2,5,1,9}}, {Iv{3,5,0,3}}, {Iv{3,5,0,7}}, {Iv{1,2,0,11}}
            };
            for (const auto* Rp : {&R1_c1, &R1_c2, &R2}) {
                const auto& Rx = *Rp;
                check_eq("Adv-C4-Big", c4_or_k4e_deg2_marginal<BigIntSR>(Rx[0],Rx[1],Rx[2],Rx[3],false), brute_marginal_v0_sr<BigIntSR>(4, ec4, Rx));
                check_eq("Adv-C4-Trop", c4_or_k4e_deg2_marginal<TropSR>(Rx[0],Rx[1],Rx[2],Rx[3],false), brute_marginal_v0_sr<TropSR>(4, ec4, Rx));
                check_eq("Adv-C4-PCM", c4_or_k4e_deg2_marginal<ProdCountMaxSR>(Rx[0],Rx[1],Rx[2],Rx[3],false), brute_marginal_v0_sr<ProdCountMaxSR>(4, ec4, Rx));
                check_eq("Adv-K4e-Big", c4_or_k4e_deg2_marginal<BigIntSR>(Rx[0],Rx[1],Rx[2],Rx[3],true), brute_marginal_v0_sr<BigIntSR>(4, ek4ed2, Rx));
            }
        }
        // 5. Empty relation + 1-vs-35 skewed relation sizes + INT32_MIN/INT32_MAX extreme coords
        {
            auto g_open4 = make_cograph_open4();
            auto e4 = graph_edges_from_adj(g_open4);
            for (int empty_v = 0; empty_v < 6; ++empty_v) {
                auto R = gen_random_intervals(6, 2, 4, true, false, rng);
                R[empty_v].clear();
                check_eq("Adv-Empty-O4-Big", solve_p3_k1_join<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<BigIntSR>(6, e4, R));
                check_eq("Adv-Empty-O4-CDQ", solve_cograph_cdq<TropSR>(g_open4, R), brute_graph_sr<TropSR>(6, e4, R));
            }
            // Empty in C4 marginal
            {
                auto R = gen_random_intervals(4, 3, 5, true, false, rng);
                R[2].clear();
                check_eq("Adv-Empty-C4", c4_or_k4e_deg2_marginal<BigIntSR>(R[0],R[1],R[2],R[3],false), brute_marginal_v0_sr<BigIntSR>(4, {{0,1},{0,2},{1,3},{2,3}}, R));
            }
            // Skewed 1 vs 35
            {
                vector<vector<Iv>> R(4);
                R[0] = {Iv{2, 8, 0, -200000000000000000LL}};
                for (int j = 0; j < 35; ++j) {
                    int s = (j * 3) % 10, e = s + 1 + (j % 5);
                    R[1].push_back(Iv{s, e, j, (j % 3 == 0) ? -200000000000000000LL : (j - 10)});
                    R[2].push_back(Iv{s, e + 1, j, j + 1});
                    R[3].push_back(Iv{max(0, s - 1), e + 2, j, (j & 1) ? -5 : 7});
                }
                check_eq("Adv-Skew1-Big", c4_or_k4e_deg2_marginal<BigIntSR>(R[0],R[1],R[2],R[3],false), brute_marginal_v0_sr<BigIntSR>(4, {{0,1},{0,2},{1,3},{2,3}}, R));
                check_eq("Adv-Skew1-PCM", c4_or_k4e_deg2_marginal<ProdCountMaxSR>(R[0],R[1],R[2],R[3],false), brute_marginal_v0_sr<ProdCountMaxSR>(4, {{0,1},{0,2},{1,3},{2,3}}, R));
                vector<vector<Iv>> R_swapped = {R[1], R[0], R[2], R[3]};
                check_eq("Adv-Skew2-PCM", c4_or_k4e_deg2_marginal<ProdCountMaxSR>(R_swapped[0],R_swapped[1],R_swapped[2],R_swapped[3],false), brute_marginal_v0_sr<ProdCountMaxSR>(4, {{0,1},{0,2},{1,3},{2,3}}, R_swapped));
            }
            // Extreme INT32_MIN+1 and INT32_MAX coordinates triggering negation sweeps
            {
                vector<vector<Iv>> R4(4);
                int base_lo = INT_MIN + 1, base_hi = INT_MAX - 10;
                R4[0] = {Iv{base_lo, base_lo + 6, 0, -200000000000000000LL}, Iv{base_hi, INT_MAX, 1, 13}};
                R4[1] = {Iv{base_lo + 1, base_lo + 8, 0, 5}, Iv{base_hi - 5, INT_MAX, 1, -7}};
                R4[2] = {Iv{base_lo + 1, base_lo + 9, 0, 3}, Iv{base_hi - 3, INT_MAX, 1, 11}};
                R4[3] = {Iv{base_lo + 2, base_lo + 4, 0, 17}, Iv{base_hi - 1, base_hi + 2, 1, -19}};
                check_eq("Adv-INTMIN-C4-Big", c4_or_k4e_deg2_marginal<BigIntSR>(R4[0],R4[1],R4[2],R4[3],false), brute_marginal_v0_sr<BigIntSR>(4, {{0,1},{0,2},{1,3},{2,3}}, R4));
                check_eq("Adv-INTMIN-C4-Trop", c4_or_k4e_deg2_marginal<TropSR>(R4[0],R4[1],R4[2],R4[3],false), brute_marginal_v0_sr<TropSR>(4, {{0,1},{0,2},{1,3},{2,3}}, R4));

                vector<vector<Iv>> R6(6);
                for (int v = 0; v < 6; ++v) {
                    R6[v] = {Iv{base_lo + v, base_lo + v + 7, 0, -200000000000000000LL},
                             Iv{base_hi - 8 + v, INT_MAX, 1, (int64_t)(v + 2)}};
                }
                auto e4 = graph_edges_from_adj(g_open4);
                check_eq("Adv-INTMIN-O4-Big", solve_p3_k1_join<BigIntSR>(R6[0],R6[1],R6[2],R6[3],R6[4],R6[5],false), brute_graph_sr<BigIntSR>(6, e4, R6));
                check_eq("Adv-INTMIN-CDQ-Big", solve_cograph_cdq<BigIntSR>(g_open4, R6), brute_graph_sr<BigIntSR>(6, e4, R6));
            }
            // RingSR INT128_MIN formatting non-UB check
            {
                __int128 mn = (__int128)((unsigned __int128)1 << 127);
                string s = val_to_str<RingSR>(mn);
                check_eq("Adv-INT128MIN-str", s, string("-170141183460469231731687303715884105728"));
            }
        }
        // 6. Theorem 4B (#1) p=Z, w*=C (Subcase Z2) nonzero star-clique witnesses on H8^{d4} and H7^{d4}
        {
            auto e_h8 = graph_edges_from_adj(make_cograph_h8_depth4());
            auto e_h7 = graph_edges_from_adj(make_cograph_h7_depth4());
            // Exact witness: Z=[0,2), U1=U2=[0,9), C=[4,8), A1=A2=B1=B2=[1,6) -> M=(s_C=4, r_C=3), w*=C (Z2)
            vector<vector<Iv>> R8_z2 = {
                {Iv{0,2,0,3}},  // Z
                {Iv{0,9,0,5}},  // U1
                {Iv{0,9,0,-7}}, // U2
                {Iv{4,8,0,11}}, // C
                {Iv{1,6,0,13}}, // A1
                {Iv{1,6,0,17}}, // A2
                {Iv{1,6,0,19}}, // B1
                {Iv{1,6,0,23}}  // B2
            };
            BigInt exp_h8_big = brute_graph_sr<BigIntSR>(8, e_h8, R8_z2);
            if (exp_h8_big == BigIntSR::zero()) die("H8 Z2 witness must be nonzero");
            check_eq("Adv-H8-Z2-Big", solve_h8_depth4<BigIntSR>(R8_z2[0],R8_z2[1],R8_z2[2],R8_z2[3],R8_z2[4],R8_z2[5],R8_z2[6],R8_z2[7]), exp_h8_big);
            check_eq("Adv-H8-Z2-Trop", solve_h8_depth4<TropSR>(R8_z2[0],R8_z2[1],R8_z2[2],R8_z2[3],R8_z2[4],R8_z2[5],R8_z2[6],R8_z2[7]), brute_graph_sr<TropSR>(8, e_h8, R8_z2));
            check_eq("Adv-H8-Z2-Nat", solve_h8_depth4<NatBigSR>(R8_z2[0],R8_z2[1],R8_z2[2],R8_z2[3],R8_z2[4],R8_z2[5],R8_z2[6],R8_z2[7]), brute_graph_sr<NatBigSR>(8, e_h8, R8_z2));
            check_eq("Adv-H8-Z2-PCM", solve_h8_depth4<ProdCountMaxSR>(R8_z2[0],R8_z2[1],R8_z2[2],R8_z2[3],R8_z2[4],R8_z2[5],R8_z2[6],R8_z2[7]), brute_graph_sr<ProdCountMaxSR>(8, e_h8, R8_z2));
            check_eq("Adv-H8-Z2-CDQ", solve_cograph_cdq<BigIntSR>(make_cograph_h8_depth4(), R8_z2), exp_h8_big);

            vector<vector<Iv>> R7_z2(R8_z2.begin(), R8_z2.begin() + 7);
            BigInt exp_h7_big = brute_graph_sr<BigIntSR>(7, e_h7, R7_z2);
            if (exp_h7_big == BigIntSR::zero()) die("H7 Z2 witness must be nonzero");
            check_eq("Adv-H7-Z2-Big", solve_h7_depth4<BigIntSR>(R7_z2[0],R7_z2[1],R7_z2[2],R7_z2[3],R7_z2[4],R7_z2[5],R7_z2[6]), exp_h7_big);
            check_eq("Adv-H7-Z2-Trop", solve_h7_depth4<TropSR>(R7_z2[0],R7_z2[1],R7_z2[2],R7_z2[3],R7_z2[4],R7_z2[5],R7_z2[6]), brute_graph_sr<TropSR>(7, e_h7, R7_z2));
            check_eq("Adv-H7-Z2-Nat", solve_h7_depth4<NatBigSR>(R7_z2[0],R7_z2[1],R7_z2[2],R7_z2[3],R7_z2[4],R7_z2[5],R7_z2[6]), brute_graph_sr<NatBigSR>(7, e_h7, R7_z2));
            check_eq("Adv-H7-Z2-PCM", solve_h7_depth4<ProdCountMaxSR>(R7_z2[0],R7_z2[1],R7_z2[2],R7_z2[3],R7_z2[4],R7_z2[5],R7_z2[6]), brute_graph_sr<ProdCountMaxSR>(7, e_h7, R7_z2));
            check_eq("Adv-H7-Z2-CDQ", solve_cograph_cdq<BigIntSR>(make_cograph_h7_depth4(), R7_z2), exp_h7_big);

            // Multi-interval + extreme -2e17 tie witness around w*=C
            vector<vector<Iv>> R8_z2_ext = {
                {Iv{0,2,0,-200000000000000000LL}, Iv{0,2,1,5}},
                {Iv{0,9,0,3}, Iv{0,10,1,-200000000000000000LL}},
                {Iv{0,9,0,7}, Iv{1,10,1,2}},
                {Iv{4,8,0,11}, Iv{5,7,1,-200000000000000000LL}},
                {Iv{1,6,0,13}, Iv{2,7,1,-3}},
                {Iv{1,6,0,17}, Iv{2,7,1,4}},
                {Iv{1,6,0,19}, Iv{2,7,1,-5}},
                {Iv{1,6,0,23}, Iv{2,7,1,6}}
            };
            check_eq("Adv-H8-Z2Ext-Big", solve_h8_depth4<BigIntSR>(R8_z2_ext[0],R8_z2_ext[1],R8_z2_ext[2],R8_z2_ext[3],R8_z2_ext[4],R8_z2_ext[5],R8_z2_ext[6],R8_z2_ext[7]), brute_graph_sr<BigIntSR>(8, e_h8, R8_z2_ext));
            check_eq("Adv-H8-Z2Ext-PCM", solve_h8_depth4<ProdCountMaxSR>(R8_z2_ext[0],R8_z2_ext[1],R8_z2_ext[2],R8_z2_ext[3],R8_z2_ext[4],R8_z2_ext[5],R8_z2_ext[6],R8_z2_ext[7]), brute_graph_sr<ProdCountMaxSR>(8, e_h8, R8_z2_ext));
            vector<vector<Iv>> R7_z2_ext(R8_z2_ext.begin(), R8_z2_ext.begin() + 7);
            check_eq("Adv-H7-Z2Ext-Big", solve_h7_depth4<BigIntSR>(R7_z2_ext[0],R7_z2_ext[1],R7_z2_ext[2],R7_z2_ext[3],R7_z2_ext[4],R7_z2_ext[5],R7_z2_ext[6]), brute_graph_sr<BigIntSR>(7, e_h7, R7_z2_ext));
            check_eq("Adv-H7-Z2Ext-PCM", solve_h7_depth4<ProdCountMaxSR>(R7_z2_ext[0],R7_z2_ext[1],R7_z2_ext[2],R7_z2_ext[3],R7_z2_ext[4],R7_z2_ext[5],R7_z2_ext[6]), brute_graph_sr<ProdCountMaxSR>(7, e_h7, R7_z2_ext));
        }
        // 7. C4K1CleanSeg<SR>::merge (#2) at (u_L, y_L)=(0,0) identity boundary: no duplicate R.zop
        {
            auto check_merge_no_dup = [&](auto sr_tag) {
                using SR = decltype(sr_tag);
                using Node = C4K1CleanNode<SR>;
                Node L_id; // L_id.pre[0][0] == SR::one(), all other states == SR::zero()
                Node R;
                R.zop[3][3] = SR::from_w(17);
                R.zop[1][2] = SR::from_w(5);
                Node m1 = C4K1CleanSeg<SR>::merge(L_id, R);
                check_eq("C4K1-MergeId-L-33", m1.zop[3][3], R.zop[3][3]);
                check_eq("C4K1-MergeId-L-12", m1.zop[1][2], R.zop[1][2]);
                Node m2 = C4K1CleanSeg<SR>::merge(R, L_id);
                check_eq("C4K1-MergeId-R-33", m2.zop[3][3], R.zop[3][3]);

                Node L_u1;
                L_u1.pre[1][0] = SR::from_w(3);
                Node R_part;
                R_part.zop[2][3] = SR::from_w(11);
                R_part.zop[3][3] = SR::from_w(19);
                Node m3 = C4K1CleanSeg<SR>::merge(L_u1, R_part);
                auto exp_m3 = SR::add(SR::mul(SR::from_w(3), SR::from_w(11)), SR::from_w(19));
                check_eq("C4K1-MergeSplit-00-33", m3.zop[3][3], exp_m3);
            };
            check_merge_no_dup(BigIntSR{});
            check_merge_no_dup(TropSR{});
            check_merge_no_dup(NatBigSR{});
            check_merge_no_dup(ProdCountMaxSR{});

            // End-to-end (C4+K1)vK2 Z2 witness with disjoint early keys padding left half (u_L=0, y_L=0)
            auto e_c4k1 = graph_edges_from_adj(make_cograph_c4_k1_k2());
            vector<vector<Iv>> Rz2_pad(7);
            for (int i = 0; i < 8; ++i) {
                Rz2_pad[0].push_back(Iv{-100 + 2 * i, -99 + 2 * i, i, 7}); // disjoint dummy Z in left half
                Rz2_pad[3].push_back(Iv{-50 + 2 * i, -49 + 2 * i, i, 11}); // disjoint dummy A1(O) in left half
            }
            Rz2_pad[0].push_back(Iv{10, 12, 99, 3});  // Z
            Rz2_pad[1].push_back(Iv{0, 50, 0, 5});    // U1
            Rz2_pad[2].push_back(Iv{0, 50, 0, -7});   // U2
            Rz2_pad[3].push_back(Iv{14, 16, 99, 11}); // O (A1)
            Rz2_pad[4].push_back(Iv{18, 22, 0, 13});  // P (A2)
            Rz2_pad[5].push_back(Iv{13, 25, 0, 17});  // Y1 (B1)
            Rz2_pad[6].push_back(Iv{13, 25, 0, 19});  // Y2 (B2)
            BigInt exp_z2p = brute_graph_sr<BigIntSR>(7, e_c4k1, Rz2_pad);
            if (exp_z2p == BigIntSR::zero()) die("C4K1 pad Z2 witness must be nonzero");
            check_eq("Adv-C4K1-Merge00-Big", solve_c4_k1_k2_exact<BigIntSR>(Rz2_pad[0],Rz2_pad[1],Rz2_pad[2],Rz2_pad[3],Rz2_pad[4],Rz2_pad[5],Rz2_pad[6]), exp_z2p);
            check_eq("Adv-C4K1-Merge00-Trop", solve_c4_k1_k2_exact<TropSR>(Rz2_pad[0],Rz2_pad[1],Rz2_pad[2],Rz2_pad[3],Rz2_pad[4],Rz2_pad[5],Rz2_pad[6]), brute_graph_sr<TropSR>(7, e_c4k1, Rz2_pad));
            check_eq("Adv-C4K1-Merge00-Nat", solve_c4_k1_k2_exact<NatBigSR>(Rz2_pad[0],Rz2_pad[1],Rz2_pad[2],Rz2_pad[3],Rz2_pad[4],Rz2_pad[5],Rz2_pad[6]), brute_graph_sr<NatBigSR>(7, e_c4k1, Rz2_pad));
            check_eq("Adv-C4K1-Merge00-PCM", solve_c4_k1_k2_exact<ProdCountMaxSR>(Rz2_pad[0],Rz2_pad[1],Rz2_pad[2],Rz2_pad[3],Rz2_pad[4],Rz2_pad[5],Rz2_pad[6]), brute_graph_sr<ProdCountMaxSR>(7, e_c4k1, Rz2_pad));
        }
        cout << "[UNIT-ADVERSARIAL] Adversarial counterexamples + empty/skewed/INT32_MIN: fails=0/" << (total_checks - before) << "\n";
    }

    // ------------------------------------------------------------------------
    // [V3-OPEN1..5] Open #1..#5 O(N log N): BigIntSR (-2e17) + TropSR + bounded RingSR + PCM
    // ------------------------------------------------------------------------
    {
        auto g_open4 = make_cograph_open4();
        auto g_open5 = make_cograph_open5();
        auto e4 = graph_edges_from_adj(g_open4);
        auto e5 = graph_edges_from_adj(g_open5);
        vector<pair<int,int>> e1 = {{0,1},{0,2},{1,3},{1,4},{2,3},{2,4},{3,5},{4,5}};
        auto e2 = e1; e2.push_back({1,2});
        auto e3 = e2; e3.push_back({3,4});

        int before = total_checks;
        for (int t = 0; t < 250; ++t) {
            int n = 4 + (t % 4);
            int mx = 4 + (t % 7);
            bool ext = (t % 5 == 0);
            auto R = gen_random_intervals(6, n, mx, ext, false, rng);
            check_eq("O4-B", solve_p3_k1_join<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<BigIntSR>(6, e4, R));
            check_eq("O4-T", solve_p3_k1_join<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<TropSR>(6, e4, R));
            check_eq("O5-B", solve_p3_k1_join<BigIntSR>(R[4],R[1],R[2],R[0],R[5],R[3],true), brute_graph_sr<BigIntSR>(6, e5, R));
            check_eq("O5-T", solve_p3_k1_join<TropSR>(R[4],R[1],R[2],R[0],R[5],R[3],true), brute_graph_sr<TropSR>(6, e5, R));
            check_eq("O1-B", solve_k33_minus_e_family<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<BigIntSR>(6, e1, R));
            check_eq("O1-T", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<TropSR>(6, e1, R));
            check_eq("O2-B", solve_k33_minus_e_family<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],true,false), brute_graph_sr<BigIntSR>(6, e2, R));
            check_eq("O2-T", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],true,false), brute_graph_sr<TropSR>(6, e2, R));
            check_eq("O3-B", solve_k33_minus_e_family<BigIntSR>(R[0],R[1],R[2],R[3],R[4],R[5],true,true), brute_graph_sr<BigIntSR>(6, e3, R));
            check_eq("O3-T", solve_k33_minus_e_family<TropSR>(R[0],R[1],R[2],R[3],R[4],R[5],true,true), brute_graph_sr<TropSR>(6, e3, R));
            if (t < 30) {
                check_eq("O4-Nat", solve_p3_k1_join<NatBigSR>(R[0],R[1],R[2],R[3],R[4],R[5],false), brute_graph_sr<NatBigSR>(6, e4, R));
                check_eq("O1-PCM", solve_k33_minus_e_family<ProdCountMaxSR>(R[0],R[1],R[2],R[3],R[4],R[5],false,false), brute_graph_sr<ProdCountMaxSR>(6, e1, R));
                auto Rb = gen_random_intervals(6, n, mx, false, false, rng);
                check_eq("O5-RingBnd", solve_p3_k1_join<RingSR>(Rb[4],Rb[1],Rb[2],Rb[0],Rb[5],Rb[3],true), brute_graph_sr<RingSR>(6, e5, Rb));
            }
        }
        cout << "[V3-OPEN1..5] Open #1..#5 O(N log N) BigInt+Trop+Nat+PCM: fails=0/" << (total_checks - before) << "\n";
    }

    // ------------------------------------------------------------------------
    // [V3-MARG1..4] Cut-Vertex Marginalization (K3, K4, K5, C4, K4-e deg2/deg3)
    // ------------------------------------------------------------------------
    {
        int before = total_checks;
        vector<pair<int,int>> ek3 = {{0,1},{0,2},{1,2}};
        vector<pair<int,int>> ek4 = {{0,1},{0,2},{0,3},{1,2},{1,3},{2,3}};
        vector<pair<int,int>> ek5 = {{0,1},{0,2},{0,3},{0,4},{1,2},{1,3},{1,4},{2,3},{2,4},{3,4}};
        vector<pair<int,int>> ec4 = {{0,1},{0,2},{1,3},{2,3}};
        vector<pair<int,int>> ek4e_d2 = {{0,1},{0,2},{1,2},{1,3},{2,3}};
        vector<pair<int,int>> ek4e_d3 = {{0,1},{0,2},{0,3},{1,3},{2,3}};
        for (int t = 0; t < 150; ++t) {
            auto R = gen_random_intervals(4, 5, 6, (t % 4 == 0), (t < 5), rng);
            check_eq("K3-B", k3_marginal<BigIntSR>(R[0],R[1],R[2]), brute_marginal_v0_sr<BigIntSR>(3, ek3, R));
            check_eq("K3-T", k3_marginal<TropSR>(R[0],R[1],R[2]), brute_marginal_v0_sr<TropSR>(3, ek3, R));
            check_eq("K4-B", k4_marginal<BigIntSR>(R[0],R[1],R[2],R[3]), brute_marginal_v0_sr<BigIntSR>(4, ek4, R));
            check_eq("K4-T", k4_marginal<TropSR>(R[0],R[1],R[2],R[3]), brute_marginal_v0_sr<TropSR>(4, ek4, R));
            check_eq("C4-B", c4_or_k4e_deg2_marginal<BigIntSR>(R[0],R[1],R[2],R[3],false), brute_marginal_v0_sr<BigIntSR>(4, ec4, R));
            check_eq("C4-T", c4_or_k4e_deg2_marginal<TropSR>(R[0],R[1],R[2],R[3],false), brute_marginal_v0_sr<TropSR>(4, ec4, R));
            check_eq("K4ed2-B", c4_or_k4e_deg2_marginal<BigIntSR>(R[0],R[1],R[2],R[3],true), brute_marginal_v0_sr<BigIntSR>(4, ek4e_d2, R));
            check_eq("K4ed2-T", c4_or_k4e_deg2_marginal<TropSR>(R[0],R[1],R[2],R[3],true), brute_marginal_v0_sr<TropSR>(4, ek4e_d2, R));
            check_eq("K4ed3-B", k4e_deg3_marginal_exact<BigIntSR>(R[0],R[1],R[2],R[3]), brute_marginal_v0_sr<BigIntSR>(4, ek4e_d3, R));
            check_eq("K4ed3-T", k4e_deg3_marginal_exact<TropSR>(R[0],R[1],R[2],R[3]), brute_marginal_v0_sr<TropSR>(4, ek4e_d3, R));
            if (t < 40) {
                auto R5 = gen_random_intervals(5, 4, 6, (t % 3 == 0), (t < 3), rng);
                check_eq("K5-B", k5_marginal<BigIntSR>(R5[0],R5[1],R5[2],R5[3],R5[4]), brute_marginal_v0_sr<BigIntSR>(5, ek5, R5));
                check_eq("K5-T", k5_marginal<TropSR>(R5[0],R5[1],R5[2],R5[3],R5[4]), brute_marginal_v0_sr<TropSR>(5, ek5, R5));
                check_eq("C4-PCM", c4_or_k4e_deg2_marginal<ProdCountMaxSR>(R[0],R[1],R[2],R[3],false), brute_marginal_v0_sr<ProdCountMaxSR>(4, ec4, R));
                check_eq("K4ed3-Nat", k4e_deg3_marginal_exact<NatBigSR>(R[0],R[1],R[2],R[3]), brute_marginal_v0_sr<NatBigSR>(4, ek4e_d3, R));
            }
        }
        cout << "[V3-MARG1..4] Cut-vertex marginalizers (K3..K5, C4, K4-e): fails=0/" << (total_checks - before) << "\n";

        int before_bct = total_checks;
        // 6-vertex composite block-cut trees sharing cut vertex 0 + 10-vertex 4-block tree
        vector<pair<int,int>> bct_c4_k3 = {{0,1},{0,2},{1,3},{2,3},{0,4},{0,5},{4,5}};
        vector<pair<int,int>> bct_d2_k3 = {{0,1},{0,2},{1,2},{1,3},{2,3},{0,4},{0,5},{4,5}};
        vector<pair<int,int>> bct_d3_k3 = {{0,1},{0,2},{0,3},{1,3},{2,3},{0,4},{0,5},{4,5}};
        vector<pair<int,int>> bct_k4_k3 = {{0,1},{0,2},{0,3},{1,2},{1,3},{2,3},{0,4},{0,5},{4,5}};
        vector<pair<int,int>> bct_10v = {
            {0,1},{0,2},{1,3},{2,3},
            {0,4},{0,5},{0,6},{4,6},{5,6},
            {0,7},{0,8},{7,8},
            {0,9}
        };
        for (int t = 0; t < 100; ++t) {
            auto R6 = gen_random_intervals(6, 4, 6, (t % 4 == 0), false, rng);
            auto m_k3_b = k3_marginal<BigIntSR>(R6[0],R6[4],R6[5]);
            auto m_k3_t = k3_marginal<TropSR>(R6[0],R6[4],R6[5]);
            check_eq("BCT1-B", solve_bct_two_blocks_exact<BigIntSR>(R6[0], c4_or_k4e_deg2_marginal<BigIntSR>(R6[0],R6[1],R6[2],R6[3],false), m_k3_b), brute_graph_sr<BigIntSR>(6, bct_c4_k3, R6));
            check_eq("BCT1-T", solve_bct_two_blocks_exact<TropSR>(R6[0], c4_or_k4e_deg2_marginal<TropSR>(R6[0],R6[1],R6[2],R6[3],false), m_k3_t), brute_graph_sr<TropSR>(6, bct_c4_k3, R6));
            check_eq("BCT2-B", solve_bct_two_blocks_exact<BigIntSR>(R6[0], c4_or_k4e_deg2_marginal<BigIntSR>(R6[0],R6[1],R6[2],R6[3],true), m_k3_b), brute_graph_sr<BigIntSR>(6, bct_d2_k3, R6));
            check_eq("BCT2-T", solve_bct_two_blocks_exact<TropSR>(R6[0], c4_or_k4e_deg2_marginal<TropSR>(R6[0],R6[1],R6[2],R6[3],true), m_k3_t), brute_graph_sr<TropSR>(6, bct_d2_k3, R6));
            check_eq("BCT3-B", solve_bct_two_blocks_exact<BigIntSR>(R6[0], k4e_deg3_marginal_exact<BigIntSR>(R6[0],R6[1],R6[2],R6[3]), m_k3_b), brute_graph_sr<BigIntSR>(6, bct_d3_k3, R6));
            check_eq("BCT3-T", solve_bct_two_blocks_exact<TropSR>(R6[0], k4e_deg3_marginal_exact<TropSR>(R6[0],R6[1],R6[2],R6[3]), m_k3_t), brute_graph_sr<TropSR>(6, bct_d3_k3, R6));
            check_eq("BCT4-B", solve_bct_two_blocks_exact<BigIntSR>(R6[0], k4_marginal<BigIntSR>(R6[0],R6[1],R6[2],R6[3]), m_k3_b), brute_graph_sr<BigIntSR>(6, bct_k4_k3, R6));
            check_eq("BCT4-T", solve_bct_two_blocks_exact<TropSR>(R6[0], k4_marginal<TropSR>(R6[0],R6[1],R6[2],R6[3]), m_k3_t), brute_graph_sr<TropSR>(6, bct_k4_k3, R6));

            if (t < 25) {
                auto R10 = gen_random_intervals(10, 3, 5, (t % 3 == 0), false, rng);
                check_eq("BCT10-B", solve_10vtx_4block_tree<BigIntSR>(R10), brute_graph_sr<BigIntSR>(10, bct_10v, R10));
                check_eq("BCT10-T", solve_10vtx_4block_tree<TropSR>(R10), brute_graph_sr<TropSR>(10, bct_10v, R10));
                check_eq("BCT10-Nat", solve_10vtx_4block_tree<NatBigSR>(R10), brute_graph_sr<NatBigSR>(10, bct_10v, R10));
                check_eq("BCT10-PCM", solve_10vtx_4block_tree<ProdCountMaxSR>(R10), brute_graph_sr<ProdCountMaxSR>(10, bct_10v, R10));
            }
        }
        cout << "[V3-BCT1..4] Block-cut tree composites (incl 10v 4-block): fails=0/" << (total_checks - before_bct) << "\n";
    }

    // ------------------------------------------------------------------------
    // [V3-BCT-MULTIHOP-CIRCUIT] Multi-hop depth-3 path BCT & Theorem 3A CircuitSR
    // ------------------------------------------------------------------------
    {
        int before = total_checks;
        // Depth-3 chain BCT (9 vertices): R[8]-R[7]-R[2]-C4(0,1,2,3)-R[0]-K4e_deg3(0,4,5,6)
        vector<pair<int,int>> e_multihop = {
            {7,8}, {2,7}, {0,1},{0,3},{1,2},{3,2}, {0,4},{0,5},{0,6},{4,6},{5,6}
        };
        // Non-{K2,Kr,C4,K4e} 5-vtx easy blocks + K2: K_{2,3} + K_2 and W_4 + K_2
        auto g_k23 = CotreeGraph::from_edges(5, {{0,2},{0,3},{0,4},{1,2},{1,3},{1,4}});
        auto g_w4  = CotreeGraph::from_edges(5, {{0,1},{1,2},{2,3},{3,0},{4,0},{4,1},{4,2},{4,3}});
        auto e_k23_k2 = graph_edges_from_adj(g_k23); e_k23_k2.push_back({0, 5});
        auto e_w4_k2  = graph_edges_from_adj(g_w4);  e_w4_k2.push_back({0, 5});

        for (int t = 0; t < 40; ++t) {
            auto R9 = gen_random_intervals(9, 3, 5, (t % 3 == 0), (t < 3), rng);
            check_eq("MHOP-Big", solve_multihop_bct_4depth<BigIntSR>(R9), brute_graph_sr<BigIntSR>(9, e_multihop, R9));
            check_eq("MHOP-Trop", solve_multihop_bct_4depth<TropSR>(R9), brute_graph_sr<TropSR>(9, e_multihop, R9));
            check_eq("MHOP-Nat", solve_multihop_bct_4depth<NatBigSR>(R9), brute_graph_sr<NatBigSR>(9, e_multihop, R9));
            check_eq("MHOP-PCM", solve_multihop_bct_4depth<ProdCountMaxSR>(R9), brute_graph_sr<ProdCountMaxSR>(9, e_multihop, R9));

            auto R6 = gen_random_intervals(6, 4, 5, (t % 3 == 0), (t < 3), rng);
            check_eq("CIRC-K23K2-Big", solve_circuit_bct_block_plus_k2<BigIntSR>(g_k23, R6), brute_graph_sr<BigIntSR>(6, e_k23_k2, R6));
            check_eq("CIRC-K23K2-Trop", solve_circuit_bct_block_plus_k2<TropSR>(g_k23, R6), brute_graph_sr<TropSR>(6, e_k23_k2, R6));
            check_eq("CIRC-K23K2-Nat", solve_circuit_bct_block_plus_k2<NatBigSR>(g_k23, R6), brute_graph_sr<NatBigSR>(6, e_k23_k2, R6));
            check_eq("CIRC-K23K2-PCM", solve_circuit_bct_block_plus_k2<ProdCountMaxSR>(g_k23, R6), brute_graph_sr<ProdCountMaxSR>(6, e_k23_k2, R6));

            size_t gates_nz = 0;
            check_eq("CIRC-W4K2-Big", solve_circuit_bct_block_plus_k2<BigIntSR>(g_w4, R6, &gates_nz), brute_graph_sr<BigIntSR>(6, e_w4_k2, R6));
            check_eq("CIRC-W4K2-Trop", solve_circuit_bct_block_plus_k2<TropSR>(g_w4, R6), brute_graph_sr<TropSR>(6, e_w4_k2, R6));
            check_eq("CIRC-W4K2-PCM", solve_circuit_bct_block_plus_k2<ProdCountMaxSR>(g_w4, R6), brute_graph_sr<ProdCountMaxSR>(6, e_w4_k2, R6));

            if (t == 0) {
                // Weight-independence check: zero weights must build IDENTICAL circuit gate count!
                auto R6_zero = R6;
                for (int v = 0; v < 6; ++v) for (auto& iv : R6_zero[v]) iv.w = 0;
                size_t gates_z = 0;
                check_eq("CIRC-W4K2-Zero", solve_circuit_bct_block_plus_k2<BigIntSR>(g_w4, R6_zero, &gates_z), brute_graph_sr<BigIntSR>(6, e_w4_k2, R6_zero));
                check_eq("CIRC-GateEq", gates_nz, gates_z);

                // Zero cut-vertex weight marginal check (Theorem 3A): w_cut=0 while child block weights are non-zero!
                auto R5_w0 = vector<vector<Iv>>(R6.begin(), R6.begin() + 5);
                for (auto& iv : R5_w0[0]) iv.w = 0;
                vector<vector<BigIntSR::Val>> wb0(5);
                vector<vector<NatBigSR::Val>> wn0(5);
                for (int v = 0; v < 5; ++v) {
                    wb0[v] = raw_w_sr<BigIntSR>(R5_w0[v]);
                    wn0[v] = raw_w_sr<NatBigSR>(R5_w0[v]);
                }
                auto e_w4 = graph_edges_from_adj(g_w4);
                auto e_k23 = graph_edges_from_adj(g_k23);
                check_eq("CIRC-W4-ZeroCut-Big",
                         marginal_via_circuit_w<BigIntSR>(R5_w0, 0, wb0, [&](const vector<vector<Iv>>& Rc){ return solve_cograph_cdq<CircuitSR>(g_w4, Rc); }),
                         brute_marginal_v0_sr<BigIntSR>(5, e_w4, R5_w0));
                check_eq("CIRC-K23-ZeroCut-Nat",
                         marginal_via_circuit_w<NatBigSR>(R5_w0, 0, wn0, [&](const vector<vector<Iv>>& Rc){ return solve_cograph_cdq<CircuitSR>(g_k23, Rc); }),
                         brute_marginal_v0_sr<NatBigSR>(5, e_k23, R5_w0));
            }
        }
        // Direct CircuitSR adjoint marginalizer check on Open #4 (O(N log N))
        {
            auto g_open4 = make_cograph_open4();
            auto e4 = graph_edges_from_adj(g_open4);
            for (int t = 0; t < 20; ++t) {
                auto R6 = gen_random_intervals(6, 4, 5, (t % 2 == 0), (t < 2), rng);
                vector<vector<BigIntSR::Val>> wb(6);
                vector<vector<ProdCountMaxSR::Val>> wp(6);
                for (int v = 0; v < 6; ++v) {
                    wb[v] = raw_w_sr<BigIntSR>(R6[v]);
                    wp[v] = raw_w_sr<ProdCountMaxSR>(R6[v]);
                }
                auto circ_o4 = [&](const vector<vector<Iv>>& Rc) {
                    return solve_p3_k1_join<CircuitSR>(Rc[0],Rc[1],Rc[2],Rc[3],Rc[4],Rc[5],false);
                };
                check_eq("CIRC-O4Marg-Big", marginal_via_circuit_w<BigIntSR>(R6, 0, wb, circ_o4), brute_marginal_v0_sr<BigIntSR>(6, e4, R6));
                check_eq("CIRC-O4Marg-PCM", marginal_via_circuit_w<ProdCountMaxSR>(R6, 0, wp, circ_o4), brute_marginal_v0_sr<ProdCountMaxSR>(6, e4, R6));
            }
        }
        cout << "[V3-BCT-MULTIHOP-CIRCUIT] Depth-3 chain BCT + Theorem 3A CircuitSR K_{2,3}+K2/W4+K2/Open4: fails=0/" << (total_checks - before) << "\n";
    }

    // ------------------------------------------------------------------------
    // [V3-COGR1..4] Canonical cotree edge-depth 5/5/4/4 O(N log N) cographs
    // ------------------------------------------------------------------------
    {
        int before = total_checks;
        auto g_h8 = make_cograph_h8_depth4(); auto e_h8 = graph_edges_from_adj(g_h8);
        auto g_h7 = make_cograph_h7_depth4(); auto e_h7 = graph_edges_from_adj(g_h7);
        auto g_c4k1 = make_cograph_c4_k1_k2(); auto e_c4k1 = graph_edges_from_adj(g_c4k1);
        auto g_p3p3 = make_cograph_p3_p3_k1(); auto e_p3p3 = graph_edges_from_adj(g_p3p3);

        for (int t = 0; t < 150; ++t) {
            auto R7 = gen_random_intervals(7, 4, 6, (t % 5 == 0), false, rng);
            check_eq("COGR2-B", solve_h7_depth4<BigIntSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<BigIntSR>(7, e_h7, R7));
            check_eq("COGR2-T", solve_h7_depth4<TropSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<TropSR>(7, e_h7, R7));
            check_eq("COGR3-B", solve_c4_k1_k2_exact<BigIntSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<BigIntSR>(7, e_c4k1, R7));
            check_eq("COGR3-T", solve_c4_k1_k2_exact<TropSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<TropSR>(7, e_c4k1, R7));
            check_eq("COGR4-B", solve_p3_p3_k1_exact<BigIntSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<BigIntSR>(7, e_p3p3, R7));
            check_eq("COGR4-T", solve_p3_p3_k1_exact<TropSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<TropSR>(7, e_p3p3, R7));

            auto R8 = gen_random_intervals(8, 3 + (t % 2), 6, (t % 5 == 0), false, rng);
            check_eq("COGR1-B", solve_h8_depth4<BigIntSR>(R8[0],R8[1],R8[2],R8[3],R8[4],R8[5],R8[6],R8[7]), brute_graph_sr<BigIntSR>(8, e_h8, R8));
            check_eq("COGR1-T", solve_h8_depth4<TropSR>(R8[0],R8[1],R8[2],R8[3],R8[4],R8[5],R8[6],R8[7]), brute_graph_sr<TropSR>(8, e_h8, R8));
            if (t < 20) {
                check_eq("COGR2-PCM", solve_h7_depth4<ProdCountMaxSR>(R7[0],R7[1],R7[2],R7[3],R7[4],R7[5],R7[6]), brute_graph_sr<ProdCountMaxSR>(7, e_h7, R7));
                check_eq("COGR1-Nat", solve_h8_depth4<NatBigSR>(R8[0],R8[1],R8[2],R8[3],R8[4],R8[5],R8[6],R8[7]), brute_graph_sr<NatBigSR>(8, e_h8, R8));
            }
        }
        cout << "[V3-COGR1..4] Canonical cotree edge-depth 5/5/4/4 O(N log N) cographs: fails=0/" << (total_checks - before) << "\n";
    }

    // ------------------------------------------------------------------------
    // [V3-GEN-COGR] Conditional / Fallback-Monitored Cograph CDQ Solver (k<=19)
    // ------------------------------------------------------------------------
    {
        int before = total_checks;
        vector<pair<string, CotreeGraph>> tiny_cographs = {
            {"K2", CotreeGraph::from_edges(2, {{0,1}})},
            {"P3", CotreeGraph::from_edges(3, {{0,1},{1,2}})},
            {"C4", CotreeGraph::from_edges(4, {{0,1},{1,2},{2,3},{3,0}})},
            {"K4e", CotreeGraph::from_edges(4, {{0,1},{0,2},{0,3},{1,3},{2,3}})},
            {"P3_K1_vee_K1", CotreeGraph::from_edges(5, {{0,1},{0,2},{0,3},{0,4},{1,2},{2,3}})},
            {"P3_vee_K2bar", CotreeGraph::from_edges(5, {{0,2},{0,3},{0,4},{1,2},{1,3},{1,4},{2,3},{3,4}})},
        };
        for (const auto& tc : tiny_cographs) {
            auto te = graph_edges_from_adj(tc.second);
            for (int n = 1; n <= 4; ++n) {
                for (int t = 0; t < 20; ++t) {
                    bool ext = (t % 5 == 0);
                    auto R = gen_random_intervals(tc.second.k, n, 5, ext, false, rng);
                    if (ext) check_eq(tc.first + "-B", solve_cograph_cdq<BigIntSR>(tc.second, R), brute_graph_sr<BigIntSR>(tc.second.k, te, R));
                    else check_eq(tc.first + "-R", solve_cograph_cdq<RingSR>(tc.second, R), brute_graph_sr<RingSR>(tc.second.k, te, R));
                    check_eq(tc.first + "-T", solve_cograph_cdq<TropSR>(tc.second, R), brute_graph_sr<TropSR>(tc.second.k, te, R));
                }
            }
        }
        struct NamedCograph { string name; CotreeGraph g; };
        vector<NamedCograph> cographs = {
            {"Open4_d3", make_cograph_open4()},
            {"Open5_d3", make_cograph_open5()},
            {"P3P3_K1_d3", make_cograph_p3_p3_k1()},
            {"C4K1_K2_d3", make_cograph_c4_k1_k2()},
            {"H7_depth4", make_cograph_h7_depth4()},
            {"H8_depth4", make_cograph_h8_depth4()},
            {"P3P3_K2_d3_8v", make_cograph_p3_p3_k2()},
            {"P3P3_K2bar_d3_8v", make_cograph_p3_p3_k2bar()},
            {"H8_depth5_8v", make_cograph_h8_depth5()},
            {"H7_depth7_7v", make_cograph_h7_depth7()},
        };
        for (const auto& nc : cographs) {
            auto edges = graph_edges_from_adj(nc.g);
            int reps = (nc.g.k <= 7) ? 60 : 35;
            for (int t = 0; t < reps; ++t) {
                int n = (nc.g.k <= 7) ? 4 : 3;
                bool ext = (t % 4 == 0);
                auto R = gen_random_intervals(nc.g.k, n, 6, ext, (t < 2), rng);
                if (ext) check_eq(nc.name + "-B", solve_cograph_cdq<BigIntSR>(nc.g, R), brute_graph_sr<BigIntSR>(nc.g.k, edges, R));
                else check_eq(nc.name + "-R", solve_cograph_cdq<RingSR>(nc.g, R), brute_graph_sr<RingSR>(nc.g.k, edges, R));
                check_eq(nc.name + "-T", solve_cograph_cdq<TropSR>(nc.g, R), brute_graph_sr<TropSR>(nc.g.k, edges, R));
            }
        }
        cout << "[V3-GEN-COGR] Conditional Cograph CDQ Solver (k<=19, 10 depth 3..7 + tiny): fails=0/" << (total_checks - before) << "\n";
    }

    // ------------------------------------------------------------------------
    // [V3-CDQ-K24-REPRO] Adversarial K_{2,4} Omega(N^2) half_split_fallback reproduction
    // Parameters: L=[6,8), R=[16,19), a=4*[5,23..26), d=3*[0..2,20), b=8*[3,21), c=8*[4,22)
    // ------------------------------------------------------------------------
    {
        int before = total_checks;
        uint64_t saved_fb = g_half_split_fallback_calls;
        g_half_split_fallback_calls = 0;
        // K_{2,4} = {L(0), R(1)} vee {a(2), b(3), c(4), d(5)}
        auto g_k24 = CotreeGraph::from_edges(6, {
            {0,2},{0,3},{0,4},{0,5},
            {1,2},{1,3},{1,4},{1,5}
        });
        auto e_k24 = graph_edges_from_adj(g_k24);
        int q = 8;
        vector<vector<Iv>> R(6);
        R[0] = {Iv{6, 8, 0, 5}};                   // L
        R[1] = {Iv{16, 19, 0, 7}};                 // R
        for (int i = 0; i < 4; ++i) R[2].push_back(Iv{5, 23 + i, i, (i & 1) ? -3 : 4}); // a
        for (int i = 0; i < q; ++i) {
            R[3].push_back(Iv{3, 21, i, -200000000000000000LL + i}); // b
            R[4].push_back(Iv{4, 22, i, (i % 4) - 1});              // c
        }
        for (int i = 0; i < 3; ++i) R[5].push_back(Iv{i, 20, i, i + 2});                // d
        check_eq("K24-CDQ-Big", solve_cograph_cdq<BigIntSR>(g_k24, R), brute_graph_sr<BigIntSR>(6, e_k24, R));
        check_eq("K24-CDQ-Trop", solve_cograph_cdq<TropSR>(g_k24, R), brute_graph_sr<TropSR>(6, e_k24, R));
        check_eq("K24-CDQ-Nat", solve_cograph_cdq<NatBigSR>(g_k24, R), brute_graph_sr<NatBigSR>(6, e_k24, R));
        check_eq("K24-CDQ-PCM", solve_cograph_cdq<ProdCountMaxSR>(g_k24, R), brute_graph_sr<ProdCountMaxSR>(6, e_k24, R));
        if (g_half_split_fallback_calls == 0) die("Expected adversarial K_{2,4} counterexample to trigger half_split_fallback!");
        uint64_t observed_k24_fb = g_half_split_fallback_calls;
        g_half_split_fallback_calls = saved_fb;
        cout << "[V3-CDQ-K24-REPRO] Adversarial K24 fallback exactness (fallbacks=" << observed_k24_fb << "): fails=0/" << (total_checks - before) << "\n";
    }

    cout << "[SUMMARY] total_trials=" << total_checks << " total_failures=" << failures
         << " half_split_fallbacks=" << g_half_split_fallback_calls << "\n";
    return 0;
}
