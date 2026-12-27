program Reals;
var x, y: Real; s: Single; i: Integer; l: LongInt; r: record a: Byte; d: Double end; m: array[1..3] of Real;
function Power(x: Real; n: Integer): Real; begin if n = 0 then Power := 1 else Power := x * Power(x, n - 1) end;
function Mean(a, b: Real; k: Integer): Real; begin Mean := (a + b) / k end;
procedure Half(var x: Real); begin x := x / 2 end;
procedure One(s: Single; var t: Single); begin t := s + 0.25 end;
begin
  x := 1.5; y := 2; WriteLn(x + y:0:2, ' ', x - y:0:2, ' ', x * y:0:2, ' ', x / y:0:4, ' ', -x:0:1);
  WriteLn(x); WriteLn(-1 / 3); WriteLn(1e30); WriteLn(0.0); WriteLn(x:12); WriteLn(Pi:10:5, Pi:0:0, 1 / 3:20:10);
  WriteLn(7 / 2:0:2, ' ', 10 / 4 = 2.5, ' ', x < y, ' ', x >= 1.5, ' ', 2 > x, ' ', x <> 2);
  WriteLn(Sqrt(2):0:6, ' ', Sin(1):0:6, ' ', Cos(1):0:6, ' ', ArcTan(1) * 4:0:6, ' ', Exp(1):0:6, ' ', Ln(10):0:6);
  WriteLn(Trunc(2.7), ' ', Round(2.7), ' ', Round(-2.5), ' ', Trunc(-2.7), ' ', Int(2.7):0:1, ' ', Frac(2.75):0:2, ' ', Abs(-2.5):0:1, ' ', Sqr(1.5):0:2);
  WriteLn(Power(2, 20):0:0, ' ', Mean(3, 4, 2):0:2, ' ', Mean(1 + 2 * 3, x * (y + Power(2, 3)), 4):0:4);
  s := 0.1; WriteLn(s:0:8, ' ', SizeOf(s), ' ', SizeOf(x)); One(s, s); WriteLn(s:0:4);
  Half(x); r.d := x; r.a := 3; WriteLn(r.d:0:3, ' ', r.a); for i := 1 to 3 do m[i] := i / 4; WriteLn(m[1] + m[2] * m[3]:0:4);
  i := 3; l := 100000; x := i * l; WriteLn(x:0:0, ' ', i / l:0:7, ' ', i + 0.5 - l:0:2); x := i; y := l; WriteLn(x + i * y - (x - y) * (y - x):0:0);
  Val('3.25e2', x, i); WriteLn(x:0:2, i); Val('abc', x, i); WriteLn(i); Val('-.5', x, i); WriteLn(x:0:2, i); Val('1.2.3', x, i); WriteLn(i);
  if (x > 0) = (y > 0) then WriteLn('same') else WriteLn('differ'); WriteLn(MaxLongInt + 1.0:0:0, ' ', 123456789.125:0:3, ' ', 0.5:5:0, 1e-5:0:8)
end.
