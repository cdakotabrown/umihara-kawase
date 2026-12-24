-- Log every distinct WRAM address the CPU executes from: "RAMEXEC <pc> <first frame> <bytes>".
local seen = {}
local S = emu.memType.snesMemory
local function cb(addr)
  if seen[addr] then return end
  seen[addr] = true
  local t = {}
  for i = 0, 3 do t[#t + 1] = string.format("%02X", emu.read((addr + i) & 0xFFFFFF, S, false)) end
  print(string.format("RAMEXEC %06X %d %s", addr, frame, table.concat(t, " ")))
end
for _, r in ipairs({{0x000000, 0x001FFF}, {0x800000, 0x801FFF}, {0x7E0000, 0x7FFFFF}}) do
  emu.addMemoryCallback(cb, emu.callbackType.exec, r[1], r[2], emu.cpuType.snes, S)
end
