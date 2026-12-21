#pragma once
// Internal state of the small campaign and helpers shared by campaign.cpp (rules) and
// campaign_io.cpp (snapshot section). Not part of the public contract.

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign.hpp"
#include "graph/graph.hpp"
#include "scenario/events_runtime.hpp"
#include "strategy/ledger.hpp"
#include "strategy/world.hpp"

namespace sim::imperium {

struct CampaignUnitType {
    std::string key;
    std::int32_t men = 0;
    std::int64_t attack_milli = 0;
    std::int64_t defense_milli = 0;
    std::int64_t start_morale_milli = 0;
    std::int32_t speed_mm_per_tick = 0;
    std::uint32_t traits = 0;
    std::string tactics_role;
    sim::tactics::VolleySpec volley;
    std::int64_t cost_gold_milli = 0;
    std::int64_t upkeep_gold_milli = 0;
    std::int64_t grain_milli = 0;
};

struct CampaignCountryState {
    std::uint32_t id = 0;
    std::string key;
    std::string name_key;
    std::string school;
    std::string culture;
    bool sword_reserve_morale = false;
    bool hill_infantry_speed = false;
    std::uint32_t original_capital = 0;
    bool is_player = false;
    std::int64_t scenario_gold_milli = 0;   // initial posting from the scenario
    std::int64_t scenario_grain_milli = 0;  // initial posting from the scenario
    strategy::AccountId gold_account = 0;
    strategy::AccountId grain_account = 0;
    std::int32_t recruits = 0;
    std::int32_t influence = 0;
    std::int32_t glory = 0;
    std::int32_t tax_rate_bp = 10000;
    bool crisis = false;
    bool next_crisis = false;
    bool eliminated = false;
    std::int32_t negative_streak = 0;
    std::int32_t war_exhaustion = 0;
    std::int32_t pending_military_deaths = 0;
    bool capital_lost_this_season = false;
};

struct CampaignProvinceState {
    std::uint32_t id = 0;
    std::string key;
    std::string name_key;
    std::string terrain;
    std::string culture;
    std::string goods;
    std::uint32_t owner = 0;
    std::uint32_t controller = 0;
    bool fortress = false;
    bool has_walls = false;
    std::vector<std::uint32_t> neighbors;  // sorted
    std::vector<std::string> buildings;
    std::int32_t population = 0;
    std::int32_t loyalty = 0;
    std::int32_t autonomy = 0;
    std::int32_t resilience = 2;
    std::int32_t max_resilience = 2;
    // per-season / accumulated state
    bool famine = false;
    bool besieged = false;
    std::uint32_t conquered_season = 0;
    std::int32_t growth_remainder_milli = 0;
    std::int32_t recruit_remainder_milli = 0;
    std::int64_t tax_remainder = 0;
};

struct CampaignRegimentState {
    std::uint32_t id = 0;
    std::uint32_t army = 0;
    std::string unit_key;
    std::int32_t men = 0;
    std::int32_t experience = 0;
    std::int32_t hunger_remainder_milli = 0;
};

struct CampaignArmyState {
    std::uint32_t id = 0;
    std::uint32_t country = 0;
    std::uint32_t province = 0;
    std::string key;
    std::string name_key;
    bool alive = true;
    bool supplied = true;       // fixed for the current season at P0
    bool next_supplied = true;  // written in P6, promoted at the next P0
    std::int64_t baggage_milli = 0;  // mirror of the baggage Ledger account
    strategy::AccountId baggage_account = 0;
    bool retreated_this_season = false;
    bool fought_this_season = false;
    bool has_order = false;
    bool siege = true;
    std::int32_t priority = 0;
    std::vector<std::uint32_t> path;
    std::uint32_t path_index = 0;
    std::int32_t move_points_left = 4;
    bool order_done = true;
};

struct CampaignWarState {
    bool active = true;
    std::uint32_t started_season = 1;
    std::uint32_t ended_season = 0;
    std::uint32_t truce_until = 0;
    std::int32_t score = 0;           // player perspective, -100..+100
    std::int32_t battle_balance = 0;  // player perspective, capped at +-20
};

struct CampaignVictoryRules {
    std::uint32_t player_country = 1;
    std::uint32_t seasons = 16;
    std::uint32_t original_capital = 0;
    std::vector<std::uint32_t> fortresses;
    std::uint32_t fortresses_needed = 0;
    bool require_original_capital = true;
};

struct CampaignPendingEvent {
    bool active = false;
    std::string event_key;
    std::int32_t chosen = -1;
};

struct Campaign::Impl {
    std::uint64_t seed = 0;
    std::uint32_t season = 1;
    std::uint32_t seasons_total = 16;
    std::uint32_t player_country = 1;
    std::uint32_t winner_country = 0;
    bool finished = false;
    std::string end_reason;
    SeasonStage stage = SeasonStage::Planning;

