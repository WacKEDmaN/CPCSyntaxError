10 ' Demo: random discs, boxes and triangles from the coprocessor, as fast as BASIC can ask
20 MODE 1:PRINT "RANDOM SHAPES":PRINT:PRINT "Discs, boxes and triangles drawn by"
30 PRINT "the coprocessor on the V9990.":PRINT:PRINT "Any key stops it.":FOR I=1 TO 1500:NEXT
40 DEFINT A-Z:|GFX:|GCLS,0:N=0:M!=0:T!=TIME:|TSTYLE,0,1,0
50 X=RND*255:Y=RND*211:C=RND*255:ON RND*2+1 GOSUB 60,70,80:N=N+1:IF TIME-T!<300 THEN 50
55 M!=M!+N:Z$=STR$(N)+" shapes a second ":|GTEXT,0,0,&FF,@Z$:N=0:T!=TIME:IF INKEY$="" THEN 50 ELSE 100
60 |GDISC,X,Y,RND*20+2,C:RETURN
70 |GBOX,X,Y,RND*40+2,RND*30+2,C:RETURN
80 |GTRI,X,Y,X+RND*60-30,Y+RND*60-30,X+RND*60-30,Y+RND*60-30,C:RETURN
100 |GFX,0:PRINT M!;"shapes drawn":PRINT:PRINT "Press a key for the menu":|WAITKEY:CLEAR:RUN"DISC"
