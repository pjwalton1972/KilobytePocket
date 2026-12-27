program Basics;
{ Whole numbers, loops, CASE, sets, strings, records and procedures. }
const
  Limit = 10; Neg = -5; Name = 'Pocket'; Esc = #27; Both = 'a'#66'c'^A;
  Half = 0.5; Mask = $FF and not $F; Big = 100000;
type
  Colour = (Red, Green, Blue, White);
  Small = 1..9;
  Point = record X, Y: Integer end;
  Shape = record
    Name: string[10];
    case Round: Boolean of
      True: (R: Real);
      False: (A, B: Integer; C: array[1..2] of Byte)
  end;
  List = array[1..Limit] of Integer;
  Grid = array[0..3, -1..1] of LongInt;
  Letters = set of Char;
var
  i, j, k: Integer; w: Word; b: Byte; l: LongInt; s, t: string; c: Char; ok: Boolean;
  col: Colour; p: Point; sh: Shape; a: List; g: Grid; ls: Letters; cols: set of Colour; si: ShortInt;
  short: string[5];

procedure Swap2(var x, y: Integer); var t: Integer; begin t := x; x := y; y := t end;
function Fact(n: Integer): LongInt; begin if n <= 1 then Fact := 1 else Fact := n * Fact(n - 1) end;
function Twice(s: string): string; begin Twice := s + s end;
procedure Outer(n: Integer);
var total: Integer;
  procedure Inner(m: Integer);
    procedure Deepest; begin total := total + n * m end;
  begin if m > 0 then begin Deepest; Inner(m - 1) end end;
begin total := 0; Inner(n); WriteLn('Outer ', total) end;
function Sum(a: List; n: Integer): LongInt; var i: Integer; t: LongInt; begin t := 0; for i := 1 to n do begin t := t + a[i]; a[i] := 0 end; Sum := t end;
procedure Early(n: Integer); begin if n > 2 then begin WriteLn('out'); Exit end; WriteLn('stayed') end;
function Mid(p: Point): Point; begin end;

