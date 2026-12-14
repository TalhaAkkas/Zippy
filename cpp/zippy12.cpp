// Zippy v1.1 / v1.2 reference implementation in C++ (spec: ZIPPY-V11-SPEC.md, ZIPPY-V12-SPEC.md).
// Produces byte-identical files to zippy11.py / zippy12.py for the same settings.
//
//   zippy12 c [options] in out      compress (default: v1.2 = ZP12 with LIT+MIX+NARY)
//   zippy12 d in out                decompress (ZP11 or ZP12)
// options:
//   -v 11|12      container and default switches (v1.1: none of LIT/MIX/NARY; v1.2: all three)
//   +lit -lit +mix -mix +nary -nary   switch an experiment on/off (writes ZP11 when not all three are on)
//   -lb auto|1|0  last-byte context (auto = try both, as the Python encoder)
//   -copy auto|0  COPY back-references (auto = try without and with Lmin 32)
//   -s auto|0|1|2|4  delta stride (auto = v1.0 rule: try all four with Zippy v1.0 at min count 3)
//   -q            quiet
// Build: g++ -O2 -std=c++17 -ffp-contract=off -o zippy12 zippy12.cpp   (needs zippy10.cpp next to it)
// MIX uses IEEE double arithmetic and libm exp/log, as the Python code does; -ffast-math must not be used.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <queue>
#include <tuple>
#include <memory>
#include <unordered_map>
#include <algorithm>
#include <stdexcept>
#include <chrono>
#define ZIPPY_NO_MAIN
namespace z10 {
#include "zippy10.cpp"
}
using z10::Encoder; using z10::Decoder;

static const int NEWT = 0, COPYT = 257, QBASE = 258, QN = 16, BASE = QBASE + QN;
static const int F_LB = 1, F_Q = 2, F_COPY = 4, F_LIT = 8, F_MIX = 16, F_NARY = 32;
static const int MAXLEN = 32;
enum { C_REF, C_LIT, C_NEW, C_SLOT, C_COPY };
static const double LR_CLASS = 0.005, LR_LIT = 0.005;
static const int LIM_CLASS = 60, LIM_LIT = 30;

// ---------------- range coder helpers ----------------
static void ebits(Encoder& e, uint64_t v, int n) {
    while (n > 16) { n -= 16; e.encode((v >> n) & 0xFFFF, 1, 1 << 16); }
    if (n) e.encode(v & ((1ULL << n) - 1), 1, 1ULL << n);
}
static uint64_t dbits(Decoder& d, int n) {
    uint64_t v = 0;
    while (n > 16) { n -= 16; uint64_t t = d.target(1 << 16); d.consume(t, 1); v = (v << 16) | t; }
    if (n) { uint64_t t = d.target(1ULL << n); d.consume(t, 1); v = (v << n) | t; }
    return v;
}

// ---------------- entropy.Model ----------------
struct Model {
    static const uint32_t INC = 24, LIMIT = 1u << 24;
    size_t n, size; std::vector<uint32_t> f; std::vector<uint64_t> tree; uint64_t total = 0;
    Model() : n(0), size(1) {}
    Model(const std::vector<uint32_t>& init) { setup(init); }
    explicit Model(size_t nn) { setup(std::vector<uint32_t>(nn, 1)); }
    void setup(const std::vector<uint32_t>& init) {
        n = init.size(); size = 1; while (size < n) size <<= 1; f = init; rebuild();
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
        uint64_t t = d.target(total); size_t pos = 0; uint64_t rem = t;
        for (size_t step = size; step; step >>= 1) {
            size_t nx = pos + step;
            if (nx <= size && tree[nx] <= rem) { pos = nx; rem -= tree[nx]; }
        }
        if (pos >= n) throw std::runtime_error("corrupt stream");
        d.consume(t - rem, f[pos]); add(pos, INC); return pos;
    }
};

