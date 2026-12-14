// Ablation of the Zippy v1.0 encoding on one Re-Pair grammar. Prints sizes in bytes (all streams are
// produced by real encoders; A-C have no decoder here, their layouts are trivially decodable).
//  A  separate dictionary + sequence, fixed-width IDs (v0.1 style)
//  B  separate dictionary + sequence, adaptive arithmetic, full alphabet from the start (static size)
//  C  separate dictionary + sequence, adaptive arithmetic, alphabet grows as rules are defined
//  D  inline definitions (NEW l r), one growing model = Zippy v1.0 body
//  E  separate dictionary in first-use order (rules renumbered by completion order in a left-to-right
//     traversal of the start sequence, so children precede parents), separate models, growing alphabet
//  F  as E, but dictionary and sequence share one model (the strongest separate-dictionary layout we tried)
//  G  inline token stream (as D) written with fixed-width codes, no entropy coding
// Dictionary rules in A-C are written in creation (Re-Pair) order. In B, C, E, F the sequence model starts with
// frequency 1 for every terminal and every rule; the dictionary model starts like Zippy's (terminals 1, rules 0
// until defined, when growing). Headers: varints R and N (A: 16 bytes).
// usage: ablate MC STRIDE file
#define ZIPPY_NO_MAIN
#include "zippy10.cpp"
#include <cmath>
struct FlatModel {   // adaptive model over n symbols, all start at freq f0 (or 0 above 'live')
    Model m; FlatModel(size_t n) : m(n > 257 ? n - 257 : 0) {}
};
int main(int argc, char** argv) {
    int mc = atoi(argv[1]), stride = atoi(argv[2]);
    auto data = readf(argv[3]); auto src = stride ? delta(data, stride) : data;
    std::vector<std::pair<int32_t,int32_t>> rules; std::vector<int32_t> seq;
    auto t0 = std::chrono::steady_clock::now();
    repair(src, mc, rules, seq);
    double tb = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    size_t R = rules.size(), N = seq.size(), V = 256 + R;
    int w = 1; while ((1ULL << w) < V) w++;
    size_t A = 16 + (2 * R * w + N * w + 7) / 8;
    // B: two adaptive models over V symbols (Model indexes 0..256+R; we shift ids by 1 to reuse it), all live
    auto run = [&](bool grow) {
        Encoder e; std::vector<uint8_t> hdr; put_varint(hdr, R); put_varint(hdr, N);
        Model mr(R), ms(R);
        if (!grow) { for (size_t k = 257; k < 257 + R; k++) { mr.f[k] = 1; ms.f[k] = 1; } mr.rebuild(); ms.rebuild(); }
        for (size_t k = 0; k < R; k++) {
            mr.put(e, rules[k].first + 1); mr.put(e, rules[k].second + 1);
            if (grow) { mr.add(257 + k, Model::INC); }
        }
        if (grow) { for (size_t k = 257; k < 257 + R; k++) ms.f[k] = 1; ms.rebuild(); }
        for (int32_t s : seq) ms.put(e, s + 1);
        return hdr.size() + e.finish().size();
    };
    size_t B = run(false), C = run(true);
    size_t D = encode_body(rules, seq).size();
    // first-use (post-order) renumbering and the inline token count
    std::vector<int32_t> pid(R, -1); size_t T = 0; int32_t nxt = 0;
    {   std::vector<std::pair<int32_t,bool>> st;
        for (int32_t s0 : seq) {
            st.push_back({s0, false});
            while (!st.empty()) {
                auto [s, done] = st.back(); st.pop_back();
                if (s < 256) { T++; continue; }
                if (done) { pid[s - 256] = nxt++; continue; }
                if (pid[s - 256] >= 0) { T++; continue; }
                T++;   // NEW token
                pid[s - 256] = -2;   // open
                st.push_back({s, true}); st.push_back({rules[s - 256].second, false}); st.push_back({rules[s - 256].first, false});
            }
        }
    }
    auto map = [&](int32_t s) { return s < 256 ? s : 256 + pid[s - 256]; };
    std::vector<std::pair<int32_t,int32_t>> rr(R);
    for (size_t k = 0; k < R; k++) if (pid[k] >= 0) rr[pid[k]] = {map(rules[k].first), map(rules[k].second)};
    auto runE = [&](bool shared) {
        Encoder e; std::vector<uint8_t> hdr; put_varint(hdr, R); put_varint(hdr, N);
        Model mr(R), ms(R); Model& md = mr; Model& mq = shared ? mr : ms;
        for (size_t k = 0; k < R; k++) { md.put(e, rr[k].first + 1); md.put(e, rr[k].second + 1); md.add(257 + k, Model::INC); }
        if (!shared) { for (size_t k = 257; k < 257 + R; k++) ms.f[k] = 1; ms.rebuild(); }
        for (int32_t s : seq) mq.put(e, map(s) + 1);
        return hdr.size() + e.finish().size();
    };
    size_t E = runE(false), F = runE(true);
    int wt = 1; while ((1ULL << wt) < 257 + R) wt++;
    size_t G = 16 + (T * wt + 7) / 8;
    printf("%s\t%zu\t%d\t%d\t%zu\t%zu\t%zu\t%zu\t%zu\t%zu\t%.2f\t%zu\t%zu\t%zu\n", argv[3], data.size(), mc, stride, R, N, A, B, C, D, tb, E, F, G);
}
