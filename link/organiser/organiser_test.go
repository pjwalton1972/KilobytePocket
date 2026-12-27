// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"bytes"
	"context"
	"fmt"
	"io"
	"math/rand"
	"net/http"
	"os"
	"os/exec"
	"strings"
	"testing"
	"time"
)

// These want POCKET_PSION, the program that tests/organiser.cpp makes, and POCKET_DAV, a calendar server's address (tests/organiser.sh).

type card map[string]string

func (c card) Read(_ context.Context, folder, name string) (string, bool, error) {
	s, ok := c[folder+name]
	return s, ok, nil
}
func (c card) Write(_ context.Context, folder, name, text string) error {
	c[folder+name] = text
	return nil
}

const diary, contacts = "DIARYDIARY.ICS", "CONTACTSCONTACTS.VCF"

// does has the Psion's own code change the diary or the contacts.
func (c card) does(t *testing.T, file string, what ...string) string {
	t.Helper()
	w := exec.Command(os.Getenv("POCKET_PSION"), append([]string{strings.ToLower(file[:len(file)/2][:map[string]int{diary: 5, contacts: 8}[file]])}, what...)...)
	w.Stdin = strings.NewReader(c[file])
	var o, e bytes.Buffer
	w.Stdout, w.Stderr = &o, &e
	if err := w.Run(); err != nil {
		t.Fatal(what, err, e.String(), c[file])
	}
	c[file] = o.String()
	return e.String()
}

func london(t *testing.T) home {
	z, err := time.LoadLocation("Europe/London")
	if err != nil {
		t.Fatal(err)
	}
	return home{z}
}

func calendarOf(l ...string) string {
	return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\n" + strings.Join(l, "\r\n") + "\r\nEND:VCALENDAR\r\n"
}
func event(id string, l ...string) string {
	return "BEGIN:VEVENT\r\nUID:" + id + "\r\nDTSTAMP:20260101T000000Z\r\n" + strings.Join(l, "\r\n") + "\r\nEND:VEVENT"
}

func TestLooks(t *testing.T) {
	h := london(t)
	for _, x := range []struct {
		in   []string
		want Look
	}{
		{[]string{"DTSTART:20260701T090000Z", "DTEND:20260701T100000Z", "SUMMARY:Summer\\, here"}, Look{Text: "Summer, here", Start: "20260701T100000", End: "20260701T110000"}},
		{[]string{"DTSTART;TZID=America/New_York:20260105T200000", "DURATION:PT90M", "RRULE:FREQ=WEEKLY;WKST=SU;BYDAY=MO,WE", "SUMMARY:Late"}, Look{Text: "Late", Start: "20260106T010000", End: "20260106T023000", Rule: "FREQ=WEEKLY;BYDAY=TU,TH"}},
		{[]string{"DTSTART;VALUE=DATE:20261225", "DTEND;VALUE=DATE:20261226", "RRULE:FREQ=YEARLY;BYMONTH=12;BYMONTHDAY=25;INTERVAL=1", "SUMMARY:Christmas"}, Look{Text: "Christmas", Start: "20261225", Rule: "FREQ=YEARLY"}},
		{[]string{"DTSTART;TZID=\"GMT Standard Time\":20260601T090000", "RRULE:FREQ=DAILY;UNTIL=20260610T080000Z", "EXDATE;TZID=\"GMT Standard Time\":20260603T090000", "SUMMARY:x", "BEGIN:VALARM", "TRIGGER:-PT15M", "ACTION:DISPLAY", "END:VALARM"}, Look{Text: "x", Start: "20260601T090000", Rule: "FREQ=DAILY;UNTIL=20260610", Except: "20260603", Alarm: "15"}},
		{[]string{"DTSTART:20260601T090000Z", "RRULE:FREQ=DAILY;UNTIL=20260610T000000Z", "SUMMARY:x"}, Look{Text: "x", Start: "20260601T100000", Rule: "FREQ=DAILY;UNTIL=20260609"}},
	} {
		all := parse(calendarOf(event("a", x.in...)))[0]
		_, m := sets(all)
		if k, ok := h.look(m["a"], all); !ok || k != x.want {
			t.Errorf("%v\n got %+v\nwant %+v", x.in, k, x.want)
		}
		o := h.forPsion(m["a"], all)
		if k, _ := h.look(o, nil); k != x.want {
			t.Errorf("%v\nand for the Psion %+v\nwant %+v", x.in, k, x.want)
		}
	}
	for _, z := range []string{"Europe/London", "America/New_York", "Australia/Sydney", "Asia/Tokyo"} {
		l, _ := time.LoadLocation(z)
		t.Log(describe(l, time.Date(2026, 6, 1, 0, 0, 0, 0, time.UTC)))
	}
}

