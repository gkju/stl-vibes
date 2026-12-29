// set and map against std for many kinds of keys, taking turns in one process. A second std with
// another allocator type shows the noise. Before each timing a large block is allocated and freed,
// so that the C library joins the small blocks std gave back now, and not in the next timing.
// usage: against_std rounds seed [texts] ; prints key,container,size,operation,std,std again,ours in ns
#include <vibes/set.hpp>
#include <vibes/map.hpp>
#ifdef FAST
#include <vibes/fastset.hpp>
#include <vibes/fastmap.hpp>
#define OURS(x) fast##x
#else
#define OURS(x) x
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <map>
#include <memory>
#include <new>
#include <random>
#include <set>
#include <string>
#include <vector>
using clk=std::chrono::steady_clock; using u64=std::uint64_t; using str=std::string;
struct two { int a,b; }; struct by_two { bool operator()(const two&x,const two&y) const { return x.a!=y.a?x.a<y.a:x.b<y.b; } };
struct obj { u64 h; long pad[3]; }; struct by_obj { bool operator()(const obj*x,const obj*y) const { return x->h<y->h; } };
static const char* texts="";
static std::mt19937_64 G; static volatile unsigned long sink; static volatile unsigned long zero_v=0;
template<class T> struct other_alloc : std::allocator<T> { using value_type=T; template<class U> struct rebind { using other=other_alloc<U>; }; other_alloc()=default; template<class U> other_alloc(const other_alloc<U>&) noexcept {} };
// ---- keys
#if KIND==0
using K=int; using C=std::less<int>; static K mk(u64 h){ return int(h>>32); }
#elif KIND==1
using K=u64; using C=std::less<u64>; static K mk(u64 h){ return h; }
#elif KIND==2
using K=str; using C=std::less<str>; static K mk(u64 h){ char b[16]; const int n=6+int(h%7); for(int i=0;i<n;++i){ b[i]=char('a'+(h>>(i*5))%26); } return str(b,std::size_t(n)); } // 6 to 12 letters, in place
#elif KIND==3
using K=str; using C=std::less<str>; static K mk(u64 h){ str s; const int n=24+int(h%25); for(int i=0;i<n;++i){ s.push_back(char('a'+(h>>(i*5%60))%26)); h=h*6364136223846793005u+i%2; } return s; } // 24 to 48 letters
#elif KIND==4
using K=str; using C=std::less<str>; static K mk(u64 h){ return "/usr/include/project/"+std::to_string(h%100000000000ull)+".hpp"; } // the same start
#elif KIND==5
using K=two; using C=by_two; static K mk(u64 h){ return {int(h%1000),int(h>>33)}; }
#elif KIND==6
using K=const obj*; using C=by_obj; static std::vector<obj>& pool(){ static std::vector<obj> v=[]{ std::vector<obj> x(1<<19); std::mt19937_64 g(1); for(auto&o:x) o.h=g(); return x; }(); return v; } static K mk(u64 h){ return &pool()[h>>45]; }
#elif KIND==7 || KIND==8
// Real file paths, or real C++ symbols, with three more digits.
#include <fstream>
using K=str; using C=std::less<str>; static std::vector<str>& pool(){ static std::vector<str> v=[]{ std::vector<str> x; std::ifstream f(texts); for(str l;std::getline(f,l);) x.push_back(l); return x; }(); return v; } static K mk(u64 h){ return pool()[(h>>12)%pool().size()]+std::to_string(100+h%900); }
#elif KIND==10
// indices, ordered by a table elsewhere
using K=int; static std::vector<unsigned>& tab(){ static std::vector<unsigned> v=[]{ std::vector<unsigned> x(1<<22); std::mt19937_64 g(3); for(auto&y:x) y=unsigned(g()); return x; }(); return v; } static const unsigned* TT=tab().data(); struct C{ bool operator()(int a,int b)const{ return TT[a]<TT[b]; } }; static K mk(u64 h){ return int(h>>42); }
#elif KIND==11 || KIND==19
#include <string_view>
using K=std::string_view; static std::vector<str>& pool(){ static std::vector<str> v=[]{ std::vector<str> x; std::mt19937_64 g(1); for(int i=0;i<(1<<19);++i){ str y=KIND==19?str("/usr/include/project/"):str(); for(int j=0;j<18;++j) y+=char('a'+g()%26); x.push_back(y); } return x; }(); return v; } static K mk(u64 h){ return pool()[h>>45]; }
#if KIND==11
struct C{ bool operator()(K a,K b)const{ const std::size_t n=std::min(a.size(),b.size()); for(std::size_t i=0;i<n;++i){ const int x=a[i]|32,y=b[i]|32; if(x!=y) return x<y; } return a.size()<b.size(); } };
#else
using C=std::less<K>;
#endif
#elif KIND==12
using K=std::pair<int,int>; using C=std::less<K>; static K mk(u64 h){ return {int(h%1000),int(h>>33)}; }
#elif KIND==13
// a handle that wraps a pointer
struct K{ const obj* p; }; struct C{ bool operator()(K a,K b)const{ return a.p->h<b.p->h; } }; static std::vector<obj>& pool(){ static std::vector<obj> v=[]{ std::vector<obj> x(1<<19); std::mt19937_64 g(1); for(auto&o:x) o.h=g(); return x; }(); return v; } static K mk(u64 h){ return {&pool()[h>>45]}; }
#elif KIND==14
using K=str; using C=std::less<str>; static K mk(u64 h){ static const char* d[]={"/usr/include/project/detail/","/usr/include/project/","/usr/share/doc/project/html/","/srv/build/work/objects/","/srv/build/work/sources/","/etc/","/var/lib/packages/lists/","/opt/tools/bin/"}; return d[h%8]+std::to_string((h>>8)%1000000000ull)+".hpp"; }
#elif KIND==15
using K=str; using C=std::less<str>; static K mk(u64 h){ if(h%200==0) return "!"+std::to_string(h>>50); return "/usr/include/project/"+std::to_string((h>>8)%100000000000ull)+".hpp"; } // one in 200 starts differently
#elif KIND==16
using K=str; using C=std::less<str>; static K mk(u64 h){ return str(500,'s')+std::to_string(h%100000000000ull); }
#elif KIND==17
using K=str; using C=std::less<str>; static K mk(u64 h){ char b[40]; std::snprintf(b,40,"2026-%02d-%02dT%02d:%02d:%02d.%06d",int(1+h%12),int(1+(h>>5)%28),int((h>>10)%24),int((h>>16)%60),int((h>>23)%60),int((h>>30)%1000000)); return b; }
#elif KIND==18
using K=str; using C=std::less<str>; static K mk(u64 h){ char b[40]; std::snprintf(b,40,"%020llu",(unsigned long long)(h%1000000000ull)); return b; }
#elif KIND==23
// indices again, but the comparator holds the pointer to the table
using K=int; static std::vector<unsigned>& tab(){ static std::vector<unsigned> v=[]{ std::vector<unsigned> x(1<<22); std::mt19937_64 g(3); for(auto&y:x) y=unsigned(g()); return x; }(); return v; } struct C{ const unsigned* t=tab().data(); bool operator()(int a,int b)const{ return t[a]<t[b]; } }; static K mk(u64 h){ return int(h>>42); }
#elif KIND==21
using K=long; struct C{ bool operator()(long a,long b)const{ return (a^0x5555)<(b^0x5555); } }; static K mk(u64 h){ return long(h>>1); }
#elif KIND==22
struct K{ long a,b; }; struct C{ bool operator()(const K&x,const K&y)const{ return x.a!=y.a?x.a<y.a:x.b<y.b; } }; static K mk(u64 h){ return {long(h>>8),1}; }
#endif
#if MAP
template<class A> using stdc=std::map<K,int,C,A>; using P=std::pair<const K,int>; using ours=vibes::OURS(map)<K,int,C>;
#else
template<class A> using stdc=std::set<K,C,A>; using P=K; using ours=vibes::OURS(set)<K,C>;
#endif
using S0=stdc<std::allocator<P>>; using S1=stdc<other_alloc<P>>;
template<class S> [[gnu::always_inline]] inline void put(S& s,const K& k){
#if MAP
 s.emplace(k,1);
#else
 s.insert(k);
#endif
}
template<class E> [[gnu::always_inline]] inline unsigned long val(const E& e){
#if MAP
 return (unsigned long)e.second;
#elif KIND==5 || KIND==22
 return (unsigned long)e.b;
#elif KIND==10 || KIND==21 || KIND==23
 return (unsigned long)e;
#elif KIND==12
 return (unsigned long)e.second;
#elif KIND==13
 return (unsigned long)e.p;
#elif KIND==6
 return (unsigned long)e;
#elif KIND>=2
 return e.size();
#else
 return (unsigned long)e;
#endif
}
constexpr int Q=4096;
#define NI [[gnu::noinline]]
template<class S> NI unsigned long find_t(const S* c,const int* w,const K* q){ unsigned long s=0; for(int i=0;i<Q;++i){ const S& x=c[w[i]]; auto f=x.find(q[i]); s+=f!=x.end()?val(*f):1; } return s; }
template<class S> NI unsigned long find_d(const S* c,const int* w,const K* q){ const unsigned long z=zero_v; unsigned long s=0; for(int i=0;i<Q;++i){ const std::size_t j=std::size_t(i)+(s&z); const S& x=c[w[j]]; auto f=x.find(q[j]); s=f!=x.end()?val(*f):1; } return s; }
template<class S> NI unsigned long low_t(const S* c,const int* w,const K* q){ unsigned long s=0; for(int i=0;i<Q;++i){ const S& x=c[w[i]]; auto f=x.lower_bound(q[i]); s+=f!=x.end()?val(*f):1; } return s; }
template<class S> NI unsigned long low_d(const S* c,const int* w,const K* q){ const unsigned long z=zero_v; unsigned long s=0; for(int i=0;i<Q;++i){ const std::size_t j=std::size_t(i)+(s&z); const S& x=c[w[j]]; auto f=x.lower_bound(q[j]); s=f!=x.end()?val(*f):1; } return s; }
template<class S> NI void ins(S* c,int p,const K* q,int k){ for(int j=0;j<k;++j) for(int i=0;i<p;++i) put(c[i],q[i*k+j]); }
template<class S> NI unsigned long del(S* c,int p,const K* q,int k){ unsigned long s=0; for(int j=0;j<k;++j) for(int i=0;i<p;++i) s+=c[i].erase(q[i*k+j]); return s; }
template<class S> NI unsigned long walk(const S* c,int p){ unsigned long s=0; for(int i=0;i<p;++i) for(auto&& e:c[i]) s+=val(e); return s; }
template<class S> NI void copy(void* to,const S* c,int p){ S* t=static_cast<S*>(to); for(int i=0;i<p;++i) ::new(t+i) S(c[i]); }
template<class S> NI void kill(void* at,int p){ S* t=static_cast<S*>(at); for(int i=0;i<p;++i) t[i].~S(); }
template<class S> NI unsigned long life(const K* q,int n,int p){ unsigned long r=0; for(int i=0;i<p;++i){ S s; for(int j=0;j<n;++j) put(s,q[i*n+j]); r+=s.size(); } return r; }
template<class S> NI void grow(void* to,const K* q,int n,int p){ S* t=static_cast<S*>(to); for(int i=0;i<p;++i){ ::new(t+i) S; for(int j=0;j<n;++j) put(t[i],q[i*n+j]); } }
static double since(clk::time_point a){ return std::chrono::duration<double,std::nano>(clk::now()-a).count(); }
enum { HIT,HITD,MISS,MISSD,LOW,LOWD,INS,DEL,WALK,COPY,KILL,LIFE,GROW,OPS };
static const char* names[]={"find_hit","find_hit_chain","find_miss","find_miss_chain","lower_bound","lower_bound_chain","insert_one","erase_one","walk","copy","destroy_copy","whole_life","fill"};
static std::vector<double> T[3][OPS];
struct input { int n,p,k; std::vector<K> keys,hit,miss,fresh; std::vector<int> w; };
template<class S> struct side { std::vector<S> c; void* raw=nullptr; int p=0; void make(const input& in){ p=in.p; c=std::vector<S>(std::size_t(p)); for(int i=0;i<p;++i) for(int j=0;j<in.n;++j) put(c[std::size_t(i)],in.keys[std::size_t(i*in.n+j)]); raw=std::aligned_alloc(64,(sizeof(S)*std::size_t(p)+63)/64*64); } void drop(){ c=std::vector<S>(); std::free(raw); }
 void run(int op,int v,const input& in){ double t=0; auto lookups=[&](auto f,const std::vector<K>& q){ auto a=clk::now(); sink=f(c.data(),in.w.data(),q.data()); t=since(a)/Q; };
  switch(op){ case HIT: if(!in.n) return; lookups(find_t<S>,in.hit); break; case HITD: if(!in.n) return; lookups(find_d<S>,in.hit); break; case MISS: lookups(find_t<S>,in.miss); break; case MISSD: lookups(find_d<S>,in.miss); break; case LOW: lookups(low_t<S>,in.miss); break; case LOWD: lookups(low_d<S>,in.miss); break;
   case INS: { auto a=clk::now(); ins(c.data(),p,in.fresh.data(),in.k); t=since(a)/(p*in.k); break; } case DEL: { auto a=clk::now(); sink=del(c.data(),p,in.fresh.data(),in.k); t=since(a)/(p*in.k); break; }
   case WALK: { const int r=std::max(1,4096/(p*std::max(in.n,1))); auto a=clk::now(); for(int i=0;i<r;++i) sink=walk(c.data(),p); t=since(a)/(double(r)*p*std::max(in.n,1)); break; }
   case COPY: { auto a=clk::now(); copy(raw,c.data(),p); t=since(a)/p; break; } case KILL: { auto a=clk::now(); kill<S>(raw,p); t=since(a)/p; break; }
   case LIFE: { auto a=clk::now(); sink=life<S>(in.keys.data(),in.n,p); t=since(a)/p; break; } case GROW: { auto a=clk::now(); grow<S>(raw,in.keys.data(),in.n,p); t=since(a)/p; kill<S>(raw,p); break; } }
  T[v][op].push_back(t); } };
