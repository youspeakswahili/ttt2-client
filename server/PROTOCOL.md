# ttt2d protocol (version 1)

`ttt2d` is the TTT2 Client's matchmaking and relay server. It never runs the game: it pairs players,
helps their PCs connect to each other, relays inputs when they cannot, and keeps ratings.

## Transports

| What | Where | Notes |
|---|---|---|
| Control | `wss://<server>:443/v1` | WebSocket over TLS, text frames, one JSON object per frame. The certificate is self-signed; the client pins its SHA-256 fingerprint (printed by `ttt2d -fingerprint`). |
| UDP | `<server>:27620` | Address reflection (for hole punching) and the relay. |

## Identity

No Steam. On first start the client asks for a name and sends `register`; the server answers with a
random 32-byte **token** (hex). The client keeps it (it is the account) and sends it in `hello` from then on.
The server stores only the token's SHA-256.

Names: 3 to 16 characters, `A-Z a-z 0-9 _ -`, unique ignoring case.

## Messages, client to server

```
{"t":"hello","v":1,"token":"<hex>","client":"0.2.0"}
{"t":"register","v":1,"name":"Mumbai","client":"0.2.0"}
{"t":"queue","mode":"ranked"|"casual","side":"p1"|"p2"|"any","maxPing":120}
{"t":"cancel"}
{"t":"mapped","port":27621}        the client's home router forwards this outside UDP port to it (UPnP); 0: no longer
{"t":"check","match":"<id>","ok":true,"rtt":38,"direct":true}
{"t":"result","match":"<id>","winner":"me"|"opponent"}
{"t":"leave","match":"<id>"}
{"t":"leaderboard"}
{"t":"ping"}
```

## Messages, server to client

```
{"t":"welcome","id":"<id>","name":"Mumbai","rating":1500,"games":0,"wins":0,"udpToken":"<hex>"}
{"t":"registered","token":"<hex>", ...welcome fields}
{"t":"error","code":"name_taken"|"bad_name"|"bad_token"|"outdated"|"busy"|"bad_request","message":"..."}
{"t":"queued","mode":"ranked","side":"any"}
{"t":"stats","online":12,"queued":3,"playing":4}
{"t":"proposal","match":"<id>","mode":"ranked","side":"p1"|"p2",
 "opponent":{"name":"X","rating":1620},
 "peer":{"addr":"203.0.113.5:51234","addr2":"203.0.113.5:27621"},   (addr2: the peer's router port, "" without one)
 "relay":{"port":27620,"token":"<hex>"},
 "checkSeconds":8}
{"t":"go","match":"<id>","side":"p1"|"p2","direct":true,"seed":123456789}
{"t":"cancelled","match":"<id>","reason":"opponent_left"|"too_far"|"check_failed"|"timeout"}
{"t":"rated","match":"<id>","rating":1516,"change":16,"games":1,"wins":1}
{"t":"left","match":"<id>"}                       (the opponent left the match)
{"t":"leaderboard","rows":[{"rank":1,"name":"X","rating":1700,"games":40,"wins":30}]}
{"t":"pong"}
```

`outdated`: the client is older than the server takes (`minClient`, raised with every release that changes what the
games send each other). Players are only matched with players on the same client version.


## Matching

* Players queue for **ranked** or **casual** with a side: `p1`, `p2` or `any`.
* **Side lock is hard.** Two players who both locked `p1` (or both `p2`) are never paired. A locked
  player always gets their side; `any` takes what is left; two `any` players get a random split.
* Ranked pairs by rating: the window starts at ±100 and widens by 25 per second waited (up to ±1000).
* A pairing is only a **proposal** until the two PCs have tested their connection: both clients punch
  through to each other (and fall back to the relay), measure the round trip and send `check`. The match
  goes ahead (`go`) only if both checks pass and the round trip is within both players' `maxPing`, which
  each client widens itself while it waits. A failed pair is not proposed again for 10 minutes; both
  players return to the queue keeping their waiting time.

## UDP packets

Every packet starts with a type byte and the player's 16-byte `udpToken` (from `welcome`), or for the
relay the 16-byte relay token from `proposal`.

| Type | Direction | Body |
|---|---|---|
| `0x01` reflect | client → server | token |
| `0x02` reflected | server → client | the client's public address as text, e.g. `203.0.113.5:51234` |
| `0x03` relay | client → server | token + payload (≤ 1200 bytes) |
| `0x04` relayed | server → client | payload from the other player |

Clients send a reflect packet every 2 seconds while queued, so the server knows each player's public UDP
address to hand to their opponent.

## Results

After a match both clients send `result`. Ranked ratings change (Elo, K = 40 for a player's first 20
games, then 24) when both reports agree. If they disagree nothing changes and the match is logged as
disputed. If one player disconnects without reporting, the report of the one who stayed counts after 2 minutes.

