// TTT2 Client - compiling shaders, once, before the first match.
//
// The game builds each shader and pipeline the first time it draws with it, and keeps it in its cache (the install's
// cache\shaders) for every later start. Met for the first time in a fight that is a stall (MEASURED 2026-11-30: up to
// 2 s in the first 20 s of a match). So after setup, and after a change of renderer, the client runs the game here
// through quick versus fights on this PC alone - every stage, every fighter, both sides pressing buttons (the game's
// TTT2_WARMUP) - and every shader those draw is compiled and saved on this PC. Nothing is shipped: each PC compiles
// its own from its own disc.
#include "app_impl.h"
#include "roster.h"

#include <algorithm>
#include <cstdio>

using namespace ui;

namespace {
constexpr int kStageCount = int(sizeof roster::kStages / sizeof roster::kStages[0]);
constexpr int kCharCount = int(sizeof roster::kCharacters / sizeof roster::kCharacters[0]);
constexpr int kFightSeconds = 10;   // after the fight begins (the intros and the round call come before)

void Put(Env& env, const std::string& k, const std::string& v)
{
    for (auto& e : env) if (e.first == k) { e.second = v; return; }
    env.push_back({ k, v });
}
}  // namespace

// The renderer's own set: the two keep separate caches (cache\shaders\shareable\*.rtv / *.rov)
std::string App::Impl::WarmupKey()
{
    return std::string("v1-") + (game.GetInt("Graphics", "Path", 0) == 2 ? "rov" : "rtv");
}
bool App::Impl::WarmupDone()
{
    std::string t;
    return plat::ReadText(plat::JoinPath(installDir, "cache/shaders_compiled.txt"), t) && t.find(WarmupKey()) != std::string::npos;
}

void App::Impl::StopWarmup()
{
    if (warmProc) { plat::KillProcess(warmProc); warmProc = 0; }
    warmStep = -1;
}

void App::Impl::WarmupTick()
{
    const double now = SDL_GetTicks() / 1000.0;
    if (warmProc) {
        if (!plat::ProcessDone(warmProc)) {
            if (now - warmStepAt > 180) { plat::KillProcess(warmProc); warmProc = 0; }   // stuck: on to the next
            else return;
        }
        warmProc = 0;
        ++warmStep;
    }
    // only when nothing else needs the game: installed and up to date, nothing running or being built, no match
    const Online::View ov = online ? online->Snapshot() : Online::View{};
    const bool matchBusy = matchProc != 0 || ov.state == Online::CHECKING || ov.state == Online::READY;
    if (!installed || buildOutdated || builder.Running() || gameProc || matchBusy) {
        if (matchBusy && warmStep >= 0) StopWarmup();   // a match takes over; the fights start again later from here
        return;
    }
    if (warmStep < 0) {
        if (WarmupDone()) return;
        warmStep = 0;
    }
    if (warmStep >= kStageCount) {   // every stage done: saved, not again (until the renderer changes)
        std::string t;
        plat::ReadText(plat::JoinPath(installDir, "cache/shaders_compiled.txt"), t);
        plat::MakeDir(plat::JoinPath(installDir, "cache"));
        plat::WriteText(plat::JoinPath(installDir, "cache/shaders_compiled.txt"), t + WarmupKey() + "\n");
        warmStep = -1;
        return;
    }
    // this fight: one stage, four fighters (27 fights x 4 = every one of the 59 at least once)
    const int s = roster::kStages[warmStep].id;
    int f[4];
    for (int k = 0; k < 4; ++k) f[k] = roster::kCharacters[(warmStep * 4 + k) % kCharCount].id;
    Env env = CommonEnv();
    Put(env, "TTT2_BOOT", "versus");
    Put(env, "TTT2_WARMUP", std::to_string(kFightSeconds));
    Put(env, "TTT2_STAGE", std::to_string(s));
    Put(env, "TTT2_FIGHTERS", std::to_string(f[0]) + "," + std::to_string(f[1]) + "," + std::to_string(f[2]) + "," + std::to_string(f[3]));
    Put(env, "TTT2_MASTER_VOLUME", "0");
    Put(env, "TTT2_VOICE", "off");
    Put(env, "TTT2_NET_STATUS", "0");
    Put(env, "REX_UI_FULLSCREEN", "false");
    Put(env, "REX_UI_FULLSCREEN_EXCLUSIVE", "false");
    Put(env, "REX_UI_WINDOW_WIDTH", "640");
    Put(env, "REX_UI_WINDOW_HEIGHT", "360");
    char title[96];
    std::snprintf(title, sizeof title, "TTT2 - Compiling shaders (%d of %d)", warmStep + 1, kStageCount);
    Put(env, "REX_UI_TITLE", title);
    std::string note;
    if (!Launch(env, warmProc, note)) { warmProc = 0; warmStep = -1; return; }
    warmStepAt = now;
}

void App::Impl::WarmupBanner()
{
    if (warmStep < 0) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(Alpha(col::accent, 0.10f)));
    ImGui::PushStyleColor(ImGuiCol_Border, V(Alpha(col::accent, 0.45f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 20, 14 });
    ImGui::BeginChild("warmup", { 0, 0 }, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    Text(F.display, 20.f, col::text, "Compiling shaders");
    char t[200];
    std::snprintf(t, sizeof t, "%d of %d. Done once on this PC, so matches never stall on a new effect. The game runs in a small window meanwhile; "
                  "leave it be.", std::min(warmStep + 1, kStageCount), kStageCount);
    Small(col::dim, t);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, V(col::accent));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, V(col::cardHi));
    ImGui::ProgressBar(float(warmStep) / float(kStageCount), { -1, 8 }, "");
    ImGui::PopStyleColor(2);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::Dummy({ 0, 10 });
}
