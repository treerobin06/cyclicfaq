#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <numeric>
#include <queue>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace std;

// ============================================================================
// CyclicFAQ-v3 — Complete Lower-Bound & Full Graph Atlas Adversarial Verifier
// ============================================================================
// Zero bare assert() — explicit fail-closed die() on any mismatch.
// Zero NEG_INF sentinel bugs — explicit `struct TropVal { bool ok; int64_t val; }`.
// Checked arithmetic (__int128) & coordinate caps (MAX_NV = 10^8) eliminate
// signed 32-bit endpoint and 64-bit accumulator overflow across all helpers.
//
// Machine-verifies BIT-EXACT (Counting Ring AND Weighted Tropical, 0 failures):
//   [V3-ATLAS-143]       Exhaustive isomorphism enumeration of all 143 connected
//                        graphs on |V|<=6 (1+1+2+6+21+112) & all 56 2-connected
//                        6-vertex graphs.
//   [V3-ATLAS-24-32]     Exact zero-gap partition & Theorem 3 block-closure split:
//                          - 56 2-connected 6-vtx: 24 HHDG-free (19 Thm 2 +
//                            2 Open #4/#5 + 3 Open #1/#2/#3) vs 32 induced-hard;
//                          - 143 connected |V|<=6: 101 HHDG-free vs 42 hard
//                            (first-witness priority: C5=8, House=18, Gem=14,
//                             C6=1, Domino=1);
//                          - Tarjan block check: 58/101 directly covered by
//                            {K2, Kr, C4, K4-e} BCT; remaining 43/101 = 6 (5v
//                            2-conn cograph) + 14 (5v+K2 pendant) + 23 (6v 2-conn
//                            non-K6), plus 0 P4-containing 3..5-vtx 2-conn blocks.
//   [V3-HEREDITARY-42-*] Corollary 3.1: 32-call Unweighted Sparse-Triangle
//                        Counting & 1-call Exact-Slack Weighted Tropical across
//                        ALL 42 hard graphs (incl. Domino/C6 per-shift, n=1,
//                        single-empty part, and all-empty m=0!).
//   [V3-C{5..9}-*]       Lower-Bound Theorems 3A & 3B: C_5..C_9 32-call Counting
//                        & 1-call Exact-Slack Tropical (+ per-shift oracle).
//   [V3-C4TO6-CNT]       Lower-Bound Theorem 3C: 64-call 4-Partite Ordered 4-Cycle
//                        #C4^{ord}(G) -> C_{6..9}, Domino, and C6/Domino/C7 lifts
//                        (incl. per-shift oracle, m=0, and separating counterexample
//                         E_AB={a1,a2}x{b1,b2}, b1c, cd, da3 where #C4=1 vs #C4^{ord}=0).
//   [V3-C4-UNCOLORED]    Linear-time reduction from general uncolored undirected
//                        #C4(H) = (#C4^{ord}(G_H) - 2*sum deg(deg-1) - 2*m)/8
//                        across H_cex, K5, C5, K4, K3, K23, K33-e, K14, isolated, m=0,
//                        and random simple graphs via C6/Domino/C7.
//   [V3-OPP-C4-CNT/TROP] Opposite-Key C4 (R0.k=R2.k): 4-call Counting AND
//                        Theorem 4B.1 1-call Weighted Tropical (exact slack).
//   [V3-CIRC-C4-1324]    Circular-Arc C4 on S^1 (L=8M): 1-call 1324_4 Counting
//                        (full domain & adversarial x+y>M; strict s!=e arcs).
//   [V3-CIRC-C4-TROP]    Circular-Arc C4 on S^1 (L=8n+4): Theorem 4B.2 1-call
//                        Weighted Tropical from Sparse Triangle (exact slack).
//   [V3-V7-HHDG-FRONTIER] Bandelt-Mulder (1986) 7-vertex frontier checks:
//                          - Depth-4 7-vtx cograph + 19 representative 2-conn
//                            HHDG-free induced-P4 7-vtx graphs (from k=7 census)
//                            verified {C5,House,Gem,C6,Domino,C7}-free;
//                          - 7-vtx hereditary lifting across all 6 minimal cores
//                            {C5, House, Gem, C6, Domino, C7} (CNT + per-shift + TROP).
//   [V3-LOWER-GUARDS]    Unit verification of nv/M overflow bounds, 64-bit
//                        checked arithmetic traps, and all-empty m=0 returns.
// ============================================================================

struct TropVal {
    bool ok = false;
    int64_t val = 0;
    bool operator==(const TropVal& o) const {
        return ok == o.ok && (!ok || val == o.val);
    }
    bool operator!=(const TropVal& o) const { return !(*this == o); }
};

static inline TropVal tv_of(int64_t v) { return TropVal{true, v}; }
static inline TropVal tv_max(TropVal a, TropVal b) {
    if (!a.ok) return b;
    if (!b.ok) return a;
    return (a.val >= b.val) ? a : b;
}

struct Iv {
    int s, e;
    int64_t w;
};

static inline bool ov(const Iv& a, const Iv& b) {
    return max(a.s, b.s) < min(a.e, b.e);
}

static void die(const string& msg) {
    cerr << "[LOWER V3 VERIFY FAIL] " << msg << "\n";
    exit(1);
}

static constexpr int MAX_LOWER_NV = 100000000; // 16 * MAX_LOWER_NV + 20 = 1.6e9 + 20 <= INT_MAX

static inline bool try_add_i64(int64_t a, int64_t b, int64_t& out) {
    __int128 r = (__int128)a + (__int128)b;
    if (r < (__int128)INT64_MIN || r > (__int128)INT64_MAX) return false;
    out = (int64_t)r;
    return true;
}

static inline bool try_sub_i64(int64_t a, int64_t b, int64_t& out) {
    __int128 r = (__int128)a - (__int128)b;
    if (r < (__int128)INT64_MIN || r > (__int128)INT64_MAX) return false;
    out = (int64_t)r;
    return true;
}

static inline bool try_mul_i64(int64_t a, int64_t b, int64_t& out) {
    __int128 r = (__int128)a * (__int128)b;
    if (r < (__int128)INT64_MIN || r > (__int128)INT64_MAX) return false;
    out = (int64_t)r;
    return true;
}

static inline int64_t checked_add_i64(int64_t a, int64_t b, const char* ctx) {
    int64_t r = 0;
    if (!try_add_i64(a, b, r)) die(string("int64 addition overflow in ") + ctx);
    return r;
}

static inline int64_t checked_sub_i64(int64_t a, int64_t b, const char* ctx) {
    int64_t r = 0;
    if (!try_sub_i64(a, b, r)) die(string("int64 subtraction overflow in ") + ctx);
    return r;
}

static inline int64_t checked_mul_i64(int64_t a, int64_t b, const char* ctx) {
    int64_t r = 0;
    if (!try_mul_i64(a, b, r)) die(string("int64 multiplication overflow in ") + ctx);
    return r;
}

static inline bool valid_lower_nv(int nv) {
    return nv >= 0 && nv <= MAX_LOWER_NV;
}

static inline bool valid_circ_M(int M) {
    return M >= 1 && M <= MAX_LOWER_NV;
}

static void require_edge_list_bounds(int nv, const vector<pair<int,int>>& E, const char* ctx) {
    for (auto [x, y] : E) {
        if (x < 1 || x > nv || y < 1 || y > nv)
            die(string("Vertex index out of [1, nv] in ") + ctx);
    }
}

static void require_tri_inputs(int nv, const vector<pair<int,int>>& Euv,
                               const vector<pair<int,int>>& Evw,
                               const vector<pair<int,int>>& Ewu, const char* ctx) {
    if (!valid_lower_nv(nv)) die(string("nv out of safe coordinate bounds in ") + ctx);
    require_edge_list_bounds(nv, Euv, ctx);
    require_edge_list_bounds(nv, Evw, ctx);
    require_edge_list_bounds(nv, Ewu, ctx);
}

static void require_4part_inputs(int nv, const vector<pair<int,int>>& Eab,
                                 const vector<pair<int,int>>& Ebc,
                                 const vector<pair<int,int>>& Ecd,
                                 const vector<pair<int,int>>& Eda, const char* ctx) {
    if (!valid_lower_nv(nv)) die(string("nv out of safe coordinate bounds in ") + ctx);
    require_edge_list_bounds(nv, Eab, ctx);
    require_edge_list_bounds(nv, Ebc, ctx);
    require_edge_list_bounds(nv, Ecd, ctx);
    require_edge_list_bounds(nv, Eda, ctx);
}

// ============================================================================
// Graph Representation, Connectivity, Biconnectivity & Exact Canonicalization
// ============================================================================
struct Graph {
    int n = 0;
    uint8_t adj[10][10] = {};
    vector<pair<int, int>> edges;
    int deg[10] = {};
};

static Graph make_graph(int n, const vector<pair<int, int>>& es) {
    if (n < 0 || n > 10) die("Graph vertex count exceeds static bound 10");
    Graph g;
    g.n = n;
    for (auto [u, v] : es) {
        if (u < 0 || u >= n || v < 0 || v >= n) die("Edge endpoint out of bounds");
        if (u == v || g.adj[u][v]) continue;
        g.adj[u][v] = g.adj[v][u] = 1;
        g.deg[u]++;
        g.deg[v]++;
    }
    for (int u = 0; u < n; ++u)
        for (int v = u + 1; v < n; ++v)
            if (g.adj[u][v]) g.edges.push_back({u, v});
    return g;
}

static bool is_connected(const Graph& g) {
    if (g.n <= 1) return true;
    uint8_t vis[10] = {};
    int q[10], hd = 0, tl = 0;
    vis[0] = 1; q[tl++] = 0;
    while (hd < tl) {
        int u = q[hd++];
        for (int v = 0; v < g.n; ++v)
            if (g.adj[u][v] && !vis[v]) { vis[v] = 1; q[tl++] = v; }
    }
    return tl == g.n;
}

static bool is_2connected(const Graph& g) {
    if (g.n < 3 || !is_connected(g)) return false;
    for (int skip = 0; skip < g.n; ++skip) {
        uint8_t vis[10] = {};
        int start = (skip == 0) ? 1 : 0;
        int q[10], hd = 0, tl = 0;
        vis[start] = 1; q[tl++] = start;
        while (hd < tl) {
            int u = q[hd++];
            for (int v = 0; v < g.n; ++v)
                if (v != skip && g.adj[u][v] && !vis[v]) { vis[v] = 1; q[tl++] = v; }
        }
        if (tl != g.n - 1) return false;
    }
    return true;
}

// Canonical bitmask over upper-triangle pairs (n <= 9 => <= 36 bits)
static uint64_t canon_mask(const Graph& g) {
    if (g.n > 9) die("canon_mask only defined for n <= 9");
    int p[10];
    iota(p, p + g.n, 0);
    uint64_t best = UINT64_MAX;
    do {
        uint64_t mask = 0;
        int bit = 0;
        for (int i = 0; i < g.n; ++i) {
            for (int j = i + 1; j < g.n; ++j) {
                if (g.adj[p[i]][p[j]]) mask |= (1ULL << bit);
                bit++;
            }
        }
        if (mask < best) best = mask;
    } while (next_permutation(p, p + g.n));
    return best;
}

static bool has_induced_p4(const Graph& g) {
    for (int a = 0; a < g.n; ++a)
        for (int b = 0; b < g.n; ++b) if (b != a && g.adj[a][b])
            for (int c = 0; c < g.n; ++c) if (c != a && c != b && g.adj[b][c] && !g.adj[a][c])
                for (int d = 0; d < g.n; ++d) if (d != a && d != b && d != c && g.adj[c][d] && !g.adj[a][d] && !g.adj[b][d])
                    return true;
    return false;
}

static bool has_induced_p3_k1(const Graph& g) {
    for (int a = 0; a < g.n; ++a)
        for (int b = 0; b < g.n; ++b) if (b != a && g.adj[a][b])
            for (int c = 0; c < g.n; ++c) if (c != a && c != b && g.adj[b][c] && !g.adj[a][c])
                for (int d = 0; d < g.n; ++d) if (d != a && d != b && d != c && !g.adj[a][d] && !g.adj[b][d] && !g.adj[c][d])
                    return true;
    return false;
}

enum class CoreType { NONE, C5, HOUSE, GEM, C6, DOMINO, C7 };

static string core_name(CoreType ct) {
    switch (ct) {
        case CoreType::C5: return "C5";
        case CoreType::HOUSE: return "House";
        case CoreType::GEM: return "Gem";
        case CoreType::C6: return "C6";
        case CoreType::DOMINO: return "Domino";
        case CoreType::C7: return "C7";
        default: return "None";
    }
}

struct CoreWitness {
    CoreType type = CoreType::NONE;
    vector<int> phi; // maps F's canonical vertices {0..k-1} into g's vertices
};

