#include <algorithm>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "campaign/campaign.hpp"
#include "content/json.hpp"
#include "foundation/stable_hash.hpp"
#include "foundation/test.hpp"
#include "scenario/events_runtime.hpp"
#include "scenario/game_content.hpp"
#include "session/session.hpp"

using namespace sim::foundation;
using namespace sim::imperium;
using namespace sim::tactics;

namespace {

std::string read_text(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Runs the remaining season (P2-P9) without a session, playing any campaign battles with the
// standard fixed plans. Returns when the next season opens in Planning or the campaign ends.
bool finish_season(Campaign& c, int* battles = nullptr, bool generals = false) {
    int guard = 0;
    while (!c.finished() && c.stage() != SeasonStage::Planning && guard++ < 500) {
        if (c.battle_ready()) {
            if (generals) (void)c.let_generals_decide();  // as "auto_battle" of the session does
            auto built = c.build_battle();
            if (!built.ok()) return false;
            auto created = Battle::create(built.value().spec, built.value().plan_a, built.value().plan_b);
            if (!created.ok()) return false;
            Battle battle = std::move(created.value());
            battle.run();
            Status st = c.accept_battle(battle.result());
            if (!st.ok()) return false;
            if (battles) ++*battles;
            continue;
        }
        Status st = c.advance_work();
        if (!st.ok()) return false;
    }
    return guard < 500;
}

// Minimal eight-province chain scenario: player owns p1..pOwned, the enemy owns the rest.
// Provinces are 1..8, neighbours form a chain 1-2-...-8.
std::string chain_scenario(int player_provinces, const std::string& player_provinces_json,
                           const std::string& armies_json, const std::string& countries_extra,
                           const std::string& victory, bool war_active, int start_season) {
    // Callers pass the eight per-province JSON objects to keep the fixtures readable.
    return std::string(R"({"format":"imperium_campaign/1","name":"fixture","start_season":)" + std::to_string(start_season) +
                       R"(,"unit_types":{)"
                       R"("base:spearmen":{"men":100,"attack_milli":8000,"defense_milli":10000,"start_morale_milli":60000,"speed_mm_per_tick":65,"traits":["spearmen"],"tactics_role":"spearmen","cost_gold_milli":32000,"upkeep_gold_milli":2000,"grain_milli":1000},)"
                       R"("base:swordsmen":{"men":100,"attack_milli":11000,"defense_milli":9000,"start_morale_milli":65000,"speed_mm_per_tick":75,"traits":[],"tactics_role":"swordsmen","cost_gold_milli":40000,"upkeep_gold_milli":3000,"grain_milli":1000},)"
                       R"("base:slingers":{"men":80,"attack_milli":5000,"defense_milli":4000,"start_morale_milli":45000,"speed_mm_per_tick":85,"traits":["ranged"],"tactics_role":"slingers","volley":{"range_mm":70000,"power_milli":7000,"volleys":10,"interval_ticks":100},"cost_gold_milli":24000,"upkeep_gold_milli":2000,"grain_milli":1000},)"
                       R"("campanian_guard:guard":{"men":100,"attack_milli":8000,"defense_milli":10000,"start_morale_milli":68000,"speed_mm_per_tick":65,"traits":["spearmen"],"tactics_role":"spearmen","cost_gold_milli":42000,"upkeep_gold_milli":3000,"grain_milli":1000}})"
                       R"(,"countries":[{"key":"rome","name_key":"country.rome","school":"base:roman","culture":"latin","capital":"p1","player":true,)") +
           countries_extra +
           R"(},{"key":"samnium","name_key":"country.samnium","school":"base:samnite","culture":"samnite","capital":")" +
           ("p" + std::to_string(player_provinces + 1)) +
           R"(","player":false,"gold":100,"grain":100,"recruits":0,"influence":0,"tax_rate_bp":10000,"hill_infantry_speed":true}],)"
           R"("provinces":[)" +
           player_provinces_json +
           R"(],"armies":)" + armies_json +
           R"(,"war":{"a":"rome","b":"samnium","active":)" + (war_active ? "true" : "false") +
           R"(,"started_season":1},"victory":)" + victory + "}";
}

std::string chain_province(int id, int player_provinces, bool first, const std::string& extra) {
    std::string neighbors;
    if (id > 1) neighbors += "\"p" + std::to_string(id - 1) + "\"";
    if (id < 8) {
        if (!neighbors.empty()) neighbors += ",";
        neighbors += "\"p" + std::to_string(id + 1) + "\"";
    }
    const bool player = id <= player_provinces;
    std::string out;
    if (!first) out += ",";
    out += "{\"key\":\"p" + std::to_string(id) + "\",\"name_key\":\"province.p" + std::to_string(id) +
           "\",\"terrain\":\"plains\",\"culture\":\"" + (player ? "latin" : "samnite") +
           "\",\"owner\":\"" + (player ? "rome" : "samnium") + "\",\"controller\":\"" +
           (player ? "rome" : "samnium") + "\",\"neighbors\":[" + neighbors + "]," + extra + "}";
    return out;
}

// Builds a chain fixture from per-province resource strings: pop/loyalty/autonomy/buildings/goods.
std::string make_chain_fixture(int player_provinces, const std::vector<std::string>& province_resources,
                               const std::string& armies_json, const std::string& countries_extra,
                               const std::string& victory, bool war_active, int start_season = 1) {
    std::string provinces;
    for (int id = 1; id <= 8; ++id) {
        provinces += chain_province(id, player_provinces, id == 1, province_resources[static_cast<std::size_t>(id - 1)]);
    }
    return chain_scenario(player_provinces, provinces, armies_json, countries_extra, victory, war_active, start_season);
}

std::string resource_line(int pop, int loyalty, int autonomy, const std::string& buildings, const std::string& goods = "") {
    return "\"population\":" + std::to_string(pop) + ",\"loyalty\":" + std::to_string(loyalty) +
           ",\"autonomy\":" + std::to_string(autonomy) + ",\"buildings\":[" + buildings + "],\"goods\":\"" + goods +
           "\",\"fortress\":false";
}

std::int32_t view_relation(const CampaignView& v, std::uint32_t a, std::uint32_t b) {
    for (const CampaignRelationView& r : v.relations) {
        if ((r.a == a && r.b == b) || (r.a == b && r.b == a)) return r.value;
    }
    return 0;
}

bool view_allied(const CampaignView& v, std::uint32_t a, std::uint32_t b) {
    for (const CampaignAllianceView& al : v.alliances) {
        if ((al.a == a && al.b == b) || (al.a == b && al.b == a)) return true;
    }
    return false;
}

bool log_contains(const CampaignView& v, const std::string& entry) {
    for (const std::string& line : v.log) {
        if (line == entry) return true;
    }
    return false;
}

}  // namespace

SIM_TEST(campaign_scenario_loads_italy) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json");
    SIM_CHECK(!text.empty());
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    CampaignView v = created.value().view();
    SIM_CHECK(!v.finished);
    SIM_CHECK_EQ(v.season, 1U);
    SIM_CHECK_EQ(v.seasons_total, 16U);
    SIM_CHECK(v.stage == SeasonStage::Planning);
    SIM_CHECK(v.season_name == std::string("spring"));
    SIM_CHECK_EQ(v.player_country, 1U);
    SIM_CHECK(v.countries.size() == 2U && v.provinces.size() == 8U && v.armies.size() == 4U);
    SIM_CHECK_EQ(v.countries[0].gold_milli, 100000LL);
    SIM_CHECK_EQ(v.countries[0].grain_milli, 40000LL);
    SIM_CHECK_EQ(v.countries[0].capital, 1U);         // roma
    SIM_CHECK_EQ(v.countries[1].capital, 6U);         // bovianum
    SIM_CHECK_EQ(v.countries[0].key, std::string("rome"));
    SIM_CHECK_EQ(v.countries[1].key, std::string("samnium"));
    int regiments_rome = 0, regiments_samnium = 0;
    for (const CampaignArmyView& a : v.armies) {
        for (const CampaignRegimentView& r : a.regiments) {
            if (a.country == 1) ++regiments_rome;
            if (a.country == 2) ++regiments_samnium;
            SIM_CHECK(r.men == r.max_men);
        }
    }
    SIM_CHECK_EQ(regiments_rome, 6);
    SIM_CHECK_EQ(regiments_samnium, 6);
    SIM_CHECK(v.war.active && v.war.score == 0);
    SIM_CHECK_EQ(v.provinces[4].key, std::string("beneventum"));
    SIM_CHECK(v.provinces[4].max_resilience == 4);  // walls
    SIM_CHECK(v.provinces[3].max_resilience == 2);  // capua without walls
    SIM_CHECK(!v.event.pending);  // no events without packages
    SIM_CHECK(v.checksum != 0);
}

SIM_TEST(campaign_season_script_is_deterministic) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json");
    std::uint64_t sums[2] = {0, 0};
    for (int run = 0; run < 2; ++run) {
        auto created = Campaign::create(text, 42);
        SIM_CHECK(created.ok());
        Campaign& c = created.value();
        // Season 1: legio_i marches from capua (4) to beneventum (5) and besieges.
        Status order = c.set_order(1, {5}, true, 0);
        SIM_CHECK(order.ok());
        SIM_CHECK(c.commit_orders().ok());
        int battles = 0;
        SIM_CHECK(finish_season(c, &battles));
        SIM_CHECK_EQ(battles, 1);
        CampaignView v = c.view();
        SIM_CHECK_EQ(v.season, 2U);
        SIM_CHECK(v.stage == SeasonStage::Planning);
        SIM_CHECK(v.season_name == std::string("summer"));
        SIM_CHECK(!v.finished);
        SIM_CHECK(v.war.active);
        // Some losses happened in the battle and experience was recorded.
        bool saw_loss = false, saw_exp = false;
        for (const CampaignArmyView& a : v.armies) {
            for (const CampaignRegimentView& r : a.regiments) {
                if (r.men < r.max_men) saw_loss = true;
                if (r.experience > 0) saw_exp = true;
            }
        }
        SIM_CHECK(saw_loss && saw_exp);
        sums[run] = v.checksum;
    }
    SIM_CHECK_EQ(sums[0], sums[1]);
}

SIM_TEST(campaign_budget_matches_gdd_summer_example) {
    // GDD §05: two cities of 20 000 (loyalty 75, autonomy 20), two farms and one market,
    // four swordsmen with full baggage. Summer: +10 gold, 0 grain; grain produced 12.
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(20000, 75, 20, "\"farm\",\"market\"");
    res[1] = resource_line(20000, 75, 20, "\"farm\"");
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":8,"regiments":[)"
        R"({"id":1,"unit":"base:swordsmen","men":100},{"id":2,"unit":"base:swordsmen","men":100},)"
        R"({"id":3,"unit":"base:swordsmen","men":100},{"id":4,"unit":"base:swordsmen","men":100}]}])";
    const std::string extra = R"("gold":0,"grain":0,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false, 2);
    auto created = Campaign::create(text, 7);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    // The fixture starts directly in season 2 (summer).
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK(v.season_name == std::string("summer"));
    const std::int64_t gold_before = v.countries[0].gold_milli;
    const std::int64_t grain_before = v.countries[0].grain_milli;
    SIM_CHECK(c.commit_orders().ok());
    // P2 diplomacy, P3 march (no claims -> Siege), P4 siege -> Budget, P5 budget -> Supply.
    for (int i = 0; i < 4; ++i) SIM_CHECK(c.advance_work().ok());
    v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Supply);
    SIM_CHECK_EQ(v.countries[0].gold_milli - gold_before, 10000LL);  // +10 gold
    SIM_CHECK_EQ(v.countries[0].grain_milli - grain_before, 12000LL); // 12 grain produced
    // P6 supply: civilians eat 8, the army eats 4 -> 0 grain net.
    SIM_CHECK(c.advance_work().ok());
    v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Recovery);
    SIM_CHECK_EQ(v.countries[0].gold_milli - gold_before, 10000LL);
    SIM_CHECK_EQ(v.countries[0].grain_milli - grain_before, 0LL);
    for (std::uint32_t pid = 1; pid <= 2; ++pid) SIM_CHECK(!v.provinces[pid - 1].famine);
}

SIM_TEST(campaign_p6_population_example_matches_gdd) {
    // GDD §05 / architecture §14: 20 000 citizens, 100 military dead, full rations, normal growth,
    // empty reserve -> 19 959 people, 19 recruits, fractional remainders 0.7 and 0.959.
    {
        const GrowthStep g = apply_growth(19900, false, 0);
        SIM_CHECK_EQ(g.population, 19959);
        SIM_CHECK_EQ(g.remainder_milli, 700);
        const RecruitStep r = apply_recruit_base(g.population, 0);
        SIM_CHECK_EQ(r.gained, 19);
        SIM_CHECK_EQ(r.remainder_milli, 959);
    }
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(20000, 70, 0, "");
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":8,"regiments":[)"
        R"({"id":1,"unit":"base:swordsmen","men":100}]},)"
        R"({"key":"host","name_key":"b","country":"samnium","province":"p2","supplied":true,"baggage_grain":8,"regiments":[)"
        R"({"id":2,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":200,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(c.commit_orders().ok());
    // P2 diplomacy -> March, then the march step creates the encounter (AI attacks p1).
    SIM_CHECK(c.advance_work().ok());
    SIM_CHECK(c.advance_work().ok());
    SIM_CHECK(c.battle_ready());
    auto built = c.build_battle();
    SIM_CHECK(built.ok());
    // The AI host is side A (attacker), the player's legion is side B (defender).
    SIM_CHECK_EQ(built.value().spec.regiments.size(), 2U);
    // Craft the battle result: the Roman regiment is destroyed (100 dead), the defender wins.
    BattleResult result;
    result.winner = 1;  // side B (the defender) won
    RegimentOutcome o;
    o.token = 1;
    o.side = Side::B;
    o.initial_men = 100;
    o.dead = 100;
    o.remaining = 0;
    o.status = UnitOutcome::Destroyed;
    result.outcomes.push_back(o);
    SIM_CHECK(c.accept_battle(result).ok());
    // P3 has no more claims -> Siege; then P4 -> Budget, P5 -> Supply, P6 -> Recovery.
    for (int i = 0; i < 4; ++i) SIM_CHECK(c.advance_work().ok());
    const CampaignView v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Recovery);
    SIM_CHECK_EQ(v.provinces[0].population, 19959);
    SIM_CHECK_EQ(v.provinces[0].growth_remainder_milli, 700);
    SIM_CHECK_EQ(v.provinces[0].recruit_remainder_milli, 959);
    SIM_CHECK_EQ(v.countries[0].recruits, 19);
}

SIM_TEST(campaign_event_uses_treasury_and_capital_loyalty) {
    auto game = load_game_content({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(game.ok());
    const std::vector<EventDef>& events = game.value().events.events();
    SIM_CHECK(!events.empty());

    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(10000, 98, 0, "");
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":2,"regiments":[)"
        R"({"id":1,"unit":"campanian_guard:guard","men":100}]}])";
    const std::string extra = R"("gold":15,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, false);

    auto created = Campaign::create(text, 42, events);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    CampaignView v = c.view();
    SIM_CHECK(v.event.pending);
    SIM_CHECK_EQ(v.event.event_key, std::string("campanian_guard:veterans"));
    SIM_CHECK_EQ(v.event.title_key, std::string("campanian_guard.veterans"));
    SIM_CHECK_EQ(v.event.choice_keys.size(), 2U);
    SIM_CHECK(v.event.choice_available[0] && v.event.choice_available[1]);
    SIM_CHECK_EQ(v.countries[0].gold_milli, 15000LL);
    SIM_CHECK_EQ(v.provinces[0].loyalty, 98);
    SIM_CHECK(c.choose_event(0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 applies the chosen branch
    v = c.view();
    SIM_CHECK(!v.event.pending);
    SIM_CHECK_EQ(v.countries[0].gold_milli, 0LL);  // 15 gold spent -> 0 left
    SIM_CHECK_EQ(v.provinces[0].loyalty, 100);     // 98 + 5 capped at 100
    SIM_CHECK(v.stage == SeasonStage::March);
    SIM_CHECK(finish_season(c));
    SIM_CHECK_EQ(c.view().season, 2U);
    // Cooldown 8: fired in season 1, ready again in season 9.
    for (std::uint32_t season = 2; season <= 9; ++season) {
        v = c.view();
        SIM_CHECK_EQ(v.season, season);
        SIM_CHECK_EQ(v.event.pending, season == 9);
        if (season == 9) {
            SIM_CHECK(c.choose_event(1).ok());
            SIM_CHECK(c.commit_orders().ok());
            SIM_CHECK(c.advance_work().ok());
            break;
        }
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
    }
    v = c.view();
    SIM_CHECK(!v.event.pending);

    // 14 gold: paying is unavailable; declining leaves the treasury unchanged.
    const std::string text14 = make_chain_fixture(1, res, armies, R"("gold":14,"grain":100,"recruits":0,"influence":0)",
                                                  victory, false);
    auto c14 = Campaign::create(text14, 42, events);
    SIM_CHECK(c14.ok());
    Campaign& low = c14.value();
    v = low.view();
    SIM_CHECK(v.event.pending && !v.event.choice_available[0] && v.event.choice_available[1]);
    auto refused = low.choose_event(0);
    SIM_CHECK(!refused.ok());
    SIM_CHECK(refused.error().code == ErrorCode::InsufficientResource);
    SIM_CHECK(low.choose_event(1).ok());
    SIM_CHECK(low.commit_orders().ok());
    SIM_CHECK(low.advance_work().ok());
    SIM_CHECK_EQ(low.view().countries[0].gold_milli, 14000LL);
    SIM_CHECK_EQ(low.view().provinces[0].loyalty, 98);
}

SIM_TEST(campaign_siege_takes_city_and_restores_resilience) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":4,"regiments":[)"
        R"({"id":1,"unit":"base:spearmen","men":100},{"id":2,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(c.set_order(1, {2}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 -> P3
    SIM_CHECK(c.advance_work().ok());  // move p1 -> p2, no claims left -> stage Siege
    CampaignView v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Siege);
    SIM_CHECK_EQ(v.armies[0].province, 2U);
    SIM_CHECK_EQ(v.provinces[1].resilience, 2);
    SIM_CHECK(c.advance_work().ok());  // P4: two qualifying regiments -> -1 resilience
    v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Budget);
    SIM_CHECK_EQ(v.provinces[1].resilience, 1);
    SIM_CHECK_EQ(v.provinces[1].controller, 2U);
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK_EQ(v.provinces[1].resilience, 1);
    // Season 2: holding in the province completes the siege; p2 is the enemy capital.
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 -> P3
    SIM_CHECK(c.advance_work().ok());  // no claims -> Siege
    SIM_CHECK(c.advance_work().ok());  // P4: resilience 0 -> capture
    v = c.view();
    SIM_CHECK_EQ(v.provinces[1].controller, 1U);
    SIM_CHECK_EQ(v.provinces[1].owner, 2U);        // owner stays until peace
    SIM_CHECK_EQ(v.provinces[1].resilience, 2);    // restored to max for the next control change
    SIM_CHECK_EQ(v.war.score, 25);                 // enemy capital captured
    SIM_CHECK(v.provinces[1].occupied);
}

SIM_TEST(campaign_unsupplied_army_cannot_besiege) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":false,"baggage_grain":0,"regiments":[)"
        R"({"id":1,"unit":"base:spearmen","men":100},{"id":2,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(c.set_order(1, {2}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());
    SIM_CHECK(c.advance_work().ok());
    SIM_CHECK(c.advance_work().ok());  // P4: no qualifying (hungry) regiments -> +1 capped at max
    const CampaignView v = c.view();
    SIM_CHECK_EQ(v.provinces[1].resilience, 2);
    SIM_CHECK_EQ(v.provinces[1].controller, 2U);
}

SIM_TEST(campaign_supply_s2_hungry_out_of_network) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    // Army starts deep in enemy land (p8), 7 edges from the only own city; empty baggage.
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p8","supplied":true,"baggage_grain":0,"regiments":[)"
        R"({"id":1,"unit":"base:swordsmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(c.view().armies[0].supplied);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 -> P3
    SIM_CHECK(c.advance_work().ok());  // no claims -> Siege
    SIM_CHECK(c.advance_work().ok());  // P4: status of P0 still supplied
    CampaignView v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Budget);
    SIM_CHECK(v.armies[0].supplied);
    SIM_CHECK_EQ(v.provinces[7].resilience, 2);
    SIM_CHECK(v.provinces[7].besieged);
    SIM_CHECK(c.advance_work().ok());  // P5
    SIM_CHECK(c.advance_work().ok());  // P6: empty baggage, no supply path -> 5% attrition, hungry for T+1
    v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Recovery);
    SIM_CHECK_EQ(v.armies[0].regiments[0].men, 95);
    SIM_CHECK_EQ(v.armies[0].baggage_grain_milli, 0LL);
    SIM_CHECK(v.armies[0].supplied);  // current season status fixed at P0
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK(!v.armies[0].supplied);  // penalty from T+1
    SIM_CHECK_EQ(v.armies[0].regiments[0].men, 95);
}

SIM_TEST(campaign_peace_terms_and_truce) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p2","supplied":true,"baggage_grain":8,"regiments":[)"
        R"({"id":1,"unit":"base:spearmen","men":100},{"id":2,"unit":"base:spearmen","men":100},)"
        R"({"id":3,"unit":"base:spearmen","men":100},{"id":4,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    // Season 1: march p2 -> p3 (enemy capital), four regiments capture it in P4.
    SIM_CHECK(c.set_order(1, {3}, true, 0).ok());
    // Ceding an unoccupied province is refused.
    auto not_occupied = c.propose_peace(true, 4);
    SIM_CHECK(!not_occupied.ok());
    SIM_CHECK_EQ(not_occupied.error().key, std::string("province_not_occupied"));
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK_EQ(v.provinces[2].controller, 1U);
    SIM_CHECK_EQ(v.provinces[2].owner, 2U);
    SIM_CHECK_EQ(v.war.score, 25);
    SIM_CHECK_EQ(v.countries[1].war_exhaustion, 1);  // lost its capital
    // Season 2: march p3 -> p4, capture it too (war score +10, exhaustion +1 for even war season).
    SIM_CHECK(c.set_order(1, {4}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.season, 3U);
    SIM_CHECK_EQ(v.provinces[3].controller, 1U);
    SIM_CHECK_EQ(v.war.score, 35);
    SIM_CHECK_EQ(v.countries[1].war_exhaustion, 2);
    // Demand p4: cost 30, AI limit = 2*2 + 35 = 39 -> accepted.
    SIM_CHECK(c.propose_peace(true, 4).ok());
    v = c.view();
    SIM_CHECK(!v.war.active);
    SIM_CHECK_EQ(v.war.ended_season, 3U);
    SIM_CHECK_EQ(v.war.truce_until, 11U);
    SIM_CHECK_EQ(v.provinces[3].owner, 1U);
    SIM_CHECK_EQ(v.provinces[3].controller, 1U);
    SIM_CHECK_EQ(v.provinces[3].loyalty, 35);   // new conquest: loyalty 35, autonomy 40
    SIM_CHECK_EQ(v.provinces[3].autonomy, 40);
    // The unclaimed occupied capital returns to its owner.
    SIM_CHECK_EQ(v.provinces[2].owner, 2U);
    SIM_CHECK_EQ(v.provinces[2].controller, 2U);
    SIM_CHECK_EQ(v.provinces[2].resilience, 2);
    // No new war during the truce (no active war to make peace with).
    auto again = c.propose_peace(false, 0);
    SIM_CHECK(!again.ok());
    SIM_CHECK_EQ(again.error().key, std::string("no_active_war"));

    // White peace at season 1 ends the war and sets the 8-season truce.
    auto c2 = Campaign::create(text, 42);
    SIM_CHECK(c2.ok());
    SIM_CHECK(c2.value().propose_peace(false, 0).ok());
    const CampaignView w = c2.value().view();
    SIM_CHECK(!w.war.active);
    SIM_CHECK_EQ(w.war.truce_until, 9U);
    SIM_CHECK(w.war.score == 0);
}

