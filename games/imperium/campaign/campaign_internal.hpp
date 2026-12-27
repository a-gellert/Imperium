#pragma once
// Internal state of the small campaign and helpers shared by campaign.cpp (rules) and
// campaign_io.cpp (snapshot section). Not part of the public contract.

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign.hpp"
#include "foundation/rng.hpp"
#include "graph/graph.hpp"
#include "scenario/events_runtime.hpp"
#include "strategy/ledger.hpp"
#include "strategy/world.hpp"

namespace sim::imperium {

constexpr std::uint32_t kEndlessSeasons = 1000000;  // seasons_total of a campaign that is played on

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
    // Qualities in battle; the defaults are neutral (engine/tactics RegimentSpec).
    std::int64_t armour_milli = 0, pierce_milli = 0;
    std::int32_t charge_pct = 0, mass = 0, discipline = 50, stamina = 100, agility = 100;
    std::int32_t rough_pct = 0;   // attack and defence in hills, mountains and forests
    std::int32_t siege = 0;       // counts as so many more regiments under the walls
    // Who can raise it and where; without "needs" the rules of the short scenarios apply.
    bool needs = false;
    std::vector<std::string> cultures;  // own culture of the state, empty = any
    std::vector<std::string> countries; // or these states by name
    std::vector<std::string> regions;   // culture of the city
    std::string need_building;
    std::int32_t need_level = 1;
    std::string need_reform, need_goods;
    std::uint32_t seasons = 1;
    std::string replaces;               // the common troops these cultures have it instead of
    bool mercenary = false;             // no recruits, not replenished, leaves a bankrupt state
    std::string via;                    // mercenaries: culture through which they are hired, besides any port
    std::int32_t experience = 0;
    std::int32_t levy() const { return mercenary ? 0 : men; }  // recruits it takes
    bool raised_by(const std::string& country, const std::string& culture) const;  // is it their kind of troops at all
};

// The three arms of an army; elephants, engines and engineers belong to none of them.
enum { kFoot = 0, kMissile = 1, kHorse = 2, kArmCount = 3 };
int arm_of(const CampaignUnitType& u);  // -1 = none
int arm_from(const std::string& name);  // foot, missile, horse

// --- realm layer (scenario "realm", campaign_realm.cpp) ---
enum class RealmEffect : int {
    Gold = 0, Grain, Loyalty, Growth, Prosperity, Defence, RecruitXp, Faith, Research, Influence, Piety, Trade,
    TaxPct, RecruitsPct, Tolerance, BuildDiscount, RecruitDiscount, UpkeepDiscount, Morale,
    FootXp, HorseXp, FootDiscount, HorseDiscount,  // of new regiments: all who go on foot, all who ride
};
constexpr int kRealmEffectCount = 23;
using RealmEffects = std::array<std::int32_t, kRealmEffectCount>;
RealmEffects& operator+=(RealmEffects& a, const RealmEffects& b);
const char* realm_effect_name(int index);

struct RealmLevel {
    std::int64_t cost_milli = 0;
    std::int64_t upkeep_milli = 0;
    std::uint32_t seasons = 1;
    std::int32_t population = 0;  // requirements
    std::string reform;
    std::string goods;
    RealmEffects effects{};
};
struct RealmChain {
    std::string key;
    std::string group;  // only one building of a group per city ("temple")
    bool coast = false;
    int arm = -1;       // whose troops are trained here: a people without a gift for them builds it no higher (RealmMuster)
    std::vector<RealmLevel> levels;
};
struct RealmReform {
    std::string key;
    std::string pair;   // of all the reforms with the same mark only one can be adopted, "" = nothing stands against it
    std::vector<std::string> cultures, countries;  // whose custom it is, both empty = anybody's
    std::int32_t cost = 0;
    std::vector<std::string> requires_reforms;
    RealmEffects effects{};
};
struct RealmGod {
    std::string key;
    std::string temple;  // building chain
    RealmEffects rite{};
};
// How a people fights: the arms it is good at and those it has no gift for.
struct RealmMuster {
    std::string key;
    std::vector<std::string> cultures, countries;           // a country named here comes before its culture
    std::array<std::int32_t, kArmCount> skill{3, 3, 3};     // 1..5
    std::array<std::int32_t, kArmCount> mix{50, 30, 20};    // how the AI composes its armies, %
    std::vector<std::string> reforms;                       // what the AI of this people adopts first
};
// How hard the game is for the player: lasting effects on his country and on all the others.
struct RealmDifficulty {
    RealmEffects player{}, others{};
    std::int32_t caution = 100;    // % of the usual superiority a neighbour wants before it attacks the player
    std::int64_t gold_milli = 0;   // added to the player's treasury at the start
};
struct CampaignRealm {
    bool enabled = false;
    RealmDifficulty difficulty;
    std::vector<RealmChain> chains;
    std::vector<RealmReform> reforms;
    std::vector<RealmGod> gods;
    std::vector<RealmMuster> musters;                              // empty = all peoples fight alike
    std::array<std::int32_t, 5> muster_cost{100, 100, 100, 100, 100};  // % of the price, by skill
    std::array<std::int32_t, 5> muster_xp{};                       // experience of new regiments
    std::array<std::int32_t, 5> muster_level{5, 5, 5, 5, 5};       // how high the school of the arm can be built
    std::vector<std::string> traditions;
    std::map<std::string, int> culture_tradition;
    std::vector<std::pair<std::string, RealmEffects>> goods;
    std::vector<std::pair<std::int32_t, std::int32_t>> slots;  // population -> building slots, ascending
    std::int32_t research_base = 3;
    std::int32_t trade_base = 2, trade_cap = 6;
    std::int32_t piety_start = 30, piety_decay = 2, piety_gain_cap = 8, piety_high = 60, piety_low = 10;
    std::int32_t rite_piety = 20;
    std::int64_t rite_gold_milli = 25000;
    std::uint32_t rite_seasons = 4;
    // Long campaigns: money and grain in heaps melt away, reforms grow dearer, wishes grow too.
    std::int32_t hoard_from = 0, hoard_loss_pct = 0;     // gold; 0 = never
    std::int32_t granary_from = 0, granary_loss_pct = 0;  // grain
    std::int32_t reform_step_pct = 0;                    // dearer per adopted reform
    std::int32_t expectation_step = 12;
    // The market (block "market"): what cities earn on their goods at prices that follow scarcity, wars
    // and shocks. Without the block goods only give their effects.
    bool market = false;
    std::vector<std::int64_t> goods_price;         // milli-gold for the work of 10 000 people, parallel to goods
    std::vector<std::int32_t> goods_war;           // % dearer per war fought in the world
    std::int32_t market_step = 10;                 // price moves by at most this much a season
    std::int32_t monopoly_share = 50, monopoly_pct = 50;
    std::int64_t export_milli = 0;                 // per good the trade partner does not have
    std::uint32_t shock_seasons = 0;               // a new shortage or glut this often, 0 = never
    std::int32_t shock_pct = 40;

    const RealmChain* chain(const std::string& key) const;
    const RealmReform* reform(const std::string& key) const;
    const RealmGod* god(const std::string& key) const;
    int tradition_of(const std::string& culture) const;
};
struct RealmBudget {
    std::int64_t taxes = 0, industry = 0, trade = 0;           // gold in
    std::int64_t administration = 0, buildings = 0, army = 0;  // gold out
    std::int64_t harvest = 0, cities = 0, rations = 0;         // grain
    std::int64_t waste = 0, spoiled = 0;                       // embezzled gold, rotten grain
    std::int64_t goods = 0, loans = 0;                         // sold goods, payments to creditors
    std::int64_t tribute = 0;                                  // from vassals (+) or to the overlord (-)
    std::int64_t fleet = 0;                                    // upkeep of the ships
    std::int64_t research = 0, influence = 0, piety = 0;
    std::vector<std::int64_t> city_gold, city_grain;  // by province id
    std::int64_t gold() const { return taxes + industry + goods + trade - administration - buildings - army - waste - loans - fleet + tribute; }
    std::int64_t grain() const { return harvest - cities - rations - spoiled; }
};

// --- politics (scenario "politics", campaign_politics.cpp; needs the realm layer) ---
enum { kCommand = 0, kStewardship = 1, kZeal = 2, kCharm = 3, kSkillCount = 4 };
int skill_from(const std::string& name);         // -1 = unknown
const char* skill_name(int index);
const char* claim_grade(std::int32_t claim);     // weak, normal, strong
enum class Office : std::uint8_t { None = 0, Ruler, Treasurer, Priest, Envoy, General, Governor };
const char* office_name(Office o);
bool office_from(const std::string& name, Office& out);

