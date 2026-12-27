// UnrestrictedCamera.asi (GTA VI 1.0.2.1, VISE)
//
// 1. Shower camera: detects the shower and lifts the turning limits of the
//    game's own camera until the shower ends.
// 2. Photo mode: keeps the full camera and its settings available when the game
//    would restrict them (undressed character, scripted scene), and lets the
//    photo camera turn all the way around the character.
//
// Both features are toggles in VISE Menu > Extensions & Custom Menus.
// Hooks run on game threads: they only touch their argument's memory and atomics.

#include "menu_ext.hpp"
#include "photo_angle.hpp"

#include <vise.hpp>
#include <vise_natives.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

namespace n = vise::natives;

constexpr uint32_t kGameTimestamp = 0x6AF783D4u; // 1.0.2.1
constexpr const char* kPage = "unrestricted_camera";
constexpr const wchar_t* kSection = L"UnrestrictedCamera";

// ---- Camera limits (offsets found by PineSmith-Dev, see THIRD_PARTY_LICENSES.txt) ----
// Applies one vec4 camera setting: the scene's override if there is one, else the default.
constexpr uint64_t kApplySettingRva = 0x00300670u;
constexpr uint8_t kApplySettingStart[] = {0x8B, 0x41, 0x34, 0x85, 0xC0, 0x74, 0x28, 0x48, 0x8B, 0x51, 0x38};
constexpr uintptr_t kSettingDefault = 0x10;
constexpr uintptr_t kSettingTarget = 0x18;
constexpr uintptr_t kSettingOverrides = 0x34;
constexpr uintptr_t kHeadingSetting = 0x700;  // in the camera's orientation object
constexpr uintptr_t kHeadingLimits = 0x1C10;
constexpr uintptr_t kPitchLimits = 0x1C20;
constexpr float kFullCircle = 3.2f;           // a bit past pi

// ---- Photo mode director ----
constexpr uint64_t kPhotoStateRva = 0x03223910u;
constexpr uint8_t kPhotoStateStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,
                                        0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58};
constexpr uint64_t kActiveDirectorRva = 0x098C14E8u;
constexpr uint64_t kPhotoFlagsRva = 0x0A02CF1Cu; // 0x20 photo mode open, 0x10 fixed preview screen
constexpr uintptr_t kPhotoSource = 0x434;        // 0x02 active, 0x20 cinematic, 0x80 cutscene
constexpr uintptr_t kPhotoCaps = 0x435;          // 0x02 fixed camera, 0x04 full camera, 0x40 settings on, 0x80 restricted
constexpr uintptr_t kPhotoLocks = 0x436;         // 0x01 scene lock, 0x02 bounds lock

// ---- Photo mode camera ----
constexpr uint64_t kPhotoCameraRva = 0x03222D50u;
constexpr uint8_t kPhotoCameraStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57,
                                         0x55, 0x53, 0x48, 0x81, 0xEC, 0x30, 0x01, 0x00};
constexpr uint64_t kPhotoDirectorRva = 0x098C14C8u;
constexpr uintptr_t kDirectorCamera = 0x2D0;
constexpr uint8_t kResetCamera = 0x08;           // in kPhotoLocks
constexpr uintptr_t kFrame = 0x20;
constexpr uintptr_t kSecondFrame = 0xD0;         // the one shown when kFrameChoice has 0x02
constexpr uintptr_t kFrameChoice = 0x29C;
constexpr float kStickStart = 0.15f;
constexpr float kWallGap = 0.12f;
constexpr uint64_t kStaleMs = 250;

// ---- Shower detection ----
constexpr uint32_t kShowerOutfit = 0xA714BF1Au;  // outfit slot the game uses in safehouse showers
constexpr float kWet = 0.08f;
constexpr double kCheckSeconds = 0.1;
constexpr double kLeaveSeconds = 0.6;
constexpr double kLimitsSeconds = 0.5;

using ApplySettingFn = void(void* setting);
using PhotoStateFn = void(void* director);
using PhotoCameraFn = void(void* camera);

