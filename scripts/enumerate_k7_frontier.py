#!/usr/bin/env python3
"""
Exhaustive 7-vertex connected graph atlas classification and parallel gadget
search for 1D interval-overlap homomorphism queries over commutative semirings.
"""

import argparse
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
import itertools
import json
import os
import time
import numpy as np

# ---------------------------------------------------------------------------
# Bitmask graph helpers & canonicalization (zero bare assert)
# ---------------------------------------------------------------------------

POP15 = [bin(i).count("1") for i in range(1 << 15)]


def popcnt(x):
    if x < (1 << 15):
        return POP15[x]
    return bin(x).count("1")


def adj_from_edges(n, edges):
    adj = [0] * n
    for u, v in edges:
        if u != v:
            adj[u] |= 1 << v
            adj[v] |= 1 << u
    return adj


def edges_from_adj(n, adj):
    return [(u, v) for u in range(n) for v in range(u + 1, n) if (adj[u] >> v) & 1]


def is_connected(n, adj):
    if n <= 1:
        return True
    vis = 1
    q = 1
    while q:
        lsb = q & -q
        u = lsb.bit_length() - 1
        q ^= lsb
        nxt = adj[u] & ~vis
        vis |= nxt
        q |= nxt
    return vis == (1 << n) - 1


def is_2connected(n, adj):
    if n < 3 or not is_connected(n, adj):
        return False
    full = (1 << n) - 1
    for skip in range(n):
        rem = full ^ (1 << skip)
        start = 1 if skip == 0 else 0
        vis = 1 << start
        q = 1 << start
        while q:
            lsb = q & -q
            u = lsb.bit_length() - 1
            q ^= lsb
            nxt = (adj[u] & rem) & ~vis
            vis |= nxt
            q |= nxt
        if vis != rem:
            return False
    return True


def make_pair_idx(n):
    tbl = [[0] * n for _ in range(n)]
    idx = 0
    for u in range(n):
        for v in range(u + 1, n):
            tbl[u][v] = idx
            tbl[v][u] = idx
            idx += 1
    return tbl


PAIR_IDX_BY_N = {n: make_pair_idx(n) for n in range(1, 8)}


def canon_bitmask(n, adj):
    if n <= 1:
        return 0
    deg = [popcnt(adj[u]) for u in range(n)]
    m = sum(deg) // 2
    total_pairs = n * (n - 1) // 2
    if m == total_pairs:
        return (1 << total_pairs) - 1
    if m == 0:
        return 0
    c1 = [(deg[u], tuple(sorted(deg[v] for v in range(n) if (adj[u] >> v) & 1))) for u in range(n)]
    c2 = [(c1[u], tuple(sorted(c1[v] for v in range(n) if (adj[u] >> v) & 1))) for u in range(n)]
    groups = defaultdict(list)
    for u, sig in enumerate(c2):
        groups[sig].append(u)
    ordered_groups = [groups[k] for k in sorted(groups.keys())]
    edges = edges_from_adj(n, adj)
    pidx = PAIR_IDX_BY_N[n]
    best = None
    for prod in itertools.product(*(itertools.permutations(g) for g in ordered_groups)):
        flat = [u for g in prod for u in g]
        inv = [0] * n
        for ni, ou in enumerate(flat):
            inv[ou] = ni
        mask = 0
        for u, v in edges:
            mask |= 1 << pidx[inv[u]][inv[v]]
        if best is None or mask < best:
            best = mask
    return best


def to_graph6(n, adj):
    # Standard McKay graph6 encoding for n < 63
    bits = []
    for j in range(1, n):
        for i in range(j):
            bits.append(1 if ((adj[i] >> j) & 1) else 0)
    while len(bits) % 6 != 0:
        bits.append(0)
    chars = [chr(63 + n)]
    for k in range(0, len(bits), 6):
        val = 0
        for b in bits[k : k + 6]:
            val = (val << 1) | b
        chars.append(chr(63 + val))
    return "".join(chars)


def has_induced_p4(n, adj):
    for a in range(n):
        na = adj[a]
        for b in range(n):
            if b != a and ((na >> b) & 1):
                nb = adj[b]
                cmask = nb & ~na & ~(1 << a) & ~(1 << b)
                while cmask:
                    lsb = cmask & -cmask
                    c = lsb.bit_length() - 1
                    cmask ^= lsb
                    dmask = adj[c] & ~na & ~nb & ~(1 << a) & ~(1 << b) & ~(1 << c)
                    if dmask:
                        return True
    return False


def has_induced_p3_k1(n, adj):
    full = (1 << n) - 1
    for a in range(n):
        na = adj[a]
        for b in range(n):
            if b != a and ((na >> b) & 1):
                nb = adj[b]
                cmask = nb & ~na & ~(1 << a) & ~(1 << b)
                while cmask:
                    lsb = cmask & -cmask
                    c = lsb.bit_length() - 1
                    cmask ^= lsb
                    dmask = full & ~na & ~nb & ~adj[c] & ~(1 << a) & ~(1 << b) & ~(1 << c)
                    if dmask:
                        return True
    return False


# ---------------------------------------------------------------------------
# Cotree decomposition & Block-cut tree decomposition
# ---------------------------------------------------------------------------

def cotree_decompose(verts, adj):
    """Return (depth, expr_str) for a P4-free graph on `verts`."""
    if len(verts) == 1:
        return 1, "K1"
    vset = set(verts)
    vmask = 0
    for v in verts:
        vmask |= 1 << v

    # Find connected components of induced subgraph on verts
    comps = []
    rem = vmask
    while rem:
        lsb = rem & -rem
        start = lsb.bit_length() - 1
        vis = 1 << start
        q = 1 << start
        while q:
            l2 = q & -q
            u = l2.bit_length() - 1
            q ^= l2
            nxt = (adj[u] & rem) & ~vis
            vis |= nxt
            q |= nxt
        comp = [u for u in verts if (vis >> u) & 1]
        comps.append(comp)
        rem ^= vis

    if len(comps) > 1:
        # Check if disjoint union of cliques
        if all(all((adj[u] & vmask) | (1 << u) == sum(1 << w for w in comp) for u in comp) for comp in comps):
            parts = sorted(f"K{len(c)}" for c in comps)
            # Keep depth=2 if any clique size >=2 else 1
            max_sz = max(len(c) for c in comps)
            if max_sz == 1:
                return 2, "(" + "+".join(parts) + ")"
            # Clique K_r (r>=2) is a join of r K1s at depth 2, + makes depth 3 unless flat
            sub = [cotree_decompose(c, adj) for c in comps]
            d = 1 + max(x[0] for x in sub)
            return d, "+".join(sorted(x[1] for x in sub))
        sub = [cotree_decompose(c, adj) for c in comps]
        d = 1 + max(x[0] for x in sub)
        return d, "+".join(sorted(x[1] for x in sub))

    # Connected => complement is disconnected (P4-free)
    comp_adj = [((~adj[u]) & vmask) & ~(1 << u) for u in range(max(verts) + 1)]
    cocomps = []
    rem = vmask
    while rem:
        lsb = rem & -rem
        start = lsb.bit_length() - 1
        vis = 1 << start
        q = 1 << start
        while q:
            l2 = q & -q
            u = l2.bit_length() - 1
            q ^= l2
            nxt = (comp_adj[u] & rem) & ~vis
            vis |= nxt
            q |= nxt
        comp = [u for u in verts if (vis >> u) & 1]
        cocomps.append(comp)
        rem ^= vis

    if len(cocomps) <= 1:
        raise RuntimeError("Induced P4 encountered in cotree_decompose")

    # If all cocomps have size 1, it is a clique K_r
    if all(len(c) == 1 for c in cocomps):
        return 2, f"K{len(verts)}"

    sub = [cotree_decompose(c, adj) for c in cocomps]
    d = 1 + max(x[0] for x in sub)
    parts = []
    for _, s in sorted(sub, key=lambda x: x[1]):
        if "+" in s and not (s.startswith("(") and s.endswith(")")):
            parts.append(f"({s})")
        else:
            parts.append(s)
    return d, " v ".join(parts)


def tarjan_blocks(n, adj):
    """Exact biconnected components (blocks) and cut vertices."""
    disc = [0] * n
    low = [0] * n
    timer = [0]
    edge_stack = []
    blocks = []
    cut_vertices = set()

    def dfs(u, parent):
        timer[0] += 1
        disc[u] = low[u] = timer[0]
        children = 0
        for v in range(n):
            if not ((adj[u] >> v) & 1):
                continue
            if disc[v] == 0:
                children += 1
                edge_stack.append((u, v))
                dfs(v, u)
                low[u] = min(low[u], low[v])
                if (parent == -1 and children > 1) or (parent != -1 and low[v] >= disc[u]):
                    if parent != -1:
                        cut_vertices.add(u)
                    blk_edges = []
                    while True:
                        e = edge_stack.pop()
                        blk_edges.append(e)
                        if e == (u, v):
                            break
                    blocks.append(blk_edges)
            elif v != parent and disc[v] < disc[u]:
                edge_stack.append((u, v))
                low[u] = min(low[u], disc[v])
        if parent == -1 and children > 1:
            cut_vertices.add(u)

    dfs(0, -1)
    if edge_stack:
        blocks.append(edge_stack)

    out_blocks = []
    for bes in blocks:
        vs = sorted({x for e in bes for x in e})
        vmap = {v: i for i, v in enumerate(vs)}
        k = len(vs)
        badj = [0] * k
        for a, b in bes:
            ia, ib = vmap[a], vmap[b]
            badj[ia] |= 1 << ib
            badj[ib] |= 1 << ia
        # Induced subgraph check: blocks are always induced
        for i in range(k):
            for j in range(i + 1, k):
                if (adj[vs[i]] >> vs[j]) & 1:
                    badj[i] |= 1 << j
                    badj[j] |= 1 << i
        cm = canon_bitmask(k, badj)
        out_blocks.append((k, cm, vs, badj))
    return out_blocks, sorted(cut_vertices)


# ---------------------------------------------------------------------------
# Fast forbidden-core lookup tables (k=5 and k=6)
# ---------------------------------------------------------------------------

def build_forbidden_tables():
    c5_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 0)]))
    house_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 0), (1, 4)]))
    gem_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 0), (1, 4), (1, 3)]))
    c6_c = canon_bitmask(6, adj_from_edges(6, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 0)]))
    dom_c = canon_bitmask(6, adj_from_edges(6, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 0), (1, 4)]))

    def labeled_set(k, target_c):
        res = set()
        pairs = list(itertools.combinations(range(k), 2))
        pidx = PAIR_IDX_BY_N[k]
        # Generate all relabelings of the canonical graph
        edges = [pairs[i] for i in range(len(pairs)) if (target_c >> i) & 1]
        for perm in itertools.permutations(range(k)):
            m = 0
            for u, v in edges:
                m |= 1 << pidx[perm[u]][perm[v]]
            res.add(m)
        return res

    s_c5 = labeled_set(5, c5_c)
    s_house = labeled_set(5, house_c)
    s_gem = labeled_set(5, gem_c)
    s_c6 = labeled_set(6, c6_c)
    s_dom = labeled_set(6, dom_c)

    forb5 = [None] * (1 << 10)
    for m in s_c5:
        forb5[m] = "C5"
    for m in s_house:
        forb5[m] = "House"
    for m in s_gem:
        forb5[m] = "Gem"

    forb6 = [None] * (1 << 15)
    for m in s_c6:
        forb6[m] = "C6"
    for m in s_dom:
        forb6[m] = "Domino"

    subs5 = list(itertools.combinations(range(7), 5))
    subs6 = list(itertools.combinations(range(7), 6))
    pairs5 = list(itertools.combinations(range(5), 2))
    pairs6 = list(itertools.combinations(range(6), 2))
    return forb5, forb6, subs5, subs6, pairs5, pairs6


