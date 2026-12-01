// TTT2 Client - the home router's port for direct matches (UPnP). See upnp.h.
//
// The steps, all on the home network only:
//   1. SSDP: one UDP question to 239.255.255.250:1900, "which device here is an internet gateway?" - the router answers
//      with the address of its description (LOCATION).
//   2. The description (XML over HTTP) names the router's WAN connection service and where to send it commands.
//   3. AddPortMapping (SOAP over HTTP) to that service: outside UDP port -> this PC's UDP port, for two hours, asked
//      again every half hour while the client runs; DeletePortMapping when the client closes.
// Only an answer from a private address is used, and the description and the commands are only fetched from the address
// that answered: a device on the network cannot send the client elsewhere.
#include "upnp.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else   // (the same sockets under their POSIX names: the tests run there)
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace upnp {
namespace {

#ifdef _WIN32
bool NetStart()
{
    static const bool ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    return ok;
}
bool WouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
void NonBlocking(SOCKET s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
using socklen = int;
#else
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
bool NetStart() { return true; }
bool WouldBlock() { return errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN; }
void NonBlocking(SOCKET s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
int closesocket(SOCKET s) { return close(s); }
using socklen = socklen_t;
#endif

std::mutex g_m;
std::string g_note = "not asked yet";
struct Router {
    std::string host, path, service, lan;   // its address, where its commands go, its service, this PC's address there
    int port = 0;
};
Router g_router;                 // (under g_m)
std::atomic<int> g_wanted{0};    // this PC's UDP port to be reached
std::atomic<int> g_inside{0};    // the port the router's entry is for
std::atomic<int> g_outside{0};   // the outside port of that entry
std::atomic<uint32_t> g_run{0};  // each Map() starts a new run; an older run's thread ends

void Say(const std::string& s) {
    std::lock_guard l(g_m);
    g_note = s;
}

bool Private(uint32_t hostOrder) {
#ifdef TTT2_UPNP_TEST_NET   // (the tests' own /24 counts as a home network)
    if ((hostOrder >> 8) == TTT2_UPNP_TEST_NET) return true;
#endif
    const uint32_t a = hostOrder >> 24, b = (hostOrder >> 16) & 0xFF;
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254);
}
bool SharedOrPrivate(uint32_t hostOrder) {   // + the providers' shared range (100.64/10): not reachable from outside
    const uint32_t a = hostOrder >> 24, b = (hostOrder >> 16) & 0xFF;
    return Private(hostOrder) || (a == 100 && b >= 64 && b <= 127);
}

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "http://host[:port]/path"
bool ParseUrl(const std::string& url, std::string& host, int& port, std::string& path) {
    if (Lower(url.substr(0, 7)) != "http://") return false;
    const size_t slash = url.find('/', 7);
    const std::string hp = url.substr(7, slash == std::string::npos ? std::string::npos : slash - 7);
    path = slash == std::string::npos ? "/" : url.substr(slash);
    const size_t colon = hp.find(':');
    host = hp.substr(0, colon);
    port = colon == std::string::npos ? 80 : std::atoi(hp.c_str() + colon + 1);
    return !host.empty() && port > 0 && port < 65536 && host.size() < 64 && path.size() < 512;
}

bool WaitFor(SOCKET s, bool write, int ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval tv{ ms / 1000, (ms % 1000) * 1000 };
    return select(int(s) + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &tv) == 1;
}

// One HTTP exchange with the router (it closes the connection after its answer). `lan`: this PC's address towards it.
bool Http(const std::string& host, int port, const std::string& request, std::string& answer, std::string* lan) {
    answer.clear();
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(uint16_t(port));
    if (inet_pton(AF_INET, host.c_str(), &to.sin_addr) != 1) return false;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    NonBlocking(s);
    bool ok = connect(s, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0 || (WouldBlock() && WaitFor(s, true, 2000));
    if (ok) {   // (a refused connection also ends the wait: the socket says which it was)
        int soerr = 0;
        socklen len = sizeof soerr;
        ok = getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soerr), &len) == 0 && soerr == 0;
    }
    if (ok && lan) {
        sockaddr_in me{};
        socklen len = sizeof me;
        char text[32] = {};
        if (getsockname(s, reinterpret_cast<sockaddr*>(&me), &len) == 0 && inet_ntop(AF_INET, &me.sin_addr, text, sizeof text)) *lan = text;
    }
    size_t sent = 0;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (ok && sent < request.size()) {
        if (!WaitFor(s, true, 2000)) { ok = false; break; }
        const int n = int(send(s, request.data() + sent, int(request.size() - sent), 0));
        if (n > 0) sent += size_t(n);
        else if (!WouldBlock()) ok = false;
    }
    while (ok && answer.size() < 256 * 1024 && std::chrono::steady_clock::now() < until) {
        if (!WaitFor(s, false, 500)) {
            // (some routers keep the connection open: an answer whose stated length is all there is complete)
            const size_t head = answer.find("\r\n\r\n");
            if (head != std::string::npos) {
                const size_t cl = Lower(answer.substr(0, head)).find("content-length:");
                if (cl != std::string::npos && answer.size() - (head + 4) >= size_t(std::atoi(answer.c_str() + cl + 15))) break;
            }
            continue;
        }
        char buf[4096];
        const int n = int(recv(s, buf, sizeof buf, 0));
        if (n > 0) answer.append(buf, size_t(n));
        else if (n == 0 || !WouldBlock()) break;
    }
    closesocket(s);
    return ok && !answer.empty();
}

int Status(const std::string& answer) {   // "HTTP/1.1 200 OK"
    const size_t sp = answer.find(' ');
    return sp == std::string::npos || sp > 12 ? 0 : std::atoi(answer.c_str() + sp + 1);
}

std::string Between(const std::string& s, const std::string& open, const std::string& close, size_t from = 0) {
    const size_t a = s.find(open, from);
    if (a == std::string::npos) return {};
    const size_t b = s.find(close, a + open.size());
    return b == std::string::npos ? std::string() : s.substr(a + open.size(), b - a - open.size());
}

// This PC's addresses on its home networks (a PC with a VPN or two cards has several: the question goes out on each).
std::vector<in_addr> LocalAddresses() {
    std::vector<in_addr> out;
#ifndef _WIN32
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) != 0) return out;
    for (ifaddrs* p = all; p && out.size() < 8; p = p->ifa_next) {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
        const in_addr a = reinterpret_cast<sockaddr_in*>(p->ifa_addr)->sin_addr;
        if (Private(ntohl(a.s_addr))) out.push_back(a);
    }
    freeifaddrs(all);
    return out;
#else
    char name[256] = {};
    if (gethostname(name, sizeof name) != 0) return out;
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    if (getaddrinfo(name, nullptr, &hints, &res) != 0) return out;
    for (addrinfo* p = res; p && out.size() < 8; p = p->ai_next) {
        const in_addr a = reinterpret_cast<sockaddr_in*>(p->ai_addr)->sin_addr;
        if (Private(ntohl(a.s_addr))) out.push_back(a);
    }
    freeaddrinfo(res);
    return out;
#endif
}

