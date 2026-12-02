// TTT2 Client - online play against ttt2d (server/PROTOCOL.md): the account, the queues, and the connection check
// that decides whether two PCs get their match: both punch through to each other over UDP, the relay is tried at
// the same time, and the measured round trip (direct preferred) goes back to the server.
//
// Everything network runs on one thread of its own; the UI reads a snapshot (View) and sends commands.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ServerConfig {
    std::string host = "168.119.229.44";
    int port = 443;
    std::string fingerprint = "05:18:59:27:62:F4:62:BF:09:02:38:28:B8:EF:BD:12:BC:B8:EB:9D:03:2F:26:FC:46:98:CC:45:49:BD:9E:0F";
};

struct BoardRow { int rank = 0; std::string name; int rating = 0, games = 0, wins = 0; };

// What the game needs to play the match (handed over when it starts).
struct MatchInfo {
    std::string id, mode, side;   // side: p1 / p2 (this PC)
    std::string opponent;
    int opponentRating = 0;
    std::string peerAddr;          // the opponent's public UDP address
    std::string relayHost;
    int relayPort = 0;
    std::string relayToken;        // ours
    bool direct = false;
    bool hardcore = false;         // hardcore mode: no HUD, the game a tenth faster (both games are started with it)
    int rtt = 0;
    // The opponent's connection as their client sees it (sent during the connection check; empty / 0 from older clients):
    // 0 unknown, 1 wired, 2 Wi-Fi; their region (Windows' location setting, e.g. "Sweden").
    int opponentConn = 0;
    std::string opponentRegion;
    std::string relayAddr;         // the server's UDP relay, a.b.c.d:port
    int localPort = 0;             // the UDP port the check ran on (the game binds it again)
    uint32_t seed = 0;
};

// Friends, rivals, lobbies and tournaments (server/PROTOCOL.md, the last two sections)
struct Person { std::string name, avatar, status, room; int rating = 0, games = 0, wins = 0, w = 0, l = 0; };
struct RoomRow { std::string code, name, kind, host, rule; int players = 0, size = 0, bo = 1; bool started = false, hardcore = false; };
struct RoomMember { std::string name, avatar; int rating = 0, wins = 0, streak = 0, seed = 0; bool ready = false, here = false, out = false; };
struct BracketMatch { std::string a, b, winner, state, outcome; int score[2] = { 0, 0 }; bool bye = false; };
struct RoomView {
    bool in = false;
    std::string code, name, kind, rule, host, last, champion, playing[2];
    bool priv = false, started = false, hardcore = false;
    int size = 0, bo = 1;
    std::vector<RoomMember> members;
    std::vector<std::pair<std::string, std::string>> chat;   // name, text
    std::vector<std::vector<BracketMatch>> rounds;            // a started tournament's bracket
};

class Online {
public:
    static constexpr int kAvatarSide = 96, kAvatarBytes = kAvatarSide * kAvatarSide * 3;
    enum State { OFFLINE, CONNECTING, NEED_NAME, LOBBY, QUEUED, CHECKING, READY, FAILED };

    struct View {
        State state = OFFLINE;
        std::string error, notice;
        std::string name;
        int rating = 0, games = 0, wins = 0;
        int online = 0, queued = 0, playing = 0;
        std::string queueMode, queueSide;
        uint64_t queueSinceMs = 0;
        MatchInfo match;
        std::string checkStage;     // what the connection check is doing
        // A found match waits for this player to accept it (CHECKING): until acceptDeadlineMs (net::NowMs clock).
        // Not accepted by then counts as declining: out of the queue.
        bool accepted = false;
        uint64_t acceptDeadlineMs = 0;
        int lastChange = 0;         // the last rated match's change
        std::string lastOutcome, lastMatch;   // how the server settled it (agreed, forfeit, disputed, abandoned) and which match
        std::vector<BoardRow> board;
        // The game's ranks as the server keeps them (one a character; from welcome and every rated match). The server
        // works out each ranked fight itself: these are the ones that count, the game is given them before a match.
        struct Rank { int rank = 0, points = 0, streak = 0, bar1 = 0, bar2 = 0; };
        std::vector<Rank> chars;
        int charsVersion = 0;       // bumped whenever chars changes
        struct RankChange { int c = -1, before = 0, after = 0, pointsBefore = 0, pointsAfter = 0; };
        std::vector<RankChange> lastRanks;   // what the last rated match did to this player's characters
        // friends, rivals, rooms
        std::vector<Person> friends, requests, rivals, suggested;
        std::vector<std::string> sentRequests;
        std::string avatar;                  // this player's picture (its hash; "" none)
        std::string socialNote;              // how the last friends / lobby action went
        std::string challengeFrom;           // a friend's challenge waiting for an answer, until challengeDeadlineMs
        uint64_t challengeDeadlineMs = 0;
        std::string challengeSentTo;
        Person profile;                      // the last profile asked for
        bool profileFriend = false, profileRival = false;
        std::vector<RoomRow> rooms;          // the public rooms, as last listed
        RoomView room;                       // the room this player is in
        int avatarsVersion = 0;              // bumped when a picture arrives in the cache (AvatarFile)
    };

