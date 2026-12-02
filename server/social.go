package main

// Friends, rivals, profile pictures and challenges.
//
// Friends go both ways and need a yes: A asks, B accepts. A rival is one way and needs no yes - it is the player's
// own list of people to beat; the server keeps the record against everyone played, so a rival row shows the score.
// A friend who is online and free can be challenged: a yes starts a match between the two (unrated, mode "friendly").
// A profile picture is 96x96 RGB, sent deflated: no image format is parsed here, only a length is checked.

import (
	"bytes"
	"compress/zlib"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"io"
	"log"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"time"
)

const (
	maxFriends    = 100
	maxRequests   = 50
	maxRivals     = 20
	maxVersus     = 300
	avatarSide    = 96
	avatarBytes   = avatarSide * avatarSide * 3
	challengeLife = 30 * time.Second
)

func has(list []string, id string) bool {
	for _, x := range list {
		if x == id {
			return true
		}
	}
	return false
}

func without(list []string, id string) []string {
	out := list[:0]
	for _, x := range list {
		if x != id {
			out = append(out, x)
		}
	}
	return out
}

// ------------------------------------------------------------------ the store's side

func (s *Store) ByName(name string) *Player {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.byName[strings.ToLower(strings.TrimSpace(name))]
}

func (s *Store) ByID(id string) *Player {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.byID[id]
}

// FriendAsk: a asks b. If b had already asked a, the two are friends at once. Returns "friends", "asked" or an error code.
func (s *Store) FriendAsk(a, b *Player) string {
	s.mu.Lock()
	defer s.mu.Unlock()
	switch {
	case a == b:
		return "bad_request"
	case has(a.Friends, b.ID):
		return "friends"
	case len(a.Friends) >= maxFriends || len(b.Friends) >= maxFriends:
		return "list_full"
	}
	s.dirty = true
	if has(a.Requests, b.ID) {
		a.Requests = without(a.Requests, b.ID)
		a.Friends = append(a.Friends, b.ID)
		b.Friends = append(b.Friends, a.ID)
		return "friends"
	}
	if !has(b.Requests, a.ID) {
		if len(b.Requests) >= maxRequests {
			return "list_full"
		}
		b.Requests = append(b.Requests, a.ID)
	}
	return "asked"
}

// FriendDrop: a takes back what there is between a and b - the friendship, a's request to b, or b's request to a.
func (s *Store) FriendDrop(a, b *Player) {
	s.mu.Lock()
	defer s.mu.Unlock()
	a.Friends, b.Friends = without(a.Friends, b.ID), without(b.Friends, a.ID)
	a.Requests, b.Requests = without(a.Requests, b.ID), without(b.Requests, a.ID)
	s.dirty = true
}

func (s *Store) RivalSet(a, b *Player, on bool) string {
	s.mu.Lock()
	defer s.mu.Unlock()
	if a == b {
		return "bad_request"
	}
	a.Rivals = without(a.Rivals, b.ID)
	if on {
		if len(a.Rivals) >= maxRivals {
			return "list_full"
		}
		a.Rivals = append(a.Rivals, b.ID)
	}
	s.dirty = true
	return ""
}

// NoteVersus counts a finished match in both players' records against each other.
func (s *Store) NoteVersus(winner, loser *Player) {
	s.mu.Lock()
	defer s.mu.Unlock()
	now := time.Now().UTC()
	for i, p := range [2]*Player{winner, loser} {
		other := loser
		if i == 1 {
			other = winner
		}
		if p.Versus == nil {
			p.Versus = map[string]*VS{}
		}
		v := p.Versus[other.ID]
		if v == nil {
			if len(p.Versus) >= maxVersus { // the one not met for longest goes (never a rival's or a friend's)
				oldest := ""
				for id, x := range p.Versus {
					if has(p.Rivals, id) || has(p.Friends, id) {
						continue
					}
					if oldest == "" || x.Last.Before(p.Versus[oldest].Last) {
						oldest = id
					}
				}
				delete(p.Versus, oldest)
			}
			v = &VS{}
			p.Versus[other.ID] = v
		}
		if i == 0 {
			v.Wins++
		} else {
			v.Losses++
		}
		v.Last = now
	}
	s.dirty = true
}

// VersusOf: a's wins and losses against b.
func (s *Store) VersusOf(a, b *Player) (int, int) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if v := a.Versus[b.ID]; v != nil {
		return v.Wins, v.Losses
	}
	return 0, 0
}

