-- kim1_tape_referee.lua - MAME's kim1 driver as the referee for the KIM-1's cassette interface
-- (tests/kim1_tape.sh; run with -autoboot_script). Presses the keys in $KIM_KEYS as
-- tests/kim1_referee.lua does (each held HOLD frames, released GAP frames), where a word that
-- starts with @ works the cassette instead:
--   @rec FILE   a new tape image FILE (a WAV) in the deck, recording
--   @play       play (the tape image given with -cass)
--   @stop       stop
--   @wait N     let N frames pass
-- WAIT frames after the last it writes $KIM_OUT: the six digits' segments and RAM 0000-03FF, in
-- the format tests/blocks/kim1_test.c writes.
local words = {}
for k in string.gmatch(os.getenv("KIM_KEYS") or "", "%S+") do words[#words+1] = k end
local HOLD, GAP, BOOT, WAIT = 6, 6, 60, 60
local fields = {}
for tag, port in pairs(manager.machine.ioport.ports) do
  if tag == ":ROW0" or tag == ":ROW1" or tag == ":ROW2" or tag == ":SPECIAL" then
    for name, f in pairs(port.fields) do fields[name] = f end
  end
end
local cass = manager.machine.cassettes[":cassette"]
local img = manager.machine.images[":cassette"]
local i, phase, t, wait = 1, "boot", 0, 0
local function dump()
  local out = io.open(os.getenv("KIM_OUT"), "w")
  local o = manager.machine.output
  local d = {}
  for k = 0, 5 do d[#d+1] = string.format("%02X", o:get_value("digit" .. k)) end
  out:write("digits " .. table.concat(d, " ") .. "\n")
  local sp = manager.machine.devices[":maincpu"].spaces["program"]
  for a = 0, 0x3f0, 16 do
    local l = {}
    for b = 0, 15 do l[#l+1] = string.format("%02X", sp:read_u8(a + b)) end
    out:write(string.format("%04X %s\n", a, table.concat(l, " ")))
  end
  out:close()
end
emu.register_frame_done(function()
  t = t + 1
  if phase == "boot" and t >= BOOT then phase, t = "idle", GAP end
  if phase == "wait" then
    if t >= wait then phase, t = "idle", GAP end
    return
  end
  if phase == "idle" and t >= GAP then
    local w = words[i]
    if not w then phase, t, wait = "end", 0, WAIT
    elseif w == "@rec" then img:create(words[i + 1]); cass:record(); i = i + 2
    elseif w == "@play" then cass:play(); i = i + 1
    elseif w == "@stop" then cass:stop(); i = i + 1
    elseif w == "@wait" then wait = tonumber(words[i + 1]); phase, t = "wait", 0; i = i + 2
    else
      local f = fields[w]
      if not f then print("no key " .. w); manager.machine:exit(); return end
      f:set_value(1); phase, t = "down", 0
    end
  elseif phase == "down" and t >= HOLD then
    fields[words[i]]:clear_value(); i = i + 1; phase, t = "idle", 0
  elseif phase == "end" and t >= wait then
    if cass.is_recording or cass.is_playing then cass:stop() end
    dump(); manager.machine:exit()
  end
end)
