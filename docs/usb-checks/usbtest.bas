' PIZERO-424: what the CoCo receives, told to the computer through the MIDI
' Pak. scripts/usb_test.py types this in and runs it; it can be run by hand.
'   RUN 10   every key INKEY$ sees:  90 <its code> 01
'   RUN 50   the joysticks: 91 <which> <value+1> on a change. 0 to 3 are
'            JOYSTK(0) to (3), 4 the fire buttons (a 0 bit is pressed).
'            Keys are sent too, for pad buttons that press them.
'   RUN 200  a machine-code loop that echoes every byte; FC ends it.
' INKEY$ can take the BREAK key before BASIC sees it, so 25 and 92 look for
' it. Each starts with 9F <1, 2 or 3> 01. Needs midi_pak = on.
NEW
1 POKE65390,3:POKE65390,21:P=65391:RETURN
10 GOSUB1:POKEP,159:POKEP,1:POKEP,1
20 A$=INKEY$:IFA$=""THEN20
25 IFA$=CHR$(3)THENEND
30 POKEP,144:POKEP,ASC(A$):POKEP,1:GOTO20
50 GOSUB1:DIMV(4),O(4):POKEP,159:POKEP,2:POKEP,1
60 FORI=0TO3:V(I)=JOYSTK(I):NEXT:V(4)=PEEK(65280)AND15
70 FORI=0TO4:IFV(I)+1=O(I)THEN90
80 O(I)=V(I)+1:POKEP,145:POKEP,I:POKEP,O(I)
90 NEXT:A$=INKEY$:IFA$=""THEN60
92 IFA$=CHR$(3)THENEND
95 POKEP,144:POKEP,ASC(A$):POKEP,1:GOTO60
200 CLEAR200,16127:GOSUB1:FORA=16128TO16152:READB:POKEA,B:NEXT
210 POKEP,159:POKEP,3:POKEP,1:EXEC16128:PRINT"DONE"
220 DATA182,255,110,133,1,39,249,246,255,111,182,255,110
230 DATA133,2,39,249,247,255,111,193,252,38,232,57
