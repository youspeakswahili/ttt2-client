// TTT2 Client - a clip of a replay, as an MP4 file. A replay is the fight's keys: the game plays the very same
// fight again and writes its frames and sound (the game's ttt2_clip.cpp; the encoders are Windows' own, the
// graphics card's first). This is the panel that chooses what, and follows the run.
//
// The three presets, and why:
//   BEST   the game's own internal resolution (1440p at "2x"), HEVC where the graphics card has an encoder for it
//          (the same picture at about two thirds of the bits), else H.264. 0.18 bits a pixel at 60 fps as H.264:
//          40 Mbit/s at 1440p - for editing, for an archive, for YouTube (which re-encodes whatever it gets).
//   HIGH   1080p, H.264 at 16 Mbit/s: plays on anything, 2 MB a second.
//   SHARE  720p, H.264, the bitrate worked out from the clip's length so the file fits a size (10, 25 or 50 MB:
//          what chat apps take). Under 1.5 Mbit/s a 60 fps fight falls apart, so a clip too long for the size is
//          said to be, not written badly.
// Sound: AAC, 192 kbit/s (128 in SHARE), at full level whatever the game's volume is set to.
#include "app_impl.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

using namespace ui;

namespace {
// how many steps (60 a second) a replay file holds: the first fighter's count after its "data" line
int ReplaySteps(const std::string& path)
{
    std::string t;
    if (!plat::ReadBinary(path, t)) return 0;
    const size_t at = t.find("\ndata\n");
    if (at == std::string::npos || at + 10 > t.size()) return 0;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(t.data()) + at + 6;
    const uint32_t le = p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24, be = uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3];
    const uint32_t most = uint32_t((t.size() - at - 6) / 4);
    const uint32_t n = le && le <= most ? le : be && be <= most ? be : 0;
    return int(std::min<uint32_t>(n, 60 * 60 * 30));
}
std::string Clock(float s)
{
    char t[24];
    std::snprintf(t, sizeof t, "%d:%04.1f", int(s) / 60, std::fmod(s, 60.f));
    return t;
}
} // namespace

// what the chosen preset comes to, for this clip's length
App::Impl::ClipPlan App::Impl::PlanClip() const
{
    ClipPlan p;
    const int scale = std::clamp(game.GetInt("Graphics", "Scale", 2), 1, 4);
    const int srcW = 1280 * scale, srcH = 720 * scale;
    const float secs = std::max(1.f, clipTo - clipFrom);
    static const int shareMb[3] = { 10, 25, 50 };
    if (clipPreset == 0) {
        p.w = srcW; p.h = srcH; p.codec = 0; p.audioKbps = 192;
        p.kbps = int(double(srcW) * srcH * 60 * 0.18 / 1000);
        p.label = std::to_string(srcH) + "p, HEVC or H.264";
    } else if (clipPreset == 1) {
        p.w = std::min(srcW, 1920); p.h = std::min(srcH, 1080); p.codec = 1; p.audioKbps = 192;
        p.kbps = p.h >= 1080 ? 16000 : 9000;
        p.label = std::to_string(p.h) + "p, H.264";
    } else {
        p.w = 1280; p.h = 720; p.codec = 1; p.audioKbps = 128;
        const double total = shareMb[std::clamp(clipShare, 0, 2)] * 8192.0 * 0.97 / secs;   // kbit/s the size allows (3% for the container)
        p.kbps = int(std::clamp(total - p.audioKbps, 0.0, 9000.0));
        p.tooLong = p.kbps < 1500;
        p.label = "720p, H.264, to fit " + std::to_string(shareMb[std::clamp(clipShare, 0, 2)]) + " MB";
    }
    // (BEST as HEVC is written at 65% of this by the game's side: the estimate is the larger, H.264 one)
    p.megabytes = float((p.kbps + p.audioKbps) * secs / 8192.0);
    return p;
}

void App::Impl::OpenClipPanel(const std::string& replay, const std::string& title)
{
    clipFor = replay;
    clipTitle = title;
    clipSecs = float(ReplaySteps(replay)) / 60.f;
    clipFrom = 0;
    clipTo = clipSecs;
    clipState.clear();
    clipError.clear();
}

