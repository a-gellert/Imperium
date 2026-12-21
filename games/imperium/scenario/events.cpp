#include "scenario/events.hpp"

#include <algorithm>

#include "foundation/rng.hpp"

namespace sim::imperium {

using content::Json;
using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

namespace {

constexpr int kMaxConditionDepth = 8;
constexpr std::size_t kMaxChoices = 16;

Error ev_error(const std::string& field, const std::string& key, const std::string& detail) {
    return foundation::make_error(ErrorCode::ValidationFailed, field, key, detail);
}

// A whole number in [lo, hi]; `def` when absent and `optional`.
bool read_int(const Json& obj, const char* name, std::int64_t lo, std::int64_t hi, bool optional, std::int64_t def,
              std::int64_t& out) {
    const Json* v = obj.find(name);
    if (v == nullptr) {
        out = def;
        return optional;
    }
    if (!v->is_int()) return false;
    out = v->as_int();
    return out >= lo && out <= hi;
}

struct Compiler {
    const Catalog& catalog;
    std::string ptr;
    std::size_t ops = 0;

    Result<Condition> condition(const Json& j, const std::string& at, int depth) {
        if (++ops > kMaxOpsPerEvent) return ev_error(at, "too_many_operations", std::to_string(kMaxOpsPerEvent));
        if (depth > kMaxConditionDepth) return ev_error(at, "condition_too_deep", std::to_string(kMaxConditionDepth));
        if (!j.is_object() || !j["op"].is_string()) return ev_error(at, "invalid_condition", "expected {\"op\": ...}");
        const std::string op = j["op"].as_string();
        Condition c;
        std::int64_t amount = 0;
        if (op == "has_unit") {
            c.op = Condition::Op::HasUnit;
            c.id = j["id"].as_string();
            if (!catalog.find_unit(c.id)) return ev_error(at + "/id", "unknown_unit", c.id);
        } else if (op == "gold_at_least") {
            c.op = Condition::Op::GoldAtLeast;
            if (!read_int(j, "amount", 0, 1000000, false, 0, amount)) return ev_error(at + "/amount", "out_of_range", "0..1000000");
            c.amount = amount * strategy::kMoneyUnit;
        } else if (op == "capital_loyalty_at_least") {
            c.op = Condition::Op::CapitalLoyaltyAtLeast;
            if (!read_int(j, "amount", 0, 100, false, 0, amount)) return ev_error(at + "/amount", "out_of_range", "0..100");
            c.amount = amount;
        } else if (op == "all" || op == "any" || op == "not") {
            c.op = op == "all" ? Condition::Op::All : op == "any" ? Condition::Op::Any : Condition::Op::Not;
            const Json& of = j["of"];
            if (c.op == Condition::Op::Not) {
                auto child = condition(of, at + "/of", depth + 1);
                if (!child.ok()) return child.error();
                c.of.push_back(std::move(child.value()));
            } else {
                if (!of.is_array() || of.size() == 0) return ev_error(at + "/of", "expected_non_empty_array", op);
                for (std::size_t i = 0; i < of.size(); ++i) {
                    auto child = condition(of[i], at + "/of/" + std::to_string(i), depth + 1);
                    if (!child.ok()) return child.error();
                    c.of.push_back(std::move(child.value()));
                }
            }
        } else {
            return ev_error(at + "/op", "unknown_condition", op);
        }
        return c;
    }

