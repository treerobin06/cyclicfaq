#!/usr/bin/env python3
"""
CyclicFAQ-v3 Complete Graph Atlas & Lower-Bound Gadget Searcher
-----------------------------------------------------------------
1. Exact isomorphism atlas of all 143 connected graphs on |V| <= 6
   and all 56 two-connected graphs on |V| = 6, verifying:
     - Zero-gap HHDG-free vs induced-core partition:
         101/143 (24/56) {C5, House, Gem, C6, Domino}-free
          42/143 (32/56) containing an induced core in {C5, House, Gem, C6, Domino}
     - Exact Theorem 3 {K2, Kr, C4, K4-e} vs Semiring Block-Closure split:
         58/101 directly covered by Theorem 3 BCT;
         43/101 = 6 (5v 2-conn cograph) + 14 (5v+K2 pendant) + 23 (6v 2-conn non-K6).
2. Systematic finite-template interval-gadget reduction search across:
     - Positive controls: C5, House, Gem, C6, Domino, C7
     - Open #1 (K_{3,3}-e, m=8), Open #2 (m=9), Open #3 (m=10)
     - 7-vertex Depth-4 cograph: ((K2 + K1) vee K1 + K1) vee K2
   Searching within zone-separated templates (unit / prefix / suffix / constant):
     (a) Sparse Triangle (E_uv, E_vw, E_wu) -> 1-Call Weighted Tropical & Counting
     (b) 4-Partite 1324_4 / Sparse 4-Cycle -> Skeletons & Counting Witness
     (c) Note on 2-Relation BMM / 2D Dominance (reduces to (a)/(b) or O(N log N))
   SCOPE DISCLAIMER: Zero template hits rule out reductions only within the tested
   search space (single source role per vertex, fixed zone-disjoint connectivity
   filtering, <=24/<=12 BFS candidate skeletons, small-domain regression fitting);
   upper-bound tractability is proved solely by the constructive O_H(N log(2+N))
   semiring algorithms in theory/upper_bounds.md.
3. Exact verification of Theorem 4B 1-call Weighted Tropical closures (plus
   Counting) for Opposite-Key C4 (R0.k = R2.k) and Circular-Arc C4 on S^1 (L = 8n+4
   & L = 8M), including exact slack-sum matching and empty-part / n=1 edge cases.
"""

import itertools
from collections import defaultdict, Counter
import numpy as np

# ============================================================================
# 1. Exact Graph Isomorphism & Atlas Classification
# ============================================================================

def adj_from_edges(n, edges):
    adj = [set() for _ in range(n)]
    for u, v in edges:
        adj[u].add(v)
        adj[v].add(u)
    return adj

def is_connected(n, adj):
    if n <= 1:
        return True
    vis = {0}
    q = [0]
    while q:
        u = q.pop()
        for v in adj[u]:
            if v not in vis:
                vis.add(v)
                q.append(v)
    return len(vis) == n

def is_2connected(n, adj):
    if n < 3 or not is_connected(n, adj):
        return False
    for skip in range(n):
        rem = [i for i in range(n) if i != skip]
        vis = {rem[0]}
        q = [rem[0]]
        while q:
            u = q.pop()
            for v in adj[u]:
                if v != skip and v not in vis:
                    vis.add(v)
                    q.append(v)
        if len(vis) != n - 1:
            return False
    return True

def canon_graph(n, adj):
    sigs = [(len(adj[u]), tuple(sorted(len(adj[v]) for v in adj[u]))) for u in range(n)]
    groups = defaultdict(list)
    for u, s in enumerate(sigs):
        groups[s].append(u)
    ordered_groups = [groups[k] for k in sorted(groups.keys())]
    edges = [(u, v) for u in range(n) for v in adj[u] if u < v]
    best = None
    for prod in itertools.product(*(itertools.permutations(g) for g in ordered_groups)):
        flat = [u for g in prod for u in g]
        inv = [0] * n
        for new_i, old_u in enumerate(flat):
            inv[old_u] = new_i
        es = tuple(sorted((min(inv[u], inv[v]), max(inv[u], inv[v])) for u, v in edges))
        if best is None or es < best:
            best = es
    return best

def has_induced_p4(n, adj):
    for a, b, c, d in itertools.permutations(range(n), 4):
        if b in adj[a] and c in adj[b] and d in adj[c]:
            if c not in adj[a] and d not in adj[a] and d not in adj[b]:
                return True
    return False

def has_induced_p3_k1(n, adj):
    for a, b, c, d in itertools.permutations(range(n), 4):
        if b in adj[a] and c in adj[b] and c not in adj[a]:
            if d not in adj[a] and d not in adj[b] and d not in adj[c]:
                return True
    return False

def tarjan_blocks(n, adj):
    if n <= 1:
        return []
    disc = [-1] * n
    low = [0] * n
    st = []
    blocks = []
    timer = [0]
    def dfs(u, p):
        disc[u] = low[u] = timer[0]
        timer[0] += 1
        for v in sorted(adj[u]):
            if v == p:
                continue
            if disc[v] == -1:
                st.append((u, v))
                dfs(v, u)
                low[u] = min(low[u], low[v])
                if low[v] >= disc[u]:
                    b = []
                    while True:
                        e = st.pop()
                        b.append(e)
                        if e == (u, v):
                            break
                    blocks.append(b)
            elif disc[v] < disc[u]:
                st.append((u, v))
                low[u] = min(low[u], disc[v])
    dfs(0, -1)
    return blocks

