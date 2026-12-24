#!/usr/bin/env python3
"""Compare c/playermove.c and c/kernel.c with the original code on made-up states, for paths that recorded play does not reach.
The original runs in tools/rom_exec.py; the comparison is c/tests/harness.c's. Needs build/cap/818858.cap (functest terrain).

    tools/check_playermove.py <kind>[,<kind>...] <samples> [seed]
kinds: walk ladder grab ledge hurt init pixels knock stun deadly | record close length angle far_angle sine sfx pads word_of number_of"""
import fcntl, glob, os, random, shutil, struct, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); os.chdir(HERE)
sys.path.insert(0, "tools")
if len(sys.argv) < 3: sys.exit(__doc__)
if "," in sys.argv[1]: sys.exit(max([subprocess.run([sys.executable, os.path.abspath("tools/check_playermove.py"), k, *sys.argv[2:]]).returncode != 0 for k in sys.argv[1].split(",")]))
import rom_exec as R
import coverage
class M(R.Machine):
    def rd(self,a):
        o=a&0xFFFF; b=a>>16&255
        if 0x2134<=o<=0x2136 and (b&0x7F)<0x40:
            m=self.m7a; m=m-0x10000 if m&0x8000 else m; q=self.m7b; q=q-256 if q&128 else q
            return (m*q&0xFFFFFF)>>8*(o-0x2134)&255
        if b==0x81 and 0x2000<=o<0x8000: return 0x80      # nothing answers there: the operand's last byte stays on the bus
        return super().rd(a)
    m7a=0; m7b=0; m7l=0
    def wr(self,a,v):
        o=a&0xFFFF; b=a>>16&255
        if (b&0x7F)<0x40 and o==0x211B: self.m7a=v<<8|self.m7l; self.m7l=v
        elif (b&0x7F)<0x40 and o==0x211C: self.m7b=v; self.m7l=v
        else: super().wr(a,v)