SIM_TEST(campaign_state_roundtrip_and_corruption) {
    auto game = load_game_content({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(game.ok());
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(10000, 98, 0, "");
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":2,"regiments":[)"
        R"({"id":1,"unit":"campanian_guard:guard","men":100}]}])";
    const std::string extra = R"("gold":15,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42, game.value().events.events());
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(c.choose_event(0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 applied; event cooldown stored
    SIM_CHECK(finish_season(c));       // season 2 opens
    const CampaignView before = c.view();
    const std::vector<std::uint8_t> state = c.encode_state();
    SIM_CHECK(!state.empty());
    auto decoded = Campaign::decode_state(text, 42, game.value().events.events(), state);
    SIM_CHECK(decoded.ok());
    const CampaignView after = decoded.value().view();
    SIM_CHECK_EQ(after.checksum, before.checksum);
    SIM_CHECK_EQ(after.season, before.season);
    SIM_CHECK_EQ(after.countries[0].gold_milli, before.countries[0].gold_milli);
    SIM_CHECK_EQ(after.provinces[0].population, before.provinces[0].population);
    SIM_CHECK_EQ(after.provinces[0].loyalty, before.provinces[0].loyalty);
    SIM_CHECK(!after.event.pending);
    // The cooldown survives: no event until season 9.
    SIM_CHECK(decoded.value().commit_orders().ok());
    SIM_CHECK(finish_season(decoded.value()));
    SIM_CHECK_EQ(decoded.value().view().season, 3U);
    SIM_CHECK(!decoded.value().view().event.pending);
    // Tampered state is refused (state checksum), as is a wrong version.
    std::vector<std::uint8_t> bad = state;
    bad.back() ^= 0x1F;
    SIM_CHECK(!Campaign::decode_state(text, 42, game.value().events.events(), bad).ok());
    std::vector<std::uint8_t> bad_version = state;
    bad_version[0] = 19;
    SIM_CHECK(!Campaign::decode_state(text, 42, game.value().events.events(), bad_version).ok());
}

SIM_TEST(session_campaign_season_matches_direct_and_restores) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json");
    // Reference: the same season driven through the Campaign core directly.
    auto direct = Campaign::create(text, 42);
    SIM_CHECK(direct.ok());
    SIM_CHECK(direct.value().set_order(1, {5}, true, 0).ok());
    SIM_CHECK(direct.value().commit_orders().ok());
    SIM_CHECK(finish_season(direct.value()));
    const CampaignView expected = direct.value().view();
    SIM_CHECK_EQ(expected.season, 2U);

    StartSpec spec;
    spec.session_id = "s1";
    spec.scenario = "italy";
    spec.scenario_json = text;
    spec.seed = 42;
    static const std::vector<EventDef> kNoEvents;
    auto created = Session::create_campaign(spec, kNoEvents);
    SIM_CHECK(created.ok());
    auto session = std::move(created.value());
    View v = session->query().value();
    SIM_CHECK(v.is_campaign);
    SIM_CHECK(v.phase == SessionPhase::Planning);
    SIM_CHECK_EQ(v.revision, 0U);
    SIM_CHECK_EQ(v.season, 1U);
    SIM_CHECK(v.campaign.stage == SeasonStage::Planning);
    SIM_CHECK_EQ(v.campaign.checksum, Campaign::create(text, 42).value().view().checksum);

    auto make_env = [&](const View& view, std::uint32_t rev, const std::string& rid, const std::string& kind,
                        std::map<std::string, std::string> payload = {}) {
        CommandEnvelope e;
        e.session_id = view.session_id;
        e.expected_revision = rev;
        e.request_id = rid;
        e.kind = kind;
        e.payload = std::move(payload);
        return e;
    };
    auto submit_now = [&](Session& s, const std::string& rid, const std::string& kind,
                          std::map<std::string, std::string> payload = {}) {
        const View cur = s.query().value();
        return s.submit(make_env(cur, cur.revision, rid, kind, std::move(payload)));
    };

    // Planning snapshot round-trip.
    auto snap0 = session->snapshot();
    SIM_CHECK(snap0.ok());
    auto restored0 = Session::restore_campaign(snap0.value(), "s1-restored", kNoEvents);
    SIM_CHECK(restored0.ok());
    SIM_CHECK_EQ(restored0.value()->query().value().campaign.checksum, v.campaign.checksum);
    SIM_CHECK_EQ(restored0.value()->query().value().revision, 0U);

    // Wrong phase, validation errors without side effects.
    auto wrong = submit_now(*session, "e1", "accept_report");
    SIM_CHECK(!wrong.ok() && wrong.error().code == ErrorCode::WrongPhase);
    auto bad_order = submit_now(*session, "e2", "set_order", {{"army", "1"}, {"path", "6"}});
    SIM_CHECK(!bad_order.ok());  // capua is not adjacent to bovianum
    SIM_CHECK_EQ(session->query().value().revision, 0U);
    auto bad_event = submit_now(*session, "e3", "choose_event", {{"choice", "0"}});
    SIM_CHECK(!bad_event.ok());  // no pending event

    // Preview forecasts the planning chain without mutating the session.
    {
        auto p_order = session->preview({make_env(v, 0, "pv1", "set_order", {{"army", "1"}, {"path", "5"}}),
                                         make_env(v, 1, "pv2", "commit_orders")});
        SIM_CHECK(p_order.ok());
        SIM_CHECK(p_order.value().ok);
        SIM_CHECK(p_order.value().phase == SessionPhase::Resolving);
        SIM_CHECK_EQ(p_order.value().revision, 2U);
        SIM_CHECK_EQ(session->query().value().revision, 0U);
        SIM_CHECK(session->query().value().phase == SessionPhase::Planning);
        auto p_bad = session->preview({make_env(v, 0, "pv3", "accept_report")});
        SIM_CHECK(p_bad.ok() && !p_bad.value().ok && p_bad.value().error.code == ErrorCode::WrongPhase);
    }

    // Season script: set_order, duplicates/conflicts/stale, commit_orders.
    auto e_order = make_env(v, 0, "q1", "set_order", {{"army", "1"}, {"path", "5"}, {"siege", "1"}, {"priority", "0"}});
    auto r_order = session->submit(e_order);
    SIM_CHECK(r_order.ok());
    SIM_CHECK_EQ(r_order.value().revision, 1U);
    SIM_CHECK(r_order.value().phase == SessionPhase::Planning);
    auto r_dup = session->submit(e_order);
    SIM_CHECK(r_dup.ok() && r_dup.value().duplicate);
    SIM_CHECK_EQ(r_dup.value().revision, 1U);
    SIM_CHECK_EQ(session->query().value().revision, 1U);
    auto conflict_payload = e_order;
    conflict_payload.payload["path"] = "3";
    auto r_conflict = session->submit(conflict_payload);
    SIM_CHECK(!r_conflict.ok() && r_conflict.error().code == ErrorCode::RequestConflict);
    auto r_stale = session->submit(make_env(v, 0, "q-stale", "commit_orders"));
    SIM_CHECK(!r_stale.ok() && r_stale.error().code == ErrorCode::StaleRevision);
    auto r_commit = session->submit(make_env(session->query().value(), 1, "q2", "commit_orders"));
    SIM_CHECK(r_commit.ok());
    SIM_CHECK_EQ(r_commit.value().revision, 2U);
    SIM_CHECK(r_commit.value().phase == SessionPhase::Resolving);
    v = session->query().value();
    SIM_CHECK(v.campaign.stage == SeasonStage::Diplomacy);

    // Advance step by step; snapshot/restore in Deployment, Fighting (tick 1) and Report.
    bool restored_deployment = false, restored_fighting = false, restored_report = false;
    bool duplicate_report_checked = false;
    int guard = 0;
    while (guard++ < 100) {
        v = session->query().value();
        if (v.phase == SessionPhase::Planning) break;
        if (v.phase == SessionPhase::Finished) break;
        if (v.phase == SessionPhase::Deployment) {
            SIM_CHECK_EQ(v.battle_tick, 0);
            auto snap = session->snapshot();
            SIM_CHECK(snap.ok());
            auto restored = Session::restore_campaign(snap.value(), "s1-battle", kNoEvents);
            SIM_CHECK(restored.ok());
            session = std::move(restored.value());
            v = session->query().value();
            SIM_CHECK(v.phase == SessionPhase::Deployment && v.battle_tick == 0);
            restored_deployment = true;
            auto battle_on = submit_now(*session, "b-auto", "auto_battle");
            SIM_CHECK(battle_on.ok());
            SIM_CHECK(battle_on.value().phase == SessionPhase::Fighting);
            continue;
        }
        if (v.phase == SessionPhase::Fighting) {
            auto p = session->advance(1);
            SIM_CHECK(p.ok());
            v = session->query().value();
            if (v.phase == SessionPhase::Fighting) {
                SIM_CHECK_EQ(v.battle_tick, 1);
                Frame f1;
                SIM_CHECK(session->write_frame(f1).ok());
                auto snap = session->snapshot();
                SIM_CHECK(snap.ok());
                auto restored = Session::restore_campaign(snap.value(), "s1-fight", kNoEvents);
                SIM_CHECK(restored.ok());
                session = std::move(restored.value());
                v = session->query().value();
                SIM_CHECK(v.phase == SessionPhase::Fighting && v.battle_tick == 1);
                Frame f2;
                SIM_CHECK(session->write_frame(f2).ok());
                SIM_CHECK_EQ(f2.tick, f1.tick);
                SIM_CHECK_EQ(f2.items.size(), f1.items.size());
                for (std::size_t i = 0; i < f1.items.size() && i < f2.items.size(); ++i) {
                    SIM_CHECK_EQ(f2.items[i].token, f1.items[i].token);
                    SIM_CHECK_EQ(f2.items[i].x_mm, f1.items[i].x_mm);
                    SIM_CHECK_EQ(f2.items[i].y_mm, f1.items[i].y_mm);
                    SIM_CHECK_EQ(f2.items[i].men, f1.items[i].men);
                }
                restored_fighting = true;
            }
            auto adv = session->advance(100000);
            SIM_CHECK(adv.ok());
            v = session->query().value();
            SIM_CHECK(v.phase == SessionPhase::Report);
            SIM_CHECK(v.battle_finished);
            auto snap = session->snapshot();
            SIM_CHECK(snap.ok());
            auto restored = Session::restore_campaign(snap.value(), "s1-report", kNoEvents);
            SIM_CHECK(restored.ok());
            session = std::move(restored.value());
            v = session->query().value();
            SIM_CHECK(v.phase == SessionPhase::Report && v.battle_finished);
            restored_report = true;
            // accept_report applies losses once; an identical repeat returns the stored receipt.
            const std::uint64_t checksum_before = v.campaign.checksum;
            const std::uint32_t rev_before = v.revision;
            auto acc_env = make_env(v, rev_before, "b-accept", "accept_report");
            auto acc = session->submit(acc_env);
            SIM_CHECK(acc.ok());
            SIM_CHECK_EQ(acc.value().revision, rev_before + 1);
            v = session->query().value();
            const std::uint64_t checksum_after = v.campaign.checksum;
            SIM_CHECK(checksum_after != checksum_before);
            auto acc_dup = session->submit(acc_env);
            SIM_CHECK(acc_dup.ok() && acc_dup.value().duplicate);
            SIM_CHECK_EQ(acc_dup.value().revision, rev_before + 1);
            SIM_CHECK_EQ(session->query().value().revision, rev_before + 1);
            SIM_CHECK_EQ(session->query().value().campaign.checksum, checksum_after);
            // A fresh request at the new revision is in the wrong phase (already Resolving).
            auto acc_late = submit_now(*session, "b-late", "accept_report");
            SIM_CHECK(!acc_late.ok() && acc_late.error().code == ErrorCode::WrongPhase);
            duplicate_report_checked = true;
            continue;
        }
        auto p = session->advance(1);
        SIM_CHECK(p.ok());
    }
    SIM_CHECK(restored_deployment && restored_fighting && restored_report && duplicate_report_checked);
    v = session->query().value();
    SIM_CHECK(v.phase == SessionPhase::Planning);
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK_EQ(v.campaign.season, 2U);
    SIM_CHECK(v.campaign.stage == SeasonStage::Planning);
    SIM_CHECK_EQ(v.campaign.checksum, expected.checksum);
    SIM_CHECK_EQ(v.campaign.war.score, expected.war.score);
    SIM_CHECK_EQ(v.campaign.countries[0].gold_milli, expected.countries[0].gold_milli);
    SIM_CHECK_EQ(v.campaign.provinces[0].population, expected.provinces[0].population);
    // Campaign snapshots are refused by the battle-fixture restore entry point.
    auto battle_restore = Session::restore(snap0.value(), "x");
    SIM_CHECK(!battle_restore.ok());
    // A tampered campaign snapshot is refused before creating state.
    std::vector<std::uint8_t> broken = snap0.value();
    broken.back() ^= 0x55;
    SIM_CHECK(!Session::restore_campaign(broken, "y", kNoEvents).ok());
}

SIM_TEST(campaign_s1_hungry_crisis_slingers_start_at_25) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    // Starving slingers (supplied=false at P0) and a country in crisis: base 45 - 15 - 15 = 15,
    // clamped by TacticsCore at init to 25 (GDD §12, §22 S1).
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":false,"baggage_grain":0,"regiments":[)"
        R"({"id":1,"unit":"base:slingers","men":80}]},)"
        R"({"key":"host","name_key":"b","country":"samnium","province":"p2","supplied":true,"baggage_grain":2,"regiments":[)"
        R"({"id":2,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":100,"recruits":0,"influence":0,"crisis":true)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(created.value().view().countries[0].crisis);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 -> P3
    SIM_CHECK(c.advance_work().ok());  // AI host marches p2 -> p1: encounter
    SIM_CHECK(c.battle_ready());
    auto built = c.build_battle();
    SIM_CHECK(built.ok());
    std::int64_t slinger_morale = -1;
    for (const RegimentSpec& rs : built.value().spec.regiments) {
        if (rs.token == 1) slinger_morale = rs.start_morale_milli;
    }
    SIM_CHECK_EQ(slinger_morale, 15000LL);
    auto battle = Battle::create(built.value().spec, built.value().plan_a, built.value().plan_b);
    SIM_CHECK(battle.ok());
    std::int64_t clamped = -1;
    for (std::size_t i = 0; i < battle.value().unit_count(); ++i) {
        if (battle.value().unit_view(i).token == 1) clamped = battle.value().unit_view(i).morale_milli;
    }
    SIM_CHECK_EQ(clamped, 25000LL);
}

SIM_TEST(campaign_s4_reinforcement_wins_and_lifts_the_siege) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[1] = resource_line(1000, 50, 0, "\"walls\"");  // p2 walls -> max resilience 4
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":8,"regiments":[)"
        R"({"id":1,"unit":"base:spearmen","men":100},{"id":2,"unit":"base:spearmen","men":100},)"
        R"({"id":3,"unit":"base:spearmen","men":100},{"id":4,"unit":"base:spearmen","men":100}]},)"
        R"({"key":"host","name_key":"b","country":"samnium","province":"p5","supplied":true,"baggage_grain":2,"regiments":[)"
        R"({"id":11,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":100,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(1, res, armies, extra, victory, true);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    // Season 1: the legion marches p1 -> p2; four supplied regiments reduce walls 4 -> 2.
    SIM_CHECK(c.set_order(1, {2}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK_EQ(v.provinces[1].resilience, 2);
    SIM_CHECK_EQ(v.armies[0].province, 2U);
    SIM_CHECK_EQ(v.armies[1].province, 3U);  // the Samnite reinforcement reached p3 in season 1
    // Season 2: the reinforcement marches p3 -> p2 and fights the besieger in P3.
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 -> P3
    SIM_CHECK(c.advance_work().ok());  // movement step: host p3 -> p2, defender (legion) present
    SIM_CHECK(c.battle_ready());
    auto built = c.build_battle();
    SIM_CHECK(built.ok());
    SIM_CHECK_EQ(built.value().spec.defender_side, 1);
    // Craft the battle: the relieving side (attacker, side A) wins without further losses.
    BattleResult relief;
    relief.winner = 0;
    SIM_CHECK(c.accept_battle(relief).ok());
    v = c.view();
    SIM_CHECK_EQ(v.armies[1].province, 2U);      // host entered p2
    SIM_CHECK_EQ(v.armies[0].province, 1U);      // the defeated legion retreated to p1
    SIM_CHECK(v.armies[0].retreated);
    // P3 done -> Siege; P4 sees no hostile army at p2: resilience recovers 1 (2 -> 3), no capture.
    SIM_CHECK(c.advance_work().ok());  // March -> Siege
    SIM_CHECK(c.advance_work().ok());  // P4
    v = c.view();
    SIM_CHECK(v.stage == SeasonStage::Budget);
    SIM_CHECK_EQ(v.provinces[1].resilience, 3);
    SIM_CHECK_EQ(v.provinces[1].controller, 2U);
    SIM_CHECK(!v.provinces[1].besieged);
}

namespace {
// Minimal three-country fixture (q1 owned by rome, q2 by alpha, q3 by beta; chain q1-q2-q3).
std::string three_country_fixture(const std::string& relations, const std::string& alliances,
                                  const std::string& wars, const std::string& armies, int player_gold = 100) {
    return std::string(
        R"({"format":"imperium_campaign/1","name":"three","unit_types":{)"
        R"("base:spearmen":{"men":100,"attack_milli":8000,"defense_milli":10000,"start_morale_milli":60000,"speed_mm_per_tick":65,"traits":["spearmen"],"tactics_role":"spearmen","cost_gold_milli":32000,"upkeep_gold_milli":2000,"grain_milli":1000}})"
        R"(,"countries":[)"
        R"({"key":"rome","name_key":"country.rome","school":"base:roman","culture":"latin","capital":"q1","player":true,"gold":)" +
        std::to_string(player_gold) +
        R"(,"grain":100,"recruits":20,"influence":20,"tax_rate_bp":10000},)"
        R"({"key":"alpha","name_key":"country.alpha","school":"base:greek","culture":"a","capital":"q2","player":false,"gold":100,"grain":100,"recruits":20,"influence":20,"tax_rate_bp":10000},)"
        R"({"key":"beta","name_key":"country.beta","school":"base:samnite","culture":"b","capital":"q3","player":false,"gold":100,"grain":100,"recruits":20,"influence":20,"tax_rate_bp":10000}],)"
        R"("provinces":[)"
        R"({"key":"q1","name_key":"p.q1","terrain":"plains","culture":"latin","owner":"rome","controller":"rome","neighbors":["q2"],"population":5000,"loyalty":75,"autonomy":0,"buildings":[],"goods":"","fortress":false},)"
        R"({"key":"q2","name_key":"p.q2","terrain":"plains","culture":"a","owner":"alpha","controller":"alpha","neighbors":["q1","q3"],"population":5000,"loyalty":75,"autonomy":0,"buildings":[],"goods":"horses","fortress":false},)"
        R"({"key":"q3","name_key":"p.q3","terrain":"plains","culture":"b","owner":"beta","controller":"beta","neighbors":["q2"],"population":5000,"loyalty":75,"autonomy":0,"buildings":[],"goods":"","fortress":false}],)"
        R"("armies":)" + armies + R"(,"relations":)" + relations + R"(,"alliances":)" + alliances + R"(,"wars":)" + wars +
        R"(,"victory":{"mode":"objectives","player_country":"rome","seasons":16,"original_capital":"q1","fortresses":[],"fortresses_needed":0,"require_original_capital":false}})");
}

std::string army_one(std::uint32_t id, const char* key, const char* country, const char* province, std::uint32_t reg_id) {
    (void)id;
    return std::string(R"({"key":")") + key + R"(","name_key":"army.x","country":")" + country + R"(","province":")" +
           province + R"(","supplied":true,"baggage_grain":2,"regiments":[{"id":)" + std::to_string(reg_id) +
           R"(,"unit":"base:spearmen","men":100}]})";
}
}  // namespace

SIM_TEST(stage5_italy_checksums_pinned) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json");
    {
        auto c = Campaign::create(text, 42);
        SIM_CHECK(c.ok());
        SIM_CHECK(c.value().set_order(1, {5}, true, 0).ok());
        SIM_CHECK(c.value().commit_orders().ok());
        SIM_CHECK(finish_season(c.value()));
        SIM_CHECK_EQ(c.value().view().checksum, 0x293141e04e9225cbULL);
    }
    {
        auto c = Campaign::create(text, 42);
        SIM_CHECK(c.ok());
        SIM_CHECK(c.value().set_order(1, {5}, true, 0).ok());
        SIM_CHECK(c.value().commit_orders().ok());
        SIM_CHECK(finish_season(c.value()));
        for (int s = 2; s <= 16 && !c.value().finished(); ++s) {
            SIM_CHECK(c.value().commit_orders().ok());
            SIM_CHECK(finish_season(c.value()));
        }
        SIM_CHECK(c.value().finished());
        SIM_CHECK_EQ(c.value().view().checksum, 0x50959dd426b7304dULL);
    }
}

namespace {
// A season of a player who gives no orders but answers what is asked.
bool play_season(Campaign& c) {
    const CampaignEventView e = c.view().event;
    for (std::size_t i = 0; e.pending && i < e.choice_available.size(); ++i) {
        if (e.choice_available[i]) {
            if (!c.choose_event(i).ok()) return false;
            break;
        }
    }
    return c.commit_orders().ok() && finish_season(c, nullptr, true);
}
}  // namespace

SIM_TEST(stage5_slice_scenario_loads_and_plays_60_seasons) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    SIM_CHECK(!text.empty());
    std::uint64_t sums[2] = {0, 0};
    for (int run = 0; run < 2; ++run) {
        auto created = Campaign::create(text, 42);
        SIM_CHECK(created.ok());
        Campaign& c = created.value();
        CampaignView v = c.view();
        SIM_CHECK(v.countries.size() == 8U && v.provinces.size() == 30U && v.armies.size() == 12U);
        SIM_CHECK(v.wars.size() == 3U);
        SIM_CHECK(v.relations.size() == 28U);
        SIM_CHECK_EQ(v.player_country, 1U);
        SIM_CHECK(v.wars[0].a == 1U && v.wars[0].b == 3U && v.wars[0].active);
        int rel_etruria = 0, rel_samnium = 0;
        for (const CampaignRelationView& r : v.relations) {
            if (r.a == 1 && r.b == 2) rel_etruria = r.value;
            if (r.a == 1 && r.b == 3) rel_samnium = r.value;
        }
        // Scenario relations, likeness of the peoples and what the rulers of both sides add.
        SIM_CHECK_EQ(rel_etruria, 10 + v.countries[1].kinship + (v.countries[0].ruler_fame + v.countries[1].ruler_fame) / 2);
        SIM_CHECK_EQ(rel_samnium, -40 + v.countries[2].kinship + (v.countries[0].ruler_fame + v.countries[2].ruler_fame) / 2);
        SIM_CHECK(c.set_order(1, {16}, true, 0).ok());  // Capua -> Beneventum
        SIM_CHECK(play_season(c));
        int guard = 0;
        while (!c.finished() && guard++ < 70) SIM_CHECK(play_season(c));
        SIM_CHECK(c.finished());
        v = c.view();
        SIM_CHECK(!v.end_reason.empty());
        SIM_CHECK(v.winner_country >= 1 && v.winner_country <= 8);
        sums[run] = v.checksum;
    }
    SIM_CHECK_EQ(sums[0], sums[1]);
    // Pinned for every compiler; changes only together with the rules or the scenario data.
    SIM_CHECK_EQ(sums[0], 0xe10db2d8cf877b8bULL);
}

SIM_TEST(greece_scenario_loads_and_plays_to_the_end) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/greece/greece.json");
    SIM_CHECK(!text.empty());
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    CampaignView v = c.view();
    SIM_CHECK(v.countries.size() == 9U && v.provinces.size() == 35U && v.armies.size() == 14U);
    int guard = 0;
    while (!c.finished() && guard++ < 70) SIM_CHECK(play_season(c));
    SIM_CHECK(c.finished());
    // Pinned for every compiler; changes only together with the rules or the scenario data.
    SIM_CHECK_EQ(c.view().checksum, 0xb2d7517443738f8fULL);
}

// Characters of the powers: drawn from history, chance and the person of the ruler.
SIM_TEST(characters_differ_between_games_and_follow_the_choice) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/greece/greece.json");
    auto with = [&](const std::string& mode) { return mode.empty() ? text : "{\"characters\": \"" + mode + "\"," + text.substr(text.find('{') + 1); };
    auto styles = [&](const std::string& mode, std::uint64_t seed) {
        std::vector<std::string> out;
        auto c = Campaign::create(with(mode), seed);
        SIM_CHECK(c.ok());
        if (c.ok()) for (const CampaignCountryView& k : c.value().view().countries) out.push_back(k.ai_style);
        return out;
    };
    SIM_CHECK(styles("", 1) == styles("", 1));
    std::set<std::vector<std::string>> games;
    const std::vector<std::string> history = {"merchant", "conqueror", "consular", "schemer", "raider", "schemer", "raider"};
    std::size_t kept[2] = {0, 0};
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        games.insert(styles("", seed));
        int which = 0;
        for (const char* mode : {"history", "random"}) {
            const std::vector<std::string> now = styles(mode, seed);
            for (std::size_t i = 0; i < now.size(); ++i) kept[which] += now[i] == history[i] ? 1 : 0;
            ++which;
        }
    }
    SIM_CHECK(games.size() >= 18);
    SIM_CHECK(kept[0] > 95 && kept[1] < 45);  // of 140: mostly as history has it, or anything
    auto unknown = Campaign::create(with("dreams"), 1);
    SIM_CHECK(!unknown.ok() && unknown.error().key == "unknown_characters");
}

SIM_TEST(oikumene_small_states_rise_to_great_powers) {
    std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/oikumene/oikumene.json");
    const std::string rule = "\"rise_cities\": 3";
    const std::size_t at = text.find(rule);
    SIM_CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    text.replace(at, rule.size(), "\"rise_cities\": 2");
    auto created = Campaign::create(text, 7);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    SIM_CHECK(play_season(c));
    CampaignView v = c.view();
    std::size_t great = 0;
    bool said = false;
    for (const CampaignCountryView& k : v.countries) {
        great += k.minor ? 0 : 1;
        if (k.key == "helvetii") SIM_CHECK(!k.minor && !k.ambitions.empty());
        if (k.key == "massalia") SIM_CHECK(k.minor && k.ambitions.empty());
    }
    for (const std::string& l : v.log) said = said || l == "risen:helvetii";
    SIM_CHECK(great > 19);
    SIM_CHECK(said);
    // Who has risen stays risen in a save.
    auto loaded = Campaign::decode_state(text, 7, {}, c.encode_state());
    SIM_CHECK(loaded.ok());
    if (!loaded.ok()) return;
    SIM_CHECK_EQ(loaded.value().view().checksum, v.checksum);
    SIM_CHECK(play_season(c) && play_season(loaded.value()));
    SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
}

SIM_TEST(oikumene_small_states_stand_aside_from_glory) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/oikumene/oikumene.json");
    SIM_CHECK(!text.empty());
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    CampaignView v = c.view();
    SIM_CHECK(v.countries.size() == 64U && v.provinces.size() == 150U);
    std::size_t small = 0;
    for (const CampaignCountryView& k : v.countries) small += k.minor ? 1 : 0;
    SIM_CHECK_EQ(small, std::size_t{45});  // with the three flags that wait for a revolt
    for (int i = 0; i < 12; ++i) SIM_CHECK(play_season(c));
    v = c.view();
    std::int32_t great_glory = 0;
    for (const CampaignCountryView& k : v.countries) {
        if (k.minor) SIM_CHECK(k.ambitions.empty());
        else great_glory += k.glory;
    }
    SIM_CHECK(great_glory > 0);
    // Pinned for every compiler; changes only together with the rules or the scenario data.
    SIM_CHECK_EQ(v.checksum, 0xf580fa58243824c7ULL);
    // The player leads a great power.
    std::string wrong = text;
    const std::string small_state = "\"player\": false,\n      \"minor\": true";
    const std::size_t at = wrong.find(small_state);
    SIM_CHECK(at != std::string::npos);
    wrong.replace(at, 15, "\"player\": true");
    SIM_CHECK(!Campaign::create(wrong, 42).ok());
}

SIM_TEST(stage5_build_queue_slots_duration_and_walls) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(5000, 75, 0, "\"farm\"");
    res[1] = resource_line(5000, 75, 0, "\"farm\",\"market\",\"temple\"");
    const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "]";
    const std::string extra = R"("gold":500,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    auto gold = [&]() { return c.view().countries[0].gold_milli; };
    const std::int64_t g0 = gold();
    // Validation errors.
    SIM_CHECK(!c.order_build(1, "nonsense").ok());
    SIM_CHECK(!c.order_build(1, "farm").ok());                         // already built
    SIM_CHECK_EQ(c.order_build(2, "barracks").error().key, std::string("building_slots_full"));  // 3/3 slots
    // Order market in p1 (capital has 4 slots, 1 used).
    SIM_CHECK(c.order_build(1, "market").ok());
    SIM_CHECK_EQ(gold(), g0 - 30000);
    SIM_CHECK_EQ(c.order_build(1, "temple").error().key, std::string("build_slot_busy"));
    // Cancelling a build drafted in this same Planning phase withdraws the draft for free:
    // nothing was charged and no cancel draft is left behind.
    SIM_CHECK(c.cancel_build(1).ok());
    SIM_CHECK_EQ(gold(), g0);
    SIM_CHECK(c.view().pending_orders.empty());
    SIM_CHECK(c.view().provinces[0].build_queued.empty());
    auto no_order = c.cancel_build(1);
    SIM_CHECK(!no_order.ok());
    SIM_CHECK_EQ(no_order.error().key, std::string("no_build_order"));
    // Walls: 3 seasons, then +2 current and max resilience.
    const std::int64_t g1 = gold();
    SIM_CHECK(c.order_build(1, "walls").ok());
    SIM_CHECK_EQ(gold(), g1 - 40000);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    SIM_CHECK_EQ(c.view().provinces[0].build_left, 2);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    SIM_CHECK_EQ(c.view().provinces[0].build_left, 1);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    const CampaignView v = c.view();
    SIM_CHECK(v.provinces[0].build_queued.empty());
    SIM_CHECK(v.provinces[0].has_walls);
    SIM_CHECK_EQ(v.provinces[0].max_resilience, 4);
    SIM_CHECK_EQ(v.provinces[0].resilience, 4);  // 2 + 2 on completion
    bool found_walls = false;
    for (const std::string& b : v.provinces[0].buildings) found_walls = found_walls || b == "walls";
    SIM_CHECK(found_walls);
    // Snapshot round-trip keeps the completed walls and buildings.
    auto decoded = Campaign::decode_state(text, 42, {}, c.encode_state());
    SIM_CHECK(decoded.ok());
    const CampaignView dv = decoded.value().view();
    SIM_CHECK_EQ(dv.checksum, v.checksum);
    SIM_CHECK(dv.provinces[0].has_walls && dv.provinces[0].max_resilience == 4);
}

SIM_TEST(stage5_recruitment_trade_horses_and_dynamic_army_snapshot) {
    std::vector<std::string> res(8, resource_line(5000, 75, 0, ""));
    res[0] = resource_line(8000, 75, 0, "\"barracks\"");
    res[1] = resource_line(5000, 75, 0, "");
    res[1] += "";
    const std::string armies = "[" + army_one(1, "legio", "rome", "p2", 1) + "]";  // army away from p1
    const std::string extra = R"("gold":500,"grain":100,"recruits":300,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    // p2 has no barracks, p3 has no horses; give p2 goods horses for the trade seller.
    std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    // p2 is owned by Rome here; make p3 the horse-owning enemy? Simpler: use 3-country fixture below.
    // Build a dedicated two-country scenario: Rome p1 (barracks), enemy p2 (horses) as seller.
    {
        std::string t2 = std::string(
            R"({"format":"imperium_campaign/1","name":"tradehorse","unit_types":{)"
            R"("base:spearmen":{"men":100,"attack_milli":8000,"defense_milli":10000,"start_morale_milli":60000,"speed_mm_per_tick":65,"traits":["spearmen"],"tactics_role":"spearmen","cost_gold_milli":32000,"upkeep_gold_milli":2000,"grain_milli":1000},)"
            R"("base:light_cavalry":{"men":60,"attack_milli":9000,"defense_milli":6000,"start_morale_milli":60000,"speed_mm_per_tick":160,"traits":["cavalry"],"tactics_role":"light_cavalry","cost_gold_milli":48000,"upkeep_gold_milli":4000,"grain_milli":2000},)"
            R"("base:slingers":{"men":80,"attack_milli":5000,"defense_milli":4000,"start_morale_milli":45000,"speed_mm_per_tick":85,"traits":["ranged"],"tactics_role":"slingers","volley":{"range_mm":70000,"power_milli":7000,"volleys":10,"interval_ticks":100},"cost_gold_milli":24000,"upkeep_gold_milli":2000,"grain_milli":1000},)"
            R"("base:heavy_infantry":{"men":100,"attack_milli":13000,"defense_milli":14000,"start_morale_milli":75000,"speed_mm_per_tick":55,"traits":[],"tactics_role":"","cost_gold_milli":60000,"upkeep_gold_milli":5000,"grain_milli":2000}})"
            R"(,"countries":[)"
            R"({"key":"rome","name_key":"country.rome","school":"base:roman","culture":"latin","capital":"p1","player":true,"gold":500,"grain":100,"recruits":300,"influence":10,"tax_rate_bp":10000},)"
            R"({"key":"samnium","name_key":"country.samnium","school":"base:samnite","culture":"samnite","capital":"p2","player":false,"gold":100,"grain":100,"recruits":0,"influence":0,"tax_rate_bp":10000}],)"
            R"("provinces":[)"
            R"({"key":"p1","name_key":"province.p1","terrain":"plains","culture":"latin","owner":"rome","controller":"rome","neighbors":["p2","p3"],"population":8000,"loyalty":75,"autonomy":0,"buildings":["barracks"],"goods":"","fortress":false},)"
            R"({"key":"p2","name_key":"province.p2","terrain":"plains","culture":"samnite","owner":"samnium","controller":"samnium","neighbors":["p1"],"population":5000,"loyalty":75,"autonomy":0,"buildings":[],"goods":"horses","fortress":false},)"
            R"({"key":"p3","name_key":"province.p3","terrain":"plains","culture":"latin","owner":"rome","controller":"rome","neighbors":["p1"],"population":5000,"loyalty":75,"autonomy":0,"buildings":[],"goods":"","fortress":false}],)"
            R"("armies":[{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":2,"regiments":[{"id":1,"unit":"base:spearmen","men":100}]}],)"
            R"("war":{"a":"rome","b":"samnium","active":false,"started_season":1},)"
            R"("victory":{"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true}})");
        auto tcr = Campaign::create(t2, 42);
        SIM_CHECK(tcr.ok());
        Campaign& cc = tcr.value();
        const std::int64_t gold0 = cc.view().countries[0].gold_milli;
        const std::int64_t grain0 = cc.view().countries[0].grain_milli;
        // Spring: spearmen cost 32000 * 0.9 = 28800 milli; first ration 1000 milli; 100 recruits.
        SIM_CHECK(cc.order_recruit(1, "base:spearmen").ok());
        CampaignView cv = cc.view();
        SIM_CHECK_EQ(cv.countries[0].gold_milli, gold0 - 28800);
        SIM_CHECK_EQ(cv.countries[0].grain_milli, grain0 - 1000);
        SIM_CHECK_EQ(cv.countries[0].recruits, 200);
        SIM_CHECK_EQ(cv.provinces[0].recruit_queued, std::string("base:spearmen"));
        SIM_CHECK_EQ(cv.provinces[0].recruit_left, 1);
        SIM_CHECK_EQ(cc.order_recruit(1, "base:slingers").error().key, std::string("recruit_slot_busy"));
        // Cancel returns the exact paid gold, grain and recruits; heavy infantry needs a forge.
        SIM_CHECK(cc.cancel_recruit(1).ok());
        cv = cc.view();
        SIM_CHECK_EQ(cv.countries[0].gold_milli, gold0);
        SIM_CHECK_EQ(cv.countries[0].grain_milli, grain0);
        SIM_CHECK_EQ(cv.countries[0].recruits, 300);
        SIM_CHECK_EQ(cc.order_recruit(1, "base:heavy_infantry").error().key, std::string("building_required"));
        // Cavalry needs horses: initially refused (no own horses, no paid trade).
        SIM_CHECK_EQ(cc.order_recruit(1, "base:light_cavalry").error().key, std::string("resource_required"));
        // Trade with the horse-owning neighbour; import is unavailable before the first P5 payment.
        SIM_CHECK(cc.propose_trade(2, 2).ok());
        SIM_CHECK_EQ(view_relation(cc.view(), 1, 2), 10);
        SIM_CHECK_EQ(cc.order_recruit(1, "base:light_cavalry").error().key, std::string("resource_required"));
        SIM_CHECK(cc.commit_orders().ok());
        SIM_CHECK(finish_season(cc));
        cv = cc.view();
        SIM_CHECK_EQ(cv.season, 2U);
        SIM_CHECK(cv.trades.size() == 1U && cv.trades[0].active && cv.trades[0].paid);
        SIM_CHECK_EQ(cv.trades[0].last_paid_season, 1U);
        // Summer: spring discount is gone and imported horses now allow light cavalry (2 seasons).
        SIM_CHECK(cc.order_recruit(1, "base:light_cavalry").ok());
        cv = cc.view();
        SIM_CHECK_EQ(cv.provinces[0].recruit_left, 2);
        const std::int64_t gold_before_cav = cv.countries[0].gold_milli;
        SIM_CHECK_EQ(cv.countries[0].gold_milli, gold_before_cav);  // values already charged at order
        SIM_CHECK(cc.commit_orders().ok());
        SIM_CHECK(finish_season(cc));
        SIM_CHECK_EQ(cc.view().provinces[0].recruit_left, 1);
        SIM_CHECK(cc.commit_orders().ok());
        SIM_CHECK(finish_season(cc));
        cv = cc.view();
        SIM_CHECK(cv.provinces[0].recruit_queued.empty());
        // Recruitment at a province with an existing army joins it.
        SIM_CHECK(cv.armies[0].regiments.size() >= 2U);
        bool saw_cav = false;
        for (const CampaignRegimentView& r : cv.armies[0].regiments) saw_cav = saw_cav || r.unit_key == "base:light_cavalry";
        SIM_CHECK(saw_cav);
        // New army creation + dynamic snapshot roundtrip: recruit in p3 (no army there).
        SIM_CHECK(cc.order_recruit(3, "base:slingers").ok());
        SIM_CHECK(cc.commit_orders().ok());
        SIM_CHECK(finish_season(cc));
        cv = cc.view();
        SIM_CHECK_EQ(cv.armies.size(), 2U);
        SIM_CHECK_EQ(cv.armies[1].key, std::string("levy_2"));
        SIM_CHECK_EQ(cv.armies[1].province, 3U);
        const std::uint64_t before_sum = cv.checksum;
        auto dec = Campaign::decode_state(t2, 42, {}, cc.encode_state());
        SIM_CHECK(dec.ok());
        SIM_CHECK_EQ(dec.value().view().checksum, before_sum);
        SIM_CHECK_EQ(dec.value().view().armies.size(), 2U);
        SIM_CHECK_EQ(dec.value().view().armies[1].regiments[0].unit_key, std::string("base:slingers"));
    }
    (void)text;
}

SIM_TEST(stage5_trade_missed_payments_and_war_violation) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(1000, 50, 0, "");  // player p1: taxes 0.5 gold < 2 gold payment
    const std::string armies = "[" + army_one(2, "host", "samnium", "p2", 11) + "]";
    const std::string extra = R"("gold":0,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    std::string text = make_chain_fixture(1, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK(c.propose_trade(2, 3).ok());
    SIM_CHECK_EQ(c.view().trades.size(), 1U);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    SIM_CHECK(c.view().trades[0].active);
    SIM_CHECK(!c.view().trades[0].paid);
    SIM_CHECK_EQ(c.view().trades[0].blocked_seasons, 1);
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    SIM_CHECK(!c.view().trades[0].active);  // second missed payment terminates
    // Successful trade then war declaration cancels it with a -30 violation for 12 seasons.
    res[0] = resource_line(30000, 75, 0, "");
    const std::string extra2 = R"("gold":300,"grain":100,"recruits":0,"influence":0)";
    std::string text2 = make_chain_fixture(1, res, armies, extra2, victory, false);
    auto c2 = Campaign::create(text2, 42);
    SIM_CHECK(c2.ok());
    Campaign& cc = c2.value();
    SIM_CHECK(cc.propose_trade(2, 3).ok());
    SIM_CHECK(cc.commit_orders().ok());
    SIM_CHECK(finish_season(cc));
    SIM_CHECK(cc.view().trades[0].active && cc.view().trades[0].paid);
    SIM_CHECK_EQ(cc.relation_value(1, 2), 10);
    const std::int32_t loyalty_before_war = cc.view().provinces[0].loyalty;
    SIM_CHECK(cc.declare_war(2).ok());
    const CampaignView v = cc.view();
    SIM_CHECK(!v.trades[0].active);
    SIM_CHECK_EQ(view_relation(v, 1, 2), -30);  // +10 trade gone, -30 violation
    SIM_CHECK_EQ(v.provinces[0].loyalty, loyalty_before_war - 5);  // no claim: own city loses 5
    bool found_war = false;
    for (const CampaignWarView& w : v.wars) {
        if (w.a == 1 && w.b == 2) found_war = w.active;
    }
    SIM_CHECK(found_war);
}

