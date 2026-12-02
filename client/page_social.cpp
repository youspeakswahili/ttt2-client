// TTT2 Client - ONLINE's other tabs: LOBBIES (player-made rooms and tournaments) and FRIENDS (friends, rivals, your
// picture, challenges). What the server says is in Online::View (online.h); every button here sends one message.
#include "app_impl.h"
#include "sfx.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace ui;

// ---------------------------------------------------------------- pictures
// A player's picture by its hash: a texture made from the cache file once it has come (96x96 R,G,B).
SDL_Texture* App::Impl::AvatarTex(const std::string& hash)
{
    if (hash.empty() || !online) return nullptr;
    auto it = avatarTex.find(hash);
    if (it != avatarTex.end() && (it->second || avatarTried[hash] == avatarsSeen)) return it->second;
    avatarTried[hash] = avatarsSeen;
    SDL_Texture* tex = nullptr;
    std::string rgb;
    const std::string file = online->AvatarFile(hash);
    if (!file.empty() && plat::ReadBinary(file, rgb) && rgb.size() == size_t(Online::kAvatarBytes)) {
        if (SDL_Renderer* r = SDL_GetRenderer(window)) {
            tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, Online::kAvatarSide, Online::kAvatarSide);
            if (tex) { SDL_UpdateTexture(tex, nullptr, rgb.data(), Online::kAvatarSide * 3); SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR); }
        }
    }
    avatarTex[hash] = tex;
    return tex;
}
// The picture (or the name's first letter on a tile) at the cursor, size x size.
void App::Impl::Avatar(const std::string& name, const std::string& hash, float size)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos(), e = { p.x + size, p.y + size };
    if (SDL_Texture* t = AvatarTex(hash)) {
        d->AddImageRounded(ImTextureRef(ImTextureID(reinterpret_cast<intptr_t>(t))), p, e, { 0, 0 }, { 1, 1 }, IM_COL32_WHITE, size * 0.18f);
    } else {
        unsigned h = 2166136261u;
        for (char c : name) h = (h ^ uint8_t(c)) * 16777619u;
        const ImU32 tile = IM_COL32(60 + h % 90, 14 + (h >> 8) % 30, 22 + (h >> 16) % 40, 255);
        d->AddRectFilled(p, e, tile, size * 0.18f);
        const char letter[2] = { name.empty() ? '?' : char(std::toupper(uint8_t(name[0]))), 0 };
        const float fs = size * 0.6f;
        const ImVec2 ts = F.heavy->CalcTextSizeA(fs, 1000, 0, letter);
        d->AddText(F.heavy, fs, { p.x + (size - ts.x) * 0.5f, p.y + (size - ts.y) * 0.5f }, col::ink, letter);
    }
    d->AddRect(p, e, col::line, size * 0.18f);
    ImGui::Dummy({ size, size });
}

namespace {
const char* StatusWord(const std::string& s)
{
    return s == "online" ? "Online" : s == "queued" ? "Searching" : s == "playing" ? "In a match" : s == "lobby" ? "In a lobby" : "Offline";
}
ImU32 StatusColor(const std::string& s) { return s == "offline" ? col::faint : s == "playing" ? col::amber : col::green; }
const char* ModeWord(const std::string& rule) { return rule == "rotate" ? "Everyone rotates" : "Winner stays on"; }
} // namespace

// ---------------------------------------------------------------- a challenge from a friend (any ONLINE tab)
void App::Impl::ChallengeBanner(const Online::View& v)
{
    if (v.challengeFrom.empty()) return;
    BeginCard("challenge");
    char t[160];
    const int left = int((v.challengeDeadlineMs > net::NowMs() ? v.challengeDeadlineMs - net::NowMs() : 0) / 1000);
    std::snprintf(t, sizeof t, "%s challenges you", v.challengeFrom.c_str());
    Text(F.heavy, 24.f, col::text, t);
    std::snprintf(t, sizeof t, "A friendly match, unrated. %d s to answer.", left);
    Small(col::dim, t);
    Gap(6);
    if (BigButton("ACCEPT", { 180, 44 }, installed && !gameRunning, col::green)) online->AnswerChallenge(true);
    ImGui::SameLine(0, 10);
    if (Button("Not now", { 120, 44 })) online->AnswerChallenge(false);
    EndCard();
    Gap();
}

