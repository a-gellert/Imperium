// simulator — batch and scripted runner for Imperium campaigns (architecture §12).
//
//   simulator [--scenario italy] [--seed N] [--runs N] [--seasons N | --turns N] [--json]
//             [--scenario-file <path>] [--content <package-dir> ...]
//             [--save <snapshot-path>] [--load <snapshot-path>] [--validate]
//
// Opens the base package (plus optional extra packages, in profile order), compiles events and
// plays the scripted campaign through the same Session commands as the Defold client:
//   season 1: Rome's legio_i marches on Beneventum;
//   later seasons: the player holds, AI orders and both sides' battles use the fixed plans.
// --save writes the final snapshot and --load resumes from one; --validate only builds the
// campaign from the scenario and reports its content counts.
// Exit codes (architecture §12): 0 ok, 2 invalid input data, 4 invariant failed.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "campaign/campaign.hpp"
#include "foundation/result.hpp"
#include "scenario/game_content.hpp"
#include "session/session.hpp"

using namespace sim::foundation;
using namespace sim::imperium;

namespace {

std::string read_file(const std::string& path, bool& ok) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        ok = false;
        return {};
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    ok = true;
    return ss.str();
}

std::vector<std::uint8_t> read_binary_file(const std::string& path, bool& ok) {
    const std::string bytes = read_file(path, ok);
    if (!ok) return {};
    std::vector<std::uint8_t> out;
    out.reserve(bytes.size());
    for (char c : bytes) out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(c)));
    return out;
}

bool write_binary_file(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    if (!bytes.empty()) {
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    return static_cast<bool>(f);
}

bool parse_u64(const std::string& s, std::uint64_t& out) {
    if (s.empty()) return false;
    std::uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        const std::uint64_t d = static_cast<std::uint64_t>(c - '0');
        if (v > (UINT64_MAX - d) / 10) return false;
        v = v * 10 + d;
    }
    out = v;
    return true;
}

int exit_for_error(const Error& e) {
    switch (e.code) {
        case ErrorCode::InvariantFailed: return 4;
        case ErrorCode::ValidationFailed:
        case ErrorCode::InvalidArgument:
        case ErrorCode::InvalidReference:
        case ErrorCode::ParseError:
        case ErrorCode::NotFound:
        case ErrorCode::WrongPhase:
        case ErrorCode::StaleRevision:
        case ErrorCode::InsufficientResource:
        case ErrorCode::RequestConflict:
        case ErrorCode::ContentMismatch:
        case ErrorCode::BufferTooSmall:
        case ErrorCode::NoRetreatRoute:
        case ErrorCode::Unsupported:
        case ErrorCode::Overflow:
        case ErrorCode::IoError:
        case ErrorCode::Ok: return 2;
    }
    return 2;
}

struct Summary {
    std::map<std::string, int> events;  // journal entries of the whole game by kind
    std::uint64_t seed = 0;
    std::uint32_t seasons_played = 0;
    View view;
    std::vector<std::uint8_t> snapshot;
};

bool can_run_roman_opening(const CampaignView& c) {
    bool owns_legion = false;
    for (const CampaignArmyView& a : c.armies) {
        if (a.country != c.player_country) continue;
        if (a.has_order) return false;
        if (a.id == 1 && a.key == "legio_i") owns_legion = true;
    }
    return owns_legion;
}

class Runner {
public:
    Runner(std::string scenario, std::uint64_t seed, const std::vector<EventDef>& events)
        : scenario_(std::move(scenario)), seed_(seed), events_(events) {}

    Result<Summary> run(const std::string& scenario_json, std::uint32_t seasons, bool capture_snapshot) {
        StartSpec spec;
        spec.session_id = "sim";
        spec.scenario = scenario_;
        spec.scenario_json = scenario_json;
        spec.seed = seed_;
        auto created = Session::create_campaign(spec, events_);
        if (!created.ok()) return created.error();
        return play(*created.value(), seasons, capture_snapshot);
    }