// ---------------- Freq: order-0 model blended with a last-byte context (LB) ----------------
struct Ctx {                       // calloc'd: pages that are never touched cost no memory or time
    uint32_t* f = nullptr; uint32_t* tree = nullptr; uint64_t T = 0; uint64_t d = 0;
    explicit Ctx(size_t size) {
        f = (uint32_t*)calloc(size, 4); tree = (uint32_t*)calloc(size + 1, 4);
        if (!f || !tree) throw std::bad_alloc();
    }
    ~Ctx() { free(f); free(tree); }
    Ctx(const Ctx&) = delete; Ctx& operator=(const Ctx&) = delete;
};
struct Freq {
    Model m; bool use; uint64_t alpha; std::unique_ptr<Ctx> ctx[256];
    Freq(const std::vector<uint32_t>& init, bool u, int a) : m(init), use(u), alpha(a) {}
    void enable(size_t s) { m.add(s, Model::INC); }
    Ctx& c_(int key) {
        if (!ctx[key]) ctx[key].reset(new Ctx(m.size));
        return *ctx[key];
    }
    void upd(Ctx& c, size_t s) {
        if (c.f[s] == 0) c.d++;
        c.f[s]++; c.T++;
        for (size_t i = s + 1; i <= m.size; i += i & (~i + 1)) c.tree[i]++;
        m.add(s, Model::INC);
    }
    void put(Encoder& e, size_t s, int key) {
        if (!use) { m.put(e, s); return; }
        Ctx& c = c_(key); uint64_t T0 = m.total, a = alpha * (c.d + 1), cum1 = 0;
        for (size_t i = s; i; i -= i & (~i + 1)) cum1 += c.tree[i];
        e.encode(cum1 * T0 + a * m.cum(s), (uint64_t)c.f[s] * T0 + a * m.f[s], (c.T + a) * T0);
        upd(c, s);
    }
    size_t get(Decoder& d, int key) {
        if (!use) return m.get(d);
        Ctx& c = c_(key); uint64_t T0 = m.total, a = alpha * (c.d + 1);
        uint64_t tg = d.target((c.T + a) * T0), rem = tg; size_t pos = 0, size = m.size;
        for (size_t step = size; step; step >>= 1) {
            size_t nx = pos + step;
            if (nx <= size) { uint64_t v = (uint64_t)c.tree[nx] * T0 + a * m.tree[nx]; if (v <= rem) { pos = nx; rem -= v; } }
        }
        if (pos >= m.n) throw std::runtime_error("corrupt stream");
        d.consume(tg - rem, (uint64_t)c.f[pos] * T0 + a * m.f[pos]); upd(c, pos);
        return pos;
    }
};

// ---------------- binary counters and mixer (MIX, LIT) ----------------
struct Cnt { double p; int32_t n; int32_t present; };
static inline Cnt& cp_(Cnt& e) { if (!e.present) { e.p = 0.5; e.n = 0; e.present = 1; } return e; }
static inline void cupd(Cnt& e, int bit, int limit) {
    if (e.n < limit) e.n++;
    e.p += ((double)bit - e.p) / ((double)e.n + 0.5);
}
static inline double st_(double p) {
    if (p < 1e-4) p = 1e-4; else if (p > 1 - 1e-4) p = 1 - 1e-4;
    return std::log(p / (1 - p));
}
static inline uint32_t P_(double p) {
    double x = p * 65536; int64_t v = (int64_t)x;      // Python int(): truncation
    return v < 1 ? 1 : (v > 65535 ? 65535 : (uint32_t)v);
}
static inline void ebit(Encoder& e, int bit, uint32_t P) { if (bit) e.encode(65536 - P, P, 65536); else e.encode(0, 65536 - P, 65536); }
static inline int dbit(Decoder& d, uint32_t P) {
    uint64_t t = d.target(65536);
    if (t >= 65536 - P) { d.consume(65536 - P, P); return 1; }
    d.consume(0, 65536 - P); return 0;
}
struct Mixer {
    std::vector<double> w; double lr; double xs[5]; double* cw = nullptr; double p = 0;
    Mixer(int sets, double l) : w(5 * sets, 0.3), lr(l) {}
    double mix(const double* x, int s) {
        double* ws = &w[5 * s]; double dot = 0.0;
        for (int i = 0; i < 5; i++) { xs[i] = x[i]; dot += ws[i] * x[i]; }
        dot = dot > 30 ? 30.0 : (dot < -30 ? -30.0 : dot);
        p = 1.0 / (1.0 + std::exp(-dot)); cw = ws; return p;
    }
    void update(int bit) { double e = ((double)bit - p) * lr; for (int i = 0; i < 5; i++) cw[i] += e * xs[i]; }
};