// Finds an EXACT induced embedding phi of one of the minimal hard cores:
//   C5:     0-1-2-3-4-0
//   House:  C5 + (1,4)
//   Gem:    C5 + (1,4) + (1,3)
//   C6:     0-1-2-3-4-5-0  (0,5 adjacent, mapping 0->0a, 5->0b)
//   Domino: C6 + (1,4)     (exact labeled chord splitting C6 into two chordless C4s)
//   C7:     0-1-2-3-4-5-6-0 (unique new minimal HHDG core at |V|=7)
static CoreWitness find_forbidden_core(const Graph& g) {
    auto match_core = [&](const Graph& target, CoreType ct) -> CoreWitness {
        if (g.n < target.n) return {};
        vector<int> comb(g.n, 0);
        fill(comb.end() - target.n, comb.end(), 1);
        do {
            vector<int> sub;
            for (int i = 0; i < g.n; ++i) if (comb[i]) sub.push_back(i);
            int m_sub = 0;
            for (int i = 0; i < target.n; ++i)
                for (int j = i + 1; j < target.n; ++j)
                    if (g.adj[sub[i]][sub[j]]) m_sub++;
            if (m_sub != (int)target.edges.size()) continue;
            sort(sub.begin(), sub.end());
            do {
                bool ok = true;
                for (int i = 0; i < target.n && ok; ++i) {
                    for (int j = i + 1; j < target.n; ++j) {
                        if (g.adj[sub[i]][sub[j]] != target.adj[i][j]) { ok = false; break; }
                    }
                }
                if (ok) return {ct, sub};
            } while (next_permutation(sub.begin(), sub.end()));
        } while (next_permutation(comb.begin(), comb.end()));
        return {};
    };

    const Graph gC5     = make_graph(5, {{0,1},{1,2},{2,3},{3,4},{4,0}});
    const Graph gHouse  = make_graph(5, {{0,1},{1,2},{2,3},{3,4},{4,0},{1,4}});
    const Graph gGem    = make_graph(5, {{0,1},{1,2},{2,3},{3,4},{4,0},{1,4},{1,3}});
    const Graph gC6     = make_graph(6, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0}});
    const Graph gDomino = make_graph(6, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{1,4}});
    const Graph gC7     = make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,6},{6,0}});

    if (auto w = match_core(gC5, CoreType::C5); w.type != CoreType::NONE) return w;
    if (auto w = match_core(gHouse, CoreType::HOUSE); w.type != CoreType::NONE) return w;
    if (auto w = match_core(gGem, CoreType::GEM); w.type != CoreType::NONE) return w;
    if (auto w = match_core(gC6, CoreType::C6); w.type != CoreType::NONE) return w;
    if (auto w = match_core(gDomino, CoreType::DOMINO); w.type != CoreType::NONE) return w;
    if (auto w = match_core(gC7, CoreType::C7); w.type != CoreType::NONE) return w;
    return {};
}

// Tarjan biconnected-component decomposition to verify Theorem 3 block coverage
static vector<Graph> tarjan_blocks(const Graph& g) {
    vector<Graph> blocks;
    if (g.n <= 1) return blocks;
    int disc[10], low[10], timer = 0;
    fill(disc, disc + g.n, -1);
    fill(low, low + g.n, 0);
    vector<pair<int, int>> st;

    auto dfs = [&](auto& self, int u, int p) -> void {
        disc[u] = low[u] = timer++;
        for (int v = 0; v < g.n; ++v) {
            if (!g.adj[u][v] || v == p) continue;
            if (disc[v] == -1) {
                st.push_back({u, v});
                self(self, v, u);
                low[u] = min(low[u], low[v]);
                if (low[v] >= disc[u]) {
                    vector<pair<int, int>> comp_edges;
                    while (true) {
                        auto e = st.back();
                        st.pop_back();
                        comp_edges.push_back(e);
                        if (e.first == u && e.second == v) break;
                    }
                    set<int> vs;
                    for (auto [a, b] : comp_edges) { vs.insert(a); vs.insert(b); }
                    map<int, int> mp;
                    int idx = 0;
                    for (int x : vs) mp[x] = idx++;
                    vector<pair<int, int>> rel_edges;
                    for (auto [a, b] : comp_edges) rel_edges.push_back({mp[a], mp[b]});
                    blocks.push_back(make_graph((int)vs.size(), rel_edges));
                }
            } else if (disc[v] < disc[u]) {
                st.push_back({u, v});
                low[u] = min(low[u], disc[v]);
            }
        }
    };
    dfs(dfs, 0, -1);
    return blocks;
}

static bool is_thm3_block(const Graph& b, uint64_t C4_cm, uint64_t K4e_cm) {
    int k = b.n;
    int m = (int)b.edges.size();
    if (m == k * (k - 1) / 2) return true; // K_r (r >= 2)
    if (k == 4 && (m == 4 || m == 5)) {
        uint64_t cm = canon_mask(b);
        return cm == C4_cm || cm == K4e_cm;
    }
    return false;
}

// ============================================================================
// Generic Exact Brute-Force Evaluators Q_H (Ring & Tropical) for Any Graph H
// ============================================================================
static vector<int> greedy_connected_order(const Graph& g, const vector<vector<Iv>>& R) {
    vector<int> order;
    vector<uint8_t> used(g.n, 0);
    for (int step = 0; step < g.n; ++step) {
        int best_v = -1;
        for (int v = 0; v < g.n; ++v) {
            if (used[v]) continue;
            bool conn = false;
            for (int u : order) if (g.adj[u][v]) { conn = true; break; }
            if (best_v == -1) {
                best_v = v;
            } else {
                bool best_conn = false;
                for (int u : order) if (g.adj[u][best_v]) { best_conn = true; break; }
                if (conn != best_conn) {
                    if (conn) best_v = v;
                } else if (R[v].size() != R[best_v].size()) {
                    if (R[v].size() < R[best_v].size()) best_v = v;
                } else if (g.deg[v] > g.deg[best_v]) {
                    best_v = v;
                }
            }
        }
        used[best_v] = 1;
        order.push_back(best_v);
    }
    return order;
}

static int64_t eval_hom_ring_bf(const Graph& g, const vector<vector<Iv>>& R) {
    vector<int> order = greedy_connected_order(g, R);
    vector<int> pos_in_ord(g.n);
    for (int i = 0; i < g.n; ++i) pos_in_ord[order[i]] = i;
    vector<vector<int>> back_nbrs(g.n);
    for (int i = 0; i < g.n; ++i) {
        int u = order[i];
        for (int v = 0; v < g.n; ++v)
            if (g.adj[u][v] && pos_in_ord[v] < i) back_nbrs[i].push_back(pos_in_ord[v]);
    }
    vector<Iv> chosen(g.n);
    auto dfs = [&](auto& self, int idx, int64_t prod) -> int64_t {
        if (idx == g.n) return prod;
        int u = order[idx];
        int64_t sum = 0;
        for (const auto& iv : R[u]) {
            bool ok = true;
            for (int bi : back_nbrs[idx]) {
                if (!ov(iv, chosen[bi])) { ok = false; break; }
            }
            if (ok) {
                chosen[idx] = iv;
                int64_t next_prod = checked_mul_i64(prod, iv.w, "eval_hom_ring_bf prod");
                int64_t sub = self(self, idx + 1, next_prod);
                sum = checked_add_i64(sum, sub, "eval_hom_ring_bf sum");
            }
        }
        return sum;
    };
    return dfs(dfs, 0, 1);
}

static TropVal eval_hom_trop_bf(const Graph& g, const vector<vector<Iv>>& R) {
    vector<int> order = greedy_connected_order(g, R);
    vector<int> pos_in_ord(g.n);
    for (int i = 0; i < g.n; ++i) pos_in_ord[order[i]] = i;
    vector<vector<int>> back_nbrs(g.n);
    for (int i = 0; i < g.n; ++i) {
        int u = order[i];
        for (int v = 0; v < g.n; ++v)
            if (g.adj[u][v] && pos_in_ord[v] < i) back_nbrs[i].push_back(pos_in_ord[v]);
    }
    vector<Iv> chosen(g.n);
    auto dfs = [&](auto& self, int idx, int64_t acc) -> TropVal {
        if (idx == g.n) return tv_of(acc);
        int u = order[idx];
        TropVal best{false, 0};
        for (const auto& iv : R[u]) {
            bool ok = true;
            for (int bi : back_nbrs[idx]) {
                if (!ov(iv, chosen[bi])) { ok = false; break; }
            }
            if (ok) {
                chosen[idx] = iv;
                int64_t next_acc = checked_add_i64(acc, iv.w, "eval_hom_trop_bf acc");
                best = tv_max(best, self(self, idx + 1, next_acc));
            }
        }
        return best;
    };
    return dfs(dfs, 0, 0);
}

// ============================================================================
// Exact Independent Oracles (Counting, Shifted Call, and Exact Tropical Slack)
// ============================================================================
static int64_t count_triangles_bf(int nv, const vector<pair<int,int>>& Euv,
                                    const vector<pair<int,int>>& Evw,
                                    const vector<pair<int,int>>& Ewu) {
    require_tri_inputs(nv, Euv, Evw, Ewu, "count_triangles_bf");
    map<pair<int,int>, int64_t> hasWU;
    for (auto [w, u] : Ewu) hasWU[{w, u}]++;
    int64_t tri = 0;
    for (auto [u, v] : Euv) {
        for (auto [v2, w] : Evw) {
            if (v == v2) {
                auto it = hasWU.find({w, u});
                if (it != hasWU.end()) tri = checked_add_i64(tri, it->second, "count_triangles_bf");
            }
        }
    }
    return tri;
}

static int64_t exact_shifted_call_bf(int nv, int a1, int a4, int b1, int b3, int g4,
                                     const vector<pair<int,int>>& Euv,
                                     const vector<pair<int,int>>& Evw,
                                     const vector<pair<int,int>>& Ewu) {
    require_tri_inputs(nv, Euv, Evw, Ewu, "exact_shifted_call_bf");
    int64_t ans = 0;
    for (auto [u1, v1] : Euv)
        for (auto [v3, w3] : Evw)
            for (auto [w4, u4] : Ewu) {
                if (w3 < w4 + g4) {
                    int64_t cx = max<int64_t>(0, (int64_t)nv + 3 - max(u1 + a1, u4 + a4));
                    int64_t cy = max<int64_t>(0, min(v1 - b1, v3 - b3));
                    int64_t term = checked_mul_i64(cx, cy, "exact_shifted_call_bf term");
                    ans = checked_add_i64(ans, term, "exact_shifted_call_bf ans");
                }
            }
    return ans;
}

static TropVal tri_trop_slack_exact_bf(int nv, const vector<pair<int,int>>& Euv,
                                         const vector<pair<int,int>>& Evw,
                                         const vector<pair<int,int>>& Ewu) {
    require_tri_inputs(nv, Euv, Evw, Ewu, "tri_trop_slack_exact_bf");
    TropVal best{false, 0};
    for (auto [u1, v1] : Euv)
        for (auto [v3, w3] : Evw)
            for (auto [w4, u4] : Ewu) {
                if (w3 <= w4) {
                    int64_t du = (u1 >= u4) ? checked_sub_i64(u1, u4, "slack du") : checked_sub_i64(u4, u1, "slack du");
                    int64_t dv = (v1 >= v3) ? checked_sub_i64(v1, v3, "slack dv") : checked_sub_i64(v3, v1, "slack dv");
                    int64_t dw = checked_sub_i64(w4, w3, "slack dw");
                    int64_t slack = checked_add_i64(checked_add_i64(du, dv, "slack sum1"), dw, "slack sum2");
                    best = tv_max(best, tv_of(checked_sub_i64(0, slack, "slack neg")));
                }
            }
    return best;
}