## Friends, rivals, profile pictures, challenges (social.go)

```
C: {"t":"social"}                                   ask for the lists (and be told when they change)
C: {"t":"friend","op":"add"|"accept"|"decline"|"remove"|"cancel","name":"X"}
C: {"t":"rival","op":"add"|"remove","name":"X"}     one way, no yes needed
C: {"t":"profile","name":"X"}
C: {"t":"avatar_set","data":"<base64>"}             "" takes the picture away
C: {"t":"avatar","name":"X"}
C: {"t":"challenge","name":"X"}                     friends only, both free and on the same client version
C: {"t":"challenge_answer","name":"X","ok":true}    X: the challenger
S: {"t":"social","friends":[row],"requests":[row],"sent":["name"],"rivals":[row],"suggested":[row],"avatar":"<hash>"}
   row: {"name","rating","games","wins","avatar","status":"offline"|"online"|"queued"|"playing"|"lobby","w":3,"l":1,"room":"CODE"}
        (w/l: the asker's record against that player; room: their public lobby's code)
S: {"t":"profile", ...row, "friend":true,"rival":false,"chars":[...]}
S: {"t":"avatar_set","hash":"<hash>"}   {"t":"avatar","name":"X","hash":"<hash>","data":"<base64>"}
S: {"t":"challenged","name":"X","rating":1500,"seconds":30}   {"t":"challenge_sent","name":"X"}   {"t":"challenge_declined","name":"X"}
```

A picture is 96x96 pixels, 3 bytes each (R, G, B), top row first, deflated (zlib) and base64-coded. The server parses
no image format: it inflates at most 27,649 bytes and takes exactly 27,648. The hash names the picture a client has cached.

A challenge that is accepted becomes a `proposal` (mode `friendly`, the challenger on the 1P side, unrated).
Every finished match with a winner, whatever its mode, counts in the two players' record against each other.
Errors: `no_such_player`, `list_full`, `not_friends`, `not_free`, `other_version`, `expired`, `bad_picture`.

## Lobbies and tournaments (rooms.go)

```
C: {"t":"rooms"}                                    the public rooms of this client version
C: {"t":"room_create","kind":"lobby"|"tournament","name":"...","private":false,"size":8,"rule":"winner"|"rotate","bo":1|3}
C: {"t":"room_join","code":"ABCDE"}   {"t":"room_leave"}   {"t":"room_ready","ready":true}
C: {"t":"room_kick","name":"X"}       (host)       {"t":"room_start"}  (a tournament's host, 3 players or more)
C: {"t":"room_chat","text":"..."}                  200 characters, the last 30 lines are kept
S: {"t":"rooms","rooms":[{"code","name","kind","players","size","host","rule","bo","started"}]}
S: {"t":"room","id","code","name","kind","private","size","rule","bo","host","members":[{"name","rating","avatar","ready","wins","streak","here","seed","out"}],
    "playing":["A","B"],"last":"A beat B","started":false,"champion":"","chat":[{"name","text"}],
    "rounds":[[{"a","b","winner","score":[1,0],"state":"waiting"|"ready"|"playing"|"done","bye":false,"outcome":""}]]}
S: {"t":"room_left","code":"ABCDE","reason":"closed"}
```

The whole `room` state is sent to every member whenever anything in it changes. A room's matches arrive as ordinary
`proposal`s (mode `lobby` or `tournament`, unrated) and end with ordinary `result`s.

* **Lobby** (2-8 players): the first two in the line who are ready play. `winner`: the winner stays at the front, the
  loser goes to the back. `rotate`: both go to the back. A player who does not answer a proposal is set not ready and
  moved to the back; two whose PCs cannot connect are kept apart for 2 minutes.
* **Tournament** (4, 8 or 16 places; 3 players or more): single elimination, seeded by rating when the host starts it,
  byes for the top seeds. Every match that can be played is started. `bo` 3: the fights of a session count in order
  until someone has two; an undecided series is started again. A player who is not there 90 s after their match was
  due, or lets three proposals run out, loses it; no connection or no agreed result twice: the higher seed goes through.
* A player who loses their connection keeps their place in a tournament (and in a lobby while their match is on) and
  comes back with `room_join`. A room nobody touched for 30 minutes is closed.

## Hardcore mode

`{"t":"queue","mode":"hardcore",...}` is a queue of its own (unrated; hardcore players only meet each other), and
`room_create` takes `"hardcore":true` for a lobby or a tournament. Every `proposal` says `"hardcore":true|false`: the
client starts the game with it (no HUD, the game's clock a tenth faster - both games must agree, so the server says it
to both).