    std::vector<CampaignUnitType> unit_types;  // sorted by key
    std::vector<CampaignCountryState> countries;
    std::vector<CampaignProvinceState> provinces;
    std::vector<CampaignRegimentState> regiments;  // sorted by id
    std::vector<CampaignArmyState> armies;         // sorted by id
    std::set<std::pair<std::uint32_t, std::uint32_t>> river_edges;
    CampaignWarState war;
    CampaignVictoryRules victory;
    std::vector<EventDef> events;  // sorted by key (copy of the enabled packages' events)
    EventState event_state;
    CampaignPendingEvent pending_event;

    strategy::Ledger ledger;
    strategy::World world;
    graph::Graph graph;
    std::vector<strategy::EncounterRequest> pending_encounters;
    std::set<std::uint64_t> applied_encounters;
    std::vector<std::string> log;

    // --- lookups ---
    CampaignCountryState& country(std::uint32_t id);
    const CampaignCountryState& country(std::uint32_t id) const;
    CampaignProvinceState& province(std::uint32_t id);
    const CampaignProvinceState& province(std::uint32_t id) const;
    CampaignArmyState* army(std::uint32_t id);
    const CampaignArmyState* army(std::uint32_t id) const;
    CampaignRegimentState* regiment(std::uint32_t id);
    const CampaignRegimentState* regiment(std::uint32_t id) const;
    const CampaignUnitType* unit(const std::string& key) const;
    const EventDef* event(const std::string& key) const;

    // --- rules helpers (campaign.cpp) ---
    int terrain_cost(const std::string& terrain) const;
    bool is_winter() const;
    bool is_autumn() const;
    bool is_spring() const;
    std::int32_t move_cost(std::uint32_t from, std::uint32_t to) const;
    bool at_war(std::uint32_t a, std::uint32_t b) const;
    bool hostile_land(const CampaignArmyState& a, std::uint32_t province_id) const;
    bool has_building(const CampaignProvinceState& p, const char* building) const;
    std::uint32_t effective_capital(std::uint32_t country_id) const;
    std::int32_t gold_milli(std::uint32_t country_id) const;
    std::int64_t grain_milli(std::uint32_t country_id) const;
    CountryProjection projection(std::uint32_t country_id) const;
    bool army_alive_check(const CampaignArmyState& a) const;
    std::int32_t army_cavalry_share_bp(const CampaignArmyState& a) const;
    std::int64_t army_strength(const CampaignArmyState& a) const;
    void add_log(std::string entry);
    void setup_accounts_and_initial_posts();
    void open_season();
    void pick_pending_event();
    void plan_ai_orders();
    std::uint32_t other_country(std::uint32_t id) const;

    foundation::Status apply_pending_event();
    foundation::Status step_march();
    void run_siege();
    void run_budget();
    void run_supply();
    void run_recovery();
    void run_politics();
    void run_summary();
    bool in_supply_network(const CampaignArmyState& a) const;
    void distribute_deaths(CampaignCountryState& c, std::int32_t deaths);
    void world_sync();
    CampaignView build_view() const;
    std::uint64_t compute_checksum() const;

    // --- persistence (campaign_io.cpp) ---
    std::vector<std::uint8_t> encode() const;
    static foundation::Result<Campaign> decode(const std::string& scenario_json, std::uint64_t seed,
                                               const std::vector<EventDef>& events,
                                               const std::vector<std::uint8_t>& bytes);

    // workers used by accept_battle (battle_rules side)
    bool retreat_army(CampaignArmyState& a, std::uint32_t battle_province);
};

}  // namespace sim::imperium