// SetAvatar keeps a player's picture (nil: none) and returns its hash.
func (s *Store) SetAvatar(p *Player, deflated []byte) (string, error) {
	dir := filepath.Join(s.dir, "avatars")
	file := filepath.Join(dir, p.ID)
	hash := ""
	if deflated == nil {
		os.Remove(file)
	} else {
		if err := os.MkdirAll(dir, 0o700); err != nil {
			return "", err
		}
		if err := os.WriteFile(file, deflated, 0o600); err != nil {
			return "", err
		}
		sum := sha256.Sum256(deflated)
		hash = hex.EncodeToString(sum[:8])
	}
	s.mu.Lock()
	p.Avatar = hash
	s.dirty = true
	s.mu.Unlock()
	return hash, nil
}

func (s *Store) AvatarOf(p *Player) []byte {
	s.mu.Lock()
	hash := p.Avatar
	s.mu.Unlock()
	if hash == "" {
		return nil
	}
	b, err := os.ReadFile(filepath.Join(s.dir, "avatars", p.ID))
	if err != nil {
		return nil
	}
	return b
}

// checkAvatar: the base64 of a zlib stream that inflates to exactly 96x96 RGB. Returns the stream as it is kept.
func checkAvatar(data string) []byte {
	if len(data) > 60000 {
		return nil
	}
	raw, err := base64.StdEncoding.DecodeString(data)
	if err != nil || len(raw) < 8 {
		return nil
	}
	zr, err := zlib.NewReader(bytes.NewReader(raw))
	if err != nil {
		return nil
	}
	defer zr.Close()
	pix, err := io.ReadAll(io.LimitReader(zr, avatarBytes+1))
	if err != nil || len(pix) != avatarBytes {
		return nil
	}
	return raw
}

// ------------------------------------------------------------------ the lobby's side

// where a player is right now, for their friends' lists
func (l *Lobby) presence(p *Player) string {
	s := l.sessions[p.ID]
	switch {
	case s == nil:
		return "offline"
	case s.match != nil && s.match.state == "playing":
		return "playing"
	case s.room != nil:
		return "lobby"
	case s.queue != nil:
		return "queued"
	}
	return "online"
}

func (l *Lobby) personRow(me, p *Player) map[string]any {
	snap := l.store.Snapshot(p)
	row := map[string]any{"name": snap.Name, "rating": snap.Rating, "games": snap.Games, "wins": snap.Wins,
		"avatar": snap.Avatar, "status": l.presence(p), "w": 0, "l": 0}
	row["w"], row["l"] = l.store.VersusOf(me, p)
	if s := l.sessions[p.ID]; s != nil && s.room != nil && !s.room.private {
		row["room"] = s.room.code
	}
	return row
}

// sendSocial: a player's whole social state - friends, requests both ways, rivals, and who they have played most.
func (l *Lobby) sendSocial(s *Session) {
	me := l.store.Snapshot(s.player)
	rows := func(ids []string) []map[string]any {
		out := []map[string]any{}
		for _, id := range ids {
			if p := l.store.ByID(id); p != nil {
				out = append(out, l.personRow(s.player, p))
			}
		}
		sort.SliceStable(out, func(i, j int) bool {
			oi, oj := out[i]["status"] != "offline", out[j]["status"] != "offline"
			if oi != oj {
				return oi
			}
			return strings.ToLower(out[i]["name"].(string)) < strings.ToLower(out[j]["name"].(string))
		})
		return out
	}
	// requests this player sent and that are still open: whoever has them in their list
	sent := []string{}
	l.store.mu.Lock()
	for _, p := range l.store.byID {
		if has(p.Requests, me.ID) {
			sent = append(sent, p.Name)
		}
	}
	// the three most played who are neither friend nor rival: "rival?" suggestions
	type played struct {
		id string
		n  int
	}
	var most []played
	for id, v := range s.player.Versus {
		if !has(me.Rivals, id) && v.Wins+v.Losses >= 3 {
			most = append(most, played{id, v.Wins + v.Losses})
		}
	}
	l.store.mu.Unlock()
	sort.Strings(sent)
	sort.Slice(most, func(i, j int) bool {
		return most[i].n > most[j].n || (most[i].n == most[j].n && most[i].id < most[j].id)
	})
	if len(most) > 3 {
		most = most[:3]
	}
	var suggest []string
	for _, m := range most {
		suggest = append(suggest, m.id)
	}
	s.Send(map[string]any{"t": "social", "friends": rows(me.Friends), "requests": rows(me.Requests), "sent": sent,
		"rivals": rows(me.Rivals), "suggested": rows(suggest), "avatar": me.Avatar})
}

// tellFriends: this player's friends (and those who have them as a rival) who are online get their lists again.
func (l *Lobby) tellFriends(p *Player) {
	me := l.store.Snapshot(p)
	for _, id := range me.Friends {
		if fs := l.sessions[id]; fs != nil && fs.social {
			l.sendSocial(fs)
		}
	}
	for id, fs := range l.sessions {
		if fs.social && !has(me.Friends, id) && has(l.store.Snapshot(fs.player).Rivals, p.ID) {
			l.sendSocial(fs)
		}
	}
}

