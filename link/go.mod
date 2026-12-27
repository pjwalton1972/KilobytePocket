module kilobyte.uk/pocketlink

go 1.25

require (
	go.bug.st/serial v0.0.0
	golang.org/x/crypto v0.0.0
	golang.org/x/image v0.0.0
	golang.org/x/net v0.0.0
	golang.org/x/sys v0.0.0 // indirect
	golang.org/x/text v0.0.0
)

// Copies, so that it builds with nothing to fetch: third_party/README.md says where they're from.
replace (
	go.bug.st/serial => ./third_party/serial
	golang.org/x/crypto => ./third_party/crypto
	golang.org/x/image => ./third_party/image
	golang.org/x/net => ./third_party/net
	golang.org/x/sys => ./third_party/sys
	golang.org/x/text => ./third_party/text
)
