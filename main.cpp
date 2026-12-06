// Frame Window Counter (CBF-style) for Geometry Dash 2.2074 / Geode 4.x
// ------------------------------------------------------------
// Shows a colored list of click-window buckets measured in
// 240 Hz frames. Every jump click adds +1 to the bucket that
// matches the ESTIMATED distance between the click and the most
// recent player-state change (ground / slope / ring / gravity).
//
// This is an estimate, not a full physics re-simulation.

#include <Geode/Geode.hpp>
#include <Geode/binding/GameObject.hpp>
#include <Geode/binding/GJBaseGameLayer.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <string>

using namespace geode::prelude;

namespace fwcounter {

constexpr int kJumpButton = 1;
constexpr double kFrameMs = 1000.0 / 240.0; // one 240 Hz frame = 4.1667 ms
constexpr std::size_t kBoundaryCapacity = 4096;
constexpr int kBucketCount = 9;

// Bucket upper limits in 240 Hz frames. Index 0 is the tightest window.
constexpr std::array<double, kBucketCount - 1> kLimits = {
    1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0
};

struct BucketInfo {
    const char* label;
    ccColor3B color;
};

const std::array<BucketInfo, kBucketCount> kBuckets = {{
    { "0-1 FRAMES (>240HZ FP)", { 255,  90, 155 } },
    { "1-2 FRAMES (<240HZ FP)", { 255,  90,  90 } },
    { "2-3 FRAMES (<120HZ FP)", { 255, 180,  90 } },
    { "3-4 FRAMES (<80HZ FP)",  { 255, 240, 110 } },
    { "4-5 FRAMES (<60HZ FP)",  { 124, 255, 124 } },
    { "5-6 FRAMES (<40HZ FP)",  { 110, 240, 255 } },
    { "6-8 FRAMES (<30HZ FP)",  { 110, 180, 255 } },
    { "8-10 FRAMES (<24HZ FP)", { 140, 123, 255 } },
    { "10+ FRAMES",             { 200, 200, 200 } }
}};

int bucketFor(double frames) noexcept {
    for (int i = 0; i < kBucketCount - 1; ++i) {
        if (frames < kLimits[static_cast<std::size_t>(i)]) {
            return i;
        }
    }
    return kBucketCount - 1;
}

int objectIdOf(const GameObject* object) noexcept {
    return object != nullptr ? object->m_objectID : -1;
}

struct Snapshot {
    bool ground1 = false, ground2 = false, ground3 = false, ground4 = false;
    bool onSlope = false, sliding = false, rotating = false, jumpBuffered = false;
    int groundObjectId = -1;
    int slopeObjectId = -1;
    int ringContacts = 0;
    double gravity = 1.0;
};

bool changed(const Snapshot& a, const Snapshot& b) noexcept {
    return a.ground1 != b.ground1 || a.ground2 != b.ground2 ||
           a.ground3 != b.ground3 || a.ground4 != b.ground4 ||
           a.onSlope != b.onSlope || a.sliding != b.sliding ||
           a.rotating != b.rotating || a.jumpBuffered != b.jumpBuffered ||
           a.groundObjectId != b.groundObjectId ||
           a.slopeObjectId != b.slopeObjectId ||
           a.ringContacts != b.ringContacts ||
           std::fabs(a.gravity - b.gravity) > 1e-9;
}

class Counter {
public:
    void attach(PlayLayer* layer) {
        detach();
        if (layer == nullptr) return;
        m_layer = layer;
        resetHistory();
        m_counts.fill(0);
        m_totalClicks = 0;
        createHud();
        updateHud();
    }

    void detach() {
        m_layer = nullptr;
        m_player = nullptr;
        m_title = nullptr;
        m_lines.fill(nullptr);
        resetHistory();
    }

    void afterUpdate(PlayLayer* layer, float dt) {
        if (layer == nullptr || layer != m_layer) return;

        PlayerObject* player = layer->m_player1;
        if (player != m_player) {
            m_player = player;
            resetHistory();
        }
        if (player == nullptr || player->m_isDead) {
            m_hasPrev = false;
            return;
        }

        m_timeMs += static_cast<double>(dt) * 1000.0;

        Snapshot cur = makeSnapshot(player);
        if (!m_hasPrev) {
            m_prev = cur;
            m_hasPrev = true;
            push(m_timeMs);
            return;
        }
        if (changed(m_prev, cur)) {
            push(m_timeMs);
        }
        m_prev = cur;
    }