// Whatever a Psion's given, it isn't to look as if it's been changed there because it's been saved.
func TestPsionLeavesThemAlone(t *testing.T) {
	if os.Getenv("POCKET_PSION") == "" {
		t.Skip("there's no POCKET_PSION")
	}
	h, r := london(t), rand.New(rand.NewSource(3))
	pick := func(l ...string) string { return l[r.Intn(len(l))] }
	for n := 0; n < 40; n++ {
		var l []string
		for i := 0; i < 60; i++ {
			day := time.Date(2024+r.Intn(4), time.Month(1+r.Intn(12)), 1+r.Intn(28), r.Intn(24), 5*r.Intn(12), 0, 0, time.UTC)
			var e []string
			form, kind, all := timeForm, pick("", ";TZID=Europe/London", ";TZID=America/Los_Angeles", ";TZID=Asia/Kolkata", "Z"), r.Intn(3) == 0
			if all {
				form, kind = dayForm, ";VALUE=DATE"
			}
			z := ""
			if kind == "Z" {
				kind, z = "", "Z"
			}
			e = append(e, "DTSTART"+kind+":"+day.Format(form)+z)
			switch r.Intn(4) {
			case 0:
			case 1:
				if !all {
					e = append(e, "DURATION:"+pick("PT1H", "PT30M", "P1DT2H", "PT0S"))
				}
			default:
				to := day.Add(time.Duration(5*r.Intn(300)) * time.Minute)
				if all {
					to = day.AddDate(0, 0, r.Intn(5))
				}
				e = append(e, "DTEND"+kind+":"+to.Format(form)+z)
			}
			if r.Intn(2) == 0 {
				rule := "RRULE:FREQ=" + pick("DAILY", "WEEKLY", "MONTHLY", "YEARLY", "WEEKLY;BYDAY="+days[day.Weekday()], "WEEKLY;BYDAY=MO,TU,WE,TH,FR", "MONTHLY;BYDAY=2TU", "MONTHLY;BYMONTHDAY="+fmt.Sprint(day.Day()), "YEARLY;BYMONTH="+fmt.Sprint(int(day.Month())), "MONTHLY;BYDAY=-1FR", "MONTHLY;BYDAY=MO,TU;BYSETPOS=1", "HOURLY")
				rule += pick("", "", ";INTERVAL=1", ";INTERVAL=2", ";COUNT=5", ";UNTIL=20280101T000000Z", ";WKST=SU")
				e = append(e, rule)
				if r.Intn(3) == 0 {
					e = append(e, "EXDATE"+kind+":"+day.AddDate(0, 0, 7).Format(form)+z+pick("", ","+day.AddDate(0, 0, 14).Format(form)+z))
				}
			}
			e = append(e, "SUMMARY:"+pick("Dentist", `Tea\, cake\; and \\ more`, "Café — très longue "+strings.Repeat("très ", 30), `Two\nlines`, "", "  spaces   here "), "DESCRIPTION:"+strings.Repeat("words ", r.Intn(300)))
			for k := r.Intn(3); k > 0; k-- {
				e = append(e, "BEGIN:VALARM", pick("TRIGGER:-PT15M", "TRIGGER:-P1D", "TRIGGER;RELATED=END:-PT5M", "TRIGGER;VALUE=DATE-TIME:20260101T000000Z", "TRIGGER:PT9H", "TRIGGER:-PT1H30M", "TRIGGER:-P1W"), "ACTION:EMAIL", "END:VALARM")
			}
			id := fmt.Sprintf("%d-%d", n, i)
			l = append(l, event(id, e...))
			if strings.Contains(strings.Join(e, ""), "FREQ=WEEKLY") && r.Intn(3) == 0 {
				d := day.AddDate(0, 0, 7)
				l = append(l, event(id, "RECURRENCE-ID"+kind+":"+d.Format(form)+z, "DTSTART"+kind+":"+d.AddDate(0, 0, 1).Format(form)+z, "SUMMARY:Moved"))
			}
		}
		all := parse(calendarOf(l...))[0]
		ids, m := sets(all)
		out := &part{name: "VCALENDAR", lines: all.lines}
		given := map[string]Look{}
		for _, id := range ids {
			o := h.forPsion(m[id], all)
			k, ok := h.look(o, nil)
			if !ok {
				t.Fatal(id, "can't be read again")
			}
			if a, _ := h.look(m[id], all); a.Text != "" && a != k {
				t.Errorf("made for the Psion it's different: %+v\n%+v\n%s", a, k, m[id][0])
			}
			given[id] = k
			out.parts = append(out.parts, o...)
		}
		c := card{diary: out.String()}
		for i := 0; i < 2; i++ {
			c.does(t, diary)
			p, err := h.readPsion(diarySide, c[diary])
			if err != nil {
				t.Fatal(err)
			}
			for id, k := range given {
				if p.look[id] != k {
					t.Fatalf("saved on the Psion it's different:\n%+v\n%+v\n%s\n%s", k, p.look[id], m[id][0], p.set[id][0])
				}
			}
		}
	}
}

