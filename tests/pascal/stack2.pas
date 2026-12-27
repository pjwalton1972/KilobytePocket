unit Stack2;
interface
uses Helper;
procedure Push(n: Integer);
function Pop: Integer;
function Depth: Integer;
implementation
type PItem = ^Item; Item = record N: Integer; Next: PItem end;
var Top: PItem; Count: Integer;
procedure Push(n: Integer); var p: PItem; begin New(p); p^.N := n; p^.Next := Top; Top := p; Inc(Count) end;
function Pop: Integer; var p: PItem; begin Pop := Help(Top^.N) - 1; p := Top; Top := p^.Next; Dispose(p); Dec(Count) end;
function Depth; begin Depth := Count end;
begin
  Top := nil; Count := 0; WriteLn('stack is ready')
end.