// ---------------- coder state (encoder and decoder run the same steps) ----------------
struct Frame { int64_t k; int nlen; int nch; uint64_t start; };
struct Coder {
    int flags; uint64_t Lmin; Encoder* ec; Decoder* dc;
    bool lb, lit, mixf, nary, q, cp;
    std::unique_ptr<Freq> fref, fbyte, fmain; Model mslot, mlen, mL, mD;
    // class counters
    Cnt c0[5][6][6], c1[5][256], c2[5][4][4][6], c3[5][4];
    std::unique_ptr<Mixer> cmix, lmix; int h1 = 5, h2 = 5;
    // literal counters
    Cnt l0[256], l1[256][256]; std::unique_ptr<Cnt, void(*)(void*)> l2{nullptr, free}; std::unordered_map<uint32_t, Cnt> l3;
    std::vector<int64_t> queue; int64_t k, kmax; uint64_t done = 0; std::vector<Frame> stack;
    std::vector<uint8_t> out; std::vector<uint64_t> off, len;
    Coder(uint64_t B, int fl, int alpha, uint64_t lm, Encoder* e, Decoder* d) : flags(fl), Lmin(lm), ec(e), dc(d) {
        lb = flags & F_LB; lit = flags & F_LIT; mixf = flags & F_MIX; nary = flags & F_NARY; q = flags & F_Q; cp = flags & F_COPY;
        if (mixf) {
            fref.reset(new Freq(std::vector<uint32_t>(std::max<uint64_t>(1, B), 0), lb, alpha));
            if (!lit) fbyte.reset(new Freq(std::vector<uint32_t>(256, 1), lb, alpha));
            mslot = Model((size_t)QN);
            memset(c0, 0, sizeof c0); memset(c1, 0, sizeof c1); memset(c2, 0, sizeof c2); memset(c3, 0, sizeof c3);
            cmix.reset(new Mixer(20, LR_CLASS));
        } else {
            std::vector<uint32_t> init; init.reserve(BASE + B);
            init.push_back(1);
            if (lit) { init.push_back(1); for (int i = 1; i < 256; i++) init.push_back(0); }
            else for (int i = 0; i < 256; i++) init.push_back(1);
            init.push_back(cp ? 1 : 0);
            for (int i = 0; i < QN; i++) init.push_back(q ? 1 : 0);
            for (uint64_t i = 0; i < B; i++) init.push_back(0);
            fmain.reset(new Freq(init, lb, alpha));
        }
        if (lit) {
            memset(l0, 0, sizeof l0); memset(l1, 0, sizeof l1);
            if (mixf) { l2.reset((Cnt*)calloc(1u << 24, sizeof(Cnt))); if (!l2) throw std::bad_alloc(); l3.reserve(1 << 16); lmix.reset(new Mixer(8, LR_LIT)); }
        }
        if (nary) mlen = Model((size_t)(MAXLEN - 1));
        mL = Model((size_t)48); mD = Model((size_t)48);
        k = BASE; kmax = BASE + (int64_t)B; off.assign(B, 0); len.assign(B, 0);
    }
    uint32_t h() const {
        size_t n = out.size(); uint32_t v = 0;
        for (size_t i = n >= 4 ? n - 4 : 0; i < n; i++) v = (v << 8) | out[i];
        return v;
    }
    void num(Model& m, uint64_t v) {
        int nb = 0; while ((v >> nb) && nb < 64) nb++;
        m.put(*ec, nb); if (nb > 1) ebits(*ec, v - (1ULL << (nb - 1)), nb - 1);
    }
    uint64_t gnum(Model& m) {
        size_t nb = m.get(*dc);
        return nb <= 1 ? nb : (1ULL << (nb - 1)) + dbits(*dc, (int)nb - 1);
    }
    void touch(int64_t t) {
        if (!q) return;
        auto it = std::find(queue.begin(), queue.end(), t);
        if (it != queue.end()) queue.erase(it);
        queue.insert(queue.begin(), t);
        if (queue.size() > (size_t)QN) queue.pop_back();
    }
    int qindex(int64_t t) const {
        for (size_t i = 0; i < queue.size(); i++) if (queue[i] == t) return (int)i;
        return -1;
    }
    int litc(int byte) {           // byte < 0: decode
        uint32_t hh = h(); uint32_t c1v = hh & 255, c2v = hh & 0xFFFF, c3v = hh & 0xFFFFFF; int node = 1;
        for (int i = 0; i < 8; i++) {
            Cnt* es[4]; int ne; double p;
            if (mixf) {
                es[0] = &cp_(l0[node]); es[1] = &cp_(l1[c1v][node]); es[2] = &cp_(l2.get()[(c2v << 8) | node]);
                es[3] = &cp_(l3[(c3v << 8) | (uint32_t)node]); ne = 4;
                double x[5] = {st_(es[0]->p), st_(es[1]->p), st_(es[2]->p), st_(es[3]->p), 0.3};
                p = lmix->mix(x, i);
            } else {
                Cnt& e1 = l1[c1v][node]; bool had = e1.present; Cnt& e0 = cp_(l0[node]);
                if (!had) { e1.p = e0.p; e1.n = 0; e1.present = 1; }
                es[0] = &e0; es[1] = &e1; ne = 2;
                p = e1.n >= 2 ? e1.p : (e0.p + e1.p) / 2;
            }
            uint32_t P = P_(p); int bit;
            if (byte >= 0) { bit = (byte >> (7 - i)) & 1; ebit(*ec, bit, P); }
            else bit = dbit(*dc, P);
            if (mixf) lmix->update(bit);
            for (int j = 0; j < ne; j++) cupd(*es[j], bit, LIM_LIT);
            node = node * 2 + bit;
        }
        return node - 256;
    }
    int cls(int c) {               // c < 0: decode
        bool avail[5] = {done > 0, true, k < kmax, q && !queue.empty(), cp && stack.empty()};
        int d = (int)std::min<size_t>(stack.size(), 3);
        int fill = stack.empty() ? 3 : std::min(stack.back().nch, 2);
        int lbv = h() & 255, res = -1;
        for (int idx = 0; idx < 5; idx++) {
            if (!avail[idx]) continue;
            bool later = false; for (int j = idx + 1; j < 5; j++) later |= avail[j];
            if (!later) { res = idx; break; }
            Cnt* es[4] = {&cp_(c0[idx][h1][h2]), &cp_(c1[idx][lbv]), &cp_(c2[idx][d][fill][h1]), &cp_(c3[idx][d])};
            double x[5] = {st_(es[0]->p), st_(es[1]->p), st_(es[2]->p), st_(es[3]->p), 0.3};
            uint32_t P = P_(cmix->mix(x, idx * 4 + d)); int bit;
            if (c >= 0) { bit = c == idx ? 1 : 0; ebit(*ec, bit, P); } else bit = dbit(*dc, P);
            cmix->update(bit);
            for (int j = 0; j < 4; j++) cupd(*es[j], bit, LIM_CLASS);
            if (bit) { res = idx; break; }
        }
        if (res < 0) throw std::runtime_error("no class");
        h2 = h1; h1 = res;
        return res;
    }
    void encode_tok(int64_t tok, uint64_t cd = 0, uint64_t cl = 0, int nlen = 2) {
        int key = h() & 255;
        if (mixf) {
            int c;
            if (tok == NEWT) c = C_NEW; else if (tok == COPYT) c = C_COPY; else if (tok <= 256) c = C_LIT;
            else if (q && qindex(tok) >= 0) c = C_SLOT; else c = C_REF;
            cls(c);
            if (c == C_LIT) { if (lit) litc((int)tok - 1); else fbyte->put(*ec, tok - 1, key); }
            else if (c == C_REF) fref->put(*ec, tok - BASE, key);
            else if (c == C_SLOT) mslot.put(*ec, qindex(tok));
        } else {
            int64_t s; int qi;
            if (lit && tok >= 1 && tok <= 256) s = 1;
            else if (tok >= BASE && q && (qi = qindex(tok)) >= 0) s = QBASE + qi;
            else s = tok;
            fmain->put(*ec, s, key);
            if (lit && s == 1) litc((int)tok - 1);
        }
        if (tok == NEWT && nary) mlen.put(*ec, nlen - 2);
        if (tok == COPYT) { num(mD, cd - 1); num(mL, cl - Lmin); }
        after(tok, cd, cl, nlen);
    }
    void decode_tok() {
        int key = h() & 255; int64_t tok; uint64_t cd = 0, cl = 0; int nlen = 2;
        if (mixf) {
            int c = cls(-1);
            if (c == C_LIT) tok = 1 + (lit ? litc(-1) : (int64_t)fbyte->get(*dc, key));
            else if (c == C_REF) tok = BASE + (int64_t)fref->get(*dc, key);
            else if (c == C_SLOT) { size_t i = mslot.get(*dc); if (i >= queue.size()) throw std::runtime_error("bad slot"); tok = queue[i]; }
            else if (c == C_NEW) tok = NEWT; else tok = COPYT;
        } else {
            int64_t s = (int64_t)fmain->get(*dc, key);
            if (lit && s == 1) tok = 1 + litc(-1);
            else if (s >= QBASE && s < BASE) { if ((size_t)(s - QBASE) >= queue.size()) throw std::runtime_error("bad slot"); tok = queue[s - QBASE]; }
            else tok = s;
        }
        if (tok == NEWT && nary) nlen = (int)mlen.get(*dc) + 2;
        if (tok == COPYT) {
            if (!cp) throw std::runtime_error("COPY not enabled");
            cd = gnum(mD) + 1; cl = gnum(mL) + Lmin;
        }
        after(tok, cd, cl, nlen);
    }
    void after(int64_t tok, uint64_t cd, uint64_t cl, int nlen) {
        if (tok == NEWT) {
            if (k >= kmax) throw std::runtime_error("more NEW tokens than B");
            if (mixf) fref->enable(k - BASE); else fmain->enable(k);
            stack.push_back({k, nlen, 0, out.size()}); k++; return;
        }
        if (tok == COPYT) {
            if (!stack.empty()) throw std::runtime_error("COPY inside a definition");
            if (cd > out.size()) throw std::runtime_error("copy before start");
            size_t st = out.size() - cd;
            for (uint64_t i = 0; i < cl; i++) out.push_back(out[st + i]);
            return;
        }
        int64_t t = tok;
        if (t >= 1 && t <= 256) out.push_back((uint8_t)(t - 1));
        else {
            if (t < BASE || t >= k || len[t - BASE] == 0) throw std::runtime_error("undefined node");
            size_t o = off[t - BASE], l = len[t - BASE], cur = out.size();
            out.resize(cur + l); memcpy(out.data() + cur, out.data() + o, l);
            touch(t);
        }
        while (!stack.empty()) {
            Frame& fr = stack.back(); fr.nch++;
            if (fr.nch < fr.nlen) break;
            off[fr.k - BASE] = fr.start; len[fr.k - BASE] = out.size() - fr.start; t = fr.k;
            stack.pop_back(); done++; touch(t);
        }
    }
};

