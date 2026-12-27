// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package organiser

import (
	"fmt"
	"strings"
	"time"
	_ "time/tzdata" // Windows and Android haven't got it where Go looks
)

// What Microsoft's calendars call the time zones that are likeliest here.
var windows = map[string]string{
	"gmt standard time": "Europe/London", "greenwich standard time": "Atlantic/Reykjavik", "w. europe standard time": "Europe/Berlin", "romance standard time": "Europe/Paris",
	"central europe standard time": "Europe/Budapest", "central european standard time": "Europe/Warsaw", "e. europe standard time": "Europe/Chisinau", "fle standard time": "Europe/Helsinki",
	"gtb standard time": "Europe/Athens", "eastern standard time": "America/New_York", "central standard time": "America/Chicago", "mountain standard time": "America/Denver",
	"pacific standard time": "America/Los_Angeles", "aus eastern standard time": "Australia/Sydney", "new zealand standard time": "Pacific/Auckland", "tokyo standard time": "Asia/Tokyo",
	"china standard time": "Asia/Shanghai", "india standard time": "Asia/Kolkata", "utc": "UTC",
}

// zone finds a calendar's by the name that it has there: nil if it can't be told.
func zone(name string, all *part) *time.Location {
	try := func(s string) *time.Location {
		if s == "" || strings.EqualFold(s, "local") {
			return nil
		}
		if w := windows[strings.ToLower(s)]; w != "" {
			s = w
		}
		for { // some put things in front: /softwarestudio.org/Olson_2011/Europe/London
			if l, err := time.LoadLocation(s); err == nil {
				return l
			}
			i := strings.IndexByte(s, '/')
			if i < 0 {
				return nil
			}
			s = s[i+1:]
		}
	}
	if l := try(name); l != nil {
		return l
	}
	if all != nil {
		for _, z := range all.parts {
			if z.name == "VTIMEZONE" && z.get("TZID") == name {
				if l := try(z.get("X-LIC-LOCATION")); l != nil {
					return l
				}
				for _, p := range z.parts { // the hours that it is from UTC in winter
					if p.name == "STANDARD" {
						var h, m int
						o := p.get("TZOFFSETTO")
						if len(o) >= 5 {
							fmt.Sscanf(o[1:5], "%02d%02d", &h, &m)
							if o[0] == '-' {
								h, m = -h, -m
							}
							return time.FixedZone(name, h*3600+m*60)
						}
					}
				}
			}
		}
	}
	return nil
}

// describe makes the VTIMEZONE that has to go with a TZID: when the clocks change, as they do around then.
func describe(z *time.Location, when time.Time) *part {
	p := &part{name: "VTIMEZONE", lines: []line{newLine("TZID", "", z.String())}}
	offset := func(s int) string {
		sign := '+'
		if s < 0 {
			sign, s = '-', -s
		}
		return fmt.Sprintf("%c%02d%02d", sign, s/3600, s/60%60)
	}
	y := when.In(z).Year() - 1 // so that it's known by the time that it starts
	at := time.Date(y, 1, 1, 0, 0, 0, 0, z)
	add := func(t time.Time, from int, rule bool) {
		name, to := t.Zone()
		q := &part{name: "STANDARD"}
		if t.IsDST() {
			q.name = "DAYLIGHT"
		}
		wall := t.UTC().Add(time.Duration(from) * time.Second) // by the clocks before they change
		q.lines = []line{newLine("DTSTART", "", wall.Format("20060102T150405")), newLine("TZOFFSETFROM", "", offset(from)), newLine("TZOFFSETTO", "", offset(to)), newLine("TZNAME", "", name)}
		if rule {
			n := (wall.Day()-1)/7 + 1
			if wall.AddDate(0, 0, 7).Month() != wall.Month() {
				n = -1
			}
			q.lines = append(q.lines, newLine("RRULE", "", fmt.Sprintf("FREQ=YEARLY;BYMONTH=%d;BYDAY=%d%s", wall.Month(), n, days[wall.Weekday()])))
		}
		p.parts = append(p.parts, q)
	}
	for {
		_, end := at.ZoneBounds()
		if end.IsZero() || end.In(z).Year() != y {
			break
		}
		_, from := at.Zone()
		at = end.In(z)
		add(at, from, true)
	}
	if len(p.parts) == 0 {
		_, from := at.Zone()
		add(time.Date(1970, 1, 1, 0, 0, 0, 0, z), from, false)
	}
	return p
}

var days = [7]string{"SU", "MO", "TU", "WE", "TH", "FR", "SA"}
