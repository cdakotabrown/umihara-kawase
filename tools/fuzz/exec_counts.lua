-- prints which bytes of the ROM the CPU fetched as code until FRAMES: "EXEC <offset> <offset> ..." (tools/coverage.py)
onFrame(function()
  if frame < FRAMES then return end
  local c, t = emu.getAccessCounters(emu.memType.snesPrgRom, emu.counterType.execCount), {}
  for i = 0, #c do if c[i] > 0 then t[#t + 1] = string.format("%x", i) end end
  print("EXEC " .. table.concat(t, " "))
end)