// ---------------------------------------------------------------- FRIENDS
void App::Impl::PersonRow(const Person& p, int kind, bool free)
{
    // kind: 0 friend, 1 request to me, 2 rival, 3 suggested rival
    ImGui::PushID(p.name.c_str());
    ImGui::PushID(kind);
    const float rowY = ImGui::GetCursorPosY();
    Avatar(p.name, p.avatar, 44);
    ImGui::SameLine(0, 12);
    ImGui::BeginGroup();
    Text(F.bold, 16.f, col::text, p.name.c_str());
    char t[200];
    if (p.w + p.l > 0) std::snprintf(t, sizeof t, "%s   ·   rating %d   ·   you %d - %d them", StatusWord(p.status), p.rating, p.w, p.l);
    else std::snprintf(t, sizeof t, "%s   ·   rating %d", StatusWord(p.status), p.rating);
    Text(F.body, 13.f, StatusColor(p.status), t);
    ImGui::EndGroup();
    const float right = ImGui::GetWindowContentRegionMax().x;
    // every button placed on its own: fromRight is its left edge, measured from the card's right edge
    auto at = [&](float fromRight) { ImGui::SameLine(); ImGui::SetCursorPos({ right - fromRight, rowY + 6 }); };
    if (kind == 0) {
        at(332);
        if (Button("Challenge", { 110, 32 }, free && p.status == "online" && installed && !gameRunning)) online->Challenge(p.name);
        at(216);
        if (Button(p.room.empty() ? "No lobby" : "Join lobby", { 110, 32 }, free && !p.room.empty())) online->RoomJoin(p.room);
        at(100);
        if (Button("Remove", { 94, 32 })) online->Friend("remove", p.name);
    } else if (kind == 1) {
        at(212);
        if (Button("Accept", { 100, 32 })) online->Friend("accept", p.name);
        at(106);
        if (Button("Decline", { 100, 32 })) online->Friend("decline", p.name);
    } else if (kind == 2) {
        at(100);
        if (Button("Remove", { 94, 32 })) online->Rival(false, p.name);
    } else {
        at(140);
        if (Button("Make rival", { 134, 32 })) online->Rival(true, p.name);
    }
    ImGui::SetCursorPosY(rowY + 52);
    ImGui::Dummy({ 0, 0 });
    ImGui::PopID();
    ImGui::PopID();
}

