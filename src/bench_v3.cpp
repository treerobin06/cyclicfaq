#include "engine_v3.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <spawn.h>
#include <sstream>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char **environ;

using namespace cyclicfaq_v3;

static inline double process_max_rss_mb() {
#ifdef __linux__
    std::ifstream sf("/proc/self/status");
    std::string line;
    while (std::getline(sf, line)) {
        if (line.rfind("VmHWM:", 0) == 0) {
            std::istringstream iss(line.substr(6));
            double kb = 0.0;
            if (iss >> kb && kb > 0.0) return kb / 1024.0;
        }
    }
#endif
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
#ifdef __APPLE__
    return (double)ru.ru_maxrss / (1024.0 * 1024.0);
#else
    return (double)ru.ru_maxrss / 1024.0;
#endif
}

static inline std::string get_self_exe_path(const char* argv0) {
#ifdef __APPLE__
    char buf[4096];
    uint32_t sz = sizeof(buf);
    if (_NSGetExecutablePath(buf, &sz) == 0) {
        char resolved[4096];
        if (realpath(buf, resolved)) return std::string(resolved);
        return std::string(buf);
    }
#elif defined(__linux__)
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::string(buf);
    }
#endif
    char resolved[4096];
    if (argv0 && realpath(argv0, resolved)) return std::string(resolved);
    return argv0 ? std::string(argv0) : std::string("bench_v3");
}

static inline bool probe_isolated_rss(const std::string& self_exe, int ek, int threads,
                                      const CostModelParams& cmp, const std::string& gbin_path,
                                      double& out_peak_mb, double& out_load_mb) {
    int pfd[2];
    if (pipe(pfd) != 0) return false;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, pfd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, pfd[0]);
    posix_spawn_file_actions_addclose(&fa, pfd[1]);

    std::string s_ek = std::to_string(ek);
    std::string s_nt = std::to_string(threads);
    std::string s_nm = std::to_string(cmp.n_min);
    std::ostringstream os_cw, os_co, os_cp;
    os_cw << std::setprecision(12) << cmp.c_wedge;
    os_co << std::setprecision(12) << cmp.c_opp;
    os_cp << std::setprecision(12) << cmp.c_pure;
    std::string s_cw = os_cw.str(), s_co = os_co.str(), s_cp = os_cp.str();

    std::string arg0 = self_exe;
    std::string arg1 = "rss_probe";
    char* spawn_argv[] = {
        &arg0[0], &arg1[0], &s_ek[0], &s_nt[0],
        &s_nm[0], &s_cw[0], &s_co[0], &s_cp[0],
        const_cast<char*>(gbin_path.c_str()), nullptr
    };

    pid_t pid = 0;
    int rc = posix_spawn(&pid, self_exe.c_str(), &fa, nullptr, spawn_argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(pfd[1]);
    if (rc != 0) {
        close(pfd[0]);
        return false;
    }

    std::string output;
    char buf[512];
    ssize_t nread = 0;
    while ((nread = read(pfd[0], buf, sizeof(buf))) > 0) {
        output.append(buf, (size_t)nread);
    }
    close(pfd[0]);

    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return false;
    }
    std::istringstream iss(output);
    std::string tag;
    while (iss >> tag) {
        if (tag == "RSS_PROBE") {
            if (iss >> out_peak_mb >> out_load_mb) return true;
        }
    }
    return false;
}

static inline std::pair<double, int64_t> measure_deg01_and_ndist(const std::vector<GroupData>& groups) {
    int64_t tot_r0 = 0, tot_pairs = 0, tot_ndist = 0;
    ScratchArena ar;
    std::vector<IvClass> tmp;
    for (const auto& g : groups) {
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), tmp, ar, false);
            tot_ndist += (int64_t)tmp.size();
        }
        if (g.r4[0].empty() || g.r4[1].empty()) continue;
        tot_r0 += (int64_t)g.r4[0].size();
        struct Ev { int32_t t; int kind; };
        std::vector<Ev> evs;
        evs.reserve(2 * (g.r4[0].size() + g.r4[1].size()));
        for (const auto& x : g.r4[0]) { evs.push_back({x.s, 2}); evs.push_back({x.e, 0}); }
        for (const auto& x : g.r4[1]) { evs.push_back({x.s, 3}); evs.push_back({x.e, 1}); }
        std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
            return a.t != b.t ? a.t < b.t : a.kind < b.kind;
        });
        int64_t a0 = 0, a1 = 0;
        for (const auto& ev : evs) {
            if (ev.kind == 0) a0--;
            else if (ev.kind == 1) a1--;
            else if (ev.kind == 2) { tot_pairs += a1; a0++; }
            else { tot_pairs += a0; a1++; }
        }
    }
    return {tot_r0 > 0 ? (double)tot_pairs / (double)tot_r0 : 0.0, tot_ndist};
}

// Tie-Safe Unbiased Horvitz-Thompson Sampling Evaluator
struct SampleRes {
    std::string name;
    double ms_prod = 0.0;
    double total_cnt_rel_err_pct = 0.0, group_cnt_mape_pct = 0.0;
    double trop_global_gap_pct = 0.0, trop_exact_grp_hit_pct = 0.0, trop_mean_grp_gap_pct = 0.0;
    double q50_rel_err_pct = 0.0, q90_rel_err_pct = 0.0, q99_rel_err_pct = 0.0;
};

static SampleRes run_sampling_ht(const std::vector<GroupData>& groups, const std::vector<__int128>& exact_c4,
                                 const std::vector<TropVal>& exact_trop, const std::vector<int>& top5_idx,
                                 const std::vector<std::tuple<int64_t, int64_t, int64_t>>& exact_top5_q,
                                 const std::string& name, double p_unif, double top_w_frac, int n_seeds) {
    double sum_ms = 0, sum_tre = 0, sum_gm = 0, sum_tgg = 0, sum_th = 0, sum_tmg = 0, sum_q50 = 0, sum_q90 = 0, sum_q99 = 0;
    __int128 exact_tot = 0;
    TropVal exact_gt;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        exact_tot += exact_c4[gi];
        exact_gt = tv_max(exact_gt, exact_trop[gi]);
    }
    const int64_t inv_p = std::llround(1.0 / p_unif);
    ScratchArena ar;

    for (int seed = 0; seed < n_seeds; ++seed) {
        std::mt19937 rng(20261125u + 9973u * (uint32_t)seed + (uint32_t)(p_unif * 1000) + (uint32_t)(top_w_frac * 10000));
        std::uniform_real_distribution<double> U01(0.0, 1.0);
        std::vector<std::array<std::vector<Iv>, 4>> S_ht(groups.size()), S_val(groups.size());
        double t0 = wall_ms();
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            for (int r = 0; r < 4; ++r) {
                const auto& src = groups[gi].r4[r];
                if (src.empty()) continue;
                if (top_w_frac <= 0.0) {
                    for (const auto& x : src) {
                        if (U01(rng) < p_unif) {
                            S_val[gi][r].push_back(x);
                            S_ht[gi][r].push_back({x.s, x.e, x.id, inv_p});
                        }
                    }
                } else {
                    int n = (int)src.size(), k_top = std::max(1, (int)std::ceil(top_w_frac * n));
                    std::vector<int> ord(n);
                    std::iota(ord.begin(), ord.end(), 0);
                    if (k_top < n) {
                        std::nth_element(ord.begin(), ord.begin() + k_top, ord.end(), [&](int a, int b) {
                            return src[a].w != src[b].w ? src[a].w > src[b].w : src[a].id < src[b].id;
                        });
                    }
                    for (int idx_i = 0; idx_i < n; ++idx_i) {
                        const auto& x = src[ord[idx_i]];
                        if (idx_i < k_top) {
                            S_val[gi][r].push_back(x);
                            S_ht[gi][r].push_back({x.s, x.e, x.id, 1});
                        } else if (U01(rng) < p_unif) {
                            S_val[gi][r].push_back(x);
                            S_ht[gi][r].push_back({x.s, x.e, x.id, inv_p});
                        }
                    }
                }
            }
        }
        double est_tot = 0, grp_re = 0;
        int grp_n = 0, th = 0, tv = 0;
        double tg = 0;
        TropVal bg;
        std::array<std::vector<IvClass>, 4> cls;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (S_val[gi][0].empty() || S_val[gi][1].empty() || S_val[gi][2].empty() || S_val[gi][3].empty()) {
                if (exact_c4[gi] > 0) {
                    grp_re += 1.0; grp_n++; tv++;
                    if (exact_trop[gi].ok && exact_trop[gi].val > 0) tg += 1.0;
                }
                continue;
            }
            __int128 ht_est = c4_wcount_exact(S_ht[gi][0], S_ht[gi][1], S_ht[gi][2], S_ht[gi][3]);
            est_tot += (double)ht_est;
            if (exact_c4[gi] > 0) {
                grp_re += std::fabs((double)ht_est - (double)exact_c4[gi]) / (double)exact_c4[gi];
                grp_n++;
            }
            for (int r = 0; r < 4; ++r) consolidate_by_s_into(Span<const Iv>(S_val[gi][r]), cls[r], ar, false);
            std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
            auto res = c4_pure_island_v3(sp, ar);
            if (exact_c4[gi] > 0) {
                bg = tv_max(bg, res.trop);
                tv++;
                if (res.trop == exact_trop[gi]) th++;
                if (exact_trop[gi].ok && exact_trop[gi].val > 0) {
                    double got = res.trop.ok ? (double)res.trop.val : 0.0;
                    tg += std::max(0.0, (double)exact_trop[gi].val - got) / (double)exact_trop[gi].val;
                }
            }
        }
        sum_ms += (wall_ms() - t0);
        if (exact_tot > 0) sum_tre += 100.0 * std::fabs(est_tot - (double)exact_tot) / (double)exact_tot;
        if (grp_n > 0) sum_gm += 100.0 * grp_re / grp_n;
        if (exact_gt.ok && exact_gt.val > 0) {
            int64_t got = bg.ok ? bg.val : 0;
            sum_tgg += 100.0 * (double)(exact_gt.val - got) / (double)exact_gt.val;
        }
        if (tv > 0) { sum_th += 100.0 * th / tv; sum_tmg += 100.0 * tg / tv; }

        double e50 = 0, e90 = 0, e99 = 0;
        int qn = 0;
        for (size_t k = 0; k < top5_idx.size(); ++k) {
            int gi = top5_idx[k];
            auto [xq50, xq90, xq99] = exact_top5_q[k];
            if (xq50 <= 0) continue;
            std::array<std::vector<Iv>, 4> Su;
            for (int r = 0; r < 4; ++r) for (const auto& x : S_val[gi][r]) Su[r].push_back({x.s, x.e, x.id, 1});
            __int128 sc = c4_count_fast_v3(Su, ar);
            int64_t sq50 = sc > 0 ? c4_bottleneck_quantile_exact(Su, 50, sc, groups[gi].max_dur, true) : 0;
            int64_t sq90 = sc > 0 ? c4_bottleneck_quantile_exact(Su, 90, sc, groups[gi].max_dur, true) : 0;
            int64_t sq99 = sc > 0 ? c4_bottleneck_quantile_exact(Su, 99, sc, groups[gi].max_dur, true) : 0;
            e50 += std::fabs((double)sq50 - (double)xq50) / (double)xq50;
            e90 += std::fabs((double)sq90 - (double)xq90) / (double)xq90;
            e99 += std::fabs((double)sq99 - (double)xq99) / (double)xq99;
            qn++;
        }
        if (qn > 0) { sum_q50 += 100.0 * e50 / qn; sum_q90 += 100.0 * e90 / qn; sum_q99 += 100.0 * e99 / qn; }
    }
    return {name, sum_ms / n_seeds, sum_tre / n_seeds, sum_gm / n_seeds, sum_tgg / n_seeds,
            sum_th / n_seeds, sum_tmg / n_seeds, sum_q50 / n_seeds, sum_q90 / n_seeds, sum_q99 / n_seeds};
}

static inline double med_vec(std::vector<double>& v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

static std::string basename_only(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    size_t sl = p.find_last_of('/');
    return (sl == std::string::npos) ? p : p.substr(sl + 1);
}

static std::string basename_noext(const std::string& path) {
    std::string fn = basename_only(path);
    size_t dot = fn.find_last_of('.');
    return (dot == std::string::npos) ? fn : fn.substr(0, dot);
}

static std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
            out += buf;
        } else {
            out.push_back((char)c);
        }
    }
    return out;
}

static std::string sanitize_arg_for_json(const std::string& arg) {
    size_t eq = arg.find('=');
    if (eq != std::string::npos && eq > 0 && eq + 1 < arg.size()) {
        std::string lhs = arg.substr(0, eq);
        std::string rhs = arg.substr(eq + 1);
        if (rhs.find('/') != std::string::npos) rhs = basename_only(rhs);
        if (lhs.find('/') != std::string::npos) lhs = basename_only(lhs);
        return lhs + "=" + rhs;
    }
    if (arg.find('/') != std::string::npos) return basename_only(arg);
    return arg;
}

static void write_json_argv(std::ostream& os, int argc, char** argv) {
    os << "[";
    for (int i = 0; i < argc; ++i) {
        if (i > 0) os << ", ";
        os << "\"" << json_escape(sanitize_arg_for_json(argv[i] ? std::string(argv[i]) : std::string())) << "\"";
    }
    os << "]";
}

static bool file_exists_readable(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return f.good();
}

static std::pair<std::string, std::string> resolve_src_shas(const std::string& src_dir_opt) {
    std::vector<std::string> dirs;
    if (!src_dir_opt.empty()) dirs.push_back(src_dir_opt);
    dirs.push_back("src");
    dirs.push_back(".");
    dirs.push_back("../src");
    dirs.push_back("pilots/CyclicFAQ-v3/src");

    std::string eng_sha, bench_sha;
    for (const auto& d : dirs) {
        if (eng_sha.empty()) {
            std::string p = (d == ".") ? "engine_v3.hpp" : (d + "/engine_v3.hpp");
            if (file_exists_readable(p)) eng_sha = sha256_file_hex(p);
        }
        if (bench_sha.empty()) {
            std::string p = (d == ".") ? "bench_v3.cpp" : (d + "/bench_v3.cpp");
            if (file_exists_readable(p)) bench_sha = sha256_file_hex(p);
        }
        if (!eng_sha.empty() && !bench_sha.empty()) break;
    }
#ifdef ENGINE_V3_HPP_SHA256
    if (eng_sha.empty()) eng_sha = ENGINE_V3_HPP_SHA256;
#endif
#ifdef BENCH_V3_CPP_SHA256
    if (bench_sha.empty()) bench_sha = BENCH_V3_CPP_SHA256;
#endif
    if (eng_sha.empty()) eng_sha = "unknown";
    if (bench_sha.empty()) bench_sha = "unknown";
    return {eng_sha, bench_sha};
}

