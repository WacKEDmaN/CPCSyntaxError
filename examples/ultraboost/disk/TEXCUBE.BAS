10 ' Demo: a TEXTURED 3D cube. The texture is drawn on the V9990 with the G commands and grabbed into a texture slot (TEXGRAB); MTEX gives each face its corners in the texture; GMODEL turns it and draws it perspective correct and lit
20 MODE 1:PRINT "TEXTURED CUBE (BASIC)":PRINT:PRINT "A texture drawn with the G commands,":PRINT "grabbed (|TEXGRAB), put on a cube's":PRINT "faces (|MTEX): perspective correct"
30 PRINT "and lit.":PRINT:PRINT "Any key stops it."
40 DEFINT A-Z:DIM V(23),E(23),F(35),U(47)
50 FOR I=0 TO 23:READ V(I):NEXT:FOR I=0 TO 23:READ E(I):NEXT:FOR I=0 TO 35:READ F(I):NEXT:FOR I=0 TO 47:READ U(I):NEXT
60 |GFX:|GCLS,0:|TSTYLE,0,1,0
70 FOR Y=0 TO 3:FOR X=0 TO 3:C=&C4:IF (X+Y) AND 1 THEN C=&3A
80 |GBOX,X*16,Y*16,16,16,C:NEXT:NEXT:|GRECT,0,0,64,64,&FF:|GRECT,1,1,62,62,&FF:Z$="UB":|GTEXT,25,28,&FC,@Z$
90 |TEXGRAB,0,64,64,0,0:|GCLS,0
100 |MDEF,0,8,12,@V(0),@E(0):|MFACES,0,6,@F(0),1:|MTEX,0,0,6,@U(0):|GBUF,1
110 A=0:B=0:C=0:N=0:T!=TIME
120 |GMODEL,0,A,B,C,128,110,110,0:|GFLIP
130 A=(A+2) AND 255:B=(B+3) AND 255:C=(C+1) AND 255:N=N+1:IF N<25 THEN 150
140 Z$="FPS"+STR$(INT(N*300/(TIME-T!)))+" ":|GTEXT,0,0,&FF,@Z$:N=0:T!=TIME
150 IF INKEY$="" THEN 120
160 |MTEX,0,255,0,@U(0):|GFX,0:CLEAR:RUN"DISC"
1000 ' the cube: 8 vertices, 12 edges, 6 faces (a b c d, V9990 colour, CPC ink)
1010 DATA -50,-50,-50, 50,-50,-50, 50,50,-50, -50,50,-50, -50,-50,50, 50,-50,50, 50,50,50, -50,50,50
1020 DATA 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7
1030 DATA 0,1,2,3,&FC,1, 7,6,5,4,&E0,1, 4,5,1,0,&1C,2, 3,2,6,7,&1F,2, 0,3,7,4,&E3,3, 5,6,2,1,&03,3
1040 ' each face's corners in the 64 x 64 texture: u,v for a b c d
1050 DATA 0,0,64,0,64,64,0,64, 0,0,64,0,64,64,0,64, 0,0,64,0,64,64,0,64
1060 DATA 0,0,64,0,64,64,0,64, 0,0,64,0,64,64,0,64, 0,0,64,0,64,64,0,64
