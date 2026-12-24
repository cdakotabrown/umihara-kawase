-- Counts calls of routines (tools/mesen.py --set 'ADDRS="80914E,..."'): one line "HIT <address> <calls> <first frame>" each.
local n, first = {}, {}
for a in string.gmatch(ADDRS, "%x+") do
  local v = tonumber(a, 16); n[a] = 0
  emu.addMemoryCallback(function() n[a] = n[a] + 1; first[a] = first[a] or frame end, emu.callbackType.exec, v, v, emu.cpuType.snes, emu.memType.snesMemory)
end
onFrame(function() if frame == FRAMES then for a, c in pairs(n) do if c > 0 then print("HIT " .. a .. " " .. c .. " " .. first[a]) end end end end)
