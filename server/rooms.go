package main

// Player-made lobbies and tournaments.
//
// A lobby is a room of up to 8 players with a line. The two at the front who are ready play; when their match ends
// the line moves ("winner": the winner stays at the front and the loser goes to the back; "rotate": both go to the
// back) and the next two play. Nobody watches a match from here - the others see who is playing and how it ended.
//
// A tournament is a room that becomes a single-elimination bracket when its host starts it: seeded by rating, byes
// for the top seeds when the field is not a power of two. All matches of a round that can be played are started at
// once. A series is first to 1 or 2 wins (bo 1 or 3): the fights of one session count in order, and a series that is
// not decided yet is started again. A player who is not there loses by default after tournamentWait; two players
// whose PCs cannot reach each other twice: the higher seed goes through.
//
// Rooms are unrated (mode "lobby" / "tournament"); every match still counts in the players' records against each
// other. A room is for one client version: the games of two versions would not stay in step.

import (
	"log"
	"sort"
	"strings"
	"time"
)

const (
	maxRooms       = 200
	roomIdle       = 30 * time.Minute // a room nobody did anything in for this long is closed
	tournamentWait = 90 * time.Second // a player not there for their match this long loses it
	chatMax        = 200
	chatKeep       = 30
)

type Member struct {
	p      *Player
	ready  bool
	wins   int
	streak int
	seed   int // tournament: 1 = top seed
	out    bool
}

type TMatch struct {
	a, b    *Player // nil: not known yet; b nil with bye: a goes through
	bye     bool
	winner  *Player
	score   [2]int
	match   *Match
	tries   int
	noShow  [2]int    // proposals a player who is here let run out (three: the match goes to the other)
	since   time.Time // both players known since
	outcome string
}

type Room struct {
	id, code, name string
	kind           string // lobby, tournament
	private        bool
	size           int
	rule           string // winner, rotate
	bo             int
	hardcore       bool // its matches are played in hardcore mode
	client         string
	host           *Player
	members        []*Member // a lobby's line, front first
	match          *Match    // a lobby's match in play or proposed
	now            [2]string // who is playing (names)
	last           string    // how the last match ended, in words
	failed         map[pairKey]time.Time
	chat           []map[string]any
	touched        time.Time
	// tournament
	started  bool
	rounds   [][]*TMatch
	champion string
}

func (r *Room) member(p *Player) *Member {
	for _, m := range r.members {
		if m.p == p {
			return m
		}
	}
	return nil
}

func cleanText(s string, limit int) string {
	s = strings.Map(func(c rune) rune {
		if c < 0x20 || c == 0x7f {
			return -1
		}
		return c
	}, strings.TrimSpace(s))
	if r := []rune(s); len(r) > limit {
		s = string(r[:limit])
	}
	return s
}

// ------------------------------------------------------------------ what the clients are told

func (l *Lobby) roomState(r *Room) map[string]any {
	members := []map[string]any{}
	for _, m := range r.members {
		snap := l.store.Snapshot(m.p)
		members = append(members, map[string]any{"name": snap.Name, "rating": snap.Rating, "avatar": snap.Avatar, "ready": m.ready,
			"wins": m.wins, "streak": m.streak, "here": l.sessions[m.p.ID] != nil, "seed": m.seed, "out": m.out})
	}
	chat := r.chat
	if chat == nil {
		chat = []map[string]any{}
	}
	st := map[string]any{"t": "room", "id": r.id, "code": r.code, "name": r.name, "kind": r.kind, "private": r.private, "size": r.size,
		"rule": r.rule, "bo": r.bo, "hardcore": r.hardcore, "host": l.store.Snapshot(r.host).Name, "members": members, "playing": r.now, "last": r.last,
		"started": r.started, "champion": r.champion, "chat": chat}
	if r.kind == "tournament" && r.started {
		name := func(p *Player) string {
			if p == nil {
				return ""
			}
			return l.store.Snapshot(p).Name
		}
		rounds := [][]map[string]any{}
		for _, round := range r.rounds {
			row := []map[string]any{}
			for _, tm := range round {
				state := "waiting"
				switch {
				case tm.winner != nil:
					state = "done"
				case tm.match != nil && tm.match.state == "playing":
					state = "playing"
				case tm.a != nil && tm.b != nil:
					state = "ready"
				}
				row = append(row, map[string]any{"a": name(tm.a), "b": name(tm.b), "winner": name(tm.winner), "score": tm.score, "state": state, "bye": tm.bye, "outcome": tm.outcome})
			}
			rounds = append(rounds, row)
		}
		st["rounds"] = rounds
	}
	return st
}

