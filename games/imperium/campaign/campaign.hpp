#pragma once
// Small campaign (stage 4 of architecture §15): eight provinces, two countries, one field clash,
// siege and peace treaty; season loop P0-P9 (GDD §03). The campaign owns the world state:
// countries and their Ledger accounts, provinces (owner/controller/siege resilience/population),
// armies with regiments, supply and baggage, war score, peace and truce, event cooldowns.
//
// Battle encounters are deferred: P3 asks StrategyCore for movement and receives frozen encounter
// requests (EncounterResult::Pending). The session builds the tactical battle from the armies
// involved, plays it with TacticsCore, and returns the result through accept_battle(); losses,
// experience, retreat and war score are applied exactly once per encounter.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "foundation/result.hpp"
#include "scenario/events_runtime.hpp"
#include "tactics/battle.hpp"

namespace sim::imperium {

enum class SeasonStage : std::uint8_t {
    Planning = 1,   // P1: draft choices, orders and peace offers
    Diplomacy = 2,  // P2: chosen event effects
    March = 3,      // P3: movement steps and encounters
    Siege = 4,      // P4: sieges and resilience
    Budget = 5,     // P5: taxes, production, administration, upkeep
    Supply = 6,     // P6: rations, baggage, population, growth, recruits
    Recovery = 7,   // P7: replenishment
    Politics = 8,   // P8: loyalty, war exhaustion, crisis
    Summary = 9,    // P9: glory, victory, publish or finish
};

const char* to_string(SeasonStage stage);

// Realm layer: what a country earns and spends in one season (gold and grain in thousandths).
struct CampaignBudgetView {
    std::int64_t taxes = 0, industry = 0, trade = 0, administration = 0, buildings = 0, army = 0, gold = 0;
    std::int64_t harvest = 0, cities = 0, rations = 0, grain = 0;
    std::int64_t research = 0, influence = 0, piety = 0;
    std::int64_t waste = 0, spoiled = 0;
    std::int64_t goods = 0, loans = 0;
    std::int64_t tribute = 0;
    std::int64_t fleet = 0;
};

// The market: one good of the world.
struct CampaignMarketView {
    std::string goods;
    std::int32_t price = 100, target = 100;  // % of the usual price: now and where it is heading
    std::int32_t shock = 0;                  // % of the shortage (+) or glut (-) of these years
    std::int64_t price_milli = 0;            // gold for the work of 10 000 people now
    std::int64_t output = 0;                 // people at work in the whole world
    std::uint32_t leader = 0;                // country with the largest share
    std::int32_t share = 0;                  // of the leader, %
    bool monopoly = false;
};

// Politics: laws and the vote on a bill.
struct CampaignVoteView {
    std::vector<std::int32_t> scores;  // by house, above zero = for
    std::int32_t people = 0;           // the assembly
    std::int32_t yes = 0, no = 0;
    bool passes = false;
};
struct CampaignLawView {
    std::string key;
    std::int32_t option = 0;
    std::uint32_t ready = 0;                // season from which it may be voted on
    std::vector<CampaignVoteView> options;  // forecast by option; only for the player's country
};
struct CampaignBillView {
    std::string law;  // "" = no bill
    std::int32_t option = 0;
    std::uint32_t vote_season = 0;
    std::vector<std::int32_t> persuaded;
    CampaignVoteView vote;
};

// Politics: great houses, their people and the goals of a country.
struct CampaignHouseView {
    std::string key;
    std::string interest;
    std::int32_t influence = 0, favour = 0, plot = 0;
    std::vector<std::string> privileges;
    std::int64_t gift_milli = 0;                                              // price of a gift before a vote
    std::int64_t loan_milli = 0, loan_payment_milli = 0, loan_offer_milli = 0;  // debt to it, what it would lend
    std::uint32_t seat = 0;             // the city of their fathers, province id
    std::int32_t claim = 0;             // the post they claim: 1 theirs, -1 the rival has it
    bool content = false;               // its gift to the state is in force
    bool fulfilled = false;             // the old dream has come true
    std::int32_t dream = 0, dream_goal = 0;  // how far it is; goal 0 = they dream of nothing
    std::vector<std::pair<std::string, std::int32_t>> mood;  // where the favour is heading: the sum; only for the player's country
};
struct CampaignPersonView {
    std::uint32_t id = 0, house = 0, name = 0, target = 0;
    std::int32_t years = 0, victories = 0;
    std::vector<std::int32_t> skills;  // command, stewardship, zeal, charm (with the trait)
    std::string trait, office;
    std::vector<std::string> traits;  // born with, then earned
    // Generations.
    std::uint32_t parent = 0, parent_name = 0;  // 0 = unknown; the parent may be dead
    bool minor = false, barred = false;
    std::string teaching;                       // skill, "" = none
};
struct CampaignGoalView {
    std::string key;
    std::int32_t progress = 0, count = 0;
};

struct CampaignCountryView {
    std::uint32_t id = 0;
    std::string key;
    std::string name_key;
    std::string school;
    std::string culture;
    std::string ai_style;                // character of an AI country, "" when it has none
    std::int32_t ambition = -1;          // of its ruler, 0..100; -1 when characters are fixed
    std::int32_t kinship = 0;            // relations with the player by culture, faith and order
    std::string faith;                   // tradition of its culture
    std::uint32_t original_capital = 0;  // province id
    std::uint32_t capital = 0;           // effective capital (reassigned when occupied)
    bool is_player = false;
    bool minor = false;  // a small state: not for the player, outside the contest for glory until it grows
    bool crisis = false;
    bool eliminated = false;
    std::int64_t gold_milli = 0;
    std::int64_t grain_milli = 0;
    std::int32_t recruits = 0;
    std::int32_t influence = 0;
    std::int32_t glory = 0;
    std::int32_t tax_rate_bp = 10000;
    std::int32_t war_exhaustion = 0;
    std::int32_t negative_streak = 0;
    // realm layer
    std::string reform;
    std::int32_t reform_points = 0;
    std::vector<std::string> reforms;
    std::int32_t piety = 0;
    std::string rite;
    std::uint32_t rite_until = 0;
    std::int32_t build_discount = 0;  // % off every construction
    std::int32_t reform_cost = 0;     // of the reform being prepared
    // politics
    std::string government;
    std::int32_t concord = 0;
    std::uint32_t next_election = 0;
    std::int32_t backed_house = -1;
    std::int64_t games_cost_milli = 0;
    std::uint32_t games_ready = 0;    // season
    std::vector<CampaignHouseView> houses;
    std::vector<CampaignPersonView> people;
    CampaignGoalView demand;          // key "" = none
    std::uint32_t demand_house = 0, demand_until = 0;
    std::vector<CampaignGoalView> ambitions;
    std::vector<std::string> ambitions_done;
    std::vector<CampaignLawView> laws;
    CampaignBillView bill;
    // leaders
    std::int32_t authority = 0;         // of the ruler
    std::vector<std::pair<std::string, std::int32_t>> authority_parts;  // where it is heading: the sum
    std::vector<std::pair<std::string, std::int32_t>> ruler_effects;    // on the state
    std::int32_t ruler_fame = 0;        // among the neighbours
    std::uint32_t ruler_army = 0;       // led by the ruler himself
    std::uint32_t heir = 0;             // of a hereditary ruler, 0 = none
    std::int32_t claim = 0;             // of the heir, 0..100
    std::string claim_grade;            // weak, normal, strong
    std::vector<std::pair<std::string, std::int32_t>> claim_parts;
    bool heir_named = false;            // against the custom
    std::uint32_t regent = 0;           // governs for a child
    std::int64_t trade_value_milli = 0;  // what the player earns (or would earn) a season by trading with it
    // diplomacy
    std::uint32_t overlord = 0;          // 0 = independent
    std::uint32_t coalition = 0;         // stands against this country together with others
    std::int32_t fears_us = 0;           // how much it fears the player, 0..100
    std::int32_t feared = 0;             // how much the player's people fear it
    std::int64_t peace_gold_milli = 0;   // what it would pay for peace
    // the sea
    std::int32_t ships = 0, ships_building = 0, ship_places = 0, ship_yards = 0;
    std::uint32_t ships_left = 0;
    std::int64_t sea_power = 0;          // squadrons with their skill, x10
    std::string fleet_task;              // guard, blockade, raid
    std::uint32_t fleet_target = 0, blockaded_by = 0;
    CampaignBudgetView budget;
};

struct CampaignRegimentView {
    std::uint32_t id = 0;
    std::string unit_key;
    std::int32_t men = 0;
    std::int32_t max_men = 0;
    std::int32_t experience = 0;
};

struct CampaignProvinceView {
    std::uint32_t id = 0;
    std::string key;
    std::string name_key;
    std::string terrain;
    std::string culture;
    std::string goods;
    std::uint32_t owner = 0;
    std::uint32_t controller = 0;
    bool fortress = false;
    bool occupied = false;
    bool has_walls = false;
    bool famine = false;
    bool besieged = false;
    std::int32_t population = 0;
    std::int32_t loyalty = 0;
    std::int32_t autonomy = 0;
    std::int32_t resilience = 0;
    std::int32_t max_resilience = 0;
    std::int32_t growth_remainder_milli = 0;
    std::int32_t recruit_remainder_milli = 0;
    std::string build_queued;   // "", farm, market, barracks, walls, temple
    std::int32_t build_left = 0;
    std::string recruit_queued; // "" or unit key
    std::int32_t recruit_left = 0;
    std::vector<std::string> buildings;
    std::vector<std::uint32_t> neighbors;
    // realm layer
    std::vector<std::int32_t> levels;  // parallel to buildings
    std::int32_t slots = 0;
    bool coast = false;
    std::int32_t prosperity = 0;
    std::int32_t prosperity_target = 0;
    std::int32_t policy = 0;
    std::uint32_t policy_season = 0;
    std::vector<std::int32_t> faith;   // by tradition, in scenario order
    std::vector<std::pair<std::string, std::int32_t>> loyalty_parts;  // change per season
    std::int64_t gold_milli = 0;       // the city's own balance per season
    std::int64_t grain_milli = 0;
    std::vector<std::string> troops;   // player's cities: "unit" that can be raised or "unit|reason|detail"
    std::vector<std::int32_t> troop_gold, troop_xp;  // parallel to it: the price here and now in thousandths, experience of a new regiment
    // assaults
    std::vector<CampaignRegimentView> garrison;  // citizens who will defend the wall
    std::int32_t works = 0;            // of the besiegers: 1 ladders and a ram, 2 a tower, 3 two towers
    std::uint32_t works_by = 0;
    bool can_storm = false;            // the player may order it now
    bool storm = false;                // and has ordered it
    bool can_sally = false;            // the garrison of the player's city may go out against the besiegers
    bool sally = false;
    std::int32_t sack_gold = 0;        // the player has just taken the city and may plunder it for so much gold
};

// Pure P6 population rules (GDD §05), shared by the campaign and its acceptance tests:
// growth +0.3% with a loyal city, -1% under famine; recruits +0.1% of loyal population.
// Both keep fractional remainders in thousandths of a person.
struct GrowthStep {
    std::int32_t population = 0;
    std::int32_t remainder_milli = 0;
};
GrowthStep apply_growth(std::int32_t population, bool famine, std::int32_t remainder_milli);
struct RecruitStep {
    std::int32_t gained = 0;
    std::int32_t remainder_milli = 0;
};
RecruitStep apply_recruit_base(std::int32_t population, std::int32_t remainder_milli);

struct CampaignArmyView {
    std::uint32_t id = 0;
    std::uint32_t country = 0;
    std::uint32_t province = 0;
    std::string key;
    std::string name_key;
    bool alive = true;
    bool supplied = true;
    bool retreated = false;
    bool fought = false;
    bool has_order = false;
    bool siege = true;
    std::int32_t priority = 0;
    std::vector<std::uint32_t> path;
    std::uint32_t path_index = 0;
    std::int32_t move_points_left = 4;
    std::int64_t baggage_grain_milli = 0;
    std::uint32_t commander = 0;       // person, 0 = nobody
    std::vector<CampaignRegimentView> regiments;
};

struct CampaignWarView {
    bool active = true;
    std::uint32_t a = 1;
    std::uint32_t b = 2;
    std::uint32_t started_season = 1;
    std::uint32_t ended_season = 0;
    std::uint32_t truce_until = 0;
    std::int32_t score = 0;          // a's perspective, -100..+100
    std::int32_t battle_balance = 0; // a's perspective, capped at +-20
    // Wars of the player: how ready the enemy is to give up (0..100) and what that is made of.
    bool ours = false;
    std::int32_t yields = 0;
    std::int32_t weariness = 0, defeats = 0, cities = 0, strength = 0, dread = 0;
    std::int32_t price_pct = 100;    // of the usual price of a captured city
    bool white_peace = false;        // peace without gains would be accepted now
    std::uint32_t demand_left = 0;   // turns until the enemy enforces its terms, 0 = no terms announced
    std::vector<std::uint32_t> demands;  // our cities it would take now
};

struct CampaignRelationView {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::int32_t value = 0;
};

struct CampaignAllianceView {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
};

struct CampaignPactView {
    std::uint32_t a = 0, b = 0, until_season = 0;
};

struct CampaignGuaranteeView {
    std::uint32_t by = 0, of = 0, until_season = 0;
};

struct CampaignTradeView {
    std::uint32_t buyer = 0;
    std::uint32_t seller = 0;
    std::int64_t gold_per_season_milli = 0;
    std::uint32_t start_season = 0;
    std::uint32_t end_season = 0;
    bool active = true;
    bool paid = false;
    std::uint32_t last_paid_season = 0;
    std::int32_t blocked_seasons = 0;
};

struct CampaignClaimView {
    std::uint32_t country = 0;
    std::uint32_t province = 0;
    std::uint32_t active_from_season = 0;
    std::uint32_t until_season = 0;
    bool active_now = false;
};

struct CampaignEventView {
    bool pending = false;
    std::string event_key;
    std::string title_key;
    std::uint32_t house = 0, person = 0, city = 0;  // political events: whom and where it concerns
    std::int32_t chosen_choice = -1;
    std::vector<std::string> choice_keys;
    std::vector<bool> choice_available;
};

struct CampaignView {
    bool finished = false;
    bool played_on = false;  // the result is known, the player goes on without a turn limit
    std::uint32_t winner_country = 0;
    std::string end_reason;
    std::uint32_t season = 1;
    std::uint32_t seasons_total = 16;
    std::string season_name;  // spring, summer, autumn, winter
    std::int32_t year = 0;    // before Christ, negative = after Christ, 0 = the scenario has no calendar
    std::int32_t teach_gold = 0;
    SeasonStage stage = SeasonStage::Planning;
    std::uint32_t player_country = 1;
    CampaignEventView event;
    std::vector<CampaignCountryView> countries;  // sorted by id
    std::vector<CampaignProvinceView> provinces; // sorted by id
    std::vector<CampaignArmyView> armies;        // sorted by id (includes dead armies)
    CampaignWarView war;                         // first war involving the player (legacy summary)
    std::vector<CampaignWarView> wars;           // all wars, sorted by (a, b)
    std::vector<CampaignRelationView> relations; // all pairs, sorted by (a, b)
    std::vector<CampaignAllianceView> alliances;
    std::vector<CampaignPactView> pacts;
    std::vector<CampaignGuaranteeView> guarantees;
    std::vector<CampaignPactView> passages;      // armies of both may cross
    bool passage = false, call_ally = false;     // these treaties exist in the rules
    bool naval = false;
    std::int64_t ship_gold_milli = 0, ship_upkeep_milli = 0;
    std::uint32_t ship_seasons = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> closed_lanes;  // crossings the player's armies cannot use now
    bool diplomacy = false;                      // pacts, vassals and coalitions are in the rules
    std::int32_t coalition_from = 0;             // fear that makes a country join a coalition
    std::int64_t gift_milli = 0;                 // the size of a gift from the player
    std::vector<CampaignTradeView> trades;
    std::vector<CampaignClaimView> claims;
    std::vector<CampaignMarketView> market;
    // Planning drafts queued for P2, in submission order (e.g. "order_build:capua:market").
    // The rest of the view is projected as if the drafts had been applied.
    std::vector<std::string> pending_orders;
    // Player's tactic for the pending battle: standard, attack, hold, flank or generals.
    std::string battle_stance = "standard";
    bool battle_orders = false;  // the player has given orders of his own on top of the tactic
    bool assaults = false;            // cities can be stormed
    std::uint32_t battle_city = 0;    // the pending battle is a storm of this city, 0 = a battle in the field
    bool battle_sally = false;        // or rather a sally out of it
    std::uint64_t checksum = 0;
    std::vector<std::string> log;  // recent journal entries, oldest first
};

// What the session needs to start the tactical battle for the front pending encounter.
struct CampaignBattle {
    sim::tactics::BattleSpec spec;
    sim::tactics::BattlePlan plan_a;
    sim::tactics::BattlePlan plan_b;
    std::vector<std::string> variants{"standard"};
    std::map<std::string, std::string> descriptions{{"standard", "Campaign field battle"}};
    std::int32_t player_side = -1;                 // 0 or 1; -1 when the player does not take part
    std::vector<std::uint64_t> player_regiments;   // the player's own: only they take his orders
    std::string enemy_array;                       // how the enemy general has drawn up his army; empty = plain rows
};

class Campaign {
public:
    static foundation::Result<Campaign> create(const std::string& scenario_json, std::uint64_t seed,
                                               const std::vector<EventDef>& events = {});

