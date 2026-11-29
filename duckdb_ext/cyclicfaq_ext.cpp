#define DUCKDB_EXTENSION_NAME cyclicfaq_v3
#define DUCKDB_EXTENSION_API_VERSION_MAJOR 1
#define DUCKDB_EXTENSION_API_VERSION_MINOR 2
#define DUCKDB_EXTENSION_API_VERSION_PATCH 0

#include "duckdb_extension.h"

DUCKDB_EXTENSION_EXTERN

#include "cyclicfaq_duckdb_shared.hpp"

namespace {

using namespace cyclicfaq_duckdb;

struct ParquetBindData {
    std::string paths[4];
    int threads = 1;
    bool pure = false;
    cyclicfaq_v3::CostModelParams params;
};

struct DbTableBindData {
    std::string db_path;
    std::string tables[4];
    int threads = 1;
    bool pure = false;
    cyclicfaq_v3::CostModelParams params;
};

struct GbinBindData {
    std::string gpath;
    int threads = 1;
    bool pure = false;
    cyclicfaq_v3::CostModelParams params;
};

struct ProfileBindData {
    StageTimingProfile prof;
    bool emitted = false;
};

template <typename T>
void delete_cb(void* ptr) {
    delete static_cast<T*>(ptr);
}

// ---------------------------------------------------------------------------
// 1. cyclicfaq_c4(p0, p1, p2, p3[, threads := 1, pure := false])
//    Scans 4 Parquet relations via DuckDB DataChunks -> CyclicFAQ -> Emit
// ---------------------------------------------------------------------------
void pq_bind(duckdb_bind_info info) {
    if (duckdb_bind_get_parameter_count(info) != 4) {
        duckdb_bind_set_error(info, "cyclicfaq_c4 expects 4 Parquet paths (p0, p1, p2, p3)");
        return;
    }
    auto* bd = new ParquetBindData();
    for (idx_t i = 0; i < 4; ++i) {
        bd->paths[i] = extract_varchar_param(info, i);
        if (bd->paths[i].empty()) {
            delete bd;
            duckdb_bind_set_error(info, "cyclicfaq_c4 received empty path argument");
            return;
        }
    }
    extract_named_options(info, bd->threads, bd->pure, bd->params);
    add_c4_output_columns(info);
    duckdb_bind_set_bind_data(info, bd, delete_cb<ParquetBindData>);
}

void pq_init(duckdb_init_info info) {
    const auto* bd = static_cast<const ParquetBindData*>(duckdb_init_get_bind_data(info));
    duckdb_init_set_max_threads(info, 1);

    duckdb_database db = nullptr;
    duckdb_connection con = nullptr;
    duckdb_config cfg = nullptr;
    if (duckdb_create_config(&cfg) == DuckDBError) {
        duckdb_init_set_error(info, "duckdb_create_config failed");
        return;
    }
    duckdb_set_config(cfg, "threads", std::to_string(bd->threads).c_str());
    duckdb_set_config(cfg, "memory_limit", "8GB");
    char* open_err = nullptr;
    if (duckdb_open_ext(nullptr, &db, cfg, &open_err) == DuckDBError) {
        std::string msg = open_err ? open_err : "duckdb_open_ext failed";
        if (open_err) duckdb_free(open_err);
        duckdb_destroy_config(&cfg);
        duckdb_init_set_error(info, msg.c_str());
        return;
    }
    duckdb_destroy_config(&cfg);
    if (duckdb_connect(db, &con) == DuckDBError) {
        duckdb_close(&db);
        duckdb_init_set_error(info, "duckdb_connect failed");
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
        std::string esc = sql_escape_single_quotes(bd->paths[r]);
        std::string sql =
            "SELECT CAST(grp AS INTEGER), CAST(s AS INTEGER), CAST(e AS INTEGER), CAST(w AS BIGINT) "
            "FROM read_parquet('" + esc + "') "
            "WHERE CAST(e AS INTEGER) > CAST(s AS INTEGER) AND CAST(w AS BIGINT) IS NOT NULL";
        if (!ingest_query_relation(con, sql, (int8_t)r, input, row_id, rows_in, scan_ms, ingest_ms, err)) {
            delete st;
            duckdb_disconnect(&con);
            duckdb_close(&db);
            duckdb_init_set_error(info, err.c_str());
            return;
        }
    }
    duckdb_disconnect(&con);
    duckdb_close(&db);

    if (!finalize_and_solve(input, bd->threads, bd->pure, bd->params, rows_in, scan_ms, ingest_ms, st, err)) {
        delete st;
        duckdb_init_set_error(info, err.c_str());
        return;
    }
    duckdb_init_set_init_data(info, st, delete_cb<C4ExecState>);
}

void c4_exec_func(duckdb_function_info info, duckdb_data_chunk output) {
    auto* st = static_cast<C4ExecState*>(duckdb_function_get_init_data(info));
    emit_c4_chunk(st, output);
}

// ---------------------------------------------------------------------------
// 2. cyclicfaq_c4_db(db_path, t0, t1, t2, t3[, threads := 1, pure := false])
//    Scans 4 tables from a DuckDB database file via DataChunks -> CyclicFAQ -> Emit
// ---------------------------------------------------------------------------
void db_bind(duckdb_bind_info info) {
    if (duckdb_bind_get_parameter_count(info) != 5) {
        duckdb_bind_set_error(info, "cyclicfaq_c4_db expects (db_path, t0, t1, t2, t3)");
        return;
    }
    auto* bd = new DbTableBindData();
    bd->db_path = extract_varchar_param(info, 0);
    for (idx_t i = 0; i < 4; ++i) {
        bd->tables[i] = extract_varchar_param(info, i + 1);
    }
    if (bd->db_path.empty()) {
        delete bd;
        duckdb_bind_set_error(info, "cyclicfaq_c4_db received empty db_path");
        return;
    }
    extract_named_options(info, bd->threads, bd->pure, bd->params);
    add_c4_output_columns(info);
    duckdb_bind_set_bind_data(info, bd, delete_cb<DbTableBindData>);
}

void db_init(duckdb_init_info info) {
    const auto* bd = static_cast<const DbTableBindData*>(duckdb_init_get_bind_data(info));
    duckdb_init_set_max_threads(info, 1);

    duckdb_database db = nullptr;
    duckdb_connection con = nullptr;
    duckdb_config cfg = nullptr;
    if (duckdb_create_config(&cfg) == DuckDBError) {
        duckdb_init_set_error(info, "duckdb_create_config failed");
        return;
    }
    duckdb_set_config(cfg, "access_mode", "READ_ONLY");
    duckdb_set_config(cfg, "threads", std::to_string(bd->threads).c_str());
    duckdb_set_config(cfg, "memory_limit", "8GB");
    char* open_err = nullptr;
    if (duckdb_open_ext(bd->db_path.c_str(), &db, cfg, &open_err) == DuckDBError) {
        std::string msg = open_err ? open_err : "duckdb_open_ext failed";
        if (open_err) duckdb_free(open_err);
        duckdb_destroy_config(&cfg);
        duckdb_init_set_error(info, msg.c_str());
        return;
    }
    duckdb_destroy_config(&cfg);
    if (duckdb_connect(db, &con) == DuckDBError) {
        duckdb_close(&db);
        duckdb_init_set_error(info, "duckdb_connect failed");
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
        std::string qtbl = sql_quote_ident(bd->tables[r]);
        std::string sql =
            "SELECT CAST(grp AS INTEGER), CAST(s AS INTEGER), CAST(e AS INTEGER), CAST(w AS BIGINT) FROM " + qtbl +
            " WHERE CAST(e AS INTEGER) > CAST(s AS INTEGER) AND CAST(w AS BIGINT) IS NOT NULL";
        if (!ingest_query_relation(con, sql, (int8_t)r, input, row_id, rows_in, scan_ms, ingest_ms, err)) {
            delete st;
            duckdb_disconnect(&con);
            duckdb_close(&db);
            duckdb_init_set_error(info, err.c_str());
            return;
        }
    }
    duckdb_disconnect(&con);
    duckdb_close(&db);

    if (!finalize_and_solve(input, bd->threads, bd->pure, bd->params, rows_in, scan_ms, ingest_ms, st, err)) {
        delete st;
        duckdb_init_set_error(info, err.c_str());
        return;
    }
    duckdb_init_set_init_data(info, st, delete_cb<C4ExecState>);
}

// ---------------------------------------------------------------------------
// 3. cyclicfaq_c4_gbin(gbin_path[, threads := 1, pure := false])
// ---------------------------------------------------------------------------
void gbin_bind(duckdb_bind_info info) {
    if (duckdb_bind_get_parameter_count(info) != 1) {
        duckdb_bind_set_error(info, "cyclicfaq_c4_gbin expects 1 gbin path");
        return;
    }
    auto* bd = new GbinBindData();
    bd->gpath = extract_varchar_param(info, 0);
    extract_named_options(info, bd->threads, bd->pure, bd->params);
    add_c4_output_columns(info);
    duckdb_bind_set_bind_data(info, bd, delete_cb<GbinBindData>);
}

void gbin_init(duckdb_init_info info) {
    const auto* bd = static_cast<const GbinBindData*>(duckdb_init_get_bind_data(info));
    duckdb_init_set_max_threads(info, 1);

    FastColumnarIngest input;
    int64_t rows_in = 0;
    double scan_ms = 0.0;
    double ingest_ms = 0.0;
    std::string err;
    auto* st = new C4ExecState();
    init_projection(info, st);
    if (!ingest_gbin_direct(bd->gpath, input, rows_in, scan_ms, ingest_ms, err)) {
        delete st;
        duckdb_init_set_error(info, err.c_str());
        return;
    }
    if (!finalize_and_solve(input, bd->threads, bd->pure, bd->params, rows_in, scan_ms, ingest_ms, st, err)) {
        delete st;
        duckdb_init_set_error(info, err.c_str());
        return;
    }
    duckdb_init_set_init_data(info, st, delete_cb<C4ExecState>);
}

// ---------------------------------------------------------------------------
// 4. cyclicfaq_last_profile() -> single-row stage timing breakdown
// ---------------------------------------------------------------------------
void prof_bind(duckdb_bind_info info) {
    auto add_col = [&](const char* name, duckdb_type tp) {
        duckdb_logical_type t = duckdb_create_logical_type(tp);
        duckdb_bind_add_result_column(info, name, t);
        duckdb_destroy_logical_type(&t);
    };
    add_col("rows_in", DUCKDB_TYPE_BIGINT);
    add_col("active_groups", DUCKDB_TYPE_INTEGER);
    add_col("total_c4", DUCKDB_TYPE_HUGEINT);
    add_col("global_trop", DUCKDB_TYPE_BIGINT);
    add_col("c4_hash", DUCKDB_TYPE_UBIGINT);
    add_col("trop_hash", DUCKDB_TYPE_UBIGINT);
    add_col("duckdb_scan_ms", DUCKDB_TYPE_DOUBLE);
    add_col("datachunk_ingest_ms", DUCKDB_TYPE_DOUBLE);
    add_col("cyclicfaq_core_ms", DUCKDB_TYPE_DOUBLE);
    add_col("emit_ms", DUCKDB_TYPE_DOUBLE);
    add_col("internal_total_ms", DUCKDB_TYPE_DOUBLE);
    add_col("threads", DUCKDB_TYPE_INTEGER);
    add_col("pure_mode", DUCKDB_TYPE_BOOLEAN);
}

void prof_init(duckdb_init_info info) {
    duckdb_init_set_max_threads(info, 1);
    auto* st = new ProfileBindData();
    st->prof = load_last_profile();
    duckdb_init_set_init_data(info, st, delete_cb<ProfileBindData>);
}

void prof_exec(duckdb_function_info info, duckdb_data_chunk output) {
    auto* st = static_cast<ProfileBindData*>(duckdb_function_get_init_data(info));
    if (st->emitted) {
        duckdb_data_chunk_set_size(output, 0);
        return;
    }
    st->emitted = true;
    const auto& p = st->prof;
    ((int64_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 0)))[0] = p.rows_in;
    ((int32_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 1)))[0] = p.active_groups;
    auto* hc4 = (duckdb_hugeint*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 2));
    hc4[0].lower = (uint64_t)p.total_c4;
    hc4[0].upper = (int64_t)(p.total_c4 >> 64);
    ((int64_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 3)))[0] = p.global_trop;
    ((uint64_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 4)))[0] = p.c4_hash;
    ((uint64_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 5)))[0] = p.trop_hash;
    ((double*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 6)))[0] = p.duckdb_scan_ms;
    ((double*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 7)))[0] = p.datachunk_ingest_ms;
    ((double*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 8)))[0] = p.cyclicfaq_core_ms;
    ((double*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 9)))[0] = p.emit_ms;
    ((double*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 10)))[0] = p.internal_total_ms;
    ((int32_t*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 11)))[0] = p.threads;
    ((bool*)duckdb_vector_get_data(duckdb_data_chunk_get_vector(output, 12)))[0] = p.pure_mode;
    duckdb_data_chunk_set_size(output, 1);
}

