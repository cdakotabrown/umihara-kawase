// Minimal 65816 interpreter for ROM routines (binary mode, native). Runs until RTS/RTL pops past the start SP.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8_; typedef uint16_t u16_; typedef uint32_t u32_;
static u8_ mw[0x20000]; static u8_ *mrom;
static struct {u16_ a,x,y,s,d; u8_ db,k; int n,v,m,xf,i,z,c; u16_ pc;} C;
static u8_ hw[0x10000]; static u16_ m7a; static u8_ m7l; static int m7p; static u16_ divl; static u8_ mpya; static u16_ rdiv,rmpy;
static int cpu_err; static u32_ err_pc; static long steps; static u32_ fresh[0x100000]; static int nfresh; static u8_ cov[0x100000];     // by ROM offset; only while the result is compared (tools/coverage.py)
static void hww(u16_ r,u8_ v){
  if(r==0x211B){m7a=v<<8|m7l;m7l=v; m7p=(int16_t)m7a*(int8_t)(hw[0x211C]);}
  else if(r==0x211C){hw[r]=v;m7l=v;m7p=(int16_t)m7a*(int8_t)v;}
  else if(r==0x4202)mpya=v; else if(r==0x4203){rmpy=mpya*v;}
  else if(r==0x4204)divl=(divl&0xff00)|v; else if(r==0x4205)divl=(divl&0xff)|v<<8;
  else if(r==0x4206){ if(v){rdiv=divl/v;rmpy=divl%v;}else{rdiv=0xffff;rmpy=divl;} }
}
static u8_ hwr(u16_ r){switch(r){case 0x4214:return rdiv;case 0x4215:return rdiv>>8;case 0x4216:return rmpy;case 0x4217:return rmpy>>8;case 0x2134:return m7p;case 0x2135:return m7p>>8;case 0x2136:return m7p>>16;}return 0;}
static u8_ R(u32_ a){a&=0xffffff;u8_ b=a>>16;u16_ o=a;if(b==0x7e||b==0x7f)return mw[a-0x7e0000];if(o>=0x8000)return mrom[((b&0x1f)<<15)|(o&0x7fff)];if((b&0x7f)<0x40){if(o<0x2000)return mw[o];if(b==0x81&&o<0x8000)return 0x80;return hwr(o);}return 0;}
static void W(u32_ a,u8_ v){a&=0xffffff;u8_ b=a>>16;u16_ o=a;if(b==0x7e||b==0x7f){mw[a-0x7e0000]=v;return;}if(o>=0x8000)return;if((b&0x7f)<0x40){if(o<0x2000)mw[o]=v;else hww(o,v);}}
static u16_ R16(u32_ a){return R(a)|R(a+1)<<8;} static void W16(u32_ a,u16_ v){W(a,v);W(a+1,v>>8);}
static void push(u8_ v){W(C.s--,v);} static u8_ pull(void){return R(++C.s);}
static void push2(u16_ v){push(v>>8);push(v);} static u16_ pull2(void){u16_ l=pull();return l|pull()<<8;}
static u8_ F8(void){return R(C.k<<16|C.pc++);} static u16_ F16(void){u16_ l=F8();return l|F8()<<8;} static u32_ F24(void){u32_ l=F16();return l|F8()<<16;}
static void nz8(u8_ v){C.n=v>>7;C.z=!v;} static void nz16(u16_ v){C.n=v>>15;C.z=!v;}
static u8_ getp(void){return C.n<<7|C.v<<6|C.m<<5|C.xf<<4|C.i<<2|C.z<<1|C.c;}
static void setp(u8_ p){C.n=p>>7;C.v=p>>6&1;C.m=p>>5&1;C.xf=p>>4&1;C.i=p>>2&1;C.z=p>>1&1;C.c=p&1;if(C.xf){C.x&=255;C.y&=255;}}
static u32_ DB(void){return (u32_)C.db<<16;}
static void bad(void){cpu_err=1;err_pc=C.k<<16|C.pc;}
static u32_ ea(int mode){ // group-1 style modes
  u16_ o;switch(mode){
  case 0x05:return (u16_)(C.d+F8()); case 0x15:return (u16_)(C.d+F8()+C.x); case 0x0d:return DB()|F16(); case 0x1d:return DB()+F16()+C.x; case 0x19:return DB()+F16()+C.y;
  case 0x0f:return F24(); case 0x1f:return F24()+C.x; case 0x03:return (u16_)(C.s+F8()); 
  case 0x12:o=C.d+F8();return DB()|R16(o); case 0x11:o=C.d+F8();return DB()+R16(o)+C.y; case 0x07:o=C.d+F8();return R16(o)|R(o+2)<<16; case 0x17:o=C.d+F8();return (R16(o)|R(o+2)<<16)+C.y;
  case 0x01:o=C.d+F8()+C.x;return DB()|R16(o); case 0x13:o=C.s+F8();return DB()+R16(o)+C.y;}
  bad();return 0;}
