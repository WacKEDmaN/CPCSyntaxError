10 ' DUAL in machine code (cpc/asm/dual.asm): loads DUALMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="DUALMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
