#include "session/session.hpp"

#include <set>

#include "foundation/stable_hash.hpp"
#include "scenario/battle_fixture.hpp"

namespace sim::imperium {

using foundation::Error;
using foundation::ErrorCode;
using foundation::Result;
using foundation::Status;

const char* to_string(SessionPhase phase) {
    switch (phase) {
        case SessionPhase::Planning: return "planning";
        case SessionPhase::Resolving: return "resolving";
        case SessionPhase::Deployment: return "deployment";
        case SessionPhase::Fighting: return "fighting";
        case SessionPhase::Report: return "report";
        case SessionPhase::Finished: return "finished";
    }
    return "?";
}

namespace {

std::string payload_fingerprint(const CommandEnvelope& env) {
    sim::foundation::Fnv1a64 h;
    h.update_u32(env.expected_revision);
    h.update_str(env.kind);
    h.update_u32(static_cast<std::uint32_t>(env.payload.size()));
    for (const auto& kv : env.payload) {
        h.update_str(kv.first);
        h.update_str(kv.second);
    }
    return std::to_string(h.value());
}

Error make_err(ErrorCode code, const std::string& field, const std::string& key, const std::string& detail = {}) {
    return foundation::make_error(code, field, key, detail);
}

}  // namespace

struct StoredReceipt {
    std::string fingerprint;
    Receipt receipt;
};

struct Session::Impl {
    std::string session_id;
    std::string scenario;
    std::uint64_t seed = 42;
    LoadedBattle loaded;
    std::string variant;
    SessionPhase phase = SessionPhase::Planning;
    std::uint32_t revision = 0;
    std::int32_t season = 1;
    std::unique_ptr<tactics::Battle> battle;
    std::map<std::string, StoredReceipt> receipts;

    View view() const {
        View v;
        v.session_id = session_id;
        v.scenario = scenario;
        v.phase = phase;
        v.revision = revision;
        v.season = season;
        v.variant = variant;
        v.variants = loaded.variants;
        v.variant_descriptions = loaded.descriptions;
        v.seed = seed;
        v.battle_max_ticks = loaded.spec.max_ticks;
        if (battle) {
            v.battle_tick = battle->tick();
            v.battle_finished = battle->finished();
            if (battle->finished()) {
                const tactics::BattleResult& r = battle->result();
                v.winner = r.winner;
                v.end_reason = tactics::to_string(r.reason);
                v.checksum = r.checksum;
            }
        }
        return v;
    }

