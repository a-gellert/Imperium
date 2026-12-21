#pragma once
// Modifier registry and stat evaluator (architecture §9.1, GDD §12 "Общие правила модификаторов").
//
// Stat values are stored in thousandths of a unit (e.g. defense 10 -> 10000).
// Evaluation order: base (milli) -> + add values -> *(10000 + sum pct_bp)/10000
// -> each mul_bp in priority order with truncation toward zero -> clamp.
// Add effects carry their value already expressed in milli-units.

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace sim::modifiers {

using StatId = std::uint32_t;

constexpr std::uint32_t kPhaseCampaign = 1u << 0;
constexpr std::uint32_t kPhaseCombat = 1u << 1;

enum class Op : std::uint8_t { Add = 0, PctBp = 1, MulBp = 2 };
enum class StackMode : std::uint8_t { Stack = 0, Unique = 1, Refresh = 2 };

inline std::uint32_t op_bit(Op op) { return 1u << static_cast<std::uint32_t>(op); }

struct StatSpec {
    std::string key;
    std::int64_t min_milli = -1000000000LL;
    std::int64_t max_milli = 1000000000LL;
    std::uint32_t allowed_phases = kPhaseCampaign | kPhaseCombat;
    std::uint32_t allowed_ops = op_bit(Op::Add) | op_bit(Op::PctBp) | op_bit(Op::MulBp);
};

struct GroupSpec {
    std::string key;
    StackMode mode = StackMode::Stack;
    std::vector<std::string> incompatible;  // symmetric in effect
};

struct ModifierDef {
    std::string id;
    StatId stat = 0;
    Op op = Op::Add;
    std::int64_t value = 0;
    std::string group = "default";
    std::int32_t priority = 0;
    std::uint32_t phase_bit = kPhaseCombat;
};

struct ActiveModifier {
    const ModifierDef* def = nullptr;
    std::string source_id;
    std::string target_id;
    std::uint64_t instance_id = 0;
    std::int32_t start = 0;
    std::int32_t end = 0;  // half-open [start, end)
    bool has_end = false;
};

struct AppliedModifier {
    std::string def_id;
    std::string source_id;
    std::uint64_t instance_id = 0;
    Op op = Op::Add;
    std::int64_t value = 0;
    std::int64_t before = 0;
    std::int64_t after = 0;
};

struct ExcludedModifier {
    std::string def_id;
    std::string source_id;
    std::uint64_t instance_id = 0;
    std::string reason;
};

struct StatExplanation {
    StatId stat = 0;
    std::int64_t base = 0;
    std::int64_t value = 0;
    std::int64_t min_milli = 0;
    std::int64_t max_milli = 0;
    std::vector<AppliedModifier> applied;
    std::vector<ExcludedModifier> excluded;
};

class Registry {
public:
    // Register a stat. Returns its id, or UINT32_MAX on duplicate key.
    StatId add_stat(StatSpec spec);
    // Register/overwrite a group. Returns false when the mode differs from an existing group.
    bool add_group(GroupSpec spec);
    // Adds a modifier definition; the returned pointer stays valid for the registry lifetime.
    const ModifierDef* add_def(ModifierDef def);

    const StatSpec* stat(StatId id) const;
    const StatSpec* find_stat(const std::string& key) const;
    const GroupSpec* group(const std::string& key) const;

private:
    std::vector<StatSpec> stats_;
    std::unordered_map<std::string, StatId> stat_by_key_;
    std::unordered_map<std::string, GroupSpec> groups_;
    std::deque<ModifierDef> defs_;
};

// Evaluates a stat for `phase_bit` at logical time `now`. Only active modifiers
// (conditions already resolved by the caller) should be passed in `mods`.
StatExplanation evaluate(const Registry& registry, StatId stat, std::int64_t base_milli,
                         const std::vector<ActiveModifier>& mods, std::uint32_t phase_bit, std::int32_t now);

}  // namespace sim::modifiers
