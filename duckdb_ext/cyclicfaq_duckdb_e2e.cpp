#include "duckdb.h"
#include "cyclicfaq_duckdb_shared.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace cyclicfaq_duckdb;

namespace {

struct LiveExtra {
    duckdb_database db = nullptr;
    int is_parquet = 0;
};

struct LiveTableBindData {
    std::string tables[4];
    int threads = 1;
    bool pure = false;
    bool is_parquet = false;
    cyclicfaq_v3::CostModelParams params;
};

template <typename T>
void del_cb(void* ptr) {
    delete static_cast<T*>(ptr);
}

void live_bind(duckdb_bind_info info) {
    if (duckdb_bind_get_parameter_count(info) != 4) {
        duckdb_bind_set_error(info, "cyclicfaq_c4 expects 4 table names or parquet paths");
        return;
    }
    auto* bd = new LiveTableBindData();
    for (idx_t i = 0; i < 4; ++i) {
        bd->tables[i] = extract_varchar_param(info, i);
        if (bd->tables[i].empty()) {
            delete bd;
            duckdb_bind_set_error(info, "Empty relation argument");
            return;
        }
    }
    extract_named_options(info, bd->threads, bd->pure, bd->params);
    const auto* extra = static_cast<const LiveExtra*>(duckdb_bind_get_extra_info(info));
    bd->is_parquet = (extra != nullptr && extra->is_parquet == 1);
    add_c4_output_columns(info);
    duckdb_bind_set_bind_data(info, bd, del_cb<LiveTableBindData>);
}

void live_pq_bind(duckdb_bind_info info) {
    if (duckdb_bind_get_parameter_count(info) != 4) {
        duckdb_bind_set_error(info, "cyclicfaq_c4_parquet expects 4 parquet paths");
        return;
    }
    auto* bd = new LiveTableBindData();
    for (idx_t i = 0; i < 4; ++i) {
        bd->tables[i] = extract_varchar_param(info, i);
        if (bd->tables[i].empty()) {
            delete bd;
            duckdb_bind_set_error(info, "Empty parquet argument");
            return;
        }
    }
    extract_named_options(info, bd->threads, bd->pure, bd->params);
    bd->is_parquet = true;
    add_c4_output_columns(info);
    duckdb_bind_set_bind_data(info, bd, del_cb<LiveTableBindData>);
}

void live_init(duckdb_init_info info) {
    const auto* bd = static_cast<const LiveTableBindData*>(duckdb_init_get_bind_data(info));
    const auto* extra = static_cast<const LiveExtra*>(duckdb_init_get_extra_info(info));
    duckdb_init_set_max_threads(info, 1);

    if (!extra || !extra->db) {
        duckdb_init_set_error(info, "Missing live duckdb_database handle");
        return;
    }
    duckdb_connection scan_con = nullptr;
    if (duckdb_connect(extra->db, &scan_con) == DuckDBError) {
        duckdb_init_set_error(info, "duckdb_connect on live database failed");
        return;
    }

    FastColumnarIngest input;
    int32_t row_id = 0;
    int64_t rows_in = 0;
    double scan_ms = 0.0;
    double ingest_ms = 0.0;
    std::string err;

    auto* st = new C4ExecState();
    init_projection(info, st);
    for (int r = 0; r < 4; ++r) {
        std::string sql;
        if (bd->is_parquet) {
            sql = "SELECT CAST(grp AS INTEGER), CAST(s AS INTEGER), CAST(e AS INTEGER), CAST(w AS BIGINT) "
                  "FROM read_parquet('" + sql_escape_single_quotes(bd->tables[r]) + "') "
                  "WHERE CAST(e AS INTEGER) > CAST(s AS INTEGER) AND CAST(w AS BIGINT) IS NOT NULL";
        } else {
            sql = "SELECT CAST(grp AS INTEGER), CAST(s AS INTEGER), CAST(e AS INTEGER), CAST(w AS BIGINT) "
                  "FROM " + sql_quote_ident(bd->tables[r]) +
                  " WHERE CAST(e AS INTEGER) > CAST(s AS INTEGER) AND CAST(w AS BIGINT) IS NOT NULL";
        }
        if (!ingest_query_relation(scan_con, sql, (int8_t)r, input, row_id, rows_in, scan_ms, ingest_ms, err)) {
            delete st;
            duckdb_disconnect(&scan_con);
            duckdb_init_set_error(info, err.c_str());
            return;
        }
    }
    duckdb_disconnect(&scan_con);

    if (!finalize_and_solve(input, bd->threads, bd->pure, bd->params, rows_in, scan_ms, ingest_ms, st, err)) {
        delete st;
        duckdb_init_set_error(info, err.c_str());
        return;
    }
    duckdb_init_set_init_data(info, st, del_cb<C4ExecState>);
}

void live_exec(duckdb_function_info info, duckdb_data_chunk output) {
    auto* st = static_cast<C4ExecState*>(duckdb_function_get_init_data(info));
    emit_c4_chunk(st, output);
}

bool exec_sql_ignore(duckdb_connection con, const std::string& sql, std::string& err) {
    duckdb_result res;
    std::memset(&res, 0, sizeof(res));
    if (duckdb_query(con, sql.c_str(), &res) == DuckDBError) {
        const char* e = duckdb_result_error(&res);
        err = e ? std::string(e) : ("SQL error: " + sql);
        duckdb_destroy_result(&res);
        return false;
    }
    duckdb_destroy_result(&res);
    return true;
}

bool load_gbin_into_duckdb_tables(duckdb_connection con, const std::string& gpath, std::string& err) {
    FILE* f = std::fopen(gpath.c_str(), "rb");
    if (!f) { err = "Cannot open " + gpath; return false; }
    int32_t n = 0;
    if (std::fread(&n, 4, 1, f) != 1 || n < 0) { std::fclose(f); err = "Bad gbin header"; return false; }
    std::vector<int32_t> grp(n), s(n), e(n);
    std::vector<int64_t> w(n);
    std::vector<int8_t> r4(n);
    if (std::fread(grp.data(), 4, (size_t)n, f) != (size_t)n ||
        std::fread(s.data(),   4, (size_t)n, f) != (size_t)n ||
        std::fread(e.data(),   4, (size_t)n, f) != (size_t)n ||
        std::fread(w.data(),   8, (size_t)n, f) != (size_t)n ||
        std::fread(r4.data(),  1, (size_t)n, f) != (size_t)n) {
        std::fclose(f); err = "Truncated gbin"; return false;
    }
    std::fclose(f);

    duckdb_appender apps[4] = {nullptr, nullptr, nullptr, nullptr};
    for (int r = 0; r < 4; ++r) {
        std::string tname = "r" + std::to_string(r);
        if (!exec_sql_ignore(con, "CREATE TABLE " + tname + " (grp INTEGER, s INTEGER, e INTEGER, w BIGINT)", err)) {
            return false;
        }
        if (duckdb_appender_create(con, nullptr, tname.c_str(), &apps[r]) == DuckDBError) {
            err = "duckdb_appender_create failed for " + tname;
            for (int k = 0; k < r; ++k) duckdb_appender_destroy(&apps[k]);
            return false;
        }
    }

    for (int32_t i = 0; i < n; ++i) {
        int r = (int)r4[i];
        if (r < 0 || r >= 4) continue;
        duckdb_appender_begin_row(apps[r]);
        duckdb_append_int32(apps[r], grp[i]);
        duckdb_append_int32(apps[r], s[i]);
        duckdb_append_int32(apps[r], e[i]);
        duckdb_append_int64(apps[r], w[i]);
        duckdb_appender_end_row(apps[r]);
    }
    for (int r = 0; r < 4; ++r) {
        duckdb_appender_flush(apps[r]);
        duckdb_appender_close(apps[r]);
        duckdb_appender_destroy(&apps[r]);
    }
    return true;
}

void register_live_tf(duckdb_connection con, const char* name, LiveExtra* extra, bool is_pq) {
    duckdb_table_function tf = duckdb_create_table_function();
    duckdb_table_function_set_name(tf, name);
    duckdb_logical_type t_str = duckdb_create_logical_type(DUCKDB_TYPE_VARCHAR);
    for (int i = 0; i < 4; ++i) duckdb_table_function_add_parameter(tf, t_str);
    duckdb_destroy_logical_type(&t_str);
    add_c4_named_options(tf);
    duckdb_table_function_supports_projection_pushdown(tf, true);
    duckdb_table_function_set_extra_info(tf, extra, nullptr);
    duckdb_table_function_set_bind(tf, is_pq ? live_pq_bind : live_bind);
    duckdb_table_function_set_init(tf, live_init);
    duckdb_table_function_set_function(tf, live_exec);
    duckdb_register_table_function(con, tf);
    duckdb_destroy_table_function(&tf);
}

std::string to_str_i128(__int128 x) {
    if (x == 0) return "0";
    bool neg = x < 0;
    unsigned __int128 u = neg ? (unsigned __int128)(-(x + 1)) + 1u : (unsigned __int128)x;
    std::string s;
    while (u > 0) {
        s.push_back((char)('0' + (int)(u % 10)));
        u /= 10;
    }
    if (neg) s.push_back('-');
    std::reverse(s.begin(), s.end());
    return s;
}

} // namespace

