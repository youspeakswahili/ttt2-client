// The router port (client/upnp.cpp) against a pretend home router (tests/upnp_router.py): the question on the
// network, the description, the port asked for, refused, taken, without an end, and taken away again.
//
//   g++ -std=c++20 -DTTT2_UPNP_TEST_NET=0x<this PC's /24, e.g. C0A801 for 192.168.1.x> -Iclient tests/upnp_test.cpp client/upnp.cpp -o upnp_test -lpthread
//   python3 tests/upnp_router.py <this PC's address> <plain|permanent|taken|refuse|absolute|relative|keepalive|elsewhere|silent> [the router's outside address] &
//   ./upnp_test        -> prints the port it got and the note; the router prints what it was asked
//
// Expected: plain/absolute/relative/keepalive 27621; permanent 27621 after a second ask with lease 0; taken 27623;
// refuse, elsewhere (a description address that is not the router's) and silent: 0 with the reason; an outside
// address like 100.72.3.4 or 10.0.0.2: the port, with the note that another router sits before it.
#include "upnp.h"

#include <chrono>
#include <cstdio>
#include <thread>

int main()
{
    upnp::Map(27621);
    int got = 0;
    for (int i = 0; i < 60 && !got; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        got = upnp::Mapped(27621);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    std::printf("mapped=%d other=%d note=%s\n", upnp::Mapped(27621), upnp::Mapped(1234), upnp::Note().c_str());
    upnp::Unmap();
    std::printf("after unmap=%d\n", upnp::Mapped(27621));
    return 0;
}
