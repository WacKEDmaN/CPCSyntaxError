10 ' Demo: three SOLID 3D shapes on both screens at once. MFACES gives each model its faces (vertices clockwise seen from outside, a V9990 colour and a CPC ink); the card leaves out the faces turned away and lights the V9990's by their angle
20 MODE 1:PRINT "SOLID (BASIC)":PRINT:PRINT "A cube, a pyramid and an octahedron,":PRINT "solid and lit, on the V9990 AND the":PRINT "CPC screen at once (|MFACES, |BMODEL)."
30 PRINT:PRINT "Any key stops it.":MEMORY &3FFF:DEFINT A-Z:DIM V(23),E(23),F(47)
40 FOR M=0 TO 2:READ NV,NE,NF:FOR I=0 TO NV*3-1:READ V(I):NEXT:FOR I=0 TO NE*2-1:READ E(I):NEXT:FOR I=0 TO NF*6-1:READ F(I):NEXT:|MDEF,M,NV,NE,@V(0),@E(0):|MFACES,M,NF,@F(0),1:NEXT
50 |GFX:MODE 1:INK 0,0:INK 1,24:INK 2,6:INK 3,20:BORDER 0:|CANVAS,13:|CCLS:|GBUF,1:|TSTYLE,0,1,0:N=0:T!=TIME
60 B=0:C=0:FOR A=0 TO 765 STEP 3
70 |BMODEL,0,A,B,C,46,112,80,0,1:|BMODEL,1,B,C,A,128,112,80,0,1:|BMODEL,2,C,A,B,210,112,80,0,1
80 |CSHOW,1:|GFLIP,0:B=B+2:C=C+1:N=N+1:IF N=25 THEN F$="FPS"+STR$(INT(7500/(TIME-T!)))+" ":|GTEXT,0,0,&FF,@F$:|CTEXT,0,0,3,@F$:N=0:T!=TIME
90 IF INKEY$<>"" THEN 110
100 NEXT:GOTO 60
110 FOR M=0 TO 2:|MFACES,M,0,@F(0):NEXT:|GFX,0:MODE 1:INK 0,1:INK 1,24:INK 2,20:INK 3,6:BORDER 1:CLEAR:RUN"DISC"
1000 ' the cube: 8 vertices, 12 edges, 6 faces (a b c d, V9990 colour, CPC ink)
1010 DATA 8,12,6, -40,-40,-40, 40,-40,-40, 40,40,-40, -40,40,-40, -40,-40,40, 40,-40,40, 40,40,40, -40,40,40
1020 DATA 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7
1030 DATA 0,1,2,3,&FC,1, 7,6,5,4,&E0,1, 4,5,1,0,&1C,2, 3,2,6,7,&1F,2, 0,3,7,4,&E3,3, 5,6,2,1,&03,3
1040 ' the pyramid: 5, 8, 5 (-1: a triangle)
1050 DATA 5,8,5, -45,35,-45, 45,35,-45, 45,35,45, -45,35,45, 0,-55,0
1060 DATA 0,1, 1,2, 2,3, 3,0, 0,4, 1,4, 2,4, 3,4
1070 DATA 0,1,2,3,&92,1, 4,1,0,-1,&1C,2, 4,2,1,-1,&FC,3, 4,3,2,-1,&1C,2, 4,0,3,-1,&FC,3
1080 ' the octahedron: 6, 12, 8
1090 DATA 6,12,8, 55,0,0, -55,0,0, 0,55,0, 0,-55,0, 0,0,55, 0,0,-55
1100 DATA 0,2, 0,3, 0,4, 0,5, 1,2, 1,3, 1,4, 1,5, 2,4, 4,3, 3,5, 5,2
1110 DATA 4,2,0,-1,&E3,3, 0,2,5,-1,&03,2, 0,3,4,-1,&03,2, 5,3,0,-1,&E3,3, 1,2,4,-1,&03,2, 5,2,1,-1,&E3,3, 4,3,1,-1,&E3,3, 1,3,5,-1,&03,2
