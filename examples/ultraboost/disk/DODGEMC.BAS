10 ' DODGEMC in machine code (cpc/asm/dodge.asm): loads DODGEMC.BIN at &8000 and runs it
20 MEMORY &3FFF:A$="DODGEMC.BIN":|MCRUN,@A$:|GFX,0:CLEAR:RUN"DISC"