    Result<Summary> run_loaded(const std::vector<std::uint8_t>& image, std::uint32_t seasons,
                               bool capture_snapshot) {
        auto restored = Session::restore_campaign(image, "restored", events_);
        if (!restored.ok()) return restored.error();
        return play(*restored.value(), seasons, capture_snapshot);
    }

private:
    Result<Summary> play(Session& session, std::uint32_t seasons, bool capture_snapshot) {
        auto submit = [&](const std::string& kind, std::map<std::string, std::string> payload) -> Status {
            const View cur = session.query().value();
            CommandEnvelope env;
            env.session_id = cur.session_id;
            env.expected_revision = cur.revision;
            // Derived from the revision so ids stay unique after restore (receipts are saved).
            env.request_id = "sim-" + std::to_string(cur.revision + 1);
            env.kind = kind;
            env.payload = std::move(payload);
            auto r = session.submit(env);
            if (!r.ok()) return Status::err(r.error());
            return Status::success();
        };
        std::uint32_t played = 0;
        std::map<std::string, int> totals;
        for (std::uint32_t s = 1; s <= seasons; ++s) {
            View v = session.query().value();
            if (v.phase == SessionPhase::Finished) break;
            const auto previous_log = v.campaign.log;
            // Answer a pending event with the first available choice.
            if (v.is_campaign && v.campaign.event.pending) {
                int choice = 0;
                for (std::size_t i = 0; i < v.campaign.event.choice_available.size(); ++i) {
                    if (v.campaign.event.choice_available[i]) {
                        choice = static_cast<int>(i);
                        break;
                    }
                }
                Status st = submit("choose_event", {{"choice", std::to_string(choice)}});
                if (!st.ok()) return st.error();
            }
            // Season 1 script: legio_i (army 1) marches from Capua to Beneventum (province 5).
            // On a loaded snapshot this runs only at season 1 and while no player order exists.
            if (v.is_campaign && v.campaign.season == 1 && can_run_roman_opening(v.campaign)) {
                // Italy: legio_i marches from Capua to Beneventum (province 5).
                // Italy slice: legio_i marches from Capua to Beneventum (province 16).
                const std::string target = v.scenario == "italy" ? "5" : "16";
                Status st = submit("set_order", {{"army", "1"}, {"path", target}, {"siege", "1"}, {"priority", "0"}});
                if (!st.ok()) return st.error();
            }
            Status c = submit("commit_orders", {});
            if (!c.ok()) return c.error();
            int guard = 0;
            while (guard++ < 1000) {
                v = session.query().value();
                if (v.phase == SessionPhase::Planning || v.phase == SessionPhase::Finished) break;
                if (v.phase == SessionPhase::Deployment) {
                    Status st = submit("auto_battle", {});
                    if (!st.ok()) return st.error();
                } else if (v.phase == SessionPhase::Fighting) {
                    auto p = session.advance(100000);
                    if (!p.ok()) return p.error();
                } else if (v.phase == SessionPhase::Report) {
                    Status st = submit("accept_report", {});
                    if (!st.ok()) return st.error();
                } else if (v.phase == SessionPhase::Resolving) {
                    auto p = session.advance(1);
                    if (!p.ok()) return p.error();
                } else {
                    break;
                }
            }
            {
                // The journal drops its oldest entries. Count only the appended suffix.
                // A season marker opens the next turn and is absent on the last turn.
                const std::vector<std::string>& log = v.campaign.log;
                std::size_t from = std::min(previous_log.size(), log.size());
                while (from && !std::equal(previous_log.end() - from, previous_log.end(), log.begin())) --from;
                for (std::size_t i = from; i < log.size(); ++i) ++totals[log[i].substr(0, log[i].find(':'))];
            }
            if (guard >= 1000) {
                return make_error(ErrorCode::InvariantFailed, "simulator", "season_loop_stuck", scenario_);
            }
            ++played;
        }
        Summary out;
        out.seasons_played = played;
        out.events = std::move(totals);
        out.view = session.query().value();
        out.seed = out.view.seed;
        if (capture_snapshot) {
            auto snap = session.snapshot();
            if (!snap.ok()) return snap.error();
            out.snapshot = std::move(snap.value());
        }
        return out;
    }

