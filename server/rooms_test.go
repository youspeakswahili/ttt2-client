package main

import (
	"testing"
	"time"
)

func memberNames(m map[string]any) []string { return names(m["members"]) }

func eq(a []string, b ...string) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if a[i] != b[i] {
			return false
		}
	}
	return true
}

// roomNow asks the server for nothing: it reads on to the newest state of the room this client has been sent.
func (c *tclient) room() map[string]any { return c.until("room") }

func TestLobbyWinnerStays(t *testing.T) {
	lobby, addr := newTestServer(t)
	a := register(t, addr, "Host")
	b := register(t, addr, "Second")
	c := register(t, addr, "Third")
	a.send(map[string]any{"t": "room_create", "name": "Friday night", "size": 4, "rule": "winner"})
	st := a.room()
	code := st["code"].(string)
	if st["host"] != "Host" || st["kind"] != "lobby" || len(code) != 5 || st["name"] != "Friday night" {
		t.Fatalf("%v", st)
	}
	// public lobbies are listed; joining is by code
	b.send(map[string]any{"t": "rooms"})
	if rows := b.next("rooms")["rooms"].([]any); len(rows) != 1 || rows[0].(map[string]any)["code"] != code {
		t.Fatalf("%v", rows)
	}
	b.send(map[string]any{"t": "room_join", "code": code})
	b.room()
	c.send(map[string]any{"t": "room_join", "code": code})
	if st := c.room(); !eq(memberNames(st), "Host", "Second", "Third") {
		t.Fatalf("%v", st)
	}
	// someone in a lobby cannot queue
	c.send(map[string]any{"t": "queue", "mode": "casual"})
	if e := c.until("error"); e["code"] != "busy" {
		t.Fatalf("%v", e)
	}
	// the first two play; the winner stays at the front, the loser goes to the back
	lobby.Tick(time.Now())
	if p := a.until("proposal"); p["mode"] != "lobby" || p["side"] != "p1" {
		t.Fatalf("%v", p)
	}
	lobby.mu.Lock()
	lobby.matches[func() string {
		for id := range lobby.matches {
			return id
		}
		return ""
	}()].created = time.Now()
	lobby.mu.Unlock()
	// (a's proposal was read above: put it back through the helper by playing from the check on)
	var match string
	lobby.mu.Lock()
	for id := range lobby.matches {
		match = id
	}
	lobby.mu.Unlock()
	b.until("proposal")
	a.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
	b.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
	a.until("go")
	b.until("go")
	b.send(map[string]any{"t": "result", "match": match, "winner": "me"})
	a.send(map[string]any{"t": "result", "match": match, "winner": "opponent"})
	a.until("rated")
	b.until("rated")
	var st2 map[string]any
	for st2 = c.room(); st2["last"] != "Second beat Host"; st2 = c.room() {
	}
	if !eq(memberNames(st2), "Second", "Third", "Host") {
		t.Fatalf("the line after the first match: %v", memberNames(st2))
	}
	if r := rowOf(st2["members"], "Second"); r["wins"].(float64) != 1 || r["streak"].(float64) != 1 {
		t.Fatalf("%v", r)
	}
	// the next match is the winner against the next in line
	lobby.Tick(time.Now())
	if p := b.until("proposal"); p["side"] != "p1" || p["opponent"].(map[string]any)["name"] != "Third" {
		t.Fatalf("%v", p)
	}
	c.until("proposal")
	// Third does not answer: not ready any more, to the back; the host is next
	lobby.mu.Lock()
	for _, m := range lobby.matches {
		m.created = time.Now().Add(-time.Minute)
		m.checks[0].done = true
	}
	lobby.mu.Unlock()
	lobby.Tick(time.Now())
	b.until("cancelled")
	for st2 = a.room(); st2["last"] != "Third was not there"; st2 = a.room() {
	}
	if !eq(memberNames(st2), "Second", "Host", "Third") || rowOf(st2["members"], "Third")["ready"] != false {
		t.Fatalf("%v", st2)
	}
	lobby.Tick(time.Now())
	if p := a.until("proposal"); p["opponent"].(map[string]any)["name"] != "Second" {
		t.Fatalf("%v", p)
	}
}

