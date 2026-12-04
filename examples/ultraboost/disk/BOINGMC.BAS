10 ' BOING in machine code (cpc/asm/boing.asm): loads BOINGMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"BOINGMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