// What events, demands and ambitions change; the names are in campaign_politics.cpp.
enum class PolOut : int {
    Gold = 0, Grain, Concord, Influence, Piety, Glory, Recruits, Favour, Rivals, HouseInfluence,
    Loyalty, CityLoyalty, Prosperity, CityProsperity, ReformPoints, Command, Death,
    Relation, Authority, Exhaustion, Ships,  // relation: with the other country of the event
};
constexpr int kPolOutcomeCount = 21;
using PolOutcome = std::array<std::int32_t, kPolOutcomeCount>;
const char* pol_outcome_name(int index);

// What a commander gives to his army (campaign_leaders.cpp); all but Morale, Discipline, Siege and March in %.
enum class WarEffect : int {
    Morale = 0, Infantry, Cavalry, Missiles, Defence, Charge, Discipline, Speed, Stamina, Rough, Siege, March, Supply, Losses, Experience,
};
constexpr int kWarEffectCount = 15;
using WarEffects = std::array<std::int32_t, kWarEffectCount>;
WarEffects& operator+=(WarEffects& a, const WarEffects& b);
const char* war_effect_name(int index);

// A rare gift that shows only in power (campaign_gifts.cpp). It is a trait like the others, but nobody is born with it.
struct PolGift {
    bool given = false;
    std::int32_t chance = 0;       // per mille, whenever a new man comes to power
    std::int32_t small = 40;       // % of it in a small state
    std::int32_t oldest = 40;      // years: later it is too late for great deeds
    std::string style;             // how the AI rules with it, "" = as before
    std::int32_t will = 90;        // ambition of the ruler
    // For everybody, the player included.
    std::int32_t dread = 0;        // enemies are so much more ready to give up
    std::int32_t price_pct = 100;  // what a captured city costs in a peace
    std::int32_t mercy = 0;        // loyalty of conquered cities on top of the usual
    std::int32_t weary = 2;        // a point of war exhaustion every so many turns
    std::int32_t fear_pct = 100;   // of the fear his conquests spread
    std::int32_t vassal = 0;       // small states submit so much more readily
    std::int32_t truce = 0;        // turns of truce after his wars, 0 = the usual
    std::int32_t guard = 0;        // regiments and gold that wait for him when his gift is revealed
    std::int32_t purse = 0;
    std::int32_t walls = 0;        // more damage to the walls every turn of a real siege
    std::int32_t empire = 0;       // with its capital taken and its army below this % of his, a realm yields whole
    std::int32_t surrender = 0;    // enemy cities next to a taken one that open their gates
    std::int32_t spoils = 0;       // gold for 1000 inhabitants of every city taken
    std::int32_t levy = 0;         // regiments of the beaten that join him with every city ceded
    std::int32_t unity = 0;        // % of the discord of a wide state that his name stills
    std::int32_t legacy = 0;       // concord lost when he dies; his generals may divide the realm
    // Only for the AI.
    std::int32_t attack_pct = 100, war_pct = 100, army_pct = 100, wars = 0, relation = 0, exhaustion = 0;
    std::int32_t intrigue = 0;     // an intrigue every so many turns, 0 = never
    std::int32_t bribe = 0;        // cities up to this loyalty can be bought
};

struct PolTrait {
    std::string key;
    PolGift gift;
    std::array<std::int32_t, kSkillCount> skills{};
    RealmEffects effects{};  // while ruling or sitting in the council
    WarEffects war{};        // while leading an army
    std::string on;          // the deed that may earn it, "" = born with
    std::int32_t chance = 0;
    std::vector<std::string> bars;  // traits it does not go with
    // Of a ruler: weight of his word, how neighbours like him, how readily he attacks (%).
    std::int32_t authority = 0, relations = 0, boldness = 0;
};
struct PolLeaders {  // scenario "politics.leaders"
    bool enabled = false;
    std::int32_t authority_base = 25, authority_start = 30;
    std::int32_t ruler_morale = 4;  // of the army the ruler leads himself
};
struct PolGovernment {
    std::string key;
    std::uint32_t term = 0;  // seasons between elections, 0 = for life
    bool hereditary = false;
    std::int32_t ruler_voice = 100;  // % of its influence the ruling house has in a vote
    std::int32_t people_voice = 0;   // votes of the assembly
    RealmEffects effects{};
};
struct PolPrivilege {
    std::string key;
    std::int32_t influence = 0, favour = 0;  // of the house that holds it
    RealmEffects effects{};
};
// A law: one of its options is always in force. The options of the constitution are governments.
struct PolLawOption {
    std::string key;
    std::vector<std::int32_t> likes, dislikes;  // interests
    RealmEffects effects{};
};
struct PolLaw {
    std::string key;
    bool constitution = false;
    std::int32_t influence = 4;      // price of a bill
    std::int32_t majority = 50;      // % of the votes cast it must exceed
    std::vector<PolLawOption> options;
};
struct PolGoal {  // a demand of a house or a grand ambition
    std::string key;
    std::string type;
    std::string param;
    std::vector<std::string> list;
    std::int32_t count = 1;
    bool relative = false;                // count more than there is now
    std::int32_t interest = -1;           // demands: which houses ask for it
    std::vector<std::string> countries;   // ambitions: whose; empty = anybody's
    PolOutcome reward{};
};
struct PolEvent {
    std::string key;
    std::uint32_t weight = 1;
    std::uint32_t min_season = 2;
    std::int32_t concord_min = 0, concord_max = 100;
    std::int32_t favour_min = 0, favour_max = 100;
    int war = 0;  // 1 only at war, 2 only in peace
    bool person = false;
    std::vector<std::string> governments;
    // Stories of single powers: whose they are (keys, or by culture), told once, until when, and with whom.
    std::vector<std::string> countries, cultures;
    bool once = false;
    std::uint32_t max_season = 0;  // 0 = always
    std::string with;              // the other country: it must be alive
    int with_war = 0;              // 1 only at war with it, 2 only at peace
    std::vector<PolOutcome> choices;
    std::vector<std::string> next;           // per choice: the event it leads to, "" = none
    std::vector<std::uint32_t> after;        // seasons until then
};
// Wide states in discord fall apart (scenario "politics.schism", campaign_schism.cpp).
struct PolSchism {
    std::int32_t cities = 0;    // from this size, 0 = never
    std::int32_t concord = 35;  // a crown that passes on below this is contested
    std::int32_t chance = 50;   // % that it is
    std::int32_t share = 35;    // % of the cities that leave
};
// Years pass between two campaign years: people are born, grow up and inherit (scenario
// "politics.generations", campaign_generations.cpp).
struct PolGenerations {
    bool enabled = false;
    std::int32_t year = 300;       // of the first turn, before Christ
    std::int32_t years = 4;        // from one spring to the next
    std::int32_t adult = 16;
    std::int32_t birth = 6;        // % a year for a grown person, and for the ruler
    std::int32_t ruler_birth = 12;
    std::int32_t house = 7;        // people of one house at most
    std::int32_t mortality = 10;   // per mille a year at any age, old age apart
    std::int32_t teach_gold = 30;
};
struct CampaignPolitics {
    bool enabled = false;
    PolSchism schism;
    PolGenerations generations;
    std::map<std::string, std::uint32_t> names;  // how many names a culture has
    std::vector<std::string> interests;
    std::vector<RealmEffects> interest_effects;
    std::vector<PolTrait> traits;
    std::vector<PolGovernment> governments;
    std::vector<PolPrivilege> privileges;
    std::vector<PolGoal> demands;
    std::vector<PolGoal> ambitions;
    std::vector<PolEvent> events;
    std::vector<PolLaw> laws;
    std::uint32_t law_cooldown = 10, law_lost_cooldown = 4;
    std::int32_t gift_gold = 10;            // persuading a house: gold for five cities
    std::int32_t pressure_influence = 3;
    std::int32_t loan_base = 0, loan_per_city = 0, loan_interest = 25, loan_favour = 35;  // base 0 = nobody lends
    std::uint32_t loan_seasons = 8;
    std::int32_t concord_start = 55, event_chance = 40, ambition_count = 3;
    std::uint32_t event_cooldown = 14, demand_seasons = 6;
    PolLeaders leaders;

