10 ' DISCSMC in machine code (cpc/asm/discs.asm): loads DISCSMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="DISCSMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