def run_atlas_census():
    C4_c     = canon_graph(4, adj_from_edges(4, [(0,1),(1,2),(2,3),(3,0)]))
    K4e_c    = canon_graph(4, adj_from_edges(4, [(0,1),(1,2),(2,3),(3,0),(0,2)]))
    C5_c     = canon_graph(5, adj_from_edges(5, [(0,1),(1,2),(2,3),(3,4),(4,0)]))
    House_c  = canon_graph(5, adj_from_edges(5, [(0,1),(1,2),(2,3),(3,4),(4,0),(1,4)]))
    Gem_c    = canon_graph(5, adj_from_edges(5, [(0,1),(1,2),(2,3),(3,4),(4,0),(1,4),(1,3)]))
    C6_c     = canon_graph(6, adj_from_edges(6, [(0,1),(1,2),(2,3),(3,4),(4,5),(5,0)]))
    Domino_c = canon_graph(6, adj_from_edges(6, [(0,1),(1,2),(2,3),(3,4),(4,5),(5,0),(1,4)]))
    K6_c     = canon_graph(6, adj_from_edges(6, list(itertools.combinations(range(6), 2))))

    def is_thm3_block(edges):
        vs = sorted({u for e in edges for u in e})
        k = len(vs)
        m = len(edges)
        if m == k * (k - 1) // 2:
            return True
        if k == 4 and m in (4, 5):
            mp = {u: i for i, u in enumerate(vs)}
            badj = adj_from_edges(4, [(mp[u], mp[v]) for u, v in edges])
            return canon_graph(4, badj) in (C4_c, K4e_c)
        return False

    def find_forbidden(n, adj):
        if n >= 5:
            subs5 = list(itertools.combinations(range(n), 5))
            for target_m, target_c, label in [(5, C5_c, "C5"), (6, House_c, "House"), (7, Gem_c, "Gem")]:
                for sub in subs5:
                    m_sub = sum(1 for i in range(5) for j in range(i + 1, 5) if sub[j] in adj[sub[i]])
                    if m_sub != target_m:
                        continue
                    sadj = [set() for _ in range(5)]
                    for i in range(5):
                        for j in range(i + 1, 5):
                            if sub[j] in adj[sub[i]]:
                                sadj[i].add(j)
                                sadj[j].add(i)
                    if canon_graph(5, sadj) == target_c:
                        return label
        if n >= 6:
            subs6 = list(itertools.combinations(range(n), 6))
            for target_m, target_c, label in [(6, C6_c, "C6"), (7, Domino_c, "Domino")]:
                for sub in subs6:
                    m_sub = sum(1 for i in range(6) for j in range(i + 1, 6) if sub[j] in adj[sub[i]])
                    if m_sub != target_m:
                        continue
                    sadj = [set() for _ in range(6)]
                    for i in range(6):
                        for j in range(i + 1, 6):
                            if sub[j] in adj[sub[i]]:
                                sadj[i].add(j)
                                sadj[j].add(i)
                    if canon_graph(6, sadj) == target_c:
                        return label
        return None

    all_conn = []
    for n in range(1, 7):
        pairs = list(itertools.combinations(range(n), 2))
        seen = set()
        for mask in range(1 << len(pairs)):
            edges = [pairs[i] for i in range(len(pairs)) if (mask >> i) & 1]
            if len(edges) < n - 1:
                continue
            adj = adj_from_edges(n, edges)
            if not is_connected(n, adj):
                continue
            c = canon_graph(n, adj)
            if c not in seen:
                seen.add(c)
                all_conn.append((n, c, adj))

    c_total = Counter()
    c_2c6 = Counter()
    c_bct = Counter()
    open_list = []
    for n, c, adj in all_conn:
        forb = find_forbidden(n, adj)
        if forb:
            c_total["Hard_Total"] += 1
            c_total[f"Hard_{forb}"] += 1
        else:
            c_total["Tractable_Total"] += 1
            if n == 1:
                c_bct["Thm3_Direct"] += 1
            else:
                blks = tarjan_blocks(n, adj)
                if all(is_thm3_block(b) for b in blks):
                    c_bct["Thm3_Direct"] += 1
                else:
                    sizes = tuple(sorted([len({u for e in b for u in e}) for b in blks], reverse=True))
                    if n == 5 and sizes == (5,):
                        c_bct["Miss_5v2c"] += 1
                    elif n == 6 and sizes == (5, 2):
                        c_bct["Miss_5v_K2"] += 1
                    elif n == 6 and sizes == (6,) and c != K6_c:
                        c_bct["Miss_6v2c_nonK6"] += 1
                    else:
                        raise RuntimeError(f"Unexpected block signature in HHDG-free |V|<=6: n={n}, sizes={sizes}")
        if n == 6 and is_2connected(6, adj):
            if forb:
                c_2c6["Hard"] += 1
            else:
                p4 = has_induced_p4(6, adj)
                p3k1 = has_induced_p3_k1(6, adj)
                if not p4 and not p3k1:
                    c_2c6["Tractable_Thm2_Cograph"] += 1
                elif not p4 and p3k1:
                    c_2c6["Tractable_Open4_5_P3K1"] += 1
                else:
                    c_2c6["Tractable_Open1_2_3_P4"] += 1
                    open_list.append((len(c), sorted([len(adj[i]) for i in range(6)], reverse=True), c))

    print("=== ATLAS CENSUS (|V| <= 6) ===")
    print(f"Total connected |V|<=6: {len(all_conn)} (Tractable/HHDG-free={c_total['Tractable_Total']}, Hard={c_total['Hard_Total']})")
    print(f"  Hard first-witness breakdown: C5={c_total['Hard_C5']}, House={c_total['Hard_House']}, Gem={c_total['Hard_Gem']}, C6={c_total['Hard_C6']}, Domino={c_total['Hard_Domino']}")
    print(f"  Theorem 3 BCT direct coverage: {c_bct['Thm3_Direct']}/101; BlockClosure remaining 43/101 = {dict((k, c_bct[k]) for k in ('Miss_5v2c','Miss_5v_K2','Miss_6v2c_nonK6'))}")
    print(f"Total 2-connected |V|=6: {sum(c_2c6.values())} -> {dict(c_2c6)}")
    for m, degs, edges in open_list:
        print(f"  2-conn induced-P4 yet HHDG-free: m={m}, degs={degs}, edges={edges}")
    if len(all_conn) != 143:
        raise RuntimeError("Expected 143 connected graphs")
    if c_total['Tractable_Total'] != 101 or c_total['Hard_Total'] != 42:
        raise RuntimeError("Unexpected 101/42 split")
    if c_bct['Thm3_Direct'] != 58 or c_bct['Miss_5v2c'] != 6 or c_bct['Miss_5v_K2'] != 14 or c_bct['Miss_6v2c_nonK6'] != 23:
        raise RuntimeError("Unexpected 58 + (6+14+23) block-closure split")
    if sum(c_2c6.values()) != 56 or c_2c6['Hard'] != 32:
        raise RuntimeError("Unexpected 24/32 2-conn 6-vtx split")

# ============================================================================
# 2. Fast Evaluators & Search Space
# ============================================================================

def count_homomorphisms_fast(n, adj, R):
    for v in range(n):
        if not R[v]:
            return 0
    order = []
    used = [False] * n
    for _ in range(n):
        best = None
        for v in range(n):
            if used[v]:
                continue
            conn = 1 if any(v in adj[u] for u in order) else 0
            key = (-conn, len(R[v]), -len(adj[v]), v)
            if best is None or key < best[0]:
                best = (key, v)
        order.append(best[1])
        used[best[1]] = True
    pos = {v: i for i, v in enumerate(order)}
    fwd = [[] for _ in range(n)]
    for i, u in enumerate(order):
        Ru = R[u]
        for nb in adj[u]:
            j = pos[nb]
            if j > i:
                Rv = R[nb]
                masks = []
                for iv_u in Ru:
                    su, eu = iv_u[0], iv_u[1]
                    m = 0
                    for k, iv_v in enumerate(Rv):
                        if su < iv_v[1] and iv_v[0] < eu:
                            m |= (1 << k)
                    masks.append(m)
                fwd[i].append((j, masks))
    init_allowed = [(1 << len(R[order[i]])) - 1 for i in range(n)]
    def dfs(idx, allowed):
        if idx == n - 1:
            return bin(allowed[idx]).count("1")
        m = allowed[idx]
        if not m:
            return 0
        edges_i = fwd[idx]
        if not edges_i:
            return bin(m).count("1") * dfs(idx + 1, allowed)
        tot = 0
        while m:
            lsb = m & -m
            i = lsb.bit_length() - 1
            m ^= lsb
            nxt = list(allowed)
            ok = True
            for j, masks in edges_i:
                nj = nxt[j] & masks[i]
                if not nj:
                    ok = False
                    break
                nxt[j] = nj
            if ok:
                tot += dfs(idx + 1, nxt)
        return tot
    return dfs(0, init_allowed)

