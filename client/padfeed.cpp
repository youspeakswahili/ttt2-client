// TTT2 Client - the pad feed: every controller read here, with the player's maps, handed to the game.
//
// The client reads each controller with its own SDL - the same one its CONTROLS page shows, so a device has one GUID
// and one set of button numbers everywhere and a map made on that page is exactly what plays. A thread here polls the
// devices about 1000 times a second, turns each into an Xbox 360 controller state (the player's map; without one,
// SDL's gamepad layout; a device SDL does not know: the generic stick layout) and writes it to shared memory
// (input_config.h PadFeed). The game's own code takes it from there at each controller read. Nothing is put in the
// game's folder.
#include "padfeed.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "platform.h"
#include "../common/input_config.h"

using namespace ttt2;

namespace padfeed {
namespace {

struct Dev {
    SDL_JoystickID id = 0;
    SDL_Joystick* joy = nullptr;
    SDL_Gamepad* pad = nullptr;
    std::string guid, name;
    DeviceMap generic;
    uint16_t prevDirs = 0;
    int lastH = O_RIGHT, lastV = O_UP;
};

std::atomic<bool> g_run{ false };
std::thread g_thread;
PadFeed* g_feed = nullptr;

bool SourceOn(SDL_Joystick* j, const Source& s, int deadzone)
{
    const int threshold = 32767 * (deadzone < 10 ? 10 : deadzone) / 100;
    switch (s.kind) {
    case S_BUTTON: return SDL_GetJoystickButton(j, s.index);
    case S_HAT: return (SDL_GetJoystickHat(j, s.index) & s.hatDir) != 0;
    case S_AXIS_POS: return SDL_GetJoystickAxis(j, s.index) > threshold;
    case S_AXIS_NEG: return SDL_GetJoystickAxis(j, s.index) < -threshold;
    default: return false;
    }
}
int16_t Dead(Sint16 v, int deadzone)
{
    const int dz = 32767 * deadzone / 100 / 2;
    return (v > -dz && v < dz) ? 0 : int16_t(v);
}
int16_t Up(Sint16 v) { return int16_t(v <= -32767 ? 32767 : -v); }   // SDL: down +, XInput: up +

// one device's state, as the game's Xbox 360 controller
PadFeed::Pad Read(Dev& d, const InputConfig& cfg)
{
    PadFeed::Pad g{};
    uint16_t b = 0;
    auto fromMap = [&](const DeviceMap& m) {
        for (int o = 0; o < O_COUNT; ++o) {
            bool on = false;
            for (const Source& src : m.out[o]) on = on || SourceOn(d.joy, src, cfg.deadzone);
            if (!on) continue;
            if (o == O_LT) g.lt = 255;
            else if (o == O_RT) g.rt = 255;
            else b |= OutBit(o);
        }
    };
    const DeviceMap* map = cfg.Find(d.guid);
    if (map) {
        fromMap(*map);
    } else if (d.pad) {
        static const struct { SDL_GamepadButton sdl; int out; } k[] = {
            { SDL_GAMEPAD_BUTTON_DPAD_UP, O_UP }, { SDL_GAMEPAD_BUTTON_DPAD_DOWN, O_DOWN }, { SDL_GAMEPAD_BUTTON_DPAD_LEFT, O_LEFT },
            { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, O_RIGHT }, { SDL_GAMEPAD_BUTTON_START, O_START }, { SDL_GAMEPAD_BUTTON_BACK, O_BACK },
            { SDL_GAMEPAD_BUTTON_LEFT_STICK, O_LS }, { SDL_GAMEPAD_BUTTON_RIGHT_STICK, O_RS }, { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, O_LB },
            { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, O_RB }, { SDL_GAMEPAD_BUTTON_SOUTH, O_A }, { SDL_GAMEPAD_BUTTON_EAST, O_B },
            { SDL_GAMEPAD_BUTTON_WEST, O_X }, { SDL_GAMEPAD_BUTTON_NORTH, O_Y },
        };
        for (auto& e : k)
            if (SDL_GetGamepadButton(d.pad, e.sdl)) b |= OutBit(e.out);
        g.lt = uint8_t(SDL_GetGamepadAxis(d.pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >> 7);
        g.rt = uint8_t(SDL_GetGamepadAxis(d.pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >> 7);
        const Sint16 lx = SDL_GetGamepadAxis(d.pad, SDL_GAMEPAD_AXIS_LEFTX), ly = SDL_GetGamepadAxis(d.pad, SDL_GAMEPAD_AXIS_LEFTY);
        if (cfg.stick == STICK_ANALOG) {
            g.lx = Dead(lx, cfg.deadzone);
            g.ly = Dead(Up(ly), cfg.deadzone);
        } else if (cfg.stick == STICK_DPAD) {
            const int t = 32767 * cfg.deadzone / 100;
            if (lx < -t) b |= OutBit(O_LEFT);
            if (lx > t) b |= OutBit(O_RIGHT);
            if (ly < -t) b |= OutBit(O_UP);
            if (ly > t) b |= OutBit(O_DOWN);
        }
        g.rx = Dead(SDL_GetGamepadAxis(d.pad, SDL_GAMEPAD_AXIS_RIGHTX), cfg.deadzone);
        g.ry = Dead(Up(SDL_GetGamepadAxis(d.pad, SDL_GAMEPAD_AXIS_RIGHTY)), cfg.deadzone);
    } else {
        fromMap(d.generic);
    }
    // SOCD on the digital directions ("last input wins" kept per device)
    const uint16_t dirs = b & 0x000F, fresh = dirs & ~d.prevDirs;
    if (fresh & OutBit(O_LEFT)) d.lastH = O_LEFT;
    if (fresh & OutBit(O_RIGHT)) d.lastH = O_RIGHT;
    if (fresh & OutBit(O_UP)) d.lastV = O_UP;
    if (fresh & OutBit(O_DOWN)) d.lastV = O_DOWN;
    d.prevDirs = dirs;
    g.buttons = CleanSocd(b, cfg.socdLR, cfg.socdUD, d.lastH, d.lastV);
    return g;
}

void Open(std::vector<Dev>& devs, SDL_JoystickID id)
{
    for (auto& d : devs) if (d.id == id) return;
    Dev d;
    d.id = id;
    if (SDL_IsGamepad(id)) { d.pad = SDL_OpenGamepad(id); d.joy = d.pad ? SDL_GetGamepadJoystick(d.pad) : nullptr; }
    if (!d.joy) d.joy = SDL_OpenJoystick(id);
    if (!d.joy) { if (d.pad) SDL_CloseGamepad(d.pad); return; }
    char g[64] = {};
    SDL_GUIDToString(SDL_GetJoystickGUID(d.joy), g, sizeof g);
    d.guid = g;
    const char* n = SDL_GetJoystickName(d.joy);
    d.name = n ? n : "Controller";
    d.generic = GenericMap(SDL_GetNumJoystickButtons(d.joy), SDL_GetNumJoystickHats(d.joy));
    devs.push_back(d);
}

void Close(Dev& d)
{
    if (d.pad) SDL_CloseGamepad(d.pad);
    else if (d.joy) SDL_CloseJoystick(d.joy);
}

void Loop()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*HIGH_RESOLUTION*/, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    const std::string iniPath = plat::JoinPath(plat::ClientDataDir(), "input.ini");
    InputConfig cfg;
    std::filesystem::file_time_type cfgTime{};
    std::vector<Dev> devs;
    uint32_t tick = 0;
    while (g_run.load()) {
        if (tick % 250 == 0) {   // ~4 times a second: the map file and the devices plugged in / pulled out
            std::error_code ec;
            const auto t = std::filesystem::last_write_time(std::filesystem::u8path(iniPath), ec);
            if (!ec && t != cfgTime) {
                cfgTime = t;
                std::string text;
                if (plat::ReadText(iniPath, text)) ParseConfig(text, cfg);
            }
            for (size_t i = 0; i < devs.size();) {
                if (!SDL_JoystickConnected(devs[i].joy)) { Close(devs[i]); devs.erase(devs.begin() + long(i)); }
                else ++i;
            }
            int n = 0;
            if (SDL_JoystickID* ids = SDL_GetJoysticks(&n)) {
                for (int i = 0; i < n; ++i) Open(devs, ids[i]);
                SDL_free(ids);
            }
        }
        ++tick;
        SDL_UpdateJoysticks();
        PadFeed::Pad pads[4] = {}, merged{};
        uint32_t conn = 0;
        for (size_t i = 0; i < devs.size(); ++i) {
            const PadFeed::Pad p = Read(devs[i], cfg);
            if (i < 4) { pads[i] = p; conn |= 1u << i; }
            merged.buttons |= p.buttons;
            merged.lt = std::max(merged.lt, p.lt);
            merged.rt = std::max(merged.rt, p.rt);
            auto big = [](int16_t a, int16_t b) { return std::abs(int(b)) > std::abs(int(a)) ? b : a; };
            merged.lx = big(merged.lx, p.lx);
            merged.ly = big(merged.ly, p.ly);
            merged.rx = big(merged.rx, p.rx);
            merged.ry = big(merged.ry, p.ry);
        }
        if (g_feed) {
            g_feed->seq = g_feed->seq + 1;   // odd: being written
            MemoryBarrier();
            for (int i = 0; i < 4; ++i) {
                g_feed->pad[i] = pads[i];
                if (tick % 250 == 1) lstrcpynA(g_feed->names[i], i < int(devs.size()) ? devs[size_t(i)].name.c_str() : "", 64);
            }
            g_feed->merged = merged;
            g_feed->connected = conn;
            MemoryBarrier();
            g_feed->seq = g_feed->seq + 1;
            g_feed->alive = GetTickCount();
        }
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -10000;   // 1 ms
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject(timer, 3);
        } else {
            Sleep(1);
        }
    }
    for (auto& d : devs) Close(d);
    if (timer) CloseHandle(timer);
}

}  // namespace

void Start()
{
    if (g_run.exchange(true)) return;
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(PadFeed), PadFeedName());
    if (m) {
        g_feed = static_cast<PadFeed*>(MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(PadFeed)));
        if (g_feed) {
            ZeroMemory(g_feed, sizeof *g_feed);
            g_feed->magic = PadFeed::kMagic;
            g_feed->version = 1;
        }
    }
    g_thread = std::thread(Loop);
}

void Stop()
{
    if (!g_run.exchange(false)) return;
    if (g_thread.joinable()) g_thread.join();
    if (g_feed) g_feed->alive = 0;
}

}  // namespace padfeed

#else
namespace padfeed {
void Start() {}
void Stop() {}
}  // namespace padfeed
#endif
