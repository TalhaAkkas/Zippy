// Zippy v1.0 stream -> grammar (no expansion, no extra index), plus compressed-domain search and random access.
#define ZIPPY_NO_MAIN
#include "../cpp/zippy10.cpp"
#include <functional>
struct Gram {
  std::vector<int32_t> L, R, seq; std::vector<uint64_t> len; std::vector<int32_t> post; uint64_t n = 0; int kind = 0;
  uint64_t slen(int32_t s) const { return s < 256 ? 1 : len[s - 256]; }
};
static Gram load_grammar(const std::vector<uint8_t>& buf) {
  Gram g; if (memcmp(buf.data(), "ZP10", 4)) throw std::runtime_error("magic");
  g.kind = buf[4]; size_t pos = 5; g.n = get_varint(buf, pos);
  if (g.kind != 1) throw std::runtime_error("need kind 1 (no delta, not stored)");
  uint64_t B = get_varint(buf, pos); Decoder d(buf.data(), buf.size(), pos); Model m(B);
  g.L.assign(B, -1); g.R.assign(B, -1); g.len.assign(B, 0); g.post.reserve(B);
  struct Open { int32_t r; bool left; }; std::vector<Open> st; size_t k = 257; uint64_t total = 0;
  while (total < g.n) {
    size_t t = m.get(d);
    if (t == 0) { m.add(k, Model::INC); st.push_back({(int32_t)(k - 257), false}); k++; continue; }
    int32_t sym = t <= 256 ? (int32_t)t - 1 : 256 + (int32_t)(t - 257); uint64_t sl = g.slen(sym);
    for (;;) {
      if (st.empty()) { g.seq.push_back(sym); total += sl; break; }
      Open& o = st.back();
      if (!o.left) { g.L[o.r] = sym; o.left = true; break; }
      g.R[o.r] = sym; int32_t r = o.r; g.len[r] = g.slen(g.L[r]) + sl; g.post.push_back(r);
      sym = 256 + r; sl = g.len[r]; st.pop_back();
    }
  }
  return g;
}
// Count (and optionally report) occurrences of P using per-rule prefix/suffix of length m-1 (temporary work memory).
struct Searcher {
  const Gram& g; std::string P; int m, W; std::vector<uint64_t> occ; std::vector<uint8_t> pre, suf, pl;  // pl = min(len,W)
  Searcher(const Gram& g_, const std::string& p) : g(g_), P(p), m((int)p.size()), W((int)p.size() - 1) {}
  const uint8_t* PRE(int32_t s, uint8_t* tmp) const { if (s < 256) { tmp[0] = (uint8_t)s; return tmp; } return &pre[(size_t)(s - 256) * W]; }
  const uint8_t* SUF(int32_t s, uint8_t* tmp) const { if (s < 256) { tmp[0] = (uint8_t)s; return tmp; } return &suf[(size_t)(s - 256) * W]; }
  int PL(int32_t s) const { return s < 256 ? 1 : pl[s - 256]; }
  uint64_t OCC(int32_t s) const { return s < 256 ? (m == 1 && (uint8_t)P[0] == s) : occ[s - 256]; }
  // occurrences crossing the boundary of A|B given suffix of A (sa, na) and prefix of B (pb, nb)
  template <class F> uint64_t cross(const uint8_t* sa, int na, const uint8_t* pb, int nb, F&& f) const {
    if (W == 0) return 0; if (!memchr(sa + std::max(0, na - W), (uint8_t)P[0], na - std::max(0, na - W))) return 0; uint8_t buf[512]; memcpy(buf, sa, na); memcpy(buf + na, pb, nb); int tot = na + nb; uint64_t c = 0;
    const uint8_t p0 = (uint8_t)P[0];
    for (int i = std::max(0, na - W); i < na && i + m <= tot; i++) if (buf[i] == p0 && !memcmp(buf + i, P.data(), m)) { c++; f(i - na); }
    return c;
  }
  void build() {
    size_t Rn = g.L.size(); occ.assign(Rn, 0); if (W) { pre.assign(Rn * W, 0); suf.assign(Rn * W, 0); pl.assign(Rn, 0); }
    uint8_t ta[1], tb[1];
    for (int32_t r : g.post) {
      int32_t a = g.L[r], b = g.R[r]; uint64_t c = OCC(a) + OCC(b);
      if (W) {
        int na = PL(a), nb = PL(b); const uint8_t* sa = SUF(a, ta); const uint8_t* pb = PRE(b, tb);
        c += cross(sa, na, pb, nb, [](int) {});
        uint8_t* pr = &pre[(size_t)r * W]; uint8_t* sr = &suf[(size_t)r * W];
        uint64_t la = g.slen(a), lb = g.slen(b); int tot = (int)std::min<uint64_t>(la + lb, W); pl[r] = tot;
        if ((int)la >= tot) memcpy(pr, PRE(a, ta), tot); else { memcpy(pr, PRE(a, ta), la); memcpy(pr + la, PRE(b, tb), tot - la); }
        if ((int)lb >= tot) memcpy(sr, SUF(b, tb) + (nb - tot), tot);
        else { int fromA = tot - (int)lb; memcpy(sr, SUF(a, ta) + (na - fromA), fromA); memcpy(sr + fromA, SUF(b, tb), lb); }
      }
      occ[r] = c;
    }
  }
  // scan the top-level sequence; report(pos) for every occurrence if rep
  uint64_t run(std::vector<uint64_t>* rep) {
    build(); uint64_t c = 0, off = 0; uint8_t win[512]; int nw = 0; uint8_t t1[1];
    for (int32_t s : g.seq) {
      c += OCC(s); if (rep && OCC(s)) report(s, off, *rep);
      if (W) {
        c += cross(win, nw, PRE(s, t1), PL(s), [&](int d) { if (rep) rep->push_back(off + d); });
        uint64_t ls = g.slen(s); int tot = (int)std::min<uint64_t>(nw + ls, W);
        uint8_t nwin[512];
        if ((int)ls >= tot) memcpy(nwin, SUF(s, t1) + (PL(s) - tot), tot);
        else { int fromW = tot - (int)ls; memcpy(nwin, win + (nw - fromW), fromW); memcpy(nwin + fromW, SUF(s, t1), ls); }
        memcpy(win, nwin, tot); nw = tot;
      }
      off += g.slen(s);
    }
    return c;
  }
  void report(int32_t s0, uint64_t off0, std::vector<uint64_t>& out) {
    std::vector<std::pair<int32_t, uint64_t>> st{{s0, off0}}; uint8_t ta[1], tb[1];
    while (!st.empty()) {
      auto [s, off] = st.back(); st.pop_back();
      if (!OCC(s)) continue; if (s < 256) { out.push_back(off); continue; }
      int32_t a = g.L[s - 256], b = g.R[s - 256]; uint64_t la = g.slen(a);
      if (W) cross(SUF(a, ta), PL(a), PRE(b, tb), PL(b), [&](int d) { out.push_back(off + la + d); });
      st.push_back({b, off + la}); st.push_back({a, off});
    }
  }
};
// Random access: extract [pos, pos+L) using only grammar lengths (computed at load) and a linear prefix over seq.
struct Access {
  const Gram& g; std::vector<uint64_t> start;   // start offset of each seq symbol (derived at load, not stored in file)
  Access(const Gram& g_) : g(g_) { start.resize(g.seq.size()); uint64_t o = 0; for (size_t i = 0; i < g.seq.size(); i++) { start[i] = o; o += g.slen(g.seq[i]); } }
  void extract(uint64_t pos, size_t L, std::string& out) const {
    out.clear(); if (pos >= g.n) return; L = std::min<uint64_t>(L, g.n - pos);
    size_t i = std::upper_bound(start.begin(), start.end(), pos) - start.begin() - 1; uint64_t skip = pos - start[i];
    std::vector<int32_t> st;
    while (out.size() < L && i < g.seq.size()) {
      st.push_back(g.seq[i++]);
      while (!st.empty() && out.size() < L) {
        int32_t s = st.back(); st.pop_back();
        if (s < 256) { if (skip) skip--; else out.push_back((char)s); continue; }
        if (skip >= g.len[s - 256]) { skip -= g.len[s - 256]; continue; }
        st.push_back(g.R[s - 256]); st.push_back(g.L[s - 256]);
      }
    }
  }
};
