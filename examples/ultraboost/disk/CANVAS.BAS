10 ' The CPC canvas: the coprocessor draws into card ROM 13, |CSHOW copies it to the screen
20 MODE 1:PRINT "CPC CANVAS":PRINT
30 PRINT "The coprocessor draws into card ROM 13"
40 PRINT "in CPC screen layout. |CSHOW copies it"
50 PRINT "to the screen (LDIR from the ROM).":PRINT
60 PRINT "Modes 0, 1 and 2: a key for each.":PRINT:PRINT "Press a key":CALL &BB18
70 FOR M=0 TO 2:MODE M:|CANVAS,13:|CCLS
80 W=160*2^M:K=15:IF M=1 THEN K=3 ELSE IF M=2 THEN K=1
90 FOR I=0 TO 9:|CBOX,I*W/12,I*15,W/8,30,1+(I MOD K):NEXT
100 FOR I=0 TO 15:|CLINE,I*W/16,199,W-1-I*W/16,0,1+(I MOD K):NEXT
110 FOR I=1 TO 300:|CPLOT,RND*(W-1),RND*199,1+INT(RND*K):NEXT
120 |CSHOW:CALL &BB18:NEXT
130 MODE 1:CLEAR:RUN"DISC"