// ---------------- COPY: greedy LZ77 parse (seq: bytes, or -2-k for copy k) ----------------
struct Chain { int32_t pos[17]; uint8_t n = 0; };
static void lz_parse(const std::vector<uint8_t>& src, size_t Lmin, std::vector<int32_t>& seq, std::vector<std::pair<uint64_t,uint64_t>>& copies) {
    const size_t K = 8, CH = 16; size_t n = src.size();
    std::unordered_map<uint64_t, uint32_t> table; std::vector<Chain> pool; table.reserve(n / 4 + 16);
    auto k8 = [&](size_t p) { uint64_t v; memcpy(&v, &src[p], 8); return v; };
    auto ins = [&](size_t p) {
        if (p + K <= n) {
            auto it = table.find(k8(p));
            if (it == table.end()) { table.emplace(k8(p), (uint32_t)pool.size()); pool.emplace_back(); pool.back().pos[0] = (int32_t)p; pool.back().n = 1; }
            else {
                Chain& c = pool[it->second]; c.pos[c.n++] = (int32_t)p;
                if (c.n > CH) { memmove(c.pos, c.pos + 1, CH * sizeof(int32_t)); c.n = CH; }
            }
        }
    };
    size_t i = 0;
    while (i < n) {
        size_t best = 0, bpos = 0;
        if (i + Lmin <= n) {
            auto it = table.find(k8(i));
            if (it != table.end()) {
                Chain& c = pool[it->second];
                for (int z = c.n - 1; z >= 0; z--) {
                    size_t j = c.pos[z];
                    if (memcmp(&src[j], &src[i], Lmin)) continue;
                    size_t L = Lmin; while (i + L < n && src[j + L] == src[i + L]) L++;
                    if (L > best) { best = L; bpos = j; }
                }
            }
        }
        if (best >= Lmin && best) {
            copies.push_back({i - bpos, best}); seq.push_back(-2 - (int32_t)(copies.size() - 1));
            for (size_t p = i; p < i + best; p++) ins(p);
            i += best;
        } else { seq.push_back(src[i]); ins(i); i++; }
    }
}