    const PolTrait* trait(const std::string& key) const;
    const PolGovernment* government(const std::string& key) const;
    const PolPrivilege* privilege(const std::string& key) const;
    const PolGoal* demand(const std::string& key) const;
    const PolGoal* ambition(const std::string& key) const;
    const PolEvent* event(const std::string& key) const;
};
// --- diplomacy beyond pairs (scenario "diplomacy", campaign_diplomacy.cpp) ---
struct CampaignDiplomacy {
    bool enabled = false;
    // Fear of a conqueror, 0..100, felt by its neighbours (half as much by the rest).
    std::int32_t threat_city = 12, threat_capital = 8, threat_unjust_war = 15, threat_vassal = 15;
    std::int32_t threat_decay = 2, threat_decay_war = 1;
    std::int32_t giant_pct = 0, giant_step = 2;  // a neighbour this much stronger frightens by itself, 0 = never
    std::int32_t coalition_from = 40, coalition_until = 25, coalition_min = 3, coalition_ratio = 110;
    std::int32_t pact_influence = 3, pact_relation = 0;
    std::uint32_t pact_seasons = 8;
    std::int32_t guarantee_influence = 4;
    std::uint32_t guarantee_seasons = 8;
    std::int64_t gift_gold_milli = 20000, gift_from_milli = 150000;  // at least; the AI gives when it has this much
    std::int32_t gift_pct = 10, gift_relation = 15, gift_calm = 8;
    std::int32_t kin_culture = 0, kin_faith = 0, kin_strangers = 0, kin_government = 0;  // relations by likeness
    std::int32_t vassal_cities = 3, vassal_cost = 70, vassal_tribute_pct = 15;
    std::int32_t vassal_influence = 10, vassal_relation = 50, vassal_ratio = 250;  // the peaceful way
    std::int32_t vassal_glory = 6, vassal_season_glory = 1, vassal_relation_bonus = 10;
    std::int32_t freedom_relation = -30;
    std::int64_t peace_gold_milli = 30000;
    std::int32_t peace_gold_pct = 20, peace_gold_cost = 15;
    // Neutral land is closed to armies without a treaty; 0 seasons = the borders stand open.
    std::int32_t passage_influence = 2, passage_relation = 10;
    std::uint32_t passage_seasons = 0;
    std::int32_t call_influence = 0, call_relation = 20;  // an ally asked into our wars; 0 = cannot be asked
    bool joint_sieges = false;                            // allies count their regiments together under the walls
    // The one who is far ahead in glory is feared by all.
    std::uint32_t leader_from = 0;  // season, 0 = never
    std::int32_t leader_lead = 130, leader_step = 3;
    std::int32_t leader_prize = 0;  // % more glory for land taken from him
    std::int32_t broken_army = 0;   // more willing to give up with less than half of the enemy's soldiers
    bool distant_calm = false;      // a map of the world: conquests frighten only those nearby, and a war of allies far away tires nobody
    std::int32_t held_city = 0;     // every city the enemy holds makes the loser this much more willing to give land away
};
// --- the sea (scenario "naval", campaign_naval.cpp) ---
enum class FleetTask : std::uint8_t { Guard = 0, Blockade, Raid };
const char* fleet_task_name(FleetTask t);
bool fleet_task_from(const std::string& name, FleetTask& out);
struct CampaignNaval {
    bool enabled = false;
    std::set<std::pair<std::uint32_t, std::uint32_t>> lanes;  // crossings between neighbours, a < b
    std::int32_t per_coast = 1, per_port = 2;                 // squadrons a city can keep
    std::int64_t ship_gold_milli = 40000, ship_upkeep_milli = 2000;
    std::uint32_t ship_seasons = 2;
    std::map<std::string, std::int32_t> cultures;               // % of skill at sea
    std::vector<std::pair<std::string, std::int32_t>> reforms;  // and what reforms add
    std::int32_t landing_ratio = 150;  // a fleet so much stronger (%) closes the crossing
    std::int32_t control_ratio = 130;  // and so much stronger blockades
    std::int32_t guard_pct = 15;       // advantage at one's own shores
    std::int32_t sortie_pct = 60;      // from this share of the enemy's strength the harbour fleet comes out
    std::int32_t catch_pct = 60;       // chance to catch a raider
    std::int32_t loss_pct = 45;
    std::int32_t battle_glory = 3, war_points = 6;
    std::int64_t raid_gold_milli = 6000;  // per squadron
    std::int32_t blockade_pct = 50;       // of the sea trade that is lost
    std::int32_t siege_pct = 60;          // strength of a siege while the city is fed from the sea
};
// --- storming cities (scenario "assault", campaign_assault.cpp) ---
struct CampaignAssault {
    bool enabled = false;
    std::string foot, missiles;                    // unit types of the citizens under arms
    std::int32_t base = 1, people = 15000, most = 5;  // regiments: base + one for so many people, and walls
    std::int32_t ai_ratio = 220;                   // % of the garrison's strength at which the AI storms a city of the player, 0 = never
    std::int64_t gate_work = 600, gate_step = 120;      // thousands of blows, and more for every level of the walls
    std::int64_t wall_work = 8000, wall_step = 2000;    // weight of shot
    std::int64_t tower_power_milli = 4000, tower_step_milli = 800;
    std::int32_t city_ammo = 3;                    // marksmen of a besieged city have so many times the missiles
    std::int32_t ai_sally = 70;                    // % of the besiegers' strength at which a city of the AI makes a sally against the player, 0 = never
    // plunder of a captured city
    std::int64_t sack_gold_milli = 5000;           // for 1000 inhabitants of ordinary wealth, 0 = nobody plunders
    std::int32_t sack_people = 15, sack_prosperity = 30, sack_loyalty = 20;  // % of the people, points, points
    std::int32_t sack_fear = 8, sack_relation = -25;  // of the robbed; of their kinsmen half as much
};
struct CampaignPact {
    std::uint32_t a = 0, b = 0, until_season = 0;  // a < b
};
struct CampaignGuarantee {
    std::uint32_t by = 0, of = 0, until_season = 0;
};
struct CampaignPerson {
    std::uint32_t id = 0;
    std::uint32_t country = 0;
    std::uint32_t house = 0;  // index in the country's list
    std::uint32_t name = 0;   // index into the culture's list of names (modulo its length)
    std::int32_t age = 0;     // seasons
    std::array<std::int32_t, kSkillCount> skills{};
    std::string trait;                // born with
    std::vector<std::string> earned;  // in order
    Office office = Office::None;
    std::uint32_t target = 0;  // army of a general, province of a governor
    std::int32_t victories = 0;
    // generations
    std::uint32_t parent = 0, parent_name = 0;  // the parent may be dead by now
    bool barred = false;                        // disinherited
    std::int32_t teaching = -1;                 // the skill a child is taught, -1 = none
};
struct CampaignHouse {
    std::string key;
    std::int32_t interest = 0;
    std::int32_t influence = 0;
    std::int32_t favour = 50;
    std::int32_t plot = 0;
    std::vector<std::string> privileges;  // sorted
    std::int64_t loan_milli = 0, loan_payment_milli = 0;  // what the state owes it
    // Who they are (scenario countries[].houses[]); without these fields a house is only its interest.
    RealmEffects perk{};                  // what a contented house gives to the state
    std::uint32_t seat = 0;               // the city of their fathers, province id
    Office claim = Office::None;          // the post they think theirs by right
    std::int32_t rival = -1, kin = -1;    // houses of the same country
    std::int32_t lean = -1;               // the skill they teach their sons
    std::string temper;                   // the trait that runs in the family
    bool dreams = false;
    PolGoal dream;                        // what they have wanted for generations
    bool fulfilled = false;               // and they got it: this is never forgotten
};
struct CampaignBill {
    std::int32_t law = -1, option = 0;    // law -1 = no bill
    std::uint32_t vote_season = 0;        // counted at the end of this season
    std::vector<std::uint8_t> persuaded;  // by house: 0 no, 1 gift, 2 pressure
};
struct CampaignVote {
    std::vector<std::int32_t> scores;     // by house: above zero = for
    std::int32_t people = 0;              // the same for the assembly
    std::int32_t yes = 0, no = 0;
    bool passes = false;
};
struct CampaignPoliticalEvent {
    std::string key;  // "" = nothing happens
    std::uint32_t house = 0, person = 0, city = 0;
    std::int32_t chosen = -1;
};

