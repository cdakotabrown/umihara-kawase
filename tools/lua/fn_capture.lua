-- Snapshots a routine's input and output (run by tools/functest.py via mesen.py).
-- Globals in: ENTRY (CPU address), SAMPLES, GAP (min frames between samples), NMI (NMI handler address;
-- samples it interrupts are dropped), FROM (first frame).
-- Out: "IN|OUT <n> <frame> a x y s d dbr p <wram hex>"; "STAT calls done dropped".
local M, W = emu.memType.snesMemory, emu.memType.snesWorkRam
SAMPLES = SAMPLES or 12; GAP = GAP or 200; FROM = FROM or 0
local calls, done, dropped, last = 0, 0, 0, -100000
local cur, hooked = nil, {}
local HX = {}
for i = 0, 255 do HX[i] = string.format("%02X", i) end
local function snap()
  local s = emu.getState()
  local t = {}
  for i = 0, 0x1FFFF do t[i + 1] = HX[emu.read(i, W, false)] end
  return string.format("%d %04X %04X %04X %04X %04X %02X %02X ", frame, s["cpu.a"], s["cpu.x"], s["cpu.y"],
    s["cpu.sp"], s["cpu.d"], s["cpu.dbr"], s["cpu.ps"]) .. table.concat(t)
end
local function onReturn()
  if not cur then return end
  if emu.getState()["cpu.sp"] ~= cur.sp then return end
  if cur.nmi then dropped = dropped + 1; cur = nil; last = frame - GAP + 1; return end
  print("IN " .. done .. " " .. cur.text); print("OUT " .. done .. " " .. snap())
  done = done + 1; cur = nil
end
local function guard(fn) return function() local ok, e = pcall(fn); if not ok then print("LUAERR " .. tostring(e)) end end end
emu.addMemoryCallback(guard(function()
  calls = calls + 1
  if cur and frame > cur.frame + 2 then dropped = dropped + 1; cur = nil end   -- never came back
  if cur or done >= SAMPLES or frame < FROM or frame < last + GAP then return end
  local s = emu.getState()
  local sp = s["cpu.sp"]
  local function st(n) return emu.read(sp + n, W, false) end
  local r = (st(1) | st(2) << 8) + 1
  local b = st(3)
  local ret, nsp = ENTRY & 0xFF0000 | r & 0xFFFF, sp + 2
  if emu.read(b << 16 | (r - 4) & 0xFFFF, M, false) == 0x22 and
     emu.read(b << 16 | (r - 3) & 0xFFFF, M, false) == ENTRY & 0xFF then ret, nsp = b << 16 | r & 0xFFFF, sp + 3 end
  last = frame
  cur = {sp = nsp, frame = frame, nmi = false, text = snap()}
  if not hooked[ret] then
    hooked[ret] = true
    emu.addMemoryCallback(guard(onReturn), emu.callbackType.exec, ret, ret, emu.cpuType.snes, M)
  end
end), emu.callbackType.exec, ENTRY, ENTRY, emu.cpuType.snes, M)
emu.addMemoryCallback(function() if cur then cur.nmi = true end end, emu.callbackType.exec, NMI, NMI, emu.cpuType.snes, M)
onFrame(function()
  if done >= SAMPLES or frame >= FRAMES then
    print(string.format("STAT %d %d %d", calls, done, dropped)); emu.stop(0)
  end
end)
