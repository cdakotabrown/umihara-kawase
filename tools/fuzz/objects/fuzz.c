// fuzz: run every registered TEST on randomized states, ROM code (interpreter) vs C
// usage: prog <snapshots> <calls per routine> [part/parts] [seed] [test name]; env EMU_COVER: file that gets the instructions run
#include "emu.h"
#include "../../../c/tests/test.h"
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <setjmp.h>
#include <unistd.h>
u8 wram[0x20000],rom[0x100000]; static Test*tests; void test_register(Test*t){t->next=tests;tests=t;}
void hw_write8(u16 r,u8 v){} void hw_write16(u16 r,u16 v){} u8 hw_read8(u16 r){return 0;}
static u8 (*snap)[0x20000]; static int nsnap; static u8 in[0x20000];
static u32 seed=1; u32 rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
void mutate(u32 addr,Regs*r); int is_far(u32 addr);
static sigjmp_buf jb; static void onsig(int s){siglongjmp(jb,s);}
static u8 ign[0x20000];
static void mkign(const Test*t){memset(ign,0,sizeof ign);for(int a=0x1d00;a<0x2000;a++)ign[a]=1;for(const char*p=t->ignore;*p;){char*e;int lo=strtol(p,&e,16),hi=lo;if(*e=='-')hi=strtol(e+1,&e,16);for(int a=lo;a<=hi;a++)ign[a]=1;p=*e==','?e+1:e;if(!*e)break;}}
int main(int c,char**v){FILE*f=fopen("baserom/umihara.sfc","rb");fread(rom,1,sizeof rom,f);fclose(f);
 f=fopen(v[1],"rb");fseek(f,0,2);nsnap=ftell(f)/0x20000;rewind(f);snap=malloc((size_t)nsnap*0x20000);fread(snap,0x20000,nsnap,f);
 int N=atoi(v[2]);int tot=0,totbad=0,part=0,parts=1,index=0;if(c>3)sscanf(v[3],"%d/%d",&part,&parts);u32 seed0=c>4?atoi(v[4])*7919+12345:12345;setvbuf(stdout,0,_IOLBF,0);
 struct sigaction sa={0};sa.sa_handler=onsig;sa.sa_flags=SA_NODEFER;sigaction(SIGSEGV,&sa,0);sigaction(SIGALRM,&sa,0);sigaction(SIGFPE,&sa,0);
 for(Test*t=tests;t;t=t->next){if(c>5&&strcmp(v[5],t->name)||index++%parts!=part)continue;mkign(t);int bad=0,skip=0,ok=0,chg=0;seed=seed0;
  for(int n=0;n<N;n++){memcpy(wram,snap[rnd()%nsnap],0x20000);Regs r={0};r.s=0x1e30;r.dbr=0x81;r.p=0;mutate(t->addr,&r);
   memcpy(in,wram,0x20000);memcpy(emem,wram,0x20000);u32 sd=seed;
   E=(ECpu){r.a,r.x,r.y,r.s,r.d,0,0x81,r.dbr,r.p};
   int e=emu_call(t->addr,is_far(t->addr));if(e){skip++;continue;}
   Regs r0=r;int sig=0;if(!(sig=sigsetjmp(jb,1))){alarm(3);t->fn(&r);}alarm(0);
   int d=0;for(int a=0;a<0x20000;a++)if(wram[a]!=emem[a]&&!ign[a]){if(bad<3&&d<10)printf("  %s #%d $%05X was %02X game %02X ours %02X\n",t->name,n,a,in[a],emem[a],wram[a]);d++;}
   #define RG(fl,nm,o,g) if(r.check&fl&&(o)!=(g)){if(bad<3)printf("  %s #%d %s game %04X ours %04X\n",t->name,n,nm,g,o);d++;}
   RG(CHECK_A,"A",r.a,E.a)RG(CHECK_X,"X",r.x,E.x)RG(CHECK_Y,"Y",r.y,E.y)RG(CHECK_C,"C",r.p&1,E.p&1)RG(CHECK_Z,"Z",r.p>>1&1,E.p>>1&1)
   if(sig){if(bad<3)printf("  %s #%d signal %d\n",t->name,n,sig);d++;}
   if(d){if(bad<3){printf("   in A=%04X X=%04X Y=%04X body",r0.a,r0.x,r0.y);for(int i=0;i<12;i+=2)printf(" %04X",*(u16*)&in[0xa0+i]);printf(" obj");{int o=*(u16*)&in[0x90];if(o<0x1000)for(int i=0;i<42;i+=2)printf(" %04X",*(u16*)&in[o+i]);}printf(" slots");for(int i=1;i<=6;i++)printf(" %d:%04X",in[0x480+2*i],*(u16*)&in[0x490+2*i]);printf(" $82 %04X\n",*(u16*)&in[0x82]);}bad++;}else ok++;
   if(memcmp(in,emem,0x1d00))chg++;}
  printf("fuzz %06X %-28s ok %d bad %d skipped %d (changed %d)\n",t->addr,t->name,ok,bad,skip,chg);tot++;totbad+=bad!=0;}
 if(getenv("EMU_COVER")){FILE*o=fopen(getenv("EMU_COVER"),"wb");fwrite(emu_seen,1,sizeof emu_seen,o);fclose(o);}
 printf("%d routines, %d with differences\n",tot,totbad);return 0;}
