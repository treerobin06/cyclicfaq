# k=7 Full Graph Atlas & Dichotomy Frontier Census

- Elapsed: `595.48s` (`workers=8`, `verify_all_masks=True`)
- Total non-isomorphic connected graphs (`|V|=7`): **`853`** (`2-connected = 468`, `separable = 385`)

## (a) Direct Induced Forbidden-Core Hard Graphs (`{C5, House, Gem, C6, Domino}`)
- Total hard (`5-core`): **`544`** (`2-conn = 391`, `sep = 153`)
- First-witness breakdown (all): `{'C5': 127, 'House': 265, 'C6': 5, 'Gem': 141, 'Domino': 6}`
- First-witness breakdown (2-conn): `{'C5': 102, 'House': 194, 'C6': 4, 'Gem': 87, 'Domino': 4}`
- Adding `C7` (only new minimal non-HHDG hole at `k=7`): **`545`** non-HHDG hard graphs (`308` HHDG-free distance-hereditary graphs verified exact by true/false twin + pendant peeling to `K1`).

## (b) Remaining `{C5, House, Gem, C6, Domino}`-Free Set (`309` graphs = `1` `C7` + `308` HHDG-free)
- Total core-free: **`309`** (`HHDG-free distance-hereditary = 308`, `C7 = 1`)
- Frozen `v3` Dichotomy Status over `308` HHDG-Free Graphs (`275 + 14 + 19 = 308`):
  - Unconditional $O_H(N \log(2+N))$ (Thm 3 + Thm 3A + Cluster-Join + Thm 4B): **`275/308`** (`232` separable + `41` 2-conn Cluster-Join + `2` 2-conn Thm 4B `H7^d4`, `(C4+K1) v K2`)
  - Exact CDQ implementation (`solve_cograph_cdq`, Thm 4A; worst-case near-linear upper bound open): **`14/308`**
  - Open / undecided 2-connected `NC-DH` cores (`0/0` template gadget hits): **`19/308`**
  - **2-Connected (`77`)**:
    - Pure cographs (`P4`-free): **`57`** (`Thm 2 cluster-join = 41`, `P3+K1-containing = 16` = `2` Thm 4B unconditional + `14` exact CDQ impl. / worst-case near-linear open; cotree node-depths `{2: 1, 3: 12, 4: 28, 5: 14, 6: 2}`, where canonical `K1`-leaf edge-depth = `node_depth - 1`)
    - Induced-`P4` 2-connected: **`20`** (`C7 = 1`, open undecided `NC-DH` = `19`)
  - **Separable / Cut-Vertex (`232`, all unconditionally $O_H(N \log(2+N))$ via Thm 3 + Thm 3A over $|V|\le 6$ blocks)**:
    - Pure cographs (`P4`-free, closed unconditionally via Thm 3 + Thm 3A over $|V|\le 6$ blocks): **`33`** (`also in Thm 3 = 14` incl. `(P3+P3) v K1` via two 4-vtx `K4-e` blocks, `larger 5/6-vtx cograph block via Thm 3A = 19`, cotree node-depths `{3: 1, 4: 9, 5: 15, 6: 7, 7: 1}`)
    - Induced-`P4` covered explicitly by Thm 3 (`blocks in {K2,Kr,C4,K4-e}`): **`95`**
    - Induced-`P4` with 5/6-vtx easy blocks (closed unconditionally by Semiring Block-Closure Thm 3A): **`104`**
    - Larger blocks appearing in separable P4 graphs: `{'K2,3': 9, 'Open1(K3,3-e)': 2, '6v_2c_cograph(m=8:(K1+K1) v (K1+K1+K1+K1))': 2, '6v_2c_cograph(m=10:(K1+K1) v (K2+K2))': 2, 'K2,3+e': 14, '6v_2c_cograph(m=9:(K1+K1) v (K1+K1+K2))': 3, '6v_2c_cograph(m=10:(K1+K1+K1) v (K1+K2))': 3, 'Open4((P3+K1)vK2bar)': 4, '6v_2c_cograph(m=9:(K1+K1+K1) v (K1+K1+K1))': 1, 'W4': 7, '6v_2c_cograph(m=12:(K1+K1) v (K1+K1) v (K1+K1))': 1, '6v_2c_cograph(m=11:(K1+K1) v (K1+K1+K1) v K1)': 2, 'Open2(m=9)': 4, 'K3,1,1': 7, '6v_2c_cograph(m=9:(K1+K1+K1+K1) v K1 v K1)': 1, 'K5-P3': 12, 'K5-e': 7, '6v_2c_cograph(m=11:(K1+K1) v (K1+K3))': 3, '6v_2c_cograph(m=12:(K1+K1) v K1 v (K1+K2))': 3, 'Open3(m=10)': 2, '6v_2c_cograph(m=11:(K1+K2) v (K1+K2))': 2, '6v_2c_cograph(m=10:K1 v K1 v (K1+K1+K2))': 2, '6v_2c_cograph(m=11:K1 v K1 v (K2+K2))': 1, 'Open5((P3+K1)vK2)': 3, '6v_2c_cograph(m=13:(K1+K1) v (K1+K1) v K1 v K1)': 1, '6v_2c_cograph(m=12:(K1+K1+K1) v K1 v K1 v K1)': 1, '6v_2c_cograph(m=12:K1 v K1 v (K1+K3))': 2, '6v_2c_cograph(m=13:K1 v K1 v K1 v (K1+K2))': 2, '6v_2c_cograph(m=14:(K1+K1) v K1 v K1 v K1 v K1)': 1}`