    std::string scenario_;
    std::uint64_t seed_;
    const std::vector<EventDef>& events_;
};

void print_text(const Summary& s) {
    const View& v = s.view;
    const CampaignView& c = v.campaign;
    std::printf("scenario=%s seed=%llu seasons_played=%u season=%u phase=%s finished=%d checksum=0x%016llx\n",
                v.scenario.c_str(), static_cast<unsigned long long>(s.seed), s.seasons_played, c.season,
                to_string(v.phase), c.finished ? 1 : 0, static_cast<unsigned long long>(c.checksum));
    for (const CampaignCountryView& co : c.countries) {
        std::printf("  country %s: gold=%.3f grain=%.3f recruits=%d influence=%d glory=%d%s%s\n", co.key.c_str(),
                    static_cast<double>(co.gold_milli) / 1000.0, static_cast<double>(co.grain_milli) / 1000.0,
                    co.recruits, co.influence, co.glory, co.crisis ? " CRISIS" : "", co.eliminated ? " ELIMINATED" : "");
    }
    for (const CampaignProvinceView& p : c.provinces) {
        std::printf("  province %s: owner=%u controller=%u pop=%d loyalty=%d resilience=%d/%d%s%s\n", p.key.c_str(),
                    p.owner, p.controller, p.population, p.loyalty, p.resilience, p.max_resilience,
                    p.occupied ? " OCCUPIED" : "", p.famine ? " FAMINE" : "");
    }
    for (const CampaignArmyView& a : c.armies) {
        int men = 0;
        for (const CampaignRegimentView& r : a.regiments) men += r.men;
        std::printf("  army %u (%s) province=%u %s%s men=%d baggage=%.3f\n", a.id, a.key.c_str(), a.province,
                    a.alive ? "alive" : "destroyed", a.supplied ? "" : " HUNGRY", men,
                    static_cast<double>(a.baggage_grain_milli) / 1000.0);
    }
    std::printf("  war active=%d score=%d truce_until=%u\n", c.war.active ? 1 : 0, c.war.score, c.war.truce_until);
    for (const auto& k : c.countries) {
        if (k.budget.research == 0) continue;  // no realm layer in this scenario
        int levels = 0, prosperity = 0, loyalty = 0, cities = 0;
        for (const auto& p : c.provinces) {
            if (p.owner != k.id) continue;
            ++cities;
            prosperity += p.prosperity;
            loyalty += p.loyalty;
            for (std::int32_t l : p.levels) levels += l;
        }
        std::string reforms;
        for (const std::string& r : k.reforms) reforms += (reforms.empty() ? "" : ",") + r;
        std::printf("  realm %s: levels=%d prosperity=%d loyalty=%d piety=%d gold=%.1f (taxes %.1f industry %.1f goods %.1f trade %.1f admin %.1f buildings %.1f army %.1f) grain=%.1f research=%lld reforms=%s\n",
                    k.key.c_str(), levels, cities ? prosperity / cities : 0, cities ? loyalty / cities : 0, k.piety, k.budget.gold / 1000.0,
                    k.budget.taxes / 1000.0, k.budget.industry / 1000.0, k.budget.goods / 1000.0, k.budget.trade / 1000.0, k.budget.administration / 1000.0,
                    k.budget.buildings / 1000.0, k.budget.army / 1000.0, k.budget.grain / 1000.0, static_cast<long long>(k.budget.research), reforms.c_str());
    }
    for (const auto& k : c.countries) {
        if (k.houses.empty()) continue;  // no politics in this scenario
        std::string houses, done;
        for (const auto& h : k.houses) houses += " " + h.key + "=" + std::to_string(h.influence) + "/" + std::to_string(h.favour);
        for (const std::string& d : k.ambitions_done) done += (done.empty() ? "" : ",") + d;
        std::printf("  politics %s: concord=%d people=%zu houses(influence/favour):%s ambitions=%s\n", k.key.c_str(), k.concord, k.people.size(),
                    houses.c_str(), done.c_str());
        std::string laws;
        for (const auto& l : k.laws) laws += " " + l.key + "=" + std::to_string(l.option);
        std::int64_t debt = 0;
        for (const auto& h : k.houses) debt += h.loan_milli;
        std::printf("  laws %s: government=%s%s debt=%.1f\n", k.key.c_str(), k.government.c_str(), laws.c_str(), debt / 1000.0);
    }
    for (const auto& k : c.countries) {
        if (k.authority_parts.empty() || k.eliminated) continue;  // no leaders in this scenario
        std::string traits, troops;
        int earned = 0;
        for (const auto& p : k.people) {
            earned += static_cast<int>(p.traits.size()) - 1;
            for (std::size_t i = 1; i < p.traits.size(); ++i) traits += (traits.empty() ? "" : ",") + p.traits[i];
        }
        std::map<std::string, int> kinds;
        for (const auto& a : c.armies) {
            for (const auto& r : a.regiments) kinds[r.unit_key] += a.alive && a.country == k.id && r.men > 0 ? 1 : 0;
        }
        for (const auto& kv : kinds) troops += kv.second > 0 ? " " + kv.first.substr(kv.first.find(':') + 1) + "=" + std::to_string(kv.second) : "";
        std::printf("  leaders %s: authority=%d leads=%d fame=%d earned=%d traits=%s\n", k.key.c_str(), k.authority, k.ruler_army != 0 ? 1 : 0, k.ruler_fame, earned, traits.c_str());
        std::printf("  troops %s:%s\n", k.key.c_str(), troops.c_str());
    }
    for (const auto& k : c.countries) {
        if (!c.diplomacy || k.eliminated) continue;
        std::printf("  diplomacy %s: overlord=%u coalition=%u tribute=%.1f fears_us=%d feared=%d\n", k.key.c_str(), k.overlord, k.coalition,
                    k.budget.tribute / 1000.0, k.fears_us, k.feared);
    }
    for (const auto& m : c.market) {
        std::printf("  market %s: price=%d%% target=%d%% leader=%u share=%d%%\n", m.goods.c_str(), m.price, m.target, m.leader, m.share);
    }
    std::printf("  events");
    for (const auto& kv : s.events) std::printf(" %s=%d", kv.first.c_str(), kv.second);
    std::printf("\n");
    for (const std::string& line : c.log) std::printf("  log %s\n", line.c_str());
    if (c.finished) {
        std::printf("  result winner_country=%u reason=%s\n", c.winner_country, c.end_reason.c_str());
    }
}

