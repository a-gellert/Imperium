// simulator — batch and scripted runner for Imperium campaigns (architecture §12).
//
//   simulator [--scenario italy] [--seed N] [--runs N] [--seasons N | --turns N] [--json]
//             [--scenario-file <path>] [--content <package-dir> ...]
//
// Opens the base package (plus optional extra packages, in profile order), compiles events and
// plays the scripted campaign through the same Session commands as the Defold client:
//   season 1: Rome's legio_i marches on Beneventum;
//   later seasons: the player holds, AI orders and both sides' battles use the fixed plans.
// Exit codes (architecture §12): 0 ok, 2 invalid input data, 4 invariant failed.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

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
    std::uint64_t seed = 0;
    std::uint32_t seasons_played = 0;
    View view;
};

class Runner {
public:
    Runner(std::string scenario, std::uint64_t seed, const std::vector<EventDef>& events)
        : scenario_(std::move(scenario)), seed_(seed), events_(events) {}

    Result<Summary> run(const std::string& scenario_json, std::uint32_t seasons) {
        StartSpec spec;
        spec.session_id = "sim";
        spec.scenario = scenario_;
        spec.scenario_json = scenario_json;
        spec.seed = seed_;
        auto created = Session::create_campaign(spec, events_);
        if (!created.ok()) return created.error();
        auto session = std::move(created.value());
        std::uint64_t request_seq = 0;
        auto submit = [&](const std::string& kind, std::map<std::string, std::string> payload) -> Status {
            const View cur = session->query().value();
            CommandEnvelope env;
            env.session_id = cur.session_id;
            env.expected_revision = cur.revision;
            env.request_id = "sim-" + std::to_string(++request_seq);
            env.kind = kind;
            env.payload = std::move(payload);
            auto r = session->submit(env);
            if (!r.ok()) return Status::err(r.error());
            return Status::success();
        };
        std::uint32_t played = 0;
        for (std::uint32_t s = 1; s <= seasons; ++s) {
            View v = session->query().value();
            if (v.phase == SessionPhase::Finished) break;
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
            if (played == 0) {
                // Season 1 script: legio_i (army 1) marches from Capua to Beneventum (province 5).
                Status st = submit("set_order", {{"army", "1"}, {"path", "5"}, {"siege", "1"}, {"priority", "0"}});
                if (!st.ok()) return st.error();
            }
            Status c = submit("commit_orders", {});
            if (!c.ok()) return c.error();
            int guard = 0;
            while (guard++ < 1000) {
                v = session->query().value();
                if (v.phase == SessionPhase::Planning || v.phase == SessionPhase::Finished) break;
                if (v.phase == SessionPhase::Deployment) {
                    Status st = submit("auto_battle", {});
                    if (!st.ok()) return st.error();
                } else if (v.phase == SessionPhase::Fighting) {
                    auto p = session->advance(100000);
                    if (!p.ok()) return p.error();
                } else if (v.phase == SessionPhase::Report) {
                    Status st = submit("accept_report", {});
                    if (!st.ok()) return st.error();
                } else if (v.phase == SessionPhase::Resolving) {
                    auto p = session->advance(1);
                    if (!p.ok()) return p.error();
                } else {
                    break;
                }
            }
            if (guard >= 1000) {
                return make_error(ErrorCode::InvariantFailed, "simulator", "season_loop_stuck", scenario_);
            }
            ++played;
        }
        Summary out;
        out.seed = seed_;
        out.seasons_played = played;
        out.view = session->query().value();
        return out;
    }

private:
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
                "Plays the scripted campaign season(s) through the same Session as the client.\n"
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
    if (scenario != "italy" && scenario_file.empty()) {
        std::fprintf(stderr, "simulator: scenario '%s' is not implemented (only italy)\n", scenario.c_str());
        return 2;
    }
    if (scenario_file.empty()) scenario_file = IMPERIUM_CONTENT_DIR "/scenarios/italy/italy.json";
    bool ok = false;
    const std::string scenario_json = read_file(scenario_file, ok);
    if (!ok) {
        std::fprintf(stderr, "simulator: cannot read scenario file %s\n", scenario_file.c_str());
        return 2;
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
    for (std::uint64_t r = 0; r < runs; ++r) {
        Runner runner(scenario, seed + r, events);
        auto result = runner.run(scenario_json, seasons);
        if (!result.ok()) {
            const Error& e = result.error();
            std::fprintf(stderr, "simulator: seed %llu failed: %s %s (%s) %s\n", static_cast<unsigned long long>(seed + r),
                         to_string(e.code), e.field.c_str(), e.key.c_str(), e.detail.c_str());
            return exit_for_error(e);
        }
        if (json) print_json(result.value());
        else print_text(result.value());
    }
    return 0;
}