func (l *Lobby) roomChanged(r *Room) {
	st := l.roomState(r)
	for _, m := range r.members {
		if s := l.sessions[m.p.ID]; s != nil && s.room == r {
			s.Send(st)
		}
	}
}

func (l *Lobby) roomList(s *Session) {
	rows := []map[string]any{}
	for _, r := range l.rooms {
		if r.private || r.client != s.client {
			continue
		}
		rows = append(rows, map[string]any{"code": r.code, "name": r.name, "kind": r.kind, "players": len(r.members), "size": r.size,
			"host": l.store.Snapshot(r.host).Name, "rule": r.rule, "bo": r.bo, "hardcore": r.hardcore, "started": r.started})
	}
	sort.Slice(rows, func(i, j int) bool { return rows[i]["code"].(string) < rows[j]["code"].(string) })
	s.Send(map[string]any{"t": "rooms", "rooms": rows})
}

// ------------------------------------------------------------------ joining and leaving

func (l *Lobby) roomCode() string {
	const letters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789" // (none that read alike)
	for {
		b := []byte(randHex(3))
		code := make([]byte, 5)
		for i := range code {
			code[i] = letters[int(b[i]*7+b[(i+1)%len(b)])%len(letters)]
		}
		if l.roomByCode(string(code)) == nil {
			return string(code)
		}
	}
}

func (l *Lobby) roomByCode(code string) *Room {
	code = strings.ToUpper(strings.TrimSpace(code))
	for _, r := range l.rooms {
		if r.code == code {
			return r
		}
	}
	return nil
}

func (l *Lobby) roomCreate(s *Session, m *inMsg) {
	if s.match != nil || s.room != nil {
		s.sendError("busy", "leave your match or lobby first")
		return
	}
	if len(l.rooms) >= maxRooms {
		s.sendError("busy", "too many lobbies right now")
		return
	}
	r := &Room{id: randHex(6), code: l.roomCode(), name: cleanText(m.Name, 32), kind: "lobby", private: m.Private, size: m.Size, rule: m.Rule,
		bo: m.Bo, hardcore: m.Hardcore, client: s.client, host: s.player, failed: map[pairKey]time.Time{}, touched: time.Now()}
	if m.Kind == "tournament" {
		r.kind = "tournament"
		if r.size != 4 && r.size != 8 && r.size != 16 {
			r.size = 8
		}
		r.rule = ""
		if r.bo != 3 {
			r.bo = 1
		}
	} else {
		r.size = min(max(r.size, 2), 8)
		if r.rule != "rotate" {
			r.rule = "winner"
		}
		r.bo = 1
	}
	if r.name == "" {
		r.name = s.player.Name + "'s " + r.kind
	}
	l.rooms[r.id] = r
	l.unqueue(s)
	r.members = append(r.members, &Member{p: s.player, ready: true})
	s.room = r
	log.Printf("room %s (%s, %s) made by %s", r.code, r.kind, r.name, s.player.Name)
	l.roomChanged(r)
	l.tellFriends(s.player)
}

