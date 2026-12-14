#include "zgram.h"
#include <random>
int main(int argc, char** argv) {
  auto raw = readf(argv[1]); auto z = readf(argv[2]); Gram g = load_grammar(z);
  printf("n=%lu rules=%zu seq=%zu\n", g.n, g.L.size(), g.seq.size());
  std::string text(raw.begin(), raw.end());
  for (int a = 3; a < argc; a++) {
    std::string P = argv[a]; Searcher S(g, P); std::vector<uint64_t> rep; uint64_t c = S.run(&rep); std::sort(rep.begin(), rep.end());
    std::vector<uint64_t> truth; for (size_t p = text.find(P); p != std::string::npos; p = text.find(P, p + 1)) truth.push_back(p);
    printf("'%s' grammar=%lu reported=%zu truth=%zu match=%d\n", P.c_str(), c, rep.size(), truth.size(), rep == truth);
  }
  Access A(g); std::mt19937_64 r(1); std::string o; int bad = 0;
  for (int k = 0; k < 2000; k++) { uint64_t p = r() % g.n; A.extract(p, 100, o); if (o != text.substr(p, 100)) bad++; }
  printf("extract bad=%d\n", bad);
}
