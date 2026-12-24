/* The line, frame by frame on invented maps and movements: line_frame() against the ROM's own $80BEA2.
 * usage: line <captures of $80C84B> <first seed> <last seed> <mode> [verbose]
 * mode 0: real maps   1-4: made-up maps, 2 and 4 with slopes, 3 and 4 with platforms   5: near slopes   6: maps changing under the line
 *      7: standing on the ground   8: falling below the map with the line out or cast there   9: carried off to any place, line out
 * Where the original freezes, ours has to freeze too in parity with it, and to give the line up otherwise ("no way out" counts those that did not).
 * LINE_DUMP=folder: the memory before each frame that differs, 128 KiB. */
#include "cpu.h"
#undef R
#define line line_
#include "../../c/line.h"
#undef line
#define L (*RAM_AT(Line,0x0500))
void line_frame(void); bool host_parity=true;
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>
u8 wram[0x20000], rom[0x100000];
void hw_write8(u16 r,u8 v){} void hw_write16(u16 r,u16 v){} u8 hw_read8(u16 r){return 0;}
static u8 base[0x20000]; static unsigned rs; static unsigned rnd(void){rs=rs*1103515245+12345;return rs>>16&0x7fff;}
static sigjmp_buf jb; static void onalrm(int s){siglongjmp(jb,1);}
/* 1 = our line_frame does not come back from this state */
static int ours_hangs(const u8*state){memcpy(wram,state,0x20000);if(!sigsetjmp(jb,1)){ualarm(400000,0);line_frame();ualarm(0,0);return 0;}return 1;}
static long no_way=0,most=0;
static void way_out(const u8*state,int seed,int fr,int mode){host_parity=false;if(ours_hangs(state)||L.chain>0xf0){no_way++;printf("NO WAY OUT seed %d fr %d mode %d\n",seed,fr,mode);}host_parity=true;}
static int M16(int a){return mw[a]|mw[a+1]<<8;} static void S16(int a,int v){mw[a]=v;mw[a+1]=v>>8;}
static int msolid(int x,int y){ if((unsigned)y>=0x200)y=y<0?-1:0x200; int row=y+0x20; int id=mw[0x4000+(row&~7)*8+((x>>3)&63)]; return rom8(0x8199C8+(id&0xF8)+(row&7))&(0x80>>(x&7));}
int main(int c,char**v){
  FILE*f=fopen("baserom/umihara.sfc","rb");fread(rom,1,sizeof rom,f);fclose(f);mrom=rom;
  f=fopen(v[1],"rb"); static u8 rec[2*(12+0x20000)]; int nrec=0; static u8 bases[32][0x20000];
  while(nrec<32&&fread(rec,1,sizeof rec,f)==sizeof rec)memcpy(bases[nrec++],rec+12,0x20000); fclose(f);
  int lo=atoi(v[2]),hi=atoi(v[3]),mode=atoi(v[4]),verbose=c>5; long early=0,wrecked=0,casts=0,far_=0,frames=0,compared=0,bad_=0,crash=0,hang=0,aborts=0,lines=0; long st[8]={0},crk[3]={0};
  signal(SIGALRM,onalrm);
  for(int seed=lo;seed<hi;seed++){ rs=seed*7919+13; memcpy(mw,bases[rnd()%nrec],0x20000);
    // synthetic terrain
    if(mode>=1&&mode<5){ for(int r=0;r<72;r++)for(int k=0;k<64;k++){int id=0;
        if(mode>=2&&0){} mw[0x4000+r*64+k]=id;}
      int nb=20+rnd()%60; for(int b=0;b<nb;b++){int x=rnd()%64,y=rnd()%68,w=1+rnd()%8,h=1+rnd()%5,slot=mode>=3&&rnd()%3==0?1+rnd()%7:0; int sh=8; if(rnd()%4==0)sh=1+rnd()%15;
        for(int i=0;i<h;i++)for(int j=0;j<w;j++)if(x+j<64&&y+i<72)mw[0x4000+(y+i)*64+x+j]=(sh<<3)|slot;
        if(mode==2||mode==4){ // slope with proper run: shapes pairs
          int k=rnd()%4,len=1+rnd()%4; int X=x+w,Y=y; static const int sx[4]={1,1,-1,-1};
          for(int q=0;q<len;q++){ int a=16+k*2; int yy=k==0?Y-q:k==1?Y+q:k==2?Y-q:Y+q; for(int e=0;e<2;e++){int xx=x+q*2+e; int s=a+e; if(xx<64&&yy>=0&&yy<72)mw[0x4000+yy*64+xx]=(s<<3)|slot;
             int uy=(k<2)?yy+1:yy-1; if(xx<64&&uy>=0&&uy<72&&rnd()%8)mw[0x4000+uy*64+xx]=(8<<3)|slot;}} } } }
    int px,py,t=0; do{px=20+rnd()%470;py=20+rnd()%470;}while(msolid(px,py)&&++t<1000);
    if(mode==7){ for(t=0;t<20000;t++){ px=20+rnd()%470; py=20+rnd()%470; int ok=msolid(px,py+11)||msolid(px-5,py+11)||msolid(px+5,py+11); for(int yy=-14;yy<=10&&ok;yy++)for(int xx=-6;xx<=6;xx++)if(msolid(px+xx,py+yy)){ok=0;break;} if(ok&&!(msolid(px-12,py+12)&&msolid(px+12,py+12)))break;} }
    if(mode==5){ int cand[4096],nc=0; for(int k=0x100;k<0x1100;k++)if((mw[0x4000+k]>>3)>=16)cand[nc++]=k; if(!nc)continue; for(t=0;t<500;t++){int k=cand[rnd()%nc]; px=(k&63)*8+rnd()%100-50; py=(k>>6)*8-32+rnd()%100-50; if(px>8&&px<500&&py>8&&py<500&&!msolid(px,py))break;} }
    S16(0x608,0);S16(0x60c,0);S16(0x614,0);S16(0x61c,0);S16(0x620,0); S16(0x43a,0);S16(0x43c,0);S16(0x434,0);S16(0x202,0);S16(0x606,0);
    for(int i=0;i<8;i++){S16(0x440+i*2,0);S16(0x460+i*2,0);mw[0x470+i]=0;}
    if(mode>=3&&mode<5)for(int i=1;i<8;i++){ if(rnd()%3==0)mw[0x470+i]=rnd()%4==0?0x20:rnd()%5==0?0x01:0; }
    int vx=0,vy=0,held=0,dirp=0,fall=0,dead=0; int pdy[8]={0},pdx[8]={0};
    for(int fr=0;fr<(mode==5?60:160);fr++){
      if(rnd()%10==0){vx=(int)(rnd()%13)-6;vy=(int)(rnd()%13)-6;}
      if(rnd()%40==0){vx=vy=0;} if(mode==8){ vx=rnd()%10?vx:(int)(rnd()%7)-3; fall=fall<6?fall+1:6; vy=fall; } if(mode==7){vy=0; if(rnd()%10==0)vx=(int)(rnd()%5)-2; if(!msolid(px+vx,py+11))vx=0; }
      int nx=px+vx,ny=py+vy;
      if(mode==8){ // $80A2xx: she falls to 736, then flutters up and down there, the line forbidden
        if(dead){ny=py+((fr-dead)%28<14?-5:4);nx=px+(int)(rnd()%5)-2;S16(0x608,M16(0x608)|0x80);} else if(ny>=736){dead=fr;S16(0x608,M16(0x608)|0x80);}
        px=nx<8?8:nx>500?500:nx;py=ny;
      }else if(mode==9&&rnd()%25==0){px=8+rnd()%490;py=8+rnd()%560;}else if(nx<8||nx>500||ny<8||ny>500||(msolid(nx,ny)&&rnd()%50)){vx=-vx;vy=-vy;}else{px=nx;py=ny;}
      int fl=M16(0x400)&~0x1803; if(rnd()%30==0)fl|=2; fl|=(seed^fr/20)&1; if(rnd()%3000==0)fl|=0x800; S16(0x400,fl);S16(0x40c,px);S16(0x40e,py);
      int pad=(held?0x80:0); if(rnd()%12==0)held=!held&&1; if(!(M16(0x608)&0x8000))held=1; if((M16(0x608)&0xc000)==0xc000&&rnd()%20)held=1;
      int old=M16(0x240)&0x80;  if(rnd()%9==0)dirp=rnd()&0xf00; if(rnd()%30==0)dirp=rnd()&1?0x800:0x400; if((dirp&0xc00)==0xc00)dirp&=~0x400; if((dirp&0x300)==0x300)dirp&=~0x100;
      if(mode==7)held=1; if(mode==8&&rnd()%6==0)held=1; if(!(M16(0x608)&0x8000)){ if(old)held=0; }
      pad=(held?0x80:0)|dirp; S16(0x240,pad); S16(0x244,(held&&!old)?0x80:0);
      if(mode>=3&&mode<5){ // platform slots: shift tiles is hard; move by changing shape heights: emulate dy with whole-map shift of slot tiles every 8th pixel is not exact, so just random dy with small chance
        for(int i=1;i<8;i++){ if(rnd()%20==0)pdy[i]=(int)(rnd()%3)-1; if(rnd()%30==0)pdx[i]=(int)(rnd()%5)-2; S16(0x440+i*2,rnd()%4?0:pdy[i]); S16(0x460+i*2,pdx[i]); }
        if(rnd()%25==0){ for(int q=0;q<3;q++){int k=0x4000+rnd()%(72*64); int s=mw[k]>>3; if(s&&s<16)mw[k]=(mw[k]&7)|((s+(rnd()&1?1:-1))&15)<<3; else if(rnd()%4==0) mw[k]=0;} } }
      if(mode==6){ Line*q=(Line*)(mw+0x500);
        for(int i=1;i<8;i++){S16(0x440+i*2,rnd()%3?0:(int)(rnd()%5)-2);S16(0x460+i*2,rnd()%3?0:(int)(rnd()%5)-2);}
        if((q->flags&0x8000)&&rnd()%8==0){ int k=rnd()%(q->chain/16+1); LineNode*o=&q->node[k]; int an=rnd()&1; int X=an?o->anchor_x:o->x,Y=(an?o->anchor_y:o->y)+32; if(k==0&&rnd()%2){Y+=(int)(rnd()%3)-1;}
          if((unsigned)X<512&&(unsigned)Y<576){int K=0x4000+(Y>>3)*64+(X>>3); int sh=rnd()%3?mw[K]>>3:rnd()%4; sh=rnd()%3?(sh+(rnd()&1?1:-1))&15:rnd()%16; mw[K]=sh<<3|(sh?rnd()%8:0);} }
        if((q->flags&0xc000)==0xc000&&rnd()%60==0){ q->target=0x8000|0x706; S16(0x706,((q->node[0].x-8)*8+(int)(rnd()%40)-20)&0xffff); S16(0x708,((q->node[0].y-8)*8+(int)(rnd()%40)-20)&0xffff);} 
        if(q->target&0x8000){S16(0x706,M16(0x706)+(int)(rnd()%25)-12);S16(0x708,M16(0x708)+(int)(rnd()%25)-12);} 
        if((q->flags&0xc000)==0xc000&&rnd()%15==0)q->node[0].flags=(q->node[0].flags&~0x700)|(rnd()%8)<<8; }
      memset(&C,0,sizeof C); C.s=0x1e30;C.db=0x80;C.k=0x80;C.pc=0xBEA2;C.m=C.xf=1; push2(0xffff); C.s=0x1e2e;
      if(!(M16(0x608)&0x8000))S16(0x86,0); // what earlier routines left there decides a crushed hook's angle when it is cast below the map; ours takes 0
      static u8 before[0x20000]; memcpy(before,mw,0x20000); int was=((Line*)(before+0x500))->flags;
      u16 s0=0x1e2e; memset(ev,0,sizeof ev); while(nfresh)cov[fresh[--nfresh]]=0; run(3000000,s0); frames++;
      // A cast where the map has just changed can leave no segment at all. $80CAB1 then goes down from $0500 in steps of 16 and past 0,
      // through all of the bank, and overwrites bytes 4-9 of every 16 in low RAM, the stacks of all tasks included: the game is dead. Ours has no line.
      // (A line that is out has a segment otherwise. The hook may have been crushed in the same frame: flags $88xx.)
      // The same after a cut by terrain (ev[2]), which nothing in the game does.
      {Line*q=(Line*)(mw+0x500); if((q->flags&0x8000||ev[2])&&!q->chain){wrecked++;break;}}
      {Line*q=(Line*)(mw+0x500),*p=(Line*)(before+0x500);int far=0;for(int z=0;z<(was&0x8000?2:1);z++,q=p){for(int k=1;k<=q->chain/16&&k<15;k++)for(int w=1;w<3&&k+w<=q->chain/16+1;w++)if(abs(q->node[k+w].x-q->node[k].x)>240||abs(q->node[k+w].y-q->node[k].y)>240||abs(px-q->node[k].x)>240||abs(py-q->node[k].y)>240)far=1;} if(far&&!cpu_err&&mode<8&&!getenv("FAR")){far_++;break;}}
      {Line*q=(Line*)(mw+0x500); if(!cpu_err&&!(q->flags&0x8000)&&(q->node[1].flags&0x8000)&&ev[3]==0)printf("STALE EYE seed %d fr %d mode %d: was len %d chain %d flags %04X seglens %d %d %d pad %X\n",seed,fr,mode,((Line*)(before+0x500))->length,((Line*)(before+0x500))->chain,((Line*)(before+0x500))->flags,((Line*)(before+0x500))->node[1].length,((Line*)(before+0x500))->node[2].length,((Line*)(before+0x500))->node[3].length,M16(0x240));}
      int e=cpu_err; if(!e&&C.s!=s0+2&&C.s!=s0)e=9; if(e&&!(was&0x8000)){early++;if(e==2)way_out(before,seed,fr,mode);break;}
      Line*b=(Line*)(before+0x500); int state=b->flags>>13; int died=0;
      line_turns=0;died=ours_hangs(before); if(!e&&!died&&line_turns>most)most=line_turns;
      if(e){ crash++; crk[ev[0]||ev[1]?0:e==2?1:2]++; if(verbose||crash<4)printf("seed %d fr %d: ROM %s at %06X, ours flags %04X died %d\n",seed,fr,e==2?"hang":"crash",err_pc,L.flags,died); if(died||e==2)way_out(before,seed,fr,mode); break; }
      if(died){hang++;printf("seed %d fr %d: ours hangs, ROM fine\n",seed,fr);break;}
      compared++; nfresh=0; if(was&0x8000)st[state]++;else if(L.flags&0x8000)casts++; int nb=0; char buf[900]="";int bl=0;
      for(int a=0;a<0x20000;a++)if(!(a>=0x80&&a<0x100)&&!(a>=0x1d00&&a<0x2000)&&mw[a]!=wram[a]){ if(nb++<14)bl+=sprintf(buf+bl," %04X:%02X>%02X/%02X",a,before[a],mw[a],wram[a]); }
      if(nb){if(getenv("LINE_DUMP")){char pp[300];sprintf(pp,"%s/%d_%d_%d.wram",getenv("LINE_DUMP"),mode,seed,fr);FILE*oo=fopen(pp,"wb");fwrite(before,1,0x20000,oo);fclose(oo);}bad_++; if(bad_<=(verbose?50:6))printf("[slipR %d slipL %d cut %d abort %d] seed %d fr %d state %d segs %d: %d diffs (was>rom/ours)%s\n",ev[0],ev[1],ev[2],ev[3],seed,fr,state,b->chain/16,nb,buf); break;}
    } }
  printf("seeds %d-%d mode %d: frames %ld, compared %ld (casts %ld, returning %ld, flying %ld, hooked %ld), MISMATCH %ld, ROM crash/hang %ld, ours-only hang %ld, hang in cast %ld, stopped (line > 240 px) %ld, no segment left %ld, no way out %ld, most turns %ld\n",lo,hi,mode,frames,compared,casts,st[4],st[5],st[6]+st[7],bad_,crash,hang,early,far_,wrecked,no_way,most);
  if(crash)printf("   ROM failures: %ld slope misread, %ld other hang, %ld other\n",crk[0],crk[1],crk[2]);
  while(nfresh)cov[fresh[--nfresh]]=0;                /* what ran without being compared does not count */
  if(getenv("EMU_COVER")){FILE*o=fopen(getenv("EMU_COVER"),"wb");fwrite(cov,1,sizeof cov,o);fclose(o);}
}