func (l *Lobby) roomJoin(s *Session, m *inMsg) {
	r := l.roomByCode(m.Code)
	switch {
	case s.match != nil:
		s.sendError("busy", "you are in a match")
	case r == nil:
		s.sendError("no_such_room", "no lobby has that code")
	case s.room == r:
		l.roomChanged(r)
	case s.room != nil:
		s.sendError("busy", "leave your lobby first")
	case r.client != s.client:
		s.sendError("other_version", "that lobby is on another version of the client")
	case r.member(s.player) != nil: // back after a disconnect: the place is still theirs
		s.room = r
		l.unqueue(s)
		l.roomChanged(r)
	case r.kind == "tournament" && r.started:
		s.sendError("started", "that tournament has started")
	case len(r.members) >= r.size:
		s.sendError("full", "that lobby is full")
	default:
		l.unqueue(s)
		r.members = append(r.members, &Member{p: s.player, ready: true})
		s.room = r
		r.touched = time.Now()
		l.roomChanged(r)
		l.tellFriends(s.player)
	}
}

// roomLeave takes a player out of their room for good (a kick, a leave). In a started tournament they stay in the
// bracket as "out": whoever they were to play goes through.
func (l *Lobby) roomLeave(r *Room, p *Player) {
	mem := r.member(p)
	if mem == nil {
		return
	}
	if s := l.sessions[p.ID]; s != nil && s.room == r {
		s.room = nil
		s.Send(map[string]any{"t": "room_left", "code": r.code})
		if s.match != nil && s.match.room == r && s.match.state == "proposal" {
			l.cancel(s.match, "opponent_left", s.match.slotOf(p))
		}
	}
	if r.kind == "tournament" && r.started {
		mem.out = true
	} else {
		for i, x := range r.members {
			if x == mem {
				r.members = append(r.members[:i], r.members[i+1:]...)
				break
			}
		}
	}
	stay := 0
	for _, x := range r.members {
		if !x.out {
			stay++
		}
	}
	if stay == 0 {
		delete(l.rooms, r.id)
		log.Printf("room %s closed", r.code)
		return
	}
	if r.host == p { // the host's room goes to whoever has been in it longest
		for _, x := range r.members {
			if !x.out {
				r.host = x.p
				break
			}
		}
	}
	l.roomChanged(r)
}

// ------------------------------------------------------------------ a lobby's line

func (l *Lobby) free(p *Player) *Session {
	if s := l.sessions[p.ID]; s != nil && s.match == nil {
		return s
	}
	return nil
}

// lobbyNext starts the next match of a lobby when none is on: the first two in the line who are ready, there, and
// whose PCs did not fail to connect a moment ago.
func (l *Lobby) lobbyNext(r *Room, now time.Time) {
	if r.kind != "lobby" || r.match != nil {
		return
	}
	for k, t := range r.failed {
		if now.Sub(t) > 2*time.Minute {
			delete(r.failed, k)
		}
	}
	for i, a := range r.members {
		sa := l.free(a.p)
		if !a.ready || sa == nil || sa.room != r {
			continue
		}
		for _, b := range r.members[i+1:] {
			sb := l.free(b.p)
			if !b.ready || sb == nil || sb.room != r {
				continue
			}
			if _, bad := r.failed[keyOf(a.p.ID, b.p.ID)]; bad {
				continue
			}
			m := l.proposeDirect(sa, sb, "lobby", r.hardcore, now)
			m.room = r
			r.match = m
			r.now = [2]string{a.p.Name, b.p.Name}
			r.touched = now
			l.roomChanged(r)
			return
		}
	}
}

func (r *Room) toBack(p *Player) {
	for i, m := range r.members {
		if m.p == p {
			r.members = append(append(r.members[:i:i], r.members[i+1:]...), m)
			return
		}
	}
}

func (r *Room) toFront(p *Player) {
	for i, m := range r.members {
		if m.p == p {
			rest := append(append([]*Member{}, r.members[:i]...), r.members[i+1:]...)
			r.members = append([]*Member{m}, rest...)
			return
		}
	}
}

