10 ' Demo: the V9990 scrolls its picture itself (GSCROLL: R#17-20). A 256 x 256 picture, rolling at the edges, is moved one dot at a time with no drawing at all; GINT and GWAIT pace it to the V9990's 50 pictures a second
20 MODE 1:PRINT "SCROLL (BASIC)":PRINT:PRINT "The V9990 moves its own picture: one":PRINT "|GSCROLL a frame, nothing redrawn.":PRINT:PRINT "Any key stops it.":DEFINT A-Z
30 |GFX:|GVIEW,0,0,256,256
40 FOR Y=0 TO 7:FOR X=0 TO 7:C=((X+Y) AND 1)*&92+&01:|GBOX,X*32,Y*32,32,32,C:|GDISC,X*32+16,Y*32+16,10,(X*36+Y*4) AND 255 OR &03:NEXT:NEXT
50 |TSTYLE,0,2:Z$="HARDWARE":|GTEXT,32,112,&FF,@Z$:Z$="SCROLL":|GTEXT,48,128,&FF,@Z$:|GINT,1:A=0:N=0:T!=TIME
60 |GWAIT:A=A+1:X=A AND 255:Y=(A*2) AND 255:|GSCROLL,X,Y:N=N+1:IF N=50 THEN LOCATE 1,10:PRINT "FPS";INT(15000/(TIME-T!));" ":N=0:T!=TIME
70 IF INKEY$="" THEN 60
80 |GINT,0:|GFX,0:CLEAR:RUN"DISC"
