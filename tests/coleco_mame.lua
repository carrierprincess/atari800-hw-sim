-- coleco_mame.lua - run by tests/coleco.sh inside MAME (-autoboot_script): writes MAME's coleco
-- screen as TMS9928A color numbers, by MAME's own palette (255 where no pen matches), for the
-- frames listed in CV_MAME_DUMP, to CV_MAME_OUT_<frame>.idx ("W H\n" and a byte per pixel), and
-- MAME's 16 pens to CV_MAME_OUT.palette. Stops after CV_MAME_FRAMES frames.
local out = os.getenv("CV_MAME_OUT") or "mame"
local want = {}
for n in string.gmatch(os.getenv("CV_MAME_DUMP") or "", "%d+") do want[tonumber(n)] = true end
local last = tonumber(os.getenv("CV_MAME_FRAMES") or "200")
local s = manager.machine.screens[":screen"]
local pal = manager.machine.palettes[":tms9928a"]
local map = {}
local pf = io.open(out .. ".palette", "w")
for i = 15, 0, -1 do map[pal:pen_color(i) & 0xffffff] = i end
for i = 0, 15 do pf:write(string.format("%d %06x\n", i, pal:pen_color(i) & 0xffffff)) end
pf:close()
local n = 0
emu.register_frame_done(function()
  n = n + 1
  if want[n] then
    local px, w, h = s:pixels()
    local t = {}
    for i = 0, w * h - 1 do
      local b1, b2, b3 = string.byte(px, i * 4 + 1, i * 4 + 3)
      t[#t + 1] = string.char(map[b1 | (b2 << 8) | (b3 << 16)] or 255)
    end
    local f = io.open(string.format("%s_%05d.idx", out, n), "wb")
    f:write(string.format("%d %d\n", w, h))
    f:write(table.concat(t))
    f:close()
  end
  if n >= last then manager.machine:exit() end
end)
