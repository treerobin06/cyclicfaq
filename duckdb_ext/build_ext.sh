#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
V3_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
REPO_ROOT="$(cd "${V3_ROOT}/../.." && pwd)"

OUT_DIR="${OUT_DIR:-${SCRIPT_DIR}}"
LIBDUCKDB_DIR="${LIBDUCKDB_DIR:-}"
FETCH_LINUX_LIB="${FETCH_LINUX_LIB:-0}"
FETCH_CACHE_DIR="${FETCH_CACHE_DIR:-}"

usage() {
  cat <<'EOF'
Usage: build_ext.sh [options]
  --out-dir <dir>         Directory for compiled extension/binary outputs (default: duckdb_ext/)
  --libduckdb-dir <dir>   Directory holding libduckdb.{so,dylib} and duckdb.h headers
  --fetch-linux-lib       Download & SHA-256 verify official DuckDB v2.0.1 Linux shared libs
                          into a cache dir outside the source tree (/tmp/duckdb_v2_0_1_<plat> by default)
  --help                  Show this help message
Env overrides: OUT_DIR, LIBDUCKDB_DIR, FETCH_LINUX_LIB=1, FETCH_CACHE_DIR, CXX, PYTHON
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --out-dir)
      OUT_DIR="$2"; shift 2 ;;
    --libduckdb-dir)
      LIBDUCKDB_DIR="$2"; shift 2 ;;
    --fetch-linux-lib)
      FETCH_LINUX_LIB=1; shift ;;
    --help|-h)
      usage; exit 0 ;;
    *)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 2 ;;
  esac
done

mkdir -p "${OUT_DIR}"

if [ -n "${PYTHON:-}" ]; then
  PY_BIN="${PYTHON}"
elif [ -x "${REPO_ROOT}/.venv_cyclicfaq_v3/bin/python" ]; then
  PY_BIN="${REPO_ROOT}/.venv_cyclicfaq_v3/bin/python"
else
  PY_BIN="python3"
fi

verify_sha256() {
  local file_path="$1"
  local expected="$2"
  local actual=""
  if command -v sha256sum >/dev/null 2>&1; then
    actual="$(sha256sum "${file_path}" | awk '{print $1}')"
  elif command -v shasum >/dev/null 2>&1; then
    actual="$(shasum -a 256 "${file_path}" | awk '{print $1}')"
  else
    actual="$("${PY_BIN}" -B -c "import hashlib, sys; print(hashlib.sha256(open(sys.argv[1],'rb').read()).hexdigest())" "${file_path}")"
  fi
  if [ "${actual}" != "${expected}" ]; then
    echo "SHA-256 mismatch for ${file_path}: expected ${expected}, got ${actual}" >&2
    return 1
  fi
}

fetch_pinned_linux_duckdb() {
  local plat="$1"
  local url=""
  local expected_sha=""
  case "${plat}" in
    linux_amd64)
      url="https://github.com/duckdb/duckdb/releases/download/v2.0.1/duckdb-shared-libs-linux-amd64.tar.gz"
      expected_sha="e25502612fed533a243b61f23a2a574daad030e7e88906222a5f0ab30d06769e"
      ;;
    linux_arm64)
      url="https://github.com/duckdb/duckdb/releases/download/v2.0.1/duckdb-shared-libs-linux-arm64.tar.gz"
      expected_sha="811e8b4d0226f5e531f583aadc798070ffb33b350e3823be563a2ebeb2c68593"
      ;;
    *)
      echo "Unsupported Linux DuckDB fetch platform: ${plat}" >&2
      return 1
      ;;
  esac

  local cache_dir="${FETCH_CACHE_DIR:-/tmp/duckdb_v2_0_1_${plat}}"
  local archive="${cache_dir}/duckdb-shared-libs-${plat}.tar.gz"
  mkdir -p "${cache_dir}"

  if [ -f "${cache_dir}/libduckdb.so" ] && [ -f "${archive}" ]; then
    if verify_sha256 "${archive}" "${expected_sha}" 2>/dev/null; then
      echo "${cache_dir}"
      return 0
    fi
  fi

  echo "[build_ext] Fetching pinned DuckDB v2.0.1 (${plat}) from ${url}..." >&2
  local dl_ok=0
  if command -v curl >/dev/null 2>&1; then
    if curl -fsSL --retry 2 --connect-timeout 15 -o "${archive}.tmp" "${url}"; then
      dl_ok=1
    fi
  elif command -v wget >/dev/null 2>&1; then
    if wget -q --timeout=15 -O "${archive}.tmp" "${url}"; then
      dl_ok=1
    fi
  else
    if "${PY_BIN}" -B -c "import urllib.request, sys; urllib.request.urlretrieve(sys.argv[1], sys.argv[2])" "${url}" "${archive}.tmp"; then
      dl_ok=1
    fi
  fi

  if [ "${dl_ok}" -ne 1 ] || [ ! -f "${archive}.tmp" ]; then
    rm -f "${archive}.tmp"
    echo "[build_ext] Offline or network failure fetching ${url}" >&2
    echo "[build_ext] Provide pre-downloaded DuckDB v2.0.1 shared libs (sha256=${expected_sha}) via --libduckdb-dir <DIR>." >&2
    return 1
  fi

  if ! verify_sha256 "${archive}.tmp" "${expected_sha}"; then
    rm -f "${archive}.tmp"
    return 1
  fi
  mv -f "${archive}.tmp" "${archive}"
  tar -xzf "${archive}" -C "${cache_dir}"
  if [ ! -f "${cache_dir}/libduckdb.so" ]; then
    echo "Extracted archive missing libduckdb.so in ${cache_dir}" >&2
    return 1
  fi
  echo "${cache_dir}"
}

