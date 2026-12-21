#include "scenario/events.hpp"

#include <algorithm>

namespace sim::imperium {

using content::Json;
using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;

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

}  // namespace

const EventDef* EventCatalog::find(const std::string& key) const {
    auto it = std::lower_bound(events_.begin(), events_.end(), key,
                               [](const EventDef& e, const std::string& k) { return e.key < k; });
    return (it != events_.end() && it->key == key) ? &*it : nullptr;
}

const EventDef* pick_event(const EventCatalog& events, const std::string& trigger, const CountryProjection& country,
                           const EventState& state, std::uint32_t season, std::uint64_t seed) {
    return pick_event(events.events(), trigger, country, state, season, seed);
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

}  // namespace sim::imperium