// Step 1: the router's description address. Answers from addresses that are not private are not used.
bool Discover(std::string& host, int& port, std::string& path) {
    static const char* kTargets[] = { "urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2",
                                      "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANPPPConnection:1" };
    std::vector<in_addr> locals = LocalAddresses();
    if (locals.empty()) locals.push_back(in_addr{});   // Windows' own choice of network
    std::vector<SOCKET> socks;
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(1900);
    inet_pton(AF_INET, "239.255.255.250", &group.sin_addr);
    for (const in_addr& local : locals) {
        const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) continue;
        sockaddr_in me{};
        me.sin_family = AF_INET;
        me.sin_addr = local;
        if (bind(s, reinterpret_cast<sockaddr*>(&me), sizeof me) != 0) { closesocket(s); continue; }
        if (local.s_addr) setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char*>(&local), sizeof local);
        const int ttl = 2;
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof ttl);
        for (const char* st : kTargets) {
            const std::string q = std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: ") + st + "\r\n\r\n";
            sendto(s, q.data(), int(q.size()), 0, reinterpret_cast<sockaddr*>(&group), sizeof group);
        }
        socks.push_back(s);
    }
    bool found = false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    while (!found && !socks.empty() && std::chrono::steady_clock::now() < until) {
        fd_set set;
        FD_ZERO(&set);
        SOCKET top = 0;
        for (SOCKET s : socks) { FD_SET(s, &set); top = std::max(top, s); }
        timeval tv{ 0, 250000 };
        if (select(int(top) + 1, &set, nullptr, nullptr, &tv) <= 0) continue;
        for (SOCKET s : socks) {
            if (!FD_ISSET(s, &set) || found) continue;
            char buf[2048];
            sockaddr_in from{};
            socklen fl = sizeof from;
            const int n = int(recvfrom(s, buf, sizeof buf - 1, 0, reinterpret_cast<sockaddr*>(&from), &fl));
            if (n <= 0 || !Private(ntohl(from.sin_addr.s_addr))) continue;
            const std::string text(buf, size_t(n)), low = Lower(text);
            const size_t at = low.find("\nlocation:");
            if (at == std::string::npos) continue;
            size_t a = at + 10, b = text.find('\r', a);
            if (b == std::string::npos) b = text.find('\n', a);
            if (b == std::string::npos) continue;
            while (a < b && text[a] == ' ') ++a;
            std::string h, p;
            int pt = 0;
            char fromText[32] = {};
            inet_ntop(AF_INET, &from.sin_addr, fromText, sizeof fromText);
            if (ParseUrl(text.substr(a, b - a), h, pt, p) && h == fromText) { host = h; port = pt; path = p; found = true; }
        }
    }
    for (SOCKET s : socks) closesocket(s);
    return found;
}

