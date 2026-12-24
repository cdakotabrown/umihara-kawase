-- Shared prelude prepended by tools/mesen.py: seeded pseudo-random joypad input, a frame counter,
-- and the FRAMES stop. Globals in: SEED, FRAMES, INPUT (0 = no input at all, e.g. to watch attract mode),
-- SCRIPT = "frame:btn+btn,frame:btn,..." (each press held 2 frames; random input pauses until the last one),
-- SELECT = 1 (random input may press Select too), POKES = "75=1,1942=1" (WRAM offset=byte, rewritten at the start of every frame from POKE_FROM on). Globals out: frame (frames completed so far),
-- onFrame(fn) to run fn() at the end of every frame.
SEED = SEED or 1
FRAMES = FRAMES or 20000
local state = SEED
local function rnd() state = (state * 1103515245 + 12345) % 2147483648; return state end
frame = 0
local held, holdLeft = {}, 0
local BUTTONS = {"a","b","x","y","l","r","up","down","left","right"}
if SELECT == 1 then BUTTONS[#BUTTONS + 1] = "select" end
INPUT = INPUT or 1
START_EVERY = START_EVERY or 180   -- random input taps Start this often (frames); 0 = never
local script, scriptEnd = {}, -1
for f, btns in string.gmatch(SCRIPT or "", "(%d+):([%w+]+)") do
  local t = {}
  for b in string.gmatch(btns, "[^+]+") do t[b] = true end
  script[tonumber(f)] = t; script[tonumber(f) + 1] = t
  scriptEnd = math.max(scriptEnd, tonumber(f) + 1)
end
emu.addEventCallback(function()
  if frame <= scriptEnd then emu.setInput(script[frame] or {}, 0, 0) return end
  if INPUT == 0 then return end
  if holdLeft <= 0 then
    held = {}
    for _, b in ipairs(BUTTONS) do if rnd() % 4 == 0 then held[b] = true end end
    if held.up and held.down then held.down = nil end
    if held.left and held.right then held.right = nil end
    holdLeft = 4 + rnd() % 30
  end
  holdLeft = holdLeft - 1
  local inp = {}
  for k, v in pairs(held) do inp[k] = v end
  if START_EVERY > 0 and frame % START_EVERY < 3 then inp.start = true end
  emu.setInput(inp, 0, 0)
end, emu.eventType.inputPolled)
local pokes = {}
for a, v in string.gmatch(POKES or "", "(%x+)=(%x+)") do pokes[#pokes + 1] = {tonumber(a, 16), tonumber(v, 16)} end
POKE_FROM = POKE_FROM or 0
if #pokes > 0 then
  emu.addEventCallback(function()
    if frame >= POKE_FROM then
      for _, p in ipairs(pokes) do emu.write(p[1], p[2], emu.memType.snesWorkRam) end
    end
  end, emu.eventType.startFrame)
end
local frameFns = {}
function onFrame(fn) frameFns[#frameFns + 1] = fn end
emu.addEventCallback(function()
  frame = frame + 1
  for _, fn in ipairs(frameFns) do
    local ok, err = pcall(fn)
    if not ok then print("LUAERR " .. tostring(err)) end
  end
  if frame >= FRAMES then emu.stop(0) end
end, emu.eventType.endFrame)
-- hex dump helper: one line "<tag> <hex>" of memory [0, n) of memType mt
function hexdump(tag, mt, n)
  local t = {}
  for i = 0, n - 1 do t[#t + 1] = string.format("%02X", emu.read(i, mt, false)) end
  print(tag .. " " .. table.concat(t))
end
