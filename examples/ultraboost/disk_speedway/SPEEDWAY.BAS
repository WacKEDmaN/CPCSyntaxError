10 ' SPEEDWAY (speedway.dsk): the track menu. RUN"SPEEDWAY"
20 ' SWART.BIN sends the title's logo to the card; SWINDY / SWDAYT / SWBATH.BIN: the game (asm/speedway.asm)
25 ' SWSND.BIN sends the crashes, tyres and crowd to the card's OPL4, once (line 56 looks for them there)
30 MEMORY &3FFF:MODE 2:BORDER 1:INK 0,1:INK 1,24:PAPER 0:PEN 1:CLS
40 IF INP(&FF5F)<>&55 THEN PRINT "No Ultraboost card answers at &FF5F.":PRINT "Fit the card, then RUN";CHR$(34);"SPEEDWAY";CHR$(34):END
50 A$="SWART.BIN":|MCRUN,@A$
55 OUT &FFC6,5:OUT &FFC7,3:OUT &FF7E,3:OUT &FF7F,32:OUT &FF7E,4:OUT &FF7F,0:OUT &FF7E,5:OUT &FF7F,&60:OUT &FF7E,6
56 S=0:FOR I=1 TO 4:S=S*2+INP(&FF7F):NEXT:IF S<>1227 THEN A$="SWSND.BIN":|MCRUN,@A$
60 LOCATE 30,3:PRINT "S P E E D W A Y":LOCATE 20,5:PRINT "Three real tracks, eight cars, fuel, tyres and pit stops"
70 LOCATE 20,9:PRINT "Choose the track:"
80 LOCATE 20,12:PRINT "1  Indianapolis   2.5 miles  IndyCars        (the 500: 200 laps)"
90 LOCATE 20,14:PRINT "2  Daytona        2.5 miles  NASCAR stock cars (the 500: 200 laps)"
100 LOCATE 20,16:PRINT "3  Bathurst       6.2 km     V8 Supercars    (the 1000: 161 laps)"
110 LOCATE 20,21:PRINT "Up: throttle  down: brake  C: camera  P: pit stop  S: sound":LOCATE 20,23:PRINT "In the game, M comes back here"
120 A$=INKEY$:IF A$="1" THEN F$="SWINDY.BIN" ELSE IF A$="2" THEN F$="SWDAYT.BIN" ELSE IF A$="3" THEN F$="SWBATH.BIN" ELSE 120
130 LOCATE 20,19:PRINT "Loading ";F$;" ...":|MCRUN,@F$:|GFX,0:CLEAR:RUN"SPEEDWAY"