OS_NAME="$(uname -s)"
ARCH_NAME="$(uname -m)"

if [ "${OS_NAME}" = "Darwin" ]; then
  CXX_BIN="${CXX:-clang++}"
  OPT_ARCH=""
  SHLIB_EXT="dylib"
  DUCK_PLAT="osx_arm64"
  if [ "${ARCH_NAME}" = "x86_64" ]; then DUCK_PLAT="osx_amd64"; fi
  if [ -n "${LIBDUCKDB_DIR}" ]; then
    VENDOR_DIR="$(cd "${LIBDUCKDB_DIR}" && pwd)"
    RPATH_FLAG="-Wl,-rpath,${VENDOR_DIR}"
  else
    VENDOR_DIR="${SCRIPT_DIR}/vendor"
    if [ "${OUT_DIR}" = "${SCRIPT_DIR}" ]; then
      RPATH_FLAG="-Wl,-rpath,@executable_path/vendor"
    else
      RPATH_FLAG="-Wl,-rpath,${VENDOR_DIR}"
    fi
  fi
  DUCK_LIB="${VENDOR_DIR}/libduckdb.dylib"
elif [ "${OS_NAME}" = "Linux" ]; then
  CXX_BIN="${CXX:-g++}"
  OPT_ARCH="-march=native"
  SHLIB_EXT="so"
  DUCK_PLAT="linux_amd64"
  if [ "${ARCH_NAME}" = "aarch64" ] || [ "${ARCH_NAME}" = "arm64" ]; then DUCK_PLAT="linux_arm64"; fi
  if [ -n "${LIBDUCKDB_DIR}" ]; then
    VENDOR_DIR="$(cd "${LIBDUCKDB_DIR}" && pwd)"
    RPATH_FLAG="-Wl,-rpath,${VENDOR_DIR}"
  elif [ -f "${SCRIPT_DIR}/vendor_linux/libduckdb.so" ]; then
    VENDOR_DIR="${SCRIPT_DIR}/vendor_linux"
    if [ "${OUT_DIR}" = "${SCRIPT_DIR}" ]; then
      RPATH_FLAG="-Wl,-rpath,\$ORIGIN/vendor_linux"
    else
      RPATH_FLAG="-Wl,-rpath,${VENDOR_DIR}"
    fi
  elif [ -f "${SCRIPT_DIR}/vendor/libduckdb.so" ]; then
    VENDOR_DIR="${SCRIPT_DIR}/vendor"
    if [ "${OUT_DIR}" = "${SCRIPT_DIR}" ]; then
      RPATH_FLAG="-Wl,-rpath,\$ORIGIN/vendor"
    else
      RPATH_FLAG="-Wl,-rpath,${VENDOR_DIR}"
    fi
  elif [ "${FETCH_LINUX_LIB}" = "1" ]; then
    VENDOR_DIR="$(fetch_pinned_linux_duckdb "${DUCK_PLAT}")"
    RPATH_FLAG="-Wl,-rpath,${VENDOR_DIR}"
  else
    echo "Missing Linux libduckdb.so (source-frozen package omits Linux .so binaries)." >&2
    echo "Pass --fetch-linux-lib (downloads pinned DuckDB v2.0.1 ${DUCK_PLAT}) or --libduckdb-dir <DIR>." >&2
    exit 1
  fi
  DUCK_LIB="${VENDOR_DIR}/libduckdb.so"
else
  echo "Unsupported OS: ${OS_NAME}" >&2
  exit 1
fi

if [ ! -f "${DUCK_LIB}" ]; then
  echo "Missing libduckdb shared library at ${DUCK_LIB}" >&2
  exit 1
fi

RAW_LIB="${OUT_DIR}/libcyclicfaq_v3.${SHLIB_EXT}"
WARN_FLAGS="-Wall -Wextra -Werror"

echo "[build_ext] OS=${OS_NAME} ARCH=${ARCH_NAME} PLAT=${DUCK_PLAT} CXX=${CXX_BIN} OUT_DIR=${OUT_DIR} VENDOR_DIR=${VENDOR_DIR}"
echo "[build_ext] Compiling loadable DuckDB C Extension..."
"${CXX_BIN}" -O3 ${OPT_ARCH} ${WARN_FLAGS} -shared -fPIC -std=c++17 -pthread \
  -I"${VENDOR_DIR}" \
  -I"${SCRIPT_DIR}/vendor" \
  -I"${V3_ROOT}/src" \
  "${SCRIPT_DIR}/cyclicfaq_ext.cpp" \
  -o "${RAW_LIB}"

"${PY_BIN}" -B "${SCRIPT_DIR}/vendor/append_extension_metadata.py" \
  -l "${RAW_LIB}" \
  -o "${OUT_DIR}/cyclicfaq_v3.duckdb_extension" \
  -n cyclicfaq_v3 \
  -p "${DUCK_PLAT}" \
  -dv v1.2.0 \
  -ev v0.3.0

echo "[build_ext] Compiling embedded libduckdb Table Function E2E binary..."
"${CXX_BIN}" -O3 ${OPT_ARCH} ${WARN_FLAGS} -std=c++17 -pthread \
  -I"${VENDOR_DIR}" \
  -I"${SCRIPT_DIR}/vendor" \
  -I"${V3_ROOT}/src" \
  "${SCRIPT_DIR}/cyclicfaq_duckdb_e2e.cpp" \
  "${DUCK_LIB}" \
  "${RPATH_FLAG}" \
  -o "${OUT_DIR}/cyclicfaq_duckdb_e2e"

echo "[build_ext] Built:"
ls -lh "${OUT_DIR}/cyclicfaq_v3.duckdb_extension" "${OUT_DIR}/cyclicfaq_duckdb_e2e"
