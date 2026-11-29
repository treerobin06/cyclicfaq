# CyclicFAQ-v3 — Fine-Grained Lower Bounds, Arbitrary-$k$ Non-Distance-Hereditary Closure, and Complete $|V(H)| \le 6$ & $k=7$ Frontier

> **Document Scope**: Formal fine-grained lower-bound reductions over Counting $(\mathbb{N}, +, \times)$ and Weighted Tropical $(\mathbb{Z} \cup \{-\infty\}, \max, +)$ (1-call, zero subtraction), arbitrary-$k$ closure of **all** non-distance-hereditary graphs via **Bandelt & Mulder (*JCTB 1986*)** HHDG-free characterization, finite-template gadget obstruction diagnosis for `Open #1` ($K_{3,3}-e$), `Open #2` ($m=9$), and `Open #3` ($m=10$), rigorously split $|V(H)| \le 6$ dichotomy (unconditional upper bounds separated from per-hypothesis conditional lower bounds), 1-call Weighted Tropical closures for `Opposite-Key C4` (`R0.k = R2.k`) and `Circular-Arc C4` on $S^1$, and the $k=7$ Bandelt–Mulder frontier. All lower-bound reductions, exact slack values, overflow guards, and structural enumerations are machine-verified (`0 / 4,053` failures in Release `-O3` and ASan/UBSan `-O2`, compiled in `/tmp` and logged to [`../lower_verification.log`](../lower_verification.log)) by [`src/verify_lower_v3.cpp`](../src/verify_lower_v3.cpp) and [`scripts/search_gadgets.py`](../scripts/search_gadgets.py).

---

## 1. Fine-Grained Hypotheses & Algebraic Semiring RAM Model

### 1.1 2026-Audited Complexity Hypotheses (No 3SUM/APSP/Exact-Triangle Reliance)
Recent breakthroughs refute the traditional quadratic 3SUM, cubic APSP, and Exact-Triangle conjectures: Alman & Vassilevska Williams (`arXiv:2610.06783`) use thin rectangular matrix multiplication on sparse lopsided graphs (refuting 3SUM, APSP, and Exact Triangle), while Chan, Itakura, Ma, & Yu (`arXiv:2610.42012`) avoid matrix multiplication for integer 3SUM via subset convolution / zeta-transform DP (also refuting odd $k$-SUM) and give **derandomized** (deterministic) reductions for real 3SUM and real APSP. All conditional lower bounds in `CyclicFAQ-v3` avoid those refuted conjectures and instead anchor separately on four unbroken hypotheses (with **Detection** hypotheses cleanly separating Counting + 1-call Weighted Tropical from **Counting-only** 4-Cycle bounds):

