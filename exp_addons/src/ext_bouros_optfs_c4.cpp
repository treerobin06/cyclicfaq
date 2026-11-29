#include "../../src/engine_v3.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace cyclicfaq_v3;

namespace bouros_optfs {

[[noreturn]] static inline void optfs_die(const std::string& msg) {
    throw std::runtime_error(msg);
}

using Timestamp = uint64_t;

struct BipartiteCSR {
    std::vector<int32_t> off;
    std::vector<int32_t> adj;
};

static inline std::string basename_noext(const std::string& path) {
    size_t sl = path.find_last_of('/');
    std::string fn = (sl == std::string::npos) ? path : path.substr(sl + 1);
    size_t dot = fn.find_last_of('.');
    return (dot == std::string::npos) ? fn : fn.substr(0, dot);
}

// Faithful Bouros & Mamoulis (pbour/ijoin) Record extended only with id for 4-way join composition.
struct Record {
    Timestamp start = 0;
    Timestamp end = 0;
    int32_t id = 0;

    bool operator<(const Record& rhs) const {
        return start < rhs.start;
    }
};

struct Relation {
    std::vector<Record> recs;
    Timestamp minStart = 0, maxStart = 0, minEnd = 0, maxEnd = 0;

    bool empty() const { return recs.empty(); }
    size_t size() const { return recs.size(); }

    void sortByStart() {
        std::sort(recs.begin(), recs.end(), [](const Record& a, const Record& b) {
            return a.start != b.start ? a.start < b.start : a.end < b.end;
        });
        if (!recs.empty()) {
            minStart = recs.front().start;
            maxStart = recs.back().start;
            minEnd = recs.front().end;
            maxEnd = recs.front().end;
            for (const auto& r : recs) {
                if (r.end < minEnd) minEnd = r.end;
                if (r.end > maxEnd) maxEnd = r.end;
            }
        }
    }

    void sortByEnd() {
        std::sort(recs.begin(), recs.end(), [](const Record& a, const Record& b) {
            return a.end < b.end;
        });
    }
};

using Group = std::vector<Record>;
using RelationIterator = std::vector<Record>::const_iterator;

// Faithful Bouros & Mamoulis BucketIndex (containers/bucket_index.cpp)
struct BucketIndex {
    int numBuckets = 0;
    Timestamp bucket_range = 1;
    std::vector<RelationIterator> last;

