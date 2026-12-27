// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"fmt"
	"sort"
	"strconv"
	"strings"
	"time"
)

// Look is everything about an entry that a Psion can show or change, written in just one way, so that two can be compared. Times are by
// the clock on the wall at home.
type Look struct {
	Text   string
	Start  string // 20261225, or 20261225T103000
	End    string // the same, or "" if it's only the day, or isn't known. A day is the one after the last
	Rule   string // RRULE's
	Except string // days that it isn't on, with commas
	Alarm  string // minutes before, or ""
	Moved  string `json:",omitempty"` // days whose own entries are elsewhere in the set, with commas
}

const (
	dayForm  = "20060102"
	timeForm = "20060102T150405"
)

// home reads and writes times in one place's.
type home struct{ z *time.Location }

// when is a DTSTART's, or anything else's, time at home. day: it's only a date.
func (h home) when(l line, v string, all *part) (t time.Time, day, ok bool) {
	v = strings.TrimSpace(v)
	if len(v) == 8 {
		t, err := time.Parse(dayForm, v)
		return t, true, err == nil && t.Year() >= 1600
	}
	from := (*time.Location)(nil)
	if strings.HasSuffix(v, "Z") {
		from, v = time.UTC, v[:len(v)-1]
	} else if n := l.param("TZID"); n != "" {
		from = zone(n, all)
	}
	if len(v) == 13 {
		v += "00"
	}
	t, err := time.Parse(timeForm, v)
	if err != nil || t.Year() < 1600 {
		return t, false, false
	}
	if from != nil {
		t = time.Date(t.Year(), t.Month(), t.Day(), t.Hour(), t.Minute(), t.Second(), 0, from).In(h.z)
		t = time.Date(t.Year(), t.Month(), t.Day(), t.Hour(), t.Minute(), 0, 0, time.UTC)
	}
	return t.Truncate(time.Minute), false, true
}

func show(t time.Time, day bool) string {
	if day {
		return t.Format(dayForm)
	}
	return t.Format(timeForm)
}

func duration(s string) (time.Duration, bool) {
	minus := strings.HasPrefix(s, "-")
	s = strings.TrimLeft(s, "+-")
	if !strings.HasPrefix(s, "P") {
		return 0, false
	}
	var d time.Duration
	n := 0
	for _, c := range s[1:] {
		switch {
		case c >= '0' && c <= '9':
			n = min(n*10+int(c-'0'), 1e6)
			continue
		case c == 'W':
			d += time.Duration(n) * 7 * 24 * time.Hour
		case c == 'D':
			d += time.Duration(n) * 24 * time.Hour
		case c == 'H':
			d += time.Duration(n) * time.Hour
		case c == 'M':
			d += time.Duration(n) * time.Minute
		}
		n = 0
	}
	if minus {
		d = -d
	}
	return d, true
}

// times are an entry's start and end.
func (h home) times(e, all *part) (start, end time.Time, day, ok bool) {
	s := e.find("DTSTART")
	if s == nil {
		return
	}
	if start, day, ok = h.when(*s, s.value, all); !ok {
		return
	}
	end = start
	if l := e.find("DTEND"); l != nil {
		if t, d, good := h.when(*l, l.value, all); good && d == day {
			end = t
		}
	} else if d, good := duration(e.get("DURATION")); good {
		end = start.Add(d)
	}
	if end.Before(start) {
		end = start
	}
	if day && !end.After(start.AddDate(0, 0, 1)) {
		end = start
	}
	return
}

// alarm is the first that's so long before it starts: which of e's parts, and how many minutes. -1 if there's none.
func alarm(e *part) (at, before int) {
	for i, a := range e.parts {
		if a.name != "VALARM" {
			continue
		}
		t := a.find("TRIGGER")
		if t == nil || strings.Contains(strings.ToUpper(t.params), "END") {
			continue
		}
		if d, ok := duration(t.value); ok {
			return i, -int(d / time.Minute)
		}
	}
	return -1, 0
}

