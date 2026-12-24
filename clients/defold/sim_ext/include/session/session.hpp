#pragma once
// Session — public contract of the game core (architecture §4, first slice).
//
// The first slice covers the reference battle scenario as a session:
//   Planning --commit_orders--> Resolving --advance--> Deployment
//   Deployment --commit_plan / auto_battle--> Fighting --(battle finished)--> Report
//   Report --accept_report--> Finished
//
// Commands are validated against the current phase and revision, request_id is
// idempotent (identical repeats return the stored receipt without a revision
// bump, a changed body with the same id returns REQUEST_CONFLICT). The state is
// never exposed as a mutable reference: query() returns a copy projection.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "campaign/campaign.hpp"
#include "foundation/result.hpp"
#include "tactics/battle.hpp"

namespace sim::imperium {

enum class SessionPhase : std::uint8_t {
    Planning = 0,
    Resolving = 1,
    Deployment = 2,
    Fighting = 3,
    Report = 4,
    Finished = 5,
};

const char* to_string(SessionPhase phase);

struct StartSpec {
    std::string session_id;     // optional; generated when empty
    std::string scenario = "two_fords";
    std::string scenario_json;  // scenario bytes: a battle fixture or an imperium_campaign/1 scenario
    std::string variant;        // initial plan variant; empty = first declared variant
    std::uint64_t seed = 42;
    std::string player{};       // campaign: country key to play instead of the scenario's own choice
    std::string difficulty{};   // campaign: key of one of the scenario's difficulty_levels; empty = ordinary
    std::string characters{};   // campaign: key of one of the scenario's ai_character.modes; empty = by the ruler
};

struct View {
    std::string session_id;
    std::string scenario;
    SessionPhase phase = SessionPhase::Planning;
    std::uint32_t revision = 0;
    std::uint32_t season = 1;
    std::string variant;
    std::vector<std::string> variants;
    std::map<std::string, std::string> variant_descriptions;
    std::int32_t battle_tick = 0;
    std::int32_t battle_max_ticks = 0;
    bool battle_finished = false;
    std::int32_t winner = -1;       // -1 none/draw, 0 = side A (Rome), 1 = side B
    std::string end_reason;
    std::uint64_t checksum = 0;
    std::uint64_t seed = 0;
    // Stage 4: campaign mode. False for the standalone battle fixture ("Two Fords").
    bool is_campaign = false;
    CampaignView campaign;
};

struct Progress {
    SessionPhase phase = SessionPhase::Planning;
    std::uint32_t revision = 0;
    std::int32_t battle_tick = 0;
    std::int32_t battle_max_ticks = 0;
    bool battle_finished = false;
};

struct Receipt {
    std::string request_id;
    std::string kind;
    std::uint32_t revision = 0;
    SessionPhase phase = SessionPhase::Planning;
    bool duplicate = false;
};

struct CommandEnvelope {
    std::string session_id;
    std::uint32_t expected_revision = 0;
    std::string request_id;
    std::string kind;                              // set_plan, commit_orders, deploy, commit_plan, auto_battle, battle_order, accept_report
    std::map<std::string, std::string> payload;    // flat string key/value pairs
};

// The battle under way for the player who commands in it: what his regiments are doing.
struct BattleOrdersView {
    bool open = false;          // orders can be given now
    bool general_leads = false;
    std::int32_t cheers = 0;
    std::vector<tactics::OrderView> regiments;
};

// Result of preview(): the state the session would reach after applying the drafts.
// preview never mutates the session, its revision, RNG or receipts.
struct Forecast {
    bool ok = true;
    foundation::Error error;
    SessionPhase phase = SessionPhase::Planning;
    std::uint32_t revision = 0;
    std::string variant;
};

// The battle before and after the fight, for the deployment screen and the report.
struct BattlePlanView {
    std::int32_t player_side = -1;
    std::string enemy_array;
    tactics::FieldSpec field;
    std::vector<tactics::RegimentPlan> regiments;  // the player's own: place, ranks and orders
    std::vector<std::uint64_t> siege_towers;       // regiments of both sides that go to the wall with a tower
};

class Session {
public:
    static foundation::Result<std::unique_ptr<Session>> create(const StartSpec& spec);
    // Opens a campaign scenario (imperium_campaign/1) with the events compiled from the
    // enabled packages. create() detects the campaign format too and uses an empty event list.
    static foundation::Result<std::unique_ptr<Session>> create_campaign(const StartSpec& spec,
                                                                       const std::vector<EventDef>& events);
    // Rebuilds a session from a snapshot container. The restored session gets a new id.
    static foundation::Result<std::unique_ptr<Session>> restore(const std::vector<std::uint8_t>& image,
                                                                 const std::string& new_session_id = "restored");
    // Rebuilds a campaign session from a campaign snapshot (with the same game events).
    static foundation::Result<std::unique_ptr<Session>> restore_campaign(const std::vector<std::uint8_t>& image,
                                                                          const std::string& new_session_id,
                                                                          const std::vector<EventDef>& events);

    foundation::Result<View> query() const;
    foundation::Result<Receipt> submit(const CommandEnvelope& envelope);
    // Validates a batch of drafts against the current snapshot without any side effects.
    foundation::Result<Forecast> preview(const std::vector<CommandEnvelope>& drafts) const;
    // Serialises the session into the persistence container (meta, scenario, receipts).
    foundation::Result<std::vector<std::uint8_t>> snapshot() const;
    // Advances up to `work_units` elementary operations (phase transitions and battle ticks).
    foundation::Result<Progress> advance(std::uint32_t work_units);
    // Writes the current battle frame (WRONG_PHASE before a battle exists).
    foundation::Status write_frame(tactics::Frame& out) const;
    // The player's plan of the current campaign battle (WRONG_PHASE without one).
    foundation::Result<BattlePlanView> battle_plan() const;
    // Orders of the player's regiments during the battle (WRONG_PHASE without a campaign battle).
    foundation::Result<BattleOrdersView> battle_orders() const;
    // What every regiment has done so far; nullptr before a battle exists.
    const tactics::BattleResult* battle_result() const;

    const std::string& session_id() const;

    Session(Session&&) noexcept;
    Session& operator=(Session&&) noexcept;
    ~Session();

private:
    struct Impl;
    explicit Session(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace sim::imperium