    void build(const Relation& R, int reqBuckets) {
        last.clear();
        if (R.empty()) {
            numBuckets = 0;
            bucket_range = 1;
            return;
        }
        int nb = std::max(1, reqBuckets);
        auto ms = R.maxStart;
        if (R.minStart == R.maxStart) ms += 1;
        this->numBuckets = nb;
        double raw_rng = std::ceil((double)(ms - R.minStart) / (double)nb);
        this->bucket_range = std::max<Timestamp>(1ULL, (Timestamp)raw_rng);

        RelationIterator i = R.recs.begin();
        RelationIterator lastI = R.recs.end();
        last.assign((size_t)nb, lastI);
        int cbucket_id = 0;
        while (i != lastI) {
            int btmp = (int)std::ceil((double)(i->start - R.minStart) / (double)this->bucket_range);
            if (btmp >= nb) btmp = nb - 1;
            if (btmp < 0) btmp = 0;
            if (cbucket_id < btmp) {
                while (cbucket_id < btmp) {
                    last[(size_t)cbucket_id] = i;
                    cbucket_id++;
                }
            } else {
                ++i;
            }
        }
        last[(size_t)(nb - 1)] = lastI;
        for (int b = nb - 2; b >= 0; --b) {
            if (last[(size_t)b] == lastI) last[(size_t)b] = last[(size_t)(b + 1)];
        }
    }
};

// Faithful ForwardScanBased_PlaneSweep_Grouping_Bucketing (algorithms/bgfs.cpp)
template <typename EmitFn>
static inline bool optfs_internal_loop(const Group& G,
                                       RelationIterator firstFS,
                                       RelationIterator lastFS,
                                       const BucketIndex& BI,
                                       Timestamp minStart,
                                       EmitFn&& emit,
                                       std::chrono::steady_clock::time_point dl,
                                       bool& out_to,
                                       bool& out_ecap) {
    auto pivot = firstFS;
    auto lastG = G.end();
    for (auto curr = G.begin(); curr != lastG; ++curr) {
        if (pivot == lastFS) break;
        if (curr->end < minStart) continue;

        int cbucket_id = (int)std::ceil((double)(curr->end - minStart) / (double)BI.bucket_range);
        if (cbucket_id >= BI.numBuckets) cbucket_id = BI.numBuckets - 1;
        if (cbucket_id < 0) cbucket_id = 0;
        int pbucket_id = (int)std::ceil((double)(pivot->end - minStart) / (double)BI.bucket_range);
        if (pbucket_id >= BI.numBuckets) pbucket_id = BI.numBuckets - 1;
        if (pbucket_id < 0) pbucket_id = 0;

        if (cbucket_id > pbucket_id) {
            auto last = BI.last[(size_t)(cbucket_id - 1)];
            while (pivot != last) {
                for (auto k = curr; k != lastG; ++k) {
                    if (!emit(k->id, pivot->id)) {
                        if (std::chrono::steady_clock::now() > dl) out_to = true;
                        else out_ecap = true;
                        return false;
                    }
                }
                ++pivot;
            }
        }

        auto last = BI.last[(size_t)cbucket_id];
        while ((pivot != last) && (curr->end >= pivot->start)) {
            for (auto k = curr; k != lastG; ++k) {
                if (!emit(k->id, pivot->id)) {
                    if (std::chrono::steady_clock::now() > dl) out_to = true;
                    else out_ecap = true;
                    return false;
                }
            }
            ++pivot;
        }
    }
    return true;
}

static inline bool optfs_binary_join_csr(
    const Relation& R,
    const Relation& S,
    const BucketIndex& BIR,
    const BucketIndex& BIS,
    bool forward_r_to_s,
    int n_left,
    BipartiteCSR& out_csr,
    std::chrono::steady_clock::time_point dl,
    size_t& running_edges,
    size_t max_edges,
    bool& out_to,
    bool& out_ecap) {
    out_to = false;
    out_ecap = false;
    if (std::chrono::steady_clock::now() > dl) { out_to = true; return false; }

    std::vector<std::pair<int32_t, int32_t>> edges;
    uint64_t ticks = 0;
    auto check_emit = [&](int32_t u, int32_t v) -> bool {
        if ((++ticks & 4095ULL) == 0ULL && std::chrono::steady_clock::now() > dl) return false;
        if (running_edges >= max_edges) return false;
        running_edges++;
        edges.push_back(forward_r_to_s ? std::pair<int32_t, int32_t>{u, v}
                                       : std::pair<int32_t, int32_t>{v, u});
        return true;
    };

    auto r = R.recs.begin();
    auto s = S.recs.begin();
    auto lastR = R.recs.end();
    auto lastS = S.recs.end();
    Group GR, GS;

    while (r < lastR && s < lastS) {
        if (std::chrono::steady_clock::now() > dl) { out_to = true; return false; }
        if (*r < *s) {
            GR.clear();
            while (r < lastR && r->start < s->start) {
                GR.push_back(*r);
                ++r;
            }
            std::sort(GR.begin(), GR.end(), [](const Record& a, const Record& b) { return a.end < b.end; });
            auto emit_rs = [&](int32_t rid, int32_t sid) { return check_emit(rid, sid); };
            if (!optfs_internal_loop(GR, s, lastS, BIS, S.minStart, emit_rs, dl, out_to, out_ecap)) {
                return false;
            }
        } else {
            GS.clear();
            while (s < lastS && r->start >= s->start) {
                GS.push_back(*s);
                ++s;
            }
            std::sort(GS.begin(), GS.end(), [](const Record& a, const Record& b) { return a.end < b.end; });
            auto emit_sr = [&](int32_t sid, int32_t rid) { return check_emit(rid, sid); };
            if (!optfs_internal_loop(GS, r, lastR, BIR, R.minStart, emit_sr, dl, out_to, out_ecap)) {
                return false;
            }
        }
    }

    out_csr.off.assign((size_t)n_left + 1, 0);
    for (const auto& [u, _] : edges) out_csr.off[(size_t)u + 1]++;
    for (int i = 0; i < n_left; ++i) out_csr.off[(size_t)i + 1] += out_csr.off[(size_t)i];
    out_csr.adj.resize(edges.size());
    std::vector<int32_t> cur = out_csr.off;
    for (const auto& [u, v] : edges) {
        out_csr.adj[cur[(size_t)u]++] = v;
    }
    return true;
}

static inline bool optfs_c4_island(
    const std::array<Span<const IvClass>, 4>& isl,
    std::chrono::steady_clock::time_point dl,
    __int128& out_c4,
    TropVal& out_trop,
    bool& out_to,
    bool& out_ecap,
    size_t max_edges = 60000000ULL) {
    out_c4 = 0;
    out_trop = TropVal{false, 0};
    out_to = false;
    out_ecap = false;
    if (std::chrono::steady_clock::now() > dl) { out_to = true; return false; }
    if (isl[0].empty() || isl[1].empty() || isl[2].empty() || isl[3].empty()) return true;

    // Normalize coordinates so all half-open [s, e) map exact-bijectively to closed non-negative [start, end]
    int32_t min_s = std::numeric_limits<int32_t>::max();
    for (int r = 0; r < 4; ++r) {
        for (const auto& x : isl[r]) if (x.s < min_s) min_s = x.s;
    }

    std::array<Relation, 4> rels;
    std::array<BucketIndex, 4> BIs;
    for (int r = 0; r < 4; ++r) {
        rels[r].recs.reserve(isl[r].size());
        for (size_t i = 0; i < isl[r].size(); ++i) {
            uint64_t ns = (uint64_t)((int64_t)isl[r][i].s - (int64_t)min_s);
            uint64_t ne = (uint64_t)((int64_t)isl[r][i].e - 1LL - (int64_t)min_s);
            rels[r].recs.push_back({ns, ne, (int32_t)i});
        }
        rels[r].sortByStart();
        int nb = std::min<int>(1000, std::max<int>(1, (int)rels[r].size()));
        BIs[r].build(rels[r], nb);
    }

    // Materialize 4 binary overlap CSRs using Bouros optFS (ForwardScan + Grouping + Bucketing)
    // Pick smallest side between R0 x R2 and R1 x R3 for final wedge intersection
    size_t running_edges = 0;
    BipartiteCSR G01, G12, G03, G32;
    if (!optfs_binary_join_csr(rels[0], rels[1], BIs[0], BIs[1], true,  (int)isl[0].size(), G01, dl, running_edges, max_edges, out_to, out_ecap)) return false;
    if (!optfs_binary_join_csr(rels[1], rels[2], BIs[1], BIs[2], true,  (int)isl[1].size(), G12, dl, running_edges, max_edges, out_to, out_ecap)) return false;
    if (!optfs_binary_join_csr(rels[0], rels[3], BIs[0], BIs[3], true,  (int)isl[0].size(), G03, dl, running_edges, max_edges, out_to, out_ecap)) return false;
    if (!optfs_binary_join_csr(rels[3], rels[2], BIs[3], BIs[2], true,  (int)isl[3].size(), G32, dl, running_edges, max_edges, out_to, out_ecap)) return false;

    const size_t n2 = isl[2].size();
    std::vector<__int128> cntB(n2, 0);
    std::vector<__int128> maxB(n2, 0);
    std::vector<int32_t> touched;
    touched.reserve(std::min<size_t>(n2, 4096));
    TropVal128 best_t{false, 0};

    for (size_t a = 0; a < isl[0].size(); ++a) {
        if ((a & 31) == 0 && std::chrono::steady_clock::now() > dl) { out_to = true; return false; }
        touched.clear();
        for (int32_t eb = G01.off[a]; eb < G01.off[a + 1]; ++eb) {
            int32_t b = G01.adj[(size_t)eb];
            const auto& xb = isl[1][(size_t)b];
            for (int32_t ec = G12.off[(size_t)b]; ec < G12.off[(size_t)b + 1]; ++ec) {
                int32_t c = G12.adj[(size_t)ec];
                if (cntB[(size_t)c] == 0) {
                    touched.push_back(c);
                    maxB[(size_t)c] = (__int128)xb.max_w;
                } else if ((__int128)xb.max_w > maxB[(size_t)c]) {
                    maxB[(size_t)c] = (__int128)xb.max_w;
                }
                cntB[(size_t)c] += xb.mult;
            }
        }
        if (touched.empty()) continue;
        __int128 sub_c = 0;
        TropVal128 sub_t{false, 0};
        for (int32_t ed = G03.off[a]; ed < G03.off[a + 1]; ++ed) {
            int32_t d = G03.adj[(size_t)ed];
            const auto& xd = isl[3][(size_t)d];
            for (int32_t ec = G32.off[(size_t)d]; ec < G32.off[(size_t)d + 1]; ++ec) {
                int32_t c = G32.adj[(size_t)ec];
                if (cntB[(size_t)c] > 0) {
                    sub_c += cntB[(size_t)c] * xd.mult * isl[2][(size_t)c].mult;
                    __int128 cand = maxB[(size_t)c] + (__int128)xd.max_w + (__int128)isl[2][(size_t)c].max_w;
                    if (!sub_t.ok || cand > sub_t.val) { sub_t.ok = true; sub_t.val = cand; }
                }
            }
        }
        out_c4 += sub_c * isl[0][a].mult;
        if (sub_t.ok) best_t = tv128_max(best_t, TropVal128{true, sub_t.val + (__int128)isl[0][a].max_w});
        for (int32_t c : touched) cntB[(size_t)c] = 0;
    }
    out_trop = tv_to_i64(best_t);
    return true;
}

static inline bool run_optfs_1t(const std::vector<GroupData>& groups, double timeout_sec,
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
            __int128 c = 0; TropVal t; bool to = false, ec = false;
            if (!optfs_c4_island(slice_view(sl, cls_sp), dl, c, t, to, ec)) {
                out_to = to;
                out_ecap = ec;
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

static inline void run_optfs_selftest() {
    std::mt19937_64 rng(991128ULL);
    CostModelParams cmp;
    for (int t = 0; t < 100; ++t) {
        GroupData g;
        g.grp_id = t + 1;
        for (int r = 0; r < 4; ++r) {
            int n = 2 + (int)(rng() % 12);
            for (int i = 0; i < n; ++i) {
                int32_t s = (int32_t)(rng() % 20) - 8;
                int32_t e = s + 1 + (int32_t)(rng() % 10);
                int64_t w = (int64_t)(rng() % 200) - 90;
                g.r4[r].push_back({s, e, i, w});
                g.total_n++;
            }
        }
        std::vector<__int128> cp, co;
        std::vector<TropVal> tp, to_t;
        double wms = 0.0;
        bool p_to = false, o_to = false, o_ec = false;
        run_engine_1t({g}, ENG_PURE_V3, cmp, 10.0, cp, tp, p_to);
        if (!run_optfs_1t({g}, 10.0, co, to_t, wms, o_to, o_ec) || o_to || o_ec) {
            optfs_die("optFS selftest unexpected timeout/ecap");
        }
        if (co[0] != cp[0] || to_t[0] != tp[0]) {
            optfs_die("optFS selftest parity fail at t=" + std::to_string(t));
        }
    }
    std::cout << "[EXT-OPTFS-TEST] Bouros optFS (bgFS) 4-Way Pipeline vs Pure-v3 (100 random trials): PASS\n";
}

} // namespace bouros_optfs

int main(int argc, char** argv) {
    try {
        if (argc >= 2 && std::string(argv[1]) == "--selftest") {
            bouros_optfs::run_optfs_selftest();
            return 0;
        }
        if (argc < 5) {
            std::cerr << "Usage: ext_bouros_optfs_c4 --selftest | <timeout_sec> <reps> <out_json> <gbin1> [gbin2 ...]\n";
            return 1;
        }
        bouros_optfs::run_optfs_selftest();
        double timeout_sec = std::stod(argv[1]);
        int reps = std::max(1, std::stoi(argv[2]));
        std::string out_json = argv[3];

        std::ofstream jf(out_json);
        if (!jf) bouros_optfs::optfs_die("Cannot write " + out_json);
        jf << "{\n  \"baseline\": \"Bouros-optFS-pbour-ijoin\",\n  \"timeout_sec\": " << timeout_sec << ",\n  \"workloads\": {\n";
        CostModelParams cmp;
        for (int ai = 4; ai < argc; ++ai) {
            std::string gpath = argv[ai];
            std::string wid = bouros_optfs::basename_noext(gpath);
            int total_rows = 0;
            auto groups = load_gbin(gpath, total_rows);
            std::vector<__int128> cp; std::vector<TropVal> tp; bool top = false;
            run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, cp, tp, top);

            std::vector<double> samples;
            bool final_to = false, final_ec = false;
            for (int r = 0; r < reps; ++r) {
                std::vector<__int128> co; std::vector<TropVal> to_t;
                double wms = 0.0; bool to = false, ec = false;
                bool ok = bouros_optfs::run_optfs_1t(groups, timeout_sec, co, to_t, wms, to, ec);
                if (ec) { final_ec = true; samples.push_back(wms); break; }
                if (to) { final_to = true; samples.push_back(timeout_sec * 1000.0); break; }
                if (!ok) bouros_optfs::optfs_die("optFS failed unexpectedly on " + wid);
                if (co != cp || to_t != tp) bouros_optfs::optfs_die("BIT MISMATCH in Bouros optFS on " + wid);
                samples.push_back(wms);
            }
            std::sort(samples.begin(), samples.end());
            double med = samples[samples.size() / 2];
            double q25 = samples[samples.size() / 4];
            double q75 = samples[(3 * samples.size()) / 4];
            double iqr = std::max(0.0, q75 - q25);
            std::string st = final_ec ? "ECAP" : (final_to ? "TIMEOUT" : "OK");
            std::cout << "[EXT-OPTFS] " << wid << " (N=" << total_rows << ") status=" << st
                      << " ms=" << std::fixed << std::setprecision(3) << med << " (iqr=" << iqr << ")\n";
            if (ai > 4) jf << ",\n";
            jf << "    \"" << wid << "\": {"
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
