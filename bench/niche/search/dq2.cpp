// Date query on a time-sorted log: "show all records of day D".
// Zippy: binary search directly on the grammar (random access via rule lengths; no index stored in the file).
// Others: single-frame streams (decompress from start until past D) and block formats with a block table.
#include "zgram.h"
#include <zstd.h>
#include <lzma.h>
#include <zlib.h>
#include <random>
#include <map>
using namespace std;
static double now(){return chrono::duration<double>(chrono::steady_clock::now().time_since_epoch()).count();}
static bool ishdr(const char* p){ return isdigit(p[0])&&isdigit(p[1])&&isdigit(p[2])&&isdigit(p[3])&&p[4]=='-'&&isdigit(p[5])&&p[7]=='-'&&p[10]=='T'; }
// first header at/after offset i in buf (header = line start); returns index or -1 (needs 19 bytes)
static long first_hdr(const string& b, size_t i, bool startIsLineStart){
  if(i==0&&startIsLineStart&&b.size()>=19&&ishdr(b.data())) return 0;
  for(size_t p=b.find('\n',i?i-1:0); p!=string::npos; p=b.find('\n',p+1)) { if(p+20>b.size()) return -1; if(ishdr(b.data()+p+1)) return p+1; }
  return -1;
}
// collect records of day D starting from text t at header index h; returns true if finished (saw a later day or end)
static bool collect(const string& t, size_t h, const string& D, string& out, bool atEnd){
  size_t p=h;
  for(;;){ if(p+19>t.size()) return atEnd; string d=t.substr(p,10); if(d>D) return true;
    size_t q=t.find("\n",p); for(;;){ if(q==string::npos){ if(!atEnd) return false; if(d==D) out.append(t,p,string::npos); return true;}
      if(q+20>t.size() && !atEnd) return false; if(q+1>=t.size()||ishdr(t.data()+q+1)) break; q=t.find('\n',q+1);} 
    if(d==D) out.append(t,p,q+1-p); p=q+1; if(p>=t.size()) return atEnd; }
}
int main(int argc,char**argv){
  string base=argv[1]; auto rawv=readf(base.c_str()); string raw(rawv.begin(),rawv.end()); size_t n=raw.size();
  // ground truth + query days
  map<string,int> days; for(long h=first_hdr(raw,0,true); h>=0; h=first_hdr(raw,h+1,false)) days[raw.substr(h,10)]++;
  vector<string> dl; for(auto&kv:days) dl.push_back(kv.first); mt19937_64 rng(5); vector<string> Q; for(int i=0;i<50;i++) Q.push_back(dl[rng()%dl.size()]);
  auto truth=[&](const string&D){ string o; collect(raw, first_hdr(raw,0,true)>=0?0:0, D, o, true); return o; };
  // naive truth via scan
  vector<string> T; for(auto&D:Q){ string o; size_t p=0; collect(raw,p,D,o,true); T.push_back(o);} 
  printf("#%s n=%zu records_days=%zu\n",base.c_str(),n,dl.size());
  // ---- Zippy
  auto zp=readf((base+".zp").c_str()); double t0=now(); Gram g=load_grammar(zp); Access A(g); double tload=now()-t0;
  auto zquery=[&](const string&D, int& probes){ string buf; probes=0;
    auto f=[&](uint64_t pos, uint64_t& hpos)->bool{ // first header at/after pos has day >= D ?
      size_t L=1024; for(;;){ probes++; uint64_t st=pos?pos-1:0; A.extract(st,L,buf); long h=first_hdr(buf,pos?1:0,pos==0);
        if(h>=0){ hpos=st+h; return buf.substr(h,10)>=D; } if(st+buf.size()>=g.n){ hpos=g.n; return true;} L*=4; } };
    uint64_t lo=0,hi=g.n,hp; while(lo<hi){ uint64_t mid=lo+(hi-lo)/2; if(f(mid,hp)) hi=mid; else lo=mid+1; }
    f(lo,hp); string out; uint64_t p=hp; size_t L=16384;
    for(;;){ A.extract(p,L,buf); bool end=p+buf.size()>=g.n; string o2; if(collect(buf,0,D,o2,end)){ out+=o2; break;}
      // incomplete: move p to last complete record boundary inside buf
      out+=o2; size_t adv=0; long h=0; for(long x=first_hdr(buf,1,false); x>=0; x=first_hdr(buf,x+1,false)) h=x; adv=h; if(adv==0){L*=4;continue;} p+=adv; }
    return out; };
  size_t gram_ram=g.L.size()*16+g.seq.size()*12;
  { double tt=0; int bad=0; long pr=0; for(int k=0;k<3;k++) for(size_t i=0;i<Q.size();i++){ int probes; double s=now(); string o=zquery(Q[i],probes); tt+=now()-s; pr+=probes; if(o!=T[i]) bad++; }
    printf("%s\tZippy v1.0 (grammar, no index)\tsize=%zu\tindex=0\tavg_ms=%.3f\tprobes=%.1f\tload_ms=%.1f\tram=%zu\tbad=%d\n",base.c_str(),zp.size(),tt/(3*Q.size())*1e3,pr/(3.0*Q.size()),tload*1e3,gram_ram,bad); fflush(stdout);}
  // ---- block formats
  enum {ZST,GZ,XZ};
  auto comp=[&](int fmt,const char* s,size_t len)->string{ string o;
    if(fmt==ZST){ o.resize(ZSTD_compressBound(len)); o.resize(ZSTD_compress(o.data(),o.size(),s,len,19)); }
    else if(fmt==GZ){ uLongf dl2=compressBound(len); o.resize(dl2+32); z_stream z{}; deflateInit2(&z,9,Z_DEFLATED,16+15,9,Z_DEFAULT_STRATEGY); z.next_in=(Bytef*)s; z.avail_in=len; z.next_out=(Bytef*)o.data(); z.avail_out=o.size(); deflate(&z,Z_FINISH); o.resize(z.total_out); deflateEnd(&z);} 
    else { o.resize(lzma_stream_buffer_bound(len)); size_t op=0; if(lzma_easy_buffer_encode(9|LZMA_PRESET_EXTREME,LZMA_CHECK_CRC32,NULL,(const uint8_t*)s,len,(uint8_t*)o.data(),&op,o.size())!=LZMA_OK) abort(); o.resize(op);} return o; };
  auto dec=[&](int fmt,const string& z,size_t len)->string{ string o(len,0);
    if(fmt==ZST){ static ZSTD_DCtx* dc=ZSTD_createDCtx(); ZSTD_decompressDCtx(dc,o.data(),len,z.data(),z.size()); }
    else if(fmt==GZ){ z_stream s{}; inflateInit2(&s,16+15); s.next_in=(Bytef*)z.data(); s.avail_in=z.size(); s.next_out=(Bytef*)o.data(); s.avail_out=len; inflate(&s,Z_FINISH); inflateEnd(&s);} 
    else { uint64_t ml=UINT64_MAX; size_t ip=0,op=0; if(lzma_stream_buffer_decode(&ml,0,NULL,(const uint8_t*)z.data(),&ip,z.size(),(uint8_t*)o.data(),&op,len)!=LZMA_OK) abort(); } return o; };
  const char* fname[]={"zstd -19","gzip -9","xz -9e"};
  struct Cfg{int fmt; size_t B;}; vector<Cfg> cfgs={{ZST,65536},{ZST,1<<20},{GZ,65536},{XZ,1<<20},{ZST,0},{XZ,0},{GZ,0}}; if(argc>2) cfgs={{ZST,65536},{ZST,1<<20},{GZ,65536}};
  for(auto c:cfgs){
    size_t B=c.B?c.B:n; size_t nb=(n+B-1)/B; vector<string> blk(nb); size_t tot=0;
    for(size_t j=0;j<nb;j++){ blk[j]=comp(c.fmt,raw.data()+j*B,min(B,n-j*B)); tot+=blk[j].size(); }
    size_t idx = c.B? nb*8 : 0;
    auto bl=[&](size_t j){ return dec(c.fmt,blk[j],min(B,n-j*B)); };
    double tt=0; int bad=0; long nd=0;
    for(int k=0;k<3;k++) for(size_t i=0;i<Q.size();i++){ const string& D=Q[i]; double s=now(); string out;
      if(!c.B){ // single stream, no index: streaming decode from the start until past D
        string t; bool done=false;
        if(c.fmt==ZST){ ZSTD_DStream* ds=ZSTD_createDStream(); ZSTD_initDStream(ds); ZSTD_inBuffer in{blk[0].data(),blk[0].size(),0}; vector<char> ob(1<<20);
          size_t scanned=0; while(!done){ ZSTD_outBuffer o{ob.data(),ob.size(),0}; ZSTD_decompressStream(ds,&o,&in); t.append(ob.data(),o.pos); nd+=o.pos;
            bool end=in.pos>=in.size&&o.pos<ob.size(); // find D region
            size_t key=t.find(D, scanned? scanned-1:0);
            if(t.size()>=20){ long h=first_hdr(t, scanned?scanned:0, scanned==0); // advance scanned to last header < D
              string o2; long st=-1; for(long x=h; x>=0; x=first_hdr(t,x+1,false)){ if(x+19>(long)t.size()) break; if(t.compare(x,10,D)>=0){st=x;break;} scanned=x; }
              if(st>=0){ if(collect(t,st,D,o2,end)){ out=o2; done=true; } }
              else if(end){ done=true; } }
            if(end) { if(!done){ string o2; collect(t,scanned,D,o2,true); out=o2; } done=true; }
            (void)key; }
          ZSTD_freeDStream(ds); }
        else { t=dec(c.fmt,blk[0],n); nd+=n; string o2; collect(t,0,D,o2,true); out=o2; }
      } else {
        auto f=[&](size_t j)->int{ string t=bl(j); nd+=t.size(); long h=first_hdr(t,0,j==0); if(h<0||h+19>(long)t.size()) return -1; return t.compare(h,10,D)>=0; };
        size_t lo=0,hi=nb; while(lo<hi){ size_t mid=(lo+hi)/2; int r=f(mid); size_t mm=mid; while(r<0&&mm+1<nb){ r=f(++mm);} if(r<0) r=1; if(r) hi=mid; else lo=mid+1; }
        size_t j=lo?lo-1:0; string t; size_t base0=j; for(;;){ string b=bl(j); nd+=b.size(); t+=b; j++; bool end=j>=nb;
          long h=first_hdr(t,0,base0==0); string o2; if(h>=0){ long st=-1; for(long x=h;x>=0;x=first_hdr(t,x+1,false)){ if(x+19>(long)t.size())break; if(t.compare(x,10,D)>=0){st=x;break;} } if(st>=0&&collect(t,st,D,o2,end)){out=o2;break;} }
          if(end){ out=o2; break; } }
      }
      tt+=now()-s; if(out!=T[i]) bad++; }
    printf("%s\t%s %s\tsize=%zu\tindex=%zu\tavg_ms=%.3f\tavg_decoded_kb=%.0f\tbad=%d\n",base.c_str(),fname[c.fmt],c.B?("blocks "+to_string(c.B/1024)+"K").c_str():"single stream",tot+idx,idx,tt/(3*Q.size())*1e3,nd/(3.0*Q.size())/1024,bad); fflush(stdout);
  }
}