def load(p):
    d=open(p,'rb').read(); n=2*(12+0x20000)
    return [d[i:i+n//2] for i in range(0,len(d),n)]
src = load("build/cap/818858.cap")
kind, n = sys.argv[1], int(sys.argv[2])
out = "build/check_%s_%d" % (kind, os.getpid())
random.seed(kind+(sys.argv[3] if len(sys.argv)>3 else '')); rr=random.randrange
def w(m,a,v): m[a]=v&255; m[a+1]=v>>8&255
def g(m,a): return m[a]|m[a+1]<<8
ENT={'walk':0x80972F,'ladder':0x80972F,'ledge':0x80972F,'grab':0x80972F,'hurt':0x80972F,'knock':0x8091D4,'stun':0x809241,'deadly':0x80914E,
 'word_of':0x809089,'number_of':0x8090A2,'sine':0x808F0C,'close':0x808BE7,'pads':0x808BC0,'record':0x808B34,'length':0x808C30,'angle':0x808D00,'far_angle':0x808D00,'init':0x8090AF,'pixels':0x809E43,'sfx':0x808968}
NAMES={'walk': 'player_update', 'ladder': 'player_update', 'ledge': 'player_update', 'grab': 'player_update', 'hurt': 'player_update', 'knock': 'player_knock_down', 'stun': 'player_stun', 'deadly': 'player_touch_deadly', 'init': 'player_init', 'pixels': 'player_store_pixels', 'word_of': 'stage_word_of', 'number_of': 'stage_number_of', 'sine': 'sine', 'close': 'recording_close', 'pads': 'pads_find_presses', 'record': 'input_step', 'length': 'vector_length', 'angle': 'angle_of', 'far_angle': 'angle_of', 'sfx': 'sound_effect'}
buf=bytearray(); skipped=0; made=0
PADS=[0,0x100,0x200,0x400,0x800,0x8000,0x8100,0x8200,0x900,0xA00,0x500,0x600,0x100,0x200]
while made<n:
    s=random.choice(src); mem=bytearray(s[12:]); a=x=y=0
    def pos():
        w(mem,0x404,rr(0x1C0,0x7E00)); w(mem,0x406,rr(0x4400,0xBC00))
    if kind in('walk','ladder','ledge','grab','hurt','init','pixels'):
        pos(); w(mem,0x240,random.choice(PADS)); w(mem,0x244,random.choice([0,0,0x8000])); w(mem,0x250,rr(256))
        w(mem,0x43A,0); w(mem,0x43C,0); w(mem,0x43E,rr(9)<<8|rr(256))
        w(mem,0x408,rr(-300,300)); w(mem,0x40A,rr(-384,384)); w(mem,0x402,rr(4)*64); w(mem,0x436,random.choice([0,0,3])); w(mem,0x438,rr(3))
        w(mem,0x426,rr(16)); w(mem,0x428,rr(32,97)); w(mem,0x424,rr(0xC00)); w(mem,0x434,0); w(mem,0x61C,rr(40)); w(mem,0x616,rr(17)*2)
        w(mem,0x614,random.choice([0,0,0,5]))
        for i in range(8): mem[0x470+i]=random.choice([0,0,0x40,0x44,0x48,0x80,0x4C]); w(mem,0x450+2*i,random.choice([0,64,-64,20])); w(mem,0x440+2*i,random.choice([0,1,-1,0]))
        fl=0x8000|rr(2)|random.choice([0,2,2,6])|rr(4)<<6|rr(8)<<8
        w(mem,0x608,random.choice([0,0,0,0x8000,0xC000,0xE000]))
        w(mem,0xBC8,rr(2)); w(mem,0x48E,2); w(mem,0xBBC,random.choice([0xBC00,rr(0x4400,0xBC00)])); w(mem,0xBBE,g(mem,0xBBC)+rr(-64,65)); w(mem,0xBB8,rr(-1,2))
        for i in range(12): mem[0x801+0x2A*i]|=0x80
        # solid tiles get random ground slots
        T=lambda i:mem[0x4100+i]
        if kind=='walk':
            c=[i for i in range(64,64*62) if T(i)&0xF8 and not T(i-64)&0xF8 and 1<i%64<62]
            if c and rr(8): i=random.choice(c); mem[0x4100+i]=mem[0x4100+i]&0xF8|rr(8); w(mem,0x404,(i%64)*512+rr(512)+0x100); w(mem,0x406,0x4000+(i//64)*512-0x380+rr(-40,60)); fl|=2; w(mem,0x402,0)
        if kind=='ladder':
            col=rr(4,58); top=rr(6,40); h=rr(4,14); t=random.choice([1,1,1,2])
            for r in range(top,top+h):
                for d in range(2): mem[0x4100+r*64+col+d]=t
            if rr(2):
                for d in range(-3,5):
                    if not 0<=d<2 or rr(2): mem[0x4100+top*64+col+d]=8*8
            for d in range(-3,5): mem[0x4100+(top+h)*64+col+d]=8*8
            w(mem,0x404,col*512+0x200+random.choice([0,0,rr(-700,700)])); w(mem,0x406,0x4000+rr((top-4)*512,(top+h+1)*512))
            if rr(3): fl=0x8800|rr(2)|rr(4)<<4; w(mem,0x404,col*512+0x200); w(mem,0x240,random.choice([0,0x100,0x200,0x400,0x800,0x900,0xA00]))
            if not rr(6): w(mem,0x434,0x178)
        if kind in('ledge','grab'):
            col=rr(6,56); row=rr(10,50); side=rr(2); base=random.choice([8*8,8*8,3*8,5*8,16*8,19*8,17*8,18*8,12*8])|rr(8)
            for r in range(row-7,row+6):
                for d in range(-5,6): mem[0x4100+r*64+col+d]=0
            for r in range(row,row+5):
                for d in range(0,5): mem[0x4100+r*64+(col+d if side else col-d)]=64|(base&7) if r>row or d else base
            ex=col*512 if side else (col+1)*512
            w(mem,0x404,(ex-0x1C0-rr(0,300) if side else ex+0x1C0+rr(0,300))); w(mem,0x406,0x4000+row*512+rr(-100,700))
            w(mem,0x240,random.choice([0x100,0x200,0x800,0x400,0x100 if side else 0x200]))
            fl=0x8000|rr(2)
            if 1: w(mem,0x40A,rr(-30,384)); w(mem,0x408,300 if side else -300); w(mem,0x240,0x100 if side else 0x200); w(mem,0x436,0)
        if kind=='hurt':
            w(mem,0x434,random.choice([0x178,0x101,1,0x60,0x120,rr(1,121)|0x100,rr(1,97)])); fl=0x8000|rr(2)|rr(2)*2
        if kind=='ladder' and not rr(4):                             # between walls, slopes among them, and little room
            for r in range(top-3,top+h+2):
                for d in (-1,2):
                    if rr(4): mem[0x4100+r*64+col+d]=random.choice([8*8,8*8,rr(1,32)*8])
        if kind=='walk' and not rr(12): w(mem,0x42A,0xFA00+rr(0x200)); w(mem,0x42E,rr(-0x300,0)); fl|=2     # leaning far over an edge, and pulled
        w(mem,0x400,fl)
        if kind=='init': pass
    if kind in('knock','stun','deadly'):
        a=rr(0x10000); y=random.choice([0x60,0x8060,rr(0x10000)]); w(mem,0x438,random.choice([0,0,0,3])); w(mem,0x43A,random.choice([0,0,0,3])); w(mem,0x43C,random.choice([0,0,0,3])); w(mem,0x434,random.choice([0,0,0x178,0x100,0x55]))
        if kind=='stun': a=rr(256)
    if kind in('word_of','number_of'): a=rr(64); x=rr(37); y=0
    if kind=='sine': a=rr(0x10000)
    if kind in('length','angle'): x,y=[(rr(-255,256))&0xFFFF for _ in 'xy']
    if kind=='far_angle': x,y=[rr(-1300,1301)&0xFFFF for _ in 'xy']         # as from one corner of a field to the other
    if kind in('close','record'):
        w(mem,0x204,random.choice([0x8000,0x8000,0x8100])); w(mem,0x202,random.choice([0,0,0,0,0x100]))
        # a well-formed ring: attempts chained newest -> oldest
        mem[0xB000:0xB800]=bytes(rr(256) for _ in range(0x800)); at=rr(0x400)*2; w(mem,0xAFFC,at); w(mem,0xB000+at,0xFFFF); left=0x3F8-rr(8); prev=at
        for _ in range(rr(4)):
            l=rr(4,200); 
            if l>=left-4: break
            left-=l; at=(at+2*l)&0x7FE; w(mem,0xB000+at,prev); prev=at
        w(mem,0xAFFE,at); u=random.choice([rr(3,left),left+7-rr(3)]); u=(at+2*u)&0x7FE
        w(mem,0x262,u if rr(8) else 0xFFFF); w(mem,0x240,random.choice(PADS)|random.choice([0,0x80,0x20]))
        if rr(3)==0:
            q=g(mem,0x240); mem[0xB000+u]=((q>>8)&0x8F)|((q&0xA0)>>1); mem[0xB001+u]=random.choice([1,254,255,255])
        if g(mem,0x204)&0x100: w(mem,0x262,0xE000+rr(0x800)*2); mem[0x264]=0x8D; w(mem,0x265,random.choice([1,1,2,300]))
    if kind=='sfx':
        a=rr(28); w(mem,0x1A06,rr(28)|random.choice([0,0x8000])); w(mem,0x1A04,random.choice([0,0x10,0x18,0x20,0xff]))
    if kind=='ledge':
        m=M(); m.wram=bytearray(mem); ok=True; fav=random.choice([0x800,0x800,0x100 if side else 0x200])
        try:
            for f in range(rr(1,45)):
                w(m.wram,0x240,0x100 if side and f==0 else 0x200 if f==0 else random.choice([fav,fav,fav,0x400,0]))
                m.call(0x80972F,db=0x80,limit=200000)
                if not m.wram[0x401]&16: ok=False; break
        except Exception: ok=False
        if not ok: continue
        mem=bytearray(m.wram); w(mem,0x240,random.choice([0,0x800,0x800,0x400,0x100,0x200]))
        if not rr(3):                                                       # moving ground closes in on her
            c,r=g(mem,0x404)>>9,(g(mem,0x406)-0x3800&0xFFFF)>>9
            for k in range(15):
                if not rr(3) and 0<=c+k%3-1<64 and 0<=r+k//3-2<72: mem[0x4000+(r+k//3-2)*64+c+k%3-1]=random.choice([8*8,8*8,8*8,rr(1,32)*8])
    m=M(); m.wram=bytearray(mem)
    if kind=='sfx': m.apu=[0,0,0,0]
    inp=struct.pack('<5H2B',a,x,y,0x1EED,0,0x80,0)+bytes(mem)
    db=0x80
    try: m.call(ENT[kind],a=a,x=x,y=y,db=db,limit=200000)
    except Exception as e:
        skipped+=1
        if skipped<4: print('skip',e)
        if skipped>5*n: break
        continue
    if m.wram[0x43A] and m.wram[0x43B]==0xFF: continue      # a door marker that is none of the field's doors: impossible
    buf+=inp+struct.pack('<5H2B',m.a&0xFFFF,m.x&0xFFFF,m.y&0xFFFF,0x1EED,0,m.db,m.p)+m.wram; made+=1
os.makedirs(out, exist_ok=True)
try:
    open("%s/%06X.cap" % (out, ENT[kind]), "wb").write(buf)
    # one program for all the kinds, built anew when a source has changed
    area, deps = ("playermove", [f[2:-2] for f in glob.glob("c/*.c") if f not in ("c/playermove.c",)]) if NAMES[kind].startswith("player") else ("kernel", ["replay"])
    os.makedirs("build/check_playermove", exist_ok=True); prog = "build/check_playermove/" + area
    newest = max(os.path.getmtime(f) for f in glob.glob("c/*.[ch]") + glob.glob("c/tests/*.[ch]"))
    lock = open(prog + ".lock", "w"); fcntl.flock(lock, fcntl.LOCK_EX)
    if not os.path.exists(prog) or os.path.getmtime(prog) <= newest:
        subprocess.run(["gcc", "-O1", "-w", "-U_FORTIFY_SOURCE", "-fno-strict-aliasing", "-fwrapv", "-no-pie", "-o", prog + ".new", "c/tests/harness.c",
                        "c/tests/%s.c" % area, *["c/%s.c" % c for c in [area] + deps],
                        "-Wl,--unresolved-symbols=ignore-all"], check=True)
        os.replace(prog + ".new", prog)
    shutil.copy2(prog, out + "/prog"); lock.close()
    r = subprocess.run([out + "/prog", "run", "baserom/umihara.sfc", out, NAMES[kind]]).returncode
finally:
    shutil.rmtree(out)
sys.exit(r)