int main(int argc, char** argv) {
    std::string mode = "gbin_table";
    std::string gpath;
    std::string ppaths[4];
    int threads = 1;
    int host_threads = -1;
    bool pure = false;
    cyclicfaq_v3::CostModelParams cmp;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--mode" && i + 1 < argc) mode = argv[++i];
        else if (a == "--gpath" && i + 1 < argc) gpath = argv[++i];
        else if (a == "--p0" && i + 1 < argc) ppaths[0] = argv[++i];
        else if (a == "--p1" && i + 1 < argc) ppaths[1] = argv[++i];
        else if (a == "--p2" && i + 1 < argc) ppaths[2] = argv[++i];
        else if (a == "--p3" && i + 1 < argc) ppaths[3] = argv[++i];
        else if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--host-threads" && i + 1 < argc) host_threads = std::atoi(argv[++i]);
        else if (a == "--pure") pure = true;
        else if (a == "--n-min" && i + 1 < argc) cmp.n_min = std::atoi(argv[++i]);
        else if (a == "--c-wedge" && i + 1 < argc) cmp.c_wedge = std::atof(argv[++i]);
        else if (a == "--c-opp" && i + 1 < argc) cmp.c_opp = std::atof(argv[++i]);
        else if (a == "--c-pure" && i + 1 < argc) cmp.c_pure = std::atof(argv[++i]);
    }
    const int effective_host_threads = (host_threads > 0) ? host_threads : threads;

    duckdb_config cfg = nullptr;
    duckdb_database db = nullptr;
    duckdb_connection con = nullptr;
    if (duckdb_create_config(&cfg) == DuckDBError) return 1;
    duckdb_set_config(cfg, "threads", std::to_string(effective_host_threads).c_str());
    duckdb_set_config(cfg, "memory_limit", "12GB");
    char* open_err = nullptr;
    if (duckdb_open_ext(nullptr, &db, cfg, &open_err) == DuckDBError) {
        std::cerr << "duckdb_open_ext error: " << (open_err ? open_err : "unknown") << "\n";
        if (open_err) duckdb_free(open_err);
        duckdb_destroy_config(&cfg);
        return 1;
    }
    duckdb_destroy_config(&cfg);
    if (duckdb_connect(db, &con) == DuckDBError) {
        duckdb_close(&db);
        return 1;
    }

    LiveExtra extra_tbl{db, 0};
    LiveExtra extra_pq{db, 1};
    register_live_tf(con, "cyclicfaq_c4", &extra_tbl, false);
    register_live_tf(con, "cyclicfaq_c4_parquet", &extra_pq, true);

    std::string opts =
        "threads := " + std::to_string(threads) +
        ", pure := " + std::string(pure ? "true" : "false") +
        ", n_min := " + std::to_string(cmp.n_min) +
        ", c_wedge := " + std::to_string(cmp.c_wedge) +
        ", c_opp := " + std::to_string(cmp.c_opp) +
        ", c_pure := " + std::to_string(cmp.c_pure);

    std::string err;
    std::string query_sql;
    if (mode == "gbin_table") {
        if (gpath.empty()) { std::cerr << "Missing --gpath\n"; return 1; }
        if (!load_gbin_into_duckdb_tables(con, gpath, err)) {
            std::cerr << "load_gbin failed: " << err << "\n";
            duckdb_disconnect(&con);
            duckdb_close(&db);
            return 1;
        }
        query_sql = "SELECT grp, c4, max_w FROM cyclicfaq_c4('r0', 'r1', 'r2', 'r3', " + opts + ")";
    } else if (mode == "pq_table") {
        for (int r = 0; r < 4; ++r) {
            if (ppaths[r].empty()) { std::cerr << "Missing --p" << r << "\n"; return 1; }
            std::string sql = "CREATE TABLE r" + std::to_string(r) +
                              " AS SELECT CAST(grp AS INTEGER) AS grp, CAST(s AS INTEGER) AS s, "
                              "CAST(e AS INTEGER) AS e, CAST(w AS BIGINT) AS w FROM read_parquet('" +
                              sql_escape_single_quotes(ppaths[r]) + "')";
            if (!exec_sql_ignore(con, sql, err)) {
                std::cerr << "CREATE TABLE failed: " << err << "\n";
                duckdb_disconnect(&con);
                duckdb_close(&db);
                return 1;
            }
        }
        query_sql = "SELECT grp, c4, max_w FROM cyclicfaq_c4('r0', 'r1', 'r2', 'r3', " + opts + ")";
    } else if (mode == "parquet") {
        for (int r = 0; r < 4; ++r) {
            if (ppaths[r].empty()) { std::cerr << "Missing --p" << r << "\n"; return 1; }
        }
        query_sql = "SELECT grp, c4, max_w FROM cyclicfaq_c4_parquet('" +
                    sql_escape_single_quotes(ppaths[0]) + "', '" +
                    sql_escape_single_quotes(ppaths[1]) + "', '" +
                    sql_escape_single_quotes(ppaths[2]) + "', '" +
                    sql_escape_single_quotes(ppaths[3]) + "', " + opts + ")";
    } else {
        std::cerr << "Unknown mode: " << mode << "\n";
        return 1;
    }

    // Run end-to-end SQL query & verify output chunks
    double tw0 = cyclicfaq_v3::wall_ms();
    duckdb_result res;
    std::memset(&res, 0, sizeof(res));
    if (duckdb_query(con, query_sql.c_str(), &res) == DuckDBError) {
        const char* e = duckdb_result_error(&res);
        std::cerr << "Query failed: " << (e ? e : "unknown") << "\n";
        duckdb_destroy_result(&res);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }

    struct OutRow { int32_t grp; __int128 c4; int64_t mx; };
    std::vector<OutRow> out_rows;
    while (true) {
        duckdb_data_chunk ch = duckdb_fetch_chunk(res);
        if (!ch) break;
        idx_t n = duckdb_data_chunk_get_size(ch);
        const int32_t* p_grp = (const int32_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(ch, 0));
        const duckdb_hugeint* p_c4 = (const duckdb_hugeint*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(ch, 1));
        const int64_t* p_w = (const int64_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(ch, 2));
        for (idx_t i = 0; i < n; ++i) {
            __int128 val = ((__int128)p_c4[i].upper << 64) | (__int128)p_c4[i].lower;
            out_rows.push_back(OutRow{p_grp[i], val, p_w[i]});
        }
        duckdb_destroy_data_chunk(&ch);
    }
    const char* stream_err = duckdb_result_error(&res);
    if (stream_err != nullptr && stream_err[0] != '\0') {
        std::cerr << "Streaming fetch failed: " << stream_err << "\n";
        duckdb_destroy_result(&res);
        duckdb_disconnect(&con);
        duckdb_close(&db);
        return 1;
    }
    double sql_wall_ms = cyclicfaq_v3::wall_ms() - tw0;
    duckdb_destroy_result(&res);

    std::sort(out_rows.begin(), out_rows.end(), [](const OutRow& a, const OutRow& b) {
        return a.grp < b.grp;
    });

    uint64_t c4_hash = 1469598103934665603ULL;
    uint64_t trop_hash = 1469598103934665603ULL;
    __int128 tot_c4 = 0;
    bool has_trop = false;
    int64_t glob_trop = 0;
    int active = 0;
    for (const auto& r : out_rows) {
        if (r.c4 <= 0) continue;
        active++;
        tot_c4 += r.c4;
        if (!has_trop || r.mx > glob_trop) { glob_trop = r.mx; has_trop = true; }
        uint64_t lo = (uint64_t)r.c4;
        uint64_t hi = (uint64_t)(r.c4 >> 64);
        c4_hash ^= (uint64_t)r.grp; c4_hash *= 1099511628211ULL;
        c4_hash ^= lo; c4_hash *= 1099511628211ULL;
        c4_hash ^= hi; c4_hash *= 1099511628211ULL;
        trop_hash ^= (uint64_t)r.grp; trop_hash *= 1099511628211ULL;
        trop_hash ^= (uint64_t)r.mx; trop_hash *= 1099511628211ULL;
    }

    StageTimingProfile prof = load_last_profile();

    std::printf(
        "{\"status\":\"OK\",\"mode\":\"%s\",\"threads\":%d,\"pure\":%s,"
        "\"rows_in\":%lld,\"active_c4_groups\":%d,\"total_c4\":\"%s\",\"global_trop\":%lld,"
        "\"c4_hash\":\"%llu\",\"trop_hash\":\"%llu\","
        "\"duckdb_scan_ms\":%.3f,\"datachunk_ingest_ms\":%.3f,"
        "\"cyclicfaq_core_ms\":%.3f,\"emit_ms\":%.3f,\"sql_wall_ms\":%.3f}\n",
        mode.c_str(), threads, pure ? "true" : "false",
        (long long)prof.rows_in, active, to_str_i128(tot_c4).c_str(),
        (long long)(has_trop ? glob_trop : 0),
        (unsigned long long)c4_hash, (unsigned long long)trop_hash,
        prof.duckdb_scan_ms, prof.datachunk_ingest_ms,
        prof.cyclicfaq_core_ms, prof.emit_ms, sql_wall_ms
    );

    duckdb_disconnect(&con);
    duckdb_close(&db);
    return 0;
}