def max_trop_fast(n, adj, R):
    for v in range(n):
        if not R[v]:
            return None
    order = []
    used = [False] * n
    for _ in range(n):
        best = None
        for v in range(n):
            if used[v]:
                continue
            conn = 1 if any(v in adj[u] for u in order) else 0
            key = (-conn, len(R[v]), -len(adj[v]), v)
            if best is None or key < best[0]:
                best = (key, v)
        order.append(best[1])
        used[best[1]] = True
    pos = {v: i for i, v in enumerate(order)}
    fwd = [[] for _ in range(n)]
    for i, u in enumerate(order):
        Ru = R[u]
        for nb in adj[u]:
            j = pos[nb]
            if j > i:
                Rv = R[nb]
                masks = []
                for iv_u in Ru:
                    su, eu = iv_u[0], iv_u[1]
                    m = 0
                    for k, iv_v in enumerate(Rv):
                        if su < iv_v[1] and iv_v[0] < eu:
                            m |= (1 << k)
                    masks.append(m)
                fwd[i].append((j, masks))
    weights = [[iv[2] for iv in R[order[i]]] for i in range(n)]
    init_allowed = [(1 << len(R[order[i]])) - 1 for i in range(n)]
    def dfs(idx, allowed, acc):
        if idx == n - 1:
            m = allowed[idx]
            if not m:
                return None
            ws = weights[idx]
            best_w = None
            while m:
                lsb = m & -m
                i = lsb.bit_length() - 1
                m ^= lsb
                w = ws[i]
                if best_w is None or w > best_w:
                    best_w = w
            return acc + best_w
        m = allowed[idx]
        if not m:
            return None
        edges_i = fwd[idx]
        ws = weights[idx]
        if not edges_i:
            best_w = max(ws[i] for i in range(len(ws)) if (m >> i) & 1)
            return dfs(idx + 1, allowed, acc + best_w)
        best = None
        while m:
            lsb = m & -m
            i = lsb.bit_length() - 1
            m ^= lsb
            nxt = list(allowed)
            ok = True
            for j, masks in edges_i:
                nj = nxt[j] & masks[i]
                if not nj:
                    ok = False
                    break
                nxt[j] = nj
            if ok:
                sub = dfs(idx + 1, nxt, acc + ws[i])
                if sub is not None and (best is None or sub > best):
                    best = sub
        return best
    return dfs(0, init_allowed, 0)

def eval_tropical_witness(n, adj, full, roles, weights_by_var):
    def build_and_eval(Euv, Evw, Ewu, N_dom=4):
        R = [[] for _ in range(n)]
        for idx_v in range(n):
            role = roles[idx_v]
            sp_s, sp_e = full[idx_v]
            def gc(sp, is_end, vm):
                z, vname, sgn = sp
                base = z * 100 + 50
                if vname is None:
                    return base + (0 if is_end else -1)
                return base + 2 * (sgn * vm[vname]) + (0 if is_end else -1)
            if role == 'Euv':
                for u0, v0 in Euv:
                    cs = gc(sp_s, False, {'u_uv': u0, 'v_uv': v0})
                    ce = gc(sp_e, True, {'u_uv': u0, 'v_uv': v0})
                    if cs >= ce:
                        return None
                    R[idx_v].append((cs, ce, weights_by_var.get('u_uv', 0)*u0 + weights_by_var.get('v_uv', 0)*v0))
            elif role == 'Evw':
                for v0, w0 in Evw:
                    cs = gc(sp_s, False, {'v_vw': v0, 'w_vw': w0})
                    ce = gc(sp_e, True, {'v_vw': v0, 'w_vw': w0})
                    if cs >= ce:
                        return None
                    R[idx_v].append((cs, ce, weights_by_var.get('v_vw', 0)*v0 + weights_by_var.get('w_vw', 0)*w0))
            elif role == 'Ewu':
                for w0, u0 in Ewu:
                    cs = gc(sp_s, False, {'w_wu': w0, 'u_wu': u0})
                    ce = gc(sp_e, True, {'w_wu': w0, 'u_wu': u0})
                    if cs >= ce:
                        return None
                    R[idx_v].append((cs, ce, weights_by_var.get('w_wu', 0)*w0 + weights_by_var.get('u_wu', 0)*u0))
            elif role == 'C':
                R[idx_v].append((gc(sp_s, False, {}), gc(sp_e, True, {}), 0))
            else:
                vname = sp_s[1] if sp_s[1] is not None else sp_e[1]
                for x in range(1, N_dom + 1):
                    cs = gc(sp_s, False, {vname: x})
                    ce = gc(sp_e, True, {vname: x})
                    if cs < ce:
                        R[idx_v].append((cs, ce, weights_by_var.get(vname, 0) * x))
        return max_trop_fast(n, adj, R)

    for e1, e2, e3 in [([(1,2)],[(2,3)],[(3,2)]), ([(2,1)],[(2,2)],[(2,1)]), ([(1,2)],[(2,1)],[(2,1)]), ([(1,2),(3,1)],[(2,3),(1,3)],[(3,4),(4,2)])]:
        res = build_and_eval(e1, e2, e3)
        if res is not None and res >= 0:
            return False
    for e1, e2, e3 in [([(1,2)],[(2,3)],[(3,1)]), ([(3,1)],[(1,2)],[(2,3)]), ([(2,2)],[(2,2)],[(2,2)]), ([(1,3),(2,2)],[(3,2),(2,1)],[(2,1),(1,3)])]:
        if build_and_eval(e1, e2, e3) != 0:
            return False
    return True

