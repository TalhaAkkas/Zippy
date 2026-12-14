// Zippy v1.0 reference implementation in C++ (spec: ZIPPY-V10-SPEC.md).
// Produces byte-identical files to zippy10.py for the same settings.
//
//   zippy10 c [-m MC] [-s STRIDE|auto|sample] [-q] in out   compress
//   zippy10 d in out                                          decompress
//   MC: 2,3,4,6 or 0 (= try all four, default).  STRIDE: 0,1,2,4; "auto" (default) = try all
//   with MC 3 like the Python encoder; "sample" = pick the stride on the first 1 MiB only.
// Build: g++ -O2 -std=c++17 -o zippy10 zippy10.cpp
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <queue>
#include <tuple>
#include <unordered_map>
#include <algorithm>
#include <stdexcept>
#include <chrono>

typedef unsigned __int128 u128;
static const uint64_t TOP = 1ULL << 56;

// ---------------- range coder (spec section 3) ----------------
struct Encoder {
    u128 low = 0; uint64_t range = ~0ULL; uint8_t cache = 0; uint64_t pending = 1;
    std::vector<uint8_t> out;
    void shift() {
        if (low < ((u128)0xFF << 56) || low > (u128)~0ULL) {
            unsigned carry = (unsigned)(low >> 64);
            unsigned c = cache;
            while (pending) { out.push_back((uint8_t)(c + carry)); c = 0xFF; pending--; }
            cache = (uint8_t)((low >> 56) & 0xFF);
        }
        pending++;
        low = (low << 8) & (u128)~0ULL;
    }
    void encode(uint64_t cum, uint64_t freq, uint64_t tot) {
        uint64_t r = range / tot;
        low += (u128)r * cum; range = r * freq;
        while (range < TOP) { range <<= 8; shift(); }
    }
    std::vector<uint8_t> finish() {
        for (int i = 0; i < 9; i++) shift();
        return std::vector<uint8_t>(out.begin() + 1, out.end());
    }
};
struct Decoder {
    const uint8_t* buf; size_t n, pos; uint64_t range = ~0ULL, code = 0, r = 0;
    Decoder(const uint8_t* b, size_t len, size_t p) : buf(b), n(len), pos(p) {
        for (int i = 0; i < 8; i++) code = (code << 8) | byte();
    }
    uint64_t byte() { uint64_t b = pos < n ? buf[pos] : 0; pos++; return b; }
    uint64_t target(uint64_t tot) { r = range / tot; uint64_t t = code / r; return t < tot - 1 ? t : tot - 1; }
    void consume(uint64_t cum, uint64_t freq) {
        code -= r * cum; range = r * freq;
        while (range < TOP) { range <<= 8; code = (code << 8) | byte(); }
    }
};

// ---------------- adaptive model with Fenwick tree ----------------
struct Model {
    static const uint32_t INC = 24, LIMIT = 1u << 24;
    size_t n, size; std::vector<uint32_t> f; std::vector<uint64_t> tree; uint64_t total = 0;
    Model(size_t nrules) : n(257 + nrules) {
        size = 1; while (size < n) size <<= 1;
        f.assign(n, 0); for (int i = 0; i < 257; i++) f[i] = 1;
        rebuild();
    }
    void rebuild() {
        tree.assign(size + 1, 0);
        for (size_t i = 1; i <= n; i++) tree[i] = f[i - 1];
        for (size_t i = 1; i <= size; i++) { size_t j = i + (i & (~i + 1)); if (j <= size) tree[j] += tree[i]; }
        total = 0; for (auto v : f) total += v;
    }
    uint64_t cum(size_t s) const { uint64_t c = 0; for (size_t i = s; i; i -= i & (~i + 1)) c += tree[i]; return c; }
    void add(size_t s, uint32_t d) {
        for (size_t i = s + 1; i <= size; i += i & (~i + 1)) tree[i] += d;
        f[s] += d; total += d;
        if (total > LIMIT) { for (auto& v : f) v = (v + 1) >> 1; rebuild(); }
    }
    void put(Encoder& e, size_t s) { e.encode(cum(s), f[s], total); add(s, INC); }
    size_t get(Decoder& d) {
        uint64_t t = d.target(total);
        size_t pos = 0; uint64_t rem = t;
        for (size_t step = size; step; step >>= 1) {
            size_t nx = pos + step;
            if (nx <= size && tree[nx] <= rem) { pos = nx; rem -= tree[nx]; }
        }
        if (pos >= n) throw std::runtime_error("corrupt stream");
        d.consume(t - rem, f[pos]); add(pos, INC);
        return pos;
    }
};

