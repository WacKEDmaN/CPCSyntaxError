10 ' ULTRA RACER in machine code (cpc/asm/racer.asm): loads RACERMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"RACERMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