void print_json(const Summary& s) {
    const View& v = s.view;
    const CampaignView& c = v.campaign;
    std::printf("{\"scenario\":\"%s\",\"seed\":%llu,\"seasons_played\":%u,\"season\":%u,\"season_name\":\"%s\","
                "\"phase\":\"%s\",\"finished\":%s,\"winner_country\":%u,\"end_reason\":\"%s\","
                "\"checksum\":\"0x%016llx\",\"countries\":[",
                v.scenario.c_str(), static_cast<unsigned long long>(s.seed), s.seasons_played, c.season,
                c.season_name.c_str(), to_string(v.phase), c.finished ? "true" : "false", c.winner_country,
                c.end_reason.c_str(), static_cast<unsigned long long>(c.checksum));
    for (std::size_t i = 0; i < c.countries.size(); ++i) {
        const CampaignCountryView& co = c.countries[i];
        std::printf("%s{\"key\":\"%s\",\"gold_milli\":%lld,\"grain_milli\":%lld,\"recruits\":%d,\"influence\":%d,"
                    "\"glory\":%d,\"capital\":%u,\"crisis\":%s,\"eliminated\":%s}",
                    i ? "," : "", co.key.c_str(), static_cast<long long>(co.gold_milli),
                    static_cast<long long>(co.grain_milli), co.recruits, co.influence, co.glory, co.capital,
                    co.crisis ? "true" : "false", co.eliminated ? "true" : "false");
    }
    std::printf("],\"provinces\":[");
    for (std::size_t i = 0; i < c.provinces.size(); ++i) {
        const CampaignProvinceView& p = c.provinces[i];
        std::printf("%s{\"id\":%u,\"key\":\"%s\",\"owner\":%u,\"controller\":%u,\"population\":%d,\"loyalty\":%d,"
                    "\"autonomy\":%d,\"resilience\":%d,\"max_resilience\":%d,\"occupied\":%s,\"famine\":%s}",
                    i ? "," : "", p.id, p.key.c_str(), p.owner, p.controller, p.population, p.loyalty, p.autonomy,
                    p.resilience, p.max_resilience, p.occupied ? "true" : "false", p.famine ? "true" : "false");
    }
    std::printf("],\"war\":{\"active\":%s,\"score\":%d,\"truce_until\":%u}}\n", c.war.active ? "true" : "false",
                c.war.score, c.war.truce_until);
}

}  // namespace

