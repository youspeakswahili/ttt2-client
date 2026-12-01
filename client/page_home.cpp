// TTT2 Client - HOME: the game's state and the way in (play, online, practice), and what still needs doing.
#include "app_impl.h"

#include <cmath>
#include <cstdio>

using namespace ui;

void App::Impl::PageHome()
{
    // the hero: an angled panel with heavy red blades sweeping through it
    const float bw = ImGui::GetContentRegionAvail().x, bh = 300;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float t = Time(), cut = 40;
    const ImVec2 e = { p.x + bw, p.y + bh };
    d->PushClipRect(p, e, true);
    d->AddRectFilledMultiColor(p, e, IM_COL32(26, 6, 10, 240), IM_COL32(70, 6, 18, 240), IM_COL32(30, 4, 10, 240), IM_COL32(8, 3, 5, 240));
    for (int i = 0; i < 9; ++i) {
        const float x = p.x + bw * 0.42f + float(i) * 70.f + std::fmod(t * 14.f, 70.f), k = 150.f, wdt = i % 3 == 0 ? 34.f : 14.f;
        Para(d, { x, p.y }, { x + k + wdt, e.y }, k, Alpha(i % 3 == 0 ? col::accent : col::glow, 0.10f + 0.03f * float(i % 4)));
    }
    // a huge word behind, leaning, half lit
    SlantText(d, F.heavy, 230.f, { p.x + bw * 0.46f, p.y - 30 }, IM_COL32(255, 40, 60, 22), "TAG", 0.22f);
    d->AddRectFilledMultiColor(p, { p.x + bw * 0.65f, e.y }, IM_COL32(10, 3, 5, 235), IM_COL32(10, 3, 5, 0), IM_COL32(10, 3, 5, 0), IM_COL32(10, 3, 5, 235));
    d->PopClipRect();
    // the frame: cut top-right and bottom-left corners, red edges
    d->AddTriangleFilled({ e.x - cut, p.y }, { e.x + 1, p.y - 1 }, { e.x + 1, p.y + cut }, col::bg);
    d->AddTriangleFilled({ p.x - 1, e.y - cut }, { p.x + cut, e.y + 1 }, { p.x - 1, e.y + 1 }, col::bg);
    d->AddLine({ e.x - cut, p.y }, { e.x, p.y + cut }, col::accent, 2.f);
    d->AddLine({ p.x, e.y - cut }, { p.x + cut, e.y }, col::accent, 2.f);
    d->AddRectFilledMultiColor(p, { p.x + bw * 0.6f, p.y + 3 }, col::glow, Alpha(col::glow, 0.f), Alpha(col::glow, 0.f), col::glow);
    d->AddRectFilledMultiColor({ p.x + bw * 0.4f, e.y - 2 }, { e.x - cut, e.y }, Alpha(col::accent, 0.f), col::accent, col::accent, Alpha(col::accent, 0.f));

    ImGui::SetCursorScreenPos({ p.x + 36, p.y + 30 });
    ImGui::BeginGroup();
    if (!installed) Tag("SETUP NEEDED", col::amber);
    else if (gameRunning) Tag("IN GAME", col::blue);
    else if (buildOutdated) Tag("UPDATE READY", col::accent);
    else Tag("READY", col::green);
    Gap(2);
    {
        const ImVec2 q = ImGui::GetCursorScreenPos();
        const float pulse = 0.5f + 0.5f * std::sin(Time() * 2.f);
        for (int g = 3; g >= 1; --g)
            SlantText(d, F.heavy, 96.f, { q.x - float(g) * 2.f, q.y }, Alpha(col::glow, (0.10f + 0.08f * pulse) / float(g)), "FIGHT", 0.22f);
        SlantText(d, F.heavy, 96.f, q, col::text, "FIGHT", 0.22f);
        ImGui::Dummy({ 10, 92 });
    }
    Text(F.body, 14.f, col::dim, installed ? ("Installed in " + installDir).c_str() : "Build the game on this PC from your own disc image to start (10 to 30 minutes, once).");
    Gap(16);
    if (!installed) {
        if (BigButton("SET UP THE GAME", { 300, 54 })) page = SETUP;
    } else {
        if (BigButton(gameRunning ? "RUNNING" : "PLAY", { 220, 54 }, !gameRunning)) LaunchGame();
        ImGui::SameLine(0, 14);
        if (BigButton("ONLINE", { 200, 54 }, true, col::red)) page = ONLINE;
    }
    if (!launchNote.empty()) { Gap(4); Small(col::amber, launchNote.c_str()); }
    ImGui::EndGroup();
    ImGui::SetCursorScreenPos({ p.x, p.y + bh + 18 });

    // left: what's ready; right: online and practice
    const float half = (ImGui::GetContentRegionAvail().x - 18) * 0.5f;
    ImGui::BeginChild("homeleft", { half, 0 }, ImGuiChildFlags_AutoResizeY);
    BeginCard("ready", 0, "Ready check");
    Check(installed, installed ? "Game installed" : "Game not set up", installed ? "Built from your disc image." : "Go to SETUP: you need your disc image and Title Update 3.");
    if (installed && buildOutdated) {
        Check(false, "This client has newer code for the game", "The game is linked with it and its shaders prepared automatically the next time you play, or now:");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 30);
        if (Button(builder.Running() ? "Updating..." : "Update now", { 130, 30 }, !builder.Running() && !gameRunning)) UpdateBuild();
        Gap(4);
    }
    if (builder.Running()) {   // the build and the shaders' preparation, as far as they are (SETUP has the whole log)
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, V(col::accent));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, V(col::cardHi));
        ImGui::ProgressBar(builder.Progress(), { -1, 12 }, "");
        ImGui::PopStyleColor(2);
        Small(col::dim, builder.Status().c_str());
        Gap(4);
    }
    {
        std::string pads;
        for (auto& dv : devices) pads += (pads.empty() ? "" : ", ") + dv.name;
        Check(!devices.empty() || devicesSuspended, devicesSuspended ? "Controllers in use by the game" : devices.empty() ? "No controller connected" : "Controllers connected",
              devicesSuspended ? "" : pads.empty() ? "Plug one in, or play on the keyboard." : pads.c_str());
    }
    {
        static const char* q[] = { "", "720p (original)", "1440p", "4K" };
        const std::string g = std::string("Drawn at ") + q[std::clamp(game.GetInt("Graphics", "Scale", 2), 1, 3)] + ", 60 fps. Change it in SETTINGS.";
        Check(true, "PC graphics", g.c_str());
    }
    {
        const std::string mode = client.Get("voice", "mode", "ptt");
        const std::string vk = VkName(client.GetInt("voice", "key", 0x14));
        const std::string detail = mode == "off" ? std::string("Off. Turn it on in SETTINGS > Voice chat.")
                                 : mode == "open" ? std::string("Open mic in online matches.")
                                                  : "Push to talk: hold " + vk + " in online matches.";
        Check(mode != "off", "Voice chat", detail.c_str());
    }
    EndCard();
    ImGui::EndChild();
    ImGui::SameLine(0, 18);
    ImGui::BeginChild("homeright", { half, 0 }, ImGuiChildFlags_AutoResizeY);
    OnlineSummary();
    Gap();
    BeginCard("homepractice", 0, "Practice", "Your team against a training partner, straight into the fight.");
    {
        auto name = [](int id) { return id < 0 || id == roster::kRandom ? std::string("Random") : std::string(roster::CharacterName(id)); };
        const bool solo = client.Get("picks", "team", "duo") == "solo", osolo = client.Get("practice", "oteam", "duo") == "solo";
        std::string me = name(client.GetInt("picks", "c1", 14)), them = name(client.GetInt("practice", "o1", 13));
        if (!solo) me += " & " + name(client.GetInt("picks", "c2", 42));
        if (!osolo) them += " & " + name(client.GetInt("practice", "o2", 9));
        Text(F.bold, 15.f, col::text, (me + "  vs  " + them).c_str());
        Gap(6);
        if (Button(gameProc ? "Game running" : "Start practice", { 160, 34 }, installed && !gameRunning)) StartPractice();
        ImGui::SameLine(0, 10);
        if (Button("Change", { 100, 34 })) page = PRACTICE;
    }
    EndCard();
    ImGui::EndChild();
    Gap();
    BeginCard("homereplays", 0, "Latest replays");
    ReplaysList(3);
    EndCard();
}