// rule writes a repeat in the plainest way that means the same, so that the Psion can make sense of more of them. shift is how many days
// later the start is at home than where it's from.
func (h home) rule(v string, start time.Time, day bool, shift int, all *part, tz line) string {
	m, order := map[string]string{}, []string{}
	for _, p := range strings.Split(strings.ToUpper(strings.TrimSpace(v)), ";") {
		if k, x, ok := strings.Cut(p, "="); ok {
			if _, again := m[k]; !again {
				order = append(order, k)
			}
			m[k] = x
		}
	}
	own := days[start.Weekday()]
	if b := m["BYDAY"]; b != "" {
		l := strings.Split(b, ",")
		if m["FREQ"] == "WEEKLY" {
			for i, d := range l {
				for k, n := range days {
					if d == n {
						l[i] = days[((k+shift)%7+7)%7]
						break
					}
				}
			}
			sort.Slice(l, func(i, j int) bool { return weekday(l[i]) < weekday(l[j]) })
		}
		m["BYDAY"] = strings.Join(l, ",")
		if m["FREQ"] == "WEEKLY" && m["BYDAY"] == own {
			delete(m, "BYDAY")
		}
	}
	if m["BYMONTHDAY"] == strconv.Itoa(start.Day()) && (m["FREQ"] == "MONTHLY" || m["FREQ"] == "YEARLY") && m["BYDAY"] == "" && (m["FREQ"] == "MONTHLY" || m["BYMONTH"] == "" || m["BYMONTH"] == strconv.Itoa(int(start.Month()))) {
		delete(m, "BYMONTHDAY")
	}
	if m["BYMONTH"] == strconv.Itoa(int(start.Month())) && m["FREQ"] == "YEARLY" && m["BYDAY"] == "" && m["BYMONTHDAY"] == "" {
		delete(m, "BYMONTH")
	}
	if m["INTERVAL"] == "1" {
		delete(m, "INTERVAL")
	}
	if m["WKST"] == "MO" || m["INTERVAL"] == "" && m["BYWEEKNO"] == "" {
		delete(m, "WKST")
	}
	if u := m["UNTIL"]; u != "" {
		if t, d, ok := h.when(tz, u, all); ok {
			if !d && !day && t.Format("1504") < start.Format("1504") { // it's over before that day's
				t = t.AddDate(0, 0, -1)
			}
			m["UNTIL"] = t.Format(dayForm)
		}
	}
	var o []string
	for _, k := range []string{"FREQ", "INTERVAL", "COUNT", "UNTIL"} {
		if m[k] != "" {
			o = append(o, k+"="+m[k])
			delete(m, k)
		}
	}
	sort.Strings(order)
	for _, k := range order {
		if m[k] != "" {
			o = append(o, k+"="+m[k])
		}
	}
	return strings.Join(o, ";")
}

func weekday(s string) int {
	for i, d := range days {
		if d == s {
			return (i + 6) % 7
		}
	}
	return 7
}

// shift is how many days later something starts at home than it says.
func shift(e *part, start time.Time) int {
	v := e.get("DTSTART")
	if len(v) < 8 {
		return 0
	}
	t, err := time.Parse(dayForm, v[:8])
	if err != nil {
		return 0
	}
	return int(start.Truncate(24*time.Hour).Sub(t) / (24 * time.Hour))
}

func (h home) list(e, all *part, name string) (l []string) {
	for _, x := range e.lines {
		if x.name == name {
			for _, v := range strings.Split(x.value, ",") {
				if t, _, ok := h.when(x, v, all); ok {
					l = append(l, t.Format(dayForm))
				}
			}
		}
	}
	return l
}

func tidy(l []string) string {
	sort.Strings(l)
	o := l[:0]
	for i, s := range l {
		if i == 0 || s != l[i-1] {
			o = append(o, s)
		}
	}
	return strings.Join(o, ",")
}

// look is how a set of entries with one ID is: the first is the one that repeats, if any does.
func (h home) look(set []*part, all *part) (k Look, ok bool) {
	e := set[0]
	start, end, day, ok := h.times(e, all)
	if !ok {
		return k, false
	}
	k.Text = strings.Join(strings.Fields(unescape(e.get("SUMMARY"))), " ")
	k.Start = show(start, day)
	if end != start {
		k.End = show(end, day)
	}
	if r := e.find("RRULE"); r != nil {
		k.Rule = h.rule(r.value, start, day, shift(e, start), all, *e.find("DTSTART"))
	}
	var moved []string
	for _, o := range set[1:] {
		moved = append(moved, h.list(o, all, "RECURRENCE-ID")...)
	}
	k.Moved = tidy(moved)
	var except []string
	for _, d := range h.list(e, all, "EXDATE") { // (the Psion writes the days that have moved here too)
		if !strings.Contains(k.Moved, d) {
			except = append(except, d)
		}
	}
	k.Except = tidy(except)
	if i, before := alarm(e); i >= 0 {
		k.Alarm = strconv.Itoa(before)
	}
	return k, true
}

