program Pointers;
type PNode = ^Node; Node = record Value: Integer; Next: PNode end; PTree = ^Tree; Tree = record Key: string[8]; Left, Right: PTree end; PInt = ^Integer; Buf = array[0..99] of Byte; PBuf = ^Buf; TFunc = function(x: Integer): Integer; TProc = procedure;
var list, p, q: PNode; root: PTree; i, n: Integer; a, b, c: PInt; before: LongInt; heap: Pointer; buf1: PBuf; f: TFunc; fs: array[1..2] of TFunc; pr: TProc; v: Integer; vb: array[0..1] of Byte absolute v;
const Table: array[1..3] of TFunc = (nil, nil, nil); Names: array[0..2] of string[5] = ('one', 'two', 'three'); Origin: record X, Y: Integer; S: string[3] end = (X: 5; Y: -6; S: 'abc'); Primes: set of Byte = [2, 3, 5, 7, 11]; Count: Integer = 7; R: Real = 2.5; M: array[1..2, 1..3] of Byte = ((1, 2, 3), (4, 5, 6)); Ch: array[1..4] of Char = 'wxyz';
procedure Add(var t: PTree; k: string); begin if t = nil then begin New(t); t^.Key := k; t^.Left := nil; t^.Right := nil end else if k < t^.Key then Add(t^.Left, k) else Add(t^.Right, k) end;
procedure Show(t: PTree); begin if t <> nil then with t^ do begin Show(Left); Write(Key, ' '); Show(Right) end end;
procedure Free(t: PTree); begin if t <> nil then begin Free(t^.Left); Free(t^.Right); Dispose(t) end end;
function Double_(x: Integer): Integer; far; begin Double_ := x * 2 end;
function Square(x: Integer): Integer; begin Square := x * x end;
function Apply(g: TFunc; x: Integer): Integer; begin Apply := g(x) + 1 end;
procedure Hello; begin WriteLn('hello from a variable') end;
begin
  before := MemAvail; list := nil;
  for i := 1 to 5 do begin New(p); p^.Value := i * i; p^.Next := list; list := p end;
  p := list; while p <> nil do begin Write(p^.Value, ' '); p := p^.Next end; WriteLn;
  n := 0; while list <> nil do begin q := list; list := list^.Next; Dispose(q); Inc(n) end; WriteLn(n, ' ', MemAvail = before);
  root := nil; Add(root, 'pear'); Add(root, 'apple'); Add(root, 'fig'); Add(root, 'zebra'); Add(root, 'quince'); Show(root); WriteLn; Free(root); WriteLn(MemAvail = before);
  Mark(heap); New(a); New(b); New(c); a^ := 1; b^ := 2; c^ := 3; Dispose(b); New(b); b^ := 22; WriteLn(a^ + b^ + c^, ' ', MemAvail < before); Dispose(b); Release(heap); WriteLn(MemAvail = before, ' ', MaxAvail = before);
  GetMem(buf1, 50); for i := 0 to 49 do buf1^[i] := i; WriteLn(buf1^[49], ' ', buf1^[7]); FreeMem(buf1, 50);
  f := Double_; WriteLn(f(21)); fs[1] := Double_; fs[2] := Square; for i := 1 to 2 do Write(fs[i](9), ' ', Apply(fs[i], 3), ' '); WriteLn; pr := Hello; pr; WriteLn(Apply(Square, 5));
  WriteLn(Names[2], ' ', Origin.X, ' ', Origin.Y, ' ', Origin.S, ' ', 7 in Primes, ' ', 8 in Primes, ' ', Count, ' ', R:0:1, ' ', M[2, 1], ' ', Ch); Inc(Count); WriteLn(Count);
  a := @v; a^ := $1234; WriteLn(v, ' ', vb[0], ' ', vb[1], ' ', a = Addr(v), ' ', Assigned(a)); p := New(PNode); p^.Value := 9; q := p; WriteLn(q^.Value, ' ', p = q)
end.
