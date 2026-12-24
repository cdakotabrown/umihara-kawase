// fuzz states for objects.c / enemies.c: a live object of a class that has the handler, random but plausible fields
#include "emu.h"
#include "../../../c/tests/test.h"
#include <stdlib.h>
u32 rnd(void);
int real_slots;
static u16 rom_w(u32 a){return rom[a&0xffff]|rom[(a&0xffff)+1]<<8;}
static const u32 far_[]={0x819A88,0x819AA0,0x81CB6D,0x81CBD0,0x819D45,0x819324,0x81930A,0x8194FC,0x819636,0x8197CA,0x81972B,0x819748};
int is_far(u32 a){for(unsigned i=0;i<sizeof far_/4;i++)if(far_[i]==a)return 1;return 0;}
#define W(a) (*(u16*)&wram[a])
static u16 near_(u16 v,int r){return v+rnd()%(2*r+1)-r;}
static void body(u16*b){b[0]=0x8000|(rnd()&0x07C3)|(rnd()%8?0:rnd()&0x6000);b[1]=0;
 int big=rnd()%6==0;b[2]=big?rnd()%0x8000:near_(W(0x404),0x1800);b[3]=big?0x4000+rnd()%0x8000:near_(W(0x406),0x1800);
 int s=rnd()%3?0x180:0x40;b[4]=rnd()%(2*s)-s;b[5]=rnd()%(2*s)-s;if(!(rnd()%4))b[4]=0;if(!(rnd()%4))b[5]=0x30;}
static u16 pick(void){switch(rnd()%6){case 0:return rnd()%4;case 1:return rnd()%64;case 2:return 0x8000|rnd()%0x120;case 3:return rnd()&0xFFFF;case 4:return rnd()%0x400;default:return 0x8000|(rnd()&0x7FFF);}}
/* Slot 0-7 of a field header can name classes that are never objects: nothing (0), graphics only, minnows (14) and the
 * splash (54, made by $81D1EF only). Their class records are cut off, so their handlers are other data. */
static int is_junk(int c){static const u8 junk[]={0,1,2,14,22,23,24,30,31,54};for(unsigned i=0;i<sizeof junk;i++)if(junk[i]==c)return 1;return 0;}
/* The slots of a random field in which one of the n classes occurs (n = 0: any real class). 0 = no field uses them. */
static int pick_field(const int*cand,int n,int*slot,int*cls){
 static struct{u8 field,slot;}at[64*6];int m=0;
 for(int f=0;f<64;f++)for(int s=1;s<=6;s++){int c=rom[rom_w(0xF218+2*f)+5+s],ok=!n&&!is_junk(c);
  for(int i=0;i<n;i++)if(cand[i]==c)ok=1;if(ok){at[m].field=f;at[m++].slot=s;}}
 if(!m)return 0;
 m=rnd()%m;*slot=at[m].slot;u16 hd=rom_w(0xF218+2*at[m].field);*cls=rom[hd+5+*slot];
 for(int q=1;q<=6;q++){int c=rom[hd+5+q];W(0x480+2*q)=c;W(0x490+2*q)=rom_w(0xD3E9+2*c);}
 return 1;}
/* Slots for a class no field uses. What it throws comes from the slot beside its own; that is never a class with the birth handler
 * $CDF0 (28, 29, 32, 48), which would take its own slot from scratch at $82. No field has such a child:
 * tools/check_leftovers.py goes through all headers ("birth_slots"). */
static int needs_82(int c){return rom_w(rom_w(0xD3E9+2*c)+0x16)==0xCDF0;}
static void invent_slots(int slot,int cls,const int*norm,int n){
 for(int s=1;s<=6;s++){int c;do c=s==slot?cls:norm[rnd()%n];while(s!=slot&&abs(s-slot)<=2&&needs_82(c));
  W(0x480+2*s)=c;W(0x490+2*s)=rom_w(0xD3E9+2*c);}}
/* The snapshots come from other fields than the slots do. In the game an object's class is always that of its slot
 * ($81CCED, $81CF45, $81A064), or it is a puff or splash: turn every other object into one the field can have. */
static void settle_pool(int k){
 for(int i=0;i<12;i++){u16 q=0x800+42*i;if(i==k||!(W(q)&0x8000))continue;
  int s=W(q+0x1e);if(s>=1&&s<=6&&W(q+0x1a)==W(0x490+2*s)&&!is_junk(W(0x480+2*s)))continue;
  if((W(q+0x1a)==0xD47C&&s==0)||(W(q+0x1a)==0xD488&&s==7))continue;
  do s=1+rnd()%6;while(is_junk(W(0x480+2*s)));
  u16 d=W(0x490+2*s);W(q+0x1e)=s;W(q+0x1a)=d;W(q+0x10)=rom[d+0x19];W(q+0x12)=rom[d+0x18];W(q+0x1c)=rnd()%0x1000;
  for(int j=0x20;j<=0x26;j+=2)W(q+j)=pick();W(q+0x28)=0;if(rnd()%2)W(q+0x22)=(rnd()&0x8000)|(rnd()%0x120);}}