static void adc(u16_ v){ if(C.m){int r=(C.a&255)+(v&255)+C.c;C.v=(~(C.a^v)&(C.a^r)&0x80)!=0;C.c=r>255;C.a=(C.a&0xff00)|(r&255);nz8(r);}
 else{u32_ r=C.a+v+C.c;C.v=(~(C.a^v)&(C.a^r)&0x8000)!=0;C.c=r>65535;C.a=r;nz16(r);} }
static void alu(int op,u32_ a,int imm,u16_ iv){
  u16_ v=0; if(op!=4) v=imm?iv:(C.m?R(a):R16(a));
  switch(op){case 0:v|=C.a;goto st;case 1:v&=C.a;goto st;case 2:v^=C.a;goto st;case 3:adc(v);return;
  case 4:if(C.m)W(a,C.a);else W16(a,C.a);return;case 5:goto st;
  case 6:if(C.m){int r=(C.a&255)-(v&255);C.c=r>=0;nz8(r);}else{int r=C.a-v;C.c=r>=0;nz16(r);}return;
  case 7:adc(C.m?(v^255)&255:v^0xffff);return;}
  st: if(C.m){C.a=(C.a&0xff00)|(v&255);nz8(v);}else{C.a=v;nz16(v);} }
static u16_ rmwv(int op,u16_ v){int w=C.m?0x80:0x8000,c;switch(op){
 case 0:C.c=!!(v&w);v<<=1;break;case 1:c=C.c;C.c=!!(v&w);v=v<<1|c;break;case 2:C.c=v&1;v>>=1;break;case 3:c=C.c;C.c=v&1;v=v>>1|(c?w:0);break;
 case 6:v--;break;case 7:v++;break;} if(C.m){v&=255;nz8(v);}else nz16(v);return v;}
