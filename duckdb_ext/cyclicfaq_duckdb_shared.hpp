#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine_v3.hpp"

namespace cyclicfaq_duckdb {

struct StageTimingProfile {
    int64_t rows_in = 0;
    int32_t active_groups = 0;
    __int128 total_c4 = 0;
    int64_t global_trop = 0;
    uint64_t c4_hash = 1469598103934665603ULL;
    uint64_t trop_hash = 1469598103934665603ULL;
    double duckdb_scan_ms = 0.0;
    double datachunk_ingest_ms = 0.0;
    double cyclicfaq_core_ms = 0.0;
    double emit_ms = 0.0;
    double internal_total_ms = 0.0;
    int threads = 1;
    bool pure_mode = false;
};

inline std::mutex& profile_mutex() {
    static std::mutex m;
    return m;
}

inline StageTimingProfile& last_profile_storage() {
    static StageTimingProfile p;
    return p;
}

inline void save_last_profile(const StageTimingProfile& p) {
    std::lock_guard<std::mutex> lk(profile_mutex());
    last_profile_storage() = p;
}

inline StageTimingProfile load_last_profile() {
    std::lock_guard<std::mutex> lk(profile_mutex());
    return last_profile_storage();
}

inline std::string sql_escape_single_quotes(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char ch : s) {
        if (ch == '\'') out += "''";
        else out.push_back(ch);
    }
    return out;
}