void App::Impl::OnlineFriends(const Online::View& v)
{
    const double now = SDL_GetTicks() / 1000.0;
    if (now - socialAskedAt > 30) { online->Social(); socialAskedAt = now; }
    const bool free = v.state == Online::LOBBY && !v.room.in;
    if (!v.socialNote.empty()) { Small(col::amber, v.socialNote.c_str()); Gap(6); }

    // ---- your picture, and adding people
    BeginCard("me2", 0, "You");
    Avatar(v.name, v.avatar, 96);
    ImGui::SameLine(0, 18);
    ImGui::BeginGroup();
    Text(F.heavy, 26.f, col::text, v.name.c_str());
    Small(col::dim, "Your picture is shown to your friends, in lobbies and in tournaments. Any image file works: it is cut square and made 96 x 96.");
    Gap(4);
    if (Button("Choose a picture", { 170, 32 })) Pick(&pickedAvatar, false, false);
    if (!v.avatar.empty()) { ImGui::SameLine(0, 8); if (Button("Remove it", { 110, 32 })) online->SetAvatar({}); }
    ImGui::EndGroup();
    if (!pickedAvatar.empty()) {
        std::vector<uint8_t> rgb;
        if (plat::LoadImageRGB(pickedAvatar, Online::kAvatarSide, rgb) && rgb.size() == size_t(Online::kAvatarBytes)) online->SetAvatar(rgb);
        else Note("That file could not be read as a picture.");
        pickedAvatar.clear();
    }
    Divider();
    RowLabel("Add a friend or a rival", "By their name on the server. A friend has to say yes; a rival is your own list of people to beat.", 440);
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##addname", "Their name", addNameBuf, sizeof addNameBuf);
    const bool okName = std::strlen(addNameBuf) >= 3;
    ImGui::SameLine(0, 8);
    if (Button("Add friend", { 110, 32 }, okName)) { online->Friend("add", addNameBuf); addNameBuf[0] = 0; }
    ImGui::SameLine(0, 6);
    if (Button("Add rival", { 110, 32 }, okName)) { online->Rival(true, addNameBuf); addNameBuf[0] = 0; }
    if (!v.sentRequests.empty()) {
        std::string s = "Waiting for an answer from: ";
        for (size_t i = 0; i < v.sentRequests.size(); ++i) s += (i ? ", " : "") + v.sentRequests[i];
        Gap(4);
        Small(col::faint, s.c_str());
    }
    EndCard();
    Gap();

    if (!v.requests.empty()) {
        BeginCard("requests", 0, "They want to be your friend");
        for (const Person& p : v.requests) PersonRow(p, 1, free);
        EndCard();
        Gap();
    }
    BeginCard("friends", 0, "Friends", v.friends.empty() ? "Nobody yet. Add someone by name, or play a few matches: the players you meet most are suggested as rivals below." : nullptr);
    for (const Person& p : v.friends) PersonRow(p, 0, free);
    EndCard();
    Gap();
    BeginCard("rivals", 0, "Rivals", "Your record against each of them, every mode counted.");
    for (const Person& p : v.rivals) PersonRow(p, 2, free);
    if (!v.suggested.empty()) {
        if (!v.rivals.empty()) Divider();
        Small(col::faint, "You have met these players most:");
        Gap(4);
        for (const Person& p : v.suggested) PersonRow(p, 3, free);
    }
    EndCard();
}

// ---------------------------------------------------------------- LOBBIES
void App::Impl::Bracket(const RoomView& r)
{
    // rounds left to right; a match is two name lines in a box, the winner's bright
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float colW = 200, boxW = 176, boxH = 46, unit = 58;
    const size_t first = r.rounds.empty() ? 0 : r.rounds[0].size();
    for (size_t ri = 0; ri < r.rounds.size(); ++ri) {
        const float step = unit * float(size_t(1) << ri);
        const char* title = ri + 1 == r.rounds.size() ? "FINAL" : ri + 2 == r.rounds.size() ? "SEMI-FINALS" : ri == 0 ? "ROUND 1" : "ROUND";
        d->AddText(F.bold, 12.f, { o.x + float(ri) * colW, o.y }, col::faint, title);
        for (size_t i = 0; i < r.rounds[ri].size(); ++i) {
            const BracketMatch& m = r.rounds[ri][i];
            const ImVec2 a = { o.x + float(ri) * colW, o.y + 22 + float(i) * step + (step - unit) * 0.5f }, b = { a.x + boxW, a.y + boxH };
            const bool live = m.state == "playing";
            d->AddRectFilled(a, b, live ? col::cardHi : col::card, 5);
            d->AddRect(a, b, live ? col::accent : col::line, 5);
            auto line = [&](const std::string& name, int score, float y, bool won, bool lost) {
                const char* shown = name.empty() ? (m.bye ? "-" : "...") : name.c_str();
                d->AddText(won ? F.bold : F.body, 13.5f, { a.x + 8, y }, won ? col::text : lost ? col::faint : col::dim, shown);
                if (r.bo > 1 && !m.bye && !name.empty()) {
                    char s[8];
                    std::snprintf(s, sizeof s, "%d", score);
                    d->AddText(F.bold, 13.5f, { b.x - 16, y }, won ? col::accent : col::faint, s);
                }
            };
            const bool done = !m.winner.empty();
            line(m.a, m.score[0], a.y + 5, done && m.winner == m.a, done && m.winner != m.a);
            line(m.b, m.score[1], a.y + 25, done && m.winner == m.b, done && m.winner != m.b);
            if (ri + 1 < r.rounds.size()) {   // the line on to the next round
                const float midY = (a.y + b.y) * 0.5f, nextY = o.y + 22 + float(i / 2) * step * 2 + (step * 2 - unit) * 0.5f + boxH * 0.5f;
                d->AddLine({ b.x, midY }, { b.x + (colW - boxW) * 0.5f, midY }, col::line);
                d->AddLine({ b.x + (colW - boxW) * 0.5f, midY }, { b.x + (colW - boxW) * 0.5f, nextY }, col::line);
                d->AddLine({ b.x + (colW - boxW) * 0.5f, nextY }, { b.x + (colW - boxW), nextY }, col::line);
            }
        }
    }
    ImGui::Dummy({ float(r.rounds.size()) * colW, 22 + float(first) * unit + 6 });
}