    Result<Effect> effect(const Json& j, const std::string& at) {
        if (++ops > kMaxOpsPerEvent) return ev_error(at, "too_many_operations", std::to_string(kMaxOpsPerEvent));
        if (!j.is_object() || !j["op"].is_string()) return ev_error(at, "invalid_effect", "expected {\"op\": ...}");
        const std::string op = j["op"].as_string();
        Effect e;
        std::int64_t amount = 0;
        if (op == "spend_gold" || op == "add_gold") {
            e.op = op == "spend_gold" ? Effect::Op::SpendGold : Effect::Op::AddGold;
            if (!read_int(j, "amount", 1, 1000000, false, 0, amount)) return ev_error(at + "/amount", "out_of_range", "1..1000000");
            e.amount = amount * strategy::kMoneyUnit;
        } else if (op == "add_capital_loyalty") {
            e.op = Effect::Op::AddCapitalLoyalty;
            if (!read_int(j, "amount", 1, 100, false, 0, amount)) return ev_error(at + "/amount", "out_of_range", "1..100");
            e.amount = amount;
        } else {
            return ev_error(at + "/op", "unknown_effect", op);
        }
        return e;
    }
};

Result<EventDef> compile_event(const content::ResolvedDefinition& rd, const Catalog& catalog) {
    const Json& j = rd.data;
    const std::string& at = rd.id;
    EventDef ev;
    ev.key = rd.id;
    ev.package = rd.package;
    ev.trigger = j["trigger"].as_string();
    if (ev.trigger != "season_start") return ev_error(at + "/trigger", "unsupported_trigger", ev.trigger);
    ev.scope = j["scope"].as_string();
    if (ev.scope != "country") return ev_error(at + "/scope", "unsupported_scope", ev.scope);
    ev.title_key = j["title_key"].as_string();
    if (ev.title_key.empty()) return ev_error(at + "/title_key", "missing_field", "title_key");
    std::int64_t v = 0;
    if (!read_int(j, "cooldown", 0, 1000, true, 0, v)) return ev_error(at + "/cooldown", "out_of_range", "0..1000");
    ev.cooldown = static_cast<std::uint32_t>(v);
    if (!read_int(j, "priority", -1000, 1000, true, 0, v)) return ev_error(at + "/priority", "out_of_range", "-1000..1000");
    ev.priority = static_cast<std::int32_t>(v);
    if (!read_int(j, "weight", 0, 1000000, true, 1, v)) return ev_error(at + "/weight", "out_of_range", "0..1000000");
    ev.weight = static_cast<std::uint32_t>(v);

    Compiler comp{catalog, at};
    if (j.contains("when")) {
        auto when = comp.condition(j["when"], at + "/when", 0);
        if (!when.ok()) return when.error();
        ev.has_when = true;
        ev.when = std::move(when.value());
    }
    const Json& choices = j["choices"];
    if (!choices.is_array() || choices.size() == 0 || choices.size() > kMaxChoices) {
        return ev_error(at + "/choices", "invalid_choices", "1.." + std::to_string(kMaxChoices) + " choices");
    }
    bool unconditional = false;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const Json& cj = choices[i];
        const std::string cat = at + "/choices/" + std::to_string(i);
        if (!cj.is_object()) return ev_error(cat, "expected_object", "choice");
        EventChoice ch;
        ch.label_key = cj["label_key"].as_string();
        if (ch.label_key.empty()) return ev_error(cat + "/label_key", "missing_field", "label_key");
        if (cj.contains("requires")) {
            auto req = comp.condition(cj["requires"], cat + "/requires", 0);
            if (!req.ok()) return req.error();
            ch.has_requires = true;
            ch.requires = std::move(req.value());
        } else {
            unconditional = true;
        }
        const Json& effects = cj["effects"];
        if (!effects.is_array()) return ev_error(cat + "/effects", "expected_array", "effects");
        for (std::size_t k = 0; k < effects.size(); ++k) {
            auto e = comp.effect(effects[k], cat + "/effects/" + std::to_string(k));
            if (!e.ok()) return e.error();
            ch.effects.push_back(e.value());
        }
        ev.choices.push_back(std::move(ch));
    }
    // Architecture §9 step 7: a fired event can always be answered.
    if (!unconditional) return ev_error(at + "/choices", "no_unconditional_choice", "one choice must have no requires");
    return ev;
}

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

bool get_u32(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint32_t& v) {
    if (pos > in.size() || in.size() - pos < 4) return false;
    v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(in[pos + i]) << (8 * i);
    pos += 4;
    return true;
}

}  // namespace

const EventDef* EventCatalog::find(const std::string& key) const {
    auto it = std::lower_bound(events_.begin(), events_.end(), key,
                               [](const EventDef& e, const std::string& k) { return e.key < k; });
    return (it != events_.end() && it->key == key) ? &*it : nullptr;
}

Result<EventCatalog> compile_events(const content::ResolvedContent& resolved, const Catalog& catalog) {
    EventCatalog out;
    for (const content::ResolvedDefinition& rd : resolved.definitions()) {
        if (rd.type != "event") continue;
        auto ev = compile_event(rd, catalog);
        if (!ev.ok()) return ev.error();
        out.events_.push_back(std::move(ev.value()));
    }
    std::sort(out.events_.begin(), out.events_.end(), [](const EventDef& a, const EventDef& b) { return a.key < b.key; });
    return out;
}

bool holds(const Condition& c, const CountryProjection& country) {
    switch (c.op) {
        case Condition::Op::HasUnit:
            return std::find(country.unit_keys.begin(), country.unit_keys.end(), c.id) != country.unit_keys.end();
        case Condition::Op::GoldAtLeast:
            return country.gold_milli >= c.amount;
        case Condition::Op::CapitalLoyaltyAtLeast:
            return country.capital_loyalty >= c.amount;
        case Condition::Op::All:
            for (const Condition& k : c.of) {
                if (!holds(k, country)) return false;
            }
            return true;
        case Condition::Op::Any:
            for (const Condition& k : c.of) {
                if (holds(k, country)) return true;
            }
            return false;
        case Condition::Op::Not:
            return !c.of.empty() && !holds(c.of.front(), country);
    }
    return false;
}

std::vector<std::size_t> available_choices(const EventDef& event, const CountryProjection& country) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < event.choices.size(); ++i) {
        if (!event.choices[i].has_requires || holds(event.choices[i].requires, country)) out.push_back(i);
    }
    return out;
}

bool EventState::ready(const std::string& event_key, std::uint32_t country_id, std::uint32_t season) const {
    auto it = next_season_.find({event_key, country_id});
    return it == next_season_.end() || season >= it->second;
}

void EventState::fired(const EventDef& event, std::uint32_t country_id, std::uint32_t season) {
    next_season_[{event.key, country_id}] = season + event.cooldown;
}

