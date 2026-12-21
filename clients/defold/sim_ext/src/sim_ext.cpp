// sim_ext — native bridge between the Defold client and Imperium's C++ core.
// The only file in the project allowed to depend on dmsdk (architecture §8).
//
// Lua module `sim` (prototype slice over games/imperium/session):
//   sim.open(profile, scenario, options) -> handle, view | nil, error
//   sim.query(handle, request)           -> view | nil, error
//   sim.submit(handle, envelope)         -> receipt | nil, error
//   sim.advance(handle, units)           -> progress | nil, error
//   sim.write_frame(handle)              -> flat array | nil, error
//   sim.close(handle)                    -> true
//   sim.preview / sim.save / sim.restore -> nil, {code="UNSUPPORTED"} (next stages)
//
// Errors are tables { code, field, key, detail }; codes match architecture §4.
// 64-bit values (checksum, seed) are returned as strings to avoid Lua number loss.

#define LIB_NAME "SimExt"
#define MODULE_NAME "sim"

#include <dmsdk/sdk.h>

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>

#include "foundation/result.hpp"
#include "session/session.hpp"

namespace {

struct Registry {
    std::map<int, std::unique_ptr<sim::imperium::Session>> sessions;
    int next_handle = 1;
};

// One registry per engine context; cleared in Finalize.
Registry g_registry;

int push_error(lua_State* L, const char* code, const std::string& field, const std::string& key,
               const std::string& detail) {
    lua_pushnil(L);
    lua_newtable(L);
    lua_pushstring(L, code);
    lua_setfield(L, -2, "code");
    lua_pushstring(L, field.c_str());
    lua_setfield(L, -2, "field");
    lua_pushstring(L, key.c_str());
    lua_setfield(L, -2, "key");
    lua_pushstring(L, detail.c_str());
    lua_setfield(L, -2, "detail");
    return 2;
}

int push_foundation_error(lua_State* L, const sim::foundation::Error& e) {
    return push_error(L, sim::foundation::to_string(e.code), e.field, e.key, e.detail);
}

sim::imperium::Session* get_session(lua_State* L, int index) {
    if (!lua_isnumber(L, index)) return nullptr;
    const int handle = static_cast<int>(lua_tonumber(L, index));
    auto it = g_registry.sessions.find(handle);
    return it == g_registry.sessions.end() ? nullptr : it->second.get();
}

void push_string_field(lua_State* L, const char* key, const std::string& value) {
    lua_pushstring(L, value.c_str());
    lua_setfield(L, -2, key);
}

void push_view(lua_State* L, const sim::imperium::View& v) {
    lua_newtable(L);
    push_string_field(L, "session_id", v.session_id);
    push_string_field(L, "scenario", v.scenario);
    push_string_field(L, "phase", sim::imperium::to_string(v.phase));
    lua_pushinteger(L, static_cast<lua_Integer>(v.revision));
    lua_setfield(L, -2, "revision");
    lua_pushinteger(L, static_cast<lua_Integer>(v.season));
    lua_setfield(L, -2, "season");
    push_string_field(L, "variant", v.variant);
    lua_newtable(L);
    for (std::size_t i = 0; i < v.variants.size(); ++i) {
        lua_pushstring(L, v.variants[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setfield(L, -2, "variants");
    lua_newtable(L);
    for (const auto& kv : v.variant_descriptions) {
        lua_pushstring(L, kv.second.c_str());
        lua_setfield(L, -2, kv.first.c_str());
    }
    lua_setfield(L, -2, "variant_descriptions");
    lua_pushinteger(L, static_cast<lua_Integer>(v.battle_tick));
    lua_setfield(L, -2, "battle_tick");
    lua_pushinteger(L, static_cast<lua_Integer>(v.battle_max_ticks));
    lua_setfield(L, -2, "battle_max_ticks");
    lua_pushboolean(L, v.battle_finished ? 1 : 0);
    lua_setfield(L, -2, "battle_finished");
    lua_pushinteger(L, static_cast<lua_Integer>(v.winner));
    lua_setfield(L, -2, "winner");
    push_string_field(L, "end_reason", v.end_reason);
    char hex[32];
    std::snprintf(hex, sizeof(hex), "0x%016llx", static_cast<unsigned long long>(v.checksum));
    push_string_field(L, "checksum", hex);
    char seed[32];
    std::snprintf(seed, sizeof(seed), "%llu", static_cast<unsigned long long>(v.seed));
    push_string_field(L, "seed", seed);
}

void push_progress(lua_State* L, const sim::imperium::Progress& p) {
    lua_newtable(L);
    push_string_field(L, "phase", sim::imperium::to_string(p.phase));
    lua_pushinteger(L, static_cast<lua_Integer>(p.revision));
    lua_setfield(L, -2, "revision");
    lua_pushinteger(L, static_cast<lua_Integer>(p.battle_tick));
    lua_setfield(L, -2, "battle_tick");
    lua_pushinteger(L, static_cast<lua_Integer>(p.battle_max_ticks));
    lua_setfield(L, -2, "battle_max_ticks");
    lua_pushboolean(L, p.battle_finished ? 1 : 0);
    lua_setfield(L, -2, "battle_finished");
}

int l_open(lua_State* L) {
    // (profile, scenario, options)
    if (!lua_isstring(L, 2)) return push_error(L, "INVALID_ARGUMENT", "scenario", "expected_string", "");
    sim::imperium::StartSpec spec;
    spec.scenario = lua_tostring(L, 2);
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "scenario_json");
        if (lua_isstring(L, -1)) spec.scenario_json = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "variant");
        if (lua_isstring(L, -1)) spec.variant = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "session_id");
        if (lua_isstring(L, -1)) spec.session_id = lua_tostring(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "seed");
        if (lua_isnumber(L, -1)) spec.seed = static_cast<std::uint64_t>(lua_tonumber(L, -1));
        else if (lua_isstring(L, -1)) spec.seed = std::strtoull(lua_tostring(L, -1), nullptr, 10);
        lua_pop(L, 1);
    }
    auto created = sim::imperium::Session::create(spec);
    if (!created.ok()) return push_foundation_error(L, created.error());
    const int handle = g_registry.next_handle++;
    auto view = created.value()->query();
    g_registry.sessions[handle] = std::move(created.value());
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    if (view.ok()) push_view(L, view.value());
    else lua_pushnil(L);
    return 2;
}

