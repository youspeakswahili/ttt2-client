// TTT2 Client - the window: a top bar, a menu and six pages (HOME, ONLINE, PRACTICE, CONTROLS, SETTINGS, SETUP), all usable with
// a controller (D-pad / stick to move, A to choose). The pages: page_*.cpp; starting the game: game.cpp; controllers:
// controls.cpp; the look: ui.cpp.
#include "app_impl.h"
#include "sfx.h"
#include "gamebuild.h"
#include "imgui_internal.h"
#include <cctype>
#include <cmath>
#include <cstdint>

#include <cstdio>
#include <cstring>

using namespace ui;

// ---------------------------------------------------------------- settings files
void App::Impl::Load()
{
    std::string t;
    std::fill(std::begin(gameRank), std::end(gameRank), -1);
    if (plat::ReadText(plat::JoinPath(plat::ClientDataDir(), "client.ini"), t)) client.Parse(t);
    if (plat::ReadText(plat::JoinPath(plat::ClientDataDir(), "game.ini"), t)) game.Parse(t);
    // Picks saved by clients before 0.4.0's renumbering: the same characters by the game's own numbers
    if (client.GetInt("picks", "numbers", 1) < 2) {
        static constexpr int kOldToNew[64] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22, 23, 24, 25, 26,
                                               27, 28, 29, 30, 31, 32, 43, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 44, 45, 46, 47, 48, 50, 51,
                                               52, 53, 54, 55, 56, 57, 58, 49, 18, -1, -1, -1, -1, 63 };
        for (const auto& [section, key] : { std::pair{ "picks", "c1" }, { "picks", "c2" }, { "practice", "o1" }, { "practice", "o2" } }) {
            const int was = client.GetInt(section, key, -1);
            if (was >= 0 && was < 64 && kOldToNew[was] >= 0) client.Set(section, key, std::to_string(kOldToNew[was]));
        }
        client.Set("picks", "numbers", "2");
    }
    // Settings older clients kept elsewhere (0.5.0-alpha moved them): the game volume, the overlay, the unlocks
    if (client.Get("sound", "volume", "").empty() && !client.Get("client", "volume", "").empty()) client.Set("sound", "volume", client.Get("client", "volume"));
    if (game.Get("Game", "Overlay", "").empty() && !client.Get("client", "netstatus", "").empty()) game.Set("Game", "Overlay", client.Get("client", "netstatus"));
    if (game.Get("Game", "UnlockAll", "").empty() && !client.Get("client", "unlockall", "").empty()) game.Set("Game", "UnlockAll", client.Get("client", "unlockall"));
    if (game.GetInt("Graphics", "Scale", 2) > 3) game.SetInt("Graphics", "Scale", 3);
    if (client.Get("picks", "team", "duo") == "pair") client.Set("picks", "team", "duo");   // pair play is gone
    installDir = client.Get("client", "install_dir");
    iso = client.Get("client", "iso");
    tu = client.Get("client", "tu");
    fullscreen = client.GetInt("client", "fullscreen", 0) != 0;
    if (fullscreen) SDL_SetWindowFullscreen(window, true);
    dest = plat::LooksLikeInstall(installDir) ? installDir : (installDir.empty() ? plat::DefaultInstallDir() : installDir);
    if (plat::ReadText(plat::JoinPath(plat::ClientDataDir(), "input.ini"), t)) {
        ttt2::ParseConfig(t, input);
        // button maps from before 0.5.14 were made with other device numbering (the client and the game's controller
        // layer saw some sticks differently, so maps did nothing in the game): kept as input.ini.old, started afresh
        if (input.version < ttt2::kInputVersion) {
            plat::WriteText(plat::JoinPath(plat::ClientDataDir(), "input.ini.old"), t);
            input.devices.clear();
            input.version = ttt2::kInputVersion;
            SaveInput();
        }
    }
    SaveClient();
    SaveGame();
    Probe();
    CheckBuild();
    // a new client (unzipped by hand, not through the updater) whose code the install was not built with: built now,
    // in the background, not at the first PLAY - or at the first found match, which then could not start in time
    if (buildOutdated && !gameRunning) UpdateBuild();
    Updater::CleanUpOldFiles();
    updater.Check();
    RefreshAudio();
    if (!std::getenv("TTT2_NO_ONLINE")) StartOnline();
}
void App::Impl::SaveClient()
{
    client.Set("client", "install_dir", installDir);
    client.Set("client", "iso", iso);
    client.Set("client", "tu", tu);
    plat::WriteText(plat::JoinPath(plat::ClientDataDir(), "client.ini"), client.Text());
}
void App::Impl::SaveGame()
{
    if (!plat::WriteText(plat::JoinPath(plat::ClientDataDir(), "game.ini"), game.Text())) Note("Could not save the game's settings.");
}
void App::Impl::Note(const std::string& s)
{
    note = s;
    noteAt = SDL_GetTicks() / 1000.0;
}
void App::Impl::SetFullscreen(bool on)
{
    fullscreen = on;
    SDL_SetWindowFullscreen(window, on);
    client.Set("client", "fullscreen", on ? "1" : "0");
    SaveClient();
}

