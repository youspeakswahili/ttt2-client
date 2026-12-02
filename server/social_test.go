package main

import (
	"bytes"
	"compress/zlib"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"io"
	"testing"
	"time"
)

// until reads on until a message of this type comes, skipping the others.
func (c *tclient) until(typ string) map[string]any {
	c.t.Helper()
	deadline := time.Now().Add(3 * time.Second)
	for {
		c.conn.SetReadDeadline(deadline)
		var h [2]byte
		if _, err := io.ReadFull(c.r, h[:]); err != nil {
			c.t.Fatalf("%s waiting for %q: %v", c.name, typ, err)
		}
		n := int(h[1] & 0x7F)
		if n == 126 {
			var e [2]byte
			io.ReadFull(c.r, e[:])
			n = int(binary.BigEndian.Uint16(e[:]))
		} else if n == 127 {
			var e [8]byte
			io.ReadFull(c.r, e[:])
			n = int(binary.BigEndian.Uint64(e[:]))
		}
		b := make([]byte, n)
		io.ReadFull(c.r, b)
		if h[0]&0x0F != 1 {
			continue
		}
		var m map[string]any
		json.Unmarshal(b, &m)
		if m["t"] == typ {
			return m
		}
	}
}

func names(v any) []string {
	var out []string
	list, _ := v.([]any)
	for _, x := range list {
		switch r := x.(type) {
		case map[string]any:
			out = append(out, r["name"].(string))
		case string:
			out = append(out, r)
		}
	}
	return out
}

func rowOf(v any, name string) map[string]any {
	list, _ := v.([]any)
	for _, x := range list {
		if r, ok := x.(map[string]any); ok && r["name"] == name {
			return r
		}
	}
	return nil
}

// playMatch takes two clients whose proposal is on its way through a whole match: a wins.
func playMatch(t *testing.T, a, b *tclient) string {
	t.Helper()
	match := a.until("proposal")["match"].(string)
	b.until("proposal")
	a.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
	b.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
	a.until("go")
	b.until("go")
	a.send(map[string]any{"t": "result", "match": match, "winner": "me"})
	b.send(map[string]any{"t": "result", "match": match, "winner": "opponent"})
	a.until("rated")
	b.until("rated")
	return match
}

func TestFriendsNeedAYesAndShowWhoIsOnline(t *testing.T) {
	_, addr := newTestServer(t)
	a := register(t, addr, "Anna")
	b := register(t, addr, "Bryan")
	a.send(map[string]any{"t": "social"})
	if m := a.next("social"); len(names(m["friends"])) != 0 {
		t.Fatalf("a new player has friends: %v", m)
	}
	a.send(map[string]any{"t": "friend", "op": "add", "name": "bryan"}) // names ignore case
	if m := a.next("social"); len(names(m["friends"])) != 0 || len(names(m["sent"])) != 1 {
		t.Fatalf("asked: %v", m)
	}
	if m := b.next("social"); names(m["requests"])[0] != "Anna" || len(names(m["friends"])) != 0 {
		t.Fatalf("the request: %v", m)
	}
	b.send(map[string]any{"t": "friend", "op": "accept", "name": "Anna"})
	if m := b.next("social"); names(m["friends"])[0] != "Anna" || len(names(m["requests"])) != 0 || rowOf(m["friends"], "Anna")["status"] != "online" {
		t.Fatalf("accepted: %v", m)
	}
	if m := a.next("social"); names(m["friends"])[0] != "Bryan" || len(names(m["sent"])) != 0 {
		t.Fatalf("accepted, the asker's side: %v", m)
	}
	// Bryan goes: Anna, who is watching her list, is told
	b.conn.Close()
	if m := a.next("social"); rowOf(m["friends"], "Bryan")["status"] != "offline" {
		t.Fatalf("offline: %v", m)
	}
	// unknown names, and oneself
	a.send(map[string]any{"t": "friend", "op": "add", "name": "Nobody"})
	if m := a.next("error"); m["code"] != "no_such_player" {
		t.Fatalf("%v", m)
	}
	a.send(map[string]any{"t": "friend", "op": "add", "name": "Anna"})
	a.next("error")
	// removing ends it on both sides
	a.send(map[string]any{"t": "friend", "op": "remove", "name": "Bryan"})
	if m := a.next("social"); len(names(m["friends"])) != 0 {
		t.Fatalf("removed: %v", m)
	}
}