1. **Sparse Triangle Detection Hypothesis** (Abboud, Bringmann, Khoury, & Zamir, *STOC 2022*, Conj. 7.1): There exists an edge-density regime $m = \Theta(n^\alpha)$ ($\alpha \in [1, 2]$) on $n$-vertex graphs such that **detecting** whether an $m$-edge graph contains a triangle requires $\Omega(m^{4/3 - o(1)})$ time.
2. **Dense Combinatorial Triangle / BMM Hypothesis**: On dense $n$-vertex graphs ($m = \Theta(n^2)$), combinatorial triangle **detection** requires $\Omega(n^{3 - o(1)}) = \Omega(m^{3/2 - o(1)})$ time (equivalently matching combinatorial Boolean Matrix Multiplication under the standard Vassilevska Williams–Williams subcubic combinatorial equivalence).
3. **Algebraic Sparse Triangle Detection Hypothesis**: Even using algebraic fast matrix multiplication (with exponent $\omega \ge 2$), **detecting** whether an $m$-edge graph contains a triangle requires $\Omega(m^{2\omega/(\omega + 1) - o(1)})$ time. *(Whenever $\omega > 2$, $2\omega/(\omega + 1) > 4/3$. Because 1-call Weighted Tropical slack-$0$ decides triangle existence directly, this detection hypothesis covers both Counting and 1-call Weighted Tropical.)*
4. **4-Cycle Counting / `#1324_4` Lower Bound** (implied by the 4-Cycle **Detection** Conjecture of Dahlgaard, Knudsen, & Stöckel, *STOC 2017*, which entails the counting lower bound used here; together with Dudek & Gawrychowski, *ISAAC 2020*, **Theorem 1**, Lemma 7, **Lemma 8**, and Lemmas 14–15): **Counting** 4-cycles in an $m$-edge graph—and, via the linear-time uncolored-to-layered reduction (Lemma 7) followed by the $\tilde{O}(m)$ polylogarithmic-overhead reduction to 4-partite permutation patterns (Lemmas 14–15, together with Lemma 8's multigraph-to-simple reduction / Theorem 1), counting `1324_4` among $m$ planar points—requires $\Omega(m^{4/3 - o(1)})$ time. *(Used strictly for **Counting $(\mathbb{N}, +, \times)$** lower bounds.)*

### 1.2 Algebraic Model & Complexity Accounting
- **Black-Box Commutative Semiring RAM Model (Upper Bounds)**: Unconditional tractability results bound the number of semiring operations $(\oplus, \otimes)$ and 1D endpoint/rank comparisons as $O_H(N \log(2 + N))$ for $N = \sum_{v \in V(H)} |R_v| \ge 0$ over **every** commutative semiring $(\mathbb{S}, \oplus, \otimes)$, requiring **no** subtraction, division, idempotency, weight total order, or data-dependent zero-decidability (`SR::is_zero` is never assumed in black-box algebraic proofs or weight-independent arithmetic circuits; in [`upper_bounds.md`](upper_bounds.md), `CircuitSR` uses `is_zero` strictly for structural empty-gate sentinels). In the integer Word-RAM model ($w = \Omega(\log(N+2) + \log U)$), interval endpoint reading, sorting, and comparisons are charged **unit cost ($O(1)$ per comparison)**; under this assumption, exact signed integer bit complexity scales additionally with operand bitwidth $B = O_H(\log(N+2) + \log(W+2))$ as $O_H(N \log(2+N) \cdot M(B))$ (if coordinates have arbitrary bitwidth $b_U = \Theta(\log U)$ beyond single machine words, reading and comparing coordinates incurs an extra $\Theta(b_U)$ bit cost per read/comparison; arbitrary-precision `BigIntSR`/`NatBigSR`/`ProdCountMaxSR` are used in `verify_upper_v3.cpp`, while fixed-width 64-bit integers in `verify_lower_v3.cpp` are guarded by `__int128` overflow traps and `nv, M \le 10^8` coordinate caps in `V3-LOWER-GUARDS`).
- **Instance Compression & $m = 0$ Guard (Lower Bounds)**: Given any tripartite (or 4-partite) input with $m$ total edges, if $m = 0$ (or any edge part is empty), Counting outputs $0$ and Weighted Tropical outputs $-\infty$ directly without invoking $Q_H$ (also verified directly inside all empty-relation `m = 0` fixtures). Otherwise ($m \ge 1$), isolated vertices are dropped and each surviving part is densely relabeled into $\{1, \dots, n\}$ with $n \le 2m$.

---

## 2. Unified Reductions (Lower-Bound Theorems 3A–3B) & Arbitrary-$k$ Bandelt–Mulder Closure

Let the minimal labeled forbidden cores be:
- **Long Holes $C_k$ ($k \ge 5$)**: $V(C_k) = \{0, 1, \dots, k-1\}$ with edges $\{(i, (i+1) \bmod k)\}$;
- **$\text{House} := C_5 + (1, 4)$**: 5-cycle $0-1-2-3-4-0$ with the single specific chord $(1, 4)$;
- **$\text{Gem} := C_5 + (1, 4) + (1, 3)$**: 5-cycle $0-1-2-3-4-0$ with specific chords $(1, 4)$ and $(1, 3)$;
- **$\text{Domino} := C_6 + (1, 4)$**: 6-cycle $0-1-2-3-4-5-0$ with the **specific** opposite diagonal chord $(1, 4)$ splitting $C_6$ into two chordless 4-cycles (not an arbitrary chord of $C_6$).

### Lower-Bound Theorems 3A & 3B (Unified Counting & 1-Call Weighted Tropical Reductions for All $C_{k \ge 5}$, House, Gem, Domino)
For every minimal core $F \in \{C_k\ (k \ge 5),\ \text{House},\ \text{Gem},\ \text{Domino}\}$ and every non-empty tripartite graph $G$ ($m \ge 1$, $n \le 2m$):

1. **Counting Ring $(\mathbb{N}, +, \times)$ (32 Unweighted Queries, Theorem 3A)**: For $\sigma = (a_1, a_4, b_1, b_3, g_4) \in \{0, 1\}^5$, define:
   $$\begin{aligned}
   R_0 &= \{[2x-1, 2x) : x \in \{1 \dots n+2\}\}, &
   R_2 &= \{[8n+2y, 8n+2y+1) : y \in \{0 \dots n\}\}, \\
   R_1(\sigma) &= \{[2(u_1+a_1)-1, 8n+2(v_1-b_1)) : (u_1,v_1)\in E_{uv}\}, \\
   R_3(\sigma) &= \{[4n+2w_3, 8n+2(v_3-b_3)) : (v_3,w_3)\in E_{vw}\}, \\
   R_4(\sigma) &= \{[2(u_4+a_4)-1, 4n+2(w_4+g_4)) : (w_4,u_4)\in E_{wu}\},
   \end{aligned}$$
   and assign $R_j = R_0$ for all replication vertices $j \in \{5, \dots, k-1\}$ when $F = C_k$ ($k \ge 6$) or $F = \text{Domino}$ ($j = 5$).
   - **Automatic Chord Alignment**: Every tuple satisfying $C_5$ overlaps automatically satisfies $(1, 4)$ since $\max(s_1, s_4) \le 2n+1 < 4n \le \min(e_1, e_4)$, and automatically satisfies $(1, 3)$ since $\max(s_1, s_3) \le 6n < 8n \le \min(e_1, e_3)$.
   - **Unit Replication Chain**: Because intervals in $R_0$ are pairwise disjoint $[2x-1, 2x)$, adjacent copies along $0 - (k-1) - \dots - 5$ force $x_0 = x_5 = \dots = x_{k-1} = x$ identically for every $k \ge 5$.
   - **Exact Mixed Finite Difference**: For each fixed triple of edges $((u_1,v_1), (v_3,w_3), (w_4,u_4))$, $Q_F(\sigma)$ counts $x \in [\max(u_1+a_1, u_4+a_4), n+2]$ and $y \in [0, \min(v_1-b_1, v_3-b_3) - 1]$ whenever $w_3 < w_4 + g_4$; hence alternating over $\{0,1\}^5$ outside the queries yields
     $$\sum_{\sigma \in \{0,1\}^5} (-1)^{a_1 + a_4 + b_1 + b_3 + (1 - g_4)} \, Q_F(\sigma) \;=\; \#\Delta(G).$$
     (Verified per-shift and in alternating sum on `V3-C{5..9}-CNT`: `0 / 240` failures.) $\blacksquare$

2. **Weighted Tropical $(\mathbb{Z} \cup \{-\infty\}, \max, +)$ (1 Single Call, Zero Subtraction, Theorem 3B)**: Fix $\sigma^* = (0, 0, 0, 0, 1)$ with unit intervals weighted $w_0(x) = -2x$ on vertex $0$ (and tropical multiplicative identity $0 = \bar{1}_{\text{Trop}}$ on replication vertices $\{5, \dots, k-1\}$), $w_1(u_1, v_1) = u_1 - v_1$, $w_2(y) = 2(y+1)$, $w_3(v_3, w_3) = w_3 - v_3$, and $w_4(w_4, u_4) = u_4 - w_4$. Every feasible tuple satisfies $u_1, u_4 \le x$, $y + 1 \le v_1, v_3$, and $w_3 \le w_4$, so its weight sum equals the negated sum of five non-negative slacks:
   $$\sum_{v \in V(F)} w_v \;=\; -\bigl((x - u_1) + (x - u_4) + (v_1 - y - 1) + (v_3 - y - 1) + (w_4 - w_3)\bigr) \;\le\; 0.$$
   Maximizing over $x \ge \max(u_1, u_4)$ and $y \le \min(v_1, v_3) - 1$ achieves exact optimum
   $$Q_F^{\text{Trop}}(\mathcal{R}) \;=\; \max_{\substack{(u_1,v_1)\in E_{uv},\, (v_3,w_3)\in E_{vw},\\ (w_4,u_4)\in E_{wu}:\; w_3 \le w_4}} -\bigl(|u_1 - u_4| + |v_1 - v_3| + (w_4 - w_3)\bigr),$$
   so **$Q_F^{\text{Trop}}(\mathcal{R}) = 0 \iff \#\Delta(G) > 0$** (and $-\infty$ iff no triple satisfies $w_3 \le w_4$). (Verified bit-exact against this exact slack optimum on `V3-C{5..9}-TROP`: `0 / 240` failures.) $\blacksquare$

### Lower-Bound Theorem 3C (64-Call 4-Partite Ordered 4-Cycle Counting & Uncolored $\#C_4(H)$ Reduction for All $C_{k \ge 6}$ and Domino)
For every minimal core $F \in \{C_k\ (k \ge 6),\ \text{Domino} = C_6 + (1, 4)\}$ and every 4-partite directed-layer instance $G = (A \sqcup B \sqcup C \sqcup D, E_{AB}, E_{BC}, E_{CD}, E_{DA})$ ($m = 0$ or any empty layer returns `0` directly; otherwise relabeling each surviving part into $\{1 \dots n\}$ with $n \le m \le 2m$; here pairs in $E_{CD}$ are indexed $(d, c) \in D \times C$ matching `verify_lower_v3.cpp`), set $Z_2 = 4n+4$, $Z_3 = 8n+8$, $Z_4 = 12n+12$. For each $\sigma = (\alpha_1, \alpha_5, \gamma_2, \gamma_4, \beta_1, \delta_5) \in \{0, 1\}^6$, define:
$$\begin{aligned}
R_0 &= \{[2x-1, 2x) : x \in \{1 \dots n+2\}\}, &
R_3 &= \{[Z_4+2y, Z_4+2y+1) : y \in \{0 \dots n\}\}, \\
R_1(\sigma) &= \{[2(a+\alpha_1)-1,\, Z_3+2(b+\beta_1)) : (a,b)\in E_{AB}\}, &
R_2(\sigma) &= \{[Z_3+2b,\, Z_4+2(c-\gamma_2)) : (b,c)\in E_{BC}\}, \\
R_4(\sigma) &= \{[Z_2+2d,\, Z_4+2(c-\gamma_4)) : (d,c)\in E_{CD}\}, &
R_5(\sigma) &= \{[2(a+\alpha_5)-1,\, Z_2+2(d+\delta_5)) : (a,d)\in E_{DA}\},
\end{aligned}$$
and set $R_j = R_0$ for all replication vertices $j \in \{6, \dots, k-1\}$ when $F = C_k$ ($k \ge 7$).

1. **Exact 4-Partite Ordered 4-Cycle Identity (`#C_4^{ord}(G)`)**:
   All endpoints lie in $[1, 14n+13]$. The unit replication chain $0 - (k-1) - \dots - 6$ forces $x_0 = x_6 = \dots = x_{k-1} = x$. For Domino $= C_6 + (1,4)$, every candidate satisfies $\max(s_1, s_4) \le Z_2 + 2n = 6n+4 < 8n+10 = Z_3 + 2 \le \min(e_1, e_4)$, so chord $(1,4)$ holds automatically on $[6n+4, 8n+10)$ (length $\ge 2n+6 > 0$). For any fixed tuple of layer edges $((a,b)\in E_{AB},\, (b',c)\in E_{BC},\, (d,c')\in E_{CD},\, (a',d')\in E_{DA})$:
   - Edge $(1,2)$ holds iff $Z_3 + 2b' < Z_3 + 2(b+\beta_1) \iff b' < b + \beta_1$, whose 1st-order difference $\sum_{\beta_1 \in \{0,1\}} (-1)^{1-\beta_1} \mathbf{1}[b' < b+\beta_1] = \mathbf{1}[b = b']$;
   - Edge $(4,5)$ holds iff $Z_2 + 2d < Z_2 + 2(d'+\delta_5) \iff d < d' + \delta_5$, whose 1st-order difference $\sum_{\delta_5 \in \{0,1\}} (-1)^{1-\delta_5} \mathbf{1}[d < d'+\delta_5] = \mathbf{1}[d = d']$;
   - Vertex $0$ overlaps $R_1$ and $R_5$ iff $x \in [\max(a+\alpha_1, a'+\alpha_5), n+2]$ (count $n+3 - \max(a+\alpha_1, a'+\alpha_5) \ge 2$), whose 2nd-order mixed difference over $(\alpha_1, \alpha_5) \in \{0,1\}^2$ is $\sum_{\alpha_1,\alpha_5\in\{0,1\}} (-1)^{\alpha_1+\alpha_5}(n+3-\max(a+\alpha_1,a'+\alpha_5)) = \mathbf{1}[a = a']$;
   - Vertex $3$ overlaps $R_2$ and $R_4$ iff $y \in [0, \min(c-\gamma_2, c'-\gamma_4) - 1]$ (count $\min(c-\gamma_2, c'-\gamma_4) \ge 0$), whose 2nd-order mixed difference over $(\gamma_2,\gamma_4)\in\{0,1\}^2$ is $\sum_{\gamma_2,\gamma_4\in\{0,1\}} (-1)^{\gamma_2+\gamma_4}\min(c-\gamma_2, c'-\gamma_4) = \mathbf{1}[c = c']$.
   Summing over all 64 choices $\sigma \in \{0,1\}^6$ isolates **exact 4-partite ordered (directed cyclic $A \to B \to C \to D \to A$) 4-cycles**:
   $$\sum_{\sigma \in \{0,1\}^6} (-1)^{\alpha_1 + \alpha_5 + \gamma_2 + \gamma_4 + (1 - \beta_1) + (1 - \delta_5)} \, Q_F(\sigma) \;=\; \#C_4^{\text{ord}}(G) \;:=\; \bigl|\{(a,b,c,d)\in A\times B\times C\times D : (a,b)\in E_{AB},\ (b,c)\in E_{BC},\ (d,c)\in E_{CD},\ (a,d)\in E_{DA}\}\bigr|.$$
   *Separating Counterexample vs. Unlayered $\#C_4$*: Unlayered 4-cycles wholly inside a single bipartite layer do not traverse $A \to B \to C \to D \to A$ and do not contribute to $\#C_4^{\text{ord}}(G)$. On $E_{AB}=\{a_1,a_2\}\times\{b_1,b_2\}$, $E_{BC}=\{(b_1,c)\}$, $E_{CD}=\{(d,c)\}$, $E_{DA}=\{(a_3,d)\}$, the unlayered graph is connected with all four edge relations non-empty and unlayered $\#C_4 = 1$, whereas $\#C_4^{\text{ord}}(G) = 0$ and the 64-call alternating sum equals $0$.

2. **Deterministic Linear-Time Reduction from General Uncolored $\#C_4(H)$**:
   Given any simple undirected graph $H = (V(H), E(H))$ with $m = |E(H)|$ edges (if $m = 0$, return `0`; otherwise drop isolated vertices so $n = |V_{\text{active}}(H)| \le 2m$), construct the 4-partite instance $G_H$ on $A = B = C = D = \{1 \dots n\}$ with $E_{AB} = E_{BC} = E_{CD} = E_{DA} = \{(u,v), (v,u) : \{u,v\} \in E(H)\}$ ($8m$ directed layer edges, built in $O(|V(H)|+m)$ time). Then $\#C_4^{\text{ord}}(G_H) = \operatorname{tr}(A_H^4)$ counts all closed 4-walks $(v_0, v_1, v_2, v_3)$ in $H$. Since $H$ is simple ($v_i \neq v_{i+1}$), every closed 4-walk falls into one of four disjoint classes:
   - $v_0, v_1, v_2, v_3$ pairwise distinct: $8 \cdot \#C_4(H)$ walks (4 cyclic rotations $\times$ 2 orientations per undirected 4-cycle subgraph);
   - $v_0 = v_2$ and $v_1 \neq v_3$: $\sum_{u \in V(H)} \deg_H(u)(\deg_H(u)-1)$ walks;
   - $v_1 = v_3$ and $v_0 \neq v_2$: $\sum_{u \in V(H)} \deg_H(u)(\deg_H(u)-1)$ walks;
   - $v_0 = v_2$ and $v_1 = v_3$: $2m$ walks (both orientations of each $\{u,v\} \in E(H)$).
   Hence general uncolored undirected 4-cycle counting reduces unconditionally in $O(|V(H)|+m)$ time to `#C_4^{\text{ord}}(G_H)` via:
   $$\#C_4(H) \;=\; \frac{\#C_4^{\text{ord}}(G_H) - 2\sum_{u \in V(H)} \deg_H(u)(\deg_H(u)-1) - 2m}{8}$$
   (e.g., on $H_{\text{cex}}$ above, $\#C_4^{\text{ord}}(G_{H_{\text{cex}}}) = 54$, yielding $(54 - 32 - 14)/8 = 1$; and on non-4-partite $K_5$, $(260 - 120 - 20)/8 = 15$). This aligns with Dudek & Gawrychowski (*ISAAC 2020*, Lemma 7), which gives the linear-time equivalence between uncolored `#C_4(H)` and layered/4-partite `#C_4^{\text{ord}}(G)`, while Lemmas 14–15 (together with Lemma 8's multigraph-to-simple reduction and Theorem 1) establish the equivalence between 4-partite `#C_4^{\text{ord}}(G)` and 4-partite `#1324_4` up to polylogarithmic ($\tilde{O}(m)$) factors. $\blacksquare$

### Corollary 3.1 (Induced-Subgraph Hereditary Lifting)
If $H$ contains an **induced** copy of $F \in \{C_{k \ge 5}, \text{House}, \text{Gem}, \text{Domino}\}$ via $\phi: V(F) \hookrightarrow V(H)$, assigning $\mathcal{R}|_{\phi(V(F))}$ as in Lower-Bound Theorems 3A–3C and a single universal enclosing tuple $R_v = \{([0, 16n + 20), \bar{1}_{\mathbb{S}})\}$ (or $[0, 10n+20)$ for Theorems 3A–3B alone) to every $v \in V(H) \setminus \phi(V(F))$ preserves $Q_H(\mathcal{R}) = Q_F(\mathcal{R}|_F)$ **identically** over $(\mathbb{N}, +, \times)$ and Weighted Tropical $(\max, +)$.
- **Verified**: `V3-HEREDITARY-42-CNT` (`0 / 630` across all `42` hard graphs, including all-5 core per-shift checks, single-empty, and all-empty `m=0`), `V3-HEREDITARY-42-TROP` (`0 / 1,050` bit-exact slack matches including `neg_slack` and `-inf`), `V3-C4TO6-CNT` (including separating counterexamples), and `V3-C4-UNCOLORED`.

### Corollary 3.2 (Unconditional Structural Core Coverage & Conditional Time Lower Bounds for ALL Non-Distance-Hereditary Graphs)
By the classical characterization of **Bandelt & Mulder** (*J. Combin. Theory Ser. B*, Vol. 41, No. 2, pp. 182–208, 1986; DOI `10.1016/0095-8956(86)90043-2`), a finite connected graph $H$ is **distance-hereditary** (constructible from $K_1$ by pendant additions, true twins, and false twins) **if and only if** $H$ is **HHDG-free**—that is, free of induced $\{\text{House}, \text{Domino}, \text{Gem}, C_{m \ge 5}\}$.

Combining Bandelt & Mulder (1986) with Lower-Bound Theorems 3A–3C and Corollary 3.1 separates **unconditional structural core coverage and polynomial-time reductions** from **conditional time lower bounds**:
> *For **every** integer $k = |V(H)| \ge 5$, **every** non-distance-hereditary graph $H$ **unconditionally contains** an induced copy of a minimal core in $\{\text{House}, \text{Domino}, \text{Gem}, C_{m \ge 5}\}$ and **unconditionally admits** the polynomial-time reductions of **Lower-Bound Theorems 3A–3B** via Corollary 3.1 (and **additionally admits Lower-Bound Theorem 3C** whenever $H$ contains an induced copy of $C_{m \ge 6}$ or Domino; cores such as $C_5$, House, and Gem without induced $C_{\ge 6}$/Domino invoke 3A–3B only). Conditionally on the listed complexity hypotheses:*
> - *Both unweighted Counting $(\mathbb{N}, +, \times)$ (32 queries) and 1-call Weighted Tropical $(\max, +)$ on $Q_H$ require $\Omega(N^{4/3 - o(1)})$ under **Sparse Triangle Detection** (ABKZ Conj. 7.1), $\Omega(N^{3/2 - o(1)})$ combinatorial under **Dense Combinatorial Triangle / BMM**, and $\Omega(N^{2\omega/(\omega+1) - o(1)})$ under **Algebraic Sparse Triangle Detection**.*
> - *Whenever $H$ contains an induced copy of $C_{m \ge 6}$ or Domino, unweighted **Counting $(\mathbb{N}, +, \times)$** on $Q_H$ (64 queries, Theorem 3C + linear reduction from `#C_4(H)`) additionally requires $\Omega(N^{4/3 - o(1)})$ under the **4-Cycle Counting / `#1324_4` Lower Bound** (implied by Dahlgaard et al.'s 4-Cycle Detection Conjecture; this clause applies strictly to Counting, as 1-call Weighted Tropical slack-$0$ tests existence only).*

Consequently, for **all** graph sizes $k \ge 1$, the remaining algorithmic vs. lower-bound frontier is **strictly confined inside distance-hereditary (HHDG-free) graphs**.

---

## 3. Resolution of `Open #1` ($K_{3,3}-e$), `Open #2` ($m=9$), and `Open #3` ($m=10$)

The three remaining induced-$P_4$ two-connected 6-vertex patterns from the cluster-join classification share the symmetric skeleton $u - \{a_1, a_2\} - \{b_1, b_2\} - v$:
- **Open #1 ($K_{3,3}-e$)**: $m=8$, degs `[3,3,3,3,2,2]`, neither chord $(a_1, a_2)$ nor $(b_1, b_2)$.
- **Open #2**: $m=9$, degs `[4,4,3,3,2,2]`, chord $(a_1, a_2)$ present, $(b_1, b_2)$ absent.
- **Open #3**: $m=10$, degs `[4,4,4,4,2,2]`, both chords $(a_1, a_2)$ and $(b_1, b_2)$ present.

### 3.1 Finite-Template Gadget Search & Scope Disclaimer (`scripts/search_gadgets.py`)
We systematically searched zone-separated 1D interval embeddings within the `(unit, prefix, suffix, constant)` template grammar across positive controls (`C5, House, Gem, C6, Domino, C7`), `Open #1–#3`, and `H_7^{\text{d4}}` (`Depth4_7vtx_Cograph`, canonical $K_1$-leaf cotree edge depth 5):
1. **Sparse Triangle (`E_uv, E_vw, E_wu`)**:
   - Positive controls (default `search_gadgets.py` run uses `first_witness_only=True` for $n \ge 6$ controls; `first_witness_only=False` gives full counts): `C5` (`240` skeletons, `384` TropHits, `CntHits=1`), `House` (`96`, `384`, `CntHits=1`), `Gem` (`48`, `384`, `CntHits=1`), `C6` (`>=24` fast / `1,152` exhaustive skeletons, `8` fast / `4,608` exhaustive TropHits, `CntHits=1`), `Domino` (`>=24` fast / `384` exhaustive skeletons, `8` fast / `3,072` exhaustive TropHits, `CntHits=1`), `C7` (`>=24` fast / `6,132` exhaustive skeletons, `8` fast TropHits, `CntHits=1`).
   - **`Open #1`, `Open #2`, `Open #3` (and `Depth4_7vtx_Cograph`, all exhaustive)**: **`0` skeletons**, **`0` Tropical hits**, **`0` Counting hits**.
2. **4-Partite Hypergraph $C_4$ (`Sparse C4` / `#1324_4`)**:
   - Positive controls: `C6` (`>=5` fast / `768` exhaustive skeletons, `CntC4Hits=1` on Sparse $C_4$), `Domino` (`>=5` fast / `256` exhaustive skeletons, `CntC4Hits=1` on Sparse $C_4$), `C7` (`>=7` fast skeletons, `CntC4Hits=1` on Sparse $C_4$). *(Note: on $\mathbb{R}$, extreme zones $z=1$ and $z=7$ force two `START`s / two `END`s, yielding equality checks via mixed differences for Sparse $C_4$; direct 1-call `#1324_4` strict inequalities embed cleanly on $S^1$ in Section 5.)*
   - **`Open #1`, `Open #2`, `Open #3` (all exhaustive)**: **`0` skeletons**, **`0` hits**.
3. **2-Relation BMM / 2D Dominance (Analytical Elimination)**: Scalar trace requires 3-relation connectivity (covered by (1)); 4-edge square counting is covered by (2); pure 2D dominance counting takes $O(N \log N)$.

> **Scope Disclaimer**: Zero hits in `search_gadgets.py` rule out reductions **strictly within its tested search space**: assigning each query vertex a single source edge or anchor role from `{unit, prefix, suffix, constant}` (`3` edge relations for Sparse Triangle or `2`–`4` edge relations for Sparse $C_4$ across separated zones), enforcing zone-disjointness connectivity across $E(H)$, running sign/coefficient BFS on up to `24` (3-relation) or `12` (4-partite) prioritized skeletons, and validating via small-domain regression fitting. Zero hits serve purely as obstruction diagnostics within these template filters; they **do not** exclude arbitrary non-template reductions or prove upper bounds, which are established constructively in [`theory/upper_bounds.md`](upper_bounds.md).

### 3.2 Honest Closure: All Three Are $O(N \log(2+N))$ Tractable
Joint verification with `theory/upper_bounds.md` established that **`Open #1`, `Open #2`, and `Open #3` all evaluate in deterministic $O_H(N \log(2+N))$ semiring operations over every commutative semiring** (no subtraction), bringing all `143` connected graphs on $|V(H)| \le 6$ to zero classification gap.

---

## 4. Complete $|V(H)| \le 6$ Classification (Unconditional Upper vs. Conditional Lower)

**Theorem 1 (Complete Tri-Semiring Classification for All $|V(H)| \le 6$ Connected Graphs).**
*Let $H$ be any connected simple graph on $1 \le |V(H)| \le 6$ vertices (all **143** isomorphism classes: `1, 1, 2, 6, 21, 112` for $n=1\dots 6$; including all **56** two-connected 6-vertex graphs).*

1. **Boolean Existence (Unconditional Upper Bound)**: For **all `143 / 143`** connected graphs on $|V(H)| \le 6$, Boolean $Q_H$ evaluates in **$O_H(N \log(2+N))$** time (greedy sorted-start pointers).
2. **HHDG-Free / Distance-Hereditary Regime (`101 / 143` connected; `24 / 56` 2-connected 6-vertex — Unconditional Upper Bounds)**: If $H$ is $\{C_5, \text{House}, \text{Gem}, C_6, \text{Domino}\}$-free (equivalently, distance-hereditary on $\le 6$ vertices by Bandelt & Mulder 1986), then $Q_H(\mathcal{R})$ evaluates deterministically in **$O_H(N \log(2+N))$ semiring operations** without subtraction over **every commutative semiring**. By explicit Tarjan block decomposition (`V3-BCT-CLOSURE`), these `101` graphs decompose into:
   - **`58 / 101`** covered directly by Upper-Bound Theorem 3 `{K_2, K_r, C_4, K_4-e}` block-cut trees (`1, 1, 2, 6, 12, 36` for $n=1\dots 6$);
   - **`43 / 101`** closed via Upper-Bound Theorems 1–2 (`Open #1–#5` and the Cluster-Join Proposition) combined with Upper-Bound **Theorem 3A (Reverse-Mode Baur–Strassen Circuit Adjoint)** in [`upper_bounds.md`](upper_bounds.md): **`6`** five-vertex 2-connected non-clique cographs (`K_{2,3}, W_4, K_{3,1,1}, K_5-e, K_{2,3}+e, K_5-P_3`), **`14`** six-vertex cut-vertex graphs consisting of a 5-vertex block plus a $K_2$ pendant edge, and **`23`** six-vertex 2-connected non-$K_6$ HHDG-free graphs (`18` Cluster-Join graphs + `2` `Open #4/#5` + `3` `Open #1/#2/#3`, completing the `24 / 56` easy 2-connected 6-vtx split alongside $K_6$).
3. **Non-Distance-Hereditary Regime (`42 / 143` connected; `32 / 56` 2-connected 6-vertex — Conditional Lower Bounds)**: Otherwise, $H$ contains an induced copy of at least one minimal core in $\{C_5, \text{House}, \text{Gem}, C_6, \text{Domino}\}$ (by first-witness priority `C5 -> House -> Gem -> C6 -> Domino`: `C5=8, House=18, Gem=14, C6=1, Domino=1`). Consequently, for **both** $(\mathbb{N}, +, \times)$ Counting and Weighted Tropical $(\mathbb{Z} \cup \{-\infty\}, \max, +)$:
   - Under the **Sparse Triangle Detection Hypothesis** (ABKZ Conj. 7.1), $Q_H$ requires $\Omega(N^{4/3 - o(1)})$ time;
   - Under the **Dense Combinatorial Triangle / BMM Hypothesis**, any combinatorial algorithm for $Q_H$ requires $\Omega(N^{3/2 - o(1)})$ time;
   - Under the **Algebraic Sparse Triangle Detection Hypothesis**, $Q_H$ requires $\Omega(N^{2\omega/(\omega+1) - o(1)})$ time (exceeding $N^{4/3}$ whenever $\omega > 2$);
   - For the `2` graphs containing $C_6$ or Domino, unweighted **Counting $(\mathbb{N}, +, \times)$** on $Q_H$ (Lower-Bound Theorem 3C, 64 queries) also requires $\Omega(N^{4/3 - o(1)})$ time under the **4-Cycle Counting / `#1324_4` Lower Bound** (implied by Dahlgaard et al.'s 4-Cycle Detection Conjecture).

---

## 5. Theorem 4B: 1-Call Weighted Tropical Closures for Predicate & Geometry Separations

Earlier drafts established Counting hardness for `Opposite-Key C4` (`R0.k = R2.k`—a distinct query model adding an equality-key predicate to 1D interval overlap) and `Circular-Arc C4` on $S^1$. Below we close the Weighted Tropical $(\max, +)$ gap for both via **1-call zero-subtraction reductions** from Sparse Triangle Detection (and inheriting the dense combinatorial / algebraic hypotheses on $m \ge 1$, returning $0$ / $-\infty$ directly when $m = 0$).

### Theorem 4B.1 (1-Call Weighted Tropical Lower Bound for `Opposite-Key C4` `R0.k = R2.k`)
*Given any non-empty tripartite graph $G = (U \sqcup V \sqcup W, E_{uv} \sqcup E_{uw} \sqcup E_{vw})$ with isolated vertices dropped ($n \le 2m$), construct four relations on $O(m)$ keyed intervals:*
$$\begin{aligned}
R_0 &= \bigl\{\, (u, [2v, 2v+1),\, -v) \;:\; (u, v) \in E_{uv} \,\bigr\}, \\
R_2 &= \bigl\{\, (u, [2n + 2w, 2n + 2w + 1),\, +w) \;:\; (u, w) \in E_{uw} \,\bigr\}, \\
R_1 &= \bigl\{\, ([2v', 2n + 2w' + 1),\, v' - w') \;:\; (v', w') \in E_{vw} \,\bigr\}, \\
R_3 &= \bigl\{\, ([-10, 4n + 10),\, 0) \,\bigr\}.
\end{aligned}$$
*Enforcing `R0.k = R2.k` ($u_0 = u_2$) makes $R_0 \sim R_1 \iff v' \le v$ ($s_1 := v - v' \ge 0$) and $R_1 \sim R_2 \iff w \le w'$ ($s_2 := w' - w \ge 0$), while $R_3$ encloses all intervals. The weight sum telescopes to $-v + (v' - w') + w = -(s_1 + s_2) \le 0$, achieving exact optimum $Q^{\text{Trop}} = \max_{u_0=u_2, v'\le v, w\le w'} -(s_1 + s_2)$, so **$Q^{\text{Trop}} = 0 \iff \#\Delta(G) > 0$**.* (`V3-OPP-C4-TROP`: `0 / 250` bit-exact failures.) $\blacksquare$

### Theorem 4B.2 (1-Call Weighted Tropical Lower Bound for `Circular-Arc C4` on $S^1$)
*On the circle $S^1 = \mathbb{R} / L\mathbb{Z}$ with non-degenerate arcs ($s \ne e$) of circumference $L = 8n + 4$ (distinct from the $L = 8M$ `#1324_4` Counting construction below), given any non-empty tripartite graph $G = (U \sqcup V \sqcup W, E_{uv} \sqcup E_{vw} \sqcup E_{wu})$ ($n \le 2m$), construct:*
$$\begin{aligned}
A_0 &= \bigl\{\, [2u_1 - 1,\, 2n + 2v_1),\, u_1 - v_1 \;:\; (u_1, v_1) \in E_{uv} \,\bigr\}, \\
A_1 &= \bigl\{\, [2n + 2v_2 - 1,\, 4n + 2w_2),\, v_2 - w_2 \;:\; (v_2, w_2) \in E_{vw} \,\bigr\}, \\
A_2 &= \bigl\{\, [4n + 2w_3 - 1,\, 6n + 2u_3),\, w_3 - u_3 \;:\; (w_3, u_3) \in E_{wu} \,\bigr\}, \\
A_3 &= \bigl\{\, [6n + 2x - 1,\, L) \cup [0, 2x),\; 0 \;:\; x \in \{1 \dots n\} \,\bigr\}.
\end{aligned}$$
*The four cyclic arc overlaps check $A_0 \sim A_1 \iff v_2 \le v_1$ ($s_1 = v_1 - v_2 \ge 0$), $A_1 \sim A_2 \iff w_3 \le w_2$ ($s_2 = w_2 - w_3 \ge 0$), $A_2 \sim A_3 \iff x \le u_3$ ($s_3 = u_3 - x \ge 0$), and $A_3 \sim A_0 \iff u_1 \le x$ ($s_4 = x - u_1 \ge 0$), with zero wrap collisions for every $n \ge 1$ since $2x \le 2n < 4n \le 4n + 2w_3 - 1$ and $2n + 2v_1 \le 4n < 6n < 6n + 2x - 1 < 8n + 4 = L$. Summing weights yields $w_{\text{sum}} = -(s_1 + s_2 + s_3 + s_4) \le 0$, achieving exact optimum $Q^{\text{Trop}} = \max_{v_2\le v_1, w_3\le w_2, u_1\le u_3} -((v_1-v_2)+(w_2-w_3)+(u_3-u_1))$, so **$Q^{\text{Trop}} = 0 \iff \#\Delta(G) > 0$**.* (`V3-CIRC-C4-TROP`: `0 / 250` bit-exact failures.) $\blacksquare$

---

## 6. $|V(H)| = 7$ Bandelt–Mulder Frontier & Verification Ledger

Cross-checking the exhaustive $|V| \le 6$ enumeration (`verify_lower_v3` & `search_gadgets.py`), the representative 7-vertex checks in `V3-V7-HHDG-FRONTIER`, and the exhaustive $k=7$ census (`scripts/enumerate_k7_frontier.py`, `workers=8`, `verify_all_masks=true`, [`k7_frontier_summary.md`](k7_frontier_summary.md)) across all **853** non-isomorphic connected 7-vertex graphs (`468` two-connected, `385` separable):
1. **Non-Distance-Hereditary Structural Core Coverage & Conditional Lower Bounds (`545 / 853`, `392 / 468` 2-connected)**:
   - `544` contain an induced `{C5, House, Gem, C6, Domino}` core (`C5=127, House=265, Gem=141, C6=5, Domino=6`).
   - **`C_7` (`1` graph, graph6 `FqGOW`) is the unique new minimal forbidden core at $k=7$** (both Sparse Triangle and 64-call `#C_4^{\text{ord}}` / uncolored `#C_4(H)` verified). All `545` non-HHDG 7-vertex graphs unconditionally contain a minimal core and admit Corollary 3.2's conditional lower bounds (`V3-V7-HHDG-FRONTIER`, `V3-C{5..9}-CNT/TROP`, `V3-C4TO6-CNT`, and `V3-C4-UNCOLORED`).
2. **HHDG-Free Distance-Hereditary Frontier (`308 / 853` = `275` unconditional + `14` exact CDQ implemented / worst-case near-linear open + `19` open `NC-DH`)**:
   - `76` two-connected HHDG-free graphs split into `57` pure $P_4$-free cographs (`41` Cluster-Join + `2` Thm 4B `H_7^{\text{d4}}, (C_4+K_1)\vee K_2` unconditional + `14` Thm 4A cographs with exact CDQ implementation `solve_cograph_cdq` whose worst-case near-linear complexity remains open) + `19` $P_5$-free non-cograph distance-hereditary (`NC-DH`) twin cores (`16` twin-contracting to $P_4$, `3` twin-contracting to `Bull`); these `19` census representatives are verified core-free in `V3-V7-HHDG-FRONTIER` and produce `0/0` template gadget hits in the census ([upper-bound status tracked separately](upper_bounds.md)).
   - Across all `308` HHDG-free graphs, all **`232`** separable graphs (`33` separable cographs: `14` in Thm 3 including $(P_3+P_3)\vee K_1$ made of two 4-vertex $K_4-e$ blocks plus `19` with 5/6-vtx cograph blocks closed unconditionally by Thm 3A, `95` non-cograph Thm 3 BCT graphs, and `104` separable induced-$P_4$ graphs with 5/6-vtx easy blocks) are closed unconditionally by Upper-Bound Theorem 3 + Theorem 3A (`232 + 41 + 2 = 275` unconditional $O_H(N \log(2+N))$), alongside `14` Thm 4A cographs (exact CDQ implemented; worst-case near-linear upper bound open) and `19` strictly open 2-connected `NC-DH` cores (`275 + 14 + 19 = 308`).

### Machine-Verification Ledger (`src/verify_lower_v3.cpp` -> `lower_verification.log`, Release `-O3` & ASan/UBSan `-O2`)
| Verification Tag | Target / Theorem | Scope & Stress Conditions | Fails / Trials |
| :--- | :--- | :--- | :---: |
| `V3-ATLAS-143` | Complete $n=1\dots 6$ enumeration | Exact isomorphism: `1, 1, 2, 6, 21, 112` | **`0 / 143`** |
| `V3-ATLAS-24-32` | `24/56`, `101/143 = 58 + 43`, `0` $\le 5$v $P_4$ blocks | Tarjan BCT check (`6+14+23`), `3,313` subsets | **`0 / 56`** |
| `V3-HEREDITARY-42-CNT` | Corollary 3.1 (All 42 hard graphs) | 32-call Counting + all-5 core per-shift + empty/`m=0`/`n=1` | **`0 / 630`** |
| `V3-HEREDITARY-42-TROP` | Corollary 3.1 (All 42 hard graphs) | 1-call Exact-Slack Trop (`neg_slack` + `-inf`) | **`0 / 1,050`** |
| `V3-C{5..9}-CNT` | Lower-Bound Theorem 3A ($C_5\dots C_9$) | 32-call Counting + per-shift oracle | **`0 / 240`** |
| `V3-C{5..9}-TROP` | Lower-Bound Theorem 3B ($C_5\dots C_9$) | 1-call Exact-Slack Tropical | **`0 / 240`** |
| `V3-C4TO6-CNT` | Lower-Bound Theorem 3C (4-Partite `#C4^{ord} -> C_{6..9}`, Domino) | 64-call Counting + per-shift + 6/7-vtx lifts + counterexamples + `m=0` | **`0 / 205`** |
| `V3-C4-UNCOLORED` | Theorem 3C Linear Reduction (`#C4(H) -> #C4^{ord}(G_H)`) | Closed-4-walk formula across `H_cex`, `K5`, `C5`, `K4`, `K2,3`, `Open #1`, `m=0`, random | **`0 / 69`** |
| `V3-OPP-C4-CNT/TROP` | Theorem 4B.1 (`R0.k = R2.k`) | 4-call Counting & 1-call Exact-Slack Trop | **`0 / 500`** |
| `V3-CIRC-C4-1324a/b` | Counting `1324_4` on `S^1` ($L=8M$, $s\ne e$) | Full domain + adversarial $x+y>M$ (eval-order safe) | **`0 / 500`** |
| `V3-CIRC-C4-TROP` | Theorem 4B.2 (`S^1`, $L=8n+4$, $s\ne e$) | 1-call Exact-Slack Trop (`neg_hit` + `-inf`) | **`0 / 250`** |
| `V3-V7-HHDG-FRONTIER` | Depth-4 cograph, `19` rep. `NC-DH`, `6` 7v lifts | Core-free checks + 7v CNT/per-shift & Exact-Slack Trop | **`0 / 140`** |
| `V3-LOWER-GUARDS` | Arithmetic / coordinate guards & all-empty `m=0` | `INT64_MAX`, `nv=214748363`, `8*M`, all `m=0` reductions | **`0 / 30`** |
| **TOTAL (`src/verify_lower_v3.cpp`)** | **All V3 Lower-Bound & Atlas Checks** | **`clang++ -O3` & `-fsanitize=address,undefined` (`/tmp` build)** | **`0 / 4,053`** |