def eval_counting_witness(n, adj, full, roles):
    edge_verts = [iv for iv in range(n) if roles[iv] in ('Euv', 'Evw', 'Ewu')]
    N_dom = 3
    rng = np.random.default_rng(12345)
    test_graphs = [
        ([(1,2)], [(2,3)], [(3,1)], 1),
        ([(1,2)], [(2,3)], [(3,2)], 0),
        ([(2,1)], [(2,2)], [(2,1)], 0),
        ([(1,2)], [(2,1)], [(2,1)], 0),
        ([(2,2)], [(2,2)], [(2,2)], 1),
        ([(1,2)], [(2,2)], [(2,1)], 1),
    ]
    for _ in range(72):
        Euv = [(int(u), int(v)) for u in range(1,4) for v in range(1,4) if rng.random() < 0.35]
        Evw = [(int(v), int(w)) for v in range(1,4) for w in range(1,4) if rng.random() < 0.35]
        Ewu = [(int(w), int(u)) for w in range(1,4) for u in range(1,4) if rng.random() < 0.35]
        tri = sum(1 for u,v in Euv for v2,w in Evw if v==v2 for w2,u2 in Ewu if w==w2 and u==u2)
        test_graphs.append((Euv, Evw, Ewu, tri))

    static_R = {}
    for idx_v in range(n):
        role = roles[idx_v]
        if role not in ('Euv', 'Evw', 'Ewu'):
            sp_s, sp_e = full[idx_v]
            if role == 'C':
                static_R[idx_v] = [(sp_s[0]*100 + 49, sp_e[0]*100 + 50)]
            else:
                lst = []
                for x in range(-N_dom - 3, N_dom + 4):
                    cs = sp_s[0]*100 + 50 + (2*(sp_s[2]*x) - 1 if sp_s[1] else -1)
                    ce = sp_e[0]*100 + 50 + (2*(sp_e[2]*x) if sp_e[1] else 0)
                    if cs < ce:
                        lst.append((cs, ce))
                static_R[idx_v] = lst

    def get_row(Euv, Evw, Ewu):
        row = []
        for mask in range(64):
            R = [None] * n
            for idx_v in range(n):
                if idx_v in static_R:
                    R[idx_v] = static_R[idx_v]
            bi = 0
            for iv in edge_verts:
                sh_s = (mask >> bi) & 1; bi += 1
                sh_e = (mask >> bi) & 1; bi += 1
                sp_s, sp_e = full[iv]
                role = roles[iv]
                pairs = Euv if role == 'Euv' else (Evw if role == 'Evw' else Ewu)
                k1, k2 = ('u','v') if role=='Euv' else (('v','w') if role=='Evw' else ('w','u'))
                tag = role[1:].lower()
                lst = []
                for a0, b0 in pairs:
                    vm = {f"{k1}_{tag}": a0, f"{k2}_{tag}": b0}
                    cs = sp_s[0]*100 + 50 + 2*(sp_s[2]*vm[sp_s[1]] + sh_s) - 1
                    ce = sp_e[0]*100 + 50 + 2*(sp_e[2]*vm[sp_e[1]] + sh_e)
                    if cs < ce:
                        lst.append((cs, ce))
                R[iv] = lst
            row.append(count_homomorphisms_fast(n, adj, R))
        return row

    M_rows = [get_row(e1, e2, e3) for e1, e2, e3, _ in test_graphs]
    y_arr = np.array([t[3] for t in test_graphs], dtype=np.float64)
    M_mat = np.array(M_rows, dtype=np.float64)
    col_scale = np.maximum(np.max(np.abs(M_mat), axis=0), 1.0)
    M_scaled = M_mat / col_scale
    with np.errstate(all='ignore'):
        c_scaled, _, _, _ = np.linalg.lstsq(M_scaled, y_arr, rcond=1e-9)
        c = c_scaled / col_scale
        pred = M_mat @ c
    if not np.all(np.isfinite(c)) or np.max(np.abs(pred - y_arr)) > 1e-5:
        return None
    for _ in range(10):
        Euv = [(int(u), int(v)) for u in range(1,4) for v in range(1,4) if rng.random() < 0.45]
        Evw = [(int(v), int(w)) for v in range(1,4) for w in range(1,4) if rng.random() < 0.45]
        Ewu = [(int(w), int(u)) for w in range(1,4) for u in range(1,4) if rng.random() < 0.45]
        tri = sum(1 for u,v in Euv for v2,w in Evw if v==v2 for w2,u2 in Ewu if w==w2 and u==u2)
        with np.errstate(all='ignore'):
            val = float(np.dot(get_row(Euv, Evw, Ewu), c))
        if abs(val - tri) > 1e-4:
            return None
    return c