// ---------------- COST: Re-Pair by estimated bit saving (same choices as zippy11.repair_cost) ----------------
struct PairSet { int64_t cnt = 0; std::vector<int32_t> pos; };
static inline uint64_t pkey(int32_t a, int32_t b) { return ((uint64_t)(uint32_t)a << 32) | (uint32_t)b; }
static void repair_cost(std::vector<int32_t> sym, std::vector<std::pair<int32_t,int32_t>>& rules, std::vector<int32_t>& seq, double new_bits = 4.0) {
    int32_t n = (int32_t)sym.size();
    std::vector<int32_t> nxt(n), prv(n);
    for (int32_t i = 0; i < n; i++) { nxt[i] = i + 1; prv[i] = i - 1; }
    std::vector<uint8_t> inset(n, 0);
    std::vector<int64_t> cnt(256, 0);
    for (int32_t s : sym) if (s >= 0) cnt[s]++;
    int64_t N = n;
    std::unordered_map<uint64_t, int32_t> idx; idx.reserve(1 << 20);
    std::vector<PairSet> P; std::vector<std::pair<int32_t,int32_t>> pairOf;
    auto get = [&](int32_t a, int32_t b) -> int32_t {
        auto it = idx.find(pkey(a, b));
        if (it != idx.end()) return it->second;
        int32_t k = (int32_t)P.size(); P.emplace_back(); pairOf.push_back({a, b}); idx.emplace(pkey(a, b), k); return k;
    };
    auto reg = [&](int32_t i) { int32_t k = get(sym[i], sym[nxt[i]]); P[k].pos.push_back(i); P[k].cnt++; inset[i] = 1; return k; };
    auto unreg = [&](int32_t i) { int32_t k = get(sym[i], sym[nxt[i]]); if (inset[i]) { inset[i] = 0; P[k].cnt--; } return k; };
    auto cntOf = [&](int32_t s) -> int64_t { return s < 0 ? 1 : cnt[s]; };
    auto score = [&](int32_t a, int32_t b, int64_t c) -> double {
        if (c < 2) return -1.0;
        double ca = (double)std::max<int64_t>(1, cntOf(a)), cb = (double)std::max<int64_t>(1, cntOf(b));
        double t = std::log2((double)N / ca) + std::log2((double)N / cb);
        t = t - std::log2((double)N / (double)(c - 1));
        return (double)(c - 1) * t - new_bits;
    };
    for (int32_t i = 0; i + 1 < n; i++) reg(i);
    typedef std::tuple<double, int32_t, int32_t> HE;
    std::priority_queue<HE, std::vector<HE>, std::greater<HE>> heap;
    for (size_t k = 0; k < P.size(); k++) if (P[k].cnt >= 2) {
        double sc = score(pairOf[k].first, pairOf[k].second, P[k].cnt);
        if (sc > 0) heap.emplace(-sc, pairOf[k].first, pairOf[k].second);
    }
    int32_t nid = 256; std::vector<int32_t> done, members, touched;
    while (!heap.empty()) {
        auto [negsc, a, b] = heap.top(); heap.pop(); (void)negsc;
        auto it = idx.find(pkey(a, b));
        int64_t c = it == idx.end() ? 0 : P[it->second].cnt;
        double sc = score(a, b, c);
        if (sc <= 0) continue;
        if (!heap.empty() && sc < -std::get<0>(heap.top()) - 1e-9) { heap.emplace(-sc, a, b); continue; }
        int32_t pk = it->second;
        members.clear();
        for (int32_t i : P[pk].pos) if (inset[i] && sym[i] == a && nxt[i] < n && sym[nxt[i]] == b) members.push_back(i);
        std::sort(members.begin(), members.end());
        members.erase(std::unique(members.begin(), members.end()), members.end());
        done.clear();
        for (int32_t i : members) { if (!done.empty() && nxt[done.back()] == i && a == b) continue; done.push_back(i); }
        for (int32_t i : members) inset[i] = 0;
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
        int64_t kk = (int64_t)done.size(); cnt[a] -= kk; cnt[b] -= kk; cnt.push_back(kk); N -= kk;
        rules.push_back({a, b}); nid++;
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
        for (int32_t t : touched) if (P[t].cnt >= 2) {
            double s2 = score(pairOf[t].first, pairOf[t].second, P[t].cnt);
            if (s2 > 0) heap.emplace(-s2, pairOf[t].first, pairOf[t].second);
        }
        for (int32_t t : touched) if (P[t].pos.size() > 64 && (int64_t)P[t].pos.size() > 4 * P[t].cnt) {
            auto& v = P[t].pos; size_t w = 0;
            for (int32_t i : v) if (inset[i] && nxt[i] < n && sym[i] == pairOf[t].first && sym[nxt[i]] == pairOf[t].second) v[w++] = i;
            v.resize(w); std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end());
        }
    }
    seq.clear();
    for (int32_t i = 0; i < n; i = nxt[i]) seq.push_back(sym[i]);
}