// roomMatchOver: a room's match ended (winnerID "" - nobody won: disputed, abandoned) or its proposal fell through
// (cancelled: why; drop: the slot that left or never answered, -1 none).
func (l *Lobby) roomMatchOver(m *Match, winnerID, outcome string, cancelled bool, drop int) {
	r := m.room
	if r == nil || l.rooms[r.id] != r {
		return
	}
	r.touched = time.Now()
	if r.kind == "tournament" {
		l.tournamentMatchOver(r, m, winnerID, outcome, cancelled, drop)
		return
	}
	if r.match != m {
		return
	}
	r.match = nil
	r.now = [2]string{}
	a, b := m.players[0], m.players[1]
	switch {
	case cancelled:
		if drop >= 0 { // did not answer or left: not ready until they say so, and to the back
			if mem := r.member(m.players[drop]); mem != nil {
				mem.ready = false
				r.toBack(mem.p)
			}
			r.last = m.players[drop].Name + " was not there"
		} else { // their PCs could not connect: the second of the two to the back, the pair kept apart for a while
			r.failed[keyOf(a.ID, b.ID)] = time.Now()
			r.toBack(b)
			r.last = a.Name + " and " + b.Name + " could not connect"
		}
	case winnerID == "":
		r.toBack(a)
		r.toBack(b)
		r.last = a.Name + " vs " + b.Name + ": no result"
	default:
		w, lo := a, b
		if b.ID == winnerID {
			w, lo = b, a
		}
		if mw := r.member(w); mw != nil {
			mw.wins++
			mw.streak++
		}
		if ml := r.member(lo); ml != nil {
			ml.streak = 0
		}
		if r.rule == "rotate" {
			r.toBack(w)
			r.toBack(lo)
		} else {
			r.toBack(lo)
			r.toFront(w)
		}
		r.last = w.Name + " beat " + lo.Name
	}
	l.roomChanged(r)
}

// ------------------------------------------------------------------ tournaments

func (l *Lobby) tournamentStart(r *Room) {
	// seeds by rating, the best first
	sort.SliceStable(r.members, func(i, j int) bool { return r.members[i].p.Rating > r.members[j].p.Rating })
	n := len(r.members)
	size := 2
	for size < n {
		size *= 2
	}
	for i, m := range r.members {
		m.seed = i + 1
		m.ready = true
	}
	// the standard bracket order: 1 v size, then so that 1 and 2 can only meet in the final
	order := []int{1, 2}
	for len(order) < size {
		next := make([]int, 0, len(order)*2)
		for _, s := range order {
			next = append(next, s, len(order)*2+1-s)
		}
		order = next
	}
	seeded := func(seed int) *Player {
		if seed <= n {
			return r.members[seed-1].p
		}
		return nil
	}
	now := time.Now()
	var first []*TMatch
	for i := 0; i < size; i += 2 {
		tm := &TMatch{a: seeded(order[i]), b: seeded(order[i+1]), since: now}
		if tm.b == nil {
			tm.bye, tm.winner, tm.outcome = true, tm.a, "bye"
		}
		first = append(first, tm)
	}
	r.rounds = [][]*TMatch{first}
	for k := size / 4; k >= 1; k /= 2 {
		round := make([]*TMatch, k)
		for i := range round {
			round[i] = &TMatch{}
		}
		r.rounds = append(r.rounds, round)
	}
	r.started = true
	r.touched = now
	l.tournamentAdvance(r, now)
	log.Printf("tournament %s starts: %d players", r.code, n)
}

// tournamentAdvance moves winners on and names the champion.
func (l *Lobby) tournamentAdvance(r *Room, now time.Time) {
	for ri, round := range r.rounds {
		for i, tm := range round {
			if tm.winner == nil {
				continue
			}
			if ri == len(r.rounds)-1 {
				if r.champion == "" {
					r.champion = tm.winner.Name
					r.last = tm.winner.Name + " wins the tournament"
					log.Printf("tournament %s: %s wins", r.code, r.champion)
				}
				continue
			}
			next := r.rounds[ri+1][i/2]
			slot := &next.a
			if i%2 == 1 {
				slot = &next.b
			}
			if *slot == nil {
				*slot = tm.winner
				if next.a != nil && next.b != nil {
					next.since = now
				}
			}
		}
	}
}

