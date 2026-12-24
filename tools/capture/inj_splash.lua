local W=emu.memType.snesWorkRam
local last=-100
emu.addMemoryCallback(function() if frame>last+30 then last=frame; emu.write(0xBBE,0,W); emu.write(0xBBF,0,W) end end,
 emu.callbackType.exec,0x81D3A8,0x81D3A8,emu.cpuType.snes,emu.memType.snesMemory)