void App::Impl::StartClip()
{
    if (gameProc || gameRunning) { Note("Close the game first."); return; }
    const ClipPlan p = PlanClip();
    const std::string dir = plat::JoinPath(plat::VideosDir(), "TTT2 Clips");
    plat::MakeDir(dir);
    char stamp[40] = "clip";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* tm = std::localtime(&now)) std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M.%S", tm);
    std::string name = clipTitle;
    for (char& c : name) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' ')) c = '_';
    clipOut = plat::JoinPath(dir, name + " " + stamp + ".mp4");
    clipProgress = plat::JoinPath(plat::TempDir(), "clip_progress.txt");
    plat::DeleteFileAt(clipProgress);
    Env env = CommonEnv();
    char from[24], to[24];
    std::snprintf(from, sizeof from, "%.2f", clipFrom);
    std::snprintf(to, sizeof to, "%.2f", clipTo >= clipSecs - 0.05f ? 0.f : clipTo);   // (to its end: the fight's own, whatever comes after the last key)
    env.insert(env.end(), { { "TTT2_BOOT", "versus" }, { "TTT2_REPLAY", clipFor }, { "TTT2_CLIP_OUT", clipOut }, { "TTT2_CLIP_FROM", from }, { "TTT2_CLIP_TO", to },
                            { "TTT2_CLIP_W", std::to_string(p.w) }, { "TTT2_CLIP_H", std::to_string(p.h) }, { "TTT2_CLIP_KBPS", std::to_string(p.kbps) },
                            { "TTT2_CLIP_AUDIO_KBPS", std::to_string(p.audioKbps) }, { "TTT2_CLIP_CODEC", std::to_string(p.codec) },
                            { "TTT2_CLIP_HUD", clipHud ? "1" : "0" }, { "TTT2_CLIP_PROGRESS", clipProgress } });
    clipState = "starting";
    clipError.clear();
    clipFrames = clipTotal = 0;
    clipRunning = Launch(env, gameProc, launchNote);
    if (!clipRunning) { clipState = "failed"; clipError = launchNote; }
}

// the run's progress file, and its end
void App::Impl::TickClip()
{
    if (!clipRunning) return;
    std::string t;
    if (plat::ReadText(clipProgress, t)) {
        size_t at = 0;
        while (at < t.size()) {
            size_t nl = t.find('\n', at);
            if (nl == std::string::npos) nl = t.size();
            const std::string line = t.substr(at, nl - at);
            const size_t eq = line.find('=');
            if (eq != std::string::npos) {
                const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if (k == "state") clipState = v;
                else if (k == "frames") clipFrames = std::atoi(v.c_str());
                else if (k == "total") clipTotal = std::atoi(v.c_str());
                else if (k == "codec") clipCodec = v;
                else if (k == "error") clipError = v;
            }
            at = nl + 1;
        }
    }
    if (!gameProc) {   // the game has gone: done, failed, or closed by hand before the end
        clipRunning = false;
        if (clipState != "done" && clipState != "failed") { clipState = "failed"; if (clipError.empty()) clipError = "The game was closed before the clip was finished."; }
        if (clipState == "done") Note("Clip written.");
    }
}

