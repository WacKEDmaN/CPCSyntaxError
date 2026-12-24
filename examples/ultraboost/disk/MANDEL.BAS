10 ' Mandelbrot explorer: the card computes it, on either screen
20 MODE 1:PRINT "MANDELBROT EXPLORER":PRINT
30 PRINT "The coprocessor computes it (double"
40 PRINT "precision when the zoom gets deep).":PRINT
50 PRINT " 1  on the V9990 (256 x 212)"
60 PRINT " 2  on the CPC (mode 0, 160 x 200)":PRINT
70 PRINT "Cursor keys move the cross. SPACE"
80 PRINT "zooms in 2x there, Z zooms out,"
90 PRINT "R starts again, Q quits.":PRINT:PRINT "1 or 2?"
100 K$=INKEY$:IF K$="1" THEN T=0 ELSE IF K$="2" THEN T=1 ELSE 100
110 MEMORY &3FFF:IT=64:CX!=0:CY!=0:CW!=0:|MRESET
120 IF T=0 THEN |GFX:W=256:H=212:|SMAP,1,&FF:|SDEF,20,9,9 ELSE GOSUB 800
130 RESTORE 1000:FOR R=0 TO 8:READ A$:|SROW,20,R,@A$:NEXT
140 X=W\2:Y=H\2:GOSUB 500
150 ' the cross follows the keys
160 S=4-2*T:IF INKEY(0)>-1 THEN Y=Y-S ELSE IF INKEY(2)>-1 THEN Y=Y+S
170 IF INKEY(8)>-1 THEN X=X-S/2*(T+1) ELSE IF INKEY(1)>-1 THEN X=X+S/2*(T+1)
180 X=MAX(0,MIN(W-1,X)):Y=MAX(0,MIN(H-1,Y)):GOSUB 600
190 K$=UPPER$(INKEY$):IF K$="" THEN 160
200 IF K$=" " THEN |MZOOM,X,Y,32:IT=MIN(IT+32,1024):X=W\2:Y=H\2:GOSUB 500
210 IF K$="Z" THEN |MZOOM,X,Y,8:IT=MAX(IT-32,64):X=W\2:Y=H\2:GOSUB 500
220 IF K$="R" THEN |MRESET:IT=64:X=W\2:Y=H\2:GOSUB 500
230 IF K$="Q" THEN |OBJ,0,-1,0,0:IF T=0 THEN |GOBJS:|GFX,0:CLEAR:RUN"DISC" ELSE MODE 1:CLEAR:RUN"DISC"
240 GOTO 160
500 ' draw: the cross off first, then the picture (the card draws it a row at a time)
510 |OBJ,0,-1,0,0:IF T=0 THEN |GOBJS:|GMANDEL,IT ELSE |COBJS:|CMANDEL,IT
520 |MVIEW,@CX!,@CY!,@CW!:V$="x"+STR$(ROUND(CX!,6))+" y"+STR$(ROUND(CY!,6))+" w"+STR$(CW!)
530 IF T=0 THEN |TSTYLE,0,1,0:Z$=LEFT$(V$,32):|GTEXT,0,204,&FF,@Z$
540 GOSUB 600:RETURN
600 ' the cross at X,Y
610 |OBJ,0,20,X-4,Y-4:IF T=0 THEN |GOBJS ELSE |COBJS:|CSHOW,2
620 RETURN
800 ' CPC: mode 0, 16 inks from dark blue to white
810 MODE 0:BORDER 0:RESTORE 1100:FOR I=0 TO 15:READ C:INK I,C:NEXT
820 |CANVAS,13:|CCLS:W=160:H=200:|SMAP,1,15:|SDEF,20,9,9:RETURN
1000 DATA ....1....,....1....,....1....,.........,111...111,.........,....1....,....1....,....1....
1100 DATA 0,1,2,11,20,23,26,24,15,6,3,12,25,13,14,26