// ---------------------------------------------------------------- the install
void App::Impl::Probe()
{
    installed = plat::LooksLikeInstall(installDir);
    gameRunning = gameProc != 0 || matchProc != 0 || plat::IsGameRunning();
}
void App::Impl::CheckBuild()
{
    // the game is built on this PC; outdated = this client's own code differs from what it was linked with
    buildOutdated = installed && !gamebuild::KitStamp().empty() && gamebuild::KitStamp() != gamebuild::InstalledStamp(installDir);
    // ...or the shaders were prepared for the other renderer: the player changed Renderer or Resolution in SETTINGS
    // since (the shaders are made for a renderer; met unprepared, each is built in the middle of a match - 126 of them
    // in the first four games, MEASURED 2026-12-03 with the test kit). The same update run prepares them again.
    // (no record: an install from before 0.5.30 - its update run writes one)
    const std::string prepared = client.Get("build", "renderer", "");
    if (installed && !prepared.empty() && prepared != RendererNow()) buildOutdated = true;
}
void App::Impl::UpdateBuild()
{
    BuildRequest r;
    r.dest = installDir;
    r.onlyLayer = true;
    r.prepareEnv = PrepareEnv(installDir);
    client.Set("build", "renderer", RendererNow());   // (what the shaders are prepared for: CheckBuild)
    SaveClient();
    builder.Start(r);
}
void App::Impl::Pick(std::string* target, bool folder, bool isoFilter)
{
    {
        std::lock_guard l(dialogLock);
        dialogTarget = target;
        dialogDone = false;
    }
    auto cb = [](void* ud, const char* const* files, int) {
        auto* self = static_cast<Impl*>(ud);
        std::lock_guard l(self->dialogLock);
        self->dialogResult = files && files[0] ? files[0] : "";
        self->dialogDone = true;
    };
    static const SDL_DialogFileFilter isoFilters[] = { { "Xbox 360 disc image", "iso" }, { "All files", "*" } };
    static const SDL_DialogFileFilter anyFilter[] = { { "Sound (WAV)", "wav" }, { "All files", "*" } };
    if (folder) SDL_ShowOpenFolderDialog(cb, this, window, target->empty() ? nullptr : target->c_str(), false);
    else SDL_ShowOpenFileDialog(cb, this, window, isoFilter ? isoFilters : (target == &pickedSound ? anyFilter : anyFilter + 1), isoFilter || target == &pickedSound ? 2 : 1, target->empty() ? nullptr : target->c_str(), false);
}
void App::Impl::PollDialogs()
{
    std::lock_guard l(dialogLock);
    if (!dialogDone) return;
    dialogDone = false;
    if (dialogTarget && !dialogResult.empty()) { *dialogTarget = dialogResult; SaveClient(); }
    dialogTarget = nullptr;
}

// ---------------------------------------------------------------- the client's own updates
void App::Impl::InstallUpdate()
{
    std::string err;
    if (!updater.Apply(err)) { updateNote = err; return; }
    if (plat::Relaunch("--updated")) wantsQuit = true;
    else updateNote = "Updated. Close and reopen the client to finish.";
}
void App::Impl::UpdateBanner()
{
    if (justUpdated && !builder.Running()) {   // after an update: the install gets the new game build
        justUpdated = false;
        CheckBuild();
        if (buildOutdated && !gameRunning) UpdateBuild();
    }
    if (builder.Finished() && page != SETUP) {   // a build update started from HOME
        builder.Acknowledge();
        Probe();
        CheckBuild();
    }
    if (autoInstall && updater.GetState() == Updater::READY) { autoInstall = false; InstallUpdate(); }
    const Updater::State st = updater.GetState();
    if (st != Updater::AVAILABLE && st != Updater::DOWNLOADING && st != Updater::READY && updateNote.empty()) return;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(Alpha(col::accent, 0.10f)));
    ImGui::PushStyleColor(ImGuiCol_Border, V(Alpha(col::accent, 0.45f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 12.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 20, 14 });
    ImGui::BeginChild("update", { 0, 0 }, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    std::string title, sub;
    if (!updateNote.empty()) { title = "Update"; sub = updateNote; }
    else if (st == Updater::AVAILABLE) { title = "TTT2 Client " + updater.Latest() + " is out"; sub = std::string("You have ") + TTT2_CLIENT_VERSION + ". One click: it downloads, installs and restarts."; }
    else if (st == Updater::DOWNLOADING) { title = "Updating to " + updater.Latest(); sub = "Downloading and checking it. The client restarts by itself."; }
    else { title = "Installing " + updater.Latest(); sub = "Restarting..."; }
    ImGui::BeginGroup();
    Text(F.display, 20.f, col::text, title.c_str());
    Small(col::dim, sub.c_str());
    if (st == Updater::DOWNLOADING) {
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, V(col::accent));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, V(col::cardHi));
        ImGui::ProgressBar(updater.Progress(), { 300, 6 }, "");
        ImGui::PopStyleColor(2);
    }
    ImGui::EndGroup();
    if (updateNote.empty() && st == Updater::AVAILABLE) {
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 160 + ImGui::GetStyle().WindowPadding.x);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6);
        if (BigButton("UPDATE", { 160, 40 })) { autoInstall = true; updater.Download(); }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    Gap();
}

