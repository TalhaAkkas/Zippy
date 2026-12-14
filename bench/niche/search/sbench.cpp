// Full-text search: Zippy grammar (no decompression, no extra index) vs decompress+memmem for zstd/xz/gzip and raw.
#include "zgram.h"
#include <zstd.h>
#include <lzma.h>
#include <zlib.h>
using namespace std;
static double now(){return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count();}
static volatile uint64_t sink;
static uint64_t count_mm(const uint8_t* t, size_t n, const string& P){ uint64_t c=0; const uint8_t* p=t; const uint8_t* e=t+n;
  while(p<e){ auto q=(const uint8_t*)memmem(p,e-p,P.data(),P.size()); if(!q)break; c++; p=q+1;} return c; }
static vector<uint8_t> dzstd(const vector<uint8_t>& z,size_t n){ vector<uint8_t> o(n); ZSTD_decompress(o.data(),n,z.data(),z.size()); return o; }
static vector<uint8_t> dxz(const vector<uint8_t>& z,size_t n){ vector<uint8_t> o(n); uint64_t ml=UINT64_MAX; size_t ip=0,op=0; lzma_stream_buffer_decode(&ml,0,NULL,z.data(),&ip,z.size(),o.data(),&op,n); return o; }
static vector<uint8_t> dgz(const vector<uint8_t>& z,size_t n){ vector<uint8_t> o(n); z_stream s{}; inflateInit2(&s,16+MAX_WBITS); s.next_in=(Bytef*)z.data(); s.avail_in=z.size(); s.next_out=o.data(); s.avail_out=n; inflate(&s,Z_FINISH); inflateEnd(&s); return o; }
int main(int argc,char**argv){
  string base=argv[1]; auto raw=readf(base.c_str()); size_t n=raw.size();
  auto zp=readf((base+".zp").c_str()), zs=readf((base+".zst").c_str()), xz=readf((base+".xz").c_str()), gz=readf((base+".gz").c_str());
  double t0=now(); Gram g=load_grammar(zp); double tload=now()-t0;
  size_t R=g.L.size(); size_t gmem=R*(4+4+8)+g.seq.size()*4;
  // decompression times (each competitor must decompress for every query: no resident text)
  auto best=[&](auto f){ double b=1e9; for(int k=0;k<3;k++){ double s=now(); f(); b=min(b,now()-s);} return b; };
  double tz=best([&]{auto o=dzstd(zs,n);}), tx=best([&]{auto o=dxz(xz,n);}), tg=best([&]{auto o=dgz(gz,n);});
  printf("#%s\tn=%zu\tzippy=%zu\tzst=%zu\txz=%zu\tgz=%zu\trules=%zu\tseq=%zu\tgram_ram=%zu\tload_s=%.4f\tdec_zst=%.4f\tdec_xz=%.4f\tdec_gz=%.4f\n",
    base.c_str(),n,zp.size(),zs.size(),xz.size(),gz.size(),R,g.seq.size(),gmem,tload,tz,tx,tg);
  auto dz=dzstd(zs,n); if(memcmp(dz.data(),raw.data(),n)){puts("zstd mismatch");return 1;}
  for(int a=2;a<argc;a++){ string P=argv[a]; uint64_t cnt=0, cr=0, ctruth=count_mm(raw.data(),n,P); vector<uint64_t> rep;
    double ts=best([&]{ Searcher S(g,P); cnt=S.run(nullptr); });
    double tr=best([&]{ Searcher S(g,P); rep.clear(); S.run(&rep); });
    size_t tmp=R*(8+2*(P.size()-1)+1);
    double traw=best([&]{ cr=count_mm(raw.data(),n,P); sink+=cr; });
    double tzs=best([&]{ auto o=dzstd(zs,n); cr=count_mm(o.data(),n,P); });
    double txz=best([&]{ auto o=dxz(xz,n); cr=count_mm(o.data(),n,P); });
    double tgz=best([&]{ auto o=dgz(gz,n); cr=count_mm(o.data(),n,P); });
    printf("%s\t%s\tocc=%lu\tok=%d\tzippy_count_ms=%.2f\tzippy_report_ms=%.2f\tzippy_tmp_mb=%.1f\traw_ms=%.2f\tzstd_ms=%.2f\txz_ms=%.2f\tgz_ms=%.2f\n",
      base.c_str(),P.c_str(),cnt,(int)(cnt==ctruth&&rep.size()==ctruth&&cr==ctruth),ts*1e3,tr*1e3,tmp/1e6,traw*1e3,tzs*1e3,txz*1e3,tgz*1e3);
    fflush(stdout);
  }
}
