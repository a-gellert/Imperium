-- gateway.lua — the only consumer of the native `sim` module (architecture §8).
-- Keeps session_id / expected_revision, builds command envelopes and converts
-- native `nil, error` returns into readable messages. Chrome (UI) never talks to
-- the native module directly.

local M = {}

local sim = nil
do
	local ok, mod = pcall(require, "sim")
	if ok and type(mod) == "table" then
		sim = mod
	end
end

local Gateway = {}
Gateway.__index = Gateway

function M.new()
	return setmetatable({
		sim = sim,
		available = sim ~= nil,
		handle = nil,
		session_id = "s1",
		revision = 0,
		request_seq = 0,
		last_error = nil,
	}, Gateway)
end

function Gateway:is_available()
	return self.available
end

function Gateway:error_text(err)
	if type(err) == "table" then
		return string.format("%s: %s (%s) %s", tostring(err.code), tostring(err.key), tostring(err.field), tostring(err.detail))
	end
	return tostring(err)
end

-- Opens the native session. options = { scenario_json, variant, seed, session_id }.
function Gateway:open(scenario, options)
	if not self.available then
		return nil, "native sim_ext module is not linked in this build"
	end
	local handle, view_or_err = self.sim.open("default", scenario, options or {})
	if handle == nil then
		self.last_error = self:error_text(view_or_err)
		return nil, self.last_error
	end
	self.handle = handle
	self.session_id = view_or_err.session_id or "s1"
	self.revision = view_or_err.revision or 0
	return view_or_err
end

-- Whether the core can play a scenario given as JSON; the running session is not touched.
function Gateway:check(scenario, scenario_json)
	if not self.available then return false, "native sim_ext module is not linked in this build" end
	local handle, err = self.sim.open("default", scenario, { scenario_json = scenario_json, seed = 42, session_id = "check" })
	if handle == nil then return false, self:error_text(err) end
	self.sim.close(handle)
	return true
end

function Gateway:query()
	if self.handle == nil then return nil, "no active session" end
	local view, err = self.sim.query(self.handle, {})
	if view == nil then
		self.last_error = self:error_text(err)
		return nil, self.last_error
	end
	self.revision = view.revision
	return view
end

-- Sends one command envelope. A repeated identical request would return the
-- stored receipt; each UI action gets a fresh request id.
function Gateway:submit(kind, payload)
	if self.handle == nil then return nil, "no active session" end
	self.request_seq = self.request_seq + 1
	local envelope = {
		session_id = self.session_id,
		expected_revision = self.revision,
		request_id = string.format("%s-r%d", self.session_id, self.request_seq),
		kind = kind,
		payload = payload or {},
	}
	local receipt, err = self.sim.submit(self.handle, envelope)
	if receipt == nil then
		self.last_error = self:error_text(err)
		return nil, self.last_error
	end
	self.revision = receipt.revision
	return receipt
end

function Gateway:advance(units)
	if self.handle == nil then return nil, "no active session" end
	local progress, err = self.sim.advance(self.handle, units)
	if progress == nil then
		self.last_error = self:error_text(err)
		return nil, self.last_error
	end
	return progress
end

-- Flat presentation frame: { tick, finished, count, then 10 values per item:
-- token, x_mm, y_mm, heading_mdeg, formation + 4 * ranks, side, status, men, morale_milli, flags }.
function Gateway:frame()
	if self.handle == nil then return nil, "no active session" end
	local flat, err = self.sim.write_frame(self.handle)
	if flat == nil then
		self.last_error = self:error_text(err)
		return nil, self.last_error
	end
	return flat
end

-- The player's plan of the current campaign battle, and what every regiment has done in it.
function Gateway:battle_plan()
	if self.handle == nil then return nil end
	return self.sim.battle_plan(self.handle)
end
-- What the player's regiments are doing during a campaign battle, and how many times he can hearten them.
function Gateway:battle_orders()
	if self.handle == nil then return nil end
	return self.sim.battle_orders(self.handle)
end
function Gateway:battle_report()
	if self.handle == nil then return nil end
	return self.sim.battle_report(self.handle)
end

-- Previews a batch of envelope tables without mutating the session.
function Gateway:preview(batch)
	if self.handle == nil then return nil, "no active session" end
	local forecast, err = self.sim.preview(self.handle, batch or {})
	if forecast == nil then
		self.last_error = self:error_text(err)
		return nil, self.last_error
	end
	return forecast
end

-- Returns the binary snapshot container (string) for the current session state.
function Gateway:save()
	if self.handle == nil then return nil, "no active session" end
	local blob, err = self.sim.save(self.handle)
	if blob == nil then
		self.last_error = self:error_text(err)
		return nil, self.last_error
	end
	return blob
end

-- Restores a snapshot as a new session with a new id (the active session is replaced).
function Gateway:restore(blob, new_session_id)
	if not self.available then return nil, "native sim_ext module is not linked in this build" end
	local handle, view_or_err = self.sim.restore("default", blob, { session_id = new_session_id or "s-restored" })
	if handle == nil then
		self.last_error = self:error_text(view_or_err)
		return nil, self.last_error
	end
	self.handle = handle
	self.session_id = view_or_err.session_id or "s-restored"
	self.revision = view_or_err.revision or 0
	self.request_seq = 0
	return view_or_err
end

function Gateway:close()
	if self.handle ~= nil and self.available then
		self.sim.close(self.handle)
	end
	self.handle = nil
	self.revision = 0
	self.request_seq = 0
end

M.Gateway = Gateway
return M