// ---------------------------------------------------------------- the stage behind everything
namespace {
float Hash(int i, int salt)
{
    uint32_t x = uint32_t(i) * 2654435761u ^ uint32_t(salt) * 40503u;
    x ^= x >> 13; x *= 0x5bd1e995u; x ^= x >> 15;
    return float(x & 0xFFFFFF) / float(0xFFFFFF);
}
// a controller face button: a ring with its letter
void PadGlyph(ImDrawList* d, ImVec2 c, const char* s, ImU32 ring)
{
    d->AddCircleFilled(c, 11, IM_COL32(0, 0, 0, 160), 20);
    d->AddCircle(c, 11, ring, 20, 2.f);
    const ImVec2 ts = F.bold->CalcTextSizeA(12.f, FLT_MAX, 0, s);
    d->AddText(F.bold, 12.f, { c.x - ts.x * 0.5f, c.y - ts.y * 0.5f }, col::text, s);
}
void Shoulder(ImDrawList* d, ImVec2 p, const char* s)
{
    const ImVec2 ts = F.bold->CalcTextSizeA(11.f, FLT_MAX, 0, s);
    d->AddRectFilled(p, { p.x + ts.x + 14, p.y + 20 }, IM_COL32(0, 0, 0, 160), 4.f);
    d->AddRect(p, { p.x + ts.x + 14, p.y + 20 }, col::dim, 4.f, 0, 1.5f);
    d->AddText(F.bold, 11.f, { p.x + 7, p.y + 4 }, col::text, s);
}
} // namespace

void App::Impl::Background(ImVec2 o, ImVec2 size)
{
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    const float t = Time(), W = size.x, H = size.y;
    const ImVec2 e = { o.x + W, o.y + H };
    d->AddRectFilledMultiColor(o, e, IM_COL32(20, 5, 9, 255), IM_COL32(28, 4, 10, 255), IM_COL32(4, 2, 3, 255), IM_COL32(3, 2, 3, 255));
    // a red heat glow behind the content, breathing slowly
    const float pulse = 0.75f + 0.25f * std::sin(t * 0.7f);
    const ImVec2 gc = { o.x + W * 0.72f, o.y + H * 0.34f };
    for (int i = 14; i >= 1; --i) d->AddCircleFilled(gc, W * 0.05f * float(i), IM_COL32(150, 8, 24, int(7 * pulse)), 48);
    // light shards: long slanted blades drifting left
    for (int i = 0; i < 11; ++i) {
        const float speed = 10.f + 22.f * Hash(i, 1), wdt = 6.f + 60.f * Hash(i, 2) * Hash(i, 2);
        const float span = W + 600.f;
        const float x = o.x + std::fmod(Hash(i, 3) * span - t * speed + span * 4, span) - 300.f;
        const float a = (0.025f + 0.06f * Hash(i, 4)) * (0.6f + 0.4f * std::sin(t * (0.4f + Hash(i, 5)) + float(i)));
        const float lean = H * 0.55f;
        Para(d, { x, o.y }, { x + wdt + lean, e.y }, lean, Alpha(i % 4 == 0 ? IM_COL32(255, 120, 90, 255) : col::accent, a));
    }
    // embers rising through the frame
    for (int i = 0; i < 70; ++i) {
        const float life = 7.f + 9.f * Hash(i, 6), ph = std::fmod(t / life + Hash(i, 7), 1.f);
        const float x = o.x + W * Hash(i, 8) + std::sin(t * (0.5f + Hash(i, 9)) + float(i)) * 22.f + ph * 80.f;
        const float y = e.y + 20 - ph * (H + 60);
        const float r = 0.8f + 2.2f * Hash(i, 10) * Hash(i, 10);
        const float a = std::sin(ph * 3.14159f) * (0.35f + 0.6f * Hash(i, 11));
        const ImU32 c = Hash(i, 12) > 0.7f ? IM_COL32(255, 170, 90, 255) : IM_COL32(255, 60, 50, 255);
        d->AddCircleFilled({ x, y }, r * 3.f, Alpha(c, a * 0.12f), 10);
        d->AddCircleFilled({ x, y }, r, Alpha(c, a), 8);
    }
    // a giant mark of our own, very faint, bottom right
    {
        const char* big = "TTT2";
        const float fs = H * 0.62f;
        const ImVec2 ts = F.heavy->CalcTextSizeA(fs, FLT_MAX, 0, big);
        SlantText(d, F.heavy, fs, { e.x - ts.x - 40, e.y - ts.y * 0.92f }, IM_COL32(255, 40, 60, 10), big, 0.22f);
    }
    // fine scanlines and a vignette
    for (float y = o.y; y < e.y; y += 3.f) d->AddLine({ o.x, y }, { e.x, y }, IM_COL32(0, 0, 0, 34));
    const ImU32 k0 = IM_COL32(0, 0, 0, 0), k1 = IM_COL32(0, 0, 0, 200);
    d->AddRectFilledMultiColor(o, { o.x + 160, e.y }, k1, k0, k0, k1);
    d->AddRectFilledMultiColor({ e.x - 160, o.y }, e, k0, k1, k1, k0);
    d->AddRectFilledMultiColor({ o.x, e.y - 140 }, e, k0, k0, k1, k1);
}

