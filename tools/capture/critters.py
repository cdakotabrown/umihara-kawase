"""cap.py ADDR[,ADDR] scen;scen...  scen = name[:level[:inject]]; writes build/cap/ADDR.cap"""
import os,sys,struct,json
TOP=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); sys.path.insert(0,TOP+'/tools')
import mesen
from concurrent.futures import ThreadPoolExecutor
U=TOP+'/'; H=os.path.dirname(os.path.abspath(__file__))
LONG=os.environ.get("LONG")
S=json.load(open(U+'cfg/scenarios.json'))
INJ=open(H+'/inject.lua').read(); FN=open(U+'tools/lua/fn_capture.lua').read()
if LONG: FN=FN.replace('local ret, nsp = ENTRY & 0xFF0000 | r & 0xFFFF, sp + 2','local ret, nsp = b << 16 | r & 0xFFFF, sp + 3')
SEEN='''local function seen()
  local function r16(a) return emu.read(a, W, false) | emu.read(a + 1, W, false) << 8 end
  local x, y
  if ENTRY == 0x81E811 or ENTRY == 0x81EAFE then
    local p = 0x8000 + emu.getState()["cpu.x"]; x = r16(0x80) + r16(p); y = r16(0x82) + r16(p + 2)
  else local o = r16(0x90); x = r16(o + 12) - r16(0x210); y = r16(o + 14) - r16(0x212) end
  return (x & 0xFFFF) < 256 and (y & 0xFFFF) < 224
end
'''
if os.environ.get('SEEN'):
    FN=FN.replace('local function onReturn',SEEN+'local function onReturn').replace('  local s = emu.getState()\n  local sp','  if not seen() then return end\n  local s = emu.getState()\n  local sp'); assert 'not seen()' in FN
if os.environ.get('SLOW'):
    FN=FN.replace('cur.frame + 2','cur.frame + 200').replace('if cur.nmi then','if false then')
if os.environ.get('TRANS'):   # keep a call only if it shows a new (state before, state after) pair of the critter at $90
    FN=FN.replace('local function onReturn','''local seenk = {}
local function key()
  local o = emu.read(0x90, W, false) | emu.read(0x91, W, false) << 8
  local function r16(a) return emu.read(a, W, false) | emu.read(a + 1, W, false) << 8 end
  local s = r16(o + 0x1A)
  if ENTRY == 0x81DBD3 then s = (s & 3) | (r16(o + 0x1E) & 3) << 4
  elseif ENTRY == 0x81DD6D then s = (s & 0x47) | (r16(o + 6) == 0x3800 and 0x100 or 0) | ((s & 7) == 4 and r16(o + 0x1E) < 0x8000 and 0x200 or 0)
  else s = (s & 0xC100) ~= 0 and s & 0xC104 or (s ~= 0 and 1 or 0) end
  return string.format("%X/%X", s, r16(o) >> 15)
end
local function onReturn''')
    FN=FN.replace("  local s = emu.getState()\n  local sp","  local k0 = key()\n  local s = emu.getState()\n  local sp").replace("text = snap()}","text = snap(), key = k0}")
    FN=FN.replace('  print("IN "','  local k = cur.key .. ">" .. key()\n  if (seenk[k] or 0) >= 2 then cur = nil; return end\n  seenk[k] = (seenk[k] or 0) + 1; print("KEY " .. k)\n  print("IN "')
def one(j):
    addr,sc,i=j; p=sc.split(':'); n=p[0]; ex={k:'"%s"'%v if isinstance(v,str) else v for k,v in S[n].items()}
    ex.update(ENTRY=addr,NMI=0x8081AC,SAMPLES=int(os.environ.get('N',12)),GAP=int(os.environ.get('GAP',97)))
    if len(p)>1 and p[1]: ex.update(POKES='"25B=%X%s"'%(int(p[1]),os.environ.get('MORE','')),POKE_FROM=600)
    if os.environ.get('STILL'): ex.update(INPUT=0,SCRIPT=ex['SCRIPT'].rstrip('"')+os.environ['STILL']+'"')
    src=FN
    if len(p)>2 and p[2]=='splash': src=open(H+'/inj_splash.lua').read()+FN
    elif len(p)>2 and p[2]: ex['INJECT']='"%s"'%p[2]; src=INJ+FN
    f=H+'/run_%X_%d_%d.lua'%(addr,i,os.getpid()); open(f,'w').write(src)
    t=mesen.run(f,1+i,int(os.environ.get('F',5000)),ex); os.unlink(f)
    buf=bytearray(); pend=None; st=''; keys=[]
    for l in t.splitlines():
        a=l.split()
        if l.startswith(('IN ','OUT ')):
            r=struct.pack('<5H2B',*[int(x,16) for x in a[3:10]])+bytes.fromhex(a[10])
            if a[0]=='IN': pend=r
            else: buf+=pend+r
        elif l.startswith('KEY'): keys.append(a[1])
        elif l.startswith(('STAT','LUAERR','INJ')): st+=l+' '
    return addr,sc,buf,st+' '.join(sorted(set(keys)))
A=[int(x,16) for x in sys.argv[1].split(',')]; J=[(a,s,i) for a in A for i,s in enumerate(sys.argv[2].split(';'))]
out={a:bytearray() for a in A}
with ThreadPoolExecutor(6) as e:
    for a,s,b,st in e.map(one,J): out[a]+=b; print('%06X %s %s'%(a,s,st),flush=True)
for a in A:
    if out[a] or not os.path.exists(U+'build/cap/%06X.cap'%a): open(U+'build/cap/%06X.cap'%a,os.environ.get('MODE','wb')).write(out[a])
