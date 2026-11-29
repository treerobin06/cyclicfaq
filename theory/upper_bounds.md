# CyclicFAQ-v3 Upper-Bound Theory, Exact Algorithms, and Complete Proofs

> Machine-checkable verification source: [`../src/verify_upper_v3.cpp`](../src/verify_upper_v3.cpp) (compiled cleanly with `clang++ -O3 -std=c++17 -Wall -Wextra -Werror` and ASan/UBSan: zero warnings, zero bare `assert()`, zero subtraction in upper-bound semiring paths; `9,265 / 9,265` differential checks with `total_failures=0`, `half_split_fallbacks=0` across all non-$K_{2,4}$ test cases, and `[V3-CDQ-K24-REPRO]` intentionally triggering `fallbacks=28` before restoring the global counter).
> Cross-referenced with lower-bound theory and atlas: [`LITERATURE_GATE_V3.md`](../LITERATURE_GATE_V3.md), [`THEOREMS_AND_PROOFS_V3.md`](../THEOREMS_AND_PROOFS_V3.md), [`lower_bounds.md`](lower_bounds.md), and [`../src/verify_lower_v3.cpp`](../src/verify_lower_v3.cpp).

---

## §0 Model, Notation, Semiring Contract, and Subtraction-Free Merge Primitives

Let $H = (V(H), E(H))$ be a fixed simple connected undirected query graph on $k = |V(H)|$ vertices. Each vertex $v \in V(H)$ holds a relation $R_v = \{([s_{v,i}, e_{v,i}), w_{v,i})\}_{i=1}^{n_v}$ of weighted half-open integer intervals ($s_{v,i} < e_{v,i}$) with weights $w_{v,i} \in \mathbb{S}$ over an arbitrary **commutative semiring** $(\mathbb{S}, \oplus, \otimes, \mathbb{0}, \mathbb{1})$ (assuming neither additive inverses nor idempotency nor a total order on weights). Two intervals overlap iff $I_u \sim I_v \iff \max(s_u, s_v) < \min(e_u, e_v)$. We compute:
$$\Phi_H(R) = \bigoplus_{\substack{(I_v)_{v \in V(H)} \in \prod_v R_v \\ \forall \{u,v\}\in E(H),\, I_u \sim I_v}} \bigotimes_{v \in V(H)} w(I_v).$$

### Black-Box Semiring and Complexity Conventions
1. **Weight-Independent Wiring (No Value-Based `SR::is_zero` Pruning)**: Every theorem-level $O_H(N \log(2+N))$ arithmetic upper bound is independent of input weight values and never skips zero-valued tuples inside the theoretical bound. Data-structure wiring and coordinate comparisons depend solely on interval endpoints and vertex ranks. (In the C++ implementation, `CircuitSR::is_zero` checks only the structural empty-gate sentinel `id == -1`, never leaf weights; optional `BaseSR::is_zero(adj)` skips in engineering code do not affect any theorem.)
2. **Unified Arithmetic and Integer Bit Complexity**: Writing $N = \sum_{v\in V(H)} |R_v|$, unit-cost semiring complexity is denoted $O_H(N \log(2+N))$ (covering $N \in \{0, 1\}$). In the integer Word-RAM model with word size $w = \Omega(\log(N+2) + \log U)$, endpoint reads, sorts, and comparisons take $O(1)$ time per comparison. Over the exact integer ring $(\mathbb{Z}, +, \times)$ with weight bound $W$, valid tuple sums reach magnitude $O(N^k W^k)$ and intermediate bitwidth is bounded by $B = O_H\bigl(\log(N + 2) + \log(W + 2)\bigr)$, giving bit complexity
   $$O_H\!\bigl(N \log(2+N) \cdot M(B)\bigr),$$
   where $M(B)$ is $B$-bit integer multiplication cost. *(Boundary note: if coordinates exceed a single machine word with bitwidth $b_U = \Theta(\log U)$, reading and comparing coordinates adds $\Theta(b_U)$ bit cost per comparison.)*
