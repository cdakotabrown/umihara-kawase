-- Umihara Kawase: log of one run, for comparing the native build with the game (tools/pclockstep.py,
-- docs/parity.md). A logic frame ends when task 0 enters YieldFrame ($808178). Lines, in time order:
--   X <from> <to> <why>      WRAM that is not compared (hex offsets, inclusive). THE list is EXCLUDE below; the native
--                            side (pc/parity.c) reads it from here
--   K <addr> <value>         the scenario changes a WRAM byte; belongs to the P line that follows
--   P <joy1> <joy2> <conn> <nmi> <video frame>
--                            the frame loop read the pads: JOY1, JOY2, bit 0 of $4016 | $4017 << 1, NmiCount
--   A <value> <count>        the game read APUIO3 ($2143) that many times in a row; 04 = song still fading, other bits not logged
--   N <pc> <end>             an NMI uploaded a "ready" frame while task 0 was still running (the game lagged); <end> = VramQueueEnd,
--                            to tell apart the places that come by the same code several times in a frame
--   Y <n> <low> [<7E> <7F> <vram> <cgram> <oam> <sram>]
--                            logic frame n is over: hash of $0000-$1FFF, and every FULL_EVERY frames (every frame from
--                            FINE_FROM on) of $7E2000-$7EFFFF, $7F0000-$7FFFFF and the other memories. Nothing has been uploaded yet for frame n, so video memory
--                            shows the uploads of frame n-1 plus what the program wrote directly.
--   E <n>                    end of the run after n logic frames
-- Outside the log: "DUMP <n> <memory> <hex>" (DUMP_AT), "W <n> <addr> <value> <pc>" (WATCH: writes to WRAM offsets during
-- logic frames WATCH_FROM..DUMP_AT), "SHOT <n> <hex RGB> <line>" (SHOT_EVERY: the picture that shows frame n's upload. <line>: the
-- game's next logic frame began only when the beam was there, because the sound CPU kept it waiting; 225: it had not begun when the picture was complete; else 0), "OFF <n> <line>"
-- (SHOT_EVERY: the program turned the screen off after logic frame n and before it finished the next, with the beam there).
--   M <hash>                 before Y, if the task waits in a list of the replay menu ($82B3F8): hash of MENU_STATE below
-- What a scenario (cfg/scenarios.json) can ask for besides the settings of random_input.lua; all of it reaches the
-- native build through K and P lines:
--   UPOKES = "25B=06,...", UPOKE_FROM = f    these bytes at every pad read from video frame f on
--   ONCE = "900:252=00,900:253=00"           this byte once, at the first pad read from that video frame on
--   TOUR = "06,3C,...", STAY = n             after n frames in a field (dying does not start the count again), end the attempt and go on
--                            with this field instead. A door to the ending counts as a miss
--   SWEEP = n                with TOUR: every n frames put the girl on another free spot with ground below it, so that the whole field
--                            comes into view and its creatures appear, two times out of three close to one of them; the line is taken in first
--   BITE = n                 with TOUR: in one of n frames in which the hook flies, put a creature that can be caught where the hook is
--   TEAR = n                 with TOUR: in one of n frames in which the hook holds, stretch it so far that it snaps
--   SAFE = 1                 with TOUR: creatures do not hurt her (the game's own timer after an accident), so that boss fights go on
--   KEYS = "300:start,305:,540:right+a,..."    hold these keys from this LOGIC frame on (a list that the headless program's --keys takes)
--   DOORS = "0,1,..." (the last one stays), STAY = n    after n frames in a field, stand the girl in front of that door and hold
--                                            Up (a boss field: declare the boss beaten first). Lives are kept at 10 for both
--   LINE_STAYS = 1           DOORS leaves the fishing line where it was. It then runs through walls, which play cannot bring about; a
--                            hard test for the line code, and in some places the original itself hangs in it
--   MONKEY = 1, STAY = n     press keys that make sense where the game is: title, pause, replay menus (random_input.lua plays);
--                            after n frames in a field sometimes give up the last life
-- SCRAMBLE = "0-FFFF" (a range to test) is the test of the exclusions: after every pad read all excluded bytes except the stacks (and MENU_STATE while M is
-- logged) get random values. If the log is the same as without, nothing the game does depends on them. That holds for everything but $80-$FF inside the
-- replay menu, whose windows and pages keep locals there from frame to frame (results: docs/parity.md).
-- Why each exclusion is safe (tools/lua/u_live.lua finds bytes that are read in a logic frame before they are written in it):
local EXCLUDE = {
  {0x0080, 0x00FF, "direct-page scratch; in the replay menu locals that live across frames (C locals in our build), of which the lists' are compared (see M)"},
  {0x0200, 0x0200, "NmiCount: real time; only the frame loop's wait reads it"},
  {0x190C, 0x190C, "sound driver: loop variable while it loads, set and used within one call"},
  {0x190E, 0x191A, "sound driver: pointers while it loads, set and used within one call"},   -- $191B is copied, so it is compared
  {0x191C, 0x191C, "sound driver: loop variable while it loads, set and used within one call"},
  {0x1E00, 0x1FFF, "stacks and saved stack pointers"},
}
local MENU_STATE = {{0x00D0, 0x00D5}, {0x00D8, 0x00DB}, {0x00E0, 0x00E1}}   -- the list and the cursor's blinking; scratch elsewhere, even during the menu's transitions
FULL_EVERY = FULL_EVERY or 1
FINE_FROM = FINE_FROM or 1000000
LOGIC = LOGIC or 1000000           -- stop after this many logic frames
DUMP_AT = DUMP_AT or -1
WATCH_FROM = WATCH_FROM or DUMP_AT
SHOT_EVERY = SHOT_EVERY or 0
local S, W, V = emu.memType.snesMemory, emu.memType.snesWorkRam, emu.memType.snesVideoRam
local C, O, R = emu.memType.snesCgRam, emu.memType.snesSpriteRam, emu.memType.snesSaveRam
local EX, WR, RD = emu.callbackType.exec, emu.callbackType.write, emu.callbackType.read
local snes, read, read16, read32 = emu.cpuType.snes, emu.read, emu.read16, emu.read32

for a = 0, 0x7FF do emu.write(a, 0, R) end          -- battery RAM starts empty (Mesen keeps a file)

-- h = h * 31 + little-endian 32-bit word, excluded bytes read as 0
local mask = {}
for _, x in ipairs(EXCLUDE) do
  print(string.format("X %05X %05X %s", x[1], x[2], x[3]))
  for a = x[1], x[2] do
    local w = a & ~3
    mask[w] = (mask[w] or 0xFFFFFFFF) & ~(0xFF << (a & 3) * 8)
  end
end
local function hash(mt, from, to)
  local h = 0
  if mt == W then
    for a = from, to, 4 do
      local m = mask[a]
      if m == nil then h = (h * 31 + (read32(a, mt, false) & 0xFFFFFFFF)) & 0xFFFFFFFF
      elseif m == 0 then h = (h * 31) & 0xFFFFFFFF
      else h = (h * 31 + (read32(a, mt, false) & m)) & 0xFFFFFFFF end
    end
  else
    for a = from, to, 4 do h = (h * 31 + (read32(a, mt, false) & 0xFFFFFFFF)) & 0xFFFFFFFF end
  end
  return h
end

local function guard(fn)
  return function(a, v)
    local ok, e = pcall(fn, a, v)
    if not ok then print("LUAERR " .. tostring(e)); emu.stop(1) end
  end
end
local function onExec(a, fn) emu.addMemoryCallback(guard(fn), EX, a, a, snes, S) end

local pokes = {}
for a, v in string.gmatch(UPOKES or "", "(%x+)=(%x+)") do
  pokes[#pokes + 1] = {tonumber(a, 16), tonumber(v, 16)}
end
UPOKE_FROM = UPOKE_FROM or 0

local once, tour, doors = {}, {}, {}
for f, a, v in string.gmatch(ONCE or "", "(%d+):(%x+)=(%x+)") do once[#once + 1] = {tonumber(f), tonumber(a, 16), tonumber(v, 16)} end
for v in string.gmatch(TOUR or "", "%x+") do tour[#tour + 1] = tonumber(v, 16) end
for v in string.gmatch(DOORS or "", "%d+") do doors[#doors + 1] = tonumber(v) end
STAY = STAY or 400
local tourAt, doorAt, upFor, since = 0, 0, 0, 0

local n, running, shotFor, shotArmed, shotBegun, shotLate = 0, false, nil, false, false, 0

local apuValue, apuCount = 0, 0
local function log(line)
  if apuCount > 0 then print(string.format("A %02X %d", apuValue, apuCount)); apuCount = 0 end
  if line then print(line) end
end
local joy1, joy2, count = 0, 0, 0
local function poke(a, v)
  emu.write(a, v, W)
  print(string.format("K %05X %02X", a, v))
end
local function poke16(a, v) poke(a, v & 0xFF); poke(a + 1, v >> 8 & 0xFF) end
local rs = SEED * 7919 + 13                          -- the prelude's generator is not ours to disturb
local function chance(n) rs = (rs * 1103515245 + 12345) % 2147483648; return (rs >> 12) % n end
local function lineAway() poke16(0x608, read16(0x608, W, false) & 0x1000); poke16(0x60C, 0) end       -- as at $80C0CA
local function bite()
  if read16(0x608, W, false) & 0xE000 ~= 0xA000 or chance(BITE) > 0 then return end
  local o = 0x800 + 42 * chance(12)
  if read16(o, W, false) & 0x9000 == 0x8000 and read16(o + 24, W, false) & 0xFFFF == 0 then
    poke16(o + 4, (read16(0x500, W, false) & 0x1FF) * 64); poke16(o + 6, 0x4000 + (read16(0x502, W, false) & 0x1FF) * 64)
  end
end
local function tear()
  local length = read16(0x602, W, false) & 0xFFFF
  if read16(0x608, W, false) & 0xC000 ~= 0xC000 or chance(TEAR) > 0 then return end
  poke16(0x604, 0x8000 + length - 64); poke16(0x620, 62)
end
local function sweep()
  local function free(c, r) return read(0x4100 + r * 64 + c, W, false) < 8 end
  local near = {}
  for o = 0x800, 0x800 + 11 * 42, 42 do
    if read16(o, W, false) & 0x8000 ~= 0 then near[#near + 1] = {read16(o + 12, W, false) >> 3, read16(o + 14, W, false) >> 3} end
  end
  local target = chance(3) > 0 and near[1 + chance(math.max(#near, 1))]
  for try = 1, 600 do
    local c, r = 1 + chance(62), 2 + chance(59)
    if target and try <= 200 then c, r = target[1] - 9 + chance(19), target[2] - 6 + chance(13) end
    local ok = c >= 1 and c <= 62 and r >= 2 and r <= 60 and not free(c, r + 2)
    for y = r - 2, r + 1 do for x = c - 1, c + 1 do ok = ok and free(x, y) end end
    if ok then
      lineAway()
      poke16(0x400, read16(0x400, W, false) & 0xE7FD)            -- neither on a ladder nor on a ledge nor on the ground
      poke16(0x404, c * 512 + 256); poke16(0x406, 0x4000 + r * 512 + 191); poke16(0x408, 0); poke16(0x40A, 0)
      return
    end
  end
end
local inMenu, held = false, nil
local function pick(t) local x = chance(100); for i = 1, #t, 2 do x = x - t[i]; if x < 0 then return t[i + 1] end end end
if MONKEY then
  onExec(0x82AB2A, function() inMenu = true end)
  onExec(0x82AC85, function() inMenu = false end)
  emu.addEventCallback(function()
    local stage, game = read16(0x202, W, false), read16(0x204, W, false)
    if frame % 8 == 0 then
      if inMenu then held = pick({38, "a", 22, "down", 8, "up", 8, "left", 8, "right", 5, "b", 11, "none"})
      elseif stage & 0x200 ~= 0 then held = pick({40, "select", 25, "start", 35, "none"})
      elseif game == 0 then held = pick({25, "down", 40, "start", 5, "up", 5, "select", 25, "none"})      -- title and what surrounds it
      elseif read16(0x250, W, false) & 0xFFFF >= STAY then held = pick({10, "start", 5, "a"}) else held = nil end
    end
    if held then emu.setInput(frame % 8 < 3 and held ~= "none" and {[held] = true} or {}, 0, 0) end
  end, emu.eventType.inputPolled)
end
local function guide()                               -- TOUR and DOORS: once per logic frame
  if upFor > 0 then upFor = upFor - 1 end
  local playing = read(0x201, W, false) & 0x40 ~= 0 and read(0x205, W, false) & 0x83 == 0x80       -- in the stage loop, no replay
  local flags, at = read16(0x202, W, false) & 0xFFFF, read16(0x250, W, false) & 0xFFFF
  if not playing or flags & 0x8A00 ~= 0 then return end                   -- over, ending, paused
  if MONKEY then
    if at >= STAY and chance(300) == 0 then poke(0x25A, 0); poke16(0x202, flags | 0x8000) end
    return
  end
  if at == 1 then poke(0x25A, 0x10) end
  since = since + 1
  if SWEEP and at >= 60 and since % SWEEP == 0 then sweep() end
  if SAFE then poke16(0x438, 60) end
  if BITE and at >= 60 then bite() end
  if TEAR and at >= 60 then tear() end
  if #tour > 0 and flags & 0x400 ~= 0 then             -- walked into a door: not if it leads to the ending
    local header = 0x810000 | read16(0x81F218 + 2 * read(0x25B, W, false), S, false) & 0xFFFF
    if read(header + 0x21 + (read(0x43B, W, false) & 3), S, false) == 0xFF then poke16(0x202, flags | 0x8000); return end
  end
  if #tour > 0 and since >= STAY then
    since = 0
    tourAt = tourAt % #tour + 1
    poke(0x25B, tour[tourAt])
    poke16(0x202, flags | 0x8000)
  elseif #doors > 0 and read16(0x224, W, false) == 12 then
    if at == STAY and read16(0x4C2, W, false) == 0 then poke16(0x202, flags | 2) end
    if at >= STAY + 60 and (at - STAY) % 60 == 0 then
      if at == STAY + 60 then doorAt = math.min(doorAt + 1, #doors) end
      local d = doors[doorAt]
      local cell = read16(0x4C2 + 2 * d, W, false) & 0xFFFF
      if cell == 0 then d = 0; cell = read16(0x4C2, W, false) & 0xFFFF end
      if cell == 0 then d = 1; cell = read16(0x4C4, W, false) & 0xFFFF end
      poke16(0x404, (cell % 64) * 512 + 512)
      poke16(0x406, 0x4000 + (cell // 64) * 512 + 191)          -- where $80A7EA puts her
      poke16(0x408, 0); poke16(0x40A, 0)
      if not LINE_STAYS then           -- as where the game lets the line vanish ($80C0CA)
        lineAway()
      end
      upFor = 30
    end
  end
end
if KEYS then
  local list, at = {}, 0
  for f, names in string.gmatch(KEYS, "(%d+):([%w+]*)") do
    local t = {}
    for name in string.gmatch(names, "[^+]+") do t[name] = true end
    list[#list + 1] = {tonumber(f), t}
  end
  emu.addEventCallback(function()
    while at < #list and list[at + 1][1] <= n do at = at + 1 end
    emu.setInput(at > 0 and list[at][2] or {}, 0, 0)
  end, emu.eventType.inputPolled)
end
if #doors > 0 then
  emu.addEventCallback(function() if upFor > 0 then emu.setInput({up = upFor % 8 < 5}, 0, 0) end end, emu.eventType.inputPolled)
end
onExec(0x8080FB, function()                          -- lda JOY1L in FrameLoop
  joy1, joy2, count = read16(0x4218, S, false) & 0xFFFF, read16(0x421A, S, false) & 0xFFFF, read(0x200, W, false)
end)
local inList, noise = false, 12345
local scrambleFrom, scrambleTo = string.match(SCRAMBLE or "", "(%x+)-(%x+)")
if SCRAMBLE then scrambleFrom, scrambleTo = tonumber(scrambleFrom, 16), tonumber(scrambleTo, 16) end
local function scramble()
  local function menu(a) for _, r in ipairs(MENU_STATE) do if a >= r[1] and a <= r[2] then return inList end end end
  for _, x in ipairs(EXCLUDE) do
    if x[1] < 0x1E00 then
      for a = math.max(x[1], scrambleFrom), math.min(x[2], scrambleTo) do if not menu(a) then noise = (noise * 1103515245 + 12345) % 2147483648; emu.write(a, noise >> 12 & 0xFF, W) end end
    end
  end
end
onExec(0x808140, function()                          -- pads done; next: the sound request, then the tasks
  log()
  if #pokes > 0 and frame >= UPOKE_FROM then for _, p in ipairs(pokes) do poke(p[1], p[2]) end end
  for _, p in ipairs(once) do if p[1] and frame >= p[1] then poke(p[2], p[3]); p[1] = nil end end
  if #tour + #doors > 0 or MONKEY then guide() end
  log(string.format("P %04X %04X %d %02X %d", joy1, joy2, read(0x240, W, false) & 1 | (read(0x242, W, false) & 1) << 1, count, frame))
  running = true
  if SCRAMBLE then scramble() end
end)
-- After the only two `lda APUIO3` in the ROM (16 bits; DBR varies). The first is a loop that waits for bit 2 to clear.
local function apuRead()
  local v = emu.getState()["cpu.a"] & 0xFF
  if apuCount > 0 and v ~= apuValue then log() end
  apuValue, apuCount = v, apuCount + 1
end
local polls = 0
onExec(0x808987, apuRead)
onExec(0x808932, function() polls = polls + 1 end)
onExec(0x808937, function()                          -- behind the loop, and where it is jumped over
  if polls > 1 then log(); print("A 04 " .. polls - 1) end
  if polls > 0 then apuRead() end
  polls = 0
end)
onExec(0x8081AC, function()
  local ready = read(0x201, W, false) & 0x80 ~= 0
  if running and ready and n > 0 then
    local st = emu.getState()
    local sp = st["cpu.sp"]
    log(string.format("N %02X%04X %04X", read(sp + 4, W, false), read16(sp + 2, W, false) & 0xFFFF, read16(0x2F2, W, false) & 0xFFFF))
  end
  if shotFor and not running then shotArmed, shotBegun = true, false end
end)
if SHOT_EVERY > 0 then
  onExec(0x808177, function()                        -- a task goes on behind its YieldFrame
    if not shotArmed or read16(0x1F10, W, false) & 0xFFFF ~= 0x1F00 then return end
    local line = emu.getState()["ppu.scanline"]
    shotBegun = true
    if line < 225 then shotLate = line end
  end)
  for _, a in ipairs({0x808A3A, 0x008A3A}) do        -- ScreenOff; task 0 may run in bank 0 (c/kernel.h, in_bank_0)
    onExec(a, function()
      if n > 0 and n % SHOT_EVERY == 0 then print("OFF " .. n .. " " .. emu.getState()["ppu.scanline"]) end
    end)
  end
end
local function dump()
  for _, m in ipairs({{"wram", W, 0x20000}, {"vram", V, 0x10000}, {"cgram", C, 0x200}, {"oam", O, 0x220}, {"sram", R, 0x800}}) do
    hexdump("DUMP " .. n .. " " .. m[1], m[2], m[3])
  end
end
onExec(0x808178, function()
  if read16(0x1F10, W, false) & 0xFFFF ~= 0x1F00 then return end      -- tasks 1-3 only idle
  n = n + 1
  running, inList = false, false
  local sp = emu.getState()["cpu.sp"]
  if read16(sp + 1, W, false) & 0xFFFF == 0xADA7 and read(sp + 3, W, false) & 0x7F == 2
    and read16(sp + 20, W, false) & 0xFFFF == 0xB41D then             -- ListChoose called MenuFrame called YieldFrame
    local h = 0
    for _, r in ipairs(MENU_STATE) do for a = r[1], r[2] do h = (h * 31 + read(a, W, false)) & 0xFFFFFFFF end end
    log(string.format("M %08X", h))
    inList = true
  end
  local line = string.format("Y %d %08X", n, hash(W, 0, 0x1FFF))
  if n % FULL_EVERY == 0 or n >= FINE_FROM then
    line = line .. string.format(" %08X %08X %08X %08X %08X %08X", hash(W, 0x2000, 0xFFFF), hash(W, 0x10000, 0x1FFFF), hash(V, 0, 0xFFFF), hash(C, 0, 0x1FF), hash(O, 0, 0x21F), hash(R, 0, 0x7FF))
  end
  log(line)
  if SHOT_EVERY > 0 and n % SHOT_EVERY == 0 then shotFor = n end
  if n == DUMP_AT then dump() end
  if n >= LOGIC or n == DUMP_AT then log("E " .. n); emu.stop(0) end
end)
onFrame(function()
  if shotArmed then
    local buf, t = emu.getScreenBuffer(), {}
    for i = 7 * 256 + 1, 231 * 256 do t[#t + 1] = string.format("%06X", buf[i] & 0xFFFFFF) end
    if not shotBegun then shotLate = 225 end
    print("SHOT " .. shotFor .. " " .. table.concat(t) .. " " .. shotLate)
    shotFor, shotArmed, shotLate = nil, false, 0
  end
  if frame >= FRAMES then log("E " .. n) end
end)

for a in string.gmatch(WATCH or "", "[^,]+") do
  local addr = tonumber(a, 16)
  local function cb(_, value)
    if n + 1 >= WATCH_FROM and n + 1 <= DUMP_AT then
      local st = emu.getState()
      print(string.format("W %d %05X %02X %02X%04X", n + 1, addr, value, st["cpu.k"], st["cpu.pc"]))
    end
  end
  local at = {0x7E0000 + addr}
  if addr < 0x2000 then for _, b in ipairs({0x00, 0x01, 0x02, 0x1D, 0x80, 0x81, 0x82, 0x9D}) do at[#at + 1] = b << 16 | addr end end
  for _, c in ipairs(at) do emu.addMemoryCallback(guard(cb), WR, c, c, snes, S) end
end