void App::Impl::TopBar(ImVec2 o, float w, float h)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilledMultiColor(o, { o.x + w, o.y + h }, IM_COL32(0, 0, 0, 230), IM_COL32(0, 0, 0, 200), IM_COL32(0, 0, 0, 150), IM_COL32(0, 0, 0, 190));
    d->AddRectFilledMultiColor({ o.x, o.y + h - 2 }, { o.x + w, o.y + h }, col::accent, Alpha(col::accent, 0.1f), Alpha(col::accent, 0.1f), col::accent);
    d->AddRectFilled({ o.x, o.y + h - 2 }, { o.x + 300, o.y + h + 1 }, col::glow);
    // the brand: our mark, the name leaning forward
    if (g_mark) d->AddImage(ImTextureRef(reinterpret_cast<ImTextureID>(g_mark)), { o.x + 22, o.y + 9 }, { o.x + 22 + h - 18, o.y + h - 9 });
    SlantText(d, F.heavy, 34.f, { o.x + 30 + h - 18, o.y + 8 }, col::text, "TTT2", 0.22f);
    const float tx = o.x + 30 + h - 18 + F.heavy->CalcTextSizeA(34.f, FLT_MAX, 0, "TTT2").x + 10;
    SlantText(d, F.heavy, 34.f, { tx, o.y + 8 }, col::accent, "CLIENT", 0.22f);
    d->AddText(F.bold, 10.5f, { o.x + 32 + h - 18, o.y + h - 16 }, col::faint, "TAG TOURNAMENT 2  ·  PC");

    // the player plate on the right: name, rating, people online
    const Online::View v = online ? online->Snapshot() : Online::View{};
    const bool in = v.state >= Online::LOBBY && v.state <= Online::READY;
    const float pw = 380, px = o.x + w - pw - 24, py = o.y + 10, ph = h - 22;
    Para(d, { px, py }, { px + pw, py + ph }, 14, IM_COL32(0, 0, 0, 170));
    ParaOutline(d, { px, py }, { px + pw, py + ph }, 14, Alpha(col::accent, 0.55f), 1.f);
    Para(d, { px, py }, { px + 22, py + ph }, 14, col::accent);
    std::string name = in ? v.name : v.state == Online::NEED_NAME ? std::string("NEW PLAYER") : std::string("OFFLINE");
    for (char& ch : name) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    SlantText(d, F.heavy, 24.f, { px + 34, py + 6 }, col::text, name.c_str(), 0.18f);
    char line[96];
    if (in) std::snprintf(line, sizeof line, "RATING %d", v.rating);
    else std::snprintf(line, sizeof line, "%s", v.state == Online::FAILED ? "SERVER UNREACHABLE" : v.state == Online::NEED_NAME ? "PICK A NAME IN ONLINE" : "CONNECTING");
    d->AddText(F.bold, 11.f, { px + 210, py + 8 }, in ? col::blue : v.state == Online::FAILED ? col::amber : col::dim, line);
    if (in) std::snprintf(line, sizeof line, "%d ONLINE", v.online);
    else line[0] = 0;
    if (line[0]) {
        const float pulse = 0.5f + 0.5f * std::sin(Time() * 3.f);
        d->AddCircleFilled({ px + 214, py + 31 }, 6.f, Alpha(col::green, 0.25f * pulse), 12);
        d->AddCircleFilled({ px + 214, py + 31 }, 3.5f, col::green, 12);
        d->AddText(F.bold, 11.f, { px + 224, py + 24 }, col::text, line);
    }
    if (v.state == Online::QUEUED || v.state == Online::CHECKING || v.state == Online::READY) {
        const char* q = v.state == Online::QUEUED ? "SEARCHING" : "MATCH FOUND";
        const float a = 0.55f + 0.45f * std::sin(Time() * 5.f);
        Para(d, { px - 150, py + 8 }, { px - 12, py + ph - 8 }, 8, Alpha(v.state == Online::QUEUED ? col::accent : col::green, a));
        d->AddText(F.heavy, 17.f, { px - 128, py + 12 }, col::ink, q);
    }
}

