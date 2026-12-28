# Kilobyte Pocket

An emulator for pocket-sized computers, from the maker of [Kilobyte](https://github.com/pjwalton1972/Kilobyte).
So far: the **HP 200LX** (1994), the **Psion Series 5mx** (1999) and the **HP Jornada 720** (2000).

Download `KilobytePocket.apk` from the [latest build](https://github.com/pjwalton1972/KilobytePocket/releases/tag/latest).

## The HP 200LX

It works now as a pocket DOS PC: the 80186 at 7.91 MHz, 640K, the CGA-style LCD in four greys, the timer, the
speaker and the drives. It starts with our own BIOS and FreeDOS, so nothing else is needed. HP's own programs (the
Filer, 1-2-3, the calculator and so on) are in the 200LX's ROM, which can't be used yet. HP's graphics calls (INT 5Fh)
are there, so programs written for the 200LX itself can run.

- **C:** is a 10 MB internal drive with FreeDOS on it.
- **A:** is the card. Open a DOS program, a zip, a whole folder or a floppy image, and it becomes a card. Anything
  too big for a floppy goes in **D:** instead.

Drives are kept in `KilobytePocket/HP 200LX` on the device. Your original files are never changed.

On a dual-screen handheld the LCD is on one screen and the keyboard on the other. On a phone, the keyboard is below.
Tap Shift, Ctrl, Alt or Fn to use it with the next key, or hold it.

| Key | Does |
|---|---|
| ON, or Android's Back | The menu |
| Fn + space | Zoom: 80, 53 or 40 columns, following the cursor. Drag the screen to look around |
| Fn + `+` | Pastes text from Android |
| Fn + `,` or `.` | Types the date or time |
| MENU | Alt |
| Shift + 0 | Caps Lock |

A real keyboard works too. On a gamepad: D-pad for the arrows, A Enter, B Esc, X space, Y Tab, L1 and R1 Page Up
and Page Down, Select zoom, Start the menu.

## The HP Jornada 720

The whole handheld PC: the 206 MHz StrongARM, 32 MB of memory, the 640x240 colour touchscreen, the keyboard and the
sound. It runs Windows CE (Handheld PC 2000) and the programs in its ROM: Pocket Office, Internet Explorer, Media
Player and HP's own.

The ROM is HP's and Microsoft's, so it isn't included, and **you need to supply the 32 MB one from a Jornada 720**, as a
`.bin` or in a zip. If the 256-byte settings chip (EEPROM) is with it, that's used too. Choose *Computer* in the menu,
then *HP Jornada 720*. It looks in Downloads and `KilobytePocket`, or you can browse for it.

- Your finger is the pen. Tap an icon twice to open it.
- The row of pictures on the keyboard opens the main programs. The **on/off** key or Android's Back opens our menu.
- Its memory is kept when you leave, in `KilobytePocket/HP Jornada 720`, so it carries on where it was.
- On a gamepad, Select is the Windows key; the rest is as above.

- **Cards:** open any file, zip, folder or card image and it goes in the CompactFlash slot; Windows calls it *Storage
  Card*. To install a program, open its `.cab` or its Windows CE (StrongARM) `.exe`, then run it from there.
- *New blank card* gives you 32 MB to save on, and *Copy the card's files to this device* gets them back.

Not done yet: the PC Card slot, the network, and the serial and infrared ports.

## The Psion Series 5mx

All of it: the 36 MHz ARM710T, 16 MB of memory, the 640x240 touchscreen in sixteen greys, the icons printed round it,
the keyboard, the sound and the CompactFlash slot. It runs EPOC Release 5 and everything in its ROM: Word, Sheet,
Contacts, Agenda, Email, Calc, Jotter, Sketch, Data, Record, Time, Program (OPL) and Bombs.

The ROM is Psion's, so it isn't included, and **you need to supply one from a Series 5mx** (10 or 16 MB), as a `.bin` or
in a zip. An Ericsson MC218's works too. Choose *Computer* in the menu, then *Psion Series 5mx*. The first start takes
about half a minute.

- Your finger is the pen, on the screen and on the icons at the left and along the bottom.
- The small orange key beside Q, or Android's Back, opens our menu. Tap Shift, Ctrl or Fn to use it with the next key.
- A card is drive **D**. They work as they do on the Jornada.
- It switches itself off when it's left alone, as the real one does. Esc or a tap wakes it.
- On a gamepad, Select is the Menu key.

Not done yet: the microphone and the infrared port.

### The internet

There's a pretend WiFi modem in the 5mx's serial port, which uses this device's own connection (*WiFi modem* in the menu
turns it off). EPOC's own programs can dial with it:

1. In *System*, press Ctrl+L and set *Remote link* to *Off*. It starts as *Cable*, which keeps the port to itself.
2. In the *Control panel*, open *Modems* and *Dialling* in turn and choose *OK* in each: the usual settings will do.
3. Open *Internet* there, choose *New* and then *OK*. Turn off *Use "smart" dialling*, and type `777` as the number. In *Account*,
   turn off *Manual login* and put anything as the name and the password. Then *Done*, and *OK*.