std::vector<std::uint8_t> EventState::encode() const {
    // Version, count, then (key length, key bytes, country, next season) in key order.
    std::vector<std::uint8_t> out;
    put_u32(out, 1);
    put_u32(out, static_cast<std::uint32_t>(next_season_.size()));
    for (const auto& kv : next_season_) {
        put_u32(out, static_cast<std::uint32_t>(kv.first.first.size()));
        out.insert(out.end(), kv.first.first.begin(), kv.first.first.end());
        put_u32(out, kv.first.second);
        put_u32(out, kv.second);
    }
    return out;
}

Result<EventState> EventState::decode(const std::vector<std::uint8_t>& bytes) {
    auto bad = [] { return foundation::make_error(ErrorCode::InvalidArgument, "events", "invalid_event_state", ""); };
    std::size_t pos = 0;
    std::uint32_t version = 0, count = 0;
    if (!get_u32(bytes, pos, version) || version != 1 || !get_u32(bytes, pos, count) || count > 1000000) return bad();
    EventState st;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t len = 0, country = 0, next = 0;
        if (!get_u32(bytes, pos, len) || len > 256 || bytes.size() - pos < len) return bad();  // pos <= size here
        std::string key(bytes.begin() + static_cast<std::ptrdiff_t>(pos), bytes.begin() + static_cast<std::ptrdiff_t>(pos + len));
        pos += len;
        if (!get_u32(bytes, pos, country) || !get_u32(bytes, pos, next)) return bad();
        if (!st.next_season_.emplace(std::make_pair(std::move(key), country), next).second) return bad();
    }
    if (pos != bytes.size()) return bad();
    return st;
}

const EventDef* pick_event(const EventCatalog& events, const std::string& trigger, const CountryProjection& country,
                           const EventState& state, std::uint32_t season, std::uint64_t seed) {
    std::vector<const EventDef*> candidates;  // key order: the catalog is sorted
    for (const EventDef& ev : events.events()) {
        if (ev.trigger != trigger || !state.ready(ev.key, country.country_id, season)) continue;
        if (ev.has_when && !holds(ev.when, country)) continue;
        candidates.push_back(&ev);
    }
    if (candidates.empty()) return nullptr;
    std::int32_t top = candidates.front()->priority;
    for (const EventDef* ev : candidates) top = std::max(top, ev->priority);
    std::vector<const EventDef*> best;
    std::vector<std::uint32_t> weights;
    for (const EventDef* ev : candidates) {
        if (ev->priority != top) continue;
        best.push_back(ev);
        weights.push_back(ev->weight);
    }
    foundation::Rng rng = foundation::Rng::derive(seed, foundation::RngTask::Events, season, country.country_id);
    const std::uint32_t idx = rng.weighted(weights);
    return idx < best.size() ? best[idx] : nullptr;
}

Result<EventChanges> resolve_choice(const EventDef& event, std::size_t choice, const CountryProjection& country) {
    if (choice >= event.choices.size()) {
        return foundation::make_error(ErrorCode::InvalidArgument, "choice", "unknown_choice", std::to_string(choice));
    }
    const EventChoice& ch = event.choices[choice];
    if (ch.has_requires && !holds(ch.requires, country)) {
        return foundation::make_error(ErrorCode::InsufficientResource, "choice", "requirements_not_met", ch.label_key);
    }
    EventChanges out;
    strategy::Money gold = country.gold_milli;
    std::int32_t loyalty = country.capital_loyalty;
    for (const Effect& e : ch.effects) {
        switch (e.op) {
            case Effect::Op::SpendGold:
                if (gold < e.amount) {
                    return foundation::make_error(ErrorCode::InsufficientResource, "choice", "insufficient_gold", ch.label_key);
                }
                gold -= e.amount;
                break;
            case Effect::Op::AddGold:
                gold += e.amount;
                break;
            case Effect::Op::AddCapitalLoyalty:
                loyalty = static_cast<std::int32_t>(std::min<std::int64_t>(100, loyalty + e.amount));
                break;
        }
    }
    out.gold_milli = gold - country.gold_milli;
    out.capital_loyalty = std::max(loyalty, country.capital_loyalty) - country.capital_loyalty;
    return out;
}

Status apply_changes(const EventDef& event, const EventChanges& changes, strategy::Ledger& ledger,
                     strategy::AccountId treasury, std::int32_t& capital_loyalty, std::uint32_t season) {
    if (changes.gold_milli != 0) {
        const strategy::AccountId system = ledger.system_account(strategy::Currency::Gold);
        const bool spend = changes.gold_milli < 0;
        Status st = ledger.post(strategy::Currency::Gold, spend ? treasury : system, spend ? system : treasury,
                                spend ? -changes.gold_milli : changes.gold_milli, "event:" + event.key, season);
        if (!st.ok()) return st;  // the Ledger refused (overdraft): loyalty stays as it was
    }
    capital_loyalty = std::min(100, capital_loyalty + changes.capital_loyalty);
    return Status::success();
}

}  // namespace sim::imperium