// sets sorts a calendar's entries by ID, and those with the same one by which repeats.
func sets(all *part) (ids []string, m map[string][]*part) {
	m = map[string][]*part{}
	for _, e := range all.parts {
		if e.name != "VEVENT" {
			continue
		}
		id := e.get("UID")
		if m[id] == nil {
			ids = append(ids, id)
		}
		if e.find("RECURRENCE-ID") == nil {
			m[id] = append([]*part{e}, m[id]...)
		} else {
			m[id] = append(m[id], e)
		}
	}
	return ids, m
}

// lately says whether a set has anything since then: what's long over isn't worth the Psion's room.
func (h home) lately(set []*part, all *part, since time.Time) bool {
	for _, e := range set {
		start, end, _, ok := h.times(e, all)
		if !ok {
			continue
		}
		if !end.Before(since) || e.find("RDATE") != nil {
			return true
		}
		if r := e.find("RRULE"); r != nil {
			last := ""
			for _, p := range strings.Split(strings.ToUpper(r.value), ";") {
				if s, ok := strings.CutPrefix(p, "UNTIL="); ok {
					last = s
				}
				if s, ok := strings.CutPrefix(p, "COUNT="); ok { // as if it were the most that it could be
					n, _ := strconv.Atoi(s)
					years := n
					if strings.Contains(strings.ToUpper(r.value), "FREQ=DAILY") {
						years = n/300 + 1
					} else if strings.Contains(strings.ToUpper(r.value), "FREQ=WEEKLY") {
						years = n/50 + 1
					} else if strings.Contains(strings.ToUpper(r.value), "FREQ=MONTHLY") {
						years = n/12 + 1
					}
					last = start.AddDate(min(years*interval(r.value), 500), 0, 0).Format(dayForm)
				}
			}
			if len(last) < 8 || last[:8] >= since.Format(dayForm) {
				return true
			}
		}
	}
	return false
}

func interval(rule string) int {
	for _, p := range strings.Split(strings.ToUpper(rule), ";") {
		if s, ok := strings.CutPrefix(p, "INTERVAL="); ok {
			n, _ := strconv.Atoi(s)
			return max(1, min(n, 1000))
		}
	}
	return 1
}

// forPsion makes a set as the Psion's to have: at home's times, and without what it's no use to it.
func (h home) forPsion(set []*part, all *part) (o []*part) {
	for i, e := range set {
		start, end, day, ok := h.times(e, all)
		if !ok || strings.EqualFold(e.get("STATUS"), "CANCELLED") && i == 0 {
			if i == 0 {
				return nil
			}
			continue
		}
		p := &part{name: "VEVENT"}
		add := func(name, params, value string) { p.lines = append(p.lines, newLine(name, params, value)) }
		kind := ""
		if day {
			kind = ";VALUE=DATE"
		}
		add("UID", "", e.get("UID"))
		add("DTSTART", kind, show(start, day))
		if day && end == start {
			add("DTEND", kind, show(start.AddDate(0, 0, 1), day))
		} else if end != start {
			add("DTEND", kind, show(end, day))
		}
		if r := e.find("RRULE"); r != nil {
			add("RRULE", "", h.rule(r.value, start, day, shift(e, start), all, *e.find("DTSTART")))
		}
		// (The time of day is the entry's own, whatever it says there.)
		clock := func(d string) string {
			if day {
				return d
			}
			return d + "T" + start.Format("150405")
		}
		for _, n := range []string{"EXDATE", "RDATE"} {
			for _, d := range h.list(e, all, n) {
				add(n, kind, clock(d))
			}
		}
		if l := e.find("RECURRENCE-ID"); l != nil {
			if t, d, ok := h.when(*l, l.value, all); ok {
				k := ""
				if d {
					k = ";VALUE=DATE"
				}
				add("RECURRENCE-ID", k, show(t, d))
			}
		}
		text := unescape(e.get("SUMMARY"))
		if strings.TrimSpace(text) == "" {
			text = "(No title)"
		}
		add("SUMMARY", "", escape(strings.Join(strings.Fields(text), " ")))
		if s := e.get("LOCATION"); s != "" {
			add("LOCATION", "", s)
		}
		if s := unescape(e.get("DESCRIPTION")); s != "" {
			if len(s) > 1000 {
				s = strings.ToValidUTF8(s[:1000], "")
			}
			add("DESCRIPTION", "", escape(s))
		}
		if s := e.get("STATUS"); s != "" {
			add("STATUS", "", s)
		}
		if k, before := alarm(e); k >= 0 {
			p.parts = []*part{{name: "VALARM", lines: []line{newLine("TRIGGER", "", trigger(before)), newLine("ACTION", "", "DISPLAY"), newLine("DESCRIPTION", "", "Reminder")}}}
		}
		o = append(o, p)
	}
	return o
}