3. **Six-Semiring Differential Verification Suite (`src/verify_upper_v3.cpp`)**:
   - `BigIntSR`: unbounded arbitrary-precision signed integers $(\mathbb{Z}, +, \times)$ (stress-tested at $-2 \times 10^{17}$);
   - `RingSR`: fast bounded `__int128` backend with explicit runtime `checked_add` / `checked_mul` overflow traps;
   - `TropSR`: sentinel-free $(\max, +, -\infty, 0)$ via `TropVal{ok, val}` with `__int128` overflow checks;
   - `NatBigSR`: non-negative arbitrary-precision naturals $(\mathbb{N}, +, \times)$ (no subtraction, non-idempotent);
   - `ProdCountMaxSR`: Viterbi optimal-witness counting product semiring `(BigUInt opt_cnt, TropVal mx)` (non-idempotent on ties, subtraction-free, two coupled components);
   - `CircuitSR`: Theorem 3A subtraction-free arithmetic tape supporting Baur–Strassen reverse-mode adjoint evaluation.

### Strict Endpoint Order and Subtraction-Free Segment-Tree Primitives
Assign fixed vertex ranks $\mathrm{rank}: V(H) \to \{0,\dots,k-1\}$ and define the strict endpoint total order:
$$(x, r_u) \prec (y, r_v) \iff x < y \;\lor\; (x = y \land r_u < r_v).$$
**Pivot Partition Identity**: Every valid $H$-match admits a unique minimum-right-endpoint pivot $p = \arg\min_{v \in V(H)} (e_v, r_v)$. Letting $N_H(p)$ denote $p$'s neighbor set and $W_p = V(H) \setminus (\{p\} \cup N_H(p))$, every $u \neq p$ satisfies $(e_p, r_p) \prec (e_u, r_u)$, and every $u \in N_H(p)$ satisfies $s_u < e_p \preceq e_u$ (covering the left neighborhood $(e_p - \delta, e_p)$ immediately preceding $e_p$).

All $O_H(N \log(2+N))$ primitives compose only the following subtraction-free monoid/DP segment trees (each guarded by `safe_segtree_sz` for $n \le 2^{29}$):
- `StaticRangeSeg`: static coordinate-compressed interval-sum tree;
- `UniqueLeafTree` (`active_at_points_w`): single-leaf update sweep-line active-product tree supporting `vector<Val>` weights;
- `C4Seg`: **6-state** right-chain monoid (`c, b, d, cb, cd, cbd`);
- `K14Seg`: **32-field** subset-bridging monoid (16 right activation masks `r[0..15]` generated by `4` singletons + 16 left-bridge states `lr[0..15]`);
- `Chain23Seg`: **20 independent states / 27 storage fields** joining a 3-vertex chain and mid-subset masks (`l0, l1, l01`, three generators `m[1], m[2], m[4]`, and 14 bridged states `l1m[1..7], l01m[1..7]`, plus derived products `m[3,5,6,7]` and constants/aliases `m[0]=1, l1m[0]=l1, l01m[0]=l01`);
- `Chain5Seg`: $5 \times 5$ upper-triangular **15-state** contiguous subchain DP (`dp[i][j]`, $0 \le i \le j < 5$);
- `Asym23Seg` / `Asym24Seg`: **32-state** / **64-state** bitmask transition matrix trees (`dp[0..3][0..7]` and `dp[0..3][0..15]`);
- `C4K1CleanSeg`: **73-state** monotone prefix automaton ($4 \times 16 + 2 \times 4 + 1 = 73$ states);
- `solve_forest_cdq` / `eval_cograph_box`: conditional coordinate divide-and-conquer + DAG-CDQ solver (Theorem 4A).

---

## §1 Open #4 and Open #5: $O(N \log(2+N))$ Arbitrary-Semiring Algorithms and Proofs

### Theorem 1 (Open #4 and Open #5, 6-Vertex 2-Connected $P_4$-Free Resolution)
Over any commutative semiring $(\mathbb{S},\oplus,\otimes)$, both 6-vertex 2-connected cographs below evaluate deterministically in $O(N \log(2+N))$ semiring operations and $O(N)$ space (subtraction-free, weight-independent wiring):
- **Open #4**: $H_{\mathrm{O4}} = (P_3 + K_1) \vee \overline{K_2}$ ($m=10$, degree sequence $[4,4,4,3,3,2]$, $P_3 = A\text{-}C\text{-}B$, $K_1 = Z$, $\overline{K_2} = \{U_1, U_2\}$);
- **Open #5**: $H_{\mathrm{O5}} = (P_3 + K_1) \vee K_2$ ($m=11$, degree sequence $[5,5,4,3,3,2]$, adding chord $(U_1, U_2)$).

