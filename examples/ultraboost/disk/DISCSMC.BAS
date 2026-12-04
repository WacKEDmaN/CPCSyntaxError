10 ' DISCSMC in machine code (cpc/asm/discs.asm): loads DISCSMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"DISCSMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