FORB5, FORB6, SUBS5, SUBS6, PAIRS5, PAIRS6 = build_forbidden_tables()


def find_forbidden_cores_7(adj):
    # Priority matching verify_lower_v3: C5 -> House -> Gem -> C6 -> Domino
    found = set()
    first_by_prio = {"C5": None, "House": None, "Gem": None, "C6": None, "Domino": None}
    for sub in SUBS5:
        m = 0
        for bit, (i, j) in enumerate(PAIRS5):
            if (adj[sub[i]] >> sub[j]) & 1:
                m |= 1 << bit
        lbl = FORB5[m]
        if lbl is not None:
            found.add(lbl)
            if first_by_prio[lbl] is None:
                first_by_prio[lbl] = sub
    for sub in SUBS6:
        m = 0
        for bit, (i, j) in enumerate(PAIRS6):
            if (adj[sub[i]] >> sub[j]) & 1:
                m |= 1 << bit
        lbl = FORB6[m]
        if lbl is not None:
            found.add(lbl)
            if first_by_prio[lbl] is None:
                first_by_prio[lbl] = sub
    for lbl in ("C5", "House", "Gem", "C6", "Domino"):
        if lbl in found:
            return lbl, sorted(found)
    return None, []


# ---------------------------------------------------------------------------
# Reference dictionary for |V| <= 6 connected graphs (used for block typing)
# ---------------------------------------------------------------------------

def build_small_atlas():
    small_conn = {1: {0: [0]}}
    for n in range(2, 7):
        prev = small_conn[n - 1]
        seen = {}
        max_s = 1 << (n - 1)
        for adj_prev in prev.values():
            for s in range(1, max_s):
                adj = list(adj_prev) + [s]
                for u in range(n - 1):
                    if (s >> u) & 1:
                        adj[u] |= 1 << (n - 1)
                cm = canon_bitmask(n, adj)
                if cm not in seen:
                    seen[cm] = adj
        small_conn[n] = seen

    counts = tuple(len(small_conn[n]) for n in range(1, 7))
    if counts != (1, 1, 2, 6, 21, 112):
        raise RuntimeError(f"Small atlas count mismatch: {counts}")

    # Identify Theorem 3 canonical blocks and Open #1..#5
    k2_c = canon_bitmask(2, adj_from_edges(2, [(0, 1)]))
    k3_c = canon_bitmask(3, adj_from_edges(3, [(0, 1), (1, 2), (0, 2)]))
    c4_c = canon_bitmask(4, adj_from_edges(4, [(0, 1), (1, 2), (2, 3), (3, 0)]))
    k4e_c = canon_bitmask(4, adj_from_edges(4, [(0, 1), (1, 2), (2, 3), (3, 0), (0, 2)]))
    k4_c = canon_bitmask(4, adj_from_edges(4, [(i, j) for i in range(4) for j in range(i + 1, 4)]))
    k5_c = canon_bitmask(5, adj_from_edges(5, [(i, j) for i in range(5) for j in range(i + 1, 5)]))
    k6_c = canon_bitmask(6, adj_from_edges(6, [(i, j) for i in range(6) for j in range(i + 1, 6)]))

    open1_c = canon_bitmask(6, adj_from_edges(6, [(0, 1), (0, 5), (1, 2), (1, 4), (2, 3), (2, 5), (3, 4), (4, 5)]))
    open2_c = canon_bitmask(6, adj_from_edges(6, [(0, 2), (0, 3), (0, 5), (1, 2), (1, 3), (2, 3), (2, 4), (3, 4), (4, 5)]))
    open3_c = canon_bitmask(6, adj_from_edges(6, [(0, 2), (0, 3), (0, 4), (0, 5), (1, 2), (1, 3), (2, 3), (2, 4), (3, 4), (4, 5)]))
    open4_c = canon_bitmask(6, adj_from_edges(6, [(0, 1), (0, 2), (1, 3), (1, 4), (1, 5), (2, 3), (2, 4), (2, 5), (3, 5), (4, 5)]))
    open5_c = canon_bitmask(6, adj_from_edges(6, [(0, 1), (0, 2), (0, 3), (1, 2), (1, 3), (1, 4), (1, 5), (2, 3), (2, 4), (2, 5), (3, 5)]))

    k23_c = canon_bitmask(5, adj_from_edges(5, [(0, 2), (0, 3), (0, 4), (1, 2), (1, 3), (1, 4)]))
    k311_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (0, 2), (0, 3), (0, 4), (1, 2), (1, 3), (1, 4)]))
    w4_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (0, 2), (0, 3), (0, 4), (1, 2), (2, 3), (3, 4), (4, 1)]))
    k5e_c = canon_bitmask(5, adj_from_edges(5, [(i, j) for i in range(5) for j in range(i + 1, 5) if not (i == 0 and j == 1)]))
    k23e_c = canon_bitmask(5, adj_from_edges(5, [(0, 2), (0, 3), (0, 4), (1, 2), (1, 3), (1, 4), (2, 3)]))
    k5p3_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (0, 2), (0, 3), (0, 4), (1, 2), (1, 3), (1, 4), (2, 3)]))

    p3_c = canon_bitmask(3, adj_from_edges(3, [(0, 1), (1, 2)]))
    p4_c = canon_bitmask(4, adj_from_edges(4, [(0, 1), (1, 2), (2, 3)]))
    k13_c = canon_bitmask(4, adj_from_edges(4, [(0, 1), (0, 2), (0, 3)]))
    paw_c = canon_bitmask(4, adj_from_edges(4, [(0, 1), (1, 2), (0, 2), (0, 3)]))
    p5_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 4)]))
    k14_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (0, 2), (0, 3), (0, 4)]))
    fork_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (1, 3), (3, 4)]))
    banner_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 0), (0, 4)]))
    bull_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (0, 2), (0, 3), (1, 4)]))
    cricket_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (0, 2), (0, 3), (0, 4)]))
    longpaw_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (0, 2), (0, 3), (3, 4)]))
    butterfly_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (0, 2), (0, 3), (3, 4), (0, 4)]))
    dart_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 0), (0, 2), (0, 4)]))
    kite_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (1, 2), (2, 3), (3, 0), (0, 2), (1, 4)]))
    k4pe_c = canon_bitmask(5, adj_from_edges(5, [(0, 1), (0, 2), (0, 3), (1, 2), (1, 3), (2, 3), (0, 4)]))

    named = {
        (2, k2_c): "K2",
        (3, p3_c): "P3",
        (3, k3_c): "K3",
        (4, p4_c): "P4",
        (4, k13_c): "K1,3",
        (4, paw_c): "Paw",
        (4, c4_c): "C4",
        (4, k4e_c): "K4-e",
        (4, k4_c): "K4",
        (5, p5_c): "P5",
        (5, k14_c): "K1,4",
        (5, fork_c): "Fork",
        (5, banner_c): "Banner",
        (5, bull_c): "Bull",
        (5, cricket_c): "Cricket",
        (5, longpaw_c): "Long-paw",
        (5, butterfly_c): "Butterfly",
        (5, dart_c): "Dart",
        (5, kite_c): "Kite",
        (5, k4pe_c): "K4+e",
        (5, k5_c): "K5",
        (6, k6_c): "K6",
        (5, k23_c): "K2,3",
        (5, k311_c): "K3,1,1",
        (5, w4_c): "W4",
        (5, k5e_c): "K5-e",
        (5, k23e_c): "K2,3+e",
        (5, k5p3_c): "K5-P3",
        (6, open1_c): "Open1(K3,3-e)",
        (6, open2_c): "Open2(m=9)",
        (6, open3_c): "Open3(m=10)",
        (6, open4_c): "Open4((P3+K1)vK2bar)",
        (6, open5_c): "Open5((P3+K1)vK2)",
    }
    thm3_blocks = {(2, k2_c), (3, k3_c), (4, c4_c), (4, k4e_c), (4, k4_c), (5, k5_c), (6, k6_c)}

    # Index all 6-vertex 2-connected easy graphs
    for cm, adj in small_conn[6].items():
        if (6, cm) in named:
            continue
        if is_2connected(6, adj):
            m = sum(popcnt(adj[u]) for u in range(6)) // 2
            if not has_induced_p4(6, adj):
                _, expr = cotree_decompose(list(range(6)), adj)
                named[(6, cm)] = f"6v_2c_cograph(m={m}:{expr})"

    return small_conn, named, thm3_blocks


SMALL_CONN, BLOCK_NAMES, THM3_BLOCK_KEYS = build_small_atlas()


# ---------------------------------------------------------------------------
# Fast Evaluators & Exhaustive Multi-Family Gadget Searches
# ---------------------------------------------------------------------------

def count_homomorphisms_fast(n, adj_list, R):
    for v in range(n):
        if not R[v]:
            return 0
    order = sorted(range(n), key=lambda v: (len(R[v]), -len(adj_list[v])))
    pos_in_ord = {v: i for i, v in enumerate(order)}
    fwd_nbrs = [[] for _ in range(n)]
    compat = {}
    for i in range(n):
        u = order[i]
        ru = R[u]
        for nb in adj_list[u]:
            j = pos_in_ord[nb]
            if j > i:
                fwd_nbrs[i].append(j)
                rv = R[nb]
                masks = [0] * len(ru)
                for iu, (su, eu) in enumerate(ru):
                    m = 0
                    for iv, (sv, ev) in enumerate(rv):
                        if su < ev and sv < eu:
                            m |= 1 << iv
                    masks[iu] = m
                compat[(i, j)] = masks

    # Initial forward-checking / AC pass
    init_cands = [(1 << len(R[order[i]])) - 1 for i in range(n)]
    for i in range(n):
        ci = init_cands[i]
        for j in fwd_nbrs[i]:
            masks = compat[(i, j)]
            union_m = 0
            tmp = ci
            while tmp:
                lsb = tmp & -tmp
                iu = lsb.bit_length() - 1
                tmp ^= lsb
                union_m |= masks[iu]
            init_cands[j] &= union_m
            if init_cands[j] == 0:
                return 0

    def dfs(idx, cands):
        m = cands[idx]
        if m == 0:
            return 0
        if idx == n - 1:
            return popcnt(m)
        fnbs = fwd_nbrs[idx]
        if not fnbs:
            return popcnt(m) * dfs(idx + 1, cands)
        tot = 0
        while m:
            lsb = m & -m
            iu = lsb.bit_length() - 1
            m ^= lsb
            nxt = list(cands)
            ok = True
            for j in fnbs:
                nm = nxt[j] & compat[(idx, j)][iu]
                if nm == 0:
                    ok = False
                    break
                nxt[j] = nm
            if ok:
                tot += dfs(idx + 1, nxt)
        return tot

    return dfs(0, init_cands)


def max_trop_fast(n, adj_list, R):
    order = sorted(range(n), key=lambda v: (len(R[v]), -len(adj_list[v])))
    pos_in_ord = {v: i for i, v in enumerate(order)}
    back_nbrs = [[] for _ in range(n)]
    for i, v in enumerate(order):
        for nb in adj_list[v]:
            if pos_in_ord[nb] < i:
                back_nbrs[i].append(pos_in_ord[nb])
    chosen = [None] * n

    def dfs(idx, acc):
        if idx == n:
            return acc
        v = order[idx]
        bns = back_nbrs[idx]
        best = None
        for s0, e0, w0 in R[v]:
            ok = True
            for bi in bns:
                sb, eb = chosen[bi]
                if s0 >= eb or sb >= e0:
                    ok = False
                    break
            if ok:
                chosen[idx] = (s0, e0)
                sub = dfs(idx + 1, acc + w0)
                if sub is not None and (best is None or sub > best):
                    best = sub
        return best

    return dfs(0, 0)