SIM_TEST(stage5_claims_war_declaration_and_claim_discount) {
    // Player owns p1,p2; enemy capital moved to p8 (no string manipulation of interior fields);
    // four Roman spearmen capture p3 and p4 (non-capital) for +10 each, then cede p3 with claim.
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p2","supplied":true,"baggage_grain":8,"regiments":[)"
        R"({"id":1,"unit":"base:spearmen","men":100},{"id":2,"unit":"base:spearmen","men":100},)"
        R"({"id":3,"unit":"base:spearmen","men":100},{"id":4,"unit":"base:spearmen","men":100}]}])";
    const std::string extra = R"("gold":300,"grain":100,"recruits":0,"influence":20)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    std::string text = make_chain_fixture(2, res, armies, extra, victory, true);
    const std::string from = "\"capital\":\"p3\"";
    const std::string to = "\"capital\":\"p8\"";
    const std::size_t pos = text.find(from);
    SIM_CHECK(pos != std::string::npos);
    text.replace(pos, from.size(), to);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK_EQ(c.view().provinces[0].loyalty, 50);
    // Claim on adjacent enemy province p3: 8 influence, active from season 3 through season 10.
    SIM_CHECK(c.set_claim(3).ok());
    SIM_CHECK_EQ(c.view().countries[0].influence, 12);
    const CampaignClaimView cl = c.view().claims[0];
    SIM_CHECK_EQ(cl.active_from_season, 3U);
    SIM_CHECK_EQ(cl.until_season, 11U);
    SIM_CHECK(!cl.active_now);
    SIM_CHECK_EQ(c.set_claim(3).error().key, std::string("already_claimed"));
    SIM_CHECK_EQ(c.set_claim(8).error().key, std::string("not_adjacent"));
    // Season 1: march p2 -> p3 and capture it (non-capital, +10 score).
    SIM_CHECK(c.set_order(1, {3}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.provinces[2].controller, 1U);
    SIM_CHECK_EQ(v.war.score, 10);
    // Season 2: march p3 -> p4 and capture it (+10 more).
    SIM_CHECK(c.set_order(1, {4}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.season, 3U);
    SIM_CHECK_EQ(v.provinces[3].controller, 1U);
    SIM_CHECK_EQ(v.war.score, 20);
    SIM_CHECK_EQ(v.countries[1].war_exhaustion, 1);
    SIM_CHECK(v.claims[0].active_now);
    // AI limit = 2*1 + 20 = 22. With the active claim p3 costs 20 (accepted); without it 30 would fail.
    SIM_CHECK(c.propose_peace(2, true, 3).ok());
    v = c.view();
    SIM_CHECK(!v.war.active);
    SIM_CHECK_EQ(v.provinces[2].owner, 1U);
    SIM_CHECK_EQ(v.provinces[2].controller, 1U);
    SIM_CHECK(v.claims.empty());
    // Truce blocks a new war for 8 seasons [3, 11).
    SIM_CHECK_EQ(c.declare_war(2).error().key, std::string("truce_active"));
}

SIM_TEST(stage5_embassy_relation_trade_alliance_and_defensive_call) {
    // Embassy, trade, alliance on Italy slice: relations 10 +15 embassy +10 trade = 35.
    const std::string slice = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    auto cs = Campaign::create(slice, 42);
    SIM_CHECK(cs.ok());
    Campaign& s = cs.value();
    const std::int32_t rulers = (s.view().countries[0].ruler_fame + s.view().countries[1].ruler_fame) / 2 + s.view().countries[1].kinship;
    SIM_CHECK(s.embassy(2).ok());
    SIM_CHECK_EQ(view_relation(s.view(), 1, 2), 25 + rulers);
    SIM_CHECK_EQ(s.view().countries[0].influence, 6);
    SIM_CHECK_EQ(s.embassy(2).error().key, std::string("embassy_cooldown"));
    SIM_CHECK(s.propose_trade(2, 3).ok());
    SIM_CHECK_EQ(view_relation(s.view(), 1, 2), 35 + rulers);
    SIM_CHECK(s.propose_alliance(2).ok());
    SIM_CHECK(view_allied(s.view(), 1, 2));
    SIM_CHECK_EQ(s.view().countries[0].influence, 0);
    // No traders or allies can be proposed twice / during war.
    SIM_CHECK_EQ(s.propose_trade(2, 4).error().key, std::string("trade_exists"));
    SIM_CHECK_EQ(s.propose_alliance(2).error().key, std::string("already_allied"));

    // Defensive call-to-arms: beta is allied with alpha; Rome declares war on beta,
    // alpha (beta's ally) is called into the war against Rome without a claim penalty beyond Rome's own.
    const std::string armies = "[" + army_one(1, "rome_army", "rome", "q1", 1) + "," +
                               army_one(2, "alpha_army", "alpha", "q2", 2) + "," +
                               army_one(3, "beta_army", "beta", "q3", 3) + "]";
    const std::string text = three_country_fixture(R"([{"a":"rome","b":"alpha","value":10}])",
                                                   R"([["alpha","beta"]])", R"([])", armies);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    Campaign& c = created.value();
    SIM_CHECK_EQ(c.view().provinces[0].loyalty, 75);
    SIM_CHECK(c.declare_war(3).ok());
    const CampaignView v = c.view();
    SIM_CHECK_EQ(v.provinces[0].loyalty, 70);  // no claim: -5 loyalty in own cities
    bool war_rome_beta = false, war_rome_alpha = false;
    for (const CampaignWarView& w : v.wars) {
        if (!w.active) continue;
        if (w.a == 1 && w.b == 3) war_rome_beta = true;
        if (w.a == 1 && w.b == 2) war_rome_alpha = true;
    }
    SIM_CHECK(war_rome_beta && war_rome_alpha);
    SIM_CHECK(!c.declare_war(3).ok());  // already at war
}

SIM_TEST(stage5_ai_ai_battles_resolve_inside_session) {
    // Three countries: alpha and beta at war, Rome neutral. A Session advance across a season
    // must auto-resolve AI encounters without entering Deployment (architecture §5).
    const std::string armies = "[" + army_one(1, "rome_army", "rome", "q1", 1) + "," +
                               army_one(2, "alpha_army", "alpha", "q2", 2) + "," +
                               army_one(3, "beta_army", "beta", "q3", 3) + "]";
    const std::string text = three_country_fixture(R"([{"a":"rome","b":"alpha","value":10}])",
                                                   R"([])", R"([{"a":"alpha","b":"beta","active":true,"started_season":1}])",
                                                   armies);
    static const std::vector<EventDef> kNoEvents;
    StartSpec spec;
    spec.session_id = "aiai";
    spec.scenario = "three";
    spec.scenario_json = text;
    spec.seed = 42;
    auto created = Session::create_campaign(spec, kNoEvents);
    SIM_CHECK(created.ok());
    auto session = std::move(created.value());
    auto submit = [&](const std::string& kind, std::map<std::string, std::string> payload = {}) {
        const View cur = session->query().value();
        CommandEnvelope e;
        e.session_id = cur.session_id;
        e.expected_revision = cur.revision;
        e.request_id = "s-" + std::to_string(cur.revision + 1);
        e.kind = kind;
        e.payload = std::move(payload);
        return session->submit(e);
    };
    SIM_CHECK(submit("commit_orders").ok());
    bool ever_deployment = false;
    int guard = 0;
    while (guard++ < 200) {
        const View v = session->query().value();
        if (v.phase == SessionPhase::Planning) break;
        if (v.phase == SessionPhase::Deployment) ever_deployment = true;
        auto p = session->advance(1);
        SIM_CHECK(p.ok());
    }
    const View v = session->query().value();
    SIM_CHECK(v.phase == SessionPhase::Planning);
    SIM_CHECK(!ever_deployment);
    SIM_CHECK_EQ(v.season, 2U);
}

namespace {

// Six-country glory fixture: rome owns rome_cap; etruria, samnium and lucania each own a
// capital plus two provinces; tarentum and senones each own their capital. Nine Roman armies
// (4 spearmen regiments each) start in the three target countries' provinces so season 1
// captures them all; the three capitals can then be ceded in season 2 Planning (war score 45
// >= capital cost 40). Tarentum has a 4-regiment army in its capital, adjacent to etruria_cap.
std::string six_country_glory_fixture() {
    auto province = [](const char* key, const char* culture, const char* owner, const std::string& neighbors) {
        return std::string(R"({"key":")") + key + R"(","name_key":"province.)" + key + R"(","terrain":"plains","culture":")" +
               culture + R"(","owner":")" + owner + R"(","controller":")" + owner + R"(","neighbors":[)" + neighbors +
               R"(],"population":5000,"loyalty":75,"autonomy":0,"buildings":[],"goods":"","fortress":false})";
    };
    auto country = [](const char* key, const char* school, const char* culture, const char* capital, bool player) {
        return std::string(R"({"key":")") + key + R"(","name_key":"country.)" + key + R"(","school":")" + school +
               R"(","culture":")" + culture + R"(","capital":")" + capital + R"(","player":)" +
               (player ? "true" : "false") + R"(,"gold":)" + (player ? "100000" : "100") +
               R"(,"grain":1000,"recruits":0,"influence":0,"tax_rate_bp":10000})";
    };
    auto army = [](const char* key, const char* country_key, const char* province_key, int first_reg) {
        std::string out = std::string(R"({"key":")") + key + R"(","name_key":"army.x","country":")" + country_key +
                          R"(","province":")" + province_key + R"(","supplied":true,"baggage_grain":100,"regiments":[)";
        for (int i = 0; i < 4; ++i) {
            if (i > 0) out += ",";
            out += R"({"id":)" + std::to_string(first_reg + i) + R"(,"unit":"base:spearmen","men":100})";
        }
        out += "]}";
        return out;
    };
    const std::string star = R"("rome_cap")";
    std::string out =
        R"({"format":"imperium_campaign/1","name":"six_glory","unit_types":{)"
        R"("base:spearmen":{"men":100,"attack_milli":8000,"defense_milli":10000,"start_morale_milli":60000,"speed_mm_per_tick":65,"traits":["spearmen"],"tactics_role":"spearmen","cost_gold_milli":32000,"upkeep_gold_milli":2000,"grain_milli":1000}})"
        R"(,"countries":[)";
    out += country("rome", "base:roman", "latin", "rome_cap", true) + ",";
    out += country("etruria", "base:greek", "etruscan", "etruria_cap", false) + ",";
    out += country("samnium", "base:samnite", "samnite", "samnium_cap", false) + ",";
    out += country("lucania", "base:samnite", "lucanian", "lucania_cap", false) + ",";
    out += country("tarentum", "base:greek", "greek", "tarentum_cap", false) + ",";
    out += country("senones", "base:gallic", "gallic", "senones_cap", false);
    out += R"(],"provinces":[)";
    out += province("rome_cap", "latin", "rome",
                    R"("etruria_cap","etruria_a","etruria_b","samnium_cap","samnium_a","samnium_b","lucania_cap","lucania_a","lucania_b","senones_cap")") + ",";
    out += province("etruria_cap", "etruscan", "etruria", R"("rome_cap","tarentum_cap")") + ",";
    out += province("etruria_a", "etruscan", "etruria", star) + ",";
    out += province("etruria_b", "etruscan", "etruria", star) + ",";
    out += province("samnium_cap", "samnite", "samnium", star) + ",";
    out += province("samnium_a", "samnite", "samnium", star) + ",";
    out += province("samnium_b", "samnite", "samnium", star) + ",";
    out += province("lucania_cap", "lucanian", "lucania", star) + ",";
    out += province("lucania_a", "lucanian", "lucania", star) + ",";
    out += province("lucania_b", "lucanian", "lucania", star) + ",";
    out += province("tarentum_cap", "greek", "tarentum", R"("etruria_cap")") + ",";
    out += province("senones_cap", "gallic", "senones", star);
    out += R"(],"armies":[)";
    out += army("legio_1", "rome", "etruria_cap", 1) + ",";
    out += army("legio_2", "rome", "etruria_a", 5) + ",";
    out += army("legio_3", "rome", "etruria_b", 9) + ",";
    out += army("legio_4", "rome", "samnium_cap", 13) + ",";
    out += army("legio_5", "rome", "samnium_a", 17) + ",";
    out += army("legio_6", "rome", "samnium_b", 21) + ",";
    out += army("legio_7", "rome", "lucania_cap", 25) + ",";
    out += army("legio_8", "rome", "lucania_a", 29) + ",";
    out += army("legio_9", "rome", "lucania_b", 33) + ",";
    out += army("tarentum_host", "tarentum", "tarentum_cap", 37);
    out += R"(],"wars":[)"
           R"({"a":"rome","b":"etruria","active":true,"started_season":1},)"
           R"({"a":"rome","b":"samnium","active":true,"started_season":1},)"
           R"({"a":"rome","b":"lucania","active":true,"started_season":1}])"
           R"(,"victory":{"mode":"glory","player_country":"rome","seasons":9,"original_capital":"rome_cap",)"
           R"("fortresses":[],"fortresses_needed":0,"require_original_capital":false}})";
    return out;
}

// Converts a version-4 campaign state with no pending drafts into the version-3 layout
// (drops the trailing pending-draft block) and recomputes the trailing FNV-1a checksum.
// Converts a version-9 state of a scenario without a market and politics into the version-8 layout.
std::vector<std::uint8_t> downgrade_state_v9_to_v8(const std::vector<std::uint8_t>& v9);
// Converts a state into the previous layout by dropping the last `tail` bytes: the block the version added.
std::vector<std::uint8_t> drop_state_tail(const std::vector<std::uint8_t>& state, std::uint8_t version, std::size_t tail) {
    if (state.size() < 8 + tail) return {};
    std::vector<std::uint8_t> out(state.begin(), state.end() - static_cast<std::ptrdiff_t>(8 + tail));
    out[0] = version;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}
// Diplomacy, and the leaders that came after it.
std::vector<std::uint8_t> downgrade_state_v10_to_v9(const std::vector<std::uint8_t>& v10, std::size_t tail = 1) { return drop_state_tail(v10, 9, tail); }
// Without a battle version 12 adds an empty text and a flag.
// Version 13 ends with the flag of characters; with them, a style and a flag a country.
std::size_t characters_tail(const CampaignView& v) {
    std::size_t n = 1;
    for (const CampaignCountryView& c : v.countries) n += 4 + c.ai_style.size() + 1;
    return n;
}
// Without fleets, rights of passage and schisms: three empty marks and one byte a country; with them, numbers of every country.
std::size_t sea_tail(const CampaignView& v) {
    std::size_t n = 6 + v.countries.size() * 22 + v.passages.size() * 12;
    for (const CampaignCountryView& c : v.countries) n += 4 + 4 + c.culture.size() + 4 + c.government.size() + 1;
    return n;
}
// Old dreams of the houses: a flag for each of them.
std::vector<std::uint8_t> downgrade_state_v18_to_v17(const std::vector<std::uint8_t>& v18, const CampaignView& v) {
    std::size_t houses = 0;
    for (const CampaignCountryView& c : v.countries) houses += c.houses.size();
    return drop_state_tail(v18, 17, houses);
}
// Families: the flag, and with the block two numbers a country and ten bytes a person.
std::vector<std::uint8_t> downgrade_state_v17_to_v16(const std::vector<std::uint8_t>& v18, const CampaignView& v) {
    const std::vector<std::uint8_t> v17 = downgrade_state_v18_to_v17(v18, v);
    std::size_t people = 0;
    for (const CampaignCountryView& c : v.countries) people += c.people.size();
    return drop_state_tail(v17, 16, 1 + (v.year != 0 ? 8 * v.countries.size() + 10 * people : 0));
}
// Sallies and plunder: with the block "assault" six bytes a province.
std::vector<std::uint8_t> downgrade_state_v16_to_v15(const std::vector<std::uint8_t>& v16, const CampaignView& v) { return drop_state_tail(v16, 15, v.assaults ? 6 * v.provinces.size() : 0); }
// Storming cities: the flag, and with the block fourteen bytes a province.
std::vector<std::uint8_t> downgrade_state_v15_to_v14(const std::vector<std::uint8_t>& v15, const CampaignView& v) { return drop_state_tail(v15, 14, 1 + (v.assaults ? 14 * v.provinces.size() : 0)); }
std::vector<std::uint8_t> downgrade_state_v14_to_v13(const std::vector<std::uint8_t>& v14, std::size_t tail) { return drop_state_tail(v14, 13, tail); }
std::vector<std::uint8_t> downgrade_state_v13_to_v12(const std::vector<std::uint8_t>& v13, std::size_t tail = 1) { return drop_state_tail(v13, 12, tail); }
std::vector<std::uint8_t> downgrade_state_v12_to_v11(const std::vector<std::uint8_t>& v12) { return drop_state_tail(v12, 11, 5); }
std::vector<std::uint8_t> downgrade_state_v11_to_v10(const std::vector<std::uint8_t>& v11, std::size_t tail = 1) { return drop_state_tail(v11, 10, tail); }
// A first-season campaign: the flag, two numbers a country, nothing earned by its people, no hired bands.
std::size_t leaders_tail(const CampaignView& v) {
    std::size_t people = 0;
    for (const CampaignCountryView& c : v.countries) people += c.people.size();
    return 1 + 8 * v.countries.size() + 4 * people + 4;
}
std::vector<std::uint8_t> downgrade_state_v9_to_v8(const std::vector<std::uint8_t>& v9) {
    if (v9.size() < 12) return {};
    for (std::size_t i = v9.size() - 12; i < v9.size() - 8; ++i) {
        if (v9[i] != 0) return {};
    }
    std::vector<std::uint8_t> out(v9.begin(), v9.end() - 12);
    out[0] = 8;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

// Converts a version-8 state of a scenario without politics into the version-7 layout.
std::vector<std::uint8_t> downgrade_state_v8_to_v7(const std::vector<std::uint8_t>& v8) {
    if (v8.size() < 9 || v8[v8.size() - 9] != 0) return {};
    std::vector<std::uint8_t> out(v8.begin(), v8.end() - 9);
    out[0] = 7;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

// Converts a version-7 state of a scenario without the realm layer into the version-6 layout.
std::vector<std::uint8_t> downgrade_state_v7_to_v6(const std::vector<std::uint8_t>& v7) {
    if (v7.size() < 9 || v7[v7.size() - 9] != 0) return {};
    std::vector<std::uint8_t> out(v7.begin(), v7.end() - 9);
    out[0] = 6;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

// Converts a version-6 state without peace demands into the version-5 layout.
std::vector<std::uint8_t> downgrade_state_v6_to_v5(const std::vector<std::uint8_t>& v6, std::size_t wars) {
    const std::size_t tail = 8 + 4 * wars;
    if (v6.size() < tail) return {};
    std::vector<std::uint8_t> out(v6.begin(), v6.end() - static_cast<std::ptrdiff_t>(tail));
    out[0] = 5;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

// Converts a version-5 state without a chosen battle tactic into the version-4 layout.
std::vector<std::uint8_t> downgrade_state_v5_to_v4(const std::vector<std::uint8_t>& v5) {
    if (v5.size() < 13 || v5[v5.size() - 9] != 0) return {};
    std::vector<std::uint8_t> out(v5.begin(), v5.end() - 9);
    out[0] = 4;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

std::vector<std::uint8_t> downgrade_state_v4_to_v3(const std::vector<std::uint8_t>& v4) {
    if (v4.size() < 12) return {};
    const std::size_t pc = v4.size() - 12;
    const std::uint32_t pending_count = static_cast<std::uint32_t>(v4[pc]) |
                                        (static_cast<std::uint32_t>(v4[pc + 1]) << 8) |
                                        (static_cast<std::uint32_t>(v4[pc + 2]) << 16) |
                                        (static_cast<std::uint32_t>(v4[pc + 3]) << 24);
    if (pending_count != 0) return {};
    std::vector<std::uint8_t> out(v4.begin(), v4.end() - 12);
    out[0] = 3;
    out[1] = 0;
    out[2] = 0;
    out[3] = 0;
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

// Converts a version-4 campaign state with zero streaks and no pending drafts into the
// version-2 layout (no per-country early_victory_streak field) with a fresh checksum.
std::vector<std::uint8_t> downgrade_state_v4_to_v2(const std::vector<std::uint8_t>& v4) {
    const std::vector<std::uint8_t> v3 = downgrade_state_v4_to_v3(v4);
    if (v3.empty()) return {};
    auto rd32 = [&](std::size_t off) {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(v3[off + static_cast<std::size_t>(i)]) << (8 * i);
        return v;
    };
    std::size_t pos = 0;
    pos += 4;  // version
    pos += 16; // season, seasons_total, player_country, winner_country
    pos += 1;  // finished
    const std::uint32_t reason_len = rd32(pos);
    pos += 4 + reason_len;
    pos += 1; // stage
    const std::uint32_t country_count = rd32(pos);
    pos += 4;
    std::vector<std::uint8_t> out(v3.begin(), v3.begin() + static_cast<std::ptrdiff_t>(pos));
    out[0] = 2;
    out[1] = 0;
    out[2] = 0;
    out[3] = 0;
    std::size_t cpos = pos;
    for (std::uint32_t i = 0; i < country_count; ++i) {
        // v3 country record: 3 bools + 7 i32 + 1 bool + early_victory_streak i32 = 36 bytes.
        out.insert(out.end(), v3.begin() + static_cast<std::ptrdiff_t>(cpos),
                   v3.begin() + static_cast<std::ptrdiff_t>(cpos + 32));
        cpos += 36;
    }
    out.insert(out.end(), v3.begin() + static_cast<std::ptrdiff_t>(cpos),
               v3.end() - static_cast<std::ptrdiff_t>(8));
    sim::foundation::Fnv1a64 h;
    h.update(out.data(), out.size());
    const std::uint64_t value = h.value();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    return out;
}

}  // namespace

SIM_TEST(stage5_glory_early_victory_after_eight_seasons) {
    const std::string text = six_country_glory_fixture();
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK_EQ(v.provinces[1].controller, 1U);  // etruria_cap
    SIM_CHECK_EQ(v.provinces[4].controller, 1U);  // samnium_cap
    SIM_CHECK_EQ(v.provinces[7].controller, 1U);  // lucania_cap
    // Season 1 war score is 25 (capital) + 10 + 10 = 45; AI limit 45 + 2 exhaustion >= 40.
    SIM_CHECK(c.propose_peace(2, true, 2).ok());
    SIM_CHECK(c.propose_peace(3, true, 5).ok());
    SIM_CHECK(c.propose_peace(4, true, 8).ok());
    v = c.view();
    SIM_CHECK_EQ(v.provinces[1].owner, 1U);
    SIM_CHECK_EQ(v.provinces[4].owner, 1U);
    SIM_CHECK_EQ(v.provinces[7].owner, 1U);
    // Seasons 2..9: 4 of 6 regional capitals held by Rome; 8th consecutive season is 9 and
    // also the final season, where early victory takes priority over the glory finish.
    for (int s = 2; s <= 9; ++s) {
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
        v = c.view();
        if (s < 9) SIM_CHECK(!v.finished);
    }
    SIM_CHECK(v.finished);
    SIM_CHECK_EQ(v.winner_country, 1U);
    SIM_CHECK_EQ(v.end_reason, std::string("early_victory"));
    SIM_CHECK_EQ(v.season, 9U);
}

SIM_TEST(stage5_glory_early_victory_resets_after_losing_a_capital) {
    const std::string text = six_country_glory_fixture();
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    SIM_CHECK(c.propose_peace(2, true, 2).ok());
    SIM_CHECK(c.propose_peace(3, true, 5).ok());
    SIM_CHECK(c.propose_peace(4, true, 8).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));  // end season 2: streak 1
    // Declare war on Tarentum in season 3 Planning: the declaration takes effect at P2, so
    // Tarentum's army plans its march in season 4, when the war is already active.
    SIM_CHECK(c.declare_war(5).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));  // end season 3: streak 2
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.season, 4U);
    SIM_CHECK(!v.finished);
    // Season 4: Tarentum is at war; its army takes etruria_cap while legio_1 moves out to rome_cap.
    SIM_CHECK(c.set_order(1, {1}, true, 0).ok());
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.season, 5U);
    SIM_CHECK_EQ(v.provinces[1].owner, 1U);
    SIM_CHECK_EQ(v.provinces[1].controller, 5U);
    SIM_CHECK(!v.finished);
    // Streak reset: no early victory at season 9; normal final-season glory finish applies.
    for (int s = 5; s <= 9; ++s) {
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
        v = c.view();
        if (s < 9) SIM_CHECK(!v.finished);
    }
    SIM_CHECK(v.finished);
    SIM_CHECK_EQ(v.end_reason, std::string("glory"));
}

SIM_TEST(stage5_glory_early_victory_state_roundtrip_and_v2_compat) {
    const std::string text = six_country_glory_fixture();
    // Version 17 is current; versions 10 to 2 decode with no diplomacy layer, no laws and market, no politics, no realm layer, no demands, no tactic, empty drafts and
    // zero streaks and the same checksum because none of them were present.
    {
        auto fresh = Campaign::create(text, 42);
        SIM_CHECK(fresh.ok());
        if (!fresh.ok()) return;
        const std::vector<std::uint8_t> state_v10 = downgrade_state_v11_to_v10(downgrade_state_v12_to_v11(downgrade_state_v13_to_v12(downgrade_state_v14_to_v13(downgrade_state_v15_to_v14(downgrade_state_v16_to_v15(downgrade_state_v17_to_v16(fresh.value().encode_state(), fresh.value().view()), fresh.value().view()), fresh.value().view()), 6 + fresh.value().view().countries.size()))));
        SIM_CHECK(!state_v10.empty());
        SIM_CHECK_EQ(static_cast<std::uint32_t>(state_v10[0]), 10U);
        SIM_CHECK(Campaign::decode_state(text, 42, {}, state_v10).ok());
        const std::vector<std::uint8_t> state_v9 = downgrade_state_v10_to_v9(state_v10);
        auto decoded_v9 = Campaign::decode_state(text, 42, {}, state_v9);
        SIM_CHECK(decoded_v9.ok());
        if (decoded_v9.ok()) SIM_CHECK_EQ(decoded_v9.value().view().checksum, fresh.value().view().checksum);
        const std::vector<std::uint8_t> state_v8 = downgrade_state_v9_to_v8(state_v9);
        auto decoded_v8 = Campaign::decode_state(text, 42, {}, state_v8);
        SIM_CHECK(decoded_v8.ok());
        if (decoded_v8.ok()) SIM_CHECK_EQ(decoded_v8.value().view().checksum, fresh.value().view().checksum);
        const std::vector<std::uint8_t> state_v7 = downgrade_state_v8_to_v7(state_v8);
        auto decoded_v7 = Campaign::decode_state(text, 42, {}, state_v7);
        SIM_CHECK(decoded_v7.ok());
        if (decoded_v7.ok()) SIM_CHECK_EQ(decoded_v7.value().view().checksum, fresh.value().view().checksum);
        const std::vector<std::uint8_t> state_v6 = downgrade_state_v7_to_v6(state_v7);
        auto decoded_v6 = Campaign::decode_state(text, 42, {}, state_v6);
        SIM_CHECK(decoded_v6.ok());
        if (decoded_v6.ok()) SIM_CHECK_EQ(decoded_v6.value().view().checksum, fresh.value().view().checksum);
        const std::vector<std::uint8_t> state_v5 = downgrade_state_v6_to_v5(state_v6, fresh.value().view().wars.size());
        auto decoded_v5 = Campaign::decode_state(text, 42, {}, state_v5);
        SIM_CHECK(decoded_v5.ok());
        if (decoded_v5.ok()) SIM_CHECK_EQ(decoded_v5.value().view().checksum, fresh.value().view().checksum);
        const std::vector<std::uint8_t> state_v4 = downgrade_state_v5_to_v4(state_v5);
        SIM_CHECK(!state_v4.empty());
        auto decoded_v4 = Campaign::decode_state(text, 42, {}, state_v4);
        SIM_CHECK(decoded_v4.ok());
        if (decoded_v4.ok()) {
            SIM_CHECK_EQ(decoded_v4.value().view().checksum, fresh.value().view().checksum);
            SIM_CHECK(decoded_v4.value().view().battle_stance == "standard");
        }
        const std::vector<std::uint8_t> state_v3 = downgrade_state_v4_to_v3(state_v4);
        auto decoded_v3 = Campaign::decode_state(text, 42, {}, state_v3);
        SIM_CHECK(decoded_v3.ok());
        if (decoded_v3.ok()) {
            SIM_CHECK_EQ(decoded_v3.value().view().checksum, fresh.value().view().checksum);
            SIM_CHECK_EQ(decoded_v3.value().view().season, 1U);
            SIM_CHECK(decoded_v3.value().view().pending_orders.empty());
        }
        const std::vector<std::uint8_t> state_v2 = downgrade_state_v4_to_v2(state_v4);
        auto decoded_v2 = Campaign::decode_state(text, 42, {}, state_v2);
        SIM_CHECK(decoded_v2.ok());
        if (decoded_v2.ok()) {
            SIM_CHECK_EQ(decoded_v2.value().view().checksum, fresh.value().view().checksum);
            SIM_CHECK_EQ(decoded_v2.value().view().season, 1U);
            SIM_CHECK(decoded_v2.value().view().pending_orders.empty());
        }
        std::vector<std::uint8_t> bad_version = state_v9;
        bad_version[0] = 15;
        SIM_CHECK(!Campaign::decode_state(text, 42, {}, bad_version).ok());
    }
    // Mid-streak snapshot in Planning (season 5, streak 3) preserves the streak and outcome.
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(finish_season(c));
    SIM_CHECK(c.propose_peace(2, true, 2).ok());
    SIM_CHECK(c.propose_peace(3, true, 5).ok());
    SIM_CHECK(c.propose_peace(4, true, 8).ok());
    for (int s = 2; s <= 4; ++s) {
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
    }
    const CampaignView before = c.view();
    SIM_CHECK_EQ(before.season, 5U);
    SIM_CHECK(before.stage == SeasonStage::Planning);
    SIM_CHECK(!before.finished);
    const std::vector<std::uint8_t> state = c.encode_state();
    auto decoded = Campaign::decode_state(text, 42, {}, state);
    SIM_CHECK(decoded.ok());
    if (!decoded.ok()) return;
    Campaign& restored = decoded.value();
    SIM_CHECK_EQ(restored.view().checksum, before.checksum);
    SIM_CHECK_EQ(restored.view().season, before.season);
    for (int s = 5; s <= 9; ++s) {
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
        SIM_CHECK(restored.commit_orders().ok());
        SIM_CHECK(finish_season(restored));
    }
    SIM_CHECK(c.finished() && restored.finished());
    SIM_CHECK_EQ(c.view().end_reason, std::string("early_victory"));
    SIM_CHECK_EQ(restored.view().end_reason, std::string("early_victory"));
    SIM_CHECK_EQ(restored.view().winner_country, 1U);
    SIM_CHECK_EQ(restored.view().checksum, c.view().checksum);
}

SIM_TEST(stage5_campaign_preview_validates_drafts_without_mutation) {
    static const std::vector<EventDef> kNoEvents;
    const std::string armies = "[" + army_one(1, "rome_army", "rome", "q1", 1) + "," +
                               army_one(2, "alpha_army", "alpha", "q2", 2) + "," +
                               army_one(3, "beta_army", "beta", "q3", 3) + "]";
    const std::string text = three_country_fixture(R"([{"a":"rome","b":"alpha","value":10}])", R"([])", R"([])", armies);
    const std::string text_war = three_country_fixture(R"([{"a":"rome","b":"alpha","value":10}])", R"([])",
                                                       R"([{"a":"rome","b":"alpha","active":true,"started_season":1}])",
                                                       armies);
    const std::string text_zero_gold = three_country_fixture(R"([{"a":"rome","b":"alpha","value":10}])", R"([])",
                                                             R"([{"a":"rome","b":"alpha","active":true,"started_season":1}])",
                                                             armies, 0);
    auto make_session = [&](const std::string& scenario_text, const std::string& id) {
        StartSpec spec;
        spec.session_id = id;
        spec.scenario = "three";
        spec.scenario_json = scenario_text;
        spec.seed = 42;
        return Session::create_campaign(spec, kNoEvents);
    };
    auto env_for = [](const View& v, std::uint32_t rev, const std::string& rid, const std::string& kind,
                      std::map<std::string, std::string> payload = {}) {
        CommandEnvelope e;
        e.session_id = v.session_id;
        e.expected_revision = rev;
        e.request_id = rid;
        e.kind = kind;
        e.payload = std::move(payload);
        return e;
    };
    auto submit_on = [&](Session& s, const std::string& rid, const std::string& kind,
                         std::map<std::string, std::string> payload = {}) {
        const View cur = s.query().value();
        return s.submit(env_for(cur, cur.revision, rid, kind, std::move(payload)));
    };

    // 1. Valid chain preview: order_build + commit_orders -> Resolving, revision +2, session untouched.
    {
        auto created = make_session(text, "pv-chain");
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        auto& session = created.value();
        const View before = session->query().value();
        const auto snapshot_before = session->snapshot();
        SIM_CHECK(snapshot_before.ok());
        auto chain = session->preview({
            env_for(before, 0, "p1", "order_build", {{"province", "1"}, {"building", "farm"}}),
            env_for(before, 1, "p2", "commit_orders"),
        });
        SIM_CHECK(chain.ok());
        SIM_CHECK(chain.value().ok);
        SIM_CHECK(chain.value().phase == SessionPhase::Resolving);
        SIM_CHECK_EQ(chain.value().revision, 2U);
        const View unchanged = session->query().value();
        SIM_CHECK(unchanged.phase == SessionPhase::Planning);
        SIM_CHECK_EQ(unchanged.revision, before.revision);
        SIM_CHECK_EQ(unchanged.checksum, before.checksum);
        const auto snapshot_after = session->snapshot();
        SIM_CHECK(snapshot_after.ok());
        SIM_CHECK(snapshot_after.value() == snapshot_before.value());
        // Submitting the same commands produces the forecast phase/revision and the ordered works.
        auto r1 = session->submit(env_for(before, 0, "r1", "order_build", {{"province", "1"}, {"building", "farm"}}));
        SIM_CHECK(r1.ok());
        SIM_CHECK(r1.value().phase == SessionPhase::Planning);
        SIM_CHECK_EQ(r1.value().revision, 1U);
        auto r2 = session->submit(env_for(before, 1, "r2", "commit_orders"));
        SIM_CHECK(r2.ok());
        SIM_CHECK(r2.value().phase == chain.value().phase);
        SIM_CHECK_EQ(r2.value().revision, chain.value().revision);
        const View after = session->query().value();
        SIM_CHECK(after.phase == SessionPhase::Resolving);
        SIM_CHECK_EQ(after.revision, 2U);
        SIM_CHECK_EQ(after.campaign.provinces[0].build_queued, std::string("farm"));
        SIM_CHECK_EQ(after.campaign.countries[0].gold_milli, before.campaign.countries[0].gold_milli - 24000);
    }

    // 2. Batch of valid + invalid drafts: error is reported and the session is unchanged.
    {
        auto created = make_session(text, "pv-batch");
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        auto& session = created.value();
        const View before = session->query().value();
        auto batch = session->preview({
            env_for(before, 0, "b1", "order_build", {{"province", "1"}, {"building", "farm"}}),
            env_for(before, 1, "b2", "set_claim", {{"province", "3"}}),
        });
        SIM_CHECK(batch.ok());
        SIM_CHECK(!batch.value().ok);
        SIM_CHECK(batch.value().error.code == ErrorCode::InvalidArgument);
        SIM_CHECK_EQ(batch.value().error.field, std::string("province"));
        SIM_CHECK_EQ(batch.value().error.key, std::string("not_adjacent"));
        SIM_CHECK_EQ(batch.value().error.detail, std::string("q3"));
        const View after = session->query().value();
        SIM_CHECK(after.phase == before.phase);
        SIM_CHECK_EQ(after.revision, before.revision);
        SIM_CHECK_EQ(after.checksum, before.checksum);
    }

    // 3. Preview errors match submit errors exactly (code/field/key/detail) on identical sessions.
    {
        auto created_a = make_session(text_zero_gold, "pv-errors");
        auto created_b = make_session(text_zero_gold, "pv-errors");
        SIM_CHECK(created_a.ok() && created_b.ok());
        if (!created_a.ok() || !created_b.ok()) return;
        auto& a = created_a.value();
        auto& b = created_b.value();
        struct BadDraft {
            const char* kind;
            std::map<std::string, std::string> payload;
        };
        const std::vector<BadDraft> bad = {
            {"order_build", {{"province", "1"}, {"building", "nonsense"}}},
            {"order_build", {{"province", "1"}, {"building", "farm"}}},
            {"order_build", {{"province", "1"}}},
            {"set_claim", {{"province", "3"}}},
            {"choose_event", {{"choice", "abc"}}},
            {"choose_event", {{"choice", "0"}}},
            {"declare_war", {{"enemy", "2"}}},
            {"propose_trade", {{"enemy", "2"}, {"gold", "99"}}},
            {"teleport", {}},
        };
        int n = 0;
        for (const BadDraft& d : bad) {
            const std::string rid = "bad" + std::to_string(n++);
            const View va = a->query().value();
            const View vb = b->query().value();
            SIM_CHECK_EQ(va.revision, vb.revision);
            SIM_CHECK_EQ(va.checksum, vb.checksum);
            auto p = a->preview({env_for(va, va.revision, rid, d.kind, d.payload)});
            auto r = b->submit(env_for(vb, vb.revision, rid, d.kind, d.payload));
            SIM_CHECK(p.ok());
            SIM_CHECK(!r.ok());
            if (p.ok() && !r.ok()) {
                SIM_CHECK(!p.value().ok);
                SIM_CHECK(p.value().error.code == r.error().code);
                SIM_CHECK_EQ(p.value().error.field, r.error().field);
                SIM_CHECK_EQ(p.value().error.key, r.error().key);
                SIM_CHECK_EQ(p.value().error.detail, r.error().detail);
            }
            const View va2 = a->query().value();
            const View vb2 = b->query().value();
            SIM_CHECK_EQ(va2.revision, va.revision);
            SIM_CHECK_EQ(va2.checksum, va.checksum);
            SIM_CHECK_EQ(vb2.revision, vb.revision);
            SIM_CHECK_EQ(vb2.checksum, vb.checksum);
        }
    }

    // 4. Truce validation, commit_orders phase transition, and battle-backed phases.
    {
        auto created_a = make_session(text_war, "pv-flow");
        auto created_b = make_session(text_war, "pv-flow");
        SIM_CHECK(created_a.ok() && created_b.ok());
        if (!created_a.ok() || !created_b.ok()) return;
        auto& a = created_a.value();
        auto& b = created_b.value();
        // White peace is accepted (equal strength, zero score): truce [1, 9).
        SIM_CHECK(submit_on(*a, "peace-a", "propose_peace").ok());
        SIM_CHECK(submit_on(*b, "peace-b", "propose_peace").ok());
        {
            const View va = a->query().value();
            const View vb = b->query().value();
            auto p = a->preview({env_for(va, va.revision, "truce-p", "declare_war", {{"enemy", "2"}})});
            auto r = b->submit(env_for(vb, vb.revision, "truce-r", "declare_war", {{"enemy", "2"}}));
            SIM_CHECK(p.ok() && !r.ok());
            if (p.ok() && !r.ok()) {
                SIM_CHECK(!p.value().ok);
                SIM_CHECK(p.value().error.code == r.error().code);
                SIM_CHECK_EQ(p.value().error.key, std::string("truce_active"));
                SIM_CHECK_EQ(p.value().error.field, r.error().field);
                SIM_CHECK_EQ(p.value().error.key, r.error().key);
                SIM_CHECK_EQ(p.value().error.detail, r.error().detail);
            }
            SIM_CHECK_EQ(a->query().value().revision, 1U);
            SIM_CHECK_EQ(b->query().value().revision, 1U);
            SIM_CHECK_EQ(a->query().value().checksum, va.checksum);
        }
        // Preview commit_orders at Planning -> Resolving, revision 2, session unchanged.
        {
            const View va = a->query().value();
            auto p = a->preview({env_for(va, 1, "commit-p", "commit_orders")});
            SIM_CHECK(p.ok() && p.value().ok);
            SIM_CHECK(p.value().phase == SessionPhase::Resolving);
            SIM_CHECK_EQ(p.value().revision, 2U);
            const View after = a->query().value();
            SIM_CHECK(after.phase == SessionPhase::Planning);
            SIM_CHECK_EQ(after.revision, 1U);
            SIM_CHECK_EQ(after.checksum, va.checksum);
            // Advance both to Resolving for real; states and checksums stay identical.
            SIM_CHECK(submit_on(*a, "commit-a", "commit_orders").ok());
            SIM_CHECK(submit_on(*b, "commit-b", "commit_orders").ok());
            SIM_CHECK(a->query().value().phase == SessionPhase::Resolving);
            SIM_CHECK_EQ(a->query().value().revision, 2U);
            SIM_CHECK_EQ(a->query().value().checksum, b->query().value().checksum);
        }
        // Wrong phase validation for commit_orders/auto_battle at Resolving matches submit.
        {
            const View va = a->query().value();
            const View vb = b->query().value();
            auto p = a->preview({env_for(va, 2, "wrong-p", "commit_orders")});
            auto r = b->submit(env_for(vb, 2, "wrong-r", "commit_orders"));
            SIM_CHECK(p.ok() && !r.ok());
            if (p.ok() && !r.ok()) {
                SIM_CHECK(!p.value().ok);
                SIM_CHECK(p.value().error.code == r.error().code);
                SIM_CHECK(p.value().error.code == ErrorCode::WrongPhase);
                SIM_CHECK_EQ(p.value().error.field, r.error().field);
                SIM_CHECK_EQ(p.value().error.key, r.error().key);
                SIM_CHECK_EQ(p.value().error.detail, r.error().detail);
                SIM_CHECK_EQ(p.value().error.key, std::string("wrong_phase"));
            }
            auto p2 = a->preview({env_for(va, 2, "wrong-p2", "auto_battle")});
            auto r2 = b->submit(env_for(vb, 2, "wrong-r2", "auto_battle"));
            SIM_CHECK(p2.ok() && !r2.ok());
            if (p2.ok() && !r2.ok()) {
                SIM_CHECK(!p2.value().ok);
                SIM_CHECK(p2.value().error.code == r2.error().code);
                SIM_CHECK_EQ(p2.value().error.field, r2.error().field);
                SIM_CHECK_EQ(p2.value().error.key, r2.error().key);
                SIM_CHECK_EQ(p2.value().error.detail, r2.error().detail);
            }
            SIM_CHECK_EQ(a->query().value().revision, 2U);
            SIM_CHECK_EQ(a->query().value().checksum, va.checksum);
        }
        // 5. Battle-backed phases: preview validates the phase only (no battle is modelled).
        auto created_ba = make_session(text_war, "pv-battle");
        auto created_bb = make_session(text_war, "pv-battle");
        SIM_CHECK(created_ba.ok() && created_bb.ok());
        if (!created_ba.ok() || !created_bb.ok()) return;
        auto& battle_a = created_ba.value();
        auto& battle_b = created_bb.value();
        auto commit_a = submit_on(*battle_a, "bcommit-a", "commit_orders");
        auto commit_b = submit_on(*battle_b, "bcommit-b", "commit_orders");
        SIM_CHECK(commit_a.ok() && commit_b.ok());
        SIM_CHECK_EQ(commit_a.value().revision, 1U);
        SIM_CHECK(battle_a->advance(2).ok());
        SIM_CHECK(battle_b->advance(2).ok());
        const View dep_a = battle_a->query().value();
        const View dep_b = battle_b->query().value();
        SIM_CHECK(dep_a.phase == SessionPhase::Deployment);
        SIM_CHECK(dep_b.phase == SessionPhase::Deployment);
        SIM_CHECK_EQ(dep_a.revision, 2U);
        SIM_CHECK_EQ(dep_a.checksum, dep_b.checksum);
        auto p_auto = battle_a->preview({env_for(dep_a, 2, "auto-p", "auto_battle")});
        SIM_CHECK(p_auto.ok() && p_auto.value().ok);
        SIM_CHECK(p_auto.value().phase == SessionPhase::Fighting);
        SIM_CHECK_EQ(p_auto.value().revision, 3U);
        const View dep_still = battle_a->query().value();
        SIM_CHECK(dep_still.phase == SessionPhase::Deployment);
        SIM_CHECK_EQ(dep_still.revision, 2U);
        SIM_CHECK_EQ(dep_still.checksum, dep_a.checksum);
        auto r_auto = battle_b->submit(env_for(dep_b, 2, "auto-r", "auto_battle"));
        SIM_CHECK(r_auto.ok());
        SIM_CHECK(r_auto.value().phase == p_auto.value().phase);
        SIM_CHECK_EQ(r_auto.value().revision, p_auto.value().revision);
        // Submit auto_battle on A, finish the battle, then preview accept_report in Report.
        SIM_CHECK(battle_a->submit(env_for(dep_a, 2, "auto-a", "auto_battle")).ok());
        SIM_CHECK(battle_a->advance(100000).ok());
        const View rep_a = battle_a->query().value();
        SIM_CHECK(rep_a.phase == SessionPhase::Report);
        SIM_CHECK(rep_a.battle_finished);
        auto p_report = battle_a->preview({env_for(rep_a, rep_a.revision, "report-p", "accept_report")});
        SIM_CHECK(p_report.ok() && p_report.value().ok);
        SIM_CHECK(p_report.value().phase == SessionPhase::Finished);
        SIM_CHECK_EQ(p_report.value().revision, rep_a.revision + 1);
        const View rep_still = battle_a->query().value();
        SIM_CHECK(rep_still.phase == SessionPhase::Report);
        SIM_CHECK_EQ(rep_still.revision, rep_a.revision);
        SIM_CHECK_EQ(rep_still.checksum, rep_a.checksum);
        auto r_report = battle_a->submit(env_for(rep_a, rep_a.revision, "report-r", "accept_report"));
        SIM_CHECK(r_report.ok());
    }
}

SIM_TEST(stage5_planning_drafts_are_projected_and_free_to_cancel) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(5000, 75, 0, "\"farm\"");
    const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "]";
    const std::string extra = R"("gold":500,"grain":1000,"recruits":300,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    const CampaignView v0 = c.view();
    const std::int64_t gold0 = v0.countries[0].gold_milli;
    const std::int64_t grain0 = v0.countries[0].grain_milli;
    const std::int32_t recruits0 = v0.countries[0].recruits;
    const std::uint64_t checksum0 = v0.checksum;

    // A construction ordered in Planning is a projected draft: the view shows the queue and the
    // charge, the draft list shows the order, and cancelling it withdraws it for free.
    SIM_CHECK(c.order_build(1, "market").ok());
    CampaignView v = c.view();
    SIM_CHECK(v.pending_orders.size() == 1U);
    SIM_CHECK_EQ(v.pending_orders[0], std::string("order_build:p1:market"));
    SIM_CHECK_EQ(v.countries[0].gold_milli, gold0 - 30000);
    SIM_CHECK_EQ(v.provinces[0].build_queued, std::string("market"));
    SIM_CHECK_EQ(v.provinces[0].build_left, 2);
    SIM_CHECK_EQ(c.checksum(), v.checksum);
    SIM_CHECK(v.checksum != checksum0);
    SIM_CHECK(c.cancel_build(1).ok());
    v = c.view();
    SIM_CHECK(v.pending_orders.empty());
    SIM_CHECK_EQ(v.countries[0].gold_milli, gold0);
    SIM_CHECK(v.provinces[0].build_queued.empty());
    SIM_CHECK_EQ(v.provinces[0].build_left, 0);
    SIM_CHECK_EQ(v.checksum, checksum0);  // the real state was never charged
    SIM_CHECK(!log_contains(v, "build_order:p1:market"));

    // The same free draft cancellation applies to recruitment (gold, grain and recruits).
    SIM_CHECK(c.order_recruit(1, "base:slingers").ok());
    v = c.view();
    SIM_CHECK(v.pending_orders.size() == 1U);
    SIM_CHECK_EQ(v.pending_orders[0], std::string("order_recruit:p1:base:slingers"));
    SIM_CHECK_EQ(v.countries[0].gold_milli, gold0 - 21600);  // spring discount 10% of 24000
    SIM_CHECK_EQ(v.countries[0].grain_milli, grain0 - 1000);
    SIM_CHECK_EQ(v.countries[0].recruits, recruits0 - 80);
    SIM_CHECK_EQ(v.provinces[0].recruit_queued, std::string("base:slingers"));
    SIM_CHECK_EQ(v.provinces[0].recruit_left, 1);
    SIM_CHECK(c.cancel_recruit(1).ok());
    v = c.view();
    SIM_CHECK(v.pending_orders.empty());
    SIM_CHECK_EQ(v.countries[0].gold_milli, gold0);
    SIM_CHECK_EQ(v.countries[0].grain_milli, grain0);
    SIM_CHECK_EQ(v.countries[0].recruits, recruits0);
    SIM_CHECK(v.provinces[0].recruit_queued.empty());
    SIM_CHECK_EQ(v.checksum, checksum0);

    // P2 with no drafts leaves the treasury untouched and builds/recruits nothing.
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2 -> March
    SIM_CHECK(c.stage() == SeasonStage::March);
    v = c.view();
    SIM_CHECK(v.pending_orders.empty());
    SIM_CHECK_EQ(v.countries[0].gold_milli, gold0);
    SIM_CHECK_EQ(v.countries[0].grain_milli, grain0);
    SIM_CHECK_EQ(v.countries[0].recruits, recruits0);
    SIM_CHECK(v.provinces[0].build_queued.empty() && v.provinces[0].recruit_queued.empty());
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.season, 2U);
    SIM_CHECK(v.provinces[0].build_queued.empty());
    SIM_CHECK(v.provinces[0].buildings.size() == 1U && v.provinces[0].buildings[0] == "farm");
    SIM_CHECK_EQ(v.armies[0].regiments.size(), 1U);
    SIM_CHECK_EQ(v.armies[0].regiments[0].unit_key, std::string("base:spearmen"));
}

SIM_TEST(stage5_planning_drafts_apply_at_p2_and_survive_snapshot) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(5000, 75, 0, "\"farm\",\"barracks\"");
    const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "]";
    const std::string extra = R"("gold":500,"grain":1000,"recruits":300,"influence":20)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    const CampaignView v0 = c.view();
    const std::int64_t gold0 = v0.countries[0].gold_milli;
    const std::int64_t grain0 = v0.countries[0].grain_milli;
    const std::int64_t expected_gold = gold0 - 30000 - 28800;  // market + spring spearmen

    SIM_CHECK(c.order_build(1, "market").ok());
    SIM_CHECK(c.order_recruit(1, "base:spearmen").ok());
    SIM_CHECK(c.embassy(2).ok());
    SIM_CHECK(c.declare_war(2).ok());
    const std::vector<std::string> expected_labels = {
        "order_build:p1:market", "order_recruit:p1:base:spearmen", "embassy:samnium", "declare_war:samnium"};
    CampaignView v = c.view();
    SIM_CHECK(v.pending_orders == expected_labels);
    SIM_CHECK_EQ(v.countries[0].gold_milli, expected_gold);
    SIM_CHECK_EQ(v.countries[0].grain_milli, grain0 - 1000);
    SIM_CHECK_EQ(v.countries[0].recruits, 200);
    SIM_CHECK_EQ(v.countries[0].influence, 16);
    SIM_CHECK_EQ(v.provinces[0].build_queued, std::string("market"));
    SIM_CHECK_EQ(v.provinces[0].build_left, 2);
    SIM_CHECK_EQ(v.provinces[0].recruit_queued, std::string("base:spearmen"));
    SIM_CHECK_EQ(v.provinces[0].recruit_left, 1);
    SIM_CHECK_EQ(v.provinces[0].loyalty, 70);  // declare_war without a claim: -5 loyalty
    SIM_CHECK_EQ(view_relation(v, 1, 2), 15);
    bool projected_war = false;
    for (const CampaignWarView& w : v.wars) {
        if (w.a == 1 && w.b == 2 && w.active) projected_war = true;
    }
    SIM_CHECK(projected_war);
    SIM_CHECK_EQ(c.relation_value(1, 2), 0);  // real state carries no effects yet

    // Pending drafts survive a state snapshot round-trip with the same checksum.
    const std::vector<std::uint8_t> state = c.encode_state();
    auto decoded = Campaign::decode_state(text, 42, {}, state);
    SIM_CHECK(decoded.ok());
    if (!decoded.ok()) return;
    Campaign& restored = decoded.value();
    CampaignView dv = restored.view();
    SIM_CHECK_EQ(dv.checksum, v.checksum);
    SIM_CHECK(dv.pending_orders == expected_labels);
    SIM_CHECK_EQ(dv.countries[0].gold_milli, expected_gold);
    SIM_CHECK_EQ(restored.relation_value(1, 2), 0);

    // commit_orders freezes orders and opens P2; the drafts still wait for advance_work().
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(restored.commit_orders().ok());
    SIM_CHECK(c.stage() == SeasonStage::Diplomacy);
    CampaignView dip = c.view();
    SIM_CHECK(dip.pending_orders == expected_labels);
    SIM_CHECK_EQ(dip.countries[0].gold_milli, expected_gold);
    SIM_CHECK_EQ(c.relation_value(1, 2), 0);

    // One advance_work applies P2: event (none), drafts, AI development, stage March.
    SIM_CHECK(c.advance_work().ok());
    SIM_CHECK(restored.advance_work().ok());
    SIM_CHECK(c.stage() == SeasonStage::March);
    CampaignView av = c.view();
    SIM_CHECK(av.pending_orders.empty());
    SIM_CHECK_EQ(av.countries[0].gold_milli, expected_gold);
    SIM_CHECK_EQ(av.countries[0].grain_milli, grain0 - 1000);
    SIM_CHECK_EQ(av.countries[0].recruits, 200);
    SIM_CHECK_EQ(av.countries[0].influence, 16);
    SIM_CHECK_EQ(av.provinces[0].build_queued, std::string("market"));
    SIM_CHECK_EQ(av.provinces[0].build_left, 2);
    SIM_CHECK_EQ(av.provinces[0].recruit_queued, std::string("base:spearmen"));
    SIM_CHECK_EQ(av.provinces[0].recruit_left, 1);
    SIM_CHECK_EQ(av.provinces[0].loyalty, 70);
    SIM_CHECK_EQ(view_relation(av, 1, 2), 15);
    SIM_CHECK_EQ(c.relation_value(1, 2), 15);  // now applied to the real state
    bool active_war = false;
    for (const CampaignWarView& w : av.wars) {
        if (w.a == 1 && w.b == 2 && w.active) active_war = true;
    }
    SIM_CHECK(active_war);
    SIM_CHECK(log_contains(av, "build_order:p1:market"));
    SIM_CHECK(log_contains(av, "recruit_order:p1:base:spearmen"));
    SIM_CHECK(log_contains(av, "embassy:samnium"));
    SIM_CHECK(log_contains(av, "war_declared:rome:samnium"));
    SIM_CHECK_EQ(restored.view().checksum, av.checksum);
    SIM_CHECK(restored.view().pending_orders.empty());

    // Finishing the season and the following seasons stays identical for direct and restored runs.
    SIM_CHECK(finish_season(c));
    SIM_CHECK(finish_season(restored));
    SIM_CHECK_EQ(c.view().checksum, restored.view().checksum);
    for (int s = 2; s <= 4; ++s) {
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(restored.commit_orders().ok());
        SIM_CHECK(finish_season(c));
        SIM_CHECK(finish_season(restored));
        SIM_CHECK_EQ(c.view().checksum, restored.view().checksum);
    }
}

