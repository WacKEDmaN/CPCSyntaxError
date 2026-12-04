10 ' TILES in machine code (cpc/asm/tiles.asm): loads TILESMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"TILESMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