def search_sparse_triangle(name, n, edges, check_counting=True, first_witness_only=False):
    adj = adj_from_edges(n, edges)
    letter_perms = list(itertools.permutations(['u', 'v', 'w']))
    skeletons = []

    for i_uv, i_vw, i_wu in itertools.permutations(range(n), 3):
        rem_verts = [i for i in range(n) if i not in (i_uv, i_vw, i_wu)]
        for perm in letter_perms:
            z_of = {perm[0]: 1, perm[1]: 3, perm[2]: 5}
            L_of = {1: perm[0], 3: perm[1], 5: perm[2]}

            def e_skel(L1, L2, tag):
                z1, z2 = z_of[L1], z_of[L2]
                if z1 < z2:
                    return (z1, f"{L1}_{tag}", z2, f"{L2}_{tag}")
                else:
                    return (z2, f"{L2}_{tag}", z1, f"{L1}_{tag}")

            base_sk = {
                i_uv: e_skel('u', 'v', 'uv'),
                i_vw: e_skel('v', 'w', 'vw'),
                i_wu: e_skel('w', 'u', 'wu'),
            }
            bad = False
            for a, b in [(i_uv,i_vw), (i_uv,i_wu), (i_vw,i_wu)]:
                if b in adj[a]:
                    if base_sk[a][2] < base_sk[b][0] or base_sk[b][2] < base_sk[a][0]:
                        bad = True
                        break
            if bad:
                continue

            def aux_skels(rv, tag):
                opts = [('C', 0, None, 6, None)]
                for L in ('u', 'v', 'w'):
                    z = z_of[L]
                    opts.append((f'V{L}_unit', z, f"{L}_{tag}", z, f"{L}_{tag}"))
                    opts.append((f'V{L}_pre', 0, None, z, f"{L}_{tag}"))
                    opts.append((f'V{L}_suf', z, f"{L}_{tag}", 6, None))
                good = []
                for role, zs, vs, ze, ve in opts:
                    ok = True
                    for nb in (i_uv, i_vw, i_wu):
                        if nb in adj[rv]:
                            nb_zs, _, nb_ze, _ = base_sk[nb]
                            if ze < nb_zs or nb_ze < zs:
                                ok = False
                                break
                    if ok:
                        good.append((role, zs, vs, ze, ve))
                return good

            aux_lists = [aux_skels(rv, f"x{k}") for k, rv in enumerate(rem_verts)]
            if any(not al for al in aux_lists):
                continue
            def gen_aux(idx, chosen):
                if idx == len(rem_verts):
                    yield chosen
                    return
                rv = rem_verts[idx]
                for opt in aux_lists[idx]:
                    ok_p = True
                    for p in range(idx):
                        if rem_verts[p] in adj[rv] and (opt[3] < chosen[p][1] or chosen[p][3] < opt[1]):
                            ok_p = False
                            break
                    if ok_p:
                        chosen[idx] = opt
                        yield from gen_aux(idx + 1, chosen)
            for combo in gen_aux(0, [None] * len(rem_verts)):
                sk = dict(base_sk)
                roles = {i_uv:'Euv', i_vw:'Evw', i_wu:'Ewu'}
                for k, rv in enumerate(rem_verts):
                    role, zs, vs, ze, ve = combo[k]
                    roles[rv] = role
                    sk[rv] = (zs, vs, ze, ve)

                z_links = {'u': [], 'v': [], 'w': []}
                for a in range(n):
                    for b in adj[a]:
                        if a >= b:
                            continue
                        zsa, vsa, zea, vea = sk[a]
                        zsb, vsb, zeb, veb = sk[b]
                        if zsa == zeb and zsa in L_of and vsa and veb:
                            z_links[L_of[zsa]].append((vsa, veb))
                        if zsb == zea and zsb in L_of and vsb and vea:
                            z_links[L_of[zsb]].append((vsb, vea))
                conn = True
                for L, (v1, v2) in [('u',('u_uv','u_wu')),('v',('v_uv','v_vw')),('w',('w_vw','w_wu'))]:
                    g = defaultdict(set)
                    for x, y in z_links[L]:
                        g[x].add(y)
                        g[y].add(x)
                    vis = {v1}
                    q = [v1]
                    while q:
                        cur = q.pop()
                        for nxt in g[cur]:
                            if nxt not in vis:
                                vis.add(nxt)
                                q.append(nxt)
                    if v2 not in vis:
                        conn = False
                        break
                if conn:
                    skeletons.append((perm, roles, sk))
                    if first_witness_only and len(skeletons) >= 24:
                        break
            if first_witness_only and len(skeletons) >= 24:
                break
        if first_witness_only and len(skeletons) >= 24:
            break

    seen_sigs = set()
    trop_hits = []
    cnt_hits = []
    signed_cands = []
    for perm, roles, sk in skeletons:
        var_names = sorted(set(v for i in range(n) for v in (sk[i][1], sk[i][3]) if v is not None))
        L_idx = {L: i for i, L in enumerate('uvw')}
        sign_opts = [tuple(ls[L_idx[vn[0]]] for vn in var_names) for ls in itertools.product((+1,-1), repeat=3)]
        L_of = {1: perm[0], 3: perm[1], 5: perm[2]}
        for sgn_tup in sign_opts:
            sgn_map = dict(zip(var_names, sgn_tup))
            full = {}
            for i in range(n):
                zs, vs, ze, ve = sk[i]
                full[i] = ((zs, vs, sgn_map[vs] if vs else 0), (ze, ve, sgn_map[ve] if ve else 0))

            ineqs_by_L = {'u': [], 'v': [], 'w': []}
            bad_sign = False
            for a in range(n):
                for b in adj[a]:
                    if a >= b:
                        continue
                    sa, ea = full[a]
                    sb, eb = full[b]
                    for sv, ev in [(sa, eb), (sb, ea)]:
                        if sv[0] == ev[0] and sv[1] is not None and ev[1] is not None:
                            L = L_of[sv[0]]
                            if sv[2] == 1 and ev[2] == -1:
                                bad_sign = True
                                break
                            if sv[2] == ev[2]:
                                if sv[2] == 1:
                                    ineqs_by_L[L].append((sv[1], ev[1]))
                                else:
                                    ineqs_by_L[L].append((ev[1], sv[1]))
                if bad_sign:
                    break
            if bad_sign:
                continue

            paths = {}
            conn_ok = True
            for L, (v1, v2) in [('u',('u_uv','u_wu')),('v',('v_uv','v_vw')),('w',('w_vw','w_wu'))]:
                parent = {v1: None}
                q = [v1]
                while q:
                    cur = q.pop(0)
                    if cur == v2:
                        break
                    for x, y in ineqs_by_L[L]:
                        if x == cur and y not in parent:
                            parent[y] = (cur, (x,y))
                            q.append(y)
                        elif y == cur and x not in parent:
                            parent[x] = (cur, (x,y))
                            q.append(x)
                if v2 not in parent:
                    conn_ok = False
                    break
                paths[L] = (parent, v1, v2)
            if not conn_ok:
                continue

            sig = (tuple(sorted((L, tuple(sorted(ineqs_by_L[L]))) for L in 'uvw')),
                   tuple(sorted((roles[i], full[i][0][0], full[i][1][0], full[i][0][2], full[i][1][2]) for i in range(n))))
            if sig in seen_sigs:
                continue
            seen_sigs.add(sig)

            wvar = defaultdict(int)
            for L in 'uvw':
                parent, v1, v2 = paths[L]
                cur = v2
                while parent[cur] is not None:
                    prev, (a, b) = parent[cur]
                    wvar[a] += 1
                    wvar[b] -= 1
                    cur = prev
            if eval_tropical_witness(n, adj, full, roles, wvar):
                trop_hits.append((roles, full, dict(wvar), perm))
                if first_witness_only and not check_counting:
                    break
            signed_cands.append((roles, full, perm))
            if first_witness_only and trop_hits and len(signed_cands) >= 8:
                break
        if first_witness_only and trop_hits and len(signed_cands) >= 8:
            break

    if check_counting and signed_cands:
        # Prioritize Tropical-witnessed unit/C-only candidates first for fast hit
        def is_unit_or_c(roles):
            return all(r in ("Euv", "Evw", "Ewu", "C") or r.endswith("_unit") for r in roles.values())
        trop_cands = [(r, f, p) for r, f, _, p in trop_hits]
        unit_first = [c for c in trop_cands if is_unit_or_c(c[0])]
        seen_ptr = set()
        ordered_cands = []
        for cand in (unit_first[:8] + trop_cands[:8] + signed_cands[:8]):
            key = tuple(sorted((k, v) for k, v in cand[1].items()))
            if key not in seen_ptr:
                seen_ptr.add(key)
                ordered_cands.append(cand)
        for roles, full, perm in ordered_cands:
            c = eval_counting_witness(n, adj, full, roles)
            if c is not None:
                cnt_hits.append((roles, full, perm))
                break

    mode_tag = " (first-witness fast check)" if first_witness_only else ""
    sk_label = f"skeletons>={len(skeletons)}" if first_witness_only else f"skeletons={len(skeletons)}"
    print(f"  Sparse Triangle{mode_tag}: {sk_label}, unique_signed={len(seen_sigs)}, TropHits={len(trop_hits)}, CntHits={len(cnt_hits)}", flush=True)
    return trop_hits, cnt_hits

def eval_c4_counting_witness(n, adj, full, verts, shift_vars, test_c4s):
    """Test whether a signed 4-partite orientation recovers Sparse #C4(E1,E2,E3,E4) via finite differences."""
    i1, i2, i3, i4 = verts
    base_set = {i1, i2, i3, i4}
    rem = [i for i in range(n) if i not in base_set]
    M = 3

    static_R = {}
    for rv in rem:
        sp_s, sp_e = full[rv]
        if sp_s[1] is None and sp_e[1] is None:
            static_R[rv] = [(sp_s[0]*100 + 49, sp_e[0]*100 + 50)]
        else:
            lst = []
            for x in range(-M - 4, M + 5):
                cs = sp_s[0]*100 + 50 + (2*(sp_s[2]*x) - 1 if sp_s[1] else -1)
                ce = sp_e[0]*100 + 50 + (2*(sp_e[2]*x) if sp_e[1] else 0)
                if cs < ce:
                    lst.append((cs, ce))
            static_R[rv] = lst

    n_masks = 1 << len(shift_vars)
    def get_row(E1, E2, E3, E4):
        pts_map = {
            i1: (E1, 'a1', 'c1'),
            i2: (E2, 'a2', 'd1'),
            i3: (E3, 'c2', 'b1'),
            i4: (E4, 'd2', 'b2'),
        }
        row = []
        for mask in range(n_masks):
            R = [None] * n
            for rv in rem:
                R[rv] = static_R[rv]
            sh_map = {vn: ((mask >> bit_i) & 1) for bit_i, vn in enumerate(shift_vars)}
            for iv, (pts, vk1, vk2) in pts_map.items():
                sp_s, sp_e = full[iv]
                lst = []
                for x0, y0 in pts:
                    vs_base = x0 if sp_s[1] == vk1 else y0
                    ve_base = x0 if sp_e[1] == vk1 else y0
                    cs = sp_s[0]*100 + 50 + 2*(sp_s[2]*vs_base + sh_map.get(sp_s[1], 0)) - 1
                    ce = sp_e[0]*100 + 50 + 2*(sp_e[2]*ve_base + sh_map.get(sp_e[1], 0))
                    if cs < ce:
                        lst.append((cs, ce))
                R[iv] = lst
            row.append(count_homomorphisms_fast(n, adj, R))
        return row

    M_mat = np.array([get_row(e1, e2, e3, e4) for e1, e2, e3, e4, _ in test_c4s], dtype=np.float64)
    y_arr = np.array([t[4] for t in test_c4s], dtype=np.float64)
    col_scale = np.maximum(np.max(np.abs(M_mat), axis=0), 1.0)
    with np.errstate(all='ignore'):
        c_scaled, _, _, _ = np.linalg.lstsq(M_mat / col_scale, y_arr, rcond=1e-9)
        c = c_scaled / col_scale
        pred = M_mat @ c
    if not np.all(np.isfinite(c)) or np.max(np.abs(pred - y_arr)) > 1e-5:
        return False
    rng = np.random.default_rng(98765)
    for _ in range(8):
        E1 = [(int(a), int(c0)) for a in range(1,M+1) for c0 in range(1,M+1) if rng.random() < 0.45]
        E2 = [(int(a), int(d0)) for a in range(1,M+1) for d0 in range(1,M+1) if rng.random() < 0.45]
        E3 = [(int(c0), int(b)) for c0 in range(1,M+1) for b in range(1,M+1) if rng.random() < 0.45]
        E4 = [(int(d0), int(b)) for d0 in range(1,M+1) for b in range(1,M+1) if rng.random() < 0.45]
        exact = sum(1 for a1, c1 in E1 for a2, d1 in E2 if a1 == a2
                    for c2, b1 in E3 if c1 == c2 for d2, b2 in E4 if d1 == d2 and b1 == b2)
        with np.errstate(all='ignore'):
            val = float(np.dot(get_row(E1, E2, E3, E4), c))
        if abs(val - exact) > 1e-4:
            return False
    return True