void App::Impl::Menu(ImVec2 o, float w, float h)
{
    static const char* names[] = { "HOME", "ONLINE", "PRACTICE", "CONTROLS", "SETTINGS", "SETUP" };
    static const char* subs[] = { "Your game at a glance", "Ranked and casual matches", "Training, replays", "Pads, sticks and bindings", "Sound, voice, graphics", "Build and update the game" };
    ImDrawList* d = ImGui::GetWindowDrawList();
    // the column: black glass fading to the right
    d->AddRectFilledMultiColor(o, { o.x + w, o.y + h }, IM_COL32(0, 0, 0, 200), IM_COL32(0, 0, 0, 40), IM_COL32(0, 0, 0, 40), IM_COL32(0, 0, 0, 200));
    const Online::View ov = online ? online->Snapshot() : Online::View{};
    const float itemH = 66, top = 34;
    const float targetY = top + float(page) * itemH;
    if (menuY < 0) menuY = targetY;
    menuY += (targetY - menuY) * std::min(1.f, ImGui::GetIO().DeltaTime * 16.f);
    // the sliding red blade under the chosen entry
    {
        const ImVec2 a = { o.x - 20, o.y + menuY + 4 }, b = { o.x + w - 10, o.y + menuY + itemH - 4 };
        Glow(d, a, b, 22, col::glow, 0.8f);
        Para(d, a, b, 22, col::accent);
        d->PushClipRect(a, b, true);
        d->AddRectFilledMultiColor(a, b, Alpha(IM_COL32(255, 120, 120, 255), 0.35f), 0, 0, Alpha(IM_COL32(255, 120, 120, 255), 0.35f));
        d->PopClipRect();
        Para(d, { b.x + 6, a.y }, { b.x + 14, b.y }, 22, col::accent);
    }
    for (int i = 0; i < PAGE_COUNT; ++i) {
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos({ o.x, o.y + top + float(i) * itemH });
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("nav", { w - 10, itemH })) page = Page(i);
        const bool active = page == i, hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        const float hv = Anim(ImGui::GetItemID(), hot && !active ? 1.f : 0.f);
        if (hv > 0.01f) Para(d, { p.x - 20, p.y + 6 }, { p.x + w - 20, p.y + itemH - 6 }, 22, Alpha(col::accent, 0.22f * hv));
        const float slide = 8.f * hv;
        SlantText(d, F.heavy, 33.f, { p.x + 26 + slide, p.y + 6 }, active || hot ? col::text : col::dim, names[i], 0.22f);
        d->AddText(F.bold, 11.f, { p.x + 30 + slide, p.y + 42 }, active ? Alpha(col::ink, 0.8f) : col::faint, subs[i]);
        // a mark where something waits: setup not done, a match being searched or found
        auto flag = [&](ImU32 c) {
            const float pulse = 0.6f + 0.4f * std::sin(Time() * 4.f);
            const ImVec2 c0 = { p.x + w - 46, p.y + itemH * 0.5f };
            d->AddQuadFilled({ c0.x, c0.y - 7 }, { c0.x + 7, c0.y }, { c0.x, c0.y + 7 }, { c0.x - 7, c0.y }, Alpha(c, pulse));
        };
        if (i == SETUP && (!installed || buildOutdated)) flag(col::amber);
        if (i == ONLINE && (ov.state == Online::QUEUED || ov.state == Online::CHECKING || ov.state == Online::READY))
            flag(ov.state == Online::QUEUED ? col::blue : col::green);
        ImGui::PopID();
    }
    // the tip jar, at the foot of the column (opens the Ko-fi page in the browser)
    {
        const ImVec2 sp = { o.x + 22, o.y + h - 58 }, ss = { w - 54, 40 };
        ImGui::SetCursorScreenPos(sp);
        if (ImGui::InvisibleButton("kinder", ss)) plat::OpenUrl("https://ko-fi.com/mumbaibai");
        const float hv = Anim(ImGui::GetItemID(), ImGui::IsItemHovered() || ImGui::IsItemFocused() ? 1.f : 0.f);
        d->AddRectFilled(sp, { sp.x + ss.x, sp.y + ss.y }, Alpha(col::accent, 0.10f + 0.14f * hv), 8.f);
        d->AddRect(sp, { sp.x + ss.x, sp.y + ss.y }, Alpha(col::accent, 0.4f + 0.4f * hv), 8.f);
        const ImVec2 hc = { sp.x + 21, sp.y + 20 };   // a small heart
        d->AddCircleFilled({ hc.x - 3.2f, hc.y - 2.5f }, 4.2f, col::accent);
        d->AddCircleFilled({ hc.x + 3.2f, hc.y - 2.5f }, 4.2f, col::accent);
        d->AddTriangleFilled({ hc.x - 7.2f, hc.y - 1.0f }, { hc.x + 7.2f, hc.y - 1.0f }, { hc.x, hc.y + 7.5f }, col::accent);
        d->AddText(F.bold, 13.5f, { sp.x + 38, sp.y + 11 }, hv > 0.5f ? col::text : col::dim, "Gift me a Kinder Maxi");
    }
    // the right edge: a thin red rule
    d->AddRectFilledMultiColor({ o.x + w - 1, o.y }, { o.x + w, o.y + h }, Alpha(col::accent, 0.f), Alpha(col::accent, 0.f), Alpha(col::accent, 0.6f), Alpha(col::accent, 0.6f));
}