int l_query(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    auto view = s->query();
    if (!view.ok()) return push_foundation_error(L, view.error());
    push_view(L, view.value());
    return 1;
}

// Reads one command envelope table at stack index `idx`. Returns false on malformed input.
bool read_envelope(lua_State* L, int idx, sim::imperium::CommandEnvelope& env) {
    if (!lua_istable(L, idx)) return false;
    lua_getfield(L, idx, "session_id");
    if (lua_isstring(L, -1)) env.session_id = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "expected_revision");
    if (lua_isnumber(L, -1)) env.expected_revision = static_cast<std::uint32_t>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, idx, "request_id");
    if (lua_isstring(L, -1)) env.request_id = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "kind");
    if (lua_isstring(L, -1)) env.kind = lua_tostring(L, -1);
    lua_pop(L, 1);
    lua_getfield(L, idx, "payload");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            std::string key;
            if (lua_isstring(L, -2)) key = lua_tostring(L, -2);
            else if (lua_isnumber(L, -2)) key = std::to_string(static_cast<long long>(lua_tonumber(L, -2)));
            std::string value;
            if (lua_isstring(L, -1)) {
                value = lua_tostring(L, -1);
            } else if (lua_isnumber(L, -1)) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(lua_tonumber(L, -1)));
                value = buf;
            } else if (lua_isboolean(L, -1)) {
                value = lua_toboolean(L, -1) ? "true" : "false";
            }
            if (!key.empty()) env.payload[key] = value;
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return true;
}

int l_submit(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    sim::imperium::CommandEnvelope env;
    if (!read_envelope(L, 2, env)) return push_error(L, "INVALID_ARGUMENT", "envelope", "expected_table", "");
    auto res = s->submit(env);
    if (!res.ok()) return push_foundation_error(L, res.error());
    const sim::imperium::Receipt& r = res.value();
    lua_newtable(L);
    push_string_field(L, "request_id", r.request_id);
    push_string_field(L, "kind", r.kind);
    lua_pushinteger(L, static_cast<lua_Integer>(r.revision));
    lua_setfield(L, -2, "revision");
    push_string_field(L, "phase", sim::imperium::to_string(r.phase));
    lua_pushboolean(L, r.duplicate ? 1 : 0);
    lua_setfield(L, -2, "duplicate");
    return 1;
}

// sim.preview(handle, batch) -> forecast { ok, phase, revision, variant, error? }
// batch is an array of envelope tables; the session is never mutated.
int l_preview(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    std::vector<sim::imperium::CommandEnvelope> drafts;
    if (lua_istable(L, 2)) {
        const int n = static_cast<int>(lua_objlen(L, 2));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            sim::imperium::CommandEnvelope env;
            if (!read_envelope(L, -1, env)) {
                lua_pop(L, 1);
                return push_error(L, "INVALID_ARGUMENT", "batch", "expected_envelope_tables", "");
            }
            lua_pop(L, 1);
            drafts.push_back(std::move(env));
        }
    } else {
        return push_error(L, "INVALID_ARGUMENT", "batch", "expected_table", "");
    }
    auto res = s->preview(drafts);
    if (!res.ok()) return push_foundation_error(L, res.error());
    const sim::imperium::Forecast& f = res.value();
    lua_newtable(L);
    lua_pushboolean(L, f.ok ? 1 : 0);
    lua_setfield(L, -2, "ok");
    push_string_field(L, "phase", sim::imperium::to_string(f.phase));
    lua_pushinteger(L, static_cast<lua_Integer>(f.revision));
    lua_setfield(L, -2, "revision");
    push_string_field(L, "variant", f.variant);
    if (!f.ok) {
        lua_newtable(L);
        push_string_field(L, "code", sim::foundation::to_string(f.error.code));
        push_string_field(L, "field", f.error.field);
        push_string_field(L, "key", f.error.key);
        push_string_field(L, "detail", f.error.detail);
        lua_setfield(L, -2, "error");
    } else {
        lua_pushnil(L);
        lua_setfield(L, -2, "error");
    }
    return 1;
}