struct CampaignCountryState {
    std::uint32_t id = 0;
    std::string key;
    std::string name_key;
    std::string school;
    std::string culture;
    std::string ai_style;  // character in force, a key of ai_styles; "" keeps the simple AI
    std::string ai_home;   // the character history gave it (scenario ai_style)
    bool character_known = false;  // not in the save: only the very first choice is silent
    bool sword_reserve_morale = false;
    bool hill_infantry_speed = false;
    std::uint32_t original_capital = 0;
    bool is_player = false;
    std::int32_t start_ruler = -1;  // from the scenario: name of the first ruler (index in the culture's list), -1 = by lot
    std::uint32_t start_ruler_house = 0;
    std::array<std::int32_t, 4> start_ruler_skills{};
    std::string start_ruler_gift;    // a gifted trait he already has
    std::int32_t start_ruler_years = 0;  // 0 = by lot
    bool minor = false;  // a small state: no contender, its capital is an ordinary city; it may rise (CampaignCharacters)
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
    std::int32_t early_victory_streak = 0;  // glory mode: consecutive seasons holding threshold capitals
    std::int32_t war_exhaustion = 0;
    std::int32_t pending_military_deaths = 0;
    bool capital_lost_this_season = false;
    // realm layer
    std::string reform;                // being prepared, "" = none chosen
    std::int32_t reform_points = 0;
    std::vector<std::string> reforms;  // adopted, sorted
    std::int32_t piety = 0;
    std::string rite;                  // god of the rite in force
    std::uint32_t rite_until = 0;      // exclusive
    // politics
    std::string government;
    std::vector<CampaignHouse> houses;
    std::int32_t concord = 0;
    bool has_ruler = false;
    std::uint32_t ruling_house = 0;
    std::uint32_t next_election = 0;   // 0 = the ruler stays for life
    std::int32_t backed_house = -1;
    std::int32_t victories = 0;
    std::uint32_t games_season = 0;
    std::int32_t authority = 0;        // of the ruler, 0..100
    std::uint32_t ruler_army = 0;      // the army he leads himself, 0 = none
    std::uint32_t named_heir = 0;      // against the custom, 0 = the natural heir
    std::uint32_t regent = 0;          // governs for a child on the throne
    std::string demand;                // "" = no house demands anything
    std::uint32_t demand_house = 0;
    std::int32_t demand_goal = 0;
    std::uint32_t demand_until = 0;    // deadline, or when the next demand may come
    std::vector<std::string> ambitions, ambitions_done;
    CampaignPoliticalEvent event;
    std::map<std::string, std::uint32_t> event_ready;
    std::string chain_event;           // the next event of a story
    std::uint32_t chain_season = 0, chain_house = 0, chain_person = 0, chain_city = 0;
    std::vector<std::int32_t> laws;    // option in force, by law
    std::vector<std::uint32_t> law_ready;  // season from which it may be put to the vote again
    CampaignBill bill;
    // diplomacy
    std::uint32_t overlord = 0;            // 0 = independent
    std::uint32_t vassal_since = 0;
    std::uint32_t coalition = 0;           // the country it stands against together with others
    // the sea
    std::int32_t ships = 0, ships_building = 0;
    std::uint32_t ships_left = 0;
    FleetTask fleet_task = FleetTask::Guard;
    std::uint32_t fleet_target = 0;
    std::uint32_t blockaded_by = 0;
    // schisms
    bool reserve = false;    // a flag for rebels: without cities at the start
    bool contested = false;  // the crown passed on after a death this season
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
    // P7 queues (one construction and one recruitment slot per city).
    std::string build_type;   // "" when idle
    std::uint32_t build_left = 0;
    std::string recruit_unit; // "" when idle
    std::uint32_t recruit_left = 0;
    std::uint32_t recruit_country = 0;  // who pays / receives the recruits on cancel
    std::int64_t recruit_cost_gold_milli = 0;  // gold paid at order time (spring discount included)
    // realm layer
    bool coast = false;                          // scenario data
    std::map<std::string, std::int32_t> levels;  // building levels; a missing entry means level 1
    std::int64_t build_cost_milli = 0;           // gold paid for the construction in progress
    std::int32_t prosperity = 90;                // % of the tax base
    std::int32_t policy = 0;                     // 0 scenario default, 1 self-rule, 2 ordinary, 3 direct
    std::uint32_t policy_season = 0;
    std::int32_t unrest = 0;                     // seasons in a row below 25 loyalty
    std::vector<std::int32_t> faith;             // share of each tradition, sums to 100
    // assaults
    std::int32_t works = 0;          // what the besiegers have built: 1 ladders and a ram, 2 a tower, 3 two towers
    std::uint32_t works_by = 0;
    std::int32_t garrison_pct = 100;
    bool storm = false;              // the player storms it this turn
    bool stormed = false;            // done for this turn
    bool sally = false;              // the player's garrison goes out this turn
    bool sallied = false;
    std::uint32_t spoils = 0;        // the player who has just taken it may plunder it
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
    std::uint32_t a = 1;              // lower country id; score is from a's perspective
    std::uint32_t b = 2;
    bool active = true;
    std::uint32_t started_season = 1;
    std::uint32_t ended_season = 0;
    std::uint32_t truce_until = 0;
    std::int32_t score = 0;           // a perspective, -100..+100
    std::int32_t battle_balance = 0;  // a perspective, capped at +-20
    std::uint32_t demand_season = 0;  // when the AI announced its peace terms to the player, 0 = no demand
};

struct CampaignRelationEffect {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::int32_t value = 0;
    std::uint32_t start_season = 0;
    std::uint32_t until_season = 0;  // [start, until)
    std::string kind;                // embassy, violation
};

struct CampaignTradeState {
    std::uint32_t buyer = 0;
    std::uint32_t seller = 0;
    std::int64_t gold_per_season_milli = 0;
    std::uint32_t start_season = 0;
    std::uint32_t end_season = 0;  // exclusive
    bool active = true;
    bool paid = false;             // at least one successful payment (import access)
    std::uint32_t last_paid_season = 0;
    std::int32_t blocked_seasons = 0;
};

struct CampaignClaimState {
    std::uint32_t country = 0;
    std::uint32_t province = 0;
    std::uint32_t started_season = 0;
    std::uint32_t active_from_season = 0;
    std::uint32_t until_season = 0;  // exclusive
};

struct CampaignVictoryRules {
    std::uint32_t player_country = 1;
    std::uint32_t seasons = 16;
    std::uint32_t original_capital = 0;
    std::vector<std::uint32_t> fortresses;
    std::uint32_t fortresses_needed = 0;
    bool require_original_capital = true;
    std::string mode = "objectives";  // "objectives" (short scenario) or "glory" (regional slice)
};

// Extra glory for deeds (victory.glory in the scenario); without the block only the GDD §02
// scoring every fourth season applies.
struct CampaignGloryRules {
    bool enabled = false;
    std::int32_t battle = 0;          // field victory over at least battle_min_men
    std::int32_t outnumbered = 0;     // extra when the beaten side was a quarter stronger
    std::int32_t battle_min_men = 0;
    std::int32_t city = 0;            // enemy city taken by siege
    std::int32_t capital = 0;         // the same for a regional capital
    std::int32_t annexed_city = 0;    // land kept in a peace treaty
    std::int32_t annexed_capital = 0;
    std::int32_t great_work = 0;       // a building raised to its third level (realm layer)
    std::int32_t flourishing_max = 0;  // every fourth season: 1 per city at flourishing_from, up to this
    std::int32_t flourishing_from = 110;
    std::int32_t trades_max = 3;       // every fourth season: 1 per paid trade agreement, up to this
    std::int32_t stable = 2;           // every fourth season: for three loyal cities and more
    std::int32_t conquest = 0;         // every fourth season: per city held above the number at the start
    std::int32_t conquest_max = 0;     // ... up to this
    std::int32_t great_works_max = 0;  // only so many great works count, 0 = all
    std::uint32_t early_capitals = 0;  // capitals to win before the end; 0 = two thirds of them
    std::uint32_t early_seasons = 8;   // ... held for so many seasons in a row
};