void App::Impl::PromptBar(ImVec2 o, float w, float h)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(o, { o.x + w, o.y + h }, IM_COL32(0, 0, 0, 215));
    d->AddRectFilledMultiColor(o, { o.x + w, o.y + 1 }, Alpha(col::accent, 0.8f), Alpha(col::accent, 0.1f), Alpha(col::accent, 0.1f), Alpha(col::accent, 0.8f));
    float x = o.x + 30;
    const float cy = o.y + h * 0.5f;
    auto hint = [&](const char* glyph, ImU32 ring, const char* what) {
        PadGlyph(d, { x + 11, cy }, glyph, ring);
        d->AddText(F.bold, 12.f, { x + 28, cy - 8 }, col::dim, what);
        x += 40 + F.bold->CalcTextSizeA(12.f, FLT_MAX, 0, what).x + 18;
    };
    hint("A", IM_COL32(90, 210, 120, 255), "SELECT");
    hint("B", col::accent, "BACK");
    Shoulder(d, { x, cy - 10 }, "LB");
    Shoulder(d, { x + 32, cy - 10 }, "RB");
    d->AddText(F.bold, 12.f, { x + 66, cy - 8 }, col::dim, "MENU");
    x += 120;
    d->AddText(F.bold, 12.f, { x, cy - 8 }, col::faint, "F11  FULLSCREEN");

    // right: the game, controllers, version
    char t[160];
    const Updater::State st = updater.GetState();
    const bool upd = st == Updater::AVAILABLE || st == Updater::DOWNLOADING || st == Updater::READY;
    std::snprintf(t, sizeof t, "GAME %s   ·   %s   ·   v%s%s%s", installed ? (gameRunning ? "RUNNING" : "READY") : "NOT SET UP",
                  devicesSuspended ? "PADS IN GAME" : devices.empty() ? "KEYBOARD" : (std::to_string(devices.size()) + (devices.size() == 1 ? " PAD" : " PADS")).c_str(),
                  TTT2_CLIENT_VERSION, upd ? "   ·   NEW: " : "", upd ? updater.Latest().c_str() : "");
    const ImVec2 ts = F.bold->CalcTextSizeA(12.f, FLT_MAX, 0, t);
    d->AddText(F.bold, 12.f, { o.x + w - ts.x - 30, cy - 8 }, upd ? col::blue : !installed ? col::amber : col::faint, t);
}

// Menu sounds: a tick when the highlight moves (mouse or pad), a hit when something is pressed, a swish between pages.
void App::Impl::MenuSounds()
{
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const double now = ImGui::GetTime();
    const ImGuiID hot = g.HoveredId ? g.HoveredId : (g.NavCursorVisible ? g.NavId : 0);
    if (hot && hot != lastHotId && now - lastHoverSound > 0.045) { sfx::Play(sfx::HOVER); lastHoverSound = now; }
    lastHotId = hot;
    if (g.ActiveId && g.ActiveId != lastActiveId && g.ActiveIdIsJustActivated) sfx::Play(sfx::SELECT);
    lastActiveId = g.ActiveId;
}