def eval_tri_tropical_witness(n, adj_list, full, roles, weights_by_var, thorough=True):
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

            if role.startswith("Euv"):
                tag = role[4:] if "_" in role else "uv"
                for u0, v0 in Euv:
                    vm = {f"u_{tag}": u0, f"v_{tag}": v0}
                    cs, ce = gc(sp_s, False, vm), gc(sp_e, True, vm)
                    if cs >= ce:
                        return None
                    w = weights_by_var.get(f"u_{tag}", 0) * u0 + weights_by_var.get(f"v_{tag}", 0) * v0
                    R[idx_v].append((cs, ce, w))
            elif role.startswith("Evw"):
                tag = role[4:] if "_" in role else "vw"
                for v0, w0 in Evw:
                    vm = {f"v_{tag}": v0, f"w_{tag}": w0}
                    cs, ce = gc(sp_s, False, vm), gc(sp_e, True, vm)
                    if cs >= ce:
                        return None
                    w = weights_by_var.get(f"v_{tag}", 0) * v0 + weights_by_var.get(f"w_{tag}", 0) * w0
                    R[idx_v].append((cs, ce, w))
            elif role.startswith("Ewu"):
                tag = role[4:] if "_" in role else "wu"
                for w0, u0 in Ewu:
                    vm = {f"w_{tag}": w0, f"u_{tag}": u0}
                    cs, ce = gc(sp_s, False, vm), gc(sp_e, True, vm)
                    if cs >= ce:
                        return None
                    w = weights_by_var.get(f"w_{tag}", 0) * w0 + weights_by_var.get(f"u_{tag}", 0) * u0
                    R[idx_v].append((cs, ce, w))
            elif role == "C":
                R[idx_v].append((gc(sp_s, False, {}), gc(sp_e, True, {}), 0))
            else:
                vname = sp_s[1] if sp_s[1] is not None else sp_e[1]
                for x in range(1, N_dom + 1):
                    cs, ce = gc(sp_s, False, {vname: x}), gc(sp_e, True, {vname: x})
                    if cs < ce:
                        R[idx_v].append((cs, ce, weights_by_var.get(vname, 0) * x))
        return max_trop_fast(n, adj_list, R)

    fast_checks = [
        (False, [(1, 2)], [(2, 3)], [(3, 2)]),
        (True, [(1, 2)], [(2, 3)], [(3, 1)]),
        (False, [(2, 1)], [(2, 2)], [(2, 1)]),
        (True, [(3, 1)], [(1, 2)], [(2, 3)]),
        (False, [(1, 2)], [(2, 1)], [(2, 1)]),
        (True, [(2, 2)], [(2, 2)], [(2, 2)]),
        (False, [(1, 2), (3, 1)], [(2, 3), (1, 3)], [(3, 4), (4, 2)]),
        (True, [(1, 3), (2, 2)], [(3, 2), (2, 1)], [(2, 1), (1, 3)]),
        (False, [(2, 3)], [(3, 1)], [(1, 1)]),
        (False, [(1, 1), (2, 2)], [(1, 3), (2, 3)], [(3, 4)]),
        (True, [(4, 1)], [(1, 4)], [(4, 4)]),
    ]
    for is_pos, e1, e2, e3 in fast_checks:
        res = build_and_eval(e1, e2, e3)
        if is_pos:
            if res != 0:
                return False
        else:
            if res is not None and res >= 0:
                return False
    if not thorough:
        return True
    rng = np.random.default_rng(7711)
    for _ in range(16):
        e1 = [(int(u), int(v)) for u in range(1, 5) for v in range(1, 5) if rng.random() < 0.28]
        e2 = [(int(v), int(w)) for v in range(1, 5) for w in range(1, 5) if rng.random() < 0.28]
        e3 = [(int(w), int(u)) for w in range(1, 5) for u in range(1, 5) if rng.random() < 0.28]
        has_tri = any(u == u2 and v == v2 and w == w2 for u, v in e1 for v2, w in e2 for w2, u2 in e3)
        res = build_and_eval(e1, e2, e3)
        if has_tri and res != 0:
            return False
        if not has_tri and res is not None and res >= 0:
            return False
    return True


def eval_tri_counting_witness(n, adj_list, full, roles):
    edge_verts = sorted(iv for iv in range(n) if roles[iv].startswith(("Euv", "Evw", "Ewu")))
    if len(edge_verts) > 4:
        return None
    N_dom = 3
    rng = np.random.default_rng(12345)
    test_graphs = [
        ([(1, 2)], [(2, 3)], [(3, 1)], 1),
        ([(1, 2)], [(2, 3)], [(3, 2)], 0),
        ([(2, 1)], [(2, 2)], [(2, 1)], 0),
        ([(1, 2)], [(2, 1)], [(2, 1)], 0),
        ([(2, 2)], [(2, 2)], [(2, 2)], 1),
        ([(1, 2)], [(2, 2)], [(2, 1)], 1),
    ]
    n_rand = 72 if len(edge_verts) == 3 else 270
    for _ in range(n_rand):
        e1 = [(int(u), int(v)) for u in range(1, 4) for v in range(1, 4) if rng.random() < 0.35]
        e2 = [(int(v), int(w)) for v in range(1, 4) for w in range(1, 4) if rng.random() < 0.35]
        e3 = [(int(w), int(u)) for w in range(1, 4) for u in range(1, 4) if rng.random() < 0.35]
        tri = sum(1 for u, v in e1 for v2, w in e2 if v == v2 for w2, u2 in e3 if w == w2 and u == u2)
        test_graphs.append((e1, e2, e3, tri))

    static_R = {}
    for idx_v in range(n):
        if idx_v not in edge_verts:
            sp_s, sp_e = full[idx_v]
            if roles[idx_v] == "C":
                static_R[idx_v] = [(sp_s[0] * 100 + 49, sp_e[0] * 100 + 50)]
            else:
                sgn_v = sp_s[2] if sp_s[1] is not None else sp_e[2]
                xr = range(0, N_dom + 3) if sgn_v == 1 else range(-N_dom - 2, 1)
                lst = []
                for x in xr:
                    cs = sp_s[0] * 100 + 50 + (2 * (sp_s[2] * x) - 1 if sp_s[1] else -1)
                    ce = sp_e[0] * 100 + 50 + (2 * (sp_e[2] * x) if sp_e[1] else 0)
                    if cs < ce:
                        lst.append((cs, ce))
                static_R[idx_v] = lst

    n_masks = 1 << (2 * len(edge_verts))

    def get_row(e1, e2, e3):
        row = []
        for mask in range(n_masks):
            R = [None] * n
            for iv, val in static_R.items():
                R[iv] = val
            bi = 0
            for iv in edge_verts:
                sh_s = (mask >> bi) & 1
                bi += 1
                sh_e = (mask >> bi) & 1
                bi += 1
                sp_s, sp_e = full[iv]
                role = roles[iv]
                if role.startswith("Euv"):
                    pairs = e1
                    tag = role[4:] if "_" in role else "uv"
                    k1, k2 = "u", "v"
                elif role.startswith("Evw"):
                    pairs = e2
                    tag = role[4:] if "_" in role else "vw"
                    k1, k2 = "v", "w"
                else:
                    pairs = e3
                    tag = role[4:] if "_" in role else "wu"
                    k1, k2 = "w", "u"
                lst = []
                for a0, b0 in pairs:
                    vm = {f"{k1}_{tag}": a0, f"{k2}_{tag}": b0}
                    cs = sp_s[0] * 100 + 50 + 2 * (sp_s[2] * vm[sp_s[1]] + sh_s) - 1
                    ce = sp_e[0] * 100 + 50 + 2 * (sp_e[2] * vm[sp_e[1]] + sh_e)
                    if cs < ce:
                        lst.append((cs, ce))
                R[iv] = lst
            row.append(count_homomorphisms_fast(n, adj_list, R))
        return row

    m_rows = [get_row(e1, e2, e3) for e1, e2, e3, _ in test_graphs]
    y_arr = np.array([t[3] for t in test_graphs], dtype=np.float64)
    m_mat = np.array(m_rows, dtype=np.float64)
    col_scale = np.maximum(np.max(np.abs(m_mat), axis=0), 1.0)
    m_scaled = m_mat / col_scale
    with np.errstate(all="ignore"):
        c_scaled, _, _, _ = np.linalg.lstsq(m_scaled, y_arr, rcond=1e-9)
        c = c_scaled / col_scale
        pred = m_mat @ c
    if not np.all(np.isfinite(c)) or np.max(np.abs(pred - y_arr)) > 1e-5:
        return None
    for _ in range(15):
        e1 = [(int(u), int(v)) for u in range(1, 4) for v in range(1, 4) if rng.random() < 0.45]
        e2 = [(int(v), int(w)) for v in range(1, 4) for w in range(1, 4) if rng.random() < 0.45]
        e3 = [(int(w), int(u)) for w in range(1, 4) for u in range(1, 4) if rng.random() < 0.45]
        tri = sum(1 for u, v in e1 for v2, w in e2 if v == v2 for w2, u2 in e3 if w == w2 and u == u2)
        with np.errstate(all="ignore"):
            val = float(np.dot(get_row(e1, e2, e3), c))
        if abs(val - tri) > 1e-4:
            return None
    return [float(x) for x in c]