// How an AI country rules. All numbers come from the scenario's ai_styles.
struct CampaignAiStyle {
    std::string key;
    std::int32_t attack_ratio = 120;            // own strength in % of the defenders' to attack
    std::int32_t war_ratio = 140;               // own strength in % of the victim's to declare war
    std::int32_t war_relation = 0;              // no war above this relation
    std::int32_t max_wars = 1;
    std::int32_t war_exhaustion_limit = 2;      // no new war above this exhaustion
    std::int32_t opportunism = 0;               // % off the strength of a country already at war
    std::int32_t peace_exhaustion = 3;          // ready for a compromise from here
    std::int32_t garrison = 0;                  // % of strength that never leaves for conquest
    std::int32_t capital_value = 20;            // appeal of an enemy capital
    std::int32_t weak_value = 0;                // appeal of an open, undefended city
    std::int32_t regiments_per_province = 130;  // ×100
    std::int32_t gold_reserve = 15;
    std::int32_t siege_train = 0;               // regiments of engineers and engines it keeps
    std::int32_t trades = 0;
    std::int32_t alliances = 0;
    std::int32_t fleet = 60;                    // % of what its harbours can keep
    bool fleet_raids = false;                   // raids a stronger enemy at sea
    std::int32_t pacts = 0;                     // non-aggression pacts it keeps
    bool vassals = false;                       // prefers vassals to small conquests
    bool guarantees = false;
    bool careful = false;                       // starts no wars while the neighbours are afraid
    bool embassies = false;
    bool claims = false;
    bool sacks = false;                         // plunders the cities it takes
    bool wits = false;                              // presses a won war, buys peace in a lost one, spends idle gold and influence, fights by the make-up of the armies
    bool tall = false;                          // raise great buildings before spreading small ones
    std::uint8_t battle = 0;                    // tactic, same codes as battle_stance
    std::vector<std::string> build;
    std::vector<std::string> units;
    std::vector<std::string> reforms;  // realm layer: order of preference
    std::string god;                   // whose rites are held
    std::vector<std::pair<std::int32_t, std::int32_t>> laws;  // politics: wanted (law, option), most wanted first
    // which rulers rule like this: points for skills above 3, for traits, for the interest of the house
    std::array<std::int32_t, 4> taste_skills{};
    std::vector<std::pair<std::string, std::int32_t>> taste_traits;
    std::int32_t taste_interest = -1;
};

// What makes a side ready to give up, point by point (CampaignWarView::yields is the sum, 0..100).
struct PeaceMood {
    std::int32_t weariness = 0, defeats = 0, cities = 0, strength = 0, dread = 0;
    std::int32_t sum() const { return std::max(0, std::min(100, weariness + defeats + cities + strength + dread)); }
};

// Characters of the AI powers (scenario "ai_character"): drawn anew for every ruler, by weights. Without
// the block every country keeps the style of the scenario for the whole game.
struct CampaignCharacters {
    bool enabled = false;
    std::int32_t home = 40;          // weight of the historical style
    std::int32_t lot = 10;           // weight of every style, whoever rules
    std::int32_t ruler = 100;        // % of what the person of the ruler adds
    std::int32_t settled = 30;       // the present style, where rulers are elected and power does not depend on one man
    std::int32_t rise_cities = 4;    // a small state with so many cities is a great power
    std::int32_t minor_ambition = 55;  // from this ambition of its ruler a small state starts wars
    std::int32_t drive = 0;            // wars are fought for more than one city: so many turns longer
};

struct CampaignPendingEvent {
    bool active = false;
    std::string event_key;
    std::int32_t chosen = -1;
};

// One P1 Planning draft. Charging and effects are deferred to P2 (GDD §03): the draft is
// validated against the projected state when submitted and replayed in submission order.
struct CampaignPendingOrder {
    enum class Kind : std::uint8_t {
        OrderBuild = 1,
        OrderRecruit = 2,
        CancelBuild = 3,
        CancelRecruit = 4,
        SetClaim = 5,
        DeclareWar = 6,
        Embassy = 7,
        ProposeTrade = 8,
        ProposeAlliance = 9,
        ProposePeace = 10,
        SetTax = 11,
        SetPolicy = 12,
        SetReform = 13,
        HoldRite = 14,
        Raze = 15,
        Appoint = 16,          // number: person, text: office, enemy: army or province
        GrantPrivilege = 17,   // number: house, text: privilege
        RevokePrivilege = 18,
        BackHouse = 19,        // number: house
        HoldGames = 20,
        Marriage = 21,         // enemy: country
        ProposeLaw = 22,       // text: law, number: option
        Persuade = 23,         // number: house, enemy: 1 gift, 2 pressure
        TakeLoan = 24,         // number: house
        RepayLoan = 25,
        RepudiateLoan = 26,
        SendGift = 27,         // enemy: country, for all below
        ProposePact = 28,
        Guarantee = 29,
        OfferVassal = 30,
        ReleaseVassal = 31,
        JoinCoalition = 32,
        LeaveCoalition = 33,
        BuildShips = 34,       // number: squadrons
        ScrapShips = 35,
        FleetTask = 36,        // text: task, enemy: target (0 for guard)
        ProposePassage = 37,   // enemy: country
        CallAlly = 38,
        NameHeir = 39,         // number: person, for the three below
        Disinherit = 40,
        TeachHeir = 41,        // text: skill
        Disband = 42,          // number: regiment
    };
    static constexpr std::uint8_t kLastKind = 42;
    Kind kind = Kind::OrderBuild;
    std::uint32_t province = 0;
    std::uint32_t enemy = 0;
    std::string text;        // building key or unit key
    std::int32_t number = 0; // gold per season (trade); peace: 0 as above, 1 gold, 2 submission
    bool cede = false;       // peace terms
};

struct Campaign::Impl {
    std::uint64_t seed = 0;
    std::uint32_t season = 1;
    std::uint32_t seasons_total = 16;
    std::uint32_t player_country = 1;
    std::uint32_t winner_country = 0;
    bool finished = false;
    // The winner is written down once, at the end; a running campaign that has one is being played on.
    bool played_on() const { return !finished && winner_country != 0; }
    void next_season();
    std::string end_reason;
    SeasonStage stage = SeasonStage::Planning;