// ---------------------------------------------------------------- one frame
void App::Impl::Frame()
{
    const double now = SDL_GetTicks() / 1000.0;
    if (now - lastProbe > 2.0) { lastProbe = now; Probe(); }
    SyncDeviceHold();
    TickMatch();
    TickAccept();
    TickClip();
    if (keyListen && page != SETTINGS) StopKeyListen();
    PollKeyListen();
    if (liveDirty && now - liveWrittenAt > 0.1) WriteLive();   // a volume being dragged: the game follows it live

    if (ImGui::IsKeyPressed(ImGuiKey_F11, false) || (ImGui::IsKeyPressed(ImGuiKey_Enter, false) && ImGui::GetIO().KeyAlt)) SetFullscreen(!fullscreen);
    ImGui::GetCurrentContext()->ConfigNavWindowingWithGamepad = false;   // X / Square held: no window switcher

    // the pad: LB / RB step through the menu, B goes back to HOME (not while a binding is being captured or typed)
    {
        ImGuiContext& g = *ImGui::GetCurrentContext();
        const Online::View ov = online ? online->Snapshot() : Online::View{};
        const bool matchUp = ov.state == Online::CHECKING || ov.state == Online::READY;
        const bool busy = captureOut >= 0 || keyListen || g.ActiveId != 0 || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || (matchUp && page == ONLINE);
        if (!busy) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) page = Page((page + PAGE_COUNT - 1) % PAGE_COUNT);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) page = Page((page + 1) % PAGE_COUNT);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) && page != HOME) { page = HOME; sfx::Play(sfx::BACK); }
        }
    }
    if (page != shownPage) {
        if (shownPage >= 0) sfx::Play(sfx::PAGE);
        shownPage = page;
        pageAt = ImGui::GetTime();
    }
    {
        const Online::View v = online ? online->Snapshot() : Online::View{};
        if (v.state == Online::CHECKING && lastOnlineState != Online::CHECKING) { sfx::PlayMatchFound(client.Get("sound", "match_sound", "stock")); matchSplashAt = Time(); }
        lastOnlineState = v.state;
    }
    sfx::SetVolume(float(std::clamp(client.GetInt("client", "uisounds", 60), 0, 100)) / 100.f);
    {   // the custom match-found sound: a file picked in SETTINGS, loaded once
        if (!pickedSound.empty() && pickedSound != client.Get("sound", "match_file", "")) {
            client.Set("sound", "match_file", pickedSound);
            client.Set("sound", "match_sound", "custom");
            SaveClient();
        }
        const std::string f = client.Get("sound", "match_file", "");
        if (!f.empty() && f != loadedSound) {
            loadedSound = f;
            std::string err;
            if (sfx::LoadCustom(f, err)) { if (!pickedSound.empty()) sfx::PlayMatchFound("custom"); }
            else Note("That sound can't be played: " + err + " (a .wav file works).");
            pickedSound.clear();
        }
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    Background(vp->Pos, vp->Size);
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0, 0 });
    ImGui::PushStyleColor(ImGuiCol_WindowBg, V(0));
    ImGui::Begin("root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    const float topH = 70, barH = 46, menuW = 300;
    const float bodyH = vp->Size.y - topH - barH;
    TopBar(vp->Pos, vp->Size.x, topH);
    ImGui::SetCursorScreenPos({ vp->Pos.x, vp->Pos.y + topH });
    ImGui::BeginChild("menu", { menuW, bodyH }, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    Menu(ImGui::GetWindowPos(), menuW, bodyH);
    ImGui::EndChild();

    // the page slides in from the right and fades up
    const float tt = std::clamp(float(ImGui::GetTime() - pageAt) / 0.32f, 0.f, 1.f);
    const float ease = 1.f - (1.f - tt) * (1.f - tt) * (1.f - tt);
    ImGui::SetCursorScreenPos({ vp->Pos.x + menuW + 40.f * (1.f - ease), vp->Pos.y + topH });
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.15f + 0.85f * ease);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 40, 30 });
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V(0));
    ImGui::BeginChild("main", { vp->Size.x - menuW, bodyH }, ImGuiChildFlags_AlwaysUseWindowPadding);
    UpdateBanner();
    switch (page) {
    case HOME: PageHome(); break;
    case ONLINE: PageOnline(); break;
    case PRACTICE: PagePractice(); break;
    case CONTROLS: PageControls(); break;
    case SETTINGS: PageSettings(); break;
    case SETUP: PageSetup(); break;
    default: break;
    }
    Gap(20);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    // a wipe: a red blade crossing the page as it changes
    if (tt < 1.f) {
        ImDrawList* fd = ImGui::GetForegroundDrawList();
        const float x0 = vp->Pos.x + menuW, wdt = vp->Size.x - menuW;
        const float x = x0 - 200 + (wdt + 400) * ease;
        Para(fd, { x - 120, vp->Pos.y + topH }, { x + 60, vp->Pos.y + topH + bodyH }, 180, Alpha(col::accent, 0.55f * (1.f - tt)));
    }

    ImGui::SetCursorScreenPos({ vp->Pos.x, vp->Pos.y + vp->Size.y - barH });
    ImGui::BeginChild("prompts", { vp->Size.x, barH }, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav);
    PromptBar(ImGui::GetWindowPos(), vp->Size.x, barH);
    ImGui::EndChild();

    // a short note above the prompt bar (saved, errors)
    if (!note.empty() && now - noteAt < 3.0) {
        ImDrawList* d = ImGui::GetForegroundDrawList();
        const float in = std::min(1.f, float(now - noteAt) / 0.18f), out = std::min(1.f, float(3.0 - (now - noteAt)) / 0.3f);
        const float a = std::min(in, out);
        const ImVec2 ts = F.bold->CalcTextSizeA(14.f, FLT_MAX, 0, note.c_str());
        const ImVec2 p = { vp->Pos.x + menuW + (vp->Size.x - menuW - ts.x) * 0.5f - 30, vp->Pos.y + vp->Size.y - barH - 58 + 10.f * (1.f - in) };
        const ImVec2 b = { p.x + ts.x + 60, p.y + 40 };
        Glow(d, p, b, 12, col::glow, 0.5f * a);
        Para(d, p, b, 12, Alpha(IM_COL32(16, 6, 9, 255), 0.95f * a));
        Para(d, p, { p.x + 22, b.y }, 12, Alpha(col::accent, a));
        d->AddText(F.bold, 14.f, { p.x + 34, p.y + 11 }, Alpha(col::text, a), note.c_str());
    }
    ImGui::End();
    MenuSounds();
}