// ---------------- Re-Pair (same choices and tie-breaking as zippy10.py) ----------------
struct PairSet { int64_t cnt = 0; std::vector<int32_t> pos; };
static inline uint64_t key(int32_t a, int32_t b) { return ((uint64_t)(uint32_t)a << 32) | (uint32_t)b; }

void repair(const std::vector<uint8_t>& data, int mc, std::vector<std::pair<int32_t,int32_t>>& rules, std::vector<int32_t>& seq) {
    int32_t n = (int32_t)data.size();
    std::vector<int32_t> sym(data.begin(), data.end()), nxt(n), prv(n);
    for (int32_t i = 0; i < n; i++) { nxt[i] = i + 1; prv[i] = i - 1; }
    std::vector<uint8_t> inset(n, 0);
    std::unordered_map<uint64_t, int32_t> idx; idx.reserve(1 << 20);
    std::vector<PairSet> P;
    auto get = [&](int32_t a, int32_t b) -> int32_t {
        auto it = idx.find(key(a, b));
        if (it != idx.end()) return it->second;
        int32_t k = (int32_t)P.size(); P.emplace_back(); idx.emplace(key(a, b), k); return k;
    };
    std::vector<std::pair<int32_t,int32_t>> pairOf;  // pair ids -> (a,b)
    auto reg = [&](int32_t i) {                       // add position i to the set of its current pair
        int32_t k = get(sym[i], sym[nxt[i]]);
        if ((size_t)k >= pairOf.size()) pairOf.resize(k + 1);
        pairOf[k] = {sym[i], sym[nxt[i]]};
        P[k].pos.push_back(i); P[k].cnt++; inset[i] = 1;
        return k;
    };
    auto unreg = [&](int32_t i) -> int32_t {          // discard position i from the set of its current pair
        int32_t k = get(sym[i], sym[nxt[i]]);
        if (inset[i]) { inset[i] = 0; P[k].cnt--; }
        return k;
    };
    for (int32_t i = 0; i + 1 < n; i++) reg(i);
    typedef std::tuple<int64_t, int32_t, int32_t> HE;  // (-count, a, b), min-heap = Python heapq order
    std::priority_queue<HE, std::vector<HE>, std::greater<HE>> heap;
    for (size_t k = 0; k < P.size(); k++) if (P[k].cnt >= mc) heap.emplace(-P[k].cnt, pairOf[k].first, pairOf[k].second);
    int32_t nid = 256;
    std::vector<int32_t> done, members, touched;
    while (!heap.empty()) {
        auto [negc, a, b] = heap.top(); heap.pop();
        auto it = idx.find(key(a, b));
        int64_t c = it == idx.end() ? 0 : P[it->second].cnt;
        if (c != -negc) { if (c >= mc) heap.emplace(-c, a, b); continue; }
        int32_t pk = it->second;
        members.clear();
        for (int32_t i : P[pk].pos) if (inset[i] && sym[i] == a && nxt[i] < n && sym[nxt[i]] == b) members.push_back(i);
        std::sort(members.begin(), members.end());
        members.erase(std::unique(members.begin(), members.end()), members.end());
        done.clear();
        for (int32_t i : members) {
            if (!done.empty() && nxt[done.back()] == i && a == b) continue;
            done.push_back(i);
        }
        for (int32_t i : members) inset[i] = 0;        // the pair's whole set goes away (Python: pop / del)
        P[pk].cnt = 0; std::vector<int32_t>().swap(P[pk].pos);
        if (done.size() < 2) continue;
        touched.clear();
        for (int32_t i : done) {
            int32_t j = nxt[i], p = prv[i], q = nxt[j];
            if (p >= 0) touched.push_back(unreg(p));
            if (q < n) touched.push_back(unreg(j));
            sym[i] = nid; sym[j] = -1; nxt[i] = q;
            if (q < n) prv[q] = i;
            if (p >= 0) touched.push_back(reg(p));
            if (q < n) touched.push_back(reg(i));
        }
        rules.push_back({a, b}); nid++;
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
        for (int32_t k : touched) if (k != pk && P[k].cnt >= mc) heap.emplace(-P[k].cnt, pairOf[k].first, pairOf[k].second);
        // compact a pair list that is mostly stale, to bound memory
        for (int32_t k : touched) if (P[k].pos.size() > 64 && (int64_t)P[k].pos.size() > 4 * P[k].cnt) {
            auto& v = P[k].pos; size_t w = 0;
            for (int32_t i : v) if (inset[i] && nxt[i] < n && sym[i] == pairOf[k].first && sym[nxt[i]] == pairOf[k].second) v[w++] = i;
            v.resize(w); std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end());
        }
    }
    seq.clear();
    for (int32_t i = 0; i < n; i = nxt[i]) seq.push_back(sym[i]);
}