## (c) Control Sanity & Open 2-Connected Induced-`P4` `k=7` Frontier (`20` graphs)

### Controls
| Control | Tri-Trop | Tri-Cnt | C4/1324-Trop | C4/1324-Cnt |
|---|---:|---:|---:|---:|
| `NegCtrl_Open1_K33e` | 0 | 0 | 0 | 0 |
| `NegCtrl_Open2_m9` | 0 | 0 | 0 | 0 |
| `NegCtrl_Open3_m10` | 0 | 0 | 0 | 0 |
| `PosCtrl_C5` | 384 | 1 | 0 | 0 |
| `PosCtrl_C6` | 4608 | 1 | 2048 | 1 |
| `PosCtrl_Domino` | 3072 | 1 | 2048 | 1 |
| `PosCtrl_Gem` | 384 | 1 | 0 | 0 |
| `PosCtrl_House` | 384 | 1 | 0 | 0 |

### 20 Induced-`P4` `{C5, House, Gem, C6, Domino}`-Free 2-Connected `k=7` Graphs
| # | `g6` | `m` | `degs` | HHDG? | Twin Quotient | Tri(Std) T/C | Tri(Dup) T/C | C4/1324 T/C | Status |
|---:|---|---:|---|---|---|---|---:|---:|---|
| 0 | `` FqGOW `` | 7 | `[2, 2, 2, 2, 2, 2, 2]` | C7-Hole | 7v_m7 (n=7, P4) | 36192/1 | 0/0 | 30720/1 | **HARD_GADGET** |
| 1 | `` Fs`bo `` | 10 | `[4, 4, 3, 3, 2, 2, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 2 | `` Fs`ro `` | 11 | `[4, 4, 3, 3, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 3 | `` Fsoro `` | 11 | `[4, 4, 3, 3, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 4 | `` FsPuW `` | 11 | `[4, 4, 4, 4, 2, 2, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 5 | `` Fs`fo `` | 11 | `[5, 5, 3, 3, 2, 2, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 6 | `` FsZrO `` | 12 | `[4, 4, 4, 4, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 7 | `` Fspjo `` | 12 | `[4, 4, 4, 4, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 8 | `` FsZbg `` | 12 | `[4, 4, 4, 4, 4, 2, 2]` | DH | Bull (n=5, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 9 | `` Fs`vo `` | 12 | `[5, 5, 3, 3, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 10 | `` Fsovo `` | 12 | `[5, 5, 3, 3, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 11 | `` FsRuW `` | 12 | `[5, 5, 4, 4, 2, 2, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 12 | `` FsXvg `` | 13 | `[5, 4, 4, 4, 4, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 13 | `` FqjVW `` | 13 | `[5, 5, 4, 4, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 14 | `` Fspno `` | 13 | `[5, 5, 4, 4, 3, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 15 | `` FsZfg `` | 13 | `[5, 5, 4, 4, 4, 2, 2]` | DH | Bull (n=5, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 16 | `` FsZvW `` | 14 | `[5, 5, 5, 4, 4, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 17 | `` FsZvg `` | 14 | `[5, 5, 5, 4, 4, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 18 | `` Fqrmw `` | 14 | `[5, 5, 5, 5, 4, 2, 2]` | DH | Bull (n=5, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |
| 19 | `` Fqzmw `` | 15 | `[5, 5, 5, 5, 5, 3, 2]` | DH | P4 (n=4, P4) | 0/0 | 0/0 | 0/0 | **OPEN_UNDECIDED** |

### Detailed Adjacency, Twin-Peel & Pivot Structure of Remaining Undecided Graphs

#### `#1` `` Fs`bo `` (`m=10`, `degs=[4, 4, 3, 3, 2, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (1, 5), (1, 6), (2, 5), (2, 6), (3, 6), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['false_twin', 'false_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 6, 0], ['pendant', 3, 0], ['pendant', 3, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m6': 2, '6v_2c_cograph(m=8:(K1+K1) v (K1+K1+K1+K1))': 1, 'Open1(K3,3-e)': 2, '6v_other_m7': 2}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=3,|Wp|=3,eWp=0), p=2(deg=3,|Wp|=3,eWp=0), p=3(deg=2,|Wp|=4,eWp=2), p=4(deg=2,|Wp|=4,eWp=2), p=5(deg=2,|Wp|=4,eWp=4), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#2` `` Fs`ro `` (`m=11`, `degs=[4, 4, 3, 3, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (1, 5), (1, 6), (2, 5), (2, 6), (3, 5), (3, 6), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['false_twin', 'false_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 6, 0], ['pendant', 4, 0], ['false_twin', 4, 0], ['pendant', 1, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m7': 2, '6v_2c_cograph(m=8:(K1+K1) v (K1+K1+K1+K1))': 1, '6v_2c_cograph(m=9:(K1+K1+K1) v (K1+K1+K1))': 1, 'Open1(K3,3-e)': 3}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=3,|Wp|=3,eWp=0), p=2(deg=3,|Wp|=3,eWp=0), p=3(deg=3,|Wp|=3,eWp=0), p=4(deg=2,|Wp|=4,eWp=3), p=5(deg=3,|Wp|=3,eWp=2), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#3` `` Fsoro `` (`m=11`, `degs=[4, 4, 3, 3, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (1, 4), (1, 6), (2, 5), (2, 6), (3, 5), (3, 6), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (2, 3)]`, `steps=3 ['false_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 6, 0], ['true_twin', 4, 1], ['pendant', 1, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m7': 2, '6v_2c_cograph(m=9:(K1+K1) v (K1+K1+K2))': 1, 'Open1(K3,3-e)': 2, '6v_other_m8': 2}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=3,|Wp|=3,eWp=2), p=2(deg=3,|Wp|=3,eWp=1), p=3(deg=3,|Wp|=3,eWp=1), p=4(deg=3,|Wp|=3,eWp=2), p=5(deg=2,|Wp|=4,eWp=5), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#4` `` FsPuW `` (`m=11`, `degs=[4, 4, 4, 4, 2, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 6), (1, 4), (1, 5), (1, 6), (2, 5), (3, 5), (4, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['false_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 5, 0], ['pendant', 2, 0], ['pendant', 2, 0], ['false_twin', 2, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m7': 4, '6v_2c_cograph(m=9:(K1+K1) v (K1+K1+K2))': 1, 'Open2(m=9)': 2}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=2,|Wp|=4,eWp=3), p=3(deg=2,|Wp|=4,eWp=3), p=4(deg=2,|Wp|=4,eWp=4), p=5(deg=4,|Wp|=2,eWp=0), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#5` `` Fs`fo `` (`m=11`, `degs=[5, 5, 3, 3, 2, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (0, 6), (1, 5), (1, 6), (2, 5), (2, 6), (3, 6), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'false_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 6, 0], ['pendant', 3, 0], ['pendant', 3, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m6': 2, '6v_2c_cograph(m=9:(K1+K1+K1+K1) v K1 v K1)': 1, 'Open2(m=9)': 2, '6v_other_m8': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=3,|Wp|=3,eWp=0), p=2(deg=3,|Wp|=3,eWp=0), p=3(deg=2,|Wp|=4,eWp=2), p=4(deg=2,|Wp|=4,eWp=2), p=5(deg=2,|Wp|=4,eWp=5), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#6` `` FsZrO `` (`m=12`, `degs=[4, 4, 4, 4, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 5), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (2, 6), (3, 5), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'false_twin', 'true_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 5, 0], ['pendant', 3, 0], ['false_twin', 2, 1], ['pendant', 0, 1], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'Open2(m=9)': 2, '6v_other_m8': 4, '6v_2c_cograph(m=10:(K1+K1) v (K2+K2))': 1}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=1), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=4,|Wp|=2,eWp=0), p=3(deg=2,|Wp|=4,eWp=5), p=4(deg=3,|Wp|=3,eWp=3), p=5(deg=4,|Wp|=2,eWp=1), p=6(deg=3,|Wp|=3,eWp=3)`

#### `#7` `` Fspjo `` (`m=12`, `degs=[4, 4, 4, 4, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (1, 4), (1, 5), (1, 6), (2, 5), (2, 6), (3, 6), (4, 5), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['false_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 6, 0], ['pendant', 3, 0], ['false_twin', 4, 0], ['pendant', 2, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m8': 2, '6v_2c_cograph(m=9:(K1+K1) v (K1+K1+K2))': 1, 'Open1(K3,3-e)': 2, '6v_2c_cograph(m=10:(K1+K1+K1) v (K1+K2))': 1, 'Open2(m=9)': 1}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=3,|Wp|=3,eWp=1), p=3(deg=2,|Wp|=4,eWp=4), p=4(deg=4,|Wp|=2,eWp=0), p=5(deg=3,|Wp|=3,eWp=2), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#8` `` FsZbg `` (`m=12`, `degs=[4, 4, 4, 4, 4, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 5), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (2, 6), (3, 6), (5, 6)]`
- Twin Quotient: `Bull` (`n=5, m=5, edges=[(0, 1), (0, 2), (0, 4), (1, 3), (1, 4)]`, `steps=2 ['false_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 6, 0], ['pendant', 3, 0], ['true_twin', 4, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m8': 4, 'Open1(K3,3-e)': 1, 'Open4((P3+K1)vK2bar)': 2}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=4,|Wp|=2,eWp=0), p=3(deg=2,|Wp|=4,eWp=4), p=4(deg=2,|Wp|=4,eWp=4), p=5(deg=4,|Wp|=2,eWp=0), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#9` `` Fs`vo `` (`m=12`, `degs=[5, 5, 3, 3, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (0, 6), (1, 5), (1, 6), (2, 5), (2, 6), (3, 5), (3, 6), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'false_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 6, 0], ['pendant', 4, 0], ['false_twin', 4, 0], ['pendant', 1, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m7': 2, '6v_2c_cograph(m=9:(K1+K1+K1+K1) v K1 v K1)': 1, '6v_2c_cograph(m=10:(K1+K1+K1) v (K1+K2))': 1, 'Open2(m=9)': 3}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=3,|Wp|=3,eWp=0), p=2(deg=3,|Wp|=3,eWp=0), p=3(deg=3,|Wp|=3,eWp=0), p=4(deg=2,|Wp|=4,eWp=3), p=5(deg=3,|Wp|=3,eWp=3), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#10` `` Fsovo `` (`m=12`, `degs=[5, 5, 3, 3, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (0, 6), (1, 4), (1, 6), (2, 5), (2, 6), (3, 5), (3, 6), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (2, 3)]`, `steps=3 ['true_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 6, 0], ['true_twin', 4, 1], ['pendant', 1, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m7': 2, '6v_2c_cograph(m=10:K1 v K1 v (K1+K1+K2))': 1, 'Open2(m=9)': 2, '6v_other_m9': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=3,|Wp|=3,eWp=2), p=2(deg=3,|Wp|=3,eWp=1), p=3(deg=3,|Wp|=3,eWp=1), p=4(deg=3,|Wp|=3,eWp=2), p=5(deg=2,|Wp|=4,eWp=6), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#11` `` FsRuW `` (`m=12`, `degs=[5, 5, 4, 4, 2, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 5), (0, 6), (1, 4), (1, 5), (1, 6), (2, 5), (3, 5), (4, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 5, 0], ['pendant', 2, 0], ['pendant', 2, 0], ['false_twin', 2, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m8': 2, '6v_other_m7': 2, '6v_2c_cograph(m=10:K1 v K1 v (K1+K1+K2))': 1, 'Open3(m=10)': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=2,|Wp|=4,eWp=3), p=3(deg=2,|Wp|=4,eWp=3), p=4(deg=2,|Wp|=4,eWp=5), p=5(deg=5,|Wp|=1,eWp=0), p=6(deg=4,|Wp|=2,eWp=0)`

#### `#12` `` FsXvg `` (`m=13`, `degs=[5, 4, 4, 4, 4, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 6), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (2, 6), (3, 5), (3, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['false_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['false_twin', 5, 0], ['true_twin', 5, 0], ['pendant', 3, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'Open1(K3,3-e)': 1, 'Open2(m=9)': 2, '6v_2c_cograph(m=11:(K1+K1) v (K1+K1+K1) v K1)': 1, 'Open4((P3+K1)vK2bar)': 1, '6v_other_m9': 2}`
- Pivots: `p=0(deg=4,|Wp|=2,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=4,|Wp|=2,eWp=0), p=3(deg=3,|Wp|=3,eWp=2), p=4(deg=2,|Wp|=4,eWp=5), p=5(deg=4,|Wp|=2,eWp=0), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#13` `` FqjVW `` (`m=13`, `degs=[5, 5, 4, 4, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 4), (0, 5), (0, 6), (1, 3), (1, 5), (1, 6), (2, 4), (2, 6), (3, 5), (4, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'true_twin', 'true_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 6, 0], ['true_twin', 5, 1], ['pendant', 3, 1], ['pendant', 1, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m8': 2, '6v_other_m9': 2, 'Open3(m=10)': 2, '6v_2c_cograph(m=11:K1 v K1 v (K2+K2))': 1}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=4,|Wp|=2,eWp=1), p=2(deg=3,|Wp|=3,eWp=3), p=3(deg=2,|Wp|=4,eWp=6), p=4(deg=3,|Wp|=3,eWp=3), p=5(deg=4,|Wp|=2,eWp=1), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#14` `` Fspno `` (`m=13`, `degs=[5, 5, 4, 4, 3, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 4), (0, 6), (1, 4), (1, 5), (1, 6), (2, 5), (2, 6), (3, 6), (4, 5), (4, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 6, 0], ['pendant', 3, 0], ['false_twin', 4, 0], ['pendant', 2, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m8': 2, '6v_2c_cograph(m=10:K1 v K1 v (K1+K1+K2))': 1, 'Open2(m=9)': 2, '6v_2c_cograph(m=11:(K1+K2) v (K1+K2))': 1, 'Open3(m=10)': 1}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=3,|Wp|=3,eWp=1), p=3(deg=2,|Wp|=4,eWp=4), p=4(deg=4,|Wp|=2,eWp=0), p=5(deg=3,|Wp|=3,eWp=3), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#15` `` FsZfg `` (`m=13`, `degs=[5, 5, 4, 4, 4, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 5), (0, 6), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (2, 6), (3, 6), (5, 6)]`
- Twin Quotient: `Bull` (`n=5, m=5, edges=[(0, 1), (0, 2), (0, 4), (1, 3), (1, 4)]`, `steps=2 ['true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 6, 0], ['pendant', 3, 0], ['true_twin', 4, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m8': 2, 'Open2(m=9)': 1, 'Open5((P3+K1)vK2)': 1, '6v_2c_cograph(m=11:(K1+K1) v (K1+K3))': 1, '6v_other_m9': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=4,|Wp|=2,eWp=0), p=3(deg=2,|Wp|=4,eWp=4), p=4(deg=2,|Wp|=4,eWp=5), p=5(deg=4,|Wp|=2,eWp=0), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#16` `` FsZvW `` (`m=14`, `degs=[5, 5, 5, 4, 4, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 5), (0, 6), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (2, 6), (3, 5), (4, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'false_twin', 'true_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 5, 0], ['pendant', 3, 0], ['false_twin', 3, 0], ['true_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'Open2(m=9)': 1, '6v_other_m9': 2, 'Open5((P3+K1)vK2)': 1, '6v_2c_cograph(m=12:(K1+K1) v K1 v (K1+K2))': 1, 'Open3(m=10)': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=4,|Wp|=2,eWp=0), p=3(deg=2,|Wp|=4,eWp=5), p=4(deg=3,|Wp|=3,eWp=3), p=5(deg=5,|Wp|=1,eWp=0), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#17` `` FsZvg `` (`m=14`, `degs=[5, 5, 5, 4, 4, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 3), (0, 5), (0, 6), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (2, 6), (3, 5), (3, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'true_twin', 'false_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 5, 0], ['true_twin', 5, 0], ['pendant', 3, 0], ['false_twin', 3, 0], ['pendant', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'Open2(m=9)': 3, '6v_2c_cograph(m=12:(K1+K1+K1) v K1 v K1 v K1)': 1, '6v_2c_cograph(m=11:(K1+K1) v (K1+K3))': 1, '6v_other_m10': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=4,|Wp|=2,eWp=0), p=2(deg=4,|Wp|=2,eWp=0), p=3(deg=3,|Wp|=3,eWp=2), p=4(deg=2,|Wp|=4,eWp=6), p=5(deg=5,|Wp|=1,eWp=0), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#18` `` Fqrmw `` (`m=14`, `degs=[5, 5, 5, 5, 4, 2, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 4), (0, 5), (0, 6), (1, 3), (1, 4), (1, 5), (1, 6), (2, 5), (3, 6), (4, 5), (4, 6), (5, 6)]`
- Twin Quotient: `Bull` (`n=5, m=5, edges=[(0, 1), (0, 2), (0, 4), (1, 3), (1, 4)]`, `steps=2 ['true_twin', 'true_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 5, 0], ['pendant', 2, 0], ['true_twin', 3, 0], ['false_twin', 2, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m9': 4, 'Open3(m=10)': 1, '6v_2c_cograph(m=12:K1 v K1 v (K1+K3))': 2}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=5,|Wp|=1,eWp=0), p=2(deg=2,|Wp|=4,eWp=5), p=3(deg=2,|Wp|=4,eWp=5), p=4(deg=4,|Wp|=2,eWp=0), p=5(deg=5,|Wp|=1,eWp=0), p=6(deg=5,|Wp|=1,eWp=0)`

#### `#19` `` Fqzmw `` (`m=15`, `degs=[5, 5, 5, 5, 5, 3, 2]`, `HHDG-free=True`)
- Edges: `[(0, 1), (0, 2), (0, 4), (0, 5), (0, 6), (1, 3), (1, 4), (1, 5), (1, 6), (2, 4), (2, 5), (3, 6), (4, 5), (4, 6), (5, 6)]`
- Twin Quotient: `P4` (`n=4, m=3, edges=[(0, 1), (0, 2), (1, 3)]`, `steps=3 ['true_twin', 'true_twin', 'true_twin']`)
- DH Peel Sequence (from n=7 to K1): `[['true_twin', 4, 0], ['true_twin', 4, 0], ['pendant', 2, 0], ['false_twin', 2, 0], ['true_twin', 1, 0], ['pendant', 0, 1]]`
- Induced 6-vtx connected subgraphs: `{'6v_other_m10': 2, 'Open3(m=10)': 3, '6v_2c_cograph(m=13:K1 v K1 v K1 v (K1+K2))': 1, '6v_2c_cograph(m=12:K1 v K1 v (K1+K3))': 1}`
- Pivots: `p=0(deg=5,|Wp|=1,eWp=0), p=1(deg=5,|Wp|=1,eWp=0), p=2(deg=3,|Wp|=3,eWp=3), p=3(deg=2,|Wp|=4,eWp=6), p=4(deg=5,|Wp|=1,eWp=0), p=5(deg=5,|Wp|=1,eWp=0), p=6(deg=5,|Wp|=1,eWp=0)`

