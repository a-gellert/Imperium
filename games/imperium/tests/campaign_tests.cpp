#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "campaign/campaign.hpp"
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
bool finish_season(Campaign& c, int* battles = nullptr) {
    int guard = 0;
    while (!c.finished() && c.stage() != SeasonStage::Planning && guard++ < 500) {
        if (c.battle_ready()) {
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
    bad_version[0] = 9;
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

SIM_TEST_MAIN("sim_campaign")