static int cmd_check(int argc, char** argv) {
    CostModelParams cmp;
    std::string path;
    if (argc == 3) {
        path = argv[2];
    } else if (argc == 7) {
        cmp.n_min = std::stoi(argv[2]);
        cmp.c_wedge = std::stod(argv[3]);
        cmp.c_opp = std::stod(argv[4]);
        cmp.c_pure = std::stod(argv[5]);
        path = argv[6];
    } else {
        die("Usage: bench_v3 check [<n_min> <c_wedge> <c_opp> <c_pure>] <gbin_path>");
    }
    std::string gsha = sha256_file_hex(path);
    int total_rows = 0;
    auto groups = load_gbin(path, total_rows);
    auto b_pure = solve_c4_batch(groups, true, 1, cmp);
    auto b_hyb1 = solve_c4_batch(groups, false, 1, cmp);
    auto b_hyb8 = solve_c4_batch(groups, false, 8, cmp);
    if (b_hyb1.total_c4 != b_pure.total_c4 || b_hyb1.c4_hash != b_pure.c4_hash || b_hyb1.trop_hash != b_pure.trop_hash ||
        b_hyb8.total_c4 != b_pure.total_c4 || b_hyb8.c4_hash != b_pure.c4_hash || b_hyb8.trop_hash != b_pure.trop_hash) {
        die("check: Pure vs Hybrid 1T/8T parity mismatch on " + path);
    }
    std::cout << "{\"total_rows\": " << total_rows
              << ", \"num_groups\": " << groups.size()
              << ", \"active_c4_groups\": " << b_pure.active_c4_groups
              << ", \"total_c4\": \"" << to_str_i128(b_pure.total_c4) << "\""
              << ", \"global_trop\": " << (b_pure.global_trop.ok ? b_pure.global_trop.val : 0)
              << ", \"c4_hash\": \"" << b_pure.c4_hash << "\""
              << ", \"trop_hash\": \"" << b_pure.trop_hash << "\""
              << ", \"gbin_sha256\": \"" << gsha << "\"}\n";
    return 0;
}

static int cmd_rss_probe(int argc, char** argv) {
    if (argc != 9) die("Usage: bench_v3 rss_probe <engine_kind> <threads> <n_min> <c_w> <c_o> <c_p> <gbin_path>");
    int ek = std::stoi(argv[2]);
    int nt = std::stoi(argv[3]);
    CostModelParams cmp{std::stoi(argv[4]), std::stod(argv[5]), std::stod(argv[6]), std::stod(argv[7])};
    std::string path = argv[8];
    int total_rows = 0;
    auto groups = load_gbin(path, total_rows);
    double load_mb = process_max_rss_mb();
    std::vector<__int128> oc;
    std::vector<TropVal> ot;
    bool to = false;
    if (nt <= 1) {
        run_engine_1t(groups, ek, cmp, 60.0, oc, ot, to);
    } else if (ek == ENG_PURE_V3 || ek == ENG_HYBRID_V3) {
        run_mt_wall(groups, ek == ENG_PURE_V3, cmp, nt, oc, ot);
    } else {
        run_baseline_mt_wall(groups, ek, nt, 60.0, oc, ot, to);
    }
    double peak_mb = process_max_rss_mb();
    std::cout << "RSS_PROBE " << std::fixed << std::setprecision(4) << peak_mb << " " << load_mb << "\n";
    return 0;
}

static int cmd_calibrate(int argc, char** argv) {
    std::string src_dir_opt;
    std::string split_opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--src-dir" && i + 1 < argc) src_dir_opt = argv[++i];
        else if (arg == "--split" && i + 1 < argc) split_opt = argv[++i];
        else pos.push_back(arg);
    }
    if (pos.size() < 2) die("Usage: bench_v3 calibrate [--src-dir <dir>] [--split <name>] <out_json> <gbin1> [gbin2 ...]");
    std::string out_json = pos[0];
    std::vector<std::string> paths(pos.begin() + 1, pos.end());
    if (split_opt.empty()) {
        split_opt = (paths[0].find("data_dev") != std::string::npos) ? "dev" : "custom";
    }
    auto [eng_sha, bench_sha] = resolve_src_shas(src_dir_opt);

    // DEV-ONLY two-stage non-clipping 4-parameter calibration grid (n_min, c_wedge, c_opp, c_pure)
    struct WD {
        std::string wid;
        std::string file;
        std::string gbin_sha;
        int total_rows = 0;
        size_t num_groups = 0;
        std::vector<GroupData> groups;
        double best_base_ms = 0.0;
        double pure_1t_ms = 0.0;
        double ref_target_ms = 0.0;
    };
    std::vector<WD> wds;
    CostModelParams dummy_cmp;
    for (const auto& p : paths) {
        std::string wid = basename_noext(p);
        std::string file = basename_only(p);
        std::string gsha = sha256_file_hex(p);
        int N = 0;
        auto groups = load_gbin(p, N);
        size_t ng = groups.size();
        double best_b = 1e18;
        int ecap_excluded = 0;
        for (int ek : {ENG_LEAN_WEDGE_RAW, ENG_LEAN_WEDGE_GS, ENG_FS_WEDGE_RAW, ENG_FS_WEDGE_GS,
                       ENG_OPP_PAIR_RAW, ENG_OPP_PAIR_GS, ENG_OPP_RANK_RAW, ENG_OPP_RANK_GS,
                       ENG_SWEEP_CSR_RAW, ENG_SWEEP_CSR_GS}) {
            std::vector<__int128> oc; std::vector<TropVal> ot;
            bool to = false, ecap = false;
            std::vector<double> rv;
            for (int r = 0; r < 3; ++r) {
                auto s = run_engine_1t(groups, ek, dummy_cmp, 5.0, oc, ot, to, false, &ecap);
                if (ecap) break;
                rv.push_back(to ? 5000.0 : s.wall_ms);
                if (to || s.wall_ms > 800.0) break;
            }
            // Exclude incomplete edge_cap_abort arms from best_base_ms (never treat aborted partial ms as completed!)
            if (ecap) {
                ecap_excluded++;
                continue;
            }
            if (!rv.empty()) best_b = std::min(best_b, med_vec(rv));
        }
        if (best_b >= 1e17) best_b = 5000.0;
        double pure_b = 0.0;
        {
            std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
            std::vector<double> rp;
            for (int r = 0; r < 3; ++r) {
                auto s = run_engine_1t(groups, ENG_PURE_V3, dummy_cmp, 3600.0, oc, ot, to);
                rp.push_back(s.wall_ms);
                if (s.wall_ms > 800.0) break;
            }
            pure_b = med_vec(rp);
        }
        double ref_t = std::min(best_b, pure_b);
        std::cout << "  [CAL BASE] " << wid << " (N=" << N << ") best_completed_ms=" << std::fixed << std::setprecision(3)
                  << best_b << " pure_1t_ms=" << pure_b << " ref_target_ms=" << ref_t
                  << " ecap_excluded=" << ecap_excluded << "\n";
        wds.push_back({wid, file, gsha, N, ng, std::move(groups), best_b, pure_b, ref_t});
    }

    std::ofstream jf(out_json);
    if (!jf) die("Cannot write " + out_json);
    jf << "{\n"
       << "  \"mode\": \"calibrate\",\n"
       << "  \"split\": \"" << json_escape(split_opt) << "\",\n"
       << "  \"command_argv\": ";
    write_json_argv(jf, argc, argv);
    jf << ",\n"
       << "  \"engine_v3_hpp_sha256\": \"" << eng_sha << "\",\n"
       << "  \"bench_v3_cpp_sha256\": \"" << bench_sha << "\",\n"
       << "  \"base_timeout_ms\": 5000.0,\n"
       << "  \"detected_llc_bytes\": " << detect_llc_bytes() << ",\n"
       << "  \"hw_concurrency\": " << std::thread::hardware_concurrency() << ",\n"
       << "  \"workloads_meta\": [\n";
    for (size_t i = 0; i < wds.size(); ++i) {
        if (i > 0) jf << ",\n";
        jf << "    {\"wid\": \"" << json_escape(wds[i].wid)
           << "\", \"file\": \"" << json_escape(wds[i].file)
           << "\", \"gbin_sha256\": \"" << wds[i].gbin_sha
           << "\", \"total_rows\": " << wds[i].total_rows
           << ", \"num_groups\": " << wds[i].num_groups << "}";
    }
    jf << "\n  ],\n  \"dev_calibration_grid\": [\n";
    bool first = true;
    double best_score = -1e18;
    int32_t best_nm = 256;
    double best_cw = 1.00, best_co = 0.15, best_cp = 1.60;

    struct EvalRec {
        int32_t nm;
        double cw, co, cp;
        double min_ratio_base, min_ratio_ref, geomean_ref, score;
        int ge_095;
    };
    std::map<std::tuple<int32_t, int64_t, int64_t, int64_t>, EvalRec> seen;

    auto eval_cfg = [&](int32_t nm, double cw, double co, double cp, int reps) -> EvalRec {
        auto key = std::make_tuple(nm, std::llround(cw * 10000.0), std::llround(co * 10000.0), std::llround(cp * 10000.0));
        auto it = seen.find(key);
        if (it != seen.end() && reps <= 1) return it->second;

        CostModelParams cmp{nm, cw, co, cp};
        double min_ratio_base = 1e9, min_ratio_ref = 1e9, geomean_log = 0.0;
        int ge_095 = 0;
        for (const auto& w : wds) {
            std::vector<double> rh;
            std::vector<__int128> oc; std::vector<TropVal> ot; bool to = false;
            for (int r = 0; r < reps; ++r) {
                auto s = run_engine_1t(w.groups, ENG_HYBRID_V3, cmp, 3600.0, oc, ot, to);
                rh.push_back(s.wall_ms);
                if (s.wall_ms > 800.0) break;
            }
            double hyb_ms = std::max(med_vec(rh), 1e-6);
            double rb = w.best_base_ms / hyb_ms;
            double rr = w.ref_target_ms / hyb_ms;
            if (rb < min_ratio_base) min_ratio_base = rb;
            if (rr < min_ratio_ref) min_ratio_ref = rr;
            if (rb >= 0.95) ge_095++;
            geomean_log += std::log(std::max(rr, 1e-6));
        }
        double geomean_ref = std::exp(geomean_log / (double)wds.size());
        double score = (min_ratio_base >= 0.95 ? 100.0 : 0.0)
                     + (min_ratio_ref >= 0.90 ? 50.0 : 0.0)
                     + min_ratio_ref * 20.0 + geomean_ref * 5.0;
        EvalRec rec{nm, cw, co, cp, min_ratio_base, min_ratio_ref, geomean_ref, score, ge_095};
        seen[key] = rec;

        int stage = (reps <= 1 ? 1 : 2);
        std::cout << "  [CAL S" << stage << "] n_min=" << nm << " c_w=" << cw << " c_o=" << co << " c_p=" << cp
                  << " (reps=" << reps << ") -> min_base=" << std::fixed << std::setprecision(3) << min_ratio_base
                  << "x min_ref=" << min_ratio_ref << "x (>=0.95x: " << ge_095 << "/" << wds.size()
                  << "), geomean_ref=" << std::setprecision(2) << geomean_ref << "x score=" << std::setprecision(4) << score << "\n";
        if (!first) jf << ",\n";
        first = false;
        jf << "    {\"stage\": " << stage << ", \"reps\": " << reps
           << ", \"n_min\": " << nm << ", \"c_wedge\": " << cw << ", \"c_opp\": " << co << ", \"c_pure\": " << cp
           << ", \"min_speedup_ratio\": " << std::fixed << std::setprecision(4) << min_ratio_base
           << ", \"min_ref_ratio\": " << min_ratio_ref
           << ", \"ge_095_count\": " << ge_095 << ", \"total_workloads\": " << wds.size()
           << ", \"geomean_speedup_lb\": " << std::setprecision(4) << geomean_ref
           << ", \"score\": " << std::setprecision(4) << score << "}";
        return rec;
    };

    // Stage 1: Wide non-clipping coarse 4D grid covering physical v3.1 regime
    const std::vector<int32_t> nmins1 = {32, 64, 128, 256};
    const std::vector<double> cws1 = {0.25, 0.75, 2.00};
    const std::vector<double> cos1 = {0.02, 0.10, 0.40};
    const std::vector<double> cps1 = {2.50, 5.50, 10.00};
    EvalRec coarse_best{};
    coarse_best.score = -1e18;
    for (int32_t nm : nmins1) {
        for (double cw : cws1) {
            for (double co : cos1) {
                for (double cp : cps1) {
                    EvalRec r = eval_cfg(nm, cw, co, cp, 1);
                    if (r.score > coarse_best.score) coarse_best = r;
                }
            }
        }
    }

    // Stage 2: Fine interior refinement around coarse optimum (3 reps)
    std::vector<int32_t> nmins2 = {
        std::max<int32_t>(32, coarse_best.nm / 2), coarse_best.nm, std::min<int32_t>(1024, coarse_best.nm * 2)
    };
    std::vector<double> cws2 = {coarse_best.cw * 0.60, coarse_best.cw, coarse_best.cw * 1.50};
    std::vector<double> cos2 = {coarse_best.co * 0.50, coarse_best.co, coarse_best.co * 1.60};
    std::vector<double> cps2 = {std::max(1.20, coarse_best.cp * 0.75), coarse_best.cp, coarse_best.cp * 1.35};

    for (int32_t nm : nmins2) {
        for (double cw : cws2) {
            for (double co : cos2) {
                for (double cp : cps2) {
                    if (cw > cp) continue; // physical monotonicity: 1 linear wedge step <= 1 O(log n) Pure-v3 step
                    EvalRec r = eval_cfg(nm, cw, co, cp, 3);
                    if (r.score > best_score) {
                        best_score = r.score;
                        best_nm = r.nm;
                        best_cw = r.cw;
                        best_co = r.co;
                        best_cp = r.cp;
                    }
                }
            }
        }
    }
    jf << "\n  ],\n  \"selected_stage\": 2"
       << ",\n  \"selected_score\": " << std::fixed << std::setprecision(4) << best_score
       << ",\n  \"selected_n_min\": " << best_nm
       << ",\n  \"selected_c_wedge\": " << std::fixed << std::setprecision(4) << best_cw
       << ",\n  \"selected_c_opp\": " << best_co
       << ",\n  \"selected_c_pure\": " << best_cp << "\n}\n";
    std::cout << "\n[CAL SELECTED ON DEV] n_min=" << best_nm << ", c_wedge=" << best_cw
              << ", c_opp=" << best_co << ", c_pure=" << best_cp << "\n";
    return 0;
}

