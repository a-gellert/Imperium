#include "scenario/events_runtime.hpp"

#include <algorithm>

#include "foundation/rng.hpp"

namespace sim::imperium {

using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

namespace {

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

const EventDef* pick_event(const std::vector<EventDef>& events, const std::string& trigger,
                           const CountryProjection& country, const EventState& state, std::uint32_t season,
                           std::uint64_t seed) {
    std::vector<const EventDef*> candidates;
    for (const EventDef& ev : events) {  // the catalog is sorted by key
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