struct State {
    vise::Host host{nullptr};
    vise_handle_t tick{}, limits_hook{}, photo_hook{}, angle_hook{};
    bool limits_ok = false, photo_ok = false, angle_ok = false;
    const vise_menu_ext_v1* menu = nullptr;
    vise_menu_ext_handle_t submenu = 0, shower_row = 0, photo_row = 0;
    std::string shower_text, photo_text;
    std::wstring ini;
    double clock = 0.0, next_menu_check = 0.0, next_check = 0.0;
    double shower_until = -1.0, limits_until = -1.0;
    bool in_shower = false;
};

State g;

// Detours can outlive the plugin's shutdown, so what they use stays separate.
ApplySettingFn* g_apply_setting = nullptr;
PhotoStateFn* g_photo_state = nullptr;
PhotoCameraFn* g_photo_camera = nullptr;
decltype(&XInputGetState) g_read_pad = nullptr;
std::atomic<uintptr_t> g_photo_cam{0};        // the photo camera on screen, 0 when photo mode is closed
std::atomic<bool> g_photo_reset{false};
std::atomic<float> g_pivot_x{0}, g_pivot_y{0}, g_pivot_z{0}, g_look_x{0}, g_look_y{0};
std::atomic<uint64_t> g_pivot_at{0}, g_look_at{0};
std::atomic<uint32_t> g_angle_turned{0};
// The direction the camera wants, and how far the tick's ray got that way.
std::atomic<float> g_way_x{0}, g_way_y{0}, g_way_z{0}, g_way_length{0}, g_room{0};
std::atomic<uint64_t> g_way_at{0}, g_room_at{0};
std::atomic<uintptr_t> g_image{0};
std::atomic<bool> g_shower_on{true}, g_photo_on{true};
std::atomic<bool> g_free{false};              // the shower camera is unlocked right now
std::atomic<uint32_t> g_limited{0};           // times a scene's turning limit was applied
std::atomic<uintptr_t> g_orientation{0};
std::atomic<uint32_t> g_photo_unlocks{0};
std::atomic<uint32_t> g_photo_before{0};      // source, caps and locks as the game had them

template <class T>
T& at(uintptr_t address) noexcept { return *reinterpret_cast<T*>(address); }

void on_apply_setting(void* setting) {
    g_apply_setting(setting);
    const auto s = reinterpret_cast<uintptr_t>(setting);
    const auto target = at<uintptr_t>(s + kSettingTarget);
    const bool heading = target == s + (kHeadingLimits - kHeadingSetting);
    if (heading) {
        g_orientation.store(s - kHeadingSetting, std::memory_order_relaxed);
        if (at<uint32_t>(s + kSettingOverrides) != 0u) g_limited.fetch_add(1u, std::memory_order_relaxed);
    }
    if (!g_free.load(std::memory_order_relaxed)) return;
    if (heading) {
        at<float>(target) = -kFullCircle;
        at<float>(target + 4) = kFullCircle;
        return;
    }
    const auto orientation = g_orientation.load(std::memory_order_relaxed);
    if (orientation != 0u && target == orientation + kPitchLimits) {
        // The camera's own default is the free-roam up/down range.
        std::memcpy(reinterpret_cast<void*>(target), at<const void*>(s + kSettingDefault), 4 * sizeof(float));
    }
}

void on_photo_state(void* director) {
    const auto d = reinterpret_cast<uintptr_t>(director);
    // The game clears its reset request before the camera updates, so keep it for the camera.
    if (d != 0u && (at<uint8_t>(d + kPhotoLocks) & kResetCamera) != 0u) g_photo_reset.store(true, std::memory_order_relaxed);
    g_photo_state(director);
    const auto image = g_image.load(std::memory_order_relaxed);
    if (d == 0u || image == 0u) return;
    const auto flags = at<uint8_t>(image + kPhotoFlagsRva);
    if ((flags & 0x20u) == 0u) g_photo_cam.store(0u, std::memory_order_relaxed);
    if (!g_photo_on.load(std::memory_order_relaxed)) return;
    const auto source = at<uint8_t>(d + kPhotoSource);
    // Only as photo mode opens in gameplay. Once it is on screen the game keeps these bits.
    if ((flags & 0x30u) != 0x20u || (source & 0x02u) == 0u || (source & 0xA0u) != 0u ||
        at<uintptr_t>(image + kActiveDirectorRva) == d) {
        return;
    }
    const auto caps = at<uint8_t>(d + kPhotoCaps);
    const auto locks = at<uint8_t>(d + kPhotoLocks);
    const auto new_caps = static_cast<uint8_t>((caps & ~0x82u) | 0x44u);
    const auto new_locks = static_cast<uint8_t>(locks & ~0x03u);
    if (caps == new_caps && locks == new_locks) return;
    at<uint8_t>(d + kPhotoCaps) = new_caps;
    at<uint8_t>(d + kPhotoLocks) = new_locks;
    g_photo_before.store(static_cast<uint32_t>(source) << 16 | static_cast<uint32_t>(caps) << 8 | locks,
                         std::memory_order_relaxed);
    g_photo_unlocks.fetch_add(1u, std::memory_order_relaxed);
}