SIM_TEST(stage5_cancel_earlier_season_queue_refunds_at_p2) {
    // Part 1: construction started in season 1; cancelling it in season 2 is a draft that
    // refunds half the gold at P2 only.
    {
        std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
        res[0] = resource_line(5000, 75, 0, "\"farm\"");
        const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "]";
        const std::string extra = R"("gold":500,"grain":1000,"recruits":300,"influence":0)";
        const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
        const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
        auto created = Campaign::create(text, 42);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign& c = created.value();
        SIM_CHECK(c.order_build(1, "market").ok());
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
        CampaignView before = c.view();
        SIM_CHECK_EQ(before.season, 2U);
        SIM_CHECK_EQ(before.provinces[0].build_queued, std::string("market"));
        SIM_CHECK_EQ(before.provinces[0].build_left, 1);
        SIM_CHECK(before.pending_orders.empty());
        const std::int64_t gold_before = before.countries[0].gold_milli;

        SIM_CHECK(c.cancel_build(1).ok());
        CampaignView pv = c.view();
        SIM_CHECK(pv.pending_orders.size() == 1U);
        SIM_CHECK_EQ(pv.pending_orders[0], std::string("cancel_build:p1"));
        SIM_CHECK_EQ(pv.countries[0].gold_milli, gold_before + 15000);  // half of 30000
        SIM_CHECK(pv.provinces[0].build_queued.empty());
        SIM_CHECK_EQ(pv.provinces[0].build_left, 0);
        SIM_CHECK(pv.checksum != before.checksum);
        auto none = c.cancel_build(2);
        SIM_CHECK(!none.ok());
        SIM_CHECK_EQ(none.error().key, std::string("no_build_order"));
        auto not_owned = c.cancel_build(3);
        SIM_CHECK(!not_owned.ok());
        SIM_CHECK_EQ(not_owned.error().key, std::string("not_own_controlled"));

        // Snapshot with the cancel draft pending, then apply P2 on direct and restored runs.
        const std::vector<std::uint8_t> state = c.encode_state();
        auto decoded = Campaign::decode_state(text, 42, {}, state);
        SIM_CHECK(decoded.ok());
        if (!decoded.ok()) return;
        SIM_CHECK_EQ(decoded.value().view().checksum, pv.checksum);
        SIM_CHECK(decoded.value().view().pending_orders == pv.pending_orders);
        SIM_CHECK_EQ(decoded.value().view().countries[0].gold_milli, gold_before + 15000);
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(decoded.value().commit_orders().ok());
        SIM_CHECK(c.advance_work().ok());
        SIM_CHECK(decoded.value().advance_work().ok());
        SIM_CHECK(c.stage() == SeasonStage::March);
        CampaignView av = c.view();
        SIM_CHECK(av.pending_orders.empty());
        SIM_CHECK_EQ(av.countries[0].gold_milli, gold_before + 15000);
        SIM_CHECK(av.provinces[0].build_queued.empty());
        SIM_CHECK(log_contains(av, "build_cancel:p1:market"));
        SIM_CHECK_EQ(decoded.value().view().checksum, av.checksum);
        SIM_CHECK(finish_season(c));
        SIM_CHECK(finish_season(decoded.value()));
        SIM_CHECK_EQ(c.view().checksum, decoded.value().view().checksum);
        bool has_market = false;
        const CampaignView final_v = c.view();
        for (const std::string& b : final_v.provinces[0].buildings) has_market = has_market || b == "market";
        SIM_CHECK(!has_market);
    }
    // Part 2: recruitment started in season 1 is paused while p1 is besieged, so the queue is
    // still running in season 2; cancelling it drafts CancelRecruit and refunds at P2.
    {
        std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
        res[0] = resource_line(5000, 75, 0, "");
        const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "," +
                                   army_one(2, "host", "samnium", "p1", 11) + "]";
        const std::string extra = R"("gold":500,"grain":1000,"recruits":300,"influence":0)";
        const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
        const std::string text = make_chain_fixture(2, res, armies, extra, victory, true);
        auto created = Campaign::create(text, 42);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign& c = created.value();
        SIM_CHECK(c.order_recruit(1, "base:slingers").ok());
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(finish_season(c));
        CampaignView before = c.view();
        SIM_CHECK_EQ(before.season, 2U);
        SIM_CHECK_EQ(before.provinces[0].recruit_queued, std::string("base:slingers"));
        SIM_CHECK_EQ(before.provinces[0].recruit_left, 1);
        SIM_CHECK(before.pending_orders.empty());
        const std::int64_t gold_before = before.countries[0].gold_milli;
        const std::int64_t grain_before = before.countries[0].grain_milli;
        const std::int32_t recruits_before = before.countries[0].recruits;

        SIM_CHECK(c.cancel_recruit(1).ok());
        CampaignView pv = c.view();
        SIM_CHECK(pv.pending_orders.size() == 1U);
        SIM_CHECK_EQ(pv.pending_orders[0], std::string("cancel_recruit:p1"));
        SIM_CHECK_EQ(pv.countries[0].gold_milli, gold_before + 21600);  // exact paid spring cost
        SIM_CHECK_EQ(pv.countries[0].grain_milli, grain_before + 1000);
        SIM_CHECK_EQ(pv.countries[0].recruits, recruits_before + 80);
        SIM_CHECK(pv.provinces[0].recruit_queued.empty());
        auto none = c.cancel_recruit(2);
        SIM_CHECK(!none.ok());
        SIM_CHECK_EQ(none.error().key, std::string("no_recruit_order"));
        SIM_CHECK(c.commit_orders().ok());
        SIM_CHECK(c.advance_work().ok());
        CampaignView av = c.view();
        SIM_CHECK(av.pending_orders.empty());
        SIM_CHECK_EQ(av.countries[0].gold_milli, gold_before + 21600);
        SIM_CHECK_EQ(av.countries[0].grain_milli, grain_before + 1000);
        SIM_CHECK_EQ(av.countries[0].recruits, recruits_before + 80);
        SIM_CHECK(av.provinces[0].recruit_queued.empty());
        SIM_CHECK(log_contains(av, "recruit_cancel:p1:base:slingers"));
        SIM_CHECK(finish_season(c));
        bool saw_slingers = false;
        for (const CampaignArmyView& a : c.view().armies) {
            for (const CampaignRegimentView& r : a.regiments) saw_slingers = saw_slingers || r.unit_key == "base:slingers";
        }
        SIM_CHECK(!saw_slingers);
    }
}

SIM_TEST(stage5_p2_draft_skipped_logs_draft_cancelled) {
    auto game = load_game_content({IMPERIUM_CONTENT_DIR "/base", IMPERIUM_CONTENT_DIR "/examples/campanian_guard"});
    SIM_CHECK(game.ok());
    if (!game.ok()) return;
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(10000, 98, 0, "");
    res[1] = resource_line(1000, 50, 0, "");
    const std::string armies =
        R"([{"key":"legio","name_key":"a","country":"rome","province":"p1","supplied":true,"baggage_grain":2,"regiments":[)"
        R"({"id":1,"unit":"campanian_guard:guard","men":100}]}])";
    const std::string extra = R"("gold":60,"grain":100,"recruits":0,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42, game.value().events.events());
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign& c = created.value();
    CampaignView v = c.view();
    SIM_CHECK(v.event.pending);
    SIM_CHECK_EQ(v.event.event_key, std::string("campanian_guard:veterans"));
    SIM_CHECK(c.choose_event(0).ok());  // P2 spends 15 gold (15000 milli)
    // Both drafts are affordable at Planning (60 gold: farm 24, then market 30).
    SIM_CHECK(c.order_build(1, "farm").ok());
    SIM_CHECK(c.order_build(2, "market").ok());
    v = c.view();
    SIM_CHECK(v.pending_orders.size() == 2U);
    SIM_CHECK_EQ(v.countries[0].gold_milli, 6000);
    SIM_CHECK_EQ(v.provinces[0].build_queued, std::string("farm"));
    SIM_CHECK_EQ(v.provinces[1].build_queued, std::string("market"));
    SIM_CHECK(c.commit_orders().ok());
    SIM_CHECK(c.advance_work().ok());  // P2: event -15 gold, farm 24 gold ok, market 30 gold fails
    v = c.view();
    SIM_CHECK(v.stage == SeasonStage::March);
    SIM_CHECK(v.pending_orders.empty());
    SIM_CHECK_EQ(v.countries[0].gold_milli, 21000);
    SIM_CHECK_EQ(v.countries[0].gold_milli, 60000 - 15000 - 24000);
    SIM_CHECK_EQ(v.provinces[0].build_queued, std::string("farm"));
    SIM_CHECK_EQ(v.provinces[0].build_left, 2);
    SIM_CHECK(v.provinces[1].build_queued.empty());
    SIM_CHECK_EQ(v.provinces[1].build_left, 0);
    SIM_CHECK(log_contains(v, "event:campanian_guard:veterans:choice=0"));
    SIM_CHECK(log_contains(v, "build_order:p1:farm"));
    SIM_CHECK(log_contains(v, "draft_cancelled:order_build:p2:market"));
    SIM_CHECK(!log_contains(v, "build_order:p2:market"));
    SIM_CHECK(v.provinces[1].buildings.empty());
    SIM_CHECK(finish_season(c));  // the failed draft does not fail the season
    SIM_CHECK_EQ(c.view().season, 2U);
}

