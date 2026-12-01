// TTT2 Client - the home router's port for direct matches (UPnP).
//
// A match is played directly between the two PCs when each can reach the other; behind a router that hands every
// connection another outside port (or drops what it did not expect) that fails, and the match goes through the relay.
// Most home routers open a port when a program on the network asks them to: the client asks for its own UDP port, and
// the opponent gets that address as a second one to try.
#pragma once
#include <string>

namespace upnp {

// Asks the router (in the background) to send UDP `port` from the internet to this PC's UDP `port`. Asking again for
// another port lets the old one go.
void Map(int port);
// The outside port the router agreed to for `port`, 0 while there is none.
int Mapped(int port);
// One line on how it went, for the log.
std::string Note();
// The client closes: the router's entry is taken away again (waits a moment, at most).
void Unmap();

}  // namespace upnp
