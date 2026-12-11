-- kim1_referee.lua - MAME's kim1 driver as the referee for tests/kim1.sh (run with
-- -autoboot_script). Presses the keypad keys listed in $KIM_KEYS (space separated, MAME's field
-- names: 0-9 A-F AD DA + GO PC, and RS and ST), each held HOLD frames and released for GAP
-- frames, after BOOT frames; WAIT frames after the last key it writes $KIM_OUT: the six digits'
-- segments (bit 0 a ... bit 6 g) and RAM 0000-03FF, in the format tests/blocks/kim1_test.c
-- writes.
local keys = {}
for k in string.gmatch(os.getenv("KIM_KEYS") or "", "%S+") do keys[#keys+1] = k end
local HOLD, GAP, BOOT, WAIT = 6, 6, 60, 60
local fields = {}
for tag, port in pairs(manager.machine.ioport.ports) do
  if tag == ":ROW0" or tag == ":ROW1" or tag == ":ROW2" or tag == ":SPECIAL" then
    for name, f in pairs(port.fields) do fields[name] = f end
  end
end
local n, i, phase, t = 0, 1, "boot", 0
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
  n = n + 1; t = t + 1
  if phase == "boot" and t >= BOOT then phase, t = "idle", GAP end
  if phase == "idle" and t >= GAP then
    if i > #keys then phase, t = "wait", 0
    else
      local f = fields[keys[i]]
      if not f then print("no key " .. keys[i]); manager.machine:exit(); return end
      f:set_value(1); phase, t = "down", 0
    end
  elseif phase == "down" and t >= HOLD then
    fields[keys[i]]:clear_value(); i = i + 1; phase, t = "idle", 0
  elseif phase == "wait" and t >= WAIT then
    dump(); manager.machine:exit()
  end
end)