inline std::string sql_quote_ident(const std::string& ident) {
    std::string out = "\"";
    for (char ch : ident) {
        if (ch == '"') out += "\"\"";
        else out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

struct RawTuple {
    int32_t grp;
    int32_t s;
    int32_t e;
    int32_t id;
    int64_t w;
};

struct FastColumnarIngest {
    std::array<std::vector<RawTuple>, 4> roles;

    inline void reserve_role_extra(int8_t role4, size_t extra) {
        auto& v = roles[(size_t)role4];
        size_t need = v.size() + extra;
        if (need > v.capacity()) {
            size_t grow = std::max(need, v.capacity() ? v.capacity() * 2 : (size_t)1024);
            v.reserve(grow);
        }
    }

    inline void add_row(int32_t grp_id, int32_t s, int32_t e, int64_t w, int8_t role4, int32_t row_id) {
        roles[(size_t)role4].push_back(RawTuple{grp_id, s, e, row_id, w});
    }

    void finalize_to_groups(std::vector<cyclicfaq_v3::GroupData>& groups) {
        groups.clear();
        struct GrpMeta {
            int32_t grp_id = 0;
            int64_t max_dur = 0;
            std::array<int32_t, 4> cnt = {0, 0, 0, 0};
        };
        // Open-addressed hash table with INT64_MIN empty sentinel (disjoint from all int32_t keys)
        static constexpr int64_t EMPTY_KEY = std::numeric_limits<int64_t>::min();
        size_t cap = 1024;
        std::vector<int64_t> ht_keys(cap, EMPTY_KEY);
        std::vector<int32_t> ht_vals(cap, -1);
        std::vector<GrpMeta> meta;
        meta.reserve(512);

        auto hash32 = [](uint32_t x) -> size_t {
            x ^= x >> 16;
            x *= 0x7feb352dU;
            x ^= x >> 15;
            x *= 0x846ca68bU;
            x ^= x >> 16;
            return (size_t)x;
        };

        auto rehash = [&](size_t new_cap) {
            std::vector<int64_t> nk(new_cap, EMPTY_KEY);
            std::vector<int32_t> nv(new_cap, -1);
            const size_t mask = new_cap - 1;
            for (size_t i = 0; i < ht_keys.size(); ++i) {
                if (ht_keys[i] == EMPTY_KEY) continue;
                size_t pos = hash32((uint32_t)(int32_t)ht_keys[i]) & mask;
                while (nk[pos] != EMPTY_KEY) pos = (pos + 1) & mask;
                nk[pos] = ht_keys[i];
                nv[pos] = ht_vals[i];
            }
            ht_keys.swap(nk);
            ht_vals.swap(nv);
            cap = new_cap;
        };

        std::array<std::vector<int32_t>, 4> row_gi;
        int64_t last_grp = EMPTY_KEY;
        int32_t last_gi = -1;

        for (int r = 0; r < 4; ++r) {
            const auto& vec = roles[r];
            row_gi[r].resize(vec.size());
            for (size_t i = 0; i < vec.size(); ++i) {
                const auto& t = vec[i];
                int32_t gi = -1;
                if ((int64_t)t.grp == last_grp) {
                    gi = last_gi;
                } else {
                    if ((meta.size() + 1) * 2 >= cap) rehash(cap * 2);
                    const size_t mask = cap - 1;
                    size_t pos = hash32((uint32_t)t.grp) & mask;
                    const int64_t key = (int64_t)t.grp;
                    while (ht_keys[pos] != EMPTY_KEY && ht_keys[pos] != key) {
                        pos = (pos + 1) & mask;
                    }
                    if (ht_keys[pos] == EMPTY_KEY) {
                        gi = (int32_t)meta.size();
                        ht_keys[pos] = key;
                        ht_vals[pos] = gi;
                        GrpMeta gm;
                        gm.grp_id = t.grp;
                        meta.push_back(gm);
                    } else {
                        gi = ht_vals[pos];
                    }
                    last_grp = key;
                    last_gi = gi;
                }
                row_gi[r][i] = gi;
                meta[gi].cnt[r]++;
                int64_t d64 = (int64_t)t.e - (int64_t)t.s;
                if (d64 > meta[gi].max_dur) meta[gi].max_dur = d64;
            }
        }

        const size_t G = meta.size();
        if (G == 0) return;

        std::vector<int32_t> order(G);
        for (size_t i = 0; i < G; ++i) order[i] = (int32_t)i;
        std::sort(order.begin(), order.end(), [&](int32_t a, int32_t b) {
            return meta[a].grp_id < meta[b].grp_id;
        });

        std::vector<int32_t> remap(G);
        groups.resize(G);
        for (size_t new_gi = 0; new_gi < G; ++new_gi) {
            int32_t old_gi = order[new_gi];
            remap[old_gi] = (int32_t)new_gi;
            const auto& gm = meta[old_gi];
            auto& gd = groups[new_gi];
            gd.grp_id = gm.grp_id;
            gd.max_dur = gm.max_dur;
            gd.total_n = gm.cnt[0] + gm.cnt[1] + gm.cnt[2] + gm.cnt[3];
            for (int r = 0; r < 4; ++r) {
                if (gm.cnt[r] > 0) gd.r4[r].reserve((size_t)gm.cnt[r]);
            }
        }

        for (int r = 0; r < 4; ++r) {
            const auto& vec = roles[r];
            const auto& rgi = row_gi[r];
            for (size_t i = 0; i < vec.size(); ++i) {
                const auto& t = vec[i];
                groups[remap[rgi[i]]].r4[r].push_back(cyclicfaq_v3::Iv{t.s, t.e, t.id, t.w});
            }
            std::vector<RawTuple>().swap(roles[r]);
        }
    }
};

inline bool ingest_query_relation(
    duckdb_connection con,
    const std::string& sql,
    int8_t role4,
    FastColumnarIngest& input,
    int32_t& row_id_counter,
    int64_t& rows_in_out,
    double& scan_ms_out,
    double& ingest_ms_out,
    std::string& err_out
) {
    duckdb_prepared_statement stmt = nullptr;
    double tp0 = cyclicfaq_v3::wall_ms();
    if (duckdb_prepare(con, sql.c_str(), &stmt) == DuckDBError) {
        const char* e = stmt ? duckdb_prepare_error(stmt) : nullptr;
        err_out = e ? std::string(e) : ("duckdb_prepare failed on: " + sql);
        if (stmt) duckdb_destroy_prepare(&stmt);
        scan_ms_out += (cyclicfaq_v3::wall_ms() - tp0);
        return false;
    }

    duckdb_result res;
    std::memset(&res, 0, sizeof(res));
    duckdb_state qst = duckdb_execute_prepared_streaming(stmt, &res);
    scan_ms_out += (cyclicfaq_v3::wall_ms() - tp0);
    if (qst == DuckDBError) {
        const char* e = duckdb_result_error(&res);
        err_out = e ? std::string(e) : ("duckdb_execute_prepared_streaming failed on: " + sql);
        duckdb_destroy_result(&res);
        duckdb_destroy_prepare(&stmt);
        return false;
    }

    if (duckdb_column_count(&res) != 4 ||
        duckdb_column_type(&res, 0) != DUCKDB_TYPE_INTEGER ||
        duckdb_column_type(&res, 1) != DUCKDB_TYPE_INTEGER ||
        duckdb_column_type(&res, 2) != DUCKDB_TYPE_INTEGER ||
        duckdb_column_type(&res, 3) != DUCKDB_TYPE_BIGINT) {
        err_out = "Unexpected schema from relation query (expected INTEGER grp,s,e, BIGINT w)";
        duckdb_destroy_result(&res);
        duckdb_destroy_prepare(&stmt);
        return false;
    }

    duckdb_data_chunk active_chunk = nullptr;
    try {
        while (true) {
            double tf0 = cyclicfaq_v3::wall_ms();
            active_chunk = duckdb_fetch_chunk(res);
            scan_ms_out += (cyclicfaq_v3::wall_ms() - tf0);
            if (!active_chunk) break;

            double ti0 = cyclicfaq_v3::wall_ms();
            idx_t n_rows = duckdb_data_chunk_get_size(active_chunk);
            if (n_rows > 0) {
                input.reserve_role_extra(role4, (size_t)n_rows);
                duckdb_vector v_grp = duckdb_data_chunk_get_vector(active_chunk, 0);
                duckdb_vector v_s   = duckdb_data_chunk_get_vector(active_chunk, 1);
                duckdb_vector v_e   = duckdb_data_chunk_get_vector(active_chunk, 2);
                duckdb_vector v_w   = duckdb_data_chunk_get_vector(active_chunk, 3);

                const int32_t* p_grp = (const int32_t*)duckdb_vector_get_data(v_grp);
                const int32_t* p_s   = (const int32_t*)duckdb_vector_get_data(v_s);
                const int32_t* p_e   = (const int32_t*)duckdb_vector_get_data(v_e);
                const int64_t* p_w   = (const int64_t*)duckdb_vector_get_data(v_w);

                uint64_t* val_grp = duckdb_vector_get_validity(v_grp);
                uint64_t* val_s   = duckdb_vector_get_validity(v_s);
                uint64_t* val_e   = duckdb_vector_get_validity(v_e);
                uint64_t* val_w   = duckdb_vector_get_validity(v_w);

                if (!val_grp && !val_s && !val_e && !val_w) {
                    for (idx_t i = 0; i < n_rows; ++i) {
                        if (p_e[i] > p_s[i]) {
                            input.add_row(p_grp[i], p_s[i], p_e[i], p_w[i], role4, row_id_counter++);
                            rows_in_out++;
                        }
                    }
                } else {
                    for (idx_t i = 0; i < n_rows; ++i) {
                        if ((val_grp && !duckdb_validity_row_is_valid(val_grp, i)) ||
                            (val_s   && !duckdb_validity_row_is_valid(val_s, i))   ||
                            (val_e   && !duckdb_validity_row_is_valid(val_e, i))   ||
                            (val_w   && !duckdb_validity_row_is_valid(val_w, i))) {
                            continue;
                        }
                        if (p_e[i] > p_s[i]) {
                            input.add_row(p_grp[i], p_s[i], p_e[i], p_w[i], role4, row_id_counter++);
                            rows_in_out++;
                        }
                    }
                }
            }
            duckdb_destroy_data_chunk(&active_chunk);
            active_chunk = nullptr;
            ingest_ms_out += (cyclicfaq_v3::wall_ms() - ti0);
        }
    } catch (const std::exception& ex) {
        if (active_chunk) duckdb_destroy_data_chunk(&active_chunk);
        err_out = std::string("CyclicFAQ ingest exception: ") + ex.what();
        duckdb_destroy_result(&res);
        duckdb_destroy_prepare(&stmt);
        return false;
    } catch (...) {
        if (active_chunk) duckdb_destroy_data_chunk(&active_chunk);
        err_out = "CyclicFAQ ingest exception: unknown non-standard error";
        duckdb_destroy_result(&res);
        duckdb_destroy_prepare(&stmt);
        return false;
    }

    const char* stream_err = duckdb_result_error(&res);
    if (stream_err != nullptr && stream_err[0] != '\0') {
        err_out = std::string(stream_err);
        duckdb_destroy_result(&res);
        duckdb_destroy_prepare(&stmt);
        return false;
    }

    duckdb_destroy_result(&res);
    duckdb_destroy_prepare(&stmt);
    return true;
}

inline bool ingest_gbin_direct(
    const std::string& gpath,
    FastColumnarIngest& input,
    int64_t& rows_in_out,
    double& scan_ms_out,
    double& ingest_ms_out,
    std::string& err_out
) {
    double t0 = cyclicfaq_v3::wall_ms();
    FILE* f = std::fopen(gpath.c_str(), "rb");
    if (!f) {
        err_out = "Cannot open gbin: " + gpath;
        return false;
    }
    int32_t n = 0;
    if (std::fread(&n, 4, 1, f) != 1 || n < 0) {
        std::fclose(f);
        err_out = "Invalid header in gbin: " + gpath;
        return false;
    }
    std::vector<int32_t> grp(n), s(n), e(n);
    std::vector<int64_t> w(n);
    std::vector<int8_t> r4(n);
    if (std::fread(grp.data(), 4, (size_t)n, f) != (size_t)n ||
        std::fread(s.data(),   4, (size_t)n, f) != (size_t)n ||
        std::fread(e.data(),   4, (size_t)n, f) != (size_t)n ||
        std::fread(w.data(),   8, (size_t)n, f) != (size_t)n ||
        std::fread(r4.data(),  1, (size_t)n, f) != (size_t)n) {
        std::fclose(f);
        err_out = "Truncated payload in gbin: " + gpath;
        return false;
    }
    std::fclose(f);
    scan_ms_out += (cyclicfaq_v3::wall_ms() - t0);

    double ti0 = cyclicfaq_v3::wall_ms();
    std::array<size_t, 4> role_cnt = {0, 0, 0, 0};
    for (int32_t i = 0; i < n; ++i) {
        if (e[i] > s[i] && r4[i] >= 0 && r4[i] < 4) role_cnt[(size_t)r4[i]]++;
    }
    for (int r = 0; r < 4; ++r) {
        if (role_cnt[r] > 0) input.reserve_role_extra((int8_t)r, role_cnt[r]);
    }
    for (int32_t i = 0; i < n; ++i) {
        if (e[i] > s[i] && r4[i] >= 0 && r4[i] < 4) {
            input.add_row(grp[i], s[i], e[i], w[i], r4[i], i);
            rows_in_out++;
        }
    }
    ingest_ms_out += (cyclicfaq_v3::wall_ms() - ti0);
    return true;
}

struct C4EmitRow {
    int32_t grp;
    __int128 c4;
    int64_t max_w;
};

struct C4ExecState {
    std::vector<C4EmitRow> rows;
    size_t offset = 0;
    std::vector<idx_t> proj_cols;
    bool need_grp = true;
    bool need_c4 = true;
    bool need_max_w = true;
    StageTimingProfile profile;
};

inline void init_projection(duckdb_init_info info, C4ExecState* state) {
    idx_t n_proj = duckdb_init_get_column_count(info);
    state->proj_cols.clear();
    state->proj_cols.reserve((size_t)n_proj);
    state->need_grp = false;
    state->need_c4 = false;
    state->need_max_w = false;
    for (idx_t j = 0; j < n_proj; ++j) {
        idx_t cid = duckdb_init_get_column_index(info, j);
        state->proj_cols.push_back(cid);
        if (cid == 0) state->need_grp = true;
        else if (cid == 1) state->need_c4 = true;
        else if (cid == 2) state->need_max_w = true;
    }
}

inline bool finalize_and_solve(
    FastColumnarIngest& input,
    int threads,
    bool pure_mode,
    const cyclicfaq_v3::CostModelParams& params,
    int64_t rows_in,
    double scan_ms,
    double ingest_ms,
    C4ExecState* state,
    std::string& err_out
) {
    try {
        double tf0 = cyclicfaq_v3::wall_ms();
        std::vector<cyclicfaq_v3::GroupData> groups;
        input.finalize_to_groups(groups);
        ingest_ms += (cyclicfaq_v3::wall_ms() - tf0);

        double tc0 = cyclicfaq_v3::wall_ms();
        const bool count_only = !state->need_max_w;
        cyclicfaq_v3::BatchSolveOutput out = cyclicfaq_v3::solve_c4_batch(
            groups, pure_mode, threads, params, count_only
        );
        double core_ms = cyclicfaq_v3::wall_ms() - tc0;

        state->rows.reserve((size_t)out.active_c4_groups);
        for (size_t i = 0; i < out.grp_ids.size(); ++i) {
            if (out.c4_counts[i] > 0) {
                state->rows.push_back(C4EmitRow{
                    out.grp_ids[i],
                    out.c4_counts[i],
                    (!count_only && state->need_max_w && out.trop_max[i].ok) ? out.trop_max[i].val : 0,
                });
            }
        }

        state->profile.rows_in = rows_in;
        state->profile.active_groups = out.active_c4_groups;
        state->profile.total_c4 = out.total_c4;
        state->profile.global_trop = (!count_only && out.global_trop.ok) ? out.global_trop.val : 0;
        state->profile.c4_hash = out.c4_hash;
        state->profile.trop_hash = out.trop_hash;
        state->profile.duckdb_scan_ms = scan_ms;
        state->profile.datachunk_ingest_ms = ingest_ms;
        state->profile.cyclicfaq_core_ms = core_ms;
        state->profile.emit_ms = 0.0;
        state->profile.internal_total_ms = scan_ms + ingest_ms + core_ms;
        state->profile.threads = threads;
        state->profile.pure_mode = pure_mode;
        save_last_profile(state->profile);
        return true;
    } catch (const std::exception& ex) {
        err_out = std::string("CyclicFAQ engine exception: ") + ex.what();
        return false;
    } catch (...) {
        err_out = "CyclicFAQ engine exception: unknown non-standard error";
        return false;
    }
}

inline void emit_c4_chunk(C4ExecState* state, duckdb_data_chunk output) {
    double te0 = cyclicfaq_v3::wall_ms();
    const size_t vec_sz = (size_t)duckdb_vector_size();
    if (state->offset >= state->rows.size()) {
        duckdb_data_chunk_set_size(output, 0);
        state->profile.emit_ms += (cyclicfaq_v3::wall_ms() - te0);
        state->profile.internal_total_ms =
            state->profile.duckdb_scan_ms + state->profile.datachunk_ingest_ms +
            state->profile.cyclicfaq_core_ms + state->profile.emit_ms;
        save_last_profile(state->profile);
        return;
    }

    size_t rem = state->rows.size() - state->offset;
    size_t cnt = (rem < vec_sz) ? rem : vec_sz;

    idx_t out_cols = duckdb_data_chunk_get_column_count(output);
    size_t n_emit = std::min((size_t)out_cols, state->proj_cols.size());
    for (size_t j = 0; j < n_emit; ++j) {
        idx_t cid = state->proj_cols[j];
        duckdb_vector vec = duckdb_data_chunk_get_vector(output, (idx_t)j);
        if (cid == 0) {
            int32_t* out_grp = (int32_t*)duckdb_vector_get_data(vec);
            for (size_t i = 0; i < cnt; ++i) {
                out_grp[i] = state->rows[state->offset + i].grp;
            }
        } else if (cid == 1) {
            duckdb_hugeint* out_c4 = (duckdb_hugeint*)duckdb_vector_get_data(vec);
            for (size_t i = 0; i < cnt; ++i) {
                __int128 v = state->rows[state->offset + i].c4;
                out_c4[i].lower = (uint64_t)v;
                out_c4[i].upper = (int64_t)(v >> 64);
            }
        } else if (cid == 2) {
            int64_t* out_w = (int64_t*)duckdb_vector_get_data(vec);
            for (size_t i = 0; i < cnt; ++i) {
                out_w[i] = state->rows[state->offset + i].max_w;
            }
        } else {
            int64_t* out_v = (int64_t*)duckdb_vector_get_data(vec);
            for (size_t i = 0; i < cnt; ++i) {
                out_v[i] = (int64_t)(state->offset + i);
            }
        }
    }
    state->offset += cnt;
    duckdb_data_chunk_set_size(output, (idx_t)cnt);

    state->profile.emit_ms += (cyclicfaq_v3::wall_ms() - te0);
    state->profile.internal_total_ms =
        state->profile.duckdb_scan_ms + state->profile.datachunk_ingest_ms +
        state->profile.cyclicfaq_core_ms + state->profile.emit_ms;
    save_last_profile(state->profile);
}

inline void add_c4_output_columns(duckdb_bind_info info) {
    duckdb_logical_type t_int = duckdb_create_logical_type(DUCKDB_TYPE_INTEGER);
    duckdb_logical_type t_huge = duckdb_create_logical_type(DUCKDB_TYPE_HUGEINT);
    duckdb_logical_type t_big = duckdb_create_logical_type(DUCKDB_TYPE_BIGINT);
    duckdb_bind_add_result_column(info, "grp", t_int);
    duckdb_bind_add_result_column(info, "c4", t_huge);
    duckdb_bind_add_result_column(info, "max_w", t_big);
    duckdb_destroy_logical_type(&t_int);
    duckdb_destroy_logical_type(&t_huge);
    duckdb_destroy_logical_type(&t_big);
}

inline std::string extract_varchar_param(duckdb_bind_info info, idx_t idx) {
    duckdb_value val = duckdb_bind_get_parameter(info, idx);
    char* cstr = duckdb_get_varchar(val);
    std::string out = cstr ? std::string(cstr) : "";
    if (cstr) duckdb_free(cstr);
    duckdb_destroy_value(&val);
    return out;
}

inline void extract_named_options(
    duckdb_bind_info info,
    int& threads_out,
    bool& pure_out,
    cyclicfaq_v3::CostModelParams& params_out
) {
    duckdb_value tv = duckdb_bind_get_named_parameter(info, "threads");
    if (tv) {
        if (!duckdb_is_null_value(tv)) {
            int32_t t = duckdb_get_int32(tv);
            if (t >= 1 && t <= 64) threads_out = t;
        }
        duckdb_destroy_value(&tv);
    }
    duckdb_value pv = duckdb_bind_get_named_parameter(info, "pure");
    if (pv) {
        if (!duckdb_is_null_value(pv)) {
            pure_out = duckdb_get_bool(pv);
        }
        duckdb_destroy_value(&pv);
    }
    auto get_i32_opt = [&](const char* nm, int32_t& dst) {
        duckdb_value v = duckdb_bind_get_named_parameter(info, nm);
        if (v) {
            if (!duckdb_is_null_value(v)) dst = duckdb_get_int32(v);
            duckdb_destroy_value(&v);
        }
    };
    auto get_dbl_opt = [&](const char* nm, double& dst) {
        duckdb_value v = duckdb_bind_get_named_parameter(info, nm);
        if (v) {
            if (!duckdb_is_null_value(v)) dst = duckdb_get_double(v);
            duckdb_destroy_value(&v);
        }
    };
    get_i32_opt("n_min", params_out.n_min);
    get_dbl_opt("c_wedge", params_out.c_wedge);
    get_dbl_opt("c_opp", params_out.c_opp);
    get_dbl_opt("c_pure", params_out.c_pure);
}

inline void add_c4_named_options(duckdb_table_function tf) {
    duckdb_logical_type t_int = duckdb_create_logical_type(DUCKDB_TYPE_INTEGER);
    duckdb_logical_type t_bool = duckdb_create_logical_type(DUCKDB_TYPE_BOOLEAN);
    duckdb_logical_type t_dbl = duckdb_create_logical_type(DUCKDB_TYPE_DOUBLE);
    duckdb_table_function_add_named_parameter(tf, "threads", t_int);
    duckdb_table_function_add_named_parameter(tf, "pure", t_bool);
    duckdb_table_function_add_named_parameter(tf, "n_min", t_int);
    duckdb_table_function_add_named_parameter(tf, "c_wedge", t_dbl);
    duckdb_table_function_add_named_parameter(tf, "c_opp", t_dbl);
    duckdb_table_function_add_named_parameter(tf, "c_pure", t_dbl);
    duckdb_destroy_logical_type(&t_int);
    duckdb_destroy_logical_type(&t_bool);
    duckdb_destroy_logical_type(&t_dbl);
}

} // namespace cyclicfaq_duckdb