func TestTwoRequestsThatCrossMakeFriends(t *testing.T) {
	_, addr := newTestServer(t)
	a := register(t, addr, "Cross1")
	b := register(t, addr, "Cross2")
	a.send(map[string]any{"t": "friend", "op": "add", "name": "Cross2"})
	a.next("social")
	b.next("social")
	b.send(map[string]any{"t": "friend", "op": "add", "name": "Cross1"})
	if m := b.next("social"); len(names(m["friends"])) != 1 {
		t.Fatalf("%v", m)
	}
}

func TestRivalsShowTheRecordAndAChallengeStartsAMatch(t *testing.T) {
	lobby, addr := newTestServer(t)
	a := register(t, addr, "Kazuya")
	b := register(t, addr, "Jin")
	// only friends can be challenged
	a.send(map[string]any{"t": "challenge", "name": "Jin"})
	if m := a.next("error"); m["code"] != "not_friends" {
		t.Fatalf("%v", m)
	}
	a.send(map[string]any{"t": "friend", "op": "add", "name": "Jin"})
	a.until("social")
	b.send(map[string]any{"t": "friend", "op": "add", "name": "Kazuya"})
	for m := b.until("social"); len(names(m["friends"])) != 1; m = b.until("social") {
	}
	a.send(map[string]any{"t": "challenge", "name": "Jin"})
	a.until("challenge_sent")
	if m := b.until("challenged"); m["name"] != "Kazuya" {
		t.Fatalf("%v", m)
	}
	b.send(map[string]any{"t": "challenge_answer", "name": "Kazuya", "ok": true})
	// the challenger stands on the 1P side, the match is unrated
	p := a.until("proposal")
	if p["side"] != "p1" || p["mode"] != "friendly" {
		t.Fatalf("%v", p)
	}
	match := p["match"].(string)
	b.until("proposal")
	a.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
	b.send(map[string]any{"t": "check", "match": match, "ok": true, "rtt": 30})
	a.until("go")
	b.until("go")
	a.send(map[string]any{"t": "result", "match": match, "winner": "me"})
	b.send(map[string]any{"t": "result", "match": match, "winner": "opponent"})
	if m := a.until("rated"); m["change"].(float64) != 0 || m["rating"].(float64) != 1500 {
		t.Fatalf("a friendly match changed the rating: %v", m)
	}
	b.until("rated")
	// the record against each other, on a rival's row and on a profile
	b.send(map[string]any{"t": "rival", "op": "add", "name": "Kazuya"})
	if r := rowOf(b.until("social")["rivals"], "Kazuya"); r == nil || r["w"].(float64) != 0 || r["l"].(float64) != 1 {
		t.Fatalf("rival row: %v", r)
	}
	a.send(map[string]any{"t": "profile", "name": "Jin"})
	if m := a.until("profile"); m["w"].(float64) != 1 || m["l"].(float64) != 0 || m["friend"] != true || m["rival"] != false {
		t.Fatalf("profile: %v", m)
	}
	// a declined challenge, and one that ran out
	a.send(map[string]any{"t": "challenge", "name": "Jin"})
	b.until("challenged")
	b.send(map[string]any{"t": "challenge_answer", "name": "Kazuya", "ok": false})
	a.until("challenge_declined")
	a.send(map[string]any{"t": "challenge", "name": "Jin"})
	b.until("challenged")
	lobby.mu.Lock()
	for k := range lobby.challenges {
		lobby.challenges[k] = time.Now().Add(-time.Minute)
	}
	lobby.mu.Unlock()
	b.send(map[string]any{"t": "challenge_answer", "name": "Kazuya", "ok": true})
	if m := b.until("error"); m["code"] != "expired" {
		t.Fatalf("%v", m)
	}
}