func (l *Lobby) handleSocial(s *Session, m *inMsg) bool {
	target := func() *Player {
		p := l.store.ByName(m.Name)
		if p == nil {
			s.sendError("no_such_player", "nobody has that name")
		}
		return p
	}
	switch m.T {
	case "social":
		s.social = true
		l.sendSocial(s)
	case "friend":
		p := target()
		if p == nil {
			return true
		}
		switch m.Op {
		case "add", "accept":
			if r := l.store.FriendAsk(s.player, p); r != "friends" && r != "asked" {
				s.sendError(r, "that did not work")
				return true
			}
		case "decline", "remove", "cancel":
			l.store.FriendDrop(s.player, p)
		default:
			s.sendError("bad_request", "friend: add, accept, decline, remove or cancel")
			return true
		}
		l.sendSocial(s)
		if ps := l.sessions[p.ID]; ps != nil {
			l.sendSocial(ps)
		}
	case "rival":
		p := target()
		if p == nil {
			return true
		}
		if r := l.store.RivalSet(s.player, p, m.Op != "remove"); r != "" {
			s.sendError(r, "that did not work")
			return true
		}
		l.sendSocial(s)
	case "avatar_set":
		var kept []byte
		if m.Data != "" {
			if kept = checkAvatar(m.Data); kept == nil {
				s.sendError("bad_picture", "the picture must be 96x96")
				return true
			}
		}
		hash, err := l.store.SetAvatar(s.player, kept)
		if err != nil {
			s.sendError("busy", "try again")
			return true
		}
		s.Send(map[string]any{"t": "avatar_set", "hash": hash})
		l.tellFriends(s.player)
		if s.room != nil {
			l.roomChanged(s.room)
		}
	case "avatar":
		p := target()
		if p == nil {
			return true
		}
		b := l.store.AvatarOf(p)
		s.Send(map[string]any{"t": "avatar", "name": l.store.Snapshot(p).Name, "hash": l.store.Snapshot(p).Avatar,
			"data": base64.StdEncoding.EncodeToString(b)})
	case "profile":
		p := target()
		if p == nil {
			return true
		}
		row := l.personRow(s.player, p)
		row["t"] = "profile"
		me := l.store.Snapshot(s.player)
		row["friend"], row["rival"] = has(me.Friends, p.ID), has(me.Rivals, p.ID)
		row["chars"] = l.store.CharsOf(p)
		s.Send(row)
	case "challenge":
		p := target()
		if p == nil {
			return true
		}
		ps := l.sessions[p.ID]
		switch {
		case !has(l.store.Snapshot(s.player).Friends, p.ID):
			s.sendError("not_friends", "only friends can be challenged")
		case s.match != nil || s.room != nil:
			s.sendError("busy", "you are in a match or a lobby")
		case ps == nil || ps.match != nil || ps.room != nil:
			s.sendError("not_free", "they are not free right now")
		case ps.client != s.client:
			s.sendError("other_version", "they are on another version of the client")
		default:
			l.challenges[keyOf2(s.player.ID, p.ID)] = time.Now()
			ps.Send(map[string]any{"t": "challenged", "name": s.player.Name, "rating": l.store.Snapshot(s.player).Rating, "seconds": int(challengeLife.Seconds())})
			s.Send(map[string]any{"t": "challenge_sent", "name": l.store.Snapshot(p).Name})
		}
	case "challenge_answer":
		p := target() // the challenger
		if p == nil {
			return true
		}
		k := keyOf2(p.ID, s.player.ID)
		at, ok := l.challenges[k]
		delete(l.challenges, k)
		ps := l.sessions[p.ID]
		switch {
		case !ok || time.Since(at) > challengeLife:
			s.sendError("expired", "that challenge is over")
		case ps == nil:
			s.sendError("not_free", "they have gone")
		case !m.OK:
			ps.Send(map[string]any{"t": "challenge_declined", "name": s.player.Name})
		case s.match != nil || s.room != nil || ps.match != nil || ps.room != nil || ps.client != s.client:
			s.sendError("not_free", "one of you is not free any more")
			ps.Send(map[string]any{"t": "challenge_declined", "name": s.player.Name})
		default:
			l.unqueue(s)
			l.unqueue(ps)
			l.proposeDirect(ps, s, "friendly", false, time.Now())
			log.Printf("challenge: %s vs %s", p.Name, s.player.Name)
		}
	default:
		return false
	}
	return true
}

// keyOf2 keeps the order: who challenged whom.
func keyOf2(from, to string) pairKey { return pairKey{from, to} }