def search_sparse_triangle_graph(n, edges, allow_dup_edge=False, allow_c=True, only_i_uv=None, return_sigs=False):
    adj_list = [sorted(v for v in range(n) if any((u == a and v == b) or (u == b and v == a) for a, b in edges)) for u in range(n)]
    adj_sets = [set(x) for x in adj_list]
    letter_perms = list(itertools.permutations(["u", "v", "w"]))
    skeletons = []

    triples = itertools.permutations(range(n), 3)
    for i_uv, i_vw, i_wu in triples:
        if only_i_uv is not None and i_uv != only_i_uv:
            continue
        rem_verts = [i for i in range(n) if i not in (i_uv, i_vw, i_wu)]
        for perm in letter_perms:
            z_of = {perm[0]: 1, perm[1]: 3, perm[2]: 5}
            l_of = {1: perm[0], 3: perm[1], 5: perm[2]}

            def e_skel(l1, l2, tag):
                z1, z2 = z_of[l1], z_of[l2]
                if z1 < z2:
                    return (z1, f"{l1}_{tag}", z2, f"{l2}_{tag}")
                return (z2, f"{l2}_{tag}", z1, f"{l1}_{tag}")

            base_sk = {
                i_uv: e_skel("u", "v", "uv"),
                i_vw: e_skel("v", "w", "vw"),
                i_wu: e_skel("w", "u", "wu"),
            }
            bad = False
            for a, b in ((i_uv, i_vw), (i_uv, i_wu), (i_vw, i_wu)):
                if b in adj_sets[a]:
                    if base_sk[a][2] < base_sk[b][0] or base_sk[b][2] < base_sk[a][0]:
                        bad = True
                        break
            if bad:
                continue

            def aux_skels(rv, tag_idx):
                opts = [("C", 0, None, 6, None)] if allow_c else []
                for L in ("u", "v", "w"):
                    z = z_of[L]
                    opts.append((f"V{L}_unit", z, f"{L}_x{tag_idx}", z, f"{L}_x{tag_idx}"))
                    opts.append((f"V{L}_pre", 0, None, z, f"{L}_x{tag_idx}"))
                    opts.append((f"V{L}_suf", z, f"{L}_x{tag_idx}", 6, None))
                if allow_dup_edge:
                    for erole, l1, l2 in (("Euv", "u", "v"), ("Evw", "v", "w"), ("Ewu", "w", "u")):
                        zs, vs, ze, ve = e_skel(l1, l2, f"d{tag_idx}")
                        opts.append((f"{erole}_d{tag_idx}", zs, vs, ze, ve))
                good = []
                for role, zs, vs, ze, ve in opts:
                    ok = True
                    for nb in (i_uv, i_vw, i_wu):
                        if nb in adj_sets[rv]:
                            nb_zs, _, nb_ze, _ = base_sk[nb]
                            if ze < nb_zs or nb_ze < zs:
                                ok = False
                                break
                    if ok:
                        good.append((role, zs, vs, ze, ve))
                return good

            aux_lists = [aux_skels(rv, k) for k, rv in enumerate(rem_verts)]
            if any(not lst for lst in aux_lists):
                continue

            # Incremental backtracking over rem_verts checking pairwise edge compatibility
            sk = dict(base_sk)
            roles = {i_uv: "Euv", i_vw: "Evw", i_wu: "Ewu"}
            rem_edges_back = [
                [j for j in range(k) if rem_verts[j] in adj_sets[rem_verts[k]]]
                for k in range(len(rem_verts))
            ]

            def bt(k, dup_cnt):
                if k == len(rem_verts):
                    z_links = {"u": [], "v": [], "w": []}
                    for a in range(n):
                        for b in adj_sets[a]:
                            if a >= b:
                                continue
                            zsa, vsa, zea, vea = sk[a]
                            zsb, vsb, zeb, veb = sk[b]
                            if zsa == zeb and zsa in l_of and vsa and veb:
                                z_links[l_of[zsa]].append((vsa, veb))
                            if zsb == zea and zsb in l_of and vsb and vea:
                                z_links[l_of[zsb]].append((vsb, vea))
                    for L, (v1, v2) in (("u", ("u_uv", "u_wu")), ("v", ("v_uv", "v_vw")), ("w", ("w_vw", "w_wu"))):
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
                            return
                    skeletons.append((perm, dict(roles), dict(sk)))
                    return

                rv = rem_verts[k]
                backs = rem_edges_back[k]
                for role, zs, vs, ze, ve in aux_lists[k]:
                    is_dup = role.startswith(("Euv_", "Evw_", "Ewu_"))
                    if allow_dup_edge and is_dup and dup_cnt >= 1:
                        continue
                    ok = True
                    for prev_k in backs:
                        p_zs, _, p_ze, _ = sk[rem_verts[prev_k]]
                        if ze < p_zs or p_ze < zs:
                            ok = False
                            break
                    if ok:
                        roles[rv] = role
                        sk[rv] = (zs, vs, ze, ve)
                        bt(k + 1, dup_cnt + (1 if is_dup else 0))

            bt(0, 0)

    seen_sigs = set()
    trop_sigs = set()
    cnt_hits = 0
    trop_example = None
    cnt_example = None

    for perm, roles, sk in skeletons:
        var_names = sorted({v for i in range(n) for v in (sk[i][1], sk[i][3]) if v is not None})
        l_idx = {"u": 0, "v": 1, "w": 2}
        l_of = {1: perm[0], 3: perm[1], 5: perm[2]}
        for ls in itertools.product((1, -1), repeat=3):
            sgn_map = {vn: ls[l_idx[vn[0]]] for vn in var_names}
            full = {}
            for i in range(n):
                zs, vs, ze, ve = sk[i]
                full[i] = ((zs, vs, sgn_map[vs] if vs else 0), (ze, ve, sgn_map[ve] if ve else 0))

            ineqs_by_l = {"u": [], "v": [], "w": []}
            bad_sign = False
            for a in range(n):
                for b in adj_sets[a]:
                    if a >= b:
                        continue
                    sa, ea = full[a]
                    sb, eb = full[b]
                    for sv, ev in ((sa, eb), (sb, ea)):
                        if sv[0] == ev[0] and sv[1] is not None and ev[1] is not None:
                            L = l_of[sv[0]]
                            if sv[2] != ev[2]:
                                bad_sign = True
                                break
                            if sv[2] == 1:
                                ineqs_by_l[L].append((sv[1], ev[1]))
                            else:
                                ineqs_by_l[L].append((ev[1], sv[1]))
                if bad_sign:
                    break
            if bad_sign:
                continue

            paths = {}
            conn_ok = True
            for L, (v1, v2) in (("u", ("u_uv", "u_wu")), ("v", ("v_uv", "v_vw")), ("w", ("w_vw", "w_wu"))):
                parent = {v1: None}
                q = [v1]
                while q:
                    cur = q.pop(0)
                    if cur == v2:
                        break
                    for x, y in ineqs_by_l[L]:
                        if x == cur and y not in parent:
                            parent[y] = (cur, (x, y))
                            q.append(y)
                        elif y == cur and x not in parent:
                            parent[x] = (cur, (x, y))
                            q.append(x)
                if v2 not in parent:
                    conn_ok = False
                    break
                paths[L] = (parent, v1, v2)
            if not conn_ok:
                continue

            sig = (
                tuple(sorted((L, tuple(sorted(ineqs_by_l[L]))) for L in "uvw")),
                tuple(sorted((roles[i], full[i][0][0], full[i][1][0], full[i][0][2], full[i][1][2]) for i in range(n))),
            )
            if sig in seen_sigs:
                continue
            seen_sigs.add(sig)

            wvar = defaultdict(int)
            for L in "uvw":
                parent, v1, v2 = paths[L]
                cur = v2
                while parent[cur] is not None:
                    prev, (a, b) = parent[cur]
                    wvar[a] += 1
                    wvar[b] -= 1
                    cur = prev
            if eval_tri_tropical_witness(n, adj_list, full, roles, wvar, thorough=True):
                trop_sigs.add(sig)
                if trop_example is None:
                    trop_example = {"perm": list(perm), "roles": roles, "weights": dict(wvar)}

            if cnt_hits == 0:
                c = eval_tri_counting_witness(n, adj_list, full, roles)
                if c is not None:
                    cnt_hits += 1
                    cnt_example = {"perm": list(perm), "roles": roles, "nonzero_coeff_cnt": int(sum(abs(x) > 1e-6 for x in c))}

    out = {
        "skeletons": len(skeletons),
        "unique_signed": len(seen_sigs),
        "trop_hits": len(trop_sigs),
        "cnt_hits": cnt_hits,
        "trop_example": trop_example,
        "cnt_example": cnt_example,
    }
    if return_sigs:
        out["seen_sigs"] = seen_sigs
        out["trop_sigs"] = trop_sigs
    return out


def eval_c4_tropical_witness(n, adj_list, full, roles, weights_by_var, thorough=True):
    edge_map = {
        "E12": ("a", "b"),
        "E23": ("b", "c"),
        "E34": ("c", "d"),
        "E41": ("d", "a"),
    }

    def build_and_eval(E12, E23, E34, E41, N_dom=4):
        rels = {"E12": E12, "E23": E23, "E34": E34, "E41": E41}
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

            if role in edge_map:
                k1, k2 = edge_map[role]
                tag = role[1:]
                for x0, y0 in rels[role]:
                    vm = {f"{k1}_{tag}": x0, f"{k2}_{tag}": y0}
                    cs, ce = gc(sp_s, False, vm), gc(sp_e, True, vm)
                    if cs >= ce:
                        return None
                    w = weights_by_var.get(f"{k1}_{tag}", 0) * x0 + weights_by_var.get(f"{k2}_{tag}", 0) * y0
                    R[idx_v].append((cs, ce, w))
            elif role == "C":
                R[idx_v].append((gc(sp_s, False, {}), gc(sp_e, True, {}), 0))
            else:
                vname = sp_s[1] if sp_s[1] is not None else sp_e[1]
                for x in range(1, N_dom + 1):
                    cs, ce = gc(sp_s, False, {vname: x}), gc(sp_e, True, {vname: x})
                    if cs < ce:
                        R[idx_v].append((cs, ce, weights_by_var.get(vname, 0) * x))
        return max_trop_fast(n, adj_list, R)

    fast_checks = [
        (False, [(1, 2)], [(2, 3)], [(3, 4)], [(4, 2)]),
        (True, [(1, 2)], [(2, 3)], [(3, 4)], [(4, 1)]),
        (False, [(2, 1)], [(1, 2)], [(2, 2)], [(2, 1)]),
        (True, [(2, 2)], [(2, 2)], [(2, 2)], [(2, 2)]),
        (False, [(1, 2)], [(2, 1)], [(1, 2)], [(2, 2)]),
        (True, [(3, 1)], [(1, 4)], [(4, 2)], [(2, 3)]),
        (False, [(1, 2), (2, 1)], [(2, 3), (1, 4)], [(3, 1), (4, 2)], [(1, 3), (2, 4)]),
        (True, [(1, 2), (3, 4)], [(2, 4), (4, 1)], [(4, 3), (1, 2)], [(3, 1), (2, 2)]),
    ]
    for is_pos, e1, e2, e3, e4 in fast_checks:
        res = build_and_eval(e1, e2, e3, e4)
        if is_pos:
            if res != 0:
                return False
        else:
            if res is not None and res >= 0:
                return False
    if not thorough:
        return True
    rng = np.random.default_rng(8822)
    for _ in range(16):
        e1 = [(int(a), int(b)) for a in range(1, 4) for b in range(1, 4) if rng.random() < 0.30]
        e2 = [(int(b), int(c)) for b in range(1, 4) for c in range(1, 4) if rng.random() < 0.30]
        e3 = [(int(c), int(d)) for c in range(1, 4) for d in range(1, 4) if rng.random() < 0.30]
        e4 = [(int(d), int(a)) for d in range(1, 4) for a in range(1, 4) if rng.random() < 0.30]
        has_c4 = any(a == a2 and b == b2 and c == c2 and d == d2
                     for a, b in e1 for b2, c in e2 if b == b2
                     for c2, d in e3 if c == c2 for d2, a2 in e4 if d == d2 and a == a2)
        res = build_and_eval(e1, e2, e3, e4)
        if has_c4 and res != 0:
            return False
        if not has_c4 and res is not None and res >= 0:
            return False
    return True


