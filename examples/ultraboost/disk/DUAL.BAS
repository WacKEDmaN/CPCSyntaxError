10 ' Demo: three 3D shapes on BOTH screens at once, the V9990 and the CPC's (mode 1), each double buffered. One BMODEL a shape draws it on both: into the V9990's hidden page and into the canvas, in the same place
20 MODE 1:PRINT "DUAL (BASIC)":PRINT:PRINT "A cube, a pyramid and an octahedron on":PRINT "the V9990 AND the CPC screen at once."
30 PRINT "One |BMODEL a shape draws it on both;":PRINT "|CSHOW,1 flips the CPC's screens and":PRINT "|GFLIP,0 the V9990's pages."
40 PRINT:PRINT "Any key stops it.":MEMORY &3FFF:DEFINT A-Z:DIM V(23),E(23)
50 FOR M=0 TO 2:READ NV,NE:FOR I=0 TO NV*3-1:READ V(I):NEXT:FOR I=0 TO NE*2-1:READ E(I):NEXT:|MDEF,M,NV,NE,@V(0),@E(0):NEXT
60 |GFX:MODE 1:INK 0,0:INK 1,24:INK 2,6:INK 3,20:BORDER 0:|CANVAS,13:|CCLS:|GBUF,1:|TSTYLE,0,1,0:N=0:T!=TIME
70 ' angles: only the low byte counts (256 = a full turn), so A runs 0-765 by 3s and B, C start again with it
80 B=0:C=0:FOR A=0 TO 765 STEP 3
90 |BMODEL,0,A,B,C,46,112,80,&FC,1:|BMODEL,1,B,C,A,128,112,80,&1C,2:|BMODEL,2,C,A,B,210,112,80,&E3,3
100 |CSHOW,1:|GFLIP,0:B=B+2:C=C+1:N=N+1:IF N=25 THEN F$="FPS"+STR$(INT(7500/(TIME-T!)))+" ":|GTEXT,0,0,&FF,@F$:|CTEXT,0,0,3,@F$:N=0:T!=TIME
110 IF INKEY$<>"" THEN 130
120 NEXT:GOTO 80
130 |GFX,0:MODE 1:INK 0,1:INK 1,24:INK 2,20:INK 3,6:BORDER 1:CLEAR:RUN"DISC"
1000 DATA 8,12, -40,-40,-40, 40,-40,-40, 40,40,-40, -40,40,-40, -40,-40,40, 40,-40,40, 40,40,40, -40,40,40
1010 DATA 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7
1020 DATA 5,8, -45,35,-45, 45,35,-45, 45,35,45, -45,35,45, 0,-55,0
1030 DATA 0,1, 1,2, 2,3, 3,0, 0,4, 1,4, 2,4, 3,4
1040 DATA 6,12, 55,0,0, -55,0,0, 0,55,0, 0,-55,0, 0,0,55, 0,0,-55
1050 DATA 0,2, 0,3, 0,4, 0,5, 1,2, 1,3, 1,4, 1,5, 2,4, 4,3, 3,5, 5,2
