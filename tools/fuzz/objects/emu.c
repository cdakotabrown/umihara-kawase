// minimal 65816 interpreter for checking C ports against the ROM
#include "emu.h"
#include <stdio.h>
#include <stdlib.h>
u8 emem[0x20000]; ECpu E;
static u16 m7a; static u8 m7last; static s32 mpy; static u16 wrdiv; static u16 rddiv, rdmpy; static u8 wrmpya;
extern u8 rom[];
int emu_err; long emu_steps; u8 hwlog; 
u8 (*emu_hwread)(u16); u8 emu_seen[0x100000];     // instructions run, by ROM offset (tools/coverage.py)
u8*emu_watch;      // if set: 1 = byte of WRAM read before it was written, 2 = written first
static u8 rd(u32 a){u8 b=a>>16;u16 o=a;
 if(b==0x7e||b==0x7f||(o<0x2000&&(b&0x7f)<0x40)){u32 i=b==0x7e||b==0x7f?a&0x1ffff:o;if(emu_watch&&!emu_watch[i])emu_watch[i]=1;return emem[i];}
 if(o>=0x8000)return rom[(a>>16&0x7f)<<15&0xfffff|(o&0x7fff)];
 if((b&0x7f)<0x40)switch(o){case 0x2134:return mpy;case 0x2135:return mpy>>8;case 0x2136:return mpy>>16;case 0x2137:return 0;
  case 0x4214:return rddiv;case 0x4215:return rddiv>>8;case 0x4216:return rdmpy;case 0x4217:return rdmpy>>8;case 0x2143:return 0;}
 return (b&0x7f)==1&&o>=0x2000?0x80:0;}    // open bus where a too long vector's angle is read ($808D00, c/game.h): the operand's last byte
static void wr(u32 a,u8 v){u8 b=a>>16;u16 o=a;
 if(b==0x7e||b==0x7f||(o<0x2000&&(b&0x7f)<0x40)){u32 i=b==0x7e||b==0x7f?a&0x1ffff:o;if(emu_watch&&!emu_watch[i])emu_watch[i]=2;emem[i]=v;return;}
 if(o>=0x8000||(b&0x7f)>=0x40)return;
 switch(o){case 0x211b:m7a=v<<8|m7last;m7last=v;mpy=(s16)m7a*(s8)0;break;
 case 0x211c:mpy=(s32)(s16)m7a*(s8)v;m7last=v;break;
 case 0x4202:wrmpya=v;break;case 0x4203:rdmpy=wrmpya*v;break;
 case 0x4204:wrdiv=(wrdiv&0xff00)|v;break;case 0x4205:wrdiv=(wrdiv&0xff)|v<<8;break;
 case 0x4206:if(v){rddiv=wrdiv/v;rdmpy=wrdiv%v;}else{rddiv=0xffff;rdmpy=wrdiv;}break;}}
#define PB ((u32)E.k<<16)
static u8 f8(){u8 v=rd(PB|E.pc);E.pc++;return v;} static u16 f16(){u8 l=f8();return l|f8()<<8;}
static u16 r16(u32 a){return rd(a)|rd((a&0xff0000)==0?((a+1)&0xffff):a+1)<<8;}
static void ph(u8 v){emem[E.s--]=v;} static u8 pl(){return emem[++E.s];}
#define M (E.p&0x20)
#define X8 (E.p&0x10)
static void nz(u16 v,int e8){E.p&=~0x82;if(e8){if(!(v&255))E.p|=2;if(v&128)E.p|=128;}else{if(!v)E.p|=2;if(v&0x8000)E.p|=128;}}
static void setA(u16 v){if(M)E.a=(E.a&0xff00)|(v&255);else E.a=v;nz(v,M);}
static u16 ld(u32 a){return M?rd(a):r16(a);} static u16 ldx_(u32 a){return X8?rd(a):r16(a);}
static void st(u32 a,u16 v,int e8){wr(a,v);if(!e8)wr(a+1,v>>8);}
static void fixp(){if(X8){E.x&=255;E.y&=255;}}
static void cmp_(u16 r,u16 v,int e8){if(e8){r&=255;v&=255;}E.p&=~1;if(r>=v)E.p|=1;nz(r-v,e8);}
static void adc(u16 v){int c=E.p&1;if(M){int a=E.a&255;v&=255;int r;
  if(E.p&8){int lo=(a&15)+(v&15)+c;if(lo>9)lo+=6;r=(a&0xf0)+(v&0xf0)+(lo>15?16:0)+(lo&15);if(r>0x9f)r+=0x60;}else r=a+v+c;
  E.p&=~0x41;if(r>255)E.p|=1;if(~(a^v)&(a^r)&128)E.p|=64;setA(r&255);}
 else{int a=E.a;int r;if(E.p&8){r=0;int cc=c;for(int i=0;i<16;i+=4){int d=(a>>i&15)+(v>>i&15)+cc;cc=d>9;if(cc)d+=6;r|=(d&15)<<i;}r|=cc<<16;}else r=a+v+c;
  E.p&=~0x41;if(r>0xffff)E.p|=1;if(~(a^v)&(a^r)&0x8000)E.p|=64;setA(r);}}