func deflated(pix []byte) string {
	var z bytes.Buffer
	w := zlib.NewWriter(&z)
	w.Write(pix)
	w.Close()
	return base64.StdEncoding.EncodeToString(z.Bytes())
}

func TestProfilePictures(t *testing.T) {
	lobby, addr := newTestServer(t)
	a := register(t, addr, "Painter")
	b := register(t, addr, "Viewer")
	pix := make([]byte, avatarBytes)
	for i := range pix {
		pix[i] = byte(i * 7)
	}
	a.send(map[string]any{"t": "avatar_set", "data": deflated(pix)})
	hash := a.next("avatar_set")["hash"].(string)
	if len(hash) != 16 {
		t.Fatalf("hash %q", hash)
	}
	b.send(map[string]any{"t": "avatar", "name": "Painter"})
	m := b.next("avatar")
	raw, _ := base64.StdEncoding.DecodeString(m["data"].(string))
	zr, err := zlib.NewReader(bytes.NewReader(raw))
	if err != nil {
		t.Fatal(err)
	}
	got, _ := io.ReadAll(zr)
	if m["hash"] != hash || !bytes.Equal(got, pix) {
		t.Fatalf("the picture came back different (%d bytes)", len(got))
	}
	// what is not a 96x96 picture is refused: the wrong size, not deflated, a stream that would inflate without end
	for _, bad := range []string{deflated(pix[:100]), deflated(append(pix, 1)), base64.StdEncoding.EncodeToString(pix[:500]), "!!!", deflated(make([]byte, 5<<20))} {
		a.send(map[string]any{"t": "avatar_set", "data": bad})
		if e := a.next("error"); e["code"] != "bad_picture" {
			t.Fatalf("%v", e)
		}
	}
	// it survives a restart of the store, and can be taken away
	lobby.store.Flush()
	st, _ := OpenStore(lobby.store.dir)
	if p := st.ByName("painter"); p == nil || p.Avatar != hash || st.AvatarOf(p) == nil {
		t.Fatalf("not kept")
	}
	a.send(map[string]any{"t": "avatar_set", "data": ""})
	if a.next("avatar_set")["hash"] != "" {
		t.Fatal("not cleared")
	}
	b.send(map[string]any{"t": "avatar", "name": "Painter"})
	if m := b.next("avatar"); m["hash"] != "" || m["data"] != "" {
		t.Fatalf("%v", m)
	}
}

func TestSocialListsSurviveARestart(t *testing.T) {
	lobby, addr := newTestServer(t)
	a := register(t, addr, "Keeper1")
	b := register(t, addr, "Keeper2")
	a.send(map[string]any{"t": "friend", "op": "add", "name": "Keeper2"})
	a.next("social")
	b.next("social")
	b.send(map[string]any{"t": "friend", "op": "accept", "name": "Keeper1"})
	b.next("social")
	a.send(map[string]any{"t": "rival", "op": "add", "name": "Keeper2"})
	a.until("social")
	a.send(map[string]any{"t": "social"})
	a.until("social")
	lobby.mu.Lock()
	lobby.store.NoteVersus(lobby.store.ByName("Keeper1"), lobby.store.ByName("Keeper2"))
	lobby.mu.Unlock()
	if err := lobby.store.Flush(); err != nil {
		t.Fatal(err)
	}
	st, err := OpenStore(lobby.store.dir)
	if err != nil {
		t.Fatal(err)
	}
	p, q := st.ByName("Keeper1"), st.ByName("Keeper2")
	if !has(p.Friends, q.ID) || !has(q.Friends, p.ID) || !has(p.Rivals, q.ID) {
		t.Fatalf("lists lost: %+v", p)
	}
	if w, l := st.VersusOf(p, q); w != 1 || l != 0 {
		t.Fatalf("record lost: %d-%d", w, l)
	}
}
