-- Umihara Kawase: which bytes of WRAM $FROM..$TO carry a value from one logic frame to the next? (docs/parity.md)
-- Bytes that the game always writes before it reads them, counted from the end of a logic frame (YieldFrame, task 0), are
-- scratch: what they hold at the end of a frame cannot matter. Prints for every byte that was read first:
--   LIVE <offset> <times> <pc>=<times> ...
-- (reads by a 16-bit instruction that masks the other byte away also show up here) and "SCRATCH a-b" for the rest.
--   tools/mesen.py tools/lua/u_live.lua --frames 6000 --set FROM=0x80 --set TO=0xFF
FROM, TO = FROM or 0x80, TO or 0xFF
local W, S, snes = emu.memType.snesWorkRam, emu.memType.snesMemory, emu.cpuType.snes
local EX, WR, RD = emu.callbackType.exec, emu.callbackType.write, emu.callbackType.read
local fresh, live, used = {}, {}, {}
local on = false
emu.addMemoryCallback(function()
  if emu.read16(0x1F10, W, false) & 0xFFFF == 0x1F00 then fresh = {}; on = true end
end, EX, 0x808178, 0x808178, snes, S)
local function wr(a) a = a & 0xFFFF; fresh[a] = true; used[a] = true end
local function rd(a)
  a = a & 0xFFFF
  if fresh[a] or not on then return end
  fresh[a] = true                       -- report the first read of a frame only
  local st = emu.getState()
  local pc = string.format("%02X%04X", st["cpu.k"], st["cpu.pc"])
  live[a] = live[a] or {n = 0, by = {}}
  live[a].n = live[a].n + 1
  live[a].by[pc] = (live[a].by[pc] or 0) + 1
end
-- through $7E, D = 0, and DBR = the banks that hold code (more callbacks make Mesen crawl)
for _, bank in ipairs({0x00, 0x7E, 0x80, 0x81, 0x82, 0x9D}) do
  emu.addMemoryCallback(wr, WR, bank << 16 | FROM, bank << 16 | TO, snes, S)
  emu.addMemoryCallback(rd, RD, bank << 16 | FROM, bank << 16 | TO, snes, S)
end
onFrame(function()
  if frame < FRAMES then return end
  local from
  for a = FROM, TO + 1 do
    local l = live[a]
    if (l or a > TO) and from then print(string.format("SCRATCH %04X-%04X", from, a - 1)); from = nil end
    if l then
      local t = {}
      for pc, n in pairs(l.by) do t[#t + 1] = pc .. "=" .. n end
      table.sort(t)
      print(string.format("LIVE %04X %d %s", a, l.n, table.concat(t, " ")))
    elseif a <= TO and not from then from = a end
  end
end)