    Campaign(Campaign&&) noexcept;
    Campaign& operator=(Campaign&&) noexcept;
    ~Campaign();
    Campaign(const Campaign&) = delete;
    Campaign& operator=(const Campaign&) = delete;

    CampaignView view() const;
    // Deep copy of the campaign state (used by Session::preview to validate drafts without side effects).
    foundation::Result<Campaign> clone() const;
    std::uint32_t season() const;
    SeasonStage stage() const;
    bool finished() const;
    bool battle_ready() const;
    // True when the front pending encounter involves the player country (as a lead or ally).
    bool battle_involves_player() const;
    std::uint64_t checksum() const;
    // Effective relation between two countries (base + timed effects + active trade, clamped).
    std::int32_t relation_value(std::uint32_t a, std::uint32_t b) const;
    bool allied(std::uint32_t a, std::uint32_t b) const;

    // --- Planning (P1) commands ---
    foundation::Status set_order(std::uint32_t army_id, const std::vector<std::uint32_t>& path, bool siege,
                                 std::int32_t priority);
    foundation::Status choose_event(std::size_t choice);
    // Storm the besieged city at the end of the turn, or go on waiting.
    foundation::Status storm_city(std::uint32_t province_id, bool on);
    // The garrison of a besieged city goes out at the end of the turn to burn the siege works.
    foundation::Status sally_city(std::uint32_t province_id, bool on);
    // Plunder a city taken last turn: gold now, a ruined and hostile city, frightened neighbours. At once.
    foundation::Status sack_city(std::uint32_t province_id);
    // Freezes orders, generates the AI movement orders and opens P2 (stage becomes Diplomacy).
    foundation::Status commit_orders();
    foundation::Status play_on();  // after the end of the campaign, while the player's state still exists
    // Queues a peace offer with the AI; its effects (and refusal check) apply at P2. A refusal
    // at P2 is logged as a cancelled draft; validation errors are reported immediately.
    foundation::Status propose_peace(bool cede, std::uint32_t province_id);
    // Targets a specific opponent (multi-country scenario); without it the primary enemy is used.
    foundation::Status propose_peace(std::uint32_t enemy_id, bool cede, std::uint32_t province_id);
    // Stage 5 commands.
    foundation::Status order_build(std::uint32_t province_id, const std::string& building);
    foundation::Status order_recruit(std::uint32_t province_id, const std::string& unit_key);
    foundation::Status disband_regiment(std::uint32_t regiment_id);  // at home only; its men may be called up again
    foundation::Status cancel_build(std::uint32_t province_id);
    foundation::Status cancel_recruit(std::uint32_t province_id);
    foundation::Status set_claim(std::uint32_t province_id);
    foundation::Status declare_war(std::uint32_t enemy_id);
    foundation::Status embassy(std::uint32_t enemy_id);
    foundation::Status propose_trade(std::uint32_t enemy_id, std::int32_t gold_per_season);
    foundation::Status propose_alliance(std::uint32_t enemy_id);
    // Diplomacy layer: send_gift, propose_pact, guarantee, offer_vassal, release_vassal,
    // join_coalition, leave_coalition.
    static bool known_diplomacy_order(const std::string& kind);
    foundation::Status diplomacy_order(const std::string& kind, std::uint32_t country_id);
    // Peace for the enemy's gold or for its submission.
    foundation::Status demand_peace(std::uint32_t enemy_id, bool submission);
    // Realm layer.
    foundation::Status set_tax(std::int32_t rate_bp);  // 7500, 10000 or 12500
    foundation::Status set_policy(std::uint32_t province_id, std::int32_t policy);  // 1 self-rule, 2 ordinary, 3 direct
    foundation::Status set_reform(const std::string& reform);
    foundation::Status hold_rite(const std::string& god);
    foundation::Status order_ships(std::int32_t count);  // squadrons; below zero: laid up
    foundation::Status set_fleet_task(const std::string& task, std::uint32_t target);  // guard, blockade or raid
    foundation::Status raze_building(std::uint32_t province_id, const std::string& building);
    // Politics. Offices: treasurer, priest, envoy, general (target: army), governor (target: province), none.
    foundation::Status appoint(std::uint32_t person, const std::string& office, std::uint32_t target);
    foundation::Status set_privilege(std::uint32_t house, const std::string& privilege, bool grant);
    foundation::Status back_house(std::uint32_t house);
    foundation::Status hold_games();
    // Generations: heirs of a hereditary ruler; a child may be taught one of the four skills.
    foundation::Status name_heir(std::uint32_t person);
    foundation::Status disinherit(std::uint32_t person);
    foundation::Status teach_heir(std::uint32_t person, const std::string& skill);
    foundation::Status marriage(std::uint32_t country_id);
    foundation::Status propose_law(const std::string& law, std::int32_t option);
    foundation::Status persuade(std::uint32_t house, bool pressure);
    foundation::Status take_loan(std::uint32_t house);
    foundation::Status repay_loan(std::uint32_t house, bool repudiate);

