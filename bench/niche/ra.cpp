// Random access over a Zippy v1.0 (Re-Pair) grammar vs zstd independent blocks.
#define ZIPPY_NO_MAIN
#include "../cpp/zippy10.cpp"
#include <zstd.h>
#include <random>
using namespace std;
static double now(){return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count();}
int main(int argc,char**argv){
  auto data=readf(argv[1]); size_t n=data.size(); int Q=200000, L=atoi(argc>2?argv[2]:"64");
  mt19937_64 rng(1); vector<uint64_t> qs(Q); for(auto&q:qs) q=rng()%(n-L);
  double t0=now(); vector<pair<int32_t,int32_t>> rules; vector<int32_t> seq; repair(data,2,rules,seq);
  double tb=now()-t0; size_t zf=encode_body(rules,seq).size()+5+4+5;
  size_t R=rules.size(); vector<uint32_t> len(256+R,1);
  for(size_t i=0;i<R;i++) len[256+i]=len[rules[i].first]+len[rules[i].second];
  const int S=32; vector<uint64_t> samp; uint64_t p=0;
  for(size_t i=0;i<seq.size();i++){ if(i%S==0) samp.push_back(p); p+=len[seq[i]]; }
  size_t mem=R*8+R*4+seq.size()*4+samp.size()*8;
  vector<uint8_t> buf(L); uint64_t chk=0;
  auto extract=[&](uint64_t pos){ // find seq index
    size_t b=upper_bound(samp.begin(),samp.end(),pos)-samp.begin()-1; size_t i=b*S; uint64_t o=samp[b];
    while(o+len[seq[i]]<=pos){o+=len[seq[i]];i++;}
    int got=0; uint64_t skip=pos-o; int32_t st[64]; int sp;
    while(got<L){ sp=0; st[sp++]=seq[i++];
      while(sp&&got<L){ int32_t s=st[--sp];
        if(s<256){ if(skip) skip--; else buf[got++]=(uint8_t)s; continue;}
        if(skip>=len[s]){skip-=len[s];continue;}
        st[sp++]=rules[s-256].second; st[sp++]=rules[s-256].first; } }
  };
  t0=now(); for(auto q:qs){extract(q); chk+=buf[0];} double tg=(now()-t0)/Q*1e9;
  for(int k=0;k<1000;k++){extract(qs[k]); if(memcmp(buf.data(),&data[qs[k]],L)){printf("MISMATCH\n");return 1;}}
  printf("%s\tn=%zu\tgrammar\trules=%zu\tseq=%zu\tzippy_file=%zu\tra_mem=%zu\tns_per_query=%.0f\tbuild_s=%.1f\n",argv[1],n,R,seq.size(),zf,mem,tg,tb);
  int lvl=argc>3?atoi(argv[3]):19;
  for(size_t B: {4096ul,65536ul,1048576ul}){
    size_t nb=(n+B-1)/B; vector<vector<char>> blk(nb); size_t tot=0; t0=now();
    for(size_t j=0;j<nb;j++){ size_t s=min(B,n-j*B); blk[j].resize(ZSTD_compressBound(s));
      size_t r=ZSTD_compress(blk[j].data(),blk[j].size(),&data[j*B],s,lvl); blk[j].resize(r); tot+=r+8; }
    double tc=now()-t0; vector<uint8_t> out(B); ZSTD_DCtx*dc=ZSTD_createDCtx(); int q2=min(Q, 20000);
    t0=now(); for(int k=0;k<q2;k++){ uint64_t q=qs[k]; size_t j=q/B, e=(q+L-1)/B;
      for(size_t jj=j;jj<=e;jj++) ZSTD_decompressDCtx(dc,out.data(),B,blk[jj].data(),blk[jj].size()); chk+=out[0]; }
    double tq=(now()-t0)/q2*1e9;
    printf("%s\tn=%zu\tzstd-%d B=%zu\tsize=%zu\tns_per_query=%.0f\tcomp_s=%.1f\n",argv[1],n,lvl,B,tot,tq,tc);
  }
  fprintf(stderr,"%lu\n",chk);
}