// ---------------- tokens + coding ----------------
static void put_varint(std::vector<uint8_t>& o, uint64_t v) {
    while (true) { uint8_t b = v & 0x7F; v >>= 7; if (v) o.push_back(b | 0x80); else { o.push_back(b); return; } }
}
static uint64_t get_varint(const std::vector<uint8_t>& b, size_t& pos) {
    uint64_t v = 0; int sh = 0;
    while (true) {
        if (pos >= b.size() || sh > 63) throw std::runtime_error("bad varint");
        uint8_t x = b[pos++]; if (sh == 63 && (x & 0x7E)) throw std::runtime_error("bad varint");   // value >= 2^64
        v |= (uint64_t)(x & 0x7F) << sh; sh += 7; if (!(x & 0x80)) return v;
    }
}

std::vector<uint8_t> encode_body(const std::vector<std::pair<int32_t,int32_t>>& rules, const std::vector<int32_t>& seq) {
    std::vector<int32_t> newid(rules.size(), -1); std::vector<uint32_t> toks; toks.reserve(seq.size() * 2);
    int32_t B = 0; std::vector<int32_t> st;
    for (int32_t s0 : seq) {
        st.push_back(s0);
        while (!st.empty()) {
            int32_t s = st.back(); st.pop_back();
            if (s < 256) toks.push_back(s + 1);
            else if (newid[s - 256] >= 0) toks.push_back(newid[s - 256]);
            else { newid[s - 256] = 257 + B++; toks.push_back(0); st.push_back(rules[s - 256].second); st.push_back(rules[s - 256].first); }
        }
    }
    std::vector<uint8_t> body; put_varint(body, B);
    Encoder e; Model m(B); size_t k = 257;
    for (uint32_t t : toks) { m.put(e, t); if (t == 0) { m.add(k, Model::INC); k++; } }
    auto z = e.finish(); body.insert(body.end(), z.begin(), z.end());
    return body;
}

static std::vector<uint8_t> delta(const std::vector<uint8_t>& d, int s) {
    std::vector<uint8_t> o(d.size());
    for (size_t i = 0; i < d.size(); i++) o[i] = (uint8_t)(d[i] - (i >= (size_t)s ? d[i - s] : 0));
    return o;
}

std::vector<uint8_t> compress_fixed(const std::vector<uint8_t>& data, int mc, int stride) {
    std::vector<uint8_t> src = stride ? delta(data, stride) : data, best;
    std::vector<int> mcs = mc ? std::vector<int>{mc} : std::vector<int>{2, 3, 4, 6};
    for (int m : mcs) {
        std::vector<std::pair<int32_t,int32_t>> rules; std::vector<int32_t> seq;
        repair(src, m, rules, seq);
        auto body = encode_body(rules, seq);
        if (best.empty() || body.size() < best.size()) best.swap(body);
    }
    std::vector<uint8_t> out = {'Z', 'P', '1', '0'};
    if (best.size() >= data.size()) {
        out.push_back(0); put_varint(out, data.size()); out.insert(out.end(), data.begin(), data.end()); return out;
    }
    out.push_back((uint8_t)(1 + stride)); put_varint(out, data.size());
    out.insert(out.end(), best.begin(), best.end()); return out;
}

int pick_stride(const std::vector<uint8_t>& data) {
    int bs = 0; size_t bl = SIZE_MAX;
    for (int s : {0, 1, 2, 4}) { size_t l = compress_fixed(data, 3, s).size(); if (l < bl) { bl = l; bs = s; } }
    return bs;
}