func TestLobbyRotateHostLeavesAndChat(t *testing.T) {
	lobby, addr := newTestServer(t)
	a := register(t, addr, "Rot1")
	b := register(t, addr, "Rot2")
	c := register(t, addr, "Rot3")
	a.send(map[string]any{"t": "room_create", "rule": "rotate", "private": true, "size": 3})
	code := a.room()["code"].(string)
	// a private lobby is not listed, and is full at its size
	b.send(map[string]any{"t": "rooms"})
	if rows := b.next("rooms")["rooms"].([]any); len(rows) != 0 {
		t.Fatalf("%v", rows)
	}
	b.send(map[string]any{"t": "room_join", "code": code})
	b.room()
	c.send(map[string]any{"t": "room_join", "code": code})
	c.room()
	d := register(t, addr, "Rot4")
	d.send(map[string]any{"t": "room_join", "code": code})
	if e := d.until("error"); e["code"] != "full" {
		t.Fatalf("%v", e)
	}
	d.send(map[string]any{"t": "room_join", "code": "ZZZZZ"})
	if e := d.until("error"); e["code"] != "no_such_room" {
		t.Fatalf("%v", e)
	}
	// chat: trimmed, control characters out, kept for those who join later
	a.send(map[string]any{"t": "room_chat", "text": "  good\x07 games  "})
	var st map[string]any
	for st = b.room(); len(st["chat"].([]any)) == 0; st = b.room() {
	}
	if line := st["chat"].([]any)[0].(map[string]any); line["name"] != "Rot1" || line["text"] != "good games" {
		t.Fatalf("%v", line)
	}
	// rotate: after a match both go to the back, the winner first
	lobby.Tick(time.Now())
	playMatch(t, a, b)
	for st = c.room(); st["last"] != "Rot1 beat Rot2"; st = c.room() {
	}
	if !eq(memberNames(st), "Rot3", "Rot1", "Rot2") {
		t.Fatalf("%v", memberNames(st))
	}
	// the host leaves: the room is the next member's; the last one out closes it
	a.send(map[string]any{"t": "room_leave"})
	a.until("room_left")
	for st = c.room(); st["host"] != "Rot3"; st = c.room() {
	}
	if !eq(memberNames(st), "Rot3", "Rot2") {
		t.Fatalf("%v", memberNames(st))
	}
	// only the host kicks
	b.send(map[string]any{"t": "room_kick", "name": "Rot3"})
	c.send(map[string]any{"t": "room_kick", "name": "Rot2"})
	b.until("room_left")
	c.send(map[string]any{"t": "room_leave"})
	c.until("room_left")
	lobby.mu.Lock()
	n := len(lobby.rooms)
	lobby.mu.Unlock()
	if n != 0 {
		t.Fatalf("%d rooms left", n)
	}
}

func TestLobbyOnlyForOneClientVersion(t *testing.T) {
	_, addr := newTestServer(t)
	a := register(t, addr, "NewV")
	a.send(map[string]any{"t": "room_create"})
	code := a.room()["code"].(string)
	o := dial(t, addr)
	o.name = "OtherV"
	o.send(map[string]any{"t": "register", "v": 1, "name": "OtherV", "client": "9.9.9-alpha"})
	o.next("registered")
	o.send(map[string]any{"t": "rooms"})
	if rows := o.next("rooms")["rooms"].([]any); len(rows) != 0 {
		t.Fatalf("another version's lobby is listed: %v", rows)
	}
	o.send(map[string]any{"t": "room_join", "code": code})
	if e := o.until("error"); e["code"] != "other_version" {
		t.Fatalf("%v", e)
	}
}

// tournamentOf makes a tournament with these players (the first is the host) and returns its code.
func tournamentOf(t *testing.T, lobby *Lobby, bo int, cs ...*tclient) string {
	t.Helper()
	cs[0].send(map[string]any{"t": "room_create", "kind": "tournament", "size": 8, "bo": bo})
	code := cs[0].room()["code"].(string)
	for _, c := range cs[1:] {
		c.send(map[string]any{"t": "room_join", "code": code})
		c.room()
	}
	return code
}