// The account and the queue in a few lines, with the way to the ONLINE page (HOME's right column).
void App::Impl::OnlineSummary()
{
    BeginCard("onlinesum", 0, "Online");
    const Online::View v = online ? online->Snapshot() : Online::View{};
    char t[200];
    if (v.state == Online::LOBBY) {
        std::snprintf(t, sizeof t, "%s  ·  rating %d  ·  %d online now", v.name.c_str(), v.rating, v.online);
        Text(F.bold, 15.f, col::text, t);
    } else if (v.state == Online::QUEUED) {
        Text(F.bold, 15.f, col::accent, "Searching for a match...");
    } else if (v.state == Online::CHECKING || v.state == Online::READY) {
        std::snprintf(t, sizeof t, "Match found: vs %s", v.match.opponent.c_str());
        Text(F.bold, 15.f, col::green, t);
    } else if (v.state == Online::NEED_NAME) {
        Small(col::dim, "Pick your fighter name to play ranked and casual matches.");
    } else {
        Small(v.state == Online::FAILED ? col::amber : col::dim, v.error.empty() ? "Connecting to the server..." : v.error.c_str());
    }
    Gap(6);
    if (Button(v.state == Online::QUEUED ? "See the search" : v.state == Online::LOBBY ? "Find a match" : "Open ONLINE", { 160, 34 })) page = ONLINE;
    EndCard();
}
