-- Headless code/data-log capture (run by tools/cdl.py on top of random_input.lua):
-- plays until FRAMES, then dumps the PRG-ROM CDL as "CDL <offset> <hex>" lines.
onFrame(function()
  if frame < FRAMES then return end
  local cdl = emu.getCdlData(emu.memType.snesPrgRom)
  local n, CH = #cdl + 1, 4096
  for off = 0, n - 1, CH do
    local t = {}
    for i = off, math.min(off + CH, n) - 1 do t[#t + 1] = string.format("%02x", cdl[i]) end
    print("CDL " .. string.format("%06x", off) .. " " .. table.concat(t))
  end
end)