/* decimal: digit by digit, as in bsnes and Mesen */
static void sbc_decimal(u16 v){int n=M?8:16,top=1<<n,r=0,c=E.p&1,a=E.a&(top-1);v=~v&(top-1);
 for(int s=0;s<n;s+=4){r=(a&15<<s)+(v&15<<s)+(c<<s)+(r&((1<<s)-1));
  if(s==n-4){E.p&=~0x40;if(~(a^v)&(a^r)&top>>1)E.p|=0x40;}
  if(r<16<<s)r-=6<<s;c=r>=16<<s;}
 r&=top-1;E.p=(E.p&~1)|c;setA(r);}
static void sbc(u16 v){if(E.p&8){sbc_decimal(v);return;}adc(M?(~v&255):(u16)~v);}
static u16 ror_(u16 v,int c){int n=v&1;if(M)v=(v&255)>>1|c<<7;else v=v>>1|c<<15;E.p=(E.p&~1)|n;nz(v,M);return v;}
static u16 rol_(u16 v,int c){int n=M?v>>7&1:v>>15&1;v=v<<1|c;if(M)v&=255;E.p=(E.p&~1)|n;nz(v,M);return v;}
static u32 ea(int m){u32 db=(u32)E.db<<16;u16 t;switch(m){
 case 0:return (u16)(E.d+f8());case 1:return (u16)(E.d+f8()+E.x);case 2:return (u16)(E.d+f8()+E.y);
 case 3:return db|f16();case 4:return db+f16()+E.x;case 5:return db+f16()+E.y;
 case 6:{t=f16();return t|(u32)f8()<<16;}case 7:{t=f16();u32 b=(u32)f8()<<16;return (b|t)+E.x;}
 case 8:return db|r16((u16)(E.d+f8()));case 9:return db|r16((u16)(E.d+f8()+E.x));case 10:return db+r16((u16)(E.d+f8()))+E.y;
 case 11:{u16 p=E.d+f8();return r16(p)|(u32)rd((u16)(p+2))<<16;}case 12:{u16 p=E.d+f8();return (r16(p)|(u32)rd((u16)(p+2))<<16)+E.y;}
 case 13:return (u16)(E.s+f8());case 14:return db+r16((u16)(E.s+f8()))+E.y;}return 0;}
