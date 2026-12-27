program Pictures;
uses Crt, Graph;
var d, m, i, x, y: Integer; r: Real; p: array[1..5] of PointType; im: Pointer; s: string; a: ArcCoordsType;
begin
  d := Detect; InitGraph(d, m, ''); if GraphResult <> grOk then Halt(1);
  SetFillStyle(LineFill, LightGray); Bar(0, 0, 99, 59); Rectangle(0, 0, 99, 59);
  for i := 0 to 11 do begin SetFillStyle(i, White); Bar(110 + (i mod 6) * 40, (i div 6) * 30, 145 + (i mod 6) * 40, (i div 6) * 30 + 26); Rectangle(110 + (i mod 6) * 40, (i div 6) * 30, 145 + (i mod 6) * 40, (i div 6) * 30 + 26) end;
  for i := 0 to 15 do begin SetFillStyle(SolidFill, i); Bar(360 + i * 17, 0, 375 + i * 17, 26) end;
  SetColor(White); Circle(50, 110, 40); Ellipse(50, 110, 0, 360, 40, 15); SetFillStyle(SolidFill, Green);
  PieSlice(150, 110, 30, 120, 40); SetFillStyle(XHatchFill, White); PieSlice(150, 110, 120, 390, 40); Arc(230, 110, 45, 315, 30); GetArcCoords(a); Line(a.XStart, a.YStart, a.XEnd, a.YEnd);
  Sector(300, 110, 0, 200, 30, 20); SetFillStyle(SolidFill, LightGray); FillEllipse(380, 110, 35, 20); SetFillStyle(SlashFill, White); FloodFill(230, 110, White);
  p[1].X := 430; p[1].Y := 80; p[2].X := 500; p[2].Y := 90; p[3].X := 450; p[3].Y := 140; p[4].X := 490; p[4].Y := 60; p[5].X := 440; p[5].Y := 130; FillPoly(5, p);
  for i := 0 to 3 do begin SetLineStyle(i, 0, 1); Line(510, 70 + i * 8, 630, 70 + i * 8); SetLineStyle(i, 0, 3); Line(510, 110 + i * 8, 630, 115 + i * 8) end; SetLineStyle(0, 0, 1);
  SetTextStyle(DefaultFont, HorizDir, 1); OutTextXY(0, 165, 'Pocket Graph'); SetTextStyle(TriplexFont, HorizDir, 4); OutTextXY(0, 180, 'Big'); SetTextStyle(DefaultFont, VertDir, 1); OutTextXY(120, 165, 'Upright'); SetTextStyle(0, 0, 2); SetTextJustify(CenterText, CenterText); OutTextXY(250, 200, 'Centred'); Circle(250, 200, 2);
  SetViewPort(330, 150, 639, 239, ClipOn); Rectangle(0, 0, 309, 89); MoveTo(0, 45); for x := 0 to 309 do LineTo(x, 45 - Round(60 * Sin(x / 25) * Exp(-x / 200)));
  SetViewPort(0, 0, 639, 239, ClipOn); GetMem(im, ImageSize(0, 60, 99, 159)); GetImage(20, 80, 80, 140, im^); PutImage(560, 170, im^, NormalPut); PutImage(500, 170, im^, NotPut);
  SetWriteMode(XorPut); Line(330, 150, 639, 239); Line(330, 239, 639, 150);
  WriteLn(GetMaxX, ' ', GetMaxY, ' ', GetX, ' ', GetPixel(560, 170), ' ', GetPixel(0, 0), ' ', TextWidth('abc'), ' ', ImageSize(0, 0, 9, 9), ' ', a.XStart, ' ', GraphErrorMsg(-1))
end.