// server is what's on the calendar server, for a test to change.
type server struct {
	t    *testing.T
	base string
}

func (s server) do(method, at, body string, header ...string) (int, string) {
	s.t.Helper()
	q, _ := http.NewRequest(method, s.base+at, strings.NewReader(body))
	q.SetBasicAuth("pete", "secret")
	for i := 0; i+1 < len(header); i += 2 {
		q.Header.Set(header[i], header[i+1])
	}
	a, err := http.DefaultClient.Do(q)
	if err != nil {
		s.t.Fatal(err)
	}
	defer a.Body.Close()
	b, _ := io.ReadAll(a.Body)
	return a.StatusCode, string(b)
}
func (s server) put(at, text string) {
	s.t.Helper()
	kind := "text/calendar"
	if strings.HasSuffix(at, ".vcf") {
		kind = "text/vcard"
	}
	if c, b := s.do("PUT", at, text, "Content-Type", kind); c/100 != 2 {
		s.t.Fatal(at, c, b)
	}
}
func (s server) all(at string) string {
	_, b := s.do("GET", at, "")
	return strings.ReplaceAll(b, "\r\n ", "")
}

func TestServer(t *testing.T) {
	base := os.Getenv("POCKET_DAV")
	if base == "" || os.Getenv("POCKET_PSION") == "" {
		t.Skip("there's no POCKET_DAV or POCKET_PSION")
	}
	s := server{t, strings.TrimSuffix(base, "/")}
	s.do("DELETE", "/pete/cal/", "")
	s.do("DELETE", "/pete/book/", "")
	if c, b := s.do("MKCOL", "/pete/cal/", `<?xml version="1.0"?><mkcol xmlns="DAV:" xmlns:C="urn:ietf:params:xml:ns:caldav"><set><prop><resourcetype><collection/><C:calendar/></resourcetype><displayname>Home</displayname></prop></set></mkcol>`); c != 201 {
		t.Fatal(c, b)
	}
	if c, b := s.do("MKCOL", "/pete/book/", `<?xml version="1.0"?><mkcol xmlns="DAV:" xmlns:C="urn:ietf:params:xml:ns:carddav"><set><prop><resourcetype><collection/><C:addressbook/></resourcetype><displayname>People</displayname></prop></set></mkcol>`); c != 201 {
		t.Fatal(c, b)
	}
	day := func(n int) string { return time.Now().AddDate(0, 0, n).Format(dayForm) }
	s.put("/pete/cal/dentist.ics", calendarOf(event("dentist", "DTSTART;TZID=Europe/London:"+day(3)+"T100000", "DTEND;TZID=Europe/London:"+day(3)+"T103000", "SUMMARY:Dentist", "LOCATION:High Street", "X-ODD:keep me", "ATTACH:http://x/")))
	s.put("/pete/cal/old.ics", calendarOf(event("old", "DTSTART:20200101T100000Z", "SUMMARY:Long ago")))
	s.put("/pete/cal/swim.ics", calendarOf(event("swim", "DTSTART;TZID=Europe/London:"+day(1)+"T180000", "RRULE:FREQ=WEEKLY", "SUMMARY:Swimming")))
	s.put("/pete/cal/party.ics", calendarOf(event("party", "DTSTART:"+day(9)+"T200000Z", "SUMMARY:Party", "ORGANIZER:mailto:a@b.c", "ATTENDEE:mailto:pete@b.c")))
	photo := strings.Repeat("QUJD", 9000)
	s.put("/pete/book/zoe.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:zoe\r\nFN:Zoë Smith\r\nN:Smith;Zoë;;;\r\nTEL;TYPE=CELL:+44 7700 900123\r\nEMAIL:zoe@example.com\r\nPHOTO;ENCODING=b;TYPE=JPEG:"+photo+"\r\nEND:VCARD\r\n")
	s.put("/pete/book/al.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:al\r\nFN:Al Jones\r\nN:Jones;Al;;;\r\nTEL;TYPE=HOME:01632 960001\r\nEND:VCARD\r\n")

	o := Open(t.TempDir())
	o.SetZone("Europe/London")
	if _, err := o.Add(context.Background(), New{Psion: "p", User: "pete", Password: "wrong", Server: base}); err == nil || !strings.Contains(err.Error(), "turned") {
		t.Fatal(err)
	}
	if n, err := o.Add(context.Background(), New{Psion: "p", User: "pete", Password: "secret", Server: base}); err != nil || n != "pete" {
		t.Fatal(n, err)
	}
	t.Log(o.State())

	// The Psion has some already: Al (with another number), and swimming, and something of its own.
	c := card{}
	c.does(t, contacts, "add", "Al Jones", "07700 900555", "add", "Bob Brown", "07700 900777")
	c.does(t, diary, "add", "Bins", day(2), "420", "-1", "add", "Dentist", day(3), "600", "630")
	run := func(here, there int, notes ...string) *Report {
		t.Helper()
		r, err := o.Run(context.Background(), "p", c, false)
		if err != nil {
			t.Fatal(err)
		}
		if r.Here != here || r.There != there || len(r.Notes) != len(notes) {
			t.Fatalf("%+v\n%s\n%s", r, c[diary], c[contacts])
		}
		for i, n := range notes {
			if !strings.Contains(r.Notes[i], n) {
				t.Fatal(r.Notes)
			}
		}
		return r
	}
	has := func(what, text string, want bool) {
		t.Helper()
		if strings.Contains(strings.ReplaceAll(text, "\r\n ", ""), what) != want {
			t.Fatalf("%q there: %v\n%s", what, !want, text)
		}
	}
	quiet := func() {
		t.Helper()
		run(0, 0)
		c.does(t, diary)
		c.does(t, contacts)
		run(0, 0)
	}
	// here: swimming, the party, Zoë, and Al's other number. there: the bins, Bob, and Al's new number.
	run(4, 3)
	if n := strings.Count(c[diary], "BEGIN:VEVENT"); n != 4 {
		t.Fatal(n, c[diary])
	}
	has("Long ago", c[diary], false)
	has("PHOTO", c[contacts], false)
	has("01632 960001", c[contacts], true)
	has("900555", s.all("/pete/book/al.vcf"), true)
	has("DTSTART:", s.all("/pete/cal/"), true)
	has("SUMMARY:Bins", s.all("/pete/cal/"), true)
	quiet()

	// Changed on the Psion.
	c.does(t, diary, "text", "Dentist", "Dentist, again", "time", "Swimming", day(1), "1110", "1170", "alarm", "Swimming", "15", "skip", "Swimming", day(8), "delete", "Bins")
	c.does(t, contacts, "set", "Zoë Smith", "4", "01632 960999", "delete", "Bob Brown")
	run(0, 5)
	d := s.all("/pete/cal/dentist.ics")
	has(`SUMMARY:Dentist\, again`, d, true)
	has("X-ODD:keep me", d, true)
	has("DTSTART;TZID=Europe/London:"+day(3)+"T100000", d, true)
	d = s.all("/pete/cal/swim.ics")
	has("DTSTART;TZID=Europe/London:"+day(1)+"T183000", d, true)
	has("EXDATE;TZID=Europe/London:"+day(8)+"T183000", d, true)
	has("TRIGGER:-PT15M", d, true)
	has("RRULE:FREQ=WEEKLY", d, true)
	has("Bins", s.all("/pete/cal/"), false)
	has("Bob", s.all("/pete/book/"), false)
	d = s.all("/pete/book/zoe.vcf")
	has(photo, d, true)
	has("01632 960999", d, true)
	quiet()

	// Changed there: and some on both, that can go together or can't.
	s.put("/pete/cal/dentist.ics", calendarOf(event("dentist", "DTSTART;TZID=Europe/London:"+day(4)+"T110000", "DTEND;TZID=Europe/London:"+day(4)+"T113000", `SUMMARY:Dentist\, again`)))
	s.put("/pete/cal/swim.ics", strings.Replace(calendarOf(event("swim", "DTSTART;TZID=Europe/London:"+day(1)+"T183000", "DTEND;TZID=Europe/London:"+day(1)+"T193000", "RRULE:FREQ=WEEKLY", "EXDATE;TZID=Europe/London:"+day(8)+"T183000", "SUMMARY:Swimming club", "BEGIN:VALARM", "TRIGGER:-PT15M", "ACTION:DISPLAY", "DESCRIPTION:x", "END:VALARM")), "", "", 1))
	c.does(t, diary, "alarm", "Dentist, again", "60", "text", "Swimming", "Swimming with Zoë")
	s.put("/pete/book/al.vcf", strings.Replace(s.all("/pete/book/al.vcf"), "END:VCARD", "NOTE:Plays the drums\r\nEND:VCARD", 1))
	c.does(t, contacts, "set", "Al Jones", "6", "al@example.com")
	run(3, 3, "two of it")
	d = s.all("/pete/cal/dentist.ics")
	has("TRIGGER:-PT1H", d, true)
	has(day(4)+"T110000", d, true)
	has(day(4)+"T110000", c[diary], true)
	has("Swimming club", c[diary], true)
	has("Swimming with Zoë", c[diary], true)
	has("Swimming with Zoë", s.all("/pete/cal/"), true)
	has("drums", c[contacts], true)
	has("al@example.com", c[contacts], true)
	has("al@example.com", s.all("/pete/book/al.vcf"), true)
	quiet()

	// Invitations are left to the calendar.
	c.does(t, diary, "text", "Party", "Not going")
	run(1, 0, "other people")
	c.does(t, diary, "delete", "Party")
	run(1, 0, "other people")
	has("SUMMARY:Party", c[diary], true)

	// Deleted there; and deleted here but changed there.
	s.do("DELETE", "/pete/book/al.vcf", "")
	c.does(t, contacts, "delete", "Zoë Smith")
	s.put("/pete/book/zoe.vcf", strings.Replace(s.all("/pete/book/zoe.vcf"), "END:VCARD", "TITLE:Boss\r\nEND:VCARD", 1))
	run(2, 0, "it's back")
	has("Al Jones", c[contacts], false)
	has("Boss", c[contacts], true)
	quiet()

	// A card that's been swapped for a new one.
	for i := 0; i < 10; i++ {
		c.does(t, diary, "add", fmt.Sprint("Thing ", i), day(20+i), "-1", "-1")
		run(0, 1)
	}
	was := c[diary]
	delete(c, diary)
	if r, err := o.Run(context.Background(), "p", c, false); err != nil || !strings.Contains(r.Ask, "aren't on the Psion") {
		t.Fatal(r, err)
	}
	c[diary] = was
	quiet()

	// Turned off, and on again: what's been deleted from the Psion meanwhile comes back, and nothing's lost anywhere.
	var cal string
	for _, a := range o.set.Accounts {
		for _, x := range a.Collections {
			if !x.Card {
				o.Choose(a.ID, x.URL, false)
				cal = a.ID + " " + x.URL
			}
		}
	}
	c.does(t, diary, "delete", "Thing 3")
	run(0, 0)
	id, at, _ := strings.Cut(cal, " ")
	o.Choose(id, at, true)
	run(1, 0)
	has("Thing 3", c[diary], true)
	quiet()

	// The same ID, and nothing else the same: there are both, whichever side was first.
	s.put("/pete/cal/twin.ics", calendarOf(event("twin", "DTSTART:"+day(6)+"T100000Z", "SUMMARY:Online twin")))
	s.put("/pete/book/twin.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:twin\r\nFN:Ann Online\r\nN:Online;Ann;;;\r\nTEL:01632 960111\r\nEND:VCARD\r\n")
	s.put("/pete/cal/ancient.ics", calendarOf(event("ancient", "DTSTART:20190101T100000Z", "SUMMARY:Ancient")))
	c[diary] = strings.Replace(c[diary], "END:VCALENDAR", event("twin", "DTSTART:"+day(7)+"T190000", "SUMMARY:Psion twin")+"\r\n"+event("ancient", "DTSTART:"+day(7)+"T200000", "SUMMARY:Not ancient")+"\r\nEND:VCALENDAR", 1)
	c[contacts] += "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:twin\r\nFN:Bea Psion\r\nN:Psion;Bea;;;\r\nTEL:01632 960222\r\nEND:VCARD\r\n"
	if _, err := o.Run(context.Background(), "p", c, false); err != nil {
		t.Fatal(err)
	}
	for _, x := range []string{"Online twin", "Psion twin", "Not ancient"} {
		has(x, c[diary], true)
		has(x, s.all("/pete/cal/"), true)
	}
	has("SUMMARY:Ancient", s.all("/pete/cal/"), true)
	for _, x := range []string{"Ann Online", "Bea Psion"} {
		has(x, c[contacts], true)
		has(x, s.all("/pete/book/"), true)
	}
	has("960222", s.all("/pete/book/twin.vcf"), false)
	quiet()

	// Repeating, and new on the Psion: with a time zone that it's described.
	c[diary] = strings.Replace(c[diary], "END:VCALENDAR", event("choir", "DTSTART:"+day(5)+"T190000", "RRULE:FREQ=MONTHLY", "SUMMARY:Choir")+"\r\nEND:VCALENDAR", 1)
	run(0, 1)
	has("TZID:Europe/London", s.all("/pete/cal/choir.ics"), true)
	quiet()
}

