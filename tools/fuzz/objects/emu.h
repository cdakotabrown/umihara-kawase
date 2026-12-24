#include "../../../c/game.h"
typedef struct{u16 a,x,y,s,d,pc;u8 k,db,p;}ECpu;
extern ECpu E;extern u8 emem[0x20000];extern int emu_err;int emu_call(u32,int);
extern u8 emu_seen[0x100000];
int emu_until_return(u32 addr,long limit);
extern u8 *emu_watch;
extern long emu_steps;
