// Campaign snapshot section: binary state (version 1) with a trailing FNV-1a checksum.
// The static scenario data (terrain, buildings, unit types, keys) is rebuilt from the scenario
// JSON on restore; only mutable state is encoded here.

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign_internal.hpp"
#include "foundation/stable_hash.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;

namespace {

struct Writer {
    std::vector<std::uint8_t> out;
    void u8(std::uint8_t v) { out.push_back(v); }
    void u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }
    void u64(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void i64(std::int64_t v) { u64(static_cast<std::uint64_t>(v)); }
    void b(bool v) { u8(v ? 1 : 0); }
    void str(const std::string& s) {
        u32(static_cast<std::uint32_t>(s.size()));
        out.insert(out.end(), s.begin(), s.end());
    }
    void bytes(const std::vector<std::uint8_t>& b) {
        u32(static_cast<std::uint32_t>(b.size()));
        out.insert(out.end(), b.begin(), b.end());
    }
};

struct Reader {
    const std::vector<std::uint8_t>& in;
    std::size_t pos = 0;
    bool ok = true;
    explicit Reader(const std::vector<std::uint8_t>& b) : in(b) {}
    bool need(std::size_t n) {
        if (!ok || in.size() - pos < n) {
            ok = false;
            return false;
        }
        return true;
    }
    std::uint8_t u8() {
        if (!need(1)) return 0;
        return in[pos++];
    }
    std::uint32_t u32() {
        if (!need(4)) return 0;
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(in[pos + i]) << (8 * i);
        pos += 4;
        return v;
    }
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    std::uint64_t u64() {
        if (!need(8)) return 0;
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(in[pos + i]) << (8 * i);
        pos += 8;
        return v;
    }
    std::int64_t i64() { return static_cast<std::int64_t>(u64()); }
    bool b() { return u8() != 0; }
    std::string str() {
        const std::uint32_t n = u32();
        if (!ok || n > 1000000u || in.size() - pos < n) {
            ok = false;
            return {};
        }
        std::string s(in.begin() + static_cast<std::ptrdiff_t>(pos), in.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
        return s;
    }
    std::vector<std::uint8_t> bytes() {
        const std::uint32_t n = u32();
        if (!ok || n > 10000000u || in.size() - pos < n) {
            ok = false;
            return {};
        }
        std::vector<std::uint8_t> b(in.begin() + static_cast<std::ptrdiff_t>(pos),
                                     in.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
        return b;
    }
};

Error io_error(const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(ErrorCode::InvalidArgument, "campaign", key, detail);
}

}  // namespace

std::vector<std::uint8_t> Campaign::Impl::encode() const {
    Writer w;
    w.u32(1);  // state version
    w.u32(season);
    w.u32(seasons_total);
    w.u32(player_country);
    w.u32(winner_country);
    w.b(finished);
    w.str(end_reason);
    w.u8(static_cast<std::uint8_t>(stage));

    w.u32(static_cast<std::uint32_t>(countries.size()));
    for (const CampaignCountryState& c : countries) {
        w.b(c.crisis);
        w.b(c.next_crisis);
        w.b(c.eliminated);
        w.i32(c.recruits);
        w.i32(c.influence);
        w.i32(c.glory);
        w.i32(c.tax_rate_bp);
        w.i32(c.war_exhaustion);
        w.i32(c.negative_streak);
        w.i32(c.pending_military_deaths);
        w.b(c.capital_lost_this_season);
    }
    w.u32(ledger.account_count());
    for (strategy::AccountId id = 0; id < ledger.account_count(); ++id) w.i64(ledger.balance(id));

    w.u32(static_cast<std::uint32_t>(provinces.size()));
    for (const CampaignProvinceState& p : provinces) {
        w.u32(p.owner);
        w.u32(p.controller);
        w.i32(p.population);
        w.i32(p.loyalty);
        w.i32(p.autonomy);
        w.i32(p.resilience);
        w.b(p.famine);
        w.b(p.besieged);
        w.u32(p.conquered_season);
        w.i32(p.growth_remainder_milli);
        w.i32(p.recruit_remainder_milli);
        w.i64(p.tax_remainder);
    }
    w.u32(static_cast<std::uint32_t>(armies.size()));
    for (const CampaignArmyState& a : armies) {
        w.u32(a.country);
        w.u32(a.province);
        w.b(a.alive);
        w.b(a.supplied);
        w.b(a.next_supplied);
        w.i64(a.baggage_milli);
        w.b(a.retreated_this_season);
        w.b(a.fought_this_season);
        w.b(a.has_order);
        w.b(a.siege);
        w.i32(a.priority);
        w.u32(static_cast<std::uint32_t>(a.path.size()));
        for (std::uint32_t p : a.path) w.u32(p);
        w.u32(a.path_index);
        w.i32(a.move_points_left);
        w.b(a.order_done);
    }
    w.u32(static_cast<std::uint32_t>(regiments.size()));
    for (const CampaignRegimentState& r : regiments) {
        w.i32(r.men);
        w.i32(r.experience);
        w.i32(r.hunger_remainder_milli);
    }
    w.b(war.active);
    w.u32(war.started_season);
    w.u32(war.ended_season);
    w.u32(war.truce_until);
    w.i32(war.score);
    w.i32(war.battle_balance);

    w.bytes(event_state.encode());
    w.b(pending_event.active);
    w.str(pending_event.event_key);
    w.i32(pending_event.chosen);

    w.u64(world.next_encounter_id);
    w.u32(static_cast<std::uint32_t>(world.frozen_areas.size()));
    for (std::uint32_t a : world.frozen_areas) w.u32(a);
    w.u32(static_cast<std::uint32_t>(world.frozen_armies.size()));
    for (std::uint64_t a : world.frozen_armies) w.u64(a);
    w.u32(static_cast<std::uint32_t>(pending_encounters.size()));
    for (const strategy::EncounterRequest& req : pending_encounters) {
        w.u64(req.encounter_id);
        w.u32(req.area);
        w.b(req.edge_swap);
        w.b(req.defender_was_present);
        w.u32(req.attacker_country);
        w.u32(req.defender_country);
        w.u64(req.attacker_lead);
        w.u64(req.defender_lead);
        w.u32(static_cast<std::uint32_t>(req.attacker_allies.size()));
        for (std::uint64_t x : req.attacker_allies) w.u64(x);
        w.u32(static_cast<std::uint32_t>(req.defender_allies.size()));
        for (std::uint64_t x : req.defender_allies) w.u64(x);
    }
    w.u32(static_cast<std::uint32_t>(applied_encounters.size()));
    for (std::uint64_t id : applied_encounters) w.u64(id);
    w.u32(static_cast<std::uint32_t>(log.size()));
    for (const std::string& l : log) w.str(l);

    foundation::Fnv1a64 h;
    h.update(w.out.data(), w.out.size());
    w.u64(h.value());
    return std::move(w.out);
}

std::vector<std::uint8_t> Campaign::encode_state() const { return impl_->encode(); }

Result<Campaign> Campaign::decode_state(const std::string& scenario_json, std::uint64_t seed,
                                        const std::vector<EventDef>& events,
                                        const std::vector<std::uint8_t>& bytes) {
    return Impl::decode(scenario_json, seed, events, bytes);
}

Result<Campaign> Campaign::Impl::decode(const std::string& scenario_json, std::uint64_t seed,
                                        const std::vector<EventDef>& events,
                                        const std::vector<std::uint8_t>& bytes) {
    auto created = Campaign::create(scenario_json, seed, events);
    if (!created.ok()) return created.error();
    std::unique_ptr<Impl> impl = std::move(created.value().impl_);
    Impl& s = *impl;

    if (bytes.size() < 12) return io_error("truncated_state");
    Reader r(bytes);
    const std::uint32_t version = r.u32();
    if (!r.ok || version != 1) return io_error("unsupported_state_version", std::to_string(version));
    s.season = r.u32();
    s.seasons_total = r.u32();
    s.player_country = r.u32();
    s.winner_country = r.u32();
    s.finished = r.b();
    s.end_reason = r.str();
    const std::uint8_t stage_raw = r.u8();
    if (!r.ok || stage_raw < 1 || stage_raw > 9) return io_error("invalid_stage");
    s.stage = static_cast<SeasonStage>(stage_raw);
    if (s.season < 1 || s.season > s.seasons_total || s.player_country < 1 || s.player_country > s.countries.size() ||
        !s.country(s.player_country).is_player) {
        return io_error("invalid_meta");
    }

    const std::uint32_t country_count = r.u32();
    if (country_count != s.countries.size()) return io_error("country_count_mismatch");
    for (CampaignCountryState& c : s.countries) {
        c.crisis = r.b();
        c.next_crisis = r.b();
        c.eliminated = r.b();
        c.recruits = r.i32();
        c.influence = r.i32();
        c.glory = r.i32();
        c.tax_rate_bp = r.i32();
        c.war_exhaustion = r.i32();
        c.negative_streak = r.i32();
        c.pending_military_deaths = r.i32();
        c.capital_lost_this_season = r.b();
        if (c.recruits < 0 || c.influence < 0 || c.negative_streak < 0 || c.pending_military_deaths < 0) {
            return io_error("invalid_country_state", c.key);
        }
    }
    const std::uint32_t account_count = r.u32();
    if (account_count != s.ledger.account_count()) return io_error("account_count_mismatch");
    std::vector<strategy::Money> balances(account_count, 0);
    for (std::uint32_t i = 0; i < account_count; ++i) balances[i] = r.i64();
    if (!r.ok || !s.ledger.restore_balances(balances)) return io_error("unbalanced_ledger");

    const std::uint32_t province_count = r.u32();
    if (province_count != s.provinces.size()) return io_error("province_count_mismatch");
    for (CampaignProvinceState& p : s.provinces) {
        p.owner = r.u32();
        p.controller = r.u32();
        p.population = r.i32();
        p.loyalty = r.i32();
        p.autonomy = r.i32();
        p.resilience = r.i32();
        p.famine = r.b();
        p.besieged = r.b();
        p.conquered_season = r.u32();
        p.growth_remainder_milli = r.i32();
        p.recruit_remainder_milli = r.i32();
        p.tax_remainder = r.i64();
        if (!r.ok || p.owner < 1 || p.owner > s.countries.size() || p.controller < 1 ||
            p.controller > s.countries.size() || p.population < 0 || p.loyalty < 0 || p.loyalty > 100 ||
            p.autonomy < 0 || p.autonomy > 100 || p.resilience < 0 || p.resilience > p.max_resilience) {
            return io_error("invalid_province_state", p.key);
        }
    }
    const std::uint32_t army_count = r.u32();
    if (army_count != s.armies.size()) return io_error("army_count_mismatch");
    for (CampaignArmyState& a : s.armies) {
        const std::uint32_t country = r.u32();
        if (country != a.country) return io_error("army_country_mismatch", a.key);
        a.province = r.u32();
        if (r.b()) { /* stored alive flag is informational; recomputed below */ }
        a.supplied = r.b();
        a.next_supplied = r.b();
        a.baggage_milli = r.i64();
        a.retreated_this_season = r.b();
        a.fought_this_season = r.b();
        a.has_order = r.b();
        a.siege = r.b();
        a.priority = r.i32();
        const std::uint32_t path_len = r.u32();
        if (path_len > s.provinces.size()) return io_error("invalid_army_path", a.key);
        a.path.clear();
        for (std::uint32_t i = 0; i < path_len; ++i) a.path.push_back(r.u32());
        a.path_index = r.u32();
        a.move_points_left = r.i32();
        a.order_done = r.b();
        if (!r.ok || a.province < 1 || a.province > s.provinces.size() || a.path_index > a.path.size() ||
            a.move_points_left < 0 || a.move_points_left > 4 || a.priority < -100 || a.priority > 100) {
            return io_error("invalid_army_state", a.key);
        }
        for (std::uint32_t pid : a.path) {
            if (pid < 1 || pid > s.provinces.size()) return io_error("invalid_army_path", a.key);
        }
    }
    const std::uint32_t regiment_count = r.u32();
    if (regiment_count != s.regiments.size()) return io_error("regiment_count_mismatch");
    for (CampaignRegimentState& reg : s.regiments) {
        reg.men = r.i32();
        reg.experience = r.i32();
        reg.hunger_remainder_milli = r.i32();
        const CampaignUnitType* u = s.unit(reg.unit_key);
        if (!r.ok || reg.men < 0 || (u && reg.men > u->men) || reg.experience < 0 || reg.experience > 100 ||
            reg.hunger_remainder_milli < 0 || reg.hunger_remainder_milli >= 1000) {
            return io_error("invalid_regiment_state", std::to_string(reg.id));
        }
    }
    for (CampaignArmyState& a : s.armies) a.alive = s.army_alive_check(a);
    s.war.active = r.b();
    s.war.started_season = r.u32();
    s.war.ended_season = r.u32();
    s.war.truce_until = r.u32();
    s.war.score = r.i32();
    s.war.battle_balance = r.i32();
    if (!r.ok || s.war.score < -100 || s.war.score > 100 || s.war.battle_balance < -20 || s.war.battle_balance > 20) {
        return io_error("invalid_war_state");
    }
    {
        const std::vector<std::uint8_t> ev = r.bytes();
        if (!r.ok) return io_error("invalid_event_state");
        auto decoded = EventState::decode(ev);
        if (!decoded.ok()) return io_error("invalid_event_state");
        s.event_state = std::move(decoded.value());
    }
    s.pending_event.active = r.b();
    s.pending_event.event_key = r.str();
    s.pending_event.chosen = r.i32();
    if (!r.ok || s.pending_event.chosen < -1) return io_error("invalid_pending_event");
    if (s.pending_event.active && !s.event(s.pending_event.event_key)) return io_error("unknown_pending_event");
    if (s.pending_event.active) {
        const EventDef* ev = s.event(s.pending_event.event_key);
        if (s.pending_event.chosen >= static_cast<std::int32_t>(ev->choices.size())) return io_error("invalid_event_choice");
    }

    s.world.next_encounter_id = r.u64();
    const std::uint32_t frozen_area_count = r.u32();
    if (frozen_area_count > s.provinces.size()) return io_error("invalid_frozen_areas");
    s.world.frozen_areas.clear();
    for (std::uint32_t i = 0; i < frozen_area_count; ++i) {
        const std::uint32_t a = r.u32();
        if (a >= s.provinces.size()) return io_error("invalid_frozen_areas");
        s.world.frozen_areas.insert(a);
    }
    const std::uint32_t frozen_army_count = r.u32();
    if (frozen_army_count > s.armies.size() * 4 + 16) return io_error("invalid_frozen_armies");
    s.world.frozen_armies.clear();
    for (std::uint32_t i = 0; i < frozen_army_count; ++i) s.world.frozen_armies.insert(r.u64());
    const std::uint32_t pending_count = r.u32();
    if (pending_count > 64) return io_error("invalid_pending_encounters");
    s.pending_encounters.clear();
    for (std::uint32_t i = 0; i < pending_count; ++i) {
        strategy::EncounterRequest req;
        req.encounter_id = r.u64();
        req.area = r.u32();
        req.edge_swap = r.b();
        req.defender_was_present = r.b();
        req.attacker_country = r.u32();
        req.defender_country = r.u32();
        req.attacker_lead = r.u64();
        req.defender_lead = r.u64();
        const std::uint32_t ally_count = r.u32();
        if (ally_count > 32) return io_error("invalid_pending_encounters");
        for (std::uint32_t k = 0; k < ally_count; ++k) req.attacker_allies.push_back(r.u64());
        const std::uint32_t def_ally_count = r.u32();
        if (def_ally_count > 32) return io_error("invalid_pending_encounters");
        for (std::uint32_t k = 0; k < def_ally_count; ++k) req.defender_allies.push_back(r.u64());
        if (!r.ok || req.area >= s.provinces.size() || req.attacker_country >= s.countries.size() ||
            req.defender_country >= s.countries.size() || req.encounter_id == 0) {
            return io_error("invalid_pending_encounters");
        }
        s.pending_encounters.push_back(std::move(req));
    }
    const std::uint32_t applied_count = r.u32();
    if (applied_count > 1000000) return io_error("invalid_applied_encounters");
    s.applied_encounters.clear();
    for (std::uint32_t i = 0; i < applied_count; ++i) s.applied_encounters.insert(r.u64());
    const std::uint32_t log_count = r.u32();
    if (log_count > 1000) return io_error("invalid_log");
    s.log.clear();
    for (std::uint32_t i = 0; i < log_count; ++i) s.log.push_back(r.str());
    if (!r.ok) return io_error("truncated_state");
    if (bytes.size() - r.pos != 8) return io_error("trailing_state_bytes");
    foundation::Fnv1a64 h;
    h.update(bytes.data(), r.pos);
    const std::uint64_t stored = r.u64();
    if (stored != h.value()) return io_error("state_checksum_mismatch");
    s.world_sync();
    return Result<Campaign>(Campaign(std::move(impl)));
}

}  // namespace sim::imperium