The *Email* program has fetched mail like this. It's from 1999, though, and can't do the secure connections that nearly every
mail service and website needs now. The *Comms* program can call a server directly: *Set up* and *OK*, then
`ATDTexample.com:23`. For real 5mxs there are WiFi modems which do the same.

## Pocket for the 5mx: our own system for a real one

`pocket5mx` is the other way round: a small system that runs on a bare Series 5mx, with no EPOC under it. It has a home screen of two pages (tap the arrow, or go off the edge with the arrow keys),
**notes** (kept as ordinary text files in the card's `NOTES` folder, and saved by themselves), a **diary**, **contacts**, a **calculator**, a word processor called **Words**, a spreadsheet called **Sheet**, **email**, **BBC BASIC**, **Pascal**, a **BBC Micro**, **adventures**, the **web**, a **terminal** for SSH, telnet and serial, and **DOS**, which is the 200LX's hardware and BIOS
from here with a PC processor written in ARM code, and FreeDOS. **It hasn't been tried on a real 5mx yet.** You can use it without one: choose
*Pocket for the 5mx* in the app's computers. It needs no ROM.

The diary is one iCalendar file, `DIARY\DIARY.ICS`, so other calendars can import it, and an `.ics` exported from one can be put there instead. Whatever
it doesn't understand in one is kept. Entries with a time zone or more complicated repeats are shown but can't be changed, only deleted, and times in UTC are
shown as the time in Britain. Contacts are one vCard file in the same way, `CONTACTS\CONTACTS.VCF`, of up to 512 KB, and files from Android phones and iPhones can be read. An entry can have an alarm, which rings in Notes, in DOS and when the 5mx is switched off: for a minute, and again
every five minutes for half an hour if nobody answers. (In the app, it only rings while the app is open.)

### Words

*Words* is a small word processor, made to keep up with fast typing: on the emulated 5mx a letter takes about a hundredth of a second to appear, in a document of sixty pages too.

* It reads and writes **Word's `.docx`**, **OpenOffice's and LibreOffice's `.odt`** and **plain text**, with nothing else needed at the other end. They go in the card's `WORDS` folder. It lists any at the
  top of the card too. An older Word's `.doc` won't open: save it as `.docx` first.
* **Fonts** from 8 to 72 points: Calibri, Arial, Times New Roman and Courier New, shown in free ones that are the same widths ([Carlito](https://github.com/googlefonts/carlito) and
  [Liberation](https://github.com/liberationfonts), drawn from their outlines as they're needed). A document's other fonts are shown in the nearest of those, and keep their names.
* Bold, italic, underlined, struck out, raised and lowered; colours and highlights, shown as greys and kept as they are.
* A title and three sizes of heading; bullets and numbers up to four deep; left, centre, right and straight on both sides; edges, first lines and spacing; tab stops of each kind, with dots before
  them or not; borders and shading; and new pages.
* **Styles**: change what the usual ones look like, make your own from what's at the cursor, and everything in that style changes at once. They go into the Word or OpenOffice file as real ones.
* The strip at the top has the font, size, style and the rest, and the menu has everything. The usual keys work: Ctrl with B, I, U, Z, Y, F, A, C, X and V, D for the font, T for the style, [ and ] for the size,
  and a space to take the looks off. Ctrl with 1 to 4 is a heading, and 0 puts it back.
* `* ` or `1. ` at the start of a line begins a list. Tab and Shift+Tab move it in and out.
* **Spelling**, the British way: dots go under words that aren't in its dictionary of 90,000, unless you turn that off. *Check the spelling* (Ctrl+K) goes through them, offering what each might have
  been meant to be, and keeps words of your own in `MY WORDS.TXT` in the same folder. The words are [SCOWL's](http://wordlist.aspell.net).
* **Find and change** (Ctrl+H), one at a time or all at once. **Outline** (Ctrl+O) shows just the headings: fold them, go to one, or move one with everything under it.
* **Templates**: a letter, a memo and a report to start from, any document of your own kept as another, or one that every new document starts like. They're in the card's `TEMPLATE` folder.
* It saves by itself when you pause, and keeps enough to undo a long way back.
* **Tables**: type into the cells in place, or open one and it's a document of its own, with everything that goes in one. Rows, columns, widths, shading, lines, and cells that are joined in the file stay so.
* **Pictures**: `.jpg` and `.png` files from the card (up to 700 KB), shown in the screen's four greys and kept as they were. **Sketches** are drawn with the pen, right on the screen.
* **Pages**: the paper and its edges, words at the top and bottom of every page with the page's number, a look at the pages as they'd be on paper, and **PDFs** with the fonts in them, whose words can be found and copied.
* **Passwords**, as Word and Excel have them, for `.docx` and Sheet's `.xlsx`: they open in those, and theirs open here. The key takes a few seconds to work out on a 5mx, and over a minute for files from newer versions, until
  they've been saved here once. What's written is locked the way Office 2007 does it, with 128-bit AES, so a password that's hard to guess matters.
* Links in a document are kept. Footnotes, comments, columns, and drawings made in Word aren't shown and can't be. If a document has any, the first change asks whether to leave the original as it is and change a copy.

### Sheet

*Sheet* is a small spreadsheet, and like Words it puts keeping up first: only what depends on a change is worked out again. On the emulated 5mx the cursor moves in about a hundredth of a
second, and a sheet of 600 rows with 1,200 sums in it opens in two seconds and works everything out again in a third of one.

* It reads and writes **Excel's `.xlsx`**, **OpenOffice's and LibreOffice's `.ods`** and **`.csv`**, sums and all, in the card's `SHEETS` folder. An older Excel's `.xls` won't open: save it as `.xlsx` first.
* Up to 9,999 rows and 256 columns, with 15,000 cells filled in, and several tables to a file, whose sums can use each other.
* Over 135 functions, among them SUM, AVERAGE, IF, COUNTIF, SUMIF, VLOOKUP, INDEX, MATCH, ROUND, PMT, dates and words. The Menu key offers the usual ones, and the rest, while you type a sum. Places can have names, for sums like `=SUM(Rent)`. After `=`, tap a cell or drag over some to put them in it, or use the arrows.
* Pounds, per cent, dates written five ways, times, decimals, scientific and hidden; fonts and sizes, bold, italic, underlining, shading, borders and coloured letters (the colours show as greys here); left, centre and right; copying down and across; putting rows and columns in and taking them out; sorting, by up to three columns; headings that stay in sight; and finding.
* A table can be locked, apart from the cells you leave open.
* **On paper**: see the pages as they'd come out, and make a PDF, with a choice of paper, margins, headers and footers, lines between cells, and fitting all the columns on a page. Headings that stay in sight are on every page, and graphs follow the table.
* **Graphs**: columns, bars across, lines, areas, pies and points, side by side, piled up or as shares of the whole. Put the cursor in some numbers and tap the graph at the top (or Ctrl+H), and it works out which are names and which are numbers. It fills the screen, in patterns that are easy to tell apart in four greys, and follows the numbers as they change. They're ordinary Excel or OpenOffice charts in the file, and the ones in files from elsewhere can be seen and changed here. One can be kept as a picture, for *Words*.
* Choose some cells and the bottom of the screen says what they come to. It saves by itself, and undoes a long way back.
* It can't show or keep pictures, joined cells, comments, macros, looks that change by themselves, or the fancier parts of charts, such as trend lines and two kinds in one. As with Words, it asks before it changes a file that has any.

### BBC BASIC

This is Acorn's own BBC BASIC V, the one that came with the Archimedes, which RISC OS Open keeps up to date. It's written in ARM's assembler and the 5mx has an ARM, so
nothing's emulated: here it did 100,000 empty loops in 0.15 seconds and 2,000 each of `SIN` and `SQR` in 0.09. Its ARM assembler works too, with `[` and `]`, and so do `SYS`, `HELP`
and procedures, `CASE`, `WHILE` and the rest. It has about 3 MB for a program.

* **Type at the prompt**, as ever: `PRINT 2+2`, or lines with numbers and then `RUN`. The arrows change the line and bring back earlier ones. Esc is Escape, and pressing it
  again stops machine code that isn't listening. Ctrl with 1 to 0 are the function keys, for `*KEY`. Fn and Shift with `\` is `|`.
* **`EDIT`**, or *Edit it* in the menu, has the whole program to change as you like, with no line numbers to look after unless it uses them. Ctrl+R runs it.
* **Programs** are in the card's `BASIC` folder. `SAVE` keeps them in BASIC's own form (`.BAS`, the same as a BBC's and an Archimedes'), and `TEXTSAVE` or a name ending in `.txt` as plain text. `LOAD` and `CHAIN`
  take either, so a listing can be copied to the card from any computer. `SAVE "WORDS/X"` is another folder. The one that you leave is there when you come back.
* **The screen** is 80 by 26 letters to begin with, or 40 by 26 with the magnifying glass. `MODE` 0 to 15 are the BBC's and the Archimedes', teletext included, with their colours as greys: every
  sixteenth line of the 256-line ones shares a row with the one above. `MODE` 25 to 28 fit the Psion exactly, at 640 by 240 dots with 2, 4, 16 and 256 colours. All the shapes of `PLOT` are there, as
  are `VDU 5`, windows, your own letters, both screens for smooth movement, and the pen as `MOUSE`. The menu has *White on black*.
* **Sound** is one voice, and only beeps: the lowest channel's, with an envelope's pitch but no loudness.
* `*CAT`, `*DELETE`, `*RENAME`, `*COPY`, `*TYPE`, `*SPOOL`, `*EXEC`, `*LOAD`, `*SAVE`, `*KEY`, `*FX` and `*TIME` work.

Programs that are all BASIC should run. Those with 6502 machine code, or that write straight to a BBC's or an Archimedes' screen memory, won't, and neither will ones for RISC OS's desktop.

### Pascal

*Pascal* has the language of Turbo Pascal 5.5, objects and all, with somewhere to write programs and menus along the top. It's written afresh, with nothing of Borland's in it. A program is made
into ARM code on the Psion itself, in under half a second for a few hundred lines, and runs at the processor's full speed: ten rounds of the usual sieve, to 8,190, take it less than half a second.

* **Ctrl+R** makes it and runs it. If there's a mistake, the cursor goes to it and the line at the bottom says what it is. The same goes for something that goes wrong while it's running, such as a number
  that's outside an array. **Ctrl+K** only looks for mistakes. **Ctrl+C**, or the Menu key, stops a program, even one that's going round and round.
* **Ctrl+T** goes through it a line at a time, with every variable and what's in it underneath. **Ctrl+B** marks a line, and then it runs until it gets there.
* **Programs** are plain text in the card's `PASCAL` folder, saved as you leave or run them, so those from a PC can be copied there. *Compile, Make a program file* makes a `.KPP`, which starts straight away and has
  none of the text in it. *Programs* on the home screen can have shortcuts to either.
* **Units**: `Crt`, on a screen of 80 by 25 with its colours as greys, `Dos`, and your own, which are looked for beside the program and then in `PASCAL`.
* **`Graph`** draws on 640 by 240 with all of Turbo Pascal's lines, shapes, fills and letters, though every font but the first is a bigger version of it. It needs no `.BGI` file. Ask it for `GetMaxX` and `GetMaxY`, as nothing's 480 dots high here.
* **`Pocket`** is for programs that look like Pocket's own: its letters, boxes, menus, questions and the pen. `WaitEvent` stops the processor until there's something to do, which is kind to the battery. It has `WaitEvent`, `GetEvent`, `FillBox`,
  `FrameBox`, `InvertBox`, `Dot`, `DrawText`, `TextWide`, `TitleBar`, `FootNote`, `Ask`, `Menu`, `AskWords`, `SetClip`, `GetClip` and `Mains`: `Taps`, which is there to begin with, uses most of them, and
  [prelude.inc](pocket5mx/pascal/prelude.inc) has what each is given.
* **What's different**: a `Real` is 8 bytes and so is a `Double`, so files of records from a PC may not match. Sums are done in 32 bits, though an `Integer` is still 16. Pointers are 4 bytes and there's no 64 KB limit on
  anything. Arrays are checked unless there's a `{$R-}`. What's only for a PC (`asm`, `inline`, `Mem`, `Port`, `Intr`) isn't there. `POCKET` is defined, for `{$IFDEF POCKET}`.

### RetroBeeb Mini

*RetroBeeb Mini* is a BBC Micro: a Model B with 32 KB, BASIC II and Acorn's 1770 disc system, and its ROMs come with Pocket. Its 6502 is written in ARM code. In the emulator, which counts the
5mx's own clocks, Elite runs at full speed with some to spare, split screen and all. **How it does on a real one isn't known yet.**

Put discs (`.ssd` and `.dsd`) in `BEEB` on the card. Choosing one starts it as Shift and Break would, and leaving keeps everything as it was for next time. The Menu key has the rest:

* **What the arrows press** makes the Psion's arrows and Enter into the keys that a game wants, such as Z, X, `:` and `/`. It's remembered for each disc.
* **Keep this moment** and **Go back to the one kept** are for the hard parts. There's one for each disc.
* **New empty disc** makes one to save your own programs on. What's written to a disc goes on the card once the drive stops.
* **Break**, **Black on white**, **Sound off**, and **A disc for drive 1**.

Ctrl and a number is one of the red keys, `f0` to `f9`, Fn and the right arrow is Copy, and the scissors type what was last copied. The letters and symbols are where they are on the Psion.

The screen has 240 lines and the BBC has 256, so some lines share a row. Four colours or fewer are four shades, and more are made of dots. The Psion can only beep, so the loudest of the BBC's three notes is the one you hear.
There's no cassette, joystick, printer, second processor or sideways RAM, and a protected disc needs an ordinary copy.

### Adventures

*Adventures* plays the text games of four makers, and anything else made for the same systems. They go in `STORIES` on the card.

| Whose | Files | What comes with it |
|---|---|---|
| Infocom | `.z1` to `.z5`, `.z7`, `.z8`, `.dat`, Blorbs | **Zork I, II and III**, as Microsoft has put them under the MIT licence. The [Interactive Fiction Archive](https://ifarchive.org) has hundreds of newer games that are free |
| Level 9 | `.dat`, or whatever has one inside, and for the pictures a `.pic` with the same name, or the same but for its number | **14 games**, as Level 9 has put them under the Apache licence, from *Colossal Adventure* to *Scapeghost*. Their pictures are here too, some from the Amiga's disks. The licence is for "text and code" and doesn't name pictures, so if they're yours and you'd rather they weren't here, say so and they'll go. The two *Adrian Mole* games are left out, as Adrian Mole is somebody else's |
| Scott Adams | `.dat`, as ScottFree has them | None: they're free to download, but not ours to give out |
| Magnetic Scrolls | `.mag`, and for the pictures the `.gfx` with the same name beside it | None. Wonderland's `.hnt` gives it its hints |

* **Pictures** go beside the words, in four greys. The menu hides them. Wonderland's don't move. Level 9's `.pic` is either the `PICTURE.DAT` that came with one of their games with drawings, or their paintings in one file: `KP9P`, how many there are, for each its number and where it is and how long (1, 4 and 4 bytes), and then each as a `.SQU`, as Level 9 kept them for the Atari ST. Those from the Amiga have had their 32 colours made into 16 greys.

* **Tap a word** anywhere in the text and it's added to what you're typing. Up and Down bring back what was typed before.
* **Take back the last move**, on the menu, works in any of them, even the ones from before there was such a thing.
* **Leaving keeps your place**, half a command and all, and so does switching off. *Save* on the menu makes as many saved games as you like. Infocom's and Scott Adams's can be read by Frotz and ScottFree.
* Page Up looks back, the magnifying glasses change the size of the letters, and `SCRIPT` puts what's said in a text file beside the story.

`build/story` and `tests/story` have its tests. Each kind has been played beside the interpreter that everyone uses for it, or its maker's own, with the same thousands of random commands. The oldest kind of Level 9 file is meant to work but hasn't been tried.

### The web

*Web* shows modern pages on a 5mx: the text, links and forms, with pictures in four greys. A computer at home does the hard part.
It opens the page in Chromium and sends the Psion only what it can use, usually a few KB, down the serial cable by way of a WiFi modem. In the
app the modem is a pretend one, so there's nothing to buy.

**The easy way** is [Kilobyte Pocket Link](#kilobyte-pocket-link), on a computer that you use anyway. Join the Psion to it once, with *Link* on the home screen, and Web and Email
work whenever it's running, by the cable or by WiFi. It needs Chrome, Edge or Chromium.

**The server** does the same without a computer being left on for it, and is for Debian 12 or later: a small virtual machine will do, with 2 GB of memory or more. As root:

    wget -qO- https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server/install.sh | sh

It installs Debian's Chromium and starts by itself from then on. It ends by saying where its settings page is and the password for that, and gives you a
**pairing code**. On the Psion, choose *Link*, *Connections*, *Add another*, and put the server's address and the code. That's only needed once. Run it again to bring
the server up to date. As root, `sh /opt/pocketweb/install.sh pair` gives another code, `password` instead makes a new password for the settings page, and `remove` takes it all off.

* **Who can use it:** only Psions that have been paired. Each has a key of its own, and the settings page can pause one or take it off. Anyone else is hung up on, and kept out
  for a while if they go on trying.
* **What passes between them is encrypted**, on the Psion itself, with new keys for every call: Noise's `NNpsk0` pattern with Curve25519, ChaCha20-Poly1305 and SHA-256.
* **From outside:** turn on *Answer Psions that call from the internet* on the settings page and have your router forward port 7755, and nothing else, to the server.
  On the Psion, put both of the server's addresses with a comma between, such as `192.168.1.50, home.example.com`: it uses whichever answers.
* **The settings page** (port 7756) only answers private addresses, and has no encryption of its own. From elsewhere, use `ssh -L 7756:localhost:7756` to the server and open `http://localhost:7756`.
* **Your home network** can't be reached by way of a web page. The settings page can let Psions open what's there, but only what they ask for by its address.
* Each Psion has cookies of its own. Mail passwords stay on the server, and it doesn't note down which pages were opened.

Websites that are hopeless on a Psion, such as YouTube, are listed in `heavy.txt` there, and you can add your own on the settings page. The lock is our own work and new:
it's tested against an independent version of Noise and against people being awkward, but no one else has looked it over.

**On the Psion**, type an address or some words to look for. (Where it looks is below.) Tab goes from link to link, Enter opens one, Space reads on and Esc goes back. Menu has bookmarks, and
*Keep it on the card*, for reading later with nothing plugged in. The port goes off 20 seconds after the last page.

**Connections:** the Psion remembers every computer that you've joined it to, whether that's Link on a Mac, Link on a phone or the server. *Connections*, in *Link* or under *Set up*, has
the list. Enter on one uses it for everything. Web and Email go along with that unless you give them one of their own: Ctrl+U in either.

**Searching** tries one place after another until one answers, and says where the results came from. In order, unless you choose another to go first in the *Web* tab of Link or on the server's settings page:

* **[SearXNG](https://github.com/searxng/searxng)**, if you have your own. It asks many search engines at once. This puts it on a Debian machine, set up for Pocket (as root, and the server above is told about it if it's there):

      wget -qO- https://raw.githubusercontent.com/pjwalton1972/KilobytePocket/main/server/searxng.sh | sh

* **Brave Search**, if you give it a key of yours. Some searches each month are covered by its credit, and more cost money.
* **[FrogFind](http://frogfind.com)**, which is made for old computers and gets its results from DuckDuckGo, when that lets it.
* **Marginalia**, for small and older websites, if you give it a key of yours.
* **Wikipedia and [Wiby](https://wiby.me)** together. They need nothing and know less.

The same page shows how each of them did when it was last asked, and which of SearXNG's own search engines are turning it away. Any of them can be turned off there, and *Try them all now* asks them all.
An engine that sends SearXNG things that have nothing to do with what was asked, as some do to what they take for a robot, is spotted and those are left out.
One that doesn't answer is left alone for ten minutes. What's found is remembered for a day, in memory and not on a disk, and *Look again* at the end of it asks afresh.

Files of up to 1 MB can be downloaded, to `DOWNLOAD` on the card, where DOS can run them and EPOC can find them. The server looks inside a zip, so that you can have
what's in it, in a folder, or just one of its files. Names are cut to fit DOS, and nothing that's there already is written over. A megabyte takes about a minute and a half.

**A real WiFi modem** (a WiRSa, say) needs to be on your WiFi, at 115200 baud, and a null modem adapter between it and Psion's own cable. If it's at another speed, Pocket tries
to set it. None of this has been tried with a real one yet.

### Email

*Email* has mail from as many accounts as you like, in one inbox or each on its own. Link or the web server above does the talking to the mail servers, over IMAP and SMTP,
so the Psion never has the passwords, and it's all over in one short call: 45 messages took about 4 seconds here.

**Accounts** are added in Link, or on the server's settings page, under *Email*. An address and a password are usually enough.

* **Gmail** needs an app password, from [myaccount.google.com/apppasswords](https://myaccount.google.com/apppasswords), which Google only offers with 2-Step Verification on.
* **Yahoo** needs an app password too, made on its account security page.
* **Your own servers** use the ordinary password. If they aren't found from the address, put their names under *For your own mail server*. One with a home-made
  certificate can be allowed, and from then on only that very certificate will do. Passwords are never sent without encryption.
* **Outlook.com and Hotmail** don't work yet, as Microsoft wants its own way of signing in.

**By itself:** in the list, Menu and *Folders and settings* can have it look for new email every 2 minutes to every hour, as well as when you ask. It's off to begin with. It
only does it while Email is open, and waits until you're back at the list if you're reading or writing. On the mains the Psion stays on for it. On batteries it still switches
off after three minutes, and looks when it's on again, if it's due.

The passwords are in a file on the server, `mail.json`, that only root and the server's own user can read. They aren't encrypted, as the server has to be able to use them.

**On the Psion**, choose *Send and receive*. Everything else works with nothing plugged in: read, write, answer, star, delete, file away or move to another folder,
and the mail server is told the next time. What's written waits in *Waiting to go*, and is never sent twice if a call is cut off. Addresses are suggested from
Contacts, and Contacts can begin an email. In the list, Enter reads, R answers, L answers everyone, F passes it on, D deletes, A files it away, U marks it as not read and S gives it a star.

It keeps the newest 100 of each box (25 to 300, in *Folders and settings*), and up to about 45,000 letters of each. Attachments stay on the server until you open one: pictures
are shown in greys, and others are saved to the card, up to 1 MB. Files from the card can be sent, of up to 500 KB each. What came with a message isn't sent along when it's passed on.
It has been tried with mail servers of our own (Dovecot and a small SMTP one), but not with Gmail or Yahoo yet.

### The terminal

*Terminal* does SSH, telnet and serial: tap which, or press Tab. **SSH** logs in to Linux servers and the like, by way of the WiFi modem. All the encryption is done on the Psion (it takes about a second), so
neither the modem nor the network can read what passes. Type who and where, such as `pete@192.168.1.50`, or with `:2222` on the end if it isn't at port 22.
The first time, it shows the server's fingerprint for you to compare; if that ever changes, it warns you before anything's sent.

* There are four sizes of letters, from 80 by 24 to 45 by 11, on the magnifying glasses. vim, nano, htop, less, Midnight Commander and tmux work.
* Ctrl with 1 to 0 is F1 to F10. Shift with up and down (or dragging the pen) looks back at the last 300 lines. The scissors paste, and copy the screen.
* **Log in without a password**, in its menu, gives the Psion a key of its own and tells the server to let it in. The key's on the card, so it can have a password
  itself. Passwords are never kept.
* It speaks what OpenSSH has had since 2014: Curve25519, Ed25519 host keys and ChaCha20-Poly1305. A server with only RSA or ECDSA keys, or only AES, won't do.
* Leaving, or the Psion switching itself off, hangs up. It stays on for ten minutes after the last key. tmux on the server keeps your place.

**Telnet** is for bulletin boards and old machines. It isn't encrypted, so don't use a password there that you use anywhere else.

**Serial** has no call at all: it's the port itself, at 300 to 115200 baud with 8 bits and no parity, for whatever's on the cable. That can be a modem's own commands, a
router's console or a computer. Psion's cable goes straight into a computer; anything else that's made to be plugged into a computer needs a null modem adapter too.
Backspace sends 127, and Ctrl with it sends 8. If nothing shows as you type, the menu has *Show what I type*.

**Setting up a WiFi modem** is in the menu, before you connect: it finds the modem at whatever speed it has, sets that to 115200, tells it your WiFi's name and password and has it
remember them. It knows the three families of commands that most of them have: the WiRSa, The Old Net's and others that began as the same program, Zimodem, and the newer
firmware for The Old Net's v6. A WiRSa with a menu on its screen has to be put in its modem mode first. Once that's done, *Web* and *Email* find the modem by themselves too.
This was written from their instructions, and hasn't been tried with a real one yet.

The SSH here is our own, and new: it's been tested against OpenSSH and Dropbear, but no one else has looked it over. The encryption under it is [Monocypher](https://monocypher.org).

### DOS online

DOS has a serial port, COM1, on the 5mx and on the 200LX in the app. Two things use it, and it's only on while they do:

- **`TERM`** is a small terminal for bulletin boards and the like: `ATDTexample.com:23` calls one, and Alt+X leaves. (Alt is *Menu* on a 5mx.) It knows ANSI's
  colours and positions. `TERM 9600` is for something slower.
- **A network card**, as far as DOS programs can tell: there's a packet driver at interrupt 60h, with nothing to load. It dials 777 on the WiFi modem when a program first uses
  it, and hangs up a minute after the last one. [mTCP](http://www.brutman.com/mTCP) has telnet, FTP, web downloads, IRC and more for it. Put it in `C:\MTCP` (*Web* can download
  the zip) and type `NET`, which gets it an address.

It's made for the batteries. In the emulator the 5mx's processor is stopped for 99.9% of the time while you read, about 99% while you type and about 90%
at DOS's prompt, and it switches itself off after three minutes alone. DOS runs a small test program about one and a half times as fast as a 200LX.

Pocket has the first 10 MB of the card to itself, and your files have the rest. The first time it starts from a new card it offers to get the rest ready: FAT16, or
FAT32 on cards over 2 GB, up to 8 GB. Cards from before there were two parts go on working as they were, and Pocket offers them the same if there's space left on them; *Set up* has it too.
EPOC shows both, as D: and E:, or just Pocket's if the other is FAT32. DOS only sees the part with your files. That's guarded as well: FORMAT, FDISK and anything else that tries to write over how the card is laid out is refused, and can't write anything more until DOS is started again.

**Your own DOS:** FreeDOS is what's there to begin with, with your files as C:. Menu and Enter, in DOS, has the rest. *New hard disk* makes a disk that's really a file in the card's DISKS folder, which can be
formatted, divided and generally mistreated without harm to anything else. Put images of your DOS's floppies in the DISKS folder, start from the first, and change them from the
same menu while it sets itself up. Then C: is that disk and D: is your files. *Which DOS* changes between them. Images made elsewhere work too. It should suit DOS up to 6.22, but it has only been tried with
FreeDOS's own; Windows 95's needs a 386. MS-DOS and PC DOS can't see FAT32, so choose *Only 2 GB* when the card is made ready if you want D: in those.

To put it on a real 5mx, write `Pocket card.img` to a CompactFlash card (this wipes the card), open the card on the Psion's
System screen and tap `POCKET.EXE`. **It takes over the whole machine, so everything on the Psion's C: is lost**; copy what you
want to keep to another card first. The reset button brings EPOC back. `POCKET.LDD` is a device driver as far as EPOC knows, and takes over
when EPOC sets it up. In the emulator that works with every Series 5mx, 5mx PRO and MC218 ROM tried that starts here at all (14 versions).

| | |
|---|---|
| Anywhere | Fn and Esc: off. Fn and Tab: Caps Lock (BASIC remembers its own). The Menu key: a menu. The icons printed round the screen open things and more, and *Extras* is where to choose what each one does |
| Notes | Ctrl+N new, Ctrl+D delete, Ctrl+A, C, X and V as usual, Shift and the arrows to select. The magnifying glasses change the size of the text |
| Contacts | Type to find someone, by name, company or number. Enter changes them, Ctrl+N adds someone |
| Calculator | Type a sum and press Enter: `12.50*3+20%`, `sqrt(2)`, `2 pi`, `sin 30`. Up brings one back, and `ans` is the last answer |
| Diary | *Agenda*, printed under the screen, opens it. Type to add something: `10:30 Dentist` and `10:30-11:15 Dentist` both work. Enter opens a day or changes an entry, Ctrl+D deletes, Ctrl+T is today, and Fn with up and down is a week or a month |
| Link | Beside *Set up*. Joins it to [Kilobyte Pocket Link](#kilobyte-pocket-link) on a computer, by the cable or by WiFi. Tab changes which |
| Programs | Shortcuts to DOS programs, BBC discs, adventures, and programs that you've written in BASIC or Pascal. Menu adds one, and a tap or Enter runs it |
| DOS | Menu and a number: F1 to F10. Menu and Enter: disks, floppies and other kinds of DOS. Menu and Esc: home |

`pocket5mx/build.sh OUT` makes it all (with `arm-none-eabi-g++`), in `OUT.files`; add `app` to put it in the app as well. `build/psion - image CARD.img run 100
start OUT 0x20000 run 60 ppm OUT.ppm` runs it with no window. `build/core86` compares its processor with the one the 200LX uses, a random instruction at a time.

## Kilobyte Pocket Link

For Windows, Mac, Linux (and Raspberry Pi) and Android phones: it joins a Psion that's running Pocket to your computer or phone, by the serial cable or by WiFi. It looks after the files on it, gets it web pages and email, and keeps its diary and contacts the same as online ones.
[Download it here](https://github.com/pjwalton1972/KilobytePocket/releases/tag/link). Drag files and folders in, save what's on the Psion to *Downloads*, rename, delete, and set its clock.

- **By cable:** choose the port in Link, then *Link* and *Cable* on the Psion. There's nothing to set up, and it pairs them for WiFi too.
- **By WiFi:** with a WiFi modem on the Psion, choose *Link* and *WiFi* there, and type the address that Link shows. The first time it needs a code, unless they've been joined by cable.
- **Web and Email** on the Psion need nothing more while Link's running: *Keep running when this window's closed* in its settings helps. Each has a page in Link for its settings, and email accounts are added there. The passwords stay on the computer, in a file that isn't encrypted but is only for you, and the Psion never has them.
- **Diary and contacts** can be kept the same as calendars and address books online, by CalDAV and CardDAV: your own server's, iCloud's, Google's or Yahoo's (which has no contacts). Add them on Link's *Diary* page. It's done whenever the Psion connects with *Link*, or with *Sync now*. What's changed in either place is changed in the other, and if both have changed the same thing you get both. Entries that were over 60 days ago aren't put on the Psion, photos stay online, and invitations with other people in them can only be changed online. If a lot would be deleted, it asks first. Those with a repeat that the Psion can't change are shown there, but can only be deleted.
- **Back up** copies the card to *Backups*, in the same folder as what you save from it. *Latest* there is the card as it is, in ordinary files, and only what's changed is copied the next time. What a file was before, or one that's been deleted, goes in *Earlier*, which has the last 20 times. *Put it back* fills in what's missing, or puts everything back over what's there, on the same card or a new one. It leaves out Pocket itself and its settings, which have the pairings in them, and the private SSH key.
- **A newer Pocket** is offered when there is one, and *Update it* puts it on the card in a few minutes, without touching your files. The one that's there stays in use until all of the new one has arrived and been read back. Then press the Psion's reset button, and start it as usual. If the new one won't start, the old one's there as `POCKET.OLD`: in EPOC or on a computer, delete `POCKET.LDD` and give that its name.
- **Terminal and DOS** can get to the internet by the cable too, as Link is a modem for whatever's on it: choose SSH or Telnet in Terminal, or type `NET` in DOS, and it's as if there were a WiFi modem. It can be turned off in Link's settings.
- **From outside your home**, turn that on in its settings and have your router forward port 7755 to the computer. On the Psion, put your home's address in Link's menu.
- What passes between them is encrypted, and only Psions that are paired can connect. A file on the card is only replaced once all of the new one has arrived and been checked.
- It uses Chrome, Edge or Chromium for its window, or a page in whatever browser there is. Web pages for the Psion do need one of those three.
- On a Mac, the first time, it has to be allowed in *System Settings, Privacy & Security*, as it isn't signed yet. Windows may ask too: *More info*, then *Run anyway*.
- **On an Android phone** (9 or later) it's an app, which carries on in the background, with a notification, until you choose *Quit*. For the cable it needs a USB serial adapter: FTDI, CP210x, PL2303, CH340 and most others will do. *Web* and *Email* then go by the phone's WiFi or mobile network, so there's no need for a WiFi modem. A WiFi modem can join the phone's hotspot instead. Web pages use the phone's own browser parts (Android System WebView), which keep one Psion's cookies at a time. Files from the Psion go in *Download/Kilobyte Pocket*.
- On Linux, if the port isn't allowed: `sudo usermod -aG dialout $USER`, then log out and in.

It's in `link/`, in Go, with nothing to fetch: `cd link && go build`. The Android app is made with `sh link/packaging/android.sh VERSION NDK` and then `./gradlew :link:assembleRelease`. It has all been tried with the emulated 5mx, by an emulated cable and modem, and **not with real ones yet**. The Android app has only been tried in Android's emulator, by WiFi: there's nowhere to plug an adapter in there.

## Computers to come

- Other Psions: the Series 3 family, Siena, Series 5, Revo, Series 7 and netBook

- HP Jornada 690
- Poqet PC
- NEC PC-8201A and its relatives
- NEC MobilePro (Windows CE)
- OpenPandora
- Others being considered: Psion Organiser II, Cambridge Z88, Amstrad NC100 and NC200

## Not done yet

For the 200LX: HP's ROM and its built-in programs, HP's zoom modes for DOS programs, expanded memory, the infrared port,
printing, save states, and versions for other systems.

## Building

    cmake -B build && cmake --build build && ctest --test-dir build

`build/headless` runs a 200LX with no window, and `build/jornada` a Jornada 720 and `build/psion` a Series 5mx; their options are at the top of
`tests/headless.cpp` and `tests/jornada.cpp`. The tests use stand-ins for
the ROMs. The Android app
builds with `./gradlew :android:assembleRelease`.

- `core/lx200.*` the hardware, `core/lx200_bios.cpp` and `bios/bios.asm` the BIOS (`tools/makebios.sh`, needs nasm)
- `core/i8088.*`, `core/pcdisk.*` from Kilobyte: the CPU, and making FAT disks
- `core/jornada.*` the Jornada 720, `core/arm.*` its CPU (from GPem) and `core/s1d13506.*` its display chip
- `core/psion5mx.*` the Psion Series 5mx, `core/cfcard.*` CompactFlash cards, and `core/modem.*`, `core/ppp.*` and `core/internet.*` its WiFi modem
- `android/` the app

HP's own calls were written from their descriptions in Ralf Brown's Interrupt List.

## Licence

Copyright (C) 2026 Pete Walton. GNU General Public License, version 3 or later: see `LICENSE`. What's included from
elsewhere is listed in `assets/NOTICES.txt`. There is no HP, Microsoft, Lotus or Psion software in this repository.

The BBC Micro's ROMs, in `pocket5mx/beeb/roms`, aren't covered by that. OS 1.20, BASIC II and DFS 2.26 are (C) Acorn Computers, and the teletext letters are (C) Mullard / Philips. They're here so that it works, as they are with other BBC emulators.