static int cmd_run(int argc, char** argv) {
    double BASE_TIMEOUT_SEC = 10.0;
    std::string src_dir_opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--timeout" && i + 1 < argc) {
            BASE_TIMEOUT_SEC = std::stod(argv[++i]);
        } else if (arg == "--src-dir" && i + 1 < argc) {
            src_dir_opt = argv[++i];
        } else {
            pos.push_back(arg);
        }
    }
    if (pos.size() < 6) die("Usage: bench_v3 run [--timeout <sec>] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> [gbin2 ...]");
    std::string self_exe = get_self_exe_path(argv[0]);
    CostModelParams cmp{std::stoi(pos[0]), std::stod(pos[1]), std::stod(pos[2]), std::stod(pos[3])};
    std::string out_json = pos[4];
    auto [eng_sha, bench_sha] = resolve_src_shas(src_dir_opt);
    std::ofstream jf(out_json);
    if (!jf) die("Cannot write " + out_json);

    const double BASE_TIMEOUT_MS = BASE_TIMEOUT_SEC * 1000.0;

    jf << "{\n  \"mode\": \"run\""
       << ",\n  \"command_argv\": ";
    write_json_argv(jf, argc, argv);
    jf << ",\n  \"engine_v3_hpp_sha256\": \"" << eng_sha << "\""
       << ",\n  \"bench_v3_cpp_sha256\": \"" << bench_sha << "\""
       << ",\n  \"n_min\": " << cmp.n_min
       << ",\n  \"c_wedge\": " << std::fixed << std::setprecision(4) << cmp.c_wedge
       << ",\n  \"c_opp\": " << cmp.c_opp
       << ",\n  \"c_pure\": " << cmp.c_pure
       << ",\n  \"base_timeout_ms\": " << std::setprecision(1) << BASE_TIMEOUT_MS
       << ",\n  \"detected_llc_bytes\": " << detect_llc_bytes()
       << ",\n  \"hw_concurrency\": " << std::thread::hardware_concurrency()
       << ",\n  \"workloads\": {\n";

    struct BaseSpec { int ek; const char* key; };
    const BaseSpec bases[10] = {
        {ENG_LEAN_WEDGE_RAW, "lean_wedge_raw"},
        {ENG_LEAN_WEDGE_GS,  "lean_wedge_gs"},
        {ENG_FS_WEDGE_RAW,   "fs_wedge_raw"},
        {ENG_FS_WEDGE_GS,    "fs_wedge_gs"},
        {ENG_OPP_PAIR_RAW,   "opp_pair_raw"},
        {ENG_OPP_PAIR_GS,    "opp_pair_gs"},
        {ENG_OPP_RANK_RAW,   "opp_rank_raw"},
        {ENG_OPP_RANK_GS,    "opp_rank_gs"},
        {ENG_SWEEP_CSR_RAW,  "sweep_csr_raw"},
        {ENG_SWEEP_CSR_GS,   "sweep_csr_gs"},
    };

    for (size_t ai = 5; ai < pos.size(); ++ai) {
        std::string path = pos[ai];
        std::string wid = basename_noext(path);
        std::string gbin_sha = sha256_file_hex(path);
        int total_rows = 0;
        auto groups = load_gbin(path, total_rows);
        auto [avg_deg01, n_distinct_se] = measure_deg01_and_ndist(groups);

        // 1. CyclicFAQ-Pure-v3 (1T)
        std::vector<__int128> c4_ref;
        std::vector<TropVal> trop_ref;
        bool dummy_to = false;
        std::vector<double> r_pure_w;
        HybridRunStats st_pure;
        for (int rep = 0; rep < 3; ++rep) {
            st_pure = run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, c4_ref, trop_ref, dummy_to);
            r_pure_w.push_back(st_pure.wall_ms);
            if (st_pure.wall_ms > 1500.0) break;
        }
        double pure_wall_ms = med_vec(r_pure_w);

        // 2. CyclicFAQ-Hybrid-v3 (1T)
        std::vector<__int128> c4_hyb;
        std::vector<TropVal> trop_hyb;
        std::vector<double> r_hyb_w, r_hyb_s;
        HybridRunStats st_hyb;
        for (int rep = 0; rep < 3; ++rep) {
            st_hyb = run_engine_1t(groups, ENG_HYBRID_V3, cmp, 3600.0, c4_hyb, trop_hyb, dummy_to);
            r_hyb_w.push_back(st_hyb.wall_ms);
            r_hyb_s.push_back(st_hyb.sched_ms);
            if (st_hyb.wall_ms > 1500.0) break;
        }
        double hyb_wall_ms = med_vec(r_hyb_w), hyb_sched_ms = med_vec(r_hyb_s);
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (c4_hyb[gi] != c4_ref[gi] || trop_hyb[gi] != trop_ref[gi]) die("Hybrid != Pure on " + wid);
        }

        // 3. All 10 Competitive Baseline Variants (Raw & +Gap-Split, including Sweep+CSR)
        struct BaseRes {
            double wall_ms = 0.0;
            double raw_ms = 0.0;
            double eff_ms = 0.0;
            bool timed_out = false;
            bool edge_cap_abort = false;
            double aux_mb = 0.0;
        };
        BaseRes bres[10];
        for (int bi = 0; bi < 10; ++bi) {
            std::vector<__int128> cb;
            std::vector<TropVal> tb;
            bool bto = false;
            bool becap = false;
            std::vector<double> bw;
            HybridRunStats bst;
            for (int rep = 0; rep < 3; ++rep) {
                bst = run_engine_1t(groups, bases[bi].ek, cmp, BASE_TIMEOUT_SEC, cb, tb, bto, false, &becap);
                bw.push_back(bst.wall_ms);
                if (!bto && !becap) {
                    for (size_t gi = 0; gi < groups.size(); ++gi) {
                        if (cb[gi] != c4_ref[gi] || tb[gi] != trop_ref[gi]) {
                            die(std::string(bases[bi].key) + " != Pure on " + wid);
                        }
                    }
                }
                if (bto || becap || bst.wall_ms > 1500.0) break;
            }
            bres[bi].raw_ms = med_vec(bw);
            bres[bi].wall_ms = bres[bi].raw_ms;
            bres[bi].timed_out = bto;
            bres[bi].edge_cap_abort = becap;
            bres[bi].eff_ms = bto ? BASE_TIMEOUT_MS
                                  : (becap ? std::max(BASE_TIMEOUT_MS, bres[bi].raw_ms) : bres[bi].raw_ms);
            bres[bi].aux_mb = (double)bst.peak_aux_bytes / (1024.0 * 1024.0);
        }

        // Exclude incomplete edge_cap_abort arms from aggregate best-of-completed denominators!
        double best_raw_ms = 1e18, best_gs_ms = 1e18, best_raw8_ms = 1e18, best_gs8_ms = 1e18;
        for (int bi = 0; bi < 10; ++bi) {
            if (bres[bi].edge_cap_abort) continue;
            if ((bi & 1) == 0) {
                best_raw_ms = std::min(best_raw_ms, bres[bi].eff_ms);
                if (bi < 8) best_raw8_ms = std::min(best_raw8_ms, bres[bi].eff_ms);
            } else {
                best_gs_ms = std::min(best_gs_ms, bres[bi].eff_ms);
                if (bi < 8) best_gs8_ms = std::min(best_gs8_ms, bres[bi].eff_ms);
            }
        }
        if (best_raw_ms >= 1e17) best_raw_ms = BASE_TIMEOUT_MS;
        if (best_gs_ms >= 1e17) best_gs_ms = BASE_TIMEOUT_MS;
        if (best_raw8_ms >= 1e17) best_raw8_ms = BASE_TIMEOUT_MS;
        if (best_gs8_ms >= 1e17) best_gs8_ms = BASE_TIMEOUT_MS;
        double best_all8_ms = std::min(best_raw8_ms, best_gs8_ms);
        double best_all10_ms = std::min(best_raw_ms, best_gs_ms);

        // 4. Totals, Non-Helly %, Hashes, Witness
        __int128 total_c4 = 0, total_k4 = 0;
        TropVal global_trop;
        int best_trop_gi = -1;
        uint64_t c4_hash = 1469598103934665603ULL, trop_hash = 1469598103934665603ULL;
        int active_c4_groups = 0;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            total_c4 = checked_add_i128(total_c4, c4_ref[gi]);
            total_k4 = checked_add_i128(total_k4, k4_helly_exact(groups[gi].r4));
            if (c4_ref[gi] > 0) {
                active_c4_groups++;
                if (!trop_ref[gi].ok) die("c4>0 but trop not ok");
                if (!global_trop.ok || trop_ref[gi].val > global_trop.val) {
                    global_trop = trop_ref[gi];
                    best_trop_gi = (int)gi;
                }
                uint64_t lo = (uint64_t)c4_ref[gi], hi = (uint64_t)(c4_ref[gi] >> 64);
                c4_hash ^= (uint64_t)groups[gi].grp_id; c4_hash *= 1099511628211ULL;
                c4_hash ^= lo; c4_hash *= 1099511628211ULL;
                c4_hash ^= hi; c4_hash *= 1099511628211ULL;
                trop_hash ^= (uint64_t)groups[gi].grp_id; trop_hash *= 1099511628211ULL;
                trop_hash ^= (uint64_t)trop_ref[gi].val; trop_hash *= 1099511628211ULL;
            }
        }
        double non_helly_pct = total_c4 > 0 ? 100.0 * (double)(total_c4 - total_k4) / (double)total_c4 : 0.0;

        Witness wit;
        double witness_ms = 0.0;
        if (best_trop_gi >= 0) {
            double wt0 = wall_ms();
            wit = extract_trop_witness(groups[best_trop_gi].grp_id, groups[best_trop_gi].r4);
            witness_ms = wall_ms() - wt0;
            if (wit.val != global_trop) die("Witness val mismatch on " + wid);
        }

        // 5. MT Wall-Clock Scaling (1T / 2T / 4T / 8T / 16T) for Hybrid, Pure, and Parallel Baselines!
        double mt_hyb[5] = {hyb_wall_ms, 0, 0, 0, 0};
        double mt_pure[5] = {pure_wall_ms, 0, 0, 0, 0};
        const int tlist[5] = {1, 2, 4, 8, 16};
        for (int ti = 1; ti < 5; ++ti) {
            std::vector<double> vh, vp;
            for (int rep = 0; rep < 3; ++rep) {
                std::vector<__int128> mc; std::vector<TropVal> mt;
                double wms = run_mt_wall(groups, false, cmp, tlist[ti], mc, mt);
                for (size_t gi = 0; gi < groups.size(); ++gi) {
                    if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("MT Hybrid parity mismatch on " + wid);
                }
                vh.push_back(wms);
                if (wms > 1500.0) break;
            }
            mt_hyb[ti] = med_vec(vh);

            for (int rep = 0; rep < 3; ++rep) {
                std::vector<__int128> mc; std::vector<TropVal> mt;
                double wms = run_mt_wall(groups, true, cmp, tlist[ti], mc, mt);
                for (size_t gi = 0; gi < groups.size(); ++gi) {
                    if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("MT Pure parity mismatch on " + wid);
                }
                vp.push_back(wms);
                if (wms > 1500.0) break;
            }
            mt_pure[ti] = med_vec(vp);
        }

        const int mt_base_eks[3] = {ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_GS};
        const int mt_base_bi[3]  = {3, 7, 9};
        const char* mt_base_keys[3] = {"mt_fs_wedge_gs_wall_ms", "mt_opp_rank_gs_wall_ms", "mt_sweep_csr_gs_wall_ms"};
        double mt_base_wall[3][5];
        double mt_base_raw[3][5];
        bool mt_base_to[3][5];
        bool mt_base_ecap[3][5];
        for (int mbi = 0; mbi < 3; ++mbi) {
            const auto& br0 = bres[mt_base_bi[mbi]];
            mt_base_raw[mbi][0] = br0.raw_ms;
            mt_base_to[mbi][0] = br0.timed_out;
            mt_base_ecap[mbi][0] = br0.edge_cap_abort;
            mt_base_wall[mbi][0] = br0.timed_out ? BASE_TIMEOUT_MS : br0.raw_ms;
            for (int ti = 1; ti < 5; ++ti) {
                std::vector<double> vb_raw;
                bool bto = false;
                bool becap = false;
                for (int rep = 0; rep < 3; ++rep) {
                    std::vector<__int128> mc; std::vector<TropVal> mt;
                    double wms = run_baseline_mt_wall(groups, mt_base_eks[mbi], tlist[ti], BASE_TIMEOUT_SEC, mc, mt, bto, &becap);
                    if (!bto && !becap) {
                        for (size_t gi = 0; gi < groups.size(); ++gi) {
                            if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("MT Baseline parity mismatch on " + wid);
                        }
                    }
                    vb_raw.push_back(wms);
                    if (bto || becap || wms > 1500.0) break;
                }
                double raw_m = med_vec(vb_raw);
                mt_base_raw[mbi][ti] = raw_m;
                mt_base_to[mbi][ti] = bto;
                mt_base_ecap[mbi][ti] = becap;
                mt_base_wall[mbi][ti] = bto ? BASE_TIMEOUT_MS : raw_m;
            }
        }

        // Isolated per-workload subprocess RSS probes (eliminating cumulative ru_maxrss carry-over)
        double iso_load_mb = 0.0;
        double iso_pure_1t = 0.0, iso_pure_8t = 0.0, iso_hyb_1t = 0.0, iso_hyb_8t = 0.0;
        double l1 = 0, l2 = 0, l3 = 0, l4 = 0;
        probe_isolated_rss(self_exe, ENG_PURE_V3, 1, cmp, path, iso_pure_1t, l1);
        probe_isolated_rss(self_exe, ENG_PURE_V3, 8, cmp, path, iso_pure_8t, l2);
        probe_isolated_rss(self_exe, ENG_HYBRID_V3, 1, cmp, path, iso_hyb_1t, l3);
        probe_isolated_rss(self_exe, ENG_HYBRID_V3, 8, cmp, path, iso_hyb_8t, l4);
        iso_load_mb = l1 > 0.0 ? l1 : l2;
        double iso_peak_mb = std::max({iso_pure_1t, iso_pure_8t, iso_hyb_1t, iso_hyb_8t});
        if (iso_peak_mb <= 0.0) iso_peak_mb = process_max_rss_mb();

        // 6. Extended Multi-Pattern Benchmarks (Counting + Subtraction-Free Tropical (max,+))
        __int128 tot_dia = 0, tot_w4 = 0, tot_k23 = 0, tot_k23e = 0, tot_k5p3 = 0, tot_k33 = 0, tot_clus6 = 0;
        __int128 tot_o1 = 0, tot_o2 = 0, tot_o3 = 0, tot_o4 = 0, tot_o5 = 0;
        double dia_ms = 0, w4_ms = 0, k23_ms = 0, k23e_ms = 0, k5p3_ms = 0, k33_ms = -1.0, clus6_ms = -1.0;
        double o1_ms = -1.0, o2_ms = -1.0, o3_ms = -1.0, o4_ms = -1.0, o5_ms = -1.0;
        TropVal tdia_val, tk23_val, to1_val, to4_val;
        double tdia_ms = 0.0, tk23_ms = 0.0, to1_ms = -1.0, to4_ms = -1.0;
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tot_dia = checked_add_i128(tot_dia, diamond_counting_ring(g.r4));
            dia_ms = wall_ms() - t0;
        }
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tdia_val = tv_max(tdia_val, diamond_trop_exact(g.r4));
            tdia_ms = wall_ms() - t0;
        }
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tot_w4 = checked_add_i128(tot_w4, w4_counting_ring(g.r5));
            w4_ms = wall_ms() - t0;
        }
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tot_k23 = checked_add_i128(tot_k23, k23_counting_ring(g.r5));
            k23_ms = wall_ms() - t0;
        }
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tk23_val = tv_max(tk23_val, k23_trop_exact(g.r5));
            tk23_ms = wall_ms() - t0;
        }
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tot_k23e = checked_add_i128(tot_k23e, clique_cograph5_counting_ring(g.r5, false));
            k23e_ms = wall_ms() - t0;
        }
        {
            double t0 = wall_ms();
            for (const auto& g : groups) tot_k5p3 = checked_add_i128(tot_k5p3, clique_cograph5_counting_ring(g.r5, true));
            k5p3_ms = wall_ms() - t0;
        }
        if (wid.rfind("BORG-", 0) == 0 || wid.rfind("ENCODE-", 0) == 0 || wid == "TLC-W4_1d_peak_citywide"
            || wid == "BTS-W1_1d_by_carrier" || wid == "TLC-W7_1d_citywide" || wid == "BTS-W6_1mo_delayed15_citywide") {
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_k33 = checked_add_i128(tot_k33, k33_counting_ring(g.r6));
                k33_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_clus6 = checked_add_i128(tot_clus6, cluster6_counting_ring(g.r6));
                clus6_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_o1 = checked_add_i128(tot_o1, k33_minus_e_family_counting_ring(g.r6, false, false));
                o1_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) to1_val = tv_max(to1_val, open1_k33e_trop_exact(g.r6));
                to1_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_o2 = checked_add_i128(tot_o2, k33_minus_e_family_counting_ring(g.r6, true, false));
                o2_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_o3 = checked_add_i128(tot_o3, k33_minus_e_family_counting_ring(g.r6, true, true));
                o3_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_o4 = checked_add_i128(tot_o4, p3_k1_join_counting_ring(g.r6, false));
                o4_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) to4_val = tv_max(to4_val, open4_p3k1_trop_exact(g.r6));
                to4_ms = wall_ms() - t0;
            }
            {
                double t0 = wall_ms();
                for (const auto& g : groups) tot_o5 = checked_add_i128(tot_o5, p3_k1_join_counting_ring(g.r6, true));
                o5_ms = wall_ms() - t0;
            }
        }

        // 7. Exact Upper Empirical Quantiles (v3 fast vs v2 baseline latency comparison; full 64-bit)
        std::vector<int> ord(groups.size());
        std::iota(ord.begin(), ord.end(), 0);
        std::sort(ord.begin(), ord.end(), [&](int a, int b) { return c4_ref[a] > c4_ref[b]; });
        std::vector<int> top5;
        for (int idx : ord) if (c4_ref[idx] > 0 && top5.size() < 5) top5.push_back(idx);

        std::vector<std::tuple<int64_t, int64_t, int64_t>> top5_q;
        double quant_v3_ms = 0.0, quant_v2_ms = -1.0;
        {
            double q0 = wall_ms();
            for (int gi : top5) {
                int64_t q50 = c4_bottleneck_quantile_exact(groups[gi].r4, 50, c4_ref[gi], groups[gi].max_dur, true, 1);
                int64_t q90 = c4_bottleneck_quantile_exact(groups[gi].r4, 90, c4_ref[gi], groups[gi].max_dur, true, q50);
                int64_t q99 = c4_bottleneck_quantile_exact(groups[gi].r4, 99, c4_ref[gi], groups[gi].max_dur, true, q90);
                top5_q.push_back({q50, q90, q99});
            }
            quant_v3_ms = wall_ms() - q0;
        }
        // Also time baseline quantile on non-2M workloads to report exact v3 quantile speedup!
        if (total_rows <= 300000) {
            double q0 = wall_ms();
            for (size_t k = 0; k < top5.size(); ++k) {
                int gi = top5[k];
                int64_t q50 = c4_bottleneck_quantile_exact(groups[gi].r4, 50, c4_ref[gi], groups[gi].max_dur, false, 1);
                int64_t q90 = c4_bottleneck_quantile_exact(groups[gi].r4, 90, c4_ref[gi], groups[gi].max_dur, false, q50);
                int64_t q99 = c4_bottleneck_quantile_exact(groups[gi].r4, 99, c4_ref[gi], groups[gi].max_dur, false, q90);
                if (std::make_tuple(q50, q90, q99) != top5_q[k]) die("Quantile v3 != v2 on " + wid);
            }
            quant_v2_ms = wall_ms() - q0;
        }

        // 8. Sampling comparison on Borg, Citywide, and ENCODE
        std::vector<SampleRes> samples;
        if (wid.rfind("BORG-", 0) == 0 || wid.rfind("ENCODE-", 0) == 0
            || wid == "TLC-W4_1d_peak_citywide" || wid == "BTS-W1_1d_by_carrier") {
            samples.push_back(run_sampling_ht(groups, c4_ref, trop_ref, top5, top5_q, "Uniform_10pct", 0.10, 0.0, 5));
            samples.push_back(run_sampling_ht(groups, c4_ref, trop_ref, top5, top5_q, "Uniform_20pct", 0.20, 0.0, 5));
            samples.push_back(run_sampling_ht(groups, c4_ref, trop_ref, top5, top5_q, "Stratified_HT_Top5w_5u", 0.05, 0.05, 5));
        }

        double sched_pct = 100.0 * hyb_sched_ms / std::max(hyb_wall_ms, 1e-6);
        std::cout << "\n=== " << wid << " (N=" << total_rows << ", N_dist=" << n_distinct_se
                  << ", grps=" << groups.size() << ", act4=" << active_c4_groups
                  << ", nonHelly=" << std::fixed << std::setprecision(1) << non_helly_pct << "%) ===\n";
        std::cout << "  Pure-v3: 1T=" << std::setprecision(2) << pure_wall_ms << "ms 8T=" << mt_pure[3]
                  << "ms 16T=" << mt_pure[4] << "ms (" << pure_wall_ms / std::max(mt_pure[4], 1e-6) << "x) | Mem="
                  << (double)st_pure.peak_aux_bytes / (1024.0 * 1024.0) << "MB\n";
        std::cout << "  Hyb-v3:  1T=" << hyb_wall_ms << "ms 2T=" << mt_hyb[1] << "ms 4T=" << mt_hyb[2]
                  << "ms 8T=" << mt_hyb[3] << "ms 16T=" << mt_hyb[4] << "ms (" << hyb_wall_ms / std::max(mt_hyb[4], 1e-6)
                  << "x) | W/O/C=" << st_hyb.n_wedge << "/" << st_hyb.n_opp << "/" << st_hyb.n_cyclic << "\n";
        std::cout << "  Baselines(ms): LW=" << (bres[0].timed_out ? ">" : "") << bres[0].wall_ms
                  << " LW+GS=" << (bres[1].timed_out ? ">" : "") << bres[1].wall_ms
                  << " FS=" << (bres[2].timed_out ? ">" : "") << bres[2].wall_ms
                  << " FS+GS=" << (bres[3].timed_out ? ">" : "") << bres[3].wall_ms
                  << " Opp=" << (bres[4].timed_out ? ">" : "") << bres[4].wall_ms
                  << " Opp+GS=" << (bres[5].timed_out ? ">" : "") << bres[5].wall_ms
                  << " OppR=" << (bres[6].timed_out ? ">" : "") << bres[6].wall_ms
                  << " OppR+GS=" << (bres[7].timed_out ? ">" : "") << bres[7].wall_ms
                  << " SweepCSR=" << (bres[8].timed_out ? ">" : "") << bres[8].wall_ms
                  << " SweepCSR+GS=" << (bres[9].timed_out ? ">" : "") << bres[9].wall_ms << "\n";

        if (ai > 5) jf << ",\n";
        jf << "    \"" << wid << "\": {\n"
           << "      \"gbin_sha256\": \"" << gbin_sha << "\",\n"
           << "      \"total_rows\": " << total_rows << ",\n"
           << "      \"n_distinct_se\": " << n_distinct_se << ",\n"
           << "      \"num_groups\": " << groups.size() << ",\n"
           << "      \"active_c4_groups\": " << active_c4_groups << ",\n"
           << "      \"avg_deg01\": " << std::fixed << std::setprecision(3) << avg_deg01 << ",\n"
           << "      \"total_c4\": \"" << to_str_i128(total_c4) << "\",\n"
           << "      \"total_k4\": \"" << to_str_i128(total_k4) << "\",\n"
           << "      \"non_helly_pct\": " << non_helly_pct << ",\n"
           << "      \"global_trop\": " << (global_trop.ok ? global_trop.val : 0) << ",\n"
           << "      \"global_trop_ok\": " << (global_trop.ok ? "true" : "false") << ",\n"
           << "      \"c4_hash\": \"" << c4_hash << "\",\n"
           << "      \"trop_hash\": \"" << trop_hash << "\",\n"
           << "      \"pure_prod_wall_ms\": " << pure_wall_ms << ",\n"
           << "      \"hybrid_prod_wall_ms\": " << hyb_wall_ms << ",\n"
           << "      \"hybrid_sched_ms\": " << hyb_sched_ms << ",\n"
           << "      \"hybrid_sched_pct\": " << sched_pct << ",\n"
           << "      \"hybrid_islands_total\": " << st_hyb.n_islands << ",\n"
           << "      \"hybrid_islands_wedge\": " << st_hyb.n_wedge << ",\n"
           << "      \"hybrid_islands_opp\": " << st_hyb.n_opp << ",\n"
           << "      \"hybrid_islands_cyclic\": " << st_hyb.n_cyclic << ",\n"
           << "      \"hybrid_islands_fallback_pure\": " << st_hyb.n_fallback_pure << ",\n"
           << "      \"aux_mem_pure_mb\": " << (double)st_pure.peak_aux_bytes / (1024.0 * 1024.0) << ",\n"
           << "      \"aux_mem_hybrid_mb\": " << (double)st_hyb.peak_aux_bytes / (1024.0 * 1024.0) << ",\n"
           << "      \"process_max_rss_mb\": " << iso_peak_mb << ",\n"
           << "      \"isolated_load_rss_mb\": " << iso_load_mb << ",\n"
           << "      \"isolated_rss_pure_1t_mb\": " << iso_pure_1t << ",\n"
           << "      \"isolated_rss_pure_8t_mb\": " << iso_pure_8t << ",\n"
           << "      \"isolated_rss_hybrid_1t_mb\": " << iso_hyb_1t << ",\n"
           << "      \"isolated_rss_hybrid_8t_mb\": " << iso_hyb_8t << ",\n"
           << "      \"cumulative_process_max_rss_mb\": " << process_max_rss_mb() << ",\n"
           << "      \"mt_hybrid_wall_ms\": {\"1T\": " << mt_hyb[0] << ", \"2T\": " << mt_hyb[1] << ", \"4T\": " << mt_hyb[2] << ", \"8T\": " << mt_hyb[3] << ", \"16T\": " << mt_hyb[4] << "},\n"
           << "      \"mt_pure_wall_ms\": {\"1T\": " << mt_pure[0] << ", \"2T\": " << mt_pure[1] << ", \"4T\": " << mt_pure[2] << ", \"8T\": " << mt_pure[3] << ", \"16T\": " << mt_pure[4] << "},\n";

        for (int mbi = 0; mbi < 3; ++mbi) {
            jf << "      \"" << mt_base_keys[mbi] << "\": {\"1T\": " << mt_base_wall[mbi][0]
               << ", \"2T\": " << mt_base_wall[mbi][1] << ", \"4T\": " << mt_base_wall[mbi][2]
               << ", \"8T\": " << mt_base_wall[mbi][3] << ", \"16T\": " << mt_base_wall[mbi][4] << "},\n"
               << "      \"" << mt_base_keys[mbi] << "_raw\": {\"1T\": " << mt_base_raw[mbi][0]
               << ", \"2T\": " << mt_base_raw[mbi][1] << ", \"4T\": " << mt_base_raw[mbi][2]
               << ", \"8T\": " << mt_base_raw[mbi][3] << ", \"16T\": " << mt_base_raw[mbi][4] << "},\n"
               << "      \"" << mt_base_keys[mbi] << "_timeout\": {\"1T\": " << (mt_base_to[mbi][0] ? "true" : "false")
               << ", \"2T\": " << (mt_base_to[mbi][1] ? "true" : "false") << ", \"4T\": " << (mt_base_to[mbi][2] ? "true" : "false")
               << ", \"8T\": " << (mt_base_to[mbi][3] ? "true" : "false") << ", \"16T\": " << (mt_base_to[mbi][4] ? "true" : "false") << "},\n"
               << "      \"" << mt_base_keys[mbi] << "_edge_cap_abort\": {\"1T\": " << (mt_base_ecap[mbi][0] ? "true" : "false")
               << ", \"2T\": " << (mt_base_ecap[mbi][1] ? "true" : "false") << ", \"4T\": " << (mt_base_ecap[mbi][2] ? "true" : "false")
               << ", \"8T\": " << (mt_base_ecap[mbi][3] ? "true" : "false") << ", \"16T\": " << (mt_base_ecap[mbi][4] ? "true" : "false") << "},\n";
        }

        for (int bi = 0; bi < 10; ++bi) {
            jf << "      \"" << bases[bi].key << "_wall_ms\": " << bres[bi].wall_ms << ",\n"
               << "      \"" << bases[bi].key << "_raw_ms\": " << bres[bi].raw_ms << ",\n"
               << "      \"" << bases[bi].key << "_timeout\": " << (bres[bi].timed_out ? "true" : "false") << ",\n"
               << "      \"" << bases[bi].key << "_edge_cap_abort\": " << (bres[bi].edge_cap_abort ? "true" : "false") << ",\n"
               << "      \"" << bases[bi].key << "_aux_mem_mb\": " << bres[bi].aux_mb << ",\n"
               << "      \"sp_pure_vs_" << bases[bi].key << "\": " << (bres[bi].eff_ms / std::max(pure_wall_ms, 1e-6)) << ",\n"
               << "      \"sp_hybrid_vs_" << bases[bi].key << "\": " << (bres[bi].eff_ms / std::max(hyb_wall_ms, 1e-6)) << ",\n";
        }
        jf << "      \"sp_hybrid_vs_best_raw\": " << (best_raw_ms / std::max(hyb_wall_ms, 1e-6)) << ",\n"
           << "      \"sp_hybrid_vs_best_gs\": " << (best_gs_ms / std::max(hyb_wall_ms, 1e-6)) << ",\n"
           << "      \"sp_hybrid_vs_best_all8\": " << (best_all8_ms / std::max(hyb_wall_ms, 1e-6)) << ",\n"
           << "      \"sp_pure_vs_best_all8\": " << (best_all8_ms / std::max(pure_wall_ms, 1e-6)) << ",\n"
           << "      \"sp_hybrid_vs_best_all10\": " << (best_all10_ms / std::max(hyb_wall_ms, 1e-6)) << ",\n"
           << "      \"sp_pure_vs_best_all10\": " << (best_all10_ms / std::max(pure_wall_ms, 1e-6)) << ",\n"
           << "      \"trop_diamond\": " << (tdia_val.ok ? tdia_val.val : 0) << ",\n"
           << "      \"trop_diamond_ok\": " << (tdia_val.ok ? "true" : "false") << ",\n"
           << "      \"trop_diamond_ms\": " << tdia_ms << ",\n"
           << "      \"trop_k23\": " << (tk23_val.ok ? tk23_val.val : 0) << ",\n"
           << "      \"trop_k23_ok\": " << (tk23_val.ok ? "true" : "false") << ",\n"
           << "      \"trop_k23_ms\": " << tk23_ms << ",\n"
           << "      \"trop_open1_k33e\": " << (to1_ms >= 0 && to1_val.ok ? std::to_string(to1_val.val) : (to1_ms >= 0 ? "0" : "null")) << ",\n"
           << "      \"trop_open1_k33e_ok\": " << (to1_ms >= 0 ? (to1_val.ok ? "true" : "false") : "null") << ",\n"
           << "      \"trop_open1_k33e_ms\": " << (to1_ms >= 0 ? std::to_string(to1_ms) : "null") << ",\n"
           << "      \"trop_open4_p3k1_ik2\": " << (to4_ms >= 0 && to4_val.ok ? std::to_string(to4_val.val) : (to4_ms >= 0 ? "0" : "null")) << ",\n"
           << "      \"trop_open4_p3k1_ik2_ok\": " << (to4_ms >= 0 ? (to4_val.ok ? "true" : "false") : "null") << ",\n"
           << "      \"trop_open4_p3k1_ik2_ms\": " << (to4_ms >= 0 ? std::to_string(to4_ms) : "null") << ",\n"
           << "      \"total_diamond\": \"" << to_str_i128(tot_dia) << "\",\n"
           << "      \"diamond_ms\": " << dia_ms << ",\n"
           << "      \"total_w4\": \"" << to_str_i128(tot_w4) << "\",\n"
           << "      \"w4_ms\": " << w4_ms << ",\n"
           << "      \"total_k23\": \"" << to_str_i128(tot_k23) << "\",\n"
           << "      \"k23_ms\": " << k23_ms << ",\n"
           << "      \"total_k23e\": \"" << to_str_i128(tot_k23e) << "\",\n"
           << "      \"k23e_ms\": " << k23e_ms << ",\n"
           << "      \"total_k5p3\": \"" << to_str_i128(tot_k5p3) << "\",\n"
           << "      \"k5p3_ms\": " << k5p3_ms << ",\n"
           << "      \"total_k33\": " << (k33_ms >= 0 ? "\"" + to_str_i128(tot_k33) + "\"" : "null") << ",\n"
           << "      \"k33_ms\": " << (k33_ms >= 0 ? std::to_string(k33_ms) : "null") << ",\n"
           << "      \"total_cluster6\": " << (clus6_ms >= 0 ? "\"" + to_str_i128(tot_clus6) + "\"" : "null") << ",\n"
           << "      \"cluster6_ms\": " << (clus6_ms >= 0 ? std::to_string(clus6_ms) : "null") << ",\n"
           << "      \"total_open1_k33e\": " << (o1_ms >= 0 ? "\"" + to_str_i128(tot_o1) + "\"" : "null") << ",\n"
           << "      \"open1_k33e_ms\": " << (o1_ms >= 0 ? std::to_string(o1_ms) : "null") << ",\n"
           << "      \"total_open2_m9\": " << (o2_ms >= 0 ? "\"" + to_str_i128(tot_o2) + "\"" : "null") << ",\n"
           << "      \"open2_m9_ms\": " << (o2_ms >= 0 ? std::to_string(o2_ms) : "null") << ",\n"
           << "      \"total_open3_m10\": " << (o3_ms >= 0 ? "\"" + to_str_i128(tot_o3) + "\"" : "null") << ",\n"
           << "      \"open3_m10_ms\": " << (o3_ms >= 0 ? std::to_string(o3_ms) : "null") << ",\n"
           << "      \"total_open4_p3k1_ik2\": " << (o4_ms >= 0 ? "\"" + to_str_i128(tot_o4) + "\"" : "null") << ",\n"
           << "      \"open4_p3k1_ik2_ms\": " << (o4_ms >= 0 ? std::to_string(o4_ms) : "null") << ",\n"
           << "      \"total_open5_p3k1_k2\": " << (o5_ms >= 0 ? "\"" + to_str_i128(tot_o5) + "\"" : "null") << ",\n"
           << "      \"open5_p3k1_k2_ms\": " << (o5_ms >= 0 ? std::to_string(o5_ms) : "null") << ",\n"
           << "      \"quant_v3_top5_ms\": " << quant_v3_ms << ",\n"
           << "      \"quant_v2_top5_ms\": " << (quant_v2_ms >= 0 ? std::to_string(quant_v2_ms) : "null") << ",\n"
           << "      \"witness_ms\": " << witness_ms << ",\n"
           << "      \"trop_witness\": {\"grp\": " << wit.grp << ", \"val\": " << (wit.val.ok ? wit.val.val : 0)
           << ", \"is_non_helly\": " << (wit.is_non_helly ? "true" : "false")
           << ", \"intervals\": [[" << wit.x[0].s << "," << wit.x[0].e << "," << wit.x[0].w << "],"
           << "[" << wit.x[1].s << "," << wit.x[1].e << "," << wit.x[1].w << "],"
           << "[" << wit.x[2].s << "," << wit.x[2].e << "," << wit.x[2].w << "],"
           << "[" << wit.x[3].s << "," << wit.x[3].e << "," << wit.x[3].w << "]]},\n"
           << "      \"top5_quantiles\": [";
        for (size_t k = 0; k < top5.size(); ++k) {
            auto [q50, q90, q99] = top5_q[k];
            if (k > 0) jf << ", ";
            jf << "{\"grp\": " << groups[top5[k]].grp_id << ", \"Ng\": " << groups[top5[k]].total_n
               << ", \"c4\": \"" << to_str_i128(c4_ref[top5[k]]) << "\", \"p50\": " << q50
               << ", \"p90\": " << q90 << ", \"p99\": " << q99 << "}";
        }
        jf << "],\n      \"samples\": [";
        for (size_t k = 0; k < samples.size(); ++k) {
            const auto& s = samples[k];
            if (k > 0) jf << ", ";
            jf << "{\"name\": \"" << s.name << "\", \"ms_prod\": " << s.ms_prod
               << ", \"total_cnt_rel_err_pct\": " << s.total_cnt_rel_err_pct
               << ", \"group_cnt_mape_pct\": " << s.group_cnt_mape_pct
               << ", \"trop_global_gap_pct\": " << s.trop_global_gap_pct
               << ", \"trop_exact_grp_hit_pct\": " << s.trop_exact_grp_hit_pct
               << ", \"trop_mean_grp_gap_pct\": " << s.trop_mean_grp_gap_pct
               << ", \"q50_rel_err_pct\": " << s.q50_rel_err_pct
               << ", \"q90_rel_err_pct\": " << s.q90_rel_err_pct
               << ", \"q99_rel_err_pct\": " << s.q99_rel_err_pct << "}";
        }
        jf << "]\n    }";
    }
    jf << "\n  }\n}\n";
    jf.close();
    std::cout << "\nWrote v3 benchmark JSON to " << out_json << "\n";
    return 0;
}