// ---------------- NARY: melt single-use rules into their parent ----------------
typedef std::vector<std::vector<int32_t>> Rules;
static void nary_melt(Rules& rules, std::vector<int32_t>& seq) {
    size_t R = rules.size(); std::vector<int64_t> cnt(R, 0);
    for (auto& rhs : rules) for (int32_t c : rhs) if (c >= 256) cnt[c - 256]++;
    for (int32_t c : seq) if (c >= 256) cnt[c - 256]++;
    Rules nw(R);
    for (size_t r = 0; r < R; r++) {
        auto& rhs = rules[r]; auto& o = nw[r];
        for (size_t i = 0; i < rhs.size(); i++) {
            int32_t c = rhs[i]; size_t rest = rhs.size() - i - 1;
            if (c >= 256 && cnt[c - 256] == 1 && o.size() + nw[c - 256].size() + rest <= (size_t)MAXLEN) o.insert(o.end(), nw[c - 256].begin(), nw[c - 256].end());
            else o.push_back(c);
        }
    }
    std::vector<int32_t> s2;
    for (int32_t c : seq) { if (c >= 256 && cnt[c - 256] == 1) s2.insert(s2.end(), nw[c - 256].begin(), nw[c - 256].end()); else s2.push_back(c); }
    rules.swap(nw); seq.swap(s2);
}

