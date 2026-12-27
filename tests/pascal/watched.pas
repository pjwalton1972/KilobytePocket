{watch}
program Watched;
type Colour = (Red, Green, Blue); P = ^R; R = record N: Integer; S: string[5]; Next: P end; T = object A: Integer; procedure Go(B: Integer); end;
var I: Integer; W: string; C: Colour; Arr: array[1..3] of Real; Q: P; O: T; Cs: set of Colour; Ch: Char; L: LongInt; Letters: array[1..4] of Char;
function Add(X, Y: Integer; var Z: Integer; S: string): Integer;
var Local: Boolean;
begin
  Local := X > Y;
  Z := X + Y;
  Add := Z * 2
end;
procedure T.Go(B: Integer);
begin
  A := A + B
end;
begin
  I := 3;
  W := 'Hello';
  C := Blue; Cs := [Red..Green];
  Arr[2] := 1.5; Letters := 'abcd';
  New(Q);
  Q^.N := 7; Q^.S := 'seven'; Q^.Next := nil;
  L := Add(I, 4, I, W);
  O.A := 1;
  O.Go(5);
  Ch := 'x';
  repeat Dec(I) until I < 6
end.
