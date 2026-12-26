// SPDX-License-Identifier: GPL-3.0-only
// desenhista de referencia no PC: 384x224, dono do pixel = ultimo objeto opaco da lista, camadas pela mascara
#pragma once
#include "board.h"
#include <vector>
#include <cstdio>
#include <cstdint>
#include <cstring>
extern std::vector<uint8_t> G; // gfx.bin em CI4
inline int PX(uint32_t at,int rowbytes,int x,int y){uint8_t b=G[at+y*rowbytes+x/2];return x&1?b&15:b>>4;}
inline void Desenha(cps2recomp::NativeBoard&v,uint8_t*rgb){
 const int kW=384,kH=224; auto W=[&](const uint8_t*p){return (p[0]<<8)|p[1];};
 static uint16_t im[224][384]; static uint8_t on[224][384]; static uint16_t ob[224][384]; static uint8_t om[224][384]; 
 memset(ob,0xff,sizeof ob);
 uint16_t control=v.cpsB[0x13],vc=v.cpsA[0x22/2];
 unsigned l0=(control>>6)&3,l1=(control>>8)&3,l2=(control>>10)&3,l3=(control>>12)&3; auto P=[&](int l){return (v.priorityControl>>(4*l))&15u;};
 unsigned p0=P(l0),p1=P(l1),p2=P(l2),p3=P(l3); if(!l0){l0=l1;l1=0;p0=p1;} if(!l1){l1=l2;l2=0;p1=p2;} if(!l2){l2=l3;l3=0;p2=p3;}
 uint32_t masks[8]={255},m0=0xAA,m1=0xCC; if(p0>p1)m0&=~0x88u;if(p0>p2)m0&=~0xA0u;if(p1>p2)m1&=~0xC0u;
 for(unsigned n=1;n<8;n++){if(n<=p0&&n<=p1&&n<=p2){masks[n]=0xFE;continue;}if(n<=p0)masks[n]|=m0;if(n<=p1)masks[n]|=m1;if(n<=p2)masks[n]|=0xF0;}
 int xo=64-v.objectRegs[4],yo=16-v.objectRegs[5];
 for(int i=0;i<=v.lastObject;i+=4){int x=v.objects[i],y=v.objects[i+1];uint32_t mask=masks[(x>>13)&7];uint32_t code=v.objects[i+2]+((y&0x6000u)<<3);uint16_t a=v.objects[i+3];
  if(a&0x80){x+=v.objectRegs[4];y+=v.objectRegs[5];}int ac=((a>>8)&15)+1,dn=((a>>12)&15)+1;bool fx=a&0x20,fy=a&0x40;
  for(int ty=0;ty<dn;ty++){int sy=((y+ty*16+yo)&0x3FF)-16;if(sy<=-16||sy>=kH)continue;for(int tx=0;tx<ac;tx++){int sx=((x+tx*16+xo)&0x3FF)-64;if(sx<=-16||sx>=kW)continue;
   uint32_t t;if(ac==1&&dn==1)t=code;else{int cx=fx?ac-1-tx:tx,cy=fy?dn-1-ty:ty;t=(!fx&&!fy)?(code&~15u)+((code+cx)&15)+16*cy:code+cx+16*cy;}
   uint32_t at=t*128;if(at+128>G.size())continue;
   for(int py=0;py<16;py++)for(int px=0;px<16;px++){int X=sx+px,Y=sy+py;if(X<0||Y<0||X>=kW||Y>=kH)continue;int c=PX(at,8,fx?15-px:px,fy?15-py:py);if(c==15)continue;ob[Y][X]=(a&31)*16+c;om[Y][X]=mask;}}}}
 for(int y=0;y<kH;y++)for(int x=0;x<kW;x++){im[y][x]=0xBFF;on[y][x]=1;}
 unsigned ord[3]={l0,l1,l2};
 for(int k=0;k<3;k++){int L=ord[k];bool en=L==1?control&2:L==2?(control&4)&&(vc&4):L==3?(control&8)&&(vc&8):0;if(!en)continue;int w=L-1,sh=3+w,sz=1<<sh;uint32_t mm=(64u<<sh)-1;
  const uint8_t*map=&v.videoRam[(v.cpsA[1+w]*256u)&~0x3FFFu&0x3FFFF];uint32_t other=(v.cpsA[4]*256u)&~0x7FFu&0x3FFFF;bool rs=w==1&&(vc&1);
  for(int y=0;y<kH;y++){uint32_t sx=v.cpsA[6+w*2];if(rs)sx+=W(&v.videoRam[other+(((y+16+v.cpsA[16])&0x3FF)*2)]);uint32_t yy=(y+16+v.cpsA[7+w*2])&mm,row=yy>>sh;int ry=yy&(sz-1);
   for(int x=0;x<kW;x++){uint32_t xx=(x+64+sx)&mm,col=xx>>sh;int rx=xx&(sz-1);uint32_t idx=w==0?(row&31)+(col<<5)+((row&32)<<6):w==1?(row&15)+(col<<4)+((row&48)<<6):(row&7)+(col<<3)+((row&56)<<6);
    uint32_t code=W(map+idx*4);uint16_t a=W(map+idx*4+2);int px=a&0x20?sz-1-rx:rx,py=a&0x40?sz-1-ry:ry;uint32_t at;int c;
    if(w==0){at=0x800000+code*64;c=PX(at,8,px+((col&1)?8:0),py);}else if(w==1){at=0x800000+code*128;c=PX(at,8,px,py);}else{at=0x800000+(code&0x3FFF)*512;c=PX(at,16,px,py);}
    if(c!=15){im[y][x]=(a&31)*16+c+0x200*(w+1);on[y][x]|=1<<(k+1);}}}}
 // composicao: a mascara diz, para cada combinacao de camadas opacas, se o objeto fica atras
 for(int y=0;y<kH;y++)for(int x=0;x<kW;x++){unsigned c=im[y][x];if(ob[y][x]!=0xffff){unsigned comb=on[y][x]>>1;if(!((om[y][x]>>comb)&1))c=ob[y][x];}
  uint16_t q=v.palette[c]; int b=0x0f+((q>>12)*2);uint8_t*o=rgb+(y*kW+x)*3;o[0]=((q>>8)&15)*17*b/0x2d;o[1]=((q>>4)&15)*17*b/0x2d;o[2]=(q&15)*17*b/0x2d;}
}
inline void Foto(cps2recomp::NativeBoard&v,const char*nome){static uint8_t rgb[384*224*3];Desenha(v,rgb);FILE*f=fopen(nome,"wb");fprintf(f,"P6 384 224 255\n");fwrite(rgb,1,sizeof rgb,f);fclose(f);}