func trigger(before int) string {
	sign := "-"
	if before < 0 {
		sign, before = "", -before
	}
	if before > 0 && before%1440 == 0 {
		return fmt.Sprintf("%sP%dD", sign, before/1440)
	}
	s := sign + "PT"
	if before >= 60 {
		s += fmt.Sprintf("%dH", before/60)
	}
	if before%60 != 0 || before == 0 {
		s += fmt.Sprintf("%dM", before%60)
	}
	return s
}

// form is how to write times in a calendar: the same way as those that it has already, if it has.
type form struct {
	z   *time.Location // nil if they're by the clock on the wall, wherever that is
	id  string         // its TZID, or "" for UTC
	new bool           // it hasn't been described there yet
}

func (h home) line(f form, name, v string) line {
	if len(v) == 8 {
		return newLine(name, ";VALUE=DATE", v)
	}
	if f.z == nil {
		return newLine(name, "", v)
	}
	t, _ := time.Parse(timeForm, v)
	t = time.Date(t.Year(), t.Month(), t.Day(), t.Hour(), t.Minute(), 0, 0, h.z).In(f.z)
	if f.id == "" {
		return newLine(name, "", t.Format(timeForm)+"Z")
	}
	id := f.id
	if strings.ContainsAny(id, ":;,") {
		id = `"` + id + `"`
	}
	return newLine(name, ";TZID="+id, t.Format(timeForm))
}

// usual is how to write times that are new to a calendar: in UTC, unless it repeats, when it has to know about summer time.
func (h home) usual(repeats bool) form {
	if repeats && h.z != time.UTC {
		return form{h.z, h.z.String(), true}
	}
	return form{z: time.UTC}
}

// change makes the calendar's own entry have what's been changed on the Psion, and leaves the rest of it alone.
func (h home) change(all *part, set []*part, was, now Look) {
	e := set[0]
	if now.Text != was.Text {
		e.set(newLine("SUMMARY", "", escape(now.Text)))
	}
	moving := now.Start != was.Start || now.End != was.End
	if moving || now.Except != was.Except || now.Rule != was.Rule {
		f := h.usual(now.Rule != "")
		if s := e.find("DTSTART"); s != nil && len(s.value) > 8 {
			if id := s.param("TZID"); id != "" {
				if z := zone(id, all); z != nil {
					f = form{z: z, id: id}
				}
			} else if !strings.HasSuffix(s.value, "Z") {
				f = form{}
			} else if now.Rule == "" {
				f = form{z: time.UTC}
			}
		}
		if f.new && len(now.Start) > 8 {
			known := false
			for _, z := range all.parts {
				known = known || z.name == "VTIMEZONE" && z.get("TZID") == f.id
			}
			if !known {
				t, _ := time.Parse(timeForm, now.Start)
				all.parts = append([]*part{describe(h.z, t)}, all.parts...)
			}
			moving = true
		}
		if moving {
			e.drop("DURATION", "DTEND")
			e.set(h.line(f, "DTSTART", now.Start))
			if now.End != "" {
				e.lines = append(e.lines, h.line(f, "DTEND", now.End))
			} else if len(now.Start) == 8 {
				t, _ := time.Parse(dayForm, now.Start)
				e.lines = append(e.lines, h.line(f, "DTEND", t.AddDate(0, 0, 1).Format(dayForm)))
			}
		}
		if now.Rule != was.Rule {
			e.drop("RRULE")
			if now.Rule != "" {
				e.lines = append(e.lines, newLine("RRULE", "", h.until(f, now)))
			}
		}
		if moving || now.Except != was.Except {
			e.drop("EXDATE")
			for _, d := range split(now.Except) {
				if len(now.Start) > 8 {
					d += now.Start[8:]
				}
				e.lines = append(e.lines, h.line(f, "EXDATE", d))
			}
		}
	}
	if now.Alarm != was.Alarm {
		i, _ := alarm(e)
		if now.Alarm == "" {
			if i >= 0 {
				e.parts = append(e.parts[:i:i], e.parts[i+1:]...)
			}
		} else {
			before, _ := strconv.Atoi(now.Alarm)
			t := newLine("TRIGGER", "", trigger(before))
			if i >= 0 {
				e.parts[i].set(t)
			} else {
				e.parts = append(e.parts, &part{name: "VALARM", lines: []line{t, newLine("ACTION", "", "DISPLAY"), newLine("DESCRIPTION", "", "Reminder")}})
			}
		}
	}
	// Any of a set that had moved, and has been deleted there.
	if now.Moved != was.Moved {
		l := all.parts[:0]
		for _, x := range all.parts {
			gone := false
			if x.name == "VEVENT" && x.get("UID") == e.get("UID") {
				for _, d := range h.list(x, all, "RECURRENCE-ID") {
					gone = strings.Contains(was.Moved, d) && !strings.Contains(now.Moved, d)
				}
			}
			if !gone {
				l = append(l, x)
			}
		}
		all.parts = l
	}
	n, _ := strconv.Atoi(e.get("SEQUENCE"))
	e.set(newLine("SEQUENCE", "", strconv.Itoa(n+1)))
	stamp(e)
}

