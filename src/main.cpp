// GD Tracker v0.1 — logs every attempt (death or completion) to Supabase.
//
// What gets sent per attempt: player name, level, percent and x-position at
// death, practice / start-position flags, attempt length, best before the
// attempt and whether it was a new best. Attempts are queued on the device
// first, so nothing is lost when offline; the queue is retried on the next
// attempt.

#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/web.hpp>
#include <Geode/utils/async.hpp>

#include <algorithm>
#include <chrono>
#include <random>

using namespace geode::prelude;

namespace {

// Supabase project "gd-tracker". The publishable key can only INSERT into the
// attempts table (row-level security blocks reading, editing and deleting).
constexpr auto SUPABASE_URL = "https://yrgezsuuwgzvellelung.supabase.co/rest/v1/attempts";
constexpr auto SUPABASE_KEY = "sb_publishable_3J9tR4jqDWlK_SUYtlj7UA_wqhlkX8Y";

constexpr std::size_t MAX_PENDING = 500;
constexpr std::size_t MAX_BATCH = 100;

std::string g_sessionId;
bool g_flushing = false;

std::string makeSessionId() {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return fmt::format("{:x}-{:08x}", now, static_cast<uint32_t>(gen()));
}

std::string playerName() {
    auto name = Mod::get()->getSettingValue<std::string>("player-name");
    if (!name.empty()) return name.substr(0, 64);
    if (auto acc = GJAccountManager::sharedState(); acc && !acc->m_username.empty()) {
        return std::string(acc->m_username).substr(0, 64);
    }
    return "anonymous";
}

matjson::Value loadPending() {
    auto v = Mod::get()->getSavedValue<matjson::Value>("pending", matjson::Value::array());
    return v.isArray() ? v : matjson::Value::array();
}

void savePending(matjson::Value const& v) {
    Mod::get()->setSavedValue<matjson::Value>("pending", v);
}

// Everything in `v` from index `from` onwards, as a new array.
matjson::Value sliceFrom(matjson::Value const& v, std::size_t from) {
    auto out = matjson::Value::array();
    for (std::size_t i = from; i < v.size(); ++i) out.push(v[i]);
    return out;
}

void flush() {
    if (g_flushing) return;
    auto pending = loadPending();
    if (pending.size() == 0) return;

    auto count = std::min(pending.size(), MAX_BATCH);
    auto batch = matjson::Value::array();
    for (std::size_t i = 0; i < count; ++i) batch.push(pending[i]);

    g_flushing = true;
    web::WebRequest req;
    req.header("apikey", SUPABASE_KEY);
    req.header("Prefer", "return=minimal");
    req.bodyJSON(batch);

    async::spawn(req.post(SUPABASE_URL), [count](web::WebResponse res) {
        g_flushing = false;
        auto code = res.code();
        bool sent = res.ok();
        // A 4xx other than 429 means the data itself was rejected; retrying
        // would block the queue forever, so drop that batch.
        bool rejected = code >= 400 && code < 500 && code != 429;
        if (sent || rejected) {
            if (rejected) log::warn("GD Tracker: batch rejected (HTTP {}), dropping {} attempts", code, count);
            auto rest = sliceFrom(loadPending(), count);
            savePending(rest);
            if (sent && rest.size() > 0) flush();
        } else {
            log::info("GD Tracker: upload failed (HTTP {}), will retry later", code);
        }
    });
}

void enqueue(matjson::Value attempt) {
    auto pending = loadPending();
    if (pending.size() >= MAX_PENDING) {
        pending = sliceFrom(pending, pending.size() - MAX_PENDING + 1);
    }
    pending.push(std::move(attempt));
    savePending(pending);
    flush();
}

} // namespace

$on_mod(Loaded) {
    g_sessionId = makeSessionId();
}

$on_game(Loaded) {
    flush(); // send anything left over from last time
}

class $modify(TrackerPlayLayer, PlayLayer) {
    struct Fields {
        bool m_reported = false;
        float m_bestBefore = 0.f;
        float m_sessionBest = 0.f;
        int m_attemptNumber = 0;
    };

    float currentBest() {
        if (!m_level) return 0.f;
        float stored = m_isPracticeMode
            ? static_cast<float>(m_level->m_practicePercent)
            : static_cast<float>(m_level->m_normalPercent.value());
        return std::max(stored, m_fields->m_sessionBest);
    }

    void startAttempt() {
        m_fields->m_reported = false;
        m_fields->m_bestBefore = this->currentBest();
        m_fields->m_attemptNumber += 1;
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        // GD also calls resetLevel() when the level first starts, which counts
        // attempt 1; here we only prepare the state.
        m_fields->m_reported = false;
        m_fields->m_bestBefore = this->currentBest();
        return true;
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        this->startAttempt();
    }

    void report(bool completed) {
        if (m_fields->m_reported) return;
        m_fields->m_reported = true;

        if (!Mod::get()->getSettingValue<bool>("enabled")) return;
        if (m_isPracticeMode && !Mod::get()->getSettingValue<bool>("track-practice")) return;
        if (!m_level) return;

        float percent = completed ? 100.f : std::clamp(this->getCurrentPercent(), 0.f, 100.f);
        bool newBest = percent > m_fields->m_bestBefore;
        if (newBest && !(m_isTestMode || m_startPosObject)) {
            m_fields->m_sessionBest = std::max(m_fields->m_sessionBest, percent);
        }

        auto attempt = matjson::Value::object();
        attempt["player"] = playerName();
        attempt["session_id"] = g_sessionId;
        attempt["level_id"] = static_cast<int64_t>(m_level->m_levelID.value());
        attempt["level_name"] = std::string(m_level->m_levelName).substr(0, 128);
        attempt["percent"] = percent;
        attempt["x_pos"] = m_player1 ? m_player1->getPositionX() : 0.f;
        attempt["completed"] = completed;
        attempt["is_practice"] = static_cast<bool>(m_isPracticeMode);
        attempt["is_platformer"] = static_cast<bool>(m_isPlatformer);
        attempt["is_startpos"] = static_cast<bool>(m_isTestMode || m_startPosObject);
        attempt["attempt_seconds"] = static_cast<float>(std::max(0.0, m_attemptTime));
        attempt["best_before"] = std::clamp(m_fields->m_bestBefore, 0.f, 100.f);
        attempt["new_best"] = newBest;
        attempt["attempt_number"] = std::max(1, m_fields->m_attemptNumber);
        attempt["mod_version"] = Mod::get()->getVersion().toVString();
        attempt["gd_version"] = "2.2091";

        enqueue(std::move(attempt));
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // The game "kills" an invisible anti-cheat spike at level start; ignore it.
        if (object == m_anticheatSpike) {
            PlayLayer::destroyPlayer(player, object);
            return;
        }
        PlayLayer::destroyPlayer(player, object);
        if (player && player->m_isDead) this->report(false);
    }

    void levelComplete() {
        this->report(true);
        PlayLayer::levelComplete();
    }
};