// Step 2: the WAN connection service and its control address, from the router's description.
bool Describe(const std::string& host, int port, const std::string& path, Router& r) {
    std::string answer;
    if (!Http(host, port, "GET " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) + "\r\nConnection: close\r\n\r\n", answer, &r.lan) ||
        Status(answer) != 200 || r.lan.empty())
        return false;
    r.host = host;
    static const char* kServices[] = { "urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANIPConnection:1",
                                       "urn:schemas-upnp-org:service:WANPPPConnection:1" };
    for (const char* sv : kServices) {
        const size_t at = answer.find(std::string("<serviceType>") + sv + "</serviceType>");
        if (at == std::string::npos) continue;
        std::string url = Between(answer, "<controlURL>", "</controlURL>", at);
        if (url.empty() || url.size() > 256) continue;
        if (Lower(url.substr(0, 7)) == "http://") {   // a full address: only the router's own
            std::string h, p;
            int pt = 0;
            if (!ParseUrl(url, h, pt, p) || h != host) continue;
            r.path = p;
            r.service = sv;
            r.port = pt;   // (may differ from the description's)
            return true;
        }
        if (url[0] != '/') url = "/" + url;
        r.path = url;
        r.service = sv;
        r.port = port;
        return true;
    }
    return false;
}

// Step 3: one command to the service. `code`: the router's error number when it refused (718 the port is taken,
// 725 only entries without an end are taken, ...).
bool Command(const std::string& action, const std::string& args, int& code, std::string* answerOut = nullptr) {
    Router r;
    {
        std::lock_guard l(g_m);
        r = g_router;
    }
    code = 0;
    if (r.host.empty()) return false;
    const std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                             "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action + " xmlns:u=\"" + r.service + "\">" +
                             args + "</u:" + action + "></s:Body></s:Envelope>\r\n";
    const std::string req = "POST " + r.path + " HTTP/1.1\r\nHost: " + r.host + ":" + std::to_string(r.port) +
                            "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + r.service + "#" + action +
                            "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    std::string answer;
    if (!Http(r.host, r.port, req, answer, nullptr)) return false;
    if (answerOut) *answerOut = answer;
    if (Status(answer) == 200) return true;
    code = std::atoi(Between(answer, "<errorCode>", "</errorCode>").c_str());
    return false;
}