    void onButton(PlayLayer* layer, bool down, int button, bool isPlayer1) {
        if (layer == nullptr || layer != m_layer) return;
        if (!down || !isPlayer1 || button != kJumpButton) return;
        if (layer->m_player1 == nullptr || layer->m_player1->m_isDead) return;

        ++m_totalClicks;

        double distanceMs = 1e9;
        if (m_count > 0) {
            const std::size_t last =
                (m_head + kBoundaryCapacity - 1) % kBoundaryCapacity;
            distanceMs = std::fabs(m_timeMs - m_boundaries[last]);
        }

        const int bucket = bucketFor(distanceMs / kFrameMs);
        ++m_counts[static_cast<std::size_t>(bucket)];
        m_lastBucket = bucket;
        updateHud();
    }

private:
    Snapshot makeSnapshot(const PlayerObject* p) const noexcept {
        Snapshot s;
        s.ground1 = p->m_isOnGround;
        s.ground2 = p->m_isOnGround2;
        s.ground3 = p->m_isOnGround3;
        s.ground4 = p->m_isOnGround4;
        s.onSlope = p->m_isCollidingWithSlope;
        s.sliding = p->m_isSliding;
        s.rotating = p->m_isRotating;
        s.jumpBuffered = p->m_jumpBuffered;
        s.groundObjectId = objectIdOf(p->m_lastGroundObject);
        s.slopeObjectId = objectIdOf(p->m_currentSlope);
        s.ringContacts = static_cast<int>(p->m_touchedRings.size());
        s.gravity = std::isfinite(p->m_gravity) ? p->m_gravity : 1.0;
        return s;
    }

    void resetHistory() noexcept {
        m_timeMs = 0.0;
        m_head = 0;
        m_count = 0;
        m_hasPrev = false;
        m_prev = Snapshot{};
    }

    void push(double timeMs) noexcept {
        m_boundaries[m_head] = timeMs;
        m_head = (m_head + 1) % kBoundaryCapacity;
        if (m_count < kBoundaryCapacity) ++m_count;
    }

    void createHud() {
        if (m_layer == nullptr) return;

        const auto win = CCDirector::get()->getWinSize();
        const float right = win.width - 10.f;
        float y = win.height - 8.f;
        const float scale = 0.30f;
        const float step = 14.f;

        m_title = CCLabelBMFont::create("CBF WINDOW COUNTER ~", "bigFont.fnt");
        if (m_title == nullptr) return;
        m_title->setAnchorPoint({ 1.f, 1.f });
        m_title->setScale(scale);
        m_title->setPosition({ right, y });
        m_title->setZOrder(99999);
        m_layer->addChild(m_title);
        y -= step;

        // Print the tightest window at the bottom like in the video,
        // so the loosest bucket is listed first.
        for (int i = kBucketCount - 1; i >= 0; --i) {
            auto* label = CCLabelBMFont::create("", "bigFont.fnt");
            if (label == nullptr) continue;
            label->setAnchorPoint({ 1.f, 1.f });
            label->setScale(scale);
            label->setColor(kBuckets[static_cast<std::size_t>(i)].color);
            label->setPosition({ right, y });
            label->setZOrder(99999);
            m_layer->addChild(label);
            m_lines[static_cast<std::size_t>(i)] = label;
            y -= step;
        }
    }

    void updateHud() {
        for (int i = 0; i < kBucketCount; ++i) {
            auto* label = m_lines[static_cast<std::size_t>(i)];
            if (label == nullptr) continue;

            std::string text = kBuckets[static_cast<std::size_t>(i)].label;
            text += ": ";
            text += std::to_string(m_counts[static_cast<std::size_t>(i)]);
            label->setString(text.c_str());
            label->setOpacity(i == m_lastBucket ? 255 : 190);
        }
        if (m_title != nullptr) {
            std::string t = "CBF WINDOW COUNTER ~  CLICKS: ";
            t += std::to_string(m_totalClicks);
            m_title->setString(t.c_str());
        }
    }

    PlayLayer* m_layer = nullptr;
    PlayerObject* m_player = nullptr;
    CCLabelBMFont* m_title = nullptr;
    std::array<CCLabelBMFont*, kBucketCount> m_lines{};

    double m_timeMs = 0.0;
    std::array<double, kBoundaryCapacity> m_boundaries{};
    std::size_t m_head = 0;
    std::size_t m_count = 0;

    Snapshot m_prev{};
    bool m_hasPrev = false;

    std::array<std::uint64_t, kBucketCount> m_counts{};
    std::uint64_t m_totalClicks = 0;
    int m_lastBucket = -1;
};

Counter& counter() {
    static Counter instance;
    return instance;
}

} // namespace fwcounter

class $modify(FrameWindowPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) {
            return false;
        }
        if (!useReplay) {
            fwcounter::counter().attach(this);
        }
        return true;
    }

    void update(float dt) {
        PlayLayer::update(dt);
        fwcounter::counter().afterUpdate(this, dt);
    }

    void onExit() {
        fwcounter::counter().detach();
        PlayLayer::onExit();
    }
};

class $modify(FrameWindowInputHook, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        GJBaseGameLayer::handleButton(down, button, isPlayer1);

        PlayLayer* layer = PlayLayer::get();
        if (layer == nullptr) return;

        fwcounter::counter().onButton(layer, down, button, isPlayer1);
    }
};
