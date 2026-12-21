-- store.lua — projection cache and draft layer (architecture §8).
-- Rules and costs are never computed here; the store only keeps what the core
-- returned and resets the cache whenever the revision jumps.

local M = {}

local Store = {}
Store.__index = Store

function M.new()
	return setmetatable({
		revision = -1,
		projection = nil,
		draft = {},
		country = nil,
	}, Store)
end

-- Applies a projection received from the native side. A gap in revisions (or a
-- different country/campaign) throws the cached projection away.
function Store:apply(revision, projection, country)
	if type(projection) ~= "table" then return false end
	if self.projection == nil or revision ~= self.revision + 1 or (country ~= nil and country ~= self.country) then
		self.draft = {}
	end
	self.projection = projection
	self.revision = revision
	if country ~= nil then self.country = country end
	return true
end

function Store:reset()
	self.revision = -1
	self.projection = nil
	self.draft = {}
	self.country = nil
end

function Store:set_draft(key, value)
	self.draft[key] = value
end

function Store:clear_draft()
	self.draft = {}
end

return M