// sim.save(handle) -> binary string (snapshot container) | nil, error
int l_save(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    auto res = s->snapshot();
    if (!res.ok()) return push_foundation_error(L, res.error());
    const std::vector<std::uint8_t>& bytes = res.value();
    lua_pushlstring(L, reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return 1;
}

// sim.restore(profile, blob, options) -> handle, view | nil, error
// options.session_id sets the new session id (a restored session never keeps its old id).
int l_restore(lua_State* L) {
    if (!lua_isstring(L, 2)) return push_error(L, "INVALID_ARGUMENT", "blob", "expected_string", "");
    std::size_t size = 0;
    const char* data = lua_tolstring(L, 2, &size);
    std::vector<std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(data),
                                    reinterpret_cast<const std::uint8_t*>(data) + size);
    std::string new_id = "restored";
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "session_id");
        if (lua_isstring(L, -1)) new_id = lua_tostring(L, -1);
        lua_pop(L, 1);
    }
    auto restored = sim::imperium::Session::restore(bytes, new_id);
    if (!restored.ok()) return push_foundation_error(L, restored.error());
    const int handle = g_registry.next_handle++;
    auto view = restored.value()->query();
    g_registry.sessions[handle] = std::move(restored.value());
    lua_pushinteger(L, static_cast<lua_Integer>(handle));
    if (view.ok()) push_view(L, view.value());
    else lua_pushnil(L);
    return 2;
}

int l_advance(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    std::uint32_t units = 0;
    if (lua_isnumber(L, 2)) {
        const double v = lua_tonumber(L, 2);
        units = v <= 0.0 ? 0u : (v > 100000000.0 ? 100000000u : static_cast<std::uint32_t>(v));
    }
    auto res = s->advance(units);
    if (!res.ok()) return push_foundation_error(L, res.error());
    push_progress(L, res.value());
    return 1;
}

// Returns a flat array: { tick, finished, count, token, x_mm, y_mm, heading_mdeg,
//   formation, side, status, men, morale_milli, flags, ... } with 10 values per item.
int l_write_frame(lua_State* L) {
    sim::imperium::Session* s = get_session(L, 1);
    if (!s) return push_error(L, "INVALID_REFERENCE", "handle", "unknown_handle", "");
    sim::tactics::Frame frame;
    const sim::foundation::Status st = s->write_frame(frame);
    if (!st.ok()) return push_foundation_error(L, st.error());
    lua_newtable(L);
    int n = 1;
    lua_pushinteger(L, static_cast<lua_Integer>(frame.tick));
    lua_rawseti(L, -2, n++);
    lua_pushinteger(L, frame.finished ? 1 : 0);
    lua_rawseti(L, -2, n++);
    lua_pushinteger(L, static_cast<lua_Integer>(frame.items.size()));
    lua_rawseti(L, -2, n++);
    for (const sim::tactics::FrameItem& it : frame.items) {
        lua_pushnumber(L, static_cast<lua_Number>(it.token));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.x_mm));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.y_mm));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.heading_mdeg));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.formation));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.side));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.status));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.men));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.morale_milli));
        lua_rawseti(L, -2, n++);
        lua_pushinteger(L, static_cast<lua_Integer>(it.flags));
        lua_rawseti(L, -2, n++);
    }
    return 1;
}

int l_close(lua_State* L) {
    if (lua_isnumber(L, 1)) {
        const int handle = static_cast<int>(lua_tonumber(L, 1));
        g_registry.sessions.erase(handle);  // repeated close is safe
    }
    lua_pushboolean(L, 1);
    return 1;
}

const luaL_reg Module_methods[] = {
    {"open", l_open},         {"query", l_query},     {"preview", l_preview},
    {"submit", l_submit},     {"advance", l_advance}, {"write_frame", l_write_frame},
    {"save", l_save},         {"restore", l_restore}, {"close", l_close},
    {0, 0},
};

void LuaInit(lua_State* L) {
    const int top = lua_gettop(L);
    luaL_register(L, MODULE_NAME, Module_methods);
    lua_pop(L, 1);
    assert(top == lua_gettop(L));
}

dmExtension::Result InitializeSim(dmExtension::Params* params) {
    LuaInit(params->m_L);
    return dmExtension::RESULT_OK;
}

dmExtension::Result FinalizeSim(dmExtension::Params* params) {
    (void)params;
    g_registry.sessions.clear();
    return dmExtension::RESULT_OK;
}

}  // namespace

// Defold SDK macro order: (symbol, name, app_init, app_final, init, update, on_event, final).
DM_DECLARE_EXTENSION(SimExt, "sim_ext", 0, 0, InitializeSim, 0, 0, FinalizeSim)