begin
  WriteLn(Limit, ' ', Neg, ' ', Name, ' ', Length(Both), ' ', Ord(Both[4]), ' ', Half:0:1, ' ', Mask, ' ', Big);
  i := 17; j := 5;
  WriteLn(i + j, ' ', i - j, ' ', i * j, ' ', i div j, ' ', i mod j, ' ', -i div j, ' ', -i mod j, ' ', i and j, ' ', i or j, ' ', i xor j, ' ', not i, ' ', i shl 3, ' ', i shr 1);
  for k := -9 to 9 do Write(k div 4, ' ', k mod 4, ' ', k div 7, ' ', k mod 7, ' ', k div -3, ',');
  WriteLn;
  l := 1000000; WriteLn(l div 7, ' ', l mod 7, ' ', l div 10, ' ', l * 3, ' ', -l div 1000, ' ', l div 128, ' ', -l mod 128);
  w := 65535; Inc(w); WriteLn(w); Dec(w); WriteLn(w); b := 250; b := b + 10; WriteLn(b); si := 127; Inc(si); WriteLn(si);
  i := 32767; Inc(i); WriteLn(i); i := -1; WriteLn(i shr 4, ' ', Word(i), ' ', Hi(w), ' ', Lo($1234), ' ', Swap($1234), ' ', LongInt(i));
  for i := 1 to 5 do Write(i:3); for i := 3 downto 1 do Write(i:2); for i := 5 to 4 do Write('never'); WriteLn('|');
  i := 0; while i < 5 do begin Inc(i, 2); Write(i, ' ') end; repeat Dec(i); Write(i, ' ') until i = 3; WriteLn;
  for c := 'a' to 'e' do Write(c, UpCase(c)); WriteLn;
  for i := 0 to 12 do case i of 0: Write('zero '); 1, 2, 5..7: Write('some '); 10: begin Write('ten ') end; else Write('- ') end; WriteLn;
  case Name[1] of 'A'..'M': WriteLn('early'); 'N'..'Z': WriteLn('late') end;
  for col := Red to White do Write(Ord(col), ' '); col := Succ(Red); WriteLn(col = Green, ' ', Pred(col) = Red, ' ', col < Blue);
  p.X := 3; p.Y := 4; with p do begin X := X * 2; Y := X + Y end; WriteLn(p.X, ' ', p.Y);
  Swap2(p.X, p.Y); WriteLn(p.X, ' ', p.Y, ' ', Fact(10), ' ', Twice('ab'));
  Outer(4); Early(1); Early(3);
  for i := 1 to Limit do a[i] := i * i; WriteLn(Sum(a, 10), ' ', a[10], ' ', Sum(a, 3));
  for i := 0 to 3 do for j := -1 to 1 do g[i, j] := i * 10 + j; WriteLn(g[2][1], ' ', g[3, -1], ' ', SizeOf(g), ' ', SizeOf(p), ' ', SizeOf(a));
  sh.Name := 'A square one'; sh.Round := False; sh.A := 5; sh.C[2] := 9; WriteLn(sh.Name, ' ', sh.A, ' ', sh.C[2]);
  { strings }
  s := 'Hello'; t := s; s[1] := 'J'; WriteLn(s, ' ', t, ' ', s > t, ' ', s = 'Jello', ' ', Length(s + t));
  s := s + ', ' + Name + '!'; WriteLn(s, ' ', Pos('Pock', s), ' ', Pos('x', s), ' ', Copy(s, 3, 4), ' ', Concat('a', s, 'b'));
  Delete(s, 1, 7); Insert('My ', s, 1); WriteLn(s); short := 'abcdefgh'; WriteLn(short, Length(short)); s[0] := #2; WriteLn(s);
  Str(1234, s); Str(-7:5, t); WriteLn(s, t); Str(3.14159:0:3, s); WriteLn(s); Val('123', i, j); WriteLn(i, ' ', j); Val('12x', i, j); WriteLn(i, ' ', j); Val('$1F', l, j); WriteLn(l, ' ', j);
  c := 'x'; s := c; s := s + c + 'y'; WriteLn(s, ' ', s < 'xxz', ' ', c + 'q' = 'xq', ' ', c in ['a'..'z'], ' ', 'A' in ['a'..'z']);
  { sets }
  ls := ['a', 'e', 'i', 'o', 'u']; s := 'pocket computer'; k := 0; for i := 1 to Length(s) do if s[i] in ls then Inc(k); WriteLn(k);
  ls := ls + ['x'..'z'] - ['e']; k := 0; for c := #0 to #255 do if c in ls then Inc(k); WriteLn(k, ' ', ls = ['a', 'i', 'o', 'u', 'x', 'y', 'z'], ' ', ['a'] <= ls, ' ', ls >= ['e'], ' ', ls * ['a'..'c'] = ['a']);
  cols := [Red, Blue]; col := Green; cols := cols + [col]; WriteLn(Blue in cols, ' ', White in cols, ' ', cols = [Red..Blue], ' ', cols - [Red] <> [Green, Blue], ' ', SizeOf(cols));
  i := 3; k := 0; ls := [Chr(65 + i), 'Z', Chr(i + 48)..'9']; for c := #0 to #255 do if c in ls then begin Write(c); Inc(k) end; WriteLn(' ', k);
  { true and false }
  ok := (i > 2) and (j < 100) or False; WriteLn(ok, ' ', not ok, ' ', (i = 3) xor ok, ' ', ok and not (i = 4)); ok := (i = 0) or (10 div i = 3); WriteLn(ok);
  if (i <> 0) and (10 div i > 2) and not (i in [1, 2]) then WriteLn('yes') else WriteLn('no');
  WriteLn('abc':6, 'abc':2, 12:6, True:6, 'x':3, '|'); WriteLn(MaxInt, ' ', MaxLongInt, ' ', Low(Small), ' ', High(Small), ' ', High(a), ' ', Ord('A'), Chr(66), ' ', Odd(3), ' ', Abs(-4), ' ', Sqr(12))
end.
