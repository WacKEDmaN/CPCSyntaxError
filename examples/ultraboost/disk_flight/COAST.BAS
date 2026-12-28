10 ' COAST FLYER (asm/flight.asm): put this folder's files on the M4's card, go to that folder, RUN"COAST"
20 MEMORY &3FFF:MODE 1:BORDER 1:INK 0,1:INK 1,9:INK 2,26:INK 3,24:PAPER 0:PEN 2
30 IF INP(&FF5F)<>&55 THEN PRINT "No Ultraboost card answers at &FF5F.":END
40 LOAD"CHART.SCR",&C000
50 LOCATE 2,3:PRINT "COAST FLYER":LOCATE 2,6:PRINT "The HDMI screen":LOCATE 2,7:PRINT "has the world"
55 LOCATE 2,14:PRINT "Map data:":LOCATE 2,16:PRINT "(c) OpenStreetMap":LOCATE 2,17:PRINT "contributors, ODbL":LOCATE 2,19:PRINT "ESA WorldCover":LOCATE 2,20:PRINT "2021, CC BY 4.0":LOCATE 2,22:PRINT "Mapzen terrain"
60 LOAD"COAST.BIN",&4000:CALL &4000
70 |GFX,0:CLEAR:PEN 1:INK 1,26:MODE 2:PRINT "RUN";CHR$(34);"COAST";CHR$(34);" flies again"