// until gives a repeat's last day the time that it needs, if the start has one: the end of that day, in UTC.
func (h home) until(f form, k Look) string {
	p := strings.Split(k.Rule, ";")
	for i, s := range p {
		if d, ok := strings.CutPrefix(s, "UNTIL="); ok && len(d) == 8 && len(k.Start) > 8 {
			t, _ := time.Parse(dayForm, d)
			t = time.Date(t.Year(), t.Month(), t.Day(), 23, 59, 0, 0, h.z)
			if f.z == nil {
				p[i] = "UNTIL=" + t.Format(timeForm)
			} else {
				p[i] = "UNTIL=" + t.UTC().Format(timeForm) + "Z"
			}
		}
	}
	return strings.Join(p, ";")
}

func split(s string) []string {
	if s == "" {
		return nil
	}
	return strings.Split(s, ",")
}

func stamp(e *part) {
	t := time.Now().UTC().Format(timeForm) + "Z"
	e.set(newLine("DTSTAMP", "", t))
	e.set(newLine("LAST-MODIFIED", "", t))
}

// fromPsion makes a calendar for a set that's new on the Psion.
func (h home) fromPsion(set []*part, psions *part) *part {
	all := &part{name: "VCALENDAR", lines: []line{newLine("VERSION", "", "2.0"), newLine("PRODID", "", "-//Kilobyte Pocket//Link//EN")}}
	repeats := set[0].find("RRULE") != nil
	f := h.usual(repeats)
	for _, o := range set {
		k, ok := h.look([]*part{o}, psions)
		if !ok {
			continue
		}
		e := &part{name: "VEVENT", lines: []line{newLine("UID", "", o.get("UID"))}}
		if len(k.Start) > 8 && f.new && len(all.parts) == 0 {
			t, _ := time.Parse(timeForm, k.Start)
			all.parts = append(all.parts, describe(h.z, t))
		}
		e.lines = append(e.lines, h.line(f, "DTSTART", k.Start))
		if k.End != "" {
			e.lines = append(e.lines, h.line(f, "DTEND", k.End))
		} else if len(k.Start) == 8 {
			t, _ := time.Parse(dayForm, k.Start)
			e.lines = append(e.lines, h.line(f, "DTEND", t.AddDate(0, 0, 1).Format(dayForm)))
		}
		if k.Rule != "" {
			e.lines = append(e.lines, newLine("RRULE", "", h.until(f, k)))
		}
		if l := o.find("RECURRENCE-ID"); l != nil {
			if t, d, ok := h.when(*l, l.value, psions); ok {
				e.lines = append(e.lines, h.line(f, "RECURRENCE-ID", show(t, d)))
			}
		}
		for _, d := range split(k.Except) {
			if len(k.Start) > 8 {
				d += k.Start[8:]
			}
			e.lines = append(e.lines, h.line(f, "EXDATE", d))
		}
		e.lines = append(e.lines, newLine("SUMMARY", "", escape(k.Text)))
		for _, l := range o.lines {
			switch l.name {
			case "UID", "DTSTAMP", "DTSTART", "DTEND", "DURATION", "RRULE", "EXDATE", "RDATE", "RECURRENCE-ID", "SUMMARY", "SEQUENCE", "LAST-MODIFIED", "ORGANIZER", "ATTENDEE", "METHOD":
			default:
				e.lines = append(e.lines, l)
			}
		}
		e.parts = o.copy().parts
		stamp(e)
		all.parts = append(all.parts, e)
	}
	return all
}

// invited: it's one that others have been asked to, and changing it could have them told. That's for the calendar to do.
func invited(set []*part) bool {
	for _, e := range set {
		if e.find("ATTENDEE") != nil {
			return true
		}
	}
	return false
}