bool Add(int outside, int inside, int seconds, int& code) {
    std::string lan;
    {
        std::lock_guard l(g_m);
        lan = g_router.lan;
    }
    return Command("AddPortMapping", "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(outside) +
                                         "</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>" + std::to_string(inside) +
                                         "</NewInternalPort><NewInternalClient>" + lan +
                                         "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>TTT2 Client</NewPortMappingDescription>"
                                         "<NewLeaseDuration>" + std::to_string(seconds) + "</NewLeaseDuration>", code);
}
void Remove(int outside) {
    int code = 0;
    Command("DeletePortMapping", "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(outside) + "</NewExternalPort><NewProtocol>UDP</NewProtocol>", code);
}

void Run(uint32_t run, int port) {
    if (!NetStart()) return;
    if (const int old = g_outside.exchange(0)) {   // another port was asked for before: its entry goes
        g_inside = 0;
        Remove(old);
    }
    std::string host, path;
    int hport = 0;
    Router router;
    if (!Discover(host, hport, path)) { Say("no router answered (UPnP is off on it, or there is none)"); return; }
    if (!Describe(host, hport, path, router)) { Say("the router at " + host + " has no port service"); return; }
    {
        std::lock_guard l(g_m);
        g_router = router;
    }
    int lease = 7200, code = 0, outside = 0;
    for (int i = 0; i < 6 && !outside && g_run.load() == run; ++i) {
        const int tryPort = port + i;
        if (tryPort > 65535) break;
        if (Add(tryPort, port, lease, code)) outside = tryPort;
        else if (code == 725 && lease) { lease = 0; --i; }   // only entries without an end: asked again that way
        else if (code != 718) break;                         // 718: that outside port is another PC's - the next one
    }
    if (!outside) { Say("the router at " + host + " refused the port (" + (code ? "error " + std::to_string(code) : std::string("no answer")) + ")"); return; }
    g_inside = port;
    g_outside = outside;
    // what the router's own outside address is: a private or shared one means another router sits before it (the
    // provider's, or a second box at home) - the port is open on this router, but nothing from the internet reaches it
    std::string answer, note = "UDP " + std::to_string(outside) + " opened on the router at " + host;
    if (Command("GetExternalIPAddress", "", code, &answer)) {
        const std::string ip = Between(answer, "<NewExternalIPAddress>", "</NewExternalIPAddress>");
        in_addr a{};
        if (!ip.empty() && inet_pton(AF_INET, ip.c_str(), &a) == 1 && SharedOrPrivate(ntohl(a.s_addr)))
            note += " - but the router's own address (" + ip + ") is not a public one: another router or the provider sits before it";
    }
    Say(note);
    // asked again every half hour (a router restarted in between has forgotten it)
    while (g_run.load() == run) {
        for (int i = 0; i < 1800 && g_run.load() == run; ++i) std::this_thread::sleep_for(std::chrono::seconds(1));
        if (g_run.load() != run) break;
        if (!Add(outside, port, lease, code) && code) Say("the router at " + host + " dropped the port (error " + std::to_string(code) + ")");
    }
}

}  // namespace

void Map(int port) {
    if (port <= 0 || port > 65535 || g_wanted.exchange(port) == port) return;
    const uint32_t run = ++g_run;
    std::thread([run, port] { Run(run, port); }).detach();
}

int Mapped(int port) { return g_inside.load() == port ? g_outside.load() : 0; }

std::string Note() {
    std::lock_guard l(g_m);
    return g_note;
}

void Unmap() {
    ++g_run;   // the renewing thread ends
    g_wanted = 0;
    const int outside = g_outside.exchange(0);
    g_inside = 0;
    if (!outside) return;
    // (waited for 1.5 s at most: a router that does not answer must not hold the client's close)
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread([outside, done] { Remove(outside); *done = true; }).detach();
    for (int i = 0; i < 150 && !*done; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

}  // namespace upnp