static std::vector<int> parse_int_csv(const std::string& s) {
    std::vector<int> out;
    std::stringstream ss(s);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        if (!tok.empty()) out.push_back(std::stoi(tok));
    }
    if (out.empty()) die("Empty integer CSV: " + s);
    return out;
}

static std::pair<std::string, std::string> parse_key_path_spec(const std::string& spec) {
    size_t eq = spec.find('=');
    if (eq != std::string::npos && eq > 0 && eq + 1 < spec.size()) {
        return {spec.substr(0, eq), spec.substr(eq + 1)};
    }
    return {basename_noext(spec), spec};
}

struct SynthBaseOut {
    double ms = 0.0;
    double raw_ms = 0.0;
    bool to = false;
    bool ecap = false;
};

static SynthBaseOut run_synth_base_nt(const std::vector<GroupData>& gs, int ek, int nt,
                                      double base_timeout_sec,
                                      __int128 c_ref0, TropVal t_ref0) {
    std::vector<__int128> cb;
    std::vector<TropVal> tb;
    bool to = false;
    bool ecap = false;
    double wms = run_baseline_mt_wall(gs, ek, nt, base_timeout_sec, cb, tb, to, &ecap);
    if (!to && !ecap && (cb[0] != c_ref0 || tb[0] != t_ref0)) {
        die("Synth baseline parity mismatch");
    }
    if (ecap) {
        // CSR 60M edge-cap abort is distinct from clock timeout: keep exact elapsed ms and to=false!
        return {wms, wms, false, true};
    }
    return {to ? base_timeout_sec * 1000.0 : wms, wms, to, false};
}

