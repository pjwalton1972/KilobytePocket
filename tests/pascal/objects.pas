program Objects;
type
  PShape = ^TShape;
  TShape = object
    X, Y: Integer;
    constructor Init(AX, AY: Integer);
    destructor Done; virtual;
    function Area: Real; virtual;
    procedure Draw; virtual;
    procedure Move(DX, DY: Integer);
  end;
  PCircle = ^TCircle;
  TCircle = object(TShape)
    R: Integer;
    constructor Init(AX, AY, AR: Integer);
    function Area: Real; virtual;
    procedure Draw; virtual;
  end;
  TBox = object(TShape)
    W, H: Integer;
    constructor Init(AX, AY, AW, AH: Integer);
    function Area: Real; virtual;
    destructor Done; virtual;
  private
    Secret: Integer;
  end;
  PBox = ^TBox;
  TCounter = object N: Integer; procedure Clear; procedure Up(By: Integer); function Get: Integer; end;
  TFussy = object constructor Init(Ok: Boolean); procedure Hi; virtual; end;
  PFussy = ^TFussy;
constructor TShape.Init(AX, AY: Integer); begin X := AX; Y := AY end;
destructor TShape.Done; begin WriteLn('shape done') end;
function TShape.Area: Real; begin Area := 0 end;
procedure TShape.Draw; begin WriteLn('shape at ', X, ',', Y, ' area ', Area:0:2) end;
procedure TShape.Move; begin Inc(X, DX); Inc(Self.Y, DY); Draw end;
constructor TCircle.Init(AX, AY, AR: Integer); begin TShape.Init(AX, AY); R := AR end;
function TCircle.Area: Real; begin Area := Pi * R * R end;
procedure TCircle.Draw; begin Write('circle: '); inherited Draw end;
constructor TBox.Init; begin inherited Init(AX, AY); W := AW; H := AH; Secret := W + H end;
function TBox.Area: Real; var i: Integer; begin i := W; Area := i * H end;
destructor TBox.Done; begin Write('box, '); TShape.Done end;
procedure TCounter.Clear; begin N := 0 end;
procedure TCounter.Up(By: Integer); procedure Really; begin N := N + By end; begin Really end;
function TCounter.Get: Integer; begin Get := N end;
constructor TFussy.Init(Ok: Boolean); begin if not Ok then Fail; WriteLn('made') end;
procedure TFussy.Hi; begin WriteLn('hi') end;
var s: TShape; c: TCircle; shapes: array[1..3] of PShape; i: Integer; b: PBox; n: TCounter; f: PFussy; before: LongInt;
begin
  before := MemAvail; s.Init(1, 2); s.Draw; c.Init(3, 4, 5); c.Move(1, 1);
  shapes[1] := New(PShape, Init(0, 0)); shapes[2] := New(PCircle, Init(1, 1, 1)); New(b, Init(2, 2, 3, 4)); shapes[3] := b;
  for i := 1 to 3 do shapes[i]^.Move(i, i); WriteLn(SizeOf(shapes[3]^), ' ', SizeOf(TBox), ' ', TypeOf(b^) = TypeOf(TBox), ' ', TypeOf(b^) = TypeOf(TShape));
  for i := 1 to 3 do Dispose(shapes[i], Done); WriteLn(MemAvail = before);
  n.Clear; n.Up(3); n.Up(n.Get); WriteLn(n.Get); with n do begin Up(1); WriteLn(Get, ' ', N) end;
  New(f, Init(True)); f^.Hi; Dispose(f); New(f, Init(False)); WriteLn(f = nil); if s.Init(1, 1) then WriteLn('fine'); s := c; s.Draw
end.
