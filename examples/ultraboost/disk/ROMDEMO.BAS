10 ' A pseudo ROM: HELLO.ROM from disc into card ROM 4, then a reset starts it
20 MODE 1:PRINT "PSEUDO ROM DEMO":PRINT
30 PRINT "Loads HELLO.ROM from the disc into"
40 PRINT "card ROM 4 with |ROMLOAD, then resets."
50 PRINT "Its sign-on shows at the start, and"
60 PRINT "it adds the command:  |HELLO":PRINT
70 PRINT "The pseudo ROM stays until the card"
80 PRINT "loses power. |ROMOFF,4 removes it.":PRINT
90 PRINT "Press a key":CALL &BB18
100 MEMORY &3FFF:LOAD "HELLO.ROM",&4000:|ROMLOAD,4,&4000
110 PRINT "Resetting...":FOR I=1 TO 600:NEXT:CALL 0