def search_4part_and_c4(name, n, edges, check_counting=True, first_witness_only=False):
    """Search 4-Partite (Sparse 4-Cycle / #1324_4 hypergraph C4) zone embeddings."""
    adj = adj_from_edges(n, edges)
    pair_names = ['Z1', 'Z2', 'Z3', 'Z4']
    var_to_pair = {'a1':'Z1','a2':'Z1','b1':'Z2','b2':'Z2','c1':'Z3','c2':'Z3','d1':'Z4','d2':'Z4'}
    sk_1324 = 0
    c4_cands = []
    seen_sigs = set()

    for verts in itertools.permutations(range(n), 4):
        i1, i2, i3, i4 = verts
        rem = [i for i in range(n) if i not in verts]
        for perm in itertools.permutations(pair_names):
            z_of = {perm[0]: 1, perm[1]: 3, perm[2]: 5, perm[3]: 7}
            pair_of_z = {1: perm[0], 3: perm[1], 5: perm[2], 7: perm[3]}
            def p_skel(vA, vB):
                zA, zB = z_of[var_to_pair[vA]], z_of[var_to_pair[vB]]
                return (zA, vA, zB, vB) if zA < zB else (zB, vB, zA, vA)
            base_sk = {i1: p_skel('a1','c1'), i2: p_skel('a2','d1'), i3: p_skel('c2','b1'), i4: p_skel('d2','b2')}
            bad = False
            for a in verts:
                for b in verts:
                    if a < b and b in adj[a]:
                        if base_sk[a][2] < base_sk[b][0] or base_sk[b][2] < base_sk[a][0]:
                            bad = True
                            break
                if bad:
                    break
            if bad:
                continue
            def rem_skels(rv, tag):
                opts = [('C', 0, None, 8, None)]
                for pn in pair_names:
                    z = z_of[pn]
                    opts.append((f'V_{pn}_unit', z, f"{pn}_{tag}", z, f"{pn}_{tag}"))
                    opts.append((f'V_{pn}_pre', 0, None, z, f"{pn}_{tag}"))
                    opts.append((f'V_{pn}_suf', z, f"{pn}_{tag}", 8, None))
                return [o for o in opts if all(not (o[3] < base_sk[nb][0] or base_sk[nb][2] < o[1]) for nb in verts if nb in adj[rv])]
            rem_lists = [rem_skels(rv, f"r{k}") for k, rv in enumerate(rem)]
            if any(not rl for rl in rem_lists):
                continue
            zone_impossible = False
            for pn, u_a, u_b in [('Z1', i1, i2), ('Z2', i3, i4), ('Z3', i1, i3), ('Z4', i2, i4)]:
                z = z_of[pn]
                direct = (u_b in adj[u_a]) and ((base_sk[u_a][0] == base_sk[u_b][2] == z) or (base_sk[u_b][0] == base_sk[u_a][2] == z))
                if not direct:
                    if not any((o[1] == z or o[3] == z) and (u_a in adj[rem[k]] or u_b in adj[rem[k]])
                               for k in range(len(rem)) for o in rem_lists[k]):
                        zone_impossible = True
                        break
            if zone_impossible:
                continue
            def gen_combos(idx, chosen):
                if idx == len(rem):
                    yield chosen
                    return
                rv = rem[idx]
                for opt in rem_lists[idx]:
                    ok_p = True
                    for p in range(idx):
                        if rem[p] in adj[rv] and (opt[3] < chosen[p][1] or chosen[p][3] < opt[1]):
                            ok_p = False
                            break
                    if ok_p:
                        chosen[idx] = opt
                        yield from gen_combos(idx + 1, chosen)
            for rcombo in gen_combos(0, [None] * len(rem)):
                sk = dict(base_sk)
                roles_rem = {}
                for k, rv in enumerate(rem):
                    roles_rem[rv] = rcombo[k][0]
                    sk[rv] = (rcombo[k][1], rcombo[k][2], rcombo[k][3], rcombo[k][4])
                z_links = defaultdict(list)
                for a in range(n):
                    for b in adj[a]:
                        if a >= b:
                            continue
                        zsa, vsa, zea, vea = sk[a]
                        zsb, vsb, zeb, veb = sk[b]
                        if zsa == zeb and zsa in pair_of_z and vsa and veb:
                            z_links[pair_of_z[zsa]].append((vsa, veb))
                        if zsb == zea and zsb in pair_of_z and vsb and vea:
                            z_links[pair_of_z[zsb]].append((vsb, vea))
                conn = True
                for pn, va, vb in [('Z1','a1','a2'),('Z2','b1','b2'),('Z3','c1','c2'),('Z4','d1','d2')]:
                    g = defaultdict(set)
                    for x, y in z_links[pn]:
                        g[x].add(y)
                        g[y].add(x)
                    vis = {va}
                    q = [va]
                    while q:
                        cur = q.pop()
                        for nxt in g[cur]:
                            if nxt not in vis:
                                vis.add(nxt)
                                q.append(nxt)
                    if vb not in vis:
                        conn = False
                        break
                if conn:
                    sk_1324 += 1
                    # Collect candidates preferring pure unit/C bridges and <=6 shift bits
                    if check_counting and len(c4_cands) < 12 and all(r == 'C' or r.endswith('_unit') for r in roles_rem.values()):
                        shift_vars = []
                        zone_specs = [
                            ('Z1', i1, 'a1', i2, 'a2'),
                            ('Z2', i3, 'b1', i4, 'b2'),
                            ('Z3', i1, 'c1', i3, 'c2'),
                            ('Z4', i2, 'd1', i4, 'd2'),
                        ]
                        for _, u_a, va, u_b, vb in zone_specs:
                            if u_b in adj[u_a] and any((va, vb) == e or (vb, va) == e for e in z_links[_]):
                                shift_vars.append(va)
                            else:
                                shift_vars.extend([va, vb])
                        if len(shift_vars) <= 6:
                            var_names = sorted(set(v for i in range(n) for v in (sk[i][1], sk[i][3]) if v is not None))
                            Z_idx = {Z: idx for idx, Z in enumerate(pair_names)}
                            for ls in itertools.product((+1, -1), repeat=4):
                                sgn_map = {vn: ls[Z_idx[var_to_pair[vn] if vn in var_to_pair else vn[:2]]] for vn in var_names}
                                full = {i: ((sk[i][0], sk[i][1], sgn_map[sk[i][1]] if sk[i][1] else 0),
                                            (sk[i][2], sk[i][3], sgn_map[sk[i][3]] if sk[i][3] else 0))
                                        for i in range(n)}
                                ineqs = {Z: [] for Z in pair_names}
                                bad_s = False
                                for a in range(n):
                                    for b in adj[a]:
                                        if a >= b:
                                            continue
                                        sa, ea = full[a]
                                        sb, eb = full[b]
                                        for sv, ev in [(sa, eb), (sb, ea)]:
                                            if sv[0] == ev[0] and sv[1] is not None and ev[1] is not None:
                                                if sv[2] == 1 and ev[2] == -1:
                                                    bad_s = True
                                                    break
                                                if sv[2] == ev[2]:
                                                    Z = pair_of_z[sv[0]]
                                                    if sv[2] == 1:
                                                        ineqs[Z].append((sv[1], ev[1]))
                                                    else:
                                                        ineqs[Z].append((ev[1], sv[1]))
                                    if bad_s:
                                        break
                                if bad_s:
                                    continue
                                ok_undir = True
                                for Z, va, vb in [('Z1','a1','a2'),('Z2','b1','b2'),('Z3','c1','c2'),('Z4','d1','d2')]:
                                    g = defaultdict(set)
                                    for x, y in ineqs[Z]:
                                        g[x].add(y); g[y].add(x)
                                    vis = {va}; q = [va]
                                    while q:
                                        cur = q.pop()
                                        for nxt in g[cur]:
                                            if nxt not in vis: vis.add(nxt); q.append(nxt)
                                    if vb not in vis:
                                        ok_undir = False; break
                                if ok_undir:
                                    sig = tuple(sorted((Z, tuple(sorted(ineqs[Z]))) for Z in pair_names))
                                    if sig not in seen_sigs:
                                        seen_sigs.add(sig)
                                        c4_cands.append((full, verts, tuple(shift_vars)))
                                        break
                        if first_witness_only and len(c4_cands) >= 2:
                            break
            if first_witness_only and len(c4_cands) >= 2:
                break
        if first_witness_only and len(c4_cands) >= 2:
            break

    cnt_c4_hit = 0
    if check_counting and c4_cands:
        rng = np.random.default_rng(54321)
        M = 3
        test_c4s = [
            ([(1,1)], [(1,1)], [(1,2)], [(1,2)], 1),
            ([(1,1)], [(2,1)], [(1,2)], [(1,2)], 0),
            ([(1,1)], [(1,1)], [(2,2)], [(1,2)], 0),
        ]
        for _ in range(74):
            E1 = [(int(a), int(c0)) for a in range(1,M+1) for c0 in range(1,M+1) if rng.random() < 0.35]
            E2 = [(int(a), int(d0)) for a in range(1,M+1) for d0 in range(1,M+1) if rng.random() < 0.35]
            E3 = [(int(c0), int(b)) for c0 in range(1,M+1) for b in range(1,M+1) if rng.random() < 0.35]
            E4 = [(int(d0), int(b)) for d0 in range(1,M+1) for b in range(1,M+1) if rng.random() < 0.35]
            exact = sum(1 for a1, c1 in E1 for a2, d1 in E2 if a1 == a2
                        for c2, b1 in E3 if c1 == c2 for d2, b2 in E4 if d1 == d2 and b1 == b2)
            test_c4s.append((E1, E2, E3, E4, exact))
        for full, verts, shift_vars in c4_cands:
            if eval_c4_counting_witness(n, adj, full, verts, shift_vars, test_c4s):
                cnt_c4_hit = 1
                break

    mode_tag = " (first-witness fast check)" if first_witness_only else ""
    sk_label = f"skeletons>={sk_1324}" if first_witness_only else f"skeletons={sk_1324}"
    print(f"  4-Partite (Sparse C4 / 1324_4){mode_tag}: {sk_label}, unit_cands={len(c4_cands)}, CntC4Hits={cnt_c4_hit}", flush=True)
    return sk_1324, cnt_c4_hit