void add_opt_params(duckdb_table_function tf) {
    add_c4_named_options(tf);
}

bool register_c4_tf(
    duckdb_connection con,
    const char* name,
    int n_var_params,
    duckdb_table_function_bind_t bind_fn,
    duckdb_table_function_init_t init_fn,
    duckdb_table_function_t exec_fn,
    bool add_opts,
    bool proj_pushdown
) {
    duckdb_table_function tf = duckdb_create_table_function();
    duckdb_table_function_set_name(tf, name);
    duckdb_logical_type t_str = duckdb_create_logical_type(DUCKDB_TYPE_VARCHAR);
    for (int i = 0; i < n_var_params; ++i) {
        duckdb_table_function_add_parameter(tf, t_str);
    }
    duckdb_destroy_logical_type(&t_str);
    if (add_opts) add_opt_params(tf);
    duckdb_table_function_supports_projection_pushdown(tf, proj_pushdown);
    duckdb_table_function_set_bind(tf, bind_fn);
    duckdb_table_function_set_init(tf, init_fn);
    duckdb_table_function_set_function(tf, exec_fn);
    duckdb_state st = duckdb_register_table_function(con, tf);
    duckdb_destroy_table_function(&tf);
    return st == DuckDBSuccess;
}

} // namespace

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
DUCKDB_EXTENSION_ENTRYPOINT(duckdb_connection connection, duckdb_extension_info info, struct duckdb_extension_access* access) {
    if (!register_c4_tf(connection, "cyclicfaq_c4", 4, pq_bind, pq_init, c4_exec_func, true, true)) {
        access->set_error(info, "Failed to register cyclicfaq_c4");
        return false;
    }
    if (!register_c4_tf(connection, "cyclicfaq_c4_db", 5, db_bind, db_init, c4_exec_func, true, true)) {
        access->set_error(info, "Failed to register cyclicfaq_c4_db");
        return false;
    }
    if (!register_c4_tf(connection, "cyclicfaq_c4_gbin", 1, gbin_bind, gbin_init, c4_exec_func, true, true)) {
        access->set_error(info, "Failed to register cyclicfaq_c4_gbin");
        return false;
    }
    if (!register_c4_tf(connection, "cyclicfaq_last_profile", 0, prof_bind, prof_init, prof_exec, false, false)) {
        access->set_error(info, "Failed to register cyclicfaq_last_profile");
        return false;
    }
    return true;
}
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