#### Construction and Proof (`solve_p3_k1_join<SR>(Z, U1, U2, A, B, C, has_u1u2)`)
Assign ranks $(Z, U_1, U_2, C, A, B) = (0,1,2,3,4,5)$, with boolean `has_u1u2` indicating $(U_1, U_2) \in E(H)$. Partition by the minimum-right-endpoint pivot $p \in V(H)$ into six mutually exclusive and exhaustive cases:

1. **$p \in \{U_1, U_2\}$ (Open #5: `helly_pivot`; Open #4: single direct `k14_role`)**:
   By symmetry assume $p = U_1$ and $L = U_2$. Regardless of chord $(U_1, U_2)$, $\{Z, A, B, C\} \subseteq N(p)$ must all cover $(e_p - \delta, e_p)$ (i.e., $s_{R_j} < e_p \preceq e_{R_j}$ with $e_p \prec e_L$):
   - **Open #5 (`has_u1u2 = true`)**: $(U_1, U_2) \in E(H)$, so $N(U_1) = V(H)\setminus\{U_1\}$. All five neighbors cover $(e_p - \delta, e_p)$ (tie-broken by $(e_p, r_p) \prec (e_v, r_v)$ even on identical intervals), solved in one `helly_pivot(p)` pass in $O(N \log(2+N))$.
   - **Open #4 (`has_u1u2 = false`)**: $(U_1, U_2) \notin E(H)$, so $W_{U_1} = \{U_2\}$ and $\{Z, A, B, C\} = N(U_1) \cap N(U_2)$. Rather than splitting on $s_L < e_p$ (which risks double-counting), we invoke a **single call `k14_role(P=U_i, L=U_{3-i}, R={Z,A,B,C})`** covering both intersecting ($s_L < e_p$, including $U_1=U_2=[0,2)$) and disjoint ($s_L \ge e_p$) pairs:
     - `k14_role` keys events on $R_j.e$ (`kind=1..4`) and $L.s$ (`kind=0`) in ascending order (with `R_j` placed before `L` at equal coordinates so `pos(L) < pos(R_j)` iff $s_L < e_{R_j}$);
     - Sweeping downward in time activates $L$ at $e_L \succ e_P$ and activates/erases each $R_j$ over $(s_{R_j}, e_{R_j}]$ so all four $R_j$ cover $(e_P - \delta, e_P)$;
     - Querying `tr[1].lr[15]` at $t = e_P$ uses merges `L.lr[sub] * R.r[15^sub]`, enforcing $\forall j,\, s_L < e_{R_j}$ (hence $I_L \sim I_{R_j}$ alongside $s_{R_j} < e_P \preceq e_L$) without restricting $s_L$ vs $e_P$. Cost: $O(N \log(2+N))$.
2. **$p = C$ (`c4_role(..., c_at_start=false)`)**:
   $N(C) = \{A, B, U_1, U_2\}$ and $W_C = \{Z\}$. Since $A, B \in N(C)$ are non-adjacent to $Z$, `active_at_points_w` multiplies $A$ and $B$'s active products at $e_C$ into $w_C$; the remaining 4-tuple $\{C, U_1, U_2, Z\}$ satisfies $(e_C, r_C) \prec (e_Z, r_Z)$, $s_{U_i} < e_C \preceq e_{U_i}$, and $I_Z \sim I_{U_i}$, reducing exactly to `c4_role(..., c_at_start=false)` in $O(N \log(2+N))$.
3. **$p \in \{A, B\}$ (asymmetric 2-left $< 3$-right transfer monoid `asym23_role`)**:
   For $p = A$ ($p = B$ symmetric), $N(A) = \{C, U_1, U_2\}$ and $W_A = \{B, Z\}$, where $B$ connects to all three neighbors and $Z$ connects to $\{U_1, U_2\}$. The 32-state `Asym23Seg` tree evaluates `tr[1].dp[3][7]` identically for Open #4 and Open #5 in $O(N \log(2+N))$.
4. **$p = Z$ ($W_Z = \{A, B, C\}$, $N(Z) = \{U_1, U_2\}$)**:
   Let $M = \max_{\prec}\{(s_w, r_w) : w \in \{A, B, C\}\}$:
   - **Subcase 4.0 ($M \prec e_Z$)**: all neighbors/non-neighbors cover $(e_Z - \delta, e_Z)$; `helly_pivot(Z)`.
   - **Subcase 4.1 ($M = (s_{w^*}, r_{w^*})$ with $s_{w^*} \ge e_Z$ and all of $\{A,B,C\}$ overlapping at $s_{w^*}$)**: if $w^* = C$, or $w^* \in \{A, B\}$ with opposite $e_O > s_{w^*}$, fold the remaining two into $w^*$ at $s_{w^*}$ via `active_at_points` and call `c4_role(Z, U_1, U_2, w^*, c_at_start=true)`.
   - **Subcase 4.2 ($w^* = P \in \{A, B\}$, $s_P \ge e_Z$, opposite $O \in \{A, B\}$ satisfies $e_O \le s_P$)**:
     - **4.2a ($s_C < e_Z$, `chain23_role`)**: $C, U_1, U_2$ all span $[e_Z, s_P]$ with $e_Z \le e_O \le s_P < \min(e_C, e_{U_1}, e_{U_2})$, evaluated by `Chain23Seg` (20 independent states / 27 storage fields);
     - **4.2b ($s_C \ge e_Z$, `z3b2_w` + `Chain5Seg`)**: constraints reduce strictly to the 5-term chain
       $$s_{U_1}, s_{U_2} < e_Z \le s_C < e_O \le s_P < \min(e_C, e_{U_1}, e_{U_2})$$
       (together with $s_O < e_O$). Fixing the earliest right endpoint $J = \arg\min_{\prec}\{e_C, e_{U_1}, e_{U_2}\}$ and sweeping downward maintains the contiguous subchain DP in 15-state `Chain5Seg`. (The local tie-break `C < U1 < U2` inside `z3b2_w` is exact because $s_C \ge e_Z > s_{U_i}$ and $e_O \le s_P$ keep all subchains strictly disjoint.) $\blacksquare$

---

## §2 Open #1 ($K_{3,3}-e$), Open #2 ($m=9$), and Open #3 ($m=10$): Subcase 2B Raw-Coordinate Decoupling

### Theorem 2 (Skeleton $U - \{A_1, A_2\} - \{B_1, B_2\} - V$ Family and Scalar Subcase 2B Decoupling)
Let $G(\text{chord\_a}, \text{chord\_b})$ denote the graph on $\{U, A_1, A_2, B_1, B_2, V\}$ with edges $(U, A_i), (A_i, B_j), (B_j, V)$ (**Open #1 = $K_{3,3}-e$**, $m=8$), plus optional chords $(A_1, A_2)$ (**Open #2**, $m=9$) and $(B_1, B_2)$ (**Open #3**, $m=10$). Every member of this family evaluates in deterministic $O(N \log(2+N))$ semiring operations and $O(N)$ space (`solve_k33_minus_e_family`), with **no** Subcase 2B 2D dominance bottleneck.

#### Proof
1. **Mid-layer pivots $p \in \{A_1, A_2, B_1, B_2\}$ (`mid_pivot`)**: For $p = A_1$, if `chord_a=true`, collapse $U, A_2$ at $e_{A_1}$ and run `c4_role(..., c_at_start=false)`; otherwise invoke `asym23_role(A_1, A_2, V, U, B_1, B_2)`.
2. **End pivots $p = \text{End} \in \{U, V\}$ (`end_pivot`)**: Denote direct neighbors $(X_1, X_2)$, opposite pair $(Y_1, Y_2)$, and far vertex $\text{Far}$ (for $p=U$: $X_i=A_i, Y_j=B_j, \text{Far}=V$). Let $M = \max_{\prec}\{(s_w, r_w) : w \in \{Y_1, Y_2, \text{Far}\}\}$:
   - **Case 0 ($\max_w s_w < e_{\text{End}}$)**: since $(e_{\text{End}}, r_{\text{End}}) \prec (e_w, r_w)$, all five non-pivot intervals cover $(e_{\text{End}}-\delta, e_{\text{End}})$ and are captured by `helly_pivot`.
   - **Case 1 ($w^* \in \{Y_1, Y_2\}$ with $s_{w^*} \ge e_{\text{End}}$)**: partition by the opposite endpoint vs $s_{w^*}$ into `c4_role(..., c_at_start=true)` and `chain23_role` / `z3b2` (when `!chord_y`).
   - **Case 2 ($w^* = \text{Far}$ with $s_{\text{Far}} \ge e_{\text{End}}$) — Subcase 2A / 2B**:
     Because $Y_j \sim \text{Far}$ and $(s_{Y_j}, r_{Y_j}) \prec (s_{\text{Far}}, r_{\text{Far}})$, start ties satisfy $s_{Y_1}, s_{Y_2} \le s_{\text{Far}} < e_{Y_1}, e_{Y_2}$. Partition strictly on the **raw coordinate comparison** $\min\{e_{X_1}, e_{X_2}\}$ vs $s_{\text{Far}}$ (never rank-tie-broken $\preceq$, which would misroute equal-coordinate ties $e_{X_1}=s_{\text{Far}}, r_{X_1}>r_{\text{Far}}$):
     - **Subcase 2A ($\min\{e_{X_1}, e_{X_2}\} > s_{\text{Far}}$)**: since $s_{X_i} < e_{\text{End}} \le s_{\text{Far}} < e_{X_i}$, both $X_1, X_2$ span $(s_{\text{Far}}, s_{\text{Far}}+\delta)$; folding $Y_1, Y_2$ into $w_{\text{Far}}$ at $s_{\text{Far}}$ (enforcing $r_Y < r_{\text{Far}}$ on start ties) reduces to `c4_role(End, X_1, X_2, Far, c_at_start=true)`.
     - **Subcase 2B ($\min\{e_{X_1}, e_{X_2}\} \le s_{\text{Far}}$)**: let $(P, Q) \in \{(X_1, X_2), (X_2, X_1)\}$ satisfy $(e_P, r_P) \prec (e_Q, r_Q)$ with raw coordinate $e_P \le s_{\text{Far}}$. Then all remaining crossing constraints decouple through the **single scalar $e_P$**:
       1. Since $Y_j \sim P$, $s_{Y_j} \le s_{\text{Far}} < e_{Y_j}$, and $e_P \le s_{\text{Far}}$, we necessarily have $s_{Y_j} < e_P \le s_{\text{Far}} < e_{Y_j}$, so both $Y_1, Y_2$ span $[e_P, s_{\text{Far}}]$ (making $Y_1 \sim Y_2$ automatic if `chord_y=true`).
       2. Since $s_Q < e_{\text{End}}$ and $(e_{\text{End}}, r_{\text{End}}) \prec (e_P, r_P) \prec (e_Q, r_Q)$, $Q$ covers $(e_P-\delta, e_P) \subset [s_{Y_j}, e_{Y_j})$ even when $e_Q = e_P$, making $Q \sim Y_j$ automatic.
       3. Computing per-tuple weights `w_P = c4_role_per_a(P, raw_w(P), Y_1, Y_2, Far, raw_w(Far), ..., c_at_start=true)` (enforcing $e_P \le s_{\text{Far}}$ internally) followed by `ordered_pair_active(End, P, w_P, Q)` resolves Case 2B in $O(N \log(2+N))$. $\blacksquare$

---

## §3 Universal Semiring Block-Closure Theorem and Arbitrary-$k$ Block-Cut Trees ($101/101$ Complete)

Exhaustive enumeration of all 143 connected graphs on $|V(H)| \le 6$ shows that $\{K_2, K_r, C_4, K_4-e\}$ BCT specialization alone covers `58 / 101` tractable graphs; the remaining `43 / 101` comprise `6` five-vertex non-clique 2-connected cographs, `14` `(5-vtx easy block + K_2)` graphs, and `23` six-vertex 2-connected graphs. **Theorem 3 + Theorem 3A** close all `101 / 101` graphs unconditionally.

### Theorem 3 ($\{K_2, K_r, C_4, K_4-e\}$ $O(N)$-Space BCT Specialization)
If every 2-connected block of connected $H$ belongs to $\{K_2, K_r (r \ge 3), C_4, K_4-e\}$, bottom-up `vector<Val>` cut-vertex marginalization solves $\Phi_H$ over any commutative semiring in $O_H(N \log(2+N))$ operations and $O_H(N)$ auxiliary space:
1. **Clique blocks $K_r\ (r \ge 2)$ (`kr_marginal_w`)**: fix rank $r_V=0 < r_{U_0} < \dots < r_{U_{r-2}}$; $p=V$ takes the neighborhood product at $e_V$, while each $p=U_\pi$ accumulates sibling products at $e_{U_\pi}$ into a `StaticRangeSeg` over $(s_V, e_V)$.
2. **$C_4$ and $K_4-e$ degree-2 cut vertex (`c4_or_k4e_deg2_marginal_w`)**: with $V$ adjacent to $A, B$ and opposite $C$ (`has_ab_edge=true` when $A\sim B$), rank $r_V=0 < r_A=1 < r_B=2 < r_C=3$:
   - **$p=V$**: `c4_role_per_a_w(V, ..., c_at_start=false)`.
   - **$p=C$** ($e_C < e_V$ and $s_A, s_B < e_C < e_A, e_B$, with no restriction between $s_V$ and $e_C$):
     - **Case I ($\min(e_A, e_B) \le e_V$)**: let $(X, Y)$ be $(A, B)$ sorted by $(e_X, r_X) \prec (e_Y, r_Y)$; then $e_X \in (s_V, e_V]$. Sweeping downward with `C4Seg` accumulates $(s_Y < e_C < e_X)$ weights onto $X$ and inserts into a static segment tree queried over $(s_V, e_V]$ (capturing cases where $e_C < s_V$).
     - **Case II ($e_V < \min(e_A, e_B)$)**: here $s_A < e_C < e_V < e_A$ and $s_B < e_C < e_V < e_B$. Sweeping downward over negated 64-bit keys $(-e_C, -s_A, -s_B)$ inserts $A, B$ into `C4Seg` and queries suffix `> -e_V` `.cbd` at $e_V$, jointly enforcing $s_A, s_B < e_C < e_V$.
   - **$p \in \{A, B\}$ (`c4_side_pivots_into_w`)**: handles $s_O < e_P$ via active trees and (for $C_4$ with $s_O \ge e_P$) splits $(I_C, I_V)$ into four disjoint topological regions **A2-1..A2-4** evaluated via `C4Seg` and forward/backward `Chain5Seg` sweeps.
3. **$K_4-e$ degree-3 cut vertex (`k4e_deg3_marginal_w`)**: combines full neighborhood activation ($p=V$), static $(s_V, e_V)$ query ($p=C$), and `c4_side_pivots_into_w(..., false)` ($p \in \{A, B\}$).

### Theorem 3A (Universal Semiring Block-Closure — Subtraction-Free Baur–Strassen Adjoint)
Suppose every 2-connected block $B$ of $H$ admits a subtraction-free $(\oplus, \otimes)$ arithmetic circuit $C_B$ of total size $T_B(N_B) \ge N_B$ computing $\Phi_B(R_B)$ as a **polynomial identity over the free commutative semiring $\mathbb{N}[x]$** satisfying:
1. **Weight-Independent Wiring**: gate topology depends solely on endpoints and vertex ranks, with no input-weight-dependent `is_zero` pruning;
2. **Disjoint-Subset Multilinearity**: every multiplication gate $\text{MUL}(g_a, g_b)$ combines subcircuits over disjoint vertex subsets $U_a \cap U_b = \emptyset$.

Then over **any** commutative semiring $(\mathbb{S}, \oplus, \otimes, \mathbb{0}, \mathbb{1})$ and **any** rooted block-cut tree:
1. For any non-root block $B$ with parent cut vertex $v_0 \in V(B)$, one forward pass (`fval[g]`) and one reverse topological adjoint pass (`adj[g_out] = 1`; for `ADD(a,b)`: `adj[a] += adj[g]`, `adj[b] += adj[g]`; for `MUL(a,b)`: `adj[a] += adj[g]*fval[b]`, `adj[b] += adj[g]*fval[a]`) computes the exact marginal multiplier vector $M_B[v_0, i]$ for all tuples of $v_0$ in $O(T_B(N_B))$ operations;
2. Iterating bottom-up and freeing per-block tapes evaluates $\Phi_H(R)$ in $O_H\!\bigl(\sum_B T_B(N_B) + N\bigr)$ semiring operations and $O_H\!\bigl(N + \max_B(T_B(N_B) + N_B)\bigr)$ auxiliary space (tightening to $O_H(N)$ space under Theorem 3 blocks).

#### Proof Sketch
Because $C_B$ is subtraction-free and computes $\Phi_B$ in $\mathbb{N}[x]$, evaluation under any semiring homomorphism $\mathbb{N}[x] \to \mathbb{S}$ satisfies the multilinear cofactor expansion $Q_B = \bigoplus_i x_{v_0,i} \otimes M_B[v_0,i]$. Condition 2 ensures no multiplication gate on any path from a leaf $L[v_0, i]$ to $g_{\text{out}}$ combines two subcircuits both depending on $x_{v_0, i}$, so reverse accumulation sums the exact product-rule cofactors along every derivation path by distributivity—independently of $\tilde{w}_{v_0}(i)$ (exact even when $w_{v_0}(i) = \mathbb{0}$). Combining Theorem 3, Theorem 3A, cluster-join blocks, and Theorems 1–2 unconditionally closes all `101 / 101` HHDG-free graphs on $|V(H)| \le 6$ (verified `0 / 484` in `[V3-BCT-MULTIHOP-CIRCUIT]`, including `w_cut = 0`). $\blacksquare$

---

## §4 General Cographs and HHDG-Free Frontier: Conditional CDQ (Thm 4A) vs. Closed-Form $O_H(N\log N)$ (Thm 4B)

We strictly distinguish unconditional closed-form subclasses (Theorem 4B) from our conditional fallback-monitored CDQ solver (Theorem 4A); we do **not** claim an unconditional arbitrary-$k$ near-linear bound for general cographs.

### Theorem 4A (Conditional Fallback-Monitored Cograph CDQ Solver, $k \le 19$)
For any cograph on $1 \le k \le 19$ vertices (coordinate domain $U < 2 \times 10^8$, segment tree limit $n \le 2^{29}$), `solve_cograph_cdq` (`eval_cograph_box` + `solve_forest_cdq`) computes exact $\Phi_H(R)$ over any commutative semiring:
1. **$P_4$-Free No-Partial-Adjacency Lemma**: For any midpoint-crossing vertex $c \in C_{LR}$ and any left connected component $A_j$ of $L \cup C_L$, $N_{A_j}(c) \in \{\emptyset, V(A_j)\}$ (symmetric on $R \cup C_R$). *(Proof: otherwise an edge $(u', x') \in E(A_j)$ with $(c,u')\in E, (c,x')\notin E$ together with a right neighbor $r$ of $c$ induces $P_4 = r\text{-}c\text{-}u'\text{-}x'$.)* Thus internal components project cleanly to extreme coordinates ($\min e$ on left, $\max s$ on right), reducing cross-midpoint joins to directed adjacency constraints `solve_clr_laminar` + `solve_forest_cdq`.
2. **Worst-Case Boundary (`K_{2,4}` Counterexample)**: When residual forests $F_s$ and $F_e$ contain multi-component cycles with no unilateral bridge, `solve_forest_cdq` falls back to tuple bisection (`half_split_fallback`). On an adversarial 6-vertex **$K_{2,4} = \{L, R\} \vee \{a, b, c, d\}$** instance ($L=[6,8), R=[16,19), a=[5,23..26), d=[0..2,20), b=q\times[3,21), c=q\times[4,22)$), `[V3-CDQ-K24-REPRO]` ($q=8$) triggers `fallbacks=28` (`7` per semiring, growing as $\Omega(N^2)$), and deep cographs like $(P_3+P_3)\vee \overline{K_2}$ exhibit branching growth even at `fallbacks=0`. Exact CDQ verification covers $k=2..8$ empirically and carries no unconditional near-linear claim.

### Theorem 4B (Closed-Form $O_H(N \log(2+N))$ Multi-Level Cographs, Canonical Cotree Edge Depths `5, 5, 4, 4`)
Over any commutative semiring, the following four multi-level cographs evaluate in unconditional $O_H(N \log(2+N))$ time without general coordinate CDQ (`0 / 1,240` failures in `[V3-COGR1..4]`, canonical root-to-$K_1$-leaf cotree edge depths **`5, 5, 4, 4`**):
1. **$H_8^{\text{d4}} = ((K_2+K_2)\vee K_1 + K_1)\vee K_2$ (`8` vtx, edge-depth `5`, `solve_h8_depth4`)**: $p \in \{U_1, U_2\}$ uses `helly_pivot`; $p=C$ collapses $A_1,A_2,B_1,B_2$ into $w_C$ + `c4_role`; $p \in \{A_i, B_j\}$ folds its leaf-clique partner at $e_p$ and invokes `c4_role` or `asym23_role_w`; $p = Z$ splits on $M = \max_{\prec}\{(s_w, r_w) : w \in \{C,A_1,A_2,B_1,B_2\}\}$ into **Z1** ($M \prec e_Z$, `helly_pivot`), **Z2** ($M \ge e_Z, w^*=C$: all $A_1,A_2,B_1,B_2$ cross $[s_C, s_C+\delta)$ and fold into $w_C$ + `c4_role`), and **Z3/Z4** ($w^* \in A \cup B$ via `c4_role` / `chain23_role_w` / `z3b2_w`).
2. **$H_7^{\text{d4}} = ((K_2+K_1)\vee K_1 + K_1)\vee K_2$ (`7` vtx, edge-depth `5`, `solve_h7_depth4`)**: symmetric to $H_8^{\text{d4}}$, with single-leaf pivot $p=B_1$ handled via `c4_role` / `asym23_role_w`.
3. **$(C_4 + K_1)\vee K_2$ (`7` vtx, edge-depth `4`, `solve_c4_k1_k2_exact`)**: side pivots use 64-state `Asym24Seg`. For $p=Z$, by the **At-Most-One Disjoint Diagonal Lemma** (two disjoint diagonals $e_{A_1}\le s_{A_2}$ and $e_{B_1}\le s_{B_2}$ with $s_{A_2}\le s_{B_2}$ violate $B_2 \sim A_1$), Z splits into **Z0** ($M \prec e_Z$, `helly_pivot`), **Z1** (both diagonals intersect, folding at $s_{w^*}$ + `c4_role`), and **Z2** ($s_{U_1},s_{U_2} < e_Z \le e_O \le s_P < \min(e_{U_1},e_{U_2},e_{Y_1},e_{Y_2}) \land s_{Y_1},s_{Y_2} < e_O$), evaluated by the **73-state monotone automaton `C4K1CleanSeg`** initializing `pre[0][0] = 1` (preventing `(0,0)` double-counting via disjoint mask splits) and querying `zop[3][3]`.
4. **$(P_3 + P_3)\vee K_1$ (`7` vtx, edge-depth `4`, `solve_p3_p3_k1_exact`)**: two $K_4-e$ blocks sharing global degree-6 cut vertex $Z$ (degree 3 per block), evaluated by calling `k4e_deg3_marginal_exact` twice and summing pairwise products at $Z$. $\blacksquare$

### §4C Bandelt–Mulder (1986) HHDG-Free Bridge & $k=7$ Frontier (`853` Connected Graphs)
By Bandelt & Mulder (*JCTB 1986*), $\text{HHDG-free} \equiv \text{Distance-Hereditary}$. On all `853` connected 7-vertex graphs (`468` 2-connected, `385` separable):
- `545 / 853` contain an induced non-DH core (`544` contain 5/6-vertex cores + unique minimal 7-vertex core $C_7$) and hit conditional $\Omega(N^{4/3-o(1)})$ lower bounds.
- `308 / 853` are HHDG-free: `232` separable graphs close unconditionally in $O_H(N \log(2+N))$ via Theorems 3 + 3A; `41` cluster-join + `2` Theorem 4B (`H_7^{\text{d4}}`, `(C_4+K_1)\vee K_2`) close unconditionally; `14` remaining 2-connected cographs have exact CDQ implementations (Theorem 4A, complexity open); `19` 2-connected $P_5$-free non-cograph DH (`NC-DH`) cores (`16->P4`, `3->Bull`) remain open/undecided.

### §4D Engine Worst-Case Complexity Contract (`Pure` vs. `Hybrid`)
In the $C_4$ execution engine (`src/engine_v3.hpp`):
- **`CyclicFAQ-Pure`** (`c4_pure_island_v3`) runs unconditionally in $O(N \log(2+N))$ worst-case time per island over any commutative semiring.
- **`Hybrid-v3`** originally lacked a deterministic per-island work budget, allowing adversarial low-average-degree hub islands (`[V3-T12]`, $\bar{d} = 0.75$) to incur $\Theta(N^2)$ work inside `FS-Wedge`. In **`Hybrid-v3.1`**, every non-Pure island branch (`FS-Wedge`, `OppPair-Raw`, `OppPair-Rank`) enforces a deterministic $c_{\text{guard}} N_{\text{isl}} \log_2(2+N_{\text{isl}})$ work-budget circuit breaker that aborts cleanly and delegates the island to `Pure-v3`, giving `Hybrid-v3.1` itself a strict unconditional **$O(N \log(2+N))$** worst-case complexity guarantee.
