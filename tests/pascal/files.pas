program Files;
uses Dos;
type Rec = record Id: Integer; Name: string[15]; Pay: Real end;
var t: Text; f: file of Rec; r: Rec; raw: file; i, n, code: Integer; s: string; c: Char; x: Real; buf: array[1..64] of Byte; got: Word; sr: SearchRec; y, m, d, w: Word; dt: DateTime; l: LongInt; dir: DirStr; nm: NameStr; ext: ExtStr;
begin
  Assign(t, 'A.TXT'); Rewrite(t); WriteLn(t, 'First line'); WriteLn(t, 12, ' ', -7, ' ', 2.5:0:2); Write(t, 'last'); Close(t);
  Reset(t); ReadLn(t, s); WriteLn(s); Read(t, i, n); ReadLn(t, x); WriteLn(i, ' ', n, ' ', x:0:2); while not Eoln(t) do begin Read(t, c); Write(c, '.') end; WriteLn(Eof(t)); Close(t);
  Append(t); WriteLn(t, ' and more'); Close(t); Reset(t); n := 0; while not Eof(t) do begin ReadLn(t, s); Inc(n) end; Close(t); WriteLn(n, ' ', s);
  Assign(f, 'B.DAT'); Rewrite(f); for i := 1 to 5 do begin r.Id := i; Str(i * 11, r.Name); r.Pay := i / 2; Write(f, r) end; WriteLn(FileSize(f)); Seek(f, 2); Read(f, r); WriteLn(r.Id, ' ', r.Name, ' ', r.Pay:0:1, ' ', FilePos(f)); r.Name := 'changed'; Seek(f, 0); Write(f, r); Close(f);
  Reset(f); while not Eof(f) do begin Read(f, r); Write(r.Name, ' ') end; WriteLn; Close(f);
  Assign(raw, 'B.DAT'); Reset(raw, 1); BlockRead(raw, buf, SizeOf(buf), got); WriteLn(got, ' ', FileSize(raw), ' ', buf[1]); Close(raw); Rename(raw, 'C.DAT');
{$I-} Reset(f); WriteLn(IOResult, ' ', IOResult); Assign(t, 'NOPE'); Reset(t); code := IOResult; WriteLn(code); Read(t, i); WriteLn(IOResult); {$I+}
  FindFirst('*.*', AnyFile, sr); while DosError = 0 do begin Write(sr.Name, ' ', sr.Size, '; '); FindNext(sr) end; WriteLn; Erase(raw); FindFirst('C.*', AnyFile, sr); WriteLn(DosError);
  GetDate(y, m, d, w); WriteLn(y, '-', m, '-', d, ' ', w); UnpackTime(sr.Time, dt); WriteLn(dt.Year, ' ', dt.Month, ' ', dt.Day, ' ', dt.Hour); PackTime(dt, l); WriteLn(l = sr.Time);
  FSplit('C:\PAS\TEST.PAS', dir, nm, ext); WriteLn(dir, ' ', nm, ' ', ext); WriteLn(FExpand('x.y'), ' ', ParamCount, ' ', ParamStr(2)); Write('Name? '); ReadLn(s); WriteLn('Hello ', s); Read(i, n); WriteLn(i * n); ReadLn; ReadLn(i)
end.
