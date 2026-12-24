"""cap.py ADDR[,ADDR..] FIELD[,FIELD..] [frames] [samples] [gap] [extra NAME=VAL..]: captures with $25B forced; appended to build/cap"""
import os,sys,struct,time
TOP=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))); sys.path.insert(0,TOP+'/tools'); os.chdir(TOP)
import mesen, functest
from concurrent.futures import ThreadPoolExecutor
addrs=[int(x,16) for x in sys.argv[1].split(',')]; fields=sys.argv[2].split(',')
frames=int(sys.argv[3]) if len(sys.argv)>3 else 2600; samples=int(sys.argv[4]) if len(sys.argv)>4 else 4; gap=int(sys.argv[5]) if len(sys.argv)>5 else 61
extra0=dict(x.split('=',1) for x in sys.argv[6:])
def job(j):
    a,f=j
    e={'SCRIPT':'"700:start,760:start,820:start"','START_EVERY':0,'ENTRY':a,'NMI':0x8081AC,'SAMPLES':samples,'GAP':gap,'FROM':830}
    pk=[] if f=='-' else ['25B='+f]
    if 'POKES' in extra0: pk.append(extra0['POKES'])
    if pk: e['POKES']='"'+','.join(pk)+'"'
    e.update({k:v for k,v in extra0.items() if k not in('POKES','SEED')})
    t=mesen.run(functest.LUA,int(extra0.get('SEED','1')),frames,e)
    buf=bytearray(); pend=None; st=''
    for l in t.splitlines():
        q=l.split()
        if l.startswith(('IN ','OUT ')):
            rec=struct.pack('<5H2B',*[int(x,16) for x in q[3:10]])+bytes.fromhex(q[10])
            if q[0]=='IN': pend=rec
            else: buf+=pend+rec
        elif 'STAT' in l or 'LUAERR' in l: st=l
    return a,f,bytes(buf),st
t0=time.time(); LIMIT=float(os.environ.get('LIMIT','55'))
import threading; lk=threading.Lock(); os.makedirs(functest.CAP,exist_ok=True)
def go(j):
    if time.time()-t0>LIMIT: print('left: %06X %s'%j); return
    a,f,buf,st=job(j)
    with lk:
        print('%06X field %s: %s (%d)'%(a,f,st,len(buf)//(2*(12+0x20000)))); open(os.path.join(functest.CAP,'%06X.cap'%a),'ab').write(buf)
with ThreadPoolExecutor(2) as ex: list(ex.map(go,[(a,f) for a in addrs for f in fields]))
print('%.1fs'%(time.time()-t0))