float stick_value(SHORT raw) {
    const float v = std::clamp(static_cast<float>(raw) / 32767.0f, -1.0f, 1.0f);
    const float size = std::fabs(v);
    return size < kStickStart ? 0.0f : std::copysign((size - kStickStart) / (1.0f - kStickStart), v);
}

// The right stick, or what the game itself reads as "look" (mouse).
void read_look(float& x, float& y) {
    x = y = 0.0f;
    for (DWORD pad = 0; g_read_pad && pad < 4u && x == 0.0f && y == 0.0f; ++pad) {
        XINPUT_STATE state{};
        if (g_read_pad(pad, &state) != ERROR_SUCCESS) continue;
        x = stick_value(state.Gamepad.sThumbRX);
        y = stick_value(state.Gamepad.sThumbRY);
    }
    if (x == 0.0f && y == 0.0f && GetTickCount64() - g_look_at.load(std::memory_order_relaxed) < kStaleMs) {
        x = g_look_x.load(std::memory_order_relaxed);
        y = g_look_y.load(std::memory_order_relaxed);
    }
}

// Only used by the photo camera's own update, on one game thread.
struct PhotoSession {
    uintptr_t camera = 0;
    photo::Turner turner{};
    photo::Frame game{}, shown{};
    uintptr_t changed = 0;   // the frame that holds our version, 0 if none
    LONGLONG last = 0;
} g_session;

void on_photo_camera(void* camera) {
    const auto c = reinterpret_cast<uintptr_t>(camera);
    auto& p = g_session;
    const auto image = g_image.load(std::memory_order_relaxed);
    const auto director = image ? at<uintptr_t>(image + kPhotoDirectorRva) : 0u;
    const bool ours = c != 0u && director != 0u && at<uintptr_t>(director + kDirectorCamera) == c &&
                      g_photo_on.load(std::memory_order_relaxed) &&
                      (at<uint8_t>(image + kPhotoFlagsRva) & 0x30u) == 0x20u &&
                      (at<uint8_t>(director + kPhotoSource) & 0xA0u) == 0u;

    // Put the game's own frame back, unless something else has changed it since.
    if (p.changed != 0u && c == p.camera && std::memcmp(reinterpret_cast<void*>(p.changed), &p.shown, sizeof(p.shown)) == 0) {
        std::memcpy(reinterpret_cast<void*>(p.changed), &p.game, sizeof(p.game));
    }
    p.changed = 0u;
    // A new photo session starts whenever photo mode was closed in between.
    if (!ours || c != p.camera || g_photo_cam.load(std::memory_order_relaxed) != c) {
        p = PhotoSession{};
        g_photo_reset.store(false, std::memory_order_relaxed);
    }
    g_photo_cam.store(ours ? c : 0u, std::memory_order_relaxed);
    g_photo_camera(camera);
    if (!ours) return;
    p.camera = c;

    LARGE_INTEGER now{}, rate{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&rate);
    const float dt = p.last == 0 ? 0.0f
                                 : std::clamp(static_cast<float>(static_cast<double>(now.QuadPart - p.last) /
                                                                 static_cast<double>(rate.QuadPart)), 0.0f, 0.1f);
    p.last = now.QuadPart;
    if (g_photo_reset.exchange(false, std::memory_order_relaxed)) p.turner.reset();

    const uintptr_t frame = c + ((at<uint8_t>(c + kFrameChoice) & 0x02u) != 0u ? kSecondFrame : kFrame);
    std::memcpy(&p.game, reinterpret_cast<void*>(frame), sizeof(p.game));
    float x = 0.0f, y = 0.0f;
    read_look(x, y);
    const bool was_turned = p.turner.engaged;
    p.turner.update(x, y, p.game, dt);
    if (p.turner.engaged && !was_turned) g_angle_turned.fetch_add(1u, std::memory_order_relaxed);
    if (!p.turner.active() || g_pivot_at.load(std::memory_order_acquire) == 0u) return;

    p.shown = p.game;
    const auto room = [](photo::Vec3 way, float length) {
        g_way_x.store(way.x);
        g_way_y.store(way.y);
        g_way_z.store(way.z);
        g_way_length.store(length);
        const auto time = GetTickCount64();
        g_way_at.store(time);
        return time - g_room_at.load() < kStaleMs ? g_room.load() : length;
    };
    if (!p.turner.apply(p.shown, {g_pivot_x.load(), g_pivot_y.load(), g_pivot_z.load()}, dt, room)) return;
    std::memcpy(reinterpret_cast<void*>(frame), &p.shown, sizeof(p.shown));
    p.changed = frame;
}