// ---------------------------------------------------------------- App
#include "res/fonts.h"
#include "res/mark.h"

App::App() : p_(new Impl) {}
App::~App() { delete p_; }

void App::Init(SDL_Window* window, float scale)
{
    p_->window = window;
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    F.body = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontBody), int(kFontBodySize), 15.f, &cfg);
    F.bold = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontBodyBold), int(kFontBodyBoldSize), 15.f, &cfg);
    F.display = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontDisplay), int(kFontDisplaySize), 22.f, &cfg);
    F.heavy = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kFontDisplayHeavy), int(kFontDisplayHeavySize), 30.f, &cfg);
    io.FontDefault = F.body;

    ImGuiStyle& s = ImGui::GetStyle();
    s.FrameRounding = 0;
    s.GrabRounding = 0;
    s.GrabMinSize = 14;
    s.PopupRounding = 0;
    s.ScrollbarRounding = 0;
    s.ScrollbarSize = 6;
    s.FramePadding = { 12, 8 };
    s.ItemSpacing = { 10, 8 };
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 1;
    s.CellPadding = { 8, 4 };
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = V(col::text);
    c[ImGuiCol_TextDisabled] = V(col::faint);
    c[ImGuiCol_WindowBg] = V(col::bg);
    c[ImGuiCol_ChildBg] = V(0);
    c[ImGuiCol_PopupBg] = V(col::cardHi);
    c[ImGuiCol_Border] = V(col::line);
    c[ImGuiCol_FrameBg] = V(IM_COL32(8, 4, 6, 230));
    c[ImGuiCol_FrameBgHovered] = V(IM_COL32(40, 12, 18, 255));
    c[ImGuiCol_FrameBgActive] = V(IM_COL32(58, 14, 22, 255));
    c[ImGuiCol_SliderGrab] = V(col::accent);
    c[ImGuiCol_SliderGrabActive] = V(col::blue);
    c[ImGuiCol_Header] = V(Alpha(col::accent, 0.2f));
    c[ImGuiCol_HeaderHovered] = V(Alpha(col::accent, 0.3f));
    c[ImGuiCol_HeaderActive] = V(Alpha(col::accent, 0.4f));
    c[ImGuiCol_CheckMark] = V(col::accent);
    c[ImGuiCol_ScrollbarBg] = V(0);
    c[ImGuiCol_ScrollbarGrab] = V(col::accentDeep);
    c[ImGuiCol_ScrollbarGrabHovered] = V(col::accent);
    c[ImGuiCol_Button] = V(col::cardHi);
    c[ImGuiCol_ButtonHovered] = V(col::hover);
    c[ImGuiCol_ButtonActive] = V(col::accent);
    c[ImGuiCol_TableBorderLight] = V(col::line);
    c[ImGuiCol_TableBorderStrong] = V(col::line);
    c[ImGuiCol_TableRowBgAlt] = V(IM_COL32(255, 255, 255, 6));
    c[ImGuiCol_Separator] = V(col::line);
    c[ImGuiCol_NavCursor] = V(col::blue);
    c[ImGuiCol_TextSelectedBg] = V(Alpha(col::accent, 0.35f));
    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;

    if (SDL_Renderer* r = SDL_GetRenderer(window)) {
        if (SDL_Surface* bmp = SDL_LoadBMP_IO(SDL_IOFromConstMem(kMarkBmp, kMarkBmpSize), true)) {
            g_mark = SDL_CreateTextureFromSurface(r, bmp);
            if (g_mark) SDL_SetTextureBlendMode(g_mark, SDL_BLENDMODE_BLEND);
            SDL_DestroySurface(bmp);
        }
    }
    p_->Load();
    int n = 0;
    if (SDL_JoystickID* ids = SDL_GetJoysticks(&n)) {
        for (int i = 0; i < n; ++i) p_->AddDevice(ids[i]);
        SDL_free(ids);
    }
}

void App::Event(const SDL_Event& e)
{
    if (e.type == SDL_EVENT_JOYSTICK_ADDED) p_->AddDevice(e.jdevice.which);
    else if (e.type == SDL_EVENT_JOYSTICK_REMOVED) p_->RemoveDevice(e.jdevice.which);
}

void App::Frame() { p_->Frame(); }
void App::JustUpdated() { p_->justUpdated = true; }
bool App::WantsQuit() const { return p_->wantsQuit; }
void App::SetPage(int page) { p_->page = Impl::Page(std::clamp(page, 0, int(Impl::PAGE_COUNT) - 1)); }
