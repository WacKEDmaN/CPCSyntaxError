10 ' Demo: a 3D cube on the CPC's own screen. CMODEL draws it into the canvas (card ROM 13); CSHOW,1 copies the changed bytes into the hidden screen and flips: no flicker
20 MODE 1:PRINT "3D CUBE (CPC screen)":PRINT:PRINT "The card turns and draws the cube into"
30 PRINT "its canvas. |CSHOW,1 copies only the":PRINT "changed bytes into the hidden screen,":PRINT "then flips to it: no flicker."
40 PRINT:PRINT "Any key stops it.":FOR I=1 TO 1500:NEXT
50 MEMORY &3FFF:DEFINT A-Z:DIM V(23),E(23):FOR I=0 TO 23:READ V(I):NEXT:FOR I=0 TO 23:READ E(I):NEXT
60 MODE 1:INK 0,0:INK 1,24:INK 2,6:INK 3,20:BORDER 0:|CANVAS,13:|CCLS:|MDEF,0,8,12,@V(0),@E(0):|TSTYLE,0,1,0
70 A=0:B=0:C=0:N=0:T!=TIME
80 |CMODEL,0,A,B,C,160,104,80,1:|CSHOW,1
90 A=(A+3) AND 255:B=(B+2) AND 255:C=(C+1) AND 255:N=N+1:IF N<25 THEN 110
100 Z$="FPS"+STR$(INT(N*300/(TIME-T!)))+" ":|CTEXT,0,0,3,@Z$:N=0:T!=TIME
110 IF INKEY$="" THEN 80
120 MODE 1:INK 0,1:INK 1,24:INK 2,20:INK 3,6:BORDER 1:CLEAR:RUN"DISC"
1000 DATA -60,-60,-60, 60,-60,-60, 60,60,-60, -60,60,-60, -60,-60,60, 60,-60,60, 60,60,60, -60,60,60
1010 DATA 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7