SIM_TEST(stage5_pending_order_codec_strict_validation) {
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(5000, 75, 0, "\"farm\"");
    const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "]";
    const std::string extra = R"("gold":500,"grain":1000,"recruits":300,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    SIM_CHECK(created.value().order_build(1, "market").ok());
    const std::vector<std::uint8_t> state = created.value().encode_state();
    auto refresh = [](std::vector<std::uint8_t>& bytes) {
        sim::foundation::Fnv1a64 h;
        h.update(bytes.data(), bytes.size() - 8);
        const std::uint64_t v = h.value();
        for (int i = 0; i < 8; ++i) bytes[bytes.size() - 8 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    auto decodes = [&](const std::vector<std::uint8_t>& bytes) {
        return Campaign::decode_state(text, 42, {}, bytes).ok();
    };
    SIM_CHECK(decodes(state));
    // One pending OrderBuild:p1:market record trails the log: count(4) + kind(1) + province(4)
    // + enemy(4) + str(4+6) + number(4) + cede(1) = 28 bytes before the 8-byte state checksum.
    const std::size_t kind_off = state.size() - 32;
    const std::size_t province_off = state.size() - 31;
    const std::size_t text_off = state.size() - 19;
    const std::size_t count_off = state.size() - 36;
    std::vector<std::uint8_t> bad_kind = state;
    bad_kind[kind_off] = 99;
    refresh(bad_kind);
    SIM_CHECK(!decodes(bad_kind));
    std::vector<std::uint8_t> bad_province = state;
    bad_province[province_off] = 0xE7;
    bad_province[province_off + 1] = 0x03;
    bad_province[province_off + 2] = 0x00;
    bad_province[province_off + 3] = 0x00;  // province 999
    refresh(bad_province);
    SIM_CHECK(!decodes(bad_province));
    std::vector<std::uint8_t> bad_building = state;
    for (std::size_t i = 0; i < 6; ++i) bad_building[text_off + i] = 'x';
    refresh(bad_building);
    SIM_CHECK(!decodes(bad_building));
    std::vector<std::uint8_t> bad_count = state;
    bad_count[count_off] = 0x01;
    bad_count[count_off + 1] = 0x01;  // 257 pending drafts
    bad_count[count_off + 2] = 0x00;
    bad_count[count_off + 3] = 0x00;
    refresh(bad_count);
    SIM_CHECK(!decodes(bad_count));
}

SIM_TEST(stage5_preview_draft_cancel_chain_matches_submit) {
    static const std::vector<EventDef> kNoEvents;
    std::vector<std::string> res(8, resource_line(1000, 50, 0, ""));
    res[0] = resource_line(5000, 75, 0, "\"farm\",\"barracks\"");
    const std::string armies = "[" + army_one(1, "legio", "rome", "p1", 1) + "]";
    const std::string extra = R"("gold":500,"grain":1000,"recruits":300,"influence":0)";
    const std::string victory = R"({"player_country":"rome","seasons":16,"original_capital":"p1","fortresses":[],"fortresses_needed":0,"require_original_capital":true})";
    const std::string text = make_chain_fixture(2, res, armies, extra, victory, false);
    auto make_session = [&](const std::string& id) {
        StartSpec spec;
        spec.session_id = id;
        spec.scenario = "chain";
        spec.scenario_json = text;
        spec.seed = 42;
        return Session::create_campaign(spec, kNoEvents);
    };
    auto env_for = [](const View& v, std::uint32_t rev, const std::string& rid, const std::string& kind,
                      std::map<std::string, std::string> payload = {}) {
        CommandEnvelope e;
        e.session_id = v.session_id;
        e.expected_revision = rev;
        e.request_id = rid;
        e.kind = kind;
        e.payload = std::move(payload);
        return e;
    };

    // 1. Valid draft/cancel/commit chain preview: no session mutation, and submitting the same
    // chain reaches the forecast phase/revision with the cancelled draft gone.
    {
        auto created = make_session("pv-cancel");
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        auto& session = created.value();
        const View before = session->query().value();
        auto snap_before = session->snapshot();
        SIM_CHECK(snap_before.ok());
        auto chain = session->preview({
            env_for(before, 0, "c1", "order_build", {{"province", "1"}, {"building", "market"}}),
            env_for(before, 1, "c2", "cancel_build", {{"province", "1"}}),
            env_for(before, 2, "c3", "order_build", {{"province", "1"}, {"building", "temple"}}),
            env_for(before, 3, "c4", "commit_orders"),
        });
        SIM_CHECK(chain.ok());
        SIM_CHECK(chain.value().ok);
        SIM_CHECK(chain.value().phase == SessionPhase::Resolving);
        SIM_CHECK_EQ(chain.value().revision, 4U);
        const View still = session->query().value();
        SIM_CHECK(still.phase == SessionPhase::Planning);
        SIM_CHECK_EQ(still.revision, 0U);
        SIM_CHECK_EQ(still.checksum, before.checksum);
        auto snap_after = session->snapshot();
        SIM_CHECK(snap_after.ok());
        SIM_CHECK(snap_after.value() == snap_before.value());

        SIM_CHECK(session->submit(env_for(before, 0, "c1", "order_build", {{"province", "1"}, {"building", "market"}})).ok());
        SIM_CHECK(session->submit(env_for(before, 1, "c2", "cancel_build", {{"province", "1"}})).ok());
        SIM_CHECK(session->submit(env_for(before, 2, "c3", "order_build", {{"province", "1"}, {"building", "temple"}})).ok());
        SIM_CHECK(session->submit(env_for(before, 3, "c4", "commit_orders")).ok());
        View after = session->query().value();
        SIM_CHECK(after.phase == chain.value().phase);
        SIM_CHECK_EQ(after.revision, chain.value().revision);
        SIM_CHECK(after.campaign.stage == SeasonStage::Diplomacy);
        SIM_CHECK(after.campaign.pending_orders.size() == 1U);
        SIM_CHECK_EQ(after.campaign.pending_orders[0], std::string("order_build:p1:temple"));
        const std::int64_t gold0 = before.campaign.countries[0].gold_milli;
        SIM_CHECK_EQ(after.campaign.countries[0].gold_milli, gold0 - 28000);
        SIM_CHECK_EQ(after.campaign.provinces[0].build_queued, std::string("temple"));
        SIM_CHECK(session->advance(1).ok());  // P2 applies the remaining draft
        after = session->query().value();
        SIM_CHECK(after.campaign.stage == SeasonStage::March);
        SIM_CHECK(after.campaign.pending_orders.empty());
        SIM_CHECK_EQ(after.campaign.countries[0].gold_milli, gold0 - 28000);
        SIM_CHECK_EQ(after.campaign.provinces[0].build_queued, std::string("temple"));
        SIM_CHECK(log_contains(after.campaign, "build_order:p1:temple"));
        SIM_CHECK(!log_contains(after.campaign, "build_order:p1:market"));
    }

    // 2. Pending first draft blocks a conflicting second draft: preview error == submit error.
    {
        auto ca = make_session("pv-busy-a");
        auto cb = make_session("pv-busy-b");
        SIM_CHECK(ca.ok() && cb.ok());
        if (!ca.ok() || !cb.ok()) return;
        auto& sa = ca.value();
        auto& sb = cb.value();
        const View va = sa->query().value();
        const View vb = sb->query().value();
        auto p = sa->preview({
            env_for(va, 0, "b1", "order_build", {{"province", "1"}, {"building", "market"}}),
            env_for(va, 1, "b2", "order_build", {{"province", "1"}, {"building", "temple"}}),
        });
        SIM_CHECK(p.ok());
        SIM_CHECK(!p.value().ok);
        SIM_CHECK_EQ(p.value().error.key, std::string("build_slot_busy"));
        SIM_CHECK_EQ(p.value().error.field, std::string("building"));
        SIM_CHECK_EQ(p.value().error.detail, std::string("market"));
        SIM_CHECK(sa->query().value().revision == 0U);
        SIM_CHECK_EQ(sa->query().value().checksum, va.checksum);
        SIM_CHECK(sb->submit(env_for(vb, 0, "b1", "order_build", {{"province", "1"}, {"building", "market"}})).ok());
        const View vb1 = sb->query().value();
        auto r = sb->submit(env_for(vb, 1, "b2", "order_build", {{"province", "1"}, {"building", "temple"}}));
        SIM_CHECK(!r.ok());
        if (p.ok() && !r.ok()) {
            SIM_CHECK(p.value().error.code == r.error().code);
            SIM_CHECK_EQ(p.value().error.field, r.error().field);
            SIM_CHECK_EQ(p.value().error.key, r.error().key);
            SIM_CHECK_EQ(p.value().error.detail, r.error().detail);
        }
        SIM_CHECK_EQ(sb->query().value().revision, 1U);
        SIM_CHECK_EQ(sb->query().value().checksum, vb1.checksum);
    }

    // 3. Cancelling a drafted order then cancelling again: free withdrawal, then no_build_order
    // in preview and submit alike without mutating the previewing session.
    {
        auto ca = make_session("pv-nocancel-a");
        auto cb = make_session("pv-nocancel-b");
        SIM_CHECK(ca.ok() && cb.ok());
        if (!ca.ok() || !cb.ok()) return;
        auto& sa = ca.value();
        auto& sb = cb.value();
        const View va = sa->query().value();
        const View vb = sb->query().value();
        auto snap_a = sa->snapshot();
        SIM_CHECK(snap_a.ok());
        auto p = sa->preview({
            env_for(va, 0, "n1", "order_build", {{"province", "1"}, {"building", "market"}}),
            env_for(va, 1, "n2", "cancel_build", {{"province", "1"}}),
            env_for(va, 2, "n3", "cancel_build", {{"province", "1"}}),
        });
        SIM_CHECK(p.ok());
        SIM_CHECK(!p.value().ok);
        SIM_CHECK_EQ(p.value().error.key, std::string("no_build_order"));
        SIM_CHECK_EQ(p.value().error.field, std::string("building"));
        SIM_CHECK_EQ(p.value().error.detail, std::string("p1"));
        SIM_CHECK(sa->query().value().revision == 0U);
        SIM_CHECK_EQ(sa->query().value().checksum, va.checksum);
        auto snap_a2 = sa->snapshot();
        SIM_CHECK(snap_a2.ok());
        SIM_CHECK(snap_a2.value() == snap_a.value());
        SIM_CHECK(sb->submit(env_for(vb, 0, "n1", "order_build", {{"province", "1"}, {"building", "market"}})).ok());
        SIM_CHECK(sb->submit(env_for(vb, 1, "n2", "cancel_build", {{"province", "1"}})).ok());
        const View vb2 = sb->query().value();
        auto r = sb->submit(env_for(vb, 2, "n3", "cancel_build", {{"province", "1"}}));
        SIM_CHECK(!r.ok());
        if (p.ok() && !r.ok()) {
            SIM_CHECK(p.value().error.code == r.error().code);
            SIM_CHECK_EQ(p.value().error.field, r.error().field);
            SIM_CHECK_EQ(p.value().error.key, r.error().key);
            SIM_CHECK_EQ(p.value().error.detail, r.error().detail);
        }
        SIM_CHECK_EQ(sb->query().value().revision, 2U);
        SIM_CHECK_EQ(sb->query().value().checksum, vb2.checksum);
        SIM_CHECK_EQ(sb->query().value().checksum, vb.checksum);
        SIM_CHECK(sb->query().value().campaign.pending_orders.empty());
    }
}

SIM_TEST(campaign_battle_stance_changes_player_orders_and_survives_snapshot) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json");
    static const std::vector<EventDef> kNoEvents;
    StartSpec spec;
    spec.session_id = "st";
    spec.scenario = "italy";
    spec.scenario_json = text;
    spec.seed = 42;
    auto created = Session::create_campaign(spec, kNoEvents);
    SIM_CHECK(created.ok());
    auto session = std::move(created.value());
    auto env = [&](Session& s, const std::string& rid, const std::string& kind,
                   std::map<std::string, std::string> payload = {}) {
        const View cur = s.query().value();
        CommandEnvelope e;
        e.session_id = cur.session_id;
        e.expected_revision = cur.revision;
        e.request_id = rid;
        e.kind = kind;
        e.payload = std::move(payload);
        return e;
    };
    SIM_CHECK(session->submit(env(*session, "o1", "set_order", {{"army", "1"}, {"path", "5"}})).ok());
    SIM_CHECK(session->submit(env(*session, "o2", "commit_orders")).ok());
    int guard = 0;
    while (guard++ < 100 && session->query().value().phase == SessionPhase::Resolving) {
        SIM_CHECK(session->advance(1).ok());
    }
    View v = session->query().value();
    SIM_CHECK(v.phase == SessionPhase::Deployment);
    if (v.phase != SessionPhase::Deployment) return;
    SIM_CHECK(v.campaign.battle_stance == "standard");

    // Unknown tactics are rejected by preview and submit without side effects.
    auto pv = session->preview({env(*session, "p1", "commit_plan", {{"stance", "charge"}})});
    SIM_CHECK(pv.ok() && !pv.value().ok && pv.value().error.key == "unknown_stance");
    SIM_CHECK(!session->submit(env(*session, "p2", "auto_battle", {{"stance", "charge"}})).ok());
    auto pv_ok = session->preview({env(*session, "p3", "commit_plan", {{"stance", "hold"}})});
    SIM_CHECK(pv_ok.ok() && pv_ok.value().ok && pv_ok.value().phase == SessionPhase::Fighting);
    SIM_CHECK(session->query().value().phase == SessionPhase::Deployment);

    auto snap = session->snapshot();
    SIM_CHECK(snap.ok());
    auto standard = std::move(Session::restore_campaign(snap.value(), "st-a", kNoEvents).value());
    auto held = std::move(Session::restore_campaign(snap.value(), "st-b", kNoEvents).value());
    SIM_CHECK(standard->submit(env(*standard, "c1", "commit_plan")).ok());
    SIM_CHECK(held->submit(env(*held, "c1", "commit_plan", {{"stance", "hold"}})).ok());
    const View vh = held->query().value();
    SIM_CHECK(vh.phase == SessionPhase::Fighting);
    SIM_CHECK(vh.campaign.battle_stance == "hold");
    SIM_CHECK(vh.campaign.checksum != standard->query().value().campaign.checksum);

    SIM_CHECK(standard->advance(200).ok());
    SIM_CHECK(held->advance(200).ok());
    Frame fa, fb;
    SIM_CHECK(standard->write_frame(fa).ok());
    SIM_CHECK(held->write_frame(fb).ok());
    SIM_CHECK_EQ(fa.items.size(), fb.items.size());
    bool differs = false;
    for (std::size_t i = 0; i < fa.items.size() && i < fb.items.size(); ++i) {
        differs = differs || fa.items[i].x_mm != fb.items[i].x_mm || fa.items[i].y_mm != fb.items[i].y_mm;
    }
    SIM_CHECK(differs);  // the held line did not advance

    // The tactic survives a snapshot mid-battle: the restored battle replays to the same frame.
    auto snap_mid = held->snapshot();
    SIM_CHECK(snap_mid.ok());
    auto again = Session::restore_campaign(snap_mid.value(), "st-c", kNoEvents);
    SIM_CHECK(again.ok());
    if (!again.ok()) return;
    Frame fc;
    SIM_CHECK(again.value()->write_frame(fc).ok());
    SIM_CHECK_EQ(fc.items.size(), fb.items.size());
    for (std::size_t i = 0; i < fc.items.size() && i < fb.items.size(); ++i) {
        SIM_CHECK_EQ(fc.items[i].x_mm, fb.items[i].x_mm);
        SIM_CHECK_EQ(fc.items[i].y_mm, fb.items[i].y_mm);
    }
    SIM_CHECK(again.value()->query().value().campaign.battle_stance == "hold");

    // The tactic is cleared once the battle is accepted.
    SIM_CHECK(held->advance(100000).ok());
    SIM_CHECK(held->query().value().phase == SessionPhase::Report);
    SIM_CHECK(held->submit(env(*held, "r1", "accept_report")).ok());
    SIM_CHECK(held->query().value().campaign.battle_stance == "standard");
}

SIM_TEST(campaign_battle_orders_of_single_regiments) {
    static const std::vector<EventDef> kNoEvents;
    StartSpec spec;
    spec.session_id = "plan";
    spec.scenario = "italy_slice";
    spec.scenario_json = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    spec.seed = 44;
    auto created = Session::create_campaign(spec, kNoEvents);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    std::unique_ptr<Session> session = std::move(created.value());
    int request = 0;
    auto send = [&](Session& s, const std::string& kind, std::map<std::string, std::string> payload = {}) {
        const View cur = s.query().value();
        CommandEnvelope e;
        e.session_id = cur.session_id;
        e.expected_revision = cur.revision;
        e.request_id = "r" + std::to_string(++request);
        e.kind = kind;
        e.payload = std::move(payload);
        return s.submit(e);
    };
    // Wait until somebody attacks.
    for (int season = 0; season < 40 && session->query().value().phase == SessionPhase::Planning; ++season) {
        const View v = session->query().value();
        for (std::size_t i = 0; v.campaign.event.pending && i < v.campaign.event.choice_available.size(); ++i) {
            if (v.campaign.event.choice_available[i] && send(*session, "choose_event", {{"choice", std::to_string(i)}}).ok()) break;
        }
        SIM_CHECK(send(*session, "commit_orders").ok());
        for (int guard = 0; guard < 500 && session->query().value().phase == SessionPhase::Resolving; ++guard) SIM_CHECK(session->advance(1).ok());
    }
    SIM_CHECK(session->query().value().phase == SessionPhase::Deployment);
    if (session->query().value().phase != SessionPhase::Deployment) return;
    const BattlePlanView start = session->battle_plan().value();
    SIM_CHECK(!start.enemy_array.empty());  // an enemy general has drawn up his army
    SIM_CHECK(!start.regiments.empty());
    SIM_CHECK(!session->query().value().campaign.battle_orders);
    Frame frame;
    SIM_CHECK(session->write_frame(frame).ok());
    std::uint64_t foe = 0;
    for (const FrameItem& it : frame.items) if (static_cast<int>(it.side) != start.player_side) foe = it.token;

    // One regiment goes to the corner, stands deep and attacks a chosen enemy after a delay.
    const RegimentPlan& first = start.regiments.front();
    const std::int64_t y = start.player_side == 0 ? 11000 : 229000;
    const std::string id = std::to_string(first.token);
    const std::string order = id + " 22000 " + std::to_string(y) + " 2 advance 20 - " + std::to_string(foe) + " 60000,120000/90000,125000";
    SIM_CHECK(send(*session, "deploy", {{"plan", order}}).ok());
    SIM_CHECK(session->query().value().phase == SessionPhase::Deployment);
    SIM_CHECK(session->query().value().campaign.battle_orders);
    auto mine = [&](Session& s) {
        const BattlePlanView now = s.battle_plan().value();
        for (const RegimentPlan& rp : now.regiments) if (rp.token == first.token) return rp;
        return RegimentPlan{};
    };
    const RegimentPlan moved = mine(*session);
    SIM_CHECK_EQ(moved.pos.x, 22000);
    SIM_CHECK(moved.ranks == Ranks::Deep);
    SIM_CHECK(moved.order.type == OrderType::Flank);
    SIM_CHECK_EQ(moved.order.delay_ticks, 400);
    SIM_CHECK_EQ(moved.order.focus_token, foe);
    SIM_CHECK_EQ(moved.order.waypoints.size(), 2U);

    // Wrong orders are refused and leave the accepted ones as they were.
    const std::uint64_t before = session->query().value().campaign.checksum;
    const std::string at = id + " 22000 " + std::to_string(y);
    for (const std::string& bad : {std::string("rubbish"), id + " 22000 120000 0 hold 0 - 0 -", std::to_string(foe) + " 22000 11000 0 hold 0 - 0 -",
                                   at + " 3 hold 0 - 0 -", at + " 0 hold 5 - 0 -", at + " 0 reserve 0 - 0 -", at + " 0 reserve 0 ally" + id + " 0 -",
                                   at + " 0 advance 0 - " + id + " -", at + " 0 hold 0 - 0 1,1", at + " 0 hold 0 - 0 -;" + at + " 0 hold 0 - 0 -"}) {
        SIM_CHECK(!send(*session, "deploy", {{"plan", bad}}).ok());
        SIM_CHECK_EQ(session->query().value().campaign.checksum, before);
    }
    // The front turned at the deployment.
    bool turned = false;  // wherever the others leave room for it
    for (int x = 60000; x <= 300000 && !turned; x += 20000) {
        turned = send(*session, "deploy", {{"plan", id + " " + std::to_string(x) + " " + std::to_string(start.player_side == 0 ? 30000 : 210000) + " 0 hold 0 - 0 - 45000"}}).ok();
    }
    SIM_CHECK(turned);
    SIM_CHECK_EQ(mine(*session).heading_mdeg, 45000);
    SIM_CHECK(!send(*session, "deploy", {{"plan", at + " 0 hold 0 - 0 - 360000"}}).ok());
    for (const char* when : {"t45", "line", "near60"}) SIM_CHECK(send(*session, "deploy", {{"plan", at + " 0 reserve 0 " + when + " 0 -"}}).ok());
    SIM_CHECK(mine(*session).order.reserve.near_mm == 60000);
    SIM_CHECK(send(*session, "deploy", {{"plan", order}}).ok());

    // The orders survive a save before and during the battle.
    auto reload = [&](Session& s, const char* name) {
        auto image = s.snapshot();
        SIM_CHECK(image.ok());
        auto again = Session::restore_campaign(image.value(), name, kNoEvents);
        SIM_CHECK(again.ok());
        return std::move(again.value());
    };
    std::unique_ptr<Session> copy = reload(*session, "copy");
    SIM_CHECK_EQ(mine(*copy).pos.x, 22000);
    SIM_CHECK(send(*session, "commit_plan").ok());
    SIM_CHECK(send(*copy, "commit_plan").ok());
    SIM_CHECK(session->advance(300).ok());
    // Orders in the middle of the fight, and a save after them: the battle goes on the same way.
    const BattleOrdersView doing = session->battle_orders().value();
    SIM_CHECK(doing.open && doing.cheers >= 1 && !doing.general_leads);
    SIM_CHECK_EQ(doing.regiments.size(), session->battle_plan().value().regiments.size());
    const std::uint64_t still = session->query().value().battle_tick;
    for (const std::string& bad : {std::string(), std::string("rubbish"), id + " hold 0 -", id + " reserve 0 - -", id + " move 0 - -", id + " hold 0 3 -",
                                   id + " hold 0 - - 360000", id + " hold 0 - - - run", id + " hold 0 - - - walk", id + " charge 0 - - 90000",
                                   std::to_string(foe) + " hold 0 - -", id + " hold 0 - -;" + id + " hold 0 - -", id + " withdraw 0 - -;" + std::to_string(foe) + " hold 0 - -"}) {
        SIM_CHECK(!send(*session, "battle_order", {{"orders", bad}}).ok());
    }
    SIM_CHECK(!send(*session, "battle_order", {{"cheer", std::to_string(foe)}}).ok());
    SIM_CHECK(!send(*session, "battle_order", {{"lead", "2"}}).ok());
    for (const std::string& bad : {std::string(), std::string("1"), "2 " + id, "1 " + std::to_string(foe), std::string("1 x")}) {
        SIM_CHECK(!send(*session, "battle_order", {{"flame", bad}}).ok());
    }
    SIM_CHECK(!send(*session, "battle_order", {}).ok());
    SIM_CHECK(!session->battle_orders().value().regiments.front().on_the_way);
    SIM_CHECK(send(*session, "battle_order", {{"orders", id + " withdraw 0 1 -"}}).ok());
    SIM_CHECK_EQ(session->query().value().battle_tick, still);
    SIM_CHECK(session->advance(60).ok());
    SIM_CHECK(send(*session, "battle_order", {{"orders", id + " move 0 - 90000,90000/100000,120000 45000 run"}}).ok());
    SIM_CHECK_EQ(session->battle_orders().value().regiments.front().face_mdeg, 45000);
    SIM_CHECK(session->battle_orders().value().regiments.front().run);
    SIM_CHECK(send(*session, "battle_order", {{"cheer", id}}).ok());
    SIM_CHECK(session->advance(30).ok());
    copy = reload(*session, "fight");
    SIM_CHECK_EQ(copy->battle_orders().value().cheers, session->battle_orders().value().cheers);
    for (Session* s : {session.get(), copy.get()}) SIM_CHECK(send(*s, "battle_order", {{"lead", "1"}}).ok());
    SIM_CHECK(session->battle_orders().value().general_leads);
    SIM_CHECK(session->advance(100000).ok());
    SIM_CHECK(copy->advance(100000).ok());
    SIM_CHECK(session->battle_result() != nullptr && copy->battle_result() != nullptr);
    SIM_CHECK_EQ(session->battle_result()->checksum, copy->battle_result()->checksum);
    std::int64_t dead = 0, kills = 0;
    for (const RegimentOutcome& o : session->battle_result()->outcomes) dead += o.dead, kills += o.kills;
    SIM_CHECK(dead > 0 && kills <= dead + 2 && kills + 60 >= dead);
    SIM_CHECK(send(*session, "accept_report").ok());
    SIM_CHECK(!session->query().value().campaign.battle_orders);
}

namespace {
std::string slice_with(const std::string& from, const std::string& to) {
    std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    const std::size_t at = text.find(from);
    if (at == std::string::npos) return {};
    return text.replace(at, from.size(), to);
}
// The first answer that can be paid for; nothing when there is no event.
void answer_event(Campaign& c) {
    const CampaignEventView e = c.view().event;
    for (std::size_t i = 0; e.pending && i < e.choice_available.size(); ++i) {
        if (e.choice_available[i]) {
            SIM_CHECK(c.choose_event(i).ok());
            return;
        }
    }
}
bool next_season(Campaign& c) {
    answer_event(c);
    return c.commit_orders().ok() && finish_season(c);
}
bool logged(const CampaignView& v, const std::string& prefix) {
    for (const std::string& l : v.log) {
        if (l.compare(0, prefix.size(), prefix) == 0) return true;
    }
    return false;
}
}  // namespace

SIM_TEST(ai_styles_are_validated_and_shown) {
    auto ok = Campaign::create(slice_with("", ""), 42);
    SIM_CHECK(ok.ok());
    if (!ok.ok()) return;
    std::set<std::string> styles;
    for (const CampaignCountryView& c : ok.value().view().countries) {
        SIM_CHECK(!c.ai_style.empty());  // Rome has one too: the player may lead somebody else
        styles.insert(c.ai_style);
    }
    SIM_CHECK(styles.size() >= 2);  // drawn by the rulers, not the same for all
    auto unknown = Campaign::create(slice_with("\"ai_style\": \"raider\"", "\"ai_style\": \"pirate\""), 42);
    SIM_CHECK(!unknown.ok() && unknown.error().key == "unknown_ai_style");
    auto stance = Campaign::create(slice_with("\"battle\": \"flank\"", "\"battle\": \"charge\""), 42);
    SIM_CHECK(!stance.ok() && stance.error().key == "unknown_stance");
    auto unit = Campaign::create(slice_with("\"units\": [", "\"units\": [\"base:elephants\","), 42);
    SIM_CHECK(!unit.ok() && unit.error().key == "unknown_unit");
}

SIM_TEST(ai_styles_make_every_campaign_eventful) {
    // The AI rules all six countries; over a few seeds it must fight, take land, trade and settle.
    std::string text = slice_with("\"ai_develop\": true,", "\"ai_develop\": true, \"autoplay\": true,");
    bool captured = false, declared = false, treaty = false, traded = false, glory_battle = false, glory_city = false;
    std::set<std::uint64_t> sums;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        int guard = 0;
        while (!c.finished() && guard++ < 24) {
            SIM_CHECK(c.commit_orders().ok());
            SIM_CHECK(finish_season(c));
            if (guard != 7) continue;
            // Snapshot in the middle: the restored campaign must keep playing identically.
            auto restored = Campaign::decode_state(text, seed, {}, c.encode_state());
            auto cloned = c.clone();
            SIM_CHECK(restored.ok() && cloned.ok());
            if (!restored.ok() || !cloned.ok()) return;
            for (int i = 0; i < 3; ++i) {
                SIM_CHECK(restored.value().commit_orders().ok() && finish_season(restored.value()));
                SIM_CHECK(cloned.value().commit_orders().ok() && finish_season(cloned.value()));
            }
            SIM_CHECK_EQ(restored.value().view().checksum, cloned.value().view().checksum);
        }
        const CampaignView v = c.view();
        sums.insert(v.checksum);
        captured = captured || logged(v, "capture:");
        declared = declared || logged(v, "war_declared:");
        treaty = treaty || logged(v, "treaty:");
        traded = traded || logged(v, "trade_by:");
        for (const std::string& l : v.log) {
            if (l.compare(0, 6, "glory:") != 0) continue;
            glory_battle = glory_battle || l.find(":battle:") != std::string::npos;
            glory_city = glory_city || l.find(":city:") != std::string::npos;
        }
    }
    SIM_CHECK(captured);
    SIM_CHECK(declared);
    SIM_CHECK(treaty);
    SIM_CHECK(traded);
    SIM_CHECK(glory_battle);
    SIM_CHECK(glory_city);
    SIM_CHECK_EQ(sums.size(), std::size_t{6});
}

SIM_TEST(player_annexes_occupied_land_in_a_slice_peace) {
    // The AI wages Rome's war; as soon as the enemy would accept, the player demands an occupied city.
    std::string text = slice_with("\"ai_develop\": true,", "\"ai_develop\": true, \"autoplay\": true,");
    int annexed = 0, refused = 0;
    for (std::uint64_t seed = 1; seed <= 12 && annexed == 0; ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        for (int guard = 0; !c.finished() && guard < 36 && annexed == 0; ++guard) {
            const CampaignView v = c.view();
            for (const CampaignProvinceView& p : v.provinces) {
                if (p.owner == 1 || p.controller != 1) continue;
                const std::int32_t glory = v.countries[0].glory;
                Status st = c.propose_peace(p.owner, true, p.id);
                if (!st.ok()) {
                    ++refused;
                    continue;
                }
                const CampaignView after = c.view();  // drafts are projected
                SIM_CHECK_EQ(after.provinces[p.id - 1].owner, 1U);
                SIM_CHECK(after.countries[0].glory >= glory + 5);
                for (const CampaignProvinceView& q : after.provinces) SIM_CHECK(q.owner != p.owner || q.controller != 1U);
                ++annexed;
                break;
            }
            SIM_CHECK(c.commit_orders().ok());
            SIM_CHECK(finish_season(c));
        }
    }
    SIM_CHECK(annexed > 0);
    (void)refused;
}

SIM_TEST(ai_demands_land_from_the_player_with_a_warning) {
    // A passive Rome loses land; every annexation must be announced at least two seasons earlier.
    const std::string text = slice_with("", "");
    int demanded = 0, annexed = 0;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        std::map<std::string, std::uint32_t> warned;
        int guard = 0;
        while (!c.finished() && guard++ < 24) {
            const std::uint32_t season = c.season();
            answer_event(c);
            const std::size_t before = c.view().log.size();
            SIM_CHECK(c.commit_orders().ok());
            SIM_CHECK(finish_season(c));
            const CampaignView v = c.view();
            if (v.log.size() < before) break;  // the journal has been trimmed: later entries cannot be told apart
            for (std::size_t i = before; i < v.log.size(); ++i) {
                std::vector<std::string> part;
                std::stringstream in(v.log[i]);
                for (std::string x; std::getline(in, x, ':');) part.push_back(x);
                if (part[0] == "peace_demand") {
                    ++demanded;
                    warned[part[1]] = season;
                } else if (part[0] == "treaty" && part[2] == "rome") {
                    ++annexed;
                    SIM_CHECK(warned.count(part[1]) == 1 && warned[part[1]] + 2 <= season);
                }
            }
        }
    }
    SIM_CHECK(demanded > 0);
    SIM_CHECK(annexed > 0);
}

namespace {
// The slice with a rich, influential and pious Rome: rules can be tried without waiting for money.
std::string rich_slice() {
    std::string text = slice_with("\"piety_start\": 30,", "\"piety_start\": 60,");
    const std::size_t rome = text.find("\"name_key\": \"country.rome\"");
    auto set = [&](const std::string& field, const std::string& value) {
        const std::size_t at = text.find("\"" + field + "\": ", rome) + field.size() + 4;
        text.replace(at, text.find(',', at) - at, value);
    };
    set("gold", "5000");
    set("influence", "50");
    return text;
}
std::uint32_t province_id(const CampaignView& v, const std::string& key) {
    for (const CampaignProvinceView& p : v.provinces) {
        if (p.key == key) return p.id;
    }
    return 0;
}
int level_of(const CampaignProvinceView& p, const std::string& building) {
    for (std::size_t i = 0; i < p.buildings.size(); ++i) {
        if (p.buildings[i] == building) return p.levels[i];
    }
    return 0;
}
}  // namespace

SIM_TEST(realm_buildings_have_levels_slots_and_requirements) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignView v = c.view();
    const std::uint32_t capua = province_id(v, "capua"), roma = province_id(v, "roma"), tibur = province_id(v, "tibur");
    SIM_CHECK_EQ(v.provinces[capua - 1].slots, 6);  // 30 000 people
    SIM_CHECK_EQ(v.provinces[roma - 1].slots, 8);   // 35 000 people and the capital
    // Requirements name what is missing.
    SIM_CHECK_EQ(c.order_build(capua, "circus").error().key, std::string("unknown_building"));
    SIM_CHECK_EQ(c.order_build(tibur, "port").error().key, std::string("coast_required"));
    SIM_CHECK_EQ(c.order_build(roma, "temple_mars").error().key, std::string("group_occupied"));  // Jupiter lives there
    // Raising a building uses no slot; the third level needs a reform.
    // Far from the war, so that no siege stops the work.
    const std::uint32_t veii = province_id(v, "veii");
    SIM_CHECK(c.order_build(veii, "farm").ok());
    for (int i = 0; i < 2; ++i) SIM_CHECK(next_season(c));
    SIM_CHECK_EQ(level_of(c.view().provinces[veii - 1], "farm"), 2);
    SIM_CHECK_EQ(c.view().provinces[veii - 1].buildings.size(), v.provinces[veii - 1].buildings.size());
    const Status third = c.order_build(veii, "farm");
    SIM_CHECK(!third.ok() && third.error().key == "reform_required" && third.error().detail == "crop_rotation");
    // Walls raise the city's endurance with every level, razing takes it back.
    const std::int32_t before = c.view().provinces[tibur - 1].max_resilience;
    SIM_CHECK(c.raze_building(tibur, "walls").ok());
    SIM_CHECK_EQ(c.view().provinces[tibur - 1].max_resilience, before - 2);
    SIM_CHECK_EQ(c.raze_building(tibur, "walls").error().key, std::string("not_built"));
}

SIM_TEST(realm_taxes_policy_reforms_and_rites) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignCountryView normal = c.view().countries[0];
    // Taxes: the last choice counts, the budget forecast follows it.
    SIM_CHECK(!c.set_tax(9000).ok());
    SIM_CHECK(c.set_tax(7500).ok());
    SIM_CHECK(c.set_tax(12500).ok());
    SIM_CHECK_EQ(c.view().pending_orders.size(), std::size_t{1});
    SIM_CHECK(c.view().countries[0].budget.taxes > normal.budget.taxes);
    // Policy: costs influence, then waits four seasons.
    const std::uint32_t veii = province_id(c.view(), "veii");  // far from the war
    SIM_CHECK(c.set_policy(veii, 3).ok());
    SIM_CHECK_EQ(c.view().countries[0].influence, normal.influence - 3);
    SIM_CHECK_EQ(c.set_policy(veii, 1).error().key, std::string("policy_cooldown"));
    // Reforms: prerequisites first.
    SIM_CHECK_EQ(c.set_reform("veterans").error().key, std::string("reform_required"));
    SIM_CHECK(c.set_reform("coinage").ok());
    SIM_CHECK(c.set_reform("drill").ok());  // a change of mind
    // Rites: only a god with a temple, one at a time.
    SIM_CHECK_EQ(c.hold_rite("minerva").error().key, std::string("temple_required"));
    SIM_CHECK(c.hold_rite("jupiter").ok());
    SIM_CHECK_EQ(c.hold_rite("jupiter").error().key, std::string("rite_active"));
    const std::int32_t autonomy = c.view().provinces[veii - 1].autonomy;
    int seasons = 0;
    while (c.view().countries[0].reforms.empty() && seasons++ < 6) SIM_CHECK(next_season(c));
    const CampaignView v = c.view();
    SIM_CHECK(v.countries[0].reforms == std::vector<std::string>{"drill"});
    SIM_CHECK_EQ(v.countries[0].tax_rate_bp, 12500);
    SIM_CHECK(v.provinces[veii - 1].autonomy < autonomy);
    while (seasons++ < 6) SIM_CHECK(next_season(c));
    SIM_CHECK(c.view().countries[0].rite.empty());  // four seasons are over
}

SIM_TEST(realm_faith_spreads_and_unrest_leads_to_an_uprising) {
    // Caere is Etruscan land held by Rome, hungry for its own: it rises and joins Etruria.
    std::string text = slice_with("\"key\": \"caere\",", "\"key\": \"caere\", \"seized\": true,");
    const std::size_t at = text.find("\"seized\"");
    auto swap_after = [&](const std::string& from, const std::string& to) {
        const std::size_t p = text.find(from, at);
        text.replace(p, from.size(), to);
    };
    swap_after("\"owner\": \"etruria\"", "\"owner\": \"rome\"");
    swap_after("\"controller\": \"etruria\"", "\"controller\": \"rome\"");
    const std::size_t loyalty = text.find("\"loyalty\": ", at);
    text.replace(loyalty, text.find(',', loyalty) - loyalty, "\"loyalty\": 5");
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const std::uint32_t caere = province_id(c.view(), "caere");
    const std::vector<std::int32_t> faith = c.view().provinces[caere - 1].faith;
    SIM_CHECK_EQ(faith.size(), std::size_t{5});
    SIM_CHECK(faith[1] > faith[0]);  // Etruscan rites dominate
    bool faith_part = false;
    const CampaignView first = c.view();
    for (const auto& part : first.provinces[caere - 1].loyalty_parts) faith_part = faith_part || (part.first == "faith" && part.second < 0);
    SIM_CHECK(faith_part);
    SIM_CHECK(next_season(c));
    SIM_CHECK(c.view().provinces[caere - 1].faith[0] > faith[0]);
    SIM_CHECK(logged(c.view(), "unrest:caere"));
    SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "uprising:caere:rome:etruria"));
    SIM_CHECK_EQ(c.view().provinces[caere - 1].owner, 2U);
}

SIM_TEST(realm_scenario_errors_are_reported) {
    auto key_of = [](const std::string& text) {
        auto r = Campaign::create(text, 42);
        return r.ok() ? std::string("ok") : r.error().key;
    };
    SIM_CHECK_EQ(key_of(slice_with("\"build_discount\": 5", "\"build_bonus\": 5")), std::string("unknown_effect"));
    SIM_CHECK_EQ(key_of(slice_with("\"reform\": \"crop_rotation\"", "\"reform\": \"alchemy\"")), std::string("unknown_reform"));
    SIM_CHECK_EQ(key_of(slice_with("\"temple\": \"temple_mars\"", "\"temple\": \"temple_bacchus\"")), std::string("unknown_building"));
}

SIM_TEST(politics_houses_people_and_offices) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignCountryView rome = c.view().countries[0];
    SIM_CHECK_EQ(rome.houses.size(), std::size_t{4});
    SIM_CHECK_EQ(rome.government, std::string("republic"));
    SIM_CHECK(rome.people.size() >= 12U);
    std::map<std::string, int> offices;
    const CampaignPersonView* idle = nullptr;
    const CampaignPersonView* ruler = nullptr;
    std::uint32_t treasurer = 0;
    for (const CampaignPersonView& p : rome.people) {
        ++offices[p.office];
        if (p.office == "none" && !p.minor && !idle) idle = &p;
        if (p.office == "ruler") ruler = &p;
        if (p.office == "treasurer") treasurer = p.id;
        SIM_CHECK(p.minor == (p.years < 16) && (!p.minor || p.office == "none") && p.skills.size() == 4U);
    }
    SIM_CHECK(offices["ruler"] == 1 && offices["treasurer"] == 1 && offices["priest"] == 1 && offices["envoy"] == 1);
    SIM_CHECK_EQ(offices["general"], 2);  // one for each army
    SIM_CHECK(idle && ruler);
    if (!idle || !ruler) return;
    // A new treasurer takes the seat, the old one is offended.
    SIM_CHECK(c.appoint(idle->id, "treasurer", 0).ok());
    const CampaignCountryView changed = c.view().countries[0];
    for (const CampaignPersonView& p : changed.people) {
        if (p.id == idle->id) SIM_CHECK_EQ(p.office, std::string("treasurer"));
        if (p.id == treasurer) SIM_CHECK_EQ(p.office, std::string("none"));
    }
    SIM_CHECK_EQ(c.appoint(ruler->id, "priest", 0).error().key, std::string("ruler_is_busy"));
    SIM_CHECK_EQ(c.appoint(idle->id, "general", 3).error().key, std::string("unknown_or_dead_army"));  // an Etruscan army
    SIM_CHECK_EQ(c.appoint(idle->id, "king", 0).error().key, std::string("unknown_office"));
}