/* Values the fields of one object can have, by its update handler; oo = some other object. Applied to every live object:
 * - tadpole ($B849): `timer` is its round, 0, 2 .. 12. It starts at 0 ($81D10B) and is only ever raised at $81B9AD, when it has
 *   jumped to the right side; with 12 it never leaves the left side again ($81B8B8). It indexes two tables of 7.
 * - fish ($C8D2, $C8B0), blinds: pointers to other objects are 0 or point into the pool.
 * - puff ($A033): `aux2` is the slot of what appears, with its flags in `aux`, both set by $81CDF0 for slots 1-4 with a class
 *   that can appear; or it is vanishing and both are 0 ($81A0A7). */
static int can_appear(int s){switch(rom_w(W(0x490+2*s)+2)){case 0xCE17:case 0xCE2F:case 0xCE49:case 0xCFEC:case 0xCEA0:case 0xCEB3:return !is_junk(W(0x480+2*s));}return 0;}
static void refine(u16 o,u16 h,u16 oo){
 u16 d=W(o+0x1a);
 if(h==0xA033){int s=rnd()%5;W(o+0x1a)=0xD47C;W(o+0x1e)=0;if(s&&can_appear(s)){W(o+0x26)=s;W(o+0x24)=0x8000|(rnd()&0x2003);}else W(o+0x26)=W(o+0x24)=0;}
 if(h==0xC8D2||h==0xC8B0){W(o+0x20)=(rnd()&0x4700);W(o+0x24)=W(o+0x20)&0x4000?rnd()%16:rnd();W(o+0x26)=rnd()%4||W(o+0x20)&0x4000?oo:0;W(o+0x22)=rnd()%0x60;}
 if(h==0xC725||h==0xC72C){W(o+0x20)=rnd()%5?(rnd()&0x67FE)|(rnd()&0x8000):0;W(o+0x24)=rnd()%2?oo:0;W(o+0x26)=rnd()%2?0:1+rnd()%8;W(o+0x22)=rnd()%3?1+rnd()%2:rnd()%2?61:rnd()%122;}
 if(h>=0xA0EC&&h<0xA1D9){W(o+0x24)=rnd()%4?oo:0;if(h==0xA154||h==0xA102){W(o+0x22)=rnd()%5?rnd()%0x43:rnd()%0x300;if(W(o+0x22)&&W(o+0x22)<=0x40)W(o+0x24)=oo;}W(o+0x20)=rnd()&0x8000;}
 if(h==0xC056||h==0xBC3D){W(o+0x20)=h==0xC056?(rnd()&0x8F87):rnd()%4?rnd()%0x140:0x8000|rnd()%0x12;W(o+0x26)=rnd()%64;if(h==0xC056)W(o+0x22)=rnd()%2?rnd()%0xD0:rnd()%3;W(o+6)=0xB400;}
 if(h==0xB849){W(o+0x20)=rnd()%3?rnd()%0x80:0x8000|rnd()%0xD0;W(o+0x22)=2*(rnd()%7);if(W(o)&1&&W(o+0x22)==12&&0);W(o+0x24)=1+rnd()%5;if(rnd()%2)W(o)|=2;W(o+4)=rnd()%0x8000;W(o)&=~0x2000;}
 if(h==0xB421||h==0xB428||h==0xB42F||h==0xB3BC||h==0xB3A7){W(o+0x24)=rnd()%4?0:0x4000;W(o+0x22)=rnd()%2?rnd()%0x438:0x8001+(rnd()%0x5f);W(o+0x26)=rnd()&0x3F;}
 if(h==0xA6F3){W(o+0x20)=(rnd()&0xF0FF)|(rnd()%4?8:0);W(o+0x22)=rnd()%2?0:rnd()%13;W(o+0x24)=8+rnd()%8;}
 if(h==0xA43F){W(o+0x22)=rnd()%2?rnd()&0x7FFF:0x8000|(rnd()&0xF00)|(rnd()%6)|(rnd()%4?0:0x1000);W(o+0x26)=rnd()%12;W(o+0x24)=rnd()%0x30;}
 if(h==0xB661||h==0xB627||h==0xB614){int t=rnd()%8;W(o+0x22)=t<2?rnd()%0x438:t<4?0x8000|(1+rnd()%4)<<8|(1+rnd()%0x42):t<5?0xC07D:0xC000|rnd()%0xA2;W(o+0x20)=rnd()&0xC000;W(o+0x24)=rnd()&0xFF;}     /* thunder fish */
 /* A bucket crushed on the hook becomes a puff (slot 0) and may throw in that same frame: then what slot 1 holds. In field $34 that is
  * nothing, whose record has no birth routine: the original jumps into low RAM ($0087). Not at the frames it throws, all even. */
 if((h==0xA9FD||h==0xAA4D)&&is_junk(W(0x482)))W(o+0x22)&=~1;
 if(h==0xBE54)W(o+0x26)=rnd()%8-4;                                            /* seahorse: what rounding left, set only at $81BECD */
 if(h>=0xB018&&h<0xB287){if(h==0xB030)W(o+0x20)|=0x8000;else W(o+0x20)&=0x7FFF;}
 if(h>=0xB018&&h<0xB287&&rnd()%8)W(o+0x22)=0x8000|(2+rnd()%0x78);
}
void mutate(u32 a,Regs*r){
 u16 h=a;int cand[64],n=0;
 /* The crab's record (55) names the giant seahorse's routine for the hook, but the hook passes through it: $81D149 sets that flag
  * and nothing clears it. The routine would ask for a child of slot 0, the puff, whose birth handler is no code. */
 for(int c=2;c<0x3E;c++){u16 d=rom_w(0xD3E9+2*c);if(d==0xD47C||(c==55&&h==0xBC3D))continue;int shortc=(c==2||c==0x36||(c>=0x16&&c<=0x18)||c==0x1E||c==0x1F);
  if(rom_w(d)==h||(!shortc&&(rom_w(d+6)==h||rom_w(d+0x1A)==h||rom_w(d+0x1C)==h)))cand[n++]=c;}
 static const int norm[]={3,4,5,6,7,8,9,10,11,13,15,16,17,18,19,20,21,28,33,35,47,48,49,50,51,52,55,56,58,60};
 int cls=n?cand[rnd()%n]:norm[rnd()%30];
 int slot=1+rnd()%5;W(0x48e)=2;W(0x49e)=0xD488;

 int found=pick_field(n?cand:0,n,&slot,&cls);
 real_slots=found;
 if(!found)invent_slots(slot,cls,norm,30);

 int k=rnd()%12;u16 o=0x800+42*k;W(0x90)=o;
 if(!(rnd()%4))for(int i=0;i<12;i++)if(i!=k)W(0x800+42*i)=0;
 body((u16*)&wram[o]);
 W(o+0xc)=((u16)(W(o+4)+0x4000)>>6)-0x100;W(o+0xe)=(W(o+6)>>6)-0x100;
 W(o+0x18)=0;W(o+0x1a)=W(0x490+2*slot);W(o+0x1e)=slot;W(o+0x1c)=rnd()%0x1000;
 for(int i=0x20;i<=0x26;i+=2)W(o+i)=pick();W(o+0x28)=0;
 u16 d=W(o+0x1a);W(o+0x10)=rom[d+0x19];W(o+0x12)=rom[d+0x18];
 if(rnd()%2)W(o+0x22)=(rnd()&0x8000)|(rnd()%0x120);
 int hooked=0;if(n){if(rom_w(d+0x1a)==h&&rom_w(d)!=h)hooked=-1-(int)(rnd()%16);else if(rom_w(d+6)==h&&rom_w(d)!=h)hooked=rnd()%200;else if(rnd()%8==0)hooked=-16;}
 else if(rnd()%2)hooked=rnd()%2?-1-(int)(rnd()%16):rnd()%200;
 W(o+0x18)=hooked;if(hooked<0||rnd()%8==0)W(0x60c)=o;
 W(0x600)=rnd()%4?0x10:rnd()%0x20;W(0x602)=rnd()%200;W(0x604)=(0x8000)+W(0x602)-rnd()%60+10;if(rnd()%3)W(0x614)=0;else W(0x614)=rnd()%0x201;
 W(0x610)=rnd()%32-16;W(0x612)=rnd()%32-16;W(0x500)=W(o+0xc)+(s16)W(0x610);W(0x502)=W(o+0xe)+(s16)W(0x612);
 for(int i=0x510;i<0x530;i+=4){W(i)=rnd()%512;W(i+2)=rnd()%512;}
 W(0x434)=rnd()%3?0:rnd()%100;W(0x26b)=rnd()%4?1:rnd()%12;W(0x250)=rnd();W(0x202)=rnd()%8?0:0x100;
 if(rnd()%3==0){W(0x400)|=0x702;} if(rnd()%4==0){W(0x4C0)=rnd()%200;}
 for(int i=0;i<4;i++)if(rnd()%2)W(0x4a0+2*i)=0;
 if(rnd()%6==0){W(0xBBE)=near_(W(o+6),0x100);W(0xBBC)=near_(W(o+6),0x100);W(0xBB2)=(W(0xBBC)>>6)-0x100;}
 // terrain with every slot kind around
 if(rnd()%3==0)for(int i=0;i<4;i++){wram[0x440+0x30+rnd()%8]=rnd()&0xE8;W(0x450+2*(rnd()%8))=rnd()%0x80-0x40;}
 // others that objects refer to
 int other=(k+1+rnd()%11)%12;u16 oo=0x800+42*other;
 body((u16*)&wram[oo]);W(oo+0xc)=((u16)(W(oo+4)+0x4000)>>6)-0x100;W(oo+0xe)=(W(oo+6)>>6)-0x100;
 {int s2=slot;if(rnd()%2){int q=1+rnd()%6;if(!is_junk(W(0x480+2*q)))s2=q;}W(oo+0x1e)=s2;W(oo+0x1a)=W(0x490+2*s2);}
 W(oo+0x18)=0;W(oo+0x24)=pick();W(oo+0x20)=pick();W(oo+0x22)=pick();if(rnd()%2)W(oo+0x26)=0;
 if(rnd()%16==0)for(int i=0;i<12;i++)W(0x800+42*i)|=0x8000;                     /* no free place for another one */
 settle_pool(k);
 if(!n)h=rom_w(d);
 refine(o,h,oo);
 for(int i=0;i<12;i++)if(i!=k){u16 q=0x800+42*i;if(W(q)&0x8000)refine(q,rom_w(W(q+0x1a)),0x800+42*((i+1+rnd()%11)%12));}
 if(rnd()%32==0){int col=W(o+4)>>9,row=(u16)(W(o+6)-0x4000)>>9,walls=rnd()%3;          /* walled in: crushed, or nearly */
  for(int r=row-3;r<=row+3;r++)for(int c=col-3;c<=col+3;c++)if(r>=0&&r<64&&c>=0&&c<64&&(walls||c!=col)&&rnd()%16)wram[0x4100+r*64+c]=0x40;}
 // situations that chance hardly ever makes, although play can
 if(rnd()%4==0){
  if(h==0xA6F3){W(o+0x20)=(W(o+0x20)&0x0F07)|0x18|(rnd()%2?0x4000:0xC000);W(o+0x22)=0;}      /* a snail about to take its fifth corner the same way */
  if(h==0xC4F7)W(o+4)=0xA000+rnd()%0x4000;                                    /* a bubble far beside the field */
  if(h==0xA2B4||h==0xA299||h==0xB661||h==0xB627||h==0xB614)for(int i=0;i<12;i++)W(0xa00+32*i)|=0x8000;        /* no room for what it shoots */
 }
 memcpy(&wram[0xa0],&wram[o],12);
 if(rnd()%2&&hooked>=0){}else if(rnd()%2){W(0xa4)=near_(W(o+4),0x100);W(0xa6)=near_(W(o+6),0x100);}
 r->x=o;h=a;
 switch(h){
 case 0x9C22:r->a=rnd()%8;break;case 0x9AC3:r->a=W(o);break;case 0xA018:r->y=rnd();break;
 case 0xCC76: /* 0 with $82 = the slot to appear ($81CC27), or a slot */
  r->a=rnd()%2?0:1+rnd()%7;do W(0x82)=rnd()%7;while(W(0x82)&&is_junk(W(0x480+2*W(0x82))));if(r->a&&r->a<7&&is_junk(W(0x480+2*r->a)))r->a=0;break;
 case 0xCC8A: /* called directly: any slot with a birth handler, also $CDF0; $82 = 0 or a slot that is not itself a puff */
  do r->a=1+rnd()%6;while(is_junk(W(0x480+2*r->a)));
  do W(0x82)=rnd()%7;while(W(0x82)&&is_junk(W(0x480+2*W(0x82))));break;
 case 0xCEFD:W(0x80)=rnd()&1;W(0x82)=rnd()%0x1000;W(0x84)=1+rnd()%6;W(o)=0;break;
 case 0x9C9E:W(0x614)=1+rnd()%0x200;break;
 case 0xCC82:break;}
}
#ifdef WRAP
u16 __wrap_angle_of(s16 dx,s16 dy){ECpu s=E;E=(ECpu){0,(u16)dx,(u16)dy,0x1d80,0,0,0x80,0x80,0};u8 dp[0x20];memcpy(dp,emem+0x80,0x20);u8 dq[0x30];memcpy(dq,emem+0xc0,0x30);emu_call(0x808D00,1);u16 a=E.a;E=s;memcpy(emem+0x80,dp,0x20);memcpy(emem+0xc0,dq,0x30);return a;}
#endif