static int64_t reduce_tri_to_graph_counting(const Graph& H, const CoreWitness& cw, int nv,
                                            const vector<pair<int,int>>& Euv,
                                            const vector<pair<int,int>>& Evw,
                                            const vector<pair<int,int>>& Ewu,
                                            bool verify_per_shift = false) {
    require_tri_inputs(nv, Euv, Evw, Ewu, "reduce_tri_to_graph_counting");
    int64_t total = 0;
    const int univ_end = 10 * nv + 20;
    for (int mask = 0; mask < 32; ++mask) {
        int a1 = (mask >> 0) & 1, a4 = (mask >> 1) & 1;
        int b1 = (mask >> 2) & 1, b3 = (mask >> 3) & 1, g4 = (mask >> 4) & 1;
        int64_t sign = (((a1 + a4 + b1 + b3 + (1 - g4)) & 1) == 0) ? 1 : -1;

        vector<Iv> R0, R1, R2, R3, R4;
        for (int x = 1; x <= nv + 2; ++x) R0.push_back({2 * x - 1, 2 * x, 1});
        for (int y = 0; y <= nv; ++y)     R2.push_back({8 * nv + 2 * y, 8 * nv + 2 * y + 1, 1});
        for (auto [u1, v1] : Euv) R1.push_back({2 * (u1 + a1) - 1, 8 * nv + 2 * (v1 - b1), 1});
        for (auto [v3, w3] : Evw) R3.push_back({4 * nv + 2 * w3, 8 * nv + 2 * (v3 - b3), 1});
        for (auto [w4, u4] : Ewu) R4.push_back({2 * (u4 + a4) - 1, 4 * nv + 2 * (w4 + g4), 1});

        vector<vector<Iv>> RH(H.n, {{0, univ_end, 1}});
        RH[cw.phi[0]] = R0;
        RH[cw.phi[1]] = R1;
        RH[cw.phi[2]] = R2;
        RH[cw.phi[3]] = R3;
        RH[cw.phi[4]] = R4;
        if (cw.type == CoreType::C6 || cw.type == CoreType::DOMINO) {
            RH[cw.phi[5]] = R0;
        } else if (cw.type == CoreType::C7) {
            RH[cw.phi[5]] = R0;
            RH[cw.phi[6]] = R0;
        }
        int64_t qm = eval_hom_ring_bf(H, RH);
        if (verify_per_shift) {
            int64_t ex_m = exact_shifted_call_bf(nv, a1, a4, b1, b3, g4, Euv, Evw, Ewu);
            if (qm != ex_m) {
                die("Per-shift oracle mismatch on core=" + core_name(cw.type) +
                    " mask=" + to_string(mask));
            }
        }
        int64_t signed_qm = checked_mul_i64(sign, qm, "reduce_tri_to_graph_counting signed");
        total = checked_add_i64(total, signed_qm, "reduce_tri_to_graph_counting total");
    }
    return total;
}

static TropVal reduce_tri_to_graph_trop_1call(const Graph& H, const CoreWitness& cw, int nv,
                                              const vector<pair<int,int>>& Euv,
                                              const vector<pair<int,int>>& Evw,
                                              const vector<pair<int,int>>& Ewu) {
    require_tri_inputs(nv, Euv, Evw, Ewu, "reduce_tri_to_graph_trop_1call");
    const int univ_end = 10 * nv + 20;
    vector<Iv> R0, R0_zero, R1, R2, R3, R4;
    for (int x = 1; x <= nv + 2; ++x) {
        R0.push_back({2 * x - 1, 2 * x, -2LL * x});
        R0_zero.push_back({2 * x - 1, 2 * x, 0});
    }
    for (int y = 0; y <= nv; ++y) R2.push_back({8 * nv + 2 * y, 8 * nv + 2 * y + 1, 2LL * (y + 1)});
    for (auto [u1, v1] : Euv) R1.push_back({2 * u1 - 1, 8 * nv + 2 * v1, (int64_t)u1 - (int64_t)v1});
    for (auto [v3, w3] : Evw) R3.push_back({4 * nv + 2 * w3, 8 * nv + 2 * v3, (int64_t)w3 - (int64_t)v3});
    for (auto [w4, u4] : Ewu) R4.push_back({2 * u4 - 1, 4 * nv + 2 * (w4 + 1), (int64_t)u4 - (int64_t)w4});

    vector<vector<Iv>> RH(H.n, {{0, univ_end, 0}});
    RH[cw.phi[0]] = R0;
    RH[cw.phi[1]] = R1;
    RH[cw.phi[2]] = R2;
    RH[cw.phi[3]] = R3;
    RH[cw.phi[4]] = R4;
    if (cw.type == CoreType::C6 || cw.type == CoreType::DOMINO) {
        RH[cw.phi[5]] = R0_zero;
    } else if (cw.type == CoreType::C7) {
        RH[cw.phi[5]] = R0_zero;
        RH[cw.phi[6]] = R0_zero;
    }
    return eval_hom_trop_bf(H, RH);
}

// General C_k (k >= 5) chain of k - 4 copies of R0
static int64_t reduce_tri_to_ck_counting(int k, int nv,
                                         const vector<pair<int,int>>& Euv,
                                         const vector<pair<int,int>>& Evw,
                                         const vector<pair<int,int>>& Ewu,
                                         bool verify_per_shift = false) {
    if (k < 5 || k > 10) die("k out of [5, 10] in reduce_tri_to_ck_counting");
    require_tri_inputs(nv, Euv, Evw, Ewu, "reduce_tri_to_ck_counting");
    vector<pair<int,int>> es;
    for (int i = 0; i < k; ++i) es.push_back({i, (i + 1) % k});
    Graph Ck = make_graph(k, es);
    int64_t total = 0;
    for (int mask = 0; mask < 32; ++mask) {
        int a1 = (mask >> 0) & 1, a4 = (mask >> 1) & 1;
        int b1 = (mask >> 2) & 1, b3 = (mask >> 3) & 1, g4 = (mask >> 4) & 1;
        int64_t sign = (((a1 + a4 + b1 + b3 + (1 - g4)) & 1) == 0) ? 1 : -1;
        vector<vector<Iv>> R(k);
        for (int x = 1; x <= nv + 2; ++x) R[0].push_back({2 * x - 1, 2 * x, 1});
        for (int i = 5; i < k; ++i) R[i] = R[0];
        for (auto [u1, v1] : Euv) R[1].push_back({2 * (u1 + a1) - 1, 8 * nv + 2 * (v1 - b1), 1});
        for (int y = 0; y <= nv; ++y) R[2].push_back({8 * nv + 2 * y, 8 * nv + 2 * y + 1, 1});
        for (auto [v3, w3] : Evw) R[3].push_back({4 * nv + 2 * w3, 8 * nv + 2 * (v3 - b3), 1});
        for (auto [w4, u4] : Ewu) R[4].push_back({2 * (u4 + a4) - 1, 4 * nv + 2 * (w4 + g4), 1});
        int64_t qm = eval_hom_ring_bf(Ck, R);
        if (verify_per_shift) {
            int64_t ex_m = exact_shifted_call_bf(nv, a1, a4, b1, b3, g4, Euv, Evw, Ewu);
            if (qm != ex_m) die("C_" + to_string(k) + " per-shift mismatch!");
        }
        int64_t signed_qm = checked_mul_i64(sign, qm, "reduce_tri_to_ck_counting signed");
        total = checked_add_i64(total, signed_qm, "reduce_tri_to_ck_counting total");
    }
    return total;
}

static TropVal reduce_tri_to_ck_trop(int k, int nv,
                                     const vector<pair<int,int>>& Euv,
                                     const vector<pair<int,int>>& Evw,
                                     const vector<pair<int,int>>& Ewu) {
    if (k < 5 || k > 10) die("k out of [5, 10] in reduce_tri_to_ck_trop");
    require_tri_inputs(nv, Euv, Evw, Ewu, "reduce_tri_to_ck_trop");
    vector<pair<int,int>> es;
    for (int i = 0; i < k; ++i) es.push_back({i, (i + 1) % k});
    Graph Ck = make_graph(k, es);
    vector<vector<Iv>> R(k);
    for (int x = 1; x <= nv + 2; ++x) R[0].push_back({2 * x - 1, 2 * x, -2LL * x});
    for (int i = 5; i < k; ++i) {
        for (int x = 1; x <= nv + 2; ++x) R[i].push_back({2 * x - 1, 2 * x, 0});
    }
    for (auto [u1, v1] : Euv) R[1].push_back({2 * u1 - 1, 8 * nv + 2 * v1, (int64_t)u1 - (int64_t)v1});
    for (int y = 0; y <= nv; ++y) R[2].push_back({8 * nv + 2 * y, 8 * nv + 2 * y + 1, 2LL * (y + 1)});
    for (auto [v3, w3] : Evw) R[3].push_back({4 * nv + 2 * w3, 8 * nv + 2 * v3, (int64_t)w3 - (int64_t)v3});
    for (auto [w4, u4] : Ewu) R[4].push_back({2 * u4 - 1, 4 * nv + 2 * (w4 + 1), (int64_t)u4 - (int64_t)w4});
    return eval_hom_trop_bf(Ck, R);
}

// ============================================================================
// Lower-Bound Theorem 3C: 64-Call 4-Partite Ordered 4-Cycle Counting -> C_{k >= 6} & Domino
// ============================================================================
// Counts strictly directed cyclic tuples A -> B -> C -> D -> A:
//   #C4^{ord}(G) = |{(a,b,c,d) in A x B x C x D :
//                    (a,b) in Eab, (b,c) in Ebc, (d,c) in Ecd, (a,d) in Eda}|.
// Note: Ecd stores pairs (d, c) matching R4 = {[Z2+2d, Z4+2(c-g4))}.
// Unlayered 4-cycles wholly inside a single bipartite relation (e.g., Eab) do
// not traverse A -> B -> C -> D -> A and therefore contribute 0 to #C4^{ord}(G).
static int64_t count_4partite_ordered_c4_bf(int nv,
                                            const vector<pair<int,int>>& Eab,
                                            const vector<pair<int,int>>& Ebc,
                                            const vector<pair<int,int>>& Ecd,
                                            const vector<pair<int,int>>& Eda) {
    require_4part_inputs(nv, Eab, Ebc, Ecd, Eda, "count_4partite_ordered_c4_bf");
    map<pair<int,int>, int64_t> cntCD, cntDA;
    for (auto [d, c] : Ecd) cntCD[{d, c}]++;
    for (auto [a, d] : Eda) cntDA[{a, d}]++;
    int64_t c4 = 0;
    for (auto [a1, b1] : Eab) {
        for (auto [b2, c2] : Ebc) {
            if (b1 != b2) continue;
            for (auto [ad, cc] : cntCD) {
                if (ad.second != c2) continue;
                auto it = cntDA.find({a1, ad.first});
                if (it != cntDA.end()) {
                    int64_t prod = checked_mul_i64(cc, it->second, "count_4partite_ordered_c4_bf prod");
                    c4 = checked_add_i64(c4, prod, "count_4partite_ordered_c4_bf sum");
                }
            }
        }
    }
    return c4;
}

static int64_t exact_c4_shifted_call_bf(int nv, int a1, int a5, int g2, int g4, int b1, int d5,
                                        const vector<pair<int,int>>& Eab,
                                        const vector<pair<int,int>>& Ebc,
                                        const vector<pair<int,int>>& Ecd,
                                        const vector<pair<int,int>>& Eda) {
    require_4part_inputs(nv, Eab, Ebc, Ecd, Eda, "exact_c4_shifted_call_bf");
    int64_t ans = 0;
    for (auto [a_ab, b_ab] : Eab)
        for (auto [b_bc, c_bc] : Ebc)
            if (b_bc < b_ab + b1)
                for (auto [d_cd, c_cd] : Ecd)
                    for (auto [a_da, d_da] : Eda)
                        if (d_cd < d_da + d5) {
                            int64_t cx = max<int64_t>(0, (int64_t)nv + 3 - max(a_ab + a1, a_da + a5));
                            int64_t cy = max<int64_t>(0, min(c_bc - g2, c_cd - g4));
                            int64_t term = checked_mul_i64(cx, cy, "exact_c4_shifted_call_bf term");
                            ans = checked_add_i64(ans, term, "exact_c4_shifted_call_bf ans");
                        }
    return ans;
}