def eval_c4_counting_witness(n, adj_list, full, roles):
    edge_verts = sorted(iv for iv in range(n) if roles[iv] in ("E12", "E23", "E34", "E41"))
    N_dom = 3
    rng = np.random.default_rng(54321)
    test_graphs = [
        ([(1, 2)], [(2, 3)], [(3, 4)], [(4, 1)], 1),
        ([(1, 2)], [(2, 3)], [(3, 4)], [(4, 2)], 0),
        ([(2, 2)], [(2, 2)], [(2, 2)], [(2, 2)], 1),
        ([(2, 1)], [(1, 2)], [(2, 2)], [(2, 1)], 0),
    ]
    # Use sparse N_dom=2 instances for fast 256-column finite-difference solving, then validate on N_dom=3
    for _ in range(290):
        e1 = [(int(a), int(b)) for a in (1, 2) for b in (1, 2) if rng.random() < 0.42]
        e2 = [(int(b), int(c)) for b in (1, 2) for c in (1, 2) if rng.random() < 0.42]
        e3 = [(int(c), int(d)) for c in (1, 2) for d in (1, 2) if rng.random() < 0.42]
        e4 = [(int(d), int(a)) for d in (1, 2) for a in (1, 2) if rng.random() < 0.42]
        c4 = sum(1 for a, b in e1 for b2, c in e2 if b == b2 for c2, d in e3 if c == c2 for d2, a2 in e4 if d == d2 and a == a2)
        test_graphs.append((e1, e2, e3, e4, c4))

    static_R = {}
    for idx_v in range(n):
        if idx_v not in edge_verts:
            sp_s, sp_e = full[idx_v]
            if roles[idx_v] == "C":
                static_R[idx_v] = [(sp_s[0] * 100 + 49, sp_e[0] * 100 + 50)]
            else:
                sgn_v = sp_s[2] if sp_s[1] is not None else sp_e[2]
                xr = range(0, N_dom + 3) if sgn_v == 1 else range(-N_dom - 2, 1)
                lst = []
                for x in xr:
                    cs = sp_s[0] * 100 + 50 + (2 * (sp_s[2] * x) - 1 if sp_s[1] else -1)
                    ce = sp_e[0] * 100 + 50 + (2 * (sp_e[2] * x) if sp_e[1] else 0)
                    if cs < ce:
                        lst.append((cs, ce))
                static_R[idx_v] = lst

    edge_map = {"E12": ("a", "b"), "E23": ("b", "c"), "E34": ("c", "d"), "E41": ("d", "a")}

    def get_row(e1, e2, e3, e4):
        rels = {"E12": e1, "E23": e2, "E34": e3, "E41": e4}
        row = []
        for mask in range(256):
            R = [None] * n
            for iv, val in static_R.items():
                R[iv] = val
            bi = 0
            for iv in edge_verts:
                sh_s = (mask >> bi) & 1
                bi += 1
                sh_e = (mask >> bi) & 1
                bi += 1
                sp_s, sp_e = full[iv]
                role = roles[iv]
                k1, k2 = edge_map[role]
                tag = role[1:]
                lst = []
                for a0, b0 in rels[role]:
                    vm = {f"{k1}_{tag}": a0, f"{k2}_{tag}": b0}
                    cs = sp_s[0] * 100 + 50 + 2 * (sp_s[2] * vm[sp_s[1]] + sh_s) - 1
                    ce = sp_e[0] * 100 + 50 + 2 * (sp_e[2] * vm[sp_e[1]] + sh_e)
                    if cs < ce:
                        lst.append((cs, ce))
                R[iv] = lst
            row.append(count_homomorphisms_fast(n, adj_list, R))
        return row

    m_rows = [get_row(e1, e2, e3, e4) for e1, e2, e3, e4, _ in test_graphs]
    y_arr = np.array([t[4] for t in test_graphs], dtype=np.float64)
    m_mat = np.array(m_rows, dtype=np.float64)
    col_scale = np.maximum(np.max(np.abs(m_mat), axis=0), 1.0)
    m_scaled = m_mat / col_scale
    with np.errstate(all="ignore"):
        c_scaled, _, _, _ = np.linalg.lstsq(m_scaled, y_arr, rcond=1e-9)
        c = c_scaled / col_scale
        pred = m_mat @ c
    if not np.all(np.isfinite(c)) or np.max(np.abs(pred - y_arr)) > 1e-5:
        return None
    for _ in range(12):
        e1 = [(int(a), int(b)) for a in range(1, 4) for b in range(1, 4) if rng.random() < 0.35]
        e2 = [(int(b), int(c)) for b in range(1, 4) for c in range(1, 4) if rng.random() < 0.35]
        e3 = [(int(c), int(d)) for c in range(1, 4) for d in range(1, 4) if rng.random() < 0.35]
        e4 = [(int(d), int(a)) for d in range(1, 4) for a in range(1, 4) if rng.random() < 0.35]
        c4 = sum(1 for a, b in e1 for b2, c in e2 if b == b2 for c2, d in e3 if c == c2 for d2, a2 in e4 if d == d2 and a == a2)
        with np.errstate(all="ignore"):
            val = float(np.dot(get_row(e1, e2, e3, e4), c))
        if abs(val - c4) > 1e-4:
            return None
    return [float(x) for x in c]


def search_sparse_c4_and_1324(n, edges, allow_c=True, only_i12=None, return_sigs=False):
    """Search Sparse 4-Cycle (equivalently 4-partite 1324_4) with full Tropical + Counting verification."""
    adj_list = [sorted(v for v in range(n) if any((u == a and v == b) or (u == b and v == a) for a, b in edges)) for u in range(n)]
    adj_sets = [set(x) for x in adj_list]
    letters = ["a", "b", "c", "d"]
    skeletons = []

    for i12, i23, i34, i41 in itertools.permutations(range(n), 4):
        if only_i12 is not None and i12 != only_i12:
            continue
        rem = [i for i in range(n) if i not in (i12, i23, i34, i41)]
        for perm in itertools.permutations(letters):
            z_of = {perm[0]: 1, perm[1]: 3, perm[2]: 5, perm[3]: 7}
            l_of = {1: perm[0], 3: perm[1], 5: perm[2], 7: perm[3]}

            def e_skel(l1, l2, tag):
                z1, z2 = z_of[l1], z_of[l2]
                if z1 < z2:
                    return (z1, f"{l1}_{tag}", z2, f"{l2}_{tag}")
                return (z2, f"{l2}_{tag}", z1, f"{l1}_{tag}")

            base_sk = {
                i12: e_skel("a", "b", "12"),
                i23: e_skel("b", "c", "23"),
                i34: e_skel("c", "d", "34"),
                i41: e_skel("d", "a", "41"),
            }
            bad = False
            verts4 = (i12, i23, i34, i41)
            for idx_a in range(4):
                for idx_b in range(idx_a + 1, 4):
                    va, vb = verts4[idx_a], verts4[idx_b]
                    if vb in adj_sets[va]:
                        if base_sk[va][2] < base_sk[vb][0] or base_sk[vb][2] < base_sk[va][0]:
                            bad = True
                            break
                if bad:
                    break
            if bad:
                continue

            def aux_skels(rv, tag_idx):
                opts = [("C", 0, None, 8, None)] if allow_c else []
                for L in letters:
                    z = z_of[L]
                    opts.append((f"V{L}_unit", z, f"{L}_x{tag_idx}", z, f"{L}_x{tag_idx}"))
                    opts.append((f"V{L}_pre", 0, None, z, f"{L}_x{tag_idx}"))
                    opts.append((f"V{L}_suf", z, f"{L}_x{tag_idx}", 8, None))
                good = []
                for role, zs, vs, ze, ve in opts:
                    ok = True
                    for nb in verts4:
                        if nb in adj_sets[rv]:
                            nb_zs, _, nb_ze, _ = base_sk[nb]
                            if ze < nb_zs or nb_ze < zs:
                                ok = False
                                break
                    if ok:
                        good.append((role, zs, vs, ze, ve))
                return good

            aux_lists = [aux_skels(rv, k) for k, rv in enumerate(rem)]
            if any(not lst for lst in aux_lists):
                continue

            sk = dict(base_sk)
            roles = {i12: "E12", i23: "E23", i34: "E34", i41: "E41"}
            rem_edges_back = [
                [j for j in range(k) if rem[j] in adj_sets[rem[k]]]
                for k in range(len(rem))
            ]

            def bt_c4(k):
                if k == len(rem):
                    z_links = {"a": [], "b": [], "c": [], "d": []}
                    for a in range(n):
                        for b in adj_sets[a]:
                            if a >= b:
                                continue
                            zsa, vsa, zea, vea = sk[a]
                            zsb, vsb, zeb, veb = sk[b]
                            if zsa == zeb and zsa in l_of and vsa and veb:
                                z_links[l_of[zsa]].append((vsa, veb))
                            if zsb == zea and zsb in l_of and vsb and vea:
                                z_links[l_of[zsb]].append((vsb, vea))
                    for L, (v1, v2) in (
                        ("a", ("a_12", "a_41")),
                        ("b", ("b_12", "b_23")),
                        ("c", ("c_23", "c_34")),
                        ("d", ("d_34", "d_41")),
                    ):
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
                            return
                    skeletons.append((perm, dict(roles), dict(sk)))
                    return

                rv = rem[k]
                backs = rem_edges_back[k]
                for role, zs, vs, ze, ve in aux_lists[k]:
                    ok = True
                    for prev_k in backs:
                        p_zs, _, p_ze, _ = sk[rem[prev_k]]
                        if ze < p_zs or p_ze < zs:
                            ok = False
                            break
                    if ok:
                        roles[rv] = role
                        sk[rv] = (zs, vs, ze, ve)
                        bt_c4(k + 1)

            bt_c4(0)

    seen_sigs = set()
    trop_sigs = set()
    cnt_hits = 0
    trop_example = None
    cnt_example = None

    for perm, roles, sk in skeletons:
        var_names = sorted({v for i in range(n) for v in (sk[i][1], sk[i][3]) if v is not None})
        l_idx = {"a": 0, "b": 1, "c": 2, "d": 3}
        l_of = {1: perm[0], 3: perm[1], 5: perm[2], 7: perm[3]}
        for ls in itertools.product((1, -1), repeat=4):
            sgn_map = {vn: ls[l_idx[vn[0]]] for vn in var_names}
            full = {}
            for i in range(n):
                zs, vs, ze, ve = sk[i]
                full[i] = ((zs, vs, sgn_map[vs] if vs else 0), (ze, ve, sgn_map[ve] if ve else 0))

            ineqs_by_l = {"a": [], "b": [], "c": [], "d": []}
            bad_sign = False
            for a in range(n):
                for b in adj_sets[a]:
                    if a >= b:
                        continue
                    sa, ea = full[a]
                    sb, eb = full[b]
                    for sv, ev in ((sa, eb), (sb, ea)):
                        if sv[0] == ev[0] and sv[1] is not None and ev[1] is not None:
                            L = l_of[sv[0]]
                            if sv[2] != ev[2]:
                                bad_sign = True
                                break
                            if sv[2] == 1:
                                ineqs_by_l[L].append((sv[1], ev[1]))
                            else:
                                ineqs_by_l[L].append((ev[1], sv[1]))
                if bad_sign:
                    break
            if bad_sign:
                continue

            paths = {}
            conn_ok = True
            for L, (v1, v2) in (
                ("a", ("a_12", "a_41")),
                ("b", ("b_12", "b_23")),
                ("c", ("c_23", "c_34")),
                ("d", ("d_34", "d_41")),
            ):
                parent = {v1: None}
                q = [v1]
                while q:
                    cur = q.pop(0)
                    if cur == v2:
                        break
                    for x, y in ineqs_by_l[L]:
                        if x == cur and y not in parent:
                            parent[y] = (cur, (x, y))
                            q.append(y)
                        elif y == cur and x not in parent:
                            parent[x] = (cur, (x, y))
                            q.append(x)
                if v2 not in parent:
                    conn_ok = False
                    break
                paths[L] = (parent, v1, v2)
            if not conn_ok:
                continue

            sig = (
                tuple(sorted((L, tuple(sorted(ineqs_by_l[L]))) for L in "abcd")),
                tuple(sorted((roles[i], full[i][0][0], full[i][1][0], full[i][0][2], full[i][1][2]) for i in range(n))),
            )
            if sig in seen_sigs:
                continue
            seen_sigs.add(sig)

            wvar = defaultdict(int)
            for L in "abcd":
                parent, v1, v2 = paths[L]
                cur = v2
                while parent[cur] is not None:
                    prev, (a, b) = parent[cur]
                    wvar[a] += 1
                    wvar[b] -= 1
                    cur = prev
            if eval_c4_tropical_witness(n, adj_list, full, roles, wvar, thorough=True):
                trop_sigs.add(sig)
                if trop_example is None:
                    trop_example = {"perm": list(perm), "roles": roles, "weights": dict(wvar)}

            if cnt_hits == 0:
                c = eval_c4_counting_witness(n, adj_list, full, roles)
                if c is not None:
                    cnt_hits += 1
                    cnt_example = {"perm": list(perm), "roles": roles, "nonzero_coeff_cnt": int(sum(abs(x) > 1e-6 for x in c))}

    out = {
        "skeletons": len(skeletons),
        "unique_signed": len(seen_sigs),
        "trop_hits": len(trop_sigs),
        "cnt_hits": cnt_hits,
        "trop_example": trop_example,
        "cnt_example": cnt_example,
    }
    if return_sigs:
        out["seen_sigs"] = seen_sigs
        out["trop_sigs"] = trop_sigs
    return out


