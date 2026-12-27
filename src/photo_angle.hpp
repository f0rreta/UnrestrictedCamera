#pragma once
// Turns the photo mode camera around the character when the game refuses to.
//
// The game's camera stays in charge: each frame its own result is kept, and only the turn
// the game refused is added on top. The game never sees the added turn, because its own
// frame is put back before it updates the camera again. No game calls, so it can be tested alone.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace photo {

struct Vec3 { float x = 0, y = 0, z = 0; };

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 turn(Vec3 v, Vec3 axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1 - c));
}
inline float wrap(float a) { return std::remainder(a, 6.28318531f); }

// Right, front, up and position, 16 bytes each. X and Y of the position are split into
// 32 m tiles, whose numbers are two int16 in the fourth float.
struct Frame { float right[4], front[4], up[4], pos[4]; };
static_assert(sizeof(Frame) == 64);

inline Vec3 get(const float* v) { return {v[0], v[1], v[2]}; }
inline void set(float* v, Vec3 a) { v[0] = a.x; v[1] = a.y; v[2] = a.z; }

inline Vec3 world(const float* p) {
    int16_t tile[2];
    std::memcpy(tile, p + 3, sizeof(tile));
    return {p[0] + 32.0f * tile[0], p[1] + 32.0f * tile[1], p[2]};
}

inline void set_world(float* p, Vec3 w) {
    const int16_t tile[2] = {static_cast<int16_t>(w.x / 32.0f), static_cast<int16_t>(w.y / 32.0f)};
    set(p, {w.x - 32.0f * tile[0], w.y - 32.0f * tile[1], w.z});
    std::memcpy(p + 3, tile, sizeof(tile));
}

constexpr float kTurnSpeed = 1.6f;      // radians per second at full stick
constexpr float kWindow = 0.12f;        // how often to check whether the game obeyed the stick
constexpr float kFirmStick = 0.3f;
constexpr float kMaxPitch = 1.4f;
constexpr float kMinDistance = 0.35f;
constexpr float kReach = 30.0f;         // farther than this from the character, leave the camera alone
constexpr float kEaseOut = 6.0f;

struct Axis {
    float added = 0;                    // the turn added so far
    float last = 0, wanted = 0, moved = 0, time = 0;
    bool refused = false;

    // Compares what the stick asked for with what the picture did, over a short window: a camera
    // that bumps into something can move and jump back every frame.
    void update(float stick, float angle, float dt, bool may_help) {
        const float step = wrap(angle - last);
        last = angle;
        if (stick == 0.0f || (wanted != 0.0f && (stick > 0) != (wanted > 0))) {
            wanted = moved = time = 0;
            refused = false;
            if (stick == 0.0f) return;
        }
        const float want = stick * kTurnSpeed * dt;
        wanted += want;
        moved += step;
        time += dt;
        if (time >= kWindow) {
            const float done = moved * (wanted > 0 ? 1.0f : -1.0f);
            const bool held = done < 0.1f * std::fabs(wanted);
            refused = held && (refused || std::fabs(stick) >= kFirmStick);
            wanted = moved = time = 0;
        }
        if (refused && may_help) added = wrap(added + want);
    }
};

struct Turner {
    Axis yaw, pitch;
    bool started = false;
    bool engaged = false;               // the game refused to turn at least once
    float shown_distance = 0;

    void reset() { *this = Turner{}; }

    // look_x: right is positive, look_y: up is positive. game: the frame as the game made it.
    void update(float look_x, float look_y, const Frame& game, float dt) {
        const float h = std::atan2(-game.front[0], game.front[1]);
        const float v = std::asin(std::clamp(game.front[2], -1.0f, 1.0f));
        if (!std::isfinite(h) || !std::isfinite(v)) return;
        if (!started) {
            started = true;
            yaw.last = h;
            pitch.last = v;
        }
        yaw.update(-look_x, h, dt, true);
        if (yaw.added != 0) engaged = true;
        // Up and down can also stop at the game's normal range, so only help once turning was refused.
        pitch.update(look_y, v, dt, engaged);
    }

    bool active() const { return yaw.added != 0 || pitch.added != 0; }

    // Adds the turn to a frame, around the character. free(direction, distance) gives how far the
    // camera can be from the character in that direction.
    template <class Free>
    bool apply(Frame& f, Vec3 pivot, float dt, Free free) {
        const Vec3 front = get(f.front), away = world(f.pos) - pivot;
        const float now = std::asin(std::clamp(front.z, -1.0f, 1.0f));
        const float distance = std::sqrt(dot(away, away));
        if (!std::isfinite(now) || !(distance > 0.01f && distance < kReach)) return false;
        pitch.added = std::clamp(now + pitch.added, std::min(now, -kMaxPitch), std::max(now, kMaxPitch)) - now;

        const float flat = std::sqrt(front.x * front.x + front.y * front.y);
        const Vec3 side = flat > 1e-4f ? Vec3{front.y / flat, -front.x / flat, 0} : Vec3{1, 0, 0};
        const auto both = [&](Vec3 v) { return turn(turn(v, side, pitch.added), {0, 0, 1}, yaw.added); };

        const Vec3 direction = both(away * (1.0f / distance));
        const float allowed = std::clamp(free(direction, distance), std::min(kMinDistance, distance), distance);
        // Come closer at once when there is a wall, move back out gently.
        shown_distance = shown_distance <= 0 || allowed <= shown_distance
                             ? allowed
                             : shown_distance + (allowed - shown_distance) * (1.0f - std::exp(-kEaseOut * dt));

        set(f.right, both(get(f.right)));
        set(f.front, both(front));
        set(f.up, both(get(f.up)));
        set_world(f.pos, pivot + direction * shown_distance);
        return true;
    }
};

} // namespace photo