// group-1 mode by low 5 bits
static int g1[32]={-1,9,-1,13,-1,0,-1,11,-1,-2,-1,-1,-1,3,-1,6,-1,10,8,14,-1,1,-1,12,-1,5,-1,-1,-1,4,-1,7};
static int step(){
 if(E.pc>=0x8000)emu_seen[(E.k&0x1f)<<15|(E.pc&0x7fff)]=1;
 u8 op=f8();int lo=op&31,hi=op>>5;
 if(g1[lo]!=-1&&op!=0x89){u32 a=0;u16 v=0;if(g1[lo]==-2){v=M?f8():f16();}else{a=ea(g1[lo]);if(hi!=4)v=ld(a);}
  switch(hi){case 0:setA(E.a|v);break;case 1:setA(E.a&v);break;case 2:setA(E.a^v);break;case 3:adc(v);break;case 4:st(a,E.a,M);break;case 5:setA(v);break;case 6:cmp_(E.a,v,M);break;case 7:sbc(v);break;}return 0;}
 #define BR(c) {s8 o=f8();if(c)E.pc+=o;return 0;}
 switch(op){
 case 0x10:BR(!(E.p&128))case 0x30:BR(E.p&128)case 0x50:BR(!(E.p&64))case 0x70:BR(E.p&64)case 0x90:BR(!(E.p&1))case 0xb0:BR(E.p&1)case 0xd0:BR(!(E.p&2))case 0xf0:BR(E.p&2)case 0x80:BR(1)
 case 0x82:{s16 o=f16();E.pc+=o;return 0;}
 case 0x18:E.p&=~1;return 0;case 0x38:E.p|=1;return 0;case 0xd8:E.p&=~8;return 0;case 0xf8:E.p|=8;return 0;case 0xb8:E.p&=~64;return 0;case 0x58:case 0x78:case 0xea:return 0;
 case 0xc2:E.p&=~f8();return 0;case 0xe2:E.p|=f8();fixp();return 0;
 case 0xeb:E.a=E.a<<8|E.a>>8;nz(E.a,1);return 0;
 case 0xaa:E.x=X8?E.a&255:E.a;nz(E.x,X8);return 0;case 0xa8:E.y=X8?E.a&255:E.a;nz(E.y,X8);return 0;
 case 0x8a:setA(E.x);return 0;case 0x98:setA(E.y);return 0;case 0x9b:E.y=E.x;nz(E.y,X8);return 0;case 0xbb:E.x=E.y;nz(E.x,X8);return 0;
 case 0x3b:E.a=E.s;nz(E.a,0);return 0;case 0x1b:E.s=E.a;return 0;case 0xf4:{u16 t=f16();ph(t>>8);ph(t);return 0;}
 case 0x9a:E.s=E.x;return 0;case 0xba:E.x=E.s;nz(E.x,X8);return 0;case 0x5b:E.d=E.a;nz(E.d,0);return 0;case 0x7b:E.a=E.d;nz(E.a,0);return 0;
 case 0xe8:E.x++;fixp();nz(E.x,X8);return 0;case 0xca:E.x--;fixp();nz(E.x,X8);return 0;case 0xc8:E.y++;fixp();nz(E.y,X8);return 0;case 0x88:E.y--;fixp();nz(E.y,X8);return 0;
 case 0x1a:setA(E.a+1);return 0;case 0x3a:setA(E.a-1);return 0;
 case 0x0a:setA(rol_(E.a,0));return 0;case 0x2a:setA(rol_(E.a,E.p&1));return 0;case 0x4a:setA(ror_(E.a,0));return 0;case 0x6a:setA(ror_(E.a,E.p&1));return 0;
 case 0x48:if(!M)ph(E.a>>8);ph(E.a);return 0;case 0x68:{u16 v=pl();if(!M)v|=pl()<<8;setA(v);return 0;}
 case 0xda:if(!X8)ph(E.x>>8);ph(E.x);return 0;case 0xfa:E.x=pl();if(!X8)E.x|=pl()<<8;nz(E.x,X8);return 0;
 case 0x5a:if(!X8)ph(E.y>>8);ph(E.y);return 0;case 0x7a:E.y=pl();if(!X8)E.y|=pl()<<8;nz(E.y,X8);return 0;
 case 0x08:ph(E.p);return 0;case 0x28:E.p=pl();fixp();return 0;case 0x8b:ph(E.db);return 0;case 0xab:E.db=pl();nz(E.db,1);return 0;case 0x4b:ph(E.k);return 0;
 case 0x0b:ph(E.d>>8);ph(E.d);return 0;case 0x2b:E.d=pl();E.d|=pl()<<8;nz(E.d,0);return 0;
 case 0xa2:E.x=X8?f8():f16();nz(E.x,X8);return 0;case 0xa0:E.y=X8?f8():f16();nz(E.y,X8);return 0;
 case 0xa6:E.x=ldx_(ea(0));nz(E.x,X8);return 0;case 0xb6:E.x=ldx_(ea(2));nz(E.x,X8);return 0;case 0xae:E.x=ldx_(ea(3));nz(E.x,X8);return 0;case 0xbe:E.x=ldx_(ea(5));nz(E.x,X8);return 0;
 case 0xa4:E.y=ldx_(ea(0));nz(E.y,X8);return 0;case 0xb4:E.y=ldx_(ea(1));nz(E.y,X8);return 0;case 0xac:E.y=ldx_(ea(3));nz(E.y,X8);return 0;case 0xbc:E.y=ldx_(ea(4));nz(E.y,X8);return 0;
 case 0x86:st(ea(0),E.x,X8);return 0;case 0x96:st(ea(2),E.x,X8);return 0;case 0x8e:st(ea(3),E.x,X8);return 0;
 case 0x84:st(ea(0),E.y,X8);return 0;case 0x94:st(ea(1),E.y,X8);return 0;case 0x8c:st(ea(3),E.y,X8);return 0;
 case 0x64:st(ea(0),0,M);return 0;case 0x74:st(ea(1),0,M);return 0;case 0x9c:st(ea(3),0,M);return 0;case 0x9e:st(ea(4),0,M);return 0;
 case 0xe0:cmp_(E.x,X8?f8():f16(),X8);return 0;case 0xe4:cmp_(E.x,ldx_(ea(0)),X8);return 0;case 0xec:cmp_(E.x,ldx_(ea(3)),X8);return 0;
 case 0xc0:cmp_(E.y,X8?f8():f16(),X8);return 0;case 0xc4:cmp_(E.y,ldx_(ea(0)),X8);return 0;case 0xcc:cmp_(E.y,ldx_(ea(3)),X8);return 0;
 case 0x89:{u16 v=M?f8():f16();E.p&=~2;if(!((M?E.a&255:E.a)&v))E.p|=2;return 0;}
 case 0x24:case 0x2c:case 0x34:case 0x3c:{u16 v=ld(ea(op==0x24?0:op==0x2c?3:op==0x34?1:4));E.p&=~0xc2;if(!((M?E.a&255:E.a)&v))E.p|=2;if(v&(M?128:0x8000))E.p|=128;if(v&(M?64:0x4000))E.p|=64;return 0;}
 case 0x04:case 0x0c:case 0x14:case 0x1c:{u32 a=ea(op&8?3:0);u16 v=ld(a),x=M?E.a&255:E.a;E.p&=~2;if(!(v&x))E.p|=2;st(a,op&16?v&~x:v|x,M);return 0;}
 #define RMW(o,expr) case o+0x06:case o+0x16:case o+0x0e:case o+0x1e:{u32 a=ea((op&0x1f)==6?0:(op&0x1f)==0x16?1:(op&0x1f)==0x0e?3:4);u16 v=ld(a);v=expr;nz(v,M);st(a,v,M);return 0;}
 RMW(0x00,rol_(v,0))RMW(0x20,rol_(v,E.p&1))RMW(0x40,ror_(v,0))RMW(0x60,ror_(v,E.p&1))RMW(0xc0,v-1)RMW(0xe0,v+1)
 case 0x4c:E.pc=f16();return 0;case 0x5c:{u16 t=f16();E.k=f8();E.pc=t;return 0;}case 0x6c:E.pc=r16(f16());return 0;case 0x7c:{u16 t=f16()+E.x;E.pc=r16(PB|t);return 0;}
 case 0x20:{u16 t=f16();u16 r=E.pc-1;ph(r>>8);ph(r);E.pc=t;return 0;}
 case 0xfc:{u16 t=f16();u16 r=E.pc-1;ph(r>>8);ph(r);t+=E.x;E.pc=r16(PB|t);return 0;}
 case 0x22:{u16 t=f16();u8 b=f8();ph(E.k);u16 r=E.pc-1;ph(r>>8);ph(r);E.k=b;E.pc=t;return 0;}
 case 0x60:E.pc=pl();E.pc|=pl()<<8;E.pc++;return 0;case 0x6b:E.pc=pl();E.pc|=pl()<<8;E.pc++;E.k=pl();return 0;
 case 0x54:{u8 d=f8(),s=f8();E.db=d;do{wr((u32)d<<16|E.y,rd((u32)s<<16|E.x));E.x++;E.y++;}while(E.a--);return 0;}
 }
 emu_err=100+op;return 1;}
// run routine; far = ends in rtl. returns 0 ok
u32 emu_hook[16];int emu_hooked;
int emu_call(u32 addr,int far){
 emu_err=0;E.k=addr>>16;E.pc=addr;u16 s0=E.s;
 if(far)ph(0x80);ph(0x7f);ph(0xfe);     // return to $xx:7FFF
 for(long n=0;n<400000;n++){emu_steps++;
  if(E.pc==0x7fff&&E.s==s0)return 0;
  if(step())return emu_err;
  if(emu_err)return emu_err;}
 return emu_err=1;}
// from the registers and stack already set up until the routine returns to its caller (tools/fuzz/replay_caps.c)
int emu_until_return(u32 addr,long limit){
 emu_err=0;E.k=addr>>16;E.pc=addr;u16 s0=E.s;
 emu_steps=0;for(long n=0;n<limit;n++){emu_steps++;u8 op=rd(PB|E.pc);if(step())return emu_err;if(emu_err)return emu_err;if((op==0x60||op==0x6b)&&(s16)(E.s-s0)>0)return 0;}
 return emu_err=1;}