static int64_t reduce_c4_to_graph_counting(const Graph& H, const CoreWitness& cw, int nv,
                                           const vector<pair<int,int>>& Eab,
                                           const vector<pair<int,int>>& Ebc,
                                           const vector<pair<int,int>>& Ecd,
                                           const vector<pair<int,int>>& Eda,
                                           bool verify_per_shift = false) {
    if (cw.type != CoreType::C6 && cw.type != CoreType::DOMINO && cw.type != CoreType::C7)
        die("reduce_c4_to_graph_counting requires C6, Domino, or C7 core witness");
    require_4part_inputs(nv, Eab, Ebc, Ecd, Eda, "reduce_c4_to_graph_counting");
    const int Z2 = 4 * nv + 4;
    const int Z3 = 8 * nv + 8;
    const int Z4 = 12 * nv + 12;
    const int univ_end = 16 * nv + 20;
    int64_t total = 0;
    for (int mask = 0; mask < 64; ++mask) {
        int a1 = (mask >> 0) & 1, a5 = (mask >> 1) & 1;
        int g2 = (mask >> 2) & 1, g4 = (mask >> 3) & 1;
        int b1 = (mask >> 4) & 1, d5 = (mask >> 5) & 1;
        int64_t sign = (((a1 + a5 + g2 + g4 + (1 - b1) + (1 - d5)) & 1) == 0) ? 1 : -1;

        vector<Iv> R0, R1, R2, R3, R4, R5;
        for (int x = 1; x <= nv + 2; ++x) R0.push_back({2 * x - 1, 2 * x, 1});
        for (int y = 0; y <= nv; ++y)     R3.push_back({Z4 + 2 * y, Z4 + 2 * y + 1, 1});
        for (auto [a, b] : Eab) R1.push_back({2 * (a + a1) - 1, Z3 + 2 * (b + b1), 1});
        for (auto [b, c] : Ebc) R2.push_back({Z3 + 2 * b, Z4 + 2 * (c - g2), 1});
        for (auto [d, c] : Ecd) R4.push_back({Z2 + 2 * d, Z4 + 2 * (c - g4), 1});
        for (auto [a, d] : Eda) R5.push_back({2 * (a + a5) - 1, Z2 + 2 * (d + d5), 1});

        vector<vector<Iv>> RH(H.n, {{0, univ_end, 1}});
        RH[cw.phi[0]] = R0;
        RH[cw.phi[1]] = R1;
        RH[cw.phi[2]] = R2;
        RH[cw.phi[3]] = R3;
        RH[cw.phi[4]] = R4;
        RH[cw.phi[5]] = R5;
        if (cw.type == CoreType::C7) RH[cw.phi[6]] = R0;

        int64_t qm = eval_hom_ring_bf(H, RH);
        if (verify_per_shift) {
            int64_t ex_m = exact_c4_shifted_call_bf(nv, a1, a5, g2, g4, b1, d5, Eab, Ebc, Ecd, Eda);
            if (qm != ex_m) die("4-Cycle 64-call per-shift oracle mismatch on core=" + core_name(cw.type));
        }
        int64_t signed_qm = checked_mul_i64(sign, qm, "reduce_c4_to_graph_counting signed");
        total = checked_add_i64(total, signed_qm, "reduce_c4_to_graph_counting total");
    }
    return total;
}

static int64_t reduce_c4_to_ck_counting(int k, int nv,
                                        const vector<pair<int,int>>& Eab,
                                        const vector<pair<int,int>>& Ebc,
                                        const vector<pair<int,int>>& Ecd,
                                        const vector<pair<int,int>>& Eda,
                                        bool verify_per_shift = false) {
    if (k < 6 || k > 10) die("k out of [6, 10] in reduce_c4_to_ck_counting");
    require_4part_inputs(nv, Eab, Ebc, Ecd, Eda, "reduce_c4_to_ck_counting");
    vector<pair<int,int>> es;
    for (int i = 0; i < k; ++i) es.push_back({i, (i + 1) % k});
    Graph Ck = make_graph(k, es);
    const int Z2 = 4 * nv + 4, Z3 = 8 * nv + 8, Z4 = 12 * nv + 12;
    int64_t total = 0;
    for (int mask = 0; mask < 64; ++mask) {
        int a1 = (mask >> 0) & 1, a5 = (mask >> 1) & 1;
        int g2 = (mask >> 2) & 1, g4 = (mask >> 3) & 1;
        int b1 = (mask >> 4) & 1, d5 = (mask >> 5) & 1;
        int64_t sign = (((a1 + a5 + g2 + g4 + (1 - b1) + (1 - d5)) & 1) == 0) ? 1 : -1;
        vector<vector<Iv>> R(k);
        for (int x = 1; x <= nv + 2; ++x) R[0].push_back({2 * x - 1, 2 * x, 1});
        for (int i = 6; i < k; ++i) R[i] = R[0];
        for (auto [a, b] : Eab) R[1].push_back({2 * (a + a1) - 1, Z3 + 2 * (b + b1), 1});
        for (auto [b, c] : Ebc) R[2].push_back({Z3 + 2 * b, Z4 + 2 * (c - g2), 1});
        for (int y = 0; y <= nv; ++y) R[3].push_back({Z4 + 2 * y, Z4 + 2 * y + 1, 1});
        for (auto [d, c] : Ecd) R[4].push_back({Z2 + 2 * d, Z4 + 2 * (c - g4), 1});
        for (auto [a, d] : Eda) R[5].push_back({2 * (a + a5) - 1, Z2 + 2 * (d + d5), 1});
        int64_t qm = eval_hom_ring_bf(Ck, R);
        if (verify_per_shift) {
            int64_t ex_m = exact_c4_shifted_call_bf(nv, a1, a5, g2, g4, b1, d5, Eab, Ebc, Ecd, Eda);
            if (qm != ex_m) die("4-Cycle -> C_" + to_string(k) + " per-shift mismatch!");
        }
        int64_t signed_qm = checked_mul_i64(sign, qm, "reduce_c4_to_ck_counting signed");
        total = checked_add_i64(total, signed_qm, "reduce_c4_to_ck_counting total");
    }
    return total;
}

// Independent brute-force oracle for general uncolored undirected 4-cycle count #C4(H)
// on any simple graph H = ({0..nH-1}, H_edges). Also cross-checks via 4-subset counting.
static int64_t count_uncolored_c4_bf(int nH, const vector<pair<int,int>>& H_edges) {
    if (nH < 0 || nH > 64) die("count_uncolored_c4_bf nH out of bounds [0, 64]");
    vector<vector<uint8_t>> adj(nH, vector<uint8_t>(nH, 0));
    for (auto [u, v] : H_edges) {
        if (u < 0 || u >= nH || v < 0 || v >= nH || u == v)
            die("count_uncolored_c4_bf requires simple graph (valid endpoints, no self-loops)");
        if (adj[u][v]) die("count_uncolored_c4_bf requires simple graph (duplicate edge)");
        adj[u][v] = adj[v][u] = 1;
    }
    int64_t walks = 0;
    for (int v0 = 0; v0 < nH; ++v0)
        for (int v1 = 0; v1 < nH; ++v1) if (v1 != v0 && adj[v0][v1])
            for (int v2 = 0; v2 < nH; ++v2) if (v2 != v0 && v2 != v1 && adj[v1][v2])
                for (int v3 = 0; v3 < nH; ++v3)
                    if (v3 != v0 && v3 != v1 && v3 != v2 && adj[v2][v3] && adj[v3][v0])
                        walks++;
    if (walks % 8 != 0) die("count_uncolored_c4_bf distinct-vertex closed 4-walks not divisible by 8!");
    int64_t c4_sub = 0;
    for (int a = 0; a < nH; ++a)
        for (int b = a + 1; b < nH; ++b)
            for (int c = b + 1; c < nH; ++c)
                for (int d = c + 1; d < nH; ++d) {
                    if (adj[a][b] && adj[b][c] && adj[c][d] && adj[d][a]) c4_sub++;
                    if (adj[a][b] && adj[b][d] && adj[d][c] && adj[c][a]) c4_sub++;
                    if (adj[a][c] && adj[c][b] && adj[b][d] && adj[d][a]) c4_sub++;
                }
    if (walks / 8 != c4_sub) die("count_uncolored_c4_bf walk/8 != unordered 4-subset check!");
    return c4_sub;
}

// Deterministic O(|V(H)| + m) reduction from general uncolored #C4(H) to 4-partite #C4^{ord}(G_H)
// and 64-call Theorem 3C evaluation:
//   #C4(H) = (#C4^{ord}(G_H) - 2 * sum_{u} deg_H(u) * (deg_H(u) - 1) - 2 * m) / 8.
static int64_t reduce_uncolored_c4_via_thm3c(const Graph* target_graph, const CoreWitness* target_cw,
                                             int k_cycle, int nH, const vector<pair<int,int>>& H_edges,
                                             bool verify_per_shift = false) {
    if (nH < 0 || nH > 64) die("reduce_uncolored_c4_via_thm3c nH out of bounds");
    vector<vector<uint8_t>> adj(nH, vector<uint8_t>(nH, 0));
    vector<int> deg(nH, 0);
    for (auto [u, v] : H_edges) {
        if (u < 0 || u >= nH || v < 0 || v >= nH || u == v)
            die("reduce_uncolored_c4_via_thm3c requires simple graph");
        if (adj[u][v]) die("reduce_uncolored_c4_via_thm3c duplicate edge");
        adj[u][v] = adj[v][u] = 1;
        deg[u]++; deg[v]++;
    }
    int64_t m = (int64_t)H_edges.size();
    vector<int> relabel(nH, 0);
    int nv = 0;
    for (int u = 0; u < nH; ++u) {
        if (deg[u] > 0) relabel[u] = ++nv;
    }
    vector<pair<int,int>> sym_edges;
    sym_edges.reserve((size_t)(2 * m));
    for (auto [u, v] : H_edges) {
        int ru = relabel[u], rv = relabel[v];
        sym_edges.push_back({ru, rv});
        sym_edges.push_back({rv, ru});
    }
    int64_t c4_ord = 0;
    if (target_graph != nullptr) {
        if (target_cw == nullptr) die("reduce_uncolored_c4_via_thm3c missing CoreWitness");
        c4_ord = reduce_c4_to_graph_counting(*target_graph, *target_cw, nv,
                                             sym_edges, sym_edges, sym_edges, sym_edges,
                                             verify_per_shift);
    } else {
        c4_ord = reduce_c4_to_ck_counting(k_cycle, nv,
                                          sym_edges, sym_edges, sym_edges, sym_edges,
                                          verify_per_shift);
    }
    int64_t expected_ord = count_4partite_ordered_c4_bf(nv, sym_edges, sym_edges, sym_edges, sym_edges);
    if (c4_ord != expected_ord) die("Theorem 3C 64-call output != #C4^{ord}(G_H)!");

    int64_t deg_sum = 0;
    for (int u = 0; u < nH; ++u) {
        int64_t d = deg[u];
        int64_t term = checked_mul_i64(d, d - 1, "uncolored deg*(deg-1)");
        deg_sum = checked_add_i64(deg_sum, term, "uncolored deg_sum");
    }
    int64_t deg_penalty = checked_mul_i64(2, deg_sum, "uncolored 2*deg_sum");
    int64_t edge_penalty = checked_mul_i64(2, m, "uncolored 2*m");
    int64_t total_penalty = checked_add_i64(deg_penalty, edge_penalty, "uncolored total_penalty");
    int64_t rem = checked_sub_i64(c4_ord, total_penalty, "uncolored rem");
    if (rem < 0 || (rem % 8) != 0) die("Uncolored #C4(H) linear reduction remainder invalid / not divisible by 8!");
    return rem / 8;
}

// ============================================================================
// Theorem 4B: 1-Call Weighted Tropical Closures (Opp-Key C4 & Circ-Arc C4)
// ============================================================================
static int64_t verify_opp_c4_counting(int nv, const vector<pair<int,int>>& Euv,
                                      const vector<pair<int,int>>& Euw,
                                      const vector<pair<int,int>>& Evw) {
    require_tri_inputs(nv, Euv, Evw, {}, "verify_opp_c4_counting");
    require_edge_list_bounds(nv, Euw, "verify_opp_c4_counting Euw");
    auto call = [&](int d1, int d2) {
        struct KIv { int k, s, e; };
        vector<KIv> R0, R2; vector<Iv> R1, R3;
        for (auto [u, v] : Euv) R0.push_back({u, 2 * (v - d1), 2 * (v - d1) + 1});
        for (auto [u, w] : Euw) R2.push_back({u, 2 * nv + 2 * (w + d2), 2 * nv + 2 * (w + d2) + 1});
        for (auto [v1, w1] : Evw) R1.push_back({2 * v1, 2 * nv + 2 * w1 + 1, 1});
        R3.push_back({-10, 4 * nv + 10, 1});
        int64_t cnt = 0;
        for (auto& a : R0) for (auto& c : R2) if (a.k == c.k)
            for (auto& b : R1) if (max(a.s, b.s) < min(a.e, b.e) && max(b.s, c.s) < min(b.e, c.e))
                for (auto& d : R3) if (max(c.s, d.s) < min(c.e, d.e) && max(d.s, a.s) < min(d.e, a.e))
                    cnt = checked_add_i64(cnt, 1, "verify_opp_c4_counting");
        return cnt;
    };
    int64_t c00 = call(0, 0), c10 = call(1, 0), c01 = call(0, 1), c11 = call(1, 1);
    return checked_add_i64(checked_sub_i64(c00, c10, "opp sub1"),
                           checked_sub_i64(c11, c01, "opp sub2"), "opp total");
}

static TropVal opp_c4_trop_exact_bf(const vector<pair<int,int>>& Euv,
                                    const vector<pair<int,int>>& Euw,
                                    const vector<pair<int,int>>& Evw) {
    TropVal best{false, 0};
    for (auto [u, v] : Euv)
        for (auto [u2, w] : Euw) if (u == u2)
            for (auto [v1, w1] : Evw)
                if (v1 <= v && w <= w1) {
                    int64_t dv = checked_sub_i64(v, v1, "opp_exact dv");
                    int64_t dw = checked_sub_i64(w1, w, "opp_exact dw");
                    int64_t slack = checked_add_i64(dv, dw, "opp_exact slack");
                    best = tv_max(best, tv_of(checked_sub_i64(0, slack, "opp_exact neg")));
                }
    return best;
}

