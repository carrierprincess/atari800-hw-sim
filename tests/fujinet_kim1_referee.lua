-- fujinet_kim1_referee.lua - MAME's kim1 driver as the referee for tests/fujinet_kim1.sh (run
-- with -autoboot_script, the rs232 slot holding a null modem whose bitbanger is the feeder's
-- socket, tests/fujinet_kim1_feeder.py). The driver's TTY switch (its stand-in for the A-21 to
-- A-V jumper) is on from the start, set in the cfg the test writes, so the monitor MAME resets
-- into at start waits for RUBOUT. (Pressing RS from here would reset the machine and run this
-- script again.) Waits until the feeder leaves the file $FNK_DONE, then writes RAM 0000-03FF to
-- $FNK_RAM and exits.
local n = 0
local function dump()
  local out = io.open(os.getenv("FNK_RAM"), "w")
  local sp = manager.machine.devices[":maincpu"].spaces["program"]
  for a = 0, 0x3f0, 16 do
    local l = {}
    for b = 0, 15 do l[#l+1] = string.format("%02X", sp:read_u8(a + b)) end
    out:write(string.format("%04X %s\n", a, table.concat(l, " ")))
  end
  out:close()
end
emu.register_frame_done(function()
  n = n + 1
  if n == 2 then print(string.format("referee: TTY switch %s", manager.machine.ioport.ports[":ROW3"]:read() & 1 == 0 and "on" or "off")) end
  if n % 30 == 0 then
    local f = io.open(os.getenv("FNK_DONE"), "r")
    if f then f:close(); dump(); manager.machine:exit() end
  end
  if n > 200000 then print("referee: the feeder never finished"); manager.machine:exit() end
end)
