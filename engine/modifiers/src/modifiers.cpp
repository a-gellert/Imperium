#include "modifiers/modifiers.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <tuple>

namespace sim::modifiers {

StatId Registry::add_stat(StatSpec spec) {
    if (spec.key.empty() || stat_by_key_.count(spec.key)) return std::numeric_limits<StatId>::max();
    const StatId id = static_cast<StatId>(stats_.size());
    stat_by_key_[spec.key] = id;
    stats_.push_back(std::move(spec));
    return id;
}

bool Registry::add_group(GroupSpec spec) {
    auto it = groups_.find(spec.key);
    if (it != groups_.end()) return it->second.mode == spec.mode;
    groups_.emplace(spec.key, std::move(spec));
    return true;
}

const ModifierDef* Registry::add_def(ModifierDef def) {
    if (groups_.find(def.group) == groups_.end()) {
        GroupSpec g;
        g.key = def.group;
        g.mode = StackMode::Stack;
        groups_.emplace(g.key, std::move(g));
    }
    defs_.push_back(std::move(def));
    return &defs_.back();
}

const StatSpec* Registry::stat(StatId id) const {
    if (id >= stats_.size()) return nullptr;
    return &stats_[id];
}

const StatSpec* Registry::find_stat(const std::string& key) const {
    auto it = stat_by_key_.find(key);
    if (it == stat_by_key_.end()) return nullptr;
    return &stats_[it->second];
}

const GroupSpec* Registry::group(const std::string& key) const {
    auto it = groups_.find(key);
    return it == groups_.end() ? nullptr : &it->second;
}

namespace {
struct Candidate {
    const ActiveModifier* mod = nullptr;
    const ModifierDef* def = nullptr;
    std::size_t order = 0;  // stable input order for deterministic tie-breaks
};

struct CandidateLess {
    bool operator()(const Candidate& a, const Candidate& b) const {
        if (a.def->priority != b.def->priority) return a.def->priority > b.def->priority;  // higher first
        if (a.def->id != b.def->id) return a.def->id < b.def->id;
        if (a.mod->source_id != b.mod->source_id) return a.mod->source_id < b.mod->source_id;
        if (a.mod->instance_id != b.mod->instance_id) return a.mod->instance_id < b.mod->instance_id;
        return a.order < b.order;
    }
};

bool groups_incompatible(const Registry& reg, const std::string& a, const std::string& b) {
    if (a == b) return false;
    const GroupSpec* ga = reg.group(a);
    const GroupSpec* gb = reg.group(b);
    auto lists = [](const GroupSpec* g, const std::string& other) {
        if (!g) return false;
        for (const std::string& s : g->incompatible)
            if (s == other) return true;
        return false;
    };
    return lists(ga, b) || lists(gb, a);
}
}  // namespace

StatExplanation evaluate(const Registry& registry, StatId stat, std::int64_t base_milli,
                         const std::vector<ActiveModifier>& mods, std::uint32_t phase_bit, std::int32_t now) {
    StatExplanation ex;
    ex.stat = stat;
    ex.base = base_milli;
    ex.value = base_milli;
    const StatSpec* spec = registry.stat(stat);
    if (spec) {
        ex.min_milli = spec->min_milli;
        ex.max_milli = spec->max_milli;
    } else {
        ex.min_milli = std::numeric_limits<std::int64_t>::min() / 4;
        ex.max_milli = std::numeric_limits<std::int64_t>::max() / 4;
    }

    // 1. Filter by stat, phase and lifetime [start, end).
    std::vector<Candidate> candidates;
    std::set<std::uint64_t> seen_instance;
    for (std::size_t i = 0; i < mods.size(); ++i) {
        const ActiveModifier& m = mods[i];
        if (!m.def) continue;
        const ModifierDef& d = *m.def;
        if (d.stat != stat) continue;
        if ((d.phase_bit & phase_bit) == 0) {
            ex.excluded.push_back({d.id, m.source_id, m.instance_id, "phase"});
            continue;
        }
        if (now < m.start || (m.has_end && now >= m.end)) {
            ex.excluded.push_back({d.id, m.source_id, m.instance_id, "expired"});
            continue;
        }
        if (!seen_instance.insert(m.instance_id).second && m.instance_id != 0) {
            ex.excluded.push_back({d.id, m.source_id, m.instance_id, "duplicate_instance"});
            continue;
        }
        if (spec && (spec->allowed_ops & op_bit(d.op)) == 0) {
            ex.excluded.push_back({d.id, m.source_id, m.instance_id, "operation_not_allowed"});
            continue;
        }
        candidates.push_back(Candidate{&m, &d, i});
    }

    // 2. Per-group compatibility modes.
    std::vector<Candidate> kept;
    {
        // Group candidates by group key preserving deterministic order.
        std::vector<std::string> group_keys;
        for (const Candidate& c : candidates) {
            if (std::find(group_keys.begin(), group_keys.end(), c.def->group) == group_keys.end())
                group_keys.push_back(c.def->group);
        }
        for (const std::string& gk : group_keys) {
            std::vector<Candidate> in_group;
            for (const Candidate& c : candidates) {
                if (c.def->group == gk) in_group.push_back(c);
            }
            const GroupSpec* g = registry.group(gk);
            const StackMode mode = g ? g->mode : StackMode::Stack;
            if (mode == StackMode::Stack) {
                kept.insert(kept.end(), in_group.begin(), in_group.end());
            } else if (mode == StackMode::Unique) {
                std::sort(in_group.begin(), in_group.end(), CandidateLess{});
                kept.push_back(in_group.front());
                for (std::size_t i = 1; i < in_group.size(); ++i) {
                    ex.excluded.push_back({in_group[i].def->id, in_group[i].mod->source_id,
                                           in_group[i].mod->instance_id, "unique_shadowed"});
                }
            } else {  // Refresh: same (definition, source) keeps one instance with the later end.
                std::vector<Candidate> merged;
                for (const Candidate& c : in_group) {
                    bool found = false;
                    for (Candidate& m : merged) {
                        if (m.def->id == c.def->id && m.mod->source_id == c.mod->source_id) {
                            found = true;
                            const bool c_has = c.mod->has_end;
                            const bool m_has = m.mod->has_end;
                            bool c_later = false;
                            if (!m_has && c_has) c_later = true;
                            else if (m_has && c_has) c_later = c.mod->end > m.mod->end;
                            else if (!m_has && !c_has) c_later = c.mod->start > m.mod->start;
                            if (c_later) m = c;
                            ex.excluded.push_back({c.def->id, c.mod->source_id, c.mod->instance_id, "refresh_merged"});
                            break;
                        }
                    }
                    if (!found) merged.push_back(c);
                }
                kept.insert(kept.end(), merged.begin(), merged.end());
            }
        }
    }

    // 3. Incompatible groups: walk in priority order and skip occupied conflicts.
    std::sort(kept.begin(), kept.end(), CandidateLess{});
    std::vector<Candidate> accepted;
    for (const Candidate& c : kept) {
        bool blocked = false;
        for (const Candidate& a : accepted) {
            if (groups_incompatible(registry, c.def->group, a.def->group)) {
                blocked = true;
                break;
            }
        }
        if (blocked) {
            ex.excluded.push_back({c.def->id, c.mod->source_id, c.mod->instance_id, "incompatible_group"});
        } else {
            accepted.push_back(c);
        }
    }

    // 4. Apply adds, then the summed percentage, then multiplicative factors one by one.
    std::int64_t value = base_milli;
    std::int64_t pct_sum = 0;
    std::vector<const Candidate*> pct_items;
    for (const Candidate& c : accepted) {
        const ModifierDef& d = *c.def;
        if (d.op == Op::Add) {
            const std::int64_t before = value;
            value += d.value;
            ex.applied.push_back({d.id, c.mod->source_id, c.mod->instance_id, d.op, d.value, before, value});
        } else if (d.op == Op::PctBp) {
            pct_sum += d.value;
            pct_items.push_back(&c);
        }
    }
    if (pct_sum != 0) {
        const std::int64_t before = value;
        value = (value * (10000 + pct_sum)) / 10000;
        for (std::size_t i = 0; i < pct_items.size(); ++i) {
            const Candidate* c = pct_items[i];
            // Each pct entry is reported once; the combined application is shown on each row.
            ex.applied.push_back({c->def->id, c->mod->source_id, c->mod->instance_id, Op::PctBp, c->def->value, before,
                                  value});
        }
    }
    for (const Candidate& c : accepted) {
        const ModifierDef& d = *c.def;
        if (d.op == Op::MulBp) {
            const std::int64_t before = value;
            value = (value * d.value) / 10000;
            ex.applied.push_back({d.id, c.mod->source_id, c.mod->instance_id, d.op, d.value, before, value});
        }
    }

    // 5. Clamp to the stat limits.
    if (value < ex.min_milli) value = ex.min_milli;
    if (value > ex.max_milli) value = ex.max_milli;
    ex.value = value;
    return ex;
}

}  // namespace sim::modifiers
