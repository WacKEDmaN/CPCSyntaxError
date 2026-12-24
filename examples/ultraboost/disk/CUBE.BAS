10 ' Demo: a 3D cube on the V9990. The card keeps the cube (MDEF): one GMODEL a frame turns it, projects it, takes the old one away and draws the new one, into the hidden page (GBUF); GFLIP shows it
20 MODE 1:PRINT "3D CUBE (V9990)":PRINT:PRINT "The card keeps the cube. One |GMODEL"
30 PRINT "a frame turns it, takes the old one":PRINT "away and draws the new one.":PRINT:PRINT "Any key stops it."
40 DEFINT A-Z:DIM V(23),E(23):FOR I=0 TO 23:READ V(I):NEXT:FOR I=0 TO 23:READ E(I):NEXT
50 |GFX:|GCLS,0:|GBUF,1:|MDEF,0,8,12,@V(0),@E(0):|TSTYLE,0,1,0
60 A=0:B=0:C=0:N=0:F=0:T!=TIME
70 |GMODEL,0,A,B,C,128,110,90,&FC:|GFLIP
80 A=(A+3) AND 255:B=(B+2) AND 255:C=(C+1) AND 255:N=N+1:IF N<50 THEN 90
85 F=F+N:Z$="FPS"+STR$(INT(N*300/(TIME-T!)))+" ":|GTEXT,0,0,&FF,@Z$:N=0:T!=TIME
90 IF INKEY$="" THEN 70
100 |GFX,0:CLEAR:RUN"DISC"
1000 DATA -60,-60,-60, 60,-60,-60, 60,60,-60, -60,60,-60, -60,-60,60, 60,-60,60, 60,60,60, -60,60,60
1010 DATA 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7