void log(const char* text) { g.host.log(VISE_LOG_INFO, std::string("UnrestrictedCamera: ") + text); }

// The game's copy first: with VISE's keyboard and mouse plugin it includes the virtual pad.
decltype(&XInputGetState) find_pad_reader() {
    HMODULE module = GetModuleHandleW(L"xinput1_4.dll");
    if (!module) module = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return module ? reinterpret_cast<decltype(&XInputGetState)>(
                        reinterpret_cast<void*>(GetProcAddress(module, "XInputGetState")))
                  : nullptr;
}

// ---- Settings ----

std::wstring ini_path() {
    HMODULE self = nullptr;
    wchar_t path[MAX_PATH]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&g), &self)) {
        return {};
    }
    const DWORD length = GetModuleFileNameW(self, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    std::wstring folder(path, length);
    return folder.substr(0, folder.find_last_of(L"\\/") + 1) + L"UnrestrictedCamera.ini";
}

bool load_setting(const wchar_t* key) {
    return g.ini.empty() || GetPrivateProfileIntW(kSection, key, 1, g.ini.c_str()) != 0;
}

void save_setting(const wchar_t* key, bool on) {
    if (!g.ini.empty()) (void)WritePrivateProfileStringW(kSection, key, on ? L"1" : L"0", g.ini.c_str());
}

// ---- VISE Menu (callbacks run on the overlay thread) ----

void VISE_CALL on_shower_toggle(void*, int32_t on) {
    g_shower_on.store(on != 0);
    save_setting(L"ShowerCamera", on != 0);
}

void VISE_CALL on_photo_toggle(void*, int32_t on) {
    g_photo_on.store(on != 0);
    save_setting(L"PhotoModeSettings", on != 0);
}

const vise_menu_ext_v1* find_menu() noexcept {
    const HMODULE module = GetModuleHandleW(L"vise-menu.asi");
    if (!module) return nullptr;
    const auto get = reinterpret_cast<vise_menu_get_ext_v1_fn>(
        reinterpret_cast<void*>(GetProcAddress(module, "vise_menu_get_ext_v1")));
    const vise_menu_ext_v1* ext = get ? get() : nullptr;
    return menu_ext_usable(ext) ? ext : nullptr;
}

void forget_menu() {
    g.menu = nullptr;
    g.submenu = g.shower_row = g.photo_row = 0;
    g.shower_text.clear();
    g.photo_text.clear();
}

// VISE Menu can load after this plugin, or be reloaded.
void keep_menu() {
    if (g.clock < g.next_menu_check) return;
    g.next_menu_check = g.clock + 1.0;
    const vise_menu_ext_v1* ext = find_menu();
    if (g.menu && ext != g.menu) forget_menu();
    if (g.menu || !ext) return;

    vise_menu_ext_handle_t page = 0, row = 0;
    if (ext->register_submenu(kPage, "UnrestrictedCamera", "Free camera in the shower and full photo mode settings.",
                              &page) != VISE_OK) {
        return;
    }
    if (ext->register_toggle(kPage, "Shower Camera", "Turn the camera all the way around while showering. Starts and stops by itself.",
                             g_shower_on.load() ? 1 : 0, &on_shower_toggle, nullptr, &row) != VISE_OK ||
        ext->register_toggle(kPage, "Photo Mode Settings", "Keep all photo mode settings and turn the camera freely when the character is undressed.",
                             g_photo_on.load() ? 1 : 0, &on_photo_toggle, nullptr, &row) != VISE_OK) {
        (void)ext->unregister_submenu(page);
        return;
    }
    if (menu_ext_has_info(ext)) {
        (void)ext->register_info(kPage, "Shower", "...", &g.shower_row);
        (void)ext->register_info(kPage, "Photo Mode", "...", &g.photo_row);
    }
    g.menu = ext;
    g.submenu = page;
    log("added to VISE Menu > Extensions & Custom Menus");
}