func setRating(lobby *Lobby, name string, r int) {
	lobby.mu.Lock()
	lobby.store.ByName(name).Rating = r
	lobby.mu.Unlock()
}

func TestTournamentOfFiveWithByes(t *testing.T) {
	lobby, addr := newTestServer(t)
	var cs []*tclient
	for i, n := range []string{"Seed1", "Seed2", "Seed3", "Seed4", "Seed5"} {
		cs = append(cs, register(t, addr, n))
		setRating(lobby, n, 2000-100*i)
	}
	tournamentOf(t, lobby, 1, cs...)
	// only the host starts it, and not with two players
	cs[1].send(map[string]any{"t": "room_start"})
	if e := cs[1].until("error"); e["code"] != "bad_request" {
		t.Fatalf("%v", e)
	}
	cs[0].send(map[string]any{"t": "room_start"})
	var st map[string]any
	for st = cs[0].room(); st["started"] != true; st = cs[0].room() {
	}
	// 5 players in a bracket of 8: seeds 1, 2 and 3 have a bye; 4 plays 5; nobody can join now
	r0 := st["rounds"].([]any)[0].([]any)
	pair := func(i int) (string, string, bool) {
		m := r0[i].(map[string]any)
		return m["a"].(string), m["b"].(string), m["bye"].(bool)
	}
	if a, b, bye := pair(0); a != "Seed1" || b != "" || !bye {
		t.Fatalf("match 1: %v", r0[0])
	}
	if a, b, bye := pair(1); a != "Seed4" || b != "Seed5" || bye {
		t.Fatalf("match 2: %v", r0[1])
	}
	if a, _, bye := pair(2); a != "Seed2" || !bye {
		t.Fatalf("match 3: %v", r0[2])
	}
	if a, _, bye := pair(3); a != "Seed3" || !bye {
		t.Fatalf("match 4: %v", r0[3])
	}
	late := register(t, addr, "TooLate")
	late.send(map[string]any{"t": "room_join", "code": st["code"]})
	if e := late.until("error"); e["code"] != "started" {
		t.Fatalf("%v", e)
	}
	// round 1 and the semi-final that is already known (2 v 3) start together
	lobby.Tick(time.Now())
	playMatch(t, cs[4], cs[3]) // Seed5 beats Seed4
	playMatch(t, cs[1], cs[2]) // Seed2 beats Seed3
	lobby.Tick(time.Now())
	playMatch(t, cs[0], cs[4]) // Seed1 beats Seed5
	lobby.Tick(time.Now())
	playMatch(t, cs[1], cs[0]) // the final: Seed2 beats Seed1
	for st = cs[2].room(); st["champion"] == ""; st = cs[2].room() {
	}
	if st["champion"] != "Seed2" {
		t.Fatalf("champion: %v", st["champion"])
	}
	final := st["rounds"].([]any)[2].([]any)[0].(map[string]any)
	if final["a"] != "Seed1" || final["b"] != "Seed2" || final["winner"] != "Seed2" || final["state"] != "done" {
		t.Fatalf("the final: %v", final)
	}
	// a tournament's matches are unrated
	lobby.mu.Lock()
	r := lobby.store.ByName("Seed2").Rating
	lobby.mu.Unlock()
	if r != 1900 {
		t.Fatalf("rating changed: %d", r)
	}
}

