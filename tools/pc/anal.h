// SPDX-License-Identifier: GPL-3.0-only
// estatisticas do quadro: camadas, conflito de posse, rolagem por linha
#pragma once
#include <set>
#include <string>
inline void Anal(cps2recomp::NativeBoard&v,bool imprime){
 static long nf,tile,conf,confF,rs,irr,obj255;static long pl[3];static std::set<int> pals[3];static size_t mp[3];static long depth[6];static long sxchg[3];static uint32_t ls[3];static long rowsdist;
 static long dirs[3],pmud[3];static std::vector<uint16_t> pv[3];
 uint16_t control=v.cpsB[0x13],vc=v.cpsA[17];auto W=[&](const uint8_t*p){return (p[0]<<8)|p[1];};
 unsigned l0=(control>>6)&3,l1=(control>>8)&3,l2=(control>>10)&3,l3=(control>>12)&3; auto P=[&](int l){return (v.priorityControl>>(4*l))&15u;};
 unsigned p0=P(l0),p1=P(l1),p2=P(l2),p3=P(l3); if(!l0){l0=l1;l1=0;p0=p1;} if(!l1){l1=l2;l2=0;p1=p2;} if(!l2){l2=l3;l3=0;p2=p3;}
 uint32_t masks[8]={255},m0=0xAA,m1=0xCC; if(p0>p1)m0&=~0x88u;if(p0>p2)m0&=~0xA0u;if(p1>p2)m1&=~0xC0u;
 for(unsigned n=1;n<8;n++){if(n<=p0&&n<=p1&&n<=p2){masks[n]=0xFE;continue;}if(n<=p0)masks[n]|=m0;if(n<=p1)masks[n]|=m1;if(n<=p2)masks[n]|=0xF0;}
 struct T{int x,y,d,i;uint32_t at;bool fx,fy;};std::vector<T> q; int xo=64-v.objectRegs[4],yo=16-v.objectRegs[5];
 for(int i=0;i<=v.lastObject;i+=4){int x=v.objects[i],y=v.objects[i+1];uint32_t mask=masks[(x>>13)&7];uint32_t code=v.objects[i+2]+((y&0x6000u)<<3);uint16_t a=v.objects[i+3];if(a&0x80){x+=v.objectRegs[4];y+=v.objectRegs[5];}
  int ac=((a>>8)&15)+1,dn=((a>>12)&15)+1;bool fx=a&0x20,fy=a&0x40;int d=mask==0xfe?0:mask==0xfc?1:mask==0xf0?2:mask==0?3:mask==255?5:4;
  for(int ty=0;ty<dn;ty++)for(int tx=0;tx<ac;tx++){int sy=((y+ty*16+yo)&0x3FF)-16,sx=((x+tx*16+xo)&0x3FF)-64;if(sy<=-16||sy>=224||sx<=-16||sx>=384)continue;uint32_t t;if(ac==1&&dn==1)t=code;else{int cx=fx?ac-1-tx:tx,cy=fy?dn-1-ty:ty;t=(!fx&&!fy)?(code&~15u)+((code+cx)&15)+16*cy:code+cx+16*cy;}
   uint32_t at=t*128;if(at+128>G.size())continue;bool e=true;for(int k=0;k<128;k++)if(G[at+k]!=0xff){e=false;break;}if(e)continue;q.push_back({sx,sy,d,i,at,fx,fy});depth[d]++;}}
 int c=0;for(size_t j=0;j<q.size();j++)for(size_t i=0;i<j;i++)if(q[i].d>q[j].d||q[j].d==5||q[i].d==5){if(q[i].d==5)continue;int dx=q[i].x-q[j].x,dy=q[i].y-q[j].y;if(dx>-16&&dx<16&&dy>-16&&dy<16){c++;break;}}
 nf++;tile+=q.size();conf+=c;confF+=c>0;for(auto&t:q)if(t.d==4)irr++;
 unsigned ord[3]={l0,l1,l2};for(int k=0;k<3;k++){int L=ord[k];bool en=L==1?control&2:L==2?(control&4)&&(vc&4):L==3?(control&8)&&(vc&8):0;if(!en)continue;int w=L-1,sh=3+w;pl[w]++;uint32_t mm=(64u<<sh)-1;const uint8_t*map=&v.videoRam[(v.cpsA[1+w]*256u)&~0x3FFFu&0x3FFFF];
  uint32_t sc=v.cpsA[6+w*2]<<16|v.cpsA[7+w*2];if(sc!=ls[w])sxchg[w]++;ls[w]=sc;std::set<int>pp;
  for(int y=0;y<224+(1<<sh);y+=1<<sh)for(int x=0;x<384+(1<<sh);x+=1<<sh){uint32_t yy=((y+16+v.cpsA[7+w*2])&mm)>>sh,xx=((x+64+v.cpsA[6+w*2])&mm)>>sh;uint32_t idx=w==0?(yy&31)+(xx<<5)+((yy&32)<<6):w==1?(yy&15)+(xx<<4)+((yy&48)<<6):(yy&7)+(xx<<3)+((yy&56)<<6);uint32_t code=W(map+idx*4);int a=W(map+idx*4+2);uint32_t at=0x800000+(w==2?(code&0x3fff)*512:code*(w?128:64));bool e=true;for(int k=0;k<(w==2?512:w?128:64);k++)if(G[at+k]!=0xff){e=false;break;}if(!e)pp.insert(a&31);}
  mp[w]=std::max(mp[w],pp.size());std::vector<uint16_t>cv;for(int g:pp)for(int k=0;k<15;k++)cv.push_back(v.palette[0x200*(w+1)+g*16+k]);if(cv!=pv[w])pmud[w]++;pv[w]=cv;}
 if(vc&1){rs++;uint32_t other=(v.cpsA[4]*256u)&~0x7FFu&0x3FFFF;std::set<int>s;int ch=0,la=-1;for(int y=0;y<224;y++){int z=W(&v.videoRam[other+(((y+16+v.cpsA[16])&0x3FF)*2)]);ch+=z!=la;la=z;}rowsdist+=ch;}
 if(imprime){printf("quadros %ld | tiles %.0f | conflito %.1f tiles em %.0f%% | prof %.0f %.0f %.0f %.0f irr %.1f esc %.1f | planos %.0f%% %.0f%% %.0f%% mov %.0f%% %.0f%% %.0f%% pal %zu %zu %zu | linha a linha %.0f%% (%.0f faixas) ordem %d%d%d corpal %.0f%% %.0f%% %.0f%%\n",nf,1.0*tile/nf,1.0*conf/nf,100.*confF/nf,1.*depth[0]/nf,1.*depth[1]/nf,1.*depth[2]/nf,1.*depth[3]/nf,1.*irr/nf,1.*depth[5]/nf,100.*pl[0]/nf,100.*pl[1]/nf,100.*pl[2]/nf,100.*sxchg[0]/nf,100.*sxchg[1]/nf,100.*sxchg[2]/nf,mp[0],mp[1],mp[2],100.*rs/nf,rs?1.*rowsdist/rs:0,l0,l1,l2,100.*pmud[0]/nf,100.*pmud[1]/nf,100.*pmud[2]/nf);memset(pmud,0,sizeof pmud);
  nf=tile=conf=confF=rs=irr=rowsdist=0;memset(depth,0,sizeof depth);memset(pl,0,sizeof pl);memset(sxchg,0,sizeof sxchg);mp[0]=mp[1]=mp[2]=0;}
}