void App::Impl::ClipPanel()
{
    TickClip();
    if (clipFor.empty()) return;
    BeginCard("clip", 0, "Make a clip", clipTitle.c_str());
    const float ctl = 440;
    char t[260];
    if (clipRunning || clipState == "done" || clipState == "failed") {
        if (clipRunning) {
            const int total = clipTotal > 0 ? clipTotal : int((clipTo - clipFrom) * 60);
            const float frac = clipState == "recording" && total > 0 ? std::min(1.f, float(clipFrames) / float(total)) : 0.f;
            Text(F.bold, 16.f, col::text, clipState == "recording" ? "Writing the clip..." : "The game is playing the replay up to the clip's start...");
            Gap(4);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, V(col::accent));
            ImGui::ProgressBar(frac, { ImGui::GetContentRegionAvail().x, 14 }, "");
            ImGui::PopStyleColor();
            std::snprintf(t, sizeof t, "%s of %s%s%s", Clock(float(clipFrames) / 60.f).c_str(), Clock(float(total) / 60.f).c_str(), clipCodec.empty() ? "" : "   ·   ", clipCodec.c_str());
            Small(col::dim, t);
            Small(col::faint, "Leave the game's window alone until it closes by itself: every frame of the fight goes into the file.");
        } else if (clipState == "done") {
            Text(F.bold, 16.f, col::green, "Clip written");
            Small(col::dim, clipOut.c_str());
            Gap(6);
            if (Button("Show it in its folder", { 200, 32 })) plat::OpenFolder(plat::JoinPath(plat::VideosDir(), "TTT2 Clips"));
            ImGui::SameLine(0, 8);
            if (Button("Another clip of this fight", { 230, 32 })) clipState.clear();
            ImGui::SameLine(0, 8);
            if (Button("Close", { 90, 32 })) clipFor.clear();
        } else {
            Text(F.bold, 16.f, col::red, "The clip was not written");
            Small(col::amber, clipError.empty() ? "The game ended without saying why." : clipError.c_str());
            Gap(6);
            if (Button("Try again", { 120, 32 })) clipState.clear();
            ImGui::SameLine(0, 8);
            if (Button("Close", { 90, 32 })) clipFor.clear();
        }
        EndCard();
        Gap();
        return;
    }
    if (clipSecs < 2) {
        Small(col::amber, "This replay could not be read.");
        if (Button("Close", { 90, 32 })) clipFor.clear();
        EndCard();
        Gap();
        return;
    }
    // ---- which part
    std::snprintf(t, sizeof t, "From %s to %s of %s. The fight's clock starts at its first frame after loading: the intros come first.",
                  Clock(clipFrom).c_str(), Clock(clipTo).c_str(), Clock(clipSecs).c_str());
    RowLabel("Which part", t, ctl);
    ImGui::SetNextItemWidth(ctl);
    ImGui::DragFloatRange2("##range", &clipFrom, &clipTo, 0.25f, 0.f, clipSecs, "from %.1f s", "to %.1f s", ImGuiSliderFlags_AlwaysClamp);
    clipFrom = std::clamp(clipFrom, 0.f, std::max(0.f, clipSecs - 1.f));
    clipTo = std::clamp(clipTo, clipFrom + 1.f, clipSecs);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ctl);
    if (Button("Whole fight", { 130, 28 })) { clipFrom = 0; clipTo = clipSecs; }
    ImGui::SameLine(0, 6);
    if (Button("Last 30 s", { 110, 28 })) { clipTo = clipSecs; clipFrom = std::max(0.f, clipSecs - 30.f); }
    ImGui::SameLine(0, 6);
    if (Button("Last 15 s", { 110, 28 })) { clipTo = clipSecs; clipFrom = std::max(0.f, clipSecs - 15.f); }
    Divider();
    // ---- quality
    static const char* presets[] = { "Best", "High", "Share" };
    RowLabel("Quality", clipPreset == 0 ? "The game's full picture, the best encoder your graphics card has. For editing, archives and YouTube."
                      : clipPreset == 1 ? "1080p, plays on everything. About 2 MB a second."
                                        : "720p, sized to fit what chat apps take.", ctl);
    Segmented("clipq", &clipPreset, presets, 3, ctl);
    if (clipPreset == 2) {
        static const char* sizes[] = { "10 MB", "25 MB", "50 MB" };
        Gap(4);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ctl);
        Segmented("clipmb", &clipShare, sizes, 3, ctl);
    }
    Divider();
    RowLabel("HUD", "Off: the fight without health bars, timer and names.", ctl);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 54);
    Toggle("cliphud", &clipHud);
    Gap(8);
    const ClipPlan p = PlanClip();
    std::snprintf(t, sizeof t, "%s   ·   %s   ·   about %.0f MB   ·   60 frames a second, every one of the fight's", p.label.c_str(), Clock(clipTo - clipFrom).c_str(), p.megabytes);
    Text(F.bold, 13.5f, col::accent, t);
    if (p.tooLong) Small(col::amber, "Too long for that size: at this length the picture would break up. Choose a larger size or a shorter part.");
    Gap(6);
    if (BigButton("MAKE THE CLIP", { 260, 46 }, installed && !gameRunning && !p.tooLong)) StartClip();
    ImGui::SameLine(0, 10);
    if (Button("Cancel", { 100, 46 })) clipFor.clear();
    if (gameRunning) { ImGui::SameLine(0, 12); Small(col::amber, "Close the game first."); }
    Small(col::faint, "The game opens, runs the replay quickly up to the part you chose, plays that part once at normal speed while it is written, and closes.");
    EndCard();
    Gap();
}