static int cmd_synth(int argc, char** argv) {
    double BASE_TIMEOUT_SEC = 5.0;
    std::vector<int> Ns = {10000, 50000, 100000, 500000, 1000000, 2000000};
    std::vector<int> Ds = {5, 50, 500, 5000};
    std::string src_dir_opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--timeout" && i + 1 < argc) BASE_TIMEOUT_SEC = std::stod(argv[++i]);
        else if (arg == "--ns" && i + 1 < argc) Ns = parse_int_csv(argv[++i]);
        else if (arg == "--ds" && i + 1 < argc) Ds = parse_int_csv(argv[++i]);
        else if (arg == "--src-dir" && i + 1 < argc) src_dir_opt = argv[++i];
        else pos.push_back(arg);
    }
    if (pos.size() != 5) die("Usage: bench_v3 synth [--timeout <sec>] [--ns <csv>] [--ds <csv>] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <out_json>");
    CostModelParams cmp{std::stoi(pos[0]), std::stod(pos[1]), std::stod(pos[2]), std::stod(pos[3])};
    std::string out_json = pos[4];
    auto [eng_sha, bench_sha] = resolve_src_shas(src_dir_opt);
    std::ofstream jf(out_json);
    if (!jf) die("Cannot write " + out_json);

    const int32_t DOM = 1000000000;

    jf << "{\n"
       << "  \"mode\": \"synth\",\n"
       << "  \"command_argv\": ";
    write_json_argv(jf, argc, argv);
    jf << ",\n"
       << "  \"engine_v3_hpp_sha256\": \"" << eng_sha << "\",\n"
       << "  \"bench_v3_cpp_sha256\": \"" << bench_sha << "\",\n"
       << "  \"base_timeout_ms\": " << std::fixed << std::setprecision(1) << (BASE_TIMEOUT_SEC * 1000.0) << ",\n"
       << "  \"detected_llc_bytes\": " << detect_llc_bytes() << ",\n"
       << "  \"hw_concurrency\": " << std::thread::hardware_concurrency() << ",\n"
       << "  \"max_csr_edges\": 60000000,\n"
       << "  \"synth_grid\": [\n";
    bool first = true;
    for (int N : Ns) {
        for (int d_tgt : Ds) {
            if (N / 4 < d_tgt) continue; // impossible to achieve target concurrency d > N/4
            std::mt19937_64 rng(42ULL * (uint64_t)N + (uint64_t)d_tgt);
            GroupData g;
            g.grp_id = 1;
            int n_per = N / 4;
            int64_t len = std::max<int64_t>(10, (int64_t)((double)d_tgt * DOM / (double)n_per));
            len = std::min<int64_t>(len, DOM / 2);
            for (int r = 0; r < 4; ++r) {
                g.r4[r].reserve(n_per);
                for (int i = 0; i < n_per; ++i) {
                    int32_t s = (int32_t)(rng() % (uint64_t)(DOM - len));
                    int32_t e = s + (int32_t)(len / 2 + (rng() % (uint64_t)std::max<int64_t>(1, len)));
                    int64_t w = (int64_t)(rng() % 100000) - 20000;
                    g.r4[r].push_back({s, e, i, w});
                    g.total_n++;
                    if (e - s > g.max_dur) g.max_dur = e - s;
                }
            }
            std::vector<GroupData> gs = {std::move(g)};
            auto [avg_deg, ndist] = measure_deg01_and_ndist(gs);

            std::vector<__int128> c_ref, c_h;
            std::vector<TropVal> t_ref, t_h;
            bool dummy_to = false;
            auto st_p1 = run_engine_1t(gs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, dummy_to);
            auto st_h1 = run_engine_1t(gs, ENG_HYBRID_V3, cmp, 3600.0, c_h, t_h, dummy_to);
            if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) die("Synth Hybrid1T != Pure1T");
            double p8_ms = run_mt_wall(gs, true, cmp, 8, c_h, t_h);
            if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) die("Synth Pure8T != Pure1T");
            double p16_ms = run_mt_wall(gs, true, cmp, 16, c_h, t_h);
            if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) die("Synth Pure16T != Pure1T");
            double h8_ms = run_mt_wall(gs, false, cmp, 8, c_h, t_h);
            if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) die("Synth Hybrid8T != Pure1T");
            double h16_ms = run_mt_wall(gs, false, cmp, 16, c_h, t_h);
            if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) die("Synth Hybrid16T != Pure1T");

            auto lw   = run_synth_base_nt(gs, ENG_LEAN_WEDGE_GS, 1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto fs   = run_synth_base_nt(gs, ENG_FS_WEDGE_GS,   1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto op   = run_synth_base_nt(gs, ENG_OPP_PAIR_GS,   1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto or1  = run_synth_base_nt(gs, ENG_OPP_RANK_GS,   1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto sc1  = run_synth_base_nt(gs, ENG_SWEEP_CSR_GS,  1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto fs8  = run_synth_base_nt(gs, ENG_FS_WEDGE_GS,   8, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto or8  = run_synth_base_nt(gs, ENG_OPP_RANK_GS,   8, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto sc8  = run_synth_base_nt(gs, ENG_SWEEP_CSR_GS,  8, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto fs16 = run_synth_base_nt(gs, ENG_FS_WEDGE_GS,  16, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto or16 = run_synth_base_nt(gs, ENG_OPP_RANK_GS,  16, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto sc16 = run_synth_base_nt(gs, ENG_SWEEP_CSR_GS, 16, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);

            std::cout << "[SYNTH] N=" << N << " d_tgt=" << d_tgt << " avg_deg=" << std::fixed << std::setprecision(1) << avg_deg
                      << " | Pure1T=" << std::setprecision(2) << st_p1.wall_ms << "ms Pure8T=" << p8_ms << "ms Pure16T=" << p16_ms
                      << "ms | Hyb1T=" << st_h1.wall_ms << "ms Hyb8T=" << h8_ms << "ms Hyb16T=" << h16_ms
                      << "ms | LW+GS=" << (lw.to ? ">" : "") << lw.ms
                      << " FS+GS=" << (fs.to ? ">" : "") << fs.ms
                      << " Opp+GS=" << (op.to ? ">" : "") << op.ms
                      << " OppR+GS=" << (or1.to ? ">" : "") << or1.ms
                      << " SweepCSR+GS=" << (sc1.ecap ? "ECAP@" : (sc1.to ? ">" : "")) << sc1.ms << "\n";

            if (!first) jf << ",\n";
            first = false;
            jf << "    {\"N\": " << N << ", \"d_target\": " << d_tgt
               << ", \"avg_deg01\": " << std::fixed << std::setprecision(2) << avg_deg
               << ", \"n_distinct\": " << ndist
               << ", \"total_c4\": \"" << to_str_i128(c_ref[0]) << "\""
               << ", \"global_trop\": " << (t_ref[0].ok ? t_ref[0].val : 0)
               << ", \"pure_1t_ms\": " << st_p1.wall_ms
               << ", \"pure_8t_ms\": " << p8_ms
               << ", \"pure_16t_ms\": " << p16_ms
               << ", \"hybrid_1t_ms\": " << st_h1.wall_ms
               << ", \"hybrid_8t_ms\": " << h8_ms
               << ", \"hybrid_16t_ms\": " << h16_ms
               << ", \"aux_mem_pure_mb\": " << (double)st_p1.peak_aux_bytes / (1024.0 * 1024.0)
               << ", \"lean_wedge_gs_ms\": " << lw.ms << ", \"lean_wedge_gs_raw_ms\": " << lw.raw_ms
               << ", \"lean_wedge_gs_to\": " << (lw.to ? "true" : "false") << ", \"lean_wedge_gs_edge_cap_abort\": false"
               << ", \"fs_wedge_gs_ms\": " << fs.ms << ", \"fs_wedge_gs_raw_ms\": " << fs.raw_ms
               << ", \"fs_wedge_gs_to\": " << (fs.to ? "true" : "false") << ", \"fs_wedge_gs_edge_cap_abort\": false"
               << ", \"opp_pair_gs_ms\": " << op.ms << ", \"opp_pair_gs_raw_ms\": " << op.raw_ms
               << ", \"opp_pair_gs_to\": " << (op.to ? "true" : "false") << ", \"opp_pair_gs_edge_cap_abort\": false"
               << ", \"opp_rank_gs_ms\": " << or1.ms << ", \"opp_rank_gs_raw_ms\": " << or1.raw_ms
               << ", \"opp_rank_gs_to\": " << (or1.to ? "true" : "false") << ", \"opp_rank_gs_edge_cap_abort\": false"
               << ", \"sweep_csr_gs_ms\": " << sc1.ms << ", \"sweep_csr_gs_raw_ms\": " << sc1.raw_ms
               << ", \"sweep_csr_gs_to\": " << (sc1.to ? "true" : "false")
               << ", \"sweep_csr_gs_edge_cap_abort\": " << (sc1.ecap ? "true" : "false")
               << ", \"fs_wedge_gs_8t_ms\": " << fs8.ms << ", \"fs_wedge_gs_8t_raw_ms\": " << fs8.raw_ms
               << ", \"fs_wedge_gs_8t_to\": " << (fs8.to ? "true" : "false") << ", \"fs_wedge_gs_8t_edge_cap_abort\": false"
               << ", \"opp_rank_gs_8t_ms\": " << or8.ms << ", \"opp_rank_gs_8t_raw_ms\": " << or8.raw_ms
               << ", \"opp_rank_gs_8t_to\": " << (or8.to ? "true" : "false") << ", \"opp_rank_gs_8t_edge_cap_abort\": false"
               << ", \"sweep_csr_gs_8t_ms\": " << sc8.ms << ", \"sweep_csr_gs_8t_raw_ms\": " << sc8.raw_ms
               << ", \"sweep_csr_gs_8t_to\": " << (sc8.to ? "true" : "false")
               << ", \"sweep_csr_gs_8t_edge_cap_abort\": " << (sc8.ecap ? "true" : "false")
               << ", \"fs_wedge_gs_16t_ms\": " << fs16.ms << ", \"fs_wedge_gs_16t_raw_ms\": " << fs16.raw_ms
               << ", \"fs_wedge_gs_16t_to\": " << (fs16.to ? "true" : "false") << ", \"fs_wedge_gs_16t_edge_cap_abort\": false"
               << ", \"opp_rank_gs_16t_ms\": " << or16.ms << ", \"opp_rank_gs_16t_raw_ms\": " << or16.raw_ms
               << ", \"opp_rank_gs_16t_to\": " << (or16.to ? "true" : "false") << ", \"opp_rank_gs_16t_edge_cap_abort\": false"
               << ", \"sweep_csr_gs_16t_ms\": " << sc16.ms << ", \"sweep_csr_gs_16t_raw_ms\": " << sc16.raw_ms
               << ", \"sweep_csr_gs_16t_to\": " << (sc16.to ? "true" : "false")
               << ", \"sweep_csr_gs_16t_edge_cap_abort\": " << (sc16.ecap ? "true" : "false") << "}";
        }
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "Wrote synthetic scaling JSON to " << out_json << "\n";
    return 0;
}

static int cmd_scale64(int argc, char** argv) {
    std::vector<int> tlist = {1, 2, 4, 8, 16, 32, 64};
    int reps = 3;
    std::string src_dir_opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--threads" && i + 1 < argc) tlist = parse_int_csv(argv[++i]);
        else if (arg == "--reps" && i + 1 < argc) reps = std::max(1, std::stoi(argv[++i]));
        else if (arg == "--src-dir" && i + 1 < argc) src_dir_opt = argv[++i];
        else pos.push_back(arg);
    }
    if (pos.size() < 7) {
        die("Usage: bench_v3 scale64 [--threads 1,2,4,8,16,32,64] [--reps 3] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <timeout_sec> <out_json> <spec1> [spec2 ...]");
    }
    CostModelParams cmp{std::stoi(pos[0]), std::stod(pos[1]), std::stod(pos[2]), std::stod(pos[3])};
    double BASE_TIMEOUT_SEC = std::stod(pos[4]);
    double BASE_TIMEOUT_MS = BASE_TIMEOUT_SEC * 1000.0;
    std::string out_json = pos[5];
    auto [eng_sha, bench_sha] = resolve_src_shas(src_dir_opt);
    std::ofstream jf(out_json);
    if (!jf) die("Cannot write " + out_json);

    jf << "{\n"
       << "  \"mode\": \"scale64\",\n"
       << "  \"command_argv\": ";
    write_json_argv(jf, argc, argv);
    jf << ",\n"
       << "  \"engine_v3_hpp_sha256\": \"" << eng_sha << "\",\n"
       << "  \"bench_v3_cpp_sha256\": \"" << bench_sha << "\",\n"
       << "  \"n_min\": " << cmp.n_min << ",\n"
       << "  \"c_wedge\": " << std::fixed << std::setprecision(4) << cmp.c_wedge << ",\n"
       << "  \"c_opp\": " << cmp.c_opp << ",\n"
       << "  \"c_pure\": " << cmp.c_pure << ",\n"
       << "  \"base_timeout_ms\": " << std::setprecision(1) << BASE_TIMEOUT_MS << ",\n"
       << "  \"detected_llc_bytes\": " << detect_llc_bytes() << ",\n"
       << "  \"hw_concurrency\": " << std::thread::hardware_concurrency() << ",\n"
       << "  \"items\": {\n";

    const int mt_base_eks[3] = {ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_GS};
    const char* mt_base_names[3] = {"fs_wedge_gs", "opp_rank_gs", "sweep_csr_gs"};

    for (size_t ai = 6; ai < pos.size(); ++ai) {
        auto [item_key, path] = parse_key_path_spec(pos[ai]);
        std::string gbin_sha = sha256_file_hex(path);
        int total_rows = 0;
        auto groups = load_gbin(path, total_rows);
        auto [avg_deg01, n_distinct_se] = measure_deg01_and_ndist(groups);

        std::vector<__int128> c4_ref, c4_hyb;
        std::vector<TropVal> trop_ref, trop_hyb;
        bool dummy_to = false;
        std::vector<double> r_pure1, r_hyb1, r_sched1;
        HybridRunStats st_pure, st_hyb;
        for (int rep = 0; rep < reps; ++rep) {
            st_pure = run_engine_1t(groups, ENG_PURE_V3, cmp, 3600.0, c4_ref, trop_ref, dummy_to);
            r_pure1.push_back(st_pure.wall_ms);
            if (st_pure.wall_ms > 1500.0) break;
        }
        for (int rep = 0; rep < reps; ++rep) {
            st_hyb = run_engine_1t(groups, ENG_HYBRID_V3, cmp, 3600.0, c4_hyb, trop_hyb, dummy_to);
            r_hyb1.push_back(st_hyb.wall_ms);
            r_sched1.push_back(st_hyb.sched_ms);
            if (st_hyb.wall_ms > 1500.0) break;
        }
        bool all_parity_ok = true;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (c4_hyb[gi] != c4_ref[gi] || trop_hyb[gi] != trop_ref[gi]) {
                all_parity_ok = false;
                die("scale64 Hybrid1T != Pure1T on " + item_key);
            }
        }

        __int128 total_c4 = 0, total_k4 = 0;
        TropVal global_trop;
        uint64_t c4_hash = 1469598103934665603ULL, trop_hash = 1469598103934665603ULL;
        int active_c4_groups = 0;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            total_c4 = checked_add_i128(total_c4, c4_ref[gi]);
            total_k4 = checked_add_i128(total_k4, k4_helly_exact(groups[gi].r4));
            if (c4_ref[gi] > 0) {
                active_c4_groups++;
                if (!trop_ref[gi].ok) die("scale64 c4>0 but trop not ok");
                if (!global_trop.ok || trop_ref[gi].val > global_trop.val) global_trop = trop_ref[gi];
                uint64_t lo = (uint64_t)c4_ref[gi], hi = (uint64_t)(c4_ref[gi] >> 64);
                c4_hash ^= (uint64_t)groups[gi].grp_id; c4_hash *= 1099511628211ULL;
                c4_hash ^= lo; c4_hash *= 1099511628211ULL;
                c4_hash ^= hi; c4_hash *= 1099511628211ULL;
                trop_hash ^= (uint64_t)groups[gi].grp_id; trop_hash *= 1099511628211ULL;
                trop_hash ^= (uint64_t)trop_ref[gi].val; trop_hash *= 1099511628211ULL;
            }
        }
        double non_helly_pct = total_c4 > 0 ? 100.0 * (double)(total_c4 - total_k4) / (double)total_c4 : 0.0;

        const size_t nt_cnt = tlist.size();
        std::vector<double> mt_pure(nt_cnt, 0.0), mt_hyb(nt_cnt, 0.0);
        std::vector<std::vector<double>> b_wall(3, std::vector<double>(nt_cnt, 0.0));
        std::vector<std::vector<double>> b_raw(3, std::vector<double>(nt_cnt, 0.0));
        std::vector<std::vector<bool>> b_to(3, std::vector<bool>(nt_cnt, false));
        std::vector<std::vector<bool>> b_ecap(3, std::vector<bool>(nt_cnt, false));

        for (size_t ti = 0; ti < nt_cnt; ++ti) {
            int nt = tlist[ti];
            if (nt == 1) {
                mt_pure[ti] = med_vec(r_pure1);
                mt_hyb[ti] = med_vec(r_hyb1);
            } else {
                std::vector<double> vp, vh;
                for (int rep = 0; rep < reps; ++rep) {
                    std::vector<__int128> mc; std::vector<TropVal> mt;
                    double wms = run_mt_wall(groups, true, cmp, nt, mc, mt);
                    for (size_t gi = 0; gi < groups.size(); ++gi) {
                        if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("scale64 Pure parity mismatch on " + item_key);
                    }
                    vp.push_back(wms);
                    if (wms > 1500.0) break;
                }
                for (int rep = 0; rep < reps; ++rep) {
                    std::vector<__int128> mc; std::vector<TropVal> mt;
                    double wms = run_mt_wall(groups, false, cmp, nt, mc, mt);
                    for (size_t gi = 0; gi < groups.size(); ++gi) {
                        if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("scale64 Hybrid parity mismatch on " + item_key);
                    }
                    vh.push_back(wms);
                    if (wms > 1500.0) break;
                }
                mt_pure[ti] = med_vec(vp);
                mt_hyb[ti] = med_vec(vh);
            }

            for (int mbi = 0; mbi < 3; ++mbi) {
                std::vector<double> vb_raw;
                bool to = false, ecap = false;
                for (int rep = 0; rep < reps; ++rep) {
                    std::vector<__int128> mc; std::vector<TropVal> mt;
                    double wms = run_baseline_mt_wall(groups, mt_base_eks[mbi], nt, BASE_TIMEOUT_SEC, mc, mt, to, &ecap);
                    if (!to && !ecap) {
                        for (size_t gi = 0; gi < groups.size(); ++gi) {
                            if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("scale64 baseline parity mismatch on " + item_key);
                        }
                    }
                    vb_raw.push_back(wms);
                    if (to || ecap || wms > 1500.0) break;
                }
                double rm = med_vec(vb_raw);
                b_raw[mbi][ti] = rm;
                b_ecap[mbi][ti] = ecap;
                b_to[mbi][ti] = ecap ? false : to;
                b_wall[mbi][ti] = b_to[mbi][ti] ? BASE_TIMEOUT_MS : rm;
            }
        }

        auto write_tmap_d = [&](const char* field, const std::vector<double>& vals, bool trailing_comma) {
            jf << "      \"" << field << "\": {";
            for (size_t ti = 0; ti < nt_cnt; ++ti) {
                if (ti > 0) jf << ", ";
                jf << "\"" << tlist[ti] << "T\": " << std::fixed << std::setprecision(3) << vals[ti];
            }
            jf << "}" << (trailing_comma ? ",\n" : "\n");
        };
        auto write_tmap_b = [&](const char* field, const std::vector<bool>& vals, bool trailing_comma) {
            jf << "      \"" << field << "\": {";
            for (size_t ti = 0; ti < nt_cnt; ++ti) {
                if (ti > 0) jf << ", ";
                jf << "\"" << tlist[ti] << "T\": " << (vals[ti] ? "true" : "false");
            }
            jf << "}" << (trailing_comma ? ",\n" : "\n");
        };

        if (ai > 6) jf << ",\n";
        jf << "    \"" << item_key << "\": {\n"
           << "      \"file_sha256\": \"" << gbin_sha << "\",\n"
           << "      \"gbin_sha256\": \"" << gbin_sha << "\",\n"
           << "      \"total_rows\": " << total_rows << ",\n"
           << "      \"n_distinct_se\": " << n_distinct_se << ",\n"
           << "      \"num_groups\": " << groups.size() << ",\n"
           << "      \"active_c4_groups\": " << active_c4_groups << ",\n"
           << "      \"avg_deg01\": " << std::fixed << std::setprecision(3) << avg_deg01 << ",\n"
           << "      \"total_c4\": \"" << to_str_i128(total_c4) << "\",\n"
           << "      \"total_k4\": \"" << to_str_i128(total_k4) << "\",\n"
           << "      \"non_helly_pct\": " << non_helly_pct << ",\n"
           << "      \"global_trop\": " << (global_trop.ok ? global_trop.val : 0) << ",\n"
           << "      \"global_trop_ok\": " << (global_trop.ok ? "true" : "false") << ",\n"
           << "      \"c4_hash\": \"" << c4_hash << "\",\n"
           << "      \"trop_hash\": \"" << trop_hash << "\",\n"
           << "      \"all_parity_ok\": " << (all_parity_ok ? "true" : "false") << ",\n"
           << "      \"hybrid_sched_1t_ms\": " << med_vec(r_sched1) << ",\n"
           << "      \"hybrid_islands_total\": " << st_hyb.n_islands << ",\n"
           << "      \"hybrid_islands_wedge\": " << st_hyb.n_wedge << ",\n"
           << "      \"hybrid_islands_opp\": " << st_hyb.n_opp << ",\n"
           << "      \"hybrid_islands_cyclic\": " << st_hyb.n_cyclic << ",\n"
           << "      \"hybrid_islands_fallback_pure\": " << st_hyb.n_fallback_pure << ",\n"
           << "      \"aux_mem_pure_mb\": " << (double)st_pure.peak_aux_bytes / (1024.0 * 1024.0) << ",\n"
           << "      \"aux_mem_hybrid_mb\": " << (double)st_hyb.peak_aux_bytes / (1024.0 * 1024.0) << ",\n"
           << "      \"process_max_rss_mb\": " << process_max_rss_mb() << ",\n";
        write_tmap_d("mt_pure_wall_ms", mt_pure, true);
        write_tmap_d("mt_hybrid_wall_ms", mt_hyb, true);
        for (int mbi = 0; mbi < 3; ++mbi) {
            std::string pfx = std::string("mt_") + mt_base_names[mbi];
            write_tmap_d((pfx + "_wall_ms").c_str(), b_wall[mbi], true);
            write_tmap_d((pfx + "_raw_ms").c_str(), b_raw[mbi], true);
            write_tmap_b((pfx + "_timeout").c_str(), b_to[mbi], true);
            write_tmap_b((pfx + "_edge_cap_abort").c_str(), b_ecap[mbi], mbi < 2);
        }
        jf << "    }";
        std::cout << "[SCALE64] " << item_key << " N=" << total_rows
                  << " Hyb1T=" << mt_hyb.front() << "ms HybMaxT=" << mt_hyb.back() << "ms"
                  << " Pure1T=" << mt_pure.front() << "ms PureMaxT=" << mt_pure.back() << "ms\n";
    }
    jf << "\n  }\n}\n";
    jf.close();
    std::cout << "Wrote scale64 JSON to " << out_json << "\n";
    return 0;
}

static int cmd_base60(int argc, char** argv) {
    int reps = 3;
    int mt_threads = 16;
    std::string src_dir_opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--reps" && i + 1 < argc) reps = std::max(1, std::stoi(argv[++i]));
        else if (arg == "--mt-threads" && i + 1 < argc) mt_threads = std::stoi(argv[++i]);
        else if (arg == "--src-dir" && i + 1 < argc) src_dir_opt = argv[++i];
        else pos.push_back(arg);
    }
    if (mt_threads < 2) die("base60 requires --mt-threads >= 2");
    if (pos.size() < 7) {
        die("Usage: bench_v3 base60 [--reps 3] [--mt-threads 16] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <timeout_sec> <out_json> <spec1> [spec2 ...]");
    }
    CostModelParams cmp{std::stoi(pos[0]), std::stod(pos[1]), std::stod(pos[2]), std::stod(pos[3])};
    double BASE_TIMEOUT_SEC = std::stod(pos[4]);
    double BASE_TIMEOUT_MS = BASE_TIMEOUT_SEC * 1000.0;
    std::string out_json = pos[5];
    auto [eng_sha, bench_sha] = resolve_src_shas(src_dir_opt);
    const std::string mt_tag = std::to_string(mt_threads) + "t";
    std::ofstream jf(out_json);
    if (!jf) die("Cannot write " + out_json);

    jf << "{\n"
       << "  \"mode\": \"base60\",\n"
       << "  \"command_argv\": ";
    write_json_argv(jf, argc, argv);
    jf << ",\n"
       << "  \"engine_v3_hpp_sha256\": \"" << eng_sha << "\",\n"
       << "  \"bench_v3_cpp_sha256\": \"" << bench_sha << "\",\n"
       << "  \"mt_threads\": " << mt_threads << ",\n"
       << "  \"base_timeout_ms\": " << std::fixed << std::setprecision(1) << BASE_TIMEOUT_MS << ",\n"
       << "  \"detected_llc_bytes\": " << detect_llc_bytes() << ",\n"
       << "  \"hw_concurrency\": " << std::thread::hardware_concurrency() << ",\n"
       << "  \"items\": {\n";

    const int mt_base_eks[3] = {ENG_FS_WEDGE_GS, ENG_OPP_RANK_GS, ENG_SWEEP_CSR_GS};
    const char* mt_base_names[3] = {"fs_wedge_gs", "opp_rank_gs", "sweep_csr_gs"};

    for (size_t ai = 6; ai < pos.size(); ++ai) {
        auto [item_key, path] = parse_key_path_spec(pos[ai]);
        std::string gbin_sha = sha256_file_hex(path);
        int total_rows = 0;
        auto groups = load_gbin(path, total_rows);

        std::vector<__int128> c4_ref;
        std::vector<TropVal> trop_ref;
        bool dummy_to = false;
        std::vector<double> r_h1, r_hmt;
        for (int rep = 0; rep < reps; ++rep) {
            auto st = run_engine_1t(groups, ENG_HYBRID_V3, cmp, 3600.0, c4_ref, trop_ref, dummy_to);
            r_h1.push_back(st.wall_ms);
            if (st.wall_ms > 1500.0) break;
        }
        for (int rep = 0; rep < reps; ++rep) {
            std::vector<__int128> mc; std::vector<TropVal> mt;
            double wms = run_mt_wall(groups, false, cmp, mt_threads, mc, mt);
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) {
                    die("base60 Hybrid" + std::to_string(mt_threads) + "T parity mismatch on " + item_key);
                }
            }
            r_hmt.push_back(wms);
            if (wms > 1500.0) break;
        }
        double h1_ms = med_vec(r_h1), hmt_ms = med_vec(r_hmt);

        uint64_t c4_hash = 1469598103934665603ULL, trop_hash = 1469598103934665603ULL;
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (c4_ref[gi] > 0) {
                uint64_t lo = (uint64_t)c4_ref[gi], hi = (uint64_t)(c4_ref[gi] >> 64);
                c4_hash ^= (uint64_t)groups[gi].grp_id; c4_hash *= 1099511628211ULL;
                c4_hash ^= lo; c4_hash *= 1099511628211ULL;
                c4_hash ^= hi; c4_hash *= 1099511628211ULL;
                trop_hash ^= (uint64_t)groups[gi].grp_id; trop_hash *= 1099511628211ULL;
                trop_hash ^= (uint64_t)trop_ref[gi].val; trop_hash *= 1099511628211ULL;
            }
        }

        if (ai > 6) jf << ",\n";
        jf << "    \"" << item_key << "\": {\n"
           << "      \"file_sha256\": \"" << gbin_sha << "\",\n"
           << "      \"gbin_sha256\": \"" << gbin_sha << "\",\n"
           << "      \"total_rows\": " << total_rows << ",\n"
           << "      \"c4_hash\": \"" << c4_hash << "\",\n"
           << "      \"trop_hash\": \"" << trop_hash << "\",\n"
           << "      \"hybrid_1t_ms\": " << std::fixed << std::setprecision(3) << h1_ms << ",\n"
           << "      \"hybrid_" << mt_tag << "_ms\": " << hmt_ms << ",\n";

        const int tpair[2] = {1, mt_threads};
        const std::string ttags[2] = {"1t", mt_tag};
        for (int mbi = 0; mbi < 3; ++mbi) {
            for (int ti = 0; ti < 2; ++ti) {
                std::vector<double> vb_raw;
                bool to = false, ecap = false;
                for (int rep = 0; rep < reps; ++rep) {
                    std::vector<__int128> mc; std::vector<TropVal> mt;
                    double wms = run_baseline_mt_wall(groups, mt_base_eks[mbi], tpair[ti], BASE_TIMEOUT_SEC, mc, mt, to, &ecap);
                    if (!to && !ecap) {
                        for (size_t gi = 0; gi < groups.size(); ++gi) {
                            if (mc[gi] != c4_ref[gi] || mt[gi] != trop_ref[gi]) die("base60 baseline parity mismatch on " + item_key);
                        }
                    }
                    vb_raw.push_back(wms);
                    if (to || ecap || wms > 1500.0) break;
                }
                double raw_m = med_vec(vb_raw);
                bool final_to = ecap ? false : to;
                double eff_m = final_to ? BASE_TIMEOUT_MS : raw_m;
                bool last_field = (mbi == 2 && ti == 1);
                std::string pfx = std::string(mt_base_names[mbi]) + "_" + ttags[ti];
                jf << "      \"" << pfx << "_eff_ms\": " << eff_m << ",\n"
                   << "      \"" << pfx << "_raw_ms\": " << raw_m << ",\n"
                   << "      \"" << pfx << "_timeout\": " << (final_to ? "true" : "false") << ",\n"
                   << "      \"" << pfx << "_edge_cap_abort\": " << (ecap ? "true" : "false")
                   << (last_field ? "\n" : ",\n");
            }
        }
        jf << "    }";
        std::cout << "[BASE60] " << item_key << " Hyb1T=" << h1_ms << "ms Hyb" << mt_threads << "T=" << hmt_ms << "ms\n";
    }
    jf << "\n  }\n}\n";
    jf.close();
    std::cout << "Wrote base60 JSON to " << out_json << "\n";
    return 0;
}

static int cmd_synth10m(int argc, char** argv) {
    std::vector<int> Ns = {100000, 300000, 1000000, 3000000, 10000000};
    std::vector<int> Ds = {5, 50, 500, 5000};
    std::vector<int> th = {1, 16, 64};
    std::string src_dir_opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--ns" && i + 1 < argc) Ns = parse_int_csv(argv[++i]);
        else if (arg == "--ds" && i + 1 < argc) Ds = parse_int_csv(argv[++i]);
        else if (arg == "--threads" && i + 1 < argc) th = parse_int_csv(argv[++i]);
        else if (arg == "--src-dir" && i + 1 < argc) src_dir_opt = argv[++i];
        else pos.push_back(arg);
    }
    if (pos.size() != 6 || th.size() != 3) {
        die("Usage: bench_v3 synth10m [--ns <csv>] [--ds <csv>] [--threads 1,16,64] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <timeout_sec> <out_json>");
    }
    const int t0 = th[0], t1 = th[1], t2 = th[2];
    if (t0 < 1 || t1 < 1 || t2 < 1 || t0 == t1 || t1 == t2 || t0 == t2) {
        die("synth10m --threads requires 3 distinct positive thread counts");
    }
    CostModelParams cmp{std::stoi(pos[0]), std::stod(pos[1]), std::stod(pos[2]), std::stod(pos[3])};
    double BASE_TIMEOUT_SEC = std::stod(pos[4]);
    std::string out_json = pos[5];
    auto [eng_sha, bench_sha] = resolve_src_shas(src_dir_opt);
    const std::string tag0 = std::to_string(t0) + "t";
    const std::string tag1 = std::to_string(t1) + "t";
    const std::string tag2 = std::to_string(t2) + "t";
    const std::string sfx0 = (t0 == 1) ? std::string("") : ("_" + tag0);
    const std::string sfx1 = (t1 == 1) ? std::string("") : ("_" + tag1);
    const std::string sfx2 = (t2 == 1) ? std::string("") : ("_" + tag2);
    std::ofstream jf(out_json);
    if (!jf) die("Cannot write " + out_json);

    const int32_t DOM = 1000000000;

    jf << "{\n"
       << "  \"mode\": \"synth10m\",\n"
       << "  \"command_argv\": ";
    write_json_argv(jf, argc, argv);
    jf << ",\n"
       << "  \"engine_v3_hpp_sha256\": \"" << eng_sha << "\",\n"
       << "  \"bench_v3_cpp_sha256\": \"" << bench_sha << "\",\n"
       << "  \"threads\": [" << t0 << ", " << t1 << ", " << t2 << "],\n"
       << "  \"base_timeout_ms\": " << std::fixed << std::setprecision(1) << (BASE_TIMEOUT_SEC * 1000.0) << ",\n"
       << "  \"detected_llc_bytes\": " << detect_llc_bytes() << ",\n"
       << "  \"hw_concurrency\": " << std::thread::hardware_concurrency() << ",\n"
       << "  \"max_csr_edges\": 60000000,\n"
       << "  \"synth_grid\": [\n";
    bool first = true;
    for (int N : Ns) {
        for (int d_tgt : Ds) {
            if (N / 4 < d_tgt) continue;
            std::mt19937_64 rng(42ULL * (uint64_t)N + (uint64_t)d_tgt);
            GroupData g;
            g.grp_id = 1;
            int n_per = N / 4;
            int64_t len = std::max<int64_t>(10, (int64_t)((double)d_tgt * DOM / (double)n_per));
            len = std::min<int64_t>(len, DOM / 2);
            for (int r = 0; r < 4; ++r) {
                g.r4[r].reserve(n_per);
                for (int i = 0; i < n_per; ++i) {
                    int32_t s = (int32_t)(rng() % (uint64_t)(DOM - len));
                    int32_t e = s + (int32_t)(len / 2 + (rng() % (uint64_t)std::max<int64_t>(1, len)));
                    int64_t w = (int64_t)(rng() % 100000) - 20000;
                    g.r4[r].push_back({s, e, i, w});
                    g.total_n++;
                    if (e - s > g.max_dur) g.max_dur = e - s;
                }
            }
            std::vector<GroupData> gs = {std::move(g)};
            auto [avg_deg, ndist] = measure_deg01_and_ndist(gs);

            std::vector<__int128> c_ref, c_h;
            std::vector<TropVal> t_ref, t_h;
            bool dummy_to = false;
            auto st_p1_ref = run_engine_1t(gs, ENG_PURE_V3, cmp, 3600.0, c_ref, t_ref, dummy_to);
            bool p1_to = (st_p1_ref.wall_ms >= BASE_TIMEOUT_SEC * 1000.0);
            bool h1_to = false;
            auto run_cyclic_nt = [&](bool pure_mode, int nt) -> double {
                if (pure_mode && nt == 1) return st_p1_ref.wall_ms;
                if (nt == 1) {
                    bool dummy_h_to = false;
                    auto st = run_engine_1t(gs, ENG_HYBRID_V3, cmp, 3600.0, c_h, t_h, dummy_h_to);
                    if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) die("Synth10M Hybrid1T != Pure1T");
                    h1_to = (st.wall_ms >= BASE_TIMEOUT_SEC * 1000.0);
                    return st.wall_ms;
                }
                double wms = run_mt_wall(gs, pure_mode, cmp, nt, c_h, t_h);
                if (c_h[0] != c_ref[0] || t_h[0] != t_ref[0]) {
                    die(std::string("Synth10M ") + (pure_mode ? "Pure " : "Hybrid ") + std::to_string(nt) + "T != Pure1T");
                }
                return wms;
            };
            double p_t0 = run_cyclic_nt(true, t0);
            double h_t0 = run_cyclic_nt(false, t0);
            double p_t1 = run_cyclic_nt(true, t1);
            double h_t1 = run_cyclic_nt(false, t1);
            double p_t2 = run_cyclic_nt(true, t2);
            double h_t2 = run_cyclic_nt(false, t2);
            bool p_t1_to = (p_t1 >= BASE_TIMEOUT_SEC * 1000.0);
            bool h_t1_to = (h_t1 >= BASE_TIMEOUT_SEC * 1000.0);
            bool p_t2_to = (p_t2 >= BASE_TIMEOUT_SEC * 1000.0);
            bool h_t2_to = (h_t2 >= BASE_TIMEOUT_SEC * 1000.0);

            auto fs0 = run_synth_base_nt(gs, ENG_FS_WEDGE_GS,  t0, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto or0 = run_synth_base_nt(gs, ENG_OPP_RANK_GS,  t0, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto sc0 = run_synth_base_nt(gs, ENG_SWEEP_CSR_GS, t0, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto fs1 = run_synth_base_nt(gs, ENG_FS_WEDGE_GS,  t1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto or1 = run_synth_base_nt(gs, ENG_OPP_RANK_GS,  t1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto sc1 = run_synth_base_nt(gs, ENG_SWEEP_CSR_GS, t1, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto fs2 = run_synth_base_nt(gs, ENG_FS_WEDGE_GS,  t2, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto or2 = run_synth_base_nt(gs, ENG_OPP_RANK_GS,  t2, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);
            auto sc2 = run_synth_base_nt(gs, ENG_SWEEP_CSR_GS, t2, BASE_TIMEOUT_SEC, c_ref[0], t_ref[0]);

            std::cout << "[SYNTH10M] N=" << N << " d_tgt=" << d_tgt << " avg_deg=" << std::fixed << std::setprecision(1) << avg_deg
                      << " | Pure(" << t0 << "/" << t1 << "/" << t2 << "T)=" << std::setprecision(2)
                      << p_t0 << "/" << p_t1 << "/" << p_t2 << "ms"
                      << " | Hyb=" << h_t0 << "/" << h_t1 << "/" << h_t2 << "ms"
                      << " | CSR" << t0 << "T=" << (sc0.ecap ? "ECAP@" : (sc0.to ? ">" : "")) << sc0.ms << "ms\n";

            if (!first) jf << ",\n";
            first = false;
            jf << "    {\"N\": " << N << ", \"d_target\": " << d_tgt
               << ", \"avg_deg01\": " << std::fixed << std::setprecision(2) << avg_deg
               << ", \"n_distinct\": " << ndist
               << ", \"total_c4\": \"" << to_str_i128(c_ref[0]) << "\""
               << ", \"global_trop\": " << (t_ref[0].ok ? t_ref[0].val : 0)
               << ", \"shared_budget_sec\": " << BASE_TIMEOUT_SEC
               << ", \"pure_" << tag0 << "_ms\": " << p_t0
               << ", \"pure_" << tag0 << "_to\": " << (p1_to ? "true" : "false")
               << ", \"pure_" << tag1 << "_ms\": " << p_t1
               << ", \"pure_" << tag1 << "_to\": " << (p_t1_to ? "true" : "false")
               << ", \"pure_" << tag2 << "_ms\": " << p_t2
               << ", \"pure_" << tag2 << "_to\": " << (p_t2_to ? "true" : "false")
               << ", \"hybrid_" << tag0 << "_ms\": " << h_t0
               << ", \"hybrid_" << tag0 << "_to\": " << (h1_to ? "true" : "false")
               << ", \"hybrid_" << tag1 << "_ms\": " << h_t1
               << ", \"hybrid_" << tag1 << "_to\": " << (h_t1_to ? "true" : "false")
               << ", \"hybrid_" << tag2 << "_ms\": " << h_t2
               << ", \"hybrid_" << tag2 << "_to\": " << (h_t2_to ? "true" : "false")
               << ", \"aux_mem_pure_mb\": " << (double)st_p1_ref.peak_aux_bytes / (1024.0 * 1024.0)
               << ", \"process_max_rss_mb\": " << process_max_rss_mb()
               << ", \"fs_wedge_gs" << sfx0 << "_ms\": " << fs0.ms << ", \"fs_wedge_gs" << sfx0 << "_raw_ms\": " << fs0.raw_ms
               << ", \"fs_wedge_gs" << sfx0 << "_to\": " << (fs0.to ? "true" : "false")
               << ", \"opp_rank_gs" << sfx0 << "_ms\": " << or0.ms << ", \"opp_rank_gs" << sfx0 << "_raw_ms\": " << or0.raw_ms
               << ", \"opp_rank_gs" << sfx0 << "_to\": " << (or0.to ? "true" : "false")
               << ", \"sweep_csr_gs" << sfx0 << "_ms\": " << sc0.ms << ", \"sweep_csr_gs" << sfx0 << "_raw_ms\": " << sc0.raw_ms
               << ", \"sweep_csr_gs" << sfx0 << "_to\": " << (sc0.to ? "true" : "false")
               << ", \"sweep_csr_gs" << sfx0 << "_edge_cap_abort\": " << (sc0.ecap ? "true" : "false")
               << ", \"fs_wedge_gs" << sfx1 << "_ms\": " << fs1.ms << ", \"fs_wedge_gs" << sfx1 << "_raw_ms\": " << fs1.raw_ms
               << ", \"fs_wedge_gs" << sfx1 << "_to\": " << (fs1.to ? "true" : "false")
               << ", \"opp_rank_gs" << sfx1 << "_ms\": " << or1.ms << ", \"opp_rank_gs" << sfx1 << "_raw_ms\": " << or1.raw_ms
               << ", \"opp_rank_gs" << sfx1 << "_to\": " << (or1.to ? "true" : "false")
               << ", \"sweep_csr_gs" << sfx1 << "_ms\": " << sc1.ms << ", \"sweep_csr_gs" << sfx1 << "_raw_ms\": " << sc1.raw_ms
               << ", \"sweep_csr_gs" << sfx1 << "_to\": " << (sc1.to ? "true" : "false")
               << ", \"sweep_csr_gs" << sfx1 << "_edge_cap_abort\": " << (sc1.ecap ? "true" : "false")
               << ", \"fs_wedge_gs" << sfx2 << "_ms\": " << fs2.ms << ", \"fs_wedge_gs" << sfx2 << "_raw_ms\": " << fs2.raw_ms
               << ", \"fs_wedge_gs" << sfx2 << "_to\": " << (fs2.to ? "true" : "false")
               << ", \"opp_rank_gs" << sfx2 << "_ms\": " << or2.ms << ", \"opp_rank_gs" << sfx2 << "_raw_ms\": " << or2.raw_ms
               << ", \"opp_rank_gs" << sfx2 << "_to\": " << (or2.to ? "true" : "false")
               << ", \"sweep_csr_gs" << sfx2 << "_ms\": " << sc2.ms << ", \"sweep_csr_gs" << sfx2 << "_raw_ms\": " << sc2.raw_ms
               << ", \"sweep_csr_gs" << sfx2 << "_to\": " << (sc2.to ? "true" : "false")
               << ", \"sweep_csr_gs" << sfx2 << "_edge_cap_abort\": " << (sc2.ecap ? "true" : "false") << "}";
        }
    }
    jf << "\n  ]\n}\n";
    jf.close();
    std::cout << "Wrote synth10m JSON to " << out_json << "\n";
    return 0;
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cerr << "Usage:\n"
                      << "  bench_v3 check [<n_min> <c_w> <c_o> <c_p>] <gbin_path>\n"
                      << "  bench_v3 calibrate [--src-dir <dir>] [--split <name>] <out_json> <gbin1> [gbin2 ...]\n"
                      << "  bench_v3 run [--timeout <sec>] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <out_json> <gbin1> [gbin2 ...]\n"
                      << "  bench_v3 synth [--timeout <sec>] [--ns <csv>] [--ds <csv>] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <out_json>\n"
                      << "  bench_v3 scale64 [--threads 1,2,4,8,16,32,64] [--reps 3] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <timeout_sec> <out_json> <spec1> ...\n"
                      << "  bench_v3 base60 [--reps 3] [--mt-threads 16] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <timeout_sec> <out_json> <spec1> ...\n"
                      << "  bench_v3 synth10m [--ns <csv>] [--ds <csv>] [--threads 1,16,64] [--src-dir <dir>] <n_min> <c_w> <c_o> <c_p> <timeout_sec> <out_json>\n";
            return 1;
        }
        std::string cmd = argv[1];
        if (cmd == "check") return cmd_check(argc, argv);
        if (cmd == "rss_probe") return cmd_rss_probe(argc, argv);
        if (cmd == "calibrate") return cmd_calibrate(argc, argv);
        if (cmd == "run") return cmd_run(argc, argv);
        if (cmd == "synth") return cmd_synth(argc, argv);
        if (cmd == "scale64") return cmd_scale64(argc, argv);
        if (cmd == "base60") return cmd_base60(argc, argv);
        if (cmd == "synth10m") return cmd_synth10m(argc, argv);
        die("Unknown command: " + cmd);
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
}