    // --- Resolving: one elementary step (a stage or one movement step) ---
    foundation::Status advance_work();

    // --- Campaign battle ---
    foundation::Result<CampaignBattle> build_battle() const;
    foundation::Status accept_battle(const sim::tactics::BattleResult& result);
    // Player's tactic for the pending battle (standard, attack, hold, flank); valid only while a
    // battle with the player is pending. The session rebuilds the battle after a change.
    foundation::Status set_battle_stance(const std::string& stance);
    static bool known_battle_stance(const std::string& stance);
    // Orders of the player's regiments on top of the tactic, one record per regiment joined by ';':
    //   "token x_mm y_mm ranks order delay_s condition focus waypoints"
    // ranks 0 normal, 1 wide, 2 deep; order hold|advance|screen|reserve|charge|brace|skirmish|raid (the last
    // three for their own arms only, waypoints with advance and raid); condition for a reserve:
    // - | t30 t45 t60 t90 | line | ally<token> | near<metres>; focus = the enemy to attack or the regiment
    // to screen, 0 = none; waypoints "x,y/x,y" or -. An empty text removes the orders. The command only
    // checks the text; whether the regiments fit on the field is checked by build_battle.
    foundation::Status set_battle_plan(const std::string& plan);
    // Orders during the battle, records joined by ';': "token order focus ranks waypoints", order
    // hold|advance|screen|charge|brace|skirmish|raid|move|withdraw, ranks - or 0..2, waypoints as above.
    static bool parse_battle_orders(const std::string& text, std::vector<sim::tactics::BattleCommand>& out);
    const std::string& battle_plan() const;
    // Lets the generals draw up the player's army when the rules have generals; otherwise the standard tactic.
    foundation::Status let_generals_decide();

    // --- Persistence (binary state section, versioned) ---
    std::vector<std::uint8_t> encode_state() const;
    static foundation::Result<Campaign> decode_state(const std::string& scenario_json, std::uint64_t seed,
                                                     const std::vector<EventDef>& events,
                                                     const std::vector<std::uint8_t>& state);

    struct Impl;  // opaque campaign state (defined in campaign_internal.hpp)

private:
    explicit Campaign(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace sim::imperium