void show(vise_menu_ext_handle_t row, std::string& shown, const char* text) {
    if (!g.menu || row == 0 || shown == text) return;
    if (g.menu->set_info_text(row, text) == VISE_OK) shown = text;
}

void show_status() {
    show(g.shower_row, g.shower_text,
         !g.limits_ok              ? "Not available, see vise.log"
         : !g_shower_on.load()     ? "Off"
         : g.in_shower             ? "Shower detected, camera unlocked"
                                   : "Waiting for a shower");
    show(g.photo_row, g.photo_text,
         !g.photo_ok                    ? "Not available, see vise.log"
         : !g_photo_on.load()           ? "Off"
         : g_photo_unlocks.load() != 0u ? "Settings were unlocked this session"
                                        : "Ready");
}

// ---- Game (script tick only) ----

template <class T, class Read, class... Push>
bool native(uint64_t hash, T& out, Read read, Push... push) noexcept {
    vise::NativeCall call{};
    if (!(push(call) && ...) || g.host.invoke_native(hash, call) != VISE_OK || call.ctx.return_count < 1u) return false;
    out = read(call);
    return true;
}

constexpr auto as_bool = [](const vise::NativeCall& c) { return c.return_bool(); };
constexpr auto as_i32 = [](const vise::NativeCall& c) { return c.return_i32(); };
constexpr auto as_u32 = [](const vise::NativeCall& c) { return c.return_u32(); };
constexpr auto as_f32 = [](const vise::NativeCall& c) { return c.return_f32(); };
constexpr auto as_handle = [](const vise::NativeCall& c) { return c.return_handle(); };
constexpr auto flag(bool v) { return [v](vise::NativeCall& c) { return c.push_bool(v); }; }
constexpr auto number(int32_t v) { return [v](vise::NativeCall& c) { return c.push_i32(v); }; }
constexpr auto hash32(uint32_t v) { return [v](vise::NativeCall& c) { return c.push_u32(v); }; }
constexpr auto entity(vise::NativeHandle v) { return [v](vise::NativeCall& c) { return c.push_handle(v); }; }

// How the shower was recognised, or nullptr.
const char* shower_evidence(bool limited) noexcept {
    bool cutscene = true;
    if (!native(n::ANIMSCENE::_IS_CUTSCENE_PLAYING, cutscene, as_bool) || cutscene) return nullptr;

    uint32_t who = 0, outfit = 0;
    if (native(n::PLAYER::_GET_PLAYER_CHARACTER_HASH, who, as_u32, number(0)) && who != 0u &&
        native(n::PERSCHAR::_GET_ACTIVE_PERSCHAR_OUTFIT_HASH, outfit, as_u32, hash32(who), flag(false)) &&
        outfit == kShowerOutfit) {
        return "outfit";
    }

    // Showers that keep another outfit: the scene limits the camera while the character is wet indoors.
    if (!limited) return nullptr;
    vise::NativeHandle ped{};
    bool vehicle = true;
    int32_t interior = 0;
    float wetness = 0.0f;
    if (native(n::PLAYER::PLAYER_PED_ID, ped, as_handle) && ped.valid() &&
        native(n::PED::IS_PED_IN_ANY_VEHICLE, vehicle, as_bool, entity(ped), flag(true), flag(false), flag(false)) && !vehicle &&
        native(n::INTERIOR::GET_INTERIOR_FROM_ENTITY, interior, as_i32, entity(ped)) && interior != 0 &&
        native(n::PED::_GET_PED_WETNESS_AMOUNT, wetness, as_f32, entity(ped)) && wetness >= kWet) {
        return "wet indoors";
    }
    return nullptr;
}

