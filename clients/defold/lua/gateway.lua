-- gateway.lua — the only consumer of the native `sim` module (architecture §8).
-- Installs session_id, keeps the expected revision, drops stale answers and
-- reports whether the native core is present in this build.

local M = {}

local sim = nil
do
	local ok, mod = pcall(require, "sim")
	if ok and type(mod) == "table" then
		sim = mod
	end
end

local state = {
	session_id = nil,
	handle = nil,
	revision = 0,
	available = sim ~= nil,
	last_error = nil,
}

function M.is_available()
	return state.available
end

function M.state()
	return state
end

local function wrap(name, ...)
	if not sim or type(sim[name]) ~= "function" then
		return false, "sim." .. name .. " is not available"
	end
	local ok, a, b = pcall(sim[name], ...)
	if not ok then
		state.last_error = tostring(a)
		return false, state.last_error
	end
	return true, a, b
end

-- Simulates the documented open contract. The real native extension will accept
-- profile, scenario and options tables (architecture §8).
function M.open(profile, scenario, options)
	if state.handle ~= nil then
		return true, state.handle
	end
	if not state.available then
		return false, "native sim_ext module is not linked in this build"
	end
	local ok, res, err = wrap("open", profile, scenario, options)
	if not ok then return false, res end
	state.handle = res
	return true, res, err
end

-- Sends a command envelope carrying the current session_id and expected_revision.
-- Responses with a revision older than the last accepted one are dropped.
function M.submit(kind, payload)
	if not state.available or state.handle == nil then
		return false, "no active session"
	end
	local envelope = {
		api = 1,
		session_id = state.session_id,
		expected_revision = state.revision,
		request_id = tostring(kind) .. "-" .. tostring(state.revision),
		kind = kind,
		payload = payload or {},
	}
	local ok, res = wrap("submit", state.handle, envelope)
	if not ok then return false, res end
	if type(res) == "table" and type(res.revision) == "number" then
		if res.revision < state.revision then
			return false, "STALE_REVISION"
		end
		state.revision = res.revision
	end
	return true, res
end

function M.close()
	if state.handle ~= nil and state.available then
		wrap("close", state.handle)
	end
	state.handle = nil
	state.session_id = nil
	state.revision = 0
end

return M