void App::Impl::RoomPage(const Online::View& v)
{
    const RoomView& r = v.room;
    const bool host = r.host == v.name, tournament = r.kind == "tournament";
    char t[240];
    BeginCard("room");
    Text(F.heavy, 30.f, col::text, r.name.c_str());
    std::snprintf(t, sizeof t, "%s   ·   code %s   ·   %d of %d players   ·   %s%s", tournament ? "Tournament" : "Lobby", r.code.c_str(), int(r.members.size()), r.size,
                  tournament ? (r.bo == 3 ? "first to 2" : "single game") : ModeWord(r.rule), r.priv ? "   ·   private" : "");
    if (r.hardcore) { ImGui::SameLine(0, 12); Pill("HARDCORE", col::accent); }
    Text(F.bold, 14.f, col::accent, t);
    Small(col::dim, tournament ? "Single elimination, seeded by rating. Your match starts by itself when it is your turn: stay in this lobby."
                               : "The two at the front of the line play; the next match starts by itself. Share the code to invite people.");
    if (!r.champion.empty()) { Gap(4); std::snprintf(t, sizeof t, "%s wins the tournament", r.champion.c_str()); Text(F.heavy, 22.f, col::green, t); }
    else if (!r.playing[0].empty()) { Gap(4); std::snprintf(t, sizeof t, "Now playing: %s vs %s", r.playing[0].c_str(), r.playing[1].c_str()); Text(F.bold, 15.f, col::text, t); }
    if (!r.last.empty() && r.champion.empty()) Small(col::faint, r.last.c_str());
    Gap(8);
    if (Button("Copy the code", { 140, 32 })) { SDL_SetClipboardText(r.code.c_str()); Note("Lobby code copied."); }
    ImGui::SameLine(0, 8);
    if (Button("Leave", { 100, 32 })) online->RoomLeave();
    if (tournament && host && !r.started) {
        ImGui::SameLine(0, 8);
        if (BigButton("START THE TOURNAMENT", { 280, 32 }, r.members.size() >= 3)) online->RoomStart();
        if (r.members.size() < 3) { ImGui::SameLine(0, 10); Small(col::amber, "Three players or more."); }
    }
    EndCard();
    Gap();

    if (tournament && r.started) {
        BeginCard("bracket", 0, "Bracket");
        ImGui::BeginChild("bracketScroll", { 0, std::min(430.f, 40 + 58.f * float(r.rounds.empty() ? 1 : r.rounds[0].size())) }, 0, ImGuiWindowFlags_HorizontalScrollbar);
        Bracket(r);
        ImGui::EndChild();
        EndCard();
        Gap();
    }

    BeginCard("line", 0, tournament ? "Players" : "The line");
    int place = 0;
    for (const RoomMember& m : r.members) {
        ImGui::PushID(m.name.c_str());
        const float rowY = ImGui::GetCursorPosY();
        ++place;
        std::snprintf(t, sizeof t, "%d", tournament && m.seed ? m.seed : place);
        ImGui::SetCursorPosY(rowY + 10);
        Text(F.heavy, 18.f, col::faint, t);
        ImGui::SameLine(34);
        ImGui::SetCursorPosY(rowY);
        Avatar(m.name, m.avatar, 40);
        ImGui::SameLine(0, 12);
        ImGui::BeginGroup();
        std::snprintf(t, sizeof t, "%s%s", m.name.c_str(), m.name == r.host ? "   (host)" : "");
        Text(F.bold, 15.5f, m.out ? col::faint : col::text, t);
        const char* state = m.out ? "Left" : !m.here ? "Disconnected" : tournament ? (r.started ? "" : "In") : m.ready ? "Ready" : "Not ready";
        if (!tournament && m.streak >= 2) std::snprintf(t, sizeof t, "rating %d   ·   %d wins   ·   %d in a row   ·   %s", m.rating, m.wins, m.streak, state);
        else std::snprintf(t, sizeof t, "rating %d   ·   %d wins   ·   %s", m.rating, m.wins, state);
        Text(F.body, 13.f, m.out || !m.here ? col::faint : m.ready || tournament ? col::green : col::amber, t);
        ImGui::EndGroup();
        const float right = ImGui::GetWindowContentRegionMax().x;
        if (m.name == v.name && !tournament) {
            ImGui::SameLine();
            ImGui::SetCursorPos({ right - 130, rowY + 4 });
            if (Button(m.ready ? "Sit out" : "I'm ready", { 124, 32 })) online->RoomReady(!m.ready);
        } else if (host && m.name != v.name && !(tournament && r.started)) {
            ImGui::SameLine();
            ImGui::SetCursorPos({ right - 100, rowY + 4 });
            if (Button("Kick", { 94, 32 })) online->RoomKick(m.name);
        }
        ImGui::SetCursorPosY(rowY + 48);
        ImGui::Dummy({ 0, 0 });
    ImGui::Dummy({ 0, 0 });
        ImGui::PopID();
    }
    EndCard();
    Gap();

    BeginCard("chat", 0, "Chat");
    for (const auto& [name, text] : r.chat) {
        std::snprintf(t, sizeof t, "%s:", name.c_str());
        Text(F.bold, 13.5f, name == v.name ? col::accent : col::dim, t);
        ImGui::SameLine(0, 8);
        Wrapped(col::text, text.c_str());
    }
    Gap(4);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 100);
    const bool enter = ImGui::InputTextWithHint("##chat", "Say something", chatBuf, sizeof chatBuf, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, 8);
    if ((Button("Send", { 90, 32 }, chatBuf[0] != 0) || enter) && chatBuf[0]) {
        online->RoomChat(chatBuf);
        chatBuf[0] = 0;
        ImGui::SetKeyboardFocusHere(-1);
    }
    EndCard();
}

