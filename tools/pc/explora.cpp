// SPDX-License-Identifier: GPL-3.0-only
// joga ROTEIRO : executa um roteiro. linhas/itens: "N" espera N quadros | Botao[+Botao][:dur] | foto=NOME | save=ARQ load=ARQ | bot=N[:semente] | hash | p=ADDR:HEX(poke) | r=ADDR:n
#include "native.h"
#include "game.h"
#include "desenha.h"
#include <cstdlib>
#include <string>
#include <sstream>
#include <signal.h>
#include <unistd.h>
using namespace cps2recomp;
std::vector<uint8_t> G;
static std::vector<uint8_t> L(const char*p){FILE*f=fopen(p,"rb");if(!f){perror(p);exit(1);}fseek(f,0,2);std::vector<uint8_t>v(ftell(f));rewind(f);fread(v.data(),1,v.size(),f);fclose(f);return v;}
static NativeBoard*B; static long fr=0; 
static uint32_t H(){auto&b=*B;uint32_t h=2166136261u;auto mix=[&](const uint8_t*q,size_t m){for(size_t i=0;i<m;i+=4){uint32_t w=q[i]<<24|q[i+1]<<16|q[i+2]<<8|q[i+3];h=(h^w)*16777619u;}};mix(b.ram,sizeof b.ram);mix(b.videoRam,sizeof b.videoRam);mix(&b.objectRam[0][0],sizeof b.objectRam);return h;}
static void alrm(int){printf("TRAVOU no quadro %ld pc=%06x a7=%06x\n",fr,B->cpu.pc,B->cpu.a[7]);fflush(stdout);_exit(9);}
static int trace,god,p2on;static uint16_t pad2;
static void Q(uint16_t pad){B->players[0]=pad;if(p2on)B->players[1]=pad2;if(god&&B->ram[0x8641]){B->ram[0x8641]=0x70;}alarm(3);B->RunFrame(getenv("INT")?M68K::Mode::Interpreter:M68K::Mode::Native);alarm(0);uint8_t r[16];while(B->PopSound(r));fr++;if(trace)printf("f=%ld h=%08x\n",fr,H());}
static uint16_t bt(const std::string&s){static std::pair<const char*,int>t[]={{"R",1},{"L",2},{"D",4},{"U",8},{"B",16},{"A",32},{"SEL",64},{"USE",128},{"ST",0x400},{"Z",0x800}};uint16_t p=0;std::stringstream z(s);std::string w;while(getline(z,w,'+')){bool ok=0;for(auto&k:t)if(w==k.first)p|=k.second,ok=1;if(!ok){printf("botao? %s\n",w.c_str());exit(1);}}return p;}
#define NI __attribute__((no_instrument_function))
#include <map>
#include <new>
#include <algorithm>
static std::vector<std::pair<uintptr_t,int>> FA; static uint32_t fc[20000]; static uint8_t mapa[1<<21][1]; static std::vector<int> idx;static uintptr_t lo,hi;
extern "C" NI void __cyg_profile_func_enter(void*f,void*){uintptr_t a=(uintptr_t)f;if(a>=lo&&a<=hi){int i=idx[(a-lo)];if(i>=0)fc[i]++;}}
extern "C" NI void __cyg_profile_func_exit(void*,void*){}
static std::vector<uint32_t> cab; 
static void prep(){for(size_t k=0;k<kNativeCode.entryCount;k++){}size_t nr=0;for(size_t k=0;k<kNativeCode.entryCount;k++)nr=std::max<size_t>(nr,kNativeCode.routineOf[k]+1);lo=~0ull;hi=0;for(size_t r=0;r<nr;r++){uintptr_t a=(uintptr_t)kNativeCode.routines[r];lo=std::min(lo,a);hi=std::max(hi,a);}idx.assign(hi-lo+1,-1);for(size_t r=0;r<nr;r++)idx[(uintptr_t)kNativeCode.routines[r]-lo]=r;cab.resize(nr);}
#include <array>
struct St{std::vector<uint8_t>m;long f;int vis=0;int pai=-1;};
int main(int n,char**v){ // explora SEMENTE ESTADO_INICIAL MILHOES_DE_QUADROS DIR
 signal(SIGALRM,alrm);prep();god=1;setvbuf(stdout,0,_IOLBF,0);
 G=L(ROOT "/work/ddsom/n64fs_native/gfx.bin");auto p=L(ROOT "/work/ddsom/n64fs/program.bin"),o=L(ROOT "/work/ddsom/n64fs/opcodes.bin");
 static NativeBoard b;B=&b;b.program=p.data();b.opcodes=o.data();b.programSize=p.size();SetProgram(p.data(),p.size());SetProgramOpcodes(o.data());b.Reset();b.optimizePolling=true;
 uint32_t x=atoi(v[1])*2654435761u;auto R=[&](int k){x^=x<<13;x^=x>>17;x^=x<<5;return int(x%k);};
 for(int i=0;i<780;i++)Q(0);auto tap=[&](int q,int d,int w){while(d--)Q(q);while(w--)Q(0);};
 for(int i=0;i<7;i++)tap(0x800,6,10);tap(0,1,130);tap(0x400,6,200);int ch=atoi(v[2]);p2on=n>5;if(p2on){pad2=0x800;tap(0,6,10);pad2=0;tap(0,1,40);pad2=0x400;tap(0,6,60);pad2=0;}for(int i=0;i<ch;i++)tap(1,4,16);tap(16,6,60);tap(16,6,60);tap(16,6,600);
 std::vector<St> A;std::map<std::array<int,8>,int>M;long tot=0,lim=atof(v[3])*1e6;std::string dir=v[4];
 std::map<int,std::vector<int>>F;
 auto grava=[&]{FILE*f=fopen((dir+"/uso.bin").c_str(),"wb");fwrite(fc,4,cab.size(),f);fclose(f);};
 auto key=[&]{auto c=[&](int r){return b.cpsA[r]>>6;};return std::array<int,8>{b.ram[0x8034],b.ram[0x8036],b.ram[0x8048],c(8)/2,0,0,b.ram[0x86ef],b.ram[0x86f0]*256+b.ram[0x86f1]};};
 auto add=[&](int pai){auto k=key();auto it=M.find(k);if(it!=M.end())return;static std::map<int,int>cap;int&cc=cap[k[0]<<16|k[1]<<8|k[2]];if(cc>=250){return;}cc++;St s;s.m.assign((uint8_t*)&b,(uint8_t*)&b+sizeof b);s.f=fr;s.pai=pai;M[k]=A.size();F[k[0]<<16|k[1]<<8|k[2]].push_back(A.size());A.push_back(std::move(s));
   printf("cel %zu <- %d f=%ld fase=%d.%d.%d s2=%d,%d s3=%d xp=%x%04x tot=%ld\n",A.size()-1,pai,fr,k[0],k[1],k[2],k[3],k[4],k[5],k[6],k[7],tot);if((A.size()-1)%5)return;char nm[200];snprintf(nm,200,"%s/%04zu",dir.c_str(),A.size()-1);Foto(b,(std::string(nm)+".ppm").c_str());FILE*f=fopen((std::string(nm)+".st").c_str(),"wb");fwrite(&b,1,sizeof b,f);fwrite(&fr,8,1,f);fclose(f);};
 if(getenv("DE")){std::stringstream z(getenv("DE"));std::string it;while(z>>it){FILE*f=fopen(it.c_str(),"rb");if(!f)continue;static uint8_t t[sizeof(NativeBoard)];if(fread(t,1,sizeof t,f)!=sizeof t){fclose(f);continue;}fread(&fr,8,1,f);fclose(f);const uint8_t*pr=b.program,*op=b.opcodes;void*vt=*(void**)&b;memcpy((void*)&b,t,sizeof b);*(void**)&b=vt;b.program=pr;b.opcodes=op;b.cpu.~M68K();new((void*)&b.cpu)M68K(b);{auto*q=&((NativeBoard*)t)->cpu;auto&c=b.cpu;
#define CC(x) memcpy((void*)&c.x,(void*)&q->x,sizeof c.x)
CC(d);CC(a);CC(otherSP);CC(writeHash);CC(pc);CC(flagC);CC(flagV);CC(flagZ);CC(flagN);CC(flagX);CC(supervisor);CC(trace);CC(interruptMask);CC(stopped);CC(cycles);CC(budget);CC(waitCycles);CC(waitResume);CC(waitStack);CC(waitClears);CC(waitArmed);c.SetInterruptLevel(q->InterruptLevel());c.ram=b.ram;c.video=b.videoRam;c.videoSize=sizeof b.videoRam;c.extra=b.extraRam;c.objWrite=b.objectRam[b.objectBank^1];c.rom=pr;c.opcodes=op;c.romSize=b.programSize;}b.pollValid=false;add(-1);}}
 else add(-1);
 while(tot<lim){ // escolhe: metade das vezes entre as 12 mais novas, senao a menos visitada de 4 sorteadas
  int k; int rr=R(10); if(rr<3){int w=A.size()<12?A.size():12;k=A.size()-1-R(w);}else if(rr<8){auto it=F.begin();std::advance(it,F.size()>8&&R(2)?F.size()-1-R(8):R(F.size()));auto&l=it->second;int w=l.size()<10?l.size():10;k=l[l.size()-1-R(w)];}else{k=R(A.size());for(int i=0;i<3;i++){int q=R(A.size());if(A[q].vis<A[k].vis)k=q;}}
  A[k].vis++;memcpy((void*)&b,A[k].m.data(),sizeof b);fr=A[k].f;int m=120+R(900);uint16_t dir=1;int hold=0;int est=R(4);
  while(m-->0){if(hold--<=0){static uint16_t ds[]={1,1,1,1,1,9,5,9,5,8,4,8,4,2,0,2};dir=est==3?ds[5+R(11)]:ds[R(16)];hold=5+R(60);}uint16_t q=dir;if(est!=2&&(R(3)==0||(fr%12)<4))q|=16;if(R(60)==0)q|=32;if(R(120)==0)q|=128;if(R(200)==0)q|=64;if(fr%600<5)q|=0x800;if(fr%600>200&&fr%600<206)q|=0x400;if(p2on){static uint16_t d2;static int h2;if(h2--<=0){static uint16_t ds[]={1,1,1,1,2,9,5,8,4,2,0};d2=ds[R(11)];h2=5+R(50);}pad2=d2|(R(3)==0?16:0)|(R(60)==0?32:0)|(R(200)==0?128:0)|(R(400)==0?64:0)|(fr%600>100&&fr%600<106?0x800:0)|(fr%600>300&&fr%600<306?0x400:0);}Q(q);tot++;add(k);if(tot%500000==0)grava();}
 }
 grava();printf("total %zu celulas, quadros %ld interp=%llu\n",A.size(),tot,(unsigned long long)b.cpu.interpreted);}