    std::vector<CampaignUnitType> unit_types;  // sorted by key
    std::vector<CampaignCountryState> countries;
    std::vector<CampaignProvinceState> provinces;
    std::vector<CampaignRegimentState> regiments;  // sorted by id
    std::vector<CampaignArmyState> armies;         // sorted by id
    std::set<std::pair<std::uint32_t, std::uint32_t>> river_edges;
    std::vector<CampaignWarState> wars;  // sorted by (a, b) pair
    CampaignVictoryRules victory;
    CampaignGloryRules glory;
    std::vector<std::int32_t> start_cities;  // by country: cities in the scenario, for glory.conquest
    CampaignRealm realm;
    CampaignPolitics politics;
    CampaignDiplomacy diplomacy;
    CampaignNaval naval;
    CampaignAssault assault;
    std::vector<std::int32_t> threat;    // fear of country b felt by a: (a-1)*n + (b-1)
    std::vector<CampaignPact> pacts;            // sorted
    std::vector<CampaignGuarantee> guarantees;  // sorted
    std::vector<CampaignPact> passages;         // sorted; both sides may cross
    std::vector<std::int32_t> prices;    // % of the usual price, by good (market)
    std::vector<CampaignPerson> people;  // in order of appearance
    std::uint32_t next_person_id = 1;
    std::map<std::string, std::uint32_t> merc_ready;  // "rome:base:cretan_archers" -> season from which the band serves this country again
    std::vector<CampaignAiStyle> ai_styles;
    CampaignCharacters characters;
    std::uint32_t truce_seasons = 8;     // after a peace treaty (GDD §08); short scenarios may use less
    std::int64_t grain_price_milli = 0;  // gold per grain bought when the granary runs dry, 0 = no market
    bool autoplay = false;    // balance runs: the player's country is ruled by its ai_style too
    bool ai_develop = false;  // scenario flag: AI builds and recruits (off keeps stage-4 behavior)
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::int32_t> base_relations;
    std::vector<CampaignRelationEffect> relation_effects;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> alliances;  // sorted pairs
    std::vector<CampaignTradeState> trades;
    std::vector<CampaignClaimState> claims;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> last_embassy;
    std::uint32_t next_army_id = 1;
    std::uint32_t next_regiment_id = 1;
    std::vector<EventDef> events;  // sorted by key (copy of the enabled packages' events)
    EventState event_state;
    CampaignPendingEvent pending_event;
    std::vector<CampaignPendingOrder> pending_orders;  // P1 drafts, applied in P2 in submission order
    // Player's tactic for the pending battle (0 standard, 1 attack, 2 hold, 3 flank, 4 generals); set by
    // deploy or commit_plan, used by build_battle for the player's own regiments, cleared by accept_battle.
    std::uint8_t battle_stance = 0;
    std::string battle_plan;  // orders of single regiments on top of the tactic, see set_battle_plan
    bool old_battle_rules = false;  // this battle was begun by a save older than the extended battle rules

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
    CampaignWarState* find_war(std::uint32_t a, std::uint32_t b);
    const CampaignWarState* find_war(std::uint32_t a, std::uint32_t b) const;
    CampaignWarState& ensure_war(std::uint32_t a, std::uint32_t b);
    bool at_war(std::uint32_t a, std::uint32_t b) const;
    bool truce_active(std::uint32_t a, std::uint32_t b) const;
    bool hostile_land(const CampaignArmyState& a, std::uint32_t province_id) const;
    bool has_building(const CampaignProvinceState& p, const char* building) const;
    bool allied(std::uint32_t a, std::uint32_t b) const;
    std::vector<std::uint32_t> allies_of(std::uint32_t country_id) const;
    std::int32_t relation_value(std::uint32_t a, std::uint32_t b) const;
    void add_relation_effect(std::uint32_t a, std::uint32_t b, std::int32_t value, const std::string& kind,
                             std::uint32_t start, std::uint32_t until);
    void remove_relation_effects(std::uint32_t a, std::uint32_t b, const std::string& kind);
    CampaignTradeState* find_trade(std::uint32_t a, std::uint32_t b);
    const CampaignTradeState* find_trade(std::uint32_t a, std::uint32_t b) const;
    void cancel_trade(CampaignTradeState& trade, bool violation);
    bool trade_route_exists(std::uint32_t buyer, std::uint32_t seller) const;
    bool has_good_access(std::uint32_t country_id, const std::string& good) const;
    bool has_active_claim(std::uint32_t country_id, std::uint32_t province_id) const;
    // Great rulers and regiments sent home (campaign_gifts.cpp).
    const PolGift* gift_of_person(const CampaignPerson& p) const;
    const PolGift* gift_of(std::uint32_t country_id) const;
    void reveal_gift(CampaignCountryState& c);
    void run_ai_intrigue(std::uint32_t cid, const CampaignAiStyle& style);
    void run_ai_disband(std::uint32_t cid);
    bool opening_gates = false;  // only while open_gates runs
    void open_gates(std::uint32_t cid, const CampaignProvinceState& taken, std::uint32_t enemy);
    void take_spoils(std::uint32_t cid, const CampaignProvinceState& p);
    std::uint32_t place_regiment(std::uint32_t cid, std::uint32_t province_id, const CampaignUnitType& u, std::int32_t experience);
    void levy_plain(std::uint32_t cid, std::uint32_t province_id, std::int32_t number);
    void raise_beaten(std::uint32_t cid, const CampaignProvinceState& p);
    foundation::Status exec_disband(std::uint32_t actor, std::uint32_t regiment_id);
    std::int32_t city_price(std::uint32_t winner, std::uint32_t province_id) const;  // in a peace treaty
    std::int32_t great_works(std::uint32_t country_id) const;
    bool real_war(const CampaignWarState& w) const;
    std::int32_t claim_cost_against(std::uint32_t country_id, std::uint32_t province_id) const;
    void apply_war_points(std::uint32_t a, std::uint32_t b, std::uint32_t winner, std::int32_t points, bool battle);
    void run_trade_payments();
    void run_queues();
    void plan_ai_development();
    // --- ruling styles (campaign_ai.cpp) ---
    const CampaignAiStyle* style_of(std::uint32_t country_id) const;
    CampaignAiStyle tempered(const CampaignAiStyle& style, std::uint32_t country_id) const;
    std::int32_t ambition(std::uint32_t country_id) const;  // of the ruler, 0..100
    void choose_character(CampaignCountryState& c);
    void raise_small_states();
    std::int32_t kinship(std::uint32_t a, std::uint32_t b) const;
    std::int64_t country_strength(std::uint32_t country_id) const;
    std::int64_t gold_net_milli(std::uint32_t country_id) const;
    std::int64_t grain_net_milli(std::uint32_t country_id) const;
    std::int64_t building_cost_milli(const std::string& building) const;
    void award_glory(std::uint32_t country_id, std::int32_t points, const std::string& reason, std::uint32_t province_id);
    void plan_styled_orders();
    void plan_country_armies(std::uint32_t cid, const CampaignAiStyle& style);
    void run_ai_policy();
    void run_ai_peace();
    void run_ai_war(std::uint32_t cid, const CampaignAiStyle& style, std::uint32_t roll);
    void run_ai_diplomacy(std::uint32_t cid, const CampaignAiStyle& style);
    void run_ai_economy(std::uint32_t cid, const CampaignAiStyle& style);
    std::int32_t peace_limit(std::uint32_t loser, std::uint32_t winner) const;
    std::vector<std::uint32_t> peace_demands(std::uint32_t winner, std::uint32_t loser) const;
    PeaceMood peace_mood(std::uint32_t loser, std::uint32_t winner) const;
    bool losing_war(std::uint32_t loser, std::uint32_t winner) const;
    void conclude_peace(std::uint32_t winner, std::uint32_t loser, const std::vector<std::uint32_t>& ceded);
    // Treaty effects shared by the player's and the AI's peace (campaign_rules.cpp).
    void cede_province(std::uint32_t province_id, std::uint32_t to);
    void transfer_city(CampaignProvinceState& p, std::uint32_t to);
    // --- realm layer (campaign_realm.cpp) ---
    std::int32_t building_level(const CampaignProvinceState& p, const std::string& key) const;
    std::int32_t city_slots(const CampaignProvinceState& p) const;
    RealmEffects country_effects(std::uint32_t country_id) const;
    RealmEffects building_effects(const CampaignProvinceState& p) const;
    RealmEffects city_effects(const CampaignProvinceState& p, const RealmEffects& of_country) const;
    std::int32_t city_effect(const CampaignProvinceState& p, RealmEffect e) const;
    RealmBudget realm_budget(std::uint32_t country_id) const;
    void run_realm_budget();
    void run_realm_growth(CampaignCountryState& c);
    void run_realm_politics(const CampaignCountryState& c);
    std::vector<std::pair<std::string, std::int32_t>> loyalty_parts(const CampaignProvinceState& p, const RealmEffects& of_country) const;
    std::int32_t prosperity_target(const CampaignProvinceState& p, const RealmEffects& of_country) const;
    void uprising(CampaignProvinceState& p);
    void refresh_defence(CampaignProvinceState& p);
    std::int64_t realm_build_cost(const CampaignProvinceState& p, const std::string& key) const;  // next level, 0 = none
    void finish_realm_building(CampaignProvinceState& p, const std::string& building);
    foundation::Status exec_realm_build(std::uint32_t actor, std::uint32_t province_id, const std::string& building);
    foundation::Status exec_raze(std::uint32_t actor, std::uint32_t province_id, const std::string& building);
    foundation::Status exec_set_tax(std::uint32_t actor, std::int32_t rate_bp);
    foundation::Status exec_set_policy(std::uint32_t actor, std::uint32_t province_id, std::int32_t policy);
    foundation::Status exec_set_reform(std::uint32_t actor, const std::string& key);
    foundation::Status exec_hold_rite(std::uint32_t actor, const std::string& key);
    std::int32_t reform_cost(const CampaignCountryState& c, const RealmReform& r) const;
    bool has_reform(const CampaignCountryState& c, const std::string& any_of) const;     // "a" or "a|b"
    bool reform_ours(const CampaignCountryState& c, const RealmReform& r) const;          // not a custom of other peoples
    bool reform_settled(const CampaignCountryState& c, const std::string& key) const;    // it or its opposite is adopted
    const RealmReform* reform_against(const CampaignCountryState& c, const RealmReform& r) const;  // the adopted opposite
    // How the peoples fight: prices and training of new regiments.
    const RealmMuster* muster_of(std::uint32_t country_id) const;
    std::int32_t arm_skill(std::uint32_t country_id, int arm) const;
    std::int32_t school_limit(std::uint32_t country_id, const RealmChain& chain) const;
    std::int64_t recruit_cost(std::uint32_t actor, const CampaignProvinceState& p, const CampaignUnitType& u) const;
    std::int32_t recruit_experience(std::uint32_t country_id, const CampaignProvinceState& p, const CampaignUnitType& u) const;
    // The market.
    int goods_index(const std::string& key) const;
    std::int64_t goods_output(const CampaignProvinceState& p) const;  // people at work
    std::int32_t price_target(std::size_t good) const;
    std::int32_t market_shock(std::size_t good, std::uint32_t at_season) const;
    std::uint32_t market_leader(std::size_t good, std::int32_t& share) const;  // 0 = nobody sells it
    std::int64_t trade_gain(std::uint32_t country_id, std::uint32_t partner, std::int32_t trade_effect) const;
    void run_market();
    // --- politics (campaign_politics.cpp) ---
    CampaignPerson* person(std::uint32_t id);
    const CampaignPerson* person(std::uint32_t id) const;
    const CampaignPerson* holder(std::uint32_t country_id, Office office, std::uint32_t target) const;
    std::int32_t skill(const CampaignPerson& p, int which) const;
    void add_person(std::uint32_t country_id, std::uint32_t house, std::int32_t age, foundation::Rng& rng);
    void remove_person(std::uint32_t id, const std::string& why);
    void setup_politics();
    RealmEffects politics_effects(const CampaignCountryState& c) const;
    // Leaders and troops (campaign_leaders.cpp).
    std::vector<const PolTrait*> traits_of(const CampaignPerson& p) const;
    void earn_trait(std::uint32_t person_id, const std::string& moment);
    void run_traits(const CampaignCountryState& c);
    const CampaignPerson* commander(std::uint32_t army_id, std::uint32_t country_id) const;
    WarEffects person_war(const CampaignPerson& p) const;
    WarEffects army_war(const CampaignArmyState& a) const;
    std::int32_t march_points(const CampaignArmyState& a) const;
    std::int64_t ration(const CampaignArmyState& a, const CampaignUnitType& u) const;
    std::int64_t command_worth(const CampaignPerson& p) const;
    RealmEffects ruler_effects(const CampaignCountryState& c) const;
    std::vector<std::pair<std::string, std::int32_t>> authority_parts(const CampaignCountryState& c) const;
    void change_authority(std::uint32_t country_id, std::int32_t delta, const char* why);
    void new_ruler_authority(CampaignCountryState& c);
    void run_authority(CampaignCountryState& c);
    std::int32_t ruler_fame(std::uint32_t country_id) const;
    std::int32_t ruler_boldness(std::uint32_t country_id) const;
    std::string national_unit(std::uint32_t country_id, const std::string& unit_key) const;
    bool mercenary_offer(std::uint32_t actor, const CampaignUnitType& u) const;
    foundation::Status can_raise(std::uint32_t actor, const CampaignProvinceState& p, const CampaignUnitType& u) const;
    void dismiss_mercenaries(const CampaignCountryState& c);
    // After a death: the heir (0 = nobody inherits) and the strength of his claim.
    void choose_ruler(CampaignCountryState& c, bool after_death, std::uint32_t heir = 0, std::int32_t claim = 0);
    // Generations (campaign_generations.cpp).
    std::int32_t calendar_year() const;  // before Christ, negative = after Christ, 0 = the scenario does not say
    bool minor(const CampaignPerson& p) const;
    const CampaignPerson* reigning(std::uint32_t country_id) const;
    bool regency(std::uint32_t country_id) const;
    std::int64_t merit(const CampaignPerson& p) const;
    void add_child(std::uint32_t parent_id, std::int32_t age, foundation::Rng& rng);
    void setup_generations(const CampaignCountryState& c);
    std::int32_t house_size(std::uint32_t cid, std::uint32_t house) const;
    void run_generations(CampaignCountryState& c);
    void run_regency(CampaignCountryState& c);
    std::uint32_t natural_heir(const CampaignCountryState& c) const;
    std::uint32_t heir_of(const CampaignCountryState& c) const;
    std::vector<std::pair<std::string, std::int32_t>> claim_parts(const CampaignCountryState& c, std::uint32_t heir) const;
    std::int32_t heir_claim(const CampaignCountryState& c, std::uint32_t heir) const;
    foundation::Status exec_name_heir(std::uint32_t actor, std::uint32_t person_id);
    foundation::Status exec_disinherit(std::uint32_t actor, std::uint32_t person_id);
    foundation::Status exec_teach(std::uint32_t actor, std::uint32_t person_id, const std::string& skill_name);
    void run_ai_generations(std::uint32_t cid, const CampaignAiStyle& style);
    void fill_offices(std::uint32_t cid, bool all);
    std::int32_t goal_progress(const CampaignCountryState& c, const PolGoal& g) const;
    void refill_ambitions(CampaignCountryState& c);
    void apply_outcome(CampaignCountryState& c, const PolOutcome& o, std::uint32_t house, std::uint32_t person_id, std::uint32_t city,
                       std::uint32_t with = 0);
    std::uint32_t country_by_key(const std::string& key) const;  // 0 = none
    std::int64_t outcome_gold(const CampaignCountryState& c, const PolOutcome& o) const;
    bool outcome_affordable(const CampaignCountryState& c, const PolOutcome& o) const;
    bool pick_political_event(CampaignCountryState& c);
    void resolve_political_event(CampaignCountryState& c, std::size_t choice);
    void ai_political_event(CampaignCountryState& c);
    std::vector<std::pair<std::string, std::int32_t>> house_mood(const CampaignCountryState& c, std::uint32_t h) const;  // where its favour is heading: the sum
    int house_claim(const CampaignCountryState& c, std::uint32_t h) const;  // the post it claims: 1 its own man holds it, -1 a man of the rival
    bool house_content(const CampaignHouse& h) const;
    void run_dreams(CampaignCountryState& c);
    void run_political_season(CampaignCountryState& c);
    void run_demand(CampaignCountryState& c, foundation::Rng& rng);
    void civil_strife(CampaignCountryState& c, std::uint32_t h);
    void politics_after_battle(const std::vector<std::uint32_t>& winners, const std::vector<std::uint32_t>& losers, std::uint32_t encounter,
                               bool outnumbered, std::uint32_t battle_province);
    std::int64_t games_cost(const CampaignCountryState& c) const;
    foundation::Status exec_appoint(std::uint32_t actor, std::uint32_t person_id, const std::string& office, std::uint32_t target);
    foundation::Status exec_privilege(std::uint32_t actor, std::uint32_t house, const std::string& key, bool grant);
    foundation::Status exec_back_house(std::uint32_t actor, std::uint32_t house);
    foundation::Status exec_hold_games(std::uint32_t actor);
    foundation::Status exec_marriage(std::uint32_t actor, std::uint32_t other);
    // Laws and loans (campaign_laws.cpp).
    void setup_laws();
    CampaignVote law_vote(const CampaignCountryState& c, std::int32_t law, std::int32_t option, const std::vector<std::uint8_t>& persuaded) const;
    std::int32_t law_content(const CampaignCountryState& c, std::int32_t interest) const;
    std::int64_t gift_cost(const CampaignCountryState& c, std::uint32_t house) const;
    std::int64_t loan_offer(const CampaignCountryState& c, std::uint32_t house) const;
    void run_bill(CampaignCountryState& c);
    void run_loans(CampaignCountryState& c);
    void run_ai_laws(std::uint32_t cid, const CampaignAiStyle& style);
    std::int32_t law_wish(const CampaignCountryState& c, const CampaignAiStyle& style, std::int32_t law, std::int32_t option) const;
    foundation::Status exec_propose_law(std::uint32_t actor, const std::string& law, std::int32_t option);
    foundation::Status exec_persuade(std::uint32_t actor, std::uint32_t house, std::uint32_t means);
    foundation::Status exec_take_loan(std::uint32_t actor, std::uint32_t house);
    foundation::Status exec_repay_loan(std::uint32_t actor, std::uint32_t house, bool repudiate);
    void run_ai_politics(std::uint32_t cid, const CampaignAiStyle& style);
    void run_ai_realm(std::uint32_t cid, const CampaignAiStyle& style);
    void run_ai_realm_building(std::uint32_t cid, const CampaignAiStyle& style);
    std::array<int, kArmCount> arms_under_flag(std::uint32_t cid) const;  // regiments by arm, those in training too
    int scarce_arm(std::uint32_t cid, const std::array<int, kArmCount>& have, unsigned tried) const;
    std::vector<const CampaignUnitType*> own_troops(std::uint32_t cid, int arm) const;  // the best first
    std::string field_unit(std::uint32_t cid, std::size_t index) const;  // a sudden army in the custom of the people, "" = no custom
    void end_war(std::uint32_t a, std::uint32_t b);
    // --- schisms (campaign_schism.cpp) ---
    std::uint32_t rebel_flag(std::uint32_t cid, const std::string& culture) const;
    std::int32_t break_away(std::uint32_t cid, std::uint32_t house);  // cities lost, 0 = the state holds
    void contested_succession(CampaignCountryState& c);
    // --- the sea (campaign_naval.cpp) ---
    std::int32_t ship_places(std::uint32_t cid) const;
    std::int32_t ship_yards(std::uint32_t cid) const;
    std::int64_t sea_power(std::uint32_t cid) const;
    bool sea_lane(std::uint32_t from, std::uint32_t to) const;
    bool sea_closed(std::uint32_t cid, std::uint32_t from, std::uint32_t to) const;
    void sea_battle(std::uint32_t attacker, std::uint32_t defender, foundation::Rng& rng);
    void run_fleets();
    void run_ai_fleet(std::uint32_t cid, const CampaignAiStyle& style);
    foundation::Status exec_build_ships(std::uint32_t actor, std::int32_t count);
    foundation::Status exec_scrap_ships(std::uint32_t actor, std::int32_t count);
    foundation::Status exec_fleet_task(std::uint32_t actor, const std::string& task, std::uint32_t target);
    // --- diplomacy (campaign_diplomacy.cpp) ---
    std::uint32_t glory_leader() const;  // 0 = nobody is far enough ahead
    bool passage_active(std::uint32_t a, std::uint32_t b) const;
    bool may_enter(std::uint32_t cid, std::uint32_t province_id) const;
    bool border_closed(std::uint32_t cid, std::uint32_t from, std::uint32_t to) const;  // no treaty; leaving is always allowed
    std::vector<std::uint32_t> ally_foes(std::uint32_t actor, std::uint32_t ally) const;  // our enemies the ally could fight
    bool fight_together(std::uint32_t a, std::uint32_t b) const;
    std::int32_t fear(std::uint32_t who, std::uint32_t of) const;
    void change_fear(std::uint32_t who, std::uint32_t of, std::int32_t delta);
    bool borders(std::uint32_t a, std::uint32_t b) const;
    void spread_fear(std::uint32_t aggressor, std::uint32_t victim, std::int32_t points);
    std::int32_t count_cities(std::uint32_t id) const;
    std::vector<std::uint32_t> vassals_of(std::uint32_t id) const;
    std::vector<std::uint32_t> defenders_of(std::uint32_t victim, std::uint32_t attacker) const;
    bool pact_active(std::uint32_t a, std::uint32_t b) const;
    bool holds(std::uint32_t id, const CampaignProvinceState& p) const;
    void start_war(std::uint32_t a, std::uint32_t b);
    void sync_vassal_wars();
    void make_vassal(std::uint32_t lord, std::uint32_t vassal);
    void run_diplomacy_season();
    std::int64_t country_gift(std::uint32_t id) const;
    std::int64_t peace_gold(std::uint32_t loser) const;
    foundation::Status exec_diplomacy(std::uint32_t actor, CampaignPendingOrder::Kind kind, std::uint32_t other);
    std::int32_t common_cause(std::uint32_t a, std::uint32_t b) const;
    bool ai_coalition_war(std::uint32_t cid);
    void run_ai_vassal(std::uint32_t cid);
    void run_ai_treaties(std::uint32_t cid, const CampaignAiStyle& style);
    bool feared_too_much(std::uint32_t cid) const;
    bool can_subjugate(std::uint32_t winner, std::uint32_t loser) const;
    bool lord_decides(std::uint32_t a, std::uint32_t b) const;
    void call_allies_into_war(std::uint32_t defender, std::uint32_t attacker);
    void prune_pending_encounters();
    // --- assaults (campaign_assault.cpp) ---
    std::vector<CampaignRegimentState> garrison_of(const CampaignProvinceState& p) const;
    bool is_assault(const strategy::EncounterRequest& req) const;
    bool may_storm(std::uint32_t cid, const CampaignProvinceState& p, std::vector<std::uint32_t>* who = nullptr) const;
    bool ai_storms(std::uint32_t cid, const CampaignProvinceState& p, const std::vector<std::uint32_t>& who) const;
    bool begin_assault();
    // Side A of a sally are the besiegers too: the request differs in its mark only.
    bool is_sally(const strategy::EncounterRequest& req) const;
    bool may_sally(std::uint32_t cid, const CampaignProvinceState& p, std::vector<std::uint32_t>* whom = nullptr) const;
    bool ai_sallies(const CampaignProvinceState& p, const std::vector<std::uint32_t>& whom) const;
    bool begin_sally();
    void set_the_camp(const strategy::EncounterRequest& req, CampaignBattle& battle) const;
    void push_siege_battle(const CampaignProvinceState& p, std::uint32_t besieger, std::vector<std::uint32_t> armies_of, bool sally);
    std::int64_t sack_gold(const CampaignProvinceState& p) const;
    void sack(CampaignProvinceState& p, std::uint32_t by);
    void set_the_walls(const strategy::EncounterRequest& req, CampaignBattle& battle) const;
    void finish_assault(const strategy::EncounterRequest& req, const std::vector<std::uint32_t>& attackers, const sim::tactics::BattleResult& result);
    void build_siege_works(CampaignProvinceState& p, std::uint32_t besieger);
    void capture_city(CampaignProvinceState& p, std::uint32_t besieger, const std::vector<std::uint32_t>& helpers, const std::map<std::uint32_t, int>& strength_of);
    std::uint32_t effective_capital(std::uint32_t country_id) const;
    std::int32_t gold_milli(std::uint32_t country_id) const;
    std::int64_t grain_milli(std::uint32_t country_id) const;
    CountryProjection projection(std::uint32_t country_id) const;
    bool army_alive_check(const CampaignArmyState& a) const;
    std::int32_t army_cavalry_share_bp(const CampaignArmyState& a) const;
    std::int64_t army_strength(const CampaignArmyState& a) const;
    void add_log(std::string entry);
    // Household entries (rations, replenishment, orders): with ruling styles on, only the player's are kept.
    void add_house_log(std::uint32_t country_id, std::string entry);
    void setup_accounts_and_initial_posts();
    void open_season();
    void pick_pending_event();
    void plan_ai_orders();
    std::uint32_t other_country(std::uint32_t id) const;
    std::vector<std::uint32_t> enemies_of(std::uint32_t country_id) const;