// flaky is a card that comes unplugged now and then.
type flaky struct {
	card
	r *rand.Rand
}

func (f flaky) Write(ctx context.Context, folder, name, text string) error {
	if f.r.Intn(6) == 0 {
		return fmt.Errorf("unplugged")
	}
	return f.card.Write(ctx, folder, name, text)
}

// Changes of every sort, on both sides, with things going wrong: they always end up the same, and nothing that was only added or
// changed goes missing.
func TestBothWays(t *testing.T) {
	base := os.Getenv("POCKET_DAV")
	if base == "" || os.Getenv("POCKET_PSION") == "" {
		t.Skip("there's no POCKET_DAV or POCKET_PSION")
	}
	s := server{t, strings.TrimSuffix(base, "/")}
	s.do("DELETE", "/pete/fuzz/", "")
	s.do("MKCOL", "/pete/fuzz/", `<?xml version="1.0"?><mkcol xmlns="DAV:" xmlns:C="urn:ietf:params:xml:ns:caldav"><set><prop><resourcetype><collection/><C:calendar/></resourcetype></prop></set></mkcol>`)
	h := london(t)
	for seed := int64(1); seed <= 4; seed++ {
		r := rand.New(rand.NewSource(seed))
		o := Open(t.TempDir())
		o.SetZone("Europe/London")
		if _, err := o.Add(context.Background(), New{Psion: "p", User: "pete", Password: "secret", Server: base + "/pete/fuzz/"}); err != nil {
			t.Fatal(err)
		}
		c := flaky{card{}, r}
		names, n := map[string]string{}, 0 // what each is called now, by where it was made
		there := func() map[string]string {
			m := map[string]string{}
			all := parse(s.all("/pete/fuzz/"))
			if len(all) > 0 {
				ids, x := sets(all[0])
				for _, id := range ids {
					k, _ := h.look(x[id], all[0])
					m[id] = k.Text
				}
			}
			return m
		}
		for step := 0; step < 60; step++ {
			for i := r.Intn(4); i > 0; i-- {
				n++
				new := fmt.Sprintf("Thing %d", n)
				day := time.Now().AddDate(0, 0, r.Intn(90)).Format(dayForm)
				p, err := h.readPsion(diarySide, c.card[diary])
				if err != nil {
					t.Fatal(err)
				}
				m := there()
				switch r.Intn(6) {
				case 0, 1:
					c.does(t, diary, "add", new, day, fmt.Sprint(r.Intn(1000)), "-1")
					names[new] = new
				case 2:
					s.put(fmt.Sprintf("/pete/fuzz/s%d-%d.ics", seed, n), calendarOf(event(fmt.Sprintf("s%d-%d", seed, n), "DTSTART:"+day+"T100000Z", "SUMMARY:"+new)))
					names[new] = new
				case 3:
					for id, k := range p.look { // call it something else, or on another day
						if _, x := m[id]; !x || m[id] == k.Text {
							if r.Intn(2) == 0 {
								c.does(t, diary, "text", k.Text, new)
								delete(names, k.Text)
								names[new] = new
							} else {
								c.does(t, diary, "time", k.Text, day, "600", "660")
							}
						}
						break
					}
				case 4:
					for id, text := range m {
						at := fmt.Sprintf("/pete/fuzz/%s.ics", id)
						if p.look[id].Text == text {
							if s.put(at, strings.Replace(s.all(at), "SUMMARY:"+text, "SUMMARY:"+new, 1)); true {
								delete(names, text)
								names[new] = new
							}
						}
						break
					}
				case 5:
					for id, k := range p.look {
						if m[id] != k.Text {
							break
						}
						if delete(names, k.Text); r.Intn(2) == 0 {
							c.does(t, diary, "delete", k.Text)
						} else {
							s.do("DELETE", fmt.Sprintf("/pete/fuzz/%s.ics", id), "")
						}
						break
					}
				}
			}
			ctx, stop := context.WithCancel(context.Background())
			if r.Intn(5) == 0 { // the program's closed, some way through
				go func() { time.Sleep(time.Duration(r.Intn(30)) * time.Millisecond); stop() }()
			}
			o.Run(ctx, "p", c, true)
			stop()
			if step%6 != 5 {
				continue
			}
			for i := 0; i < 3; i++ {
				o.Run(context.Background(), "p", c.card, true)
			}
			p, _ := h.readPsion(diarySide, c.card[diary])
			m := there()
			if len(m) != len(p.look) {
				t.Fatalf("seed %d step %d: %d there and %d here\n%v\n%v", seed, step, len(m), len(p.look), m, p.look)
			}
			texts := map[string]bool{}
			for id, k := range p.look {
				if m[id] != k.Text {
					t.Fatalf("seed %d step %d: %s is %q there and %q here", seed, step, id, m[id], k.Text)
				}
				texts[k.Text] = true
			}
			for x := range names {
				if !texts[x] {
					t.Fatalf("seed %d step %d: %s has been lost\n%v", seed, step, x, texts)
				}
			}
			if r, err := o.Run(context.Background(), "p", c.card, false); err != nil || r.Here+r.There > 0 {
				t.Fatalf("seed %d step %d: it's never finished: %+v %v", seed, step, r, err)
			}
		}
	}
}