    explicit Online(ServerConfig cfg, std::string dataDir);
    ~Online();

    void Start();                       // connect (and stay connected; reconnects by itself)
    void Stop();
    View Snapshot() const;

    void Register(const std::string& name);
    void Rename(const std::string& name);       // the account keeps its rating; View::notice / error say how it went
    void Queue(const std::string& mode, const std::string& side, int maxPing);
    void Cancel();
    void Leave();                       // back to the lobby from a found match
    // A found match: take it, or turn it down (which also takes this player out of the queue; the opponent keeps
    // searching). The connection check runs meanwhile, but its answer only goes to the server once accepted.
    void Accept();
    void Decline();
    static constexpr uint64_t kAcceptMs = 10000;   // the server gives a found match 12 s before it calls it off
    void RequestBoard();
    // friends, rivals, pictures, challenges
    void Social();                                               // ask for the lists (kept up to date from then on)
    void Friend(const std::string& op, const std::string& name); // add, accept, decline, remove, cancel
    void Rival(bool on, const std::string& name);
    void Profile(const std::string& name);
    void SetAvatar(const std::vector<uint8_t>& rgb);             // kAvatarBytes of R,G,B, or empty: no picture
    void Challenge(const std::string& name);
    void AnswerChallenge(bool yes);
    // A picture of the cache by its hash (kAvatarBytes of R,G,B in a file); "" until it has come.
    std::string AvatarFile(const std::string& hash) const;
    // lobbies and tournaments
    void Rooms();
    void RoomCreate(const std::string& kind, const std::string& name, bool priv, int size, const std::string& rule, int bo, bool hardcore = false);
    void RoomJoin(const std::string& code);
    void RoomLeave();
    void RoomReady(bool ready);
    void RoomKick(const std::string& name);
    void RoomStart();
    void RoomChat(const std::string& text);
    // The match's result (from the game), with its fights as a JSON array ([{"teams":[[a,b],[c,d]],"winner":0,"draw":false}]).
    void Report(bool iWon, const std::string& fightsJson = "[]");
    // The game takes over the UDP port the connection check ran on (the NATs have it open to the opponent):
    // the client closes its socket and returns the port (0: none). Blocks for a moment.
    int HandOffUdp();
    void ReclaimUdp();                  // the game is gone: the client opens its port again

    std::string clientVersion;
    bool testNoDirect = false;   // tests: act as if the opponent cannot be reached directly (relay only)

private:
    void Run();
    void Post(std::function<void()> f);
    void Handle(const std::string& text);
    void OnUdp(const std::string& from, const std::string& data);
    void RunCheck(uint64_t now);
    void DeclineNow(bool timedOut);
    void SendJson(const std::string& text);
    std::string LoadToken();
    void SaveToken(const std::string& token);

    ServerConfig cfg_;
    std::string dataDir_;
    mutable std::mutex m_;
    View view_;
    std::deque<std::function<void()>> commands_;
    std::thread thread_;
    std::atomic<bool> stop_{ false };
    std::atomic<int> handedPort_{ -1 };

    // owned by the network thread
    struct Impl;
    Impl* p_ = nullptr;
};