func TestTournamentBestOfThreeAndDefaults(t *testing.T) {
	lobby, addr := newTestServer(t)
	var cs []*tclient
	for i, n := range []string{"Bo1", "Bo2", "Bo3", "Bo4"} {
		cs = append(cs, register(t, addr, n))
		setRating(lobby, n, 2000-100*i)
	}
	tournamentOf(t, lobby, 3, cs...)
	cs[0].send(map[string]any{"t": "room_start"})
	// Bo4 closes the client before their match: Bo1 goes through after the wait
	cs[3].conn.Close()
	time.Sleep(100 * time.Millisecond)
	lobby.Tick(time.Now())
	// Bo2 v Bo3, first to two: one session with one fight is not enough, the series is started again
	fight := func(winnerSide int) Fight { return Fight{Teams: [2][2]int{{1, 2}, {3, 4}}, Winner: winnerSide} }
	session := func(a, b *tclient, fights []Fight, aWon bool) {
		match := a.until("proposal")["match"].(string)
		b.until("proposal")
		a.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
		b.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
		a.until("go")
		b.until("go")
		wa, wb := "me", "opponent"
		if !aWon {
			wa, wb = wb, wa
		}
		a.send(map[string]any{"t": "result", "match": match, "winner": wa, "fights": fights})
		b.send(map[string]any{"t": "result", "match": match, "winner": wb, "fights": fights})
		a.until("rated")
		b.until("rated")
	}
	session(cs[1], cs[2], []Fight{fight(1)}, false) // Bo3 (side 1) wins one
	var st map[string]any
	semi := func() map[string]any {
		for st = cs[0].room(); st["rounds"] == nil; st = cs[0].room() {
		}
		return st["rounds"].([]any)[0].([]any)[1].(map[string]any)
	}
	var m map[string]any
	for m = semi(); m["score"].([]any)[1].(float64) != 1; m = semi() {
	}
	if m["winner"] != "" || m["a"] != "Bo2" || m["b"] != "Bo3" {
		t.Fatalf("after one fight: %v", m)
	}
	lobby.Tick(time.Now())
	session(cs[1], cs[2], []Fight{fight(0), fight(0), fight(1)}, true) // Bo2 wins two: decided there, the third fight does not count
	for m = semi(); m["winner"] == ""; m = semi() {
	}
	if m["winner"] != "Bo2" || m["score"].([]any)[0].(float64) != 2 || m["score"].([]any)[1].(float64) != 1 {
		t.Fatalf("the series: %v", m)
	}
	// the wait for Bo4 runs out
	lobby.mu.Lock()
	for _, r := range lobby.rooms {
		r.rounds[0][0].since = time.Now().Add(-2 * tournamentWait)
	}
	lobby.mu.Unlock()
	lobby.Tick(time.Now())
	first := func() map[string]any {
		st = cs[0].room()
		return st["rounds"].([]any)[0].([]any)[0].(map[string]any)
	}
	for m = first(); m["winner"] == ""; m = first() {
	}
	if m["winner"] != "Bo1" || m["outcome"] != "default" {
		t.Fatalf("the default: %v", m)
	}
	// the final: their PCs cannot connect, twice - the higher seed goes through
	for try := 0; try < 2; try++ {
		lobby.Tick(time.Now())
		match := cs[0].until("proposal")["match"].(string)
		cs[1].until("proposal")
		cs[0].send(map[string]any{"t": "check", "match": match, "ok": false})
		cs[1].send(map[string]any{"t": "check", "match": match, "ok": false})
		cs[0].until("cancelled")
		cs[1].until("cancelled")
	}
	for st = cs[2].room(); st["champion"] == ""; st = cs[2].room() {
	}
	if st["champion"] != "Bo1" {
		t.Fatalf("champion: %v", st["champion"])
	}
	// after a failed check nobody is put in the queue
	lobby.mu.Lock()
	q := len(lobby.queue)
	lobby.mu.Unlock()
	if q != 0 {
		t.Fatalf("%d in the queue", q)
	}
}

func TestBackInTheRoomAfterADisconnect(t *testing.T) {
	lobby, addr := newTestServer(t)
	var cs []*tclient
	for _, n := range []string{"Back1", "Back2", "Back3"} {
		cs = append(cs, register(t, addr, n))
	}
	code := tournamentOf(t, lobby, 1, cs...)
	cs[0].send(map[string]any{"t": "room_start"})
	cs[2].conn.Close()
	time.Sleep(100 * time.Millisecond)
	again := dial(t, addr)
	again.name = "Back3"
	again.send(map[string]any{"t": "hello", "v": 1, "token": cs[2].tok, "client": testClient})
	again.next("welcome")
	// back in the room without asking; asking with the code works too
	if st := again.room(); st["code"] != code || st["started"] != true || rowOf(st["members"], "Back3")["here"] != true {
		t.Fatalf("%v", st)
	}
	again.send(map[string]any{"t": "room_join", "code": code})
	again.room()
}