static TropVal verify_opp_c4_trop_1call(int nv, const vector<pair<int,int>>& Euv,
                                        const vector<pair<int,int>>& Euw,
                                        const vector<pair<int,int>>& Evw) {
    require_tri_inputs(nv, Euv, Evw, {}, "verify_opp_c4_trop_1call");
    require_edge_list_bounds(nv, Euw, "verify_opp_c4_trop_1call Euw");
    struct KIv { int k, s, e; int64_t w; };
    vector<KIv> R0, R2; vector<Iv> R1, R3;
    for (auto [u, v] : Euv) R0.push_back({u, 2 * v, 2 * v + 1, -(int64_t)v});
    for (auto [u, w] : Euw) R2.push_back({u, 2 * nv + 2 * w, 2 * nv + 2 * w + 1, (int64_t)w});
    for (auto [v1, w1] : Evw) R1.push_back({2 * v1, 2 * nv + 2 * w1 + 1, (int64_t)v1 - (int64_t)w1});
    R3.push_back({-10, 4 * nv + 10, 0});
    TropVal best{false, 0};
    for (auto& a : R0) for (auto& c : R2) if (a.k == c.k)
        for (auto& b : R1) if (max(a.s, b.s) < min(a.e, b.e) && max(b.s, c.s) < min(b.e, c.e))
            for (auto& d : R3) if (max(c.s, d.s) < min(c.e, d.e) && max(d.s, a.s) < min(d.e, a.e)) {
                int64_t wsum = checked_add_i64(checked_add_i64(a.w, b.w, "opp_trop s1"),
                                               checked_add_i64(c.w, d.w, "opp_trop s2"), "opp_trop sum");
                best = tv_max(best, tv_of(wsum));
            }
    return best;
}

// Circular-arc overlap on S^1 = R / L*Z. Contract: only non-degenerate arcs s != e are allowed.
static inline bool circ_ov(int s1, int e1, int s2, int e2, int L) {
    if (s1 == e1 || s2 == e2) die("circ_ov contract violation: degenerate arc s == e");
    auto segs = [&](int s, int e) {
        vector<pair<int,int>> out;
        if (s < e) out.push_back({s, e});
        else { out.push_back({s, L}); out.push_back({0, e}); }
        return out;
    };
    auto a = segs(s1, e1), b = segs(s2, e2);
    for (auto& x : a) for (auto& y : b)
        if (max(x.first, y.first) < min(x.second, y.second)) return true;
    return false;
}

static int64_t verify_circ_c4_1324(int M, const vector<pair<int,int>>& BL, const vector<pair<int,int>>& TL,
                                     const vector<pair<int,int>>& BR, const vector<pair<int,int>>& TR,
                                     int64_t& exact_out) {
    if (!valid_circ_M(M)) die("M out of safe bounds in verify_circ_c4_1324");
    auto chk = [&](const vector<pair<int,int>>& P) {
        for (auto [x, y] : P) {
            if (x < 1 || x >= M || y < 1 || y >= M)
                die("Point coordinate out of [1, M-1] in verify_circ_c4_1324");
        }
    };
    chk(BL); chk(TL); chk(BR); chk(TR);
    int64_t exact = 0;
    for (auto [x1, y1] : BL) for (auto [x2, y2] : TL) if (x1 < x2)
        for (auto [x4, y4] : TR) if (y2 < y4)
            for (auto [x3, y3] : BR) if (x3 < x4 && y1 < y3)
                exact = checked_add_i64(exact, 1, "verify_circ_c4_1324 exact");
    exact_out = exact;
    const int L = 8 * M;
    vector<pair<int,int>> A1, A2, A4, A3;
    for (auto [x1, y1] : BL) A1.push_back({x1, 2 * M - y1});
    for (auto [x3, y3] : BR) A3.push_back({2 * M - y3, 4 * M - x3});
    for (auto [x4, y4] : TR) A4.push_back({4 * M - x4, 6 * M + y4});
    for (auto [x2, y2] : TL) A2.push_back({6 * M + y2, x2});
    int64_t c4 = 0;
    for (auto& a1 : A1) for (auto& a2 : A2) if (circ_ov(a1.first, a1.second, a2.first, a2.second, L))
        for (auto& a4 : A4) if (circ_ov(a2.first, a2.second, a4.first, a4.second, L))
            for (auto& a3 : A3)
                if (circ_ov(a4.first, a4.second, a3.first, a3.second, L) &&
                    circ_ov(a3.first, a3.second, a1.first, a1.second, L))
                    c4 = checked_add_i64(c4, 1, "verify_circ_c4_1324 c4");
    return c4;
}

static TropVal circ_c4_trop_exact_bf(const vector<pair<int,int>>& Euv,
                                     const vector<pair<int,int>>& Evw,
                                     const vector<pair<int,int>>& Ewu) {
    TropVal best{false, 0};
    for (auto [u1, v1] : Euv)
        for (auto [v2, w2] : Evw) if (v2 <= v1)
            for (auto [w3, u3] : Ewu)
                if (w3 <= w2 && u1 <= u3) {
                    int64_t dv = checked_sub_i64(v1, v2, "circ_exact dv");
                    int64_t dw = checked_sub_i64(w2, w3, "circ_exact dw");
                    int64_t du = checked_sub_i64(u3, u1, "circ_exact du");
                    int64_t slack = checked_add_i64(checked_add_i64(dv, dw, "circ_exact s1"), du, "circ_exact s2");
                    best = tv_max(best, tv_of(checked_sub_i64(0, slack, "circ_exact neg")));
                }
    return best;
}

// Theorem 4B.2 1-Call Weighted Tropical Sparse Triangle -> Circular-Arc C4 on S^1 (L = 8n + 4)
static TropVal verify_circ_c4_trop_1call(int nv, const vector<pair<int,int>>& Euv,
                                           const vector<pair<int,int>>& Evw,
                                           const vector<pair<int,int>>& Ewu) {
    require_tri_inputs(nv, Euv, Evw, Ewu, "verify_circ_c4_trop_1call");
    const int L = 8 * nv + 4;
    vector<Iv> A0, A1, A2, A3;
    for (auto [u1, v1] : Euv) A0.push_back({2 * u1 - 1, 2 * nv + 2 * v1, (int64_t)u1 - (int64_t)v1});
    for (auto [v2, w2] : Evw) A1.push_back({2 * nv + 2 * v2 - 1, 4 * nv + 2 * w2, (int64_t)v2 - (int64_t)w2});
    for (auto [w3, u3] : Ewu) A2.push_back({4 * nv + 2 * w3 - 1, 6 * nv + 2 * u3, (int64_t)w3 - (int64_t)u3});
    for (int x = 1; x <= nv; ++x) A3.push_back({6 * nv + 2 * x - 1, 2 * x, 0});
    TropVal best{false, 0};
    for (auto& a0 : A0) for (auto& a1 : A1) if (circ_ov(a0.s, a0.e, a1.s, a1.e, L))
        for (auto& a2 : A2) if (circ_ov(a1.s, a1.e, a2.s, a2.e, L))
            for (auto& a3 : A3)
                if (circ_ov(a2.s, a2.e, a3.s, a3.e, L) && circ_ov(a3.s, a3.e, a0.s, a0.e, L)) {
                    int64_t wsum = checked_add_i64(checked_add_i64(a0.w, a1.w, "circ_trop s1"),
                                                   checked_add_i64(a2.w, a3.w, "circ_trop s2"), "circ_trop sum");
                    best = tv_max(best, tv_of(wsum));
                }
    return best;
}

