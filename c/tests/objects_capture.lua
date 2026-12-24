-- Snapshots many routines in one run, on a forced stage (run by objects_capture.py; same output idea as fn_capture.lua).
-- STAGE; ENTRIES = "addr,addr..."; TRIGGER=1: make the boss think the girl stands on its ground; HOOK=1: now and then
-- declare an object hooked or dizzy. All pokes happen before a routine is entered, so its input and output belong together.
local M, W = emu.memType.snesMemory, emu.memType.snesWorkRam
local E, X = emu.callbackType.exec, emu.cpuType.snes
local function r16(a) return emu.read(a, W, false) | emu.read(a + 1, W, false) << 8 end
local function w16(a, v) emu.write(a, v & 255, W) emu.write(a + 1, v >> 8 & 255, W) end
local function on(addr, fn)
  emu.addMemoryCallback(function() local ok, e = pcall(fn) if not ok then print("LUAERR " .. tostring(e)) end end, E, addr, addr, X, M)
end
local HX = {} for i = 0, 255 do HX[i] = string.format("%02X", i) end
local function snap()
  local s, t = emu.getState(), {}
  for i = 0, 0x1FFFF do t[i + 1] = HX[emu.read(i, W, false)] end
  return string.format("%04X %04X %04X %04X %04X %02X %02X ", s["cpu.a"], s["cpu.x"], s["cpu.y"], s["cpu.sp"], s["cpu.d"],
    s["cpu.dbr"], s["cpu.ps"]) .. table.concat(t)
end
local active, hooked, playing = {}, {}, false
local function entry(addr)
  local e = {n = 0, last = -1000}
  on(addr, function()
    if not playing or e.cur or e.n >= SAMPLES or frame < e.last + GAP then return end
    local sp = emu.getState()["cpu.sp"]
    local r, b = (r16(sp + 1) + 1) & 0xFFFF, emu.read(sp + 3, W, false)
    local far = emu.read(b << 16 | (r - 4) & 0xFFFF, M, false) == 0x22 and
      emu.read(b << 16 | (r - 3) & 0xFFFF, M, false) | emu.read(b << 16 | (r - 2) & 0xFFFF, M, false) << 8 == addr & 0xFFFF
    local ret = (far and b << 16 or addr & 0xFF0000) | r
    e.last = frame
    e.cur = {sp = sp, frame = frame, text = snap()}
    if not hooked[ret] then
      hooked[ret] = true
      on(ret, function()
        for a, f in pairs(active) do
          local c, now = f.cur, emu.getState()["cpu.sp"]
          if c and c.ret == ret and (now == c.sp + 2 or now == c.sp + 3) then
            if not c.nmi then f.n = f.n + 1 print(string.format("S %06X ", a) .. c.text .. " " .. snap()) end
            f.cur = nil
          end
        end
      end)
    end
    e.cur.ret = ret
  end)
  active[addr] = e
end
for a in string.gmatch(ENTRIES, "%x+") do entry(tonumber(a, 16)) end
on(0x8081AC, function() for _, e in pairs(active) do if e.cur then e.cur.nmi = true end end end)
on(0x81EC81, function() emu.write(0x25B, STAGE, W) playing = true end)
on(0x819AA0, function()
  if TRIGGER == 1 then w16(0x400, r16(0x400) | 0x702) end
  if HOOK == 1 and frame % 50 == 0 then
    local o = 0x800 + 42 * (frame // 50 % 12)
    for _ = 1, 12 do
      if r16(o) >= 0x8000 and r16(o + 0x1A) ~= 0xD47C then break end
      o = o + 42 if o >= 0x9F8 then o = 0x800 end
    end
    if r16(o) >= 0x8000 then
      if frame % 150 == 0 then w16(o + 0x18, 0x30)
      else w16(o + 0x18, 0xFFFF) w16(0x60C, o) w16(0x600, 0x10) w16(0x608, r16(0x608) | 0x6000)
        w16(0x500, r16(o + 12)) w16(0x502, r16(o + 14)) w16(0x614, frame % 200 == 0 and 0x180 or 0) end
    end
  end
end)
onFrame(function()
  if playing then emu.write(0x43C, 0x3C, W) end                      -- invulnerable
  for _, e in pairs(active) do if e.cur and frame > e.cur.frame + 2 then e.cur = nil end end
end)