    Progress progress() const {
        Progress p;
        p.phase = phase;
        p.revision = revision;
        p.battle_max_ticks = loaded.spec.max_ticks;
        if (battle) {
            p.battle_tick = battle->tick();
            p.battle_finished = battle->finished();
        }
        return p;
    }
};

Result<std::unique_ptr<Session>> Session::create(const StartSpec& spec) {
    if (spec.scenario_json.empty()) {
        return make_err(ErrorCode::InvalidArgument, "scenario_json", "missing_scenario_data", spec.scenario);
    }
    auto loaded = load_battle_fixture(spec.scenario_json, spec.seed);
    if (!loaded.ok()) return loaded.error();
    auto impl = std::make_unique<Impl>();
    impl->session_id = spec.session_id.empty() ? std::string("s1") : spec.session_id;
    impl->scenario = spec.scenario;
    impl->seed = spec.seed;
    impl->loaded = std::move(loaded.value());
    if (spec.variant.empty()) {
        impl->variant = impl->loaded.variants.front();
    } else {
        if (impl->loaded.plans_a.find(spec.variant) == impl->loaded.plans_a.end()) {
            return make_err(ErrorCode::InvalidArgument, "variant", "unknown_plan_variant", spec.variant);
        }
        impl->variant = spec.variant;
    }
    // The initial deployment is available for preview already in Planning: the battle is
    // created for the selected plan variant and rebuilt whenever set_plan changes it.
    {
        auto battle = tactics::Battle::create(impl->loaded.spec, impl->loaded.plans_a[impl->variant],
                                              impl->loaded.plans_b[impl->variant]);
        if (!battle.ok()) return battle.error();
        impl->battle = std::make_unique<tactics::Battle>(std::move(battle.value()));
    }
    return Result<std::unique_ptr<Session>>(std::unique_ptr<Session>(new Session(std::move(impl))));
}

Result<View> Session::query() const { return impl_->view(); }

Result<Progress> Session::advance(std::uint32_t work_units) {
    Impl& s = *impl_;
    if (work_units == 0) return s.progress();
    if (s.phase == SessionPhase::Resolving) {
        // Encounter is ready: the battle was created at commit_orders.
        s.phase = SessionPhase::Deployment;
        ++s.revision;
        return s.progress();
    }
    if (s.phase == SessionPhase::Fighting && s.battle) {
        std::uint32_t budget = work_units;
        while (budget > 0 && !s.battle->finished()) {
            s.battle->step();
            --budget;
        }
        if (s.battle->finished() && s.phase == SessionPhase::Fighting) {
            s.phase = SessionPhase::Report;
            ++s.revision;
        }
        return s.progress();
    }
    return s.progress();
}

Status Session::write_frame(tactics::Frame& out) const {
    if (!impl_->battle) {
        return Status::err(make_err(ErrorCode::WrongPhase, "phase", "no_battle_yet", to_string(impl_->phase)));
    }
    impl_->battle->write_frame(out);
    return Status::success();
}

Result<Receipt> Session::submit(const CommandEnvelope& env) {
    Impl& s = *impl_;
    if (!env.session_id.empty() && env.session_id != s.session_id) {
        return make_err(ErrorCode::StaleRevision, "session_id", "unknown_session", env.session_id);
    }
    if (env.request_id.empty()) {
        return make_err(ErrorCode::InvalidArgument, "request_id", "missing_request_id", "");
    }
    const std::string fingerprint = payload_fingerprint(env);
    // Idempotency: an identical repeated request returns the stored receipt without bumping the revision.
    auto it = s.receipts.find(env.request_id);
    if (it != s.receipts.end()) {
        if (it->second.fingerprint == fingerprint) {
            Receipt r = it->second.receipt;
            r.duplicate = true;
            return r;
        }
        return make_err(ErrorCode::RequestConflict, "request_id", "request_conflict",
                        "request_id " + env.request_id + " was used with a different body");
    }
    if (env.expected_revision != s.revision) {
        return make_err(ErrorCode::StaleRevision, "expected_revision", "stale_revision",
                        "expected " + std::to_string(env.expected_revision) + ", current " + std::to_string(s.revision));
    }

    auto wrong_phase = [&]() {
        return make_err(ErrorCode::WrongPhase, "kind", "wrong_phase",
                        env.kind + " is not allowed in phase " + to_string(s.phase));
    };

    if (env.kind == "set_plan") {
        if (s.phase != SessionPhase::Planning) return wrong_phase();
        auto pv = env.payload.find("variant");
        if (pv == env.payload.end()) return make_err(ErrorCode::InvalidArgument, "variant", "missing_variant", "");
        if (s.loaded.plans_a.find(pv->second) == s.loaded.plans_a.end()) {
            return make_err(ErrorCode::InvalidReference, "variant", "unknown_plan_variant", pv->second);
        }
        s.variant = pv->second;
        auto rebuilt = tactics::Battle::create(s.loaded.spec, s.loaded.plans_a[s.variant], s.loaded.plans_b[s.variant]);
        if (!rebuilt.ok()) return rebuilt.error();
        s.battle = std::make_unique<tactics::Battle>(std::move(rebuilt.value()));
    } else if (env.kind == "commit_orders") {
        if (s.phase != SessionPhase::Planning) return wrong_phase();
        // Rebuild from tick 0 of the frozen plan so the encounter starts clean.
        auto created = tactics::Battle::create(s.loaded.spec, s.loaded.plans_a[s.variant], s.loaded.plans_b[s.variant]);
        if (!created.ok()) return created.error();
        s.battle = std::make_unique<tactics::Battle>(std::move(created.value()));
        s.phase = SessionPhase::Resolving;
    } else if (env.kind == "commit_plan" || env.kind == "auto_battle") {
        if (s.phase != SessionPhase::Deployment || !s.battle) return wrong_phase();
        s.phase = SessionPhase::Fighting;
    } else if (env.kind == "accept_report") {
        if (s.phase != SessionPhase::Report || !s.battle || !s.battle->finished()) return wrong_phase();
        s.phase = SessionPhase::Finished;
    } else {
        return make_err(ErrorCode::InvalidArgument, "kind", "unknown_command", env.kind);
    }

    ++s.revision;
    Receipt receipt;
    receipt.request_id = env.request_id;
    receipt.kind = env.kind;
    receipt.revision = s.revision;
    receipt.phase = s.phase;
    receipt.duplicate = false;
    s.receipts[env.request_id] = StoredReceipt{fingerprint, receipt};
    return receipt;
}

const std::string& Session::session_id() const { return impl_->session_id; }
Session::Session(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;
Session::~Session() = default;

}  // namespace sim::imperium