# ============================================================================
# 3. Theorem 4B Exact Verification: Opposite-Key C4 & Circular-Arc C4 (S^1)
# ============================================================================

def verify_opp_and_circ_c4():
    print("\n=== THEOREM 4B: OPPOSITE-KEY C4 & CIRCULAR-ARC C4 (S^1) ===")
    rng = np.random.default_rng(20261126)

    def circ_ov(s1, e1, s2, e2, L):
        if s1 == e1 or s2 == e2:
            raise RuntimeError("Degenerate circular arc s == e")
        segs1 = [(s1, e1)] if s1 < e1 else [(s1, L), (0, e1)]
        segs2 = [(s2, e2)] if s2 < e2 else [(s2, L), (0, e2)]
        return any(max(a, c) < min(b, d) for a, b in segs1 for c, d in segs2)

    opp_cnt_fails = opp_trop_fails = circ_1324_fails = circ_trop_fails = 0
    T = 120
    for t in range(T):
        if t == 0:
            nv = 1
            Euv = [(1, 1)]; Evw = [(1, 1)]; Ewu = [(1, 1)]
        elif t == 1:
            nv = 2
            Euv = [(1, 1)]; Evw = []; Ewu = [(1, 1)]
        else:
            nv = 3 + (t % 3)
            p = [0.25, 0.35, 0.45][t % 3]
            Euv = [(u, v) for u in range(1, nv+1) for v in range(1, nv+1) if rng.random() < p]
            Evw = [(v, w) for v in range(1, nv+1) for w in range(1, nv+1) if rng.random() < p]
            Ewu = [(w, u) for w in range(1, nv+1) for u in range(1, nv+1) if rng.random() < p]
        Euw = [(u, w) for w, u in Ewu]
        tri = sum(1 for u, v in Euv for v2, w in Evw if v == v2 for w2, u2 in Ewu if w == w2 and u == u2)

        def opp_call(d1, d2):
            R0 = [(u, 2*(v - d1), 2*(v - d1) + 1) for u, v in Euv]
            R2 = [(u, 2*nv + 2*(w + d2), 2*nv + 2*(w + d2) + 1) for u, w in Euw]
            R1 = [(2*v1, 2*nv + 2*w1 + 1) for v1, w1 in Evw]
            c = 0
            for u0, s0, e0 in R0:
                for u2, s2, e2 in R2:
                    if u0 != u2:
                        continue
                    for s1, e1 in R1:
                        if max(s0, s1) < min(e0, e1) and max(s1, s2) < min(e1, e2):
                            c += 1
            return c
        if opp_call(0, 0) - opp_call(1, 0) - opp_call(0, 1) + opp_call(1, 1) != tri:
            opp_cnt_fails += 1

        opp_exact = max(
            (-((v - v1) + (w1 - w)) for u, v in Euv for u2, w in Euw if u == u2 for v1, w1 in Evw if v1 <= v and w <= w1),
            default=None,
        )
        R0t = [(u, 2*v, 2*v + 1, -v) for u, v in Euv]
        R2t = [(u, 2*nv + 2*w, 2*nv + 2*w + 1, w) for u, w in Euw]
        R1t = [(2*v1, 2*nv + 2*w1 + 1, v1 - w1) for v1, w1 in Evw]
        opp_got = max(
            (w0 + w1 + w2 for u0, s0, e0, w0 in R0t for u2, s2, e2, w2 in R2t if u0 == u2
             for s1, e1, w1 in R1t if max(s0, s1) < min(e0, e1) and max(s1, s2) < min(e1, e2)),
            default=None,
        )
        if opp_got != opp_exact or ((opp_got == 0) != (tri > 0)):
            opp_trop_fails += 1

        L = 8 * nv + 4
        circ_exact = max(
            (-((v1 - v2) + (w2 - w3) + (u3 - u1))
             for u1, v1 in Euv for v2, w2 in Evw if v2 <= v1 for w3, u3 in Ewu if w3 <= w2 and u1 <= u3),
            default=None,
        )
        A0 = [(2*u1 - 1, 2*nv + 2*v1, u1 - v1) for u1, v1 in Euv]
        A1 = [(2*nv + 2*v2 - 1, 4*nv + 2*w2, v2 - w2) for v2, w2 in Evw]
        A2 = [(4*nv + 2*w3 - 1, 6*nv + 2*u3, w3 - u3) for w3, u3 in Ewu]
        A3 = [(6*nv + 2*x - 1, 2*x, 0) for x in range(1, nv + 1)]
        circ_got = max(
            (w0 + w1 + w2 + w3
             for s0, e0, w0 in A0 for s1, e1, w1 in A1 if circ_ov(s0, e0, s1, e1, L)
             for s2, e2, w2 in A2 if circ_ov(s1, e1, s2, e2, L)
             for s3, e3, w3 in A3 if circ_ov(s2, e2, s3, e3, L) and circ_ov(s3, e3, s0, e0, L)),
            default=None,
        )
        if circ_got != circ_exact or ((circ_got == 0) != (tri > 0)):
            circ_trop_fails += 1

        M = 16
        lo = 1 if (t % 2 == 0) else 9
        BL = [(int(rng.integers(lo, M)), int(rng.integers(lo, M))) for _ in range(5)]
        TL = [(int(rng.integers(lo, M)), int(rng.integers(lo, M))) for _ in range(5)]
        BR = [(int(rng.integers(lo, M)), int(rng.integers(lo, M))) for _ in range(5)]
        TR = [(int(rng.integers(lo, M)), int(rng.integers(lo, M))) for _ in range(5)]
        ex1324 = sum(1 for x1, y1 in BL for x2, y2 in TL if x1 < x2
                     for x4, y4 in TR if y2 < y4 for x3, y3 in BR if x3 < x4 and y1 < y3)
        L8 = 8 * M
        P1 = [(x1, 2*M - y1) for x1, y1 in BL]
        P3 = [(2*M - y3, 4*M - x3) for x3, y3 in BR]
        P4 = [(4*M - x4, 6*M + y4) for x4, y4 in TR]
        P2 = [(6*M + y2, x2) for x2, y2 in TL]
        got1324 = sum(1 for s1, e1 in P1 for s2, e2 in P2 if circ_ov(s1, e1, s2, e2, L8)
                      for s4, e4 in P4 if circ_ov(s2, e2, s4, e4, L8)
                      for s3, e3 in P3 if circ_ov(s4, e4, s3, e3, L8) and circ_ov(s3, e3, s1, e1, L8))
        if got1324 != ex1324:
            circ_1324_fails += 1

    print(f"  [OPP-C4-CNT/TROP]   fails={opp_cnt_fails}/{T} (Counting), {opp_trop_fails}/{T} (1-call Exact-Slack Trop)")
    print(f"  [CIRC-C4-1324/TROP] fails={circ_1324_fails}/{T} (1324_4 L=8M), {circ_trop_fails}/{T} (1-call Exact-Slack Trop L=8n+4)")
    if opp_cnt_fails or opp_trop_fails or circ_1324_fails or circ_trop_fails:
        raise RuntimeError("Theorem 4B check failed!")