# ---------------------------------------------------------------------------
# Structural Diagnosis (twins, quotient, pivot W_p, 6-vertex induced subgraphs)
# ---------------------------------------------------------------------------

def is_distance_hereditary(n, adj):
    """Bandelt-Mulder (1986) twin/pendant reduction test for HHDG-free graphs."""
    cur_n = n
    cur_adj = list(adj)
    ops = []
    while cur_n > 1:
        reduced = False
        # 1. Check degree-1 pendant
        for v in range(cur_n):
            if popcnt(cur_adj[v]) == 1:
                u = (cur_adj[v] & -cur_adj[v]).bit_length() - 1
                ops.append(("pendant", v, u))
                keep = [i for i in range(cur_n) if i != v]
                idx_map = {old: new for new, old in enumerate(keep)}
                new_adj = [0] * (cur_n - 1)
                for i in keep:
                    for j in keep:
                        if i < j and ((cur_adj[i] >> j) & 1):
                            a, b = idx_map[i], idx_map[j]
                            new_adj[a] |= 1 << b
                            new_adj[b] |= 1 << a
                cur_adj = new_adj
                cur_n -= 1
                reduced = True
                break
        if reduced:
            continue
        # 2. Check false twin or true twin
        for u in range(cur_n):
            for v in range(u + 1, cur_n):
                is_false = cur_adj[u] == cur_adj[v]
                is_true = (cur_adj[u] | (1 << u)) == (cur_adj[v] | (1 << v))
                if is_false or is_true:
                    ops.append(("true_twin" if is_true else "false_twin", v, u))
                    keep = [i for i in range(cur_n) if i != v]
                    idx_map = {old: new for new, old in enumerate(keep)}
                    new_adj = [0] * (cur_n - 1)
                    for i in keep:
                        for j in keep:
                            if i < j and ((cur_adj[i] >> j) & 1):
                                a, b = idx_map[i], idx_map[j]
                                new_adj[a] |= 1 << b
                                new_adj[b] |= 1 << a
                    cur_adj = new_adj
                    cur_n -= 1
                    reduced = True
                    break
            if reduced:
                break
        if not reduced:
            return False, ops
    return True, ops


def twin_quotient_analysis(n, adj):
    # Iteratively collapse true twins (N[u]==N[v]) and false twins (N(u)==N(v))
    cur_n = n
    cur_adj = list(adj)
    history = []
    while True:
        merged = False
        for u in range(cur_n):
            for v in range(u + 1, cur_n):
                is_false = cur_adj[u] == cur_adj[v]
                is_true = (cur_adj[u] | (1 << u)) == (cur_adj[v] | (1 << v))
                if is_false or is_true:
                    kind = "true_twin" if is_true else "false_twin"
                    history.append((kind, u, v))
                    keep = [i for i in range(cur_n) if i != v]
                    idx_map = {old: new for new, old in enumerate(keep)}
                    new_adj = [0] * (cur_n - 1)
                    for i in keep:
                        for j in keep:
                            if i < j and ((cur_adj[i] >> j) & 1):
                                a, b = idx_map[i], idx_map[j]
                                new_adj[a] |= 1 << b
                                new_adj[b] |= 1 << a
                    cur_adj = new_adj
                    cur_n -= 1
                    merged = True
                    break
            if merged:
                break
        if not merged:
            break

    q_cm = canon_bitmask(cur_n, cur_adj)
    q_name = BLOCK_NAMES.get((cur_n, q_cm), f"{cur_n}v_m{sum(popcnt(x) for x in cur_adj)//2}")
    return {
        "quotient_n": cur_n,
        "quotient_m": sum(popcnt(x) for x in cur_adj) // 2,
        "quotient_name": q_name,
        "quotient_edges": edges_from_adj(cur_n, cur_adj),
        "quotient_is_p4_free": not has_induced_p4(cur_n, cur_adj),
        "twin_steps": len(history),
        "twin_kinds": [h[0] for h in history],
    }


def structural_profile_7(adj):
    edges = edges_from_adj(7, adj)
    degs = sorted((popcnt(adj[u]) for u in range(7)), reverse=True)
    # 6-vertex induced subgraphs
    sub6_names = Counter()
    for sub in SUBS6:
        sadj = [0] * 6
        for i in range(6):
            for j in range(i + 1, 6):
                if (adj[sub[i]] >> sub[j]) & 1:
                    sadj[i] |= 1 << j
                    sadj[j] |= 1 << i
        if is_connected(6, sadj):
            cm = canon_bitmask(6, sadj)
            sub6_names[BLOCK_NAMES.get((6, cm), f"6v_other_m{sum(popcnt(x) for x in sadj)//2}")] += 1

    # Pivot profile: for each p, describe N(p) and W_p = V \ N[p]
    pivots = []
    for p in range(7):
        np_set = [v for v in range(7) if (adj[p] >> v) & 1]
        wp_set = [v for v in range(7) if v != p and not ((adj[p] >> v) & 1)]
        wp_edges = [(u, v) for u in wp_set for v in wp_set if u < v and ((adj[u] >> v) & 1)]
        pivots.append({
            "p": p,
            "deg_p": len(np_set),
            "N_p": np_set,
            "W_p": wp_set,
            "W_p_edges": len(wp_edges),
        })

    return {
        "g6": to_graph6(7, adj),
        "m": len(edges),
        "degs": degs,
        "edges": edges,
        "twin_quotient": twin_quotient_analysis(7, adj),
        "induced_6v_conn": dict(sub6_names),
        "pivots": pivots,
    }


# ---------------------------------------------------------------------------
# Parallel worker routines
# ---------------------------------------------------------------------------

def worker_enum_masks(chunk):
    start_m, end_m = chunk
    pairs7 = list(itertools.combinations(range(7), 2))
    local = {}
    for mask in range(start_m, end_m):
        if popcnt(mask) < 6:
            continue
        adj = [0] * 7
        for bit, (u, v) in enumerate(pairs7):
            if (mask >> bit) & 1:
                adj[u] |= 1 << v
                adj[v] |= 1 << u
        if not is_connected(7, adj):
            continue
        cm = canon_bitmask(7, adj)
        if cm not in local:
            local[cm] = adj
    return local


def worker_gadget_shard(task):
    key, family, n, edges, first_v = task
    t0 = time.time()
    allow_c = n <= 6
    if family == "tri_std":
        res = search_sparse_triangle_graph(n, edges, allow_dup_edge=False, allow_c=allow_c, only_i_uv=first_v, return_sigs=True)
    elif family == "tri_dup":
        res = search_sparse_triangle_graph(n, edges, allow_dup_edge=True, allow_c=allow_c, only_i_uv=first_v, return_sigs=True)
    elif family == "c4_1324":
        res = search_sparse_c4_and_1324(n, edges, allow_c=allow_c, only_i12=first_v, return_sigs=True)
    else:
        raise RuntimeError(f"Unknown gadget family: {family}")
    res["elapsed_s"] = round(time.time() - t0, 3)
    return key, family, res


def merge_gadget_shards(shards):
    sk = 0
    seen = set()
    trop = set()
    cnt_hits = 0
    trop_ex = None
    cnt_ex = None
    elapsed_sum = 0.0
    for s in shards:
        sk += s["skeletons"]
        seen |= s["seen_sigs"]
        trop |= s["trop_sigs"]
        cnt_hits += s["cnt_hits"]
        if trop_ex is None and s["trop_example"] is not None:
            trop_ex = s["trop_example"]
        if cnt_ex is None and s["cnt_example"] is not None:
            cnt_ex = s["cnt_example"]
        elapsed_sum += s.get("elapsed_s", 0.0)
    return {
        "skeletons": sk,
        "unique_signed": len(seen),
        "trop_hits": len(trop),
        "cnt_hits": 1 if cnt_hits > 0 else 0,
        "trop_example": trop_ex,
        "cnt_example": cnt_ex,
        "cpu_time_s": round(elapsed_sum, 3),
    }


# ---------------------------------------------------------------------------
# Main census & reporting
# ---------------------------------------------------------------------------

