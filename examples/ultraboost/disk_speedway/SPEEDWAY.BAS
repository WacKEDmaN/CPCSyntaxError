10 ' SPEEDWAY (speedway.dsk): the track menu. RUN"SPEEDWAY"
20 ' SWART.BIN sends the title's logo to the card; SWINDY / SWDAYT / SWBATH.BIN: the game (asm/speedway.asm)
30 MEMORY &3FFF:MODE 2:BORDER 1:INK 0,1:INK 1,24:PAPER 0:PEN 1:CLS
40 IF INP(&FF7F)<>&55 THEN PRINT "No Ultraboost card answers at &FF7F.":PRINT "Fit the card, then RUN";CHR$(34);"SPEEDWAY";CHR$(34):END
50 LOAD"SWART.BIN",&4000:CALL &4000
60 LOCATE 30,3:PRINT "S P E E D W A Y":LOCATE 20,5:PRINT "Three real tracks, eight cars, fuel, tyres and pit stops"
70 LOCATE 20,9:PRINT "Choose the track:"
80 LOCATE 20,12:PRINT "1  Indianapolis   2.5 miles  IndyCars        (the 500: 200 laps)"
90 LOCATE 20,14:PRINT "2  Daytona        2.5 miles  NASCAR stock cars (the 500: 200 laps)"
100 LOCATE 20,16:PRINT "3  Bathurst       6.2 km     V8 Supercars    (the 1000: 161 laps)"
110 LOCATE 20,21:PRINT "Up: throttle  down: brake  C: camera  P: pit stop":LOCATE 20,23:PRINT "In the game, M comes back here"
120 A$=INKEY$:IF A$="1" THEN F$="SWINDY.BIN" ELSE IF A$="2" THEN F$="SWDAYT.BIN" ELSE IF A$="3" THEN F$="SWBATH.BIN" ELSE 120
130 LOCATE 20,19:PRINT "Loading ";F$;" ...":LOAD F$,&4000:CALL &4000:|GFX,0:CLEAR:RUN"SPEEDWAY"