int main() {
    int grand_trials = 0, grand_fails = 0;
    auto report = [&](const string& tag, const string& desc, int fails, int trials) {
        grand_trials += trials;
        grand_fails += fails;
        cout << "[" << tag << "] " << desc << ": fails=" << fails << "/" << trials << "\n";
        if (fails != 0) die(tag + " had failures!");
    };

    // ------------------------------------------------------------------------
    // 1. Exact Isomorphism Enumeration of ALL 143 Connected Graphs (|V|<=6)
    //    and ALL 56 Two-Connected 6-Vertex Graphs + Tarjan BCT Coverage Audit
    // ------------------------------------------------------------------------
    struct ClassifiedGraph {
        Graph g;
        uint64_t canon;
        bool two_conn;
        bool p4;
        bool p3k1;
        CoreWitness cw;
    };
    vector<ClassifiedGraph> all143;
    int counts_by_n[7] = {};
    for (int n = 1; n <= 6; ++n) {
        int m_pairs = n * (n - 1) / 2;
        set<uint64_t> seen;
        for (int mask = 0; mask < (1 << m_pairs); ++mask) {
            if (__builtin_popcount((unsigned)mask) < n - 1) continue;
            vector<pair<int, int>> es;
            int bit = 0;
            for (int i = 0; i < n; ++i)
                for (int j = i + 1; j < n; ++j) {
                    if ((mask >> bit) & 1) es.push_back({i, j});
                    bit++;
                }
            Graph g = make_graph(n, es);
            if (!is_connected(g)) continue;
            uint64_t cm = canon_mask(g);
            if (seen.insert(cm).second) {
                counts_by_n[n]++;
                all143.push_back({
                    g, cm, is_2connected(g),
                    has_induced_p4(g), has_induced_p3_k1(g),
                    find_forbidden_core(g)
                });
            }
        }
    }
    if (counts_by_n[1] != 1 || counts_by_n[2] != 1 || counts_by_n[3] != 2 ||
        counts_by_n[4] != 6 || counts_by_n[5] != 21 || counts_by_n[6] != 112 ||
        (int)all143.size() != 143) {
        die("Connected graph counts for n=1..6 did not match (1,1,2,6,21,112) total=143!");
    }
    report("V3-ATLAS-143", "Exact enumeration of all 143 connected |V|<=6 graphs (1,1,2,6,21,112)", 0, 143);

    const uint64_t C4_cm  = canon_mask(make_graph(4, {{0,1},{1,2},{2,3},{3,0}}));
    const uint64_t K4e_cm = canon_mask(make_graph(4, {{0,1},{1,2},{2,3},{3,0},{0,2}}));
    const uint64_t K6_cm  = canon_mask(make_graph(6, {{0,1},{0,2},{0,3},{0,4},{0,5},
                                                      {1,2},{1,3},{1,4},{1,5},
                                                      {2,3},{2,4},{2,5},
                                                      {3,4},{3,5},{4,5}}));

    int cnt_2c6 = 0, cnt_2c6_hard = 0, cnt_2c6_easy = 0;
    int cnt_2c6_thm2 = 0, cnt_2c6_open45 = 0, cnt_2c6_open123 = 0;
    int cnt_all_hard = 0, cnt_all_easy = 0;
    int cnt_thm3_direct = 0, cnt_miss_5v2c = 0, cnt_miss_5v_k2 = 0, cnt_miss_6v2c = 0;
    int thm3_by_n[7] = {};
    map<CoreType, int> hard_by_core;
    vector<ClassifiedGraph> hard42;
    set<uint64_t> seen_open123, seen_open45;

    for (const auto& cg : all143) {
        bool is_hard = (cg.cw.type != CoreType::NONE);
        if (is_hard) {
            cnt_all_hard++;
            hard_by_core[cg.cw.type]++;
            hard42.push_back(cg);
        } else {
            cnt_all_easy++;
            if (cg.g.n == 1) {
                cnt_thm3_direct++;
                thm3_by_n[1]++;
            } else {
                auto blks = tarjan_blocks(cg.g);
                bool ok_thm3 = all_of(blks.begin(), blks.end(), [&](const Graph& b) {
                    return is_thm3_block(b, C4_cm, K4e_cm);
                });
                if (ok_thm3) {
                    cnt_thm3_direct++;
                    thm3_by_n[cg.g.n]++;
                } else {
                    if (cg.g.n == 5 && cg.two_conn && blks.size() == 1) cnt_miss_5v2c++;
                    else if (cg.g.n == 6 && !cg.two_conn && blks.size() == 2) {
                        int s0 = blks[0].n, s1 = blks[1].n;
                        if (max(s0, s1) == 5 && min(s0, s1) == 2) cnt_miss_5v_k2++;
                        else die("Unexpected 6-vtx non-2conn missing BCT block signature");
                    } else if (cg.g.n == 6 && cg.two_conn && blks.size() == 1 && cg.canon != K6_cm) {
                        cnt_miss_6v2c++;
                    } else {
                        die("Unexpected graph outside 58 + (6 + 14 + 23) decomposition");
                    }
                }
            }
        }
        if (cg.g.n == 6 && cg.two_conn) {
            cnt_2c6++;
            if (is_hard) {
                cnt_2c6_hard++;
            } else {
                cnt_2c6_easy++;
                if (!cg.p4 && !cg.p3k1) cnt_2c6_thm2++;
                else if (!cg.p4 && cg.p3k1) { cnt_2c6_open45++; seen_open45.insert(cg.canon); }
                else { cnt_2c6_open123++; seen_open123.insert(cg.canon); }
            }
        }
    }

    Graph gOpen1 = make_graph(6, {{0,1},{0,5},{1,2},{1,4},{2,3},{2,5},{3,4},{4,5}});
    Graph gOpen2 = make_graph(6, {{0,2},{0,3},{0,5},{1,2},{1,3},{2,3},{2,4},{3,4},{4,5}});
    Graph gOpen3 = make_graph(6, {{0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{2,3},{2,4},{3,4},{4,5}});
    Graph gOpen4 = make_graph(6, {{0,1},{0,2},{1,3},{1,4},{1,5},{2,3},{2,4},{2,5},{3,5},{4,5}});
    Graph gOpen5 = make_graph(6, {{0,1},{0,2},{0,3},{1,2},{1,3},{1,4},{1,5},{2,3},{2,4},{2,5},{3,5}});
    if (seen_open123 != set<uint64_t>{canon_mask(gOpen1), canon_mask(gOpen2), canon_mask(gOpen3)})
        die("Open #1..#3 canonical mismatch!");
    if (seen_open45 != set<uint64_t>{canon_mask(gOpen4), canon_mask(gOpen5)})
        die("Open #4..#5 canonical mismatch!");

    if (cnt_2c6 != 56 || cnt_2c6_hard != 32 || cnt_2c6_easy != 24 ||
        cnt_2c6_thm2 != 19 || cnt_2c6_open45 != 2 || cnt_2c6_open123 != 3 ||
        cnt_all_hard != 42 || cnt_all_easy != 101 ||
        cnt_thm3_direct != 58 || cnt_miss_5v2c != 6 || cnt_miss_5v_k2 != 14 || cnt_miss_6v2c != 23) {
        die("Partition mismatch!");
    }

    // Explicit check over all 101 HHDG-free graphs: every induced 2-connected
    // subgraph on 3, 4, or 5 vertices MUST be P4-free (cograph).
    int max_easy_p4_blocks = 0;
    int checked_sub345 = 0;
    for (const auto& cg : all143) {
        if (cg.cw.type == CoreType::NONE) {
            if (cg.g.n == 6 && cg.two_conn && cg.p4) max_easy_p4_blocks++;
            for (int sub_sz = 3; sub_sz <= min(5, cg.g.n); ++sub_sz) {
                vector<int> comb(cg.g.n, 0);
                fill(comb.end() - sub_sz, comb.end(), 1);
                do {
                    vector<int> vs;
                    for (int i = 0; i < cg.g.n; ++i) if (comb[i]) vs.push_back(i);
                    vector<pair<int,int>> sub_es;
                    for (int i = 0; i < sub_sz; ++i)
                        for (int j = i + 1; j < sub_sz; ++j)
                            if (cg.g.adj[vs[i]][vs[j]]) sub_es.push_back({i, j});
                    Graph sub = make_graph(sub_sz, sub_es);
                    checked_sub345++;
                    if (is_2connected(sub) && has_induced_p4(sub)) {
                        die("Forbidden-free graph contained a 2-connected induced-P4 subgraph of size <= 5!");
                    }
                } while (next_permutation(comb.begin(), comb.end()));
            }
        }
    }
    if (max_easy_p4_blocks != 3 || checked_sub345 == 0)
        die("Expected exactly 3 easy 6-vtx 2-conn induced-P4 graphs and >0 checked subgraphs!");
    cout << "  [V3-ATLAS-BREAKDOWN] 42 hard first-witness counts: "
         << core_name(CoreType::C5) << "=" << hard_by_core[CoreType::C5] << " "
         << core_name(CoreType::HOUSE) << "=" << hard_by_core[CoreType::HOUSE] << " "
         << core_name(CoreType::GEM) << "=" << hard_by_core[CoreType::GEM] << " "
         << core_name(CoreType::C6) << "=" << hard_by_core[CoreType::C6] << " "
         << core_name(CoreType::DOMINO) << "=" << hard_by_core[CoreType::DOMINO] << "\n";
    cout << "  [V3-BCT-CLOSURE] 101 HHDG-free = " << cnt_thm3_direct
         << " Thm3{K2,Kr,C4,K4-e} (" << thm3_by_n[1] << "," << thm3_by_n[2] << ","
         << thm3_by_n[3] << "," << thm3_by_n[4] << "," << thm3_by_n[5] << "," << thm3_by_n[6]
         << ") + " << (cnt_miss_5v2c + cnt_miss_5v_k2 + cnt_miss_6v2c)
         << " BlockClosure (" << cnt_miss_5v2c << " 5v2c + " << cnt_miss_5v_k2
         << " 5v+K2 + " << cnt_miss_6v2c << " 6v2c_nonK6); checked_3to5_subsets="
         << checked_sub345 << "\n";
    report("V3-ATLAS-24-32",
           "56 2-conn (24 vs 32), 143 total (101 vs 42 = 58 Thm3 + 43 BlockClosure), 0 3..5-vtx P4 blocks",
           0, 56);

    // ------------------------------------------------------------------------
    // 2. Adversarial Brute-Force Verification Across ALL 42 Hard Graphs
    //    (32-Call Counting + Per-Shift Oracle + BIT-EXACT Slack Tropical + m=0/n=1)
    // ------------------------------------------------------------------------
    mt19937 rng(20261125);
    {
        const int T_per_graph = 15;
        int fails_cnt = 0, total_cnt = 0;
        set<CoreType> per_shift_done;
        for (size_t gi = 0; gi < hard42.size(); ++gi) {
            const auto& cg = hard42[gi];
            for (int t = 0; t < T_per_graph; ++t) {
                int nv = (t == 0) ? 1 : ((t == 2) ? 0 : (3 + (t % 2)));
                vector<pair<int,int>> Euv, Evw, Ewu;
                if (t == 1) {
                    // Explicit single empty edge relation test
                    Euv = {{1, 1}};
                    Evw = {};
                    Ewu = {{1, 1}};
                } else if (t == 2) {
                    // Explicit truly empty m=0 instance (all edge sets empty)
                    Euv = {}; Evw = {}; Ewu = {};
                } else {
                    for (int u = 1; u <= nv; ++u) for (int v = 1; v <= nv; ++v) if (t == 0 || rng() % 3 == 0) Euv.push_back({u, v});
                    for (int v = 1; v <= nv; ++v) for (int w = 1; w <= nv; ++w) if (t == 0 || rng() % 3 == 0) Evw.push_back({v, w});
                    for (int w = 1; w <= nv; ++w) for (int u = 1; u <= nv; ++u) if (t == 0 || rng() % 3 == 0) Ewu.push_back({w, u});
                }
                int64_t ex = count_triangles_bf(nv, Euv, Evw, Ewu);
                bool check_shifts = false;
                if (t >= 3 && !per_shift_done.count(cg.cw.type)) {
                    check_shifts = true;
                    per_shift_done.insert(cg.cw.type);
                }
                int64_t got = reduce_tri_to_graph_counting(cg.g, cg.cw, nv, Euv, Evw, Ewu, check_shifts);
                if (got != ex) fails_cnt++;
                total_cnt++;
            }
        }
        if (per_shift_done.size() != 5) die("Per-shift oracle did not cover all 5 hard core types (incl. C6 & Domino)!");
        report("V3-HEREDITARY-42-CNT",
               "Corollary 3.1: 32-call Counting (all-5 per-shift & empty/m=0/n=1) across ALL 42 hard graphs",
               fails_cnt, total_cnt);
    }
    {
        const int T_per_graph = 25;
        int fails_trop = 0, total_trop = 0;
        int n_pos = 0, n_zero = 0, n_neg_hit = 0, n_neginf = 0;
        for (const auto& cg : hard42) {
            for (int t = 0; t < T_per_graph; ++t) {
                int nv = (t == 0) ? 1 : ((t == 2) ? 0 : (3 + (t % 2)));
                int denom = (t % 3 == 0) ? 5 : ((t % 3 == 1) ? 4 : 3);
                vector<pair<int,int>> Euv, Evw, Ewu;
                if (t == 1) {
                    Euv = {{1, 1}}; Evw = {}; Ewu = {{1, 1}};
                } else if (t == 2) {
                    Euv = {}; Evw = {}; Ewu = {};
                } else {
                    for (int u = 1; u <= nv; ++u) for (int v = 1; v <= nv; ++v) if (t == 0 || (int)(rng() % denom) == 0) Euv.push_back({u, v});
                    for (int v = 1; v <= nv; ++v) for (int w = 1; w <= nv; ++w) if (t == 0 || (int)(rng() % denom) == 0) Evw.push_back({v, w});
                    for (int w = 1; w <= nv; ++w) for (int u = 1; u <= nv; ++u) if (t == 0 || (int)(rng() % denom) == 0) Ewu.push_back({w, u});
                }
                bool has_tri = count_triangles_bf(nv, Euv, Evw, Ewu) > 0;
                TropVal exact_slack = tri_trop_slack_exact_bf(nv, Euv, Evw, Ewu);
                TropVal opt = reduce_tri_to_graph_trop_1call(cg.g, cg.cw, nv, Euv, Evw, Ewu);
                if (opt != exact_slack) fails_trop++;
                if ((opt.ok && opt.val == 0) != has_tri) fails_trop++;
                if (has_tri) n_pos++;
                else {
                    n_zero++;
                    if (opt.ok && opt.val < 0) n_neg_hit++;
                    if (!opt.ok) n_neginf++;
                }
                total_trop++;
            }
        }
        if (n_pos < 50 || n_zero < 100 || n_neg_hit < 30 || n_neginf < 84)
            die("V3-HEREDITARY-42-TROP distribution degenerate!");
        report("V3-HEREDITARY-42-TROP",
               "Corollary 3.1: 1-call Weighted Tropical BIT-EXACT slack across ALL 42 hard graphs (pos=" +
               to_string(n_pos) + ", zero_tri=" + to_string(n_zero) + ", neg_slack=" + to_string(n_neg_hit) +
               ", -inf=" + to_string(n_neginf) + ")",
               fails_trop, total_trop);
    }

    // ------------------------------------------------------------------------
    // 3. General C_k (k = 5, 6, 7, 8, 9) Counting & 1-Call Weighted Tropical
    //    + Lower-Bound Theorem 3C: 64-call 4-Cycle Counting -> C_{k>=6} & Domino
    // ------------------------------------------------------------------------
    for (int k : {5, 6, 7, 8, 9}) {
        int fc = 0, ft = 0;
        const int T = (k <= 6) ? 60 : 40;
        for (int t = 0; t < T; ++t) {
            int nv = (t == 0) ? 1 : (3 + (t % 2));
            int denom = (t % 2 == 0) ? 4 : 3;
            vector<pair<int,int>> Euv, Evw, Ewu;
            for (int u = 1; u <= nv; ++u) for (int v = 1; v <= nv; ++v) if (t == 0 || (int)(rng() % denom) == 0) Euv.push_back({u, v});
            for (int v = 1; v <= nv; ++v) for (int w = 1; w <= nv; ++w) if (t == 0 || (int)(rng() % denom) == 0) Evw.push_back({v, w});
            for (int w = 1; w <= nv; ++w) for (int u = 1; u <= nv; ++u) if (t == 0 || (int)(rng() % denom) == 0) Ewu.push_back({w, u});
            int64_t ex = count_triangles_bf(nv, Euv, Evw, Ewu);
            if (reduce_tri_to_ck_counting(k, nv, Euv, Evw, Ewu, t < 2) != ex) fc++;
            TropVal exact_slack = tri_trop_slack_exact_bf(nv, Euv, Evw, Ewu);
            TropVal opt = reduce_tri_to_ck_trop(k, nv, Euv, Evw, Ewu);
            if (opt != exact_slack || ((opt.ok && opt.val == 0) != (ex > 0))) ft++;
        }
        report("V3-C" + to_string(k) + "-CNT", "Lower-Bound Thm 3A: 32-call Counting -> C_" + to_string(k), fc, T);
        report("V3-C" + to_string(k) + "-TROP", "Lower-Bound Thm 3B: 1-call Exact-Slack Tropical -> C_" + to_string(k), ft, T);
    }

    {
        int f_c4 = 0, tot_c4 = 0;
        auto run_4part = [&](int t, int& nv_out, vector<pair<int,int>>& Eab, vector<pair<int,int>>& Ebc,
                             vector<pair<int,int>>& Ecd, vector<pair<int,int>>& Eda) {
            if (t == 0) {
                nv_out = 1;
                Eab = {{1,1}}; Ebc = {{1,1}}; Ecd = {{1,1}}; Eda = {{1,1}};
            } else if (t == 1) {
                nv_out = 2;
                Eab = {{1,1}}; Ebc = {}; Ecd = {{1,1}}; Eda = {{1,1}};
            } else if (t == 2) {
                nv_out = 0;
                Eab = {}; Ebc = {}; Ecd = {}; Eda = {};
            } else {
                nv_out = 2 + (t % 2);
                for (int a = 1; a <= nv_out; ++a) for (int b = 1; b <= nv_out; ++b) if (rng() % 3 == 0) Eab.push_back({a, b});
                for (int b = 1; b <= nv_out; ++b) for (int c = 1; c <= nv_out; ++c) if (rng() % 3 == 0) Ebc.push_back({b, c});
                for (int d = 1; d <= nv_out; ++d) for (int c = 1; c <= nv_out; ++c) if (rng() % 3 == 0) Ecd.push_back({d, c});
                for (int a = 1; a <= nv_out; ++a) for (int d = 1; d <= nv_out; ++d) if (rng() % 3 == 0) Eda.push_back({a, d});
            }
        };
        for (int k : {6, 7, 8, 9}) {
            for (int t = 0; t < 20; ++t) {
                int nv = 0;
                vector<pair<int,int>> Eab, Ebc, Ecd, Eda;
                run_4part(t, nv, Eab, Ebc, Ecd, Eda);
                int64_t ex = count_4partite_ordered_c4_bf(nv, Eab, Ebc, Ecd, Eda);
                if (reduce_c4_to_ck_counting(k, nv, Eab, Ebc, Ecd, Eda, t < 5) != ex) f_c4++;
                tot_c4++;
            }
        }
        // Also test hereditary lifts for C6, Domino, and 7-vertex C6+pendant, Domino+pendant, C7
        vector<Graph> c4_lift_targets = {
            make_graph(6, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0}}),              // C6
            make_graph(6, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{1,4}}),        // Domino
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{0,6}}),        // C6 + pendant
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{1,4},{2,6}}),  // Domino + pendant
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,6},{6,0}})         // C7
        };
        for (const Graph& G : c4_lift_targets) {
            CoreWitness cw = find_forbidden_core(G);
            if (cw.type != CoreType::C6 && cw.type != CoreType::DOMINO && cw.type != CoreType::C7)
                die("Expected C6/Domino/C7 core witness for Theorem 3C lift!");
            for (int t = 0; t < 16; ++t) {
                int nv = 0;
                vector<pair<int,int>> Eab, Ebc, Ecd, Eda;
                run_4part(t, nv, Eab, Ebc, Ecd, Eda);
                int64_t ex = count_4partite_ordered_c4_bf(nv, Eab, Ebc, Ecd, Eda);
                if (reduce_c4_to_graph_counting(G, cw, nv, Eab, Ebc, Ecd, Eda, t < 5) != ex) f_c4++;
                tot_c4++;
            }
        }
        // Boundary & counterexample tests for 4-partite #C4^{ord}(G) vs unlayered #C4:
        // (1) Boundary example: E_AB={a1,a2}x{b1,b2}, b1c, cd, da3 (connected, non-empty,
        //     unlayered #C4=1 inside E_AB, but 4-partite #C4^{ord}(G)=0).
        // (2) Mixed: add (a1, d) so #C4^{ord}=1 while internal E_AB C4 still does not enter #C4^{ord}.
        // (3) Mixed: add (b2, c) and (a2, d) as well so #C4^{ord}=4 (plus internal E_AB C4).
        // (4) Asymmetric dense 4-partite boundary with unequal degrees (#C4^{ord} = 3).
        // (5) Complete 4-partite K_{2,2,2,2} boundary (#C4^{ord} = 2^4 = 16).
        struct FourPartCase {
            int nv;
            vector<pair<int,int>> Eab, Ebc, Ecd, Eda;
            int64_t expected_ord;
        };
        vector<FourPartCase> cex_cases = {
            {3, {{1,1},{1,2},{2,1},{2,2}}, {{1,1}}, {{1,1}}, {{3,1}}, 0},
            {3, {{1,1},{1,2},{2,1},{2,2}}, {{1,1}}, {{1,1}}, {{3,1},{1,1}}, 1},
            {3, {{1,1},{1,2},{2,1},{2,2}}, {{1,1},{2,1}}, {{1,1}}, {{3,1},{1,1},{2,1}}, 4},
            {3, {{1,1},{1,2},{2,1},{2,2},{3,3}}, {{1,1},{2,2},{3,3}}, {{1,1},{2,2},{2,3}}, {{1,1},{2,2},{3,2}}, 3},
            {2, {{1,1},{1,2},{2,1},{2,2}}, {{1,1},{1,2},{2,1},{2,2}}, {{1,1},{1,2},{2,1},{2,2}}, {{1,1},{1,2},{2,1},{2,2}}, 16},
        };
        for (const auto& fc : cex_cases) {
            if (count_4partite_ordered_c4_bf(fc.nv, fc.Eab, fc.Ebc, fc.Ecd, fc.Eda) != fc.expected_ord)
                die("4-partite counterexample oracle expectation mismatch!");
            for (int k : {6, 7, 8, 9}) {
                if (reduce_c4_to_ck_counting(k, fc.nv, fc.Eab, fc.Ebc, fc.Ecd, fc.Eda, true) != fc.expected_ord)
                    f_c4++;
                tot_c4++;
            }
            for (const Graph& G : c4_lift_targets) {
                CoreWitness cw = find_forbidden_core(G);
                if (reduce_c4_to_graph_counting(G, cw, fc.nv, fc.Eab, fc.Ebc, fc.Ecd, fc.Eda, true) != fc.expected_ord)
                    f_c4++;
                tot_c4++;
            }
        }
        report("V3-C4TO6-CNT",
               "Lower-Bound Thm 3C: 64-call 4-Partite #C4^{ord} -> C_{6..9}, Domino, 6/7-vtx lifts & counterexamples (incl. per-shift & m=0)",
               f_c4, tot_c4);

        // Linear-time reduction from general uncolored undirected #C4(H) to #C4^{ord}(G_H)
        int f_unc = 0, tot_unc = 0;
        struct UndirCase {
            int nH;
            vector<pair<int,int>> edges;
            int64_t expected_c4;
        };
        vector<UndirCase> undir_cases = {
            // H_cex (vertices 0=a1,1=a2,2=a3,3=b1,4=b2,5=c,6=d): unlayered #C4 = 1
            {7, {{0,3},{0,4},{1,3},{1,4},{3,5},{5,6},{6,2}}, 1},
            // H_cex + (d, a1): unlayered #C4 = 2 ({a1,a2,b1,b2} plus {a1,b1,c,d})
            {7, {{0,3},{0,4},{1,3},{1,4},{3,5},{5,6},{6,2},{6,0}}, 2},
            // Non-4-partite clique K5 (chi=5, #C4 = C(5,4)*3 = 15)
            {5, {{0,1},{0,2},{0,3},{0,4},{1,2},{1,3},{1,4},{2,3},{2,4},{3,4}}, 15},
            // Non-4-cycle odd cycle C5 (#C4 = 0)
            {5, {{0,1},{1,2},{2,3},{3,4},{4,0}}, 0},
            // Clique K4 (#C4 = 3)
            {4, {{0,1},{0,2},{0,3},{1,2},{1,3},{2,3}}, 3},
            // Triangle K3 (#C4 = 0)
            {3, {{0,1},{1,2},{0,2}}, 0},
            // Bipartite K_{2,3} (#C4 = C(2,2)*C(3,2) = 3)
            {5, {{0,2},{0,3},{0,4},{1,2},{1,3},{1,4}}, 3},
            // Open #1 (K_{3,3}-e, #C4 = 5)
            {6, {{0,1},{0,5},{1,2},{1,4},{2,3},{2,5},{3,4},{4,5}}, 5},
            // Star K_{1,4} (#C4 = 0)
            {5, {{0,1},{0,2},{0,3},{0,4}}, 0},
            // C4 + isolated vertices (n=6, m=4, #C4 = 1)
            {6, {{1,2},{2,4},{4,5},{5,1}}, 1},
            // Empty graph (n=4, m=0, #C4 = 0)
            {4, {}, 0},
        };
        for (size_t ui = 0; ui < undir_cases.size(); ++ui) {
            const auto& uc = undir_cases[ui];
            int64_t ex = count_uncolored_c4_bf(uc.nH, uc.edges);
            if (ex != uc.expected_c4) die("Uncolored #C4(H) oracle mismatch on fixture!");
            // Test C6 (with per-shift on first 6 fixtures), Domino lift, and C7 lift
            if (reduce_uncolored_c4_via_thm3c(nullptr, nullptr, 6, uc.nH, uc.edges, ui < 6) != ex) f_unc++;
            tot_unc++;
            for (size_t li : {size_t(1), size_t(4)}) { // Domino and C7
                CoreWitness cw = find_forbidden_core(c4_lift_targets[li]);
                if (reduce_uncolored_c4_via_thm3c(&c4_lift_targets[li], &cw, 0, uc.nH, uc.edges, ui == 0) != ex)
                    f_unc++;
                tot_unc++;
            }
        }
        // Random simple undirected graphs (n=3..6, varied sparsity) via C6, Domino, C7
        for (int t = 0; t < 18; ++t) {
            int nH = 3 + (t % 4);
            int pct = (t % 3 == 0) ? 35 : ((t % 3 == 1) ? 55 : 70);
            vector<pair<int,int>> edges;
            for (int u = 0; u < nH; ++u)
                for (int v = u + 1; v < nH; ++v)
                    if ((int)(rng() % 100) < pct) edges.push_back({u, v});
            int64_t ex = count_uncolored_c4_bf(nH, edges);
            if (reduce_uncolored_c4_via_thm3c(nullptr, nullptr, 6, nH, edges, t < 2) != ex) f_unc++;
            tot_unc++;
            const Graph& gDom = c4_lift_targets[1];
            CoreWitness cwDom = find_forbidden_core(gDom);
            if (reduce_uncolored_c4_via_thm3c(&gDom, &cwDom, 0, nH, edges, false) != ex) f_unc++;
            tot_unc++;
        }
        report("V3-C4-UNCOLORED",
               "Thm 3C linear reduction from general uncolored #C4(H) via G_H & closed-4-walk formula (incl. H_cex, K5, C5, K4, K23, K14, m=0)",
               f_unc, tot_unc);
    }

    // ------------------------------------------------------------------------
    // 4. Opposite-Key C4 & Circular-Arc C4 (Counting + Exact-Slack Tropical)
    // ------------------------------------------------------------------------
    {
        int f_opp_cnt = 0, f_opp_trop = 0, f_circ_1324 = 0, f_circ_hi = 0, f_circ_trop = 0;
        int opp_pos = 0, opp_neg = 0, circ_pos = 0, circ_neg = 0;
        const int T = 250;
        for (int t = 0; t < T; ++t) {
            int nv = (t == 0) ? 1 : ((t == 2) ? 0 : (4 + (t % 4)));
            int denom = (t % 3 == 0) ? 5 : ((t % 3 == 1) ? 4 : 3);
            vector<pair<int,int>> Euv, Evw, Ewu, Euw;
            if (t == 1) {
                Euv = {{1, 1}}; Evw = {}; Ewu = {{1, 1}}; Euw = {{1, 1}};
            } else if (t == 2) {
                Euv = {}; Evw = {}; Ewu = {}; Euw = {};
            } else {
                for (int u = 1; u <= nv; ++u) for (int v = 1; v <= nv; ++v) if (t == 0 || (int)(rng() % denom) == 0) Euv.push_back({u, v});
                for (int v = 1; v <= nv; ++v) for (int w = 1; w <= nv; ++w) if (t == 0 || (int)(rng() % denom) == 0) Evw.push_back({v, w});
                for (int w = 1; w <= nv; ++w) for (int u = 1; u <= nv; ++u) if (t == 0 || (int)(rng() % denom) == 0) { Ewu.push_back({w, u}); Euw.push_back({u, w}); }
            }
            int64_t tri = count_triangles_bf(nv, Euv, Evw, Ewu);
            bool has_tri = tri > 0;

            if (verify_opp_c4_counting(nv, Euv, Euw, Evw) != tri) f_opp_cnt++;
            TropVal exact_opp = opp_c4_trop_exact_bf(Euv, Euw, Evw);
            TropVal to = verify_opp_c4_trop_1call(nv, Euv, Euw, Evw);
            if (has_tri) opp_pos++;
            if (!has_tri && to.ok && to.val < 0) opp_neg++;
            if (to != exact_opp || ((to.ok && to.val == 0) != has_tri)) f_opp_trop++;

            TropVal exact_circ = circ_c4_trop_exact_bf(Euv, Evw, Ewu);
            TropVal tc = verify_circ_c4_trop_1call(nv, Euv, Evw, Ewu);
            if (has_tri) circ_pos++;
            if (!has_tri && tc.ok && tc.val < 0) circ_neg++;
            if (tc != exact_circ || ((tc.ok && tc.val == 0) != has_tri)) f_circ_trop++;

            int M = 20;
            auto gp_full = [&](int m) { vector<pair<int,int>> P; for (int i=0;i<m;++i) P.push_back({1+(int)(rng()%(M-1)), 1+(int)(rng()%(M-1))}); return P; };
            auto gp_hi   = [&](int m) { vector<pair<int,int>> P; for (int i=0;i<m;++i) P.push_back({11+(int)(rng()%9), 11+(int)(rng()%9)}); return P; };
            int64_t ex1 = 0, ex2 = 0;
            int64_t got1 = verify_circ_c4_1324(M, gp_full(6), gp_full(6), gp_full(6), gp_full(6), ex1);
            if (got1 != ex1) f_circ_1324++;
            int64_t got2 = verify_circ_c4_1324(M, gp_hi(6), gp_hi(6), gp_hi(6), gp_hi(6), ex2);
            if (got2 != ex2) f_circ_hi++;
        }
        if (opp_pos < 40 || opp_neg < 15 || circ_pos < 40 || circ_neg < 15) die("Predicate/Circ Trop distribution degenerate!");
        report("V3-OPP-C4-CNT", "Sparse Tri -> 4-call Unweighted C4(R0.k=R2.k)", f_opp_cnt, T);
        report("V3-OPP-C4-TROP", "Thm 4B.1: Sparse Tri -> 1-call Exact-Slack Tropical C4(R0.k=R2.k) (pos=" +
               to_string(opp_pos) + ", neg_hit=" + to_string(opp_neg) + ")", f_opp_trop, T);
        report("V3-CIRC-C4-1324a", "4-Partite 1324_4 -> 1-call Circular-Arc C4 (L=8M full)", f_circ_1324, T);
        report("V3-CIRC-C4-1324b", "4-Partite 1324_4 -> 1-call Circular-Arc C4 (L=8M adversarial x+y>M)", f_circ_hi, T);
        report("V3-CIRC-C4-TROP", "Thm 4B.2: Sparse Tri -> 1-call Exact-Slack Tropical Circular-Arc C4 (L=8n+4, pos=" +
               to_string(circ_pos) + ", neg_hit=" + to_string(circ_neg) + ")", f_circ_trop, T);
    }

    // ------------------------------------------------------------------------
    // 5. 7-Vertex Bandelt-Mulder HHDG-Free Frontier & Arbitrary-k Core Lifting
    // ------------------------------------------------------------------------
    {
        // Depth-4 7-vertex cograph ((K2 + K1) vee K1 + K1) vee K2
        Graph cog7 = make_graph(7, {
            {0,1},{0,3},{1,3},{2,3},
            {0,5},{1,5},{2,5},{3,5},{4,5},
            {0,6},{1,6},{2,6},{3,6},{4,6},{5,6}
        });
        if (has_induced_p4(cog7) || find_forbidden_core(cog7).type != CoreType::NONE)
            die("7-vtx Depth-4 cograph failed P4-free/core-free check!");

        // Representative 19 two-connected HHDG-free induced-P4 7-vertex graphs (from k=7 census)
        const vector<vector<pair<int,int>>> hhdg19_edges = {
            {{0,3},{0,4},{1,2},{1,3},{1,4},{2,5},{3,5},{3,6},{4,5},{4,6}},
            {{0,5},{0,6},{1,5},{1,6},{2,3},{2,5},{2,6},{3,4},{4,5},{4,6},{5,6}},
            {{0,3},{0,4},{1,3},{1,4},{1,5},{1,6},{2,3},{2,4},{2,5},{2,6},{3,4}},
            {{0,3},{0,4},{1,2},{1,5},{1,6},{2,5},{2,6},{3,5},{3,6},{4,5},{4,6}},
            {{0,1},{0,3},{0,4},{1,2},{1,5},{2,3},{2,4},{3,5},{3,6},{4,5},{4,6}},
            {{0,1},{0,4},{1,2},{1,4},{1,5},{2,3},{2,4},{2,5},{2,6},{3,5},{4,5},{5,6}},
            {{0,5},{0,6},{1,3},{1,4},{2,3},{2,4},{2,5},{2,6},{3,5},{3,6},{4,5},{4,6}},
            {{0,1},{0,2},{0,3},{1,2},{1,4},{1,5},{1,6},{2,4},{2,5},{2,6},{3,5},{4,6}},
            {{0,1},{0,3},{0,4},{1,2},{1,5},{2,3},{2,4},{3,4},{3,5},{3,6},{4,5},{4,6}},
            {{0,5},{0,6},{1,2},{1,5},{1,6},{2,3},{2,4},{3,4},{3,5},{3,6},{4,5},{4,6}},
            {{0,5},{0,6},{1,2},{1,3},{1,4},{2,3},{2,4},{3,5},{3,6},{4,5},{4,6},{5,6}},
            {{0,5},{0,6},{1,3},{1,4},{2,3},{2,4},{2,5},{2,6},{3,5},{3,6},{4,5},{4,6},{5,6}},
            {{0,5},{0,6},{1,2},{1,5},{1,6},{2,3},{2,4},{3,4},{3,5},{3,6},{4,5},{4,6},{5,6}},
            {{0,1},{0,2},{0,5},{1,2},{1,3},{1,4},{1,5},{2,5},{3,4},{3,5},{3,6},{4,5},{4,6}},
            {{0,1},{0,3},{0,4},{0,5},{1,2},{1,5},{2,3},{2,4},{2,5},{3,5},{3,6},{4,5},{4,6}},
            {{0,1},{0,2},{0,3},{0,4},{0,6},{1,2},{1,3},{1,4},{2,3},{2,4},{2,5},{3,4},{3,5},{4,6}},
            {{0,5},{0,6},{1,2},{1,3},{1,4},{2,4},{2,5},{2,6},{3,4},{3,5},{3,6},{4,5},{4,6},{5,6}},
            {{0,1},{0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{1,4},{1,5},{2,3},{2,4},{2,5},{3,6},{4,6}},
            {{0,1},{0,3},{0,4},{0,5},{0,6},{1,5},{1,6},{2,3},{2,4},{3,4},{3,5},{3,6},{4,5},{4,6},{5,6}}
        };
        set<uint64_t> seen19;
        for (const auto& es : hhdg19_edges) {
            Graph g = make_graph(7, es);
            if (!is_2connected(g) || !has_induced_p4(g)) die("Expected 2-connected induced-P4 7-vtx graph!");
            if (find_forbidden_core(g).type != CoreType::NONE) die("HHDG-free 7-vtx graph matched a forbidden core!");
            seen19.insert(canon_mask(g));
        }
        if (seen19.size() != 19) die("Expected 19 distinct canonical 7-vtx 2-conn HHDG-free P4 graphs!");

        // Also test 7-vertex hereditary lifting across ALL 6 minimal cores {C5, House, Gem, C6, Domino, C7}
        vector<Graph> k7_hard_reps = {
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,0},{0,5},{0,6}}),                // C5 + 2 pendants
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,0},{1,4},{0,5},{2,6}}),          // House + 2 pendants
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,0},{1,4},{1,3},{0,5},{2,6}}),    // Gem + 2 pendants
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{0,6}}),                // C6 + pendant
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{1,4},{2,6}}),          // Domino + pendant
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,6},{6,0}})                 // C7
        };
        int f7 = 0, t7 = 0;
        for (size_t idx = 0; idx < k7_hard_reps.size(); ++idx) {
            CoreWitness cw = find_forbidden_core(k7_hard_reps[idx]);
            if (cw.type == CoreType::NONE) die("Expected forbidden core in 7-vtx representative!");
            for (int t = 0; t < 10; ++t) {
                int nv = 3 + (t % 2);
                vector<pair<int,int>> Euv, Evw, Ewu;
                for (int u = 1; u <= nv; ++u) for (int v = 1; v <= nv; ++v) if (rng() % 3 == 0) Euv.push_back({u, v});
                for (int v = 1; v <= nv; ++v) for (int w = 1; w <= nv; ++w) if (rng() % 3 == 0) Evw.push_back({v, w});
                for (int w = 1; w <= nv; ++w) for (int u = 1; u <= nv; ++u) if (rng() % 3 == 0) Ewu.push_back({w, u});
                int64_t ex = count_triangles_bf(nv, Euv, Evw, Ewu);
                if (reduce_tri_to_graph_counting(k7_hard_reps[idx], cw, nv, Euv, Evw, Ewu, t == 0) != ex) f7++;
                TropVal sl = tri_trop_slack_exact_bf(nv, Euv, Evw, Ewu);
                if (reduce_tri_to_graph_trop_1call(k7_hard_reps[idx], cw, nv, Euv, Evw, Ewu) != sl) f7++;
                t7 += 2;
            }
        }
        report("V3-V7-HHDG-FRONTIER",
               "Depth-4 cograph + 19 representative 2-conn HHDG-free P4 7-vtx (k=7 census) & 6x7-vtx core lifts (CNT+per-shift+TROP)",
               f7, 20 + t7);
    }

    // ------------------------------------------------------------------------
    // 6. Explicit Arithmetic / Coordinate Overflow & All-Empty m=0 Guards
    // ------------------------------------------------------------------------
    {
        int fg = 0, tg = 0;
        int64_t tmp = 0;
        if (try_add_i64(INT64_MAX, 1, tmp)) fg++;
        tg++;
        if (try_sub_i64(INT64_MIN, 1, tmp)) fg++;
        tg++;
        if (try_mul_i64(INT64_MAX, 2, tmp)) fg++;
        tg++;
        if (!try_add_i64(INT64_MAX - 1, 1, tmp) || tmp != INT64_MAX) fg++;
        tg++;
        if (valid_lower_nv(214748363)) fg++; // would overflow 10 * nv + 20 in 32-bit int
        tg++;
        if (valid_lower_nv(-1)) fg++;
        tg++;
        if (!valid_lower_nv(MAX_LOWER_NV)) fg++;
        tg++;
        if (valid_circ_M(0) || valid_circ_M(268435456)) fg++; // 8 * M would overflow int
        tg++;
        // True all-empty m=0 with positive nv = 3 across all 6 core lifts & C4 reductions
        vector<Graph> all6_cores = {
            make_graph(5, {{0,1},{1,2},{2,3},{3,4},{4,0}}),
            make_graph(5, {{0,1},{1,2},{2,3},{3,4},{4,0},{1,4}}),
            make_graph(5, {{0,1},{1,2},{2,3},{3,4},{4,0},{1,4},{1,3}}),
            make_graph(6, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0}}),
            make_graph(6, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,0},{1,4}}),
            make_graph(7, {{0,1},{1,2},{2,3},{3,4},{4,5},{5,6},{6,0}})
        };
        vector<pair<int,int>> emptyE;
        for (const Graph& G : all6_cores) {
            CoreWitness cw = find_forbidden_core(G);
            if (reduce_tri_to_graph_counting(G, cw, 3, emptyE, emptyE, emptyE, true) != 0) fg++;
            if (reduce_tri_to_graph_trop_1call(G, cw, 3, emptyE, emptyE, emptyE).ok) fg++;
            tg += 2;
            if (cw.type == CoreType::C6 || cw.type == CoreType::DOMINO || cw.type == CoreType::C7) {
                if (reduce_c4_to_graph_counting(G, cw, 3, emptyE, emptyE, emptyE, emptyE, true) != 0) fg++;
                if (reduce_uncolored_c4_via_thm3c(&G, &cw, 0, 3, emptyE, true) != 0) fg++;
                tg += 2;
            }
        }
        if (verify_opp_c4_counting(3, emptyE, emptyE, emptyE) != 0) fg++;
        if (verify_opp_c4_trop_1call(3, emptyE, emptyE, emptyE).ok) fg++;
        if (verify_circ_c4_trop_1call(3, emptyE, emptyE, emptyE).ok) fg++;
        int64_t ex_emp = 99;
        if (verify_circ_c4_1324(4, emptyE, emptyE, emptyE, emptyE, ex_emp) != 0 || ex_emp != 0) fg++;
        tg += 4;
        report("V3-LOWER-GUARDS",
               "Overflow traps (INT64_MAX/nv=214748363/8*M) & true all-empty m=0 guards across all reductions",
               fg, tg);
    }

    cout << "\n[SUMMARY] total_trials=" << grand_trials << " total_failures=" << grand_fails << "\n";
    return grand_fails == 0 ? 0 : 1;
}
