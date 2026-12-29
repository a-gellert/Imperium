-- sounds.lua — what is heard. The interface is synthesized by tools/audio/gen_audio.js; battle sounds are cut from CC0 recordings by tools/audio/build_samples.js (credits in tools/audio/SAMPLES.md). The files lie in main/sounds.go.
-- Short sounds are played once, with a little variation; the noise of the field (wind, marching, hooves,
-- the fight) goes on in loops whose loudness follows what M.field is told.

local M = {}

local OBJECT = "main:/sounds#"
local LOOPS = { "wind", "march", "hooves", "melee" }
-- the same sound is not started again sooner than this
local REST = { clash1 = 0.09, clash2 = 0.09, clash3 = 0.09, impact = 0.25, volley = 0.35, arrows_hit = 0.3, cry_charge = 1.2, cry_rout = 0.8, horn_rout = 3, click = 0.04, order = 0.1 }

M.level = 1          -- 0, 0.5 or 1; kept in the settings
local now, last = 0, {}
local loops = {}
local silent = false -- the window is not in front

local function master() sound.set_group_gain("master", silent and 0 or M.level) end

function M.set_level(v)
	M.level = v
	master()
end

function M.set_focus(on)
	silent = not on
	master()
end

-- o = { gain, pan, vary = how far the pitch may wander }
function M.play(name, o)
	if M.level == 0 or silent then return end
	if last[name] and now - last[name] < (REST[name] or 0) then return end
	last[name] = now
	o = o or {}
	local vary = o.vary or 0
	sound.play(OBJECT .. name, { gain = o.gain or 1, pan = o.pan or 0, speed = 1 + (math.random() * 2 - 1) * vary })
end

-- How loud each loop should be now, 0..1; nil silences all.
local wanted = {}
function M.field(levels) wanted = levels or {} end

function M.update(dt)
	now = now + dt
	for _, name in ipairs(LOOPS) do
		local l = loops[name]
		local want = M.level > 0 and wanted[name] or 0
		if want > 0.01 and not l then
			l = { gain = 0 }
			loops[name] = l
			sound.play(OBJECT .. name, { gain = 0 })
		end
		if l then
			l.gain = l.gain + (want - l.gain) * (1 - math.exp(-dt * 3.5))
			if want <= 0.01 and l.gain < 0.01 then
				sound.stop(OBJECT .. name)
				loops[name] = nil
			else
				sound.set_gain(OBJECT .. name, l.gain)
			end
		end
	end
end

return M