def run_census(workers, verify_all_masks, out_json, out_md, self_test=False):
    t_start = time.time()
    # 1. Enumerate all 853 connected 7-vertex graphs via 112-extension
    seen7 = {}
    for adj6 in SMALL_CONN[6].values():
        for s in range(1, 64):
            adj7 = list(adj6) + [s]
            for u in range(6):
                if (s >> u) & 1:
                    adj7[u] |= 1 << 6
            cm7 = canon_bitmask(7, adj7)
            if cm7 not in seen7:
                seen7[cm7] = adj7

    if len(seen7) != 853:
        raise RuntimeError(f"Expected 853 connected 7-vtx graphs, got {len(seen7)}")

    # Optional full 2^21 mask cross-check across workers
    if verify_all_masks and not self_test:
        total_masks = 1 << 21
        n_chunks = max(1, workers * 4)
        step = (total_masks + n_chunks - 1) // n_chunks
        chunks = [(i * step, min(total_masks, (i + 1) * step)) for i in range(n_chunks) if i * step < total_masks]
        seen7_full = {}
        with ProcessPoolExecutor(max_workers=workers) as ex:
            for part in ex.map(worker_enum_masks, chunks):
                for cm, adj in part.items():
                    if cm not in seen7_full:
                        seen7_full[cm] = adj
        if set(seen7_full.keys()) != set(seen7.keys()):
            raise RuntimeError(f"Full 2^21 cross-check mismatch: {len(seen7_full)} vs {len(seen7)}")

    c7_cm = canon_bitmask(7, adj_from_edges(7, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 6), (6, 0)]))
    h7_d4_cm = canon_bitmask(7, adj_from_edges(7, [
        (1, 2), (1, 0), (1, 3), (1, 4), (1, 5), (1, 6),
        (2, 0), (2, 3), (2, 4), (2, 5), (2, 6),
        (3, 4), (3, 5), (3, 6), (4, 5),
    ]))
    c4k1k2_cm = canon_bitmask(7, adj_from_edges(7, [
        (0, 1), (0, 2), (1, 2), (1, 3), (1, 4), (1, 5), (1, 6),
        (2, 3), (2, 4), (2, 5), (2, 6), (3, 5), (3, 6), (4, 5), (4, 6),
    ]))
    p3p3k1_cm = canon_bitmask(7, adj_from_edges(7, [
        (0, 1), (0, 2), (0, 3), (1, 2), (2, 3),
        (0, 4), (0, 5), (0, 6), (4, 5), (5, 6),
    ]))

    # 2. Classify all 853 graphs
    stats = Counter()
    hard_first_core = Counter()
    hard_2c_first_core = Counter()
    cograph_2c_depths = Counter()
    cograph_sep_depths = Counter()
    sep_block_sigs = Counter()
    sep_larger_blocks_seen = Counter()

    open_2c_p4_items = []
    cograph_2c_examples = []
    sep_larger_examples = []

    for cm in sorted(seen7.keys()):
        adj = seen7[cm]
        tc = is_2connected(7, adj)
        if tc:
            stats["total_2conn"] += 1
        else:
            stats["total_sep"] += 1

        first_core, all_cores = find_forbidden_cores_7(adj)
        is_c7 = cm == c7_cm
        is_dh, dh_ops = is_distance_hereditary(7, adj)
        expected_dh = (first_core is None) and (not is_c7)
        if is_dh != expected_dh:
            raise RuntimeError(f"Bandelt-Mulder HHDG mismatch on cm={cm}: is_dh={is_dh} expected={expected_dh}")
        if is_dh:
            stats["hhdg_free_total"] += 1

        if first_core is not None:
            stats["hard_5core_total"] += 1
            hard_first_core[first_core] += 1
            if tc:
                stats["hard_5core_2conn"] += 1
                hard_2c_first_core[first_core] += 1
            else:
                stats["hard_5core_sep"] += 1
            continue

        # Free of {C5, House, Gem, C6, Domino}
        stats["free_total"] += 1
        p4 = has_induced_p4(7, adj)
        p3k1 = has_induced_p3_k1(7, adj)

        if tc:
            stats["free_2conn"] += 1
            if not p4:
                stats["free_2conn_cograph"] += 1
                depth, expr = cotree_decompose(list(range(7)), adj)
                cograph_2c_depths[depth] += 1
                if not p3k1:
                    stats["free_2conn_thm2_cluster_join"] += 1
                else:
                    stats["free_2conn_cograph_with_p3k1"] += 1
                    if cm in (h7_d4_cm, c4k1k2_cm):
                        stats["free_2conn_thm4b"] += 1
                    else:
                        stats["free_2conn_thm4a_conditional"] += 1
                if len(cograph_2c_examples) < 12 or depth >= 4:
                    cograph_2c_examples.append({
                        "g6": to_graph6(7, adj),
                        "m": len(edges_from_adj(7, adj)),
                        "depth": depth,
                        "cotree": expr,
                        "p3_k1_free": not p3k1,
                    })
            else:
                stats["free_2conn_induced_p4"] += 1
                if is_c7:
                    stats["free_2conn_c7"] += 1
                else:
                    stats["free_2conn_new_open"] += 1
                prof = structural_profile_7(adj)
                prof["is_c7"] = is_c7
                prof["is_hhdg_free"] = is_dh
                prof["dh_peel_ops"] = [[op, int(a), int(b)] for op, a, b in dh_ops]
                prof["canon"] = cm
                open_2c_p4_items.append(prof)
        else:
            stats["free_sep"] += 1
            blocks, cuts = tarjan_blocks(7, adj)
            blk_names = tuple(sorted(BLOCK_NAMES.get((bk, bcm), f"{bk}v_m{sum(popcnt(x) for x in badj)//2}") for bk, bcm, _, badj in blocks))
            all_thm3 = all((bk, bcm) in THM3_BLOCK_KEYS for bk, bcm, _, _ in blocks)
            if not p4:
                stats["free_sep_cograph"] += 1
                depth, expr = cotree_decompose(list(range(7)), adj)
                cograph_sep_depths[depth] += 1
                if all_thm3:
                    stats["free_sep_cograph_and_thm3"] += 1
                else:
                    stats["free_sep_cograph_thm3a_larger_block"] += 1
            else:
                stats["free_sep_induced_p4"] += 1
                if all_thm3:
                    stats["free_sep_p4_thm3"] += 1
                else:
                    stats["free_sep_p4_larger_block"] += 1
                    sep_block_sigs[blk_names] += 1
                    for bk, bcm, _, badj in blocks:
                        if (bk, bcm) not in THM3_BLOCK_KEYS:
                            sep_larger_blocks_seen[BLOCK_NAMES.get((bk, bcm), f"{bk}v_unk")] += 1
                    if len(sep_larger_examples) < 15:
                        sep_larger_examples.append({
                            "g6": to_graph6(7, adj),
                            "blocks": list(blk_names),
                            "cuts": cuts,
                        })
            if not p4 and cm == p3p3k1_cm:
                stats["free_sep_thm4b_p3p3k1"] += 1
            if all_thm3:
                stats["free_sep_all_thm3"] += 1

    if stats["total_2conn"] != 468:
        raise RuntimeError(f"Expected 468 2-connected 7-vtx graphs, got {stats['total_2conn']}")
    uncond_total = stats["free_sep"] + stats["free_2conn_thm2_cluster_join"] + stats["free_2conn_thm4b"]
    cond_total = stats["free_2conn_thm4a_conditional"]
    open_total = stats["free_2conn_new_open"]
    if uncond_total != 275 or cond_total != 14 or open_total != 19 or (uncond_total + cond_total + open_total) != stats["hhdg_free_total"]:
        raise RuntimeError(
            f"Frozen Thm 3A+4B census mismatch: uncond={uncond_total}, cond={cond_total}, open={open_total}, total={stats['hhdg_free_total']}"
        )

    open_2c_p4_items.sort(key=lambda x: (x["m"], x["degs"], x["g6"]))

    # 3. Parallel gadget search on positive controls, negative controls, and ALL 20 open_2c_p4 items
    controls = [
        (-1, "PosCtrl_C5", 5, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 0)]),
        (-2, "PosCtrl_House", 5, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 0), (1, 4)]),
        (-3, "PosCtrl_Gem", 5, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 0), (1, 4), (1, 3)]),
        (-4, "PosCtrl_C6", 6, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 0)]),
        (-5, "PosCtrl_Domino", 6, [(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 0), (1, 4)]),
        (-6, "NegCtrl_Open1_K33e", 6, [(0, 1), (0, 5), (1, 2), (1, 4), (2, 3), (2, 5), (3, 4), (4, 5)]),
        (-7, "NegCtrl_Open2_m9", 6, [(0, 2), (0, 3), (0, 5), (1, 2), (1, 3), (2, 3), (2, 4), (3, 4), (4, 5)]),
        (-8, "NegCtrl_Open3_m10", 6, [(0, 2), (0, 3), (0, 4), (0, 5), (1, 2), (1, 3), (2, 3), (2, 4), (3, 4), (4, 5)]),
    ]
    tasks = list(controls)
    for idx, item in enumerate(open_2c_p4_items):
        lbl = "K7_C7" if item["is_c7"] else f"K7_Open_{idx:02d}_{item['g6']}"
        tasks.append((idx, lbl, 7, item["edges"]))

    if self_test:
        # In fast local self-test, only run PosCtrl_C5, PosCtrl_C6, NegCtrl_Open1, and C7
        tasks = [t for t in tasks if t[1] in ("PosCtrl_C5", "PosCtrl_C6", "NegCtrl_Open1_K33e", "K7_C7")]

    # Sharded Wave 1: tri_std + c4_1324 across all first_v shards
    shard_jobs_w1 = []
    for idx, lbl, n, edges in tasks:
        key = lbl if idx < 0 else idx
        for fv in range(n):
            shard_jobs_w1.append((key, "tri_std", n, edges, fv))
            shard_jobs_w1.append((key, "c4_1324", n, edges, fv))

    grouped = defaultdict(lambda: defaultdict(list))
    with ProcessPoolExecutor(max_workers=workers) as ex:
        for key, fam, res in ex.map(worker_gadget_shard, shard_jobs_w1):
            grouped[key][fam].append(res)

    merged_by_key = {}
    shard_jobs_w2 = []
    for idx, lbl, n, edges in tasks:
        key = lbl if idx < 0 else idx
        tri_std_m = merge_gadget_shards(grouped[key]["tri_std"])
        c4_m = merge_gadget_shards(grouped[key]["c4_1324"])
        merged_by_key[key] = {
            "tri_std": tri_std_m,
            "tri_dup": {"skeletons": 0, "unique_signed": 0, "trop_hits": 0, "cnt_hits": 0, "trop_example": None, "cnt_example": None, "cpu_time_s": 0.0},
            "c4_1324": c4_m,
        }
        if tri_std_m["trop_hits"] == 0 and tri_std_m["cnt_hits"] == 0 and c4_m["trop_hits"] == 0 and c4_m["cnt_hits"] == 0:
            for fv in range(n):
                shard_jobs_w2.append((key, "tri_dup", n, edges, fv))

    if shard_jobs_w2:
        grouped_w2 = defaultdict(list)
        with ProcessPoolExecutor(max_workers=workers) as ex:
            for key, fam, res in ex.map(worker_gadget_shard, shard_jobs_w2):
                grouped_w2[key].append(res)
        for key, shards in grouped_w2.items():
            merged_by_key[key]["tri_dup"] = merge_gadget_shards(shards)

    ctrl_results = {}
    k7_gadget_results = {}
    for idx, lbl, n, edges in tasks:
        key = lbl if idx < 0 else idx
        res = merged_by_key[key]
        res["elapsed_s"] = round(res["tri_std"]["cpu_time_s"] + res["tri_dup"]["cpu_time_s"] + res["c4_1324"]["cpu_time_s"], 3)
        if idx < 0:
            ctrl_results[lbl] = res
        else:
            k7_gadget_results[idx] = res

    # Verify positive/negative controls sanity
    for pname in ("PosCtrl_C5", "PosCtrl_C6"):
        if ctrl_results[pname]["tri_std"]["trop_hits"] == 0 or ctrl_results[pname]["tri_std"]["cnt_hits"] == 0:
            raise RuntimeError(f"Positive control {pname} failed Sparse Triangle detection!")
    if ctrl_results["PosCtrl_C6"]["c4_1324"]["cnt_hits"] == 0:
        raise RuntimeError("Positive control PosCtrl_C6 failed Sparse C4 / 1324_4 counting detection!")
    for nname in ("NegCtrl_Open1_K33e",):
        nr = ctrl_results[nname]
        if nr["tri_std"]["trop_hits"] > 0 or nr["tri_std"]["cnt_hits"] > 0 or nr["c4_1324"]["trop_hits"] > 0 or nr["c4_1324"]["cnt_hits"] > 0:
            raise RuntimeError(f"Negative control {nname} unexpectedly hit gadget!")

    for idx, item in enumerate(open_2c_p4_items):
        if idx in k7_gadget_results:
            item["gadget_search"] = k7_gadget_results[idx]

    elapsed = round(time.time() - t_start, 2)

    # Summarize undecided vs gadget-hit among 20 open_2c_p4
    k7_gadget_hit_count = 0
    k7_undecided_count = 0
    for item in open_2c_p4_items:
        gs = item.get("gadget_search")
        if gs is None:
            continue
        hit = (
            gs["tri_std"]["trop_hits"] > 0
            or gs["tri_std"]["cnt_hits"] > 0
            or gs["tri_dup"]["trop_hits"] > 0
            or gs["tri_dup"]["cnt_hits"] > 0
            or gs["c4_1324"]["trop_hits"] > 0
            or gs["c4_1324"]["cnt_hits"] > 0
        )
        item["gadget_hit"] = hit
        if hit:
            k7_gadget_hit_count += 1
        else:
            k7_undecided_count += 1

    atlas = {
        "summary": {
            "total_connected_k7": len(seen7),
            "total_2conn_k7": stats["total_2conn"],
            "total_sep_k7": stats["total_sep"],
            "hard_5core_total": stats["hard_5core_total"],
            "hard_5core_2conn": stats["hard_5core_2conn"],
            "hard_5core_sep": stats["hard_5core_sep"],
            "hard_5core_first_witness": dict(hard_first_core),
            "hard_5core_2conn_first_witness": dict(hard_2c_first_core),
            "hard_hhdg_6core_total": stats["hard_5core_total"] + stats["free_2conn_c7"],
            "hhdg_free_total": stats["hhdg_free_total"],
            "hhdg_unconditional_upper_total": uncond_total,
            "hhdg_unconditional_sep_thm3_3a": stats["free_sep"],
            "hhdg_unconditional_2conn_thm2": stats["free_2conn_thm2_cluster_join"],
            "hhdg_unconditional_2conn_thm4b": stats["free_2conn_thm4b"],
            "hhdg_conditional_thm4a_total": cond_total,
            "hhdg_open_undecided_total": open_total,
            "free_total": stats["free_total"],
            "free_2conn": stats["free_2conn"],
            "free_2conn_cograph": stats["free_2conn_cograph"],
            "free_2conn_thm2_cluster_join": stats["free_2conn_thm2_cluster_join"],
            "free_2conn_cograph_with_p3k1": stats["free_2conn_cograph_with_p3k1"],
            "free_2conn_thm4b": stats["free_2conn_thm4b"],
            "free_2conn_thm4a_conditional": stats["free_2conn_thm4a_conditional"],
            "free_2conn_induced_p4": stats["free_2conn_induced_p4"],
            "free_2conn_c7": stats["free_2conn_c7"],
            "free_2conn_new_open": stats["free_2conn_new_open"],
            "free_sep": stats["free_sep"],
            "free_sep_cograph": stats["free_sep_cograph"],
            "free_sep_cograph_and_thm3": stats["free_sep_cograph_and_thm3"],
            "free_sep_cograph_thm3a_larger_block": stats["free_sep_cograph_thm3a_larger_block"],
            "free_sep_thm4b_p3p3k1": stats["free_sep_thm4b_p3p3k1"],
            "free_sep_induced_p4": stats["free_sep_induced_p4"],
            "free_sep_p4_thm3": stats["free_sep_p4_thm3"],
            "free_sep_p4_larger_block": stats["free_sep_p4_larger_block"],
            "free_sep_all_thm3": stats["free_sep_all_thm3"],
            "cograph_2c_depths": dict(sorted(cograph_2c_depths.items())),
            "cograph_sep_depths": dict(sorted(cograph_sep_depths.items())),
            "sep_larger_blocks_seen": dict(sep_larger_blocks_seen),
            "sep_larger_block_signatures": {" + ".join(k): v for k, v in sep_block_sigs.most_common()},
            "k7_open_2c_p4_gadget_hits": k7_gadget_hit_count,
            "k7_open_2c_p4_undecided": k7_undecided_count,
            "workers": workers,
            "verify_all_masks": verify_all_masks,
            "self_test": self_test,
            "elapsed_s": elapsed,
        },
        "controls": ctrl_results,
        "cograph_2c_samples": cograph_2c_examples,
        "sep_larger_block_samples": sep_larger_examples,
        "open_2c_p4_graphs": open_2c_p4_items,
    }

    if out_json:
        os.makedirs(os.path.dirname(os.path.abspath(out_json)), exist_ok=True)
        with open(out_json, "w", encoding="utf-8") as f:
            json.dump(atlas, f, indent=2)

    if out_md:
        os.makedirs(os.path.dirname(os.path.abspath(out_md)), exist_ok=True)
        s = atlas["summary"]
        lines = [
            "# k=7 Full Graph Atlas & Dichotomy Frontier Census",
            "",
            f"- Elapsed: `{s['elapsed_s']}s` (`workers={workers}`, `verify_all_masks={verify_all_masks}`)",
            f"- Total non-isomorphic connected graphs (`|V|=7`): **`{s['total_connected_k7']}`** (`2-connected = {s['total_2conn_k7']}`, `separable = {s['total_sep_k7']}`)",
            "",
            "## (a) Direct Induced Forbidden-Core Hard Graphs (`{C5, House, Gem, C6, Domino}`)",
            f"- Total hard (`5-core`): **`{s['hard_5core_total']}`** (`2-conn = {s['hard_5core_2conn']}`, `sep = {s['hard_5core_sep']}`)",
            f"- First-witness breakdown (all): `{s['hard_5core_first_witness']}`",
            f"- First-witness breakdown (2-conn): `{s['hard_5core_2conn_first_witness']}`",
            f"- Adding `C7` (only new minimal non-HHDG hole at `k=7`): **`{s['hard_hhdg_6core_total']}`** non-HHDG hard graphs (`{s['hhdg_free_total']}` HHDG-free distance-hereditary graphs verified exact by true/false twin + pendant peeling to `K1`).",
            "",
            "## (b) Remaining `{C5, House, Gem, C6, Domino}`-Free Set (`309` graphs = `1` `C7` + `308` HHDG-free)",
            f"- Total core-free: **`{s['free_total']}`** (`HHDG-free distance-hereditary = {s['hhdg_free_total']}`, `C7 = {s['free_2conn_c7']}`)",
            f"- Frozen `v3` Dichotomy Status over `308` HHDG-Free Graphs (`275 + 14 + 19 = 308`):",
            f"  - Unconditional $O_H(N \\log(2+N))$ (Thm 3 + Thm 3A + Thm 2 + Thm 4B): **`{s['hhdg_unconditional_upper_total']}/{s['hhdg_free_total']}`** (`{s['hhdg_unconditional_sep_thm3_3a']}` separable + `{s['hhdg_unconditional_2conn_thm2']}` 2-conn Thm 2 + `{s['hhdg_unconditional_2conn_thm4b']}` 2-conn Thm 4B `H7^d4`, `(C4+K1) v K2`)",
            f"  - Exact CDQ implementation (`solve_cograph_cdq`, Thm 4A; worst-case near-linear upper bound open): **`{s['hhdg_conditional_thm4a_total']}/{s['hhdg_free_total']}`**",
            f"  - Open / undecided 2-connected `NC-DH` cores (`0/0` template gadget hits): **`{s['hhdg_open_undecided_total']}/{s['hhdg_free_total']}`**",
            f"  - **2-Connected (`{s['free_2conn']}`)**:",
            f"    - Pure cographs (`P4`-free): **`{s['free_2conn_cograph']}`** (`Thm 2 cluster-join = {s['free_2conn_thm2_cluster_join']}`, `P3+K1-containing = {s['free_2conn_cograph_with_p3k1']}` = `{s['free_2conn_thm4b']}` Thm 4B unconditional + `{s['free_2conn_thm4a_conditional']}` exact CDQ impl. / worst-case near-linear open; cotree node-depths `{s['cograph_2c_depths']}`, where canonical `K1`-leaf edge-depth = `node_depth - 1`)",
            f"    - Induced-`P4` 2-connected: **`{s['free_2conn_induced_p4']}`** (`C7 = {s['free_2conn_c7']}`, open undecided `NC-DH` = `{s['free_2conn_new_open']}`)",
            f"  - **Separable / Cut-Vertex (`{s['free_sep']}`, all unconditionally $O_H(N \\log(2+N))$ via Thm 3 + Thm 3A over $|V|\\le 6$ blocks)**:",
            f"    - Pure cographs (`P4`-free, closed unconditionally via Thm 3 + Thm 3A over $|V|\\le 6$ blocks): **`{s['free_sep_cograph']}`** (`also in Thm 3 = {s['free_sep_cograph_and_thm3']}` incl. `(P3+P3) v K1` via two 4-vtx `K4-e` blocks, `larger 5/6-vtx cograph block via Thm 3A = {s['free_sep_cograph_thm3a_larger_block']}`, cotree node-depths `{s['cograph_sep_depths']}`)",
            f"    - Induced-`P4` covered explicitly by Thm 3 (`blocks in {{K2,Kr,C4,K4-e}}`): **`{s['free_sep_p4_thm3']}`**",
            f"    - Induced-`P4` with 5/6-vtx easy blocks (closed unconditionally by Semiring Block-Closure Thm 3A): **`{s['free_sep_p4_larger_block']}`**",
            f"    - Larger blocks appearing in separable P4 graphs: `{s['sep_larger_blocks_seen']}`",
            "",
            "## (c) Control Sanity & Open 2-Connected Induced-`P4` `k=7` Frontier (`20` graphs)",
            "",
            "### Controls",
            "| Control | Tri-Trop | Tri-Cnt | C4/1324-Trop | C4/1324-Cnt |",
            "|---|---:|---:|---:|---:|",
        ]
        for cname, cres in sorted(ctrl_results.items()):
            lines.append(
                f"| `{cname}` | {cres['tri_std']['trop_hits']} | {cres['tri_std']['cnt_hits']} | "
                f"{cres['c4_1324']['trop_hits']} | {cres['c4_1324']['cnt_hits']} |"
            )

        lines.extend([
            "",
            "### 20 Induced-`P4` `{C5, House, Gem, C6, Domino}`-Free 2-Connected `k=7` Graphs",
            "| # | `g6` | `m` | `degs` | HHDG? | Twin Quotient | Tri(Std) T/C | Tri(Dup) T/C | C4/1324 T/C | Status |",
            "|---:|---|---:|---|---|---|---|---:|---:|---|",
        ])
        for idx, item in enumerate(open_2c_p4_items):
            gs = item.get("gadget_search")
            tq = item["twin_quotient"]
            tq_s = f"{tq['quotient_name']} (n={tq['quotient_n']}, {'P4-free' if tq['quotient_is_p4_free'] else 'P4'})"
            dh_s = "DH" if item["is_hhdg_free"] else "C7-Hole"
            if gs:
                ts = f"{gs['tri_std']['trop_hits']}/{gs['tri_std']['cnt_hits']}"
                td = f"{gs['tri_dup']['trop_hits']}/{gs['tri_dup']['cnt_hits']}"
                c4s = f"{gs['c4_1324']['trop_hits']}/{gs['c4_1324']['cnt_hits']}"
                st = "HARD_GADGET" if item.get("gadget_hit") else "OPEN_UNDECIDED"
            else:
                ts = td = c4s = "-"
                st = "SKIPPED"
            lines.append(
                f"| {idx} | `` {item['g6']} `` | {item['m']} | `{item['degs']}` | {dh_s} | {tq_s} | {ts} | {td} | {c4s} | **{st}** |"
            )

        lines.extend(["", "### Detailed Adjacency, Twin-Peel & Pivot Structure of Remaining Undecided Graphs", ""])
        for idx, item in enumerate(open_2c_p4_items):
            if item.get("gadget_hit") is False:
                tq = item["twin_quotient"]
                lines.append(f"#### `#{idx}` `` {item['g6']} `` (`m={item['m']}`, `degs={item['degs']}`, `HHDG-free={item['is_hhdg_free']}`)")
                lines.append(f"- Edges: `{item['edges']}`")
                lines.append(f"- Twin Quotient: `{tq['quotient_name']}` (`n={tq['quotient_n']}, m={tq['quotient_m']}, edges={tq['quotient_edges']}`, `steps={tq['twin_steps']} {tq['twin_kinds']}`)")
                lines.append(f"- DH Peel Sequence (from n=7 to K1): `{item['dh_peel_ops']}`")
                lines.append(f"- Induced 6-vtx connected subgraphs: `{item['induced_6v_conn']}`")
                piv_summary = ", ".join(f"p={p['p']}(deg={p['deg_p']},|Wp|={len(p['W_p'])},eWp={p['W_p_edges']})" for p in item["pivots"])
                lines.append(f"- Pivots: `{piv_summary}`")
                lines.append("")

        with open(out_md, "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")

    return atlas


def main():
    parser = argparse.ArgumentParser(description="7-vertex connected graph census and gadget search")
    parser.add_argument("--workers", type=int, default=8)
    parser.add_argument("--verify-all-masks", action="store_true")
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--out-json", type=str, default="k7_frontier_atlas.json")
    parser.add_argument("--out-md", type=str, default="k7_frontier_summary.md")
    args = parser.parse_args()
    atlas = run_census(
        workers=args.workers,
        verify_all_masks=args.verify_all_masks,
        out_json=args.out_json,
        out_md=args.out_md,
        self_test=args.self_test,
    )
    print(json.dumps(atlas["summary"], indent=2))


if __name__ == "__main__":
    main()