if __name__ == "__main__":
    run_atlas_census()
    TARGETS = {
        "PosCtrl_C5":          (5, [(0,1),(1,2),(2,3),(3,4),(4,0)], False),
        "PosCtrl_House":       (5, [(0,1),(1,2),(2,3),(3,4),(4,0),(1,4)], False),
        "PosCtrl_Gem":         (5, [(0,1),(1,2),(2,3),(3,4),(4,0),(1,4),(1,3)], False),
        "PosCtrl_C6":          (6, [(0,1),(1,2),(2,3),(3,4),(4,5),(5,0)], True),
        "PosCtrl_Domino":      (6, [(0,1),(1,2),(2,3),(3,4),(4,5),(5,0),(1,4)], True),
        "PosCtrl_C7":          (7, [(0,1),(1,2),(2,3),(3,4),(4,5),(5,6),(6,0)], True),
        "Open1_K33-e":         (6, [(0,1),(0,5),(1,2),(1,4),(2,3),(2,5),(3,4),(4,5)], False),
        "Open2_m9":            (6, [(0,2),(0,3),(0,5),(1,2),(1,3),(2,3),(2,4),(3,4),(4,5)], False),
        "Open3_m10":           (6, [(0,2),(0,3),(0,4),(0,5),(1,2),(1,3),(2,3),(2,4),(3,4),(4,5)], False),
        "Depth4_7vtx_Cograph": (7, [(0,1),(0,3),(1,3),(2,3),(0,5),(1,5),(2,5),(3,5),(4,5),(0,6),(1,6),(2,6),(3,6),(4,6),(5,6)], False),
    }
    for name, (n, edges, fast_only) in TARGETS.items():
        print(f"\n=== {name} (n={n}, m={len(edges)}) ===", flush=True)
        search_sparse_triangle(
            name, n, edges,
            check_counting=(name in ("PosCtrl_C5","PosCtrl_House","PosCtrl_Gem","PosCtrl_C6","PosCtrl_Domino","PosCtrl_C7","Open1_K33-e","Open2_m9","Open3_m10","Depth4_7vtx_Cograph")),
            first_witness_only=fast_only,
        )
        if n == 6 or name == "PosCtrl_C7":
            search_4part_and_c4(
                name, n, edges,
                check_counting=(name in ("PosCtrl_C6","PosCtrl_Domino","PosCtrl_C7","Open1_K33-e","Open2_m9","Open3_m10")),
                first_witness_only=fast_only,
            )
    verify_opp_and_circ_c4()
    print("\n[SCOPE NOTICE] Zero hits in Open #1..#3 / Depth4_7vtx_Cograph rule out reductions strictly within the tested template filters (single-role assignment, fixed zone-disjoint connectivity, <=24/<=12 BFS candidates, small-domain regression); tractability is established constructively in theory/upper_bounds.md.")