func (l *Lobby) tournamentTick(r *Room, now time.Time) {
	if !r.started || r.champion != "" {
		return
	}
	changed := false
	for _, round := range r.rounds {
		for _, tm := range round {
			if tm.winner != nil || tm.a == nil || tm.b == nil || tm.match != nil {
				continue
			}
			here := func(p *Player) bool {
				mem := r.member(p)
				s := l.sessions[p.ID]
				return mem != nil && !mem.out && s != nil && s.room == r
			}
			ha, hb := here(tm.a), here(tm.b)
			outA, outB := r.member(tm.a) == nil || r.member(tm.a).out, r.member(tm.b) == nil || r.member(tm.b).out
			late := now.Sub(tm.since) > tournamentWait
			switch {
			case outA && outB, late && !ha && !hb:
				tm.winner, tm.outcome = tm.a, "nobody there"
			case outB, late && ha && !hb:
				tm.winner, tm.outcome = tm.a, "default"
			case outA, late && hb && !ha:
				tm.winner, tm.outcome = tm.b, "default"
			case ha && hb && l.free(tm.a) != nil && l.free(tm.b) != nil:
				m := l.proposeDirect(l.sessions[tm.a.ID], l.sessions[tm.b.ID], "tournament", r.hardcore, now)
				m.room = r
				tm.match = m
			default:
				continue
			}
			changed = true
		}
	}
	if changed {
		l.tournamentAdvance(r, now)
		r.touched = now
		l.roomChanged(r)
	}
}

func (l *Lobby) tournamentMatchOver(r *Room, m *Match, winnerID, outcome string, cancelled bool, drop int) {
	var tm *TMatch
	for _, round := range r.rounds {
		for _, x := range round {
			if x.match == m {
				tm = x
			}
		}
	}
	if tm == nil {
		return
	}
	tm.match = nil
	now := time.Now()
	need := (r.bo + 1) / 2
	switch {
	case cancelled && drop >= 0:
		// gone or silent for the check: the wait for them goes on (tournamentWait from when the match was due); here
		// but silent three times: the other goes through
		slot := 0
		if m.players[drop] == tm.b {
			slot = 1
		}
		if tm.noShow[slot]++; tm.noShow[slot] >= 3 {
			tm.winner, tm.outcome = tm.a, "default"
			if slot == 0 {
				tm.winner = tm.b
			}
		}
	case cancelled, winnerID == "":
		// could not connect, or no agreed result: once more, then the higher seed (a) goes through
		if tm.tries++; tm.tries >= 2 {
			tm.winner, tm.outcome = tm.a, "no result"
		}
	default:
		// the fights of the session in order, until the series is decided; a session with no usable fights counts one
		fights, _ := agreedFights(m, outcome)
		counted := false
		for _, f := range fights {
			if f.Draw || tm.score[0] >= need || tm.score[1] >= need {
				continue
			}
			// fight sides are the match's: side 0 is m.players[0]
			side := f.Winner
			if m.players[side] == tm.a {
				tm.score[0]++
			} else {
				tm.score[1]++
			}
			counted = true
		}
		if !counted {
			if tm.a.ID == winnerID {
				tm.score[0]++
			} else {
				tm.score[1]++
			}
		}
		if tm.score[0] >= need {
			tm.winner, tm.outcome = tm.a, outcome
		} else if tm.score[1] >= need {
			tm.winner, tm.outcome = tm.b, outcome
		}
	}
	if tm.winner != nil {
		lo := tm.a
		if tm.winner == tm.a {
			lo = tm.b
		}
		if mem := r.member(lo); mem != nil {
			mem.ready = false
		}
		if mw := r.member(tm.winner); mw != nil {
			mw.wins++
		}
		r.last = tm.winner.Name + " beat " + lo.Name
	}
	l.tournamentAdvance(r, now)
	l.roomChanged(r)
}