// ---------------- body ----------------
static const int64_t NEWTAG = 1 << 20;
static std::vector<uint8_t> body(const std::vector<uint8_t>& src, int flags, int alpha, size_t Lmin) {
    std::vector<int32_t> s0; std::vector<std::pair<uint64_t,uint64_t>> copies;
    if (Lmin) lz_parse(src, Lmin, s0, copies); else s0.assign(src.begin(), src.end());
    std::vector<std::pair<int32_t,int32_t>> pr; std::vector<int32_t> seq;
    repair_cost(std::move(s0), pr, seq);
    Rules rules(pr.size()); for (size_t i = 0; i < pr.size(); i++) rules[i] = {pr[i].first, pr[i].second};
    std::vector<std::pair<int32_t,int32_t>>().swap(pr);
    bool nar = flags & F_NARY;
    if (nar) nary_melt(rules, seq);
    // inline tokens: >= 0 token, -(NEWTAG+len) NEW with len (NARY), -1-k COPY k
    std::vector<int64_t> newid(rules.size(), -1), toks; toks.reserve(seq.size() * 2);
    int64_t B = 0; std::vector<int32_t> st;
    for (int32_t x : seq) {
        if (x <= -2) { toks.push_back(-1 - (int64_t)(-2 - x)); continue; }
        st.push_back(x);
        while (!st.empty()) {
            int32_t s = st.back(); st.pop_back();
            if (s < 256) toks.push_back(s + 1);
            else if (newid[s - 256] >= 0) toks.push_back(newid[s - 256]);
            else {
                newid[s - 256] = BASE + B++; auto& rhs = rules[s - 256];
                toks.push_back(nar ? -(NEWTAG + (int64_t)rhs.size()) : NEWT);
                for (size_t i = rhs.size(); i-- > 0;) st.push_back(rhs[i]);
            }
        }
    }
    Rules().swap(rules); std::vector<int32_t>().swap(seq);
    std::vector<uint8_t> out = {(uint8_t)flags, (uint8_t)alpha}; z10::put_varint(out, B);
    if (Lmin) z10::put_varint(out, Lmin);
    Encoder e; Coder c(B, flags, alpha, Lmin, &e, nullptr); c.out.reserve(src.size());
    for (int64_t t : toks) {
        if (t <= -NEWTAG) c.encode_tok(NEWT, 0, 0, (int)(-t - NEWTAG));
        else if (t < 0) { auto& cc = copies[-1 - t]; c.encode_tok(COPYT, cc.first, cc.second); }
        else c.encode_tok(t);
    }
    if (c.out != src) throw std::runtime_error("internal: encoder model replay differs from input");
    auto z = e.finish(); out.insert(out.end(), z.begin(), z.end());
    return out;
}

struct Opts { int extra = F_LIT | F_MIX | F_NARY; int lb = -1; int copy = -1; int stride = -1; bool queue = true; int alpha = 4; };

static std::vector<uint8_t> compress(const std::vector<uint8_t>& data, const Opts& o, int* chosen = nullptr) {
    int delta = o.stride >= 0 ? o.stride : z10::pick_stride(data);
    std::vector<uint8_t> src = delta ? z10::delta(data, delta) : data, best;
    std::vector<int> lbs = o.lb < 0 ? std::vector<int>{1, 0} : std::vector<int>{o.lb};
    std::vector<size_t> Ls = o.copy < 0 ? std::vector<size_t>{0, 32} : std::vector<size_t>{(size_t)o.copy};
    int bestflags = 0;
    for (int lbv : lbs) {
        int base = (lbv ? F_LB : 0) | (o.queue ? F_Q : 0) | o.extra;
        for (size_t L : Ls) {
            int flags = base | (L ? F_COPY : 0);
            auto b = body(src, flags, o.alpha, L);
            if (best.empty() || b.size() < best.size()) { best.swap(b); bestflags = flags; }
        }
    }
    bool v12 = (o.extra & (F_LIT | F_MIX | F_NARY)) == (F_LIT | F_MIX | F_NARY);
    std::vector<uint8_t> out = {'Z', 'P', '1', (uint8_t)(v12 ? '2' : '1')};
    if (chosen) *chosen = bestflags | (delta << 8);
    if (best.size() >= data.size()) { out.push_back(0); z10::put_varint(out, data.size()); out.insert(out.end(), data.begin(), data.end()); if (chosen) *chosen = -1; return out; }
    out.push_back((uint8_t)(1 + delta)); z10::put_varint(out, data.size());
    out.insert(out.end(), best.begin(), best.end()); return out;
}