void update_shower() {
    if (g_limited.exchange(0u, std::memory_order_relaxed) != 0u) g.limits_until = g.clock + kLimitsSeconds;
    if (!g_shower_on.load() || !g.limits_ok || !g.host.has_natives()) {
        g.in_shower = false;
        g.shower_until = -1.0;
        g_free.store(false);
        return;
    }
    if (g.clock < g.next_check) return;
    g.next_check = g.clock + kCheckSeconds;

    const bool limited = g.clock < g.limits_until;
    const char* evidence = shower_evidence(limited);
    if (evidence) g.shower_until = g.clock + kLeaveSeconds;
    const bool now = g.clock < g.shower_until;
    if (now == g.in_shower) return;
    g.in_shower = now;
    g_free.store(now);
    if (now) {
        char line[128]{};
        std::snprintf(line, sizeof(line), "shower started (%s, game camera limits %s), camera unlocked",
                      evidence ? evidence : "?", limited ? "on" : "not seen yet");
        log(line);
    } else {
        log("shower ended, camera back to normal");
    }
}

constexpr uint32_t joaat32(const char* text) {
    uint32_t h = 0;
    for (; *text; ++text) {
        h += static_cast<uint8_t>(*text >= 'A' && *text <= 'Z' ? *text + 32 : *text);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

// How far the camera can be from the character before it meets a wall.
void measure_room(vise::NativeHandle ped) {
    if (GetTickCount64() - g_way_at.load() > kStaleMs) return;
    const vise::Vec3 from{g_pivot_x.load(), g_pivot_y.load(), g_pivot_z.load()};
    const float length = g_way_length.load() + kWallGap;
    const vise::Vec3 to{from.x + g_way_x.load() * length, from.y + g_way_y.load() * length, from.z + g_way_z.load() * length};
    int32_t test = 0;
    const auto point = [](vise::Vec3 v) { return [v](vise::NativeCall& c) { return c.push_vec3(v); }; };
    // 17: walls and objects. 4: ignore what has no collision.
    if (!native(n::SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE, test, as_i32, point(from), point(to),
                number(17), entity(ped), number(4)) || test == 0) {
        return;
    }
    alignas(16) int32_t hit[4]{};
    alignas(16) float where[4]{}, normal[4]{};
    alignas(16) uint64_t what[2]{};
    const auto out = [](void* p) { return [p](vise::NativeCall& c) { return c.push_u64(reinterpret_cast<uintptr_t>(p)); }; };
    uint32_t status = 0;
    if (!native(n::SHAPETEST::GET_SHAPE_TEST_RESULT, status, as_u32, number(test), out(hit), out(where), out(normal),
                out(what), flag(false)) || status != 2u) {
        return;
    }
    float room = length;
    if (hit[0] != 0) {
        const float x = where[0] - from.x, y = where[1] - from.y, z = where[2] - from.z;
        const float d = std::sqrt(x * x + y * y + z * z);
        if (std::isfinite(d)) room = std::min(room, d);
    }
    g_room.store(room - kWallGap);
    g_room_at.store(GetTickCount64());
}

// The photo camera turns around the character, and cannot ask the game where they are.
void share_with_photo_camera() {
    if (!g_photo_on.load() || !g.host.has_natives()) return;
    vise::NativeHandle ped{};
    vise::Vec3 at_ped{};
    if (native(n::PLAYER::PLAYER_PED_ID, ped, as_handle) && ped.valid() &&
        native(n::ENTITY::GET_ENTITY_COORDS, at_ped, [](const vise::NativeCall& c) { return c.return_vec3(); }, entity(ped), flag(true))) {
        g_pivot_x.store(at_ped.x);
        g_pivot_y.store(at_ped.y);
        g_pivot_z.store(at_ped.z + 0.2f);
        g_pivot_at.store(1u, std::memory_order_release);
    }
    if (g_photo_cam.load() == 0u) return;
    if (ped.valid()) measure_room(ped);
    float x = 0.0f, y = 0.0f;
    if (native(n::PAD::GET_CONTROL_NORMAL, x, as_f32, number(0), hash32(joaat32("INPUT_LOOK_LR"))) &&
        native(n::PAD::GET_CONTROL_NORMAL, y, as_f32, number(0), hash32(joaat32("INPUT_LOOK_UD"))) &&
        std::isfinite(x) && std::isfinite(y)) {
        g_look_x.store(std::clamp(x * 1.4f, -1.0f, 1.0f));
        g_look_y.store(std::clamp(y * -1.4f, -1.0f, 1.0f)); // in the game, up is negative
        g_look_at.store(GetTickCount64());
    }
}

void log_photo_camera() {
    static uint32_t turned_logged = 0;
    if (const auto count = g_angle_turned.load(); count != turned_logged) {
        turned_logged = count;
        log(g_room_at.load() != 0u ? "the game held the photo camera, turning it around the character"
                                  : "the game held the photo camera, turning it without wall checks");
    }
}

void VISE_CALL on_tick(void*, double dt) {
    try {
        static uint32_t unlocks_logged = 0;
        g.clock += dt > 0.0 ? (dt < 0.25 ? dt : 0.25) : 1.0 / 60.0;
        keep_menu();
        update_shower();
        share_with_photo_camera();
        log_photo_camera();
        if (const auto count = g_photo_unlocks.load(); count != unlocks_logged) {
            unlocks_logged = count;
            char line[128]{};
            std::snprintf(line, sizeof(line), "photo mode settings unlocked (game state %06X)",
                          static_cast<unsigned>(g_photo_before.load()));
            log(line);
        }
        show_status();
    } catch (...) {
        g_free.store(false);
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    try {
        const vise::Host api(host);
        if (const auto status = api.check(); status != VISE_OK) return status;
        if (g.host) return VISE_ERR_ALREADY_REGISTERED;
        if (const auto status = vise::fill_info(info, "UnrestrictedCamera", "1.1.0", "UnrestrictedCamera"); status != VISE_OK) {
            return status;
        }
        info->abi_minor = 6; // hooks arrived in ABI 1.6

        vise_target_image_info_v1 image{};
        if (!api.has_hooks() || api.target_image(&image) != VISE_OK || image.coff_timestamp != kGameTimestamp) {
            api.log(VISE_LOG_WARN, "UnrestrictedCamera: needs GTA VI 1.0.2.1 and VISE 0.9.0 or newer");
            return VISE_ERR_NOT_SUPPORTED;
        }
        g.host = api;
        g.ini = ini_path();
        g_shower_on.store(load_setting(L"ShowerCamera"));
        g_photo_on.store(load_setting(L"PhotoModeSettings"));
        g_image.store(static_cast<uintptr_t>(image.base_address));

        if (const auto status = api.register_tick(&on_tick, nullptr, &g.tick); status != VISE_OK) {
            g = State{};
            return status;
        }
        g.limits_ok = api.register_hook(kApplySettingRva, &on_apply_setting, &g_apply_setting, &g.limits_hook,
                                        kApplySettingStart) == VISE_OK;
        g.photo_ok = api.register_hook(kPhotoStateRva, &on_photo_state, &g_photo_state, &g.photo_hook,
                                       kPhotoStateStart) == VISE_OK;
        g_read_pad = find_pad_reader();
        g.angle_ok = api.register_hook(kPhotoCameraRva, &on_photo_camera, &g_photo_camera, &g.angle_hook,
                                       kPhotoCameraStart) == VISE_OK;
        if (!g.angle_ok) api.log(VISE_LOG_WARN, "UnrestrictedCamera: could not hook the photo camera (another photo mode mod?)");
        if (!g.limits_ok) api.log(VISE_LOG_WARN, "UnrestrictedCamera: could not hook the camera limits (another camera mod?)");
        if (!g.photo_ok) api.log(VISE_LOG_WARN, "UnrestrictedCamera: could not hook photo mode (another photo mode mod?)");
        log("1.1.0 ready");
        return VISE_OK;
    } catch (...) {
        g = State{};
        return VISE_ERR_INTERNAL;
    }
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    // VISE removes the hooks; a detour still running must pass through.
    g_free.store(false);
    g_image.store(0u);
    if (!g.host || g.host.get() != host) return;
    if (g.menu && find_menu() == g.menu) (void)g.menu->unregister_submenu(g.submenu);
    if (vise_handle_valid(g.tick)) (void)g.host.unregister_tick(g.tick);
    g = State{};
}