// ------------------------------------------------------------------ messages, the tick, disconnects

func (l *Lobby) handleRooms(s *Session, m *inMsg) bool {
	r := s.room
	switch m.T {
	case "rooms":
		l.roomList(s)
	case "room_create":
		l.roomCreate(s, m)
	case "room_join":
		l.roomJoin(s, m)
	case "room_leave":
		if r != nil {
			l.roomLeave(r, s.player)
			l.tellFriends(s.player)
		}
	case "room_ready":
		if r != nil {
			if mem := r.member(s.player); mem != nil && !(r.kind == "tournament" && r.started) {
				mem.ready = m.Ready
				r.touched = time.Now()
				l.roomChanged(r)
			}
		}
	case "room_kick":
		if r != nil && r.host == s.player && !(r.kind == "tournament" && r.started) {
			if p := l.store.ByName(m.Name); p != nil && p != s.player && r.member(p) != nil {
				l.roomLeave(r, p)
			}
		}
	case "room_start":
		switch {
		case r == nil || r.kind != "tournament" || r.host != s.player:
			s.sendError("bad_request", "only a tournament's host starts it")
		case r.started:
		case len(r.members) < 3:
			s.sendError("too_few", "a tournament needs three players or more")
		default:
			l.tournamentStart(r)
			l.roomChanged(r)
		}
	case "room_chat":
		if r != nil {
			if text := cleanText(m.Text, chatMax); text != "" && time.Since(s.lastChat) > 700*time.Millisecond {
				s.lastChat = time.Now()
				r.chat = append(r.chat, map[string]any{"name": s.player.Name, "text": text})
				if len(r.chat) > chatKeep {
					r.chat = r.chat[len(r.chat)-chatKeep:]
				}
				r.touched = time.Now()
				l.roomChanged(r)
			}
		}
	default:
		return false
	}
	return true
}

func (l *Lobby) roomsTick(now time.Time) {
	for k, t := range l.challenges {
		if now.Sub(t) > challengeLife {
			delete(l.challenges, k)
		}
	}
	for _, r := range l.rooms {
		if now.Sub(r.touched) > roomIdle && r.match == nil {
			for _, m := range append([]*Member{}, r.members...) {
				if s := l.sessions[m.p.ID]; s != nil && s.room == r {
					s.room = nil
					s.Send(map[string]any{"t": "room_left", "code": r.code, "reason": "closed"})
				}
			}
			delete(l.rooms, r.id)
			log.Printf("room %s closed (idle)", r.code)
			continue
		}
		if r.kind == "tournament" {
			l.tournamentTick(r, now)
		} else {
			l.lobbyNext(r, now)
		}
	}
}

// roomReattach: a player who signs in while still a member of a room (their connection dropped, the client was
// started again in the middle of a tournament) is back in it at once.
func (l *Lobby) roomReattach(s *Session) {
	for _, r := range l.rooms {
		if mem := r.member(s.player); mem != nil && !mem.out && r.client == s.client {
			s.room = r
			l.roomChanged(r)
			return
		}
	}
}

// roomDisconnect: the player's connection went. Their place in the room is kept (they can come back with the code);
// a lobby stops counting them as ready.
func (l *Lobby) roomDisconnect(s *Session) {
	r := s.room
	if r == nil {
		return
	}
	s.room = nil
	if mem := r.member(s.player); mem != nil && r.kind == "lobby" {
		mem.ready = false
		// out of the lobby, unless their match is still on (its result is theirs too; they can come back with the code)
		if r.match == nil || (r.match.players[0] != s.player && r.match.players[1] != s.player) {
			l.roomLeave(r, s.player)
			return
		}
	}
	l.roomChanged(r)
}