SIM_TEST(politics_privileges_games_marriage_and_backing) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignCountryView before = c.view().countries[0];
    SIM_CHECK(c.set_privilege(1, "tax_farming", true).ok());
    SIM_CHECK_EQ(c.view().countries[0].houses[1].favour, std::min(100, before.houses[1].favour + 15));
    SIM_CHECK(c.view().countries[0].budget.taxes > before.budget.taxes);
    SIM_CHECK_EQ(c.set_privilege(2, "tax_farming", true).error().key, std::string("privilege_taken"));
    SIM_CHECK(c.set_privilege(1, "tax_farming", false).ok());
    SIM_CHECK_EQ(c.view().countries[0].concord, before.concord - 8);
    SIM_CHECK(c.hold_games().ok());
    SIM_CHECK_EQ(c.view().countries[0].concord, before.concord + 2);
    SIM_CHECK_EQ(c.hold_games().error().key, std::string("games_cooldown"));
    SIM_CHECK_EQ(c.marriage(3).error().key, std::string("at_war"));
    SIM_CHECK(c.marriage(2).ok());
    SIM_CHECK_EQ(c.marriage(2).error().key, std::string("already_related"));
    SIM_CHECK(c.back_house(3).ok());
    SIM_CHECK_EQ(c.back_house(0).error().key, std::string("already_backed"));
    // Elections come every fourth season in the republic.
    for (int i = 0; i < 4; ++i) SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "ruler:rome:"));
    SIM_CHECK_EQ(c.view().countries[0].backed_house, -1);
}

SIM_TEST(politics_events_demands_and_strife_happen_in_a_long_campaign) {
    int events = 0, demands = 0, ambitions = 0, strife = 0;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        auto created = Campaign::create(slice_with("", ""), seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        int guard = 0;
        while (!c.finished() && guard++ < 70) {
            const CampaignView v = c.view();
            if (v.event.pending) {
                ++events;
                SIM_CHECK_EQ(c.commit_orders().error().key, std::string("event_choice_required"));
                bool any = false;
                for (bool a : v.event.choice_available) any = any || a;
                SIM_CHECK(any);  // even in debt there is an answer
            }
            if (!next_season(c)) {
                SIM_CHECK(false);
                return;
            }
            const CampaignView after = c.view();
            std::size_t last = 0;  // the journal is a ring: read the season between its last two marks
            for (std::size_t i = 0, mark = 0; i < after.log.size(); ++i) {
                if (after.log[i].compare(0, 7, "season:") != 0) continue;
                last = mark;
                mark = i;
            }
            for (std::size_t i = last; i < after.log.size(); ++i) {
                demands += after.log[i].compare(0, 7, "demand:") == 0 ? 1 : 0;
                ambitions += after.log[i].compare(0, 9, "ambition:") == 0 ? 1 : 0;
                strife += after.log[i].compare(0, 13, "civil_strife:") == 0 ? 1 : 0;
            }
            for (const CampaignCountryView& k : after.countries) {
                SIM_CHECK(k.concord >= 0 && k.concord <= 100);
                int rulers = 0;
                for (const CampaignPersonView& p : k.people) rulers += p.office == "ruler" ? 1 : 0;
                if (!k.eliminated) SIM_CHECK_EQ(rulers, 1);
            }
            // Save and restore in the middle of the political season must change nothing.
            if (guard % 20 == 0) {
                auto copy = Campaign::decode_state(slice_with("", ""), seed, {}, c.encode_state());
                SIM_CHECK(copy.ok());
                if (copy.ok()) SIM_CHECK_EQ(copy.value().view().checksum, after.checksum);
            }
        }
        SIM_CHECK(c.finished());
    }
    SIM_CHECK(events > 30);
    SIM_CHECK(demands > 0);
    SIM_CHECK(ambitions > 0);
    SIM_CHECK(strife > 0);
}

namespace {
const CampaignLawView* law_of(const CampaignCountryView& c, const std::string& key) {
    for (const CampaignLawView& l : c.laws) {
        if (l.key == key) return &l;
    }
    return nullptr;
}
}  // namespace

SIM_TEST(politics_laws_are_voted_as_forecast) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK_EQ(c.persuade(0, false).error().key, std::string("no_bill"));
    SIM_CHECK_EQ(c.propose_law("taxes", 1).error().key, std::string("unknown_law"));
    SIM_CHECK_EQ(c.propose_law("land", 0).error().key, std::string("law_in_force"));
    SIM_CHECK_EQ(c.propose_law("land", 7).error().key, std::string("out_of_range"));
    const CampaignCountryView before = c.view().countries[0];
    SIM_CHECK(law_of(before, "land") && law_of(before, "land")->options.size() == 3U);
    SIM_CHECK(c.propose_law("land", 1).ok());
    SIM_CHECK_EQ(c.propose_law("army", 1).error().key, std::string("bill_pending"));
    CampaignCountryView now = c.view().countries[0];
    SIM_CHECK_EQ(now.bill.law, std::string("land"));
    SIM_CHECK(now.influence < before.influence);
    // A gift costs gold, pressure costs influence and good will; both turn the vote of a house.
    const CampaignVoteView first = now.bill.vote;
    SIM_CHECK(c.persuade(0, false).ok());
    SIM_CHECK(c.persuade(1, true).ok());
    SIM_CHECK_EQ(c.persuade(0, true).error().key, std::string("already_persuaded"));
    now = c.view().countries[0];
    SIM_CHECK_EQ(now.gold_milli, before.gold_milli - before.houses[0].gift_milli);
    SIM_CHECK_EQ(now.houses[1].favour, before.houses[1].favour - 10);
    SIM_CHECK(now.bill.vote.scores[0] >= first.scores[0] + 35 && now.bill.vote.scores[1] == first.scores[1] + 25);
    // Drafts with a bill survive a snapshot.
    auto copy = Campaign::decode_state(rich_slice(), 42, {}, c.encode_state());
    SIM_CHECK(copy.ok());
    if (copy.ok()) SIM_CHECK_EQ(copy.value().view().checksum, c.view().checksum);
    bool decided = false;
    for (int i = 0; i < 2 && !decided; ++i) {
        SIM_CHECK(next_season(c));
        const CampaignView v = c.view();
        decided = v.countries[0].bill.law.empty();
        if (!decided) {
            SIM_CHECK(!v.countries[0].bill.vote.scores.empty());
            auto kept = Campaign::decode_state(rich_slice(), 42, {}, c.encode_state());
            SIM_CHECK(kept.ok());
            if (kept.ok()) SIM_CHECK_EQ(kept.value().view().checksum, v.checksum);
        }
    }
    SIM_CHECK(decided);
    const CampaignView after = c.view();
    const bool passed = logged(after, "law_passed:rome:land:land_limit:");
    SIM_CHECK(passed != logged(after, "law_failed:rome:land:land_limit:"));
    SIM_CHECK_EQ(law_of(after.countries[0], "land")->option, passed ? 1 : 0);
    SIM_CHECK_EQ(c.propose_law("land", 2).error().key, std::string("law_cooldown"));
}

SIM_TEST(politics_constitution_changes_by_vote_and_survives_a_snapshot) {
    // Everybody agrees when a simple tenth of the votes is enough.
    std::string text = rich_slice();
    const std::size_t at = text.find("\"majority\": 60");
    SIM_CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    text.replace(at, 14, "\"majority\": 1");
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK(c.propose_law("constitution", 4).ok());
    SIM_CHECK(c.persuade(0, false).ok());
    SIM_CHECK(c.persuade(1, false).ok());
    SIM_CHECK(next_season(c));
    SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "law_passed:rome:constitution:chieftain:"));
    SIM_CHECK_EQ(c.view().countries[0].government, std::string("chieftain"));
    auto copy = Campaign::decode_state(text, 42, {}, c.encode_state());
    SIM_CHECK(copy.ok());
    if (!copy.ok()) return;
    SIM_CHECK_EQ(copy.value().view().checksum, c.view().checksum);
    SIM_CHECK_EQ(copy.value().view().countries[0].government, std::string("chieftain"));
    SIM_CHECK(next_season(c) && next_season(copy.value()));
    SIM_CHECK_EQ(copy.value().view().checksum, c.view().checksum);
}

SIM_TEST(politics_loans_are_repaid_or_repudiated) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignCountryView before = c.view().countries[0];
    std::vector<std::uint32_t> kind;
    for (std::uint32_t h = 0; h < before.houses.size(); ++h) {
        if (before.houses[h].favour >= 35) kind.push_back(h);
        else SIM_CHECK_EQ(c.take_loan(h).error().key, std::string("loan_refused"));
    }
    SIM_CHECK(kind.size() >= 2U);
    if (kind.size() < 2) return;
    SIM_CHECK_EQ(c.repay_loan(kind[0], false).error().key, std::string("no_loan"));
    SIM_CHECK(c.take_loan(kind[0]).ok());
    SIM_CHECK_EQ(c.take_loan(kind[0]).error().key, std::string("loan_exists"));
    SIM_CHECK(c.take_loan(kind[1]).ok());
    if (kind.size() > 2) SIM_CHECK_EQ(c.take_loan(kind[2]).error().key, std::string("too_many_loans"));
    CampaignCountryView now = c.view().countries[0];
    const CampaignHouseView lender = now.houses[kind[0]];
    SIM_CHECK_EQ(now.gold_milli, before.gold_milli + before.houses[kind[0]].loan_offer_milli + before.houses[kind[1]].loan_offer_milli);
    SIM_CHECK(lender.loan_milli > before.houses[kind[0]].loan_offer_milli && lender.loan_milli == 8 * lender.loan_payment_milli);
    SIM_CHECK_EQ(now.budget.loans, lender.loan_payment_milli + now.houses[kind[1]].loan_payment_milli);
    SIM_CHECK(next_season(c));
    now = c.view().countries[0];
    SIM_CHECK_EQ(now.houses[kind[0]].loan_milli, 7 * lender.loan_payment_milli);
    // One creditor is paid off, the other is cheated and never forgets it.
    SIM_CHECK(c.repay_loan(kind[0], false).ok());
    SIM_CHECK_EQ(c.view().countries[0].gold_milli, now.gold_milli - 7 * lender.loan_payment_milli);
    SIM_CHECK(c.repay_loan(kind[1], true).ok());
    const CampaignCountryView end = c.view().countries[0];
    SIM_CHECK_EQ(end.budget.loans, 0);
    SIM_CHECK(end.concord <= now.concord - 12 && end.houses[kind[1]].favour < 35);
    SIM_CHECK_EQ(c.take_loan(kind[1]).error().key, std::string("loan_refused"));
    SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "loan_repudiated:rome:"));
}

SIM_TEST(market_prices_follow_scarcity_and_reward_a_monopoly) {
    auto created = Campaign::create(slice_with("", ""), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.market.size(), std::size_t{10});
    for (const CampaignMarketView& m : v.market) SIM_CHECK(m.price == 100 && m.target >= 50 && m.target <= 220 && m.monopoly == (m.share >= 50));
    SIM_CHECK(v.countries[0].budget.goods > 0);
    // A partner is worth the goods it lacks; without prices nothing is earned.
    SIM_CHECK(v.countries[1].trade_value_milli > 0);
    bool moved = false, monopoly = false, shock = false;
    std::vector<int> last;
    for (const CampaignMarketView& m : v.market) last.push_back(m.price);
    for (int i = 0; i < 12; ++i) {
        SIM_CHECK(next_season(c));
        v = c.view();
        for (std::size_t g = 0; g < v.market.size(); ++g) {
            SIM_CHECK(std::abs(v.market[g].price - last[g]) <= 10);  // no jumps
            moved = moved || v.market[g].price != 100;
            monopoly = monopoly || v.market[g].monopoly;
            shock = shock || v.market[g].shock != 0;
            last[g] = v.market[g].price;
        }
    }
    SIM_CHECK(moved && monopoly && shock);
    SIM_CHECK(logged(v, "market:"));
}

SIM_TEST(politics_choices_come_back_as_later_events) {
    std::map<std::string, int> seen;
    int stories = 0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        auto created = Campaign::create(slice_with("", ""), seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        int guard = 0;
        while (!c.finished() && guard++ < 40) {
            const CampaignEventView e = c.view().event;
            if (e.pending) ++seen[e.event_key];
            if (!next_season(c)) {
                SIM_CHECK(false);
                return;
            }
        }
    }
    for (const char* later : {"grain_riot", "grain_trial", "prophet_power", "prophet_temple", "hostage_return", "pirate_raid", "canal_done", "canal_private", "coin_crisis"}) {
        stories += seen[later];
    }
    SIM_CHECK(stories > 0);
    SIM_CHECK(seen["grain_riot"] <= seen["grain_ring"] && seen["coin_crisis"] <= seen["bad_coin"]);
}

SIM_TEST(politics_law_scenario_errors_are_reported) {
    auto fails = [](const std::string& from, const std::string& to) {
        const std::string text = slice_with(from, to);
        return !text.empty() && !Campaign::create(text, 42).ok();
    };
    SIM_CHECK(fails("\"next\": \"grain_riot\"", "\"next\": \"grain_feast\""));
    SIM_CHECK(fails("\"param\": \"army:paid\"", "\"param\": \"army:robots\""));
    SIM_CHECK(fails("\"army:paid\"", "\"army:robots\""));
    SIM_CHECK(fails("\"land\": \"great_estates\"", "\"land\": \"no_estates\""));
}

SIM_TEST(any_country_can_be_played) {
    const std::string text = slice_with("", "");
    static const std::vector<EventDef> kNoEvents;
    for (const std::string who : {"etruria", "senones", "tarentum"}) {
        StartSpec spec;
        spec.session_id = "pick";
        spec.scenario = "italy_slice";
        spec.scenario_json = text;
        spec.seed = 7;
        spec.player = who;
        auto created = Session::create_campaign(spec, kNoEvents);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        const View v = created.value()->query().value();
        const CampaignCountryView& me = v.campaign.countries[v.campaign.player_country - 1];
        SIM_CHECK_EQ(me.key, who);
        SIM_CHECK(me.is_player);
        // The choice is part of the save.
        auto snap = created.value()->snapshot();
        SIM_CHECK(snap.ok());
        auto restored = Session::restore_campaign(snap.value(), "pick2", kNoEvents);
        SIM_CHECK(restored.ok());
        if (restored.ok()) SIM_CHECK_EQ(restored.value()->query().value().campaign.player_country, v.campaign.player_country);
    }
    StartSpec bad;
    bad.scenario = "italy_slice";
    bad.scenario_json = text;
    bad.player = "carthage";
    auto unknown = Session::create_campaign(bad, kNoEvents);
    SIM_CHECK(!unknown.ok() && unknown.error().key == "unknown_country");
}

SIM_TEST(difficulty_helps_or_hinders_and_is_part_of_the_save) {
    const std::string text = read_text(std::string(IMPERIUM_CONTENT_DIR) + "/scenarios/greece/greece.json");
    static const std::vector<EventDef> kNoEvents;
    std::map<std::string, CampaignView> views;
    for (const std::string level : {"", "easy", "hard", "legend"}) {
        StartSpec spec;
        spec.session_id = "level";
        spec.scenario = "greece";
        spec.scenario_json = text;
        spec.player = "sparta";
        spec.difficulty = level;
        auto created = Session::create_campaign(spec, kNoEvents);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        const View v = created.value()->query().value();
        views[level] = v.campaign;
        auto snap = created.value()->snapshot();
        SIM_CHECK(snap.ok());
        auto restored = Session::restore_campaign(snap.value(), "level2", kNoEvents);
        SIM_CHECK(restored.ok());
        if (!restored.ok()) return;
        const CampaignView again = restored.value()->query().value().campaign;
        for (std::size_t i = 0; i < again.countries.size(); ++i) {
            SIM_CHECK_EQ(again.countries[i].budget.taxes, v.campaign.countries[i].budget.taxes);
        }
    }
    const std::size_t me = views[""].player_country - 1, other = me == 0 ? 1 : 0;
    SIM_CHECK_EQ(views[""].countries[me].key, std::string("sparta"));
    SIM_CHECK_EQ(views["easy"].countries[me].gold_milli, views[""].countries[me].gold_milli + 60000);
    SIM_CHECK(views["easy"].countries[me].budget.taxes > views[""].countries[me].budget.taxes);
    SIM_CHECK_EQ(views["easy"].countries[other].budget.taxes, views[""].countries[other].budget.taxes);
    SIM_CHECK(views["hard"].countries[other].budget.taxes > views[""].countries[other].budget.taxes);
    SIM_CHECK_EQ(views["hard"].countries[me].budget.taxes, views[""].countries[me].budget.taxes);
    SIM_CHECK(views["legend"].countries[other].budget.taxes > views["hard"].countries[other].budget.taxes);
    SIM_CHECK(views["legend"].countries[me].budget.taxes < views[""].countries[me].budget.taxes);
    StartSpec bad;
    bad.scenario = "greece";
    bad.scenario_json = text;
    bad.difficulty = "nightmare";
    auto unknown = Session::create_campaign(bad, kNoEvents);
    SIM_CHECK(!unknown.ok() && unknown.error().key == "unknown_difficulty");
}

SIM_TEST(session_result_does_not_depend_on_portions_of_work) {
    // Several battles may start in one step; the season must come out the same however it is advanced,
    // and the player is asked only about battles of their own.
    static const std::vector<EventDef> kNoEvents;
    std::uint64_t sums[2] = {0, 0};
    for (int run = 0; run < 2; ++run) {
        StartSpec spec;
        spec.session_id = "portions";
        spec.scenario = "italy_slice";
        spec.scenario_json = slice_with("", "");
        spec.seed = 42;
        auto created = Session::create_campaign(spec, kNoEvents);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Session& s = *created.value();
        int request = 0;
        auto submit = [&](const std::string& kind, std::map<std::string, std::string> payload = {}) {
            const View cur = s.query().value();
            CommandEnvelope e;
            e.session_id = cur.session_id;
            e.expected_revision = cur.revision;
            e.request_id = "p" + std::to_string(++request);
            e.kind = kind;
            e.payload = std::move(payload);
            return s.submit(e).ok();
        };
        for (int guard = 0; guard < 4000; ++guard) {
            const View v = s.query().value();
            if (v.phase == SessionPhase::Finished || v.campaign.season > 26) break;
            if (v.phase == SessionPhase::Planning) {
                for (std::size_t i = 0; v.campaign.event.pending && i < v.campaign.event.choice_available.size(); ++i) {
                    if (v.campaign.event.choice_available[i]) {
                        SIM_CHECK(submit("choose_event", {{"choice", std::to_string(i)}}));
                        break;
                    }
                }
                SIM_CHECK(submit("commit_orders"));
            } else if (v.phase == SessionPhase::Deployment) {
                Frame frame;
                SIM_CHECK(s.write_frame(frame).ok());
                bool mine = false;
                for (const auto& item : frame.items) {
                    for (const CampaignArmyView& a : v.campaign.armies) {
                        for (const CampaignRegimentView& r : a.regiments) mine = mine || (r.id == item.token && a.country == 1);
                    }
                }
                SIM_CHECK(mine);
                SIM_CHECK(submit("auto_battle"));
            } else if (v.phase == SessionPhase::Report) {
                SIM_CHECK(submit("accept_report"));
            } else {
                // ticks of a battle may go in one piece, the season goes in small or large portions
                SIM_CHECK(s.advance(run == 0 && v.phase == SessionPhase::Resolving ? 1 : 100000).ok());
            }
        }
        sums[run] = s.query().value().campaign.checksum;
    }
    SIM_CHECK_EQ(sums[0], sums[1]);
}

SIM_TEST_MAIN("sim_campaign")

namespace {
// The slice with a rich Rome and changed numbers in the block "diplomacy".
std::string diplomacy_slice(const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string text = rich_slice();
    const std::string storms = "\"ai_ratio\": 220";  // these tests are about treaties: nobody storms Rome
    text.replace(text.find(storms), storms.size(), "\"ai_ratio\": 0");
    const std::size_t block = text.find("\"diplomacy\": {");
    for (const auto& [name, value] : fields) {
        const std::size_t at = text.find("\"" + name + "\": ", block);
        if (at >= text.find('}', block)) {
            text.insert(block + 14, "\"" + name + "\": " + value + ",");
            continue;
        }
        const std::size_t from = at + name.size() + 4;
        text.replace(from, text.find_first_of(",\n", from) - from, value);
    }
    return text;
}
bool view_at_war(const CampaignView& v, std::uint32_t a, std::uint32_t b) {
    for (const CampaignWarView& w : v.wars) {
        if (w.a == std::min(a, b) && w.b == std::max(a, b)) return w.active;
    }
    return false;
}
constexpr std::uint32_t kRome = 1, kEtruria = 2, kSamnium = 3, kLucania = 4, kTarentum = 5, kSenones = 6;
}  // namespace

