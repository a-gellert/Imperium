#include "session/session.hpp"

#include <set>

#include "foundation/stable_hash.hpp"
#include "persistence/container.hpp"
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
    std::string scenario_json;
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
    impl->scenario_json = spec.scenario_json;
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
        // The variant changes only together with its battle: a failed rebuild leaves both as they were.
        auto rebuilt = tactics::Battle::create(s.loaded.spec, s.loaded.plans_a[pv->second], s.loaded.plans_b[pv->second]);
        if (!rebuilt.ok()) return rebuilt.error();
        s.variant = pv->second;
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

Result<Forecast> Session::preview(const std::vector<CommandEnvelope>& drafts) const {
    const Impl& s = *impl_;
    Forecast f;
    f.phase = s.phase;
    f.revision = s.revision;
    f.variant = s.variant;
    for (const CommandEnvelope& env : drafts) {
        auto fail = [&](Error e) {
            f.ok = false;
            f.error = std::move(e);
            return Result<Forecast>(f);
        };
        if (!env.session_id.empty() && env.session_id != s.session_id) {
            return fail(make_err(ErrorCode::StaleRevision, "session_id", "unknown_session", env.session_id));
        }
        if (env.request_id.empty()) {
            return fail(make_err(ErrorCode::InvalidArgument, "request_id", "missing_request_id", ""));
        }
        if (env.expected_revision != f.revision) {
            return fail(make_err(ErrorCode::StaleRevision, "expected_revision", "stale_revision",
                                 "expected " + std::to_string(env.expected_revision) + ", current " +
                                     std::to_string(f.revision)));
        }
        auto wrong_phase = [&]() {
            return fail(make_err(ErrorCode::WrongPhase, "kind", "wrong_phase",
                                 env.kind + " is not allowed in phase " + to_string(f.phase)));
        };
        if (env.kind == "set_plan") {
            if (f.phase != SessionPhase::Planning) return wrong_phase();
            auto pv = env.payload.find("variant");
            if (pv == env.payload.end()) return fail(make_err(ErrorCode::InvalidArgument, "variant", "missing_variant", ""));
            if (s.loaded.plans_a.find(pv->second) == s.loaded.plans_a.end()) {
                return fail(make_err(ErrorCode::InvalidReference, "variant", "unknown_plan_variant", pv->second));
            }
            f.variant = pv->second;
        } else if (env.kind == "commit_orders") {
            if (f.phase != SessionPhase::Planning) return wrong_phase();
            f.phase = SessionPhase::Resolving;
        } else if (env.kind == "commit_plan" || env.kind == "auto_battle") {
            if (f.phase != SessionPhase::Deployment) return wrong_phase();
            f.phase = SessionPhase::Fighting;
        } else if (env.kind == "accept_report") {
            if (f.phase != SessionPhase::Report) return wrong_phase();
            f.phase = SessionPhase::Finished;
        } else {
            return fail(make_err(ErrorCode::InvalidArgument, "kind", "unknown_command", env.kind));
        }
        ++f.revision;
    }
    return Result<Forecast>(f);
}

namespace {

constexpr std::uint32_t kMetaSection = 1;
constexpr std::uint32_t kScenarioSection = 2;
constexpr std::uint32_t kReceiptsSection = 3;

void put_u8(std::vector<std::uint8_t>& out, std::uint8_t v) { out.push_back(v); }
void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_u64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_str(std::vector<std::uint8_t>& out, const std::string& s) {
    put_u32(out, static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

struct Cursor {
    const std::uint8_t* p = nullptr;
    const std::uint8_t* end = nullptr;
    bool u8(std::uint8_t& v) {
        if (end - p < 1) return false;
        v = *p++;
        return true;
    }
    bool u32(std::uint32_t& v) {
        if (end - p < 4) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
        p += 4;
        return true;
    }
    bool u64(std::uint64_t& v) {
        if (end - p < 8) return false;
        v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
        p += 8;
        return true;
    }
    bool str(std::string& v) {
        std::uint32_t n = 0;
        if (!u32(n) || static_cast<std::size_t>(end - p) < n) return false;
        v.assign(reinterpret_cast<const char*>(p), n);
        p += n;
        return true;
    }
    bool done() const { return p == end; }
};

}  // namespace

Result<std::vector<std::uint8_t>> Session::snapshot() const {
    const Impl& s = *impl_;
    persistence::SaveWriter writer;

    std::vector<std::uint8_t> meta;
    put_u32(meta, 1);  // snapshot format version
    put_u64(meta, s.seed);
    put_u32(meta, s.season);
    put_u8(meta, static_cast<std::uint8_t>(s.phase));
    put_u32(meta, s.revision);
    put_u32(meta, s.battle ? static_cast<std::uint32_t>(s.battle->tick()) : 0u);
    put_str(meta, s.variant);
    put_str(meta, s.scenario);
    writer.add_section(kMetaSection, 1, std::move(meta));

    writer.add_section(kScenarioSection, 1, std::vector<std::uint8_t>(s.scenario_json.begin(), s.scenario_json.end()));

    std::vector<std::uint8_t> receipts;
    put_u32(receipts, static_cast<std::uint32_t>(s.receipts.size()));
    for (const auto& kv : s.receipts) {
        put_str(receipts, kv.first);
        put_str(receipts, kv.second.fingerprint);
        put_str(receipts, kv.second.receipt.kind);
        put_u32(receipts, kv.second.receipt.revision);
        put_u8(receipts, static_cast<std::uint8_t>(kv.second.receipt.phase));
    }
    writer.add_section(kReceiptsSection, 1, std::move(receipts));
    return writer.finish();
}

Result<std::unique_ptr<Session>> Session::restore(const std::vector<std::uint8_t>& image,
                                                  const std::string& new_session_id) {
    auto opened = persistence::SaveReader::open(image);
    if (!opened.ok()) return opened.error();
    const persistence::SaveReader& reader = opened.value();
    const auto* meta_sec = reader.find(kMetaSection);
    const auto* scenario_sec = reader.find(kScenarioSection);
    const auto* receipts_sec = reader.find(kReceiptsSection);
    if (!meta_sec || !scenario_sec || !receipts_sec) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "missing_section", "meta/scenario/receipts required");
    }

