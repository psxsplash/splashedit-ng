-- SplashEdit's live inspector, loaded into pcsx-redux by Play (-dofile): what
-- one object of the running scene is doing, and changes to it from the editor.
--
-- The files are in the same directory as framecapture.lua's:
--   live.want  "object <n> <name>" or "player": what the editor shows; no
--              file, nothing to do. <n> counts objects of that name from 0.
--   live.txt   the answer, looked at ten times a second and written when it changes:
--                for <live.want's line>
--                state <loads> <scene> <objects>
--                object <x> <y> <z> <9 rotation words> <flags>   or  none
--                player <x> <y> <z>
--              or "error <why>". Numbers are the engine's own, 4.12.
--   live.set   "<n> <x> <y> <z> <mask> <flags> <name>": moves the object
--              there, a "-" leaving that axis alone, and sets the flags under
--              <mask>. Read once, then removed.
--
-- The engine's half is g_inspect (psxsplash src/scene/inspectblock.hh), found once by
-- its magic. This only reads and writes main RAM, from a libuv timer, which
-- runs while the emulation is paused too.

local function base()
    if type(SplashEditCaptureDir) == 'string' and SplashEditCaptureDir ~= '' then return SplashEditCaptureDir end
    local ok, dir = pcall(function() return PCSX.settings.emulator.Debug.PCdrvBase end)
    if not ok or type(dir) ~= 'string' or dir == '' then return nil end
    return dir
end

local function at(name)
    local dir = base()
    if not dir then return nil end
    local last = dir:sub(-1)
    if last ~= '/' and last ~= '\\' then dir = dir .. '/' end
    return dir .. name
end

local function read(name)
    local f = io.open(at(name), 'rb')
    if not f then return nil end
    local s = f:read('*a')
    f:close()
    return s
end

local answered = nil
local function answer(text)
    if text == answered then return end  -- nothing moved: the file there still says it
    local f = io.open(at('live.part'), 'wb')
    if not f then return end
    f:write(text)
    f:close()
    os.remove(at('live.txt'))
    if os.rename(at('live.part'), at('live.txt')) then answered = text end
end

local ffi = require 'ffi'
local kMask = 0x1fffff

-- g_inspect, in words from the start of RAM: +0 "PSXSPINS", +2 version, +3 loads,
-- +4 scene, +5 objects, +6 their table, +7 names, +8 their table, +9 the
-- player's position, +10 the camera's, +11 sizeof(GameObject).
local block = nil
local function isBlock(ram, i)
    return ram[i] == 0x53585350 and ram[i + 1] == 0x534e4950 and ram[i + 2] == 1 and ram[i + 11] == 92
end
local searchAt = 0
local function find(ram, now)
    if block and isBlock(ram, block) then return block end
    if now < searchAt then return nil end
    searchAt = now + 2000  -- not there yet while the engine loads
    block = nil
    for i = 0, 0x200000 / 4 - 12 do
        if isBlock(ram, i) then
            block = i
            print(string.format('livestate: g_inspect at 0x%08x', 0x80000000 + i * 4))
            return block
        end
    end
    return nil
end

local function word(ram, address) return ram[bit.rshift(bit.band(address, kMask), 2)] end
local function int(ram, address) return bit.tobit(word(ram, address)) end

-- The address of the `nth` object called `name`, or nil.
local function object(bytes, ram, b, nth, name)
    local names = math.min(ram[b + 5], ram[b + 7])
    for i = 0, names - 1 do
        local p = bit.band(word(ram, ram[b + 8] + i * 4), kMask)
        if p ~= 0 and ffi.string(bytes + p, math.min(#name + 1, kMask - p)) == name .. '\0' then
            if nth == 0 then return word(ram, ram[b + 6] + i * 4) end
            nth = nth - 1
        end
    end
    return nil
end

local kPosition, kRotation, kFlags, kBounds, kMoved = 4, 16, 56, 68, 8

local function apply(bytes, ram, b)
    -- Under a name of its own first, so a change written now is not removed unread.
    if not os.rename(at('live.set'), at('live.take')) then return end
    local text = read('live.take')
    os.remove(at('live.take'))
    if not text then return end
    local n, x, y, z, mask, flags, name = text:match('^(%d+) (%S+) (%S+) (%S+) (%d+) (%d+) ([^\n]+)')
    if not n then return end
    local o = object(bytes, ram, b, tonumber(n), name)
    if not o then return end
    local w = ffi.cast('int32_t*', bytes + bit.band(o, kMask))
    local moved = false
    for i, axis in ipairs({x, y, z}) do
        local v = tonumber(axis)
        local d = v and v - w[kPosition / 4 + i - 1] or 0
        if d ~= 0 then
            moved = true
            w[kPosition / 4 + i - 1] = v
            w[kBounds / 4 + i - 1] = w[kBounds / 4 + i - 1] + d
            w[kBounds / 4 + i + 2] = w[kBounds / 4 + i + 2] + d
        end
    end
    local was = w[kFlags / 4]
    local now = bit.bor(bit.band(was, bit.bnot(tonumber(mask))), bit.band(tonumber(flags), tonumber(mask)))
    if moved then now = bit.bor(now, kMoved) end
    w[kFlags / 4] = now
end

local clock = 0
local function tick()
    clock = clock + 100
    if not base() then return end
    local want = read('live.want')
    if not want then
        answered = nil
        return
    end
    local bytes = PCSX.getMemPtr()
    local ram = ffi.cast('uint32_t*', bytes)
    local b = find(ram, clock)
    if not b then return answer('error no block\n') end
    if ram[b + 5] > 0 then apply(bytes, ram, b) end
    local out = {'for ' .. want:match('^[^\n]*'), string.format('state %d %d %d', ram[b + 3], int(ram, b * 4 + 16), ram[b + 5])}
    local nth, name = want:match('^object (%d+) ([^\n]+)')
    local o = nth and object(bytes, ram, b, tonumber(nth), name)
    if o then
        local v = {}
        for i = 0, 11 do v[#v + 1] = string.format('%d', int(ram, o + kPosition + i * 4)) end
        out[#out + 1] = 'object ' .. table.concat(v, ' ') .. string.format(' %d', word(ram, o + kFlags))
    elseif nth then
        out[#out + 1] = 'none'
    end
    local p = ram[b + 9]
    if ram[b + 5] > 0 and p ~= 0 then
        out[#out + 1] = string.format('player %d %d %d', int(ram, p), int(ram, p + 4), int(ram, p + 8))
    end
    answer(table.concat(out, '\n') .. '\n')
end

local function guarded()
    local ok, err = pcall(tick)
    if not ok then print('livestate: ' .. tostring(err)) end
end

if type(luv) == 'table' and type(luv.new_timer) == 'function' then
    SplashEditLiveTimer = luv.new_timer()
    SplashEditLiveTimer:start(100, 100, guarded)
else
    local vsyncs = 0
    SplashEditLiveTimer = PCSX.Events.createEventListener('GPU::Vsync', function()
        vsyncs = vsyncs + 1
        if vsyncs % 6 == 0 then guarded() end
    end)
end
