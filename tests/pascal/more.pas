program More;
uses Crt, Stack2, Helper;
{$I MORE.INC}
label 10, Done, 99;
const Tab = ^I; E1: set of Char = ['a'..'c', 'z']; Pairs: array[1..2] of record A: Byte; S: string[4] end = ((A: 1; S: 'one'), (A: 2; S: 'two')); PP: ^Integer = nil;
type Matrix = array[1..3, 1..3] of Real; Day = (Mon, Tue, Wed); DayName = array[Day] of string[3]; Packed_ = packed record A: Byte; B: Integer; C: LongInt; D: Real end; Str5 = string[5]; Cmp = function(a, b: Integer): Boolean;
var i, j, n: Integer; m: Matrix; d: Day; names: DayName; pk: Packed_; s: Str5; big: array[0..2000] of LongInt; x: Real; ch: Char; st: string; a: array['a'..'f'] of Word; w: Word; rr: array_; nest: record In1: record P: ^Packed_; Q: array[1..2] of Str5 end end;
function Less(a, b: Integer): Boolean; far; begin Less := a < b end;
function More_(a, b: Integer): Boolean; far; begin More_ := a > b end;
procedure Sort(var v: array_; n: Integer; c: Cmp); var i, j, t: Integer; begin for i := 1 to n - 1 do for j := i + 1 to n do if c(v[j], v[i]) then begin t := v[i]; v[i] := v[j]; v[j] := t end end;
procedure Use(const s: string; const m: Matrix; x: Integer); begin WriteLn(s, ' ', m[2, 2]:0:1, ' ', x) end;
procedure Raw(var x; n: Integer); var b: array[0..7] of Byte absolute x; i: Integer; begin for i := 0 to n - 1 do Write(b[i], ' '); WriteLn end;
function Even(n: Integer): Boolean; forward;
function Odd_(n: Integer): Boolean; begin if n = 0 then Odd_ := False else Odd_ := Even(n - 1) end;
function Even; begin if n = 0 then Even := True else Even := Odd_(n - 1) end;
procedure Shadow; var i: Integer; const Calls: Integer = 0; begin i := 99; Inc(Calls); Write(Calls, ' ') end;
begin
  WriteLn(Included, Ord(Tab), ' ', 'b' in E1, ' ', Pairs[2].S, ' ', PP = nil);
  i := 0;
10: Inc(i); if i < 3 then goto 10; WriteLn(i); goto Done; WriteLn('never');
Done: for i := 1 to 10 do begin if i = 3 then Continue; if i = 6 then Break; Write(i, ' ') end; WriteLn;
  i := 0; while True do begin Inc(i); if Odd(i) then Continue; if i > 6 then Break; Write(i, ' ') end; repeat Dec(i); if i = 4 then Break until False; WriteLn(i);
  for i := 1 to 3 do for j := 1 to 3 do if i = j then m[i][j] := 2.5 else m[i, j] := 0; Use('matrix', m, 7);
  names[Mon] := 'Mon'; names[Tue] := 'Tuesday'; names[Wed] := 'Wed'; for d := Mon to Wed do Write(names[d], ' '); WriteLn(Ord(High(Day)));
  pk.A := 1; pk.B := -2; pk.C := 123456789; pk.D := 1.25; WriteLn(SizeOf(pk), ' ', pk.A, ' ', pk.B, ' ', pk.C, ' ', pk.D:0:2); Inc(pk.B, 5); WriteLn(pk.B); New(nest.In1.P); nest.In1.P^ := pk; WriteLn(nest.In1.P^.C); nest.In1.Q[2] := 'inner'; WriteLn(nest.In1.Q[2][3]);
  for i := 0 to 2000 do big[i] := LongInt(i) * i; WriteLn(big[2000], ' ', big[1999] - big[1998]); a['c'] := 7; ch := 'c'; WriteLn(a[ch]);
  rr[1] := 3; rr[2] := 1; rr[3] := 4; rr[4] := 2; Sort(rr, 4, Less); for i := 1 to 4 do Write(rr[i], ' '); Sort(rr, 4, More_); for i := 1 to 4 do Write(rr[i], ' '); WriteLn;
  w := $1234; Raw(w, 2); WriteLn(Even(10), ' ', Even(7)); for n := 1 to 3 do Shadow; WriteLn;
  Push(5); Push(6); Push(7); WriteLn(Pop, ' ', Stack2.Pop, ' ', Depth, ' ', Help(3), ' ', Version);
  ClrScr; GotoXY(10, 5); Write('Here'); WriteLn(WhereX, ' ', WhereY); Window(5, 5, 20, 10); GotoXY(2, 2); WriteLn(WhereX, ' ', WhereY, ' ', Lo(WindMin), ' ', Hi(WindMax)); TextColor(Yellow); TextBackground(Blue); WriteLn(TextAttr);
  if KeyPressed then begin ch := ReadKey; WriteLn(ch, Ord(ReadKey)); end; Str(-32768, st); WriteLn(st, ' ', -32768, ' ', $FFFF, ' ', -2147483647 - 1);
  s := 'abcdefg'; st := ''; for i := Length(s) downto 1 do st := st + s[i]; WriteLn(st); WriteLn(Ord(st > 'a'), Ord('' < 'a'), Ord('b' > 'abc')); if st = '' then else WriteLn('not empty');
  x := 0; for i := 1 to 100 do x := x + 1 / i; WriteLn(x:0:6); {$IFDEF POCKET} WriteLn('Pocket'); {$ELSE} nonsense here {$ENDIF} {$IFNDEF POCKET} more nonsense {$ENDIF}
  {$R+} i := 5; n := 10; WriteLn(rr[i - 4]);
99: rr[i] := n
end.