void App::Impl::OnlineLobbies(const Online::View& v)
{
    if (!v.socialNote.empty()) { Small(col::amber, v.socialNote.c_str()); Gap(6); }
    if (v.room.in) { RoomPage(v); return; }
    const double now = SDL_GetTicks() / 1000.0;
    if (now - roomsAskedAt > 5) { online->Rooms(); roomsAskedAt = now; }
    const bool free = v.state == Online::LOBBY;

    BeginCard("rooms", 0, "Open lobbies and tournaments", v.rooms.empty() ? "None right now. Make one below: it shows up here for everyone on your version." : nullptr);
    char t[240];
    for (const RoomRow& r : v.rooms) {
        ImGui::PushID(r.code.c_str());
        const float rowY = ImGui::GetCursorPosY();
        Text(F.bold, 16.f, col::text, r.name.c_str());
        std::snprintf(t, sizeof t, "%s   ·   %d / %d   ·   host %s   ·   %s%s", r.kind == "tournament" ? "Tournament" : "Lobby", r.players, r.size, r.host.c_str(),
                      r.kind == "tournament" ? (r.bo == 3 ? "first to 2" : "single game") : ModeWord(r.rule), r.started ? "   ·   started" : "");
        Text(F.body, 13.f, col::dim, t);
        ImGui::SameLine();
        ImGui::SetCursorPos({ ImGui::GetWindowContentRegionMax().x - 100, rowY + 4 });
        if (Button("Join", { 94, 32 }, free && !r.started && r.players < r.size)) online->RoomJoin(r.code);
        ImGui::SetCursorPosY(rowY + 48);
        ImGui::Dummy({ 0, 0 });
        ImGui::PopID();
    }
    if (!v.rooms.empty()) Divider();
    RowLabel("Have a code?", "A private lobby is not in the list: its host gives you its five letters.", 300);
    ImGui::SetNextItemWidth(180);
    ImGui::PushFont(F.bold, 18.f);
    const bool enter = ImGui::InputTextWithHint("##code", "ABCDE", codeBuf, sizeof codeBuf, ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopFont();
    ImGui::SameLine(0, 10);
    if ((Button("Join", { 100, 34 }, free && std::strlen(codeBuf) == 5) || (enter && std::strlen(codeBuf) == 5)) && free) online->RoomJoin(codeBuf);
    EndCard();
    Gap();

    BeginCard("make", 0, "Make your own");
    const float ctl = 440;
    static const char* kinds[] = { "Lobby", "Tournament" };
    RowLabel("What", "A lobby is a line of players taking turns. A tournament is a knockout bracket.", ctl);
    Segmented("kind", &newKind, kinds, 2, ctl);
    Divider();
    RowLabel("Name", "Shown in the list. Empty: your name.", ctl);
    ImGui::SetNextItemWidth(ctl);
    ImGui::InputTextWithHint("##roomname", "Friday night fights", roomNameBuf, sizeof roomNameBuf);
    Divider();
    if (newKind == 0) {
        static const char* sizes[] = { "2", "3", "4", "6", "8" };
        static const int sizeOf[] = { 2, 3, 4, 6, 8 };
        static const char* rules[] = { "Winner stays on", "Everyone rotates" };
        RowLabel("Players", "How many fit.", ctl);
        Segmented("lsize", &newSize, sizes, 5, ctl);
        Divider();
        RowLabel("After a match", "Winner stays on: the winner keeps playing until beaten. Everyone rotates: both go to the back of the line.", ctl);
        Segmented("rule", &newRule, rules, 2, ctl);
        Divider();
        RowLabel("Private", "Not in the list: only people with the code can join.", ctl);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 54);
        Toggle("priv", &newPrivate);
        if (kHardcoreShown) {
            Divider();
            RowLabel("Hardcore", "Every match without the HUD and a tenth faster.", ctl);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 54);
            Toggle("hard", &newHardcore);
        }
        Gap(8);
        if (BigButton("MAKE THE LOBBY", { 280, 48 }, free)) online->RoomCreate("lobby", roomNameBuf, newPrivate, sizeOf[std::clamp(newSize, 0, 4)], newRule ? "rotate" : "winner", 1, kHardcoreShown && newHardcore);
    } else {
        static const char* sizes[] = { "4", "8", "16" };
        static const int sizeOf[] = { 4, 8, 16 };
        static const char* bos[] = { "Single game", "First to 2" };
        RowLabel("Places", "Three players are enough to start; empty places become byes for the top seeds.", ctl);
        Segmented("tsize", &newTSize, sizes, 3, ctl);
        Divider();
        RowLabel("Each match", "First to 2: rematch in the game until someone has two wins.", ctl);
        Segmented("bo", &newBo, bos, 2, ctl);
        Divider();
        RowLabel("Private", "Not in the list: only people with the code can join.", ctl);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 54);
        Toggle("privt", &newPrivate);
        if (kHardcoreShown) {
            Divider();
            RowLabel("Hardcore", "Every match without the HUD and a tenth faster.", ctl);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 54);
            Toggle("hardt", &newHardcore);
        }
        Gap(8);
        if (BigButton("MAKE THE TOURNAMENT", { 280, 48 }, free)) online->RoomCreate("tournament", roomNameBuf, newPrivate, sizeOf[std::clamp(newTSize, 0, 2)], "", newBo ? 3 : 1, kHardcoreShown && newHardcore);
    }
    EndCard();
}