    foundation::Status apply_pending_event();
    // --- Planning draft staging, P2 replay and checksum/view helpers (campaign_stage5.cpp) ---
    foundation::Status stage_pending_order(const CampaignPendingOrder& draft);
    foundation::Status execute_pending_order(const CampaignPendingOrder& draft);
    void replay_pending_drafts();
    void apply_pending_orders();
    std::string pending_order_label(const CampaignPendingOrder& draft) const;
    std::vector<std::string> pending_order_labels() const;
    // Immediate command workers (no Planning stage check): used by validation copies and P2 replay.
    foundation::Status exec_order_build(std::uint32_t actor, std::uint32_t province_id, const std::string& building);
    foundation::Status exec_cancel_build(std::uint32_t province_id);
    foundation::Status exec_order_recruit(std::uint32_t actor, std::uint32_t province_id, const std::string& unit_key);
    foundation::Status exec_cancel_recruit(std::uint32_t province_id);
    foundation::Status exec_set_claim(std::uint32_t actor, std::uint32_t province_id);
    foundation::Status exec_declare_war(std::uint32_t actor, std::uint32_t enemy_id);
    foundation::Status exec_embassy(std::uint32_t actor, std::uint32_t enemy_id);
    foundation::Status exec_propose_trade(std::uint32_t actor, std::uint32_t enemy_id, std::int32_t gold_per_season);
    foundation::Status exec_propose_alliance(std::uint32_t actor, std::uint32_t enemy_id);
    foundation::Status exec_propose_peace(std::uint32_t enemy_id, bool cede, std::uint32_t province_id, std::int32_t terms);

    foundation::Status step_march();
    void run_siege();
    void run_budget();
    void run_supply();
    void buy_missing_grain();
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