static void rmw(int op,u32_ a){if(C.m)W(a,rmwv(op,R(a)));else W16(a,rmwv(op,R16(a)));}
static void br(int t){int8_t o=F8();if(t)C.pc+=o;}
static void ldi(u16_*r,u16_ v){*r=v;if(C.xf){*r&=255;nz8(v);}else nz16(v);}
static void cmpi(u16_ r,u16_ v){if(C.xf){int t=(r&255)-(v&255);C.c=t>=0;nz8(t);}else{int t=r-v;C.c=t>=0;nz16(t);}}
static void sti(u32_ a,u16_ v,int w8){if(w8)W(a,v);else W16(a,v);}
static void setA(u16_ v){if(C.m){C.a=(C.a&0xff00)|(v&255);nz8(v);}else{C.a=v;nz16(v);}}
#define IMMX (C.xf?F8():F16())
#define RX(a) ({u32_ q_=(a);(u16_)(C.xf?R(q_):R16(q_));})
static int ev[4]; static int stop_pc=-1; static void run(long max,u16_ s0){ steps=0;cpu_err=0; 
 while(!cpu_err){ if(++steps>max){cpu_err=2;err_pc=C.k<<16|C.pc;return;}
  if(C.pc==stop_pc&&C.k==0x80)return;
  u16_ pc0=C.pc; if(C.k==0x80){if(pc0==0xCCCA)ev[0]++;if(pc0==0xCDBE)ev[1]++;if(pc0==0xCB82)ev[2]++;if(pc0==0xBE93)ev[3]++;} if(pc0>=0x8000){u32_ o_=(C.k&0x1f)<<15|(pc0&0x7fff);if(!cov[o_]){cov[o_]=1;fresh[nfresh++]=o_;}} u8_ op=F8(); 
  switch(op){
  case 0x60: if(C.s>=s0){pull2();return;} C.pc=pull2()+1;break; case 0x6b: if(C.s>=s0){return;} C.pc=pull2()+1;C.k=pull();break;
  case 0x20:{u16_ t=F16();push2(C.pc-1);C.pc=t;break;} case 0x22:{u32_ t=F24();push(C.k);push2(C.pc-1);C.pc=t;C.k=t>>16;break;}
  case 0xfc:{u16_ t=F16();push2(C.pc-1);C.pc=R16((C.k<<16)|(u16_)(t+C.x));break;}
  case 0x4c:C.pc=F16();break; case 0x5c:{u32_ t=F24();C.pc=t;C.k=t>>16;break;} case 0x7c:{u16_ t=F16();C.pc=R16((C.k<<16)|(u16_)(t+C.x));break;}
  case 0x80:br(1);break;case 0x82:{int16_t o=F16();C.pc+=o;break;}
  case 0x10:br(!C.n);break;case 0x30:br(C.n);break;case 0x50:br(!C.v);break;case 0x70:br(C.v);break;case 0x90:br(!C.c);break;case 0xb0:br(C.c);break;case 0xd0:br(!C.z);break;case 0xf0:br(C.z);break;
  case 0x18:C.c=0;break;case 0x38:C.c=1;break;case 0xb8:C.v=0;break;case 0x58:C.i=0;break;case 0x78:C.i=1;break;case 0xea:break;
  case 0xc2:setp(getp()&~F8());break;case 0xe2:setp(getp()|F8());break;case 0xeb:C.a=C.a>>8|C.a<<8;nz8(C.a);break;
  case 0x48:if(C.m)push(C.a);else push2(C.a);break;case 0x68:setA(C.m?pull():pull2());break;
  case 0xda:if(C.xf)push(C.x);else push2(C.x);break;case 0xfa:ldi(&C.x,C.xf?pull():pull2());break;case 0x5a:if(C.xf)push(C.y);else push2(C.y);break;case 0x7a:ldi(&C.y,C.xf?pull():pull2());break;
  case 0x8b:push(C.db);break;case 0xab:C.db=pull();nz8(C.db);break;case 0x4b:push(C.k);break;case 0x08:push(getp());break;case 0x28:setp(pull());break;case 0x0b:push2(C.d);break;case 0x2b:C.d=pull2();nz16(C.d);break;
  case 0x5b:C.d=C.a;nz16(C.d);break;case 0x7b:C.a=C.d;nz16(C.a);break;case 0x1b:C.s=C.a;if(C.s>=s0-0&&0){}break;case 0x3b:C.a=C.s;nz16(C.a);break;
  case 0xaa:ldi(&C.x,C.a);break;case 0xa8:ldi(&C.y,C.a);break;case 0x8a:setA(C.x);break;case 0x98:setA(C.y);break;case 0x9b:ldi(&C.y,C.x);break;case 0xbb:ldi(&C.x,C.y);break;case 0xba:ldi(&C.x,C.s);break;
  case 0xe8:ldi(&C.x,C.x+1);break;case 0xc8:ldi(&C.y,C.y+1);break;case 0xca:ldi(&C.x,C.x-1);break;case 0x88:ldi(&C.y,C.y-1);break;
  case 0xa2:ldi(&C.x,IMMX);break;case 0xa0:ldi(&C.y,IMMX);break;case 0xa6:ldi(&C.x,RX(ea(5)));break;case 0xae:ldi(&C.x,RX(ea(0xd)));break;case 0xbe:ldi(&C.x,RX(ea(0x19)));break;case 0xb6:{u16_ o=C.d+F8()+C.y;ldi(&C.x,RX(o));break;}
  case 0xa4:ldi(&C.y,RX(ea(5)));break;case 0xac:ldi(&C.y,RX(ea(0xd)));break;case 0xbc:ldi(&C.y,RX(ea(0x1d)));break;case 0xb4:ldi(&C.y,RX(ea(0x15)));break;
  case 0x86:sti(ea(5),C.x,C.xf);break;case 0x8e:sti(ea(0xd),C.x,C.xf);break;case 0x84:sti(ea(5),C.y,C.xf);break;case 0x8c:sti(ea(0xd),C.y,C.xf);break;case 0x94:sti(ea(0x15),C.y,C.xf);break;
  case 0x64:sti(ea(5),0,C.m);break;case 0x74:sti(ea(0x15),0,C.m);break;case 0x9c:sti(ea(0xd),0,C.m);break;case 0x9e:sti(ea(0x1d),0,C.m);break;
  case 0xe0:cmpi(C.x,IMMX);break;case 0xc0:cmpi(C.y,IMMX);break;case 0xe4:cmpi(C.x,RX(ea(5)));break;case 0xec:cmpi(C.x,RX(ea(0xd)));break;case 0xc4:cmpi(C.y,RX(ea(5)));break;case 0xcc:cmpi(C.y,RX(ea(0xd)));break;
  case 0x89:{u16_ v=C.m?F8():F16();C.z=!(v&(C.m?C.a&255:C.a));break;}
  case 0x24:case 0x2c:case 0x34:case 0x3c:{u32_ a=ea(op==0x24?5:op==0x2c?0xd:op==0x34?0x15:0x1d);u16_ v=C.m?R(a):R16(a);C.z=!(v&(C.m?C.a&255:C.a));C.n=!!(v&(C.m?0x80:0x8000));C.v=!!(v&(C.m?0x40:0x4000));break;}
  case 0x04:case 0x0c:case 0x14:case 0x1c:{u32_ a=ea(op&8?0xd:5);u16_ v=C.m?R(a):R16(a);u16_ A=C.m?C.a&255:C.a;C.z=!(v&A);v=op&0x10?v&~A:v|A;if(C.m)W(a,v);else W16(a,v);break;}
  case 0x0a:setA(rmwv(0,C.m?C.a&255:C.a));break;case 0x2a:setA(rmwv(1,C.m?C.a&255:C.a));break;case 0x4a:{int k=C.m;(void)k;u16_ v=rmwv(2,C.m?C.a&255:C.a);setA(v);break;}case 0x6a:setA(rmwv(3,C.m?C.a&255:C.a));break;case 0x1a:setA(rmwv(7,C.m?C.a&255:C.a));break;case 0x3a:setA(rmwv(6,C.m?C.a&255:C.a));break;
  case 0x54:{u8_ d=F8(),s=F8();C.db=d;W(d<<16|C.y,R(s<<16|C.x));C.x++;C.y++;if(C.a--)C.pc=pc0;break;}
  default:{int lo=op&0x1f,g=op>>5; if((op&3)==1||(op&3)==3||(op&0x1f)==0x12){ if(lo==9){if(g==4){bad();break;}alu(g,0,1,C.m?F8():F16());}else{u32_ a=ea(lo);if(!cpu_err)alu(g,a,0,0);} break;}
    if((op&7)==6&&g!=4&&g!=5){int md=op&0x1f;u32_ a=ea(md==6?5:md==0xe?0xd:md==0x16?0x15:0x1d);rmw(g,a);break;}
    C.pc=pc0;bad();return;}
  }}
}
