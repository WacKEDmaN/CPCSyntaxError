10 ' DODGEMC in machine code (cpc/asm/dodge.asm): loads DODGEMC.BIN at &8000 and runs it
20 MEMORY &3FFF:LOAD"DODGEMC.BIN",&8000:CALL &8000:|GFX,0:CLEAR:RUN"DISC"
