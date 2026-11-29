#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

namespace cyclicfaq_v3 {

static inline void cpu_relax() {
#if defined(__x86_64__) || defined(_M_X64)
    _mm_pause();
#elif defined(__aarch64__)
    asm volatile("yield" ::: "memory");
#endif
}

static inline size_t detect_llc_bytes() {
    static const size_t cached = []() -> size_t {
#ifdef __APPLE__
        uint64_t l3 = 0;
        size_t sz = sizeof(l3);
        if (sysctlbyname("hw.l3cachesize", &l3, &sz, nullptr, 0) == 0 && l3 >= (1ULL << 20)) {
            return (size_t)l3;
        }
        uint64_t l2 = 0;
        sz = sizeof(l2);
        if (sysctlbyname("hw.perflevel0.l2cachesize", &l2, &sz, nullptr, 0) == 0 && l2 >= (1ULL << 20)) {
            return (size_t)l2;
        }
        return 24ULL << 20;
#else
        std::ifstream f("/sys/devices/system/cpu/cpu0/cache/index3/size");
        std::string tok;
        if (f >> tok && !tok.empty()) {
            char unit = tok.back();
            uint64_t mult = 1;
            if (unit == 'K' || unit == 'k') { mult = 1024ULL; tok.pop_back(); }
            else if (unit == 'M' || unit == 'm') { mult = 1024ULL * 1024ULL; tok.pop_back(); }
            else if (unit == 'G' || unit == 'g') { mult = 1024ULL * 1024ULL * 1024ULL; tok.pop_back(); }
            char* endp = nullptr;
            unsigned long long val = std::strtoull(tok.c_str(), &endp, 10);
            if (endp != tok.c_str() && val > 0) {
                return (size_t)((uint64_t)val * mult);
            }
        }
        return 60ULL << 20;
#endif
    }();
    return cached;
}

// ============================================================================
// Core Semiring & Data Primitives (Overflow-Safe Tropical Arithmetic)
// ============================================================================
struct TropVal {
    bool ok = false;
    int64_t val = 0;
    bool operator==(const TropVal& o) const {
        return ok == o.ok && (!ok || val == o.val);
    }
    bool operator!=(const TropVal& o) const { return !(*this == o); }
};

struct TropVal128 {
    bool ok = false;
    __int128 val = 0;
};

static inline int64_t clamp_i64(__int128 v) {
    constexpr __int128 lo = (__int128)std::numeric_limits<int64_t>::min();
    constexpr __int128 hi = (__int128)std::numeric_limits<int64_t>::max();
    if (v <= lo) return std::numeric_limits<int64_t>::min();
    if (v >= hi) return std::numeric_limits<int64_t>::max();
    return (int64_t)v;
}

static inline TropVal tv_of(int64_t v) { return TropVal{true, v}; }
static inline TropVal128 tv128_of(int64_t v) { return TropVal128{true, (__int128)v}; }

static inline TropVal tv_to_i64(TropVal128 a) {
    if (!a.ok) return TropVal{false, 0};
    return TropVal{true, clamp_i64(a.val)};
}

static inline TropVal tv_max(TropVal a, TropVal b) {
    if (!a.ok) return b;
    if (!b.ok) return a;
    return (a.val >= b.val) ? a : b;
}

static inline TropVal128 tv128_max(TropVal128 a, TropVal128 b) {
    if (!a.ok) return b;
    if (!b.ok) return a;
    return (a.val >= b.val) ? a : b;
}

static inline TropVal tv_add(TropVal a, TropVal b) {
    if (!a.ok || !b.ok) return TropVal{false, 0};
    return TropVal{true, clamp_i64((__int128)a.val + (__int128)b.val)};
}

static inline TropVal tv_add3(TropVal a, TropVal b, TropVal c) {
    if (!a.ok || !b.ok || !c.ok) return TropVal{false, 0};
    return TropVal{true, clamp_i64((__int128)a.val + (__int128)b.val + (__int128)c.val)};
}

static inline TropVal128 tv128_add(TropVal128 a, TropVal128 b) {
    if (!a.ok || !b.ok) return TropVal128{false, 0};
    return TropVal128{true, a.val + b.val};
}

static inline TropVal128 tv128_add3(TropVal128 a, TropVal128 b, TropVal128 c) {
    if (!a.ok || !b.ok || !c.ok) return TropVal128{false, 0};
    return TropVal128{true, a.val + b.val + c.val};
}

struct Iv {
    int32_t s = 0;
    int32_t e = 0;
    int32_t id = 0;
    int64_t w = 0;
};

struct IvClass {
    int32_t s = 0;
    int32_t e = 0;
    int64_t mult = 0;
    int64_t max_w = 0;
};

template <typename T>
struct Span {
    using NonConstT = typename std::remove_const<T>::type;
    const T* ptr = nullptr;
    size_t len = 0;

    Span() = default;
    Span(const T* p, size_t n) : ptr(p), len(n) {}
    Span(const std::vector<NonConstT>& v) : ptr(v.data()), len(v.size()) {}

    const T& operator[](size_t i) const { return ptr[i]; }
    bool empty() const { return len == 0; }
    size_t size() const { return len; }
    const T* begin() const { return ptr; }
    const T* end() const { return ptr + len; }
    Span subspan(size_t offset, size_t count) const {
        return Span(ptr + offset, count);
    }
};

struct ProductResult {
    __int128 count = 0;
    TropVal trop;
};

struct Witness {
    int grp = -1;
    TropVal val;
    Iv x[4];
    bool is_non_helly = false;
};

struct GroupData {
    int32_t grp_id = 0;
    int32_t total_n = 0;
    int64_t max_dur = 0;
    std::array<std::vector<Iv>, 4> r4;
    std::array<std::vector<Iv>, 5> r5;
    std::array<std::vector<Iv>, 6> r6;
};

[[noreturn]] static inline void die(const std::string& msg) {
    throw std::runtime_error("[CYCLICFAQ_V3 FAIL] " + msg);
}

static inline __int128 i128_max_val() {
    return (__int128)(((unsigned __int128)1 << 127) - 1);
}
static inline __int128 i128_min_val() {
    return -i128_max_val() - 1;
}
static inline __int128 checked_add_i128(__int128 a, __int128 b) {
    if (b > 0 && a > i128_max_val() - b) throw std::overflow_error("Integer count overflow (__int128 add)");
    if (b < 0 && a < i128_min_val() - b) throw std::overflow_error("Integer count overflow (__int128 add)");
    return a + b;
}
static inline __int128 checked_sub_i128(__int128 a, __int128 b) {
    if (b < 0 && a > i128_max_val() + b) throw std::overflow_error("Integer count overflow (__int128 sub)");
    if (b > 0 && a < i128_min_val() + b) throw std::overflow_error("Integer count overflow (__int128 sub)");
    return a - b;
}
static inline __int128 checked_mul_i128(__int128 a, __int128 b) {
    if (a == 0 || b == 0) return 0;
    bool neg = (a < 0) != (b < 0);
    unsigned __int128 ua = (a < 0) ? ((unsigned __int128)(-(a + 1)) + 1ULL) : (unsigned __int128)a;
    unsigned __int128 ub = (b < 0) ? ((unsigned __int128)(-(b + 1)) + 1ULL) : (unsigned __int128)b;
    unsigned __int128 lim = neg ? ((unsigned __int128)1 << 127) : (((unsigned __int128)1 << 127) - 1);
    if (ua > lim / ub) throw std::overflow_error("Integer count overflow (__int128 mul)");
    unsigned __int128 up = ua * ub;
    if (neg) {
        if (up == ((unsigned __int128)1 << 127)) return i128_min_val();
        return -(__int128)up;
    }
    return (__int128)up;
}

static inline double wall_ms() {
    using clk = std::chrono::steady_clock;
    static const auto t0 = clk::now();
    return std::chrono::duration<double, std::milli>(clk::now() - t0).count();
}

static inline std::string to_str_i128(__int128 x) {
    if (x == 0) return "0";
    bool neg = x < 0;
    unsigned __int128 ux = neg ? (unsigned __int128)(-(x + 1)) + 1ULL : (unsigned __int128)x;
    std::string s;
    while (ux > 0) {
        s.push_back((char)('0' + (int)(ux % 10)));
        ux /= 10;
    }
    if (neg) s.push_back('-');
    std::reverse(s.begin(), s.end());
    return s;
}

template <typename T>
static inline size_t vec_bytes(const std::vector<T>& v) {
    return v.capacity() * sizeof(T);
}

static inline uint64_t abs_u64(int64_t v) {
    return v < 0 ? (uint64_t)(-(v + 1)) + 1ULL : (uint64_t)v;
}

// ============================================================================
// FIPS-180-4 SHA-256 & Binary Dataset Loader
// ============================================================================
static inline std::string sha256_file_hex(const std::string& path) {
    static const uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t H[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    auto rotr = [](uint32_t x, uint32_t n) -> uint32_t { return (x >> n) | (x << (32u - n)); };
    auto compress = [&](const uint8_t blk[64]) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = ((uint32_t)blk[4*i] << 24) | ((uint32_t)blk[4*i+1] << 16)
                 | ((uint32_t)blk[4*i+2] << 8) | (uint32_t)blk[4*i+3];
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i-15], 7) ^ rotr(w[i-15], 18) ^ (w[i-15] >> 3);
            uint32_t s1 = rotr(w[i-2], 17) ^ rotr(w[i-2], 19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=H[0], b=H[1], c=H[2], d=H[3], e=H[4], f=H[5], g=H[6], h=H[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = h + S1 + ch + K[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        H[0]+=a; H[1]+=b; H[2]+=c; H[3]+=d; H[4]+=e; H[5]+=f; H[6]+=g; H[7]+=h;
    };

    std::ifstream f(path, std::ios::binary);
    if (!f) die("sha256_file_hex cannot open " + path);
    uint8_t buf[65536], tail[64];
    size_t tail_len = 0;
    uint64_t total_bytes = 0;
    while (f) {
        f.read(reinterpret_cast<char*>(buf), sizeof(buf));
        size_t got = (size_t)f.gcount();
        if (got == 0) break;
        total_bytes += got;
        size_t pos = 0;
        if (tail_len > 0) {
            size_t need = std::min<size_t>(64 - tail_len, got);
            std::memcpy(tail + tail_len, buf, need);
            tail_len += need;
            pos += need;
            if (tail_len == 64) { compress(tail); tail_len = 0; }
        }
        while (pos + 64 <= got) { compress(buf + pos); pos += 64; }
        if (pos < got) { tail_len = got - pos; std::memcpy(tail, buf + pos, tail_len); }
    }
    tail[tail_len++] = 0x80u;
    if (tail_len > 56) {
        std::memset(tail + tail_len, 0, 64 - tail_len);
        compress(tail);
        tail_len = 0;
    }
    std::memset(tail + tail_len, 0, 56 - tail_len);
    uint64_t total_bits = total_bytes * 8ULL;
    for (int i = 0; i < 8; ++i) tail[56 + i] = (uint8_t)((total_bits >> (56 - 8 * i)) & 0xffu);
    compress(tail);

    static const char HEX[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (int i = 0; i < 8; ++i) {
        for (int s = 28; s >= 0; s -= 4) out.push_back(HEX[(H[i] >> s) & 0xfu]);
    }
    return out;
}

static inline std::vector<GroupData> load_gbin(const std::string& path, int& total_rows_out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) die("Cannot open " + path);
    struct FileCloser { FILE* fp; ~FileCloser() { if (fp) std::fclose(fp); } } fguard{f};
    int32_t N = 0;
    if (std::fread(&N, 4, 1, f) != 1 || N < 0) die("Bad header in " + path);
    total_rows_out = N;
    std::vector<int32_t> grp(N), s(N), e(N);
    std::vector<int64_t> w(N);
    std::vector<int8_t> r4(N), r5(N);
    if (N > 0) {
        if (std::fread(grp.data(), 4, N, f) != (size_t)N) die("Bad grp");
        if (std::fread(s.data(), 4, N, f) != (size_t)N) die("Bad s");
        if (std::fread(e.data(), 4, N, f) != (size_t)N) die("Bad e");
        if (std::fread(w.data(), 8, N, f) != (size_t)N) die("Bad w");
        if (std::fread(r4.data(), 1, N, f) != (size_t)N) die("Bad r4");
        if (std::fread(r5.data(), 1, N, f) != (size_t)N) die("Bad r5");
    }
    std::vector<int64_t> durs(N);
    for (int i = 0; i < N; ++i) {
        if (r4[i] < 0 || r4[i] >= 4 || r5[i] < 0 || r5[i] >= 5) {
            die("Invalid role index in " + path);
        }
        int64_t diff = (int64_t)e[i] - (int64_t)s[i];
        durs[i] = (diff <= 0 ? 0 : diff);
    }
    std::vector<int64_t> ds = durs;
    std::sort(ds.begin(), ds.end());
    int64_t q6[5] = {0, 0, 0, 0, 0};
    if (N > 0) {
        for (int k = 0; k < 5; ++k) q6[k] = ds[(size_t)N * (k + 1) / 6];
    }
    std::unordered_map<int32_t, int> g2idx;
    std::vector<GroupData> groups;
    for (int i = 0; i < N; ++i) {
        auto it = g2idx.find(grp[i]);
        int gi = 0;
        if (it == g2idx.end()) {
            gi = (int)groups.size();
            g2idx[grp[i]] = gi;
            GroupData gd;
            gd.grp_id = grp[i];
            groups.push_back(std::move(gd));
        } else {
            gi = it->second;
        }
        auto& g = groups[gi];
        g.total_n++;
        int64_t d = durs[i];
        if (d > g.max_dur) g.max_dur = d;
        Iv iv{s[i], e[i], i, w[i]};
        g.r4[(int)r4[i]].push_back(iv);
        g.r5[(int)r5[i]].push_back(iv);
        int b6 = 0;
        while (b6 < 5 && d >= q6[b6]) b6++;
        g.r6[b6].push_back(iv);
    }
    std::sort(groups.begin(), groups.end(), [](const GroupData& a, const GroupData& b) {
        return a.grp_id < b.grp_id;
    });
    return groups;
}

// ============================================================================
// Reusable Scratch Arena & Exact Working-Set Accounting
// ============================================================================
struct ProdEv {
    int32_t t;
    uint32_t meta; // (pos << 8) | ((sub & 0xF) << 4) | (kind & 0xF)
    int64_t mult;
    int64_t mw;
};

static inline uint32_t pack_ev_meta(uint32_t pos, uint32_t sub, uint32_t kind) {
    return (pos << 8) | ((sub & 0xFu) << 4) | (kind & 0xFu);
}

static constexpr int64_t V3_SAFE_WEIGHT_BOUND   = 1000000000000000LL;  // 1e15
static constexpr int64_t V3_SAFE_NEG_INF        = -1000000000000000000LL; // -1e18
static constexpr int64_t V3_SAFE_VALID_CBD      = -3000000000000000LL;  // -3e15
static constexpr int64_t V3_SAFE32_WEIGHT_BOUND = 50000000LL;          // 5e7
static constexpr int32_t V3_SAFE32_NEG_INF      = -600000000;          // -6e8 (3 * -6e8 > INT32_MIN)
static constexpr int32_t V3_SAFE32_VALID_CBD    = -200000000;          // -2e8

template <typename WeightT> struct SafeWeightTraits;
template <> struct SafeWeightTraits<int64_t> {
    static constexpr int64_t NEG_INF   = V3_SAFE_NEG_INF;
    static constexpr int64_t VALID_CBD = V3_SAFE_VALID_CBD;
};
template <> struct SafeWeightTraits<int32_t> {
    static constexpr int32_t NEG_INF   = V3_SAFE32_NEG_INF;
    static constexpr int32_t VALID_CBD = V3_SAFE32_VALID_CBD;
};

template <typename CountSubT, typename CountResT, typename WeightT = int64_t>
struct alignas(alignof(CountResT)) ProdNodeFast {
    using Traits = SafeWeightTraits<WeightT>;
    CountResT cbd = 0;
    CountSubT c = 0, b = 0, d = 0, cb = 0, cd = 0;
    WeightT tc = Traits::NEG_INF, tb = Traits::NEG_INF, td = Traits::NEG_INF;
    WeightT tcb = Traits::NEG_INF, tcd = Traits::NEG_INF, tcbd = Traits::NEG_INF;
};

template <typename CountSubT, typename CountResT>
struct alignas(alignof(CountResT)) ProdNodeCount {
    CountResT cbd = 0;
    CountSubT c = 0, b = 0, d = 0, cb = 0, cd = 0;
};
static_assert(sizeof(ProdNodeCount<uint32_t, uint64_t>) == 32, "ProdNodeCount<u32,u64> must be 32B");

enum : uint8_t { TM_C = 1, TM_B = 2, TM_D = 4, TM_CB = 8, TM_CD = 16, TM_CBD = 32 };

struct alignas(16) ProdNodeMask {
    __int128 cbd = 0;
    uint64_t c = 0, b = 0, d = 0, cb = 0, cd = 0;
    __int128 tc = 0, tb = 0, td = 0, tcb = 0, tcd = 0, tcbd = 0;
    uint8_t tm = 0;
};

struct IslandSlice {
    size_t l[4] = {0, 0, 0, 0};
    size_t r[4] = {0, 0, 0, 0};
    int32_t n_distinct = 0;
};

struct ScratchArena {
    std::array<std::vector<IvClass>, 4> cls_work;
    std::array<std::vector<IvClass>, 4> nrc_a;
    std::array<std::vector<IvClass>, 4> nrc_b;
    std::vector<IvClass> cls_tmp;

    std::vector<uint64_t> u64_a;
    std::vector<uint64_t> u64_b;
    std::vector<uint64_t> bitset;
    std::vector<int64_t> i64_a;

    std::vector<int32_t> i32_a;
    std::vector<int32_t> i32_b;
    std::vector<int32_t> i32_c;
    std::vector<int32_t> i32_d;
    std::vector<uint32_t> u32_a;
    std::vector<uint32_t> u32_b;

    struct BDItem {
        int32_t s;
        int32_t _pad;
        int64_t mult;
        int64_t mw;
    };
    std::vector<BDItem> bd_items;
    std::vector<ProdEv> evs;

    // Strictly typed segment-tree backing vectors (zero cross-type reinterpret_cast / lifetime UB!)
    std::tuple<
        std::vector<ProdNodeCount<uint32_t, uint64_t>>,
        std::vector<ProdNodeCount<uint64_t, uint64_t>>,
        std::vector<ProdNodeCount<uint64_t, __int128>>,
        std::vector<ProdNodeFast<uint32_t, uint64_t, int32_t>>,
        std::vector<ProdNodeFast<uint64_t, uint64_t, int32_t>>,
        std::vector<ProdNodeFast<uint64_t, __int128, int32_t>>,
        std::vector<ProdNodeFast<uint32_t, uint64_t, int64_t>>,
        std::vector<ProdNodeFast<uint64_t, uint64_t, int64_t>>,
        std::vector<ProdNodeFast<uint64_t, __int128, int64_t>>,
        std::vector<ProdNodeMask>
    > seg_vecs;

    template <typename NodeT>
    std::vector<NodeT>& seg_vec() {
        // Release any other large typed segment buffer (>1MB) when switching node types
        std::apply([&](auto&... vs) {
            auto maybe_release = [&](auto& v) {
                using VecT = std::decay_t<decltype(v)>;
                if constexpr (!std::is_same_v<VecT, std::vector<NodeT>>) {
                    if (v.capacity() * sizeof(typename VecT::value_type) > (1ULL << 20)) {
                        VecT().swap(v);
                    }
                }
            };
            (maybe_release(vs), ...);
        }, seg_vecs);
        return std::get<std::vector<NodeT>>(seg_vecs);
    }

    // Wedge / OppPair scratch
    std::vector<__int128> wedge_cnt;
    std::vector<TropVal> wedge_max;
    std::vector<__int128> wedge_max128;
    std::vector<int32_t> wedge_touched;
    std::vector<int32_t> max_e_tree;
    std::vector<IslandSlice> slices;

    struct OpClass { int32_t start, end, rank; int64_t mult, mw; };
    std::array<std::vector<OpClass>, 4> op_roles;
    struct RkClass { int32_t rs, re; int64_t mult, mw; };
    std::vector<RkClass> op_rk_a, op_rk_c;
    struct NbItem { int32_t sr, er_bin; int64_t mult, mw; };
    std::vector<NbItem> op_nb_b, op_nb_d;
    std::vector<std::array<int64_t, 2>> op_cnt_a, op_cnt_b;
    std::vector<std::array<TropVal, 2>> op_wt_a, op_wt_b;
    std::vector<std::array<__int128, 2>> op_wt128_a, op_wt128_b;

    // Zero-sort degree probe & Sweep+CSR scratch
    std::array<std::vector<int32_t>, 4> deg_act;
    std::vector<int32_t> csr_off01, csr_adj01, csr_off12, csr_adj12, csr_off03, csr_adj03, csr_off32, csr_adj32;

    size_t current_bytes() const {
        size_t total = 0;
        for (int r = 0; r < 4; ++r) {
            total += vec_bytes(cls_work[r]) + vec_bytes(nrc_a[r]) + vec_bytes(nrc_b[r]) + vec_bytes(op_roles[r]) + vec_bytes(deg_act[r]);
        }
        total += vec_bytes(cls_tmp) + vec_bytes(u64_a) + vec_bytes(u64_b) + vec_bytes(bitset) + vec_bytes(i64_a);
        total += vec_bytes(i32_a) + vec_bytes(i32_b) + vec_bytes(i32_c) + vec_bytes(i32_d);
        total += vec_bytes(u32_a) + vec_bytes(u32_b) + vec_bytes(bd_items) + vec_bytes(evs);
        std::apply([&](const auto&... vs) { ((total += vec_bytes(vs)), ...); }, seg_vecs);
        total += vec_bytes(wedge_cnt) + vec_bytes(wedge_max) + vec_bytes(wedge_max128) + vec_bytes(wedge_touched) + vec_bytes(max_e_tree);
        total += vec_bytes(op_rk_a) + vec_bytes(op_rk_c) + vec_bytes(op_nb_b) + vec_bytes(op_nb_d);
        total += vec_bytes(op_cnt_a) + vec_bytes(op_cnt_b) + vec_bytes(op_wt_a) + vec_bytes(op_wt_b);
        total += vec_bytes(op_wt128_a) + vec_bytes(op_wt128_b);
        total += vec_bytes(csr_off01) + vec_bytes(csr_adj01) + vec_bytes(csr_off12) + vec_bytes(csr_adj12);
        total += vec_bytes(csr_off03) + vec_bytes(csr_adj03) + vec_bytes(csr_off32) + vec_bytes(csr_adj32);
        return total;
    }

    inline void update_peak(size_t base_mem, size_t* peak_mem) const {
        if (peak_mem) {
            size_t m = base_mem + current_bytes();
            if (m > *peak_mem) *peak_mem = m;
        }
    }
};

// ============================================================================
// LSD Radix Sorts (100% Signed-Safe via Sign-Bit Flip, Constant-Byte Skip)
// ============================================================================
static inline void radix_sort_u64_masked(uint64_t* data, uint64_t* tmp, size_t n, int start_bit, int end_bit) {
    if (n <= 1) return;
    if (n < 96) {
        uint64_t mask = (end_bit >= 64) ? ~0ULL : ((1ULL << end_bit) - 1ULL);
        mask &= ~((1ULL << start_bit) - 1ULL);
        std::stable_sort(data, data + n, [mask](uint64_t a, uint64_t b) {
            return (a & mask) < (b & mask);
        });
        return;
    }
    uint64_t diff = 0;
    const uint64_t x0 = data[0];
    for (size_t i = 1; i < n; ++i) diff |= (data[i] ^ x0);

    uint64_t* src = data;
    uint64_t* dst = tmp;
    int passes = 0;
    for (int sh = start_bit; sh < end_bit; sh += 8) {
        int rem_bits = end_bit - sh;
        uint64_t byte_mask = (rem_bits >= 8) ? 0xFFULL : ((1ULL << rem_bits) - 1ULL);
        if (((diff >> sh) & byte_mask) == 0) continue;

        uint32_t cnt[256] = {};
        for (size_t i = 0; i < n; ++i) {
            cnt[(src[i] >> sh) & byte_mask]++;
        }
        uint32_t pref = 0;
        for (int b = 0; b < 256; ++b) {
            uint32_t c = cnt[b];
            cnt[b] = pref;
            pref += c;
        }
        for (size_t i = 0; i < n; ++i) {
            uint64_t v = src[i];
            dst[cnt[(v >> sh) & byte_mask]++] = v;
        }
        std::swap(src, dst);
        passes++;
    }
    if ((passes & 1) != 0) {
        std::memcpy(data, src, n * sizeof(uint64_t));
    }
}

static inline void radix_sort_i32(std::vector<int32_t>& vec, std::vector<int32_t>& tmp_i32) {
    const size_t n = vec.size();
    if (n <= 1) return;
    if (n < 96) {
        std::sort(vec.begin(), vec.end());
        return;
    }
    tmp_i32.resize(n);
    uint32_t* udata = reinterpret_cast<uint32_t*>(vec.data());
    uint32_t* utmp = reinterpret_cast<uint32_t*>(tmp_i32.data());

    uint32_t diff = 0;
    const uint32_t x0 = udata[0] ^ 0x80000000u;
    for (size_t i = 0; i < n; ++i) {
        uint32_t u = udata[i] ^ 0x80000000u;
        udata[i] = u;
        diff |= (u ^ x0);
    }

    uint32_t* src = udata;
    uint32_t* dst = utmp;
    int passes = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        if (((diff >> sh) & 0xFFu) == 0) continue;
        uint32_t cnt[256] = {};
        for (size_t i = 0; i < n; ++i) cnt[(src[i] >> sh) & 0xFFu]++;
        uint32_t pref = 0;
        for (int b = 0; b < 256; ++b) {
            uint32_t c = cnt[b];
            cnt[b] = pref;
            pref += c;
        }
        for (size_t i = 0; i < n; ++i) {
            uint32_t v = src[i];
            dst[cnt[(v >> sh) & 0xFFu]++] = v;
        }
        std::swap(src, dst);
        passes++;
    }
    if ((passes & 1) != 0) {
        for (size_t i = 0; i < n; ++i) udata[i] = src[i] ^ 0x80000000u;
    } else {
        for (size_t i = 0; i < n; ++i) udata[i] ^= 0x80000000u;
    }
}

static inline void radix_sort_i64(std::vector<int64_t>& vec, std::vector<uint64_t>& tmp_u64) {
    const size_t n = vec.size();
    if (n <= 1) return;
    if (n < 96) {
        std::sort(vec.begin(), vec.end());
        return;
    }
    tmp_u64.resize(n);
    uint64_t* udata = reinterpret_cast<uint64_t*>(vec.data());
    uint64_t x0 = udata[0] ^ 0x8000000000000000ULL;
    for (size_t i = 0; i < n; ++i) udata[i] ^= 0x8000000000000000ULL;
    radix_sort_u64_masked(udata, tmp_u64.data(), n, 0, 64);
    for (size_t i = 0; i < n; ++i) udata[i] ^= 0x8000000000000000ULL;
    (void)x0;
}

template <typename ItemT, typename KeyFn>
static inline void radix_sort_items_u32pair(std::vector<ItemT>& vec, std::vector<ItemT>& tmp,
                                            KeyFn&& key_u32_hi_lo) {
    const size_t n = vec.size();
    if (n <= 1) return;
    if (n < 96) {
        std::sort(vec.begin(), vec.end(), [&](const ItemT& a, const ItemT& b) {
            return key_u32_hi_lo(a) < key_u32_hi_lo(b);
        });
        return;
    }
    tmp.resize(n);
    uint64_t diff = 0;
    const uint64_t k0 = key_u32_hi_lo(vec[0]);
    for (size_t i = 1; i < n; ++i) diff |= (key_u32_hi_lo(vec[i]) ^ k0);

    ItemT* src = vec.data();
    ItemT* dst = tmp.data();
    int passes = 0;
    for (int sh = 0; sh < 64; sh += 8) {
        if (((diff >> sh) & 0xFFULL) == 0) continue;
        uint32_t cnt[256] = {};
        for (size_t i = 0; i < n; ++i) cnt[(key_u32_hi_lo(src[i]) >> sh) & 0xFFULL]++;
        uint32_t pref = 0;
        for (int b = 0; b < 256; ++b) {
            uint32_t c = cnt[b];
            cnt[b] = pref;
            pref += c;
        }
        for (size_t i = 0; i < n; ++i) {
            uint64_t k = key_u32_hi_lo(src[i]);
            dst[cnt[(k >> sh) & 0xFFULL]++] = src[i];
        }
        std::swap(src, dst);
        passes++;
    }
    if ((passes & 1) != 0) {
        std::memcpy(vec.data(), src, n * sizeof(ItemT));
    }
}

static inline void sort_ivclass_by_se(std::vector<IvClass>& vec, ScratchArena& arena) {
    radix_sort_items_u32pair(vec, arena.cls_tmp, [](const IvClass& c) -> uint64_t {
        uint64_t us = (uint32_t)c.s ^ 0x80000000u;
        uint64_t ue = (uint32_t)c.e ^ 0x80000000u;
        return (us << 32) | ue;
    });
}

// Consolidate valid intervals (e > s) with identical [s, e) into (mult, max_w), sorted by (s, e) ascending
static inline void consolidate_by_s_into(Span<const Iv> in, std::vector<IvClass>& out,
                                         ScratchArena& arena, bool exact_fit = false) {
    out.clear();
    if (in.empty()) return;
    if (in.size() < 96) {
        out.resize(in.size());
        size_t n_valid = 0;
        for (size_t i = 0; i < in.size(); ++i) {
            if (in[i].e > in[i].s) out[n_valid++] = IvClass{in[i].s, in[i].e, 1, in[i].w};
        }
        out.resize(n_valid);
        if (n_valid == 0) return;
        std::sort(out.begin(), out.end(), [](const IvClass& a, const IvClass& b) {
            return a.s != b.s ? a.s < b.s : a.e < b.e;
        });
        size_t k = 0;
        for (size_t i = 0; i < out.size(); ++i) {
            if (k > 0 && out[k - 1].s == out[i].s && out[k - 1].e == out[i].e) {
                out[k - 1].mult += out[i].mult;
                if (out[i].max_w > out[k - 1].max_w) out[k - 1].max_w = out[i].max_w;
            } else {
                out[k++] = out[i];
            }
        }
        out.resize(k);
        return;
    }

    auto& work = arena.cls_work[0];
    work.resize(in.size());
    size_t n_valid = 0;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i].e > in[i].s) work[n_valid++] = IvClass{in[i].s, in[i].e, 1, in[i].w};
    }
    work.resize(n_valid);
    if (n_valid == 0) return;
    sort_ivclass_by_se(work, arena);

    size_t k = 0;
    for (size_t i = 0; i < work.size(); ++i) {
        if (k > 0 && work[k - 1].s == work[i].s && work[k - 1].e == work[i].e) {
            work[k - 1].mult += work[i].mult;
            if (work[i].max_w > work[k - 1].max_w) work[k - 1].max_w = work[i].max_w;
        } else {
            work[k++] = work[i];
        }
    }
    if (exact_fit) {
        out.assign(work.data(), work.data() + k);
    } else {
        out.resize(k);
        std::memcpy(out.data(), work.data(), k * sizeof(IvClass));
    }
}

static inline std::vector<IvClass> consolidate_by_s(const std::vector<Iv>& in) {
    ScratchArena local_arena;
    std::vector<IvClass> out;
    consolidate_by_s_into(Span<const Iv>(in), out, local_arena, true);
    return out;
}

// ============================================================================
// Exact Zero-Copy Linear Gap-Split & Zero-Sort Early-Abort Degree Probe
// ============================================================================
static inline void gapsplit_slices_cls_into(const std::array<Span<const IvClass>, 4>& cls,
                                            std::vector<IslandSlice>& out) {
    out.clear();
    size_t sz[4] = {cls[0].size(), cls[1].size(), cls[2].size(), cls[3].size()};
    if (!sz[0] || !sz[1] || !sz[2] || !sz[3]) return;
    constexpr int32_t INF_S = std::numeric_limits<int32_t>::max();
    size_t p[4] = {0, 0, 0, 0}, st[4] = {0, 0, 0, 0};
    int32_t cur_s[4] = {cls[0][0].s, cls[1][0].s, cls[2][0].s, cls[3][0].s};
    int br = 0;
    int32_t bs = cur_s[0];
    for (int r = 1; r < 4; ++r) {
        if (cur_s[r] < bs) { bs = cur_s[r]; br = r; }
    }
    int32_t max_e = cls[br][0].e;
    p[br] = 1;
    cur_s[br] = (p[br] < sz[br]) ? cls[br][p[br]].s : INF_S;
    while (p[0] < sz[0] || p[1] < sz[1] || p[2] < sz[2] || p[3] < sz[3]) {
        br = 0;
        bs = cur_s[0];
        if (cur_s[1] < bs) { bs = cur_s[1]; br = 1; }
        if (cur_s[2] < bs) { bs = cur_s[2]; br = 2; }
        if (cur_s[3] < bs) { bs = cur_s[3]; br = 3; }
        if (bs == INF_S) break;
        if (bs >= max_e) {
            if (p[0] > st[0] && p[1] > st[1] && p[2] > st[2] && p[3] > st[3]) {
                IslandSlice sl;
                int32_t nd = 0;
                for (int r = 0; r < 4; ++r) {
                    sl.l[r] = st[r];
                    sl.r[r] = p[r];
                    nd += (int32_t)(p[r] - st[r]);
                }
                sl.n_distinct = nd;
                out.push_back(sl);
            }
            for (int r = 0; r < 4; ++r) st[r] = p[r];
            max_e = cls[br][p[br]].e;
        } else if (cls[br][p[br]].e > max_e) {
            max_e = cls[br][p[br]].e;
        }
        p[br]++;
        cur_s[br] = (p[br] < sz[br]) ? cls[br][p[br]].s : INF_S;
    }
    if (p[0] > st[0] && p[1] > st[1] && p[2] > st[2] && p[3] > st[3]) {
        IslandSlice sl;
        int32_t nd = 0;
        for (int r = 0; r < 4; ++r) {
            sl.l[r] = st[r];
            sl.r[r] = p[r];
            nd += (int32_t)(p[r] - st[r]);
        }
        sl.n_distinct = nd;
        out.push_back(sl);
    }
}

static inline std::vector<IslandSlice> gapsplit_slices_cls(const std::array<Span<const IvClass>, 4>& cls) {
    std::vector<IslandSlice> out;
    gapsplit_slices_cls_into(cls, out);
    return out;
}

static inline std::array<Span<const IvClass>, 4> slice_view(const IslandSlice& sl,
                                                            const std::array<Span<const IvClass>, 4>& cls) {
    return {
        cls[0].subspan(sl.l[0], sl.r[0] - sl.l[0]),
        cls[1].subspan(sl.l[1], sl.r[1] - sl.l[1]),
        cls[2].subspan(sl.l[2], sl.r[2] - sl.l[2]),
        cls[3].subspan(sl.l[3], sl.r[3] - sl.l[3])
    };
}

static inline double exact_island_deg_all4_cls(const std::array<Span<const IvClass>, 4>& R,
                                               int32_t n_dist, ScratchArena& arena) {
    if (n_dist <= 0) return 0.0;
    auto& ends = arena.u64_a;
    ends.clear();
    ends.reserve((size_t)n_dist);
    for (int r = 0; r < 4; ++r) {
        for (const auto& x : R[r]) {
            uint32_t ue = (uint32_t)x.e ^ 0x80000000u;
            ends.push_back((((uint64_t)ue) << 2) | (uint64_t)r);
        }
    }
    arena.u64_b.resize(ends.size());
    radix_sort_u64_masked(ends.data(), arena.u64_b.data(), ends.size(), 0, 34);
    size_t ptr[4] = {0, 0, 0, 0};
    size_t sz[4] = {R[0].size(), R[1].size(), R[2].size(), R[3].size()};
    size_t ep = 0;
    int64_t act[4] = {0, 0, 0, 0};
    int64_t cyc_edges = 0;
    int32_t rem = n_dist;
    while (rem-- > 0) {
        int br = -1;
        int32_t bs = 0;
        for (int r = 0; r < 4; ++r) {
            if (ptr[r] < sz[r] && (br < 0 || R[r][ptr[r]].s < bs)) { bs = R[r][ptr[r]].s; br = r; }
        }
        if (br < 0) break;
        uint32_t ubs = (uint32_t)bs ^ 0x80000000u;
        while (ep < ends.size() && (uint32_t)(ends[ep] >> 2) <= ubs) {
            act[ends[ep] & 3ULL]--;
            ep++;
        }
        cyc_edges += act[(br + 1) & 3] + act[(br + 3) & 3];
        act[br]++;
        ptr[br]++;
    }
    return (double)cyc_edges / (double)n_dist;
}

// Zero-sort L1-resident active sweep with exact monotonic early exit when deg > deg_abort.
static inline double fast_island_deg_probe(const std::array<Span<const IvClass>, 4>& R,
                                           int32_t n_dist, double deg_abort,
                                           ScratchArena& arena) {
    if (n_dist <= 0) return 0.0;
    if (deg_abort < 0.0) return 1.0;
    for (int r = 0; r < 4; ++r) arena.deg_act[r].clear();
    bool heap_mode = false;
    size_t tot_act = 0;
    size_t ptr[4] = {0, 0, 0, 0};
    size_t sz[4] = {R[0].size(), R[1].size(), R[2].size(), R[3].size()};
    int64_t cyc_edges = 0;
    const double edge_limit = deg_abort * (double)n_dist;
    int32_t rem = n_dist;
    while (rem-- > 0) {
        int br = -1;
        int32_t bs = 0;
        for (int r = 0; r < 4; ++r) {
            if (ptr[r] < sz[r] && (br < 0 || R[r][ptr[r]].s < bs)) { bs = R[r][ptr[r]].s; br = r; }
        }
        if (br < 0) break;
        if (!heap_mode) {
            for (int r = 0; r < 4; ++r) {
                auto& v = arena.deg_act[r];
                size_t w = 0;
                for (size_t i = 0; i < v.size(); ++i) {
                    if (v[i] > bs) v[w++] = v[i];
                }
                tot_act -= (v.size() - w);
                v.resize(w);
            }
        } else {
            for (int r = 0; r < 4; ++r) {
                auto& v = arena.deg_act[r];
                while (!v.empty() && v.front() <= bs) {
                    std::pop_heap(v.begin(), v.end(), std::greater<int32_t>{});
                    v.pop_back();
                    tot_act--;
                }
            }
        }
        cyc_edges += (int64_t)arena.deg_act[(br + 1) & 3].size()
                   + (int64_t)arena.deg_act[(br + 3) & 3].size();
        if ((double)cyc_edges > edge_limit) {
            return (double)cyc_edges / (double)n_dist;
        }
        int32_t new_e = R[br][ptr[br]].e;
        ptr[br]++;
        if (new_e > bs) {
            arena.deg_act[br].push_back(new_e);
            tot_act++;
            if (heap_mode) {
                std::push_heap(arena.deg_act[br].begin(), arena.deg_act[br].end(), std::greater<int32_t>{});
            } else if (tot_act > 16) {
                heap_mode = true;
                for (int r = 0; r < 4; ++r) {
                    std::make_heap(arena.deg_act[r].begin(), arena.deg_act[r].end(), std::greater<int32_t>{});
                }
            }
        }
    }
    return (double)cyc_edges / (double)n_dist;
}

// ============================================================================
// Exact Lossless Neighbor-Rank Equivalence Compression (NRC) for C4
// Arbitrary Commutative Semiring Preserving!
// ============================================================================
static inline bool nrc_compress_half_c4(Span<const IvClass> in_a, Span<const IvClass> in_b,
                                        Span<const IvClass> nb1, Span<const IvClass> nb2,
                                        std::vector<IvClass>& out_a, std::vector<IvClass>& out_b,
                                        ScratchArena& arena) {
    out_a.clear();
    out_b.clear();
    if (in_a.empty() || in_b.empty() || nb1.empty() || nb2.empty()) return false;

    // 1. Linearly merge sorted starts of nb1 and nb2 into unique nb_s, and compute bounding intervals
    auto& nb_s = arena.i32_a;
    auto& nb_e = arena.i32_b;
    nb_s.clear();
    nb_e.clear();
    nb_s.reserve(nb1.size() + nb2.size());
    nb_e.reserve(nb1.size() + nb2.size());

    int32_t min_s1 = nb1[0].s, max_e1 = std::numeric_limits<int32_t>::min();
    int32_t min_s2 = nb2[0].s, max_e2 = std::numeric_limits<int32_t>::min();

    size_t i1 = 0, i2 = 0;
    while (i1 < nb1.size() || i2 < nb2.size()) {
        int32_t v = 0;
        if (i2 >= nb2.size() || (i1 < nb1.size() && nb1[i1].s <= nb2[i2].s)) {
            v = nb1[i1].s;
            if (nb1[i1].e > max_e1) max_e1 = nb1[i1].e;
            nb_e.push_back(nb1[i1].e);
            i1++;
        } else {
            v = nb2[i2].s;
            if (nb2[i2].e > max_e2) max_e2 = nb2[i2].e;
            nb_e.push_back(nb2[i2].e);
            i2++;
        }
        if (nb_s.empty() || nb_s.back() != v) nb_s.push_back(v);
    }

    radix_sort_i32(nb_e, arena.i32_c);
    nb_e.erase(std::unique(nb_e.begin(), nb_e.end()), nb_e.end());
    const size_t n_s = nb_s.size();
    const size_t n_e = nb_e.size();
    if (n_s == 0 || n_e == 0) return false;

    // Clean helper with properly sized u64_b and fallback for >2M inputs
    auto run_one = [&](Span<const IvClass> src, std::vector<IvClass>& dst) {
        dst.clear();
        const size_t m = src.size();
        if (m == 0) return;
        if (n_e < (1u << 21) && n_s < (1u << 21) && m < (1u << 22)) {
            auto& keys = arena.u64_a;
            keys.clear();
            keys.reserve(m);
            size_t p_e = 0;
            for (size_t i = 0; i < m; ++i) {
                const auto& x = src[i];
                if (x.s >= max_e1 || x.e <= min_s1 || x.s >= max_e2 || x.e <= min_s2) continue;
                while (p_e < n_e && nb_e[p_e] <= x.s) p_e++;
                if (p_e >= n_e) break;
                uint32_t re = (uint32_t)(std::lower_bound(nb_s.begin(), nb_s.end(), x.e) - nb_s.begin());
                if (re == 0) continue;
                uint64_t pk = (((uint64_t)re) << 43) | (((uint64_t)(uint32_t)p_e) << 22) | (uint64_t)i;
                keys.push_back(pk);
            }
            if (keys.empty()) return;
            arena.u64_b.resize(keys.size());
            radix_sort_u64_masked(keys.data(), arena.u64_b.data(), keys.size(), 22, 64);

            dst.reserve(keys.size());
            uint64_t prev_rk = ~0ULL;
            for (size_t k = 0; k < keys.size(); ++k) {
                uint64_t rk = keys[k] >> 22;
                size_t idx = (size_t)(keys[k] & ((1ULL << 22) - 1ULL));
                const auto& x = src[idx];
                if (rk == prev_rk) {
                    dst.back().mult += x.mult;
                    if (x.max_w > dst.back().max_w) dst.back().max_w = x.max_w;
                } else {
                    prev_rk = rk;
                    dst.push_back(x);
                }
            }
        } else {
            struct BigKey { uint64_t rk; size_t idx; };
            std::vector<BigKey> bkeys;
            bkeys.reserve(m);
            size_t p_e = 0;
            for (size_t i = 0; i < m; ++i) {
                const auto& x = src[i];
                if (x.s >= max_e1 || x.e <= min_s1 || x.s >= max_e2 || x.e <= min_s2) continue;
                while (p_e < n_e && nb_e[p_e] <= x.s) p_e++;
                if (p_e >= n_e) break;
                uint64_t re = (uint64_t)(std::lower_bound(nb_s.begin(), nb_s.end(), x.e) - nb_s.begin());
                if (re == 0) continue;
                bkeys.push_back({(re << 32) | (uint64_t)p_e, i});
            }
            if (bkeys.empty()) return;
            std::sort(bkeys.begin(), bkeys.end(), [](const BigKey& a, const BigKey& b) {
                return a.rk != b.rk ? a.rk < b.rk : a.idx < b.idx;
            });
            dst.reserve(bkeys.size());
            uint64_t prev_rk = ~0ULL;
            for (const auto& bk : bkeys) {
                const auto& x = src[bk.idx];
                if (bk.rk == prev_rk) {
                    dst.back().mult += x.mult;
                    if (x.max_w > dst.back().max_w) dst.back().max_w = x.max_w;
                } else {
                    prev_rk = bk.rk;
                    dst.push_back(x);
                }
            }
        }
        // Re-sort compressed representatives by (s, e) ascending to maintain invariant
        sort_ivclass_by_se(dst, arena);
    };

    run_one(in_a, out_a);
    run_one(in_b, out_b);
    return !out_a.empty() && !out_b.empty();
}

// Adaptive fixpoint NRC over C4; returns spans pointing into arena.nrc_a (or original if bypassed)
static inline bool nrc_compress_c4(const std::array<Span<const IvClass>, 4>& in,
                                   std::array<Span<const IvClass>, 4>& out_spans,
                                   ScratchArena& arena, int max_rounds = 4) {
    if (in[0].empty() || in[1].empty() || in[2].empty() || in[3].empty()) {
        for (int r = 0; r < 4; ++r) out_spans[r] = Span<const IvClass>();
        return false;
    }
    size_t sz_in = in[0].size() + in[1].size() + in[2].size() + in[3].size();

    // Round 1: compress (0, 2) against (1, 3) -> nrc_a[0], nrc_a[2]
    if (!nrc_compress_half_c4(in[0], in[2], in[1], in[3], arena.nrc_a[0], arena.nrc_a[2], arena)) {
        return false;
    }
    // Round 2: compress (1, 3) against compressed (0, 2) -> nrc_a[1], nrc_a[3]
    if (!nrc_compress_half_c4(in[1], in[3], Span<const IvClass>(arena.nrc_a[0]), Span<const IvClass>(arena.nrc_a[2]),
                              arena.nrc_a[1], arena.nrc_a[3], arena)) {
        return false;
    }

    size_t prev_sz = sz_in;
    size_t cur_sz = arena.nrc_a[0].size() + arena.nrc_a[1].size() + arena.nrc_a[2].size() + arena.nrc_a[3].size();

    for (int rnd = 1; rnd < max_rounds && cur_sz * 100 <= prev_sz * 92 && cur_sz >= 32; ++rnd) {
        prev_sz = cur_sz;
        if (!nrc_compress_half_c4(Span<const IvClass>(arena.nrc_a[0]), Span<const IvClass>(arena.nrc_a[2]),
                                  Span<const IvClass>(arena.nrc_a[1]), Span<const IvClass>(arena.nrc_a[3]),
                                  arena.nrc_b[0], arena.nrc_b[2], arena)) {
            return false;
        }
        if (!nrc_compress_half_c4(Span<const IvClass>(arena.nrc_a[1]), Span<const IvClass>(arena.nrc_a[3]),
                                  Span<const IvClass>(arena.nrc_b[0]), Span<const IvClass>(arena.nrc_b[2]),
                                  arena.nrc_b[1], arena.nrc_b[3], arena)) {
            return false;
        }
        for (int r = 0; r < 4; ++r) arena.nrc_a[r].swap(arena.nrc_b[r]);
        cur_sz = arena.nrc_a[0].size() + arena.nrc_a[1].size() + arena.nrc_a[2].size() + arena.nrc_a[3].size();
    }

    for (int r = 0; r < 4; ++r) out_spans[r] = Span<const IvClass>(arena.nrc_a[r]);
    return true;
}

// ============================================================================
// Coordinate-Deduplicated Segment Trees (Branchless Fastpath + TropVal Fallback)
// Shared leaf coordinate U_BD[pos] combines C (k_C <= pos), B (B.e == U_BD[pos]),
// and D (D.e == U_BD[pos]) with STRICT prefix-stack B/D deletion semantics!
// ============================================================================
template <typename CountSubT, typename CountResT, typename WeightT = int64_t>
struct ProdSegFast {
    using WeightType = WeightT;
    using Traits = SafeWeightTraits<WeightT>;
    using Node = ProdNodeFast<CountSubT, CountResT, WeightT>;
    static constexpr WeightT NEG_INF   = Traits::NEG_INF;
    static constexpr WeightT VALID_CBD = Traits::VALID_CBD;
    int sz = 1;
    Node* tr = nullptr;

    void init_alloc_for_snapshot(int n, std::vector<Node>& buf) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        const size_t need = (size_t)(2 * sz);
        if (buf.size() < need) { buf.reserve(need); buf.resize(need); }
        tr = buf.data();
        Node empty{};
        for (int i = sz + n; i < 2 * sz; ++i) tr[i] = empty;
    }

    void init(int n, std::vector<Node>& buf) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        const size_t need = (size_t)(2 * sz);
        if (buf.size() < need) { buf.reserve(need); buf.resize(need); }
        tr = buf.data();
        Node empty{};
        for (int i = 0; i < 2 * sz; ++i) tr[i] = empty;
    }

    inline void update_leaf_products(int u) {
        Node& nd = tr[u];
        nd.cb = (CountSubT)nd.c * (CountSubT)nd.b;
        nd.cd = (CountSubT)nd.c * (CountSubT)nd.d;
        nd.cbd = (CountResT)nd.cb * (CountResT)nd.d;
        nd.tcb = (WeightT)(nd.tc + nd.tb);
        nd.tcd = (WeightT)(nd.tc + nd.td);
        nd.tcbd = (WeightT)(nd.tc + nd.tb + nd.td);
    }

    inline void pull(int u) {
        const Node& L = tr[u << 1];
        const Node& R = tr[u << 1 | 1];
        Node& P = tr[u];

        P.c = (CountSubT)(L.c + R.c);
        P.b = (CountSubT)(L.b + R.b);
        P.d = (CountSubT)(L.d + R.d);
        P.cb = (CountSubT)(L.cb + R.cb + (CountSubT)(L.c * R.b));
        P.cd = (CountSubT)(L.cd + R.cd + (CountSubT)(L.c * R.d));
        P.cbd = (CountResT)(L.cbd + R.cbd
              + (CountResT)L.cb * (CountResT)R.d
              + (CountResT)L.cd * (CountResT)R.b
              + (CountResT)L.c * (CountResT)R.b * (CountResT)R.d);

        P.tc = (L.tc >= R.tc) ? L.tc : R.tc;
        P.tb = (L.tb >= R.tb) ? L.tb : R.tb;
        P.td = (L.td >= R.td) ? L.td : R.td;
        WeightT cb1 = (L.tcb >= R.tcb) ? L.tcb : R.tcb;
        WeightT cb2 = (WeightT)(L.tc + R.tb);
        P.tcb = (cb1 >= cb2) ? cb1 : cb2;
        WeightT cd1 = (L.tcd >= R.tcd) ? L.tcd : R.tcd;
        WeightT cd2 = (WeightT)(L.tc + R.td);
        P.tcd = (cd1 >= cd2) ? cd1 : cd2;
        WeightT s0 = (L.tcbd >= R.tcbd) ? L.tcbd : R.tcbd;
        WeightT s1 = (WeightT)(L.tcb + R.td);
        WeightT s2 = (WeightT)(L.tcd + R.tb);
        WeightT s3 = (WeightT)(L.tc + R.tb + R.td);
        WeightT m01 = (s0 >= s1) ? s0 : s1;
        WeightT m23 = (s2 >= s3) ? s2 : s3;
        P.tcbd = (m01 >= m23) ? m01 : m23;
    }

    inline void add_c(int pos, uint64_t mult, int64_t mw) {
        int u = pos + sz;
        tr[u].c = (CountSubT)(tr[u].c + (CountSubT)mult);
        WeightT w = (WeightT)mw;
        if (w > tr[u].tc) tr[u].tc = w;
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, uint64_t mult, bool ok, int64_t mw) {
        int u = pos + sz;
        tr[u].b = (CountSubT)mult;
        tr[u].tb = ok ? (WeightT)mw : NEG_INF;
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, uint64_t mult, bool ok, int64_t mw) {
        int u = pos + sz;
        tr[u].d = (CountSubT)mult;
        tr[u].td = ok ? (WeightT)mw : NEG_INF;
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void build_all_leaves(int n_leaves) {
        for (int pos = 0; pos < n_leaves; ++pos) update_leaf_products(sz + pos);
        for (int u = sz - 1; u >= 1; --u) pull(u);
    }
};

// ============================================================================
// 32B Count-Only Segment Tree (for Quantiles & DuckDB Projection Pushdown)
// ============================================================================
template <typename CountSubT, typename CountResT>
struct ProdSegCount {
    using Node = ProdNodeCount<CountSubT, CountResT>;
    int sz = 1;
    Node* tr = nullptr;

    void init_alloc_for_snapshot(int n, std::vector<Node>& buf) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        const size_t need = (size_t)(2 * sz);
        if (buf.size() < need) { buf.reserve(need); buf.resize(need); }
        tr = buf.data();
        Node empty{};
        for (int i = sz + n; i < 2 * sz; ++i) tr[i] = empty;
    }

    void init(int n, std::vector<Node>& buf) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        const size_t need = (size_t)(2 * sz);
        if (buf.size() < need) { buf.reserve(need); buf.resize(need); }
        tr = buf.data();
        Node empty{};
        for (int i = 0; i < 2 * sz; ++i) tr[i] = empty;
    }

    inline void update_leaf_products(int u) {
        Node& nd = tr[u];
        nd.cb = (CountSubT)nd.c * (CountSubT)nd.b;
        nd.cd = (CountSubT)nd.c * (CountSubT)nd.d;
        nd.cbd = (CountResT)nd.cb * (CountResT)nd.d;
    }

    inline void pull(int u) {
        const Node& L = tr[u << 1];
        const Node& R = tr[u << 1 | 1];
        Node& P = tr[u];
        P.c = (CountSubT)(L.c + R.c);
        P.b = (CountSubT)(L.b + R.b);
        P.d = (CountSubT)(L.d + R.d);
        P.cb = (CountSubT)(L.cb + R.cb + (CountSubT)(L.c * R.b));
        P.cd = (CountSubT)(L.cd + R.cd + (CountSubT)(L.c * R.d));
        P.cbd = (CountResT)(L.cbd + R.cbd
              + (CountResT)L.cb * (CountResT)R.d
              + (CountResT)L.cd * (CountResT)R.b
              + (CountResT)L.c * (CountResT)R.b * (CountResT)R.d);
    }

    inline void add_c(int pos, uint64_t mult, int64_t) {
        int u = pos + sz;
        tr[u].c = (CountSubT)(tr[u].c + (CountSubT)mult);
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, uint64_t mult, bool, int64_t) {
        int u = pos + sz;
        tr[u].b = (CountSubT)mult;
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, uint64_t mult, bool, int64_t) {
        int u = pos + sz;
        tr[u].d = (CountSubT)mult;
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void build_all_leaves(int n_leaves) {
        for (int pos = 0; pos < n_leaves; ++pos) update_leaf_products(sz + pos);
        for (int u = sz - 1; u >= 1; --u) pull(u);
    }
};

// Bitmask-guarded __int128-tropical fallback ProdSeg for extreme weights (|w| > 1e15, e.g. -2e17 or 3e18)
struct ProdSegMask {
    using Node = ProdNodeMask;
    int sz = 1;
    ProdNodeMask* tr = nullptr;

    void init_alloc_for_snapshot(int n, std::vector<ProdNodeMask>& buf) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        const size_t need = (size_t)(2 * sz);
        if (buf.size() < need) { buf.reserve(need); buf.resize(need); }
        tr = buf.data();
        ProdNodeMask empty{};
        for (int i = sz + n; i < 2 * sz; ++i) tr[i] = empty;
    }

    void init(int n, std::vector<ProdNodeMask>& buf) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        const size_t need = (size_t)(2 * sz);
        if (buf.size() < need) { buf.reserve(need); buf.resize(need); }
        tr = buf.data();
        ProdNodeMask empty{};
        for (int i = 0; i < 2 * sz; ++i) tr[i] = empty;
    }

    static inline void relax(uint8_t& pm, uint8_t bit, __int128& dst, __int128 cand) {
        if (!(pm & bit) || cand > dst) { dst = cand; pm |= bit; }
    }

    inline void update_leaf_products(int u) {
        auto& nd = tr[u];
        nd.cb = nd.c * nd.b;
        nd.cd = nd.c * nd.d;
        nd.cbd = (__int128)nd.cb * (__int128)nd.d;
        nd.tm &= (uint8_t)(TM_C | TM_B | TM_D);
        if ((nd.tm & (TM_C | TM_B)) == (TM_C | TM_B)) { nd.tcb = nd.tc + nd.tb; nd.tm |= TM_CB; }
        if ((nd.tm & (TM_C | TM_D)) == (TM_C | TM_D)) { nd.tcd = nd.tc + nd.td; nd.tm |= TM_CD; }
        if ((nd.tm & (TM_C | TM_B | TM_D)) == (TM_C | TM_B | TM_D)) {
            nd.tcbd = nd.tc + nd.tb + nd.td;
            nd.tm |= TM_CBD;
        }
    }

    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        P.c = L.c + R.c; P.b = L.b + R.b; P.d = L.d + R.d;
        P.cb = L.cb + R.cb + L.c * R.b;
        P.cd = L.cd + R.cd + L.c * R.d;
        P.cbd = L.cbd + R.cbd
              + (__int128)L.cb * (__int128)R.d
              + (__int128)L.cd * (__int128)R.b
              + (__int128)L.c * (__int128)R.b * (__int128)R.d;

        uint8_t lm = L.tm, rm = R.tm, pm = 0;
        if (lm & TM_C) { P.tc = L.tc; pm |= TM_C; }
        if (rm & TM_C) relax(pm, TM_C, P.tc, R.tc);
        if (lm & TM_B) { P.tb = L.tb; pm |= TM_B; }
        if (rm & TM_B) relax(pm, TM_B, P.tb, R.tb);
        if (lm & TM_D) { P.td = L.td; pm |= TM_D; }
        if (rm & TM_D) relax(pm, TM_D, P.td, R.td);

        if (lm & TM_CB) { P.tcb = L.tcb; pm |= TM_CB; }
        if (rm & TM_CB) relax(pm, TM_CB, P.tcb, R.tcb);
        if ((lm & TM_C) && (rm & TM_B)) relax(pm, TM_CB, P.tcb, L.tc + R.tb);

        if (lm & TM_CD) { P.tcd = L.tcd; pm |= TM_CD; }
        if (rm & TM_CD) relax(pm, TM_CD, P.tcd, R.tcd);
        if ((lm & TM_C) && (rm & TM_D)) relax(pm, TM_CD, P.tcd, L.tc + R.td);

        if (lm & TM_CBD) { P.tcbd = L.tcbd; pm |= TM_CBD; }
        if (rm & TM_CBD) relax(pm, TM_CBD, P.tcbd, R.tcbd);
        if ((lm & TM_CB) && (rm & TM_D)) relax(pm, TM_CBD, P.tcbd, L.tcb + R.td);
        if ((lm & TM_CD) && (rm & TM_B)) relax(pm, TM_CBD, P.tcbd, L.tcd + R.tb);
        if ((lm & TM_C) && (rm & TM_B) && (rm & TM_D)) relax(pm, TM_CBD, P.tcbd, L.tc + R.tb + R.td);
        P.tm = pm;
    }

    inline void add_c(int pos, uint64_t mult, int64_t mw) {
        int u = pos + sz;
        tr[u].c += mult;
        relax(tr[u].tm, TM_C, tr[u].tc, (__int128)mw);
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_b(int pos, uint64_t mult, bool ok, int64_t mw) {
        int u = pos + sz;
        tr[u].b = mult;
        if (ok) { tr[u].tb = (__int128)mw; tr[u].tm |= TM_B; }
        else { tr[u].tm &= (uint8_t)~TM_B; }
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void set_d(int pos, uint64_t mult, bool ok, int64_t mw) {
        int u = pos + sz;
        tr[u].d = mult;
        if (ok) { tr[u].td = (__int128)mw; tr[u].tm |= TM_D; }
        else { tr[u].tm &= (uint8_t)~TM_D; }
        update_leaf_products(u);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }

    inline void build_all_leaves(int n_leaves) {
        for (int pos = 0; pos < n_leaves; ++pos) update_leaf_products(sz + pos);
        for (int u = sz - 1; u >= 1; --u) pull(u);
    }
};

// ============================================================================
// Event Preparation & Snapshot-Seeded Parallel Sweep Support (28B Compact Snapshots)
// ============================================================================
struct LeafSnapshot32 {
    uint32_t c = 0, b = 0, d = 0;
    int32_t tc = 0, tb = 0, td = 0;
    uint8_t tm = 0;
};
static_assert(sizeof(LeafSnapshot32) == 28, "LeafSnapshot32 must be 28B");

struct LeafSnapshot64 {
    uint32_t c = 0, b = 0, d = 0;
    uint8_t tm = 0;
    int64_t tc = 0, tb = 0, td = 0;
};

struct PreparedRotation {
    int n_leaves = 0;
    bool use_fast = true;
    bool use_w32 = true;
    bool use_u32_sub = false;
    bool use_u64_res = true;
    bool count_only = false;
    std::vector<ProdEv> evs;
    std::vector<size_t> chunk_starts; // size P+1 (chunk_starts[0]=0, chunk_starts[P]=evs.size())
    std::vector<std::vector<LeafSnapshot32>> snaps32; // size P when use_w32 || count_only
    std::vector<std::vector<LeafSnapshot64>> snaps64; // size P when !use_w32 && !count_only

    inline size_t node_bytes() const {
        if (count_only) {
            if (use_u32_sub && use_u64_res) return sizeof(ProdNodeCount<uint32_t, uint64_t>);
            if (use_u64_res) return sizeof(ProdNodeCount<uint64_t, uint64_t>);
            return sizeof(ProdNodeCount<uint64_t, __int128>);
        }
        if (!use_fast) return sizeof(ProdNodeMask);
        if (use_w32) {
            if (use_u32_sub && use_u64_res) return sizeof(ProdNodeFast<uint32_t, uint64_t, int32_t>);
            if (use_u64_res) return sizeof(ProdNodeFast<uint64_t, uint64_t, int32_t>);
            return sizeof(ProdNodeFast<uint64_t, __int128, int32_t>);
        }
        if (use_u32_sub && use_u64_res) return sizeof(ProdNodeFast<uint32_t, uint64_t, int64_t>);
        if (use_u64_res) return sizeof(ProdNodeFast<uint64_t, uint64_t, int64_t>);
        return sizeof(ProdNodeFast<uint64_t, __int128, int64_t>);
    }
};

static inline void sort_evs_inplace(std::vector<ProdEv>& evs, ScratchArena& arena) {
    const size_t E = evs.size();
    if (E <= 1) return;
    if (E < 96 || E >= (1ULL << 28)) {
        std::sort(evs.begin(), evs.end(), [](const ProdEv& x, const ProdEv& y) {
            uint32_t sx = (x.meta >> 4) & 0xFu;
            uint32_t sy = (y.meta >> 4) & 0xFu;
            return x.t != y.t ? x.t > y.t : sx > sy;
        });
        return;
    }
    // Strictly typed uint64_t scratch vectors (zero cross-type reinterpret_cast!)
    auto& pk_vec = arena.u64_a;
    auto& tmp_vec = arena.u64_b;
    if (pk_vec.size() < E) { pk_vec.reserve(E); pk_vec.resize(E); }
    if (tmp_vec.size() < E) { tmp_vec.reserve(E); tmp_vec.resize(E); }
    uint64_t* pk = pk_vec.data();
    uint64_t* pk_tmp = tmp_vec.data();
    for (size_t i = 0; i < E; ++i) {
        uint32_t ut = (uint32_t)evs[i].t ^ 0x80000000u;
        uint32_t sub = (evs[i].meta >> 4) & 0xFu;
        uint64_t asc36 = ((uint64_t)ut << 4) | (uint64_t)sub;
        uint64_t desc36 = asc36 ^ 0xFFFFFFFFFULL;
        pk[i] = (desc36 << 28) | (uint64_t)i;
    }
    radix_sort_u64_masked(pk, pk_tmp, E, 28, 64);

    // In-place cycle permutation via bitset (saves full evs_tmp copy!)
    size_t words = (E + 63) >> 6;
    auto& vis = arena.bitset;
    vis.assign(words, 0ULL);
    for (size_t i = 0; i < E; ++i) {
        if ((vis[i >> 6] >> (i & 63)) & 1ULL) continue;
        size_t cur = i;
        size_t nxt = (size_t)(pk[cur] & 0x0FFFFFFFULL);
        if (nxt == cur) {
            vis[cur >> 6] |= (1ULL << (cur & 63));
            continue;
        }
        ProdEv tmp = evs[cur];
        while (nxt != i) {
            evs[cur] = evs[nxt];
            vis[cur >> 6] |= (1ULL << (cur & 63));
            cur = nxt;
            nxt = (size_t)(pk[cur] & 0x0FFFFFFFULL);
        }
        evs[cur] = tmp;
        vis[cur >> 6] |= (1ULL << (cur & 63));
    }
}

// Emits grouped insertion + prefix-stack deletion events for B (kind_set=1, kind_clr=2) or D (3, 4)
static inline void emit_bd_prefix_events(Span<const IvClass> rel, int32_t min_C_s,
                                         const std::vector<int32_t>& u_bd,
                                         uint32_t ins_sub, uint8_t kind_set, uint8_t kind_clr,
                                         ScratchArena& arena, std::vector<ProdEv>& evs) {
    const int m_bd = (int)u_bd.size();
    auto& cnt = arena.u32_a;
    auto& off = arena.u32_b;
    auto& pos_arr = arena.i32_c;
    cnt.assign(m_bd, 0);
    pos_arr.resize(rel.size());

    size_t valid_n = 0;
    for (size_t i = 0; i < rel.size(); ++i) {
        if (rel[i].e <= min_C_s) {
            pos_arr[i] = -1;
            continue;
        }
        int32_t pos = (int32_t)(std::lower_bound(u_bd.begin(), u_bd.end(), rel[i].e) - u_bd.begin());
        pos_arr[i] = pos;
        cnt[pos]++;
        valid_n++;
    }
    if (valid_n == 0) return;

    off.resize(m_bd + 1);
    off[0] = 0;
    for (int p = 0; p < m_bd; ++p) off[p + 1] = off[p] + cnt[p];
    // Reuse cnt as cursor
    std::memcpy(cnt.data(), off.data(), (size_t)m_bd * sizeof(uint32_t));

    auto& items_vec = arena.bd_items;
    if (items_vec.size() < valid_n) {
        items_vec.reserve(valid_n);
        items_vec.resize(valid_n);
    }
    ScratchArena::BDItem* items = items_vec.data();
    // Forward iteration preserves ascending s order inside every e-bucket!
    for (size_t i = 0; i < rel.size(); ++i) {
        int32_t p = pos_arr[i];
        if (p >= 0) {
            items[cnt[p]++] = {rel[i].s, 0, rel[i].mult, rel[i].max_w};
        }
    }

    for (int p = 0; p < m_bd; ++p) {
        uint32_t l = off[p], r = off[p + 1];
        if (l == r) continue;
        // Defensive check: ensure ascending s and coalesce equal-s entries if caller passed unconsolidated
        bool sorted_ok = true;
        for (uint32_t j = l + 1; j < r; ++j) {
            if (items[j].s < items[j - 1].s) { sorted_ok = false; break; }
        }
        if (!sorted_ok) {
            std::sort(items + l, items + r,
                      [](const ScratchArena::BDItem& a, const ScratchArena::BDItem& b) { return a.s < b.s; });
        }
        uint32_t k = l;
        for (uint32_t j = l; j < r; ++j) {
            if (k > l && items[k - 1].s == items[j].s) {
                items[k - 1].mult += items[j].mult;
                if (items[j].mw > items[k - 1].mw) items[k - 1].mw = items[j].mw;
            } else {
                items[k++] = items[j];
            }
        }
        // Build running prefix sums & max weights in-place over [l, k)
        for (uint32_t j = l + 1; j < k; ++j) {
            items[j].mult += items[j - 1].mult;
            if (items[j - 1].mw > items[j].mw) items[j].mw = items[j - 1].mw;
        }
        // Single grouped activation at t = u_bd[p]
        evs.push_back(ProdEv{
            u_bd[p],
            pack_ev_meta((uint32_t)p, ins_sub, kind_set),
            items[k - 1].mult,
            items[k - 1].mw
        });
        // Deletion / step-down events at each distinct s
        evs.push_back(ProdEv{
            items[l].s,
            pack_ev_meta((uint32_t)p, 10u, kind_clr),
            0,
            0
        });
        for (uint32_t j = l + 1; j < k; ++j) {
            evs.push_back(ProdEv{
                items[j].s,
                pack_ev_meta((uint32_t)p, 10u, kind_set),
                items[j - 1].mult,
                items[j - 1].mw
            });
        }
    }
}

static inline bool prepare_c4_rotation(Span<const IvClass> A, Span<const IvClass> B,
                                       Span<const IvClass> C, Span<const IvClass> D,
                                       int rA, int rB, int rC, int rD,
                                       ScratchArena& arena,
                                       int& out_n_leaves, bool& out_use_fast, bool& out_use_w32,
                                       bool& out_use_u32_sub, bool& out_use_u64_res,
                                       std::vector<ProdEv>& out_evs) {
    out_evs.clear();
    out_n_leaves = 0;
    if (A.empty() || B.empty() || C.empty() || D.empty()) return false;

    uint64_t sumC = 0, sumB = 0, sumD = 0, max_abs_w = 0;
    int32_t min_C_s = std::numeric_limits<int32_t>::max();
    for (const auto& x : C) {
        sumC += (uint64_t)x.mult;
        if (x.s < min_C_s) min_C_s = x.s;
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    for (const auto& x : B) {
        sumB += (uint64_t)x.mult;
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    for (const auto& x : D) {
        sumD += (uint64_t)x.mult;
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    for (const auto& x : A) {
        uint64_t aw = abs_u64(x.max_w);
        if (aw > max_abs_w) max_abs_w = aw;
    }
    if (sumC > 3000000000ULL || sumB > 3000000000ULL || sumD > 3000000000ULL) {
        throw std::overflow_error("Cumulative multiplicity exceeds uint64 cb/cd safety bound");
    }

    auto& u_bd = arena.i32_a;
    u_bd.clear();
    u_bd.reserve(B.size() + D.size());
    for (const auto& x : B) if (x.e > min_C_s) u_bd.push_back(x.e);
    for (const auto& x : D) if (x.e > min_C_s) u_bd.push_back(x.e);
    if (u_bd.empty()) return false;

    radix_sort_i32(u_bd, arena.i32_b);
    u_bd.erase(std::unique(u_bd.begin(), u_bd.end()), u_bd.end());
    const int m_bd = (int)u_bd.size();
    if (m_bd >= (1 << 24)) throw std::runtime_error("Unique leaf count exceeds 24-bit ProdEv meta bound");
    const int32_t max_bd_e = u_bd[m_bd - 1];

    out_evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
    const uint32_t subC = (rC > rA) ? 8u : 2u;
    const uint32_t subB = (rB > rA) ? 8u : 2u;
    const uint32_t subD = (rD > rA) ? 8u : 2u;

    for (size_t i = 0; i < C.size(); ++i) {
        if (C[i].s >= max_bd_e) continue;
        uint32_t posC = (uint32_t)(std::upper_bound(u_bd.begin(), u_bd.end(), C[i].s) - u_bd.begin());
        if (posC < (uint32_t)m_bd) {
            out_evs.push_back(ProdEv{C[i].e, pack_ev_meta(posC, subC, 0u), C[i].mult, C[i].max_w});
        }
    }
    emit_bd_prefix_events(B, min_C_s, u_bd, subB, 1u, 2u, arena, out_evs);
    emit_bd_prefix_events(D, min_C_s, u_bd, subD, 3u, 4u, arena, out_evs);
    for (size_t i = 0; i < A.size(); ++i) {
        out_evs.push_back(ProdEv{A[i].e, pack_ev_meta(0u, 5u, 5u), A[i].mult, A[i].max_w});
    }

    sort_evs_inplace(out_evs, arena);

    out_n_leaves = m_bd;
    out_use_fast = (max_abs_w <= (uint64_t)V3_SAFE_WEIGHT_BOUND);
    out_use_w32 = (max_abs_w <= (uint64_t)V3_SAFE32_WEIGHT_BOUND);
    out_use_u32_sub = (sumC <= 65535ULL && sumB <= 65535ULL && sumD <= 65535ULL);
    unsigned __int128 prod3 = (unsigned __int128)sumC * (unsigned __int128)sumB * (unsigned __int128)sumD;
    out_use_u64_res = (prod3 <= (unsigned __int128)std::numeric_limits<uint64_t>::max());
    return !out_evs.empty();
}

template <typename SegT> struct is_prod_count_seg : std::false_type {};
template <typename S, typename R> struct is_prod_count_seg<ProdSegCount<S, R>> : std::true_type {};

template <typename SegT>
static inline ProductResult run_prod_seg_sweep(SegT& st, const ProdEv* evs, size_t start_idx, size_t end_idx) {
    __int128 cnt = 0;
    TropVal best{false, 0};
    TropVal128 best128{false, 0};
    for (size_t idx = start_idx; idx < end_idx; ++idx) {
        const ProdEv& ev = evs[idx];
        uint32_t kind = ev.meta & 0xFu;
        uint32_t pos = ev.meta >> 8;
        if (kind == 0u) {
            st.add_c((int)pos, (uint64_t)ev.mult, ev.mw);
        } else if (kind == 1u) {
            st.set_b((int)pos, (uint64_t)ev.mult, true, ev.mw);
        } else if (kind == 2u) {
            st.set_b((int)pos, 0, false, 0);
        } else if (kind == 3u) {
            st.set_d((int)pos, (uint64_t)ev.mult, true, ev.mw);
        } else if (kind == 4u) {
            st.set_d((int)pos, 0, false, 0);
        } else {
            cnt = checked_add_i128(cnt, checked_mul_i128((__int128)ev.mult, (__int128)st.tr[1].cbd));
            if constexpr (is_prod_count_seg<SegT>::value) {
                // Count-only mode (32B node): zero tropical arithmetic
            } else if constexpr (!std::is_same_v<SegT, ProdSegMask>) {
                if (st.tr[1].tcbd >= SegT::VALID_CBD) {
                    int64_t cand = ev.mw + (int64_t)st.tr[1].tcbd;
                    if (!best.ok || cand > best.val) { best.ok = true; best.val = cand; }
                }
            } else {
                if (st.tr[1].tm & TM_CBD) {
                    __int128 cand = (__int128)ev.mw + st.tr[1].tcbd;
                    if (!best128.ok || cand > best128.val) { best128.ok = true; best128.val = cand; }
                }
            }
        }
    }
    if constexpr (std::is_same_v<SegT, ProdSegMask>) {
        return {cnt, tv_to_i64(best128)};
    }
    return {cnt, best};
}

template <typename SegT, typename SnapT>
static inline void seed_seg_from_snapshot(SegT& st, int n_leaves, const std::vector<SnapT>& snap,
                                          std::vector<typename SegT::Node>& buf) {
    if (snap.empty()) {
        st.init(n_leaves, buf);
        return;
    }
    st.init_alloc_for_snapshot(n_leaves, buf);
    for (int pos = 0; pos < n_leaves; ++pos) {
        const auto& s = snap[pos];
        auto& nd = st.tr[st.sz + pos];
        if constexpr (is_prod_count_seg<SegT>::value) {
            nd.c = (decltype(nd.c))s.c;
            nd.b = (decltype(nd.b))s.b;
            nd.d = (decltype(nd.d))s.d;
        } else if constexpr (!std::is_same_v<SegT, ProdSegMask>) {
            using WT = typename SegT::WeightType;
            nd.c = (decltype(nd.c))s.c;
            nd.b = (decltype(nd.b))s.b;
            nd.d = (decltype(nd.d))s.d;
            nd.tc = (s.tm & TM_C) ? (WT)s.tc : SegT::NEG_INF;
            nd.tb = (s.tm & TM_B) ? (WT)s.tb : SegT::NEG_INF;
            nd.td = (s.tm & TM_D) ? (WT)s.td : SegT::NEG_INF;
        } else {
            nd.c = s.c; nd.b = s.b; nd.d = s.d;
            nd.tc = (__int128)s.tc; nd.tb = (__int128)s.tb; nd.td = (__int128)s.td;
            nd.tm = s.tm;
        }
    }
    st.build_all_leaves(n_leaves);
}

template <typename SegT, typename SnapT>
static inline ProductResult run_seg_with_optional_snap(int n_leaves, const ProdEv* evs, size_t l, size_t r,
                                                       const std::vector<SnapT>* snap,
                                                       ScratchArena& arena, size_t base_mem, size_t* peak_mem) {
    SegT st;
    auto& seg_nodes = arena.seg_vec<typename SegT::Node>();
    if (snap && !snap->empty()) {
        seed_seg_from_snapshot(st, n_leaves, *snap, seg_nodes);
    } else {
        st.init(n_leaves, seg_nodes);
    }
    arena.update_peak(base_mem, peak_mem);
    return run_prod_seg_sweep(st, evs, l, r);
}

template <typename SnapT>
static inline ProductResult dispatch_prod_seg_snap(int n_leaves, bool use_fast, bool use_w32,
                                                    bool use_u32_sub, bool use_u64_res, bool count_only,
                                                    const ProdEv* evs, size_t l, size_t r,
                                                    const std::vector<SnapT>* snap,
                                                    ScratchArena& arena, size_t base_mem, size_t* peak_mem) {
    if (count_only) {
        if (use_u32_sub && use_u64_res)
            return run_seg_with_optional_snap<ProdSegCount<uint32_t, uint64_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
        if (use_u64_res)
            return run_seg_with_optional_snap<ProdSegCount<uint64_t, uint64_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
        return run_seg_with_optional_snap<ProdSegCount<uint64_t, __int128>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
    }
    if (!use_fast) {
        return run_seg_with_optional_snap<ProdSegMask>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
    }
    if (use_w32) {
        if (use_u32_sub && use_u64_res)
            return run_seg_with_optional_snap<ProdSegFast<uint32_t, uint64_t, int32_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
        if (use_u64_res)
            return run_seg_with_optional_snap<ProdSegFast<uint64_t, uint64_t, int32_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
        return run_seg_with_optional_snap<ProdSegFast<uint64_t, __int128, int32_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
    }
    if (use_u32_sub && use_u64_res)
        return run_seg_with_optional_snap<ProdSegFast<uint32_t, uint64_t, int64_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
    if (use_u64_res)
        return run_seg_with_optional_snap<ProdSegFast<uint64_t, uint64_t, int64_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
    return run_seg_with_optional_snap<ProdSegFast<uint64_t, __int128, int64_t>>(n_leaves, evs, l, r, snap, arena, base_mem, peak_mem);
}

// Backward-compatible wrapper for exp_addons (no snapshot)
static inline ProductResult dispatch_prod_seg(int n_leaves, bool use_fast, bool use_w32,
                                              bool use_u32_sub, bool use_u64_res,
                                              const ProdEv* evs, size_t l, size_t r,
                                              const std::vector<LeafSnapshot64>* snap,
                                              ScratchArena& arena, size_t base_mem, size_t* peak_mem) {
    return dispatch_prod_seg_snap<LeafSnapshot64>(n_leaves, use_fast, use_w32, use_u32_sub, use_u64_res, false,
                                                  evs, l, r, snap, arena, base_mem, peak_mem);
}

static inline ProductResult execute_prepared_chunk(const PreparedRotation& rot, size_t chunk_idx,
                                                   ScratchArena& arena, size_t base_mem, size_t* peak_mem) {
    size_t l = rot.chunk_starts[chunk_idx];
    size_t r = rot.chunk_starts[chunk_idx + 1];
    if (l >= r) return {0, TropVal{false, 0}};
    if (rot.use_w32 || rot.count_only) {
        const std::vector<LeafSnapshot32>* sp = (!rot.snaps32.empty()) ? &rot.snaps32[chunk_idx] : nullptr;
        return dispatch_prod_seg_snap(rot.n_leaves, rot.use_fast, rot.use_w32, rot.use_u32_sub, rot.use_u64_res, rot.count_only,
                                      rot.evs.data(), l, r, sp, arena, base_mem, peak_mem);
    }
    const std::vector<LeafSnapshot64>* sp = (!rot.snaps64.empty()) ? &rot.snaps64[chunk_idx] : nullptr;
    return dispatch_prod_seg_snap(rot.n_leaves, rot.use_fast, rot.use_w32, rot.use_u32_sub, rot.use_u64_res, rot.count_only,
                                  rot.evs.data(), l, r, sp, arena, base_mem, peak_mem);
}

template <typename SnapT>
static inline void build_rotation_snapshots_typed(PreparedRotation& rot, int P,
                                                  std::vector<std::vector<SnapT>>& snaps) {
    using WSnapT = decltype(SnapT{}.tc);
    const size_t E = rot.evs.size();
    P = std::max(1, std::min<int>(P, (int)std::max<size_t>(1, E / 256)));
    rot.chunk_starts.assign(P + 1, 0);
    snaps.assign(P, {});
    if (P == 1 || E == 0) {
        rot.chunk_starts[1] = E;
        return;
    }

    int log_n = 1;
    for (int t = rot.n_leaves; t > 1; t >>= 1) log_n++;
    uint64_t tot_work = 0;
    for (size_t i = 0; i < E; ++i) {
        tot_work += ((rot.evs[i].meta & 0xFu) == 5u) ? 1ULL : (uint64_t)log_n;
    }

    std::vector<SnapT> cur(rot.n_leaves);
    uint64_t acc = 0;
    int next_p = 1;
    uint64_t next_target = (tot_work * (uint64_t)next_p) / (uint64_t)P;

    for (size_t i = 0; i < E; ++i) {
        while (next_p < P && acc >= next_target) {
            rot.chunk_starts[next_p] = i;
            snaps[next_p] = cur;
            next_p++;
            next_target = (tot_work * (uint64_t)next_p) / (uint64_t)P;
        }
        const ProdEv& ev = rot.evs[i];
        uint32_t kind = ev.meta & 0xFu;
        uint32_t pos = ev.meta >> 8;
        if (kind == 0u) {
            cur[pos].c += (uint32_t)ev.mult;
            WSnapT w = (WSnapT)ev.mw;
            if (!(cur[pos].tm & TM_C) || w > cur[pos].tc) {
                cur[pos].tc = w;
                cur[pos].tm |= TM_C;
            }
            acc += (uint64_t)log_n;
        } else if (kind == 1u) {
            cur[pos].b = (uint32_t)ev.mult;
            cur[pos].tb = (WSnapT)ev.mw;
            cur[pos].tm |= TM_B;
            acc += (uint64_t)log_n;
        } else if (kind == 2u) {
            cur[pos].b = 0;
            cur[pos].tm &= (uint8_t)~TM_B;
            acc += (uint64_t)log_n;
        } else if (kind == 3u) {
            cur[pos].d = (uint32_t)ev.mult;
            cur[pos].td = (WSnapT)ev.mw;
            cur[pos].tm |= TM_D;
            acc += (uint64_t)log_n;
        } else if (kind == 4u) {
            cur[pos].d = 0;
            cur[pos].tm &= (uint8_t)~TM_D;
            acc += (uint64_t)log_n;
        } else {
            acc += 1ULL;
        }
    }
    while (next_p <= P) {
        rot.chunk_starts[next_p] = E;
        if (next_p < P) snaps[next_p] = cur;
        next_p++;
    }
}

static inline void build_rotation_snapshots(PreparedRotation& rot, int P) {
    rot.snaps32.clear();
    rot.snaps64.clear();
    if (rot.use_w32 || rot.count_only) {
        build_rotation_snapshots_typed(rot, P, rot.snaps32);
    } else {
        build_rotation_snapshots_typed(rot, P, rot.snaps64);
    }
}

static inline ProductResult c4_prod_role_cls(Span<const IvClass> A, Span<const IvClass> B,
                                             Span<const IvClass> C, Span<const IvClass> D,
                                             int rA, int rB, int rC, int rD,
                                             ScratchArena& arena, size_t base_mem = 0,
                                             size_t* peak_mem = nullptr, bool count_only = false) {
    int n_leaves = 0;
    bool use_fast = true, use_w32 = true, use_u32_sub = false, use_u64_res = true;
    if (!prepare_c4_rotation(A, B, C, D, rA, rB, rC, rD, arena,
                             n_leaves, use_fast, use_w32, use_u32_sub, use_u64_res, arena.evs)) {
        return {0, TropVal{false, 0}};
    }
    return dispatch_prod_seg_snap<LeafSnapshot32>(n_leaves, use_fast, use_w32, use_u32_sub, use_u64_res, count_only,
                                                  arena.evs.data(), 0, arena.evs.size(), nullptr, arena, base_mem, peak_mem);
}

static inline ProductResult c4_prod_cls_raw(const std::array<Span<const IvClass>, 4>& R,
                                            ScratchArena& arena, size_t base_mem = 0,
                                            size_t* peak_mem = nullptr, bool count_only = false) {
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty()) return {0, TropVal{false, 0}};
    auto p0 = c4_prod_role_cls(R[0], R[1], R[2], R[3], 0, 1, 2, 3, arena, base_mem, peak_mem, count_only);
    auto p1 = c4_prod_role_cls(R[1], R[2], R[3], R[0], 1, 2, 3, 0, arena, base_mem, peak_mem, count_only);
    auto p2 = c4_prod_role_cls(R[2], R[3], R[0], R[1], 2, 3, 0, 1, arena, base_mem, peak_mem, count_only);
    auto p3 = c4_prod_role_cls(R[3], R[0], R[1], R[2], 3, 0, 1, 2, arena, base_mem, peak_mem, count_only);
    __int128 tot = checked_add_i128(checked_add_i128(p0.count, p1.count), checked_add_i128(p2.count, p3.count));
    return {tot,
            count_only ? TropVal{false, 0} : tv_max(tv_max(p0.trop, p1.trop), tv_max(p2.trop, p3.trop))};
}

// CyclicFAQ-Pure-v3 on a single Gap-Split island: NRC + coordinate-dedup fastpath ProdSeg
static inline ProductResult c4_pure_island_v3(const std::array<Span<const IvClass>, 4>& R,
                                              ScratchArena& arena, size_t base_mem = 0,
                                              size_t* peak_mem = nullptr, bool count_only = false) {
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty()) return {0, TropVal{false, 0}};
    std::array<Span<const IvClass>, 4> comp;
    if (!nrc_compress_c4(R, comp, arena)) {
        return {0, TropVal{false, 0}};
    }
    return c4_prod_cls_raw(comp, arena, base_mem, peak_mem, count_only);
}

// ============================================================================
// Baseline 1: Lean-Wedge (O(N)-RAM Pre-Sorted Interval Tree Streaming)
// ============================================================================
struct StaticMaxEndIndex {
    Span<const IvClass> V;
    int n = 0, sz = 1;
    std::vector<int32_t> max_e;
    std::vector<int32_t> starts;

    void build(Span<const IvClass> vec) {
        V = vec;
        n = (int)vec.size();
        starts.resize(n);
        for (int i = 0; i < n; ++i) starts[i] = vec[i].s;
        if (n <= 48) { max_e.clear(); return; }
        sz = 1;
        while (sz < n) sz <<= 1;
        max_e.assign(2 * sz, std::numeric_limits<int32_t>::min());
        for (int i = 0; i < n; ++i) max_e[sz + i] = vec[i].e;
        for (int u = sz - 1; u >= 1; --u) max_e[u] = std::max(max_e[u << 1], max_e[u << 1 | 1]);
    }

    size_t mem_bytes() const { return vec_bytes(max_e) + vec_bytes(starts); }

    template <typename Fn>
    void for_each_overlap(int32_t qs, int32_t qe, Fn&& fn) const {
        if (n == 0) return;
        int hi = (int)(std::lower_bound(starts.begin(), starts.end(), qe) - starts.begin());
        if (hi == 0) return;
        if (n <= 48) {
            for (int i = 0; i < hi; ++i) if (V[i].e > qs) fn(i);
            return;
        }
        int stk_u[64], stk_l[64], stk_r[64];
        int top = 0;
        if (max_e[1] > qs) { stk_u[0] = 1; stk_l[0] = 0; stk_r[0] = sz; top = 1; }
        while (top > 0) {
            --top;
            int u = stk_u[top], l = stk_l[top], r = stk_r[top];
            if (l >= hi || max_e[u] <= qs) continue;
            if (r - l == 1) {
                fn(l);
            } else {
                int mid = (l + r) >> 1;
                int rc = u << 1 | 1, lc = u << 1;
                if (mid < hi && max_e[rc] > qs) { stk_u[top] = rc; stk_l[top] = mid; stk_r[top] = r; ++top; }
                if (max_e[lc] > qs) { stk_u[top] = lc; stk_l[top] = l; stk_r[top] = mid; ++top; }
            }
        }
    }
};

static inline bool lean_wedge_prod_cls(const std::array<Span<const IvClass>, 4>& R,
                                       std::chrono::steady_clock::time_point deadline,
                                       __int128& out_cnt, TropVal& out_trop,
                                       ScratchArena& arena, size_t base_mem = 0,
                                       size_t* peak_mem = nullptr) {
    out_cnt = 0;
    out_trop = TropVal{false, 0};
    if (std::chrono::steady_clock::now() > deadline) return false;
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty()) return true;

    int rot = 0;
    for (int k = 1; k < 4; ++k) if (R[k].size() < R[rot].size()) rot = k;
    const auto R0 = R[rot];
    const auto R1 = R[(rot + 1) & 3];
    const auto R2 = R[(rot + 2) & 3];
    const auto R3 = R[(rot + 3) & 3];

    StaticMaxEndIndex idx1, idx2, idx3;
    idx1.build(R1);
    idx2.build(R2);
    idx3.build(R3);

    auto& cntB = arena.wedge_cnt;
    auto& maxB = arena.wedge_max128;
    auto& touched = arena.wedge_touched;
    cntB.assign(R2.size(), 0);
    maxB.assign(R2.size(), 0);
    touched.clear();
    if (touched.capacity() < std::min<size_t>(R2.size(), 256)) {
        touched.reserve(std::min<size_t>(R2.size(), 256));
    }

    auto record_mem = [&]() {
        if (peak_mem) {
            size_t m = base_mem + arena.current_bytes() + idx1.mem_bytes() + idx2.mem_bytes() + idx3.mem_bytes();
            if (m > *peak_mem) *peak_mem = m;
        }
    };
    record_mem();

    TropVal128 best_t{false, 0};
    for (size_t a = 0; a < R0.size(); ++a) {
        if ((a & 31) == 0 && std::chrono::steady_clock::now() > deadline) { record_mem(); return false; }
        const auto& xa = R0[a];
        touched.clear();
        idx1.for_each_overlap(xa.s, xa.e, [&](int b) {
            const auto& xb = R1[b];
            idx2.for_each_overlap(xb.s, xb.e, [&](int c) {
                if (cntB[c] == 0) {
                    touched.push_back(c);
                    maxB[c] = (__int128)xb.max_w;
                } else if ((__int128)xb.max_w > maxB[c]) {
                    maxB[c] = (__int128)xb.max_w;
                }
                cntB[c] += xb.mult;
            });
        });
        if (touched.empty()) continue;
        __int128 sub_c = 0;
        TropVal128 sub_t{false, 0};
        idx3.for_each_overlap(xa.s, xa.e, [&](int d) {
            const auto& xd = R3[d];
            idx2.for_each_overlap(xd.s, xd.e, [&](int c) {
                if (cntB[c] > 0) {
                    sub_c += cntB[c] * xd.mult * R2[c].mult;
                    __int128 cand = maxB[c] + (__int128)xd.max_w + (__int128)R2[c].max_w;
                    if (!sub_t.ok || cand > sub_t.val) { sub_t.ok = true; sub_t.val = cand; }
                }
            });
        });
        out_cnt += sub_c * xa.mult;
        if (sub_t.ok) best_t = tv128_max(best_t, TropVal128{true, sub_t.val + (__int128)xa.max_w});
        for (int c : touched) cntB[c] = 0;
    }
    out_trop = tv_to_i64(best_t);
    record_mem();
    return std::chrono::steady_clock::now() <= deadline;
}

// ============================================================================
// Baseline 2: Bouros–Mamoulis Style Forward-Scan Wedge (FS-Wedge, O(N) RAM)
// Uses Active-Set + Sequential Forward-Scan on R0<->R1 and R0<->R3 (zero trees
// on R1/R3!), plus Block-MaxEnd-Tree Forward-Scan [lo_s, hi) on R2!
// ============================================================================
static inline bool fs_wedge_prod_cls(const std::array<Span<const IvClass>, 4>& R,
                                     std::chrono::steady_clock::time_point deadline,
                                     __int128& out_cnt, TropVal& out_trop,
                                     ScratchArena& arena, size_t base_mem = 0,
                                     size_t* peak_mem = nullptr,
                                     size_t a_begin = 0, size_t a_end = SIZE_MAX,
                                     uint64_t work_budget = UINT64_MAX,
                                     bool* out_budget_abort = nullptr) {
    out_cnt = 0;
    out_trop = TropVal{false, 0};
    if (out_budget_abort) *out_budget_abort = false;
    const bool check_dl = (deadline != std::chrono::steady_clock::time_point::max());
    if (check_dl && std::chrono::steady_clock::now() > deadline) return false;
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty()) return true;

    int rot = 0;
    for (int k = 1; k < 4; ++k) if (R[k].size() < R[rot].size()) rot = k;
    const auto R0 = R[rot];
    const auto R1 = R[(rot + 1) & 3];
    const auto R2 = R[(rot + 2) & 3];
    const auto R3 = R[(rot + 3) & 3];
    if (a_begin >= R0.size()) return true;
    if (a_end > R0.size()) a_end = R0.size();

    const int n2 = (int)R2.size();
    const bool tiny_r2 = (n2 <= 32);
    auto& starts2 = arena.i32_a;
    static constexpr int BLK = 16;
    const int n_blk = (n2 + BLK - 1) / BLK;
    int sz_blk = 1;
    while (sz_blk < std::max(1, n_blk)) sz_blk <<= 1;
    auto& blk_tree = arena.max_e_tree;
    const bool use_blk_tree = (!tiny_r2 && n_blk > 32);
    if (!tiny_r2) {
        starts2.resize(n2);
        for (int i = 0; i < n2; ++i) starts2[i] = R2[i].s;
        if (use_blk_tree) {
            blk_tree.assign(2 * sz_blk, std::numeric_limits<int32_t>::min());
            for (int b = 0; b < n_blk; ++b) {
                int l = b * BLK, r = std::min(n2, l + BLK);
                int32_t mx = R2[l].e;
                for (int i = l + 1; i < r; ++i) if (R2[i].e > mx) mx = R2[i].e;
                blk_tree[sz_blk + b] = mx;
            }
            for (int u = sz_blk - 1; u >= 1; --u) blk_tree[u] = std::max(blk_tree[u << 1], blk_tree[u << 1 | 1]);
        } else {
            blk_tree.resize(n_blk);
            for (int b = 0; b < n_blk; ++b) {
                int l = b * BLK, r = std::min(n2, l + BLK);
                int32_t mx = R2[l].e;
                for (int i = l + 1; i < r; ++i) if (R2[i].e > mx) mx = R2[i].e;
                blk_tree[b] = mx;
            }
        }
    }

    auto& cntB = arena.wedge_cnt;
    auto& maxB = arena.wedge_max128;
    auto& touched = arena.wedge_touched;
    cntB.assign(n2, 0);
    maxB.assign(n2, 0);
    touched.clear();

    auto& act1 = arena.i32_b;
    auto& act3 = arena.i32_c;
    act1.clear();
    act3.clear();
    size_t p1 = 0, p3 = 0;
    if (a_begin > 0) {
        int32_t s0 = R0[a_begin].s;
        while (p1 < R1.size() && R1[p1].s < s0) {
            if (R1[p1].e > s0) act1.push_back((int32_t)p1);
            p1++;
        }
        while (p3 < R3.size() && R3[p3].s < s0) {
            if (R3[p3].e > s0) act3.push_back((int32_t)p3);
            p3++;
        }
    }

    arena.update_peak(base_mem, peak_mem);

    const bool check_budget = (work_budget != UINT64_MAX);
    uint64_t work_ops = 0;
    bool budget_hit = false;

    const uint64_t lb1_cost = tiny_r2
        ? 1ULL
        : (1ULL + ((static_cast<uint64_t>(64 - __builtin_clzll(static_cast<unsigned long long>(std::max(1, n2)))) + 3ULL) >> 2));

    auto scan_r2 = [&](int32_t qs, int32_t qe, auto&& fn) {
        if (check_budget) {
            work_ops += lb1_cost;
            if (work_ops > work_budget) { budget_hit = true; return; }
        }
        if (tiny_r2) {
            for (int c = 0; c < n2 && R2[c].s < qe; ++c) {
                if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
                if (R2[c].e > qs) fn(c);
            }
            return;
        }
        int hi = (int)(std::lower_bound(starts2.begin(), starts2.end(), qe) - starts2.begin());
        if (hi == 0) return;
        if (check_budget) {
            work_ops += (static_cast<uint64_t>(64 - __builtin_clzll(static_cast<unsigned long long>(hi))) + 3ULL) >> 2;
            if (work_ops > work_budget) { budget_hit = true; return; }
        }
        int lo = (int)(std::lower_bound(starts2.begin(), starts2.begin() + hi, qs) - starts2.begin());
        int end_blk = lo / BLK;
        if (end_blk > 0) {
            if (!use_blk_tree) {
                for (int b = 0; b < end_blk; ++b) {
                    if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
                    if (blk_tree[b] <= qs) continue;
                    int l = b * BLK, r = l + BLK;
                    for (int c = l; c < r; ++c) {
                        if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
                        if (R2[c].e > qs) fn(c);
                    }
                }
            } else if (blk_tree[1] > qs) {
                int stk_u[64], stk_l[64], stk_r[64];
                int top = 1;
                stk_u[0] = 1; stk_l[0] = 0; stk_r[0] = sz_blk;
                while (top > 0) {
                    --top;
                    if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
                    int u = stk_u[top], l = stk_l[top], r = stk_r[top];
                    if (l >= end_blk || blk_tree[u] <= qs) continue;
                    if (r - l == 1) {
                        int cl = l * BLK, cr = cl + BLK;
                        for (int c = cl; c < cr; ++c) {
                            if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
                            if (R2[c].e > qs) fn(c);
                        }
                    } else {
                        int mid = (l + r) >> 1;
                        int rc = u << 1 | 1, lc = u << 1;
                        if (mid < end_blk && blk_tree[rc] > qs) { stk_u[top] = rc; stk_l[top] = mid; stk_r[top] = r; ++top; }
                        if (blk_tree[lc] > qs) { stk_u[top] = lc; stk_l[top] = l; stk_r[top] = mid; ++top; }
                    }
                }
            }
        }
        for (int c = end_blk * BLK; c < lo; ++c) {
            if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
            if (R2[c].e > qs) fn(c);
        }
        for (int c = lo; c < hi; ++c) {
            if (check_budget && ++work_ops > work_budget) { budget_hit = true; return; }
            fn(c);
        }
    };

    TropVal128 best_t{false, 0};
    for (size_t a = a_begin; a < a_end; ++a) {
        if (check_dl && ((a - a_begin) & 31) == 0 && std::chrono::steady_clock::now() > deadline) {
            arena.update_peak(base_mem, peak_mem);
            return false;
        }
        const auto& xa = R0[a];
        const int32_t as = xa.s, ae = xa.e;

        size_t w1 = 0;
        for (size_t i = 0; i < act1.size(); ++i) {
            int idx = act1[i];
            if (R1[idx].e > as) act1[w1++] = idx;
        }
        act1.resize(w1);
        while (p1 < R1.size() && R1[p1].s < as) {
            if (R1[p1].e > as) act1.push_back((int32_t)p1);
            p1++;
        }

        size_t w3 = 0;
        for (size_t i = 0; i < act3.size(); ++i) {
            int idx = act3[i];
            if (R3[idx].e > as) act3[w3++] = idx;
        }
        act3.resize(w3);
        while (p3 < R3.size() && R3[p3].s < as) {
            if (R3[p3].e > as) act3.push_back((int32_t)p3);
            p3++;
        }

        if (check_budget) {
            work_ops += 1ULL + (uint64_t)act1.size() + (uint64_t)act3.size();
            if (work_ops > work_budget) {
                if (out_budget_abort) *out_budget_abort = true;
                arena.update_peak(base_mem, peak_mem);
                return false;
            }
        }

        touched.clear();
        for (int b : act1) {
            const auto& xb = R1[b];
            scan_r2(xb.s, xb.e, [&](int c) {
                if (cntB[c] == 0) {
                    touched.push_back(c);
                    maxB[c] = (__int128)xb.max_w;
                } else if ((__int128)xb.max_w > maxB[c]) {
                    maxB[c] = (__int128)xb.max_w;
                }
                cntB[c] += xb.mult;
            });
            if (budget_hit) {
                if (out_budget_abort) *out_budget_abort = true;
                arena.update_peak(base_mem, peak_mem);
                return false;
            }
        }
        for (size_t k = p1; k < R1.size() && R1[k].s < ae; ++k) {
            const auto& xb = R1[k];
            scan_r2(xb.s, xb.e, [&](int c) {
                if (cntB[c] == 0) {
                    touched.push_back(c);
                    maxB[c] = (__int128)xb.max_w;
                } else if ((__int128)xb.max_w > maxB[c]) {
                    maxB[c] = (__int128)xb.max_w;
                }
                cntB[c] += xb.mult;
            });
            if (budget_hit) {
                if (out_budget_abort) *out_budget_abort = true;
                arena.update_peak(base_mem, peak_mem);
                return false;
            }
        }
        if (touched.empty()) continue;

        __int128 sub_c = 0;
        TropVal128 sub_t{false, 0};
        for (int d : act3) {
            const auto& xd = R3[d];
            scan_r2(xd.s, xd.e, [&](int c) {
                if (cntB[c] > 0) {
                    sub_c += cntB[c] * xd.mult * R2[c].mult;
                    __int128 cand = maxB[c] + (__int128)xd.max_w + (__int128)R2[c].max_w;
                    if (!sub_t.ok || cand > sub_t.val) { sub_t.ok = true; sub_t.val = cand; }
                }
            });
            if (budget_hit) {
                if (out_budget_abort) *out_budget_abort = true;
                arena.update_peak(base_mem, peak_mem);
                return false;
            }
        }
        for (size_t k = p3; k < R3.size() && R3[k].s < ae; ++k) {
            const auto& xd = R3[k];
            scan_r2(xd.s, xd.e, [&](int c) {
                if (cntB[c] > 0) {
                    sub_c += cntB[c] * xd.mult * R2[c].mult;
                    __int128 cand = maxB[c] + (__int128)xd.max_w + (__int128)R2[c].max_w;
                    if (!sub_t.ok || cand > sub_t.val) { sub_t.ok = true; sub_t.val = cand; }
                }
            });
            if (budget_hit) {
                if (out_budget_abort) *out_budget_abort = true;
                arena.update_peak(base_mem, peak_mem);
                return false;
            }
        }
        out_cnt += sub_c * xa.mult;
        if (sub_t.ok) best_t = tv128_max(best_t, TropVal128{true, sub_t.val + (__int128)xa.max_w});
        if (check_budget) {
            work_ops += (uint64_t)touched.size();
            if (work_ops > work_budget) {
                for (int c : touched) cntB[c] = 0;
                if (out_budget_abort) *out_budget_abort = true;
                arena.update_peak(base_mem, peak_mem);
                return false;
            }
        }
        for (int c : touched) cntB[c] = 0;
    }
    out_trop = tv_to_i64(best_t);
    arena.update_peak(base_mem, peak_mem);
    return !check_dl || std::chrono::steady_clock::now() <= deadline;
}

// ============================================================================
// Baseline 3: Opposite-Pair Dominance (Radix Sort + Incremental Suffix + Prune)
// ============================================================================
static inline bool opposite_pair_prod_cls(const std::array<Span<const IvClass>, 4>& R_in,
                                          std::chrono::steady_clock::time_point deadline,
                                          __int128& out_cnt, TropVal& out_trop,
                                          ScratchArena& arena, size_t base_mem = 0,
                                          size_t* peak_mem = nullptr,
                                          uint64_t work_budget = UINT64_MAX,
                                          bool* out_budget_abort = nullptr) {
    out_cnt = 0;
    out_trop = TropVal{false, 0};
    if (out_budget_abort) *out_budget_abort = false;
    const bool check_dl = (deadline != std::chrono::steady_clock::time_point::max());
    if (check_dl && std::chrono::steady_clock::now() > deadline) return false;
    for (int r = 0; r < 4; ++r) if (R_in[r].empty()) return true;

    bool flip = (R_in[1].size() * R_in[3].size() < R_in[0].size() * R_in[2].size());
    for (int r = 0; r < 4; ++r) {
        const auto src = R_in[(r + (flip ? 1 : 0)) & 3];
        arena.op_roles[r].resize(src.size());
        for (size_t i = 0; i < src.size(); ++i) {
            arena.op_roles[r][i] = {src[i].s, src[i].e, 0, src[i].mult, src[i].max_w};
        }
    }
    auto& A = arena.op_roles[0];
    auto& B = arena.op_roles[1];
    auto& C = arena.op_roles[2];
    auto& D = arena.op_roles[3];
    {
        std::vector<ScratchArena::OpClass> op_tmp;
        auto key_es = [](const ScratchArena::OpClass& x) -> uint64_t {
            uint64_t ue = (uint32_t)x.end ^ 0x80000000u;
            uint64_t us = (uint32_t)x.start ^ 0x80000000u;
            return (ue << 32) | us;
        };
        radix_sort_items_u32pair(A, op_tmp, key_es);
        radix_sort_items_u32pair(C, op_tmp, key_es);
    }

    auto& starts = arena.i32_a;
    starts.clear();
    starts.reserve(A.size() + C.size());
    for (const auto& x : A) starts.push_back(x.start);
    for (const auto& x : C) starts.push_back(x.start);
    radix_sort_i32(starts, arena.i32_b);
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());

    for (auto& x : A) x.rank = (int32_t)(std::lower_bound(starts.begin(), starts.end(), x.start) - starts.begin());
    for (auto& x : C) x.rank = (int32_t)(std::lower_bound(starts.begin(), starts.end(), x.start) - starts.begin());
    for (auto& x : B) x.rank = (int32_t)(std::lower_bound(starts.begin(), starts.end(), x.end) - starts.begin()) - 1;
    for (auto& x : D) x.rank = (int32_t)(std::lower_bound(starts.begin(), starts.end(), x.end) - starts.begin()) - 1;

    const int m = (int)starts.size();
    auto& end_counts = arena.op_cnt_a;
    auto& candidates = arena.op_cnt_b;
    auto& end_weights = arena.op_wt128_a;
    auto& weights = arena.op_wt128_b;
    end_counts.assign(m, {0, 0});
    candidates.assign(m, {0, 0});
    end_weights.assign(m, {0, 0});
    weights.assign(m, {0, 0});

    arena.update_peak(base_mem, peak_mem);

    size_t ai = 0, ci = 0;
    std::array<size_t, 2> next_nb = {0, 0};
    const std::array<const std::vector<ScratchArena::OpClass>*, 2> nbs = {&B, &D};
    int32_t prior_end = std::numeric_limits<int32_t>::min();
    bool has_prior_end = false;
    int max_valid_rk = -1;
    int64_t step_ctr = 0;
    const bool check_budget = (work_budget != UINT64_MAX);
    uint64_t work_ops = 0;
    TropVal128 best_t{false, 0};

    while (ai < A.size() && ci < C.size()) {
        if (check_dl && (step_ctr++ & 127) == 0 && std::chrono::steady_clock::now() > deadline) return false;
        if (check_budget && ++work_ops > work_budget) {
            if (out_budget_abort) *out_budget_abort = true;
            return false;
        }
        bool a_first = A[ai].end <= C[ci].end;
        const auto& x = a_first ? A[ai++] : C[ci++];
        const auto& others = a_first ? C : A;
        const size_t from = a_first ? ci : ai;

        if (!has_prior_end || x.end != prior_end) {
            has_prior_end = true;
            prior_end = x.end;
            int max_changed_bin = -1;
            for (size_t r = 0; r < 2; ++r) {
                const auto& role = *nbs[r];
                size_t& nxt = next_nb[r];
                while (nxt < role.size() && role[nxt].start < x.end) {
                    const auto& y = role[nxt++];
                    if (y.rank >= 0) {
                        __int128 wy = (__int128)y.mw;
                        if (end_counts[y.rank][r] == 0 || wy > end_weights[y.rank][r]) {
                            end_weights[y.rank][r] = wy;
                        }
                        end_counts[y.rank][r] += y.mult;
                        if (y.rank > max_changed_bin) max_changed_bin = y.rank;
                    }
                }
            }
            if (max_changed_bin >= 0) {
                if (check_budget) {
                    work_ops += (uint64_t)(max_changed_bin + 1);
                    if (work_ops > work_budget) {
                        if (out_budget_abort) *out_budget_abort = true;
                        return false;
                    }
                }
                std::array<int64_t, 2> sc = {0, 0};
                std::array<__int128, 2> sw = {0, 0};
                if (max_changed_bin + 1 < m) {
                    sc = candidates[max_changed_bin + 1];
                    sw = weights[max_changed_bin + 1];
                }
                for (int i = max_changed_bin; i >= 0; --i) {
                    for (size_t r = 0; r < 2; ++r) {
                        int64_t prev_sc = sc[r];
                        sc[r] += end_counts[i][r];
                        candidates[i][r] = sc[r];
                        if (end_counts[i][r] > 0 && (prev_sc == 0 || end_weights[i][r] > sw[r])) {
                            sw[r] = end_weights[i][r];
                        }
                        weights[i][r] = sw[r];
                    }
                    if (i > max_valid_rk && candidates[i][0] > 0 && candidates[i][1] > 0) {
                        max_valid_rk = i;
                    }
                }
            }
        }
        if (x.rank > max_valid_rk) continue;
        __int128 sub = 0;
        TropVal128 best_o{false, 0};
        for (size_t j = from; j < others.size(); ++j) {
            if (check_budget && ++work_ops > work_budget) {
                if (out_budget_abort) *out_budget_abort = true;
                return false;
            }
            const auto& y = others[j];
            if (y.rank > max_valid_rk) continue;
            int rk = (x.rank > y.rank) ? x.rank : y.rank;
            const auto& hits = candidates[rk];
            sub += (__int128)hits[0] * (__int128)hits[1] * (__int128)y.mult;
            __int128 cand = weights[rk][0] + weights[rk][1] + (__int128)y.mw;
            if (!best_o.ok || cand > best_o.val) { best_o.ok = true; best_o.val = cand; }
        }
        out_cnt += sub * (__int128)x.mult;
        if (best_o.ok) best_t = tv128_max(best_t, TropVal128{true, best_o.val + (__int128)x.mw});
    }
    out_trop = tv_to_i64(best_t);
    return !check_dl || std::chrono::steady_clock::now() <= deadline;
}

// ============================================================================
// Baseline 4: Neighbor-Rank Consolidated Opposite-Pair (OppPair-Rank)
// Radix Sort + Incremental Suffix + max_valid_rk Pruning + Strided MT Support
// ============================================================================
static inline bool opp_rank_prod_cls(const std::array<Span<const IvClass>, 4>& R_in,
                                     std::chrono::steady_clock::time_point deadline,
                                     __int128& out_cnt, TropVal& out_trop,
                                     ScratchArena& arena, size_t base_mem = 0,
                                     size_t* peak_mem = nullptr,
                                     size_t stride_tid = 0, size_t stride_n = 1,
                                     uint64_t work_budget = UINT64_MAX,
                                     bool* out_budget_abort = nullptr) {
    out_cnt = 0;
    out_trop = TropVal{false, 0};
    if (out_budget_abort) *out_budget_abort = false;
    const bool check_dl = (deadline != std::chrono::steady_clock::time_point::max());
    if (check_dl && std::chrono::steady_clock::now() > deadline) return false;
    for (int r = 0; r < 4; ++r) if (R_in[r].empty()) return true;

    bool flip = (R_in[1].size() * R_in[3].size() < R_in[0].size() * R_in[2].size());
    const auto rawA = R_in[flip ? 1 : 0];
    const auto rawB = R_in[flip ? 2 : 1];
    const auto rawC = R_in[flip ? 3 : 2];
    const auto rawD = R_in[flip ? 0 : 3];

    auto& nb_starts = arena.i32_a;
    auto& nb_ends = arena.i32_b;
    nb_starts.clear();
    nb_ends.clear();
    nb_starts.reserve(rawB.size() + rawD.size());
    nb_ends.reserve(rawB.size() + rawD.size());
    for (const auto& y : rawB) { nb_starts.push_back(y.s); nb_ends.push_back(y.e); }
    for (const auto& y : rawD) { nb_starts.push_back(y.s); nb_ends.push_back(y.e); }
    radix_sort_i32(nb_starts, arena.i32_c);
    nb_starts.erase(std::unique(nb_starts.begin(), nb_starts.end()), nb_starts.end());
    radix_sort_i32(nb_ends, arena.i32_c);
    nb_ends.erase(std::unique(nb_ends.begin(), nb_ends.end()), nb_ends.end());
    const int num_e = (int)nb_ends.size();

    std::vector<ScratchArena::RkClass> rk_tmp;
    auto build_rk = [&](Span<const IvClass> src, std::vector<ScratchArena::RkClass>& v) {
        v.clear();
        v.reserve(src.size());
        for (const auto& x : src) {
            int32_t rs = (int32_t)(std::upper_bound(nb_ends.begin(), nb_ends.end(), x.s) - nb_ends.begin());
            int32_t re = (int32_t)(std::lower_bound(nb_starts.begin(), nb_starts.end(), x.e) - nb_starts.begin());
            if (rs < num_e && re > 0) v.push_back({rs, re, x.mult, x.max_w});
        }
        radix_sort_items_u32pair(v, rk_tmp, [](const ScratchArena::RkClass& a) -> uint64_t {
            uint64_t ure = (uint32_t)a.re ^ 0x80000000u;
            uint64_t urs = (uint32_t)a.rs ^ 0x80000000u;
            return (ure << 32) | urs;
        });
        size_t k = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            if (k > 0 && v[k - 1].re == v[i].re && v[k - 1].rs == v[i].rs) {
                v[k - 1].mult += v[i].mult;
                if (v[i].mw > v[k - 1].mw) v[k - 1].mw = v[i].mw;
            } else {
                v[k++] = v[i];
            }
        }
        v.resize(k);
    };

    auto& A = arena.op_rk_a;
    auto& C = arena.op_rk_c;
    build_rk(rawA, A);
    build_rk(rawC, C);
    if (A.empty() || C.empty()) return std::chrono::steady_clock::now() <= deadline;

    auto& rs_vals = arena.i32_c;
    rs_vals.clear();
    rs_vals.reserve(A.size() + C.size());
    for (const auto& x : A) rs_vals.push_back(x.rs);
    for (const auto& x : C) rs_vals.push_back(x.rs);
    radix_sort_i32(rs_vals, arena.i32_d);
    rs_vals.erase(std::unique(rs_vals.begin(), rs_vals.end()), rs_vals.end());
    for (auto& x : A) x.rs = (int32_t)(std::lower_bound(rs_vals.begin(), rs_vals.end(), x.rs) - rs_vals.begin());
    for (auto& x : C) x.rs = (int32_t)(std::lower_bound(rs_vals.begin(), rs_vals.end(), x.rs) - rs_vals.begin());

    std::vector<ScratchArena::NbItem> nb_tmp;
    auto build_nb = [&](Span<const IvClass> src, std::vector<ScratchArena::NbItem>& v) {
        v.clear();
        v.reserve(src.size());
        for (const auto& y : src) {
            int32_t sr = (int32_t)(std::lower_bound(nb_starts.begin(), nb_starts.end(), y.s) - nb_starts.begin());
            int32_t er = (int32_t)(std::lower_bound(nb_ends.begin(), nb_ends.end(), y.e) - nb_ends.begin());
            int32_t er_bin = (int32_t)(std::upper_bound(rs_vals.begin(), rs_vals.end(), er) - rs_vals.begin()) - 1;
            if (er_bin >= 0) v.push_back({sr, er_bin, y.mult, y.max_w});
        }
        radix_sort_items_u32pair(v, nb_tmp, [](const ScratchArena::NbItem& a) -> uint64_t {
            uint64_t usr = (uint32_t)a.sr ^ 0x80000000u;
            uint64_t ueb = (uint32_t)a.er_bin ^ 0x80000000u;
            return (usr << 32) | ueb;
        });
    };
    auto& B = arena.op_nb_b;
    auto& D = arena.op_nb_d;
    build_nb(rawB, B);
    build_nb(rawD, D);
    if (B.empty() || D.empty()) return std::chrono::steady_clock::now() <= deadline;

    const int m = (int)rs_vals.size();
    auto& end_counts = arena.op_cnt_a;
    auto& candidates = arena.op_cnt_b;
    auto& end_weights = arena.op_wt128_a;
    auto& weights = arena.op_wt128_b;
    end_counts.assign(m, {0, 0});
    candidates.assign(m, {0, 0});
    end_weights.assign(m, {0, 0});
    weights.assign(m, {0, 0});

    arena.update_peak(base_mem, peak_mem);

    size_t ai = 0, ci = 0;
    std::array<size_t, 2> next_nb = {0, 0};
    const std::array<const std::vector<ScratchArena::NbItem>*, 2> nbs = {&B, &D};
    int32_t prior_re = -1;
    int max_valid_rk = -1;
    int64_t step_ctr = 0;
    size_t active_x_idx = 0;
    const bool check_budget = (work_budget != UINT64_MAX);
    uint64_t work_ops = 0;
    TropVal128 best_t{false, 0};

    while (ai < A.size() && ci < C.size()) {
        if (check_dl && (step_ctr++ & 127) == 0 && std::chrono::steady_clock::now() > deadline) return false;
        if (check_budget && ++work_ops > work_budget) {
            if (out_budget_abort) *out_budget_abort = true;
            return false;
        }
        bool a_first = A[ai].re <= C[ci].re;
        const auto& x = a_first ? A[ai++] : C[ci++];
        const auto& others = a_first ? C : A;
        const size_t from = a_first ? ci : ai;

        if (x.re != prior_re) {
            prior_re = x.re;
            int max_changed_bin = -1;
            for (size_t r = 0; r < 2; ++r) {
                const auto& role = *nbs[r];
                size_t& nxt = next_nb[r];
                while (nxt < role.size() && role[nxt].sr < x.re) {
                    const auto& y = role[nxt++];
                    __int128 wy = (__int128)y.mw;
                    if (end_counts[y.er_bin][r] == 0 || wy > end_weights[y.er_bin][r]) {
                        end_weights[y.er_bin][r] = wy;
                    }
                    end_counts[y.er_bin][r] += y.mult;
                    if (y.er_bin > max_changed_bin) max_changed_bin = y.er_bin;
                }
            }
            if (max_changed_bin >= 0) {
                if (check_budget) {
                    work_ops += (uint64_t)(max_changed_bin + 1);
                    if (work_ops > work_budget) {
                        if (out_budget_abort) *out_budget_abort = true;
                        return false;
                    }
                }
                std::array<int64_t, 2> sc = {0, 0};
                std::array<__int128, 2> sw = {0, 0};
                if (max_changed_bin + 1 < m) {
                    sc = candidates[max_changed_bin + 1];
                    sw = weights[max_changed_bin + 1];
                }
                for (int i = max_changed_bin; i >= 0; --i) {
                    for (size_t r = 0; r < 2; ++r) {
                        int64_t prev_sc = sc[r];
                        sc[r] += end_counts[i][r];
                        candidates[i][r] = sc[r];
                        if (end_counts[i][r] > 0 && (prev_sc == 0 || end_weights[i][r] > sw[r])) {
                            sw[r] = end_weights[i][r];
                        }
                        weights[i][r] = sw[r];
                    }
                    if (i > max_valid_rk && candidates[i][0] > 0 && candidates[i][1] > 0) {
                        max_valid_rk = i;
                    }
                }
            }
        }
        if (x.rs > max_valid_rk) continue;
        if (stride_n > 1 && (active_x_idx++ % stride_n) != stride_tid) continue;
        __int128 sub = 0;
        TropVal128 best_o{false, 0};
        for (size_t j = from; j < others.size(); ++j) {
            if (check_budget && ++work_ops > work_budget) {
                if (out_budget_abort) *out_budget_abort = true;
                return false;
            }
            const auto& y = others[j];
            if (y.rs > max_valid_rk) continue;
            int rk = (x.rs > y.rs) ? x.rs : y.rs;
            const auto& hits = candidates[rk];
            sub += (__int128)hits[0] * (__int128)hits[1] * (__int128)y.mult;
            __int128 cand = weights[rk][0] + weights[rk][1] + (__int128)y.mw;
            if (!best_o.ok || cand > best_o.val) { best_o.ok = true; best_o.val = cand; }
        }
        out_cnt += sub * (__int128)x.mult;
        if (best_o.ok) best_t = tv128_max(best_t, TropVal128{true, best_o.val + (__int128)x.mw});
    }
    out_trop = tv_to_i64(best_t);
    return !check_dl || std::chrono::steady_clock::now() <= deadline;
}

// ============================================================================
// Baseline 5: Two-Phase Plane-Sweep + CSR Wedge (Chiba-Nishizeki Style)
// Materializes bipartite overlap CSR graphs G01, G12, G03, G32 via plane sweep,
// then runs sparse wedge intersection. Excels on low-deg, explodes on dense!
// ============================================================================
static inline bool build_bipartite_csr_sweep(Span<const IvClass> U, Span<const IvClass> V,
                                             std::chrono::steady_clock::time_point deadline,
                                             std::vector<int32_t>& off, std::vector<int32_t>& adj,
                                             std::vector<int32_t>& actU, std::vector<int32_t>& actV,
                                             std::vector<int32_t>& cur_pos,
                                             bool* out_edge_cap_abort = nullptr) {
    if (out_edge_cap_abort) *out_edge_cap_abort = false;
    const size_t nu = U.size(), nv = V.size();
    off.assign(nu + 1, 0);
    adj.clear();
    if (nu == 0 || nv == 0) return true;

    static constexpr size_t MAX_CSR_EDGES = 60000000ULL;
    size_t tot_edges = 0;
    auto run_pass = [&](bool count_pass) -> bool {
        actU.clear();
        actV.clear();
        size_t pu = 0, pv = 0;
        size_t iter = 0;
        while (pu < nu || pv < nv) {
            if ((iter++ & 63) == 0 && std::chrono::steady_clock::now() > deadline) return false;
            bool take_u = (pv >= nv) || (pu < nu && U[pu].s <= V[pv].s);
            if (take_u) {
                int32_t s = U[pu].s;
                size_t w = 0;
                for (size_t i = 0; i < actV.size(); ++i) {
                    int32_t vi = actV[i];
                    if (V[vi].e > s) actV[w++] = vi;
                }
                actV.resize(w);
                if (count_pass) {
                    off[pu + 1] += (int32_t)w;
                    tot_edges += w;
                    if (tot_edges > MAX_CSR_EDGES) {
                        if (out_edge_cap_abort) *out_edge_cap_abort = true;
                        return false;
                    }
                } else {
                    int32_t* dst = adj.data() + cur_pos[pu];
                    for (size_t i = 0; i < w; ++i) dst[i] = actV[i];
                    cur_pos[pu] += (int32_t)w;
                }
                actU.push_back((int32_t)pu);
                pu++;
            } else {
                int32_t s = V[pv].s;
                size_t w = 0;
                for (size_t i = 0; i < actU.size(); ++i) {
                    int32_t ui = actU[i];
                    if (U[ui].e > s) actU[w++] = ui;
                }
                actU.resize(w);
                if (count_pass) {
                    for (size_t i = 0; i < w; ++i) off[(size_t)actU[i] + 1]++;
                    tot_edges += w;
                    if (tot_edges > MAX_CSR_EDGES) {
                        if (out_edge_cap_abort) *out_edge_cap_abort = true;
                        return false;
                    }
                } else {
                    for (size_t i = 0; i < w; ++i) {
                        int32_t ui = actU[i];
                        adj[cur_pos[ui]++] = (int32_t)pv;
                    }
                }
                actV.push_back((int32_t)pv);
                pv++;
            }
        }
        return true;
    };

    if (!run_pass(true)) return false;
    for (size_t i = 0; i < nu; ++i) off[i + 1] += off[i];
    if (tot_edges == 0) return true;
    adj.resize(tot_edges);
    cur_pos.assign(off.begin(), off.begin() + nu);
    if (!run_pass(false)) return false;
    return true;
}

struct SharedCsr4 {
    std::vector<int32_t> off01, adj01, off12, adj12, off03, adj03, off32, adj32;
    bool ok = false;
    bool edge_cap_abort = false;
};

static inline void release_large_csr_arena(ScratchArena& arena) {
    size_t cap = arena.csr_adj01.capacity() + arena.csr_adj12.capacity()
               + arena.csr_adj03.capacity() + arena.csr_adj32.capacity();
    if (cap > (1ULL << 22)) {
        std::vector<int32_t>().swap(arena.csr_adj01);
        std::vector<int32_t>().swap(arena.csr_adj12);
        std::vector<int32_t>().swap(arena.csr_adj03);
        std::vector<int32_t>().swap(arena.csr_adj32);
        std::vector<int32_t>().swap(arena.csr_off01);
        std::vector<int32_t>().swap(arena.csr_off12);
        std::vector<int32_t>().swap(arena.csr_off03);
        std::vector<int32_t>().swap(arena.csr_off32);
    }
}

static inline bool sweep_csr_prod_cls(const std::array<Span<const IvClass>, 4>& R,
                                      std::chrono::steady_clock::time_point deadline,
                                      __int128& out_cnt, TropVal& out_trop,
                                      ScratchArena& arena, size_t base_mem = 0,
                                      size_t* peak_mem = nullptr,
                                      size_t a_begin = 0, size_t a_end = SIZE_MAX,
                                      const SharedCsr4* shared_csr = nullptr,
                                      bool* out_edge_cap_abort = nullptr) {
    if (out_edge_cap_abort) *out_edge_cap_abort = false;
    out_cnt = 0;
    out_trop = TropVal{false, 0};
    if (std::chrono::steady_clock::now() > deadline) return false;
    if (R[0].empty() || R[1].empty() || R[2].empty() || R[3].empty()) return true;

    int rot = 0;
    for (int k = 1; k < 4; ++k) if (R[k].size() < R[rot].size()) rot = k;
    const auto R0 = R[rot];
    const auto R1 = R[(rot + 1) & 3];
    const auto R2 = R[(rot + 2) & 3];
    const auto R3 = R[(rot + 3) & 3];
    if (a_begin >= R0.size()) return true;
    if (a_end > R0.size()) a_end = R0.size();

    if (!shared_csr) {
        bool ecap = false;
        if (!build_bipartite_csr_sweep(R0, R1, deadline, arena.csr_off01, arena.csr_adj01, arena.i32_a, arena.i32_b, arena.i32_c, &ecap) ||
            !build_bipartite_csr_sweep(R1, R2, deadline, arena.csr_off12, arena.csr_adj12, arena.i32_a, arena.i32_b, arena.i32_c, &ecap) ||
            !build_bipartite_csr_sweep(R0, R3, deadline, arena.csr_off03, arena.csr_adj03, arena.i32_a, arena.i32_b, arena.i32_c, &ecap) ||
            !build_bipartite_csr_sweep(R3, R2, deadline, arena.csr_off32, arena.csr_adj32, arena.i32_a, arena.i32_b, arena.i32_c, &ecap)) {
            if (ecap && out_edge_cap_abort) *out_edge_cap_abort = true;
            release_large_csr_arena(arena);
            return false;
        }
    } else if (!shared_csr->ok) {
        if (shared_csr->edge_cap_abort && out_edge_cap_abort) *out_edge_cap_abort = true;
        return false;
    }

    const int32_t* off01 = (shared_csr ? shared_csr->off01 : arena.csr_off01).data();
    const int32_t* adj01 = (shared_csr ? shared_csr->adj01 : arena.csr_adj01).data();
    const int32_t* off12 = (shared_csr ? shared_csr->off12 : arena.csr_off12).data();
    const int32_t* adj12 = (shared_csr ? shared_csr->adj12 : arena.csr_adj12).data();
    const int32_t* off03 = (shared_csr ? shared_csr->off03 : arena.csr_off03).data();
    const int32_t* adj03 = (shared_csr ? shared_csr->adj03 : arena.csr_adj03).data();
    const int32_t* off32 = (shared_csr ? shared_csr->off32 : arena.csr_off32).data();
    const int32_t* adj32 = (shared_csr ? shared_csr->adj32 : arena.csr_adj32).data();

    auto& cntB = arena.wedge_cnt;
    auto& maxB = arena.wedge_max128;
    auto& touched = arena.wedge_touched;
    cntB.assign(R2.size(), 0);
    maxB.assign(R2.size(), 0);
    touched.clear();
    arena.update_peak(base_mem, peak_mem);

    bool ok_time = true;
    TropVal128 best_t{false, 0};
    for (size_t a = a_begin; a < a_end; ++a) {
        if (((a - a_begin) & 31) == 0 && std::chrono::steady_clock::now() > deadline) {
            ok_time = false;
            break;
        }
        int32_t b_l = off01[a], b_r = off01[a + 1];
        int32_t d_l = off03[a], d_r = off03[a + 1];
        if (b_l >= b_r || d_l >= d_r) continue;
        touched.clear();
        for (int32_t bi = b_l; bi < b_r; ++bi) {
            int32_t b = adj01[bi];
            const auto& xb = R1[b];
            int32_t c_l = off12[b], c_r = off12[b + 1];
            for (int32_t ci = c_l; ci < c_r; ++ci) {
                int32_t c = adj12[ci];
                if (cntB[c] == 0) {
                    touched.push_back(c);
                    maxB[c] = (__int128)xb.max_w;
                } else if ((__int128)xb.max_w > maxB[c]) {
                    maxB[c] = (__int128)xb.max_w;
                }
                cntB[c] += xb.mult;
            }
        }
        if (touched.empty()) continue;
        __int128 sub_c = 0;
        TropVal128 sub_t{false, 0};
        for (int32_t di = d_l; di < d_r; ++di) {
            int32_t d = adj03[di];
            const auto& xd = R3[d];
            int32_t c_l = off32[d], c_r = off32[d + 1];
            for (int32_t ci = c_l; ci < c_r; ++ci) {
                int32_t c = adj32[ci];
                if (cntB[c] > 0) {
                    sub_c += cntB[c] * xd.mult * R2[c].mult;
                    __int128 cand = maxB[c] + (__int128)xd.max_w + (__int128)R2[c].max_w;
                    if (!sub_t.ok || cand > sub_t.val) { sub_t.ok = true; sub_t.val = cand; }
                }
            }
        }
        out_cnt += sub_c * R0[a].mult;
        if (sub_t.ok) best_t = tv128_max(best_t, TropVal128{true, sub_t.val + (__int128)R0[a].max_w});
        for (int c : touched) cntB[c] = 0;
    }
    out_trop = tv_to_i64(best_t);
    arena.update_peak(base_mem, peak_mem);
    if (!shared_csr) release_large_csr_arena(arena);
    return ok_time && std::chrono::steady_clock::now() <= deadline;
}

// ============================================================================
// Principled DEV-Calibrated Zero-Sort Analytical Cost Model Router
// Internal Arms: 0=FS-Wedge, 1=OppPair-Raw, 2=OppPair-Rank, 3=CyclicFAQ-Pure-v3
// ============================================================================
struct CostModelParams {
    int32_t n_min = 256;          // fast-bypass threshold below which FS-Wedge wins unconditionally
    double c_wedge = 4.00;        // DEV-calibrated multiplier for FS-Wedge O(n_min * (deg+1)^2)
    double c_opp = 0.12;          // DEV-calibrated multiplier for OppPair-Raw / Rank
    double c_pure = 1.55;         // DEV-calibrated multiplier for CyclicFAQ-Pure-v3 O(n * log n)
};

// Backward-compatible 3-arm helper given precomputed degree
static inline int choose_hybrid_arm(const std::array<Span<const IvClass>, 4>& isl,
                                    int32_t n_dist, double deg,
                                    const CostModelParams& params) {
    if (n_dist < params.n_min) return 0;
    size_t n_min_role = std::min({isl[0].size(), isl[1].size(), isl[2].size(), isl[3].size()});
    double n = (double)n_dist;
    double log_n = std::log2(std::max(2.0, n));
    double base_sort = n * log_n;

    double cost_w = 0.70 * base_sort + params.c_wedge * (double)n_min_role * (deg + 1.0) * (deg + 1.0);
    double opp_pairs = (double)std::min(isl[0].size() * isl[2].size(), isl[1].size() * isl[3].size());
    double cost_o = 0.90 * base_sort + 0.50 * params.c_opp * opp_pairs;
    double cost_p = params.c_pure * base_sort;

    if (cost_w <= cost_o && cost_w <= cost_p) return 0;
    if (cost_o <= cost_p) return 1;
    return 2;
}

static inline uint64_t island_work_budget(int32_t n_dist, double c_guard = 12.0) {
    double n = std::max(2.0, (double)n_dist);
    return std::max<uint64_t>(2048ULL, (uint64_t)(c_guard * n * std::log2(n)));
}

// Zero-Sort 4-Arm Router: returns 0=FS-Wedge, 1=OppPair-Raw, 2=OppPair-Rank, 3=CyclicFAQ-Pure-v3
static inline int route_island_v3(const std::array<Span<const IvClass>, 4>& isl,
                                  int32_t n_dist, const CostModelParams& params,
                                  ScratchArena& arena, double* sched_deg_ms = nullptr) {
    if (n_dist < 32) return 0;
    size_t n_min_role = std::min({isl[0].size(), isl[1].size(), isl[2].size(), isl[3].size()});
    double n = (double)n_dist;
    double log_n = std::log2(std::max(2.0, n));
    double base_sort = n * log_n;

    double opp_pairs = (double)std::min(isl[0].size() * isl[2].size(), isl[1].size() * isl[3].size());
    double cost_o_raw  = 0.25 * base_sort + params.c_opp * opp_pairs;
    double cost_o_rank = 0.90 * base_sort + 0.35 * params.c_opp * opp_pairs;
    double cost_p      = params.c_pure * base_sort;

    int non_wedge_arm = 3;
    double best_non_wedge = cost_p;
    if (cost_o_raw <= cost_o_rank && cost_o_raw <= cost_p) {
        non_wedge_arm = 1;
        best_non_wedge = cost_o_raw;
    } else if (cost_o_rank <= cost_p) {
        non_wedge_arm = 2;
        best_non_wedge = cost_o_rank;
    }

    double cost_w0 = 0.12 * base_sort + params.c_wedge * (double)n_min_role;
    if (cost_w0 > best_non_wedge) return non_wedge_arm;
    if (n_dist < params.n_min) return 0;

    double denom = std::max(1.0, params.c_wedge * (double)n_min_role);
    double deg_abort = std::sqrt((best_non_wedge - 0.12 * base_sort) / denom) - 1.0;
    if (deg_abort < 0.0) return non_wedge_arm;

    double td0 = sched_deg_ms ? wall_ms() : 0.0;
    double deg = fast_island_deg_probe(isl, n_dist, deg_abort, arena);
    if (sched_deg_ms) *sched_deg_ms += (wall_ms() - td0);

    double cost_w = 0.12 * base_sort + params.c_wedge * (double)n_min_role * (deg + 1.0) * (deg + 1.0);
    if (cost_w <= best_non_wedge) return 0;
    return non_wedge_arm;
}

// ============================================================================
// Engine Dispatch Kinds & Single-Thread / Persistent Multi-Thread Runners
// ============================================================================
enum EngineKind {
    ENG_PURE_V3        = 0,
    ENG_HYBRID_V3      = 1,
    ENG_LEAN_WEDGE_RAW = 2,
    ENG_LEAN_WEDGE_GS  = 3,
    ENG_FS_WEDGE_RAW   = 4,
    ENG_FS_WEDGE_GS    = 5,
    ENG_OPP_PAIR_RAW   = 6,
    ENG_OPP_PAIR_GS    = 7,
    ENG_OPP_RANK_RAW   = 8,
    ENG_OPP_RANK_GS    = 9,
    ENG_SWEEP_CSR_RAW  = 10,
    ENG_SWEEP_CSR_GS   = 11,
};

struct HybridRunStats {
    double wall_ms = 0.0;
    double sched_ms = 0.0;
    int n_islands = 0, n_wedge = 0, n_opp = 0, n_cyclic = 0;
    int n_fallback_pure = 0;
    size_t peak_aux_bytes = 0;
    bool edge_cap_abort = false;
};

static inline bool run_base_arm_1t(int kind_base, const std::array<Span<const IvClass>, 4>& sp,
                                   std::chrono::steady_clock::time_point dl,
                                   __int128& out_c, TropVal& out_t,
                                   ScratchArena& arena, size_t bm, size_t* peak_mem,
                                   bool* out_edge_cap_abort = nullptr) {
    if (out_edge_cap_abort) *out_edge_cap_abort = false;
    if (kind_base == 0) return lean_wedge_prod_cls(sp, dl, out_c, out_t, arena, bm, peak_mem);
    if (kind_base == 1) return fs_wedge_prod_cls(sp, dl, out_c, out_t, arena, bm, peak_mem);
    if (kind_base == 2) return opposite_pair_prod_cls(sp, dl, out_c, out_t, arena, bm, peak_mem);
    if (kind_base == 3) return opp_rank_prod_cls(sp, dl, out_c, out_t, arena, bm, peak_mem);
    return sweep_csr_prod_cls(sp, dl, out_c, out_t, arena, bm, peak_mem, 0, SIZE_MAX, nullptr, out_edge_cap_abort);
}

static inline HybridRunStats run_engine_1t(const std::vector<GroupData>& groups, int engine_kind,
                                           const CostModelParams& params, double timeout_sec,
                                           std::vector<__int128>& out_c4,
                                           std::vector<TropVal>& out_trop,
                                           bool& timed_out,
                                           bool count_only = false,
                                           bool* out_edge_cap_abort = nullptr) {
    HybridRunStats st;
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    const size_t out_mem = vec_bytes(out_c4) + vec_bytes(out_trop);
    st.peak_aux_bytes = out_mem;
    timed_out = false;
    if (out_edge_cap_abort) *out_edge_cap_abort = false;

    const auto dl = std::chrono::steady_clock::now()
                  + std::chrono::milliseconds((int64_t)(timeout_sec * 1000.0));
    const auto no_dl = std::chrono::steady_clock::time_point::max();
    const bool enforce_dl = (engine_kind >= ENG_LEAN_WEDGE_RAW);

    ScratchArena arena;
    std::array<std::vector<IvClass>, 4> cls_storage;

    double w0 = wall_ms();
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        if (enforce_dl && std::chrono::steady_clock::now() > dl) { timed_out = true; break; }
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;

        size_t bm_cls = out_mem;
        int32_t n_dist_grp = 0;
        bool grp_empty = false;
        for (int r = 0; r < 4; ++r) {
            consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], arena, false);
            if (cls_storage[r].empty()) grp_empty = true;
            bm_cls += vec_bytes(cls_storage[r]);
            n_dist_grp += (int32_t)cls_storage[r].size();
        }
        if (grp_empty) continue;
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };

        auto run_base_arm = [&](int kind_base, const std::array<Span<const IvClass>, 4>& sp, size_t bm) -> bool {
            __int128 c = 0;
            TropVal t;
            bool ecap = false;
            if (!run_base_arm_1t(kind_base, sp, dl, c, t, arena, bm, &st.peak_aux_bytes, &ecap)) {
                if (ecap) {
                    st.edge_cap_abort = true;
                    if (out_edge_cap_abort) *out_edge_cap_abort = true;
                } else {
                    timed_out = true;
                }
                return false;
            }
            out_c4[gi] += c;
            out_trop[gi] = tv_max(out_trop[gi], t);
            return true;
        };

        // Raw baselines (no Gap-Split)
        if (engine_kind == ENG_LEAN_WEDGE_RAW) { if (!run_base_arm(0, cls_spans, bm_cls)) break; continue; }
        if (engine_kind == ENG_FS_WEDGE_RAW)   { if (!run_base_arm(1, cls_spans, bm_cls)) break; continue; }
        if (engine_kind == ENG_OPP_PAIR_RAW)   { if (!run_base_arm(2, cls_spans, bm_cls)) break; continue; }
        if (engine_kind == ENG_OPP_RANK_RAW)   { if (!run_base_arm(3, cls_spans, bm_cls)) break; continue; }
        if (engine_kind == ENG_SWEEP_CSR_RAW)  { if (!run_base_arm(4, cls_spans, bm_cls)) break; continue; }

        // +Gap-Split baselines
        if (engine_kind == ENG_LEAN_WEDGE_GS || engine_kind == ENG_FS_WEDGE_GS ||
            engine_kind == ENG_OPP_PAIR_GS || engine_kind == ENG_OPP_RANK_GS ||
            engine_kind == ENG_SWEEP_CSR_GS) {
            int base_arm = (engine_kind == ENG_LEAN_WEDGE_GS) ? 0
                         : (engine_kind == ENG_FS_WEDGE_GS)   ? 1
                         : (engine_kind == ENG_OPP_PAIR_GS)   ? 2
                         : (engine_kind == ENG_OPP_RANK_GS)   ? 3 : 4;
            auto slices = gapsplit_slices_cls(cls_spans);
            size_t bm_sl = bm_cls + vec_bytes(slices);
            arena.update_peak(bm_sl, &st.peak_aux_bytes);
            bool aborted = false;
            for (const auto& sl : slices) {
                if (std::chrono::steady_clock::now() > dl) { timed_out = true; aborted = true; break; }
                if (!run_base_arm(base_arm, slice_view(sl, cls_spans), bm_sl)) { aborted = true; break; }
            }
            if (aborted) break;
            continue;
        }

        // CyclicFAQ-Pure-v3
        if (engine_kind == ENG_PURE_V3) {
            auto slices = gapsplit_slices_cls(cls_spans);
            size_t bm_sl = bm_cls + vec_bytes(slices);
            arena.update_peak(bm_sl, &st.peak_aux_bytes);
            if (slices.size() == 1 && n_dist_grp >= 4096) {
                st.n_islands++;
                st.n_cyclic++;
                std::array<Span<const IvClass>, 4> comp;
                if (nrc_compress_c4(slice_view(slices[0], cls_spans), comp, arena)) {
                    for (int r = 0; r < 4; ++r) cls_storage[r].clear(); // no .swap() to avoid munmap churn
                    size_t bm_live = out_mem + vec_bytes(slices);
                    arena.update_peak(bm_live, &st.peak_aux_bytes);
                    auto res = c4_prod_cls_raw(comp, arena, bm_live, &st.peak_aux_bytes, count_only);
                    out_c4[gi] += res.count;
                    out_trop[gi] = tv_max(out_trop[gi], res.trop);
                }
            } else {
                for (const auto& sl : slices) {
                    st.n_islands++;
                    st.n_cyclic++;
                    auto res = c4_pure_island_v3(slice_view(sl, cls_spans), arena, bm_sl, &st.peak_aux_bytes, count_only);
                    out_c4[gi] += res.count;
                    out_trop[gi] = tv_max(out_trop[gi], res.trop);
                }
            }
            continue;
        }

        // CyclicFAQ-Hybrid-v3.1 (NEVER times out, worst-case O(N log N) via deterministic budget!)
        if (n_dist_grp < 32) {
            st.n_islands++;
            st.n_wedge++;
            __int128 c = 0;
            TropVal t;
            bool ab = false;
            if (!fs_wedge_prod_cls(cls_spans, no_dl, c, t, arena, bm_cls, &st.peak_aux_bytes, 0, SIZE_MAX,
                                   island_work_budget(n_dist_grp), &ab)) {
                if (!ab) die("Hybrid fastpath failed");
                st.n_fallback_pure++;
                auto res = c4_pure_island_v3(cls_spans, arena, bm_cls, &st.peak_aux_bytes, count_only);
                out_c4[gi] += res.count;
                out_trop[gi] = tv_max(out_trop[gi], res.trop);
            } else {
                out_c4[gi] += c;
                out_trop[gi] = tv_max(out_trop[gi], t);
            }
            continue;
        }

        double ts0 = wall_ms();
        gapsplit_slices_cls_into(cls_spans, arena.slices);
        st.sched_ms += (wall_ms() - ts0);
        const auto& slices = arena.slices;
        size_t bm_sl = bm_cls + vec_bytes(slices);
        arena.update_peak(bm_sl, &st.peak_aux_bytes);

        auto run_pure_slice = [&](const std::array<Span<const IvClass>, 4>& isl_sp) {
            if (slices.size() == 1 && n_dist_grp >= 4096) {
                std::array<Span<const IvClass>, 4> comp;
                if (nrc_compress_c4(isl_sp, comp, arena)) {
                    for (int r = 0; r < 4; ++r) cls_storage[r].clear();
                    size_t bm_live = out_mem + vec_bytes(slices);
                    arena.update_peak(bm_live, &st.peak_aux_bytes);
                    auto res = c4_prod_cls_raw(comp, arena, bm_live, &st.peak_aux_bytes, count_only);
                    out_c4[gi] += res.count;
                    out_trop[gi] = tv_max(out_trop[gi], res.trop);
                }
            } else {
                auto res = c4_pure_island_v3(isl_sp, arena, bm_sl, &st.peak_aux_bytes, count_only);
                out_c4[gi] += res.count;
                out_trop[gi] = tv_max(out_trop[gi], res.trop);
            }
        };

        for (size_t si = 0; si < slices.size(); ++si) {
            const auto& sl = slices[si];
            st.n_islands++;
            auto isl = slice_view(sl, cls_spans);
            int route = route_island_v3(isl, sl.n_distinct, params, arena, &st.sched_ms);
            const uint64_t isl_budget = island_work_budget(sl.n_distinct);
            bool ab = false;
            if (route == 0) {
                st.n_wedge++;
                __int128 c = 0; TropVal t;
                if (!fs_wedge_prod_cls(isl, no_dl, c, t, arena, bm_sl, &st.peak_aux_bytes, 0, SIZE_MAX, isl_budget, &ab)) {
                    if (!ab) die("Hybrid FS-wedge failed");
                    st.n_fallback_pure++;
                    run_pure_slice(isl);
                } else {
                    out_c4[gi] += c;
                    out_trop[gi] = tv_max(out_trop[gi], t);
                }
            } else if (route == 1) {
                st.n_opp++;
                __int128 c = 0; TropVal t;
                if (!opposite_pair_prod_cls(isl, no_dl, c, t, arena, bm_sl, &st.peak_aux_bytes, isl_budget, &ab)) {
                    if (!ab) die("Hybrid opp-pair failed");
                    st.n_fallback_pure++;
                    run_pure_slice(isl);
                } else {
                    out_c4[gi] += c;
                    out_trop[gi] = tv_max(out_trop[gi], t);
                }
            } else if (route == 2) {
                st.n_opp++;
                __int128 c = 0; TropVal t;
                if (!opp_rank_prod_cls(isl, no_dl, c, t, arena, bm_sl, &st.peak_aux_bytes, 0, 1, isl_budget, &ab)) {
                    if (!ab) die("Hybrid opp-rank failed");
                    st.n_fallback_pure++;
                    run_pure_slice(isl);
                } else {
                    out_c4[gi] += c;
                    out_trop[gi] = tv_max(out_trop[gi], t);
                }
            } else {
                st.n_cyclic++;
                run_pure_slice(isl);
            }
        }
    }
    if (enforce_dl && !timed_out && !st.edge_cap_abort && std::chrono::steady_clock::now() > dl) timed_out = true;
    st.wall_ms = wall_ms() - w0;
    return st;
}

// ============================================================================
// Persistent Thread Pool + Warmed Per-Thread ScratchArena + Cache-Line Barrier
// ============================================================================
struct PhaseBarrier {
    const int n;
    alignas(64) std::atomic<int> count;
    alignas(64) std::atomic<int> gen{0};
    explicit PhaseBarrier(int n_) : n(n_), count(n_) {}
    void arrive_and_wait() {
        if (n <= 1) return;
        int g = gen.load(std::memory_order_acquire);
        if (count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            count.store(n, std::memory_order_relaxed);
            gen.fetch_add(1, std::memory_order_release);
        } else {
            int spins = 0;
            while (gen.load(std::memory_order_acquire) == g) {
                cpu_relax();
                if (++spins > 2000) std::this_thread::yield();
            }
        }
    }
};

struct PersistentWorkerPool {
    std::mutex run_mtx;
    std::mutex cv_mtx;
    std::mutex exc_mtx;
    std::condition_variable cv_work;
    std::condition_variable cv_done;
    std::vector<std::thread> workers;
    std::vector<std::unique_ptr<ScratchArena>> arenas;
    uint64_t job_gen = 0;
    int active_threads = 1;
    std::atomic<int> finished{0};
    bool stop = false;
    void (*fn_ptr)(void*, int, ScratchArena&) = nullptr;
    void* fn_ctx = nullptr;
    std::exception_ptr first_exc;

    PersistentWorkerPool() {
        arenas.push_back(std::make_unique<ScratchArena>());
    }

    ~PersistentWorkerPool() {
        {
            std::lock_guard<std::mutex> lk(cv_mtx);
            stop = true;
            job_gen++;
        }
        cv_work.notify_all();
        for (auto& th : workers) {
            if (th.joinable()) th.join();
        }
    }

    void ensure_threads(int n_threads) {
        int need_workers = std::max(0, n_threads - 1);
        while ((int)arenas.size() < n_threads) {
            arenas.push_back(std::make_unique<ScratchArena>());
        }
        while ((int)workers.size() < need_workers) {
            int tid = (int)workers.size() + 1;
            workers.emplace_back([this, tid]() {
                uint64_t seen_gen = 0;
                while (true) {
                    void (*f)(void*, int, ScratchArena&) = nullptr;
                    void* ctx = nullptr;
                    int active_n = 1;
                    {
                        std::unique_lock<std::mutex> lk(cv_mtx);
                        cv_work.wait(lk, [&]() { return stop || job_gen != seen_gen; });
                        if (stop) return;
                        seen_gen = job_gen;
                        active_n = active_threads;
                        f = fn_ptr;
                        ctx = fn_ctx;
                    }
                    if (tid < active_n && f) {
                        try {
                            f(ctx, tid, *arenas[tid]);
                        } catch (...) {
                            std::lock_guard<std::mutex> elk(exc_mtx);
                            if (!first_exc) first_exc = std::current_exception();
                        }
                    }
                    if (tid < active_n) {
                        if (finished.fetch_add(1, std::memory_order_acq_rel) + 1 == active_n - 1) {
                            std::lock_guard<std::mutex> lk(cv_mtx);
                            cv_done.notify_one();
                        }
                    }
                }
            });
        }
    }

    template <typename Fn>
    void parallel_for(int n_threads, Fn&& fn) {
        if (n_threads <= 1) {
            ScratchArena local_ar;
            fn(0, local_ar);
            return;
        }
        std::unique_lock<std::mutex> run_lk(run_mtx, std::try_to_lock);
        if (!run_lk.owns_lock()) {
            // Re-entrant / concurrent caller fallback (100% exception-safe join!)
            std::vector<std::thread> tmp_th;
            std::vector<ScratchArena> tmp_ar((size_t)n_threads);
            std::mutex local_exc_mtx;
            std::exception_ptr local_exc;
            struct JoinGuard {
                std::vector<std::thread>& ths;
                ~JoinGuard() {
                    for (auto& th : ths) if (th.joinable()) th.join();
                }
            } jguard{tmp_th};
            tmp_th.reserve((size_t)(n_threads - 1));
            for (int t = 1; t < n_threads; ++t) {
                tmp_th.emplace_back([&, t]() {
                    try {
                        fn(t, tmp_ar[(size_t)t]);
                    } catch (...) {
                        std::lock_guard<std::mutex> elk(local_exc_mtx);
                        if (!local_exc) local_exc = std::current_exception();
                    }
                });
            }
            try {
                fn(0, tmp_ar[0]);
            } catch (...) {
                std::lock_guard<std::mutex> elk(local_exc_mtx);
                if (!local_exc) local_exc = std::current_exception();
            }
            for (auto& th : tmp_th) if (th.joinable()) th.join();
            if (local_exc) std::rethrow_exception(local_exc);
            return;
        }
        ensure_threads(n_threads);
        {
            std::lock_guard<std::mutex> elk(exc_mtx);
            first_exc = nullptr;
        }
        auto trampoline = +[](void* ctx, int tid, ScratchArena& ar) {
            (*static_cast<Fn*>(ctx))(tid, ar);
        };
        {
            std::lock_guard<std::mutex> lk(cv_mtx);
            fn_ptr = trampoline;
            fn_ctx = static_cast<void*>(&fn);
            active_threads = n_threads;
            finished.store(0, std::memory_order_relaxed);
            job_gen++;
        }
        cv_work.notify_all();
        // RAII barrier wait ensures all workers complete before fn/ctx leaves scope even on throw!
        struct WaitDoneGuard {
            PersistentWorkerPool* self;
            int need;
            ~WaitDoneGuard() {
                int spins = 0;
                while (self->finished.load(std::memory_order_acquire) < need) {
                    cpu_relax();
                    if (++spins > 4000) {
                        std::unique_lock<std::mutex> lk(self->cv_mtx);
                        self->cv_done.wait(lk, [&]() { return self->finished.load(std::memory_order_acquire) >= need; });
                        break;
                    }
                }
            }
        };
        {
            WaitDoneGuard wguard{this, n_threads - 1};
            try {
                fn(0, *arenas[0]);
            } catch (...) {
                std::lock_guard<std::mutex> elk(exc_mtx);
                if (!first_exc) first_exc = std::current_exception();
            }
        }
        std::exception_ptr ex;
        {
            std::lock_guard<std::mutex> elk(exc_mtx);
            ex = first_exc;
            first_exc = nullptr;
        }
        if (ex) std::rethrow_exception(ex);
    }
};

static inline PersistentWorkerPool& global_worker_pool() {
    static PersistentWorkerPool pool;
    return pool;
}

struct alignas(64) PaddedSlotResult {
    __int128 count = 0;
    TropVal trop;
    bool timed_out = false;
    bool edge_cap_abort = false;
};

struct DeferredCyclicIsland {
    int gi = 0;
    size_t est_rows = 0;
    std::array<std::vector<IvClass>, 4> owned;
    std::array<Span<const IvClass>, 4> spans;
    std::array<PreparedRotation, 4> rots;
};

struct DeferredOppIsland {
    int gi = 0;
    size_t est_pairs = 0;
    std::array<std::vector<IvClass>, 4> owned;
    std::array<Span<const IvClass>, 4> spans;
};

static inline void execute_deferred_cyclic_islands(std::vector<DeferredCyclicIsland>& islands,
                                                   int n_threads, bool count_only,
                                                   std::vector<__int128>& out_c4,
                                                   std::vector<TropVal>& out_trop) {
    if (islands.empty()) return;
    auto& pool = global_worker_pool();
    std::sort(islands.begin(), islands.end(), [](const DeferredCyclicIsland& a, const DeferredCyclicIsland& b) {
        return a.est_rows > b.est_rows;
    });
    for (auto& isl : islands) {
        for (int r = 0; r < 4; ++r) isl.spans[r] = Span<const IvClass>(isl.owned[r]);
    }

    const size_t n_isl = islands.size();
    const size_t total_rots = n_isl * 4;
    const int prep_threads = std::min<int>(n_threads, (int)total_rots);
    alignas(64) std::atomic<size_t> nxt_r{0};
    pool.parallel_for(prep_threads, [&](int, ScratchArena& ar) {
        while (true) {
            size_t ri = nxt_r.fetch_add(1, std::memory_order_relaxed);
            if (ri >= total_rots) break;
            size_t ii = ri >> 2;
            int p = (int)(ri & 3);
            auto& ci = islands[ii];
            int a = p, b = (p + 1) & 3, c = (p + 2) & 3, d = (p + 3) & 3;
            auto& rt = ci.rots[p];
            rt.count_only = count_only;
            prepare_c4_rotation(ci.spans[a], ci.spans[b], ci.spans[c], ci.spans[d],
                                a, b, c, d, ar,
                                rt.n_leaves, rt.use_fast, rt.use_w32, rt.use_u32_sub, rt.use_u64_res, rt.evs);
        }
    });

    // Compute exact LLC-aware concurrency & static chunk count P_rot per rotation
    size_t max_tree_bytes = 1;
    for (const auto& ci : islands) {
        for (int p = 0; p < 4; ++p) {
            const auto& rt = ci.rots[p];
            if (rt.evs.empty() || rt.n_leaves <= 0) continue;
            int sz_t = 1;
            while (sz_t < rt.n_leaves) sz_t <<= 1;
            size_t tb = (size_t)(2 * sz_t) * rt.node_bytes();
            if (tb > max_tree_bytes) max_tree_bytes = tb;
        }
    }
    const size_t llc_bytes = detect_llc_bytes();
    const int max_llc = std::max(1, (int)std::floor(0.70 * (double)llc_bytes / (double)max_tree_bytes));
    const int active_budget = std::min(n_threads, std::max(std::min(4, n_threads), max_llc));

    if (total_rots <= (size_t)active_budget) {
        int p_per_rot = std::max(1, active_budget / (int)total_rots);
        if (p_per_rot > 1) {
            alignas(64) std::atomic<size_t> nxt_s{0};
            pool.parallel_for(prep_threads, [&](int, ScratchArena&) {
                while (true) {
                    size_t ri = nxt_s.fetch_add(1, std::memory_order_relaxed);
                    if (ri >= total_rots) break;
                    auto& rt = islands[ri >> 2].rots[ri & 3];
                    if (!rt.evs.empty()) build_rotation_snapshots(rt, p_per_rot);
                }
            });
        } else {
            for (auto& ci : islands) {
                for (int p = 0; p < 4; ++p) {
                    auto& rt = ci.rots[p];
                    rt.chunk_starts = {0, rt.evs.size()};
                    rt.snaps32.clear();
                    rt.snaps64.clear();
                }
            }
        }
        // Static contiguous 1-to-1 rotation chunk ownership (0 wave tail, <=1 tree build/worker!)
        struct StaticChunk { int gi; size_t ii; int p; size_t cj; };
        std::vector<StaticChunk> chunks;
        chunks.reserve(total_rots * (size_t)p_per_rot);
        for (size_t ii = 0; ii < n_isl; ++ii) {
            for (int p = 0; p < 4; ++p) {
                const auto& rt = islands[ii].rots[p];
                for (size_t cj = 0; cj + 1 < rt.chunk_starts.size(); ++cj) {
                    if (rt.chunk_starts[cj] < rt.chunk_starts[cj + 1]) {
                        chunks.push_back({islands[ii].gi, ii, p, cj});
                    }
                }
            }
        }
        if (chunks.empty()) return;
        const int run_w = std::min<int>(active_budget, (int)chunks.size());
        std::vector<PaddedSlotResult> slot_res(chunks.size());
        pool.parallel_for(run_w, [&](int tid, ScratchArena& ar) {
            for (size_t ci = (size_t)tid; ci < chunks.size(); ci += (size_t)run_w) {
                const auto& sc = chunks[ci];
                auto r = execute_prepared_chunk(islands[sc.ii].rots[sc.p], sc.cj, ar, 0, nullptr);
                slot_res[ci].count = r.count;
                slot_res[ci].trop = r.trop;
            }
        });
        for (size_t ci = 0; ci < chunks.size(); ++ci) {
            int gi = chunks[ci].gi;
            out_c4[gi] = checked_add_i128(out_c4[gi], slot_res[ci].count);
            if (!count_only) out_trop[gi] = tv_max(out_trop[gi], slot_res[ci].trop);
        }
    } else {
        // Many rotations across islands: p_per_rot = 1 (ZERO snapshots), LPT-sorted rotation dispatch
        struct RotJob { int gi; size_t ii; int p; size_t evs_sz; };
        std::vector<RotJob> rjobs;
        rjobs.reserve(total_rots);
        for (size_t ii = 0; ii < n_isl; ++ii) {
            for (int p = 0; p < 4; ++p) {
                auto& rt = islands[ii].rots[p];
                if (!rt.evs.empty()) {
                    rt.chunk_starts = {0, rt.evs.size()};
                    rt.snaps32.clear();
                    rt.snaps64.clear();
                    rjobs.push_back({islands[ii].gi, ii, p, rt.evs.size()});
                }
            }
        }
        if (rjobs.empty()) return;
        std::sort(rjobs.begin(), rjobs.end(), [](const RotJob& a, const RotJob& b) {
            return a.evs_sz > b.evs_sz;
        });
        const int run_w = std::min<int>(active_budget, (int)rjobs.size());
        std::vector<PaddedSlotResult> slot_res(rjobs.size());
        alignas(64) std::atomic<size_t> nxt_j{0};
        pool.parallel_for(run_w, [&](int, ScratchArena& ar) {
            while (true) {
                size_t ji = nxt_j.fetch_add(1, std::memory_order_relaxed);
                if (ji >= rjobs.size()) break;
                const auto& rj = rjobs[ji];
                auto r = execute_prepared_chunk(islands[rj.ii].rots[rj.p], 0, ar, 0, nullptr);
                slot_res[ji].count = r.count;
                slot_res[ji].trop = r.trop;
            }
        });
        for (size_t ji = 0; ji < rjobs.size(); ++ji) {
            int gi = rjobs[ji].gi;
            out_c4[gi] = checked_add_i128(out_c4[gi], slot_res[ji].count);
            if (!count_only) out_trop[gi] = tv_max(out_trop[gi], slot_res[ji].trop);
        }
    }
}

// ============================================================================
// Unified Multi-Thread Wall-Clock Runner (Persistent Pool + LLC Budget)
// ============================================================================
static inline double run_mt_wall(const std::vector<GroupData>& groups, bool pure_mode,
                                 const CostModelParams& params, int n_threads,
                                 std::vector<__int128>& out_c4,
                                 std::vector<TropVal>& out_trop,
                                 bool count_only = false,
                                 HybridRunStats* out_stats = nullptr) {
    if (n_threads <= 1) {
        bool to = false;
        auto st = run_engine_1t(groups, pure_mode ? ENG_PURE_V3 : ENG_HYBRID_V3, params, 3600.0,
                                out_c4, out_trop, to, count_only);
        if (out_stats) *out_stats = st;
        return st.wall_ms;
    }

    double w0 = wall_ms();
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});

    std::vector<int> active_gis;
    active_gis.reserve(groups.size());
    size_t total_active_rows = 0;
    int32_t max_grp_rows = 0;
    for (int gi = 0; gi < (int)groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        active_gis.push_back(gi);
        total_active_rows += (size_t)g.total_n;
        if (g.total_n > max_grp_rows) max_grp_rows = g.total_n;
    }
    if (active_gis.empty()) return wall_ms() - w0;

    // Micro-workload bypass (< 8,000 rows; parallelizes BORG-W4 with 184k rows!)
    if (total_active_rows < 8000) {
        bool to = false;
        auto st = run_engine_1t(groups, pure_mode ? ENG_PURE_V3 : ENG_HYBRID_V3, params, 3600.0,
                                out_c4, out_trop, to, count_only);
        if (out_stats) *out_stats = st;
        return wall_ms() - w0;
    }

    std::sort(active_gis.begin(), active_gis.end(), [&](int a, int b) {
        return groups[a].total_n > groups[b].total_n;
    });

    auto& pool = global_worker_pool();
    const auto far_dl = std::chrono::steady_clock::time_point::max();
    std::atomic<int> fb_pure{0};

    // Path A: Single Giant Group (TLC-W7, BTS-W6, BORG-W1, TLC-W4, ENCODE-W2, Synth)
    if (active_gis.size() == 1 && max_grp_rows >= 8192) {
        const int gi = active_gis[0];
        const auto& g = groups[gi];
        std::array<std::vector<IvClass>, 4> cls_storage;
        pool.parallel_for(std::min(4, n_threads), [&](int tid, ScratchArena& ar) {
            int step = std::min(4, n_threads);
            for (int r = tid; r < 4; r += step) {
                consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], ar, true);
            }
        });
        if (cls_storage[0].empty() || cls_storage[1].empty() || cls_storage[2].empty() || cls_storage[3].empty()) {
            return wall_ms() - w0;
        }
        std::array<Span<const IvClass>, 4> cls_spans = {
            Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
            Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
        };
        ScratchArena caller_ar;
        gapsplit_slices_cls_into(cls_spans, caller_ar.slices);
        auto& slices = caller_ar.slices;
        if (slices.empty()) return wall_ms() - w0;

        if (slices.size() == 1) {
            auto isl = slice_view(slices[0], cls_spans);
            const uint64_t isl_budget = island_work_budget(slices[0].n_distinct);
            int route = pure_mode ? 3 : route_island_v3(isl, slices[0].n_distinct, params, caller_ar);
            bool fall_back_pure = (route == 3);
            if (route == 0) {
                int rot_r0 = 0;
                for (int k = 1; k < 4; ++k) if (isl[k].size() < isl[rot_r0].size()) rot_r0 = k;
                const size_t n0 = isl[rot_r0].size();
                const int run_w = std::min<int>(n_threads, (int)std::max<size_t>(1, n0));
                const uint64_t w_budget = std::max<uint64_t>(2048ULL, isl_budget / (uint64_t)run_w);
                std::vector<PaddedSlotResult> sres((size_t)run_w);
                std::atomic<bool> any_abort{false};
                pool.parallel_for(run_w, [&](int tid, ScratchArena& ar) {
                    size_t l = (n0 * (size_t)tid) / (size_t)run_w;
                    size_t r = (n0 * (size_t)(tid + 1)) / (size_t)run_w;
                    __int128 c = 0; TropVal t; bool ab = false;
                    if (!fs_wedge_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, l, r, w_budget, &ab)) {
                        if (!ab) die("MT PathA FS-wedge failed");
                        any_abort.store(true, std::memory_order_relaxed);
                        return;
                    }
                    sres[(size_t)tid].count = c;
                    sres[(size_t)tid].trop = t;
                });
                if (any_abort.load()) {
                    fall_back_pure = true;
                    fb_pure.fetch_add(1, std::memory_order_relaxed);
                } else {
                    for (const auto& r : sres) {
                        out_c4[gi] += r.count;
                        out_trop[gi] = tv_max(out_trop[gi], r.trop);
                    }
                }
            } else if (route == 1) {
                __int128 c = 0; TropVal t; bool ab = false;
                if (!opposite_pair_prod_cls(isl, far_dl, c, t, caller_ar, 0, nullptr, isl_budget, &ab)) {
                    if (!ab) die("MT PathA opp-pair failed");
                    fall_back_pure = true;
                    fb_pure.fetch_add(1, std::memory_order_relaxed);
                } else {
                    out_c4[gi] += c;
                    out_trop[gi] = tv_max(out_trop[gi], t);
                }
            } else if (route == 2) {
                std::vector<PaddedSlotResult> sres((size_t)n_threads);
                std::atomic<bool> any_abort{false};
                pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                    __int128 c = 0; TropVal t; bool ab = false;
                    if (!opp_rank_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, (size_t)tid, (size_t)n_threads, isl_budget, &ab)) {
                        if (!ab) die("MT PathA opp-rank failed");
                        any_abort.store(true, std::memory_order_relaxed);
                        return;
                    }
                    sres[(size_t)tid].count = c;
                    sres[(size_t)tid].trop = t;
                });
                if (any_abort.load()) {
                    fall_back_pure = true;
                    fb_pure.fetch_add(1, std::memory_order_relaxed);
                } else {
                    for (const auto& r : sres) {
                        out_c4[gi] += r.count;
                        out_trop[gi] = tv_max(out_trop[gi], r.trop);
                    }
                }
            }
            if (fall_back_pure) {
                std::vector<DeferredCyclicIsland> one(1);
                one[0].gi = gi;
                one[0].est_rows = (size_t)slices[0].n_distinct;
                std::array<Span<const IvClass>, 4> comp;
                if (nrc_compress_c4(isl, comp, caller_ar)) {
                    for (int r = 0; r < 4; ++r) {
                        one[0].owned[r].assign(comp[r].begin(), comp[r].end());
                        cls_storage[r].clear();
                    }
                    execute_deferred_cyclic_islands(one, n_threads, count_only, out_c4, out_trop);
                }
            }
            if (out_stats) out_stats->n_fallback_pure = fb_pure.load();
            return wall_ms() - w0;
        }

        // Single group split into many slices (e.g. ENCODE-W2 3,523 islands): route & solve in parallel!
        std::sort(slices.begin(), slices.end(), [](const IslandSlice& a, const IslandSlice& b) {
            return a.n_distinct > b.n_distinct;
        });
        const size_t giant_thresh = std::max<size_t>(8192, total_active_rows / (2 * (size_t)n_threads));
        const size_t batch = (slices.size() >= (size_t)n_threads * 16) ? 16 : 1;
        alignas(64) std::atomic<size_t> nxt_sl{0};
        std::vector<PaddedSlotResult> th_res((size_t)n_threads);
        std::vector<std::vector<DeferredCyclicIsland>> th_def_c((size_t)n_threads);
        std::vector<std::vector<DeferredOppIsland>> th_def_o((size_t)n_threads);

        pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
            __int128 lc = 0;
            TropVal lt;
            auto run_pure_isl = [&](const std::array<Span<const IvClass>, 4>& isl_sp, int32_t ndist) {
                if ((size_t)ndist >= giant_thresh) {
                    std::array<Span<const IvClass>, 4> comp;
                    if (nrc_compress_c4(isl_sp, comp, ar)) {
                        DeferredCyclicIsland ci;
                        ci.gi = gi;
                        ci.est_rows = (size_t)ndist;
                        for (int r = 0; r < 4; ++r) ci.owned[r].assign(comp[r].begin(), comp[r].end());
                        th_def_c[(size_t)tid].push_back(std::move(ci));
                    }
                } else {
                    auto res = c4_pure_island_v3(isl_sp, ar, 0, nullptr, count_only);
                    lc += res.count; lt = tv_max(lt, res.trop);
                }
            };
            while (true) {
                size_t s0 = nxt_sl.fetch_add(batch, std::memory_order_relaxed);
                if (s0 >= slices.size()) break;
                size_t s1 = std::min(slices.size(), s0 + batch);
                for (size_t si = s0; si < s1; ++si) {
                    const auto& sl = slices[si];
                    auto isl = slice_view(sl, cls_spans);
                    const uint64_t isl_budget = island_work_budget(sl.n_distinct);
                    int route = pure_mode ? 3 : route_island_v3(isl, sl.n_distinct, params, ar);
                    bool ab = false;
                    if (route == 0) {
                        __int128 c = 0; TropVal t;
                        if (!fs_wedge_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, 0, SIZE_MAX, isl_budget, &ab)) {
                            if (!ab) die("MT PathA-sl FS failed");
                            fb_pure.fetch_add(1, std::memory_order_relaxed);
                            run_pure_isl(isl, sl.n_distinct);
                        } else {
                            lc += c; lt = tv_max(lt, t);
                        }
                    } else if (route == 1) {
                        __int128 c = 0; TropVal t;
                        if (!opposite_pair_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, isl_budget, &ab)) {
                            if (!ab) die("MT PathA-sl Opp failed");
                            fb_pure.fetch_add(1, std::memory_order_relaxed);
                            run_pure_isl(isl, sl.n_distinct);
                        } else {
                            lc += c; lt = tv_max(lt, t);
                        }
                    } else if (route == 2) {
                        if ((size_t)sl.n_distinct >= giant_thresh) {
                            DeferredOppIsland di;
                            di.gi = gi;
                            di.est_pairs = std::min(isl[0].size() * isl[2].size(), isl[1].size() * isl[3].size());
                            for (int r = 0; r < 4; ++r) di.owned[r].assign(isl[r].begin(), isl[r].end());
                            th_def_o[(size_t)tid].push_back(std::move(di));
                        } else {
                            __int128 c = 0; TropVal t;
                            if (!opp_rank_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, 0, 1, isl_budget, &ab)) {
                                if (!ab) die("MT PathA-sl OppR failed");
                                fb_pure.fetch_add(1, std::memory_order_relaxed);
                                run_pure_isl(isl, sl.n_distinct);
                            } else {
                                lc += c; lt = tv_max(lt, t);
                            }
                        }
                    } else {
                        run_pure_isl(isl, sl.n_distinct);
                    }
                }
            }
            th_res[(size_t)tid].count = lc;
            th_res[(size_t)tid].trop = lt;
        });
        for (const auto& r : th_res) {
            out_c4[gi] += r.count;
            if (!count_only) out_trop[gi] = tv_max(out_trop[gi], r.trop);
        }
        std::vector<DeferredCyclicIsland> def_c;
        for (auto& v : th_def_c) for (auto& x : v) def_c.push_back(std::move(x));
        execute_deferred_cyclic_islands(def_c, n_threads, count_only, out_c4, out_trop);
        for (auto& v : th_def_o) {
            for (auto& oi : v) {
                int32_t nd = 0;
                for (int r = 0; r < 4; ++r) {
                    oi.spans[r] = Span<const IvClass>(oi.owned[r]);
                    nd += (int32_t)oi.owned[r].size();
                }
                const uint64_t o_budget = island_work_budget(nd);
                std::vector<PaddedSlotResult> sres((size_t)n_threads);
                pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                    __int128 c = 0; TropVal t; bool ab = false;
                    if (!opp_rank_prod_cls(oi.spans, far_dl, c, t, ar, 0, nullptr, (size_t)tid, (size_t)n_threads, o_budget, &ab)) {
                        sres[(size_t)tid].timed_out = true;
                        return;
                    }
                    sres[(size_t)tid].count = c;
                    sres[(size_t)tid].trop = t;
                });
                bool any_fail = false;
                for (const auto& r : sres) if (r.timed_out) any_fail = true;
                if (any_fail) {
                    fb_pure.fetch_add(1, std::memory_order_relaxed);
                    ScratchArena fb_ar;
                    auto exact = c4_pure_island_v3(oi.spans, fb_ar, 0, nullptr, count_only);
                    out_c4[oi.gi] = checked_add_i128(out_c4[oi.gi], exact.count);
                    if (!count_only) out_trop[oi.gi] = tv_max(out_trop[oi.gi], exact.trop);
                } else {
                    for (const auto& r : sres) {
                        out_c4[oi.gi] = checked_add_i128(out_c4[oi.gi], r.count);
                        if (!count_only) out_trop[oi.gi] = tv_max(out_trop[oi.gi], r.trop);
                    }
                }
            }
        }
        if (out_stats) out_stats->n_fallback_pure = fb_pure.load();
        return wall_ms() - w0;
    }

    // Path B: Batched Tiny Multi-Group (BORG-W4 2,303 small groups, TLC-W3, etc.)
    if (active_gis.size() > (size_t)n_threads * 4 && max_grp_rows < 2048) {
        const size_t batch = std::max<size_t>(1, active_gis.size() / (size_t)(n_threads * 8));
        alignas(64) std::atomic<size_t> nxt_g{0};
        pool.parallel_for(n_threads, [&](int, ScratchArena& ar) {
            std::array<std::vector<IvClass>, 4> cls_storage;
            while (true) {
                size_t idx0 = nxt_g.fetch_add(batch, std::memory_order_relaxed);
                if (idx0 >= active_gis.size()) break;
                size_t idx1 = std::min(active_gis.size(), idx0 + batch);
                for (size_t idx = idx0; idx < idx1; ++idx) {
                    int gi = active_gis[idx];
                    const auto& g = groups[gi];
                    int32_t n_dist_grp = 0;
                    bool grp_empty = false;
                    for (int r = 0; r < 4; ++r) {
                        consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], ar, false);
                        if (cls_storage[r].empty()) grp_empty = true;
                        n_dist_grp += (int32_t)cls_storage[r].size();
                    }
                    if (grp_empty) continue;
                    std::array<Span<const IvClass>, 4> cls_spans = {
                        Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
                        Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
                    };
                    if (!pure_mode && n_dist_grp < 32) {
                        __int128 c = 0; TropVal t; bool ab = false;
                        if (!fs_wedge_prod_cls(cls_spans, far_dl, c, t, ar, 0, nullptr, 0, SIZE_MAX,
                                               island_work_budget(n_dist_grp), &ab)) {
                            if (!ab) die("MT PathB fast FS failed");
                            fb_pure.fetch_add(1, std::memory_order_relaxed);
                            auto res = c4_pure_island_v3(cls_spans, ar, 0, nullptr, count_only);
                            out_c4[gi] = res.count;
                            out_trop[gi] = res.trop;
                        } else {
                            out_c4[gi] = c;
                            out_trop[gi] = t;
                        }
                        continue;
                    }
                    gapsplit_slices_cls_into(cls_spans, ar.slices);
                    __int128 grp_c = 0; TropVal grp_t;
                    for (const auto& sl : ar.slices) {
                        auto isl = slice_view(sl, cls_spans);
                        const uint64_t isl_budget = island_work_budget(sl.n_distinct);
                        int route = pure_mode ? 3 : route_island_v3(isl, sl.n_distinct, params, ar);
                        bool ab = false;
                        if (route == 0) {
                            __int128 c = 0; TropVal t;
                            if (!fs_wedge_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, 0, SIZE_MAX, isl_budget, &ab)) {
                                if (!ab) die("MT PathB FS failed");
                                fb_pure.fetch_add(1, std::memory_order_relaxed);
                                auto res = c4_pure_island_v3(isl, ar, 0, nullptr, count_only);
                                grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                            } else {
                                grp_c += c; grp_t = tv_max(grp_t, t);
                            }
                        } else if (route == 1) {
                            __int128 c = 0; TropVal t;
                            if (!opposite_pair_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, isl_budget, &ab)) {
                                if (!ab) die("MT PathB Opp failed");
                                fb_pure.fetch_add(1, std::memory_order_relaxed);
                                auto res = c4_pure_island_v3(isl, ar, 0, nullptr, count_only);
                                grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                            } else {
                                grp_c += c; grp_t = tv_max(grp_t, t);
                            }
                        } else if (route == 2) {
                            __int128 c = 0; TropVal t;
                            if (!opp_rank_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, 0, 1, isl_budget, &ab)) {
                                if (!ab) die("MT PathB OppR failed");
                                fb_pure.fetch_add(1, std::memory_order_relaxed);
                                auto res = c4_pure_island_v3(isl, ar, 0, nullptr, count_only);
                                grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                            } else {
                                grp_c += c; grp_t = tv_max(grp_t, t);
                            }
                        } else {
                            auto res = c4_pure_island_v3(isl, ar, 0, nullptr, count_only);
                            grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                        }
                    }
                    out_c4[gi] = grp_c;
                    out_trop[gi] = grp_t;
                }
            }
        });
        if (out_stats) out_stats->n_fallback_pure = fb_pure.load();
        return wall_ms() - w0;
    }

    // Path C: Unified Outer-First Parallel + Giant-Island Snapshot Fallback
    const size_t giant_cyclic_thresh = (active_gis.size() <= (size_t)n_threads)
        ? std::max<size_t>(4096, total_active_rows / (2 * (size_t)n_threads))
        : std::max<size_t>(8192, total_active_rows / (2 * (size_t)n_threads));
    const size_t giant_opp_thresh = std::max<size_t>(4096, giant_cyclic_thresh / 2);

    alignas(64) std::atomic<size_t> nxt_g{0};
    std::vector<std::vector<DeferredCyclicIsland>> th_def_c((size_t)n_threads);
    std::vector<std::vector<DeferredOppIsland>> th_def_o((size_t)n_threads);

    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
        std::array<std::vector<IvClass>, 4> cls_storage;
        while (true) {
            size_t idx = nxt_g.fetch_add(1, std::memory_order_relaxed);
            if (idx >= active_gis.size()) break;
            int gi = active_gis[idx];
            const auto& g = groups[gi];

            int32_t n_dist_grp = 0;
            bool grp_empty = false;
            for (int r = 0; r < 4; ++r) {
                consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], ar, false);
                if (cls_storage[r].empty()) grp_empty = true;
                n_dist_grp += (int32_t)cls_storage[r].size();
            }
            if (grp_empty) continue;
            std::array<Span<const IvClass>, 4> cls_spans = {
                Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
                Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
            };
            if (!pure_mode && n_dist_grp < 32) {
                __int128 c = 0; TropVal t; bool ab = false;
                if (!fs_wedge_prod_cls(cls_spans, far_dl, c, t, ar, 0, nullptr, 0, SIZE_MAX,
                                       island_work_budget(n_dist_grp), &ab)) {
                    if (!ab) die("MT PathC fast FS failed");
                    fb_pure.fetch_add(1, std::memory_order_relaxed);
                    auto res = c4_pure_island_v3(cls_spans, ar, 0, nullptr, count_only);
                    out_c4[gi] = res.count;
                    out_trop[gi] = res.trop;
                } else {
                    out_c4[gi] = c;
                    out_trop[gi] = t;
                }
                continue;
            }
            gapsplit_slices_cls_into(cls_spans, ar.slices);
            __int128 grp_c = 0;
            TropVal grp_t;
            auto run_pure_isl = [&](const std::array<Span<const IvClass>, 4>& isl_sp, int32_t ndist) {
                if ((size_t)ndist >= giant_cyclic_thresh) {
                    std::array<Span<const IvClass>, 4> comp;
                    if (nrc_compress_c4(isl_sp, comp, ar)) {
                        DeferredCyclicIsland ci;
                        ci.gi = gi;
                        ci.est_rows = (size_t)ndist;
                        for (int r = 0; r < 4; ++r) ci.owned[r].assign(comp[r].begin(), comp[r].end());
                        th_def_c[(size_t)tid].push_back(std::move(ci));
                    }
                } else {
                    auto res = c4_pure_island_v3(isl_sp, ar, 0, nullptr, count_only);
                    grp_c += res.count; grp_t = tv_max(grp_t, res.trop);
                }
            };
            for (const auto& sl : ar.slices) {
                auto isl = slice_view(sl, cls_spans);
                const uint64_t isl_budget = island_work_budget(sl.n_distinct);
                int route = pure_mode ? 3 : route_island_v3(isl, sl.n_distinct, params, ar);
                bool ab = false;
                if (route == 0) {
                    __int128 c = 0; TropVal t;
                    if (!fs_wedge_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, 0, SIZE_MAX, isl_budget, &ab)) {
                        if (!ab) die("MT PathC FS failed");
                        fb_pure.fetch_add(1, std::memory_order_relaxed);
                        run_pure_isl(isl, sl.n_distinct);
                    } else {
                        grp_c += c; grp_t = tv_max(grp_t, t);
                    }
                } else if (route == 1) {
                    __int128 c = 0; TropVal t;
                    if (!opposite_pair_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, isl_budget, &ab)) {
                        if (!ab) die("MT PathC Opp failed");
                        fb_pure.fetch_add(1, std::memory_order_relaxed);
                        run_pure_isl(isl, sl.n_distinct);
                    } else {
                        grp_c += c; grp_t = tv_max(grp_t, t);
                    }
                } else if (route == 2) {
                    if ((size_t)sl.n_distinct >= giant_opp_thresh) {
                        DeferredOppIsland oi;
                        oi.gi = gi;
                        oi.est_pairs = std::min(isl[0].size() * isl[2].size(), isl[1].size() * isl[3].size());
                        for (int r = 0; r < 4; ++r) oi.owned[r].assign(isl[r].begin(), isl[r].end());
                        th_def_o[(size_t)tid].push_back(std::move(oi));
                    } else {
                        __int128 c = 0; TropVal t;
                        if (!opp_rank_prod_cls(isl, far_dl, c, t, ar, 0, nullptr, 0, 1, isl_budget, &ab)) {
                            if (!ab) die("MT PathC OppR failed");
                            fb_pure.fetch_add(1, std::memory_order_relaxed);
                            run_pure_isl(isl, sl.n_distinct);
                        } else {
                            grp_c += c; grp_t = tv_max(grp_t, t);
                        }
                    }
                } else {
                    run_pure_isl(isl, sl.n_distinct);
                }
            }
            out_c4[gi] += grp_c;
            if (!count_only) out_trop[gi] = tv_max(out_trop[gi], grp_t);
        }
    });

    std::vector<DeferredCyclicIsland> def_c;
    for (auto& v : th_def_c) for (auto& x : v) def_c.push_back(std::move(x));
    execute_deferred_cyclic_islands(def_c, n_threads, count_only, out_c4, out_trop);

    for (auto& v : th_def_o) {
        for (auto& oi : v) {
            int32_t nd = 0;
            for (int r = 0; r < 4; ++r) {
                oi.spans[r] = Span<const IvClass>(oi.owned[r]);
                nd += (int32_t)oi.owned[r].size();
            }
            const uint64_t o_budget = island_work_budget(nd);
            std::vector<PaddedSlotResult> sres((size_t)n_threads);
            pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                __int128 c = 0; TropVal t; bool ab = false;
                if (!opp_rank_prod_cls(oi.spans, far_dl, c, t, ar, 0, nullptr, (size_t)tid, (size_t)n_threads, o_budget, &ab)) {
                    sres[(size_t)tid].timed_out = true;
                    return;
                }
                sres[(size_t)tid].count = c;
                sres[(size_t)tid].trop = t;
            });
            bool any_fail = false;
            for (const auto& r : sres) if (r.timed_out) any_fail = true;
            if (any_fail) {
                fb_pure.fetch_add(1, std::memory_order_relaxed);
                ScratchArena fb_ar;
                auto exact = c4_pure_island_v3(oi.spans, fb_ar, 0, nullptr, count_only);
                out_c4[oi.gi] = checked_add_i128(out_c4[oi.gi], exact.count);
                if (!count_only) out_trop[oi.gi] = tv_max(out_trop[oi.gi], exact.trop);
            } else {
                for (const auto& r : sres) {
                    out_c4[oi.gi] = checked_add_i128(out_c4[oi.gi], r.count);
                    if (!count_only) out_trop[oi.gi] = tv_max(out_trop[oi.gi], r.trop);
                }
            }
        }
    }
    if (out_stats) out_stats->n_fallback_pure = fb_pure.load();
    return wall_ms() - w0;
}

// ============================================================================
// Multi-Thread Parallel Competitive Baselines (1T / 2T / 4T / 8T / 16T)
// Supports FS-Wedge(+GS), OppPair-Rank(+GS), Sweep+CSR(+GS) fairly at same core count!
// ============================================================================
static inline double run_baseline_mt_wall(const std::vector<GroupData>& groups, int engine_kind,
                                          int n_threads, double timeout_sec,
                                          std::vector<__int128>& out_c4,
                                          std::vector<TropVal>& out_trop,
                                          bool& timed_out,
                                          bool* out_edge_cap_abort = nullptr) {
    if (out_edge_cap_abort) *out_edge_cap_abort = false;
    if (n_threads <= 1) {
        CostModelParams dummy_cmp;
        return run_engine_1t(groups, engine_kind, dummy_cmp, timeout_sec, out_c4, out_trop, timed_out, false, out_edge_cap_abort).wall_ms;
    }

    double w0 = wall_ms();
    out_c4.assign(groups.size(), 0);
    out_trop.assign(groups.size(), TropVal{false, 0});
    timed_out = false;

    std::vector<int> active_gis;
    active_gis.reserve(groups.size());
    size_t total_active_rows = 0;
    for (int gi = 0; gi < (int)groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (g.r4[0].empty() || g.r4[1].empty() || g.r4[2].empty() || g.r4[3].empty()) continue;
        active_gis.push_back(gi);
        total_active_rows += (size_t)g.total_n;
    }
    if (active_gis.empty()) return wall_ms() - w0;
    if (total_active_rows < 4000) {
        CostModelParams dummy_cmp;
        return run_engine_1t(groups, engine_kind, dummy_cmp, timeout_sec, out_c4, out_trop, timed_out, false, out_edge_cap_abort).wall_ms;
    }

    const auto dl = std::chrono::steady_clock::now()
                  + std::chrono::milliseconds((int64_t)(timeout_sec * 1000.0));
    const bool use_gs = (engine_kind == ENG_LEAN_WEDGE_GS || engine_kind == ENG_FS_WEDGE_GS ||
                         engine_kind == ENG_OPP_PAIR_GS || engine_kind == ENG_OPP_RANK_GS ||
                         engine_kind == ENG_SWEEP_CSR_GS);
    const int base_arm = (engine_kind == ENG_LEAN_WEDGE_RAW || engine_kind == ENG_LEAN_WEDGE_GS) ? 0
                       : (engine_kind == ENG_FS_WEDGE_RAW || engine_kind == ENG_FS_WEDGE_GS) ? 1
                       : (engine_kind == ENG_OPP_PAIR_RAW || engine_kind == ENG_OPP_PAIR_GS) ? 2
                       : (engine_kind == ENG_OPP_RANK_RAW || engine_kind == ENG_OPP_RANK_GS) ? 3 : 4;

    auto& pool = global_worker_pool();
    std::atomic<bool> any_to{false};
    std::atomic<bool> any_ecap{false};
    auto stop_now = [&]() {
        return any_to.load(std::memory_order_relaxed) || any_ecap.load(std::memory_order_relaxed);
    };

    auto build_shared_csr4 = [&](const std::array<Span<const IvClass>, 4>& sp, SharedCsr4& sc) -> size_t {
        int rot = 0;
        for (int k = 1; k < 4; ++k) if (sp[k].size() < sp[rot].size()) rot = k;
        const auto R0 = sp[rot], R1 = sp[(rot + 1) & 3], R2 = sp[(rot + 2) & 3], R3 = sp[(rot + 3) & 3];
        std::atomic<bool> ok4{true};
        std::atomic<bool> ecap4{false};
        int nb = std::min(4, n_threads);
        pool.parallel_for(nb, [&](int tid, ScratchArena& ar) {
            for (int slot = tid; slot < 4; slot += nb) {
                bool ok = false;
                bool ecap = false;
                if (slot == 0) ok = build_bipartite_csr_sweep(R0, R1, dl, sc.off01, sc.adj01, ar.i32_a, ar.i32_b, ar.i32_c, &ecap);
                else if (slot == 1) ok = build_bipartite_csr_sweep(R1, R2, dl, sc.off12, sc.adj12, ar.i32_a, ar.i32_b, ar.i32_c, &ecap);
                else if (slot == 2) ok = build_bipartite_csr_sweep(R0, R3, dl, sc.off03, sc.adj03, ar.i32_a, ar.i32_b, ar.i32_c, &ecap);
                else ok = build_bipartite_csr_sweep(R3, R2, dl, sc.off32, sc.adj32, ar.i32_a, ar.i32_b, ar.i32_c, &ecap);
                if (!ok) {
                    ok4.store(false, std::memory_order_relaxed);
                    if (ecap) ecap4.store(true, std::memory_order_relaxed);
                }
            }
        });
        sc.ok = ok4.load(std::memory_order_relaxed);
        sc.edge_cap_abort = ecap4.load(std::memory_order_relaxed);
        return R0.size();
    };

    // Single-group or few-group large-island baseline parallelism vs outer-group parallelism
    if (active_gis.size() >= (size_t)n_threads * 2) {
        std::sort(active_gis.begin(), active_gis.end(), [&](int a, int b) {
            return groups[a].total_n > groups[b].total_n;
        });
        struct IslandTask {
            int gi = 0;
            int32_t nd = 0;
            std::array<std::vector<IvClass>, 4> owned;
        };
        const size_t giant_split_thresh = std::max<size_t>(4096, total_active_rows / (2 * (size_t)n_threads));
        alignas(64) std::atomic<size_t> nxt_g{0};
        std::vector<std::vector<IslandTask>> th_giant((size_t)n_threads);

        pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
            std::array<std::vector<IvClass>, 4> cls_storage;
            while (!stop_now()) {
                size_t idx = nxt_g.fetch_add(1, std::memory_order_relaxed);
                if (idx >= active_gis.size()) break;
                int gi = active_gis[idx];
                const auto& g = groups[gi];
                int32_t nd_grp = 0;
                bool empty = false;
                for (int r = 0; r < 4; ++r) {
                    consolidate_by_s_into(Span<const Iv>(g.r4[r]), cls_storage[r], ar, false);
                    if (cls_storage[r].empty()) empty = true;
                    nd_grp += (int32_t)cls_storage[r].size();
                }
                if (empty) continue;
                std::array<Span<const IvClass>, 4> cls_spans = {
                    Span<const IvClass>(cls_storage[0]), Span<const IvClass>(cls_storage[1]),
                    Span<const IvClass>(cls_storage[2]), Span<const IvClass>(cls_storage[3])
                };
                if (!use_gs) {
                    if ((size_t)nd_grp >= giant_split_thresh && (base_arm == 1 || base_arm == 3 || base_arm == 4)) {
                        IslandTask it;
                        it.gi = gi; it.nd = nd_grp;
                        for (int r = 0; r < 4; ++r) it.owned[r].assign(cls_storage[r].begin(), cls_storage[r].end());
                        th_giant[(size_t)tid].push_back(std::move(it));
                    } else {
                        __int128 c = 0; TropVal t; bool ecap = false;
                        if (!run_base_arm_1t(base_arm, cls_spans, dl, c, t, ar, 0, nullptr, &ecap)) {
                            if (ecap) any_ecap.store(true, std::memory_order_relaxed);
                            else any_to.store(true, std::memory_order_relaxed);
                            break;
                        }
                        out_c4[gi] = c;
                        out_trop[gi] = t;
                    }
                    continue;
                }
                auto slices = gapsplit_slices_cls(cls_spans);
                __int128 gc = 0; TropVal gt;
                for (const auto& sl : slices) {
                    if (std::chrono::steady_clock::now() > dl) { any_to.store(true, std::memory_order_relaxed); break; }
                    auto isl = slice_view(sl, cls_spans);
                    if ((size_t)sl.n_distinct >= giant_split_thresh && (base_arm == 1 || base_arm == 3 || base_arm == 4)) {
                        IslandTask it;
                        it.gi = gi; it.nd = sl.n_distinct;
                        for (int r = 0; r < 4; ++r) it.owned[r].assign(isl[r].begin(), isl[r].end());
                        th_giant[(size_t)tid].push_back(std::move(it));
                    } else {
                        __int128 c = 0; TropVal t; bool ecap = false;
                        if (!run_base_arm_1t(base_arm, isl, dl, c, t, ar, 0, nullptr, &ecap)) {
                            if (ecap) any_ecap.store(true, std::memory_order_relaxed);
                            else any_to.store(true, std::memory_order_relaxed);
                            break;
                        }
                        gc += c; gt = tv_max(gt, t);
                    }
                }
                out_c4[gi] += gc;
                out_trop[gi] = tv_max(out_trop[gi], gt);
            }
        });

        // Parallelize any deferred giant baseline islands across n_threads!
        for (auto& v : th_giant) {
            if (stop_now()) break;
            for (const auto& it : v) {
                if (stop_now()) break;
                std::array<Span<const IvClass>, 4> sp = {
                    Span<const IvClass>(it.owned[0]), Span<const IvClass>(it.owned[1]),
                    Span<const IvClass>(it.owned[2]), Span<const IvClass>(it.owned[3])
                };
                std::vector<PaddedSlotResult> sres((size_t)n_threads);
                if (base_arm == 1) {
                    int rot_r0 = 0;
                    for (int k = 1; k < 4; ++k) if (sp[k].size() < sp[rot_r0].size()) rot_r0 = k;
                    size_t n0 = sp[rot_r0].size();
                    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                        size_t l = (n0 * (size_t)tid) / (size_t)n_threads;
                        size_t r = (n0 * (size_t)(tid + 1)) / (size_t)n_threads;
                        __int128 c = 0; TropVal t;
                        if (!fs_wedge_prod_cls(sp, dl, c, t, ar, 0, nullptr, l, r)) sres[(size_t)tid].timed_out = true;
                        sres[(size_t)tid].count = c; sres[(size_t)tid].trop = t;
                    });
                } else if (base_arm == 3) {
                    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                        __int128 c = 0; TropVal t;
                        if (!opp_rank_prod_cls(sp, dl, c, t, ar, 0, nullptr, (size_t)tid, (size_t)n_threads)) sres[(size_t)tid].timed_out = true;
                        sres[(size_t)tid].count = c; sres[(size_t)tid].trop = t;
                    });
                } else {
                    SharedCsr4 sc;
                    size_t n0 = build_shared_csr4(sp, sc);
                    if (!sc.ok) {
                        if (sc.edge_cap_abort) any_ecap.store(true, std::memory_order_relaxed);
                        else any_to.store(true, std::memory_order_relaxed);
                        break;
                    }
                    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                        size_t l = (n0 * (size_t)tid) / (size_t)n_threads;
                        size_t r = (n0 * (size_t)(tid + 1)) / (size_t)n_threads;
                        __int128 c = 0; TropVal t; bool ecap = false;
                        if (!sweep_csr_prod_cls(sp, dl, c, t, ar, 0, nullptr, l, r, &sc, &ecap)) {
                            if (ecap) sres[(size_t)tid].edge_cap_abort = true;
                            else sres[(size_t)tid].timed_out = true;
                        }
                        sres[(size_t)tid].count = c; sres[(size_t)tid].trop = t;
                    });
                }
                for (const auto& sr : sres) {
                    if (sr.edge_cap_abort) any_ecap.store(true, std::memory_order_relaxed);
                    if (sr.timed_out) any_to.store(true, std::memory_order_relaxed);
                    out_c4[it.gi] += sr.count;
                    out_trop[it.gi] = tv_max(out_trop[it.gi], sr.trop);
                }
            }
        }
    } else {
        // Few groups (1..2T-1): consolidate groups in parallel without copying slice vectors
        struct FlatSlice {
            int gi = 0;
            IslandSlice sl;
        };
        std::vector<std::array<std::vector<IvClass>, 4>> grp_cls(groups.size());
        std::vector<int> valid_gis;
        if (active_gis.size() == 1) {
            int gi = active_gis[0];
            const auto& g = groups[gi];
            pool.parallel_for(std::min(4, n_threads), [&](int tid, ScratchArena& ar) {
                int step = std::min(4, n_threads);
                for (int r = tid; r < 4; r += step) {
                    consolidate_by_s_into(Span<const Iv>(g.r4[r]), grp_cls[gi][r], ar, true);
                }
            });
            if (!grp_cls[gi][0].empty() && !grp_cls[gi][1].empty() &&
                !grp_cls[gi][2].empty() && !grp_cls[gi][3].empty()) {
                valid_gis.push_back(gi);
            }
        } else {
            const int nw = std::min<int>(n_threads, (int)active_gis.size());
            std::vector<uint8_t> ok_grp(active_gis.size(), 0);
            alignas(64) std::atomic<size_t> nxt_ag{0};
            pool.parallel_for(nw, [&](int, ScratchArena& ar) {
                while (true) {
                    size_t idx = nxt_ag.fetch_add(1, std::memory_order_relaxed);
                    if (idx >= active_gis.size()) break;
                    int gi = active_gis[idx];
                    const auto& g = groups[gi];
                    bool empty = false;
                    for (int r = 0; r < 4; ++r) {
                        consolidate_by_s_into(Span<const Iv>(g.r4[r]), grp_cls[gi][r], ar, false);
                        if (grp_cls[gi][r].empty()) empty = true;
                    }
                    if (!empty) ok_grp[idx] = 1;
                }
            });
            for (size_t idx = 0; idx < active_gis.size(); ++idx) {
                if (ok_grp[idx]) valid_gis.push_back(active_gis[idx]);
            }
        }

        std::vector<FlatSlice> all_slices;
        for (int gi : valid_gis) {
            std::array<Span<const IvClass>, 4> sp = {
                Span<const IvClass>(grp_cls[gi][0]), Span<const IvClass>(grp_cls[gi][1]),
                Span<const IvClass>(grp_cls[gi][2]), Span<const IvClass>(grp_cls[gi][3])
            };
            if (!use_gs) {
                IslandSlice full;
                full.n_distinct = (int32_t)(sp[0].size() + sp[1].size() + sp[2].size() + sp[3].size());
                for (int r = 0; r < 4; ++r) { full.l[r] = 0; full.r[r] = sp[r].size(); }
                all_slices.push_back({gi, full});
            } else {
                auto slices = gapsplit_slices_cls(sp);
                all_slices.reserve(all_slices.size() + slices.size());
                for (const auto& sl : slices) all_slices.push_back({gi, sl});
            }
        }
        std::sort(all_slices.begin(), all_slices.end(), [](const FlatSlice& a, const FlatSlice& b) {
            return a.sl.n_distinct > b.sl.n_distinct;
        });
        auto get_sl_spans = [&](const FlatSlice& fs) -> std::array<Span<const IvClass>, 4> {
            std::array<Span<const IvClass>, 4> gsp = {
                Span<const IvClass>(grp_cls[fs.gi][0]), Span<const IvClass>(grp_cls[fs.gi][1]),
                Span<const IvClass>(grp_cls[fs.gi][2]), Span<const IvClass>(grp_cls[fs.gi][3])
            };
            return slice_view(fs.sl, gsp);
        };
        if (all_slices.size() < (size_t)n_threads && (base_arm == 1 || base_arm == 3 || base_arm == 4)) {
            for (const auto& fs : all_slices) {
                if (stop_now()) break;
                auto sp = get_sl_spans(fs);
                std::vector<PaddedSlotResult> sres((size_t)n_threads);
                if (base_arm == 1) {
                    int rot_r0 = 0;
                    for (int k = 1; k < 4; ++k) if (sp[k].size() < sp[rot_r0].size()) rot_r0 = k;
                    size_t n0 = sp[rot_r0].size();
                    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                        size_t l = (n0 * (size_t)tid) / (size_t)n_threads;
                        size_t r = (n0 * (size_t)(tid + 1)) / (size_t)n_threads;
                        __int128 c = 0; TropVal t;
                        if (!fs_wedge_prod_cls(sp, dl, c, t, ar, 0, nullptr, l, r)) sres[(size_t)tid].timed_out = true;
                        sres[(size_t)tid].count = c; sres[(size_t)tid].trop = t;
                    });
                } else if (base_arm == 3) {
                    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                        __int128 c = 0; TropVal t;
                        if (!opp_rank_prod_cls(sp, dl, c, t, ar, 0, nullptr, (size_t)tid, (size_t)n_threads)) sres[(size_t)tid].timed_out = true;
                        sres[(size_t)tid].count = c; sres[(size_t)tid].trop = t;
                    });
                } else {
                    SharedCsr4 sc;
                    size_t n0 = build_shared_csr4(sp, sc);
                    if (!sc.ok) {
                        if (sc.edge_cap_abort) any_ecap.store(true, std::memory_order_relaxed);
                        else any_to.store(true, std::memory_order_relaxed);
                        break;
                    }
                    pool.parallel_for(n_threads, [&](int tid, ScratchArena& ar) {
                        size_t l = (n0 * (size_t)tid) / (size_t)n_threads;
                        size_t r = (n0 * (size_t)(tid + 1)) / (size_t)n_threads;
                        __int128 c = 0; TropVal t; bool ecap = false;
                        if (!sweep_csr_prod_cls(sp, dl, c, t, ar, 0, nullptr, l, r, &sc, &ecap)) {
                            if (ecap) sres[(size_t)tid].edge_cap_abort = true;
                            else sres[(size_t)tid].timed_out = true;
                        }
                        sres[(size_t)tid].count = c; sres[(size_t)tid].trop = t;
                    });
                }
                for (const auto& sr : sres) {
                    if (sr.edge_cap_abort) any_ecap.store(true, std::memory_order_relaxed);
                    if (sr.timed_out) any_to.store(true, std::memory_order_relaxed);
                    out_c4[fs.gi] += sr.count;
                    out_trop[fs.gi] = tv_max(out_trop[fs.gi], sr.trop);
                }
            }
        } else if (!all_slices.empty()) {
            alignas(64) std::atomic<size_t> nxt_s{0};
            std::vector<PaddedSlotResult> sres(all_slices.size());
            const size_t batch = (all_slices.size() >= (size_t)n_threads * 16) ? 16 : 1;
            pool.parallel_for(n_threads, [&](int, ScratchArena& ar) {
                while (!stop_now()) {
                    size_t s0 = nxt_s.fetch_add(batch, std::memory_order_relaxed);
                    if (s0 >= all_slices.size()) break;
                    size_t s1 = std::min(all_slices.size(), s0 + batch);
                    for (size_t si = s0; si < s1; ++si) {
                        auto sp = get_sl_spans(all_slices[si]);
                        __int128 c = 0; TropVal t; bool ecap = false;
                        if (!run_base_arm_1t(base_arm, sp, dl, c, t, ar, 0, nullptr, &ecap)) {
                            if (ecap) {
                                any_ecap.store(true, std::memory_order_relaxed);
                                sres[si].edge_cap_abort = true;
                            } else {
                                any_to.store(true, std::memory_order_relaxed);
                                sres[si].timed_out = true;
                            }
                            break;
                        }
                        sres[si].count = c; sres[si].trop = t;
                    }
                }
            });
            for (size_t si = 0; si < all_slices.size(); ++si) {
                if (sres[si].edge_cap_abort) any_ecap.store(true, std::memory_order_relaxed);
                if (sres[si].timed_out) any_to.store(true, std::memory_order_relaxed);
                out_c4[all_slices[si].gi] += sres[si].count;
                out_trop[all_slices[si].gi] = tv_max(out_trop[all_slices[si].gi], sres[si].trop);
            }
        }
    }

    const bool hit_ecap = any_ecap.load(std::memory_order_relaxed);
    if (hit_ecap && out_edge_cap_abort) *out_edge_cap_abort = true;
    if (any_to.load(std::memory_order_relaxed) || (!hit_ecap && std::chrono::steady_clock::now() > dl)) {
        timed_out = true;
    }
    return wall_ms() - w0;
}

// ============================================================================
// Pure Weighted COUNT-Only C4, Exact Quantiles, Helly K4 & Argmax Witness
// ============================================================================
struct C4CntNode { __int128 c = 0, b = 0, d = 0, cb = 0, cd = 0, cbd = 0; };
struct C4CntSeg {
    int sz = 1;
    std::vector<C4CntNode> tr;
    explicit C4CntSeg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, C4CntNode{});
    }
    static inline C4CntNode merge(const C4CntNode& L, const C4CntNode& R) {
        C4CntNode P;
        P.c = checked_add_i128(L.c, R.c);
        P.b = checked_add_i128(L.b, R.b);
        P.d = checked_add_i128(L.d, R.d);
        P.cb = checked_add_i128(checked_add_i128(L.cb, R.cb), checked_mul_i128(L.c, R.b));
        P.cd = checked_add_i128(checked_add_i128(L.cd, R.cd), checked_mul_i128(L.c, R.d));
        __int128 t1 = checked_add_i128(L.cbd, R.cbd);
        __int128 t2 = checked_mul_i128(L.cb, R.d);
        __int128 t3 = checked_mul_i128(L.cd, R.b);
        __int128 t4 = checked_mul_i128(checked_mul_i128(L.c, R.b), R.d);
        P.cbd = checked_add_i128(checked_add_i128(t1, t2), checked_add_i128(t3, t4));
        return P;
    }
    inline void pull(int u) {
        tr[u] = merge(tr[u << 1], tr[u << 1 | 1]);
    }
    inline void add(int pos, int k, __int128 delta) {
        int u = pos + sz;
        if (k == 0) tr[u].c = checked_add_i128(tr[u].c, delta);
        else if (k == 1) tr[u].b = checked_add_i128(tr[u].b, delta);
        else tr[u].d = checked_add_i128(tr[u].d, delta);
        tr[u].cb = checked_mul_i128(tr[u].c, tr[u].b);
        tr[u].cd = checked_mul_i128(tr[u].c, tr[u].d);
        tr[u].cbd = checked_mul_i128(tr[u].cb, tr[u].d);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline C4CntNode query(int l, int r) const {
        C4CntNode Lres{}, Rres{};
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) Lres = merge(Lres, tr[l++]);
            if (r & 1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

static inline __int128 c4_wcount_role(const std::vector<Iv>& A, const std::vector<Iv>& B,
                                      const std::vector<Iv>& C, const std::vector<Iv>& D,
                                      int rA, int rB, int rC, int rD) {
    if (A.empty() || B.empty() || C.empty() || D.empty()) return 0;
    std::vector<int32_t> coords;
    coords.reserve(B.size() + D.size());
    for (const auto& x : B) coords.push_back(x.e);
    for (const auto& x : D) coords.push_back(x.e);
    std::sort(coords.begin(), coords.end());
    coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
    if (coords.empty()) return 0;

    struct Ev { int32_t t; int sub, kind, pos; int64_t w; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
    for (const auto& x : C) {
        int pos = (int)(std::upper_bound(coords.begin(), coords.end(), x.s) - coords.begin());
        if (pos < (int)coords.size()) evs.push_back({x.e, rC > rA ? 8 : 2, 0, pos, x.w});
    }
    for (const auto& x : B) {
        int p = (int)(std::lower_bound(coords.begin(), coords.end(), x.e) - coords.begin());
        evs.push_back({x.e, rB > rA ? 8 : 2, 1, p, x.w});
        evs.push_back({x.s, 10, 2, p, x.w});
    }
    for (const auto& x : D) {
        int p = (int)(std::lower_bound(coords.begin(), coords.end(), x.e) - coords.begin());
        evs.push_back({x.e, rD > rA ? 8 : 2, 3, p, x.w});
        evs.push_back({x.s, 10, 4, p, x.w});
    }
    for (const auto& x : A) evs.push_back({x.e, 5, 5, 0, x.w});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });

    C4CntSeg st((int)coords.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.add(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.add(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.add(ev.pos, 1, -ev.w);
        else if (ev.kind == 3) st.add(ev.pos, 2, ev.w);
        else if (ev.kind == 4) st.add(ev.pos, 2, -ev.w);
        else ans = checked_add_i128(ans, checked_mul_i128((__int128)ev.w, st.tr[1].cbd));
    }
    return ans;
}

static inline __int128 c4_wcount_exact(const std::vector<Iv>& R0, const std::vector<Iv>& R1,
                                       const std::vector<Iv>& R2, const std::vector<Iv>& R3) {
    __int128 ans = c4_wcount_role(R0, R1, R2, R3, 0, 1, 2, 3);
    ans = checked_add_i128(ans, c4_wcount_role(R1, R2, R3, R0, 1, 2, 3, 0));
    ans = checked_add_i128(ans, c4_wcount_role(R2, R3, R0, R1, 2, 3, 0, 1));
    ans = checked_add_i128(ans, c4_wcount_role(R3, R0, R1, R2, 3, 0, 1, 2));
    return ans;
}

// Fast unweighted C4 counter using v3 consolidate + Gap-Split + NRC + 32B ProdSegCount!
static inline __int128 c4_count_fast_v3(const std::array<std::vector<Iv>, 4>& R, ScratchArena& arena) {
    std::array<std::vector<IvClass>, 4> cls;
    for (int r = 0; r < 4; ++r) {
        if (R[r].empty()) return 0;
        consolidate_by_s_into(Span<const Iv>(R[r]), cls[r], arena, false);
        if (cls[r].empty()) return 0;
    }
    std::array<Span<const IvClass>, 4> sp = {cls[0], cls[1], cls[2], cls[3]};
    auto slices = gapsplit_slices_cls(sp);
    __int128 ans = 0;
    for (const auto& sl : slices) {
        ans = checked_add_i128(ans, c4_pure_island_v3(slice_view(sl, sp), arena, 0, nullptr, /*count_only=*/true).count);
    }
    return ans;
}

// Upper empirical quantile: smallest bottleneck d such that at most (q/100)*N are strictly < d,
// i.e. #{c4 with bottleneck >= d} >= floor((1 - q/100)*N) + 1 (clamped to [1, N]).
// Supports lo_init tightening (p50 <= p90 <= p99 <= min_r max_dur(R[r])), full 64-bit span [1, 4294967295].
static inline int64_t c4_bottleneck_quantile_exact(const std::array<std::vector<Iv>, 4>& R,
                                                   int q_pct, __int128 total_c4, int64_t max_d,
                                                   bool use_v3_fast = true, int64_t lo_init = 1) {
    if (total_c4 <= 0 || max_d <= 0) return 0;
    int64_t bound_hi = max_d;
    for (int r = 0; r < 4; ++r) {
        int64_t r_max = 0;
        for (const auto& x : R[r]) {
            int64_t diff = (int64_t)x.e - (int64_t)x.s;
            int64_t d = (diff <= 0) ? 0 : diff;
            if (d > r_max) r_max = d;
        }
        if (r_max < bound_hi) bound_hi = r_max;
    }
    if (bound_hi <= 0) return 0;

    __int128 target = ((__int128)(100 - q_pct) * total_c4) / 100 + 1;
    if (target < 1) target = 1;
    if (target > total_c4) target = total_c4;

    ScratchArena arena;
    auto shrink = [](const std::vector<Iv>& V, int64_t d, std::vector<Iv>& out) -> bool {
        out.clear();
        out.reserve(V.size());
        int64_t sh = d - 1;
        for (const auto& x : V) {
            int64_t ne = (int64_t)x.e - sh;
            if (ne > (int64_t)x.s) {
                out.push_back({x.s, (int32_t)ne, x.id, 1});
            }
        }
        return !out.empty();
    };
    int64_t lo = std::max<int64_t>(1, std::min(lo_init, bound_hi));
    int64_t hi = bound_hi;
    std::array<std::vector<Iv>, 4> S;
    while (lo < hi) {
        int64_t mid = lo + (hi - lo + 1) / 2;
        bool ok_all = true;
        for (int r = 0; r < 4; ++r) {
            if (!shrink(R[r], mid, S[r])) { ok_all = false; break; }
        }
        __int128 cnt = 0;
        if (ok_all) {
            cnt = use_v3_fast ? c4_count_fast_v3(S, arena)
                              : c4_wcount_exact(S[0], S[1], S[2], S[3]);
        }
        if (cnt >= target) lo = mid; else hi = mid - 1;
    }
    return lo;
}

static inline __int128 k4_helly_exact(const std::array<std::vector<Iv>, 4>& Rs) {
    if (Rs[0].empty() || Rs[1].empty() || Rs[2].empty() || Rs[3].empty()) return 0;
    struct Ev { int32_t t; int sub, rel; };
    std::vector<Ev> evs;
    evs.reserve(2 * (Rs[0].size() + Rs[1].size() + Rs[2].size() + Rs[3].size()));
    for (int r = 0; r < 4; ++r) {
        for (const auto& x : Rs[r]) {
            if (x.e <= x.s) continue;
            evs.push_back({x.s, 10 + r, r});
            evs.push_back({x.e, 0, r});
        }
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t < b.t : a.sub < b.sub;
    });
    __int128 act[4] = {0, 0, 0, 0}, ans = 0;
    for (const auto& ev : evs) {
        if (ev.sub == 0) act[ev.rel]--;
        else {
            __int128 p = 1;
            for (int k = 0; k < 4; ++k) if (k != ev.rel) p = checked_mul_i128(p, act[k]);
            ans = checked_add_i128(ans, p);
            act[ev.rel]++;
        }
    }
    return ans;
}

// Argmax Witness Traceback (Consolidation + Gap-Split + Witness-Preserving NRC + __int128-safe WitSeg)
struct WitNode {
    TropVal128 c, b, d, cb, cd, cbd;
    int ic = -1, ib = -1, id = -1;
    int cb_c = -1, cb_b = -1, cd_c = -1, cd_d = -1;
    int cbd_c = -1, cbd_b = -1, cbd_d = -1;
};

struct WitSeg {
    int sz = 1;
    std::vector<WitNode> tr;
    explicit WitSeg(int n) {
        sz = 1;
        while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, WitNode{});
    }
    inline void pull(int u) {
        const auto& L = tr[u << 1];
        const auto& R = tr[u << 1 | 1];
        auto& P = tr[u];
        auto better = [](const TropVal128& a, const TropVal128& b) { return a.ok && (!b.ok || a.val > b.val); };
        if (L.c.ok && (!R.c.ok || L.c.val >= R.c.val)) { P.c = L.c; P.ic = L.ic; } else { P.c = R.c; P.ic = R.ic; }
        if (L.b.ok && (!R.b.ok || L.b.val >= R.b.val)) { P.b = L.b; P.ib = L.ib; } else { P.b = R.b; P.ib = R.ib; }
        if (L.d.ok && (!R.d.ok || L.d.val >= R.d.val)) { P.d = L.d; P.id = L.id; } else { P.d = R.d; P.id = R.id; }
        P.cb = L.cb; P.cb_c = L.cb_c; P.cb_b = L.cb_b;
        if (better(R.cb, P.cb)) { P.cb = R.cb; P.cb_c = R.cb_c; P.cb_b = R.cb_b; }
        TropVal128 vcb = tv128_add(L.c, R.b);
        if (better(vcb, P.cb)) { P.cb = vcb; P.cb_c = L.ic; P.cb_b = R.ib; }
        P.cd = L.cd; P.cd_c = L.cd_c; P.cd_d = L.cd_d;
        if (better(R.cd, P.cd)) { P.cd = R.cd; P.cd_c = R.cd_c; P.cd_d = R.cd_d; }
        TropVal128 vcd = tv128_add(L.c, R.d);
        if (better(vcd, P.cd)) { P.cd = vcd; P.cd_c = L.ic; P.cd_d = R.id; }
        P.cbd = L.cbd; P.cbd_c = L.cbd_c; P.cbd_b = L.cbd_b; P.cbd_d = L.cbd_d;
        if (better(R.cbd, P.cbd)) { P.cbd = R.cbd; P.cbd_c = R.cbd_c; P.cbd_b = R.cbd_b; P.cbd_d = R.cbd_d; }
        TropVal128 v1 = tv128_add(L.cb, R.d);
        if (better(v1, P.cbd)) { P.cbd = v1; P.cbd_c = L.cb_c; P.cbd_b = L.cb_b; P.cbd_d = R.id; }
        TropVal128 v2 = tv128_add(L.cd, R.b);
        if (better(v2, P.cbd)) { P.cbd = v2; P.cbd_c = L.cd_c; P.cbd_b = R.ib; P.cbd_d = L.cd_d; }
        TropVal128 v3 = tv128_add3(L.c, R.b, R.d);
        if (better(v3, P.cbd)) { P.cbd = v3; P.cbd_c = L.ic; P.cbd_b = R.ib; P.cbd_d = R.id; }
    }
    inline void set_leaf(int pos, int k, TropVal128 tv, int orig) {
        int u = pos + sz;
        if (k == 0) {
            if (tv.ok && (!tr[u].c.ok || tv.val > tr[u].c.val)) { tr[u].c = tv; tr[u].ic = orig; }
        } else if (k == 1) {
            tr[u].b = tv; tr[u].ib = orig;
        } else {
            tr[u].d = tv; tr[u].id = orig;
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

struct WitRep {
    int32_t s = 0, e = 0;
    int64_t w = 0;
    int32_t orig_idx = -1;
};

static inline bool wit_nrc_half(Span<const WitRep> in_a, Span<const WitRep> in_b,
                                Span<const WitRep> nb1, Span<const WitRep> nb2,
                                std::vector<WitRep>& out_a, std::vector<WitRep>& out_b,
                                ScratchArena& arena) {
    out_a.clear(); out_b.clear();
    if (in_a.empty() || in_b.empty() || nb1.empty() || nb2.empty()) return false;

    auto& nb_s = arena.i32_a;
    auto& nb_e = arena.i32_b;
    nb_s.clear(); nb_e.clear();
    nb_s.reserve(nb1.size() + nb2.size());
    nb_e.reserve(nb1.size() + nb2.size());
    int32_t min_s1 = nb1[0].s, max_e1 = nb1[0].e;
    int32_t min_s2 = nb2[0].s, max_e2 = nb2[0].e;
    size_t i1 = 0, i2 = 0;
    while (i1 < nb1.size() || i2 < nb2.size()) {
        int32_t v = 0;
        if (i2 >= nb2.size() || (i1 < nb1.size() && nb1[i1].s <= nb2[i2].s)) {
            v = nb1[i1].s;
            if (nb1[i1].e > max_e1) max_e1 = nb1[i1].e;
            nb_e.push_back(nb1[i1].e);
            i1++;
        } else {
            v = nb2[i2].s;
            if (nb2[i2].e > max_e2) max_e2 = nb2[i2].e;
            nb_e.push_back(nb2[i2].e);
            i2++;
        }
        if (nb_s.empty() || nb_s.back() != v) nb_s.push_back(v);
    }
    radix_sort_i32(nb_e, arena.i32_c);
    nb_e.erase(std::unique(nb_e.begin(), nb_e.end()), nb_e.end());
    const size_t n_e = nb_e.size();
    if (nb_s.empty() || n_e == 0) return false;

    auto run_one = [&](Span<const WitRep> src, std::vector<WitRep>& dst) {
        dst.clear();
        struct WKey { uint64_t rk; size_t idx; };
        std::vector<WKey> keys;
        keys.reserve(src.size());
        size_t p_e = 0;
        for (size_t i = 0; i < src.size(); ++i) {
            const auto& x = src[i];
            if (x.s >= max_e1 || x.e <= min_s1 || x.s >= max_e2 || x.e <= min_s2) continue;
            while (p_e < n_e && nb_e[p_e] <= x.s) p_e++;
            if (p_e >= n_e) break;
            uint32_t re = (uint32_t)(std::lower_bound(nb_s.begin(), nb_s.end(), x.e) - nb_s.begin());
            if (re == 0) continue;
            keys.push_back({(((uint64_t)re) << 32) | (uint64_t)p_e, i});
        }
        if (keys.empty()) return;
        std::sort(keys.begin(), keys.end(), [](const WKey& a, const WKey& b) {
            return a.rk != b.rk ? a.rk < b.rk : a.idx < b.idx;
        });
        dst.reserve(keys.size());
        uint64_t prev_rk = ~0ULL;
        for (const auto& wk : keys) {
            const auto& x = src[wk.idx];
            if (wk.rk == prev_rk) {
                if (x.w > dst.back().w) { dst.back().w = x.w; dst.back().orig_idx = x.orig_idx; }
            } else {
                prev_rk = wk.rk;
                dst.push_back(x);
            }
        }
        std::sort(dst.begin(), dst.end(), [](const WitRep& a, const WitRep& b) {
            return a.s != b.s ? a.s < b.s : a.e < b.e;
        });
    };
    run_one(in_a, out_a);
    run_one(in_b, out_b);
    return !out_a.empty() && !out_b.empty();
}

static inline Witness extract_trop_witness(int grp_id, const std::array<std::vector<Iv>, 4>& Rs) {
    Witness best;
    if (Rs[0].empty() || Rs[1].empty() || Rs[2].empty() || Rs[3].empty()) return best;

    // 1. Consolidate identical [s, e) keeping argmax original index + build parallel IvClass for Gap-Split
    std::array<std::vector<WitRep>, 4> reps;
    std::array<std::vector<IvClass>, 4> gs_cls;
    for (int r = 0; r < 4; ++r) {
        const auto& src = Rs[r];
        auto& v = reps[r];
        v.reserve(src.size());
        for (int i = 0; i < (int)src.size(); ++i) {
            if (src[i].e > src[i].s) v.push_back({src[i].s, src[i].e, src[i].w, i});
        }
        if (v.empty()) return best;
        std::sort(v.begin(), v.end(), [](const WitRep& a, const WitRep& b) {
            if (a.s != b.s) return a.s < b.s;
            if (a.e != b.e) return a.e < b.e;
            if (a.w != b.w) return a.w > b.w;
            return a.orig_idx < b.orig_idx;
        });
        size_t k = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            if (k == 0 || v[k - 1].s != v[i].s || v[k - 1].e != v[i].e) v[k++] = v[i];
        }
        v.resize(k);
        gs_cls[r].resize(k);
        for (size_t i = 0; i < k; ++i) gs_cls[r][i] = IvClass{v[i].s, v[i].e, 1, v[i].w};
    }

    std::array<Span<const IvClass>, 4> gs_spans = {gs_cls[0], gs_cls[1], gs_cls[2], gs_cls[3]};
    auto slices = gapsplit_slices_cls(gs_spans);
    if (slices.empty()) return best;

    ScratchArena arena;
    TropVal128 best128{false, 0};
    const int roles[4][4] = {{0, 1, 2, 3}, {1, 2, 3, 0}, {2, 3, 0, 1}, {3, 0, 1, 2}};

    for (const auto& sl : slices) {
        std::array<std::vector<WitRep>, 4> cur, nxt;
        std::array<Span<const WitRep>, 4> sp;
        for (int r = 0; r < 4; ++r) {
            sp[r] = Span<const WitRep>(reps[r].data() + sl.l[r], sl.r[r] - sl.l[r]);
        }
        if (sl.n_distinct >= 16) {
            if (!wit_nrc_half(sp[0], sp[2], sp[1], sp[3], cur[0], cur[2], arena)) continue;
            if (!wit_nrc_half(sp[1], sp[3], cur[0], cur[2], cur[1], cur[3], arena)) continue;
            size_t prev_sz = (size_t)sl.n_distinct;
            size_t cur_sz = cur[0].size() + cur[1].size() + cur[2].size() + cur[3].size();
            for (int rnd = 1; rnd < 3 && cur_sz * 100 <= prev_sz * 90 && cur_sz >= 32; ++rnd) {
                prev_sz = cur_sz;
                if (!wit_nrc_half(cur[0], cur[2], cur[1], cur[3], nxt[0], nxt[2], arena)) { cur_sz = 0; break; }
                if (!wit_nrc_half(cur[1], cur[3], nxt[0], nxt[2], nxt[1], nxt[3], arena)) { cur_sz = 0; break; }
                for (int r = 0; r < 4; ++r) cur[r].swap(nxt[r]);
                cur_sz = cur[0].size() + cur[1].size() + cur[2].size() + cur[3].size();
            }
            if (cur_sz == 0) continue;
            for (int r = 0; r < 4; ++r) sp[r] = Span<const WitRep>(cur[r]);
        }

        for (int p = 0; p < 4; ++p) {
            int rA = roles[p][0], rB = roles[p][1], rC = roles[p][2], rD = roles[p][3];
            const auto &A = sp[rA], &B = sp[rB], &C = sp[rC], &D = sp[rD];
            if (A.empty() || B.empty() || C.empty() || D.empty()) continue;

            struct Key { int32_t val; uint8_t kind; int idx; };
            std::vector<Key> keys;
            keys.reserve(B.size() + D.size() + C.size());
            for (int i = 0; i < (int)B.size(); ++i) keys.push_back({B[i].e, 0, i});
            for (int i = 0; i < (int)D.size(); ++i) keys.push_back({D[i].e, 1, i});
            for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].s, 2, i});
            std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
                if (x.val != y.val) return x.val < y.val;
                return ((x.kind == 2) ? 1 : 0) < ((y.kind == 2) ? 1 : 0);
            });
            std::vector<int> posB(B.size()), posD(D.size()), posC(C.size());
            int n_leaves = 0;
            for (size_t k = 0; k < keys.size(); ++k) {
                if (keys[k].kind == 0) posB[keys[k].idx] = n_leaves++;
                else if (keys[k].kind == 1) posD[keys[k].idx] = n_leaves++;
                else {
                    if (k > 0 && keys[k - 1].kind == 2 && keys[k - 1].val == keys[k].val)
                        posC[keys[k].idx] = n_leaves - 1;
                    else
                        posC[keys[k].idx] = n_leaves++;
                }
            }
            struct Ev { int32_t t; int sub, kind, pos, orig; int64_t w; };
            std::vector<Ev> evs;
            evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
            for (int i = 0; i < (int)C.size(); ++i) evs.push_back({C[i].e, rC > rA ? 8 : 2, 0, posC[i], C[i].orig_idx, C[i].w});
            for (int i = 0; i < (int)B.size(); ++i) {
                evs.push_back({B[i].e, rB > rA ? 8 : 2, 1, posB[i], B[i].orig_idx, B[i].w});
                evs.push_back({B[i].s, 10, 2, posB[i], -1, 0});
            }
            for (int i = 0; i < (int)D.size(); ++i) {
                evs.push_back({D[i].e, rD > rA ? 8 : 2, 3, posD[i], D[i].orig_idx, D[i].w});
                evs.push_back({D[i].s, 10, 4, posD[i], -1, 0});
            }
            for (int i = 0; i < (int)A.size(); ++i) evs.push_back({A[i].e, 5, 5, 0, A[i].orig_idx, A[i].w});
            std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
                return x.t != y.t ? x.t > y.t : x.sub > y.sub;
            });

            WitSeg st(n_leaves);
            for (const auto& ev : evs) {
                if (ev.kind == 0) st.set_leaf(ev.pos, 0, tv128_of(ev.w), ev.orig);
                else if (ev.kind == 1) st.set_leaf(ev.pos, 1, tv128_of(ev.w), ev.orig);
                else if (ev.kind == 2) st.set_leaf(ev.pos, 1, TropVal128{false, 0}, -1);
                else if (ev.kind == 3) st.set_leaf(ev.pos, 2, tv128_of(ev.w), ev.orig);
                else if (ev.kind == 4) st.set_leaf(ev.pos, 2, TropVal128{false, 0}, -1);
                else {
                    const auto& rt = st.tr[1];
                    TropVal128 cand = tv128_add(tv128_of(ev.w), rt.cbd);
                    if (cand.ok && (!best128.ok || cand.val > best128.val)) {
                        best128 = cand;
                        best.val = tv_to_i64(cand);
                        best.grp = grp_id;
                        best.x[rA] = Rs[rA][ev.orig];
                        best.x[rB] = Rs[rB][rt.cbd_b];
                        best.x[rC] = Rs[rC][rt.cbd_c];
                        best.x[rD] = Rs[rD][rt.cbd_d];
                        int32_t mxs = std::max({best.x[0].s, best.x[1].s, best.x[2].s, best.x[3].s});
                        int32_t mne = std::min({best.x[0].e, best.x[1].e, best.x[2].e, best.x[3].e});
                        best.is_non_helly = !(mxs < mne);
                    }
                }
            }
        }
    }
    return best;
}

// ============================================================================
// Exact Counting-Ring Multi-Pattern Solvers (12 Patterns; Additive-Inverse Ring):
//   NOTE: These 12 exact counting-ring solvers use additive inverses (-w / -mult)
//   over Z. For arbitrary subtraction-free commutative semirings including
//   Tropical (max, +), see the 4 Subtraction-Free Tropical Solvers below!
//   Diamond (K4-e), W4 (K2,2,1), K23, K23+e, K5-P3, K33, (K2+K2) vee K2,
//   + Open #1 (K33-e), Open #2 (m=9), Open #3 (m=10),
//   + Open #4 ((P3+K1) vee bar{K2}) & Open #5 ((P3+K1) vee K2) in O(N log N)
// ============================================================================
struct StaticRangeSumSeg {
    int sz = 1;
    std::vector<__int128> tr;
    explicit StaticRangeSumSeg(int n) {
        sz = 1; while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, 0);
    }
    inline void add(int pos, __int128 val) {
        int u = pos + sz;
        tr[u] = checked_add_i128(tr[u], val);
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = checked_add_i128(tr[u << 1], tr[u << 1 | 1]);
    }
    inline __int128 query(int l, int r) const {
        if (l >= r) return 0;
        __int128 res = 0;
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) res = checked_add_i128(res, tr[l++]);
            if (r & 1) res = checked_add_i128(res, tr[--r]);
        }
        return res;
    }
};

static inline std::vector<__int128> active_at_points_cls_sum(const std::vector<int32_t>& pts,
                                                             const std::vector<IvClass>& B,
                                                             bool cmp_s_leq, bool cmp_e_geq) {
    std::vector<__int128> out(pts.size(), 0);
    if (pts.empty() || B.empty()) return out;
    struct Ev { int32_t t; int sub; size_t idx; };
    std::vector<Ev> evs;
    evs.reserve(2 * B.size() + pts.size());
    int sub_ins = cmp_s_leq ? 2 : 8;
    int sub_era = cmp_e_geq ? 9 : 1;
    for (size_t i = 0; i < B.size(); ++i) {
        evs.push_back({B[i].s, sub_ins, i});
        evs.push_back({B[i].e, sub_era, ~i});
    }
    for (size_t i = 0; i < pts.size(); ++i) evs.push_back({pts[i], 5, i});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t < b.t : a.sub < b.sub;
    });
    __int128 act = 0;
    for (const auto& ev : evs) {
        if (ev.sub == sub_ins) act = checked_add_i128(act, (__int128)B[ev.idx].mult);
        else if (ev.sub == sub_era) act = checked_sub_i128(act, (__int128)B[~ev.idx].mult);
        else out[ev.idx] = act;
    }
    return out;
}

static inline std::vector<__int128> active_at_points_cls_wsum(const std::vector<int32_t>& pts,
                                                              const std::vector<IvClass>& B,
                                                              const std::vector<__int128>& bw,
                                                              bool cmp_s_leq, bool cmp_e_geq) {
    std::vector<__int128> out(pts.size(), 0);
    if (pts.empty() || B.empty()) return out;
    struct Ev { int32_t t; int sub; size_t idx; };
    std::vector<Ev> evs;
    evs.reserve(2 * B.size() + pts.size());
    int sub_ins = cmp_s_leq ? 2 : 8;
    int sub_era = cmp_e_geq ? 9 : 1;
    for (size_t i = 0; i < B.size(); ++i) {
        evs.push_back({B[i].s, sub_ins, i});
        evs.push_back({B[i].e, sub_era, ~i});
    }
    for (size_t i = 0; i < pts.size(); ++i) evs.push_back({pts[i], 5, i});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t < b.t : a.sub < b.sub;
    });
    __int128 act = 0;
    for (const auto& ev : evs) {
        if (ev.sub == sub_ins) act = checked_add_i128(act, bw[ev.idx]);
        else if (ev.sub == sub_era) act = checked_sub_i128(act, bw[~ev.idx]);
        else out[ev.idx] = act;
    }
    return out;
}

static inline __int128 helly_pivot_cls_sum(const std::vector<IvClass>& P, int rP,
                                           const std::vector<const std::vector<IvClass>*>& Rs,
                                           const std::vector<int>& rRs) {
    if (P.empty()) return 0;
    std::vector<int32_t> pts(P.size());
    std::vector<__int128> prod(P.size());
    for (size_t i = 0; i < P.size(); ++i) { pts[i] = P[i].e; prod[i] = P[i].mult; }
    for (size_t j = 0; j < Rs.size(); ++j) {
        auto act = active_at_points_cls_sum(pts, *Rs[j], false, rRs[j] > rP);
        for (size_t i = 0; i < P.size(); ++i) prod[i] = checked_mul_i128(prod[i], act[i]);
    }
    __int128 ans = 0;
    for (auto x : prod) ans = checked_add_i128(ans, x);
    return ans;
}

// Weighted C4 per-A role count (supports arbitrary weighted A and C classes, plus c_at_start for Regime B cliques!)
static inline std::vector<__int128> c4_weighted_role_per_a_cls_sum(
    const std::vector<IvClass>& A, const std::vector<__int128>& aw,
    const std::vector<IvClass>& B, const std::vector<IvClass>& D,
    const std::vector<IvClass>& C, const std::vector<__int128>& cw,
    int rA, int rB, int rD, int rC, bool c_at_start = false) {
    std::vector<__int128> out(A.size(), 0);
    if (A.empty() || B.empty() || D.empty() || C.empty()) return out;
    std::vector<int32_t> coords;
    coords.reserve(B.size() + D.size());
    for (const auto& x : B) coords.push_back(x.e);
    for (const auto& x : D) coords.push_back(x.e);
    std::sort(coords.begin(), coords.end());
    coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
    if (coords.empty()) return out;

    struct Ev { int32_t t; int sub, kind, pos; size_t orig; __int128 w; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
    for (size_t i = 0; i < C.size(); ++i) {
        int pos = (int)(std::upper_bound(coords.begin(), coords.end(), C[i].s) - coords.begin());
        if (pos < (int)coords.size()) {
            evs.push_back({c_at_start ? C[i].s : C[i].e, c_at_start ? 8 : (rC > rA ? 8 : 2), 0, pos, i, cw[i]});
        }
    }
    for (size_t i = 0; i < B.size(); ++i) {
        int p = (int)(std::lower_bound(coords.begin(), coords.end(), B[i].e) - coords.begin());
        evs.push_back({B[i].e, rB > rA ? 8 : 2, 1, p, i, B[i].mult});
        evs.push_back({B[i].s, 10, 2, p, i, B[i].mult});
    }
    for (size_t i = 0; i < D.size(); ++i) {
        int p = (int)(std::lower_bound(coords.begin(), coords.end(), D[i].e) - coords.begin());
        evs.push_back({D[i].e, rD > rA ? 8 : 2, 3, p, i, D[i].mult});
        evs.push_back({D[i].s, 10, 4, p, i, D[i].mult});
    }
    for (size_t i = 0; i < A.size(); ++i) evs.push_back({A[i].e, 5, 5, 0, i, aw[i]});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    C4CntSeg st((int)coords.size());
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.add(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.add(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.add(ev.pos, 1, checked_sub_i128(0, ev.w));
        else if (ev.kind == 3) st.add(ev.pos, 2, ev.w);
        else if (ev.kind == 4) st.add(ev.pos, 2, checked_sub_i128(0, ev.w));
        else out[ev.orig] = checked_add_i128(out[ev.orig], checked_mul_i128(ev.w, st.tr[1].cbd));
    }
    return out;
}

static inline __int128 c4_weighted_role_cls_sum(const std::vector<IvClass>& A, const std::vector<__int128>& aw,
                                                const std::vector<IvClass>& B, const std::vector<IvClass>& D,
                                                const std::vector<IvClass>& C, const std::vector<__int128>& cw,
                                                int rA, int rB, int rD, int rC, bool c_at_start = false) {
    auto v = c4_weighted_role_per_a_cls_sum(A, aw, B, D, C, cw, rA, rB, rD, rC, c_at_start);
    __int128 ans = 0;
    for (auto x : v) ans = checked_add_i128(ans, x);
    return ans;
}

static inline std::vector<__int128> cls_mults(const std::vector<IvClass>& V) {
    std::vector<__int128> w(V.size());
    for (size_t i = 0; i < V.size(); ++i) w[i] = V[i].mult;
    return w;
}

// 1. Diamond (K4 - e): edges (0,1),(1,2),(2,3),(3,0),(1,3) — Exact Counting-Ring
static inline __int128 diamond_counting_ring(const std::array<std::vector<Iv>, 4>& raw) {
    std::array<std::vector<IvClass>, 4> R;
    for (int k = 0; k < 4; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    auto m0 = cls_mults(R[0]), m2 = cls_mults(R[2]);
    __int128 ans = c4_weighted_role_cls_sum(R[0], m0, R[1], R[3], R[2], m2, 0, 1, 3, 2);
    ans = checked_add_i128(ans, c4_weighted_role_cls_sum(R[2], m2, R[1], R[3], R[0], m0, 2, 1, 3, 0));
    ans = checked_add_i128(ans, helly_pivot_cls_sum(R[1], 1, {&R[0], &R[2], &R[3]}, {0, 2, 3}));
    ans = checked_add_i128(ans, helly_pivot_cls_sum(R[3], 3, {&R[0], &R[1], &R[2]}, {0, 1, 2}));
    return ans;
}
static inline __int128 diamond_count_exact(const std::array<std::vector<Iv>, 4>& raw) {
    return diamond_counting_ring(raw);
}

// K_{1,3} hub (a=1 left, b=3 right) & Bridge (a=2 left, b=2 right)
struct K23Node { __int128 b[8] = {}, cb[8] = {}; K23Node() { b[0] = 1; } };
struct K23Seg {
    int sz = 1;
    std::vector<K23Node> tr;
    explicit K23Seg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, K23Node{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.b[0] = 1;
        P.b[1] = checked_add_i128(L.b[1], R.b[1]);
        P.b[2] = checked_add_i128(L.b[2], R.b[2]);
        P.b[4] = checked_add_i128(L.b[4], R.b[4]);
        P.b[3] = checked_mul_i128(P.b[1], P.b[2]);
        P.b[5] = checked_mul_i128(P.b[1], P.b[4]);
        P.b[6] = checked_mul_i128(P.b[2], P.b[4]);
        P.b[7] = checked_mul_i128(P.b[3], P.b[4]);
        for (int m = 0; m < 8; ++m) {
            __int128 v = R.cb[m];
            for (int sub = m;; sub = (sub - 1) & m) {
                v = checked_add_i128(v, checked_mul_i128(L.cb[sub], R.b[m ^ sub]));
                if (!sub) break;
            }
            P.cb[m] = v;
        }
    }
    inline void add(int pos, int k, __int128 delta) {
        int u = pos + sz;
        if (k == 0) tr[u].cb[0] = checked_add_i128(tr[u].cb[0], delta);
        else {
            tr[u].b[1 << (k - 1)] = checked_add_i128(tr[u].b[1 << (k - 1)], delta);
            tr[u].b[3] = checked_mul_i128(tr[u].b[1], tr[u].b[2]);
            tr[u].b[5] = checked_mul_i128(tr[u].b[1], tr[u].b[4]);
            tr[u].b[6] = checked_mul_i128(tr[u].b[2], tr[u].b[4]);
            tr[u].b[7] = checked_mul_i128(tr[u].b[3], tr[u].b[4]);
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

struct BrNode { __int128 q0=0,q1=0,h0=0,h1=0,q0_h0=0,q0_h1=0,q1_h0=0,q1_h1=0,q0_h01=0,q1_h01=0,q01_h0=0,q01_h1=0,all=0; };
struct BrSeg {
    int sz = 1;
    std::vector<BrNode> tr;
    explicit BrSeg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, BrNode{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        auto add2 = [](__int128 a, __int128 b) { return checked_add_i128(a, b); };
        auto mul2 = [](__int128 a, __int128 b) { return checked_mul_i128(a, b); };
        P.q0 = add2(L.q0, R.q0); P.q1 = add2(L.q1, R.q1); P.h0 = add2(L.h0, R.h0); P.h1 = add2(L.h1, R.h1);
        P.q0_h0 = add2(add2(L.q0_h0, R.q0_h0), mul2(L.q0, R.h0));
        P.q0_h1 = add2(add2(L.q0_h1, R.q0_h1), mul2(L.q0, R.h1));
        P.q1_h0 = add2(add2(L.q1_h0, R.q1_h0), mul2(L.q1, R.h0));
        P.q1_h1 = add2(add2(L.q1_h1, R.q1_h1), mul2(L.q1, R.h1));
        __int128 rh01 = mul2(R.h0, R.h1);
        __int128 lq01 = mul2(L.q0, L.q1);
        P.q0_h01 = add2(add2(add2(L.q0_h01, R.q0_h01), add2(mul2(L.q0_h0, R.h1), mul2(L.q0_h1, R.h0))), mul2(L.q0, rh01));
        P.q1_h01 = add2(add2(add2(L.q1_h01, R.q1_h01), add2(mul2(L.q1_h0, R.h1), mul2(L.q1_h1, R.h0))), mul2(L.q1, rh01));
        P.q01_h0 = add2(add2(add2(L.q01_h0, R.q01_h0), add2(mul2(L.q0, R.q1_h0), mul2(L.q1, R.q0_h0))), mul2(lq01, R.h0));
        P.q01_h1 = add2(add2(add2(L.q01_h1, R.q01_h1), add2(mul2(L.q0, R.q1_h1), mul2(L.q1, R.q0_h1))), mul2(lq01, R.h1));
        P.all = add2(add2(add2(L.all, R.all), add2(mul2(L.q01_h0, R.h1), mul2(L.q01_h1, R.h0))),
                     add2(add2(mul2(L.q0, R.q1_h01), mul2(L.q1, R.q0_h01)), mul2(lq01, rh01)));
    }
    inline void add(int pos, int k, __int128 delta) {
        int u = pos + sz;
        if (k == 0) tr[u].q0 = checked_add_i128(tr[u].q0, delta);
        else if (k == 1) tr[u].q1 = checked_add_i128(tr[u].q1, delta);
        else if (k == 2) tr[u].h0 = checked_add_i128(tr[u].h0, delta);
        else tr[u].h1 = checked_add_i128(tr[u].h1, delta);
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

static inline __int128 k13_role_cls_sum(const std::vector<IvClass>& A, const std::vector<IvClass>& B0,
                                        const std::vector<IvClass>& B1, const std::vector<IvClass>& B2,
                                        const std::vector<IvClass>& C,
                                        int rA, int rB0, int rB1, int rB2, int rC,
                                        const std::vector<__int128>* aw_opt = nullptr,
                                        const std::vector<__int128>* cw_opt = nullptr) {
    if (A.empty() || B0.empty() || B1.empty() || B2.empty() || C.empty()) return 0;
    std::vector<int32_t> coords;
    coords.reserve(C.size() + B0.size() + B1.size() + B2.size());
    for (const auto& x : C) coords.push_back(x.s);
    for (const auto& x : B0) coords.push_back(x.e);
    for (const auto& x : B1) coords.push_back(x.e);
    for (const auto& x : B2) coords.push_back(x.e);
    std::sort(coords.begin(), coords.end());
    coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
    auto id = [&](int32_t v) { return (int)(std::lower_bound(coords.begin(), coords.end(), v) - coords.begin()); };
    struct Ev { int32_t t; int sub, kind, pos; __int128 mult; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C.size() + 2 * (B0.size() + B1.size() + B2.size()));
    for (size_t i = 0; i < C.size(); ++i) {
        evs.push_back({C[i].e, rC > rA ? 8 : 2, 0, id(C[i].s), cw_opt ? (*cw_opt)[i] : (__int128)C[i].mult});
    }
    const std::vector<IvClass>* Bs[3] = {&B0, &B1, &B2};
    int rBs[3] = {rB0, rB1, rB2};
    for (int k = 0; k < 3; ++k) {
        for (const auto& x : *Bs[k]) {
            int p = id(x.e);
            evs.push_back({x.e, rBs[k] > rA ? 8 : 2, k + 1, p, x.mult});
            evs.push_back({x.s, 10, -(k + 1), p, x.mult});
        }
    }
    for (size_t i = 0; i < A.size(); ++i) {
        evs.push_back({A[i].e, 5, 99, 0, aw_opt ? (*aw_opt)[i] : (__int128)A[i].mult});
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t > b.t : a.sub > b.sub;
    });
    K23Seg st((int)coords.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = checked_add_i128(ans, checked_mul_i128(ev.mult, st.tr[1].cb[7]));
        else if (ev.kind >= 0) st.add(ev.pos, ev.kind, ev.mult);
        else st.add(ev.pos, -ev.kind, checked_sub_i128(0, ev.mult));
    }
    return ans;
}

static inline __int128 k23_br_cls_sum(const std::vector<IvClass>& P, const std::vector<IvClass>& H0,
                                      const std::vector<IvClass>& H1, const std::vector<IvClass>& Q0,
                                      const std::vector<IvClass>& Q1,
                                      int rP, int rH0, int rH1, int rQ0, int rQ1) {
    if (P.empty() || H0.empty() || H1.empty() || Q0.empty() || Q1.empty()) return 0;
    std::vector<int32_t> coords;
    coords.reserve(Q0.size() + Q1.size() + H0.size() + H1.size());
    for (const auto& x : Q0) coords.push_back(x.s);
    for (const auto& x : Q1) coords.push_back(x.s);
    for (const auto& x : H0) coords.push_back(x.e);
    for (const auto& x : H1) coords.push_back(x.e);
    std::sort(coords.begin(), coords.end());
    coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
    auto id = [&](int32_t v) { return (int)(std::lower_bound(coords.begin(), coords.end(), v) - coords.begin()); };
    struct Ev { int32_t t; int sub, kind, pos; int64_t mult; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + Q0.size() + Q1.size() + 2 * (H0.size() + H1.size()));
    for (const auto& x : Q0) evs.push_back({x.e, rQ0 > rP ? 8 : 2, 0, id(x.s), x.mult});
    for (const auto& x : Q1) evs.push_back({x.e, rQ1 > rP ? 8 : 2, 1, id(x.s), x.mult});
    for (const auto& x : H0) {
        int p = id(x.e);
        evs.push_back({x.e, rH0 > rP ? 8 : 2, 2, p, x.mult});
        evs.push_back({x.s, 10, -2, p, x.mult});
    }
    for (const auto& x : H1) {
        int p = id(x.e);
        evs.push_back({x.e, rH1 > rP ? 8 : 2, 3, p, x.mult});
        evs.push_back({x.s, 10, -3, p, x.mult});
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, x.mult});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t > b.t : a.sub > b.sub;
    });
    BrSeg st((int)coords.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = checked_add_i128(ans, checked_mul_i128((__int128)ev.mult, st.tr[1].all));
        else if (ev.kind >= 0) st.add(ev.pos, ev.kind, (__int128)ev.mult);
        else st.add(ev.pos, -ev.kind, -(__int128)ev.mult);
    }
    return ans;
}

// 2. K23 — Exact Counting-Ring
static inline __int128 k23_counting_ring(const std::array<std::vector<Iv>, 5>& raw) {
    std::array<std::vector<IvClass>, 5> R;
    for (int k = 0; k < 5; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    __int128 ans = k13_role_cls_sum(R[0], R[2], R[3], R[4], R[1], 0, 2, 3, 4, 1);
    ans = checked_add_i128(ans, k13_role_cls_sum(R[1], R[2], R[3], R[4], R[0], 1, 2, 3, 4, 0));
    ans = checked_add_i128(ans, k23_br_cls_sum(R[2], R[0], R[1], R[3], R[4], 2, 0, 1, 3, 4));
    ans = checked_add_i128(ans, k23_br_cls_sum(R[3], R[0], R[1], R[2], R[4], 3, 0, 1, 2, 4));
    ans = checked_add_i128(ans, k23_br_cls_sum(R[4], R[0], R[1], R[2], R[3], 4, 0, 1, 2, 3));
    return ans;
}
static inline __int128 k23_count_exact(const std::array<std::vector<Iv>, 5>& raw) {
    return k23_counting_ring(raw);
}

// 3. Wheel W4 = K_{2,2,1}: C4 (0,1,2,3) + Apex (4) connected to all 4 — Exact Counting-Ring
static inline __int128 w4_counting_ring(const std::array<std::vector<Iv>, 5>& raw) {
    std::array<std::vector<IvClass>, 5> R;
    for (int k = 0; k < 5; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    __int128 ans = k13_role_cls_sum(R[0], R[1], R[3], R[4], R[2], 0, 1, 3, 4, 2);
    ans = checked_add_i128(ans, k13_role_cls_sum(R[1], R[2], R[0], R[4], R[3], 1, 2, 0, 4, 3));
    ans = checked_add_i128(ans, k13_role_cls_sum(R[2], R[3], R[1], R[4], R[0], 2, 3, 1, 4, 0));
    ans = checked_add_i128(ans, k13_role_cls_sum(R[3], R[0], R[2], R[4], R[1], 3, 0, 2, 4, 1));
    ans = checked_add_i128(ans, helly_pivot_cls_sum(R[4], 4, {&R[0], &R[1], &R[2], &R[3]}, {0, 1, 2, 3}));
    return ans;
}
static inline __int128 w4_count_exact(const std::array<std::vector<Iv>, 5>& raw) {
    return w4_counting_ring(raw);
}

// 4 & 5. K_{2,3}+e (has_u0u1=false) and K_5-P_3 (has_u0u1=true): U={0,1}, V={2,3,4} with edge (2,3) — Exact Counting-Ring
static inline __int128 clique_cograph5_counting_ring(const std::array<std::vector<Iv>, 5>& raw, bool has_u0u1) {
    std::array<std::vector<IvClass>, 5> R;
    for (int k = 0; k < 5; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    const auto &U0 = R[0], &U1 = R[1], &A = R[2], &B = R[3], &C = R[4];
    __int128 ans = 0;
    if (has_u0u1) {
        ans = checked_add_i128(ans, helly_pivot_cls_sum(U0, 0, {&U1, &A, &B, &C}, {1, 2, 3, 4}));
        ans = checked_add_i128(ans, helly_pivot_cls_sum(U1, 1, {&U0, &A, &B, &C}, {0, 2, 3, 4}));
    } else {
        ans = checked_add_i128(ans, k13_role_cls_sum(U0, A, B, C, U1, 0, 2, 3, 4, 1));
        ans = checked_add_i128(ans, k13_role_cls_sum(U1, A, B, C, U0, 1, 2, 3, 4, 0));
    }
    auto mC = cls_mults(C);
    {
        std::vector<int32_t> ea(A.size()); for (size_t i = 0; i < A.size(); ++i) ea[i] = A[i].e;
        auto actB = active_at_points_cls_sum(ea, B, false, true);
        std::vector<__int128> aw(A.size());
        for (size_t i = 0; i < A.size(); ++i) aw[i] = checked_mul_i128((__int128)A[i].mult, actB[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(A, aw, U0, U1, C, mC, 2, 0, 1, 4, false));
    }
    {
        std::vector<int32_t> eb(B.size()); for (size_t i = 0; i < B.size(); ++i) eb[i] = B[i].e;
        auto actA = active_at_points_cls_sum(eb, A, false, false);
        std::vector<__int128> bw(B.size());
        for (size_t i = 0; i < B.size(); ++i) bw[i] = checked_mul_i128((__int128)B[i].mult, actA[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(B, bw, U0, U1, C, mC, 3, 0, 1, 4, false));
    }
    ans = checked_add_i128(ans, helly_pivot_cls_sum(C, 4, {&U0, &U1, &A, &B}, {0, 1, 2, 3}));
    {
        std::vector<int32_t> sa(A.size()); for (size_t i = 0; i < A.size(); ++i) sa[i] = A[i].s;
        auto bc = active_at_points_cls_sum(sa, B, true, false);
        std::vector<__int128> wa(A.size());
        for (size_t i = 0; i < A.size(); ++i) wa[i] = checked_mul_i128((__int128)A[i].mult, bc[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(C, mC, U0, U1, A, wa, 4, 0, 1, 2, true));
    }
    {
        std::vector<int32_t> sb(B.size()); for (size_t i = 0; i < B.size(); ++i) sb[i] = B[i].s;
        auto ac = active_at_points_cls_sum(sb, A, false, false);
        std::vector<__int128> wb(B.size());
        for (size_t i = 0; i < B.size(); ++i) wb[i] = checked_mul_i128((__int128)B[i].mult, ac[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(C, mC, U0, U1, B, wb, 4, 0, 1, 3, true));
    }
    return ans;
}
static inline __int128 clique_cograph5_count_exact(const std::array<std::vector<Iv>, 5>& raw, bool has_u0u1) {
    return clique_cograph5_counting_ring(raw, has_u0u1);
}

// 6. K33 (26-irreducible / 31-bitmask monoid)
struct K33Node { __int128 u[4] = {}, v[8] = {}, uv[4][8] = {}; K33Node() { u[0] = 1; v[0] = 1; } };
struct K33Seg {
    int sz = 1;
    std::vector<K33Node> tr;
    explicit K33Seg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, K33Node{}); }
    inline void pull(int idx) {
        const auto& L = tr[idx << 1]; const auto& R = tr[idx << 1 | 1]; auto& P = tr[idx];
        P.u[0] = 1;
        P.u[1] = checked_add_i128(L.u[1], R.u[1]);
        P.u[2] = checked_add_i128(L.u[2], R.u[2]);
        P.u[3] = checked_mul_i128(P.u[1], P.u[2]);
        P.v[0] = 1;
        P.v[1] = checked_add_i128(L.v[1], R.v[1]);
        P.v[2] = checked_add_i128(L.v[2], R.v[2]);
        P.v[4] = checked_add_i128(L.v[4], R.v[4]);
        P.v[3] = checked_mul_i128(P.v[1], P.v[2]);
        P.v[5] = checked_mul_i128(P.v[1], P.v[4]);
        P.v[6] = checked_mul_i128(P.v[2], P.v[4]);
        P.v[7] = checked_mul_i128(P.v[3], P.v[4]);
        for (int a = 1; a < 4; ++a) for (int b = 1; b < 8; ++b) {
            __int128 val = checked_mul_i128(L.u[a], R.v[b]);
            for (int bL = b; bL > 0; bL = (bL - 1) & b) {
                val = checked_add_i128(val, checked_mul_i128(L.uv[a][bL], R.v[b ^ bL]));
            }
            for (int aR = a; aR > 0; aR = (aR - 1) & a) {
                val = checked_add_i128(val, checked_mul_i128(L.u[a ^ aR], R.uv[aR][b]));
            }
            P.uv[a][b] = val;
        }
    }
    inline void add(int pos, int k, __int128 delta) {
        int idx = pos + sz;
        auto& nd = tr[idx];
        if (k < 2) {
            nd.u[1 << k] = checked_add_i128(nd.u[1 << k], delta);
            nd.u[3] = checked_mul_i128(nd.u[1], nd.u[2]);
        } else {
            nd.v[1 << (k - 2)] = checked_add_i128(nd.v[1 << (k - 2)], delta);
            nd.v[3] = checked_mul_i128(nd.v[1], nd.v[2]);
            nd.v[5] = checked_mul_i128(nd.v[1], nd.v[4]);
            nd.v[6] = checked_mul_i128(nd.v[2], nd.v[4]);
            nd.v[7] = checked_mul_i128(nd.v[3], nd.v[4]);
        }
        for (idx >>= 1; idx >= 1; idx >>= 1) pull(idx);
    }
};

static inline __int128 k33_role_cls(const std::vector<IvClass>& A, const std::vector<IvClass>& C0, const std::vector<IvClass>& C1,
                                    const std::vector<IvClass>& B0, const std::vector<IvClass>& B1, const std::vector<IvClass>& B2,
                                    int rA, int rC0, int rC1, int rB0, int rB1, int rB2) {
    if (A.empty() || C0.empty() || C1.empty() || B0.empty() || B1.empty() || B2.empty()) return 0;
    std::vector<int32_t> coords;
    coords.reserve(C0.size() + C1.size() + B0.size() + B1.size() + B2.size());
    for (const auto& x : C0) coords.push_back(x.s);
    for (const auto& x : C1) coords.push_back(x.s);
    for (const auto& x : B0) coords.push_back(x.e);
    for (const auto& x : B1) coords.push_back(x.e);
    for (const auto& x : B2) coords.push_back(x.e);
    std::sort(coords.begin(), coords.end());
    coords.erase(std::unique(coords.begin(), coords.end()), coords.end());
    auto id = [&](int32_t v) { return (int)(std::lower_bound(coords.begin(), coords.end(), v) - coords.begin()); };
    struct Ev { int32_t t; int sub, kind, pos; int64_t mult; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C0.size() + C1.size() + 2 * (B0.size() + B1.size() + B2.size()));
    for (const auto& x : C0) evs.push_back({x.e, rC0 > rA ? 8 : 2, 0, id(x.s), x.mult});
    for (const auto& x : C1) evs.push_back({x.e, rC1 > rA ? 8 : 2, 1, id(x.s), x.mult});
    const std::vector<IvClass>* Bs[3] = {&B0, &B1, &B2};
    int rBs[3] = {rB0, rB1, rB2};
    for (int k = 0; k < 3; ++k) {
        for (const auto& x : *Bs[k]) {
            int p = id(x.e);
            evs.push_back({x.e, rBs[k] > rA ? 8 : 2, 2 + k, p, x.mult});
            evs.push_back({x.s, 10, -(2 + k), p, x.mult});
        }
    }
    for (const auto& x : A) evs.push_back({x.e, 5, 99, 0, x.mult});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) {
        return x.t != y.t ? x.t > y.t : x.sub > y.sub;
    });
    K33Seg st((int)coords.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = checked_add_i128(ans, checked_mul_i128((__int128)ev.mult, st.tr[1].uv[3][7]));
        else if (ev.kind >= 0) st.add(ev.pos, ev.kind, (__int128)ev.mult);
        else st.add(ev.pos, -ev.kind, -(__int128)ev.mult);
    }
    return ans;
}

// 6. K33 — Exact Counting-Ring
static inline __int128 k33_counting_ring(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<IvClass>, 6> R;
    for (int k = 0; k < 6; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    __int128 ans = k33_role_cls(R[0], R[1], R[2], R[3], R[4], R[5], 0, 1, 2, 3, 4, 5);
    ans = checked_add_i128(ans, k33_role_cls(R[1], R[0], R[2], R[3], R[4], R[5], 1, 0, 2, 3, 4, 5));
    ans = checked_add_i128(ans, k33_role_cls(R[2], R[0], R[1], R[3], R[4], R[5], 2, 0, 1, 3, 4, 5));
    ans = checked_add_i128(ans, k33_role_cls(R[3], R[4], R[5], R[0], R[1], R[2], 3, 4, 5, 0, 1, 2));
    ans = checked_add_i128(ans, k33_role_cls(R[4], R[3], R[5], R[0], R[1], R[2], 4, 3, 5, 0, 1, 2));
    ans = checked_add_i128(ans, k33_role_cls(R[5], R[3], R[4], R[0], R[1], R[2], 5, 3, 4, 0, 1, 2));
    return ans;
}
static inline __int128 k33_count_exact(const std::array<std::vector<Iv>, 6>& raw) {
    return k33_counting_ring(raw);
}

// 7. 6-vtx Cluster-Join (K2 + K2) vee K2: U={0,1} (edge (0,1)), V={2,3} (edge (2,3)) U {4,5} (edge (4,5)) — Exact Counting-Ring
static inline __int128 cluster6_counting_ring(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<IvClass>, 6> R;
    for (int k = 0; k < 6; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    const auto &U0 = R[0], &U1 = R[1], &A0 = R[2], &B0 = R[3], &A1 = R[4], &B1 = R[5];
    __int128 ans = checked_add_i128(
        helly_pivot_cls_sum(U0, 0, {&U1, &A0, &B0, &A1, &B1}, {1, 2, 3, 4, 5}),
        helly_pivot_cls_sum(U1, 1, {&U0, &A0, &B0, &A1, &B1}, {0, 2, 3, 4, 5}));

    auto piv = [&](const std::vector<IvClass>& P, int rP, const std::vector<IvClass>& Q, int rQ,
                   const std::vector<IvClass>& X, int rX, const std::vector<IvClass>& Y, int rY) {
        std::vector<int32_t> ep(P.size());
        for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
        auto actQ = active_at_points_cls_sum(ep, Q, false, rQ > rP);
        std::vector<__int128> pw(P.size());
        for (size_t i = 0; i < P.size(); ++i) pw[i] = checked_mul_i128((__int128)P[i].mult, actQ[i]);
        __int128 sub = helly_pivot_cls_sum(P, rP, {&U0, &U1, &Q, &X, &Y}, {0, 1, rQ, rX, rY});
        std::vector<int32_t> sx(X.size());
        for (size_t i = 0; i < X.size(); ++i) sx[i] = X[i].s;
        auto yc = active_at_points_cls_sum(sx, Y, true, false);
        std::vector<__int128> wx(X.size());
        for (size_t i = 0; i < X.size(); ++i) wx[i] = checked_mul_i128((__int128)X[i].mult, yc[i]);
        sub = checked_add_i128(sub, c4_weighted_role_cls_sum(P, pw, U0, U1, X, wx, rP, 0, 1, rX, true));

        std::vector<int32_t> sy(Y.size());
        for (size_t i = 0; i < Y.size(); ++i) sy[i] = Y[i].s;
        auto xc = active_at_points_cls_sum(sy, X, false, false);
        std::vector<__int128> wy(Y.size());
        for (size_t i = 0; i < Y.size(); ++i) wy[i] = checked_mul_i128((__int128)Y[i].mult, xc[i]);
        sub = checked_add_i128(sub, c4_weighted_role_cls_sum(P, pw, U0, U1, Y, wy, rP, 0, 1, rY, true));
        return sub;
    };
    ans = checked_add_i128(ans, piv(A0, 2, B0, 3, A1, 4, B1, 5));
    ans = checked_add_i128(ans, piv(B0, 3, A0, 2, A1, 4, B1, 5));
    ans = checked_add_i128(ans, piv(A1, 4, B1, 5, A0, 2, B0, 3));
    ans = checked_add_i128(ans, piv(B1, 5, A1, 4, A0, 2, B0, 3));
    return ans;
}
static inline __int128 cluster6_count_exact(const std::array<std::vector<Iv>, 6>& raw) {
    return cluster6_counting_ring(raw);
}

// 8-12. Newly Proven O(N log N) 6-Vertex Exact Counting-Ring Solvers (Open #1..#5)
struct K14SumNode { __int128 r[16] = {}, lr[16] = {}; K14SumNode() { r[0] = 1; } };
struct K14SumSeg {
    int sz = 1;
    std::vector<K14SumNode> tr;
    explicit K14SumSeg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, K14SumNode{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.r[0] = 1;
        P.r[1] = checked_add_i128(L.r[1], R.r[1]);
        P.r[2] = checked_add_i128(L.r[2], R.r[2]);
        P.r[4] = checked_add_i128(L.r[4], R.r[4]);
        P.r[8] = checked_add_i128(L.r[8], R.r[8]);
        for (int m = 1; m < 16; ++m) { int lb = m & -m; if (m != lb) P.r[m] = checked_mul_i128(P.r[lb], P.r[m ^ lb]); }
        for (int m = 0; m < 16; ++m) {
            __int128 v = R.lr[m];
            for (int sub = m;; sub = (sub - 1) & m) {
                v = checked_add_i128(v, checked_mul_i128(L.lr[sub], R.r[m ^ sub]));
                if (sub == 0) break;
            }
            P.lr[m] = v;
        }
    }
    inline void set_leaf(int pos, int k, __int128 val) {
        int u = pos + sz;
        if (k == 0) tr[u].lr[0] = val;
        else {
            tr[u].r[1 << (k - 1)] = val;
            for (int m = 1; m < 16; ++m) { int lb = m & -m; if (m != lb) tr[u].r[m] = checked_mul_i128(tr[u].r[lb], tr[u].r[m ^ lb]); }
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline __int128 total() const { return tr[1].lr[15]; }
};

struct Asym23SumNode { __int128 dp[4][8] = {}; Asym23SumNode() { dp[0][0] = 1; } };
struct Asym23SumSeg {
    int sz = 1;
    std::vector<Asym23SumNode> tr;
    explicit Asym23SumSeg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Asym23SumNode{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        for (int a = 0; a < 4; ++a) for (int b = 0; b < 8; ++b) P.dp[a][b] = 0;
        for (int aL = 0; aL < 4; ++aL) {
            int remA = 3 ^ aL;
            for (int aR = remA;; aR = (aR - 1) & remA) {
                int req = ((aR & 1) ? 7 : 0) | ((aR & 2) ? 6 : 0);
                for (int bL = 0; bL < 8; ++bL) {
                    if (bL & req) continue;
                    __int128 lv = L.dp[aL][bL];
                    if (lv == 0) continue;
                    int remB = 7 ^ bL;
                    for (int bR = remB;; bR = (bR - 1) & remB) {
                        P.dp[aL | aR][bL | bR] = checked_add_i128(P.dp[aL | aR][bL | bR], checked_mul_i128(lv, R.dp[aR][bR]));
                        if (bR == 0) break;
                    }
                }
                if (aR == 0) break;
            }
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, __int128 val) {
        int u = pos + sz;
        if (is_left) tr[u].dp[1 << bit_idx][0] = val;
        else tr[u].dp[0][1 << bit_idx] = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline __int128 total() const { return tr[1].dp[3][7]; }
};

struct Chain23SumNode { __int128 l0 = 0, l1 = 0, l01 = 0, m[8] = {}, l1m[8] = {}, l01m[8] = {}; Chain23SumNode() { m[0] = 1; } };
struct Chain23SumSeg {
    int sz = 1;
    std::vector<Chain23SumNode> tr;
    explicit Chain23SumSeg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Chain23SumNode{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.l0 = checked_add_i128(L.l0, R.l0);
        P.l1 = checked_add_i128(L.l1, R.l1);
        P.l01 = checked_add_i128(checked_add_i128(L.l01, R.l01), checked_mul_i128(L.l0, R.l1));
        P.m[0] = 1;
        P.m[1] = checked_add_i128(L.m[1], R.m[1]);
        P.m[2] = checked_add_i128(L.m[2], R.m[2]);
        P.m[4] = checked_add_i128(L.m[4], R.m[4]);
        P.m[3] = checked_mul_i128(P.m[1], P.m[2]);
        P.m[5] = checked_mul_i128(P.m[1], P.m[4]);
        P.m[6] = checked_mul_i128(P.m[2], P.m[4]);
        P.m[7] = checked_mul_i128(P.m[3], P.m[4]);
        P.l1m[0] = P.l1; P.l01m[0] = P.l01;
        for (int mask = 1; mask < 8; ++mask) {
            __int128 v1 = R.l1m[mask];
            __int128 v01 = checked_add_i128(R.l01m[mask], checked_mul_i128(L.l0, R.l1m[mask]));
            for (int sub = mask;; sub = (sub - 1) & mask) {
                __int128 rm = R.m[mask ^ sub];
                v1 = checked_add_i128(v1, checked_mul_i128((sub == 0) ? L.l1 : L.l1m[sub], rm));
                v01 = checked_add_i128(v01, checked_mul_i128((sub == 0) ? L.l01 : L.l01m[sub], rm));
                if (sub == 0) break;
            }
            P.l1m[mask] = v1; P.l01m[mask] = v01;
        }
    }
    inline void set_leaf(int pos, int kind, __int128 val) {
        int u = pos + sz;
        if (kind == 0) tr[u].l0 = val;
        else if (kind == 1) { tr[u].l1 = val; tr[u].l1m[0] = val; }
        else {
            tr[u].m[1 << (kind - 2)] = val;
            tr[u].m[3] = checked_mul_i128(tr[u].m[1], tr[u].m[2]);
            tr[u].m[5] = checked_mul_i128(tr[u].m[1], tr[u].m[4]);
            tr[u].m[6] = checked_mul_i128(tr[u].m[2], tr[u].m[4]);
            tr[u].m[7] = checked_mul_i128(tr[u].m[3], tr[u].m[4]);
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline __int128 total() const { return tr[1].l01m[7]; }
};

struct Chain5SumNode { __int128 dp[5][5] = {}; };
struct Chain5SumSeg {
    int sz = 1;
    std::vector<Chain5SumNode> tr;
    explicit Chain5SumSeg(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Chain5SumNode{}); }
    static inline Chain5SumNode merge(const Chain5SumNode& L, const Chain5SumNode& R) {
        Chain5SumNode P;
        for (int i = 0; i < 5; ++i) for (int j = i; j < 5; ++j) {
            __int128 v = checked_add_i128(L.dp[i][j], R.dp[i][j]);
            for (int k = i; k < j; ++k) v = checked_add_i128(v, checked_mul_i128(L.dp[i][k], R.dp[k + 1][j]));
            P.dp[i][j] = v;
        }
        return P;
    }
    inline void set_leaf(int pos, int k, __int128 val) {
        int u = pos + sz;
        tr[u].dp[k][k] = val;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = merge(tr[u << 1], tr[u << 1 | 1]);
    }
    inline Chain5SumNode query(int l, int r) const {
        Chain5SumNode Lres{}, Rres{};
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) Lres = merge(Lres, tr[l++]);
            if (r & 1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

static inline __int128 k14_role_cls_sum(const std::vector<IvClass>& P, const std::vector<IvClass>& L,
                                        const std::vector<const std::vector<IvClass>*>& R,
                                        int rP, int rL, const std::vector<int>& rR) {
    if (P.empty() || L.empty() || R[0]->empty() || R[1]->empty() || R[2]->empty() || R[3]->empty()) return 0;
    struct Key { int32_t val; uint8_t kind; size_t idx; };
    std::vector<Key> keys;
    keys.reserve(L.size() + R[0]->size() + R[1]->size() + R[2]->size() + R[3]->size());
    for (int j = 0; j < 4; ++j) for (size_t i = 0; i < R[j]->size(); ++i) keys.push_back({(*R[j])[i].e, (uint8_t)(j + 1), i});
    for (size_t i = 0; i < L.size(); ++i) keys.push_back({L[i].s, 0, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 0) ? 1 : 0) < ((y.kind == 0) ? 1 : 0);
    });
    std::vector<int> posL(L.size());
    std::array<std::vector<int>, 4> posR;
    for (int j = 0; j < 4; ++j) posR[j].resize(R[j]->size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posL[keys[p].idx] = p; else posR[keys[p].kind - 1][keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; int64_t mult; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + L.size() + 2 * keys.size());
    for (size_t i = 0; i < L.size(); ++i) evs.push_back({L[i].e, rL > rP ? 8 : 2, 0, posL[i], L[i].mult});
    for (int j = 0; j < 4; ++j) for (size_t i = 0; i < R[j]->size(); ++i) {
        evs.push_back({(*R[j])[i].e, rR[j] > rP ? 8 : 2, j + 1, posR[j][i], (*R[j])[i].mult});
        evs.push_back({(*R[j])[i].s, 10, -(j + 1), posR[j][i], 0});
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, x.mult});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    K14SumSeg st((int)keys.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = checked_add_i128(ans, checked_mul_i128((__int128)ev.mult, st.total()));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.mult);
        else st.set_leaf(ev.pos, -ev.kind, 0);
    }
    return ans;
}

static inline __int128 asym23_role_cls_sum(const std::vector<IvClass>& P, const std::vector<IvClass>& L0,
                                           const std::vector<IvClass>& L1, const std::vector<IvClass>& R0,
                                           const std::vector<IvClass>& R1, const std::vector<IvClass>& R2,
                                           int rP, int rL0, int rL1, int rR0, int rR1, int rR2) {
    if (P.empty() || L0.empty() || L1.empty() || R0.empty() || R1.empty() || R2.empty()) return 0;
    struct Key { int32_t val; uint8_t kind; size_t idx; };
    std::vector<Key> keys;
    keys.reserve(R0.size() + R1.size() + R2.size() + L0.size() + L1.size());
    for (size_t i = 0; i < R0.size(); ++i) keys.push_back({R0[i].e, 0, i});
    for (size_t i = 0; i < R1.size(); ++i) keys.push_back({R1[i].e, 1, i});
    for (size_t i = 0; i < R2.size(); ++i) keys.push_back({R2[i].e, 2, i});
    for (size_t i = 0; i < L0.size(); ++i) keys.push_back({L0[i].s, 3, i});
    for (size_t i = 0; i < L1.size(); ++i) keys.push_back({L1[i].s, 4, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind >= 3) ? 1 : 0) < ((y.kind >= 3) ? 1 : 0);
    });
    std::vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posL0(L0.size()), posL1(L1.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posR0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posR1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posR2[keys[p].idx] = p;
        else if (keys[p].kind == 3) posL0[keys[p].idx] = p;
        else posL1[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; int64_t mult; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + L0.size() + L1.size() + 2 * (R0.size() + R1.size() + R2.size()));
    for (size_t i = 0; i < L0.size(); ++i) evs.push_back({L0[i].e, rL0 > rP ? 8 : 2, 10, posL0[i], L0[i].mult});
    for (size_t i = 0; i < L1.size(); ++i) evs.push_back({L1[i].e, rL1 > rP ? 8 : 2, 11, posL1[i], L1[i].mult});
    const std::vector<IvClass>* Rs[3] = {&R0, &R1, &R2};
    int rRs[3] = {rR0, rR1, rR2};
    const std::vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k = 0; k < 3; ++k) for (size_t i = 0; i < Rs[k]->size(); ++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k] > rP ? 8 : 2, 1 + k, (*pRs[k])[i], (*Rs[k])[i].mult});
        evs.push_back({(*Rs[k])[i].s, 10, -(1 + k), (*pRs[k])[i], 0});
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, x.mult});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    Asym23SumSeg st((int)keys.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = checked_add_i128(ans, checked_mul_i128((__int128)ev.mult, st.total()));
        else if (ev.kind == 10) st.set_leaf(ev.pos, 1, 0, ev.mult);
        else if (ev.kind == 11) st.set_leaf(ev.pos, 1, 1, ev.mult);
        else if (ev.kind > 0) st.set_leaf(ev.pos, 0, ev.kind - 1, ev.mult);
        else st.set_leaf(ev.pos, 0, (-ev.kind) - 1, 0);
    }
    return ans;
}

static inline __int128 chain23_role_cls_sum(const std::vector<IvClass>& P, const std::vector<IvClass>& B,
                                            const std::vector<IvClass>& A, const std::vector<IvClass>& R0,
                                            const std::vector<IvClass>& R1, const std::vector<IvClass>& R2,
                                            int rP, int rB, int /*rA*/, int rR0, int rR1, int rR2) {
    if (P.empty() || B.empty() || A.empty() || R0.empty() || R1.empty() || R2.empty()) return 0;
    struct Key { int32_t val; uint8_t kind; size_t idx; };
    std::vector<Key> keys;
    keys.reserve(R0.size() + R1.size() + R2.size() + B.size() + A.size());
    for (size_t i = 0; i < R0.size(); ++i) keys.push_back({R0[i].e, 0, i});
    for (size_t i = 0; i < R1.size(); ++i) keys.push_back({R1[i].e, 1, i});
    for (size_t i = 0; i < R2.size(); ++i) keys.push_back({R2[i].e, 2, i});
    for (size_t i = 0; i < B.size(); ++i) keys.push_back({B[i].e, 3, i});
    for (size_t i = 0; i < A.size(); ++i) keys.push_back({A[i].s, 4, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        int rx = (x.kind < 3) ? 0 : (x.kind == 3 ? 1 : 2);
        int ry = (y.kind < 3) ? 0 : (y.kind == 3 ? 1 : 2);
        return rx < ry;
    });
    std::vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posB(B.size()), posA(A.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posR0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posR1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posR2[keys[p].idx] = p;
        else if (keys[p].kind == 3) posB[keys[p].idx] = p;
        else posA[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; int64_t mult; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + B.size() + A.size() + 2 * (R0.size() + R1.size() + R2.size()));
    for (size_t i = 0; i < B.size(); ++i) evs.push_back({B[i].e, rB > rP ? 8 : 2, 0, posB[i], B[i].mult});
    for (size_t i = 0; i < A.size(); ++i) evs.push_back({A[i].s, 8, 1, posA[i], A[i].mult});
    const std::vector<IvClass>* Rs[3] = {&R0, &R1, &R2};
    int rRs[3] = {rR0, rR1, rR2};
    const std::vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k = 0; k < 3; ++k) for (size_t i = 0; i < Rs[k]->size(); ++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k] > rP ? 8 : 2, 2 + k, (*pRs[k])[i], (*Rs[k])[i].mult});
        evs.push_back({(*Rs[k])[i].s, 10, -(2 + k), (*pRs[k])[i], 0});
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, x.mult});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    Chain23SumSeg st((int)keys.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = checked_add_i128(ans, checked_mul_i128((__int128)ev.mult, st.total()));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.mult);
        else st.set_leaf(ev.pos, -ev.kind, 0);
    }
    return ans;
}

static inline __int128 z3b2_cls_sum(const std::vector<IvClass>& Z, const std::vector<IvClass>& U1,
                                    const std::vector<IvClass>& U2, const std::vector<IvClass>& C,
                                    const std::vector<IvClass>& B, const std::vector<IvClass>& A) {
    if (Z.empty() || U1.empty() || U2.empty() || C.empty() || B.empty() || A.empty()) return 0;
    __int128 ans = 0;
    {
        struct BAKey { int32_t val; uint8_t kind; size_t idx; };
        std::vector<BAKey> bak;
        bak.reserve(B.size() + A.size());
        for (size_t i = 0; i < B.size(); ++i) bak.push_back({B[i].e, 0, i});
        for (size_t i = 0; i < A.size(); ++i) bak.push_back({A[i].s, 1, i});
        std::sort(bak.begin(), bak.end(), [](const BAKey& x, const BAKey& y) {
            return x.val != y.val ? x.val < y.val : x.kind < y.kind;
        });
        C4CntSeg baseg((int)bak.size());
        for (int p = 0; p < (int)bak.size(); ++p) {
            if (bak[p].kind == 0) baseg.add(p, 0, B[bak[p].idx].mult);
            else baseg.add(p, 1, A[bak[p].idx].mult);
        }
        std::vector<__int128> wc(C.size(), 0);
        for (size_t i = 0; i < C.size(); ++i) {
            int l = (int)(std::upper_bound(bak.begin(), bak.end(), C[i].s,
                                            [](int32_t v, const BAKey& k) { return v < k.val; }) - bak.begin());
            int r = (int)(std::lower_bound(bak.begin(), bak.end(), C[i].e,
                                            [](const BAKey& k, int32_t v) { return k.val < v; }) - bak.begin());
            if (l < r) wc[i] = checked_mul_i128((__int128)C[i].mult, baseg.query(l, r).cb);
        }
        struct NegKey { int64_t val; uint8_t kind; size_t idx; };
        std::vector<NegKey> keys;
        keys.reserve(Z.size() + U1.size() + U2.size());
        for (size_t i = 0; i < Z.size(); ++i) keys.push_back({-(int64_t)Z[i].e, 0, i});
        for (size_t i = 0; i < U1.size(); ++i) keys.push_back({-(int64_t)U1[i].s, 1, i});
        for (size_t i = 0; i < U2.size(); ++i) keys.push_back({-(int64_t)U2[i].s, 2, i});
        std::sort(keys.begin(), keys.end(), [](const NegKey& x, const NegKey& y) {
            if (x.val != y.val) return x.val < y.val;
            return (x.kind == 0 ? 1 : 0) < (y.kind == 0 ? 1 : 0);
        });
        std::vector<int> posU1(U1.size()), posU2(U2.size());
        C4CntSeg st2((int)keys.size());
        for (int p = 0; p < (int)keys.size(); ++p) {
            if (keys[p].kind == 0) st2.add(p, 0, Z[keys[p].idx].mult);
            else if (keys[p].kind == 1) posU1[keys[p].idx] = p;
            else posU2[keys[p].idx] = p;
        }
        struct Ev { int32_t t; int sub, kind; size_t idx; };
        std::vector<Ev> evs;
        evs.reserve(U1.size() + U2.size() + C.size());
        for (size_t i = 0; i < U1.size(); ++i) evs.push_back({U1[i].e, 8, 0, i});
        for (size_t i = 0; i < U2.size(); ++i) evs.push_back({U2[i].e, 8, 1, i});
        for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, 5, 2, i});
        std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
        for (const auto& ev : evs) {
            if (ev.kind == 0) st2.add(posU1[ev.idx], 1, U1[ev.idx].mult);
            else if (ev.kind == 1) st2.add(posU2[ev.idx], 2, U2[ev.idx].mult);
            else {
                int l = (int)(std::lower_bound(keys.begin(), keys.end(), -(int64_t)C[ev.idx].s,
                                                [](const NegKey& k, int64_t v) { return k.val < v; }) - keys.begin());
                if (l < (int)keys.size()) ans = checked_add_i128(ans, checked_mul_i128(wc[ev.idx], st2.query(l, (int)keys.size()).cbd));
            }
        }
    }

    auto run_u_role = [&](const std::vector<IvClass>& Uq, const std::vector<IvClass>& Uo, bool q_before_o_on_tie) {
        struct Key { int32_t val; uint8_t kind; size_t idx; };
        std::vector<Key> keys;
        keys.reserve(B.size() + Z.size() + C.size() + A.size() + Uo.size());
        for (size_t i = 0; i < B.size(); ++i) keys.push_back({B[i].e, 0, i});
        for (size_t i = 0; i < Z.size(); ++i) keys.push_back({Z[i].e, 1, i});
        for (size_t i = 0; i < C.size(); ++i) keys.push_back({C[i].s, 2, i});
        for (size_t i = 0; i < A.size(); ++i) keys.push_back({A[i].s, 3, i});
        for (size_t i = 0; i < Uo.size(); ++i) keys.push_back({Uo[i].s, 4, i});
        std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
            return x.val != y.val ? x.val < y.val : x.kind < y.kind;
        });
        std::vector<int> posC(C.size()), posUo(Uo.size());
        Chain5SumSeg st((int)keys.size());
        for (int p = 0; p < (int)keys.size(); ++p) {
            if (keys[p].kind == 0) st.set_leaf(p, 3, B[keys[p].idx].mult);
            else if (keys[p].kind == 1) st.set_leaf(p, 1, Z[keys[p].idx].mult);
            else if (keys[p].kind == 2) posC[keys[p].idx] = p;
            else if (keys[p].kind == 3) st.set_leaf(p, 4, A[keys[p].idx].mult);
            else posUo[keys[p].idx] = p;
        }
        struct Ev { int32_t t; int sub, kind; size_t idx; };
        std::vector<Ev> evs;
        evs.reserve(Uo.size() + Uq.size() + C.size());
        if (q_before_o_on_tie) {
            for (size_t i = 0; i < Uo.size(); ++i) evs.push_back({Uo[i].e, 8, 0, i});
            for (size_t i = 0; i < Uq.size(); ++i) evs.push_back({Uq[i].e, 6, 2, i});
            for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, 2, 1, i});
        } else {
            for (size_t i = 0; i < Uo.size(); ++i) evs.push_back({Uo[i].e, 6, 0, i});
            for (size_t i = 0; i < Uq.size(); ++i) evs.push_back({Uq[i].e, 8, 2, i});
            for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, 2, 1, i});
        }
        std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
        for (const auto& ev : evs) {
            if (ev.kind == 0) st.set_leaf(posUo[ev.idx], 0, Uo[ev.idx].mult);
            else if (ev.kind == 1) st.set_leaf(posC[ev.idx], 2, C[ev.idx].mult);
            else {
                int32_t s1 = Uq[ev.idx].s, e1 = Uq[ev.idx].e;
                int r_hi = (int)(std::lower_bound(keys.begin(), keys.end(), e1,
                                                   [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                int l_ge = (int)(std::lower_bound(keys.begin(), keys.end(), std::pair<int32_t, uint8_t>{s1, 4},
                                                   [](const Key& k, const std::pair<int32_t, uint8_t>& v) {
                    return k.val != v.first ? k.val < v.first : k.kind < v.second;
                }) - keys.begin());
                __int128 sub = 0;
                if (l_ge < r_hi) sub = checked_add_i128(sub, st.query(l_ge, r_hi).dp[0][4]);
                int l_lt = (int)(std::lower_bound(keys.begin(), keys.end(), s1,
                                                   [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                int l_gt = (int)(std::upper_bound(keys.begin(), keys.end(), s1,
                                                   [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                if (0 < l_lt && l_gt < r_hi) {
                    sub = checked_add_i128(sub, checked_mul_i128(st.query(0, l_lt).dp[0][0], st.query(l_gt, r_hi).dp[1][4]));
                }
                ans = checked_add_i128(ans, checked_mul_i128((__int128)Uq[ev.idx].mult, sub));
            }
        }
    };
    run_u_role(U1, U2, true);
    run_u_role(U2, U1, false);
    return ans;
}

static inline __int128 ordered_pair_active_cls_sum(const std::vector<IvClass>& P, const std::vector<__int128>& pw, int rP,
                                                   const std::vector<IvClass>& X, const std::vector<__int128>& xw, int rX,
                                                   const std::vector<IvClass>& Y, const std::vector<__int128>& yw, int rY) {
    if (P.empty() || X.empty() || Y.empty()) return 0;
    struct Key { int32_t e; int r; uint8_t kind; size_t idx; };
    std::vector<Key> keys;
    keys.reserve(X.size() + Y.size());
    for (size_t i = 0; i < X.size(); ++i) keys.push_back({X[i].e, rX, 0, i});
    for (size_t i = 0; i < Y.size(); ++i) keys.push_back({Y[i].e, rY, 1, i});
    std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        return a.e != b.e ? a.e < b.e : a.r < b.r;
    });
    std::vector<int> posX(X.size()), posY(Y.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posX[keys[p].idx] = p; else posY[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; __int128 w; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + 2 * (X.size() + Y.size()));
    for (size_t i = 0; i < X.size(); ++i) {
        evs.push_back({X[i].e, rX > rP ? 8 : 2, 0, posX[i], xw[i]});
        evs.push_back({X[i].s, 10, 2, posX[i], xw[i]});
    }
    for (size_t i = 0; i < Y.size(); ++i) {
        evs.push_back({Y[i].e, rY > rP ? 8 : 2, 1, posY[i], yw[i]});
        evs.push_back({Y[i].s, 10, 3, posY[i], yw[i]});
    }
    for (size_t i = 0; i < P.size(); ++i) evs.push_back({P[i].e, 5, 4, 0, pw[i]});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.t != b.t ? a.t > b.t : a.sub > b.sub; });
    C4CntSeg st((int)keys.size());
    __int128 ans = 0;
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.add(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.add(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.add(ev.pos, 0, checked_sub_i128(0, ev.w));
        else if (ev.kind == 3) st.add(ev.pos, 1, checked_sub_i128(0, ev.w));
        else ans = checked_add_i128(ans, checked_mul_i128(ev.w, st.tr[1].cb));
    }
    return ans;
}

// Open #4 (has_u1u2=false): (P3+K1) vee bar{K2}; Open #5 (has_u1u2=true): (P3+K1) vee K2 — Exact Counting-Ring
// Roles in raw[0..5]: 0=Z, 1=U1, 2=U2, 3=A, 4=B, 5=C (P3=(A,C,B))
static inline __int128 p3_k1_join_counting_ring(const std::array<std::vector<Iv>, 6>& raw, bool has_u1u2) {
    std::array<std::vector<IvClass>, 6> R;
    for (int k = 0; k < 6; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    const auto &Z = R[0], &U1 = R[1], &U2 = R[2], &A = R[3], &B = R[4], &C = R[5];
    const int rZ = 0, rU1 = 1, rU2 = 2, rC = 3, rA = 4, rB = 5;
    auto mZ = cls_mults(Z);
    __int128 ans = 0;

    if (has_u1u2) {
        ans = checked_add_i128(ans, helly_pivot_cls_sum(U1, rU1, {&Z, &U2, &A, &B, &C}, {rZ, rU2, rA, rB, rC}));
        ans = checked_add_i128(ans, helly_pivot_cls_sum(U2, rU2, {&Z, &U1, &A, &B, &C}, {rZ, rU1, rA, rB, rC}));
    } else {
        ans = checked_add_i128(ans, k14_role_cls_sum(U1, U2, {&Z, &A, &B, &C}, rU1, rU2, {rZ, rA, rB, rC}));
        ans = checked_add_i128(ans, k14_role_cls_sum(U2, U1, {&Z, &A, &B, &C}, rU2, rU1, {rZ, rA, rB, rC}));
    }
    {
        std::vector<int32_t> ec(C.size()); for (size_t i = 0; i < C.size(); ++i) ec[i] = C[i].e;
        auto aA = active_at_points_cls_sum(ec, A, false, rA > rC);
        auto aB = active_at_points_cls_sum(ec, B, false, rB > rC);
        std::vector<__int128> cw(C.size());
        for (size_t i = 0; i < C.size(); ++i) cw[i] = checked_mul_i128(checked_mul_i128((__int128)C[i].mult, aA[i]), aB[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(C, cw, U1, U2, Z, mZ, rC, rU1, rU2, rZ, false));
    }
    ans = checked_add_i128(ans, asym23_role_cls_sum(A, B, Z, C, U1, U2, rA, rB, rZ, rC, rU1, rU2));
    ans = checked_add_i128(ans, asym23_role_cls_sum(B, A, Z, C, U1, U2, rB, rA, rZ, rC, rU1, rU2));

    ans = checked_add_i128(ans, helly_pivot_cls_sum(Z, rZ, {&U1, &U2, &A, &B, &C}, {rU1, rU2, rA, rB, rC}));
    {
        std::vector<int32_t> sc(C.size()); for (size_t i = 0; i < C.size(); ++i) sc[i] = C[i].s;
        auto aA = active_at_points_cls_sum(sc, A, false, false);
        auto aB = active_at_points_cls_sum(sc, B, false, false);
        std::vector<__int128> wc(C.size());
        for (size_t i = 0; i < C.size(); ++i) wc[i] = checked_mul_i128(checked_mul_i128((__int128)C[i].mult, aA[i]), aB[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(Z, mZ, U1, U2, C, wc, rZ, rU1, rU2, rC, true));
    }
    {
        std::vector<int32_t> sa(A.size()); for (size_t i = 0; i < A.size(); ++i) sa[i] = A[i].s;
        auto aC = active_at_points_cls_sum(sa, C, true, false);
        auto aB = active_at_points_cls_sum(sa, B, false, false);
        std::vector<__int128> wa(A.size());
        for (size_t i = 0; i < A.size(); ++i) wa[i] = checked_mul_i128(checked_mul_i128((__int128)A[i].mult, aC[i]), aB[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(Z, mZ, U1, U2, A, wa, rZ, rU1, rU2, rA, true));
    }
    {
        std::vector<int32_t> sb(B.size()); for (size_t i = 0; i < B.size(); ++i) sb[i] = B[i].s;
        auto aC = active_at_points_cls_sum(sb, C, true, false);
        auto aA = active_at_points_cls_sum(sb, A, true, false);
        std::vector<__int128> wb(B.size());
        for (size_t i = 0; i < B.size(); ++i) wb[i] = checked_mul_i128(checked_mul_i128((__int128)B[i].mult, aC[i]), aA[i]);
        ans = checked_add_i128(ans, c4_weighted_role_cls_sum(Z, mZ, U1, U2, B, wb, rZ, rU1, rU2, rB, true));
    }
    ans = checked_add_i128(ans, chain23_role_cls_sum(Z, B, A, C, U1, U2, rZ, rB, rA, rC, rU1, rU2));
    ans = checked_add_i128(ans, chain23_role_cls_sum(Z, A, B, C, U1, U2, rZ, rA, rB, rC, rU1, rU2));
    ans = checked_add_i128(ans, z3b2_cls_sum(Z, U1, U2, C, B, A));
    ans = checked_add_i128(ans, z3b2_cls_sum(Z, U1, U2, C, A, B));
    return ans;
}
static inline __int128 p3_k1_join_count_exact(const std::array<std::vector<Iv>, 6>& raw, bool has_u1u2) {
    return p3_k1_join_counting_ring(raw, has_u1u2);
}

// Open #1 (F,F): K33-e (m=8); Open #2 (T,F): m=9; Open #3 (T,T): m=10 — Exact Counting-Ring
// Roles in raw[0..5]: 0=U, 1=A1, 2=A2, 3=B1, 4=B2, 5=V
static inline __int128 k33_minus_e_family_counting_ring(const std::array<std::vector<Iv>, 6>& raw,
                                                          bool chord_a, bool chord_b) {
    std::array<std::vector<IvClass>, 6> R;
    for (int k = 0; k < 6; ++k) { if (raw[k].empty()) return 0; R[k] = consolidate_by_s(raw[k]); }
    const auto &U = R[0], &A1 = R[1], &A2 = R[2], &B1 = R[3], &B2 = R[4], &V = R[5];
    const int rU = 0, rA1 = 1, rA2 = 2, rB1 = 3, rB2 = 4, rV = 5;
    std::array<std::vector<__int128>, 6> M;
    for (int k = 0; k < 6; ++k) M[k] = cls_mults(R[k]);
    __int128 ans = 0;

    auto mid_pivot = [&](const std::vector<IvClass>& P, int rP, const std::vector<IvClass>& P2, int rP2,
                         const std::vector<IvClass>& End, int rEnd,
                         const std::vector<IvClass>& Q1, int rQ1, const std::vector<IvClass>& Q2, int rQ2,
                         const std::vector<IvClass>& Far, const std::vector<__int128>& mFar, int rFar, bool has_chord) {
        if (has_chord) {
            std::vector<int32_t> ep(P.size()); for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
            auto aEnd = active_at_points_cls_sum(ep, End, false, rEnd > rP);
            auto aP2  = active_at_points_cls_sum(ep, P2, false, rP2 > rP);
            std::vector<__int128> pw(P.size());
            for (size_t i = 0; i < P.size(); ++i) pw[i] = checked_mul_i128(checked_mul_i128((__int128)P[i].mult, aEnd[i]), aP2[i]);
            return c4_weighted_role_cls_sum(P, pw, Q1, Q2, Far, mFar, rP, rQ1, rQ2, rFar, false);
        }
        return asym23_role_cls_sum(P, P2, Far, End, Q1, Q2, rP, rP2, rFar, rEnd, rQ1, rQ2);
    };
    ans = checked_add_i128(ans, mid_pivot(A1, rA1, A2, rA2, U, rU, B1, rB1, B2, rB2, V, M[5], rV, chord_a));
    ans = checked_add_i128(ans, mid_pivot(A2, rA2, A1, rA1, U, rU, B1, rB1, B2, rB2, V, M[5], rV, chord_a));
    ans = checked_add_i128(ans, mid_pivot(B1, rB1, B2, rB2, V, rV, A1, rA1, A2, rA2, U, M[0], rU, chord_b));
    ans = checked_add_i128(ans, mid_pivot(B2, rB2, B1, rB1, V, rV, A1, rA1, A2, rA2, U, M[0], rU, chord_b));

    auto end_pivot = [&](const std::vector<IvClass>& End, const std::vector<__int128>& mEnd, int rEnd,
                         const std::vector<IvClass>& X1, const std::vector<__int128>& mX1, int rX1,
                         const std::vector<IvClass>& X2, const std::vector<__int128>& mX2, int rX2,
                         const std::vector<IvClass>& Y1, int rY1, const std::vector<IvClass>& Y2, int rY2,
                         const std::vector<IvClass>& Far, const std::vector<__int128>& mFar, int rFar, bool chord_y) {
        __int128 sub = helly_pivot_cls_sum(End, rEnd, {&X1, &X2, &Y1, &Y2, &Far}, {rX1, rX2, rY1, rY2, rFar});
        {
            std::vector<int32_t> sy1(Y1.size()); for (size_t i = 0; i < Y1.size(); ++i) sy1[i] = Y1[i].s;
            auto aY2 = active_at_points_cls_sum(sy1, Y2, rY2 < rY1, false);
            auto aF  = active_at_points_cls_sum(sy1, Far, rFar < rY1, false);
            std::vector<__int128> wy1(Y1.size());
            for (size_t i = 0; i < Y1.size(); ++i) wy1[i] = checked_mul_i128(checked_mul_i128((__int128)Y1[i].mult, aY2[i]), aF[i]);
            sub = checked_add_i128(sub, c4_weighted_role_cls_sum(End, mEnd, X1, X2, Y1, wy1, rEnd, rX1, rX2, rY1, true));
        }
        {
            std::vector<int32_t> sy2(Y2.size()); for (size_t i = 0; i < Y2.size(); ++i) sy2[i] = Y2[i].s;
            auto aY1 = active_at_points_cls_sum(sy2, Y1, rY1 < rY2, false);
            auto aF  = active_at_points_cls_sum(sy2, Far, rFar < rY2, false);
            std::vector<__int128> wy2(Y2.size());
            for (size_t i = 0; i < Y2.size(); ++i) wy2[i] = checked_mul_i128(checked_mul_i128((__int128)Y2[i].mult, aY1[i]), aF[i]);
            sub = checked_add_i128(sub, c4_weighted_role_cls_sum(End, mEnd, X1, X2, Y2, wy2, rEnd, rX1, rX2, rY2, true));
        }
        if (!chord_y) {
            sub = checked_add_i128(sub, chain23_role_cls_sum(End, Y1, Y2, Far, X1, X2, rEnd, rY1, rY2, rFar, rX1, rX2));
            sub = checked_add_i128(sub, chain23_role_cls_sum(End, Y2, Y1, Far, X1, X2, rEnd, rY2, rY1, rFar, rX1, rX2));
            sub = checked_add_i128(sub, z3b2_cls_sum(End, X1, X2, Far, Y1, Y2));
            sub = checked_add_i128(sub, z3b2_cls_sum(End, X1, X2, Far, Y2, Y1));
        }
        {
            std::vector<int32_t> sf(Far.size()); for (size_t i = 0; i < Far.size(); ++i) sf[i] = Far[i].s;
            auto aY1 = active_at_points_cls_sum(sf, Y1, rY1 < rFar, false);
            auto aY2 = active_at_points_cls_sum(sf, Y2, rY2 < rFar, false);
            std::vector<__int128> wf(Far.size());
            for (size_t i = 0; i < Far.size(); ++i) wf[i] = checked_mul_i128(checked_mul_i128((__int128)Far[i].mult, aY1[i]), aY2[i]);
            sub = checked_add_i128(sub, c4_weighted_role_cls_sum(End, mEnd, X1, X2, Far, wf, rEnd, rX1, rX2, rFar, true));
        }
        {
            auto wX1 = c4_weighted_role_per_a_cls_sum(X1, mX1, Y1, Y2, Far, mFar, rX1, rY1, rY2, rFar, true);
            sub = checked_add_i128(sub, ordered_pair_active_cls_sum(End, mEnd, rEnd, X1, wX1, rX1, X2, mX2, rX2));
            auto wX2 = c4_weighted_role_per_a_cls_sum(X2, mX2, Y1, Y2, Far, mFar, rX2, rY1, rY2, rFar, true);
            sub = checked_add_i128(sub, ordered_pair_active_cls_sum(End, mEnd, rEnd, X2, wX2, rX2, X1, mX1, rX1));
        }
        return sub;
    };
    ans = checked_add_i128(ans, end_pivot(U, M[0], rU, A1, M[1], rA1, A2, M[2], rA2, B1, rB1, B2, rB2, V, M[5], rV, chord_b));
    ans = checked_add_i128(ans, end_pivot(V, M[5], rV, B1, M[3], rB1, B2, M[4], rB2, A1, rA1, A2, rA2, U, M[0], rU, chord_a));
    return ans;
}
static inline __int128 k33_minus_e_family_count_exact(const std::array<std::vector<Iv>, 6>& raw,
                                                      bool chord_a, bool chord_b) {
    return k33_minus_e_family_counting_ring(raw, chord_a, chord_b);
}

// ============================================================================
// Subtraction-Free Arbitrary Commutative Semiring / Tropical (max, +) Solvers
// Zero additive inverses; Unique-Leaf segment trees + __int128 overflow-safe!
// Representative 4 patterns: Diamond (K4-e), K23, Open #1 (K33-e), Open #4
// ============================================================================
namespace sf_sr {

struct Trop128SR {
    using Val = TropVal128;
    static inline Val zero() { return TropVal128{false, 0}; }
    static inline Val one() { return TropVal128{true, 0}; }
    static inline Val from_w(int64_t w) { return TropVal128{true, (__int128)w}; }
    static inline Val add(const Val& a, const Val& b) { return tv128_max(a, b); }
    static inline Val mul(const Val& a, const Val& b) { return tv128_add(a, b); }
    static inline bool is_zero(const Val& a) { return !a.ok; }
};

static inline std::vector<Iv> consolidate_for_trop_iv(const std::vector<Iv>& raw) {
    auto cls = consolidate_by_s(raw);
    std::vector<Iv> out;
    out.reserve(cls.size());
    for (size_t i = 0; i < cls.size(); ++i) {
        out.push_back(Iv{cls[i].s, cls[i].e, (int32_t)i, cls[i].max_w});
    }
    return out;
}

template <typename SR>
static inline std::vector<typename SR::Val> raw_w_sr(const std::vector<Iv>& R) {
    std::vector<typename SR::Val> w(R.size());
    for (size_t i = 0; i < R.size(); ++i) w[i] = SR::from_w(R[i].w);
    return w;
}

template <typename SR>
struct UniqueLeafTree {
    using Val = typename SR::Val;
    int sz = 1;
    std::vector<Val> tr;
    explicit UniqueLeafTree(int n) {
        sz = 1; while (sz < std::max(1, n)) sz <<= 1;
        tr.assign(2 * sz, SR::zero());
    }
    inline void set(int idx, const Val& v) {
        int u = idx + sz;
        tr[u] = v;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = SR::add(tr[u << 1], tr[u << 1 | 1]);
    }
    inline Val root() const { return tr[1]; }
};

template <typename SR>
static inline std::vector<typename SR::Val> active_at_points_w(const std::vector<int32_t>& pts,
                                                               const std::vector<Iv>& B,
                                                               const std::vector<typename SR::Val>& bw,
                                                               bool cmp_s_leq, bool cmp_e_geq) {
    using Val = typename SR::Val;
    std::vector<Val> out(pts.size(), SR::zero());
    if (pts.empty() || B.empty()) return out;
    struct Ev { int32_t t; int sub, idx; };
    std::vector<Ev> evs;
    evs.reserve(2 * B.size() + pts.size());
    int sub_ins = cmp_s_leq ? 2 : 8;
    int sub_era = cmp_e_geq ? 9 : 1;
    for (int i = 0; i < (int)B.size(); ++i) {
        if (SR::is_zero(bw[i])) continue;
        evs.push_back({B[i].s, sub_ins, i});
        evs.push_back({B[i].e, sub_era, ~i});
    }
    for (int i = 0; i < (int)pts.size(); ++i) evs.push_back({pts[i], 5, i});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t < b.t : a.sub < b.sub;
    });
    UniqueLeafTree<SR> tree((int)B.size());
    for (const auto& ev : evs) {
        if (ev.sub == sub_ins) tree.set(ev.idx, bw[ev.idx]);
        else if (ev.sub == sub_era) tree.set(~ev.idx, SR::zero());
        else out[ev.idx] = tree.root();
    }
    return out;
}

template <typename SR>
static inline std::vector<typename SR::Val> active_at_points(const std::vector<int32_t>& pts,
                                                             const std::vector<Iv>& B,
                                                             bool cmp_s_leq, bool cmp_e_geq) {
    return active_at_points_w<SR>(pts, B, raw_w_sr<SR>(B), cmp_s_leq, cmp_e_geq);
}

template <typename SR>
static inline typename SR::Val helly_pivot_w(const std::vector<Iv>& P,
                                             const std::vector<typename SR::Val>& pw, int rP,
                                             const std::vector<const std::vector<Iv>*>& Rs,
                                             const std::vector<int>& rRs) {
    using Val = typename SR::Val;
    if (P.empty()) return SR::zero();
    std::vector<int32_t> pts(P.size());
    for (size_t i = 0; i < P.size(); ++i) pts[i] = P[i].e;
    std::vector<Val> acc = pw;
    for (size_t j = 0; j < Rs.size(); ++j) {
        auto act = active_at_points<SR>(pts, *Rs[j], false, rRs[j] > rP);
        for (size_t i = 0; i < P.size(); ++i) acc[i] = SR::mul(acc[i], act[i]);
    }
    Val res = SR::zero();
    for (const auto& x : acc) res = SR::add(res, x);
    return res;
}

template <typename SR>
static inline typename SR::Val helly_pivot(const std::vector<Iv>& P, int rP,
                                           const std::vector<const std::vector<Iv>*>& Rs,
                                           const std::vector<int>& rRs) {
    return helly_pivot_w<SR>(P, raw_w_sr<SR>(P), rP, Rs, rRs);
}

template <typename SR>
struct C4NodeSR {
    using Val = typename SR::Val;
    Val c = SR::zero(), b = SR::zero(), d = SR::zero();
    Val cb = SR::zero(), cd = SR::zero(), cbd = SR::zero();
};

template <typename SR>
struct C4SegSR {
    using Val = typename SR::Val;
    using Node = C4NodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit C4SegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        P.c = SR::add(L.c, R.c); P.b = SR::add(L.b, R.b); P.d = SR::add(L.d, R.d);
        P.cb = SR::add(SR::add(L.cb, R.cb), SR::mul(L.c, R.b));
        P.cd = SR::add(SR::add(L.cd, R.cd), SR::mul(L.c, R.d));
        P.cbd = SR::add(SR::add(L.cbd, R.cbd),
                        SR::add(SR::add(SR::mul(L.cb, R.d), SR::mul(L.cd, R.b)),
                                SR::mul(SR::mul(L.c, R.b), R.d)));
        return P;
    }
    inline void set_leaf(int pos, int k, const Val& val) {
        int u = pos + sz;
        if (k == 0) tr[u].c = val;
        else if (k == 1) tr[u].b = val;
        else tr[u].d = val;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = merge(tr[u << 1], tr[u << 1 | 1]);
    }
    inline Val total() const { return tr[1].cbd; }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) Lres = merge(Lres, tr[l++]);
            if (r & 1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

template <typename SR>
static inline std::vector<typename SR::Val> c4_role_per_a(const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw,
                                                          const std::vector<Iv>& B, const std::vector<Iv>& D,
                                                          const std::vector<Iv>& C, const std::vector<typename SR::Val>& cw,
                                                          int rA, int rB, int rD, int rC, bool c_at_start = false) {
    using Val = typename SR::Val;
    std::vector<Val> out(A.size(), SR::zero());
    if (A.empty() || B.empty() || D.empty() || C.empty()) return out;
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(B.size() + D.size() + C.size());
    for (int i = 0; i < (int)B.size(); ++i) keys.push_back({B[i].e, 0, i});
    for (int i = 0; i < (int)D.size(); ++i) keys.push_back({D[i].e, 1, i});
    for (int i = 0; i < (int)C.size(); ++i) keys.push_back({C[i].s, 2, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 2) ? 1 : 0) < ((y.kind == 2) ? 1 : 0);
    });
    std::vector<int> posB(B.size()), posD(D.size()), posC(C.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posB[keys[p].idx] = p;
        else if (keys[p].kind == 1) posD[keys[p].idx] = p;
        else posC[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos, orig; Val w; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C.size() + 2 * (B.size() + D.size()));
    for (size_t i = 0; i < C.size(); ++i) if (!SR::is_zero(cw[i])) evs.push_back({c_at_start ? C[i].s : C[i].e, c_at_start ? 8 : (rC > rA ? 8 : 2), 0, posC[i], (int)i, cw[i]});
    for (size_t i = 0; i < B.size(); ++i) {
        evs.push_back({B[i].e, rB > rA ? 8 : 2, 1, posB[i], (int)i, SR::from_w(B[i].w)});
        evs.push_back({B[i].s, 10, 2, posB[i], -1, SR::zero()});
    }
    for (size_t i = 0; i < D.size(); ++i) {
        evs.push_back({D[i].e, rD > rA ? 8 : 2, 3, posD[i], (int)i, SR::from_w(D[i].w)});
        evs.push_back({D[i].s, 10, 4, posD[i], -1, SR::zero()});
    }
    for (size_t i = 0; i < A.size(); ++i) if (!SR::is_zero(aw[i])) evs.push_back({A[i].e, 5, 5, 0, (int)i, aw[i]});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    C4SegSR<SR> st((int)keys.size());
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.set_leaf(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.set_leaf(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.set_leaf(ev.pos, 1, SR::zero());
        else if (ev.kind == 3) st.set_leaf(ev.pos, 2, ev.w);
        else if (ev.kind == 4) st.set_leaf(ev.pos, 2, SR::zero());
        else out[ev.orig] = SR::add(out[ev.orig], SR::mul(ev.w, st.total()));
    }
    return out;
}

template <typename SR>
static inline typename SR::Val c4_role(const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw,
                                       const std::vector<Iv>& B, const std::vector<Iv>& D,
                                       const std::vector<Iv>& C, const std::vector<typename SR::Val>& cw,
                                       int rA, int rB, int rD, int rC, bool c_at_start = false) {
    auto v = c4_role_per_a<SR>(A, aw, B, D, C, cw, rA, rB, rD, rC, c_at_start);
    typename SR::Val res = SR::zero();
    for (const auto& x : v) res = SR::add(res, x);
    return res;
}

// Unique-Leaf Subtraction-Free K23 & Bridge Trees
template <typename SR>
struct K23NodeSR {
    using Val = typename SR::Val;
    Val b[8], cb[8];
    K23NodeSR() {
        for (int i = 0; i < 8; ++i) { b[i] = SR::zero(); cb[i] = SR::zero(); }
        b[0] = SR::one();
    }
};

template <typename SR>
struct K23SegSR {
    using Val = typename SR::Val;
    using Node = K23NodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit K23SegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.b[0] = SR::one();
        P.b[1] = SR::add(L.b[1], R.b[1]);
        P.b[2] = SR::add(L.b[2], R.b[2]);
        P.b[4] = SR::add(L.b[4], R.b[4]);
        P.b[3] = SR::mul(P.b[1], P.b[2]);
        P.b[5] = SR::mul(P.b[1], P.b[4]);
        P.b[6] = SR::mul(P.b[2], P.b[4]);
        P.b[7] = SR::mul(P.b[3], P.b[4]);
        for (int m = 0; m < 8; ++m) {
            Val v = R.cb[m];
            for (int sub = m;; sub = (sub - 1) & m) {
                v = SR::add(v, SR::mul(L.cb[sub], R.b[m ^ sub]));
                if (!sub) break;
            }
            P.cb[m] = v;
        }
    }
    inline void set_leaf(int pos, int k, const Val& val) {
        int u = pos + sz;
        if (k == 0) tr[u].cb[0] = val;
        else tr[u].b[1 << (k - 1)] = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

template <typename SR>
struct BrNodeSR {
    using Val = typename SR::Val;
    Val q0 = SR::zero(), q1 = SR::zero(), h0 = SR::zero(), h1 = SR::zero();
    Val q0_h0 = SR::zero(), q0_h1 = SR::zero(), q1_h0 = SR::zero(), q1_h1 = SR::zero();
    Val q0_h01 = SR::zero(), q1_h01 = SR::zero(), q01_h0 = SR::zero(), q01_h1 = SR::zero();
    Val all = SR::zero();
};

template <typename SR>
struct BrSegSR {
    using Val = typename SR::Val;
    using Node = BrNodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit BrSegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.q0 = SR::add(L.q0, R.q0); P.q1 = SR::add(L.q1, R.q1);
        P.h0 = SR::add(L.h0, R.h0); P.h1 = SR::add(L.h1, R.h1);
        P.q0_h0 = SR::add(SR::add(L.q0_h0, R.q0_h0), SR::mul(L.q0, R.h0));
        P.q0_h1 = SR::add(SR::add(L.q0_h1, R.q0_h1), SR::mul(L.q0, R.h1));
        P.q1_h0 = SR::add(SR::add(L.q1_h0, R.q1_h0), SR::mul(L.q1, R.h0));
        P.q1_h1 = SR::add(SR::add(L.q1_h1, R.q1_h1), SR::mul(L.q1, R.h1));
        P.q0_h01 = SR::add(SR::add(L.q0_h01, R.q0_h01),
                           SR::add(SR::add(SR::mul(L.q0_h0, R.h1), SR::mul(L.q0_h1, R.h0)),
                                   SR::mul(SR::mul(L.q0, R.h0), R.h1)));
        P.q1_h01 = SR::add(SR::add(L.q1_h01, R.q1_h01),
                           SR::add(SR::add(SR::mul(L.q1_h0, R.h1), SR::mul(L.q1_h1, R.h0)),
                                   SR::mul(SR::mul(L.q1, R.h0), R.h1)));
        P.q01_h0 = SR::add(SR::add(L.q01_h0, R.q01_h0),
                           SR::add(SR::add(SR::mul(L.q0, R.q1_h0), SR::mul(L.q1, R.q0_h0)),
                                   SR::mul(SR::mul(L.q0, L.q1), R.h0)));
        P.q01_h1 = SR::add(SR::add(L.q01_h1, R.q01_h1),
                           SR::add(SR::add(SR::mul(L.q0, R.q1_h1), SR::mul(L.q1, R.q0_h1)),
                                   SR::mul(SR::mul(L.q0, L.q1), R.h1)));
        Val t1 = SR::add(L.all, R.all);
        Val t2 = SR::add(SR::mul(L.q01_h0, R.h1), SR::mul(L.q01_h1, R.h0));
        Val t3 = SR::add(SR::mul(L.q0, R.q1_h01), SR::mul(L.q1, R.q0_h01));
        Val t4 = SR::mul(SR::mul(L.q0, L.q1), SR::mul(R.h0, R.h1));
        P.all = SR::add(SR::add(t1, t2), SR::add(t3, t4));
    }
    inline void set_leaf(int pos, int k, const Val& val) {
        int u = pos + sz;
        if (k == 0) tr[u].q0 = val;
        else if (k == 1) tr[u].q1 = val;
        else if (k == 2) tr[u].h0 = val;
        else tr[u].h1 = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
};

template <typename SR>
static inline typename SR::Val k13_role_sr(const std::vector<Iv>& A, const std::vector<Iv>& B0,
                                           const std::vector<Iv>& B1, const std::vector<Iv>& B2,
                                           const std::vector<Iv>& C,
                                           int rA, int rB0, int rB1, int rB2, int rC) {
    using Val = typename SR::Val;
    if (A.empty() || B0.empty() || B1.empty() || B2.empty() || C.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(C.size() + B0.size() + B1.size() + B2.size());
    for (int i = 0; i < (int)B0.size(); ++i) keys.push_back({B0[i].e, 0, i});
    for (int i = 0; i < (int)B1.size(); ++i) keys.push_back({B1[i].e, 1, i});
    for (int i = 0; i < (int)B2.size(); ++i) keys.push_back({B2[i].e, 2, i});
    for (int i = 0; i < (int)C.size(); ++i)  keys.push_back({C[i].s, 3, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 3) ? 1 : 0) < ((y.kind == 3) ? 1 : 0);
    });
    std::vector<int> posB[3] = {std::vector<int>(B0.size()), std::vector<int>(B1.size()), std::vector<int>(B2.size())};
    std::vector<int> posC(C.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind < 3) posB[keys[p].kind][keys[p].idx] = p;
        else posC[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(A.size() + C.size() + 2 * (B0.size() + B1.size() + B2.size()));
    for (size_t i = 0; i < C.size(); ++i) evs.push_back({C[i].e, rC > rA ? 8 : 2, 0, posC[i], SR::from_w(C[i].w)});
    const std::vector<Iv>* Bs[3] = {&B0, &B1, &B2};
    int rBs[3] = {rB0, rB1, rB2};
    for (int k = 0; k < 3; ++k) {
        for (size_t i = 0; i < Bs[k]->size(); ++i) {
            evs.push_back({(*Bs[k])[i].e, rBs[k] > rA ? 8 : 2, k + 1, posB[k][i], SR::from_w((*Bs[k])[i].w)});
            evs.push_back({(*Bs[k])[i].s, 10, -(k + 1), posB[k][i], SR::zero()});
        }
    }
    for (size_t i = 0; i < A.size(); ++i) evs.push_back({A[i].e, 5, 99, 0, SR::from_w(A[i].w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t > b.t : a.sub > b.sub;
    });
    K23SegSR<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.tr[1].cb[7]));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
static inline typename SR::Val k23_br_sr(const std::vector<Iv>& P, const std::vector<Iv>& H0,
                                         const std::vector<Iv>& H1, const std::vector<Iv>& Q0,
                                         const std::vector<Iv>& Q1,
                                         int rP, int rH0, int rH1, int rQ0, int rQ1) {
    using Val = typename SR::Val;
    if (P.empty() || H0.empty() || H1.empty() || Q0.empty() || Q1.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(Q0.size() + Q1.size() + H0.size() + H1.size());
    for (int i = 0; i < (int)H0.size(); ++i) keys.push_back({H0[i].e, 2, i});
    for (int i = 0; i < (int)H1.size(); ++i) keys.push_back({H1[i].e, 3, i});
    for (int i = 0; i < (int)Q0.size(); ++i) keys.push_back({Q0[i].s, 0, i});
    for (int i = 0; i < (int)Q1.size(); ++i) keys.push_back({Q1[i].s, 1, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind < 2) ? 1 : 0) < ((y.kind < 2) ? 1 : 0);
    });
    std::vector<int> posQ0(Q0.size()), posQ1(Q1.size()), posH0(H0.size()), posH1(H1.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posQ0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posQ1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posH0[keys[p].idx] = p;
        else posH1[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + Q0.size() + Q1.size() + 2 * (H0.size() + H1.size()));
    for (size_t i = 0; i < Q0.size(); ++i) evs.push_back({Q0[i].e, rQ0 > rP ? 8 : 2, 0, posQ0[i], SR::from_w(Q0[i].w)});
    for (size_t i = 0; i < Q1.size(); ++i) evs.push_back({Q1[i].e, rQ1 > rP ? 8 : 2, 1, posQ1[i], SR::from_w(Q1[i].w)});
    for (size_t i = 0; i < H0.size(); ++i) {
        evs.push_back({H0[i].e, rH0 > rP ? 8 : 2, 2, posH0[i], SR::from_w(H0[i].w)});
        evs.push_back({H0[i].s, 10, -2, posH0[i], SR::zero()});
    }
    for (size_t i = 0; i < H1.size(); ++i) {
        evs.push_back({H1[i].e, rH1 > rP ? 8 : 2, 3, posH1[i], SR::from_w(H1[i].w)});
        evs.push_back({H1[i].s, 10, -3, posH1[i], SR::zero()});
    }
    for (size_t i = 0; i < P.size(); ++i) evs.push_back({P[i].e, 5, 99, 0, SR::from_w(P[i].w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
        return a.t != b.t ? a.t > b.t : a.sub > b.sub;
    });
    BrSegSR<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.tr[1].all));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
struct K14NodeSR {
    using Val = typename SR::Val;
    Val r[16], lr[16];
    K14NodeSR() { for (int i = 0; i < 16; ++i) { r[i] = SR::zero(); lr[i] = SR::zero(); } r[0] = SR::one(); }
};

template <typename SR>
struct K14SegSR {
    using Val = typename SR::Val;
    using Node = K14NodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit K14SegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.r[0] = SR::one(); P.r[1] = SR::add(L.r[1], R.r[1]); P.r[2] = SR::add(L.r[2], R.r[2]);
        P.r[4] = SR::add(L.r[4], R.r[4]); P.r[8] = SR::add(L.r[8], R.r[8]);
        for (int m = 1; m < 16; ++m) { int lb = m & -m; if (m != lb) P.r[m] = SR::mul(P.r[lb], P.r[m ^ lb]); }
        for (int m = 0; m < 16; ++m) {
            Val v = R.lr[m];
            for (int sub = m;; sub = (sub - 1) & m) { v = SR::add(v, SR::mul(L.lr[sub], R.r[m ^ sub])); if (sub == 0) break; }
            P.lr[m] = v;
        }
    }
    inline void set_leaf(int pos, int k, const Val& val) {
        int u = pos + sz;
        if (k == 0) tr[u].lr[0] = val;
        else {
            tr[u].r[1 << (k - 1)] = val;
            for (int m = 1; m < 16; ++m) { int lb = m & -m; if (m != lb) tr[u].r[m] = SR::mul(tr[u].r[lb], tr[u].r[m ^ lb]); }
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].lr[15]; }
};

template <typename SR>
static inline typename SR::Val k14_role(const std::vector<Iv>& P, const std::vector<Iv>& L,
                                        const std::vector<const std::vector<Iv>*>& R,
                                        int rP, int rL, const std::vector<int>& rR) {
    using Val = typename SR::Val;
    if (P.empty() || L.empty() || R[0]->empty() || R[1]->empty() || R[2]->empty() || R[3]->empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(L.size() + R[0]->size() + R[1]->size() + R[2]->size() + R[3]->size());
    for (int j = 0; j < 4; ++j) for (int i = 0; i < (int)R[j]->size(); ++i) keys.push_back({(*R[j])[i].e, (uint8_t)(j + 1), i});
    for (int i = 0; i < (int)L.size(); ++i) keys.push_back({L[i].s, 0, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind == 0) ? 1 : 0) < ((y.kind == 0) ? 1 : 0);
    });
    std::vector<int> posL(L.size());
    std::vector<int> posR[4];
    for (int j = 0; j < 4; ++j) posR[j].resize(R[j]->size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posL[keys[p].idx] = p; else posR[keys[p].kind - 1][keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + L.size() + 2 * (R[0]->size() + R[1]->size() + R[2]->size() + R[3]->size()));
    for (size_t i = 0; i < L.size(); ++i) evs.push_back({L[i].e, rL > rP ? 8 : 2, 0, posL[i], SR::from_w(L[i].w)});
    for (int j = 0; j < 4; ++j) for (size_t i = 0; i < R[j]->size(); ++i) {
        evs.push_back({(*R[j])[i].e, rR[j] > rP ? 8 : 2, j + 1, posR[j][i], SR::from_w((*R[j])[i].w)});
        evs.push_back({(*R[j])[i].s, 10, -(j + 1), posR[j][i], SR::zero()});
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    K14SegSR<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
struct Asym23NodeSR {
    using Val = typename SR::Val;
    Val dp[4][8];
    Asym23NodeSR() { for (int a = 0; a < 4; ++a) for (int b = 0; b < 8; ++b) dp[a][b] = SR::zero(); dp[0][0] = SR::one(); }
};

template <typename SR>
struct Asym23SegSR {
    using Val = typename SR::Val;
    using Node = Asym23NodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit Asym23SegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        for (int a = 0; a < 4; ++a) for (int b = 0; b < 8; ++b) P.dp[a][b] = SR::zero();
        for (int aL = 0; aL < 4; ++aL) {
            int remA = 3 ^ aL;
            for (int aR = remA;; aR = (aR - 1) & remA) {
                int req = ((aR & 1) ? 7 : 0) | ((aR & 2) ? 6 : 0);
                for (int bL = 0; bL < 8; ++bL) {
                    if (bL & req) continue;
                    Val lv = L.dp[aL][bL];
                    if (SR::is_zero(lv)) continue;
                    int remB = 7 ^ bL;
                    for (int bR = remB;; bR = (bR - 1) & remB) {
                        P.dp[aL | aR][bL | bR] = SR::add(P.dp[aL | aR][bL | bR], SR::mul(lv, R.dp[aR][bR]));
                        if (bR == 0) break;
                    }
                }
                if (aR == 0) break;
            }
        }
    }
    inline void set_leaf(int pos, int is_left, int bit_idx, const Val& val) {
        int u = pos + sz;
        if (is_left) tr[u].dp[1 << bit_idx][0] = val;
        else tr[u].dp[0][1 << bit_idx] = val;
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].dp[3][7]; }
};

template <typename SR>
static inline typename SR::Val asym23_role_w(const std::vector<Iv>& P, const std::vector<typename SR::Val>& pw,
                                             const std::vector<Iv>& L0, const std::vector<typename SR::Val>& l0w,
                                             const std::vector<Iv>& L1,
                                             const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                             int rP, int rL0, int rL1, int rR0, int rR1, int rR2,
                                             bool l0_at_start = false) {
    using Val = typename SR::Val;
    if (P.empty() || L0.empty() || L1.empty() || R0.empty() || R1.empty() || R2.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(R0.size() + R1.size() + R2.size() + L0.size() + L1.size());
    for (int i = 0; i < (int)R0.size(); ++i) keys.push_back({R0[i].e, 0, i});
    for (int i = 0; i < (int)R1.size(); ++i) keys.push_back({R1[i].e, 1, i});
    for (int i = 0; i < (int)R2.size(); ++i) keys.push_back({R2[i].e, 2, i});
    for (int i = 0; i < (int)L0.size(); ++i) keys.push_back({L0[i].s, 3, i});
    for (int i = 0; i < (int)L1.size(); ++i) keys.push_back({L1[i].s, 4, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        return ((x.kind >= 3) ? 1 : 0) < ((y.kind >= 3) ? 1 : 0);
    });
    std::vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posL0(L0.size()), posL1(L1.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posR0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posR1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posR2[keys[p].idx] = p;
        else if (keys[p].kind == 3) posL0[keys[p].idx] = p;
        else posL1[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + L0.size() + L1.size() + 2 * (R0.size() + R1.size() + R2.size()));
    for (size_t i = 0; i < L0.size(); ++i) if (!SR::is_zero(l0w[i])) evs.push_back({l0_at_start ? L0[i].s : L0[i].e, l0_at_start ? 8 : (rL0 > rP ? 8 : 2), 10, posL0[i], l0w[i]});
    for (size_t i = 0; i < L1.size(); ++i) evs.push_back({L1[i].e, rL1 > rP ? 8 : 2, 11, posL1[i], SR::from_w(L1[i].w)});
    const std::vector<Iv>* Rs[3] = {&R0, &R1, &R2};
    int rRs[3] = {rR0, rR1, rR2};
    const std::vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k = 0; k < 3; ++k) for (size_t i = 0; i < Rs[k]->size(); ++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k] > rP ? 8 : 2, 1 + k, (*pRs[k])[i], SR::from_w((*Rs[k])[i].w)});
        evs.push_back({(*Rs[k])[i].s, 10, -(1 + k), (*pRs[k])[i], SR::zero()});
    }
    for (size_t i = 0; i < P.size(); ++i) if (!SR::is_zero(pw[i])) evs.push_back({P[i].e, 5, 99, 0, pw[i]});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    Asym23SegSR<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind == 10) st.set_leaf(ev.pos, 1, 0, ev.w);
        else if (ev.kind == 11) st.set_leaf(ev.pos, 1, 1, ev.w);
        else if (ev.kind > 0) st.set_leaf(ev.pos, 0, ev.kind - 1, ev.w);
        else st.set_leaf(ev.pos, 0, (-ev.kind) - 1, SR::zero());
    }
    return ans;
}

template <typename SR>
static inline typename SR::Val asym23_role(const std::vector<Iv>& P, const std::vector<Iv>& L0, const std::vector<Iv>& L1,
                                           const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                           int rP, int rL0, int rL1, int rR0, int rR1, int rR2) {
    return asym23_role_w<SR>(P, raw_w_sr<SR>(P), L0, raw_w_sr<SR>(L0), L1, R0, R1, R2, rP, rL0, rL1, rR0, rR1, rR2, false);
}

template <typename SR>
struct Chain23NodeSR {
    using Val = typename SR::Val;
    Val l0 = SR::zero(), l1 = SR::zero(), l01 = SR::zero();
    Val m[8], l1m[8], l01m[8];
    Chain23NodeSR() { for (int i = 0; i < 8; ++i) { m[i] = SR::zero(); l1m[i] = SR::zero(); l01m[i] = SR::zero(); } m[0] = SR::one(); }
};

template <typename SR>
struct Chain23SegSR {
    using Val = typename SR::Val;
    using Node = Chain23NodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit Chain23SegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    inline void pull(int u) {
        const auto& L = tr[u << 1]; const auto& R = tr[u << 1 | 1]; auto& P = tr[u];
        P.l0 = SR::add(L.l0, R.l0); P.l1 = SR::add(L.l1, R.l1);
        P.l01 = SR::add(SR::add(L.l01, R.l01), SR::mul(L.l0, R.l1));
        P.m[0] = SR::one(); P.m[1] = SR::add(L.m[1], R.m[1]); P.m[2] = SR::add(L.m[2], R.m[2]); P.m[4] = SR::add(L.m[4], R.m[4]);
        P.m[3] = SR::mul(P.m[1], P.m[2]); P.m[5] = SR::mul(P.m[1], P.m[4]);
        P.m[6] = SR::mul(P.m[2], P.m[4]); P.m[7] = SR::mul(P.m[3], P.m[4]);
        P.l1m[0] = P.l1; P.l01m[0] = P.l01;
        for (int mask = 1; mask < 8; ++mask) {
            Val v1 = R.l1m[mask];
            Val v01 = SR::add(R.l01m[mask], SR::mul(L.l0, R.l1m[mask]));
            for (int sub = mask;; sub = (sub - 1) & mask) {
                Val rm = R.m[mask ^ sub];
                v1 = SR::add(v1, SR::mul(sub == 0 ? L.l1 : L.l1m[sub], rm));
                v01 = SR::add(v01, SR::mul(sub == 0 ? L.l01 : L.l01m[sub], rm));
                if (sub == 0) break;
            }
            P.l1m[mask] = v1; P.l01m[mask] = v01;
        }
    }
    inline void set_leaf(int pos, int kind, const Val& val) {
        int u = pos + sz;
        if (kind == 0) tr[u].l0 = val;
        else if (kind == 1) { tr[u].l1 = val; tr[u].l1m[0] = val; }
        else {
            tr[u].m[1 << (kind - 2)] = val;
            tr[u].m[3] = SR::mul(tr[u].m[1], tr[u].m[2]); tr[u].m[5] = SR::mul(tr[u].m[1], tr[u].m[4]);
            tr[u].m[6] = SR::mul(tr[u].m[2], tr[u].m[4]); tr[u].m[7] = SR::mul(tr[u].m[3], tr[u].m[4]);
        }
        for (u >>= 1; u >= 1; u >>= 1) pull(u);
    }
    inline Val total() const { return tr[1].l01m[7]; }
};

template <typename SR>
static inline typename SR::Val chain23_role_w(const std::vector<Iv>& P, const std::vector<Iv>& B,
                                              const std::vector<typename SR::Val>& bw,
                                              const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw,
                                              const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                              int rP, int rB, int rA, int rR0, int rR1, int rR2) {
    using Val = typename SR::Val;
    (void)rA;
    if (P.empty() || B.empty() || A.empty() || R0.empty() || R1.empty() || R2.empty()) return SR::zero();
    struct Key { int32_t val; uint8_t kind; int idx; };
    std::vector<Key> keys;
    keys.reserve(R0.size() + R1.size() + R2.size() + B.size() + A.size());
    for (int i = 0; i < (int)R0.size(); ++i) keys.push_back({R0[i].e, 0, i});
    for (int i = 0; i < (int)R1.size(); ++i) keys.push_back({R1[i].e, 1, i});
    for (int i = 0; i < (int)R2.size(); ++i) keys.push_back({R2[i].e, 2, i});
    for (int i = 0; i < (int)B.size(); ++i)  keys.push_back({B[i].e, 3, i});
    for (int i = 0; i < (int)A.size(); ++i)  keys.push_back({A[i].s, 4, i});
    std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
        if (x.val != y.val) return x.val < y.val;
        int rx = (x.kind < 3) ? 0 : (x.kind == 3 ? 1 : 2);
        int ry = (y.kind < 3) ? 0 : (y.kind == 3 ? 1 : 2);
        return rx < ry;
    });
    std::vector<int> posR0(R0.size()), posR1(R1.size()), posR2(R2.size()), posB(B.size()), posA(A.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posR0[keys[p].idx] = p;
        else if (keys[p].kind == 1) posR1[keys[p].idx] = p;
        else if (keys[p].kind == 2) posR2[keys[p].idx] = p;
        else if (keys[p].kind == 3) posB[keys[p].idx] = p;
        else posA[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + B.size() + A.size() + 2 * (R0.size() + R1.size() + R2.size()));
    for (size_t i = 0; i < B.size(); ++i) if (!SR::is_zero(bw[i])) evs.push_back({B[i].e, rB > rP ? 8 : 2, 0, posB[i], bw[i]});
    for (size_t i = 0; i < A.size(); ++i) if (!SR::is_zero(aw[i])) evs.push_back({A[i].s, 8, 1, posA[i], aw[i]});
    const std::vector<Iv>* Rs[3] = {&R0, &R1, &R2};
    int rRs[3] = {rR0, rR1, rR2};
    const std::vector<int>* pRs[3] = {&posR0, &posR1, &posR2};
    for (int k = 0; k < 3; ++k) for (size_t i = 0; i < Rs[k]->size(); ++i) {
        evs.push_back({(*Rs[k])[i].e, rRs[k] > rP ? 8 : 2, 2 + k, (*pRs[k])[i], SR::from_w((*Rs[k])[i].w)});
        evs.push_back({(*Rs[k])[i].s, 10, -(2 + k), (*pRs[k])[i], SR::zero()});
    }
    for (const auto& x : P) evs.push_back({x.e, 5, 99, 0, SR::from_w(x.w)});
    std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
    Chain23SegSR<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 99) ans = SR::add(ans, SR::mul(ev.w, st.total()));
        else if (ev.kind >= 0) st.set_leaf(ev.pos, ev.kind, ev.w);
        else st.set_leaf(ev.pos, -ev.kind, SR::zero());
    }
    return ans;
}

template <typename SR>
static inline typename SR::Val chain23_role(const std::vector<Iv>& P, const std::vector<Iv>& B, const std::vector<Iv>& A,
                                            const std::vector<Iv>& R0, const std::vector<Iv>& R1, const std::vector<Iv>& R2,
                                            int rP, int rB, int rA, int rR0, int rR1, int rR2) {
    return chain23_role_w<SR>(P, B, raw_w_sr<SR>(B), A, raw_w_sr<SR>(A), R0, R1, R2, rP, rB, rA, rR0, rR1, rR2);
}

template <typename SR>
struct Chain5NodeSR {
    using Val = typename SR::Val;
    Val dp[5][5];
    Chain5NodeSR() { for (int i = 0; i < 5; ++i) for (int j = 0; j < 5; ++j) dp[i][j] = SR::zero(); }
};

template <typename SR>
struct Chain5SegSR {
    using Val = typename SR::Val;
    using Node = Chain5NodeSR<SR>;
    int sz = 1;
    std::vector<Node> tr;
    explicit Chain5SegSR(int n) { sz = 1; while (sz < std::max(1, n)) sz <<= 1; tr.assign(2 * sz, Node{}); }
    static inline Node merge(const Node& L, const Node& R) {
        Node P;
        for (int i = 0; i < 5; ++i) for (int j = i; j < 5; ++j) {
            Val v = SR::add(L.dp[i][j], R.dp[i][j]);
            for (int k = i; k < j; ++k) v = SR::add(v, SR::mul(L.dp[i][k], R.dp[k + 1][j]));
            P.dp[i][j] = v;
        }
        return P;
    }
    inline void set_leaf(int pos, int k, const Val& val) {
        int u = pos + sz;
        tr[u].dp[k][k] = val;
        for (u >>= 1; u >= 1; u >>= 1) tr[u] = merge(tr[u << 1], tr[u << 1 | 1]);
    }
    inline Node query(int l, int r) const {
        Node Lres{}, Rres{};
        for (l += sz, r += sz; l < r; l >>= 1, r >>= 1) {
            if (l & 1) Lres = merge(Lres, tr[l++]);
            if (r & 1) Rres = merge(tr[--r], Rres);
        }
        return merge(Lres, Rres);
    }
};

template <typename SR>
static inline typename SR::Val z3b2_w(const std::vector<Iv>& Z, const std::vector<Iv>& U1, const std::vector<Iv>& U2,
                                      const std::vector<Iv>& C, const std::vector<Iv>& B, const std::vector<typename SR::Val>& bw,
                                      const std::vector<Iv>& A, const std::vector<typename SR::Val>& aw) {
    using Val = typename SR::Val;
    if (Z.empty() || U1.empty() || U2.empty() || C.empty() || B.empty() || A.empty()) return SR::zero();
    Val ans = SR::zero();
    {
        struct BAKey { int32_t val; uint8_t kind; int idx; };
        std::vector<BAKey> bak;
        bak.reserve(B.size() + A.size());
        for (int i = 0; i < (int)B.size(); ++i) if (!SR::is_zero(bw[i])) bak.push_back({B[i].e, 0, i});
        for (int i = 0; i < (int)A.size(); ++i) if (!SR::is_zero(aw[i])) bak.push_back({A[i].s, 1, i});
        std::sort(bak.begin(), bak.end(), [](const BAKey& x, const BAKey& y) {
            return x.val != y.val ? x.val < y.val : x.kind < y.kind;
        });
        C4SegSR<SR> baseg((int)bak.size());
        for (int p = 0; p < (int)bak.size(); ++p) {
            if (bak[p].kind == 0) baseg.set_leaf(p, 0, bw[bak[p].idx]);
            else baseg.set_leaf(p, 1, aw[bak[p].idx]);
        }
        std::vector<Val> wc(C.size(), SR::zero());
        for (size_t i = 0; i < C.size(); ++i) {
            int l = (int)(std::upper_bound(bak.begin(), bak.end(), C[i].s, [](int32_t v, const BAKey& k) { return v < k.val; }) - bak.begin());
            int r = (int)(std::lower_bound(bak.begin(), bak.end(), C[i].e, [](const BAKey& k, int32_t v) { return k.val < v; }) - bak.begin());
            if (l < r) wc[i] = SR::mul(SR::from_w(C[i].w), baseg.query(l, r).cb);
        }
        struct NegKey { int64_t val; uint8_t kind; int idx; };
        std::vector<NegKey> keys;
        keys.reserve(Z.size() + U1.size() + U2.size());
        for (int i = 0; i < (int)Z.size(); ++i)  keys.push_back({-(int64_t)Z[i].e, 0, i});
        for (int i = 0; i < (int)U1.size(); ++i) keys.push_back({-(int64_t)U1[i].s, 1, i});
        for (int i = 0; i < (int)U2.size(); ++i) keys.push_back({-(int64_t)U2[i].s, 2, i});
        std::sort(keys.begin(), keys.end(), [](const NegKey& x, const NegKey& y) {
            if (x.val != y.val) return x.val < y.val;
            return (x.kind == 0 ? 1 : 0) < (y.kind == 0 ? 1 : 0);
        });
        std::vector<int> posU1(U1.size()), posU2(U2.size());
        C4SegSR<SR> st2((int)keys.size());
        for (int p = 0; p < (int)keys.size(); ++p) {
            if (keys[p].kind == 0) st2.set_leaf(p, 0, SR::from_w(Z[keys[p].idx].w));
            else if (keys[p].kind == 1) posU1[keys[p].idx] = p;
            else posU2[keys[p].idx] = p;
        }
        struct Ev { int32_t t; int sub, kind, idx; };
        std::vector<Ev> evs;
        evs.reserve(U1.size() + U2.size() + C.size());
        for (int i = 0; i < (int)U1.size(); ++i) evs.push_back({U1[i].e, 8, 0, i});
        for (int i = 0; i < (int)U2.size(); ++i) evs.push_back({U2[i].e, 8, 1, i});
        for (int i = 0; i < (int)C.size(); ++i) if (!SR::is_zero(wc[i])) evs.push_back({C[i].e, 5, 2, i});
        std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
        for (const auto& ev : evs) {
            if (ev.kind == 0) st2.set_leaf(posU1[ev.idx], 1, SR::from_w(U1[ev.idx].w));
            else if (ev.kind == 1) st2.set_leaf(posU2[ev.idx], 2, SR::from_w(U2[ev.idx].w));
            else {
                int l = (int)(std::lower_bound(keys.begin(), keys.end(), -(int64_t)C[ev.idx].s,
                                                [](const NegKey& k, int64_t v) { return k.val < v; }) - keys.begin());
                if (l < (int)keys.size()) ans = SR::add(ans, SR::mul(wc[ev.idx], st2.query(l, (int)keys.size()).cbd));
            }
        }
    }
    auto run_u_role = [&](const std::vector<Iv>& Uq, const std::vector<Iv>& Uo, bool q_before_o_on_tie) {
        struct Key { int32_t val; uint8_t kind; int idx; };
        std::vector<Key> keys;
        keys.reserve(B.size() + Z.size() + C.size() + A.size() + Uo.size());
        for (int i = 0; i < (int)B.size(); ++i)  if (!SR::is_zero(bw[i])) keys.push_back({B[i].e, 0, i});
        for (int i = 0; i < (int)Z.size(); ++i)  keys.push_back({Z[i].e, 1, i});
        for (int i = 0; i < (int)C.size(); ++i)  keys.push_back({C[i].s, 2, i});
        for (int i = 0; i < (int)A.size(); ++i)  if (!SR::is_zero(aw[i])) keys.push_back({A[i].s, 3, i});
        for (int i = 0; i < (int)Uo.size(); ++i) keys.push_back({Uo[i].s, 4, i});
        std::sort(keys.begin(), keys.end(), [](const Key& x, const Key& y) {
            return x.val != y.val ? x.val < y.val : x.kind < y.kind;
        });
        std::vector<int> posC(C.size()), posUo(Uo.size());
        Chain5SegSR<SR> st((int)keys.size());
        for (int p = 0; p < (int)keys.size(); ++p) {
            if (keys[p].kind == 0) st.set_leaf(p, 3, bw[keys[p].idx]);
            else if (keys[p].kind == 1) st.set_leaf(p, 1, SR::from_w(Z[keys[p].idx].w));
            else if (keys[p].kind == 2) posC[keys[p].idx] = p;
            else if (keys[p].kind == 3) st.set_leaf(p, 4, aw[keys[p].idx]);
            else posUo[keys[p].idx] = p;
        }
        struct Ev { int32_t t; int sub, kind, idx; };
        std::vector<Ev> evs;
        evs.reserve(Uo.size() + Uq.size() + C.size());
        if (q_before_o_on_tie) {
            for (int i = 0; i < (int)Uo.size(); ++i) evs.push_back({Uo[i].e, 8, 0, i});
            for (int i = 0; i < (int)Uq.size(); ++i) evs.push_back({Uq[i].e, 6, 2, i});
            for (int i = 0; i < (int)C.size(); ++i)  evs.push_back({C[i].e, 2, 1, i});
        } else {
            for (int i = 0; i < (int)Uo.size(); ++i) evs.push_back({Uo[i].e, 6, 0, i});
            for (int i = 0; i < (int)Uq.size(); ++i) evs.push_back({Uq[i].e, 8, 2, i});
            for (int i = 0; i < (int)C.size(); ++i)  evs.push_back({C[i].e, 2, 1, i});
        }
        std::sort(evs.begin(), evs.end(), [](const Ev& x, const Ev& y) { return x.t != y.t ? x.t > y.t : x.sub > y.sub; });
        for (const auto& ev : evs) {
            if (ev.kind == 0) st.set_leaf(posUo[ev.idx], 0, SR::from_w(Uo[ev.idx].w));
            else if (ev.kind == 1) st.set_leaf(posC[ev.idx], 2, SR::from_w(C[ev.idx].w));
            else {
                int32_t s1 = Uq[ev.idx].s, e1 = Uq[ev.idx].e;
                int r_hi = (int)(std::lower_bound(keys.begin(), keys.end(), e1, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                int l_ge = (int)(std::lower_bound(keys.begin(), keys.end(), std::pair<int32_t, uint8_t>{s1, 4},
                    [](const Key& k, const std::pair<int32_t, uint8_t>& v) {
                        return k.val != v.first ? k.val < v.first : k.kind < v.second;
                    }) - keys.begin());
                Val sub = SR::zero();
                if (l_ge < r_hi) sub = SR::add(sub, st.query(l_ge, r_hi).dp[0][4]);
                int l_lt = (int)(std::lower_bound(keys.begin(), keys.end(), s1, [](const Key& k, int32_t v) { return k.val < v; }) - keys.begin());
                int l_gt = (int)(std::upper_bound(keys.begin(), keys.end(), s1, [](int32_t v, const Key& k) { return v < k.val; }) - keys.begin());
                if (0 < l_lt && l_gt < r_hi) {
                    sub = SR::add(sub, SR::mul(st.query(0, l_lt).dp[0][0], st.query(l_gt, r_hi).dp[1][4]));
                }
                ans = SR::add(ans, SR::mul(SR::from_w(Uq[ev.idx].w), sub));
            }
        }
    };
    run_u_role(U1, U2, true);
    run_u_role(U2, U1, false);
    return ans;
}

template <typename SR>
static inline typename SR::Val z3b2(const std::vector<Iv>& Z, const std::vector<Iv>& U1, const std::vector<Iv>& U2,
                                    const std::vector<Iv>& C, const std::vector<Iv>& B, const std::vector<Iv>& A) {
    return z3b2_w<SR>(Z, U1, U2, C, B, raw_w_sr<SR>(B), A, raw_w_sr<SR>(A));
}

template <typename SR>
static inline typename SR::Val ordered_pair_active(const std::vector<Iv>& P, const std::vector<typename SR::Val>& pw, int rP,
                                                   const std::vector<Iv>& X, const std::vector<typename SR::Val>& xw, int rX,
                                                   const std::vector<Iv>& Y, const std::vector<typename SR::Val>& yw, int rY) {
    using Val = typename SR::Val;
    if (P.empty() || X.empty() || Y.empty()) return SR::zero();
    struct Key { int32_t e; int r, kind, idx; };
    std::vector<Key> keys;
    keys.reserve(X.size() + Y.size());
    for (int i = 0; i < (int)X.size(); ++i) keys.push_back({X[i].e, rX, 0, i});
    for (int i = 0; i < (int)Y.size(); ++i) keys.push_back({Y[i].e, rY, 1, i});
    std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
        return a.e != b.e ? a.e < b.e : a.r < b.r;
    });
    std::vector<int> posX(X.size()), posY(Y.size());
    for (int p = 0; p < (int)keys.size(); ++p) {
        if (keys[p].kind == 0) posX[keys[p].idx] = p; else posY[keys[p].idx] = p;
    }
    struct Ev { int32_t t; int sub, kind, pos; Val w; };
    std::vector<Ev> evs;
    evs.reserve(P.size() + 2 * (X.size() + Y.size()));
    for (size_t i = 0; i < X.size(); ++i) if (!SR::is_zero(xw[i])) {
        evs.push_back({X[i].e, rX > rP ? 8 : 2, 0, posX[i], xw[i]});
        evs.push_back({X[i].s, 10, 2, posX[i], SR::zero()});
    }
    for (size_t i = 0; i < Y.size(); ++i) if (!SR::is_zero(yw[i])) {
        evs.push_back({Y[i].e, rY > rP ? 8 : 2, 1, posY[i], yw[i]});
        evs.push_back({Y[i].s, 10, 3, posY[i], SR::zero()});
    }
    for (size_t i = 0; i < P.size(); ++i) if (!SR::is_zero(pw[i])) evs.push_back({P[i].e, 5, 4, 0, pw[i]});
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.t != b.t ? a.t > b.t : a.sub > b.sub; });
    C4SegSR<SR> st((int)keys.size());
    Val ans = SR::zero();
    for (const auto& ev : evs) {
        if (ev.kind == 0) st.set_leaf(ev.pos, 0, ev.w);
        else if (ev.kind == 1) st.set_leaf(ev.pos, 1, ev.w);
        else if (ev.kind == 2) st.set_leaf(ev.pos, 0, SR::zero());
        else if (ev.kind == 3) st.set_leaf(ev.pos, 1, SR::zero());
        else ans = SR::add(ans, SR::mul(ev.w, st.tr[1].cb));
    }
    return ans;
}

template <typename SR>
static inline typename SR::Val solve_p3_k1_join_sr(const std::vector<Iv>& Z, const std::vector<Iv>& U1, const std::vector<Iv>& U2,
                                                   const std::vector<Iv>& A, const std::vector<Iv>& B, const std::vector<Iv>& C,
                                                   bool has_u1u2) {
    using Val = typename SR::Val;
    if (Z.empty() || U1.empty() || U2.empty() || A.empty() || B.empty() || C.empty()) return SR::zero();
    const int rZ = 0, rU1 = 1, rU2 = 2, rC = 3, rA = 4, rB = 5;
    Val ans = SR::zero();
    if (has_u1u2) {
        ans = SR::add(ans, helly_pivot<SR>(U1, rU1, {&Z, &U2, &A, &B, &C}, {rZ, rU2, rA, rB, rC}));
        ans = SR::add(ans, helly_pivot<SR>(U2, rU2, {&Z, &U1, &A, &B, &C}, {rZ, rU1, rA, rB, rC}));
    } else {
        ans = SR::add(ans, k14_role<SR>(U1, U2, {&Z, &A, &B, &C}, rU1, rU2, {rZ, rA, rB, rC}));
        ans = SR::add(ans, k14_role<SR>(U2, U1, {&Z, &A, &B, &C}, rU2, rU1, {rZ, rA, rB, rC}));
    }
    {
        std::vector<int32_t> ec(C.size()); for (size_t i = 0; i < C.size(); ++i) ec[i] = C[i].e;
        auto aA = active_at_points<SR>(ec, A, false, rA > rC);
        auto aB = active_at_points<SR>(ec, B, false, rB > rC);
        std::vector<Val> cw(C.size());
        for (size_t i = 0; i < C.size(); ++i) cw[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aA[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(C, cw, U1, U2, Z, raw_w_sr<SR>(Z), rC, rU1, rU2, rZ, false));
    }
    ans = SR::add(ans, asym23_role<SR>(A, B, Z, C, U1, U2, rA, rB, rZ, rC, rU1, rU2));
    ans = SR::add(ans, asym23_role<SR>(B, A, Z, C, U1, U2, rB, rA, rZ, rC, rU1, rU2));
    ans = SR::add(ans, helly_pivot<SR>(Z, rZ, {&U1, &U2, &A, &B, &C}, {rU1, rU2, rA, rB, rC}));
    {
        std::vector<int32_t> sc(C.size()); for (size_t i = 0; i < C.size(); ++i) sc[i] = C[i].s;
        auto aA = active_at_points<SR>(sc, A, false, false);
        auto aB = active_at_points<SR>(sc, B, false, false);
        std::vector<Val> wc(C.size());
        for (size_t i = 0; i < C.size(); ++i) wc[i] = SR::mul(SR::from_w(C[i].w), SR::mul(aA[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, C, wc, rZ, rU1, rU2, rC, true));
    }
    {
        std::vector<int32_t> sa(A.size()); for (size_t i = 0; i < A.size(); ++i) sa[i] = A[i].s;
        auto aC = active_at_points<SR>(sa, C, true, false);
        auto aB = active_at_points<SR>(sa, B, false, false);
        std::vector<Val> wa(A.size());
        for (size_t i = 0; i < A.size(); ++i) wa[i] = SR::mul(SR::from_w(A[i].w), SR::mul(aC[i], aB[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, A, wa, rZ, rU1, rU2, rA, true));
    }
    {
        std::vector<int32_t> sb(B.size()); for (size_t i = 0; i < B.size(); ++i) sb[i] = B[i].s;
        auto aC = active_at_points<SR>(sb, C, true, false);
        auto aA = active_at_points<SR>(sb, A, true, false);
        std::vector<Val> wb(B.size());
        for (size_t i = 0; i < B.size(); ++i) wb[i] = SR::mul(SR::from_w(B[i].w), SR::mul(aC[i], aA[i]));
        ans = SR::add(ans, c4_role<SR>(Z, raw_w_sr<SR>(Z), U1, U2, B, wb, rZ, rU1, rU2, rB, true));
    }
    ans = SR::add(ans, chain23_role<SR>(Z, B, A, C, U1, U2, rZ, rB, rA, rC, rU1, rU2));
    ans = SR::add(ans, chain23_role<SR>(Z, A, B, C, U1, U2, rZ, rA, rB, rC, rU1, rU2));
    ans = SR::add(ans, z3b2<SR>(Z, U1, U2, C, B, A));
    ans = SR::add(ans, z3b2<SR>(Z, U1, U2, C, A, B));
    return ans;
}

template <typename SR>
static inline typename SR::Val solve_k33_minus_e_family_sr(const std::vector<Iv>& U, const std::vector<Iv>& A1, const std::vector<Iv>& A2,
                                                           const std::vector<Iv>& B1, const std::vector<Iv>& B2, const std::vector<Iv>& V,
                                                           bool chord_a, bool chord_b) {
    using Val = typename SR::Val;
    if (U.empty() || A1.empty() || A2.empty() || B1.empty() || B2.empty() || V.empty()) return SR::zero();
    const int rU = 0, rA1 = 1, rA2 = 2, rB1 = 3, rB2 = 4, rV = 5;
    Val ans = SR::zero();

    auto mid_pivot = [&](const std::vector<Iv>& P, int rP, const std::vector<Iv>& P2, int rP2,
                         const std::vector<Iv>& End, int rEnd,
                         const std::vector<Iv>& Q1, int rQ1, const std::vector<Iv>& Q2, int rQ2,
                         const std::vector<Iv>& Far, int rFar, bool has_chord) -> Val {
        if (has_chord) {
            std::vector<int32_t> ep(P.size()); for (size_t i = 0; i < P.size(); ++i) ep[i] = P[i].e;
            auto aEnd = active_at_points<SR>(ep, End, false, rEnd > rP);
            auto aP2  = active_at_points<SR>(ep, P2, false, rP2 > rP);
            std::vector<Val> pw(P.size());
            for (size_t i = 0; i < P.size(); ++i) pw[i] = SR::mul(SR::from_w(P[i].w), SR::mul(aEnd[i], aP2[i]));
            return c4_role<SR>(P, pw, Q1, Q2, Far, raw_w_sr<SR>(Far), rP, rQ1, rQ2, rFar, false);
        }
        return asym23_role<SR>(P, P2, Far, End, Q1, Q2, rP, rP2, rFar, rEnd, rQ1, rQ2);
    };
    ans = SR::add(ans, mid_pivot(A1, rA1, A2, rA2, U, rU, B1, rB1, B2, rB2, V, rV, chord_a));
    ans = SR::add(ans, mid_pivot(A2, rA2, A1, rA1, U, rU, B1, rB1, B2, rB2, V, rV, chord_a));
    ans = SR::add(ans, mid_pivot(B1, rB1, B2, rB2, V, rV, A1, rA1, A2, rA2, U, rU, chord_b));
    ans = SR::add(ans, mid_pivot(B2, rB2, B1, rB1, V, rV, A1, rA1, A2, rA2, U, rU, chord_b));

    auto end_pivot = [&](const std::vector<Iv>& End, int rEnd,
                         const std::vector<Iv>& X1, int rX1, const std::vector<Iv>& X2, int rX2,
                         const std::vector<Iv>& Y1, int rY1, const std::vector<Iv>& Y2, int rY2,
                         const std::vector<Iv>& Far, int rFar, bool chord_y) -> Val {
        Val sub = helly_pivot<SR>(End, rEnd, {&X1, &X2, &Y1, &Y2, &Far}, {rX1, rX2, rY1, rY2, rFar});
        {
            std::vector<int32_t> sy1(Y1.size()); for (size_t i = 0; i < Y1.size(); ++i) sy1[i] = Y1[i].s;
            auto aY2 = active_at_points<SR>(sy1, Y2, rY2 < rY1, false);
            auto aF  = active_at_points<SR>(sy1, Far, rFar < rY1, false);
            std::vector<Val> wy1(Y1.size());
            for (size_t i = 0; i < Y1.size(); ++i) wy1[i] = SR::mul(SR::from_w(Y1[i].w), SR::mul(aY2[i], aF[i]));
            sub = SR::add(sub, c4_role<SR>(End, raw_w_sr<SR>(End), X1, X2, Y1, wy1, rEnd, rX1, rX2, rY1, true));
        }
        {
            std::vector<int32_t> sy2(Y2.size()); for (size_t i = 0; i < Y2.size(); ++i) sy2[i] = Y2[i].s;
            auto aY1 = active_at_points<SR>(sy2, Y1, rY1 < rY2, false);
            auto aF  = active_at_points<SR>(sy2, Far, rFar < rY2, false);
            std::vector<Val> wy2(Y2.size());
            for (size_t i = 0; i < Y2.size(); ++i) wy2[i] = SR::mul(SR::from_w(Y2[i].w), SR::mul(aY1[i], aF[i]));
            sub = SR::add(sub, c4_role<SR>(End, raw_w_sr<SR>(End), X1, X2, Y2, wy2, rEnd, rX1, rX2, rY2, true));
        }
        if (!chord_y) {
            sub = SR::add(sub, chain23_role<SR>(End, Y1, Y2, Far, X1, X2, rEnd, rY1, rY2, rFar, rX1, rX2));
            sub = SR::add(sub, chain23_role<SR>(End, Y2, Y1, Far, X1, X2, rEnd, rY2, rY1, rFar, rX1, rX2));
            sub = SR::add(sub, z3b2<SR>(End, X1, X2, Far, Y1, Y2));
            sub = SR::add(sub, z3b2<SR>(End, X1, X2, Far, Y2, Y1));
        }
        {
            std::vector<int32_t> sf(Far.size()); for (size_t i = 0; i < Far.size(); ++i) sf[i] = Far[i].s;
            auto aY1 = active_at_points<SR>(sf, Y1, rY1 < rFar, false);
            auto aY2 = active_at_points<SR>(sf, Y2, rY2 < rFar, false);
            std::vector<Val> wf(Far.size());
            for (size_t i = 0; i < Far.size(); ++i) wf[i] = SR::mul(SR::from_w(Far[i].w), SR::mul(aY1[i], aY2[i]));
            sub = SR::add(sub, c4_role<SR>(End, raw_w_sr<SR>(End), X1, X2, Far, wf, rEnd, rX1, rX2, rFar, true));
        }
        {
            auto wX1 = c4_role_per_a<SR>(X1, raw_w_sr<SR>(X1), Y1, Y2, Far, raw_w_sr<SR>(Far), rX1, rY1, rY2, rFar, true);
            sub = SR::add(sub, ordered_pair_active<SR>(End, raw_w_sr<SR>(End), rEnd, X1, wX1, rX1, X2, raw_w_sr<SR>(X2), rX2));
            auto wX2 = c4_role_per_a<SR>(X2, raw_w_sr<SR>(X2), Y1, Y2, Far, raw_w_sr<SR>(Far), rX2, rY1, rY2, rFar, true);
            sub = SR::add(sub, ordered_pair_active<SR>(End, raw_w_sr<SR>(End), rEnd, X2, wX2, rX2, X1, raw_w_sr<SR>(X1), rX1));
        }
        return sub;
    };
    ans = SR::add(ans, end_pivot(U, rU, A1, rA1, A2, rA2, B1, rB1, B2, rB2, V, rV, chord_b));
    ans = SR::add(ans, end_pivot(V, rV, B1, rB1, B2, rB2, A1, rA1, A2, rA2, U, rU, chord_a));
    return ans;
}

} // namespace sf_sr

// 1. Subtraction-Free Tropical (max, +): Diamond (K4 - e)
static inline TropVal diamond_trop_exact(const std::array<std::vector<Iv>, 4>& raw) {
    std::array<std::vector<Iv>, 4> R;
    for (int k = 0; k < 4; ++k) {
        R[k] = sf_sr::consolidate_for_trop_iv(raw[k]);
        if (R[k].empty()) return TropVal{false, 0};
    }
    using SR = sf_sr::Trop128SR;
    auto w0 = sf_sr::raw_w_sr<SR>(R[0]), w2 = sf_sr::raw_w_sr<SR>(R[2]);
    auto ans = SR::add(
        SR::add(sf_sr::c4_role<SR>(R[0], w0, R[1], R[3], R[2], w2, 0, 1, 3, 2),
                sf_sr::c4_role<SR>(R[2], w2, R[1], R[3], R[0], w0, 2, 1, 3, 0)),
        SR::add(sf_sr::helly_pivot<SR>(R[1], 1, {&R[0], &R[2], &R[3]}, {0, 2, 3}),
                sf_sr::helly_pivot<SR>(R[3], 3, {&R[0], &R[1], &R[2]}, {0, 1, 2})));
    return tv_to_i64(ans);
}

// 2. Subtraction-Free Tropical (max, +): K_{2,3}
static inline TropVal k23_trop_exact(const std::array<std::vector<Iv>, 5>& raw) {
    std::array<std::vector<Iv>, 5> R;
    for (int k = 0; k < 5; ++k) {
        R[k] = sf_sr::consolidate_for_trop_iv(raw[k]);
        if (R[k].empty()) return TropVal{false, 0};
    }
    using SR = sf_sr::Trop128SR;
    auto ans = SR::zero();
    ans = SR::add(ans, sf_sr::k13_role_sr<SR>(R[0], R[2], R[3], R[4], R[1], 0, 2, 3, 4, 1));
    ans = SR::add(ans, sf_sr::k13_role_sr<SR>(R[1], R[2], R[3], R[4], R[0], 1, 2, 3, 4, 0));
    ans = SR::add(ans, sf_sr::k23_br_sr<SR>(R[2], R[0], R[1], R[3], R[4], 2, 0, 1, 3, 4));
    ans = SR::add(ans, sf_sr::k23_br_sr<SR>(R[3], R[0], R[1], R[2], R[4], 3, 0, 1, 2, 4));
    ans = SR::add(ans, sf_sr::k23_br_sr<SR>(R[4], R[0], R[1], R[2], R[3], 4, 0, 1, 2, 3));
    return tv_to_i64(ans);
}

// 3. Subtraction-Free Tropical (max, +): Open #1 (K_{3,3} - e)
static inline TropVal open1_k33e_trop_exact(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<Iv>, 6> R;
    for (int k = 0; k < 6; ++k) {
        R[k] = sf_sr::consolidate_for_trop_iv(raw[k]);
        if (R[k].empty()) return TropVal{false, 0};
    }
    return tv_to_i64(sf_sr::solve_k33_minus_e_family_sr<sf_sr::Trop128SR>(R[0], R[1], R[2], R[3], R[4], R[5], false, false));
}

// 4. Subtraction-Free Tropical (max, +): Open #4 ((P3 + K1) vee bar{K2})
static inline TropVal open4_p3k1_trop_exact(const std::array<std::vector<Iv>, 6>& raw) {
    std::array<std::vector<Iv>, 6> R;
    for (int k = 0; k < 6; ++k) {
        R[k] = sf_sr::consolidate_for_trop_iv(raw[k]);
        if (R[k].empty()) return TropVal{false, 0};
    }
    return tv_to_i64(sf_sr::solve_p3_k1_join_sr<sf_sr::Trop128SR>(R[0], R[1], R[2], R[3], R[4], R[5], false));
}

// ============================================================================
// DuckDB C++ Table Function / Columnar Ingestion Helper API
// ============================================================================
struct DuckDBColumnarInput {
    std::unordered_map<int32_t, int> grp_to_idx;
    std::vector<GroupData> groups;

    void reserve(size_t est_groups) {
        grp_to_idx.reserve(est_groups);
        groups.reserve(est_groups);
    }

    inline void add_row(int32_t grp_id, int32_t s, int32_t e, int64_t w, int8_t role4, int32_t row_id) {
        if (e <= s || role4 < 0 || role4 >= 4) return;
        auto it = grp_to_idx.find(grp_id);
        int gi = 0;
        if (it == grp_to_idx.end()) {
            gi = (int)groups.size();
            grp_to_idx[grp_id] = gi;
            GroupData gd;
            gd.grp_id = grp_id;
            groups.push_back(std::move(gd));
        } else {
            gi = it->second;
        }
        auto& g = groups[gi];
        g.total_n++;
        int64_t diff = (int64_t)e - (int64_t)s;
        if (diff > g.max_dur) g.max_dur = diff;
        g.r4[(int)role4].push_back(Iv{s, e, row_id, w});
    }

    void finalize() {
        std::sort(groups.begin(), groups.end(), [](const GroupData& a, const GroupData& b) {
            return a.grp_id < b.grp_id;
        });
    }
};

struct BatchSolveOutput {
    std::vector<int32_t> grp_ids;
    std::vector<__int128> c4_counts;
    std::vector<TropVal> trop_max;
    __int128 total_c4 = 0;
    TropVal global_trop;
    uint64_t c4_hash = 1469598103934665603ULL;
    uint64_t trop_hash = 1469598103934665603ULL;
    int active_c4_groups = 0;
    double core_wall_ms = 0.0;
};

static inline BatchSolveOutput solve_c4_batch(const std::vector<GroupData>& groups, bool pure_mode,
                                              int n_threads, const CostModelParams& params = CostModelParams{},
                                              bool count_only = false) {
    BatchSolveOutput out;
    out.grp_ids.resize(groups.size());
    for (size_t i = 0; i < groups.size(); ++i) out.grp_ids[i] = groups[i].grp_id;
    out.core_wall_ms = run_mt_wall(groups, pure_mode, params, n_threads, out.c4_counts, out.trop_max, count_only);
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        out.total_c4 = checked_add_i128(out.total_c4, out.c4_counts[gi]);
        if (out.c4_counts[gi] > 0) {
            out.active_c4_groups++;
            uint64_t lo = (uint64_t)out.c4_counts[gi];
            uint64_t hi = (uint64_t)(out.c4_counts[gi] >> 64);
            out.c4_hash ^= (uint64_t)groups[gi].grp_id; out.c4_hash *= 1099511628211ULL;
            out.c4_hash ^= lo; out.c4_hash *= 1099511628211ULL;
            out.c4_hash ^= hi; out.c4_hash *= 1099511628211ULL;
            if (!count_only) {
                if (!out.trop_max[gi].ok) die("solve_c4_batch: c4>0 but trop not ok");
                out.global_trop = tv_max(out.global_trop, out.trop_max[gi]);
                out.trop_hash ^= (uint64_t)groups[gi].grp_id; out.trop_hash *= 1099511628211ULL;
                out.trop_hash ^= (uint64_t)out.trop_max[gi].val; out.trop_hash *= 1099511628211ULL;
            }
        }
    }
    return out;
}

} // namespace cyclicfaq_v3
