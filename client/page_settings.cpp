// TTT2 Client - SETTINGS, in four tabs: sound and voice chat (live: the running game follows them), graphics and
// gameplay (read when the game starts), and this window.
#include <cmath>
#include "app_impl.h"
#include "sfx.h"

#include <cstdio>

using namespace ui;

namespace {
constexpr float kCtl = 400;
}

void App::Impl::PageSettings()
{
    PageHeader("SETTINGS", nullptr);
    static const char* tabs[] = { "Sound & voice", "Graphics", "Gameplay", "Client" };
    settingsTab = Tabs("settingstabs", settingsTab, tabs, 4);

    // a game.ini choice as segmented buttons; values: what each button stores (nullptr: its index)
    auto seg = [&](const char* sec, const char* key, int def, const char* const* labels, int n, const int* values = nullptr) {
        const int cur = game.GetInt(sec, key, def);
        int idx = 0;
        if (values) { for (int i = 0; i < n; ++i) if (values[i] == cur) idx = i; }
        else idx = std::clamp(cur, 0, n - 1);
        ImGui::PushID(key);
        if (Segmented(key, &idx, labels, n, kCtl)) { game.SetInt(sec, key, values ? values[idx] : idx); SaveGame(); if (gameRunning) Note("Saved. It applies the next time the game starts."); }
        ImGui::PopID();
    };
    // a percentage in client.ini that the running game follows (through the live file)
    auto livePercent = [&](const char* id, const char* sec, const char* key, int max) {
        int v = client.GetInt(sec, key, 100);
        if (Percent(id, &v, max, kCtl)) { client.SetInt(sec, key, v); liveDirty = true; }
        if (ImGui::IsItemDeactivatedAfterEdit()) { SaveClient(); WriteLive(); }
    };

    if (settingsTab == 0) {
        BeginCard("sound", 0, "Sound", "Applies straight away, while the game is running too.");
        RowLabel("Game volume", "Music, voices and effects.", kCtl);
        livePercent("##vol", "sound", "volume", 100);
        Divider();
        {
            static const char* ms[] = { "Stock", "eiiii", "Custom" };
            static const char* mk[] = { "stock", "eiiii", "custom" };
            const std::string cur = client.Get("sound", "match_sound", "stock");
            int m = cur == "eiiii" ? 1 : cur == "custom" ? 2 : 0;
            RowLabel("Match found sound", "Plays in the client when a match is found, at full volume (the game can be in front).", kCtl);
            if (Segmented("matchsnd", &m, ms, 3, kCtl)) {
                client.Set("sound", "match_sound", mk[m]);
                SaveClient();
                if (m == 2 && client.Get("sound", "match_file", "").empty()) Pick(&pickedSound, false, false);
                else sfx::PlayMatchFound(mk[m]);
            }
            if (m == 2) {
                const std::string f = client.Get("sound", "match_file", "");
                Gap(4);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - kCtl);
                if (Button("Choose a sound...", { 170, 32 })) Pick(&pickedSound, false, false);
                ImGui::SameLine(0, 8);
                if (Button("Play", { 80, 32 }, !f.empty())) sfx::PlayMatchFound("custom");
                if (!f.empty()) {
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - kCtl);
                    Small(col::faint, f.substr(f.find_last_of("\\/") + 1).c_str());
                }
            }
        }
        EndCard();
        Gap();
        BeginCard("voice", 0, "Voice chat", "Talk to your opponent in online matches. Every change applies straight away, mid-match too.");
        if (SDL_GetTicks() / 1000.0 - audioListAt > 5.0) RefreshAudio();
        static const char* modes[] = { "Off", "Push to talk", "Open mic" };
        static const char* modeKeys[] = { "off", "ptt", "open" };
        const std::string cur = client.Get("voice", "mode", "ptt");
        int m = cur == "off" ? 0 : cur == "open" ? 2 : 1;
        RowLabel("Voice chat", "Off: your microphone is never opened and your opponent isn't heard.", kCtl);
        if (Segmented("vmode", &m, modes, 3, kCtl)) { client.Set("voice", "mode", modeKeys[m]); SaveClient(); WriteLive(); }
        if (m != 0) {
            Divider();
            if (m == 1)
                KeyBindRow("key", "Push-to-talk key", "Hold it to talk while the game is in front. Click, then press any key or mouse button (Esc cancels).", 0x14);
            else
                KeyBindRow("mute_key", "Mute key", "Press it in the game to mute or unmute your microphone (MIC MUTED shows in the corner). Click, then press a key.", 0x4D);
            Divider();
            RowLabel("Microphone", "The one you talk into.", kCtl);
            AudioCombo("##micdev", "mic_device", true, kCtl);
            Divider();
            RowLabel("Your microphone's level", "How loud you are for your opponent.", kCtl);
            livePercent("##mvol", "voice", "mic", 200);
            Divider();
            RowLabel("Hear your opponent on", "Headset, speakers...", kCtl);
            AudioCombo("##outdev", "out_device", false, kCtl);
            Divider();
            RowLabel("Your opponent's volume", "0% mutes them.", kCtl);
            livePercent("##vvol", "voice", "volume", 200);
        }
        EndCard();
    } else if (settingsTab == 1) {
        BeginCard("graphics", 0, "Graphics", "Read when the game starts.");
        struct Preset { const char* name; int scale, aa, aniso; };
        static const Preset presets[] = { { "Performance", 1, 0, 0 }, { "Original", 1, 1, -1 }, { "High", 2, 1, 4 }, { "Ultra", 3, 2, 5 } };
        const int scale = std::clamp(game.GetInt("Graphics", "Scale", 2), 1, 3), aa = game.GetInt("Graphics", "AA", 1), aniso = game.GetInt("Graphics", "Aniso", 4);
        int pick = 4;
        for (int i = 0; i < 4; ++i)
            if (presets[i].scale == scale && presets[i].aa == aa && presets[i].aniso == aniso) pick = i;
        RowLabel("Quality", "Performance: 720p, for older PCs and laptops - online, a PC that can't hold 60 fps slows the match down "
                            "for both players. Original: the Xbox 360's own 720p, smoothed. High: drawn at 1440p. Ultra: drawn at 4K.", kCtl);
        static const char* pn[] = { "Performance", "Original", "High", "Ultra", "Custom" };
        ImGui::PushID("preset");
        if (Segmented("preset", &pick, pn, 5, kCtl) && pick < 4) {
            game.SetInt("Graphics", "Scale", presets[pick].scale);
            game.SetInt("Graphics", "AA", presets[pick].aa);
            game.SetInt("Graphics", "Aniso", presets[pick].aniso);
            SaveGame();
        }
        ImGui::PopID();
        Divider();
        static const char* sc[] = { "720p", "1440p", "4K" };
        static const int scv[] = { 1, 2, 3 };
        RowLabel("Render resolution", "How many pixels the game is drawn with: 1x, 2x or 3x the original 1280x720 (the console's graphics only scale by whole "
                 "steps, so there is no 1080p step). On a 1080p screen pick 1440p: it is drawn sharper, then fitted to your screen.", kCtl);
        seg("Graphics", "Scale", 2, sc, 3, scv);
        Divider();
        static const char* fpsn[] = { "Off", "Top left", "Top right", "Bottom left", "Bottom right" };
        RowLabel("FPS counter", "Frames a second, shown in a corner of the game.", kCtl);
        seg("Graphics", "Fps", 0, fpsn, 5);
        Divider();
        static const char* rpn[] = { "Auto", "Fast", "Accurate" };
        {
            // (what Auto comes to on this PC at the chosen resolution, said in the row)
            const int scaleNow = std::clamp(game.GetInt("Graphics", "Scale", 2), 1, 3);
            static std::string rendererText;
            rendererText = std::string("How the console's picture memory is done. Fast: a full picture for every target - about 8 GB of video "
                                       "memory at 1440p, 18 GB at 4K. Accurate: one small buffer that fits any card. Auto picks Fast where it "
                                       "fits your card and Accurate where it does not: ") +
                           (FastRendererFits(scaleNow) ? "Fast" : "Accurate") + " on this PC at this resolution.";
            RowLabel("Renderer", rendererText.c_str(), kCtl);
        }
        seg("Graphics", "Path", 0, rpn, 3);
        {
            // the renderer in use changed (this row, or Resolution under Auto): its shaders are prepared now, in the
            // background, not at the next PLAY or a found match
            static std::string rendererWas = RendererNow();
            if (const std::string now = RendererNow(); now != rendererWas) {
                rendererWas = now;
                CheckBuild();
                if (buildOutdated && !gameRunning && !builder.Running()) UpdateBuild();
            }
        }
        Divider();
        static const char* aan[] = { "Off", "FXAA", "FXAA extreme" };
        RowLabel("Anti-aliasing", "Smooths jagged edges.", kCtl);
        seg("Graphics", "AA", 1, aan, 3);
        Divider();
        static const char* an[] = { "Off", "Game's", "4x", "8x", "16x" };
        static const int anv[] = { 0, -1, 3, 4, 5 };
        RowLabel("Texture filtering", "Sharper floors and walls at an angle.", kCtl);
        seg("Graphics", "Aniso", 4, an, 5, anv);
        Divider();
        static const char* modes[] = { "Window", "Borderless", "Full screen" };
        RowLabel("Window mode", "Full screen takes the screen over; borderless switches windows faster.", kCtl);
        seg("Graphics", "Mode", 1, modes, 3);
        Divider();
        {
            int n = 0;
            SDL_DisplayID* ids = SDL_GetDisplays(&n);
            const int want = game.GetInt("Graphics", "Monitor", 0);
            std::string shown = "Windows' choice";
            if (want > 0 && want <= n) { const char* nm = SDL_GetDisplayName(ids[want - 1]); shown = std::to_string(want) + ": " + (nm ? nm : "Display"); }
            else if (want > 0) shown = "Not connected now - Windows' choice";
            RowLabel("Monitor", "The screen the game opens on.", kCtl);
            ImGui::SetNextItemWidth(kCtl);
            ImGui::PushFont(F.bold, 14.f);
            if (ImGui::BeginCombo("##monitor", shown.c_str())) {
                if (ImGui::Selectable("Windows' choice", want == 0)) { game.SetInt("Graphics", "Monitor", 0); SaveGame(); }
                for (int i = 0; i < n; ++i) {
                    const char* nm = SDL_GetDisplayName(ids[i]);
                    const std::string label = std::to_string(i + 1) + ": " + (nm ? nm : "Display");
                    if (ImGui::Selectable(label.c_str(), want == i + 1)) { game.SetInt("Graphics", "Monitor", i + 1); SaveGame(); }
                }
                ImGui::EndCombo();
            }
            ImGui::PopFont();
            SDL_free(ids);
        }
        Divider();
        static const char* fov[] = { "Auto", "Off", "On" };
        RowLabel("Frame overlap", "Lets the game prepare the next frame while the graphics card draws the current one, for "
                                  "PCs that can't hold 60 frames a second otherwise. Auto: the game checks during the first "
                                  "rounds and turns it on only if this PC needs it. On: always, outside online matches.", kCtl);
        seg("Graphics", "FrameOverlap", 0, fov, 3);
        Divider();
        static const char* lln[] = { "Off", "On" };
        RowLabel("Low latency", "On: the game shows each frame as soon as it is drawn instead of a frame later - 17 ms less from a "
                                "press to the screen, in Practice, Arcade and offline Versus. It needs a PC with time to spare: if "
                                "the frame rate drops with it, turn it off.", kCtl);
        seg("Graphics", "LowLatency", 0, lln, 2);
        Divider();
        static const char* sync[] = { "Smooth", "VSync", "Fastest" };
        RowLabel("Display sync", "Smooth: the newest frame at every refresh, never queued - low lag, no tearing. VSync: frames wait in the screen's queue - the most lag. Fastest: every frame the moment it is drawn - for G-Sync / FreeSync screens; other screens show a tear line.", kCtl);
        seg("Graphics", "Sync", 0, sync, 3);
        {   // the screen's own refresh rate: 60 frames a second do not fit every one evenly
            int n = 0;
            SDL_DisplayID* ids = SDL_GetDisplays(&n);
            const int want = game.GetInt("Graphics", "Monitor", 0);
            const SDL_DisplayID id = ids && want > 0 && want <= n ? ids[want - 1] : SDL_GetPrimaryDisplay();
            const SDL_DisplayMode* dm = id ? SDL_GetCurrentDisplayMode(id) : nullptr;
            const float hz = dm ? dm->refresh_rate : 0.f;
            SDL_free(ids);
            if (hz >= 30.f) {
                const float per = hz / 60.f, off = std::fabs(per - std::round(per));
                const int syncNow = std::clamp(game.GetInt("Graphics", "Sync", 0), 0, 2);
                char t[360];
                if (off < 0.02f)
                    std::snprintf(t, sizeof t, "This screen runs at %.0f Hz: the game's 60 frames a second fit it evenly.", hz);
                else if (syncNow == 2)
                    std::snprintf(t, sizeof t, "This screen runs at %.0f Hz. With G-Sync / FreeSync on, it follows the game's 60 frames a second exactly; "
                                  "without it you will see a tear line - choose Smooth then.", hz);
                else
                    std::snprintf(t, sizeof t, "This screen runs at %.0f Hz: 60 frames a second cannot be spread evenly over it, so some frames stay up longer than "
                                  "others - a slight, constant judder. If the screen has G-Sync or FreeSync, choose Fastest: the screen then follows the game.", hz);
                Gap(2);
                Small(off < 0.02f || syncNow == 2 ? col::faint : col::amber, t);
            }
        }
        Divider();
        static const char* asp[] = { "16:9 (bars)", "Stretch" };
        RowLabel("Aspect ratio", "16:9 keeps the original shape on any screen.", kCtl);
        seg("Graphics", "Stretch", 0, asp, 2);
        Gap(4);
        Small(col::faint, "The game runs at 60 fps, locked: the speed it was made for.");
        EndCard();
    } else if (settingsTab == 2) {
        BeginCard("gameplay", 0, "Gameplay", "Read when the game starts.");
        static const char* l[] = { "Removed", "Original" };
        RowLabel("Offline input delay", "The original game holds every press 2 extra frames offline. Removed: about 33 ms faster.", kCtl);
        seg("Game", "InputDelay", 0, l, 2);
        Divider();
        // Online feel: how much of the distance to the opponent is input delay and how much is rollback (the game's
        // DelayForPing). Of the two players' choices the higher delay is played, the same for both.
        static const char* feel[] = { "Response", "Standard", "Smooth" };
        RowLabel("Online feel", "Response: the least input delay, more rollback. Standard: one frame more delay, far fewer corrections. "
                                "Smooth: two frames more. Both players get the same delay - the higher of your two choices.", kCtl);
        seg("Game", "OnlineFeel", 1, feel, 3);
        Divider();
        static const char* ov[] = { "On", "Off" };
        static const int ovv[] = { 1, 0 };
        RowLabel("Fight overlay", "Online: ping, input delay and rollback in the corner, both players' ratings under the health bars, MIC while you talk.", kCtl);
        seg("Game", "Overlay", 1, ov, 2, ovv);
        Divider();
        static const char* ul[] = { "Everything unlocked", "As saved" };
        static const int ulv[] = { 1, 0 };
        RowLabel("Unlocks", "Every character, costume, item and stage open, to customise your characters.", kCtl);
        seg("Game", "UnlockAll", 1, ul, 2, ulv);
        EndCard();
    } else {
        BeginCard("clientwin", 0, "This window");
        static const char* fs[] = { "Window", "Full screen" };
        int v = fullscreen ? 1 : 0;
        RowLabel("Client window", "F11 or Alt+Enter switches too.", kCtl);
        if (Segmented("clientfs", &v, fs, 2, kCtl)) SetFullscreen(v == 1);
        Gap(10);
        {
            int ui = std::clamp(client.GetInt("client", "uisounds", 60), 0, 100);
            RowLabel("Menu sounds", "The ticks and hits as you move around the client. 0% turns them off.", kCtl);
            if (Percent("##uisounds", &ui, 100, kCtl)) client.Set("client", "uisounds", std::to_string(ui));
            if (ImGui::IsItemDeactivatedAfterEdit()) SaveClient();
        }
        Gap(4);
        Small(col::faint, "The whole client works with a controller: D-pad or stick to move, A / Cross to choose, B / Circle back to HOME, LB / RB to step through the menu.");
        EndCard();
    }
}
