// Made by makebasic.py
static const struct { uint32_t n; const char* name; } CALLS[] = {
    {0x0, "OS_WriteC"},
    {0x1, "OS_WriteS"},
    {0x2, "OS_Write0"},
    {0x3, "OS_NewLine"},
    {0x4, "OS_ReadC"},
    {0x5, "OS_CLI"},
    {0x6, "OS_Byte"},
    {0x7, "OS_Word"},
    {0x8, "OS_File"},
    {0x9, "OS_Args"},
    {0xa, "OS_BGet"},
    {0xb, "OS_BPut"},
    {0xc, "OS_GBPB"},
    {0xd, "OS_Find"},
    {0xe, "OS_ReadLine"},
    {0xf, "OS_Control"},
    {0x10, "OS_GetEnv"},
    {0x11, "OS_Exit"},
    {0x12, "OS_SetEnv"},
    {0x13, "OS_IntOn"},
    {0x14, "OS_IntOff"},
    {0x15, "OS_CallBack"},
    {0x16, "OS_EnterOS"},
    {0x17, "OS_BreakPt"},
    {0x18, "OS_BreakCtrl"},
    {0x19, "OS_UnusedSWI"},
    {0x1a, "OS_UpdateMEMC"},
    {0x1b, "OS_SetCallBack"},
    {0x1c, "OS_Mouse"},
    {0x1d, "OS_Heap"},
    {0x1e, "OS_Module"},
    {0x1f, "OS_Claim"},
    {0x20, "OS_Release"},
    {0x21, "OS_ReadUnsigned"},
    {0x22, "OS_GenerateEvent"},
    {0x23, "OS_ReadVarVal"},
    {0x24, "OS_SetVarVal"},
    {0x25, "OS_GSInit"},
    {0x26, "OS_GSRead"},
    {0x27, "OS_GSTrans"},
    {0x28, "OS_BinaryToDecimal"},
    {0x29, "OS_FSControl"},
    {0x2a, "OS_ChangeDynamicArea"},
    {0x2b, "OS_GenerateError"},
    {0x2c, "OS_ReadEscapeState"},
    {0x2d, "OS_EvaluateExpression"},
    {0x2e, "OS_SpriteOp"},
    {0x2f, "OS_ReadPalette"},
    {0x30, "OS_ServiceCall"},
    {0x31, "OS_ReadVduVariables"},
    {0x32, "OS_ReadPoint"},
    {0x33, "OS_UpCall"},
    {0x34, "OS_CallAVector"},
    {0x35, "OS_ReadModeVariable"},
    {0x36, "OS_RemoveCursors"},
    {0x37, "OS_RestoreCursors"},
    {0x38, "OS_SWINumberToString"},
    {0x39, "OS_SWINumberFromString"},
    {0x3a, "OS_ValidateAddress"},
    {0x3b, "OS_CallAfter"},
    {0x3c, "OS_CallEvery"},
    {0x3d, "OS_RemoveTickerEvent"},
    {0x3e, "OS_InstallKeyHandler"},
    {0x3f, "OS_CheckModeValid"},
    {0x40, "OS_ChangeEnvironment"},
    {0x41, "OS_ClaimScreenMemory"},
    {0x42, "OS_ReadMonotonicTime"},
    {0x43, "OS_SubstituteArgs"},
    {0x44, "OS_PrettyPrint"},
    {0x45, "OS_Plot"},
    {0x46, "OS_WriteN"},
    {0x47, "OS_AddToVector"},
    {0x48, "OS_WriteEnv"},
    {0x49, "OS_ReadArgs"},
    {0x4a, "OS_ReadRAMFsLimits"},
    {0x4b, "OS_ClaimDeviceVector"},
    {0x4c, "OS_ReleaseDeviceVector"},
    {0x4d, "OS_DelinkApplication"},
    {0x4e, "OS_RelinkApplication"},
    {0x4f, "OS_HeapSort"},
    {0x50, "OS_ExitAndDie"},
    {0x6e, "OS_SynchroniseCodeAreas"},
    {0x65, "OS_ScreenMode"},
    {0x51, "OS_ReadMemMapInfo"},
    {0x61, "OS_SetColour"},
    {0x6f, "OS_CallASWI"},
    {0x71, "OS_CallASWIR12"},
    {0xd0, "OS_ConvertHex1"},
    {0xd1, "OS_ConvertHex2"},
    {0xd2, "OS_ConvertHex4"},
    {0xd3, "OS_ConvertHex6"},
    {0xd4, "OS_ConvertHex8"},
    {0xd5, "OS_ConvertCardinal1"},
    {0xd6, "OS_ConvertCardinal2"},
    {0xd7, "OS_ConvertCardinal3"},
    {0xd8, "OS_ConvertCardinal4"},
    {0xd9, "OS_ConvertInteger1"},
    {0xda, "OS_ConvertInteger2"},
    {0xdb, "OS_ConvertInteger3"},
    {0xdc, "OS_ConvertInteger4"},
    {0x100, "OS_WriteI"},
    {0x40140, "Sound_Configure"},
    {0x40141, "Sound_Enable"},
    {0x40142, "Sound_Stereo"},
    {0x40180, "Sound_Volume"},
    {0x4018a, "Sound_AttachNamedVoice"},
    {0x40189, "Sound_Control"},
    {0x40188, "Sound_ControlPacked"},
    {0x401c0, "Sound_QInit"},
    {0x401c1, "Sound_QSchedule"},
    {0x401c5, "Sound_QTempo"},
    {0x401c6, "Sound_QBeat"},
    {0x40183, "Sound_InstallVoice"},
    {0x400ec, "Wimp_SlotSize"},
    {0x41506, "MessageTrans_ErrorLookup"},
    {0x41501, "MessageTrans_OpenFile"},
    {0x41502, "MessageTrans_Lookup"},
    {0x41504, "MessageTrans_CloseFile"},
    {0x40743, "ColourTrans_SetGCOL"},
    {0x40761, "ColourTrans_SetTextColour"},
    {0x4306b, "Territory_ReadCalendarInformation"},
};
static const char HELP_WORDS[] =
    "HAND:Bitwise logical AND between two integers. Priority 6.\n"
    "HABS:This function gives the magnitude (absolute value) of a number (<factor>).\n"
    "HACS:This function gives the arc cosine of a number (<factor>).\n"
    "HADVAL:This function gives the value of the specified analogue port or buffer.\n"
    "HASC:This function gives the ASCII code of the first character of a string.\n"
    "HASN:This function gives the arc sine of a number (<factor>).\n"
    "HATN:This function gives the arc tangent of a number (<factor>).\n"
    "HAUTO:This command generates line numbers for typing in a program.\033\001AUTO [<base number>[,<step size>]]\n"
    "HAPPEND:This command appends a file to the program and renumbers the new lines.\n"
    "HBGET:This function gives the next byte from the specified file: BGET#<channel>.\n"
    "HBPUT:BPUT#<channel>,<number>: put byte to open file.\033\001BPUT#<channel>,<string>[;]: put string to open file, with[out] newline.\n"
    "HBEATS:BEATS <expression>: set the number of microbeats in a bar.\033\001As a function BEATS gives the current number of microbeats.\n"
    "HBEAT:This function gives the current microbeat number.\n"
    "HCOLOUR:COLOUR a [TINT t]: set text foreground colour [and tint] (background 128+a).\033\001COLOUR [OF f] [ON b]: set foreground to colour number f and/or background to b.\033\001COLOUR a,p: set palette entry for logical colour a to physical colour p.\033\001COLOUR [[OF] r,g,b] [ON r,g,b]: set foreground and/or background to r, g, b.\033\001COLOUR a,r,g,b[,s]: set palette entry for a to r, g, b physical colour.\n"
    "HCONST:Introduces a line number reference in internal form.\n"
    "HCALL:CALL<expression>[,<variable>]^: Call machine code.\n"
    "HCASE:CASE <expression> OF: start of CASE..WHEN..OTHERWISE..ENDCASE structure.\n"
    "HCHAIN:Load and run a new Basic program.\n"
    "HCHR$:This function gives the one character string of the supplied ASCII code.\n"
    "HCLEAR:Forget all variables.\n"
    "HCLOSE:CLOSE#<channel>: close specified file.\n"
    "HCLG:Clear graphics screen.\n"
    "HCLS:Clear text screen.\n"
    "HCOS:This function gives the cosine of a number (<factor>).\n"
    "HCOUNT:This function gives the number of characters PRINTed since the last newline.\n"
    "HCIRCLE:CIRCLE [FILL] x,y,r: draw circle outline [solid].\n"
    "HCRUNCH:This command removes specified spaces from the current program.\033\001CRUNCH <expression>. The bits in the number mean:\033\0010: spaces before statements\033\0011: spaces in statements\033\0012: REM statements (except first)\033\0013: empty statements\033\0014: empty lines\n"
    "HDATA:Introduces line of DATA to be READ. The list of items is separated by commas.\033\001LOCAL DATA, RESTORE DATA: save and restore current DATA pointer.\n"
    "HDEG:This function gives the value in degrees of a number in radians.\n"
    "HDEF:Define function or procedure: DEF FN|PROC<name>[(<parameter list>)].\033\001End function with =<expression>; end procedure with ENDPROC.\n"
    "HDELETE:This command deletes all lines between the specified numbers.\033\001DELETE <start line number>,<end line number>\n"
    "HDIV:Integer division, rounded towards zero, between two integers. Priority 3.\n"
    "HDIM:DIM fred(100,100): create and initialise an array.\033\001DIM fred% [LOCAL] 100: allocate [temporary] space for a byte array etc.\033\001DIM(fred()): function gives the number of dimensions.\033\001DIM(fred(),n): function gives the size of the n'th dimension.\n"
    "HDRAW:DRAW [BY] x,y: graphics draw to [relative by] x,y.\n"
    "HENDPROC:End of procedure definition.\n"
    "HEDIT:This command calls the ARM BASIC Editor.\n"
    "HENDWHILE:End of WHILE structure. See WHILE.\n"
    "HENDCASE:End of CASE structure at start of line. See CASE.\n"
    "HENDIF:End of block IF structure at start of line. See IF.\n"
    "HEND:END: statement marking end of program execution.\033\001END=<expression>: alter amount of memory allocated to BASIC.\033\001As a function END gives the end address of memory used.\n"
    "HENVELOPE:ENVELOPE takes 14 numeric parameters separated by commas.\n"
    "HELSE:Part of the IF..THEN..ELSE structure. If found at the start of line, it is part of the block IF..THEN..ELSE..ENDIF structure.\033\001ELSE can also appear in ON .. GOTO|GOSUB|PROC to set the default option.\n"
    "HEVAL:This function evaluates a string: EVAL(\0422*X+1\042).\n"
    "HERL:This function gives the line number of the last error.\n"
    "HERROR:Part of ON ERROR; LOCAL ERROR and RESTORE ERROR statements.\033\001Cause an error: ERROR [EXT] <number>,<string>.\n"
    "HEOF:This function gives TRUE if at end of open file; else FALSE: EOF#<channel>.\n"
    "HEOR:Bitwise logical Exclusive-OR between two integers. Priority 7.\n"
    "HERR:This function gives the error number of the last error.\n"
    "HEXP:This function gives the exponential of a number (<factor>).\n"
    "HEXT:This function gives the length (extent) of an open file: EXT#<channel>.\033\001EXT#<channel>=<expression> sets the length of an open file.\n"
    "HELLIPSE:ELLIPSE [FILL] x,y,maj,min[,angle]: draw ellipse outline [solid].\n"
    "HFOR:FOR <variable> = <start value> TO <limit value> [STEP <step size>].\n"
    "HFALSE:This function gives the logical value 'false' i.e. 0.\n"
    "HFILL:FILL [BY] x,y: flood fill from [relative to] point x,y.\n"
    "HFN:Call a function with FNfred(x,y): define one with DEF FNfred(a,b).\n"
    "HGOTO:GOTO <line number>: go to line number.\n"
    "HGET$:This function gives the next input character as a one character string.\033\001GET$#<channel> gives next string from the file.\n"
    "HGET:This function gives the ASCII value of the next character in the input stream.\n"
    "HGOSUB:GOSUB <line number>: call subroutine at line number.\n"
    "HGCOL:GCOL a [TINT t]: set graphics foreground colour [and tint] (background 128+a).\033\001GCOL <action>,a [TINT t]: set graphics fore|background colour and action.\033\001GCOL [OF [<action>],f] [ON [<action>],b]:\033\001Set graphics foreground and/or background colour number [and action].\033\001GCOL [[OF] [<action>,]r,g,b] [ON [<action>,]r,g,b]:\033\001Set graphics foreground and/or background colour to r, g, b [and action].\n"
    "HHIMEM:This pseudo-variable reads or sets the address of the end of BASIC's memory.\n"
    "HHELP:This command gives help on usage of the interpreter.\n"
    "HHELPNO:HELP has no information on this keyword\n"
    "HINPUT:INPUT [LINE]['|TAB|SPC][\042display string\042][,|;]<variable>: input from user.\033\001INPUT#<channel>,<list of variables>: input data from open file.\n"
    "HIF:Single line if: IF <expression> [THEN] <statements> [ELSE <statements>].\033\001Block if: IF <expression> THEN<newline>\033\001\037\037\037\037\037\037\037\037\037\037\037\037<lines>\033\001optional: ELSE <lines>\033\001must:\037\037\037\037\037ENDIF\n"
    "HINKEY$:CHR$(INKEY...): see INKEY.\n"
    "HINKEY:INKEY 0 to 32767: function waits <number> centiseconds to read character.\033\001INKEY -255 to -1: function checks specific key for TRUE|FALSE.\033\001INKEY -256: function gives operating system number.\n"
    "HINT:This function gives the nearest integer less than or equal to the number.\n"
    "HINSTR:INSTR(<string>,<sub string>[,<start position>]) find sub string position.\n"
    "HINSTALL:This command permanently installs a library: see HELP LIBRARY.\n"
    "HLIST:This command lists the program:\033\001LIST [<line number>][,[<line number>]][IF<pattern>]. list section [if pattern]\033\001LISTO <option number>. Bits mean:-\033\0010: space before line\033\0011: indent structure\033\0012: split lines at :\033\0013: don't list line number\033\0014: list tokens in lower case\n"
    "HLINE:Draw a line: LINE x1,y1,x2,y2\033\001Part of INPUT LINE or LINE INPUT statement.\n"
    "HLOAD:This command loads a new program.\n"
    "HLOMEM:This pseudo-variable reads or sets the address of the start of the variables.\n"
    "HLOCAL:LOCAL <list of variables>: make things private to function or procedure.\033\001LOCAL DATA: save DATA pointer on stack.\033\001LOCAL ERROR: save error control status on stack.\n"
    "HLEFT$:LEFT$(<string>,<number>): gives leftmost number of characters from string.\033\001LEFT$(<string>): gives leftmost LEN-1 characters.\033\001LEFT$(<string variable>[,<count>])=<string>: overwrite characters from start.\n"
    "HLEN:This function gives the length of a string.\n"
    "HLET:Optional part of assignment.\n"
    "HLOG:This function gives the common logarithm (base 10) of a number (<factor>).\n"
    "HLN:This function gives the natural logarithm (base e) of a number (<factor>).\n"
    "HLIBRARY:LIBRARY <string>: functions and procedures of the named program can be used.\n"
    "HLVAR:This command lists all variables in use.\n"
    "HMID$:MID$(<string>,<position>): gives all of string starting from position.\033\001MID$(<string>,<position>,<count>): gives some of string from position.\033\001MID$(<string variable>,<position>[,<count>])=<string>: overwrite characters.\n"
    "HMODE:MODE <number>|<string>: set screen mode.\033\001MODE <width>,<height>,<bpp>[,<framerate>]: set screen mode.\033\001MODE <width>,<height>,<modeflags>,<ncolour>,<log2bpp>[,<framerate>]: set screen mode.\033\001As a function MODE gives the current screen mode.\n"
    "HMOD:Remainder after integer division between two integers. Priority 3.\033\001The MOD function gives the square root of the sum of the squares of all the elements in a numeric array.\n"
    "HMOVE:MOVE [BY] x,y: graphics move to [relative by] x,y.\n"
    "HMOUSE:MOUSE x,y,z[,t]: sets x,y to mouse position; z to button state [t to time].\033\001MOUSE COLOUR a,r,g,b: set mouse palette entry for a to r, g, b physical colour.\033\001MOUSE OFF: turn mouse pointer off.\033\001MOUSE ON [a]: sets mouse pointer 1 [or a].\033\001MOUSE RECTANGLE x,y,width,height: constrain mouse movement to inside rectangle.\033\001MOUSE STEP a[,b]: sets mouse step multiplier to a,a [or a,b].\033\001MOUSE TO x,y: positions mouse and pointer at x,y.\n"
    "HNEXT:NEXT [<variable>[,<variable>]^]: closes one or several FOR..NEXT structures.\n"
    "HNEW:This command erases the current program.\n"
    "HNOT:This function gives the number with all bits inverted (0 and 1 exchanged).\n"
    "HOLD:This command recovers the program just after a NEW.\n"
    "HON:ON: cursor on.\033\001ON ERROR [LOCAL|OFF]: define error handler.\033\001ON <expression> GOTO|GOSUB|PROC.... ELSE: call from specified list item.\n"
    "HOFF:OFF: turn cursor off.\033\001Part of TRACE OFF, ON ERROR OFF statements.\n"
    "HOF:Part of the CASE <expression> OF statement.\n"
    "HORIGIN:ORIGIN x,y: sets x,y as the new graphics 0,0 point.\n"
    "HOR:Bitwise logical OR between two integers. Priority 7.\n"
    "HOPENIN:Open for Input: the function opens a file for input.\n"
    "HOPENOUT:Open for Output: the function opens a file for output.\n"
    "HOPENUP:Open for Update: the function opens a file for input and output.\n"
    "HOSCLI:OSCLI <string>: give string to Operating System Command Line Interpreter.\n"
    "HOTHERWISE:Identifies case exceptional section at start of line. See CASE.\n"
    "HOVERLAY:OVERLAY <string array>: set an array of filenames for overlay libraries.\n"
    "HPRINT:PRINT ['|TAB|SPC][\042display string\042][<expression>][;] print items in fields defined by @% - see HELP @%\033\001PRINT#<channel>,<list of expressions>: print data to open file.\n"
    "HPAGE:This pseudo-variable reads or sets the address of the start of the program.\n"
    "HPTR:This function gives the position in a file: PTR#<channel>.\033\001PTR#<channel>=<expression> sets the position in a file.\n"
    "HPI:This function gives the value of 'pi' 3.1415926535.\n"
    "HPLOT:PLOT n,x,y: graphics operation n.\n"
    "HPOINT:POINT [BY] x,y: set pixel at [relative to] x,y.\033\001POINT TO x,y: position pointer at x,y if not linked to mouse.\n"
    "HPOINTPAR:POINT(x,y) gives the logical colour of a graphics point.\n"
    "HPROC:Call a procedure with PROCfred(x,y); define one with DEF PROCfred(a,b).\n"
    "HPOS:This function gives the x-coordinate of the text cursor.\n"
    "HQUIT:QUIT [<expression>]: leave the interpreter (passing optional return code <expression>).\033\001As a function QUIT gives TRUE if BASIC was entered with a -quit option.\n"
    "HRETURN:End of subroutine.\n"
    "HREPEAT:REPEAT: start of REPEAT..UNTIL structure; statement delimiter not required.\n"
    "HREPORT:REPORT: print last error message.\033\001REPORT$ function gives string of last error string.\n"
    "HREAD:READ <list of variables>: read the variables in turn from DATA statements.\n"
    "HREM:Ignores rest of line.\n"
    "HRUN:Clear variables and start execution at beginning of program.\n"
    "HRAD:This function gives the value in radians of a number in degrees.\n"
    "HRESTORE:RESTORE [+][<number>]: restore the data pointer to first or given line, or move forward <number> lines from the start of the next line.\033\001RESTORE DATA: restore DATA pointer from stack.\033\001RESTORE ERROR: restore error control status from stack.\n"
    "HRIGHT$:RIGHT$(<string>,<number>): gives rightmost number of characters from string.\033\001RIGHT$(<string>): gives rightmost character.\033\001RIGHT$(<string variable>[,<count>])=<string>: overwrite characters at end.\n"
    "HRND:RND: function gives a random integer.\033\001RND(n) where n<0: initialise random number generator based on n.\033\001RND(0): last RND(1) value.\033\001RND(1): random real 0..1.\033\001RND(n) where n>1: random value between 1 and INT(n).\n"
    "HRECTANGLE:RECTANGLE [FILL] xlo,ylo,width[,height] [TO xlo,ylo]:\033\001Draw a rectangle outline [solid] or copy [move] the rectangle.\n"
    "HRENUMBER:This command renumbers the lines in the program:\033\001RENUMBER [<base number>[,<step size>]]\n"
    "HSTEP:Part of the FOR..TO..STEP structure.\n"
    "HSAVE:This command saves the current program.\n"
    "HSGN:This function gives the values -1, 0, 1 for negative, zero, positive numbers.\n"
    "HSIN:This function gives the sine of a number (<factor>).\n"
    "HSQR:This function gives the square root of a number (<factor>).\n"
    "HSOUND:SOUND <channel>,<amplitude>,<pitch>,<duration>[,<start beat>]: make a sound.\033\001SOUND ON|OFF: enable|disable sounds.\n"
    "HSPC:In PRINT or INPUT statements, prints out n spaces: PRINT SPC(10).\n"
    "HSTR$:STR$[~]<number>: gives string representation [in hex] of a number (<factor>).\n"
    "HSTRING$:STRING$(<number>,<string>): gives string replicated the number of times.\n"
    "HSTOP:Stop program.\n"
    "HSTEREO:STEREO <channel>,<position>: set the stereo position for a channel.\n"
    "HSUM:This function gives the sum of all elements in an array.\033\001SUMLEN gives the total length of all elements of a string array.\n"
    "HSWAP:SWAP <variable>,<variable>: exchange the contents.\n"
    "HSYS:The SYS statement calls the operating system:\033\001SYS <expression> [,<expression>]^ [TO <variable>[,<variable>]^[;<variable>]]\n"
    "HTAN:This function gives the tangent of a number (<factor>).\n"
    "HTAB:In PRINT or INPUT statements:\033\001TAB to column n: PRINT TAB(10)s$.\033\001TAB to screen position x,y: PRINT TAB(10,20)s$.\n"
    "HTEMPO:TEMPO <expression>: set the sound microbeat tempo.\033\001As a function TEMPO gives the current microbeat tempo.\n"
    "HTEXTLOAD:This command loads a new program, converting from text form if required.\n"
    "HTEXTSAVE:This command saves the current program as text [with a LISTO option].\033\001TEXTSAVE[O <expression>,] <string>\n"
    "HTHEN:Part of the IF..THEN structure. If THEN is followed by a newline it introduces a block structured IF..THEN..ELSE..ENDIF.\n"
    "HTIME:This pseudo-variable reads or sets the computational real time clock. TIME$ reads or sets the display version of the clock.\n"
    "HTINT:TINT a,t: set the tint for COLOUR|GCOL|fore|back a to t in 256 colour modes.\033\001Also available as a suffix to GCOL and COLOUR.\033\001As a function TINT(x,y) gives the tint of a point in 256 colour modes.\n"
    "HTO:TO: part of FOR..TO..\033\001TOP: gives the address of the end of the program.\n"
    "HTRACE:TRACE [STEP] ON|OFF|PROC|FN|ENDPROC|<number>: trace [in single step mode] on or off, or procedure and function calls, or procedure/function exit points, or lines below <number>.\033\001TRACE TO <string>: send all output to stream <string>\033\001TRACE CLOSE: close stream output. Expression: TRACE gives handle of the stream.\n"
    "HTRUE:This function gives the logical value 'true' i.e. -1.\n"
    "HUNTIL:UNTIL <expression>: end of REPEAT..UNTIL structure.\n"
    "HUSR:This function gives the value returned by a machine code routine.\n"
    "HVDU:VDU <number>[;|][,<number>[;|]]: list of values to be sent to vdu.\033\001, only - 8 bits.\033\001; 16 bits.\033\001| 8 bytes of zeroes.\033\001As a function VDU x gives the value of the specified vdu variable.\n"
    "HVAL:This function gives the numeric value of a textual string e.g. VAL\04223\042.\n"
    "HVPOS:This function gives the y-coordinate of the text cursor.\n"
    "HVOICES:VOICES <expression>: set the number of sound voice channels.\n"
    "HVOICE:VOICE <channel>,<string>: assign a named sound algorithm to the voice channel.\n"
    "HWHILE:WHILE <expression>: start of WHILE..ENDWHILE structure.\n"
    "HWHEN:WHEN <expression>[,<expression>]^: identifies case section at start of line.\033\001See CASE.\n"
    "HWAIT:Wait for vertical sync.\n"
    "HWIDTH:WIDTH <expression>: set width of output.\n"
    "HASM:Assembly language is contained in [] and assembled at P%. Labels follow '.'.\033\001Syntax:\033\001SWI|SVC|DBG|HVC|SMC|SMI[<cond>] <expr>\033\001BFC[<cond>] <reg>,#<expr>,#<expr>\033\001BFI|SBFX|UBFX[<cond>] <reg>,<reg>,#<expr>,#<expr>\033\001USAT|SSAT[<cond>] <reg>,#<expr>,<shift>\033\001USAT16|SSAT16[<cond>] <reg>,#<expr>,<reg>\033\001UXTB|UXTB16|UXTH|UXTAB|UXTAB16|UXTAH|SXTB|SXTB16|SXTH[<cond>] <reg>,<shift>\033\001BKPT|HLT|UDF <expr>\033\001ADC|ADD|AND|BIC|EOR|ORR|RSB|RSC|SBC|SUB[<cond>][S] <reg>,<reg>,<shift>\033\001MOV|MVN[<cond>][S] <reg>,<shift>\033\001MOV[T|W][<cond> <reg>,#<expr>\033\001CMN|CMP|TEQ|TST[<cond>][S|P] <reg>,<shift>\033\001CLZ|RBIT|REV|REVSH|REV16[<cond>] <reg>,<reg>\033\001CRC32[C]<B|H|W> <reg>,<reg>,<reg>\033\001QADD[8|16]|QSUB[8|16]|USAD8|USADA8|QDADD|QDSUB[<cond>] <reg>,<reg>,<reg>\033\001UADD|UHADD|UQADD|UQSUB|USUB|SADD|SHADD|SSUB|SHSUB<8|16>[<cond>] <reg>,<reg>,<reg>\033\001QASX|QSAX|UQASX|UQSAX|SHASX|SHSAX|SSAX|SASX|USAX|UASX|SEL[<cond>] <reg>,<reg>,<reg>\033\001MUL[<cond>][S] <reg>,<reg>,<reg>\033\001MLA|MLS|UMULL|UMLAL|SMULL|SMLAL[<cond>][S] <reg>,<reg>,<reg>,<reg>\033\001UMAAL[<cond>] <reg>,<reg>,<reg>,<reg>\033\001SMUL<W|B|T><B|T>[<cond>] <reg>,<reg>,<reg>\033\001SMLA[L]<W|B|T><B|T>[<cond>] <reg>,<reg>,<reg>,<reg>\033\001SM<LA[L]|LS[L]|UA|US>D[X][<cond>] <reg>,<reg>,<reg>,<reg>\033\001SMM<LA|LS|UL>[R][<cond>] <reg>,<reg>,<reg>,<reg>\033\001LDR|STR[<cond>][B|T|BT|SB|SBT|H|HT|SH|SHT|D] <reg>, '[ <reg>[,<shift>] '] [,<shift>][!]\033\001LDA|STL[<cond>][B|H] <reg>, '[ <reg> ']\033\001LDREX|LDAEX|STREX|STLEX[B|H|D][<cond>] <reg>, '[ <reg> ']\033\001LDM|STM[<cond>]DA|DB|EA|ED|FA|FD|IA|IB <reg>[!],{<reg list>}[^]\033\001RFE<DA|DB|EA|ED|FA|FD|IA|IB> <reg>[!]\033\001SRS<DA|DB|EA|ED|FA|FD|IA|IB> SP[!],#<expr>\033\001SWP[<cond>][B] <reg>,<reg>, '[ <reg> ']\033\001PLD[W]|PLI '[ <reg>[,<shift>] ']\033\001PKH<BT|TB>[<cond>] <reg>,<reg>,<shift>\033\001PUSH|POP[<cond>] <reg list>\033\001B[L][<cond>] <label>\033\001BLX <label>\033\001BX|BLX|BXJ[<cond>] <reg>\033\001SDIV|UDIV[<cond>] <reg>,<reg>,<reg>\033\001WFE|WFI|SEV[L]|YIELD|ESB|CSDB[<cond>]\033\001DMB|DSB|ISB [SY|SYST|ST|LD|<ISH|NSH|OSH>[ST|LD]]\033\001TSB[<cond>] CSYNC\033\001SETEND <BE|LE>\033\001SETPAN #<expr>\033\001MRC|MCR[<cond>|2] <copro>,<expr>,<reg>,<cpreg>,<cpreg> [,<expr>]\033\001MCRR|MRRC[<cond>] <copro>,<expr>,<reg>,<reg>,<cpreg>\033\001CDP[<cond>|2] <copro>,<expr>,<cpreg>,<cpreg>,<cpreg> [,<expr>]\033\001LDC|STC[<cond>|2][L] <copro>,<cpreg>, '[ <reg>[,#<expr>] '] [,#<expr>|{expr}][!]\033\001CPS<ID|IE> <iflags[,#<expr>]>\033\001CPS #<expr>\033\001CLREX|ERET|SSBB|PSSBB\033\001MRS[<cond>] <reg>,<psr>\033\001MSR[<cond>] <psr>_[c][x][s][f],<reg>|#<expr>\033\001\n"
    "HASFP:ADF|MUF|SUF|RSF|DVF|RDF|POW\033\001\037\037\037|RPW|RMF|FML|FDV|FRD|POL[<cond>]<prec>[<round>] <fpreg>,<fpreg>,<fpop>\033\001MVF|MNF|ABS|RND|SQT|LOG|LGN|EXP\033\001\037\037\037|SIN|COS|TAN|ASN|ACS|ATN|URD|NRM[<cond>]<prec>[<round>] <fpreg>,<fpop>\033\001FLT[<cond>]<prec>[<round>] <fpreg>,<reg>\033\001FIX[<cond>][<round>] <reg>,<fpreg>\033\001WFS|RFS|WFC|RFC[<cond>] <reg>\033\001CMF|CNF[E][<cond>] <fpreg>,<fpop>\033\001LDF|STF[<cond>]<prec> <fpreg>, '[ <reg>[,#<expr>] '] [,#<expr>][!]\033\001LFM|SFM[<cond>] <fpreg>,<expr>, '[ <reg>[,#<expr>] '] [,#<expr>][!]\033\001LFM|SFM[<cond>]EA|FD <fpreg>,<expr>, '[ <reg> '] [!]\033\001DCF|EQUF<prec> <expr>\033\001\n"
    "HASFN:OPT|=|DCB|EQUB|DCW|EQUW|DCD|EQUD|EQUS <expr>\033\001ADR[<cond>] <reg>,<label>\033\001ALIGN|NOP\033\001where <shift>=<reg>|#<expr>|<reg>,ASL|LSL|LSR|ASR|ROR <reg>|#<expr>|RRX\033\001and <cond>=AL|CC|CS|EQ|GE|GT|HI|HS|LE|LS|LT|LO|MI|NE|NV|PL|VC|VS\033\001and <reg>=R0 to 15 or SP or LR or PC or <expr>\033\001and <copro>=CP0 to 15 or <expr>\033\001and <cpreg>=C0 to 15 or <expr>\033\001and <fpreg>=F0 to 7 or <expr>\033\001and <fpop>=F0 to 7 or #<expr>, where <expr>=0,0.5,1,2,3,4,5 or 10\033\001and <prec>=S|D|E|P\033\001and <round>=P|M|Z\033\001and <psr>=CPSR|SPSR\033\001and <iflags>=A|I|F\033\001\n"
    "H0:Help can do: 'HELP .' or 'HELP A' to print the names of keywords;\033\001'HELP PRINT' for help on any particular keyword and 'HELP [' for assembler.\033\001\033\001\n"
    "H1:Possible keywords:\033\001\n"
    "H@:This pseudo-variable reads or sets the number print format:\033\001PRINT @% gives a number, but LVAR and @%= use strings\033\001\042G<number>.<number>\042 general format field and number of digits\033\001\042E<number>.<number>\042 exponent format field and number of digits\033\001\042F<number>.<number>\042 fixed format field and number of digits after '.'\033\001All parts optional. , or . in the above prints , or . as the decimal point.\033\001Leading + means @% applies to STR$ also.\033\001\n"
    "HBASBAS:BASIC is the ARM BBC BASIC interpreter.\000\n"
    "SBASBAS:Syntax: *BASIC [-help|-chain|-load|-quit] <filename>\000\n"
    "HBASB64:BASIC64 starts the double precision BASIC interpreter.\000\n"
    "SBASB64:Syntax: *BASIC64 [-help|-chain|-load|-quit] <filename>\000\n"
;
