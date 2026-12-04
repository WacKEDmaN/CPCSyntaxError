10 ' Demo: |GCON,1 makes the V9990 a text screen (B3, 512 x 212): the ROM hooks the firmware's text output, so whatever is written on the CPC's screen - PRINT, LIST, windows, PEN and PAPER, scrolling, MODE - shows there too, in 80, 40 or 20 columns
20 MODE 2:PRINT "CONSOLE: the V9990 as a text screen (|GCON)":PRINT:PRINT "Everything written on this screen shows on the V9990 as well, 80 columns in mode 2."
30 PRINT "Press a key":CALL &BB18:|GCON,1
40 PRINT "ULTRABOOST CONSOLE - this text is on both screens.":PRINT:FOR I=0 TO 7:PRINT TAB(I*10+1);"Column";I*10+1;:NEXT:PRINT
50 FOR I=1 TO 40:PRINT "Scrolling line";I;TAB(30);STRING$(I,"*"):NEXT
60 PAPER 1:PEN 0:PRINT " Inverse: paper 1, pen 0 ":PAPER 0:PEN 1
70 WINDOW #1,41,79,3,12:PAPER #1,1:PEN #1,0:CLS #1:FOR I=1 TO 20:PRINT #1,"A window of its own, line";I:NEXT
80 FOR I=1 TO 2000:NEXT:MODE 1:PRINT "MODE 1: 40 columns.":PEN 2:PRINT "Pen 2":PEN 3:PRINT "Pen 3":PEN 1
90 FOR I=1 TO 2000:NEXT:MODE 0:PRINT "MODE 0:":PRINT "20 columns":FOR I=1 TO 15:PEN I:PRINT "Pen";I:NEXT
100 PEN 1:PRINT "Press a key":CALL &BB18:|GCON,0:|GFX,0:MODE 2:CLEAR:RUN"DISC"
