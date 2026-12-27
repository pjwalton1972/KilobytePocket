unit Helper;
interface
const Version = 'v2';
function Help(n: Integer): Integer;
implementation
var Secret: Integer;
function Help(n: Integer): Integer; begin Help := n + Secret end;
begin WriteLn('helper is ready'); Secret := 1 end.