static const bool clean=!std::getenv("UNCLEAN"); static const int solo=std::getenv("SOLO")?std::atoi(std::getenv("SOLO")):-1;
int main(int argc,char** argv){ const int rounds=argc>1?std::atoi(argv[1]):4; G.seed(argc>2?std::strtoull(argv[2],0,10):1); if(argc>3) texts=argv[3]; const char* only=argc>4?argv[4]:nullptr;
 
#ifndef SIZES
#define SIZES 0,1,2,4,8,16,32,100,1000,100000
#endif
 for(int n:{SIZES}) { for(auto& a:T) for(auto& b:a) b.clear();
  for(int r=0;r<(n>=100000?std::max(1,rounds/2):rounds);++r) { input in; in.n=n; in.p=std::clamp(8192/std::max(n,1),1,1024); in.k=std::max(1,1024/in.p);
   auto key=[]{ return mk(G()); }; for(int i=0;i<in.n*in.p;++i) in.keys.push_back(key());
   side<S0> a; side<S1> b; side<ours> o; auto m=[&](auto& x,int v){ if(solo<0||solo==v) x.make(in); }; if(r%2){ m(a,0); m(o,2); m(b,1); } else { m(o,2); m(b,1); m(a,0); }
   for(int t=0;t<6;++t) { in.hit.clear(); in.miss.clear(); in.w.clear(); in.fresh.clear(); in.w.resize(Q);
    for(int i=0;i<Q;++i){ const int w=int(G()%unsigned(in.p)); in.w[std::size_t(i)]=w; if(n) in.hit.push_back(in.keys[std::size_t(w*n)+G()%unsigned(n)]); in.miss.push_back(key()); } for(int i=0;i<in.p*in.k;++i) in.fresh.push_back(key());
    for(int op=0;op<OPS;++op) { if(only&&!std::strstr(only,names[op])&&!(op==KILL&&std::strstr(only,"copy"))&&!((op==DEL||op==INS)&&(std::strstr(only,"insert_one")||std::strstr(only,"erase_one")))) continue; if(n>=100000&&(op==LIFE||op==GROW)&&t>1) continue;
     const int s=(t+r)%3; for(int i=0;i<3;++i) { const int v=(s+i*(r%2?1:2))%3; if(solo>=0&&v!=solo) { T[v][op].push_back(0); continue; } if(clean) { void* volatile big=std::malloc(65536); std::free(big); } if(v==0) a.run(op,0,in); else if(v==1) b.run(op,1,in); else o.run(op,2,in); } } }
   a.drop(); b.drop(); o.drop(); }
  auto med=[](std::vector<double> v){ if(v.empty()) return 0.0; std::nth_element(v.begin(),v.begin()+long(v.size()/2),v.end()); return v[v.size()/2]; };
  for(int op=0;op<OPS;++op) if(!T[0][op].empty()) std::printf("%d,%s,%d,%s,%.3f,%.3f,%.3f\n",KIND,MAP?"map":"set",n,names[op],med(T[0][op]),med(T[1][op]),med(T[2][op]));
  std::fflush(stdout); } }
