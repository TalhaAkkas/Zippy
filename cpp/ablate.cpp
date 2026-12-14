// Ablation of the Zippy v1.0 encoding on one Re-Pair grammar. Prints sizes in bytes (all streams are
// produced by real encoders; A-C have no decoder here, their layouts are trivially decodable).
//  A  separate dictionary + sequence, fixed-width IDs (v0.1 style)
//  B  separate dictionary + sequence, adaptive arithmetic, full alphabet from the start (static size)
//  C  separate dictionary + sequence, adaptive arithmetic, alphabet grows as rules are defined
//  D  inline definitions (NEW l r), one growing model = Zippy v1.0 body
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
    printf("%s\t%zu\t%d\t%d\t%zu\t%zu\t%zu\t%zu\t%zu\t%zu\t%.2f\n", argv[3], data.size(), mc, stride, R, N, A, B, C, D, tb);
}
