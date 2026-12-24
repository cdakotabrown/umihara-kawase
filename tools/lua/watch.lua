-- Print whenever a watched WRAM byte changes (run via tools/mesen.py --set 'WATCH="6E,70,1C00"'):
--   W <frame> <addr> <old> <new> <pc of the writing instruction>
-- Addresses are WRAM offsets ($0000-$1FFFF); values are bytes.
WATCH = WATCH or "6E"
local M = emu.memType.snesMemory
for a in string.gmatch(WATCH, "[^,]+") do
  local addr = tonumber(a, 16)
  local old = emu.read(addr, emu.memType.snesWorkRam, false)
  local cpu = addr < 0x2000 and addr or (0x7E0000 + addr)
  local function cb(_, value)
    if value ~= old then
      local s = emu.getState()
      print(string.format("W %d %05X %02X %02X %02X%04X", frame, addr, old, value, s["cpu.k"], s["cpu.pc"]))
      old = value
    end
  end
  emu.addMemoryCallback(cb, emu.callbackType.write, cpu, cpu, emu.cpuType.snes, M)
  if addr < 0x2000 then   -- low WRAM is also reachable as $7E:xxxx and through the $80 bank mirror (DBR = $80)
    emu.addMemoryCallback(cb, emu.callbackType.write, 0x7E0000 + addr, 0x7E0000 + addr, emu.cpuType.snes, M)
    emu.addMemoryCallback(cb, emu.callbackType.write, 0x800000 + addr, 0x800000 + addr, emu.cpuType.snes, M)
  end
end
