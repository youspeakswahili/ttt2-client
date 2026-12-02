// End to end: a local ttt2d and four clients (the real Online code) make friends, set a picture, play a challenge,
// a lobby match and a whole tournament. argv: port, fingerprint, [hold: stay signed in afterwards, for UI screenshots]
#include "../client/online.h"
#include "../client/platform.h"
#include "../client/version.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <sys/stat.h>
#include <thread>

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); ++g_failed; std::exit(1); } } while (0)

static bool Until(const std::function<bool()>& ok, int ms = 6000)
{
    for (int i = 0; i < ms / 20; ++i) {
        if (ok()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}
static const Person* Find(const std::vector<Person>& list, const std::string& name)
{
    for (const Person& p : list) if (p.name == name) return &p;
    return nullptr;
}
// two clients whose match has been proposed: both accept, it starts, the first one wins
static void Play(Online& w, Online& l)
{
    CHECK(Until([&] { return w.Snapshot().state == Online::CHECKING && l.Snapshot().state == Online::CHECKING; }, 8000));
    w.Accept();
    l.Accept();
    CHECK(Until([&] { return w.Snapshot().state == Online::READY && l.Snapshot().state == Online::READY; }, 10000));
    CHECK(w.Snapshot().match.id == l.Snapshot().match.id);
    w.Report(true);
    l.Report(false);
    CHECK(Until([&] { return w.Snapshot().state == Online::LOBBY && l.Snapshot().state == Online::LOBBY; }));
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    ServerConfig cfg;
    cfg.host = "127.0.0.1";
    cfg.port = std::atoi(argv[1]);
    cfg.fingerprint = argv[2];
    const bool hold = argc > 3 && std::string(argv[3]) == "hold";
    const std::string base = "/tmp/social_test";
    std::system(("rm -rf " + base).c_str());
    mkdir(base.c_str(), 0700);
    const char* names[4] = { "Dimi", "Luigi", "Kazumi_Fan", "Heihachi77" };
    std::unique_ptr<Online> c[4];
    for (int i = 0; i < 4; ++i) {
        const std::string d = base + "/" + char('a' + i);
        mkdir(d.c_str(), 0700);
        c[i] = std::make_unique<Online>(cfg, d);
        c[i]->clientVersion = TTT2_CLIENT_VERSION;
        c[i]->Start();
    }
    for (int i = 0; i < 4; ++i) { CHECK(Until([&] { return c[i]->Snapshot().state == Online::NEED_NAME; })); c[i]->Register(names[i]); }
    for (int i = 0; i < 4; ++i) CHECK(Until([&] { return c[i]->Snapshot().state == Online::LOBBY; }));
    Online &a = *c[0], &b = *c[1], &cc = *c[2], &d = *c[3];
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));   // everyone's UDP address reaches the server

    // ---- friends: a request, a yes, who is online
    for (auto& x : c) x->Social();
    a.Friend("add", "luigi");
    CHECK(Until([&] { return Find(b.Snapshot().requests, "Dimi") != nullptr; }));
    CHECK(a.Snapshot().sentRequests.size() == 1 && a.Snapshot().friends.empty());
    b.Friend("accept", "Dimi");
    CHECK(Until([&] { return Find(a.Snapshot().friends, "Luigi") && Find(b.Snapshot().friends, "Dimi"); }));
    CHECK(Find(a.Snapshot().friends, "Luigi")->status == "online");
    a.Friend("add", "Nobody_here");
    CHECK(Until([&] { return !a.Snapshot().socialNote.empty(); }));
    CHECK(a.Snapshot().state == Online::LOBBY);   // an unknown name is a message, not a lost connection
    std::puts("friends: asked, accepted, online");

    // ---- a picture: set by one, in the other's cache byte for byte
    std::vector<uint8_t> pic(Online::kAvatarBytes);
    for (int y = 0; y < 96; ++y)
        for (int x = 0; x < 96; ++x) { uint8_t* p = &pic[size_t(y * 96 + x) * 3]; p[0] = uint8_t(120 + x); p[1] = uint8_t(20 + y / 2); p[2] = uint8_t(40 + (x ^ y)); }
    a.SetAvatar(pic);
    CHECK(Until([&] { return a.Snapshot().avatar.size() == 16; }));
    const std::string hash = a.Snapshot().avatar;
    CHECK(Until([&] { auto v = b.Snapshot(); const Person* p = Find(v.friends, "Dimi"); return p && p->avatar == hash && !b.AvatarFile(hash).empty(); }));
    std::string got;
    CHECK(plat::ReadBinary(b.AvatarFile(hash), got) && got == std::string(pic.begin(), pic.end()));
    a.SetAvatar(std::vector<uint8_t>(100));   // not a picture: not sent at all (the size is checked here), nothing changes
    std::puts("picture: set, fetched, identical");

    // ---- a challenge: accepted, played, in the record against each other
    a.Challenge("Luigi");
    CHECK(Until([&] { return b.Snapshot().challengeFrom == "Dimi"; }));
    b.AnswerChallenge(true);
    CHECK(Until([&] { return a.Snapshot().state == Online::CHECKING; }, 8000));
    CHECK(a.Snapshot().match.mode == "friendly" && a.Snapshot().match.side == "p1");
    const int ratingBefore = a.Snapshot().rating;
    Play(a, b);
    CHECK(a.Snapshot().rating == ratingBefore);   // unrated
    b.Rival(true, "Dimi");
    CHECK(Until([&] { auto v = b.Snapshot(); const Person* p = Find(v.rivals, "Dimi"); return p && p->w == 0 && p->l == 1; }));
    cc.Challenge("Dimi");                          // not friends
    CHECK(Until([&] { return !cc.Snapshot().socialNote.empty(); }));
    std::puts("challenge: played, unrated, counted in the record");

    // ---- a lobby: made, listed, joined by code, the line plays and moves
    a.RoomCreate("lobby", "Friday night fights", false, 4, "winner", 1);
    CHECK(Until([&] { return a.Snapshot().room.in; }));
    const std::string code = a.Snapshot().room.code;
    cc.Rooms();
    CHECK(Until([&] { return cc.Snapshot().rooms.size() == 1 && cc.Snapshot().rooms[0].code == code; }));
    b.RoomJoin(code);
    CHECK(Until([&] { return a.Snapshot().room.members.size() >= 2; }));
    cc.RoomJoin(code);
    CHECK(Until([&] { return a.Snapshot().room.members.size() == 3; }));
    CHECK(Until([&] { auto v = b.Snapshot(); const Person* p = Find(v.friends, "Dimi"); return p && p->status != "online"; }));
    Play(b, a);                                    // the first two in the line: Dimi (host) and Luigi; Luigi wins
    CHECK(Until([&] { auto r = cc.Snapshot().room; return r.last == "Luigi beat Dimi" && r.members.size() == 3 && r.members[0].name == "Luigi" && r.members[2].name == "Dimi"; }));
    a.RoomChat("good games");
    CHECK(Until([&] { auto r = b.Snapshot().room; return !r.chat.empty() && r.chat.back().second == "good games"; }));
    // the next match (Luigi against Kazumi_Fan) is proposed by itself; Kazumi_Fan turns it down and is sat out
    CHECK(Until([&] { return cc.Snapshot().state == Online::CHECKING; }, 8000));
    cc.Decline();
    CHECK(Until([&] { auto r = a.Snapshot().room; for (auto& m : r.members) if (m.name == "Kazumi_Fan") return !m.ready; return false; }, 8000));
    for (Online* x : { &a, &b, &cc }) x->RoomLeave();
    CHECK(Until([&] { return !a.Snapshot().room.in && !b.Snapshot().room.in && !cc.Snapshot().room.in; }));
    CHECK(Until([&] { return b.Snapshot().state == Online::LOBBY && a.Snapshot().state == Online::LOBBY; }, 15000));
    std::puts("lobby: made, joined, played, the line moved, chat, a no-show sat out");

    // ---- a tournament of four: both semi-finals at once, then the final
    a.RoomCreate("tournament", "", false, 4, "", 1);
    CHECK(Until([&] { return a.Snapshot().room.in && a.Snapshot().room.kind == "tournament"; }));
    const std::string tcode = a.Snapshot().room.code;
    size_t joined = 1;
    for (Online* x : { &b, &cc, &d }) {   // one after the other: with equal ratings the seeds are the joining order
        x->RoomJoin(tcode);
        ++joined;
        CHECK(Until([&] { return a.Snapshot().room.members.size() == joined; }));
    }
    b.RoomStart();                                 // not the host: nothing happens
    a.RoomStart();
    CHECK(Until([&] { return d.Snapshot().room.started && d.Snapshot().room.rounds.size() == 2; }));
    // everyone has the same rating here, so the seeds are in joining order: 1 Dimi v 4 Heihachi77, 2 Luigi v 3 Kazumi_Fan
    auto r0 = d.Snapshot().room.rounds[0];
    CHECK(r0.size() == 2 && r0[0].a == "Dimi" && r0[0].b == "Heihachi77" && r0[1].a == "Luigi" && r0[1].b == "Kazumi_Fan");
    std::thread t1([&] { Play(d, a); }), t2([&] { Play(b, cc); });
    t1.join();
    t2.join();
    Play(b, d);                                    // the final
    CHECK(Until([&] { return cc.Snapshot().room.champion == "Luigi"; }));
    auto fin = cc.Snapshot().room.rounds[1][0];
    CHECK(fin.a == "Heihachi77" && fin.b == "Luigi" && fin.winner == "Luigi" && fin.state == "done");
    std::puts("tournament: seeded, semi-finals together, final, champion");

    if (hold) {
        // Left standing for screenshots of the client (tools/shots_social.sh). Dimi: a friend in a match, a request,
        // rivals with a record, a picture - and a place in a tournament whose final is being played. Eddy (in no room)
        // sees the open rooms: that tournament and Lili's lobby. Then Dimi and Eddy sign out here, so the client can
        // sign in as them.
        for (Online* x : { &a, &b, &cc, &d }) x->RoomLeave();
        CHECK(Until([&] { return !a.Snapshot().room.in && !d.Snapshot().room.in; }));
        const std::string dirs[2] = { base + "/e", base + "/f" };
        std::unique_ptr<Online> e[2];
        const char* more[2] = { "Eddy", "Lili" };
        for (int i = 0; i < 2; ++i) {
            mkdir(dirs[i].c_str(), 0700);
            e[i] = std::make_unique<Online>(cfg, dirs[i]);
            e[i]->clientVersion = TTT2_CLIENT_VERSION;
            e[i]->Start();
            CHECK(Until([&] { return e[i]->Snapshot().state == Online::NEED_NAME; }));
            e[i]->Register(more[i]);
            CHECK(Until([&] { return e[i]->Snapshot().state == Online::LOBBY; }));
        }
        e[1]->RoomCreate("lobby", "Friday night fights", false, 6, "winner", 1);
        cc.Friend("add", "Dimi");
        d.Friend("add", "Dimi");
        CHECK(Until([&] { return a.Snapshot().requests.size() == 2; }));
        a.Friend("accept", "Kazumi_Fan");
        a.Rival(true, "Luigi");
        a.Rival(true, "Heihachi77");
        b.RoomCreate("tournament", "Sunday Cup", false, 8, "", 3);
        CHECK(Until([&] { return b.Snapshot().room.in; }));
        const std::string cup = b.Snapshot().room.code;
        size_t n = 1;
        for (Online* x : { &a, &cc, &d }) { x->RoomJoin(cup); ++n; CHECK(Until([&] { return b.Snapshot().room.members.size() == n; })); }
        b.RoomChat("first to two, good luck");
        cc.RoomChat("glhf");
        b.RoomStart();   // seeds: 1 Luigi v 4 Heihachi77, 2 Dimi v 3 Kazumi_Fan
        std::thread s1([&] { Play(b, d); Play(b, d); }), s2([&] { Play(cc, a); Play(a, cc); Play(cc, a); });
        s1.join();
        s2.join();
        // the final is proposed and accepted, and left in play
        CHECK(Until([&] { return b.Snapshot().state == Online::CHECKING && cc.Snapshot().state == Online::CHECKING; }, 8000));
        b.Accept();
        cc.Accept();
        CHECK(Until([&] { return b.Snapshot().state == Online::READY; }, 10000));
        c[0]->Stop();
        e[0]->Stop();
        std::puts("holding");
        std::this_thread::sleep_for(std::chrono::seconds(std::atoi(argc > 4 ? argv[4] : "120")));
        for (auto& x : e) x->Stop();
    }
    for (auto& x : c) x->Stop();
    std::puts(g_failed ? "FAILED" : "social test passed");
    return g_failed ? 1 : 0;
}