    Cursor mc{meta_sec->data, meta_sec->data + meta_sec->size};
    std::uint32_t format = 0;
    std::uint64_t seed = 0;
    std::uint32_t season = 1, revision = 0, battle_tick = 0;
    std::uint8_t phase_raw = 0;
    std::string variant, scenario;
    if (!mc.u32(format) || format != 1 || !mc.u64(seed) || !mc.u32(season) || !mc.u8(phase_raw) ||
        !mc.u32(revision) || !mc.u32(battle_tick) || !mc.str(variant) || !mc.str(scenario) || !mc.done() ||
        phase_raw > static_cast<std::uint8_t>(SessionPhase::Finished)) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_meta", "corrupted meta section");
    }

    StartSpec spec;
    spec.session_id = new_session_id;
    spec.scenario = scenario;
    spec.scenario_json.assign(reinterpret_cast<const char*>(scenario_sec->data), scenario_sec->size);
    spec.variant = variant;
    spec.seed = seed;
    auto created = create(spec);
    if (!created.ok()) return created.error();
    Impl& s = *created.value()->impl_;

    // Deterministic fast-forward of the battle to the stored tick.
    if (s.battle) {
        while (static_cast<std::uint32_t>(s.battle->tick()) < battle_tick && !s.battle->finished()) s.battle->step();
        if (static_cast<std::uint32_t>(s.battle->tick()) != battle_tick) {
            return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_tick_mismatch",
                            "restored battle reached tick " + std::to_string(s.battle->tick()) + ", expected " +
                                std::to_string(battle_tick));
        }
    }
    const SessionPhase phase = static_cast<SessionPhase>(phase_raw);
    if ((phase == SessionPhase::Report || phase == SessionPhase::Finished) && (!s.battle || !s.battle->finished())) {
        return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_not_finished", to_string(phase));
    }
    // Before Fighting the battle has not started: a later tick means the image is inconsistent.
    if (phase < SessionPhase::Fighting && battle_tick != 0) {
        return make_err(ErrorCode::InvariantFailed, "snapshot", "battle_started_early", to_string(phase));
    }
    s.phase = phase;
    s.revision = revision;
    s.season = season;

    Cursor rc{receipts_sec->data, receipts_sec->data + receipts_sec->size};
    std::uint32_t count = 0;
    if (!rc.u32(count) || count > 100000) {
        return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "receipts section");
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        std::string id, fingerprint, kind;
        std::uint32_t rec_revision = 0;
        std::uint8_t rec_phase = 0;
        if (!rc.str(id) || !rc.str(fingerprint) || !rc.str(kind) || !rc.u32(rec_revision) || !rc.u8(rec_phase)) {
            return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "truncated receipt");
        }
        if (rec_phase > static_cast<std::uint8_t>(SessionPhase::Finished) || rec_revision > revision) {
            return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "receipt " + id);
        }
        Receipt r;
        r.request_id = id;
        r.kind = kind;
        r.revision = rec_revision;
        r.phase = static_cast<SessionPhase>(rec_phase);
        r.duplicate = false;
        s.receipts[id] = StoredReceipt{fingerprint, r};
    }
    if (!rc.done()) return make_err(ErrorCode::InvalidArgument, "snapshot", "invalid_receipts", "trailing bytes");
    return created;
}

const std::string& Session::session_id() const { return impl_->session_id; }
Session::Session(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;
Session::~Session() = default;

}  // namespace sim::imperium