SIM_TEST(diplomacy_gifts_pacts_and_guarantees) {
    auto created = Campaign::create(diplomacy_slice({}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignView before = c.view();
    SIM_CHECK(before.diplomacy && before.gift_milli > 20000);
    SIM_CHECK(c.diplomacy_order("send_gift", kEtruria).ok());
    const CampaignView gift = c.view();
    SIM_CHECK_EQ(gift.countries[0].gold_milli, before.countries[0].gold_milli - before.gift_milli);
    SIM_CHECK_EQ(gift.countries[1].gold_milli, before.countries[1].gold_milli + before.gift_milli);
    SIM_CHECK_EQ(view_relation(gift, kRome, kEtruria), view_relation(before, kRome, kEtruria) + 12);
    SIM_CHECK_EQ(c.diplomacy_order("send_gift", kEtruria).error().key, std::string("gift_cooldown"));
    SIM_CHECK_EQ(c.diplomacy_order("send_gift", kSamnium).error().key, std::string("at_war"));
    SIM_CHECK_EQ(c.diplomacy_order("bow", kEtruria).error().key, std::string("unknown_action"));
    // A pact keeps both sides from attacking.
    SIM_CHECK_EQ(c.diplomacy_order("propose_pact", kSenones).error().key, std::string("pact_refused"));  // relations -20
    SIM_CHECK(c.diplomacy_order("propose_pact", kEtruria).ok());
    SIM_CHECK_EQ(c.diplomacy_order("propose_pact", kEtruria).error().key, std::string("pact_exists"));
    SIM_CHECK_EQ(c.declare_war(kEtruria).error().key, std::string("pact_active"));
    SIM_CHECK(c.diplomacy_order("guarantee", kTarentum).ok());
    SIM_CHECK_EQ(c.diplomacy_order("guarantee", kTarentum).error().key, std::string("guarantee_exists"));
    const CampaignView v = c.view();
    SIM_CHECK(v.pacts.size() == 1 && v.pacts[0].a == kRome && v.pacts[0].b == kEtruria && v.pacts[0].until_season == 9);
    SIM_CHECK(v.guarantees.size() == 1 && v.guarantees[0].by == kRome && v.guarantees[0].of == kTarentum);
    SIM_CHECK_EQ(v.countries[0].influence, before.countries[0].influence - 3 - 4);
    // Both run out after eight seasons.
    for (int i = 0; i < 8; ++i) SIM_CHECK(next_season(c));
    for (const CampaignPactView& p : c.view().pacts) SIM_CHECK(!(p.a == kRome && p.b == kEtruria));
    for (const CampaignGuaranteeView& g : c.view().guarantees) SIM_CHECK(g.by != kRome);
}

SIM_TEST(diplomacy_vassals_pay_and_fight_together) {
    auto created = Campaign::create(diplomacy_slice({{"vassals", "[[\"rome\", \"etruria\"], [\"tarentum\", \"senones\"]]"}}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.countries[1].overlord, kRome);
    SIM_CHECK(v.countries[0].budget.tribute > 0);
    SIM_CHECK_EQ(v.countries[0].budget.tribute, -v.countries[1].budget.tribute);
    SIM_CHECK_EQ(v.countries[0].budget.tribute, v.countries[1].budget.taxes * 15 / 100);
    SIM_CHECK(c.allied(kRome, kEtruria));
    SIM_CHECK_EQ(c.declare_war(kEtruria).error().key, std::string("own_vassal"));
    SIM_CHECK_EQ(c.propose_alliance(kSenones).error().key, std::string("is_vassal"));
    // A war with the lord is a war with its vassal, for both sides.
    SIM_CHECK(c.declare_war(kTarentum).ok());
    v = c.view();
    SIM_CHECK(view_at_war(v, kRome, kTarentum) && view_at_war(v, kRome, kSenones));
    SIM_CHECK(view_at_war(v, kEtruria, kTarentum) && view_at_war(v, kEtruria, kSenones) && view_at_war(v, kEtruria, kSamnium));
    // The vassal makes no peace of its own; peace with the lord ends its war too.
    SIM_CHECK_EQ(c.propose_peace(kSenones, false, 0).error().key, std::string("lord_decides"));
    SIM_CHECK(c.propose_peace(kTarentum, false, 0).ok());
    v = c.view();
    SIM_CHECK(!view_at_war(v, kRome, kTarentum) && !view_at_war(v, kRome, kSenones) && !view_at_war(v, kEtruria, kTarentum) && !view_at_war(v, kEtruria, kSenones));
    SIM_CHECK(c.diplomacy_order("release_vassal", kEtruria).ok());
    SIM_CHECK_EQ(c.view().countries[1].overlord, 0U);
    SIM_CHECK_EQ(c.diplomacy_order("release_vassal", kEtruria).error().key, std::string("not_our_vassal"));
    SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "vassal_released:rome:etruria"));
}

SIM_TEST(diplomacy_peace_for_gold_or_submission) {
    // Free of charge, so that the first season is enough.
    auto created = Campaign::create(diplomacy_slice({{"vassal_cost", "0"}, {"vassal_cities", "5"}, {"peace_gold_cost", "0"}}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    auto twin = created.value().clone();
    SIM_CHECK(twin.ok());
    Campaign c = std::move(created.value());
    const CampaignView before = c.view();
    const std::int64_t ransom = before.countries[kSamnium - 1].peace_gold_milli;
    SIM_CHECK(ransom >= 30000);
    SIM_CHECK(c.demand_peace(kSamnium, false).ok());
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.countries[0].gold_milli, before.countries[0].gold_milli + ransom);
    SIM_CHECK(!view_at_war(v, kRome, kSamnium));
    SIM_CHECK_EQ(c.demand_peace(kSamnium, false).error().key, std::string("no_active_war"));

    Campaign& t = twin.value();
    SIM_CHECK(t.demand_peace(kSamnium, true).ok());
    v = t.view();
    SIM_CHECK_EQ(v.countries[kSamnium - 1].overlord, kRome);
    SIM_CHECK(!view_at_war(v, kRome, kSamnium));
    SIM_CHECK(v.countries[0].glory > before.countries[0].glory);
    SIM_CHECK(v.countries[kTarentum - 1].fears_us > 0);
    // With the real prices nobody bows in the first season.
    auto strict = Campaign::create(diplomacy_slice({}), 42);
    SIM_CHECK(strict.ok());
    if (strict.ok()) {
        SIM_CHECK_EQ(strict.value().demand_peace(kSamnium, true).error().key, std::string("vassal_too_big"));
        SIM_CHECK_EQ(strict.value().demand_peace(kSamnium, false).error().key, std::string("peace_refused"));
    }
}

SIM_TEST(diplomacy_coalitions_gather_against_the_feared) {
    // Everybody looks like a giant: the frightened gather within a few seasons.
    auto created = Campaign::create(diplomacy_slice({{"giant_pct", "10"}, {"giant_step", "10"}}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK_EQ(c.diplomacy_order("join_coalition", kSamnium).error().key, std::string("no_coalition"));
    std::uint32_t target = 0;
    bool against_us = false;
    // Rome does nothing here and may fall early: then the next game shows the rest.
    std::uint64_t seed = 42;
    for (int i = 0; i < 160 && (target == 0 || !against_us); ++i) {
        if (c.finished()) {
            auto again = Campaign::create(diplomacy_slice({{"giant_pct", "10"}, {"giant_step", "10"}}), ++seed);
            SIM_CHECK(again.ok());
            if (!again.ok()) return;
            c = std::move(again.value());
        }
        SIM_CHECK(next_season(c));
        const CampaignView v = c.view();
        std::map<std::uint32_t, int> members;
        for (const CampaignCountryView& x : v.countries) {
            if (x.coalition != 0) ++members[x.coalition];
            if (x.coalition == kRome) SIM_CHECK(x.fears_us >= 18);
        }
        for (const auto& [t, n] : members) {
            SIM_CHECK(n >= 2);
            if (t == kRome) against_us = true;
            else if (v.countries[0].feared == 0 || v.countries[t - 1].feared >= 18) target = t;
        }
    }
    SIM_CHECK(target != 0);
    if (target != 0 && c.diplomacy_order("join_coalition", target).ok()) {
        SIM_CHECK_EQ(c.view().countries[0].coalition, target);
        SIM_CHECK_EQ(c.diplomacy_order("join_coalition", target).error().key, std::string("in_coalition"));
        SIM_CHECK(c.diplomacy_order("leave_coalition", target).ok());
        SIM_CHECK_EQ(c.view().countries[0].coalition, 0U);
    }
}

SIM_TEST(diplomacy_state_roundtrip_and_old_saves) {
    const std::string text = diplomacy_slice({{"vassals", "[[\"tarentum\", \"senones\"]]"}, {"giant_pct", "50"}, {"giant_step", "10"}});
    auto created = Campaign::create(text, 7);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    // A save of the previous version: the same without the block at the end (flag, fear, three numbers a country, two empty lists).
    auto old = Campaign::decode_state(text, 7, {}, downgrade_state_v10_to_v9(downgrade_state_v11_to_v10(downgrade_state_v12_to_v11(downgrade_state_v13_to_v12(downgrade_state_v14_to_v13(downgrade_state_v15_to_v14(downgrade_state_v16_to_v15(downgrade_state_v17_to_v16(c.encode_state(), c.view()), c.view()), c.view()), sea_tail(c.view())), characters_tail(c.view()))), leaders_tail(c.view())), 1 + c.view().countries.size() * (c.view().countries.size() * 4 + 12) + 8));
    SIM_CHECK(old.ok());
    for (int i = 0; i < 6; ++i) SIM_CHECK(next_season(c));
    (void)c.diplomacy_order("send_gift", kLucania);
    (void)c.diplomacy_order("guarantee", kLucania);
    SIM_CHECK(!c.view().pending_orders.empty());
    auto loaded = Campaign::decode_state(text, 7, {}, c.encode_state());
    SIM_CHECK(loaded.ok());
    if (!loaded.ok()) return;
    SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
    for (int i = 0; i < 3; ++i) SIM_CHECK(next_season(c) && next_season(loaded.value()));
    SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
}

SIM_TEST(diplomacy_scenario_errors_are_reported) {
    auto fails = [](const std::vector<std::pair<std::string, std::string>>& fields, const std::string& key) {
        auto c = Campaign::create(diplomacy_slice(fields), 42);
        SIM_CHECK(!c.ok());
        if (!c.ok()) SIM_CHECK_EQ(c.error().key, key);
    };
    fails({{"vassal_tribute_pct", "200"}}, "out_of_range");
    fails({{"coalition_until", "90"}}, "out_of_range");
    fails({{"pact_seasons", "0"}}, "out_of_range");
    fails({{"vassals", "[[\"etruria\", \"rome\"]]"}}, "invalid_pair");
    fails({{"vassals", "[[\"rome\", \"etruria\"], [\"etruria\", \"senones\"]]"}}, "vassal_of_vassal");
}

// --- leaders and troops ---

namespace {
std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const std::size_t at = text.find(from);
    SIM_CHECK(at != std::string::npos);
    return at == std::string::npos ? text : text.replace(at, from.size(), to);
}
const CampaignArmyView& army_view(const CampaignView& v, const std::string& key) {
    for (const CampaignArmyView& a : v.armies) {
        if (a.key == key) return a;
    }
    return v.armies.front();
}
const CampaignPersonView* person_view(const CampaignCountryView& c, std::uint32_t id) {
    for (const CampaignPersonView& p : c.people) {
        if (p.id == id) return &p;
    }
    return nullptr;
}
const CampaignPersonView* ruler_of(const CampaignCountryView& c) {
    for (const CampaignPersonView& p : c.people) {
        if (p.office == "ruler") return &p;
    }
    return nullptr;
}
}  // namespace

SIM_TEST(troops_belong_to_cultures_and_cities) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignView v = c.view();
    const std::uint32_t roma = province_id(v, "roma"), veii = province_id(v, "veii");
    // Rome has its own swordsmen, and nobody else's.
    auto common = c.order_recruit(roma, "base:swordsmen");
    SIM_CHECK_EQ(common.error().key, std::string("replaced_by"));
    SIM_CHECK_EQ(common.error().detail, std::string("base:hastati"));
    SIM_CHECK_EQ(c.order_recruit(roma, "base:gaesatae").error().key, std::string("foreign_troops"));
    SIM_CHECK_EQ(c.order_recruit(roma, "base:principes").error().key, std::string("building_level_required"));
    SIM_CHECK_EQ(c.order_recruit(roma, "base:heavy_infantry").error().key, std::string("replaced_by"));
    SIM_CHECK_EQ(c.order_recruit(veii, "base:hastati").error().key, std::string("building_required"));
    // The view says the same without asking about every kind of troops.
    const std::vector<std::string>& troops = v.provinces[roma - 1].troops;
    auto listed = [&](const std::string& entry) { return std::find(troops.begin(), troops.end(), entry) != troops.end(); };
    SIM_CHECK(listed("base:hastati") && listed("base:militia") && listed("base:principes|building_level_required|barracks:2"));
    for (const std::string& t : troops) SIM_CHECK(t.find("gaesatae") == std::string::npos && t.find("swordsmen|") != 5);
    // Everything is there but the men; they come with the next season.
    SIM_CHECK_EQ(c.order_recruit(roma, "base:hastati").error().key, std::string("insufficient_recruits"));
    SIM_CHECK(next_season(c));
    const std::int32_t recruits = c.view().countries[0].recruits;
    SIM_CHECK(c.order_recruit(roma, "base:hastati").ok());
    SIM_CHECK_EQ(c.view().countries[0].recruits, recruits - 100);
}

SIM_TEST(mercenaries_come_by_sea_serve_for_gold_and_leave_a_bankrupt) {
    // Everybody is on offer in some season; find a campaign where the Cretans are here at once.
    for (std::uint64_t seed = 1; seed < 20; ++seed) {
        auto created = Campaign::create(rich_slice(), seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        const CampaignView v = c.view();
        const std::uint32_t ostia = province_id(v, "ostia"), roma = province_id(v, "roma"), veii = province_id(v, "veii");
        if (c.order_recruit(ostia, "base:cretan_archers").ok()) {
            SIM_CHECK_EQ(c.order_recruit(veii, "base:cretan_archers").error().key, std::string("no_mercenaries"));  // one band
            SIM_CHECK_EQ(c.view().countries[0].recruits, v.countries[0].recruits);
            SIM_CHECK(next_season(c));
            bool found = false;
            for (const CampaignArmyView& a : c.view().armies) {
                for (const CampaignRegimentView& r : a.regiments) found = found || (r.unit_key == "base:cretan_archers" && r.experience >= 40);
            }
            SIM_CHECK(found);
            // A save keeps the band away from the market.
            auto loaded = Campaign::decode_state(rich_slice(), seed, {}, c.encode_state());
            SIM_CHECK(loaded.ok());
            if (loaded.ok()) {
                SIM_CHECK_EQ(loaded.value().checksum(), c.checksum());
                SIM_CHECK_EQ(loaded.value().order_recruit(ostia, "base:cretan_archers").error().key, std::string("no_mercenaries"));
            }
            return;
        }
        // Not on offer, or no way to bring them inland without Greek friends.
        const std::string why = c.order_recruit(roma, "base:cretan_archers").error().key;
        SIM_CHECK(why == "no_mercenaries" || why == "contact_required");
    }
    SIM_CHECK(false);
}

SIM_TEST(ruler_skills_and_authority_act_on_the_state) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    CampaignCountryView rome = c.view().countries[0];
    const CampaignPersonView* ruler = ruler_of(rome);
    SIM_CHECK(ruler != nullptr);
    if (!ruler) return;
    SIM_CHECK(rome.authority > 0 && rome.authority <= 100 && !rome.authority_parts.empty());
    SIM_CHECK_EQ(c.appoint(ruler->id, "treasurer", 0).error().key, std::string("ruler_is_busy"));
    // He takes an army: its general steps aside, the war office of the state suffers.
    const std::uint32_t legion = army_view(c.view(), "legio_i").id;
    const std::uint32_t general = army_view(c.view(), "legio_i").commander;
    SIM_CHECK(general != 0 && general != ruler->id);
    SIM_CHECK(c.appoint(ruler->id, "general", legion).ok());
    const CampaignView led = c.view();
    SIM_CHECK_EQ(led.countries[0].ruler_army, legion);
    SIM_CHECK_EQ(army_view(led, "legio_i").commander, ruler->id);
    const CampaignPersonView* former = person_view(led.countries[0], general);
    SIM_CHECK(former && former->office == "none");
    SIM_CHECK(led.countries[0].budget.taxes <= rome.budget.taxes);
    bool army_part = false;
    for (const auto& part : led.countries[0].authority_parts) army_part = army_part || part.first == "army";
    SIM_CHECK(army_part);
    SIM_CHECK(next_season(c));
    SIM_CHECK_EQ(c.view().countries[0].ruler_army, legion);
    SIM_CHECK(c.appoint(ruler->id, "none", 0).ok());
    SIM_CHECK_EQ(c.view().countries[0].ruler_army, 0U);
    // Games please the people and lift the ruler.
    const std::int32_t before = c.view().countries[0].authority;
    SIM_CHECK(c.hold_games().ok());
    SIM_CHECK_EQ(c.view().countries[0].authority, std::min(100, before + 3));
}

SIM_TEST(people_earn_traits_and_keep_them_in_a_save) {
    // Every season in the camp teaches: the chance is certain.
    const std::string text = replaced(rich_slice(), "\"on\": \"camp\",\n        \"chance\": 5", "\"on\": \"camp\",\n        \"chance\": 100");
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK(next_season(c));
    int drilled = 0;
    for (const CampaignCountryView& k : c.view().countries) {
        for (const CampaignPersonView& p : k.people) {
            SIM_CHECK(!p.traits.empty() && p.traits.front() == p.trait);
            if (std::find(p.traits.begin(), p.traits.end(), "drillmaster") != p.traits.end()) {
                SIM_CHECK(p.office == "general");
                ++drilled;
            }
        }
    }
    SIM_CHECK(drilled >= 6);
    auto loaded = Campaign::decode_state(text, 42, {}, c.encode_state());
    SIM_CHECK(loaded.ok());
    if (!loaded.ok()) return;
    SIM_CHECK_EQ(loaded.value().checksum(), c.checksum());
    for (int i = 0; i < 2; ++i) SIM_CHECK(next_season(c) && next_season(loaded.value()));
    SIM_CHECK_EQ(loaded.value().checksum(), c.checksum());
}

SIM_TEST(marching_commander_leads_the_army_further) {
    const std::string text = replaced(rich_slice(), "\"on\": \"camp\",\n        \"chance\": 4", "\"on\": \"camp\",\n        \"chance\": 100");
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    for (int i = 0; i < 2; ++i) SIM_CHECK(next_season(c));
    int fast = 0;
    const CampaignView v = c.view();
    for (const CampaignArmyView& a : v.armies) {
        if (!a.alive || a.commander == 0) continue;
        const CampaignPersonView* p = person_view(v.countries[a.country - 1], a.commander);
        SIM_CHECK(p != nullptr);
        if (!p) continue;
        const bool marcher = std::find(p->traits.begin(), p->traits.end(), "marcher") != p->traits.end();
        const bool lazy = std::find(p->traits.begin(), p->traits.end(), "lazy") != p->traits.end();
        SIM_CHECK_EQ(a.move_points_left, 4 + (marcher ? 1 : 0) - (lazy ? 1 : 0));
        fast += marcher ? 1 : 0;
    }
    SIM_CHECK(fast > 0);
}

SIM_TEST(leader_scenario_errors_are_reported) {
    auto fails = [](const std::string& from, const std::string& to, const std::string& key) {
        auto c = Campaign::create(replaced(rich_slice(), from, to), 42);
        SIM_CHECK(!c.ok());
        if (!c.ok()) SIM_CHECK_EQ(c.error().key, key);
    };
    fails("\"charge\": 15", "\"chargge\": 15", "unknown_effect");
    fails("\"charge_pct\": 15", "\"charge_pct\": 900", "out_of_range");
    fails("\"tactics_role\": \"elephants\"", "\"tactics_role\": \"mammoths\"", "unknown_tactics_role");
    fails("\"pike\"", "\"pikes\"", "unknown_trait");
}

// --- the sea, passage, common wars, schisms ---

namespace {
struct Change { std::string after, from, to; };  // the first "from" after the anchor
std::string greece_with(const std::vector<Change>& changes) {
    std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/greece/greece.json");
    for (const Change& ch : changes) {
        const std::size_t start = ch.after.empty() ? 0 : text.find(ch.after);
        const std::size_t at = start == std::string::npos ? start : text.find(ch.from, start);
        SIM_CHECK(at != std::string::npos);
        if (at != std::string::npos) text.replace(at, ch.from.size(), ch.to);
    }
    return text;
}
std::string of(const std::string& key) { return "\"name_key\": \"country." + key + "\""; }
const CampaignCountryView& by_key(const CampaignView& v, const std::string& key) {
    for (const CampaignCountryView& c : v.countries) {
        if (c.key == key) return c;
    }
    return v.countries[0];
}
const Change kRichAthens = {of("athens"), "\"gold\": 80", "\"gold\": 900"};
}  // namespace

SIM_TEST(sea_ships_are_built_paid_and_laid_up) {
    auto created = Campaign::create(greece_with({kRichAthens}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignView before = c.view();
    const CampaignCountryView& a = before.countries[0];
    SIM_CHECK(before.naval && a.ships == 5 && a.ship_yards == 2 && a.ship_places >= 9 && a.fleet_task == "guard");
    SIM_CHECK_EQ(a.budget.fleet, 5 * before.ship_upkeep_milli);
    SIM_CHECK_EQ(c.order_ships(5).error().key, std::string("too_many_ships"));
    SIM_CHECK(c.order_ships(3).ok());
    SIM_CHECK_EQ(c.view().countries[0].gold_milli, a.gold_milli - 3 * before.ship_gold_milli);
    SIM_CHECK_EQ(c.order_ships(1).error().key, std::string("yards_busy"));
    SIM_CHECK(next_season(c));
    SIM_CHECK_EQ(c.view().countries[0].ships_building, 3);
    SIM_CHECK(next_season(c));
    SIM_CHECK(c.view().countries[0].ships_building == 0 && c.view().countries[0].ships >= 6);
    const int ships = c.view().countries[0].ships;
    SIM_CHECK(c.order_ships(-2).ok());
    SIM_CHECK_EQ(c.view().countries[0].ships, ships - 2);
    SIM_CHECK_EQ(c.order_ships(-50).error().key, std::string("no_ships"));
    // Without the block there is no sea at all.
    auto dry = Campaign::create(read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json"), 42);
    SIM_CHECK(dry.ok() && !dry.value().view().naval);
    if (dry.ok()) SIM_CHECK_EQ(dry.value().order_ships(1).error().key, std::string("naval_disabled"));
}

SIM_TEST(sea_blockade_strangles_and_closes_crossings) {
    auto created = Campaign::create(greece_with({kRichAthens, {of("athens"), "\"ships\": 5", "\"ships\": 9"}}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    CampaignView v = c.view();
    const std::uint32_t thebes = by_key(v, "thebes").id, sparta = by_key(v, "sparta").id;
    SIM_CHECK_EQ(c.set_fleet_task("blockade", sparta).error().key, std::string("not_at_war"));
    SIM_CHECK_EQ(c.set_fleet_task("sail", thebes).error().key, std::string("unknown_action"));
    SIM_CHECK(c.set_fleet_task("raid", thebes).ok());
    SIM_CHECK(c.set_fleet_task("blockade", thebes).ok());  // the later word counts
    v = c.view();
    SIM_CHECK(v.countries[0].fleet_task == "blockade" && v.countries[0].fleet_target == thebes);
    SIM_CHECK(next_season(c));
    v = c.view();
    SIM_CHECK_EQ(by_key(v, "thebes").blockaded_by, 1U);
    SIM_CHECK(logged(v, "blockade:athens:thebes"));
    // A blockade that goes on is not told again.
    SIM_CHECK(next_season(c));
    v = c.view();
    SIM_CHECK_EQ(by_key(v, "thebes").blockaded_by, 1U);
    SIM_CHECK_EQ(std::count(v.log.begin(), v.log.end(), std::string("blockade:athens:thebes")), 1);

    // The other side of it: a far stronger fleet closes the strait before our army.
    auto weak = Campaign::create(greece_with({{of("athens"), "\"ships\": 5", "\"ships\": 1"}, {of("thebes"), "\"ships\": 1", "\"ships\": 9"}}), 42);
    SIM_CHECK(weak.ok());
    if (!weak.ok()) return;
    v = weak.value().view();
    const std::uint32_t chalkis = province_id(v, "chalkis"), opous = province_id(v, "opous");
    SIM_CHECK(std::find(v.closed_lanes.begin(), v.closed_lanes.end(), std::make_pair(std::min(chalkis, opous), std::max(chalkis, opous))) != v.closed_lanes.end());
}

SIM_TEST(sea_battles_and_raids_cost_ships_and_gold) {
    int battles = 0, raids = 0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        auto created = Campaign::create(greece_with({{of("athens"), "\"ships\": 5", "\"ships\": 8"}, {of("thebes"), "\"ships\": 1", "\"ships\": 6"}}), seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        const std::uint32_t thebes = by_key(c.view(), "thebes").id;
        SIM_CHECK(c.set_fleet_task(seed % 2 ? "blockade" : "raid", thebes).ok());
        SIM_CHECK(next_season(c));
        const CampaignView v = c.view();
        if (logged(v, "sea_battle:")) {
            ++battles;
            SIM_CHECK(v.countries[0].ships + by_key(v, "thebes").ships < 14);
        }
        if (logged(v, "sea_raid:athens:thebes:")) ++raids;
    }
    SIM_CHECK(battles >= 3);
    SIM_CHECK(raids >= 1);
}

SIM_TEST(passage_opens_foreign_borders) {
    auto created = Campaign::create(greece_with({{"\"diplomacy\"", "\"passage_relation\": 5", "\"passage_relation\": -50"}}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    CampaignView v = c.view();
    const std::uint32_t argos = by_key(v, "argos").id, korinthos = province_id(v, "korinthos");
    SIM_CHECK(v.passage && v.call_ally);
    SIM_CHECK_EQ(c.set_order(1, {korinthos}, false, 0).error().key, std::string("border_closed"));
    SIM_CHECK(c.diplomacy_order("propose_passage", argos).ok());
    SIM_CHECK_EQ(c.diplomacy_order("propose_passage", argos).error().key, std::string("passage_exists"));
    SIM_CHECK(c.set_order(1, {korinthos}, false, 0).ok());
    v = c.view();
    SIM_CHECK(v.passages.size() == 1 && v.passages[0].a == 1U && v.passages[0].b == argos && v.passages[0].until_season == 13);
    SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "passage:athens:argos"));
    // A cool neighbour does not open his gates.
    auto cool = Campaign::create(greece_with({}), 42);
    SIM_CHECK(cool.ok());
    if (cool.ok()) SIM_CHECK_EQ(cool.value().diplomacy_order("propose_passage", by_key(cool.value().view(), "thebes").id).error().key, std::string("at_war"));
}

SIM_TEST(ally_is_called_to_a_common_war) {
    auto created = Campaign::create(greece_with({{"\"relations\"", "\"value\": 15", "\"value\": 90"}, {of("athens"), "\"influence\": 10", "\"influence\": 60"}}), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const std::uint32_t sparta = by_key(c.view(), "sparta").id, thebes = by_key(c.view(), "thebes").id;
    SIM_CHECK_EQ(c.diplomacy_order("call_ally", sparta).error().key, std::string("not_allied"));
    SIM_CHECK(c.propose_alliance(sparta).ok());
    SIM_CHECK(!view_at_war(c.view(), sparta, thebes));
    SIM_CHECK(c.diplomacy_order("call_ally", sparta).ok());
    SIM_CHECK(view_at_war(c.view(), sparta, thebes));
    SIM_CHECK(!c.diplomacy_order("call_ally", sparta).ok());
    SIM_CHECK(next_season(c));
    SIM_CHECK(logged(c.view(), "call_to_arms:sparta:athens:thebes"));
}

SIM_TEST(schism_splits_a_wide_state_and_survives_a_save) {
    const std::string text = greece_with({{"\"schism\"", "\"cities\": 7", "\"cities\": 4"}, {"\"schism\"", "\"concord\": 40", "\"concord\": 100"}, {"\"schism\"", "\"chance\": 50", "\"chance\": 100"}});
    int splits = 0;
    for (std::uint64_t seed = 1; seed <= 5 && splits == 0; ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        SIM_CHECK(by_key(c.view(), "rebels_league").eliminated);  // waits for its hour
        while (!c.finished() && splits == 0) {
            if (!next_season(c)) break;
            const CampaignView v = c.view();
            for (const std::string& l : v.log) {
                if (l.compare(0, 10, "civil_war:") != 0) continue;
                ++splits;
                const std::string parent = l.substr(10, l.find(':', 10) - 10), rest = l.substr(l.find(':', 10) + 1);
                const CampaignCountryView &p = by_key(v, parent), &r = by_key(v, rest.substr(0, rest.find(':')));
                std::size_t cities = 0;
                for (const CampaignProvinceView& q : v.provinces) cities += q.owner == r.id ? 1 : 0;
                SIM_CHECK(cities >= 2 && !r.eliminated && r.minor && r.id != p.id);
                SIM_CHECK(view_at_war(v, p.id, r.id));
                auto loaded = Campaign::decode_state(text, seed, {}, c.encode_state());
                SIM_CHECK(loaded.ok());
                if (!loaded.ok()) return;
                SIM_CHECK_EQ(loaded.value().view().checksum, v.checksum);
                for (int i = 0; i < 3 && !c.finished(); ++i) SIM_CHECK(next_season(c) && next_season(loaded.value()));
                SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
                break;
            }
        }
    }
    SIM_CHECK(splits > 0);
}

// Glory of conquest, the price of an occupied city, the siege train and the terms of an early victory.
SIM_TEST(war_pays_more_than_a_quiet_life) {
    const std::string conquest = "\"conquest\": 1", many = "\"conquest\": 50";
    int seen = 0, engines = 0, given[2] = {0, 0};
    for (std::uint64_t seed = 1; seed <= 3; ++seed) {
        for (int kind = 0; kind < 2; ++kind) {
            auto created = Campaign::create(greece_with({{"\"glory\"", conquest, many}, {"\"glory\"", "\"conquest_max\": 4", "\"conquest_max\": 100"},
                                                         {"\"diplomacy\"", "\"held_city\": 20", kind ? "\"held_city\": 40" : "\"held_city\": 0"}}), seed);
            SIM_CHECK(created.ok());
            if (!created.ok()) return;
            Campaign c = std::move(created.value());
            std::map<std::uint32_t, int> start;
            for (const CampaignProvinceView& p : c.view().provinces) ++start[p.owner];
            for (int i = 0; i < 36 && !c.finished(); ++i) {
                const CampaignView before = c.view();
                SIM_CHECK(next_season(c));
                const CampaignView v = c.view();
                for (std::size_t p = 0; p < v.provinces.size(); ++p) given[kind] += v.provinces[p].owner != before.provinces[p].owner ? 1 : 0;
                for (const CampaignArmyView& a : v.armies) for (const CampaignRegimentView& r : a.regiments) engines += r.unit_key == "base:engineers" || r.unit_key == "base:ballista" ? 1 : 0;
                if (before.season % 4 != 0) continue;
                for (std::size_t k = 0; k < v.countries.size(); ++k) {
                    if (v.countries[k].minor || v.countries[k].eliminated) continue;
                    int held = 0;
                    for (const CampaignProvinceView& p : v.provinces) held += p.owner == v.countries[k].id && p.controller == p.owner ? 1 : 0;
                    const int extra = held - start[v.countries[k].id];
                    if (extra <= 0) continue;
                    ++seen;
                    SIM_CHECK(v.countries[k].glory - before.countries[k].glory >= std::min(100, 50 * extra));
                }
            }
        }
    }
    SIM_CHECK(seen > 0 && engines > 0);
    SIM_CHECK(given[1] > given[0]);  // who holds cities keeps more of them
    for (const auto& [from, to] : {std::pair<const char*, const char*>{"\"early_capitals\": 3", "\"early_capitals\": 8"}, {"\"early_seasons\": 8", "\"early_seasons\": 0"}}) {
        auto wrong = Campaign::create(greece_with({{"\"glory\"", from, to}}), 1);
        SIM_CHECK(!wrong.ok() && wrong.error().key == "out_of_range");
    }
}

SIM_TEST(the_leader_of_a_late_game_is_feared) {
    std::int32_t sum[2] = {0, 0};
    for (int run = 0; run < 6; ++run) {
        const int feared = run % 2;
        auto created = Campaign::create(greece_with({{"\"diplomacy\"", "\"leader_from\": 20", feared ? "\"leader_from\": 2" : "\"leader_from\": 200"}, {"\"diplomacy\"", "\"leader_lead\": 112", "\"leader_lead\": 100"}}), 5 + run / 2);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        for (int i = 0; i < 15; ++i) SIM_CHECK(next_season(created.value()));
        for (const CampaignCountryView& k : created.value().view().countries) sum[feared] += k.feared;
    }
    SIM_CHECK(sum[1] > sum[0]);
}

SIM_TEST(own_stories_come_only_to_their_country) {
    std::set<std::string> athenian, seen;
    const sim::content::Json j = sim::content::Json::parse(greece_with({})).value();
    for (std::size_t i = 0; i < j["politics"]["events"].size(); ++i) {
        const sim::content::Json& e = j["politics"]["events"][i];
        if (e.contains("countries") && e["countries"][0].as_string() == "athens") athenian.insert(e["key"].as_string());
    }
    SIM_CHECK(athenian.size() >= 3);
    for (std::uint64_t seed = 1; seed <= 3; ++seed) {
        auto created = Campaign::create(greece_with({}), seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        std::map<std::string, int> times;
        while (!c.finished()) {
            const CampaignEventView e = c.view().event;
            if (e.pending) {
                ++times[e.event_key];
                if (e.event_key.compare(0, 3, "gr_") == 0) SIM_CHECK(athenian.count(e.event_key) == 1);
            }
            if (!next_season(c)) break;
        }
        for (const auto& [key, n] : times) {
            if (key.compare(0, 3, "gr_") != 0) continue;
            SIM_CHECK_EQ(n, 1);
            seen.insert(key);
        }
    }
    SIM_CHECK(seen.size() >= 2);
}

namespace {
// The slice with other numbers in its block "assault".
std::string storm_slice(const std::string& name, const std::string& value) {
    std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    const std::size_t block = text.find("\"assault\": {");
    const std::size_t from = text.find("\"" + name + "\": ", block) + name.size() + 4;
    text.replace(from, text.find_first_of(",\n", from) - from, value);
    return text;
}
// Plays the turn up to a battle for a city; false when the turn has passed without one.
bool until_storm(Campaign& c) {
    answer_event(c);
    if (!c.commit_orders().ok()) return false;
    for (int guard = 0; guard < 500 && !c.finished() && c.stage() != SeasonStage::Planning; ++guard) {
        if (c.battle_ready()) {
            if (c.view().battle_city != 0) return true;
            (void)c.let_generals_decide();
            auto built = c.build_battle();
            auto created = Battle::create(built.value().spec, built.value().plan_a, built.value().plan_b);
            Battle battle = std::move(created.value());
            battle.run();
            if (!c.accept_battle(battle.result()).ok()) return false;
        } else if (!c.advance_work().ok()) {
            return false;
        }
    }
    return false;
}
// The report of a storm that has ended this way.
BattleResult storm_result(const CampaignBattle& b, int winner, int left_a, int left_b) {
    BattleResult r;
    r.winner = winner;
    for (const RegimentSpec& s : b.spec.regiments) {
        RegimentOutcome o;
        o.token = s.token;
        o.side = s.side;
        o.initial_men = s.men;
        o.remaining = s.men * (s.side == Side::A ? left_a : left_b) / 100;
        o.dead = o.initial_men - o.remaining;
        o.status = static_cast<int>(s.side) == winner || winner == 1 ? UnitOutcome::Active : UnitOutcome::Routed;
        r.outcomes.push_back(o);
    }
    return r;
}
// Rome under the walls of a Samnite city with ladders ready; 0 when it has not come to that.
std::uint32_t before_the_walls(Campaign& c) {
    for (int i = 0; i < 12; ++i) {
        const CampaignView v = c.view();
        for (const CampaignProvinceView& p : v.provinces) if (p.can_storm) return p.id;
        for (const CampaignArmyView& a : v.armies) {
            if (a.country != kRome || !a.alive) continue;
            for (std::uint32_t n : v.provinces[a.province - 1].neighbors) {
                if (v.provinces[n - 1].controller == kSamnium && c.set_order(a.id, {n}, true, 0).ok()) break;
            }
        }
        if (!next_season(c)) return 0;
    }
    return 0;
}
}  // namespace

SIM_TEST(storm_takes_a_city_or_leaves_the_siege) {
    auto created = Campaign::create(storm_slice("ai_ratio", "0"), 44);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK_EQ(c.storm_city(1, true).error().key, std::string("cannot_storm"));
    const std::uint32_t city = before_the_walls(c);
    SIM_CHECK(city != 0);
    if (city == 0) return;
    const CampaignProvinceView was = c.view().provinces[city - 1];
    SIM_CHECK(was.works >= 1 && was.works_by == kRome && !was.garrison.empty());
    SIM_CHECK(c.storm_city(city, true).ok());
    SIM_CHECK(c.view().provinces[city - 1].storm);
    SIM_CHECK(until_storm(c));
    SIM_CHECK_EQ(c.view().battle_city, city);
    SIM_CHECK(c.battle_involves_player());
    auto built = c.build_battle();
    SIM_CHECK(built.ok());
    if (!built.ok()) return;
    const CampaignBattle& b = built.value();
    SIM_CHECK(b.spec.field.wall.enabled && b.spec.field.wall.ram && b.spec.field.wall.ladders);
    SIM_CHECK_EQ(b.player_side, 0);
    SIM_CHECK_EQ(b.plan_b.regiments.size(), was.garrison.size());
    SIM_CHECK(Battle::create(b.spec, b.plan_a, b.plan_b).ok());
    // The save made before the storm leads to the same battle.
    auto loaded = Campaign::decode_state(storm_slice("ai_ratio", "0"), 42, {}, c.encode_state());
    SIM_CHECK(loaded.ok());
    if (!loaded.ok()) return;
    SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
    SIM_CHECK_EQ(loaded.value().build_battle().value().spec.regiments.size(), b.spec.regiments.size());

    // Won: the city is ours at once.
    SIM_CHECK(c.accept_battle(storm_result(b, 0, 80, 20)).ok());
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.provinces[city - 1].controller, kRome);
    SIM_CHECK_EQ(v.provinces[city - 1].works, 0);
    SIM_CHECK(v.provinces[city - 1].population < was.population);
    SIM_CHECK(logged(v, "assault:"));
    SIM_CHECK(finish_season(c));
    SIM_CHECK_EQ(c.view().provinces[city - 1].controller, kRome);

    // Beaten off: the city takes heart, the army that has kept together stays, a broken one goes.
    Campaign broken = std::move(loaded.value().clone().value());
    Campaign& d = loaded.value();
    SIM_CHECK(d.accept_battle(storm_result(b, 1, 70, 50)).ok());
    v = d.view();
    SIM_CHECK_EQ(v.provinces[city - 1].controller, was.controller);
    SIM_CHECK(v.provinces[city - 1].resilience >= was.resilience);
    int here = 0;
    for (const CampaignArmyView& a : v.armies) here += a.country == kRome && a.alive && a.province == city ? 1 : 0;
    SIM_CHECK(here > 0);
    std::int32_t men = 0, men_was = 0;
    for (const CampaignRegimentView& r : v.provinces[city - 1].garrison) men += r.men;
    for (const CampaignRegimentView& r : was.garrison) men_was += r.men;
    SIM_CHECK(men < men_was);  // the fallen are missed at the next storm
    SIM_CHECK(broken.accept_battle(storm_result(b, 1, 15, 90)).ok());
    for (const CampaignArmyView& a : broken.view().armies) SIM_CHECK(a.country != kRome || !a.alive || a.province != city);
}

SIM_TEST(a_single_foot_regiment_keeps_the_ram_when_towers_stand_ready) {
    std::string text = storm_slice("ai_sally", "0");
    auto parsed = sim::content::Json::parse(text);
    SIM_CHECK(parsed.ok());
    if (!parsed.ok()) return;
    sim::content::Json doc = std::move(parsed.value());
    sim::content::Json legio = doc["armies"][0];
    for (auto& kv : legio.members()) {
        if (kv.first != "regiments") continue;
        auto& regiments = kv.second.items();
        regiments.resize(2);
        regiments[1].set("unit", sim::content::Json("base:ballista"));  // siege engines finish the works twice as fast
        regiments[1].set("men", sim::content::Json(30));
    }
    sim::content::Json armies = sim::content::Json::make_array();
    armies.push_back(std::move(legio));
    doc.set("armies", std::move(armies));
    auto created = Campaign::create(doc.dump(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const std::uint32_t city = before_the_walls(c);
    SIM_CHECK(city != 0);
    if (city == 0) return;
    const CampaignProvinceView was = c.view().provinces[city - 1];
    SIM_CHECK(was.controller != kRome && was.works >= 2 && was.works_by == kRome && was.can_storm);
    SIM_CHECK(c.storm_city(city, true).ok() && until_storm(c));
    if (!c.battle_ready()) return;
    auto built = c.build_battle();
    SIM_CHECK(built.ok());
    if (!built.ok()) return;
    const CampaignBattle& b = built.value();
    SIM_CHECK(b.spec.field.wall.enabled && b.spec.field.wall.ram);
    bool breaker = false;
    for (const RegimentSpec& r : b.spec.regiments) {
        if (r.side != Side::A || r.siege_tower) continue;
        if (r.traits & (kTraitCavalry | kTraitChariot | kTraitRanged | kTraitArtillery | kTraitDogs)) continue;
        breaker = true;
    }
    SIM_CHECK(breaker);  // somebody keeps the ram, even when the sole foot regiment could have a tower
}

SIM_TEST(the_ai_storms_a_city_of_the_player) {
    auto created = Campaign::create(storm_slice("ai_ratio", "1"), 2);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    bool came = false;
    for (int i = 0; i < 30 && !came && !c.finished(); ++i) came = until_storm(c);
    SIM_CHECK(came);
    if (!came) return;
    const CampaignView v = c.view();
    SIM_CHECK_EQ(v.provinces[v.battle_city - 1].controller, kRome);
    auto built = c.build_battle();
    SIM_CHECK(built.ok());
    if (!built.ok()) return;
    SIM_CHECK_EQ(built.value().player_side, 1);
    SIM_CHECK_EQ(built.value().player_regiments.size(), v.provinces[v.battle_city - 1].garrison.size());
    // The player commands the citizens as any other regiment.
    const RegimentPlan& first = built.value().plan_b.regiments.front();
    SIM_CHECK(c.set_battle_plan(std::to_string(first.token) + " 200000 186000 0 hold 0 - 0 -").ok());
    auto moved = c.build_battle();
    SIM_CHECK(moved.ok() && moved.value().plan_b.regiments.front().pos.x == 200000);
    SIM_CHECK(finish_season(c));
}

// A city of Rome with an enemy under its walls who has built something; 0 when it has not come to that.
namespace {
std::uint32_t rome_besieged(Campaign& c) {
    for (int i = 0; i < 30 && !c.finished(); ++i) {
        const CampaignView v = c.view();
        for (const CampaignProvinceView& p : v.provinces) if (p.can_sally) return p.id;
        if (!next_season(c)) return 0;
    }
    return 0;
}
}  // namespace

SIM_TEST(a_sally_burns_the_works_or_costs_the_garrison) {
    const std::string text = storm_slice("ai_ratio", "0");
    Campaign c = std::move(Campaign::create(text, 54).value());
    SIM_CHECK_EQ(c.sally_city(1, true).error().key, std::string("cannot_sally"));
    const std::uint32_t city = rome_besieged(c);
    SIM_CHECK(city != 0);
    if (city == 0) return;
    const CampaignProvinceView was = c.view().provinces[city - 1];
    SIM_CHECK(was.controller == kRome && was.works >= 1);
    SIM_CHECK(c.sally_city(city, true).ok());
    SIM_CHECK(c.view().provinces[city - 1].sally);
    SIM_CHECK(until_storm(c));
    SIM_CHECK(c.view().battle_sally);
    SIM_CHECK_EQ(c.view().battle_city, city);
    const CampaignBattle b = c.build_battle().value();
    SIM_CHECK_EQ(b.player_side, 1);
    const WallSpec& w = b.spec.field.wall;
    SIM_CHECK(w.enabled && w.sally && !w.ram && !w.ladders);
    SIM_CHECK_EQ(b.spec.max_ticks, kSallyTicks);
    int asleep = 0, before = 0;
    for (const RegimentSpec& r : b.spec.regiments) asleep += r.wakes_at_ticks > 0 ? 1 : 0;
    for (const RegimentPlan& r : b.plan_b.regiments) before += r.pos.y < w.y_mm - w.half_thickness_mm ? 1 : 0;
    SIM_CHECK(before > 0);
    SIM_CHECK(asleep * 3 <= static_cast<int>(b.plan_a.regiments.size()) * 2);
    SIM_CHECK(Battle::create(b.spec, b.plan_a, b.plan_b).ok());
    auto loaded = Campaign::decode_state(text, 54, {}, c.encode_state());
    SIM_CHECK(loaded.ok());
    if (!loaded.ok()) return;
    SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
    SIM_CHECK(loaded.value().view().battle_sally);

    // The engines burn: the enemy begins from nothing and the city takes heart.
    SIM_CHECK(c.accept_battle(storm_result(b, 1, 80, 60)).ok());
    CampaignView v = c.view();
    SIM_CHECK_EQ(v.provinces[city - 1].works, 0);
    SIM_CHECK(logged(v, "sally:"));
    SIM_CHECK(finish_season(c));
    v = c.view();
    SIM_CHECK_EQ(v.provinces[city - 1].controller, kRome);
    SIM_CHECK_EQ(v.provinces[city - 1].works, 0);
    SIM_CHECK(!v.provinces[city - 1].sally);

    // Beaten: the works stand and there are fewer to man the wall.
    Campaign& d = loaded.value();
    SIM_CHECK(d.accept_battle(storm_result(b, 0, 90, 30)).ok());
    v = d.view();
    SIM_CHECK_EQ(v.provinces[city - 1].works, was.works);
    SIM_CHECK(v.provinces[city - 1].population < was.population);
    SIM_CHECK(v.provinces[city - 1].garrison.front().men < was.garrison.front().men);
    SIM_CHECK(finish_season(d));
}

SIM_TEST(marksmen_of_a_besieged_city_have_three_times_the_missiles) {
    auto shots = [](const char* times) {
        std::string text = storm_slice("ai_ratio", "0");
        const std::string was = "\"city_ammo\": 3";
        text.replace(text.find(was), was.size(), std::string("\"city_ammo\": ") + times);
        Campaign c = std::move(Campaign::create(text, 44).value());
        const std::uint32_t city = before_the_walls(c);
        SIM_CHECK(city != 0 && c.storm_city(city, true).ok() && until_storm(c));
        std::int32_t n = 0;
        const CampaignBattle b = std::move(c.build_battle().value());
        for (const RegimentSpec& r : b.spec.regiments) if (r.side == Side::B && r.volley.enabled) n = r.volley.volleys;
        return n;
    };
    const std::int32_t one = shots("1"), three = shots("3");
    SIM_CHECK(one > 0);
    SIM_CHECK_EQ(three, one * 3);
}

SIM_TEST(a_taken_city_may_be_plundered_once) {
    Campaign c = std::move(Campaign::create(storm_slice("ai_ratio", "0"), 44).value());
    const std::uint32_t city = before_the_walls(c);
    SIM_CHECK(city != 0);
    if (city == 0) return;
    SIM_CHECK_EQ(c.sack_city(city).error().key, std::string("cannot_sack"));
    SIM_CHECK(c.storm_city(city, true).ok() && until_storm(c));
    SIM_CHECK(c.accept_battle(storm_result(c.build_battle().value(), 0, 80, 20)).ok());
    SIM_CHECK(finish_season(c));
    Campaign kept = std::move(c.clone().value());
    const CampaignView was = c.view();
    const CampaignProvinceView& p = was.provinces[city - 1];
    SIM_CHECK(p.controller == kRome && p.sack_gold > 0);
    SIM_CHECK(c.sack_city(city).ok());
    const CampaignView v = c.view();
    const CampaignProvinceView& q = v.provinces[city - 1];
    SIM_CHECK_EQ(v.countries[0].gold_milli, was.countries[0].gold_milli + p.sack_gold * 1000);
    SIM_CHECK(q.population < p.population && q.prosperity < p.prosperity && q.loyalty <= p.loyalty);
    SIM_CHECK_EQ(q.sack_gold, 0);
    SIM_CHECK(view_relation(v, 1, p.owner) < view_relation(was, 1, p.owner));
    SIM_CHECK(logged(v, "sack:"));
    SIM_CHECK_EQ(c.sack_city(city).error().key, std::string("cannot_sack"));
    // Whoever does not plunder at once does not plunder at all.
    SIM_CHECK(next_season(kept));
    SIM_CHECK_EQ(kept.view().provinces[city - 1].sack_gold, 0);
    SIM_CHECK(!kept.sack_city(city).ok());
}

SIM_TEST(storm_scenario_errors_are_reported) {
    auto fails = [](const std::string& name, const std::string& value, const std::string& key) {
        auto c = Campaign::create(storm_slice(name, value), 42);
        SIM_CHECK(!c.ok() && c.error().key == key);
    };
    fails("foot", "\"base:giants\"", "unknown_unit");
    fails("missiles", "\"base:light_cavalry\"", "cannot_man_a_wall");
    fails("most", "40", "out_of_range");
    fails("city_ammo", "0", "out_of_range");
    fails("sack_relation", "5", "out_of_range");
}

SIM_TEST(sea_and_schism_scenario_errors_are_reported) {
    auto fails = [](const Change& change, const std::string& key) {
        auto c = Campaign::create(greece_with({change}), 42);
        SIM_CHECK(!c.ok());
        if (!c.ok()) SIM_CHECK_EQ(c.error().key, key);
    };
    fails({"\"naval\"", "\"opous\"", "\"thebai\""}, "no_coast");
    fails({"\"naval\"", "\"opous\"", "\"atlantis\""}, "unknown_province");
    fails({"\"naval\"", "\"opous\"", "\"sparte\""}, "not_adjacent");
    fails({"\"naval\"", "\"loss_pct\": 45", "\"loss_pct\": 0"}, "out_of_range");
    fails({"\"naval\"", "\"navigation\"", "\"teleport\""}, "unknown_reform");
    fails({"\"schism\"", "\"cities\": 7", "\"cities\": 2"}, "out_of_range");
    fails({"\"gr_old_claim\"", "\"argos\"", "\"troy\""}, "unknown_country");
    fails({of("rebels_league"), "\"reserve\": true", "\"reserve\": false"}, "reserve_owns_land");
}

// --- generations ---

namespace {
// Greece led by the king of Macedon, with money for everything.
std::string macedon_with(std::vector<Change> changes) {
    changes.insert(changes.begin(), {{"\"victory\"", "\"player_country\": \"athens\"", "\"player_country\": \"macedon\""},
                                     {of("macedon"), "\"gold\": ", "\"gold\": 9"},
                                     {of("macedon"), "\"influence\": ", "\"influence\": 9"}});
    changes.push_back({of("athens"), "\"player\": true", "\"player\": false"});
    changes.push_back({of("macedon"), "\"player\": false", "\"player\": true"});
    changes.push_back({"\"victory\"", "\"original_capital\": \"athenai\"", "\"original_capital\": \"pella\""});
    return greece_with(changes);
}
const CampaignCountryView& mine(const CampaignView& v) { return v.countries[v.player_country - 1]; }
const CampaignPersonView* person_of(const CampaignCountryView& c, std::uint32_t id) {
    for (const CampaignPersonView& p : c.people) {
        if (p.id == id) return &p;
    }
    return nullptr;
}
}  // namespace

SIM_TEST(generations_people_age_are_born_and_inherit) {
    int crowns = 0, by_heir = 0, born = 0, children_in_office = 0;
    for (std::uint64_t seed = 1; seed <= 2; ++seed) {
        auto created = Campaign::create(greece_with({}), seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        SIM_CHECK_EQ(c.view().year, 362);
        CampaignView was = c.view();
        for (int turn = 0; turn < 40 && !c.finished(); ++turn) {
            if (!next_season(c)) break;
            const CampaignView v = c.view();
            for (std::size_t i = 0; i < v.countries.size(); ++i) {
                const CampaignCountryView &a = was.countries[i], &b = v.countries[i];
                if (a.eliminated || b.eliminated) continue;
                for (const CampaignPersonView& p : b.people) {
                    const CampaignPersonView* old = person_of(a, p.id);
                    if (old) SIM_CHECK_EQ(p.years, old->years + 1);
                    else born += p.years == 0 && p.parent != 0 ? 1 : 0;
                    SIM_CHECK_EQ(p.minor, p.years < 16);
                    children_in_office += p.minor && p.office != "none" && p.office != "ruler" ? 1 : 0;
                }
                const CampaignPersonView *before = ruler_of(a), *now = ruler_of(b);
                SIM_CHECK(now != nullptr);
                if (!before || !now || a.next_election != 0 || b.next_election != 0 || before->id == now->id || a.heir == 0) continue;
                ++crowns;
                by_heir += now->id == a.heir ? 1 : 0;
            }
            if (turn == 3) SIM_CHECK_EQ(v.year, 358);  // four turns are one campaign year and four years of life
            was = v;
        }
    }
    SIM_CHECK(born > 20);
    SIM_CHECK_EQ(children_in_office, 0);
    SIM_CHECK(crowns > 0 && by_heir * 10 >= crowns * 8);
}

SIM_TEST(generations_heirs_are_named_taught_and_disinherited) {
    const std::string text = macedon_with({});
    bool named = false, taught = false;
    for (std::uint64_t seed = 1; seed <= 12 && !(named && taught); ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        const CampaignView v = c.view();
        const CampaignCountryView me = mine(v);
        const CampaignPersonView* king = ruler_of(me);
        SIM_CHECK(king && me.heir != 0 && me.heir != king->id && !me.claim_grade.empty());
        if (!king || me.heir == 0) return;
        SIM_CHECK_EQ(c.name_heir(me.heir).error().key, std::string("already_heir"));
        SIM_CHECK_EQ(c.name_heir(king->id).error().key, std::string("unknown_person"));
        const CampaignPersonView *other = nullptr, *child = nullptr, *stranger = nullptr;
        for (const CampaignPersonView& p : me.people) {
            if (p.house != king->house) stranger = &p;
            else if (p.id != king->id && p.id != me.heir && !p.minor) other = &p;
            if (p.minor) child = &p;
        }
        SIM_CHECK_EQ(c.name_heir(stranger->id).error().key, std::string("not_of_the_dynasty"));
        SIM_CHECK_EQ(c.teach_heir(king->id, "zeal").error().key, std::string("grown_up"));
        if (child && !taught) {
            taught = true;
            SIM_CHECK_EQ(c.teach_heir(child->id, "dancing").error().key, std::string("unknown_skill"));
            SIM_CHECK(c.teach_heir(child->id, "zeal").ok());
            SIM_CHECK_EQ(person_of(mine(c.view()), child->id)->teaching, std::string("zeal"));
            SIM_CHECK_EQ(mine(c.view()).gold_milli, me.gold_milli - v.teach_gold * 1000);
            SIM_CHECK_EQ(c.teach_heir(child->id, "charm").error().key, std::string("already_taught"));
        }
        if (other && !named) {
            named = true;
            SIM_CHECK(c.name_heir(other->id).ok());
            CampaignCountryView now = mine(c.view());
            SIM_CHECK(now.heir == other->id && now.heir_named && now.influence == me.influence - 5);
            SIM_CHECK(c.disinherit(other->id).ok());
            now = mine(c.view());
            SIM_CHECK(now.heir == me.heir && !now.heir_named && now.authority == me.authority - 10);
            SIM_CHECK(person_of(now, other->id)->barred);
            SIM_CHECK_EQ(c.name_heir(other->id).error().key, std::string("disinherited"));
            SIM_CHECK_EQ(c.disinherit(other->id).error().key, std::string("disinherited"));
        }
        // The orders wait in the draft, are saved with it and still stand a turn later.
        auto loaded = Campaign::decode_state(text, seed, {}, c.encode_state());
        SIM_CHECK(loaded.ok());
        if (!loaded.ok()) return;
        SIM_CHECK(next_season(c) && next_season(loaded.value()));
        SIM_CHECK_EQ(loaded.value().view().checksum, c.view().checksum);
        if (named && other) {
            const CampaignPersonView* p = person_of(mine(c.view()), other->id);
            if (p) SIM_CHECK(p->barred);
        }
    }
    SIM_CHECK(named && taught);
}

SIM_TEST(generations_a_child_on_the_throne_has_a_regent) {
    const std::string text = macedon_with({{"\"generations\"", "\"mortality\": 10", "\"mortality\": 90"}, {"\"generations\"", "\"adult\": 16", "\"adult\": 21"}});
    bool seen = false, over = false;
    for (std::uint64_t seed = 1; seed <= 12 && !(seen && over); ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        for (int turn = 0; turn < 30 && !c.finished() && !over; ++turn) {
            if (!next_season(c)) break;
            const CampaignView v = c.view();
            const CampaignCountryView& me = mine(v);
            const CampaignPersonView* king = ruler_of(me);
            if (me.eliminated || !king) break;
            SIM_CHECK_EQ(me.regent != 0, king->minor);
            if (seen && !king->minor && logged(v, "regency_over:macedon:")) over = true;
            if (me.regent == 0 || seen) continue;
            seen = true;
            SIM_CHECK(!person_of(me, me.regent)->minor);
            SIM_CHECK_EQ(c.declare_war(v.player_country == 1 ? 2 : 1).error().key, std::string("regency"));
            SIM_CHECK_EQ(c.appoint(king->id, "none", 0).error().key, std::string("too_young"));
            SIM_CHECK_EQ(c.disinherit(me.regent).error().key, std::string("regency"));
            auto loaded = Campaign::decode_state(text, seed, {}, c.encode_state());
            SIM_CHECK(loaded.ok());
            if (loaded.ok()) SIM_CHECK_EQ(loaded.value().view().checksum, v.checksum);
        }
    }
    SIM_CHECK(seen);
    SIM_CHECK(over);
}

SIM_TEST(generations_scenario_errors_are_reported) {
    for (const Change& change : std::vector<Change>{{"\"generations\"", "\"years\": 4", "\"years\": 40"}, {"\"generations\"", "\"adult\": 16", "\"adult\": 60"},
                                                    {"\"generations\"", "\"house\": 7", "\"house\": 1"}, {"\"generations\"", "\"year\": 362", "\"year\": 0"}}) {
        auto c = Campaign::create(greece_with({change}), 42);
        SIM_CHECK(!c.ok() && c.error().key == "out_of_range");
    }
}

SIM_TEST(war_course_is_told_to_the_player) {
    // Rome fights by itself: a passive player never makes anybody tired.
    const std::string text = slice_with("\"ai_develop\": true,", "\"ai_develop\": true, \"autoplay\": true,");
    std::set<int> values;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        for (int turn = 0; turn < 25 && !c.finished(); ++turn) {
            const CampaignView v = c.view();
            for (const CampaignWarView& w : v.wars) {
                if (!w.active) continue;
                SIM_CHECK_EQ(w.ours, w.a == v.player_country || w.b == v.player_country);
                if (!w.ours) continue;
                const int sum = w.weariness + w.defeats + w.cities + w.strength;
                SIM_CHECK_EQ(w.yields, std::max(0, std::min(100, sum)));
                values.insert(w.yields);
                for (std::uint32_t id : w.demands) {
                    bool lost = false;  // only cities it already holds are asked for
                    for (const CampaignProvinceView& p : v.provinces) lost = lost || (p.id == id && p.owner == v.player_country && p.controller != v.player_country);
                    SIM_CHECK(lost);
                }
            }
            if (!next_season(c)) break;
        }
    }
    SIM_CHECK(values.size() >= 4);
}

SIM_TEST(clever_rulers_spend_what_they_hoard) {
    std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    std::string plain = text;
    for (std::size_t at = 0; (at = plain.find("\"wits\": true", at)) != std::string::npos;) plain.replace(at, 12, "\"wits\": false");
    SIM_CHECK(plain != text);
    std::int64_t gold[2] = {0, 0}, men[2] = {0, 0};
    for (int mind = 0; mind < 2; ++mind) {
        for (std::uint64_t seed = 4; seed <= 9; ++seed) {
            auto created = Campaign::create(mind == 1 ? text : plain, seed);
            SIM_CHECK(created.ok());
            if (!created.ok()) return;
            Campaign c = std::move(created.value());
            for (int turn = 0; turn < 24 && !c.finished(); ++turn) if (!next_season(c)) break;
            const CampaignView v = c.view();
            for (const CampaignCountryView& k : v.countries) if (!k.minor && !k.eliminated && k.id != v.player_country) gold[mind] += k.gold_milli;
            for (const CampaignArmyView& a : v.armies) for (const auto& r : a.regiments) if (a.alive && a.country != v.player_country) men[mind] += r.men;
        }
    }
    SIM_CHECK(gold[1] < gold[0]);
    SIM_CHECK(men[1] > men[0]);
}

SIM_TEST(campaign_can_be_played_on_after_the_end) {
    std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    {
        // a state that has fallen cannot be played on: an idle Rome does not live to the end here
        auto lost = Campaign::create(text, 42);
        SIM_CHECK(lost.ok());
        if (!lost.ok()) return;
        for (int turn = 0; turn < 70 && !lost.value().finished(); ++turn) if (!play_season(lost.value())) break;
        SIM_CHECK(lost.value().view().end_reason == "elimination");
        SIM_CHECK(!lost.value().play_on().ok());
    }
    const std::size_t at = text.find("\"seasons\": 60", text.find("\"victory\""));
    SIM_CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    text.replace(at, 13, "\"seasons\": 8");
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK(!c.play_on().ok());  // not before the end
    int guard = 0;
    while (!c.finished() && guard++ < 70) if (!play_season(c)) break;
    SIM_CHECK(c.finished());
    const CampaignView end = c.view();
    SIM_CHECK(!end.played_on);
    bool alive = false;
    for (const CampaignCountryView& k : end.countries) alive = alive || (k.id == end.player_country && !k.eliminated);
    SIM_CHECK(alive);
    SIM_CHECK(c.play_on().ok());
    SIM_CHECK(!c.play_on().ok());
    CampaignView v = c.view();
    SIM_CHECK(v.played_on && !v.finished);
    SIM_CHECK_EQ(v.season, end.season + 1);
    SIM_CHECK_EQ(v.winner_country, end.winner_country);
    SIM_CHECK(v.end_reason == end.end_reason);
    // a save of the longer game is the same game
    auto copy = Campaign::decode_state(text, 42, {}, c.encode_state());
    SIM_CHECK(copy.ok());
    if (!copy.ok()) return;
    for (int turn = 0; turn < 12 && !c.finished(); ++turn) {
        SIM_CHECK(play_season(c));
        SIM_CHECK(play_season(copy.value()));
    }
    v = c.view();
    SIM_CHECK_EQ(v.checksum, copy.value().view().checksum);
    SIM_CHECK(v.season > end.season + 1);
    SIM_CHECK_EQ(v.finished ? v.end_reason : std::string("elimination"), std::string("elimination"));
}

// --- gifts of rulers, regiments sent home ---

namespace {
Change gifted_macedon(const std::string& gift) {
    const std::string style = "\"ai_style\": \"schemer\"";
    return {of("macedon"), style, "\"ruler\": {\"name\": 1, \"house\": \"argeads\", \"years\": 21, \"skills\": [5, 3, 2, 3], \"gift\": \"" + gift + "\"}, " + style};
}
std::size_t land_of(const CampaignView& v, const std::string& key) {
    std::size_t n = 0;
    for (const CampaignProvinceView& p : v.provinces) n += p.owner == by_key(v, key).id ? 1 : 0;
    return n;
}
}  // namespace

SIM_TEST(genius_of_war_conquers_and_the_save_keeps_him) {
    std::size_t usual = 0, genius = 0;
    bool gates = false, spoils = false, joined = false;
    for (std::uint64_t seed = 1; seed <= 2; ++seed) {
        for (int gifted = 0; gifted < 2; ++gifted) {
            const std::string text = greece_with(gifted ? std::vector<Change>{gifted_macedon("war_genius")} : std::vector<Change>{});
            auto created = Campaign::create(text, seed);
            SIM_CHECK(created.ok());
            if (!created.ok()) return;
            Campaign c = std::move(created.value());
            if (gifted) SIM_CHECK_EQ(by_key(c.view(), "macedon").ai_style, std::string("conqueror"));
            std::size_t most = 0;
            for (int turn = 0; turn < 24 && !c.finished(); ++turn) {
                if (!next_season(c)) break;
                const CampaignView v = c.view();
                most = std::max(most, land_of(v, "macedon"));
                if (!gifted) continue;
                gates = gates || logged(v, "gates:");
                spoils = spoils || logged(v, "spoils:macedon:");
                joined = joined || logged(v, "beaten_join:macedon:");
            }
            (gifted ? genius : usual) += most;
            if (gifted && seed == 1 && !c.finished()) {
                auto copy = Campaign::decode_state(text, seed, {}, c.encode_state());
                SIM_CHECK(copy.ok());
                if (!copy.ok()) return;
                for (int turn = 0; turn < 3 && !c.finished(); ++turn) {
                    SIM_CHECK(next_season(c));
                    SIM_CHECK(next_season(copy.value()));
                }
                SIM_CHECK_EQ(c.view().checksum, copy.value().view().checksum);
            }
        }
    }
    SIM_CHECK(genius >= usual + 4);
    SIM_CHECK(gates);
    SIM_CHECK(spoils);
    SIM_CHECK(joined);
}

SIM_TEST(a_gift_shows_itself_on_the_throne_once_in_the_world) {
    const std::string anchor = "\"key\": \"war_genius\"";
    const std::string text = greece_with({{anchor, "\"chance\": 28", "\"chance\": 1000"}, {anchor, "\"small\": 15", "\"small\": 1000"}});
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    bool shown = false, died = false;
    for (int turn = 0; turn < 50 && !c.finished(); ++turn) {
        if (!next_season(c)) break;
        const CampaignView v = c.view();
        shown = shown || logged(v, "genius:");
        died = died || logged(v, "great_death:");
        int living = 0;
        for (const CampaignCountryView& k : v.countries) {
            for (const CampaignPersonView& p : k.people) {
                living += p.office == "ruler" && std::find(p.traits.begin(), p.traits.end(), "war_genius") != p.traits.end() ? 1 : 0;
            }
        }
        SIM_CHECK(living <= 1);
    }
    SIM_CHECK(shown);
    SIM_CHECK(died);
}

SIM_TEST(gift_scenario_errors_are_reported) {
    auto fails = [](const Change& change, const std::string& key) {
        auto c = Campaign::create(greece_with({change}), 42);
        SIM_CHECK(!c.ok());
        if (!c.ok()) SIM_CHECK_EQ(c.error().key, key);
    };
    const std::string anchor = "\"key\": \"war_genius\"";
    fails({anchor, "\"chance\": 28", "\"chance\": 2000"}, "out_of_range");
    fails({anchor, "\"surrender\": 3", "\"surrender\": 9"}, "out_of_range");
    fails({anchor, "\"style\": \"conqueror\"", "\"style\": \"dreamer\""}, "unknown_ai_style");
    fails(gifted_macedon("brave"), "unknown_trait");
}

SIM_TEST(regiments_are_sent_home_and_called_up_again) {
    const std::string text = macedon_with({});
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignView was = c.view();
    std::uint32_t own = 0, foreign = 0;
    std::int32_t men = 0;
    for (const CampaignArmyView& a : was.armies) {
        if (!a.alive || a.regiments.empty()) continue;
        if (a.country != was.player_country) foreign = a.regiments.front().id;
        else if (own == 0 && was.provinces[a.province - 1].owner == a.country) own = a.regiments.front().id, men = a.regiments.front().men;
    }
    SIM_CHECK(own != 0 && foreign != 0);
    SIM_CHECK_EQ(c.disband_regiment(foreign).error().key, std::string("unknown_regiment"));
    SIM_CHECK_EQ(c.disband_regiment(999999).error().key, std::string("unknown_regiment"));
    SIM_CHECK(c.disband_regiment(own).ok());
    SIM_CHECK_EQ(c.disband_regiment(own).error().key, std::string("unknown_regiment"));  // he is on his way already
    // the order survives a save and does the same thing
    auto copy = Campaign::decode_state(text, 42, {}, c.encode_state());
    SIM_CHECK(copy.ok());
    if (!copy.ok()) return;
    SIM_CHECK(next_season(c));
    SIM_CHECK(next_season(copy.value()));
    const CampaignView v = c.view();
    SIM_CHECK_EQ(v.checksum, copy.value().view().checksum);
    SIM_CHECK(logged(v, "disbanded:macedon:"));
    SIM_CHECK(mine(v).recruits >= mine(was).recruits + men / 2);
    for (const CampaignArmyView& a : v.armies) {
        for (const CampaignRegimentView& r : a.regiments) SIM_CHECK(!a.alive || r.id != own || r.men == 0);
    }
}

// --- peoples, schools, paired reforms, great houses ---

namespace {
using sim::content::Json;
// Every country's reforms by their pairs: only those that are not a custom of others.
std::map<std::string, std::vector<std::string>> reform_pairs(const Json& doc, const CampaignCountryView& c) {
    std::map<std::string, std::vector<std::string>> pairs;
    const Json& all = doc["realm"]["reforms"];
    for (std::size_t i = 0; i < all.size(); ++i) {
        bool ours = all[i]["cultures"].size() + all[i]["countries"].size() == 0;
        for (std::size_t k = 0; k < all[i]["cultures"].size(); ++k) ours = ours || all[i]["cultures"][k].as_string() == c.culture;
        for (std::size_t k = 0; k < all[i]["countries"].size(); ++k) ours = ours || all[i]["countries"][k].as_string() == c.key;
        if (ours) pairs[all[i]["pair"].as_string()].push_back(all[i]["key"].as_string());
    }
    return pairs;
}
// The slice with research to spare: a reform a turn.
std::string studious_slice() {
    std::string text = rich_slice();
    const std::string was = "\"research_base\": 5";
    text.replace(text.find(was), was.size(), "\"research_base\": 90");
    return text;
}
bool adopt(Campaign& c, const std::string& key) {
    if (!c.set_reform(key).ok()) return false;
    for (int i = 0; i < 12; ++i) {
        if (!next_season(c)) return false;
        const std::vector<std::string> have = c.view().countries[0].reforms;
        if (std::find(have.begin(), have.end(), key) != have.end()) return true;
    }
    return false;
}
int riders(const CampaignView& v, std::uint32_t country, const Json& doc, int& all) {
    int horse = 0;
    all = 0;
    for (const CampaignArmyView& a : v.armies) {
        if (a.country != country || !a.alive) continue;
        for (const CampaignRegimentView& r : a.regiments) {
            if (r.men <= 0) continue;
            ++all;
            const Json& traits = doc["unit_types"][r.unit_key.c_str()]["traits"];
            for (std::size_t i = 0; i < traits.size(); ++i) horse += traits[i].as_string() == "cavalry" ? 1 : 0;
        }
    }
    return horse;
}
}  // namespace

SIM_TEST(half_of_the_reforms_is_all_a_country_can_have) {
    for (const char* name : {"italy_slice", "greece", "oikumene"}) {
        const std::string text = read_text(std::string(IMPERIUM_CONTENT_DIR "/scenarios/") + name + "/" + name + ".json");
        const Json doc = Json::parse(text).value();
        auto created = Campaign::create(text, 1);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        for (const CampaignCountryView& c : created.value().view().countries) {
            const auto pairs = reform_pairs(doc, c);
            SIM_CHECK_EQ(pairs.size(), 16U);
            for (const auto& kv : pairs) SIM_CHECK_EQ(kv.second.size(), 2U);
        }
    }
}

SIM_TEST(a_reform_closes_the_one_that_stands_against_it) {
    auto created = Campaign::create(studious_slice(), 111);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    SIM_CHECK_EQ(c.set_reform("engineering").error().key, std::string("reform_required"));
    SIM_CHECK_EQ(c.set_reform("linen_legion").error().key, std::string("foreign_reform"));
    SIM_CHECK(adopt(c, "pastures"));
    const Error closed = c.set_reform("crop_rotation").error();
    SIM_CHECK_EQ(closed.key, std::string("reform_closed"));
    SIM_CHECK_EQ(closed.detail, std::string("pastures"));
    // What comes next asks only that the question has been settled, one way or the other.
    SIM_CHECK(c.set_reform("engineering").ok());
    SIM_CHECK_EQ(c.set_reform("pastures").error().key, std::string("reform_adopted"));
}

SIM_TEST(foot_is_raised_in_barracks_and_riders_in_stables) {
    auto created = Campaign::create(rich_slice(), 2);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignView v = c.view();
    const std::uint32_t roma = province_id(v, "roma");
    const Error none = c.order_recruit(roma, "base:equites").error();
    SIM_CHECK_EQ(none.key, std::string("building_required"));
    SIM_CHECK_EQ(none.detail, std::string("stables"));
    // Romans are born to go on foot: hastati for less than their price, riders for more, and no great stables.
    const CampaignProvinceView& city = v.provinces[roma - 1];
    std::int32_t foot = 0, horse = 0, trained = 0;
    for (std::size_t i = 0; i < city.troops.size(); ++i) {
        if (city.troops[i] == "base:hastati") foot = city.troop_gold[i], trained = city.troop_xp[i];
        if (city.troops[i].rfind("base:equites", 0) == 0) horse = city.troop_gold[i];
    }
    const Json doc = Json::parse(rich_slice()).value();
    const std::int64_t foot_price = doc["unit_types"]["base:hastati"]["cost_gold_milli"].as_int(), horse_price = doc["unit_types"]["base:equites"]["cost_gold_milli"].as_int();
    const Json& scale = doc["realm"]["musters"]["cost"];
    SIM_CHECK_EQ(foot, foot_price * 9 / 10 * scale[4].as_int() / 100);   // spring, and the skill of 5
    SIM_CHECK_EQ(horse, horse_price * 9 / 10 * scale[1].as_int() / 100);  // the skill of 2
    SIM_CHECK(trained > 0);
    for (int level = 1; level <= 2; ++level) {
        SIM_CHECK(c.order_build(roma, "stables").ok());
        for (int i = 0; i < 6 && c.view().provinces[roma - 1].build_queued == "stables"; ++i) SIM_CHECK(next_season(c));
    }
    SIM_CHECK_EQ(c.order_build(roma, "stables").error().key, std::string("not_our_way"));
}

SIM_TEST(armies_keep_the_custom_of_their_people) {
    const std::string text = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    const Json doc = Json::parse(text).value();
    int tarentum = 0, samnium = 0, all_t = 0, all_s = 0;
    for (std::uint64_t seed : {3ULL, 4ULL, 5ULL}) {
        auto created = Campaign::create(text, seed);
        SIM_CHECK(created.ok());
        if (!created.ok()) return;
        Campaign c = std::move(created.value());
        for (int i = 0; i < 24 && !c.finished(); ++i) SIM_CHECK(next_season(c));
        int n = 0;
        tarentum += riders(c.view(), kTarentum, doc, n), all_t += n;
        samnium += riders(c.view(), kSamnium, doc, n), all_s += n;
    }
    SIM_CHECK(all_t > 10 && all_s > 10);
    SIM_CHECK(tarentum * 100 / std::max(1, all_t) >= 22);
    SIM_CHECK(samnium * 100 / std::max(1, all_s) <= 18);
}

SIM_TEST(great_houses_have_claims_rivals_and_a_home) {
    auto created = Campaign::create(rich_slice(), 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    auto rome = [&]() { return c.view().countries[0]; };
    auto part = [](const CampaignHouseView& h, const std::string& key) {
        for (const auto& kv : h.mood) if (kv.first == key) return kv.second;
        return 0;
    };
    // The Fabii want the armies. A Cornelius with the only legions offends them, a Fabius pleases.
    const CampaignView v = c.view();
    std::uint32_t fabius = 0, cornelius = 0;
    for (const CampaignPersonView& p : rome().people) {
        if (p.office == "ruler" || p.minor) continue;
        if (p.house == 0 && fabius == 0) fabius = p.id;
        if (p.house == 1 && cornelius == 0) cornelius = p.id;
    }
    SIM_CHECK(fabius != 0 && cornelius != 0);
    std::vector<std::uint32_t> legions;
    for (const CampaignArmyView& a : v.armies) if (a.country == kRome && a.alive) legions.push_back(a.id);
    for (const CampaignPersonView& p : rome().people) if (p.office == "general") SIM_CHECK(c.appoint(p.id, "none", 0).ok());
    SIM_CHECK(c.appoint(cornelius, "general", legions[0]).ok());
    SIM_CHECK_EQ(rome().houses[0].claim, -1);
    SIM_CHECK_EQ(part(rome().houses[0], "claim"), -7);
    SIM_CHECK(c.appoint(fabius, "general", legions[1]).ok());
    SIM_CHECK_EQ(rome().houses[0].claim, 1);
    SIM_CHECK_EQ(part(rome().houses[0], "claim"), 7);
    // A privilege for one house is an insult to its rival.
    const std::vector<CampaignHouseView> was = rome().houses;
    SIM_CHECK(c.set_privilege(0, "land_grants", true).ok());
    const std::vector<CampaignHouseView> now = rome().houses;
    SIM_CHECK_EQ(now[1].favour, std::max(0, was[1].favour - 8));    // Cornelii, the rivals
    SIM_CHECK_EQ(now[3].favour, std::min(100, was[3].favour + 3));  // Valerii, the friends
    SIM_CHECK_EQ(now[2].favour, std::max(0, was[2].favour - 3));
    // The home of a house is a city of the country, and every great house dreams of something.
    for (const CampaignHouseView& h : now) {
        SIM_CHECK(h.seat != 0 && v.provinces[h.seat - 1].owner == kRome);
        SIM_CHECK(h.dream_goal > 0 && h.dream < h.dream_goal && !h.fulfilled);
    }
}

SIM_TEST(a_dream_come_true_is_remembered_and_saved) {
    // Fabii dream of Clusium and Volaterrae; here they ask for Rome itself, so the first season fulfils it.
    std::string text = rich_slice();
    const std::size_t dream = text.find("\"clusium\"", text.find("\"key\": \"fabii\""));
    text.replace(dream, 9, "\"roma\"");
    const std::size_t second = text.find("\"volaterrae\"", dream);
    text.replace(second, 12, "\"ostia\"");
    auto created = Campaign::create(text, 42);
    SIM_CHECK(created.ok());
    if (!created.ok()) return;
    Campaign c = std::move(created.value());
    const CampaignHouseView was = c.view().countries[0].houses[0];
    SIM_CHECK(!was.fulfilled && was.dream == 2);
    SIM_CHECK(next_season(c));
    const CampaignHouseView now = c.view().countries[0].houses[0];
    SIM_CHECK(now.fulfilled && now.favour > was.favour + 15);
    SIM_CHECK(logged(c.view(), "dream:rome:0"));
    auto back = Campaign::decode_state(text, 42, {}, c.encode_state());
    SIM_CHECK(back.ok());
    if (!back.ok()) return;
    SIM_CHECK(back.value().view().countries[0].houses[0].fulfilled);
    SIM_CHECK_EQ(back.value().view().checksum, c.view().checksum);
    // A save made before the houses had dreams still opens.
    SIM_CHECK(Campaign::decode_state(text, 42, {}, downgrade_state_v18_to_v17(c.encode_state(), c.view())).ok());
}

SIM_TEST(errors_in_peoples_and_houses_are_reported) {
    const std::string good = read_text(IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json");
    auto broken = [&](const std::string& after, const std::string& was, const std::string& now) {
        std::string text = good;
        const std::size_t at = text.find(was, text.find(after));
        SIM_CHECK(at != std::string::npos);
        text.replace(at, was.size(), now);
        const auto c = Campaign::create(text, 1);
        return c.ok() ? std::string("ok") : c.error().key;
    };
    SIM_CHECK_EQ(broken("\"key\": \"fabii\"", "\"seat\": \"veii\"", "\"seat\": \"troy\""), std::string("unknown_province"));
    SIM_CHECK_EQ(broken("\"key\": \"fabii\"", "\"rival\": \"cornelii\"", "\"rival\": \"julii\""), std::string("unknown_house"));
    SIM_CHECK_EQ(broken("\"key\": \"fabii\"", "\"office\": \"general\"", "\"office\": \"ruler\""), std::string("unknown_office"));
    SIM_CHECK_EQ(broken("\"key\": \"fabii\"", "\"trait\": \"prudent\"", "\"trait\": \"sleepy\""), std::string("unknown_trait"));
    SIM_CHECK_EQ(broken("\"key\": \"fabii\"", "\"foot_xp\"", "\"foot_joy\""), std::string("unknown_effect"));
    SIM_CHECK_EQ(broken("\"peoples\": [", "66", "60"), std::string("out_of_range"));
    SIM_CHECK_EQ(broken("\"key\": \"stables\"", "\"arm\": \"horse\"", "\"arm\": \"camel\""), std::string("unknown_arm"));
    SIM_CHECK_EQ(broken("\"key\": \"stables\"", "pastures|elite_horse", "pastures|elite"), std::string("unknown_reform"));
}
