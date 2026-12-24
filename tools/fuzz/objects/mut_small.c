#include "emu.h"
#include "../../../c/tests/test.h"
u32 rnd(void);
int is_far(u32 a){return 1;}
void mut_body(void){u16*b=(u16*)&wram[0xa0];b[0]=rnd();b[1]=rnd()%4*64;
 b[2]=rnd()%16?rnd()%0x8000:rnd();b[3]=rnd()%16?0x4000+rnd()%0x8000:rnd();
 int s=rnd()%3?0x180:rnd()%2?0x40:0x800;b[4]=rnd()%(2*s)-s;b[5]=rnd()%(2*s)-s;if(!(rnd()%4))b[4]=0;}
void mutate(u32 a,Regs*r){mut_body();}