static std::vector<uint8_t> decompress(const std::vector<uint8_t>& buf) {
    if (buf.size() < 6 || (memcmp(buf.data(), "ZP11", 4) && memcmp(buf.data(), "ZP12", 4))) throw std::runtime_error("bad magic");
    bool v12 = buf[3] == '2';
    int kind = buf[4]; size_t pos = 5;
    if (!(kind == 0 || kind == 1 || kind == 2 || kind == 3 || kind == 5)) throw std::runtime_error("bad kind");
    uint64_t n = z10::get_varint(buf, pos);
    if (kind == 0) {
        if (buf.size() - pos < n) throw std::runtime_error("truncated");
        return std::vector<uint8_t>(buf.begin() + pos, buf.begin() + pos + n);
    }
    if (pos + 2 > buf.size()) throw std::runtime_error("truncated");
    int flags = buf[pos], alpha = buf[pos + 1]; pos += 2;
    if (v12 && (flags & (F_LIT | F_MIX | F_NARY)) != (F_LIT | F_MIX | F_NARY)) throw std::runtime_error("not a v1.2 stream");
    uint64_t B = z10::get_varint(buf, pos), Lmin = 0;
    if (B > (1ULL << 31)) throw std::runtime_error("bad B");
    if (flags & F_COPY) Lmin = z10::get_varint(buf, pos);
    Decoder d(buf.data(), buf.size(), pos); Coder c(B, flags, alpha, Lmin, nullptr, &d); c.out.reserve(n);
    while (c.out.size() < n) c.decode_tok();
    if (c.out.size() != n || !c.stack.empty()) throw std::runtime_error("bad stream");
    if (kind > 1) { int s = kind - 1; auto& o = c.out; for (size_t i = s; i < o.size(); i++) o[i] = (uint8_t)(o[i] + o[i - s]); }
    return std::move(c.out);
}

#ifndef ZIPPY12_NO_MAIN
int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: zippy12 c [-v 11|12] [+/-lit +/-mix +/-nary] [-lb auto|0|1] [-copy auto|0|32] [-s auto|0|1|2|4] [-q] in out | zippy12 d in out\n"); return 2; }
    std::string mode = argv[1]; Opts o; bool quiet = false;
    for (int a = 2; a < argc - 2; a++) {
        std::string s = argv[a];
        auto val = [&](void) -> std::string { return std::string(argv[++a]); };
        if (s == "-v") { std::string v = val(); o.extra = v == "11" ? 0 : (F_LIT | F_MIX | F_NARY); }
        else if (s == "+lit") o.extra |= F_LIT; else if (s == "-lit") o.extra &= ~F_LIT;
        else if (s == "+mix") o.extra |= F_MIX; else if (s == "-mix") o.extra &= ~F_MIX;
        else if (s == "+nary") o.extra |= F_NARY; else if (s == "-nary") o.extra &= ~F_NARY;
        else if (s == "-lb") { std::string v = val(); o.lb = v == "auto" ? -1 : atoi(v.c_str()); }
        else if (s == "-copy") { std::string v = val(); o.copy = v == "auto" ? -1 : atoi(v.c_str()); }
        else if (s == "-s") { std::string v = val(); o.stride = v == "auto" ? -1 : atoi(v.c_str()); }
        else if (s == "-q") quiet = true;
        else { fprintf(stderr, "unknown option %s\n", s.c_str()); return 2; }
    }
    const char* in = argv[argc - 2]; const char* outp = argv[argc - 1];
    auto t0 = std::chrono::steady_clock::now();
    try {
        auto data = z10::readf(in); std::vector<uint8_t> res; int chosen = 0;
        if (mode == "c") {
            res = compress(data, o, &chosen);
            if (!quiet) fprintf(stderr, "%s: %zu -> %zu (%.4f) flags %d stride %d\n", in, data.size(), res.size(),
                                data.empty() ? 0.0 : (double)res.size() / data.size(), chosen < 0 ? -1 : chosen & 255, chosen < 0 ? -1 : chosen >> 8);
        } else if (mode == "d") res = decompress(data);
        else { fprintf(stderr, "unknown mode\n"); return 2; }
        z10::writef(outp, res);
    } catch (std::exception& e) { fprintf(stderr, "error: %s\n", e.what()); return 1; }
    double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!quiet) fprintf(stderr, "time %.3f s\n", s);
    return 0;
}
#endif