int main(int argc, char** argv) {
    std::string scenario = "italy";
    std::string scenario_file;
    std::uint64_t seed = 42;
    std::uint64_t runs = 1;
    std::uint32_t seasons = 1;
    bool json = false;
    bool validate = false;
    std::string save_path;
    bool save_set = false;
    std::string load_path;
    bool load_set = false;
    std::vector<std::string> content_dirs;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto need = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "simulator: missing value for %s\n", name);
                return nullptr;
            }
            return argv[++i];
        };
        if (a == "--help" || a == "-h") {
            std::printf(
                "simulator [--scenario italy] [--seed N] [--runs N] [--seasons N | --turns N] [--json]\n"
                "          [--scenario-file <path>] [--content <package-dir> ...]\n"
                "          [--save <snapshot-path>] [--load <snapshot-path>] [--validate]\n"
                "Plays the scripted campaign season(s) through the same Session as the client.\n"
                "  --save <path>  write the final session snapshot (requires --runs 1)\n"
                "  --load <path>  restore a saved snapshot instead of a fresh campaign (requires --runs 1)\n"
                "  --validate     build the campaign from the scenario and print its content counts\n"
                "Commands: set_order, commit_orders, auto_battle, advance, accept_report.\n");
            return 0;
        } else if (a == "--json") {
            json = true;
        } else if (a == "--scenario") {
            const char* v = need("--scenario");
            if (!v) return 2;
            scenario = v;
        } else if (a == "--scenario-file") {
            const char* v = need("--scenario-file");
            if (!v) return 2;
            scenario_file = v;
        } else if (a == "--save") {
            const char* v = need("--save");
            if (!v) return 2;
            save_path = v;
            save_set = true;
        } else if (a == "--load") {
            const char* v = need("--load");
            if (!v) return 2;
            load_path = v;
            load_set = true;
        } else if (a == "--validate") {
            validate = true;
        } else if (a == "--seed") {
            const char* v = need("--seed");
            if (!v || !parse_u64(v, seed)) {
                std::fprintf(stderr, "simulator: invalid --seed\n");
                return 2;
            }
        } else if (a == "--runs") {
            const char* v = need("--runs");
            if (!v || !parse_u64(v, runs) || runs == 0 || runs > 100000) {
                std::fprintf(stderr, "simulator: invalid --runs\n");
                return 2;
            }
        } else if (a == "--seasons" || a == "--turns") {
            const char* v = need(a.c_str());
            std::uint64_t n = 0;
            if (!v || !parse_u64(v, n) || n == 0 || n > 1000) {
                std::fprintf(stderr, "simulator: invalid season count\n");
                return 2;
            }
            seasons = static_cast<std::uint32_t>(n);
        } else if (a == "--content") {
            const char* v = need("--content");
            if (!v) return 2;
            content_dirs.push_back(v);
        } else {
            std::fprintf(stderr, "simulator: unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    if (validate && load_set) {
        std::fprintf(stderr, "simulator: --validate cannot be combined with --load\n");
        return 2;
    }
    if (save_set && runs > 1) {
        std::fprintf(stderr, "simulator: --save requires --runs 1\n");
        return 2;
    }
    if (load_set && runs > 1) {
        std::fprintf(stderr, "simulator: --load requires --runs 1\n");
        return 2;
    }
    std::string scenario_json;
    if (!load_set) {
        if (scenario_file.empty()) {
            if (scenario == "italy") scenario_file = IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json";
            else if (scenario == "italy_slice") scenario_file = IMPERIUM_CONTENT_DIR "/scenarios/italy_slice/italy_slice.json";
            else {
                std::fprintf(stderr, "simulator: scenario '%s' is not implemented (use italy, italy_slice or --scenario-file)\n",
                             scenario.c_str());
                return 2;
            }
        }
        bool ok = false;
        scenario_json = read_file(scenario_file, ok);
        if (!ok) {
            std::fprintf(stderr, "simulator: cannot read scenario file %s\n", scenario_file.c_str());
            return 2;
        }
    }
    if (content_dirs.empty()) content_dirs.push_back(IMPERIUM_CONTENT_DIR "/base");
    auto content = load_game_content(content_dirs);
    if (!content.ok()) {
        const Error& e = content.error();
        std::fprintf(stderr, "simulator: content error %s %s (%s) %s\n", to_string(e.code), e.field.c_str(), e.key.c_str(),
                     e.detail.c_str());
        return exit_for_error(e);
    }
    const std::vector<EventDef>& events = content.value().events.events();
    if (validate) {
        auto built = Campaign::create(scenario_json, seed, events);
        if (!built.ok()) {
            const Error& e = built.error();
            std::fprintf(stderr, "simulator: campaign error %s %s (%s) %s\n", to_string(e.code), e.field.c_str(),
                         e.key.c_str(), e.detail.c_str());
            return exit_for_error(e);
        }
        const CampaignView cv = built.value().view();
        std::printf("ok scenario %s: %llu provinces, %llu countries, %llu armies\n", scenario.c_str(),
                    static_cast<unsigned long long>(cv.provinces.size()),
                    static_cast<unsigned long long>(cv.countries.size()),
                    static_cast<unsigned long long>(cv.armies.size()));
        return 0;
    }
    std::vector<std::uint8_t> load_image;
    if (load_set) {
        bool ok = false;
        load_image = read_binary_file(load_path, ok);
        if (!ok) {
            std::fprintf(stderr, "simulator: cannot read save file %s\n", load_path.c_str());
            return 2;
        }
    }
    for (std::uint64_t r = 0; r < runs; ++r) {
        Runner runner(scenario, seed + r, events);
        auto result = load_set ? runner.run_loaded(load_image, seasons, save_set)
                               : runner.run(scenario_json, seasons, save_set);
        if (!result.ok()) {
            const Error& e = result.error();
            std::fprintf(stderr, "simulator: seed %llu failed: %s %s (%s) %s\n", static_cast<unsigned long long>(seed + r),
                         to_string(e.code), e.field.c_str(), e.key.c_str(), e.detail.c_str());
            return exit_for_error(e);
        }
        if (save_set && !write_binary_file(save_path, result.value().snapshot)) {
            std::fprintf(stderr, "simulator: cannot write save file %s\n", save_path.c_str());
            return 2;
        }
        if (json) print_json(result.value());
        else print_text(result.value());
    }
    return 0;
}