std::vector<uint8_t> decompress(const std::vector<uint8_t>& buf, uint64_t max_out = ~0ULL) {   // max_out: caller's output limit
    if (buf.size() < 6 || memcmp(buf.data(), "ZP10", 4)) throw std::runtime_error("bad magic");
    int kind = buf[4]; size_t pos = 5;
    if (!(kind == 0 || kind == 1 || kind == 2 || kind == 3 || kind == 5)) throw std::runtime_error("bad kind");
    uint64_t n = get_varint(buf, pos);
    if (n > max_out) throw std::runtime_error("output limit exceeded");
    if (kind == 0) {
        if (buf.size() - pos < n) throw std::runtime_error("truncated");
        return std::vector<uint8_t>(buf.begin() + pos, buf.begin() + pos + n);
    }
    uint64_t B = get_varint(buf, pos);
    if (B > (1ULL << 31) || B > (n ? n - 1 : 0)) throw std::runtime_error("bad B");   // n bytes need at most n - 1 binary rules
    Decoder d(buf.data(), buf.size(), pos); Model m(B);
    std::vector<uint8_t> out; out.reserve(std::min<uint64_t>(n, 1ULL << 26));   // n comes from the file: do not trust it for allocation
    size_t nsym = 257 + B;
    std::vector<uint64_t> off(nsym, 0), len(nsym, 0);    // branch k: bytes out[off, off+len)
    std::vector<std::pair<uint64_t, bool>> st;             // open definitions: (start offset, left child seen)
    std::vector<uint32_t> stk;                             // branch index of each open definition
    size_t k = 257;
    while (out.size() < n) {
        size_t t = m.get(d);
        if (d.pos > d.n) throw std::runtime_error("stream ends early");   // a valid stream never reads past its end
        if (t == 0) {
            if (k >= nsym) throw std::runtime_error("more NEW tokens than B");
            m.add(k, Model::INC); st.push_back({out.size(), false}); stk.push_back((uint32_t)k); k++; continue;
        }
        if (t <= 256) out.push_back((uint8_t)(t - 1));
        else {
            if (t >= k || len[t] == 0) throw std::runtime_error("reference to an undefined branch");   // len 0 = definition still open
            size_t o = off[t], l = len[t], cur = out.size();
            if (cur + l > n) throw std::runtime_error("output too long");
            out.resize(cur + l); memcpy(out.data() + cur, out.data() + o, l);
        }
        while (!st.empty()) {
            if (!st.back().second) { st.back().second = true; break; }
            uint32_t b = stk.back(); off[b] = st.back().first; len[b] = out.size() - st.back().first;
            st.pop_back(); stk.pop_back();
        }
        if (out.size() > n) throw std::runtime_error("output too long");
    }
    if (out.size() != n || !st.empty()) throw std::runtime_error("bad stream end");
    if (kind > 1) { int s = kind - 1; for (size_t i = s; i < out.size(); i++) out[i] = (uint8_t)(out[i] + out[i - s]); }
    return out;
}

static std::vector<uint8_t> readf(const char* p) {
    FILE* f = fopen(p, "rb"); if (!f) { perror(p); exit(1); }
    std::vector<uint8_t> v; uint8_t b[1 << 16]; size_t r;
    while ((r = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + r);
    fclose(f); return v;
}
static void writef(const char* p, const std::vector<uint8_t>& v) {
    FILE* f = fopen(p, "wb"); if (!f) { perror(p); exit(1); }
    fwrite(v.data(), 1, v.size(), f); fclose(f);
}

#ifndef ZIPPY_NO_MAIN
int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: zippy10 c [-m MC] [-s STRIDE|auto|sample] [-q] in out | zippy10 d [-l MAX_OUTPUT_BYTES] in out\n"); return 2; }
    std::string mode = argv[1]; int mc = 0; std::string sopt = "auto"; bool quiet = false; uint64_t lim = ~0ULL;
    int a = 2;
    for (; a < argc - 2; a++) {
        std::string o = argv[a];
        if (o == "-m") mc = atoi(argv[++a]); else if (o == "-s") sopt = argv[++a]; else if (o == "-q") quiet = true; else if (o == "-l") lim = strtoull(argv[++a], nullptr, 10);
    }
    const char* in = argv[argc - 2]; const char* outp = argv[argc - 1];
    auto t0 = std::chrono::steady_clock::now();
    try {
        auto data = readf(in);
        std::vector<uint8_t> res;
        if (mode == "c") {
            int stride;
            if (sopt == "auto") stride = pick_stride(data);
            else if (sopt == "sample") stride = pick_stride(std::vector<uint8_t>(data.begin(), data.begin() + std::min<size_t>(data.size(), 1 << 20)));
            else stride = atoi(sopt.c_str());
            res = compress_fixed(data, mc, stride);
            if (!quiet) fprintf(stderr, "%s: %zu -> %zu (%.4f) stride %d\n", in, data.size(), res.size(), data.empty() ? 0.0 : (double)res.size() / data.size(), stride);
        } else if (mode == "d") res = decompress(data, lim);
        else { fprintf(stderr, "unknown mode\n"); return 2; }
        writef(outp, res);
    } catch (std::exception& e) { fprintf(stderr, "error: %s\n", e.what()); return 1; }
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!quiet) fprintf(stderr, "time %.3f s\n", s);
    return 0;
}
#endif
