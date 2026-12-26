// SPDX-License-Identifier: GPL-3.0-only
// joga ROTEIRO : executa um roteiro. linhas/itens: "N" espera N quadros | Botao[+Botao][:dur] | foto=NOME | save=ARQ load=ARQ | bot=N[:semente] | hash | p=ADDR:HEX(poke) | r=ADDR:n
#include "native.h"
#include "game.h"
#include "desenha.h"
#include <cstdlib>
#include <string>
#include <sstream>
#include <signal.h>
#include <map>
#include <algorithm>
extern std::vector<uint8_t> G;
#include "anal.h"
#include <unistd.h>
using namespace cps2recomp;
std::vector<uint8_t> G;
static std::vector<uint8_t> L(const char*p){FILE*f=fopen(p,"rb");if(!f){perror(p);exit(1);}fseek(f,0,2);std::vector<uint8_t>v(ftell(f));rewind(f);fread(v.data(),1,v.size(),f);fclose(f);return v;}
static NativeBoard*B; static long fr=0; 
static uint32_t H(){auto&b=*B;uint32_t h=2166136261u;auto mix=[&](const uint8_t*q,size_t m){for(size_t i=0;i<m;i+=4){uint32_t w=q[i]<<24|q[i+1]<<16|q[i+2]<<8|q[i+3];h=(h^w)*16777619u;}};mix(b.ram+0x1000,0xF000);mix(b.videoRam,sizeof b.videoRam);mix(&b.objectRam[0][0],sizeof b.objectRam);return h;}
static void alrm(int){printf("TRAVOU no quadro %ld pc=%06x a7=%06x\n",fr,B->cpu.pc,B->cpu.a[7]);fflush(stdout);_exit(9);}
static int trace,god,an;static FILE*sn;static std::vector<uint16_t>pads;
static void Q(uint16_t pad){if(sn)pads.push_back(pad);B->players[0]=pad;if(god&&B->ram[0x8641]){B->ram[0x8641]=0x70;}alarm(3);B->RunFrame(getenv("INT")?M68K::Mode::Interpreter:M68K::Mode::Native);alarm(0);uint8_t r[16];while(B->PopSound(r));fr++;if(an)Anal(*B,false);if(trace==2)printf("f=%ld pc=%06x ciclos=%llu passadas=%u pulos=%llu\n",fr,B->cpu.pc,(unsigned long long)B->cpu.cycles,B->passRun,(unsigned long long)B->pollSkipped);else if(trace)printf("f=%ld h=%08x\n",fr,H());}
static uint16_t bt(const std::string&s){static std::pair<const char*,int>t[]={{"R",1},{"L",2},{"D",4},{"U",8},{"B",16},{"A",32},{"SEL",64},{"USE",128},{"ST",0x400},{"Z",0x800}};uint16_t p=0;std::stringstream z(s);std::string w;while(getline(z,w,'+')){bool ok=0;for(auto&k:t)if(w==k.first)p|=k.second,ok=1;if(!ok){printf("botao? %s\n",w.c_str());exit(1);}}return p;}
int main(int n,char**v){signal(SIGALRM,alrm);god=getenv("GOD")!=0;trace=getenv("TRACE")?atoi(getenv("TRACE")):0;
 G=L(ROOT "/work/ddsom/n64fs_native/gfx.bin");auto p=L(ROOT "/work/ddsom/n64fs/program.bin"),o=L(ROOT "/work/ddsom/n64fs/opcodes.bin");
 static NativeBoard b;B=&b;b.program=p.data();b.opcodes=o.data();b.programSize=p.size();SetProgram(p.data(),p.size());SetProgramOpcodes(o.data());b.Reset();b.optimizePolling=true;
 std::string all;for(int i=1;i<n;i++)all+=std::string(v[i])+" ";for(char&c:all)if(c==',')c=' ';std::stringstream z(all);std::string it;
 while(z>>it){ if(isdigit(it[0])){for(int i=atoi(it.c_str());i--;)Q(0);}
  else if(it=="hash")printf("f=%ld h=%08x pc=%06x\n",fr,H(),b.cpu.pc);
  else if(it.rfind("foto=",0)==0)Foto(b,it.c_str()+5);
  else if(it=="anal"){if(an)Anal(b,true);an=1;}
  else if(it.rfind("amostra=",0)==0){std::map<uint32_t,int>h;int n=atoi(it.c_str()+8);for(int i=0;i<n;i++){b.cpu.Run(b.cpu.cycles+7,M68K::Mode::Native);h[b.cpu.pc]++;}std::vector<std::pair<int,uint32_t>>o;for(auto&k:h)o.push_back({k.second,k.first});std::sort(o.rbegin(),o.rend());for(size_t i=0;i<o.size()&&i<28;i++)printf("%06x:%d ",o[i].second,o[i].first);puts("");}
  else if(it.rfind("passos=",0)==0){int n=atoi(it.c_str()+7);b.schedulerPassSeen=false;std::map<uint32_t,int>h;for(int i=0;i<n;i++){b.cpu.Run(b.cpu.cycles+2,M68K::Mode::Native);h[b.cpu.pc]++;}for(uint32_t p:{0x932,0x938,0x93e,0x952,0x95e,0x960,0xa8c,0xa86,0xa9c,0xee080,0xee090,0xee0fa,0x39974,0x398ea,0x1ed2,0x1df14,0x1e3a6})printf("%06x:%d ",p,h[p]);puts("");}
  else if(it=="cmp"){auto ate=[&]{for(int i=0;i<20000;i++){b.cpu.Run(b.cpu.cycles+2,M68K::Mode::Native);if(b.cpu.pc==0x93e&&b.cpu.d[0]==0)break;if(b.cpu.pc==0x932)break;}};b.schedulerPassSeen=false;
   for(int q=0;q<4;q++){ate();static uint8_t r0[65536];static uint32_t g0[17];uint32_t g[17];memcpy(g,b.cpu.d,32);memcpy(g+8,b.cpu.a,32);g[16]=b.cpu.writeHash;if(q){for(int i=0;i<65536;i++)if(r0[i]!=b.ram[i])printf(" %04x:%02x>%02x",i,r0[i],b.ram[i]);for(int i=0;i<17;i++)if(g[i]!=g0[i])printf(" g%d:%x>%x",i,g0[i],g[i]);printf(" | pc=%x\n",b.cpu.pc);}memcpy(r0,b.ram,65536);memcpy(g0,g,68);b.cpu.Run(b.cpu.cycles+40,M68K::Mode::Native);}}
  else if(it=="pq"){ // passadas por quadro, botao apertado
   for(int q=0;q<8;q++){int n=0,w=0;uint64_t t=b.cpu.cycles;b.players[0]=16;for(int half=0;half<2;half++){uint64_t e=b.cpu.cycles+(half?22*1024:240*1024);if(getenv("INT")){while(b.cpu.cycles<e){b.cpu.Run(b.cpu.cycles+1,M68K::Mode::Interpreter);n+=b.cpu.pc==0xee080;w+=b.cpu.pc==0x39974;}}if(!half)b.cpu.SetInterruptLevel(2);}printf("quadro %d: %d passadas, %d chamadas\n",q,n,w);}}
  else if(it=="tit"){static uint8_t g[384*224*3];Desenha(b,g);int c=0;for(int x=190;x<215;x++)for(int y=25;y<45;y++){uint8_t*o=g+(y*384+x)*3;c+=o[0]>120&&o[1]<90;}printf("%s\n",c>100?"TITULO":"entrou");}
  else if(it.rfind("save=",0)==0){FILE*f=fopen(it.c_str()+5,"wb");b.cpu.ram=0;fwrite(&b,1,sizeof b,f);b.cpu.ram=b.ram;fwrite(&fr,8,1,f);fclose(f);}
  else if(it.rfind("load=",0)==0){static uint8_t t[sizeof(NativeBoard)];FILE*f=fopen(it.c_str()+5,"rb");fread(t,1,sizeof t,f);fread(&fr,8,1,f);fclose(f);
    auto*s=(NativeBoard*)t;auto*pp=b.program,*oo=b.opcodes;
    // copia tudo menos ponteiros
    void*vt0=*(void**)&b; size_t c0=offsetof(NativeBoard,cpu);static uint8_t cp[sizeof(M68K)];memcpy(cp,&b.cpu,sizeof cp);
    #define F(x) memcpy(&b.x,&s->x,sizeof b.x)
    F(ram);F(videoRam);F(objectRam);F(extraRam);F(soundRam);F(cpsA);F(cpsB);F(objectRegs);F(objectBank);F(objects);F(lastObject);F(priorityControl);F(palette);F(schedulerPassSeen);F(schedulerWorked);F(passRun);F(passState);F(passWrites);F(eeprom);F(soundRead);F(soundWrite);
    b.pollValid=false;auto&c=b.cpu;auto&q=s->cpu;
    #define C(x) memcpy(&c.x,&q.x,sizeof c.x)
    C(d);C(a);C(otherSP);C(writeHash);C(pc);C(flagC);C(flagV);C(flagZ);C(flagN);C(flagX);C(supervisor);C(trace);C(interruptMask);C(stopped);C(cycles);C(budget);C(waitCycles);C(waitResume);C(waitStack);C(waitClears);C(waitArmed);c.SetInterruptLevel(q.InterruptLevel());c.objWrite=b.objectRam[b.objectBank^1];}
  else if(it.rfind("p=",0)==0){unsigned a;char hx[256];sscanf(it.c_str(),"p=%x:%s",&a,hx);for(char*q=hx;*q;q+=2,a++){unsigned x;sscanf(q,"%2x",&x);b.ram[a&0xffff]=x;}}
  else if(it.rfind("st=",0)==0){FILE*f=fopen(it.c_str()+3,"rb");auto*pp=b.program,*oo=b.opcodes;static uint8_t t[sizeof b];fread(t,1,sizeof t,f);fread(&fr,8,1,f);fclose(f);auto*s=(NativeBoard*)t;
    #define F(x) memcpy(&b.x,&s->x,sizeof b.x)
    F(ram);F(videoRam);F(objectRam);F(extraRam);F(soundRam);F(cpsA);F(cpsB);F(objectRegs);F(objectBank);F(objects);F(lastObject);F(priorityControl);F(palette);F(schedulerPassSeen);F(schedulerWorked);F(passRun);F(passState);F(passWrites);F(eeprom);F(soundRead);F(soundWrite);
    b.pollValid=false;auto&c=b.cpu;auto&q=s->cpu;
    C(d);C(a);C(otherSP);C(writeHash);C(pc);C(flagC);C(flagV);C(flagZ);C(flagN);C(flagX);C(supervisor);C(trace);C(interruptMask);C(stopped);C(cycles);C(budget);C(waitCycles);C(waitResume);C(waitStack);C(waitClears);C(waitArmed);c.SetInterruptLevel(q.InterruptLevel());c.objWrite=b.objectRam[b.objectBank^1];}
  else if(it.rfind("snap=",0)==0){sn=fopen(it.c_str()+5,"wb");auto w4=[&](uint32_t x){uint8_t q[4]={uint8_t(x>>24),uint8_t(x>>16),uint8_t(x>>8),uint8_t(x)};fwrite(q,1,4,sn);};auto h=[&](const uint16_t*q,int k){while(k--){fputc(*q>>8,sn);fputc(*q&255,sn);q++;}};
    w4(0x534E5031);w4(0);fwrite(b.ram,1,sizeof b.ram,sn);fwrite(b.videoRam,1,sizeof b.videoRam,sn);fwrite(b.objectRam,1,sizeof b.objectRam,sn);fwrite(b.extraRam,1,sizeof b.extraRam,sn);fwrite(b.soundRam,1,sizeof b.soundRam,sn);
    h(b.cpsA,32);h(b.cpsB,32);h(b.objectRegs,6);h(b.objects,0x1000);h(b.palette,0xC00);h(b.eeprom.words,64);auto&c=b.cpu;for(int i=0;i<8;i++)w4(c.d[i]);for(int i=0;i<8;i++)w4(c.a[i]);w4(c.otherSP);w4(c.pc);
    w4(c.flagC|c.flagV<<1|c.flagZ<<2|c.flagN<<3|c.flagX<<4|c.supervisor<<5|c.trace<<6|c.stopped<<7);w4(c.interruptMask);w4(c.InterruptLevel());w4(c.writeHash);w4(b.objectBank);w4(b.lastObject);w4(b.priorityControl);w4(b.schedulerPassSeen|b.schedulerWorked<<1);w4(0);w4(0);pads.clear();b.passRun=0;b.pollValid=false;}
  else if(it=="fimsnap"){for(auto x:pads){fputc(x>>8,sn);fputc(x&255,sn);}fseek(sn,4,0);uint32_t k=pads.size();for(int q=24;q>=0;q-=8)fputc(k>>q&255,sn);fclose(sn);sn=0;}
  else if(it.rfind("ram=",0)==0){FILE*f=fopen(it.c_str()+4,"ab");fwrite(b.ram,1,65536,f);fclose(f);}
  else if(it.rfind("r=",0)==0){unsigned a,m;sscanf(it.c_str(),"r=%x:%u",&a,&m);printf("%06x:",a);for(;m--;a++)printf(" %02x",b.Read8(a));puts("");}
  else if(it.rfind("bot=",0)==0){int m;unsigned s=1;sscanf(it.c_str(),"bot=%d:%u",&m,&s);uint32_t x=s*2654435761u;auto R=[&](int k){x^=x<<13;x^=x>>17;x^=x<<5;return x%k;};uint16_t dir=1;int hold=0;
    while(m-->0){if(hold--<=0){static uint16_t ds[]={1,1,1,1,1,9,5,9,5,8,4,8,4,2,0,2};dir=ds[R(16)];hold=5+R(60);}uint16_t q=dir;if(R(3)==0||(fr%12)<4)q|=16;if(R(60)==0)q|=32;if(fr%600<5)q|=0x800;if(fr%600>200&&fr%600<206)q|=0x400;Q(q);}}
  else{auto c=it.find(':');int d=c==std::string::npos?6:atoi(it.c_str()+c+1);uint16_t q=bt(it.substr(0,c));while(d--)Q(q);for(int i=0;i<10;i++)Q(0);}
 } printf("fim f=%ld pc=%06x interp=%llu\n",fr,b.cpu.pc,(unsigned long long)b.cpu.interpreted);}
