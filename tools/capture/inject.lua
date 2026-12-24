-- every 60 frames, put a synthetic critter of class INJECT into pool slot 11 just before the pool update
local W=emu.memType.snesWorkRam
local n,lastf=0,-1000
local function w16(a,v) emu.write(a,v&255,W); emu.write(a+1,v>>8&255,W) end
local function r16(a) return emu.read(a,W,false)|emu.read(a+1,W,false)<<8 end
local cls,hx=string.match(INJECT,"(%x+)/?(.*)"); cls=tonumber(cls,16)
emu.addMemoryCallback(function()
  local a=0xA00+11*32
  if r16(0x250)<60 or frame<lastf+60 or r16(a)~=0 then return end
  if hx=="fast" and false then return end
  lastf=frame; n=n+1
  local dx=((n*37)%41-20)*64
  for i=0,31 do emu.write(a+i,0,W) end
  w16(a,0x8001); w16(a+4,(r16(0x404)+dx)&0x7FFF); w16(a+6,(r16(0x406)-0x1800+((n*13)%9)*0x100)&0xFFFF)
  if hx=="hit" then w16(a+4,r16(0x404)); end
  w16(a+8,((n*53)%129-64)*2&0xFFFF); w16(a+10,((n*29)%65-48)*4&0xFFFF)
  w16(a+0x10,6); w16(a+0x12,6); w16(a+0x16,cls); w16(a+0x18,0xB00)
  w16(a+0x1A,(n%2)*4); w16(a+0x1E,200)
  if hx=="girl" or hx=="ceil" then
    lastf=lastf-25
    w16(a,0xA001); w16(a+0x18,0x600); w16(a+0x1A,1+(n%2)); w16(a+0x1C,100+n%50); w16(a+0x1E,(n%5-3)*8&0xFFFF)
    local s=(n//2)%2==0 and 1 or -1
    local pd=({[0]=-256,256,128,576})[n%4]; local fl=(r16(0x400)&1)==1 and 1 or -1
    w16(a+4,(r16(0x404)+pd*fl-s*0x980-s*0x60)&0x7FFF); w16(a+6,(r16(0x406)-({[0]=1408,512,1344,256})[n%4]+(n%3-1)*64)&0xFFFF)
    w16(a+0x1E,0)
    w16(a+8,s*0x60&0xFFFF); w16(a+10,0)
    if hx=="ceil" then w16(a+6,0x3800+(n%6)*0x40); w16(a+10,-0x700&0xFFFF) end
  end
  if hx=="ride" or hx=="meet" or hx=="reel" then
    local st=r16(0x608)
    if st<0x8000 or (hx=="reel" and st>=0xA000) then w16(a,0); lastf=lastf-59; return end
    if hx~="meet" then w16(a+0x1A,0xC000+(n%2)*0x100); w16(a+0x1C,(n*29)%(r16(0x602)+16)); w16(a+0x1E,(n%3)*2)
    else
      local best=nil
      for i=0,r16(0x600),16 do if r16(0x508+i)>=0x8000 or (i==0 and st>=0xC000) then best=i end end
      if not best then w16(a,0); lastf=lastf-59; return end
      local d=n%4; local dx=({[0]=1,0,-1,0})[d]; local dy=({[0]=0,1,0,-1})[d]
      w16(a+4,(r16(0x50C+best)-dx)*64); w16(a+6,(r16(0x50E+best)-dy)*64+0x4000)
      w16(a+0x1A,0x8000|d|((n//4)%2)*4); w16(a+0x1E,200)
    end
    w16(a+0x18,0x500)
  end
  if cls==0xD96E or cls==0xD974 then w16(a+0x1A,0) end
end, emu.callbackType.exec, 0x81DA2E,0x81DA2E,emu.cpuType.snes,emu.memType.snesMemory)
